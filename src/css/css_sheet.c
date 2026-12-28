/*
 * SPDX-License-Identifier: LGPL-3.0-only
 *
 * Copyright (C) 2026 Corey Pennycuff
 *
 * This file is part of Ghoti.io Markup.
 *
 * Ghoti.io Markup is free software: you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * Ghoti.io Markup is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
 * or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
 * License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/**
 * @file
 *
 * Compiling a parsed style sheet (css_sheet.h).
 *
 * One iterative walk of the rules (the stack is an array of frames, bounded by `max_rule_depth`; nothing recurses). A style rule's selector is parsed once; a selector that is
 * relative (nested in a style rule, or directly in an `@scope`) is given the implied `&` and a descendant combinator by rewriting its component values before the parse, so that
 * the compiled form is the ordinary one and the matcher evaluates `&` as the parent rule's selector list or as `:scope`. The layers come from the layer walker of css_layer.c, run on
 * each top-level rule on its own so that the order of the declarations and of the imports is kept. Declarations are parsed once, through the registry.
 */

#include <string.h>

#include <ghoti.io/cutil/atomic.h>

#include "css_fndef.h"
#include "css_import_layer.h"
#include "css_private_internal.h"
#include "css_registry_internal.h"
#include "css_sheet_internal.h"
#include "css_value_internal.h"

#define DEF_MIXIN_DEPTH ((size_t)16)
#define MAX_MIXIN_DEPTH ((size_t)256)
#define DEF_MIXIN_EXPANSIONS ((size_t)65536)
#define DEF_RULE_DEPTH ((size_t)64)
#define MAX_RULE_DEPTH ((size_t)4096)
#define DEF_BYTES ((size_t)256 * 1024 * 1024)
#define DEF_DIAGS ((size_t)1024)
#define DEF_IMPORT_DEPTH ((size_t)16)
#define MAX_IMPORT_DEPTH ((size_t)64)
#define MAX_SCOPE_DEPTH ((size_t)8)
#define DEF_CONDITIONS ((size_t)1048576)

GMARK_CSS_Sheet_Options gmark_css_sheet_options_default(void) {
  GMARK_CSS_Sheet_Options o;
  memset(&o, 0, sizeof o);
  o.selector = gmark_css_selector_options_default();
  o.max_rule_depth = DEF_RULE_DEPTH;
  o.max_compiled_bytes = DEF_BYTES;
  o.max_diagnostics = DEF_DIAGS;
  o.max_import_depth = DEF_IMPORT_DEPTH;
  o.max_conditions = DEF_CONDITIONS;
  o.condition = gmark_css_media_options_default();
  o.max_mixin_depth = DEF_MIXIN_DEPTH;
  o.max_mixin_expansions = DEF_MIXIN_EXPANSIONS;
  return o;
}

/* ---- the sheet -------------------------------------------------------------------------------------------- */

static void sheet_destroy(GMARK_CSS_Sheet * s) {
  if (!s) {
    return;
  }
  for (size_t i = 0; i < s->nruns; i++) {
    for (size_t j = 0; j < s->runs[i].ndecl; j++) {
      gmark_css_property_value_free(&s->runs[i].decls[j].pv);
      gmark_css_longhand_list_free(gcu_atomic_ptr_load(&s->runs[i].decls[j].longhands));
    }
  }
  for (size_t i = 0; i < s->nlists; i++) {
    gmark_css_selector_list_free(s->lists[i]);
  }
  for (size_t i = 0; i < s->nimports; i++) {
    gmark_css_sheet_free(s->imports[i]);
  }
  for (size_t i = 0; i < s->nnamed; i++) {
    gmark_css_tree_free(s->named[i].tree);
  }
  for (size_t i = 0; s->again && i < s->nagain; i++) {
    gmark_css_tree_free((GMARK_CSS_Tree *)(uintptr_t)s->again[i].tree);
  }
  for (size_t i = 0; i < s->nconds; i++) {
    gmark_css_media_list_free(s->conds[i].list);
    gmark_css_media_list_free(s->conds[i].list2);
  }
  gmark_css_layer_registry_free(s->layers);
  const GMARK_Allocator a = s->alloc;
  gmark_allocator_free(&a, s->runs);
  gmark_allocator_free(&a, s->recs);
  gmark_allocator_free(&a, (void *)s->lists);
  gmark_allocator_free(&a, s->events);
  gmark_allocator_free(&a, s->imports);
  gmark_allocator_free(&a, s->named);
  gmark_allocator_free(&a, (void *)s->attr_names);
  gmark_allocator_free(&a, s->named_imports);
  gmark_allocator_free(&a, s->again);
  gmark_allocator_free(&a, s->again_options);
  gmark_allocator_free(&a, s->import_cond);
  gmark_allocator_free(&a, (void *)s->import_scope);
  gmark_allocator_free(&a, s->conds);
  gmark_allocator_free(&a, s->diags);
  gmark_allocator_free(&a, s->ns);
  gmark_allocator_free(&a, s->pregs);
  css_arena_free(&s->arena);
  gmark_allocator_free(&a, s);
}

GMARK_CSS_Sheet * gmark_css_sheet_retain(GMARK_CSS_Sheet * sheet) {
  if (sheet) {
    (void)gcu_atomic_int_fetch_add(&sheet->refs, 1);
  }
  return sheet;
}

void gmark_css_sheet_free(GMARK_CSS_Sheet * sheet) {
  if (!sheet) {
    return;
  }
  if (gcu_atomic_int_fetch_sub(&sheet->refs, 1) == 1) {
    sheet_destroy(sheet);
  }
}

static bool grow(const GMARK_Allocator * a, void ** p, size_t * cap, size_t need, size_t elem) {
  if (need <= *cap) {
    return true;
  }
  size_t n = *cap ? *cap * 2 : 8;
  while (n < need) {
    n *= 2;
  }
  if (n > ((size_t)-1) / elem) {
    return false;
  }
  void * q = gmark_allocator_realloc(a, *p, n * elem);
  if (!q) {
    return false;
  }
  *p = q;
  *cap = n;
  return true;
}

/* ---- the build -------------------------------------------------------------------------------------------- */

/// One application of a mixin (CSS Functions and Mixins 1, "The @apply Rule") that the walk is inside of: what an `@contents` in its body needs, and what makes an `@apply` of the same mixin a cycle.
typedef struct mixin_inst {
  const struct mixin_inst * outer;     ///< The application whose body the `@apply` was in (NULL: it was in a style rule of the sheet).
  const css_fn_def * def;              ///< The mixin.
  const GMARK_CSS_Rule * apply;        ///< The `@apply` rule of the sheet's own tree that this application is, by way of the ones around it: every diagnostic, record and declaration it makes is said to be its.
  const GMARK_CSS_Block_Item * cont;   ///< "the contents block" the `@apply` passed (its block's items), when `has_cont`.
  size_t ncont;
  bool has_cont;                       ///< The `@apply` had a block, empty or not ("passing an empty block will substitute the empty block").
  const css_priv_scope * outer_priv;   ///< The private property names the `@apply` was read with: the scope the contents block is read in.
  size_t depth;                        ///< 1 for an `@apply` in a style rule of the sheet.
} mixin_inst;

typedef struct {
  const GMARK_CSS_Rule * rules;
  size_t nrules;
  const GMARK_CSS_Block_Item * items;
  size_t nitems;
  size_t pos;
  uint32_t layer;
  const css_nest * nest;          ///< What `&` stands for in a selector read here.
  GMARK_CSS_Specificity nspec;    ///< Its specificity.
  const sheet_scope * scope;
  bool relative;                  ///< A selector read here gets the implied `&`.
  int decl_ctx;                   ///< 0: declarations here are nothing; 1: they are the parent style rule's (`plist`); 2: they are `&` of an `@scope`.
  const GMARK_CSS_Selector_List * plist;
  const css_nest * pnest;
  GMARK_CSS_Specificity pspec;
  uint32_t cond;                  ///< The condition node the rules read here are under.
  uint32_t chain;                 ///< The condition node of the `@when` or `@else` rule just before, if the last thing read here was one (the chain an `@else` joins).
  const css_priv_scope * priv;    ///< The private property names of the style rule being read and of those it is nested in (css_private_internal.h); NULL: none.
  bool in_private;                ///< Inside an `@private` rule: only custom properties and conditional group rules are read.
  const mixin_inst * inst;        ///< The mixin application whose body (or contents block, with the outer application) this frame reads; NULL: the sheet's own rules.
  bool decls_only;                ///< The items are a `<declaration-list>` (a contents block): a rule among them is not read.
} frame;

typedef struct {
  GMARK_CSS_Sheet * sheet;
  const GMARK_CSS_Sheet_Options * opt;
  GMARK_CSS_Sheet_Result * res;
  const GMARK_CSS_Tree * tree;   ///< The tree of the top-level rule being read (the id tables are indexed by its ids).
  bool multi;                    ///< The rules come from several trees (gmark_css_sheet_compile_rules()): the id tables are cleared between rules.
  size_t src_index;              ///< Which top-level rule is being read (its index in the tree or in the array).
  uint64_t src_id;               ///< The `source_id` of its source (0 for the tree form).
  uint32_t * touched;            ///< multi: the ids the layer walker set in the tables while the rule was read, cleared before the next rule.
  size_t ntouched, captouched;
  frame * stack;
  size_t sp, max_depth;
  uint32_t * layer_of;   ///< By rule id: the layer an `@layer` block's contents or a layered import is in.
  uint32_t * decl_first; ///< By rule id: where its layer declarations begin in `decl_layers`.
  uint32_t * decl_count; ///< ... and how many.
  uint32_t * decl_layers; ///< The registry ids of the layers the rules declared (or found again), in order: the layer occurrences.
  size_t ndecl, capdecl;
  uint32_t chain_out;    ///< Set by visit(): the node of the rule of a conditional rule chain it read (else 0).
  bool else_next;        ///< Set for visit(): an `@else` comes right after the rule, so what it depends on is kept even if the rule holds nothing.
  bool else_next_top;    ///< The same for the top-level rule being read, whose list has it alone.
  const GMARK_CSS_Selector_List * amp; ///< `&` alone, for the declarations directly in an `@scope`.
  size_t layer_count;
  GMARK_CSS_Status status;
  size_t max_diag;
  uint64_t priv_epoch;       ///< This sheet's number for the hidden names of its private properties, taken the first time it has one.
  uint64_t priv_serial;      ///< The number of style rules that had private names so far.
  css_priv_regvec priv_regs; ///< The registrations of the private properties.
  const GMARK_CSS_Rule_Source * sources; ///< The compile's sources (the array form), or NULL.
  size_t nsources;
  const GMARK_CSS_Function_Set * mixins;   ///< Where `@apply` finds a mixin: asked for at the first one.
  GMARK_CSS_Function_Set * own_mixins;     ///< The set this compile made itself of its own rules, when no source was given.
  bool mixins_asked;
  size_t expansions;                       ///< `@apply` rules expanded so far.
  const GMARK_CSS_Rule * attrib;           ///< The rule of the sheet's own tree that what is read now (a mixin's body) is said to come from; NULL: the rule itself.
} build;

static GMARK_CSS_Status bfail(build * b, GMARK_CSS_Status st, const GMARK_CSS_Span * span, const char * name, const char * detail) {
  if (b->attrib && span) {
    span = &b->attrib->span;   /* a rule of a mixin is in another tree than the sheet's: the place is the `@apply` */
  }
  if (b->status == GMARK_CSS_OK) {
    b->status = st;
  }
  if (b->res) {
    b->res->status = st;
    b->res->message = gmark_css_status_string(st);
    if (span) {
      b->res->span = *span;
    }
    if (name) {
      css_copy_name(b->res->name, sizeof b->res->name, name);
    }
    b->res->detail = detail;
  }
  return st;
}

static bool diag(build * b, GMARK_CSS_Sheet_Diag_Kind kind, GMARK_CSS_Span span, GMARK_CSS_Id id, const char * reference) {
  GMARK_CSS_Sheet * s = b->sheet;
  if (b->attrib) {
    span = b->attrib->span;   /* a rule of a mixin is in another tree than the sheet's: the diagnostic is the `@apply`'s */
    id = b->attrib->id;
  }
  s->diag_total++;
  if (s->ndiags >= b->max_diag) {
    return true;
  }
  void * grown = s->diags;
  if (!grow(&s->alloc, &grown, &s->capdiags, s->ndiags + 1, sizeof *s->diags)) {
    bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
    return false;
  }
  s->diags = grown;
  GMARK_CSS_Sheet_Diagnostic * d = &s->diags[s->ndiags++];
  d->kind = kind;
  d->span = span;
  d->id = id;
  d->reference = reference;
  d->source_index = b->src_index;
  d->source_id = b->src_id;
  return true;
}

static bool account(build * b, size_t bytes, const GMARK_CSS_Span * span) {
  GMARK_CSS_Sheet * s = b->sheet;
  const size_t cap = b->opt->max_compiled_bytes ? b->opt->max_compiled_bytes : DEF_BYTES;
  if (bytes > cap || s->bytes > cap - bytes) {
    bfail(b, GMARK_CSS_E_LIMIT_SHEET_SIZE, span, "max_compiled_bytes", "the compiled sheet would be larger than max_compiled_bytes");
    return false;
  }
  s->bytes += bytes;
  return true;
}

/// The layer walker is asked about every conditional rule and says yes to each: the conditions are data, and what is declared where is decided when the index is built.
static bool always_active(void * user, const GMARK_CSS_Rule * rule) {
  (void)user;
  (void)rule;
  return true;
}

/// multi: remember that the tables have an entry at this rule's id, so that the next rule (of another tree, whose ids start again) does not read it.
static bool touch(build * b, const GMARK_CSS_Rule * rule) {
  if (!b->multi) {
    return true;
  }
  void * grown = b->touched;
  if (!grow(&b->sheet->alloc, &grown, &b->captouched, b->ntouched + 1, sizeof *b->touched)) {
    bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
    return false;
  }
  b->touched = grown;
  b->touched[b->ntouched++] = (uint32_t)rule->id;
  return true;
}

/// One layer occurrence: the walker's note that a rule declared (or found again) a layer.
static void declare_thunk(void * user, const GMARK_CSS_Rule * rule, GMARK_CSS_Layer_Id layer) {
  build * b = (build *)user;
  if (b->status != GMARK_CSS_OK) {
    return;
  }
  if (!touch(b, rule)) {
    return;
  }
  void * grown = b->decl_layers;
  if (!grow(&b->sheet->alloc, &grown, &b->capdecl, b->ndecl + 1, sizeof *b->decl_layers)) {
    bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
    return;
  }
  b->decl_layers = grown;
  if (b->decl_count[rule->id] == 0) {
    b->decl_first[rule->id] = (uint32_t)b->ndecl;
  }
  b->decl_count[rule->id]++;
  b->decl_layers[b->ndecl++] = (uint32_t)layer;
}

static void layer_thunk(void * user, const GMARK_CSS_Rule * rule, GMARK_CSS_Layer_Id layer) {
  build * b = (build *)user;
  if (b->status != GMARK_CSS_OK || !touch(b, rule)) {
    return;
  }
  b->layer_of[rule->id] = (uint32_t)layer;
}

static bool is_ws(const GMARK_CSS_Component_Value * v) {
  return v->kind == GMARK_CSS_VALUE_TOKEN && v->type == GMARK_CSS_TOKEN_WHITESPACE;
}

static bool is_delim(const GMARK_CSS_Component_Value * v, uint32_t c) {
  return v->kind == GMARK_CSS_VALUE_TOKEN && v->type == GMARK_CSS_TOKEN_DELIM && v->delim == c;
}

/* ---- selectors ----------------------------------------------------------------------------------------------- */

typedef struct {
  const GMARK_CSS_Component_Value * v;
  size_t n, i;
} scan;

/// Whether the values contain the nesting selector, at any depth (an iteration).
static bool has_amp(const GMARK_Allocator * a, const GMARK_CSS_Component_Value * v, size_t n, bool also_scope, bool * oom) {
  scan * st = NULL;
  size_t cap = 0, sp = 0;
  bool found = false;
  void * grown = st;
  if (!grow(a, &grown, &cap, 1, sizeof *st)) {
    *oom = true;
    return false;
  }
  st = grown;
  st[sp++] = (scan){v, n, 0};
  while (sp && !found) {
    scan * f = &st[sp - 1];
    if (f->i >= f->n) {
      sp--;
      continue;
    }
    const GMARK_CSS_Component_Value * c = &f->v[f->i++];
    if (is_delim(c, '&')) {
      found = true;
    }
    else if (also_scope && c->kind == GMARK_CSS_VALUE_TOKEN && c->type == GMARK_CSS_TOKEN_COLON && f->i < f->n && f->v[f->i].kind == GMARK_CSS_VALUE_TOKEN &&
        f->v[f->i].type == GMARK_CSS_TOKEN_IDENT && css_ascii_ieq(&f->v[f->i].value, "scope")) {
      found = true;
    }
    else if (c->kind != GMARK_CSS_VALUE_TOKEN && c->child_count) {
      void * grown = st;
      if (!grow(a, &grown, &cap, sp + 1, sizeof *st)) {
        *oom = true;
        break;
      }
      st = grown;
      st[sp++] = (scan){c->children, c->child_count, 0};
    }
  }
  gmark_allocator_free(a, st);
  return found;
}

GMARK_CSS_Status css_sheet_selector_prelude(const GMARK_Allocator * alloc, const GMARK_CSS_Selector_Options * options, const GMARK_CSS_Namespace_Map * namespaces,
    const GMARK_CSS_Component_Value * p, size_t n, bool relative, bool in_scope, GMARK_CSS_Selector_List ** out) {
  *out = NULL;
  GMARK_CSS_Selector_Options so = *options;
  so.mode = GMARK_CSS_SELECTOR_COMPLEX_LIST;
  so.allocator = alloc;
  so.namespaces = namespaces;
  GMARK_CSS_Component_Value * nv = NULL;
  const GMARK_CSS_Component_Value * vals = p;
  size_t nvals = n;
  if (relative) {
    size_t groups = 1;
    for (size_t i = 0; i < n; i++) {
      if (p[i].kind == GMARK_CSS_VALUE_TOKEN && p[i].type == GMARK_CSS_TOKEN_COMMA) {
        groups++;
      }
    }
    nv = gmark_allocator_calloc(alloc, n + 2 * groups + 2, sizeof *nv);
    if (!nv) {
      return GMARK_CSS_E_OOM;
    }
    size_t k = 0, gs = 0;
    for (size_t gi = 0; gi < groups; gi++) {
      size_t ge = gs;
      while (ge < n && !(p[ge].kind == GMARK_CSS_VALUE_TOKEN && p[ge].type == GMARK_CSS_TOKEN_COMMA)) {
        ge++;
      }
      size_t f = gs;
      while (f < ge && is_ws(&p[f])) {
        f++;
      }
      if (f < ge) {
        const bool explicit_comb = is_delim(&p[f], '>') || is_delim(&p[f], '+') || is_delim(&p[f], '~') || (is_delim(&p[f], '|') && f + 1 < ge && is_delim(&p[f + 1], '|'));
        bool oom = false;
        const bool amp = has_amp(alloc, p + f, ge - f, in_scope, &oom);
        if (oom) {
          gmark_allocator_free(alloc, nv);
          return GMARK_CSS_E_OOM;
        }
        if (explicit_comb || !amp) {
          GMARK_CSS_Component_Value a;
          memset(&a, 0, sizeof a);
          a.kind = GMARK_CSS_VALUE_TOKEN;
          a.type = GMARK_CSS_TOKEN_DELIM;
          a.delim = '&';
          a.value.data = "&";
          a.value.length = 1;
          a.span = p[f].span;
          nv[k++] = a;
          GMARK_CSS_Component_Value w;
          memset(&w, 0, sizeof w);
          w.kind = GMARK_CSS_VALUE_TOKEN;
          w.type = GMARK_CSS_TOKEN_WHITESPACE;
          w.span = p[f].span;
          nv[k++] = w;
          for (size_t i = f; i < ge; i++) {
            nv[k++] = p[i];
          }
        }
        else {
          for (size_t i = gs; i < ge; i++) {
            nv[k++] = p[i];
          }
        }
      }
      else {
        for (size_t i = gs; i < ge; i++) {
          nv[k++] = p[i];
        }
      }
      if (ge < n) {
        nv[k++] = p[ge]; // the comma
      }
      gs = ge + 1;
    }
    vals = nv;
    nvals = k;
  }
  GMARK_CSS_Selector_Result sr;
  memset(&sr, 0, sizeof sr);
  GMARK_CSS_Selector_List * list = NULL;
  const GMARK_CSS_Status st = gmark_css_selector_parse_values(vals, nvals, &so, &list, &sr);
  gmark_allocator_free(alloc, nv);
  gmark_css_selector_result_free(&sr);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  *out = list;
  return GMARK_CSS_OK;
}

/// Parse a selector list from a rule's prelude. `relative`: a selector with a leading combinator, or without `&`, gets `& ` in front of it. A list that is not valid is `*out` NULL.
static GMARK_CSS_Status parse_selector(build * b, const GMARK_CSS_Component_Value * p, size_t n, bool relative, bool in_scope, GMARK_CSS_Span span,
    GMARK_CSS_Selector_List ** out) {
  GMARK_CSS_Sheet * s = b->sheet;
  GMARK_CSS_Namespace_Map map;
  map.entries = s->ns;
  map.count = s->nns;
  map.default_uri = s->default_ns;
  const GMARK_CSS_Status st = css_sheet_selector_prelude(&s->alloc, &b->opt->selector, &map, p, n, relative, in_scope, out);
  if (st != GMARK_CSS_OK) {
    return bfail(b, st, &span, NULL, NULL);
  }
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status keep_list(build * b, const GMARK_CSS_Selector_List * list, GMARK_CSS_Span span) {
  GMARK_CSS_Sheet * s = b->sheet;
  if (!account(b, list->node_count * 64 + 128, &span)) {
    gmark_css_selector_list_free(list);
    return b->status;
  }
  void * grown = s->lists;
  if (!grow(&s->alloc, &grown, &s->caplists, s->nlists + 1, sizeof *s->lists)) {
    gmark_css_selector_list_free(list);
    return bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
  }
  s->lists = grown;
  s->lists[s->nlists++] = list;
  return GMARK_CSS_OK;
}

/* ---- declarations -------------------------------------------------------------------------------------------- */

/// Give a declared value that may name a namespace (an `attr()`, or a `|` that reaches one through `var()`) the prefixes of the sheet. False when out of memory.
static bool keep_namespaces(const GMARK_CSS_Sheet * s, GMARK_CSS_Property_Value * pv) {
  const char * t = NULL;
  size_t n = 0;
  bool wanted = false;
  if (!s->nns || !pv->set || !css_property_value_text(pv, &t, &n)) {
    return true;
  }
  for (size_t i = 0; i < n && !wanted; i++) {
    wanted = t[i] == '|' || (t[i] == '(' && i >= 4 && (t[i - 4] | 32) == 'a' && (t[i - 3] | 32) == 't' && (t[i - 2] | 32) == 't' && (t[i - 1] | 32) == 'r');
  }
  if (!wanted) {
    return true;
  }
  css_set_namespaces * map = css_arena_alloc(&pv->set->arena, sizeof *map);
  css_set_prefix * entries = css_arena_alloc(&pv->set->arena, s->nns * sizeof *entries);
  if (!map || !entries) {
    return false;
  }
  for (size_t i = 0; i < s->nns; i++) {
    entries[i].prefix = css_arena_strdup(&pv->set->arena, s->ns[i].prefix, strlen(s->ns[i].prefix));
    entries[i].uri = css_arena_strdup(&pv->set->arena, s->ns[i].uri, strlen(s->ns[i].uri));
    if (!entries[i].prefix || !entries[i].uri) {
      return false;
    }
  }
  map->count = s->nns;
  map->entries = entries;
  pv->set->namespaces = map;
  return true;
}

/// Parse the declarations of one rule into a new run; the run is dropped (and `*made` false) when none is valid.
static GMARK_CSS_Status make_run(build * b, const GMARK_CSS_Declaration * d, size_t n, GMARK_CSS_Id rule_id, GMARK_CSS_Span span, const css_priv_scope * priv, bool custom_only, bool * made,
    uint32_t * run_index) {
  GMARK_CSS_Sheet * s = b->sheet;
  *made = false;
  if (n == 0) {
    return GMARK_CSS_OK;
  }
  if (!account(b, n * sizeof(sheet_decl) + sizeof(sheet_run), &span)) {
    return b->status;
  }
  sheet_decl * out = css_arena_alloc(&s->arena, n * sizeof *out);
  if (!out) {
    return bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
  }
  memset(out, 0, n * sizeof *out);
  size_t m = 0;
  GMARK_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  po.allocator = &s->alloc;
  po.quirks = b->opt->quirks;
  for (size_t i = 0; i < n; i++) {
    const bool is_custom = d[i].name.length >= 2 && d[i].name.data[0] == '-' && d[i].name.data[1] == '-';
    if (custom_only && !is_custom) {
      continue;   /* "A @private rule can only contain custom properties [...] Any other contents are invalid and will be ignored" */
    }
    GMARK_CSS_Property_Value pv;
    memset(&pv, 0, sizeof pv);
    const GMARK_CSS_Status st = gmark_css_parse_property_declaration(s->registry, &d[i], &po, &pv);
    if (st == GMARK_CSS_E_UNSUPPORTED) {
      gmark_css_property_value_free(&pv);
      if (!diag(b, GMARK_CSS_SHEET_DIAG_UNJUDGEABLE, d[i].span, d[i].id, "the value of this property cannot be judged: the declaration is dropped")) {
        goto fail;
      }
      continue;
    }
    if (st != GMARK_CSS_OK) {
      gmark_css_property_value_free(&pv);
      bfail(b, st, &d[i].span, NULL, NULL);
      goto fail;
    }
    if (pv.outcome == GMARK_CSS_PROP_RESULT_UNKNOWN || pv.outcome == GMARK_CSS_PROP_RESULT_INVALID) {
      const bool unknown = pv.outcome == GMARK_CSS_PROP_RESULT_UNKNOWN;
      gmark_css_property_value_free(&pv);
      if (!diag(b, unknown ? GMARK_CSS_SHEET_DIAG_UNKNOWN_PROPERTY : GMARK_CSS_SHEET_DIAG_INVALID_VALUE, d[i].span, d[i].id,
              unknown ? "CSS Syntax 5.5.6: an unknown property is dropped" : "CSS Cascading 4: an invalid declaration is dropped")) {
        goto fail;
      }
      continue;
    }
    /* "any custom property with that name is actually a private property, and any reference to a custom property of that name (for example, with a var()) is a reference to the private
       property": the property the rule declares and what it refers to are written with the hidden name of the style rule that has the name */
    const css_priv_scope * owner = is_custom && priv ? css_priv_find(priv, d[i].name.data, d[i].name.length) : NULL;
    size_t nm_len = d[i].name.length;
    char * nm = owner ? css_priv_name(&s->arena, owner, d[i].name.data, d[i].name.length, &nm_len) : css_arena_strdup(&s->arena, d[i].name.data, d[i].name.length);
    if (!nm) {
      gmark_css_property_value_free(&pv);
      bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
      goto fail;
    }
    const char * vt = NULL;
    size_t vl = 0;
    if (priv && css_property_value_text(&pv, &vt, &vl)) {
      char * re = NULL;
      size_t rl = 0;
      const GMARK_CSS_Status rs = css_priv_rewrite_text(&s->alloc, priv, vt, vl, &re, &rl);
      if (rs == GMARK_CSS_OK && re) {
        const GMARK_CSS_Status ks = css_property_value_keep_text(&pv, re, rl);
        gmark_allocator_free(&s->alloc, re);
        if (ks != GMARK_CSS_OK) {
          gmark_css_property_value_free(&pv);
          bfail(b, ks, &d[i].span, NULL, NULL);
          goto fail;
        }
      }
      else if (rs != GMARK_CSS_OK) {
        gmark_css_property_value_free(&pv);
        bfail(b, rs, &d[i].span, NULL, NULL);
        goto fail;
      }
    }
    if (!keep_namespaces(s, &pv)) {
      gmark_css_property_value_free(&pv);
      bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
      goto fail;
    }
    sheet_decl * o = &out[m++];
    o->pv = pv;
    o->name = nm;
    o->name_len = nm_len;
    o->id = b->attrib ? b->attrib->id : d[i].id;
    o->span = b->attrib ? b->attrib->span : d[i].span;
    o->important = d[i].important;
    o->custom = is_custom;
  }
  if (m == 0) {
    return GMARK_CSS_OK;
  }
  void * grown = s->runs;
  if (!grow(&s->alloc, &grown, &s->capruns, s->nruns + 1, sizeof *s->runs)) {
    bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
    goto fail;
  }
  s->runs = grown;
  sheet_run * r = &s->runs[s->nruns];
  r->decls = out;
  r->ndecl = m;
  r->rule_id = b->attrib ? b->attrib->id : rule_id;
  r->span = b->attrib ? b->attrib->span : span;
  r->source_id = b->src_id;
  r->source_index = b->src_index;
  *run_index = (uint32_t)s->nruns;
  s->nruns++;
  *made = true;
  return GMARK_CSS_OK;
fail:
  for (size_t j = 0; j < m; j++) {
    gmark_css_property_value_free(&out[j].pv);
  }
  return b->status;
}

/// The flags of a record, from the shape of the complex selector.
static uint32_t record_flags(const GMARK_CSS_Complex * cx) {
  uint32_t f = 0;
  const GMARK_CSS_Compound * last = &cx->compounds[cx->compound_count - 1];
  const size_t k = last->first_pseudo_element;
  if (k < last->simple_count) {
    size_t pes = 0;
    for (size_t i = k; i < last->simple_count; i++) {
      pes += last->simples[i].kind == GMARK_CSS_SIMPLE_PSEUDO_ELEMENT;
    }
    const uint16_t first = last->simples[k].pseudo;
    if (first == GMARK_CSS_SEL_PE_SLOTTED_FN) {
      f |= REC_SLOTTED | (pes > 1 ? REC_PSEUDO : 0u);
    }
    else if (first == GMARK_CSS_SEL_PE_PART_FN) {
      f |= REC_PART | (pes > 1 ? REC_PSEUDO : 0u);
    }
    else {
      f |= REC_PSEUDO;
    }
  }
  for (size_t i = 0; i < k; i++) {
    const GMARK_CSS_Simple * s = &last->simples[i];
    if (s->kind == GMARK_CSS_SIMPLE_PSEUDO_CLASS &&
        (s->pseudo == GMARK_CSS_SEL_PC_HOST || s->pseudo == GMARK_CSS_SEL_PC_HOST_FN || s->pseudo == GMARK_CSS_SEL_PC_HOST_CONTEXT_FN)) {
      f |= REC_HOST;
    }
  }
  return f;
}

/// The specificity of a `&` that stands for a list: that of an `:is()` of it, in which a selector with a pseudo-element is not valid and has none.
static GMARK_CSS_Specificity nesting_specificity(const GMARK_CSS_Selector_List * list, GMARK_CSS_Specificity outer) {
  GMARK_CSS_Specificity most = gmark_css_specificity_make(0, 0, 0);
  for (size_t i = 0; i < list->count; i++) {
    const GMARK_CSS_Complex * cx = &list->complex[i];
    const GMARK_CSS_Specificity one = gmark_css_complex_specificity(cx, outer);
    if (!cx->has_pseudo_element && !cx->fragment_ancestor && gmark_css_specificity_compare(one, most) > 0) {
      most = one;
    }
  }
  return most;
}

static GMARK_CSS_Status add_records(build * b, const frame * cur, const GMARK_CSS_Selector_List * list, GMARK_CSS_Specificity base, const css_nest * nest, uint32_t run,
    bool nested, GMARK_CSS_Span span) {
  GMARK_CSS_Sheet * s = b->sheet;
  for (size_t i = 0; i < list->count; i++) {
    const GMARK_CSS_Complex * cx = &list->complex[i];
    if (cx->never || cx->raw.data) {
      continue;
    }
    if (!account(b, sizeof(sheet_record), &span)) {
      return b->status;
    }
    void * grown = s->recs;
    if (!grow(&s->alloc, &grown, &s->caprecs, s->nrecs + 1, sizeof *s->recs)) {
      return bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
    }
    s->recs = grown;
    sheet_record * r = &s->recs[s->nrecs++];
    r->list = list;
    r->cx = (uint32_t)i;
    r->spec = gmark_css_complex_specificity(cx, base);
    r->run = run;
    r->layer = cur->layer;
    r->nest = nest;
    r->scope = cur->scope;
    r->cond = cur->cond;
    r->flags = record_flags(cx) | (nested ? REC_NESTED : 0u);
  }
  return GMARK_CSS_OK;
}

/// The declarations of a nested declarations rule, of a run directly in an `@scope`, or of a group rule inside a style rule: the parent's selector with a place of their own.
static GMARK_CSS_Status declarations_of_parent(build * b, const frame * cur, const GMARK_CSS_Declaration * d, size_t n, GMARK_CSS_Id id, GMARK_CSS_Span span) {
  if (cur->decl_ctx == 0 || n == 0) {
    return GMARK_CSS_OK;
  }
  bool made = false;
  uint32_t run = 0;
  GMARK_CSS_Status st = make_run(b, d, n, id, span, cur->priv, cur->in_private, &made, &run);
  if (st != GMARK_CSS_OK || !made) {
    return st;
  }
  if (cur->decl_ctx == 1) {
    return add_records(b, cur, cur->plist, cur->pspec, cur->pnest, run, true, span);
  }
  if (!b->amp) {
    GMARK_CSS_Selector_Options so = b->opt->selector;
    so.mode = GMARK_CSS_SELECTOR_COMPLEX_LIST;
    so.allocator = &b->sheet->alloc;
    GMARK_CSS_Selector_Result sr;
    memset(&sr, 0, sizeof sr);
    GMARK_CSS_Selector_List * l = NULL;
    st = gmark_css_selector_parse("&", 1, &so, &l, &sr);
    gmark_css_selector_result_free(&sr);
    if (st != GMARK_CSS_OK || !l) {
      return bfail(b, st != GMARK_CSS_OK ? st : GMARK_CSS_E_INTERNAL, &span, NULL, NULL);
    }
    st = keep_list(b, l, span);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    b->amp = l;
  }
  return add_records(b, cur, b->amp, gmark_css_specificity_make(0, 0, 0), NULL, run, false, span);
}

/* ---- rules ---------------------------------------------------------------------------------------------------- */

static GMARK_CSS_Status push(build * b, const frame * f, const GMARK_CSS_Span * span) {
  if (b->sp >= b->max_depth) {
    return bfail(b, GMARK_CSS_E_LIMIT_RULE_NESTING, span, "max_rule_depth", "rules are nested deeper than max_rule_depth");
  }
  b->stack[b->sp++] = *f;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status style_rule(build * b, const GMARK_CSS_Rule * rule, const frame * cur) {
  GMARK_CSS_Selector_List * list = NULL;
  GMARK_CSS_Status st = parse_selector(b, rule->prelude, rule->prelude_count, cur->relative, cur->decl_ctx == 2, rule->span, &list);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!list) {
    return diag(b, GMARK_CSS_SHEET_DIAG_INVALID_SELECTOR, rule->span, rule->id, "Selectors 4, 3.6: an invalid selector makes its rule invalid, with what is nested in it") ?
        GMARK_CSS_OK :
        b->status;
  }
  st = keep_list(b, list, rule->span);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  /* the style rule's own private property names (Functions and Mixins 1, "@private"): the declarations of the rule and of everything nested in it are read with them */
  const css_priv_scope * priv = cur->priv;
  {
    const css_priv_scope * own = NULL;
    st = css_priv_scope_make(&b->sheet->arena, &b->sheet->alloc, b->sheet->registry, rule, cur->priv, &b->priv_epoch, b->priv_serial, &b->priv_regs, &own);
    if (st != GMARK_CSS_OK) {
      return bfail(b, st, &rule->span, NULL, NULL);
    }
    if (own) {
      b->priv_serial++;
      priv = own;
    }
  }
  bool made = false;
  uint32_t run = 0;
  st = make_run(b, rule->declarations, rule->declaration_count, rule->id, rule->span, priv, false, &made, &run);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (made) {
    st = add_records(b, cur, list, cur->nspec, cur->nest, run, cur->decl_ctx == 1, rule->span);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  if (rule->rule_count == 0) {
    return GMARK_CSS_OK;
  }
  css_nest * nn = css_arena_alloc(&b->sheet->arena, sizeof *nn);
  if (!nn) {
    return bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
  }
  nn->list = list;
  nn->parent = cur->nest;
  frame f = *cur;
  f.rules = rule->rules;
  f.nrules = rule->rule_count;
  f.items = NULL;
  f.nitems = 0;
  f.pos = 0;
  f.nest = nn;
  f.nspec = nesting_specificity(list, cur->nspec);
  f.relative = true;
  f.decl_ctx = 1;
  f.plist = list;
  f.pnest = cur->nest;
  f.pspec = cur->nspec;
  f.priv = priv;
  f.in_private = false;
  return push(b, &f, &rule->span);
}

static bool conditional_name(const GMARK_CSS_String * n) {
  return css_ascii_ieq(n, "media") || css_ascii_ieq(n, "supports") || css_ascii_ieq(n, "container") || css_ascii_ieq(n, "starting-style") ||
      css_ascii_ieq(n, "document") || css_ascii_ieq(n, "-moz-document") || css_ascii_ieq(n, "when") || css_ascii_ieq(n, "else");
}

/// Whether the contents of a group rule hold anything the sheet would compile (a style rule, a declaration, a layer, a scope), looking through groups.
static bool holds_styles(build * b, const GMARK_CSS_Rule * rule, bool * oom) {
  struct item {
    const GMARK_CSS_Block_Item * it;
    size_t n, i;
  } * st = NULL;
  size_t cap = 0, sp = 0;
  bool found = false;
  void * grown = st;
  if (!grow(&b->sheet->alloc, &grown, &cap, 1, sizeof *st)) {
    *oom = true;
    return false;
  }
  st = grown;
  st[sp++] = (struct item){rule->contents, rule->content_count, 0};
  while (sp && !found && !*oom) {
    struct item * f = &st[sp - 1];
    if (f->i >= f->n) {
      sp--;
      continue;
    }
    const GMARK_CSS_Block_Item * it = &f->it[f->i++];
    if (it->kind == GMARK_CSS_ITEM_DECLARATIONS) {
      found = it->declaration_count > 0;
      continue;
    }
    const GMARK_CSS_Rule * r = it->rule;
    if (r->kind != GMARK_CSS_RULE_AT) {
      found = true;
      continue;
    }
    if (css_ascii_ieq(&r->name, "layer") || css_ascii_ieq(&r->name, "scope") || css_ascii_ieq(&r->name, "private") || css_ascii_ieq(&r->name, "apply") ||
        css_ascii_ieq(&r->name, "contents")) {
      found = true;   /* an `@apply` (or an `@contents`, which a mixin's body has) is replaced by declarations and rules: the group rule holds styles */
    }
    else if (conditional_name(&r->name) && r->content_count) {
      void * grown = st;
      if (!grow(&b->sheet->alloc, &grown, &cap, sp + 1, sizeof *st)) {
        *oom = true;
        break;
      }
      st = grown;
      st[sp++] = (struct item){r->contents, r->content_count, 0};
    }
  }
  gmark_allocator_free(&b->sheet->alloc, st);
  return found;
}

/// A rule that defines a name a document reads, or `@layer`, which orders the rules that do.
static bool defines_name(const GMARK_CSS_String * n) {
  return css_ascii_ieq(n, "keyframes") || css_ascii_ieq(n, "-webkit-keyframes") || css_ascii_ieq(n, "property") || css_ascii_ieq(n, "function") || css_ascii_ieq(n, "mixin") ||
      css_ascii_ieq(n, "counter-style") || css_ascii_ieq(n, "layer") || css_ascii_ieq(n, "font-face") || css_ascii_ieq(n, "font-feature-values") || css_ascii_ieq(n, "font-palette-values") ||
      css_ascii_ieq(n, "color-profile") || css_ascii_ieq(n, "page") || css_ascii_ieq(n, "position-try") || css_ascii_ieq(n, "view-transition") ||
      css_ascii_ieq(n, "location");
}

static bool names_group(const GMARK_CSS_String * n) {
  return conditional_name(n) || css_ascii_ieq(n, "scope");
}

/// Whether a top-level at-rule is one of those, or a group rule that holds one at any depth.
static bool names_something(build * b, const GMARK_CSS_Rule * rule, bool * oom) {
  *oom = false;
  if (defines_name(&rule->name)) {
    return true;
  }
  if (!names_group(&rule->name) || !rule->content_count) {
    return false;
  }
  struct item {
    const GMARK_CSS_Block_Item * it;
    size_t n, i;
  } * st = NULL;
  size_t sp = 0, cap = 0;
  bool found = false;
  void * first = NULL;
  if (!grow(&b->sheet->alloc, &first, &cap, 1, sizeof *st)) {
    *oom = true;
    return false;
  }
  st = first;
  st[sp++] = (struct item){rule->contents, rule->content_count, 0};
  while (sp && !found && !*oom) {
    struct item * f = &st[sp - 1];
    if (f->i >= f->n) {
      sp--;
      continue;
    }
    const GMARK_CSS_Block_Item * it = &f->it[f->i++];
    if (it->kind == GMARK_CSS_ITEM_DECLARATIONS || it->rule->kind != GMARK_CSS_RULE_AT) {
      continue;
    }
    const GMARK_CSS_Rule * r = it->rule;
    if (defines_name(&r->name)) {
      found = true;
    }
    else if (names_group(&r->name) && r->content_count) {
      void * grown = st;
      if (!grow(&b->sheet->alloc, &grown, &cap, sp + 1, sizeof *st)) {
        *oom = true;
        break;
      }
      st = grown;
      st[sp++] = (struct item){r->contents, r->content_count, 0};
    }
  }
  gmark_allocator_free(&b->sheet->alloc, st);
  return found;
}

/// Keep a top-level rule for the readers of name-defining at-rules, with the tree that holds it. The bytes of a tree that is kept count against `max_compiled_bytes`, once for the rules
/// of it that stand together.
static GMARK_CSS_Status keep_named(build * b, const GMARK_CSS_Tree * tree, const GMARK_CSS_Rule * rule, bool chained, bool else_next) {
  /* every rule of a conditional rule chain with an @else is kept, whether or not it holds a name: which of the others are read depends on it. An @else of no chain is invalid and is not */
  const int part = css_chain_part(rule);
  if (part == 2 && !chained) {
    return GMARK_CSS_OK;
  }
  bool oom = false;
  if (part != 2 && !(part && else_next) && !names_something(b, rule, &oom)) {
    return oom ? bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL) : GMARK_CSS_OK;
  }
  GMARK_CSS_Sheet * s = b->sheet;
  const bool another = !s->nnamed || s->named[s->nnamed - 1].tree != tree;
  if (!account(b, sizeof *s->named + (another ? gmark_css_tree_bytes(tree) : 0), &rule->span)) {
    return b->status;
  }
  void * grown = s->named;
  if (!grow(&s->alloc, &grown, &s->capnamed, s->nnamed + 1, sizeof *s->named)) {
    return bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
  }
  s->named = grown;
  s->named[s->nnamed].tree = gmark_css_tree_retain(tree);
  if (!s->named[s->nnamed].tree) {
    return bfail(b, GMARK_CSS_E_INVALID, &rule->span, NULL, "a tree that no parse made");
  }
  s->named[s->nnamed].rule = rule;
  s->nnamed++;
  return GMARK_CSS_OK;
}

/// Some selector of the list ends in a pseudo-element. A scope's root and limit are elements, not pseudo-elements, so the prelude is invalid and the rule is dropped (the browsers do the same).
static bool list_ends_in_pseudo_element(const GMARK_CSS_Selector_List * l) {
  for (size_t i = 0; l && i < l->count; i++) {
    const GMARK_CSS_Complex * cx = &l->complex[i];
    for (size_t j = 0; j < cx->compound_count; j++) {
      if (cx->compounds[j].first_pseudo_element < cx->compounds[j].simple_count) {
        return true;
      }
    }
  }
  return false;
}

/// Read `(<start>)? to (<end>)?` (an `@scope` prelude, or what `scope()` of an `@import` holds in parentheses). `bad`: it is not valid. The lists are not yet kept.
GMARK_CSS_Status css_sheet_scope_boundaries(const GMARK_Allocator * alloc, const GMARK_CSS_Selector_Options * options, const GMARK_CSS_Namespace_Map * map, const GMARK_CSS_Component_Value * p,
    size_t n, bool relative, bool in_scope, GMARK_CSS_Selector_List ** start_out, GMARK_CSS_Selector_List ** end_out, bool * bad_out) {
  size_t i = 0;
  const GMARK_CSS_Component_Value * sv = NULL;
  size_t sn = 0;
  const GMARK_CSS_Component_Value * ev = NULL;
  size_t en = 0;
  bool has_start = false, has_end = false, bad = false;
  *start_out = NULL;
  *end_out = NULL;
  while (i < n && is_ws(&p[i])) {
    i++;
  }
  if (i < n && p[i].kind == GMARK_CSS_VALUE_BLOCK && p[i].type == GMARK_CSS_TOKEN_OPEN_PAREN) {
    has_start = true;
    sv = p[i].children;
    sn = p[i].child_count;
    i++;
    while (i < n && is_ws(&p[i])) {
      i++;
    }
  }
  if (i < n) {
    if (p[i].kind == GMARK_CSS_VALUE_TOKEN && p[i].type == GMARK_CSS_TOKEN_IDENT && css_ascii_ieq(&p[i].value, "to")) {
      i++;
      while (i < n && is_ws(&p[i])) {
        i++;
      }
      if (i < n && p[i].kind == GMARK_CSS_VALUE_BLOCK && p[i].type == GMARK_CSS_TOKEN_OPEN_PAREN) {
        has_end = true;
        ev = p[i].children;
        en = p[i].child_count;
        i++;
        while (i < n && is_ws(&p[i])) {
          i++;
        }
      }
      else {
        bad = true;
      }
    }
    else {
      bad = true;
    }
  }
  if (i < n) {
    bad = true;
  }
  GMARK_CSS_Selector_List *start = NULL, *end = NULL;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  if (!bad && has_start) {
    st = css_sheet_selector_prelude(alloc, options, map, sv, sn, relative, in_scope, &start); // inside a rule or another @scope the roots are inside what that is (the implied `&`)
    if (st != GMARK_CSS_OK) {
      return st;
    }
    bad = start == NULL || list_ends_in_pseudo_element(start);
  }
  if (!bad && has_end) {
    st = css_sheet_selector_prelude(alloc, options, map, ev, en, true, true, &end);
    if (st != GMARK_CSS_OK) {
      gmark_css_selector_list_free(start);
      return st;
    }
    bad = end == NULL || list_ends_in_pseudo_element(end);
  }
  if (bad) {
    gmark_css_selector_list_free(start);
    gmark_css_selector_list_free(end);
    start = end = NULL;
  }
  *start_out = start;
  *end_out = end;
  *bad_out = bad;
  return GMARK_CSS_OK;
}

/// The same for the build: the namespaces are the sheet's, and a failure is the build's.
static GMARK_CSS_Status read_scope_boundaries(build * b, const GMARK_CSS_Component_Value * p, size_t n, bool relative, bool in_scope, GMARK_CSS_Span span,
    GMARK_CSS_Selector_List ** start_out, GMARK_CSS_Selector_List ** end_out, bool * bad_out) {
  GMARK_CSS_Sheet * s = b->sheet;
  GMARK_CSS_Namespace_Map map;
  map.entries = s->ns;
  map.count = s->nns;
  map.default_uri = s->default_ns;
  const GMARK_CSS_Status st = css_sheet_scope_boundaries(&s->alloc, &b->opt->selector, &map, p, n, relative, in_scope, start_out, end_out, bad_out);
  if (st != GMARK_CSS_OK) {
    return bfail(b, st, &span, NULL, NULL);
  }
  return GMARK_CSS_OK;
}

/// Serials of scopes. Zero is a valid initial value of an atomic.
static GCU_Atomic_Size scope_counter;

/// Keep a scope's lists and make the scope.
static GMARK_CSS_Status make_scope(build * b, GMARK_CSS_Selector_List * start, GMARK_CSS_Selector_List * end, const css_nest * outer_nest, const sheet_scope * parent,
    GMARK_CSS_Span span, sheet_scope ** out) {
  GMARK_CSS_Status st;
  if (start && (st = keep_list(b, start, span)) != GMARK_CSS_OK) {
    gmark_css_selector_list_free(end);
    return st;
  }
  if (end && (st = keep_list(b, end, span)) != GMARK_CSS_OK) {
    return st;
  }
  sheet_scope * sc = css_arena_alloc(&b->sheet->arena, sizeof *sc);
  if (!sc) {
    return bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
  }
  sc->start = start;
  sc->end = end;
  sc->outer_nest = outer_nest;
  sc->parent = parent;
  sc->depth = parent ? parent->depth + 1 : 1;
  sc->serial = (uint32_t)gcu_atomic_size_fetch_add(&scope_counter, 1);
  *out = sc;
  return GMARK_CSS_OK;
}

/// `@scope (<start>)? to (<end>)?`.
static GMARK_CSS_Status scope_rule(build * b, const GMARK_CSS_Rule * rule, const frame * cur) {
  if (cur->scope && cur->scope->depth >= MAX_SCOPE_DEPTH) {
    return bfail(b, GMARK_CSS_E_LIMIT_RULE_NESTING, &rule->span, "max_scope_depth", "@scope rules are nested deeper than 8");
  }
  GMARK_CSS_Selector_List *start = NULL, *end = NULL;
  bool bad = false;
  GMARK_CSS_Status st = read_scope_boundaries(b, rule->prelude, rule->prelude_count, cur->relative, cur->decl_ctx == 2, rule->span, &start, &end, &bad);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (bad) {
    return diag(b, GMARK_CSS_SHEET_DIAG_INVALID_RULE, rule->span, rule->id, "CSS Cascading 6, 2.1: the prelude of @scope is not valid: the rule is dropped") ? GMARK_CSS_OK : b->status;
  }
  sheet_scope * sc = NULL;
  st = make_scope(b, start, end, cur->nest, cur->scope, rule->span, &sc);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  frame f = *cur;
  f.rules = NULL;
  f.nrules = 0;
  f.items = rule->contents;
  f.nitems = rule->content_count;
  f.pos = 0;
  f.scope = sc;
  f.nest = NULL;
  f.nspec = gmark_css_specificity_make(0, 0, 0);
  f.relative = true;
  f.decl_ctx = 2;
  f.plist = NULL;
  f.pnest = NULL;
  f.pspec = f.nspec;
  return push(b, &f, &rule->span);
}

/* ---- condition nodes -------------------------------------------------------------------------------------------- */

static GMARK_CSS_Status new_cond(build * b, sheet_cond_kind kind, uint32_t parent, uint32_t prev, GMARK_CSS_Span span, uint32_t * id) {
  GMARK_CSS_Sheet * s = b->sheet;
  const size_t cap = b->opt->max_conditions ? b->opt->max_conditions : DEF_CONDITIONS;
  if (s->nconds >= cap) {
    return bfail(b, GMARK_CSS_E_LIMIT_CONDITIONS, &span, "max_conditions", "the sheet has more condition nodes than max_conditions");
  }
  if (!account(b, sizeof(sheet_cond), &span)) {
    return b->status;
  }
  void * grown = s->conds;
  if (!grow(&s->alloc, &grown, &s->capconds, s->nconds + 1, sizeof *s->conds)) {
    return bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
  }
  s->conds = grown;
  sheet_cond * c = &s->conds[s->nconds];
  memset(c, 0, sizeof *c);
  c->kind = (uint8_t)kind;
  c->parent = parent;
  c->prev = prev;
  c->span = b->attrib ? b->attrib->span : span;
  if (parent) {
    c->flags = (uint8_t)(s->conds[parent - 1].flags & (SCF_STARTING | SCF_ELEMENT));
  }
  if (kind == SCK_STARTING_STYLE) {
    c->flags |= SCF_STARTING;
  }
  if (kind == SCK_CONTAINER) {
    c->flags |= SCF_ELEMENT;
  }
  s->nconds++;
  *id = (uint32_t)s->nconds;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Media_Options condition_options(build * b) {
  GMARK_CSS_Media_Options mo = b->opt->condition;
  mo.allocator = &b->sheet->alloc;
  if (!mo.parse.allocator) {
    mo.parse.allocator = &b->sheet->alloc;
  }
  return mo;
}

/// Parse the prelude of a conditional group rule into a new node under `cur`. A condition that cannot be read is a node that never applies, with a diagnostic.
static GMARK_CSS_Status condition_of(build * b, const GMARK_CSS_Rule * rule, const frame * cur, uint32_t * id) {
  const GMARK_CSS_String * nm = &rule->name;
  GMARK_CSS_Media_Options mo = condition_options(b);
  const GMARK_CSS_Namespace_Map map = {b->sheet->ns, b->sheet->nns, b->sheet->default_ns};
  GMARK_CSS_Media_Result mr;
  memset(&mr, 0, sizeof mr);
  mo.namespaces = &map;
  GMARK_CSS_Media_List * list = NULL;
  sheet_cond_kind kind = SCK_NEVER;
  uint8_t flags = 0;
  uint32_t prev = 0;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  const char * invalid = NULL;
  bool bare = false;
  if (css_ascii_ieq(nm, "media")) {
    kind = SCK_MEDIA;
    st = gmark_css_media_list_parse_values(rule->prelude, rule->prelude_count, &mo, &list, &mr);
  }
  else if (css_ascii_ieq(nm, "supports")) {
    kind = SCK_SUPPORTS;
    st = gmark_css_supports_parse_values(rule->prelude, rule->prelude_count, false, &mo, &list, &mr);
    invalid = "Conditional 3, 6.1: a @supports condition that does not match the grammar makes the rule never apply";
  }
  else if (css_ascii_ieq(nm, "container")) {
    kind = SCK_CONTAINER;
    st = gmark_css_container_parse_values(rule->prelude, rule->prelude_count, &mo, &list, &mr);
    invalid = "Conditional 5, 5.4: a container condition that does not match the grammar makes the rule invalid";
  }
  else if (css_ascii_ieq(nm, "when") || css_ascii_ieq(nm, "else")) {
    kind = SCK_WHEN;
    bool only_ws = true;
    for (size_t i = 0; i < rule->prelude_count; i++) {
      only_ws = only_ws && is_ws(&rule->prelude[i]);
    }
    if (css_ascii_ieq(nm, "else")) {
      flags |= SCF_ELSE;
      bare = only_ws;
    }
    if (!bare) {
      st = gmark_css_when_parse_values(rule->prelude, rule->prelude_count, &mo, &list, &mr);
      invalid = "Conditional 5, 3: a boolean condition that does not match the grammar makes the rule never apply";
    }
  }
  else if (css_ascii_ieq(nm, "starting-style")) {
    kind = SCK_STARTING_STYLE;
    for (size_t i = 0; i < rule->prelude_count; i++) {
      if (!is_ws(&rule->prelude[i])) {
        kind = SCK_NEVER;
        invalid = "Transitions 2, 3: @starting-style has no prelude";
      }
    }
  }
  else {
    invalid = "@document is not a rule any browser applies";
  }
  if (st != GMARK_CSS_OK) {
    const GMARK_CSS_Span failed_at = mr.failure;
    gmark_css_media_result_free(&mr);
    return bfail(b, st, &failed_at, NULL, NULL);
  }
  if (list && kind != SCK_MEDIA && mr.replaced > 0 && kind != SCK_WHEN) {
    /* a supports condition or a container query that is not valid: the rule never applies */
    gmark_css_media_list_free(list);
    list = NULL;
    kind = SCK_NEVER;
  }
  const bool report = mr.replaced > 0 || kind == SCK_NEVER;
  gmark_css_media_result_free(&mr);
  if (kind == SCK_NEVER && list) {
    gmark_css_media_list_free(list);
    list = NULL;
  }
  if (report && !diag(b, GMARK_CSS_SHEET_DIAG_INVALID_RULE, rule->span, rule->id,
          invalid ? invalid : "Media Queries 4, 3.2: an invalid media query is replaced by `not all`")) {
    gmark_css_media_list_free(list);
    return b->status;
  }
  if (kind == SCK_WHEN) {
    /* the chain: an @else joins the conditional group rule or @else right before it */
    if (flags & SCF_ELSE) {
      if (!cur->chain) {
        gmark_css_media_list_free(list);
        b->chain_out = 0;
        return diag(b, GMARK_CSS_SHEET_DIAG_INVALID_RULE, rule->span, rule->id, "Conditional 5, 4: an @else that is not part of a conditional rule chain is invalid") ? GMARK_CSS_OK : b->status;
      }
      prev = cur->chain;
    }
  }
  GMARK_CSS_Status ns = new_cond(b, kind, cur->cond, prev, rule->span, id);
  if (ns != GMARK_CSS_OK) {
    gmark_css_media_list_free(list);
    return ns;
  }
  sheet_cond * c = &b->sheet->conds[*id - 1];
  c->flags |= flags;
  c->list = list;
  if (prev) {
    const sheet_cond * before = &b->sheet->conds[prev - 1];
    c->unless = before->kind == SCK_CONTAINER ? prev : before->unless;
    if (c->unless) {
      c->flags |= SCF_ELEMENT;
    }
  }
  if (css_chain_part(rule)) {
    b->chain_out = *id;   /* a rule whose condition is not valid is a rule of its chain that never holds */
  }
  return GMARK_CSS_OK;
}

/// Note the layer occurrences a rule made as events under a condition node: the index declares the layer where the node's chain holds.
static GMARK_CSS_Status add_event(build * b, uint8_t kind, uint32_t node, uint32_t import, uint32_t cond);

static GMARK_CSS_Status emit_declarations(build * b, const GMARK_CSS_Rule * rule, uint32_t cond) {
  const uint32_t n = b->decl_count[rule->id];
  for (uint32_t i = 0; i < n; i++) {
    const uint32_t no = sheet_layer_no(b->sheet, b->decl_layers[b->decl_first[rule->id] + i]);
    const GMARK_CSS_Status st = add_event(b, 0, no, 0, cond);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  return GMARK_CSS_OK;
}


/* ---- mixins ------------------------------------------------------------------------------------------------------------ */

/// The `active` callback of a set made without conditions: no condition holds. The walk does not ask about `@container`, `@scope` or `@starting-style`, which constrain no name-defining rule.
static bool unconditional_only(void * user, const GMARK_CSS_Rule * rule) {
  (void)user;
  (void)rule;
  return false;
}

/// The set of mixins `@apply` finds, asked for at the first `@apply` (css_sheet.h): the caller's, or one made of the sheet's own rules.
static GMARK_CSS_Status mixin_set(build * b, const GMARK_CSS_Function_Set ** out) {
  if (!b->mixins_asked) {
    b->mixins_asked = true;
    if (b->opt->mixins) {
      GMARK_CSS_Status st = GMARK_CSS_OK;
      b->mixins = b->opt->mixins(b->opt->mixins_user, &st);
      if (st != GMARK_CSS_OK) {
        b->mixins = NULL;
        return bfail(b, st, NULL, NULL, "the source of mixins failed");
      }
    }
    else {
      GMARK_CSS_Function_Options fo = gmark_css_function_options_default();
      fo.allocator = &b->sheet->alloc;
      fo.mixins = true;
      fo.no_functions = true;
      fo.active = unconditional_only;   /* no condition is evaluated here; without a callback an `@layer` in a conditional group rule stopped the compile */
      fo.max_rule_depth = b->max_depth;
      GMARK_CSS_Status st = gmark_css_function_set_new(b->sheet->registry, &fo, &b->own_mixins);
      for (size_t i = 0; st == GMARK_CSS_OK && b->sources && i < b->nsources; i++) {
        st = gmark_css_function_collect_rules(b->own_mixins, &b->sources[i].rule, 1, NULL);
      }
      if (st == GMARK_CSS_OK && b->tree && !b->sources) {
        st = gmark_css_function_collect(b->own_mixins, b->tree, NULL);
      }
      if (st != GMARK_CSS_OK) {
        return bfail(b, st == GMARK_CSS_E_LIMIT_DEPTH ? GMARK_CSS_E_LIMIT_RULE_NESTING : st, NULL, NULL, "the @mixin rules of the sheet could not be read");
      }
      b->mixins = b->own_mixins;
    }
  }
  *out = b->mixins;
  return GMARK_CSS_OK;
}

/// One declaration `name: text` made by the compile itself (a mixin's parameter), in a run of the style rule's own place: parsed as any declaration is, and said to be the `@apply`'s.
static GMARK_CSS_Status synthetic_declaration(build * b, const frame * cur, const GMARK_CSS_Rule * who, const char * name, size_t name_len, const char * text, size_t text_len) {
  const GMARK_Allocator * a = &b->sheet->alloc;
  const size_t total = name_len + 1 + text_len;
  char * line = gmark_allocator_malloc((GMARK_Allocator *)a, total + 1);
  if (!line) {
    return bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
  }
  memcpy(line, name, name_len);
  line[name_len] = ':';
  if (text_len) {
    memcpy(line + name_len + 1, text, text_len);
  }
  line[total] = '\0';
  GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
  po.allocator = a;
  po.count_errors_only = true;
  GMARK_CSS_Tree * tree = NULL;
  GMARK_CSS_Status st = gmark_css_parse_declaration(line, total, &po, &tree, NULL);
  gmark_allocator_free((GMARK_Allocator *)a, line);
  if (st != GMARK_CSS_OK) {
    return bfail(b, st, &who->span, NULL, NULL);
  }
  if (tree->declaration_count != 1) {
    gmark_css_tree_free(tree);
    return GMARK_CSS_OK;   /* an argument that is not a declaration value: nothing is declared (the value is "not valid", as a declaration with such a value is dropped) */
  }
  const GMARK_CSS_Rule * saved = b->attrib;
  b->attrib = who;
  bool made = false;
  uint32_t run = 0;
  st = make_run(b, tree->declarations, 1, who->id, who->span, NULL, false, &made, &run);
  if (st == GMARK_CSS_OK && made) {
    st = add_records(b, cur, cur->plist, cur->pspec, cur->pnest, run, true, who->span);
  }
  b->attrib = saved;
  gmark_css_tree_free(tree);
  return st;
}

/// `@apply`: "applies a mixin, causing it to substitute into the rule in place of the @apply rule itself" (CSS Functions and Mixins 1, "The @apply Rule").
static GMARK_CSS_Status apply_rule(build * b, const GMARK_CSS_Rule * rule, const frame * cur) {
  if (cur->decl_ctx != 1) {
    return GMARK_CSS_OK;   /* "The @apply rule is only valid in the body of a style rule or nested group rule: using it in any other context causes it to be invalid and ignored" */
  }
  GMARK_CSS_Sheet * s = b->sheet;
  css_apply_prelude ap;
  bool valid = false;
  GMARK_CSS_Status st = css_apply_prelude_read(&s->alloc, rule, &ap, &valid);
  if (st != GMARK_CSS_OK) {
    return bfail(b, st, &rule->span, NULL, NULL);
  }
  if (!valid) {
    return GMARK_CSS_OK;   /* the prelude is not `<dashed-ident> | <dashed-function>`: the rule is invalid */
  }
  s->uses_mixins = true;
  const GMARK_CSS_Function_Set * set = NULL;
  st = mixin_set(b, &set);
  if (st != GMARK_CSS_OK) {
    css_apply_prelude_free(&s->alloc, &ap);
    return st;
  }
  const css_fn_def * def = css_mixin_set_find(set, ap.name.data, ap.name.length, css_function_set_home(set), NULL);
  /* "If no such mixin exists, the @apply does nothing", and "if more arguments are passed than the length of the mixin's argument list, the @apply application does nothing" */
  bool does = def != NULL && ap.nargs <= def->nparams;
  for (const mixin_inst * i = cur->inst; does && i; i = i->outer) {
    does = i->def != def;   /* a mixin applied inside its own body (or inside what it applies): a cycle, which does nothing */
  }
  if (!does) {
    css_apply_prelude_free(&s->alloc, &ap);
    return GMARK_CSS_OK;
  }
  const size_t depth = (cur->inst ? cur->inst->depth : 0) + 1;
  const size_t max_depth = b->opt->max_mixin_depth ? (b->opt->max_mixin_depth > MAX_MIXIN_DEPTH ? MAX_MIXIN_DEPTH : b->opt->max_mixin_depth) : DEF_MIXIN_DEPTH;
  const size_t max_exp = b->opt->max_mixin_expansions ? b->opt->max_mixin_expansions : DEF_MIXIN_EXPANSIONS;
  if (depth > max_depth) {
    css_apply_prelude_free(&s->alloc, &ap);
    return bfail(b, GMARK_CSS_E_LIMIT_RULE_NESTING, &rule->span, "max_mixin_depth", "mixins are applied inside one another deeper than max_mixin_depth");
  }
  if (b->expansions >= max_exp) {
    css_apply_prelude_free(&s->alloc, &ap);
    return bfail(b, GMARK_CSS_E_LIMIT_WORK, &rule->span, "max_mixin_expansions", "the sheet applies mixins more often than max_mixin_expansions");
  }
  b->expansions++;
  if (!account(b, sizeof(mixin_inst) + 64 * (def->nparams + 1), &rule->span)) {
    css_apply_prelude_free(&s->alloc, &ap);
    return b->status;
  }
  /* what this application is said to be: the `@apply` of the sheet's own tree it comes from */
  const GMARK_CSS_Rule * who = cur->inst ? cur->inst->apply : rule;
  mixin_inst * inst = css_arena_alloc(&s->arena, sizeof *inst);
  if (!inst) {
    css_apply_prelude_free(&s->alloc, &ap);
    return bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
  }
  inst->outer = cur->inst;
  inst->def = def;
  inst->apply = who;
  inst->has_cont = rule->has_block;
  inst->cont = rule->has_block ? rule->contents : NULL;
  inst->ncont = rule->has_block ? rule->content_count : 0;
  inst->outer_priv = cur->priv;
  inst->depth = depth;
  /* "A mixin's parameters define private properties in the mixin body", and the private properties of the body: one scope, below the scope of the rule the mixin is substituted into */
  const css_priv_scope * scope = cur->priv;
  {
    const css_priv_scope * own = NULL;
    st = css_priv_scope_make_mixin(&s->arena, &s->alloc, s->registry, def, cur->priv, &b->priv_epoch, b->priv_serial, &b->priv_regs, &own);
    if (st != GMARK_CSS_OK) {
      css_apply_prelude_free(&s->alloc, &ap);
      return bfail(b, st, &rule->span, NULL, NULL);
    }
    if (own) {
      b->priv_serial++;
      scope = own;
    }
  }
  /* the parameters: each takes the argument it was passed (written in the scope of the `@apply`), or its default (written in the mixin's scope), and a typed one is registered with its type
     ("a custom property registration with that name, a syntax of the parameter type, an inherit flag of true, and no initial value"), so that its value is computed where it is declared */
  for (size_t i = 0; i < def->nparams && st == GMARK_CSS_OK; i++) {
    const css_fn_param * p = &def->params[i];
    const css_priv_scope * own_scope = scope != cur->priv ? scope : NULL;
    if (!own_scope) {
      break;   /* a mixin with parameters always has a scope: nothing to declare otherwise */
    }
    size_t hidden_len = 0;
    char * hidden = css_priv_name(&s->arena, own_scope, p->name, p->name_len, &hidden_len);
    if (!hidden) {
      st = bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
      break;
    }
    const char * text = NULL;
    size_t text_len = 0;
    char * owned = NULL;
    char * rewritten = NULL;
    if (i < ap.nargs) {
      GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
      so.allocator = &s->alloc;
      size_t len = 0;
      if (ap.args[i].count) {
        st = gmark_css_serialize_values_buffer(ap.args[i].values, ap.args[i].count, &so, &owned, &len);
        if (st == GMARK_CSS_E_WRITE) {
          st = GMARK_CSS_E_OOM;
        }
        if (st != GMARK_CSS_OK) {
          bfail(b, st, &rule->span, NULL, NULL);
          break;
        }
      }
      text = owned ? owned : "";
      text_len = len;
      st = css_priv_rewrite_text(&s->alloc, cur->priv, text, text_len, &rewritten, &len);
      if (st == GMARK_CSS_OK && rewritten) {
        text = rewritten;
        text_len = len;
      }
    }
    else if (p->has_default) {
      text = p->default_text;
      text_len = p->default_len;
      size_t len = 0;
      st = css_priv_rewrite_text(&s->alloc, scope, text, text_len, &rewritten, &len);
      if (st == GMARK_CSS_OK && rewritten) {
        text = rewritten;
        text_len = len;
      }
    }
    else {
      continue;   /* no argument and no default: the property has no value, and `var()` of it falls back */
    }
    if (st == GMARK_CSS_OK) {
      st = synthetic_declaration(b, cur, who, hidden, hidden_len, text, text_len);
    }
    else {
      bfail(b, st, &rule->span, NULL, NULL);
    }
    gmark_allocator_free(&s->alloc, rewritten);
    gmark_allocator_free(&s->alloc, owned);
    if (st == GMARK_CSS_OK) {
      const char * type = NULL;
      size_t type_len = 0;
      bool wrapped = false, universal = false;
      if (css_fn_param_css_type(p, &type, &type_len, &wrapped, &universal) && !universal) {
        css_priv_reg r;
        memset(&r, 0, sizeof r);
        r.name = hidden;
        r.name_len = hidden_len;
        r.syntax = css_arena_strdup(&s->arena, p->type->text, p->type->len);
        r.syntax_len = p->type->len;
        r.has_syntax = true;
        r.inherits = true;
        void * grown = b->priv_regs.v;
        if (!r.syntax || !grow(&s->alloc, &grown, &b->priv_regs.cap, b->priv_regs.n + 1, sizeof *b->priv_regs.v)) {
          st = bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
        }
        else {
          b->priv_regs.v = grown;
          b->priv_regs.v[b->priv_regs.n++] = r;
        }
      }
    }
  }
  css_apply_prelude_free(&s->alloc, &ap);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  frame f = *cur;
  f.rules = NULL;
  f.nrules = 0;
  f.items = def->rule->contents;
  f.nitems = def->rule->content_count;
  f.pos = 0;
  f.chain = 0;
  f.priv = scope;
  f.inst = inst;
  f.decls_only = false;
  return push(b, &f, &rule->span);
}

/// `@contents`: "If the @apply rule invoking the mixin passed a contents block, the @contents is replaced with the contents block, treating it as a nested declarations rule. Otherwise [...] the
/// @contents rule is replaced with its fallback block". "Outside of a mixin body, the @contents rule is invalid and ignored."
static GMARK_CSS_Status contents_rule(build * b, const GMARK_CSS_Rule * rule, const frame * cur) {
  if (!cur->inst || cur->decl_ctx != 1) {
    return GMARK_CSS_OK;
  }
  frame f = *cur;
  f.rules = NULL;
  f.nrules = 0;
  f.pos = 0;
  f.chain = 0;
  f.decls_only = true;
  if (cur->inst->has_cont) {
    /* the block is the invoker's: it is read in the scope of the `@apply` and inside the application the `@apply` was in */
    f.items = cur->inst->cont;
    f.nitems = cur->inst->ncont;
    f.priv = cur->inst->outer_priv;
    f.inst = cur->inst->outer;
  }
  else {
    if (!rule->has_block) {
      return GMARK_CSS_OK;   /* the statement form: "behaves identically to passing an empty block" */
    }
    f.items = rule->contents;
    f.nitems = rule->content_count;
  }
  if (f.nitems == 0) {
    return GMARK_CSS_OK;
  }
  return push(b, &f, &rule->span);
}

/// One rule that is not an import, a namespace or a charset.
static GMARK_CSS_Status visit(build * b, const GMARK_CSS_Rule * rule, const frame * cur) {
  b->chain_out = 0;
  if (cur->in_private && !(rule->kind == GMARK_CSS_RULE_AT && conditional_name(&rule->name))) {
    /* "A @private rule can only contain custom properties, nested group rules [...] and @property rules": the properties are the declarations of the runs (and the `@property` rules were read
       with the style rule's names); a rule of any other kind is invalid and ignored, and does not make the @private rule invalid */
    return GMARK_CSS_OK;
  }
  if (rule->kind == GMARK_CSS_RULE_QUALIFIED) {
    return style_rule(b, rule, cur);
  }
  if (rule->kind == GMARK_CSS_RULE_NESTED_DECLARATIONS) {
    return declarations_of_parent(b, cur, rule->declarations, rule->declaration_count, rule->id, rule->span);
  }
  if (css_ascii_ieq(&rule->name, "apply")) {
    return apply_rule(b, rule, cur);
  }
  if (css_ascii_ieq(&rule->name, "contents")) {
    return contents_rule(b, rule, cur);
  }
  if (cur->inst && css_ascii_ieq(&rule->name, "layer")) {
    /* "@layer is not valid within a mixin body. The contents of any @layer within a mixin body are dropped when the mixin is applied." */
    return GMARK_CSS_OK;
  }
  if (css_ascii_ieq(&rule->name, "layer")) {
    GMARK_CSS_Status st = emit_declarations(b, rule, cur->cond);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    if (!rule->has_block) {
      return GMARK_CSS_OK;
    }
    const uint32_t l = sheet_layer_no(b->sheet, b->layer_of[rule->id]);
    if (!l || !b->layer_of[rule->id]) {
      return GMARK_CSS_OK; // not a valid @layer block: nothing was declared
    }
    frame f = *cur;
    f.rules = NULL;
    f.nrules = 0;
    f.items = rule->contents;
    f.nitems = rule->content_count;
    f.pos = 0;
    f.layer = l;
    return push(b, &f, &rule->span);
  }
  if (css_ascii_ieq(&rule->name, "scope")) {
    if (!rule->has_block) {
      return GMARK_CSS_OK;
    }
    return scope_rule(b, rule, cur);
  }
  if (css_ascii_ieq(&rule->name, "private")) {
    /* "The @private rule is only valid nested as a child of a style rule or a nested group rule": its custom properties are declarations of the style rule, in their place among its others */
    if (!rule->has_block || rule->content_count == 0 || cur->decl_ctx != 1) {
      return GMARK_CSS_OK;
    }
    frame f = *cur;
    f.rules = NULL;
    f.nrules = 0;
    f.items = rule->contents;
    f.nitems = rule->content_count;
    f.pos = 0;
    f.chain = 0;
    f.in_private = true;
    return push(b, &f, &rule->span);
  }
  if (conditional_name(&rule->name)) {
    const bool chained = css_ascii_ieq(&rule->name, "when") || css_ascii_ieq(&rule->name, "else");
    if (!rule->has_block) {
      return GMARK_CSS_OK;
    }
    if (!chained && !b->else_next) {
      if (rule->content_count == 0) {
        return GMARK_CSS_OK;
      }
      bool oom = false;
      const bool holds = holds_styles(b, rule, &oom);
      if (oom) {
        return bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
      }
      if (!holds) {
        return GMARK_CSS_OK; // nothing in it is the cascade's: no node
      }
    }
    uint32_t id = 0;
    const GMARK_CSS_Status st = condition_of(b, rule, cur, &id);
    if (st != GMARK_CSS_OK || !id) {
      return st;
    }
    frame f = *cur;
    f.rules = NULL;
    f.nrules = 0;
    f.items = rule->contents;
    f.nitems = rule->content_count;
    f.pos = 0;
    f.cond = id;
    f.chain = 0;
    return push(b, &f, &rule->span);
  }
  return GMARK_CSS_OK; // @font-face, @keyframes, @page, @property, ...: not the cascade's rules here
}

/* ---- layers and the top level ----------------------------------------------------------------------------------- */

static GMARK_CSS_Status add_event(build * b, uint8_t kind, uint32_t node, uint32_t import, uint32_t cond) {
  GMARK_CSS_Sheet * s = b->sheet;
  void * grown = s->events;
  if (!grow(&s->alloc, &grown, &s->capevents, s->nevents + 1, sizeof *s->events)) {
    return bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
  }
  s->events = grown;
  s->events[s->nevents++] = (sheet_event){kind, node, import, cond};
  return GMARK_CSS_OK;
}

/// Declare, in the sheet's own registry, the layers one top-level rule declares (with every conditional rule taken as true: the index decides where each applies), and note which
/// rule made which layer occurrence.
static GMARK_CSS_Status layers_of(build * b, const GMARK_CSS_Rule * rule) {
  GMARK_CSS_Tree t;
  memset(&t, 0, sizeof t);
  t.kind = GMARK_CSS_TREE_STYLESHEET_CONTENTS;
  t.rules = rule;
  t.rule_count = 1;
  t.node_count = b->tree->node_count;
  GMARK_CSS_Layer_Collect_Options lo;
  memset(&lo, 0, sizeof lo);
  lo.user = b;
  lo.active = always_active;
  lo.on_layer = layer_thunk;
  lo.on_declare = declare_thunk;
  lo.max_rule_depth = b->max_depth;
  GMARK_CSS_Layer_Result lr;
  memset(&lr, 0, sizeof lr);
  const GMARK_CSS_Status st = css_layer_collect_part(b->sheet->layers, GMARK_CSS_ORIGIN_AUTHOR, GMARK_CSS_LAYER_NONE, &t, &lo, NULL, true, &lr);
  if (b->status != GMARK_CSS_OK) {
    return b->status;
  }
  if (st != GMARK_CSS_OK) {
    return bfail(b, st == GMARK_CSS_E_LIMIT_DEPTH ? GMARK_CSS_E_LIMIT_RULE_NESTING : st, &lr.span, lr.name[0] ? lr.name : NULL, lr.detail);
  }
  const size_t now = gmark_css_layer_count(b->sheet->layers, GMARK_CSS_ORIGIN_AUTHOR);
  if (b->sheet->first_id == 0 && now > 0) {
    GMARK_CSS_Layer_Info info;
    for (uint32_t id = 1; id <= 64 && b->sheet->first_id == 0; id++) {
      if (gmark_css_layer_info(b->sheet->layers, id, &info)) {
        b->sheet->first_id = id;
      }
    }
    if (b->sheet->first_id == 0) {
      return bfail(b, GMARK_CSS_E_INTERNAL, NULL, NULL, "the first layer of the registry was not found");
    }
  }
  b->layer_count = now;
  return GMARK_CSS_OK;
}

/// The text of component values, for a request.
static GMARK_CSS_Status text_of(build * b, const GMARK_CSS_Component_Value * v, size_t n, char ** out, size_t * len) {
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.allocator = &b->sheet->alloc;
  const GMARK_CSS_Status st = gmark_css_serialize_values_buffer(v, n, &so, out, len);
  if (st != GMARK_CSS_OK) {
    return bfail(b, st, NULL, NULL, NULL);
  }
  return GMARK_CSS_OK;
}

/// The arrays that go with `imports` (the node of each, the scope of each) are as long as it is.
static bool grow_import_aux(GMARK_CSS_Sheet * s) {
  if (s->capimport_aux >= s->capimports) {
    return true;
  }
  uint32_t * ic = gmark_allocator_realloc(&s->alloc, s->import_cond, s->capimports * sizeof *ic);
  if (!ic) {
    return false;
  }
  s->import_cond = ic;
  const sheet_scope ** is = gmark_allocator_realloc(&s->alloc, (void *)s->import_scope, s->capimports * sizeof *is);
  if (!is) {
    return false;
  }
  s->import_scope = is;
  s->capimport_aux = s->capimports;
  return true;
}

static GMARK_CSS_Status import_rule(build * b, const GMARK_CSS_Rule * rule, bool open, bool * valid) {
  *valid = false;
  GMARK_CSS_Sheet * s = b->sheet;
  const GMARK_CSS_Component_Value * p = rule->prelude;
  const size_t n = rule->prelude_count;
  size_t i = 0;
  while (i < n && is_ws(&p[i])) {
    i++;
  }
  GMARK_CSS_Import_Request rq;
  memset(&rq, 0, sizeof rq);
  rq.rule = rule;
  bool has_url = false;
  if (i < n && p[i].kind == GMARK_CSS_VALUE_TOKEN && (p[i].type == GMARK_CSS_TOKEN_URL || p[i].type == GMARK_CSS_TOKEN_STRING)) {
    has_url = true;
    rq.url = p[i].value;
  }
  else if (i < n && p[i].kind == GMARK_CSS_VALUE_FUNCTION && css_ascii_ieq(&p[i].value, "url") && p[i].child_count) {
    for (size_t k = 0; k < p[i].child_count; k++) {
      if (!is_ws(&p[i].children[k])) {
        has_url = true;
        rq.url = p[i].children[k].value;
        break;
      }
    }
  }
  if (!has_url) {
    return diag(b, GMARK_CSS_SHEET_DIAG_INVALID_RULE, rule->span, rule->id, "CSS Cascading 5, 2.1: an @import needs a <url> or a <string>") ? GMARK_CSS_OK : b->status;
  }
  i++;
  /* Cascade 5 and 6: `[ layer | layer(<name>) ] || [ scope | scope(...) ] || supports(...)` in any order, then the media query list. */
  const GMARK_CSS_Component_Value *layer_v = NULL, *scope_v = NULL, *supports_v = NULL;
  for (; i < n; i++) {
    if (is_ws(&p[i])) {
      continue;
    }
    const bool kw = p[i].kind == GMARK_CSS_VALUE_TOKEN && p[i].type == GMARK_CSS_TOKEN_IDENT;
    const bool fn = p[i].kind == GMARK_CSS_VALUE_FUNCTION;
    if (!layer_v && (kw || fn) && css_ascii_ieq(&p[i].value, "layer")) {
      layer_v = &p[i];
    }
    else if (!scope_v && (kw || fn) && css_ascii_ieq(&p[i].value, "scope")) {
      scope_v = &p[i];
    }
    else if (!supports_v && fn && css_ascii_ieq(&p[i].value, "supports")) {
      supports_v = &p[i];
    }
    else {
      break;
    }
  }
  size_t media_from = i;
  while (media_from < n && is_ws(&p[media_from])) {
    media_from++;
  }
  const bool has_media = media_from < n;
  char *layer_text = NULL, *sup_text = NULL, *media_text = NULL, *scope_text = NULL;
  size_t layer_len = 0, sup_len = 0, media_len = 0, scope_len = 0;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  if (layer_v) {
    rq.layered = true;
    if (layer_v->kind == GMARK_CSS_VALUE_FUNCTION) {
      st = text_of(b, layer_v->children, layer_v->child_count, &layer_text, &layer_len);
      rq.layer.data = layer_text;
      rq.layer.length = layer_len;
    }
    else {
      rq.layer_anonymous = true;
    }
  }
  if (st == GMARK_CSS_OK && supports_v) {
    rq.has_supports = true;
    st = text_of(b, supports_v->children, supports_v->child_count, &sup_text, &sup_len);
    rq.supports.data = sup_text;
    rq.supports.length = sup_len;
  }
  if (st == GMARK_CSS_OK && has_media) {
    rq.has_media = true;
    st = text_of(b, p + media_from, n - media_from, &media_text, &media_len);
    rq.media.data = media_text;
    rq.media.length = media_len;
  }
  if (st == GMARK_CSS_OK && scope_v) {
    rq.has_scope = true;
    if (scope_v->kind == GMARK_CSS_VALUE_FUNCTION) {
      st = text_of(b, scope_v->children, scope_v->child_count, &scope_text, &scope_len);
    }
    rq.scope.data = scope_text ? scope_text : "";
    rq.scope.length = scope_len;
  }
  GMARK_Allocator * a = &s->alloc;
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.allocator = a;
  GMARK_CSS_Status ret = st;
  GMARK_CSS_Media_List *media_list = NULL, *sup_list = NULL;
  if (st == GMARK_CSS_OK) {
    *valid = true;
    if (!open) {
      *valid = false;
      ret = diag(b, GMARK_CSS_SHEET_DIAG_INVALID_RULE, rule->span, rule->id, "CSS Cascading 5, 2.1: an @import after any other rule is ignored") ? GMARK_CSS_OK : b->status;
    }
    else {
      /* the conditions: parsed once, owned by the node, and handed to the callback to decide whether to fetch */
      GMARK_CSS_Media_Options mo = condition_options(b);
      GMARK_CSS_Media_Result mr;
      memset(&mr, 0, sizeof mr);
      if (has_media) {
        ret = gmark_css_media_list_parse_values(p + media_from, n - media_from, &mo, &media_list, &mr);
        gmark_css_media_result_free(&mr);
      }
      if (ret == GMARK_CSS_OK && supports_v) {
        memset(&mr, 0, sizeof mr);
        ret = gmark_css_supports_parse_values(supports_v->children, supports_v->child_count, true, &mo, &sup_list, &mr);
        gmark_css_media_result_free(&mr);
      }
      uint32_t node = 0;
      if (ret == GMARK_CSS_OK && (media_list || sup_list)) {
        ret = new_cond(b, SCK_IMPORT, 0, 0, rule->span, &node);
        if (ret == GMARK_CSS_OK) {
          s->conds[node - 1].list = media_list;
          s->conds[node - 1].list2 = sup_list;
          media_list = sup_list = NULL; /* the node owns them */
        }
      }
      sheet_scope * isc = NULL;
      if (ret == GMARK_CSS_OK && scope_v) {
        GMARK_CSS_Selector_List *ss = NULL, *se = NULL;
        bool bad = false;
        if (scope_v->kind == GMARK_CSS_VALUE_FUNCTION && scope_v->child_count) {
          const GMARK_CSS_Component_Value * c = scope_v->children;
          size_t cn = scope_v->child_count, f = 0;
          while (f < cn && is_ws(&c[f])) {
            f++;
          }
          if (f < cn && ((c[f].kind == GMARK_CSS_VALUE_BLOCK && c[f].type == GMARK_CSS_TOKEN_OPEN_PAREN) ||
                            (c[f].kind == GMARK_CSS_VALUE_TOKEN && c[f].type == GMARK_CSS_TOKEN_IDENT && css_ascii_ieq(&c[f].value, "to")))) {
            ret = read_scope_boundaries(b, c, cn, false, false, rule->span, &ss, &se, &bad);
          }
          else if (f < cn) {
            ret = parse_selector(b, c, cn, false, false, rule->span, &ss);
            bad = ret == GMARK_CSS_OK && (ss == NULL || list_ends_in_pseudo_element(ss));
            if (bad) {
              gmark_css_selector_list_free(ss);
              ss = NULL;
            }
          }
        }
        if (ret == GMARK_CSS_OK && bad) {
          /* a scope() that is not valid makes the import invalid */
          ret = diag(b, GMARK_CSS_SHEET_DIAG_INVALID_RULE, rule->span, rule->id, "CSS Cascading 6, 2.2: the argument of scope() is not valid: the import is invalid") ? GMARK_CSS_OK : b->status;
          *valid = false;
          scope_v = NULL;
          goto finish;
        }
        if (ret == GMARK_CSS_OK) {
          ret = make_scope(b, ss, se, NULL, NULL, rule->span, &isc);
        }
      }
      if (ret == GMARK_CSS_OK && layer_v) {
        ret = layers_of(b, rule);
        if (ret == GMARK_CSS_OK) {
          ret = emit_declarations(b, rule, node);
        }
      }
      sheet_named_import * record = NULL;
      if (ret == GMARK_CSS_OK) {
        void * grown = s->named_imports;
        char * name = layer_len ? css_arena_alloc(&s->arena, layer_len) : NULL;
        if ((layer_len && !name) || !grow(a, &grown, &s->capnamed_imports, s->nnamed_imports + 1, sizeof *s->named_imports)) {
          ret = bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
        }
        else {
          s->named_imports = grown;
          if (!s->nnamed_imports) {
            s->nnamed_head = s->nnamed;
          }
          record = &s->named_imports[s->nnamed_imports++];
          if (layer_len) {
            memcpy(name, layer_text, layer_len);
          }
          record->cond = node;
          record->child = SHEET_NO_IMPORT;
          record->layered = rq.layered;
          record->layer = name ? name : "";
          record->layer_length = layer_len;
        }
      }
      if (ret == GMARK_CSS_OK && b->opt->import) {
        rq.media_list = node ? s->conds[node - 1].list : NULL;
        rq.supports_condition = node ? s->conds[node - 1].list2 : NULL;
        GMARK_CSS_Sheet * got = b->opt->import(b->opt->import_user, &rq);
        const uint32_t lnode = rq.layered ? sheet_layer_no(s, b->layer_of[rule->id]) : 0;
        if (!got) {
          if (!diag(b, GMARK_CSS_SHEET_DIAG_IMPORT_FAILED, rule->span, rule->id, "CSS Cascading 5, 2.1: an import that cannot be fetched contributes nothing")) {
            ret = b->status;
          }
        }
        else if (got->registry != s->registry) {
          gmark_css_sheet_free(got);
          ret = bfail(b, GMARK_CSS_E_INVALID, &rule->span, "import", "the imported sheet was compiled with another registry");
        }
        else {
          const size_t maxd = b->opt->max_import_depth ? (b->opt->max_import_depth > MAX_IMPORT_DEPTH ? MAX_IMPORT_DEPTH : b->opt->max_import_depth) : DEF_IMPORT_DEPTH;
          void * grown = s->imports;
          if (got->import_depth + 1 > maxd) {
            gmark_css_sheet_free(got);
            ret = bfail(b, GMARK_CSS_E_LIMIT_RULE_NESTING, &rule->span, "max_import_depth", "imports are nested deeper than max_import_depth");
          }
          else if (!grow(a, &grown, &s->capimports, s->nimports + 1, sizeof *s->imports) || !grow_import_aux(s)) {
            s->imports = grown;
            gmark_css_sheet_free(got);
            ret = bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
          }
          else {
            s->imports = grown;
            const uint32_t idx = (uint32_t)s->nimports;
            s->imports[s->nimports] = got;
            s->import_cond[s->nimports] = node;
            s->import_scope[s->nimports] = isc;
            s->nimports++;
            record->child = idx;
            s->uses_mixins = s->uses_mixins || got->uses_mixins;
            if (got->import_depth + 1 > s->import_depth) {
              s->import_depth = got->import_depth + 1;
            }
            ret = add_event(b, 1, lnode, idx, node);
          }
        }
      }
    }
  }
finish:
  gmark_css_media_list_free(media_list);
  gmark_css_media_list_free(sup_list);
  gmark_css_serialize_buffer_free(&so, layer_text);
  gmark_css_serialize_buffer_free(&so, sup_text);
  gmark_css_serialize_buffer_free(&so, media_text);
  gmark_css_serialize_buffer_free(&so, scope_text);
  return ret;
}

bool css_sheet_namespace_prelude(const GMARK_CSS_Rule * rule, const GMARK_CSS_String ** prefix_out, const GMARK_CSS_String ** uri_out) {
  const GMARK_CSS_Component_Value * p = rule->prelude;
  const size_t n = rule->prelude_count;
  size_t i = 0;
  while (i < n && is_ws(&p[i])) {
    i++;
  }
  const GMARK_CSS_Component_Value * prefix = NULL;
  if (i < n && p[i].kind == GMARK_CSS_VALUE_TOKEN && p[i].type == GMARK_CSS_TOKEN_IDENT) {
    prefix = &p[i++];
    while (i < n && is_ws(&p[i])) {
      i++;
    }
  }
  const GMARK_CSS_String * uri = NULL;
  if (i < n && p[i].kind == GMARK_CSS_VALUE_TOKEN && (p[i].type == GMARK_CSS_TOKEN_STRING || p[i].type == GMARK_CSS_TOKEN_URL)) {
    uri = &p[i].value;
    i++;
  }
  else if (i < n && p[i].kind == GMARK_CSS_VALUE_FUNCTION && css_ascii_ieq(&p[i].value, "url") && p[i].child_count) {
    for (size_t k = 0; k < p[i].child_count && !uri; k++) {
      if (!is_ws(&p[i].children[k])) {
        uri = &p[i].children[k].value;
      }
    }
    i++;
  }
  while (i < n && is_ws(&p[i])) {
    i++;
  }
  *prefix_out = prefix ? &prefix->value : NULL;
  *uri_out = uri;
  return uri && i >= n;
}

static GMARK_CSS_Status namespace_rule(build * b, const GMARK_CSS_Rule * rule, bool open) {
  GMARK_CSS_Sheet * s = b->sheet;
  const GMARK_CSS_String * prefix = NULL;
  const GMARK_CSS_String * uri = NULL;
  const bool well_formed = css_sheet_namespace_prelude(rule, &prefix, &uri);
  if (!well_formed || !open) {
    return diag(b, GMARK_CSS_SHEET_DIAG_INVALID_RULE, rule->span, rule->id, "CSS Namespaces 3, 2.1: an @namespace rule follows @charset, @import and @layer statements only, and has a string or url") ?
        GMARK_CSS_OK :
        b->status;
  }
  char * u = css_arena_strdup(&s->arena, uri->data ? uri->data : "", uri->length);
  char * pf = prefix ? css_arena_strdup(&s->arena, prefix->data, prefix->length) : NULL;
  if (!u || (prefix && !pf)) {
    return bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
  }
  if (!pf) {
    s->default_ns = u;
    return GMARK_CSS_OK;
  }
  for (size_t k = 0; k < s->nns; k++) {
    if (strcmp(s->ns[k].prefix, pf) == 0) {
      s->ns[k].uri = u;
      return GMARK_CSS_OK;
    }
  }
  GMARK_CSS_Namespace * nn = gmark_allocator_realloc(&s->alloc, s->ns, (s->nns + 1) * sizeof *nn);
  if (!nn) {
    return bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
  }
  s->ns = nn;
  s->ns[s->nns].prefix = pf;
  s->ns[s->nns].uri = u;
  s->nns++;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Span zero_span(void) {
  GMARK_CSS_Span s;
  memset(&s, 0, sizeof s);
  return s;
}

/// Run the stack until the frame it started with is done.
static GMARK_CSS_Status drain(build * b, size_t base) {
  while (b->sp > base && b->status == GMARK_CSS_OK) {
    frame * top = &b->stack[b->sp - 1];
    const GMARK_CSS_Rule * next = NULL;
    b->attrib = top->inst ? top->inst->apply : NULL;   /* what is read from a mixin is said to come from the `@apply` that put it here */
    if (top->items) {
      if (top->pos >= top->nitems) {
        b->sp--;
        continue;
      }
      const GMARK_CSS_Block_Item * it = &top->items[top->pos++];
      if (top->inst && !account(b, 16, NULL)) {
        return b->status;   /* what a mixin's body makes the compile read is charged as the compiled form is, so that an application of a large body many times is bounded in time as well as in size */
      }
      if (top->decls_only && it->kind != GMARK_CSS_ITEM_DECLARATIONS) {
        continue;   /* a contents block is a <declaration-list>: it has no rule */
      }
      if (it->kind == GMARK_CSS_ITEM_DECLARATIONS) {
        const frame cur = *top;
        top->chain = 0; /* anything but a rule between two conditional group rules ends a chain */
        const GMARK_CSS_Status st = declarations_of_parent(b, &cur, it->declarations, it->declaration_count, 0, zero_span());
        if (st != GMARK_CSS_OK) {
          return st;
        }
        continue;
      }
      next = it->rule;
    }
    else {
      if (top->pos >= top->nrules) {
        b->sp--;
        continue;
      }
      next = &top->rules[top->pos++];
    }
    const frame cur = *top; // the stack may not move while the rule is read, but it is pushed to
    if (cur.items) {
      b->else_next = cur.pos < cur.nitems && cur.items[cur.pos].kind == GMARK_CSS_ITEM_RULE && css_chain_part(cur.items[cur.pos].rule) == 2;
    }
    else {
      b->else_next = cur.pos < cur.nrules ? css_chain_part(&cur.rules[cur.pos]) == 2 : b->sp == 1 && b->else_next_top;
    }
    const GMARK_CSS_Status st = visit(b, next, &cur);
    top->chain = b->chain_out; /* the frame's slot stays where it is: push() copies into the next slot */
    if (st != GMARK_CSS_OK) {
      b->attrib = NULL;
      return st;
    }
  }
  b->attrib = NULL;
  return b->status;
}

/// Drop what pointed at memory of the caller of a compile, which may be gone when the sheet is compiled again: the limits stay.
static void forget_parse(GMARK_CSS_Parse_Options * p) {
  p->allocator = NULL;
  p->location = NULL;
  memset(&p->validity, 0, sizeof p->validity);
}

/// Keep what css_sheet_expand() needs. A tree that no parse made has no owner to take, and the sheet stays as it is compiled.
static void keep_sources(build * b, const GMARK_CSS_Tree * tree, const GMARK_CSS_Rule_Source * sources, size_t count) {
  GMARK_CSS_Sheet * s = b->sheet;
  /* the bytes of a tree count once: a tree that holds a kept rule (keep_named()) has been counted. The kept rules are in the order of the sources */
  size_t cost = count * sizeof *s->again + sizeof *s->again_options, named = 0;
  const GMARK_CSS_Tree * last = NULL;
  for (size_t i = 0; i < count; i++) {
    const GMARK_CSS_Tree * t = sources ? sources[i].tree : tree;
    if (t == last) {
      continue;
    }
    last = t;
    if (named < s->nnamed && s->named[named].tree == t) {
      while (named < s->nnamed && s->named[named].tree == t) {
        named++;
      }
      continue;
    }
    cost += gmark_css_tree_bytes(t);
  }
  if (!count || !account(b, cost, NULL)) {
    return;
  }
  s->again = gmark_allocator_calloc(&s->alloc, count, sizeof *s->again);
  s->again_options = gmark_allocator_malloc(&s->alloc, sizeof *s->again_options);
  if (!s->again || !s->again_options) {
    bfail(b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
    return;
  }
  for (size_t i = 0; i < count; i++) {
    GMARK_CSS_Tree * owned = gmark_css_tree_retain(sources ? sources[i].tree : tree);
    if (!owned) {
      for (size_t k = 0; k < i; k++) {
        gmark_css_tree_free((GMARK_CSS_Tree *)(uintptr_t)s->again[k].tree);
      }
      gmark_allocator_free(&s->alloc, s->again);
      s->again = NULL;
      return;
    }
    s->again[i].tree = owned;
    s->again[i].rule = sources ? sources[i].rule : &tree->rules[i];
    s->again[i].source_id = sources ? sources[i].source_id : 0;
    s->nagain = i + 1;
  }
  GMARK_CSS_Sheet_Options * o = s->again_options;
  *o = *b->opt;
  s->again_imports = o->import != NULL;
  o->allocator = NULL;
  o->import = NULL;
  o->import_user = NULL;
  o->mixins = NULL;
  o->mixins_user = NULL;
  o->selector.allocator = NULL;
  o->selector.namespaces = NULL;
  forget_parse(&o->selector.parse);
  o->condition.allocator = NULL;
  o->condition.source = NULL;
  o->condition.source_length = 0;
  forget_parse(&o->condition.parse);
}

/// Whether a top-level rule is one the sheet has. An `@import` must precede all *valid* rules but `@charset` and `@layer` statements (CSS Cascading 5, 2), and an `@namespace` all
/// "non-ignored" ones (Namespaces 3, 2.1): an at-rule this library has no name for, one with no block where its grammar has one, and a style rule whose selector does not parse are dropped
/// (CSS Syntax 3, 2.2) and close neither.
static GMARK_CSS_Status rule_counts(build * b, const GMARK_CSS_Rule * r, bool * counts) {
  static const char * const blocks[] = {"media", "supports", "container", "starting-style", "document", "-moz-document", "when", "else", "font-face", "font-feature-values",
      "font-palette-values", "color-profile", "keyframes", "-webkit-keyframes", "page", "property", "counter-style", "layer", "scope", "view-transition", "position-try", "function", "mixin", "location"};
  *counts = false;
  if (r->kind == GMARK_CSS_RULE_AT) {
    if (!r->has_block) {
      *counts = (css_ascii_ieq(&r->name, "custom-media") || css_ascii_ieq(&r->name, "property")) && r->prelude_count > 0;   /* the two that have a statement form */
      return GMARK_CSS_OK;
    }
    for (size_t i = 0; i < sizeof blocks / sizeof *blocks; i++) {
      if (css_ascii_ieq(&r->name, blocks[i])) {
        *counts = true;
      }
    }
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Selector_List * list = NULL;
  const GMARK_CSS_Status st = parse_selector(b, r->prelude, r->prelude_count, false, false, r->span, &list);
  *counts = list != NULL;
  gmark_css_selector_list_free(list);
  return st;
}

/// Both forms: the rules of one tree (`tree`, in `tree->rules`) or of an array of sources (`sources`, `count`, `tree` NULL).
static GMARK_CSS_Status compile_impl(const GMARK_CSS_Tree * tree, const GMARK_CSS_Rule_Source * sources, size_t count, const GMARK_CSS_Registry * registry,
    const GMARK_CSS_Sheet_Options * options, GMARK_CSS_Sheet ** out, GMARK_CSS_Sheet_Result * result) {
  const bool multi = tree == NULL;
  size_t nodes = multi ? 0 : tree->node_count;
  for (size_t i = 0; multi && i < count; i++) {
    if (sources[i].tree && sources[i].tree->node_count > nodes) {
      nodes = sources[i].tree->node_count;
    }
  }
  GMARK_CSS_Sheet_Options def;
  if (!options) {
    def = gmark_css_sheet_options_default();
    options = &def;
  }
  GMARK_Allocator alloc = options->allocator ? *options->allocator : *css_registry_allocator(registry);
  build b;
  memset(&b, 0, sizeof b);
  b.opt = options;
  b.res = result;
  b.tree = tree;
  b.multi = multi;
  b.sources = multi ? sources : NULL;
  b.nsources = multi ? count : 0;
  GMARK_CSS_Sheet * s = gmark_allocator_calloc(&alloc, 1, sizeof *s);
  if (!s) {
    return bfail(&b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
  }
  gcu_atomic_int_init(&s->refs, 1);
  s->alloc = alloc;
  css_arena_init(&s->arena, &s->alloc);
  s->registry = registry;
  s->quirks = options->quirks;
  b.sheet = s;
  b.max_diag = options->max_diagnostics ? options->max_diagnostics : DEF_DIAGS;
  b.max_depth = options->max_rule_depth ? options->max_rule_depth : DEF_RULE_DEPTH;
  if (b.max_depth > MAX_RULE_DEPTH) {
    b.max_depth = MAX_RULE_DEPTH;
  }
  GMARK_CSS_Layer_Options lopt = gmark_css_layer_options_default();
  lopt.allocator = &s->alloc;
  GMARK_CSS_Status st = gmark_css_layer_registry_new(&lopt, &s->layers);
  b.stack = gmark_allocator_calloc(&s->alloc, b.max_depth + 1, sizeof *b.stack);
  b.layer_of = gmark_allocator_calloc(&s->alloc, nodes + 1, sizeof *b.layer_of);
  b.decl_first = gmark_allocator_calloc(&s->alloc, nodes + 1, sizeof *b.decl_first);
  b.decl_count = gmark_allocator_calloc(&s->alloc, nodes + 1, sizeof *b.decl_count);
  if (st != GMARK_CSS_OK || !b.stack || !b.layer_of || !b.decl_first || !b.decl_count) {
    bfail(&b, st != GMARK_CSS_OK ? st : GMARK_CSS_E_OOM, NULL, NULL, NULL);
    goto done;
  }
  if (options->base_url && !(s->base_url = css_arena_strdup(&s->arena, options->base_url, strlen(options->base_url)))) {
    bfail(&b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
    goto done;
  }
  {
    frame top;
    memset(&top, 0, sizeof top);
    top.nspec = gmark_css_specificity_make(0, 0, 0);   /* Nesting 1: the specificity of &, "or zero if no such selector list exists" (a top-level &) */
    bool imports_open = true, ns_open = true;
    uint32_t top_chain = 0;
    for (size_t i = 0; i < count && b.status == GMARK_CSS_OK; i++) {
      const GMARK_CSS_Rule * r = multi ? sources[i].rule : &tree->rules[i];
      if (multi) {
        /* the previous rule's entries in the id tables are of another tree's ids: clear them before the ids start again */
        for (size_t k = 0; k < b.ntouched; k++) {
          const uint32_t id = b.touched[k];
          b.layer_of[id] = 0;
          b.decl_first[id] = 0;
          b.decl_count[id] = 0;
        }
        b.ntouched = 0;
        if (!r || !sources[i].tree) {
          bfail(&b, GMARK_CSS_E_INVALID, NULL, NULL, "a source with no tree or no rule");
          break;
        }
        b.tree = sources[i].tree;
        b.src_id = sources[i].source_id;
      }
      b.src_index = i;
      if (!css_restyle_scan_rule(b.sheet, r)) {
        bfail(&b, GMARK_CSS_E_OOM, NULL, NULL, NULL);
        break;
      }
      if (r->kind == GMARK_CSS_RULE_AT && css_ascii_ieq(&r->name, "charset")) {
        continue;
      }
      if (r->kind == GMARK_CSS_RULE_AT && css_ascii_ieq(&r->name, "import")) {
        top_chain = 0;
        bool valid = false;
        st = import_rule(&b, r, imports_open, &valid);
        if (st != GMARK_CSS_OK) {
          break;
        }
        continue;
      }
      if (r->kind == GMARK_CSS_RULE_AT && css_ascii_ieq(&r->name, "namespace")) {
        top_chain = 0;
        if (!r->has_block && r->prelude_count) {
          imports_open = false;
        }
        st = namespace_rule(&b, r, ns_open);
        continue;
      }
      const GMARK_CSS_Rule * following = i + 1 < count ? (multi ? sources[i + 1].rule : &tree->rules[i + 1]) : NULL;
      b.else_next_top = following && css_chain_part(following) == 2;
      if (r->kind == GMARK_CSS_RULE_AT) {
        st = keep_named(&b, multi ? sources[i].tree : tree, r, top_chain != 0, b.else_next_top);
        if (st != GMARK_CSS_OK) {
          break;
        }
      }
      const bool statement = r->kind == GMARK_CSS_RULE_AT && css_ascii_ieq(&r->name, "layer") && !r->has_block;
      if (!statement && (imports_open || ns_open)) {
        bool counts = false;
        st = rule_counts(&b, r, &counts);
        if (st != GMARK_CSS_OK) {
          break;
        }
        if (counts) {
          imports_open = false;
          ns_open = false;
        }
      }
      if (r->kind == GMARK_CSS_RULE_AT || r->rule_count) {
        st = layers_of(&b, r);
        if (st != GMARK_CSS_OK) {
          break;
        }
      }
      frame one = top;
      one.rules = r;
      one.nrules = 1;
      one.chain = top_chain;
      if (b.sp != 0) {
        bfail(&b, GMARK_CSS_E_INTERNAL, NULL, NULL, "the rule stack is not empty");
        break;
      }
      st = push(&b, &one, &r->span);
      if (st == GMARK_CSS_OK) {
        st = drain(&b, 0);
        top_chain = b.stack[0].chain;
      }
    }
  }
  if (b.status == GMARK_CSS_OK && s->uses_mixins && !options->mixins) {
    keep_sources(&b, tree, multi ? sources : NULL, count);
  }
done:
  if (b.status == GMARK_CSS_OK) {
    s->pregs = b.priv_regs.v;   /* the sheet's from here */
    s->npregs = b.priv_regs.n;
  }
  else {
    css_priv_regvec_free(&s->alloc, &b.priv_regs);
  }
  gmark_allocator_free(&s->alloc, b.stack);
  gmark_allocator_free(&s->alloc, b.layer_of);
  gmark_allocator_free(&s->alloc, b.decl_first);
  gmark_allocator_free(&s->alloc, b.decl_count);
  gmark_allocator_free(&s->alloc, b.decl_layers);
  gmark_allocator_free(&s->alloc, b.touched);
  gmark_css_function_set_free(b.own_mixins);
  if (b.status != GMARK_CSS_OK) {
    sheet_destroy(s);
    return b.status;
  }
  *out = s;
  return GMARK_CSS_OK;
}

bool css_sheet_uses_mixins(const GMARK_CSS_Sheet * sheet) {
  return sheet && sheet->uses_mixins;
}

bool css_sheet_expands(const GMARK_CSS_Sheet * sheet) {
  return sheet && sheet->again;
}

/// The imports of a sheet that is compiled again: the sheets it was given the first time, each compiled again too. The compile asks in the order of the `@import` rules, once for each that is
/// valid, which is the order of `named_imports`.
typedef struct {
  const GMARK_CSS_Sheet * from;
  size_t next;
  GMARK_CSS_Mixin_Source_Fn mixins;
  void * user;
  GMARK_CSS_Status status;
} expansion;

static GMARK_CSS_Sheet * expanded_import(void * user, const GMARK_CSS_Import_Request * request) {
  (void)request;
  expansion * e = user;
  const size_t k = e->next++;
  if (e->status != GMARK_CSS_OK || k >= e->from->nnamed_imports || e->from->named_imports[k].child == SHEET_NO_IMPORT) {
    return NULL;
  }
  GMARK_CSS_Sheet * child = NULL;
  e->status = css_sheet_expand(e->from->imports[e->from->named_imports[k].child], e->mixins, e->user, &child);
  return child;
}

GMARK_CSS_Status css_sheet_expand(GMARK_CSS_Sheet * sheet, GMARK_CSS_Mixin_Source_Fn mixins, void * user, GMARK_CSS_Sheet ** out) {
  *out = NULL;
  if (!css_sheet_expands(sheet)) {
    *out = gmark_css_sheet_retain(sheet);
    return GMARK_CSS_OK;
  }
  expansion e = {sheet, 0, mixins, user, GMARK_CSS_OK};
  GMARK_CSS_Sheet_Options o = *sheet->again_options;
  o.allocator = &sheet->alloc;
  o.mixins = mixins;
  o.mixins_user = user;
  o.base_url = sheet->base_url;
  o.import = sheet->again_imports ? expanded_import : NULL;
  o.import_user = &e;
  GMARK_CSS_Sheet * made = NULL;
  GMARK_CSS_Status st = gmark_css_sheet_compile_rules(sheet->again, sheet->nagain, sheet->registry, &o, &made, NULL);
  if (e.status != GMARK_CSS_OK) {
    st = e.status;
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_sheet_free(made);
    return st;
  }
  made->html_ua = sheet->html_ua;
  *out = made;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_sheet_compile(const GMARK_CSS_Tree * tree, const GMARK_CSS_Registry * registry, const GMARK_CSS_Sheet_Options * options,
    GMARK_CSS_Sheet ** out, GMARK_CSS_Sheet_Result * result) {
  if (result) {
    memset(result, 0, sizeof *result);
    result->message = gmark_css_status_string(GMARK_CSS_OK);
  }
  if (!tree || !registry || !out || (tree->kind != GMARK_CSS_TREE_STYLESHEET && tree->kind != GMARK_CSS_TREE_STYLESHEET_CONTENTS)) {
    if (result) {
      result->status = GMARK_CSS_E_INVALID;
      result->message = gmark_css_status_string(GMARK_CSS_E_INVALID);
      result->detail = "a NULL argument, or a tree that is not a style sheet";
    }
    return GMARK_CSS_E_INVALID;
  }
  return compile_impl(tree, NULL, tree->rule_count, registry, options, out, result);
}

GMARK_CSS_Status gmark_css_sheet_compile_rules(const GMARK_CSS_Rule_Source * sources, size_t count, const GMARK_CSS_Registry * registry, const GMARK_CSS_Sheet_Options * options,
    GMARK_CSS_Sheet ** out, GMARK_CSS_Sheet_Result * result) {
  if (result) {
    memset(result, 0, sizeof *result);
    result->message = gmark_css_status_string(GMARK_CSS_OK);
  }
  if ((!sources && count) || !registry || !out) {
    if (result) {
      result->status = GMARK_CSS_E_INVALID;
      result->message = gmark_css_status_string(GMARK_CSS_E_INVALID);
      result->detail = "a NULL argument";
    }
    return GMARK_CSS_E_INVALID;
  }
  return compile_impl(NULL, sources, count, registry, options, out, result);
}

/* ---- reading a sheet ---------------------------------------------------------------------------------------------- */

size_t gmark_css_sheet_record_count(const GMARK_CSS_Sheet * sheet) {
  return sheet ? sheet->nrecs : 0;
}

bool gmark_css_sheet_record(const GMARK_CSS_Sheet * sheet, size_t index, GMARK_CSS_Sheet_Record * out) {
  if (!sheet || !out || index >= sheet->nrecs) {
    return false;
  }
  const sheet_record * r = &sheet->recs[index];
  memset(out, 0, sizeof *out);
  out->selector = r->list;
  out->complex_index = r->cx;
  out->specificity = r->spec;
  out->rule = r->run;
  out->declaration_count = sheet->runs[r->run].ndecl;
  out->layer = r->layer;
  out->nested = (r->flags & REC_NESTED) != 0;
  out->scope_depth = r->scope ? r->scope->depth : 0;
  out->dependencies = r->list->complex[r->cx].dependencies;
  out->condition = r->cond;
  out->span = sheet->runs[r->run].span;
  out->source_id = sheet->runs[r->run].source_id;
  out->source_index = sheet->runs[r->run].source_index;
  return true;
}

size_t gmark_css_sheet_record_declarations(const GMARK_CSS_Sheet * sheet, size_t index, GMARK_CSS_Property_Id * properties, bool * important, size_t capacity) {
  if (!sheet || index >= sheet->nrecs) {
    return 0;
  }
  const sheet_run * run = &sheet->runs[sheet->recs[index].run];
  for (size_t i = 0; i < run->ndecl && i < capacity; i++) {
    if (properties) {
      properties[i] = run->decls[i].custom ? 0 : run->decls[i].pv.property;
    }
    if (important) {
      important[i] = run->decls[i].important;
    }
  }
  return run->ndecl;
}

size_t gmark_css_sheet_layer_count(const GMARK_CSS_Sheet * sheet) {
  return sheet ? gmark_css_layer_count(sheet->layers, GMARK_CSS_ORIGIN_AUTHOR) : 0;
}

size_t gmark_css_sheet_layer_path(const GMARK_CSS_Sheet * sheet, uint32_t layer, char * buffer, size_t capacity) {
  return sheet ? gmark_css_layer_path(sheet->layers, sheet_layer_id(sheet, layer), buffer, capacity) : 0;
}

size_t gmark_css_sheet_import_count(const GMARK_CSS_Sheet * sheet) {
  return sheet ? sheet->nimports : 0;
}

const GMARK_CSS_Sheet * gmark_css_sheet_import(const GMARK_CSS_Sheet * sheet, size_t index) {
  return sheet && index < sheet->nimports ? sheet->imports[index] : NULL;
}

size_t gmark_css_sheet_diagnostic_total(const GMARK_CSS_Sheet * sheet) {
  return sheet ? sheet->diag_total : 0;
}

bool gmark_css_sheet_diagnostic(const GMARK_CSS_Sheet * sheet, size_t index, GMARK_CSS_Sheet_Diagnostic * out) {
  if (!sheet || !out || index >= sheet->ndiags) {
    return false;
  }
  *out = sheet->diags[index];
  return true;
}

size_t gmark_css_sheet_condition_count(const GMARK_CSS_Sheet * sheet) {
  return sheet ? sheet->nconds : 0;
}

bool gmark_css_sheet_condition(const GMARK_CSS_Sheet * sheet, uint32_t id, GMARK_CSS_Sheet_Condition * out) {
  if (!sheet || !out || id == 0 || id > sheet->nconds) {
    return false;
  }
  const sheet_cond * c = &sheet->conds[id - 1];
  memset(out, 0, sizeof *out);
  out->kind = (GMARK_CSS_Sheet_Condition_Kind)c->kind;
  out->parent = c->parent;
  out->previous = c->prev;
  out->else_rule = (c->flags & SCF_ELSE) != 0;
  out->always = c->kind == SCK_WHEN && c->list == NULL;
  out->element_dependent = (c->flags & SCF_ELEMENT) != 0;
  out->starting_style = (c->flags & SCF_STARTING) != 0;
  out->list = c->list;
  out->supports = c->list2;
  out->span = c->span;
  return true;
}

uint32_t gmark_css_sheet_import_condition(const GMARK_CSS_Sheet * sheet, size_t index) {
  return sheet && index < sheet->nimports ? sheet->import_cond[index] : 0;
}

/* ---- the dump ------------------------------------------------------------------------------------------------------ */

static GMARK_CSS_Status put(const GMARK_Tree_Sink * sink, const char * s, size_t n) {
  return n && sink->write(sink->user, s, n) != GMARK_TREE_OK ? GMARK_CSS_E_WRITE : GMARK_CSS_OK;
}

static GMARK_CSS_Status putz(const GMARK_Tree_Sink * sink, const char * s) {
  return put(sink, s, strlen(s));
}

static GMARK_CSS_Status putu(const GMARK_Tree_Sink * sink, uint64_t v) {
  char buf[24];
  size_t i = sizeof buf;
  do {
    buf[--i] = (char)('0' + v % 10);
    v /= 10;
  } while (v);
  return put(sink, buf + i, sizeof buf - i);
}

/// Text for the dump, with the sheet's number taken out of the hidden names of private properties (css_priv_canonical()): two compiles of one text dump alike.
static GMARK_CSS_Status put_canonical(const GMARK_CSS_Sheet * sheet, const GMARK_Tree_Sink * sink, const char * s, size_t n) {
  char * c = NULL;
  size_t cn = 0;
  GMARK_CSS_Status st = css_priv_canonical(&sheet->alloc, s, n, &c, &cn);
  if (st == GMARK_CSS_OK) {
    st = put(sink, c, cn);
    gmark_allocator_free(&sheet->alloc, c);
  }
  return st;
}

typedef struct {
  const GMARK_Allocator * alloc;
  char * data;
  size_t len, cap;
  bool failed;
} dump_buf;

static GMARK_Tree_Status dump_buf_write(void * user, const char * bytes, size_t n) {
  dump_buf * b = user;
  void * grown = b->data;
  if (b->failed || !grow(b->alloc, &grown, &b->cap, b->len + n + 1, 1)) {
    b->failed = true;
    return GMARK_TREE_E_OOM;
  }
  b->data = grown;
  memcpy(b->data + b->len, bytes, n);
  b->len += n;
  return GMARK_TREE_OK;
}

static GMARK_CSS_Status put_value(const GMARK_CSS_Sheet * sheet, const GMARK_Tree_Sink * sink, const GMARK_CSS_Property_Value * pv) {
  dump_buf b = {&sheet->alloc, NULL, 0, 0, false};
  GMARK_Tree_Sink bs = {dump_buf_write, &b};
  GMARK_CSS_Status st = gmark_css_property_value_serialize(pv, NULL, &bs);
  if (st == GMARK_CSS_OK && b.failed) {
    st = GMARK_CSS_E_OOM;
  }
  if (st == GMARK_CSS_OK && b.len) {
    st = put_canonical(sheet, sink, b.data, b.len);
  }
  gmark_allocator_free(&sheet->alloc, b.data);
  return st;
}

GMARK_CSS_Status gmark_css_sheet_dump(const GMARK_CSS_Sheet * sheet, const GMARK_Tree_Sink * sink) {
  if (!sheet || !sink || !sink->write) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Status st = putz(sink, "sheet 1\n");
  for (size_t i = 0; st == GMARK_CSS_OK && i < sheet->nns; i++) {
    st = putz(sink, "namespace ");
    st = st ? st : putz(sink, sheet->ns[i].prefix);
    st = st ? st : putz(sink, " ");
    st = st ? st : putz(sink, sheet->ns[i].uri);
    st = st ? st : putz(sink, "\n");
  }
  if (st == GMARK_CSS_OK && sheet->default_ns) {
    st = putz(sink, "namespace * ");
    st = st ? st : putz(sink, sheet->default_ns);
    st = st ? st : putz(sink, "\n");
  }
  const size_t nl = gmark_css_sheet_layer_count(sheet);
  for (size_t i = 1; st == GMARK_CSS_OK && i <= nl; i++) {
    char path[512];
    gmark_css_sheet_layer_path(sheet, (uint32_t)i, path, sizeof path);
    st = putz(sink, "layer ");
    st = st ? st : putu(sink, i);
    st = st ? st : putz(sink, " ");
    st = st ? st : putz(sink, path);
    st = st ? st : putz(sink, "\n");
  }
  for (size_t i = 0; st == GMARK_CSS_OK && i < sheet->nimports; i++) {
    st = putz(sink, "import ");
    st = st ? st : putu(sink, i);
    st = st ? st : putz(sink, " records=");
    st = st ? st : putu(sink, sheet->imports[i]->nrecs);
    if (st == GMARK_CSS_OK && sheet->import_cond[i]) {
      st = putz(sink, " cond=");
      st = st ? st : putu(sink, sheet->import_cond[i]);
    }
    if (st == GMARK_CSS_OK && sheet->import_scope[i]) {
      st = putz(sink, " scope");
    }
    st = st ? st : putz(sink, "\n");
  }
  for (size_t i = 0; st == GMARK_CSS_OK && i < sheet->nconds; i++) {
    static const char * const names[] = {"", "media", "supports", "container", "starting-style", "when", "never", "import"};
    const sheet_cond * c = &sheet->conds[i];
    st = putz(sink, "cond ");
    st = st ? st : putu(sink, i + 1);
    st = st ? st : putz(sink, " ");
    st = st ? st : putz(sink, (c->flags & SCF_ELSE) ? "else" : names[c->kind]);
    if (st == GMARK_CSS_OK && c->parent) {
      st = putz(sink, " parent=");
      st = st ? st : putu(sink, c->parent);
    }
    if (st == GMARK_CSS_OK && c->prev) {
      st = putz(sink, " prev=");
      st = st ? st : putu(sink, c->prev);
    }
    if (st == GMARK_CSS_OK && c->list2) {
      st = putz(sink, " supports(");
      const GMARK_CSS_Status w = gmark_css_media_list_serialize(c->list2, sink);
      st = w != GMARK_CSS_OK ? w : putz(sink, ")");
    }
    if (st == GMARK_CSS_OK && c->list) {
      st = putz(sink, " ");
      const GMARK_CSS_Status w = gmark_css_media_list_serialize(c->list, sink);
      st = w != GMARK_CSS_OK ? w : st;
    }
    st = st ? st : putz(sink, "\n");
  }
  for (size_t i = 0; st == GMARK_CSS_OK && i < sheet->nevents; i++) {
    const sheet_event * ev = &sheet->events[i];
    if (!ev->cond) {
      continue;
    }
    st = putz(sink, ev->kind == 0 ? "event layer " : "event import ");
    if (ev->kind == 0) {
      char path[512];
      gmark_css_sheet_layer_path(sheet, ev->node, path, sizeof path);
      st = st ? st : putz(sink, path);
    }
    else {
      st = st ? st : putu(sink, ev->import);
    }
    st = st ? st : putz(sink, " cond=");
    st = st ? st : putu(sink, ev->cond);
    st = st ? st : putz(sink, "\n");
  }
  for (size_t i = 0; st == GMARK_CSS_OK && i < sheet->nrecs; i++) {
    const sheet_record * r = &sheet->recs[i];
    st = putz(sink, "record ");
    st = st ? st : putu(sink, i);
    st = st ? st : putz(sink, " ");
    st = st ? st : gmark_css_selector_serialize_complex(&r->list->complex[r->cx], sink);
    char path[512];
    gmark_css_sheet_layer_path(sheet, r->layer, path, sizeof path);
    st = st ? st : putz(sink, " spec=");
    st = st ? st : putu(sink, r->spec.a);
    st = st ? st : putz(sink, ",");
    st = st ? st : putu(sink, r->spec.b);
    st = st ? st : putz(sink, ",");
    st = st ? st : putu(sink, r->spec.c);
    st = st ? st : putz(sink, " rule=");
    st = st ? st : putu(sink, r->run);
    st = st ? st : putz(sink, " layer=");
    st = st ? st : putz(sink, path);
    st = st ? st : putz(sink, " scope=");
    st = st ? st : putu(sink, r->scope ? r->scope->depth : 0);
    st = st ? st : putz(sink, r->flags & REC_NESTED ? " nested" : "");
    if (st == GMARK_CSS_OK && r->cond) {
      st = putz(sink, " cond=");
      st = st ? st : putu(sink, r->cond);
    }
    st = st ? st : putz(sink, "\n");
  }
  for (size_t i = 0; st == GMARK_CSS_OK && i < sheet->nruns; i++) {
    const sheet_run * run = &sheet->runs[i];
    for (size_t j = 0; st == GMARK_CSS_OK && j < run->ndecl; j++) {
      const sheet_decl * d = &run->decls[j];
      st = putz(sink, "rule ");
      st = st ? st : putu(sink, i);
      st = st ? st : putz(sink, " ");
      st = st ? st : put_canonical(sheet, sink, d->name, d->name_len);
      st = st ? st : putz(sink, ": ");
      st = st ? st : put_value(sheet, sink, &d->pv);
      st = st ? st : putz(sink, d->important ? " !important\n" : "\n");
    }
  }
  return st;
}
