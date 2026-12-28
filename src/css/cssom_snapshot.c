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
 * The bridge from a live sheet to the compiled one (css_cssom_sheet.h): `gmark_cssom_sheet_snapshot()`, the composite version it is cached on, and the `@import` rule's hold on the
 * sheet it loaded.
 *
 * **What is compiled.** The compile of css_sheet.h over an array of sources: for each top-level rule of the live sheet, the syntax tree and node it was read from when it has not been
 * changed since (`mod` is false: no mutation touched it or a rule inside it, and no compaction left its node without the rules inside) **and its node is what its serialization reads
 * back as** (checked once per rule, see same_shape()), and otherwise the tree of the parse of its own `cssText`, read in the place it is in. So the compile sees exactly the state the
 * object model shows, which is the property `snapshot(live) == compile(serialize(live))`, and a rule whose text is already what the object model writes keeps its spans. The trees of
 * the reparsed rules live for the call. A text cannot say a longhand left pending by a shorthand (`var()`, a system font) once the shorthand cannot be written, and writes it with no
 * value: the writer notes each, and the tree of the parse gets them back (css_pending.h), so a changed rule is compiled with what its declaration block holds. A rule no mutation has
 * touched that has such longhands is compiled from its own syntax.
 *
 * **Imports.** An `@import` rule holds the sheet it loaded with an owning edge, and the compile's import callback answers with that sheet's snapshot (one level down, to the depth the
 * sheet option allows). The callback is asked in the order of the imports, which is the order of the sources, so a cursor over the sources finds the live rule of the node it is given in
 * O(1) amortized; the graph is a tree (an import has one owner and refuses a cycle), so the walk visits each sheet once.
 *
 * **The cache.** A change of a sheet gives it a stamp from a counter of the document that only rises (css_sheet_bump()), so the greatest stamp among a sheet and the sheets it imports
 * is a version of the whole, which changes exactly when something in it does. The snapshot is kept with the stamp it was made at.
 */

#include <string.h>

#include "css_counter_style_internal.h"
#include "css_import_layer.h"
#include "css_internal.h"
#include "css_pending.h"
#include "css_sheet_internal.h"
#include "cssom_doc_internal.h"
#include "cssom_rule_internal.h"
#include "cssom_typed.h"
#include "css_shorthand_internal.h"

#define CANON_UNKNOWN 0u
#define CANON_YES 1u
#define CANON_NO 2u

#define DEF_IMPORT_DEPTH ((size_t)16)
#define MAX_IMPORT_DEPTH ((size_t)64)

/* ---- the composite version -------------------------------------------------------------------------------------------------------------------- */

static size_t depth_of(const css_sheet * s) {
  return s->max_import_depth ? (s->max_import_depth > MAX_IMPORT_DEPTH ? MAX_IMPORT_DEPTH : s->max_import_depth) : DEF_IMPORT_DEPTH;
}

/// The greatest stamp among `sheet` and the sheets its imports hold, `levels` more levels down at most.
static GMARK_CSS_Status composite(const css_sheet * sheet, size_t levels, uint64_t * out) {
  uint64_t best = sheet->stamp;
  size_t n[4];
  css_rule_list_totals(&sheet->rules, n);
  for (size_t k = 0; k < n[CSS_CLASS_IMPORT]; k++) {
    const css_rule * r = css_rule_list_nth_of_class(&sheet->rules, CSS_CLASS_IMPORT, k);
    if (!r || !r->import_sheet) {
      continue;
    }
    if (levels == 0) {
      return GMARK_CSS_E_LIMIT_RULE_NESTING;
    }
    uint64_t sub = 0;
    const GMARK_CSS_Status st = composite(r->import_sheet, levels - 1, &sub);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    if (sub > best) {
      best = sub;
    }
  }
  *out = best;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_sheet_composite_version(const GMARK_CSSOM_Sheet * sheet, uint64_t * out) {
  if (!sheet || !out) {
    return GMARK_CSS_E_INVALID;
  }
  uint64_t v = 0;
  const GMARK_CSS_Status st = composite(sheet, depth_of(sheet), &v);
  if (st == GMARK_CSS_OK) {
    *out = v;
  }
  return st;
}

/* ---- whether a rule's own syntax is what its serialization reads back as ------------------------------------------------------------------ */

/// The declarations of a rule are what the rule object's block makes of them when it serializes (a shorthand and a longhand of it become one shorthand, a property written twice
/// once), so the compile of a rule's own node and the compile of its serialization can differ in the declarations they hold while the cascade sees the same. The snapshot keeps the
/// property that its dump is that of the compile of the serialization, so a rule may be read from its own node (and keep its spans) only when its node holds exactly what the text
/// the object model writes for it reads back as: the same rules in the same places, and the same declarations (name, importance, value) in each. This compares the two; a mismatch
/// anywhere is only a reason to read the rule from its text, which is always right. The declarations are compared as the compile reads them (name as written, importance, and the typed
/// value written as the dump writes it, over the declarations it keeps), not as tokens: `margin: 0` and `margin: 0px` are one declaration to the cascade.
typedef struct {
  const GMARK_CSS_Rule * a;
  const GMARK_CSS_Rule * b;
} rule_pair;

typedef struct {
  GMARK_Allocator * alloc;
  const GMARK_CSS_Registry * registry;
  rule_pair * stack;
  size_t sp, cap;
  GMARK_CSS_Serialize_Options so;
} shape;

static bool same_text(const GMARK_CSS_String * x, const GMARK_CSS_String * y) {
  return x->length == y->length && (x->length == 0 || memcmp(x->data, y->data, x->length) == 0);
}

/// A run of declarations as the compile reads it: the ones it keeps (it drops what the registry does not know, what is not valid for the property and what it cannot judge), each
/// with its name as written, its importance and its typed value written as the dump writes it.
typedef struct {
  const GMARK_CSS_Declaration * d;
  size_t n, i;
} run_iter;

static GMARK_CSS_Status next_kept(shape * sh, run_iter * it, const GMARK_CSS_Declaration ** decl, char ** text, size_t * length) {
  *decl = NULL;
  *text = NULL;
  *length = 0;
  while (it->i < it->n) {
    const GMARK_CSS_Declaration * d = &it->d[it->i++];
    GMARK_CSS_Property_Options po;
    memset(&po, 0, sizeof po);
    po.allocator = sh->alloc;
    GMARK_CSS_Property_Value pv;
    memset(&pv, 0, sizeof pv);
    GMARK_CSS_Status st = gmark_css_parse_property_declaration(sh->registry, d, &po, &pv);
    if (st == GMARK_CSS_E_UNSUPPORTED || (st == GMARK_CSS_OK && (pv.outcome == GMARK_CSS_PROP_RESULT_UNKNOWN || pv.outcome == GMARK_CSS_PROP_RESULT_INVALID))) {
      gmark_css_property_value_free(&pv);
      continue;
    }
    if (st == GMARK_CSS_OK) {
      st = gmark_css_property_value_serialize_buffer(&pv, &sh->so, text, length);
    }
    gmark_css_property_value_free(&pv);
    if (st == GMARK_CSS_OK) {
      *decl = d;
    }
    return st;
  }
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status same_run(shape * sh, const GMARK_CSS_Declaration * x, size_t nx, const GMARK_CSS_Declaration * y, size_t ny, bool * same) {
  run_iter ix = {x, nx, 0}, iy = {y, ny, 0};
  *same = true;
  for (;;) {
    const GMARK_CSS_Declaration *dx = NULL, *dy = NULL;
    char *tx = NULL, *ty = NULL;
    size_t lx = 0, ly = 0;
    GMARK_CSS_Status st = next_kept(sh, &ix, &dx, &tx, &lx);
    if (st == GMARK_CSS_OK) {
      st = next_kept(sh, &iy, &dy, &ty, &ly);
    }
    if (st == GMARK_CSS_OK) {
      if (!dx || !dy) {
        *same = !dx && !dy;
      }
      else {
        *same = same_text(&dx->name, &dy->name) && dx->important == dy->important && lx == ly && (lx == 0 || memcmp(tx, ty, lx) == 0);
      }
    }
    gmark_css_serialize_buffer_free(&sh->so, tx);
    gmark_css_serialize_buffer_free(&sh->so, ty);
    if (st != GMARK_CSS_OK) {
      *same = false;
      return st;
    }
    if (!*same || !dx) {
      return GMARK_CSS_OK;
    }
  }
}

static GMARK_CSS_Status push_pair(shape * sh, const GMARK_CSS_Rule * a, const GMARK_CSS_Rule * b) {
  if (sh->sp == sh->cap) {
    const size_t cap = sh->cap ? sh->cap * 2 : 16;
    rule_pair * grown = gmark_allocator_realloc(sh->alloc, sh->stack, cap * sizeof *grown);
    if (!grown) {
      return GMARK_CSS_E_OOM;
    }
    sh->stack = grown;
    sh->cap = cap;
  }
  sh->stack[sh->sp].a = a;
  sh->stack[sh->sp].b = b;
  sh->sp++;
  return GMARK_CSS_OK;
}

/// Whether the two nodes, and everything inside them, have the same shape and the same declarations. No recursion on the C stack.
static GMARK_CSS_Status same_shape(css_core * core, const GMARK_CSS_Rule * a, const GMARK_CSS_Rule * b, bool * same) {
  shape sh;
  memset(&sh, 0, sizeof sh);
  sh.alloc = &core->alloc;
  sh.registry = core->registry;
  sh.so = gmark_css_serialize_options_default();
  sh.so.allocator = &core->alloc;
  *same = false;
  GMARK_CSS_Status st = push_pair(&sh, a, b);
  bool ok = true;
  while (st == GMARK_CSS_OK && ok && sh.sp) {
    const rule_pair p = sh.stack[--sh.sp];
    const GMARK_CSS_Rule * x = p.a;
    const GMARK_CSS_Rule * y = p.b;
    if (x->kind != y->kind || !same_text(&x->name, &y->name) || x->has_block != y->has_block || x->rule_count != y->rule_count || x->content_count != y->content_count) {
      ok = false;
      break;
    }
    st = same_run(&sh, x->declarations, x->declaration_count, y->declarations, y->declaration_count, &ok);
    for (size_t i = 0; st == GMARK_CSS_OK && ok && i < x->rule_count; i++) {
      st = push_pair(&sh, &x->rules[i], &y->rules[i]);
    }
    for (size_t i = 0; st == GMARK_CSS_OK && ok && i < x->content_count; i++) {
      const GMARK_CSS_Block_Item * ix = &x->contents[i];
      const GMARK_CSS_Block_Item * iy = &y->contents[i];
      if (ix->kind != iy->kind) {
        ok = false;
      }
      else if (ix->kind == GMARK_CSS_ITEM_RULE) {
        st = push_pair(&sh, ix->rule, iy->rule);
      }
      else {
        st = same_run(&sh, ix->declarations, ix->declaration_count, iy->declarations, iy->declaration_count, &ok);
      }
    }
  }
  gmark_allocator_free(&core->alloc, sh.stack);
  *same = st == GMARK_CSS_OK && ok;
  return st;
}

/* ---- the sources ----------------------------------------------------------------------------------------------------------------------------- */

typedef struct {
  css_core * core;
  GMARK_CSS_Rule_Source * sources;
  css_rule ** live;               ///< By source: the top-level rule it is of.
  size_t count;
  GMARK_CSS_Tree ** trees;        ///< The trees of the reparsed rules, freed with the call.
  size_t ntrees;
  size_t cursor;                  ///< The import callback's place in `sources`.
  size_t levels;                  ///< Levels of imports below the sheet being compiled that are allowed.
  GMARK_CSS_Status error;         ///< The first failure of the import callback, which can only answer a sheet or none.
} snap_ctx;

static void ctx_free(snap_ctx * c) {
  GMARK_Allocator a = c->core->alloc;
  for (size_t i = 0; i < c->ntrees; i++) {
    gmark_css_tree_free(c->trees[i]);
  }
  gmark_allocator_free(&a, c->trees);
  gmark_allocator_free(&a, c->sources);
  gmark_allocator_free(&a, c->live);
  memset(c, 0, sizeof *c);
}

/// The tree of the parse of the rule's own `cssText`, read in the place the rule is in, with the longhands the text can only write empty put back (css_pending.h). `*lost`, when asked for,
/// says whether there were any.
static GMARK_CSS_Status reparse(snap_ctx * c, css_rule * r, GMARK_CSS_Rule_Source * out, bool * lost) {
  css_core * core = c->core;
  char * text = NULL;
  size_t length = 0;
  css_lost_list pending;
  css_lost_init(&pending, &core->alloc);
  css_exact_numbers_enter();   /* the text is read again and not shown: a number the page gave keeps every digit */
  GMARK_CSS_Status st = css_rule_text_pending(r, &text, &length, &pending);
  css_exact_numbers_leave();
  if (st != GMARK_CSS_OK) {
    css_lost_free(&pending);
    return st;
  }
  css_insert_ctx ctx;
  GMARK_CSSOM_Rule_Kind parent_kind;
  GMARK_CSS_Rule synthetic;
  css_rule_own_ctx(r, &ctx, &parent_kind, &synthetic);
  GMARK_CSS_Tree * tree = NULL;
  bool syntax = false;
  st = css_parse_inserted(core, &ctx, text, length, &tree, &syntax);
  gmark_cssom_buffer_free(&core->alloc, text);
  if (st == GMARK_CSS_OK && syntax) {
    st = GMARK_CSS_E_INTERNAL;   /* the serialization of a rule is a fixed point of the parse; not reaching it is a defect */
  }
  else if (st == GMARK_CSS_OK) {
    st = css_pending_patch(core->registry, tree, &pending);
    if (st != GMARK_CSS_OK) {
      gmark_css_tree_free(tree);
    }
  }
  if (lost) {
    *lost = pending.count != 0;
  }
  css_lost_free(&pending);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  c->trees[c->ntrees++] = tree;
  out->tree = tree;
  out->rule = &tree->rules[0];
  out->source_id = 0;   /* the bytes it indexes are gone with the call */
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status build_sources(snap_ctx * c, css_sheet * sheet) {
  css_core * core = c->core;
  GMARK_Allocator a = core->alloc;
  const size_t n = sheet->rules.count;
  if (n == 0) {
    return GMARK_CSS_OK;
  }
  c->sources = gmark_allocator_calloc(&a, n, sizeof *c->sources);
  c->live = gmark_allocator_calloc(&a, n, sizeof *c->live);
  c->trees = gmark_allocator_calloc(&a, n, sizeof *c->trees);
  if (!c->sources || !c->live || !c->trees) {
    return GMARK_CSS_E_OOM;
  }
  size_t i = 0;
  for (css_rule * r = css_rule_list_first(&sheet->rules); r; r = css_rule_list_next(r), i++) {
    if (i >= n) {
      return GMARK_CSS_E_INTERNAL;
    }
    c->live[i] = r;
    c->count = i + 1;
    const bool own = !r->mod && r->node && r->source && r->source->tree && r->canon != CANON_NO;
    if (own && r->canon == CANON_UNKNOWN) {
      /* once, for a rule that has not been changed: is its own syntax what its serialization reads back as? */
      bool lost = false;
      GMARK_CSS_Status st = reparse(c, r, &c->sources[i], &lost);
      if (st != GMARK_CSS_OK) {
        return st;
      }
      bool same = false;
      st = same_shape(core, r->node, c->sources[i].rule, &same);
      /* a text that cannot say what the rule holds (`margin: var(--m); margin-top: 1px`) does not read back as the syntax does; the syntax of a rule no mutation has touched is what it is */
      same = same || lost;
      if (st != GMARK_CSS_OK) {
        return st;
      }
      core->counters.snapshot_rules_checked++;
      r->canon = same ? CANON_YES : CANON_NO;
      if (!same) {
        core->counters.snapshot_rules_reparsed++;
        continue;   /* the tree of the text is the source */
      }
      /* the node it is: the tree of the text is needed no more, and is freed with the call */
    }
    if (own) {
      c->sources[i].tree = r->source->tree;
      c->sources[i].rule = r->node;
      c->sources[i].source_id = r->source->id;
      core->counters.snapshot_rules_reused++;
    }
    else {
      const GMARK_CSS_Status st = reparse(c, r, &c->sources[i], NULL);
      if (st != GMARK_CSS_OK) {
        return st;
      }
      core->counters.snapshot_rules_reparsed++;
    }
  }
  return GMARK_CSS_OK;
}

/* ---- the @property rules -------------------------------------------------------------------------------------------------------------------- */

/// Whether a rule of the sheet matters to the reader of `@property` rules (css_at_property.h): the rule itself, a group rule it enters, and an `@layer` rule of either form (a statement
/// puts layers in their order, which orders the rules).
static bool can_hold_property(const css_rule * r) {
  switch (r->kind) {
    case GMARK_CSSOM_RULE_PROPERTY:
    case GMARK_CSSOM_RULE_LAYER:
    case GMARK_CSSOM_RULE_MEDIA:
    case GMARK_CSSOM_RULE_SUPPORTS:
    case GMARK_CSSOM_RULE_CONTAINER:
    case GMARK_CSSOM_RULE_SCOPE:
    case GMARK_CSSOM_RULE_STARTING_STYLE:
    case GMARK_CSSOM_RULE_WHEN:
    case GMARK_CSSOM_RULE_ELSE:
      return true;
    default:
      return false;
  }
}

typedef bool (*holds_fn)(const css_rule * r);

/// The nodes of the rules of a sheet that `holds` wants, in order: a rule not changed since it was read is its own node, a changed one is read again from its text (`c` keeps those trees; ctx_free() it).
static GMARK_CSS_Status gather_nodes(css_core * core, css_sheet * sheet, holds_fn holds, snap_ctx * c, const GMARK_CSS_Rule *** out, size_t * count) {
  GMARK_Allocator a = core->alloc;
  const GMARK_CSS_Rule ** nodes = NULL;
  size_t n = 0, cap = 0;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  bool chain = false;   /* the rule before is a rule of a conditional rule chain */
  for (css_rule * r = css_rule_list_first(&sheet->rules); r && st == GMARK_CSS_OK; r = css_rule_list_next(r)) {
    /* an @else that is in no chain is invalid. It is left out here, where the rules before it can be seen: the ones `holds` passes over are not in what is read */
    const bool orphan = r->kind == GMARK_CSSOM_RULE_ELSE && !chain;
    chain = r->kind == GMARK_CSSOM_RULE_WHEN || r->kind == GMARK_CSSOM_RULE_MEDIA || r->kind == GMARK_CSSOM_RULE_SUPPORTS || r->kind == GMARK_CSSOM_RULE_CONTAINER ||
        (r->kind == GMARK_CSSOM_RULE_ELSE && chain);
    if (orphan || !holds(r)) {
      continue;
    }
    if (n == cap) {
      const size_t grown = cap ? cap * 2 : 8;
      const GMARK_CSS_Rule ** bigger = gmark_allocator_realloc(&a, (void *)nodes, grown * sizeof *nodes);
      if (!bigger) {
        st = GMARK_CSS_E_OOM;
        break;
      }
      nodes = bigger;
      cap = grown;
    }
    if (!r->mod && r->node && r->source && r->source->tree) {
      nodes[n++] = r->node;   /* not changed since it was read: its node is what it is */
      continue;
    }
    if (!c->trees) {
      c->trees = gmark_allocator_calloc(&a, sheet->rules.count, sizeof *c->trees);
      if (!c->trees) {
        st = GMARK_CSS_E_OOM;
        break;
      }
    }
    GMARK_CSS_Rule_Source src;
    memset(&src, 0, sizeof src);
    st = reparse(c, r, &src, NULL);
    if (st == GMARK_CSS_OK) {
      nodes[n++] = src.rule;
    }
  }
  if (st != GMARK_CSS_OK) {
    gmark_allocator_free(&a, (void *)nodes);
    return st;
  }
  *out = nodes;
  *count = n;
  return GMARK_CSS_OK;
}

/* ---- a sheet and what it imports --------------------------------------------------------------------------------------------------------------- */

static GMARK_CSS_Status import_attribute(css_rule * rule, const char * name, char ** out, size_t * length, bool * is_null);

/// Whether the conditions of an `@import` hold: `supports()`, then the media queries.
static GMARK_CSS_Status import_holds(css_core * core, css_rule * rule, bool * yes) {
  *yes = false;
  char * supports = NULL;
  char * media = NULL;
  size_t supports_n = 0, media_n = 0;
  bool supports_null = true;
  bool holds = true;
  GMARK_CSS_Status st = import_attribute(rule, "supportsText", &supports, &supports_n, &supports_null);
  if (st == GMARK_CSS_OK && !supports_null) {
    st = gmark_css_conditions_supports_text(core->conditions, supports ? supports : "", supports_n, &holds);
  }
  if (st == GMARK_CSS_OK && holds) {
    st = css_rule_media_text(rule, &media, &media_n);
  }
  if (st == GMARK_CSS_OK && holds && media_n) {
    GMARK_CSS_Media_Options mo = gmark_css_media_options_default();
    mo.allocator = &core->alloc;
    mo.parse.max_input_bytes = core->config.max_input_bytes;
    GMARK_CSS_Media_List * list = NULL;
    st = gmark_css_media_list_parse(media, media_n, &mo, &list, NULL);
    if (st == GMARK_CSS_OK) {
      st = gmark_css_conditions_matches_list(core->conditions, list, NULL, &holds);
    }
    gmark_css_media_list_free(list);
  }
  gmark_cssom_buffer_free(&core->alloc, supports);
  gmark_cssom_buffer_free(&core->alloc, media);
  if (st == GMARK_CSS_OK) {
    *yes = holds;
  }
  return st;
}

/// A reader of one kind of at-rule: which rules it looks at, and the set it puts them in.
typedef struct {
  css_core * core;
  holds_fn holds;
  void * user;
  /// The rules of one sheet, or of one part of it (`new_sheet` false for a further part), that are in the layer `layer`.
  GMARK_CSS_Status (*add)(void * user, const GMARK_CSS_Rule * const * nodes, size_t count, GMARK_CSS_Layer_Id layer, bool new_sheet);
  /// Declare the layer of an `@import` under `parent`.
  GMARK_CSS_Status (*import_layer)(void * user, GMARK_CSS_Layer_Id parent, const char * name, size_t length, GMARK_CSS_Layer_Id * out, bool * valid);
  /// NULL, or where the trees of the rules read again are to live, for a set that points into them: a new context for each sheet read.
  snap_ctx * (*keep)(void * user);
  /// NULL, or told the live sheet whose rules the next `add` gives.
  GMARK_CSS_Status (*sheet)(void * user, const css_sheet * sheet);
} sheet_reader;

/* ---- a compiled sheet (the user-agent and user origins) ----------------------------------------------------------------------------------------- */

/// Whether the conditions of an `@import` of a compiled sheet hold: `supports()`, then the media queries.
static GMARK_CSS_Status compiled_import_holds(css_core * core, const GMARK_CSS_Sheet * sheet, uint32_t node, bool * yes) {
  *yes = true;
  if (!node) {
    return GMARK_CSS_OK;
  }
  const sheet_cond * c = &sheet->conds[node - 1];
  GMARK_CSS_Status st = GMARK_CSS_OK;
  if (c->list2) {
    GMARK_CSS_Tristate t = GMARK_CSS_TRI_UNKNOWN;
    st = gmark_css_conditions_evaluate_supports(core->conditions, c->list2, NULL, &t);
    *yes = t == GMARK_CSS_TRI_TRUE;
  }
  if (st == GMARK_CSS_OK && *yes && c->list) {
    st = gmark_css_conditions_matches_list(core->conditions, c->list, NULL, yes);
  }
  return st;
}

/// The rules `first` to `end` of a compiled sheet's kept rules, in the layer `layer`.
static GMARK_CSS_Status add_compiled(const sheet_reader * rd, const GMARK_CSS_Sheet * sheet, size_t first, size_t end, GMARK_CSS_Layer_Id layer, bool new_sheet) {
  if (end <= first) {
    return GMARK_CSS_OK;
  }
  GMARK_Allocator a = rd->core->alloc;
  const GMARK_CSS_Rule ** nodes = gmark_allocator_malloc(&a, (end - first) * sizeof *nodes);
  if (!nodes) {
    return GMARK_CSS_E_OOM;
  }
  for (size_t i = first; i < end; i++) {
    nodes[i - first] = sheet->named[i].rule;
  }
  const GMARK_CSS_Status st = rd->add(rd->user, nodes, end - first, layer, new_sheet);
  gmark_allocator_free(&a, (void *)nodes);
  return st;
}

/// read_levels() of a compiled sheet, which kept what that needs (css_sheet_internal.h). The compile bounded the depth of the imports.
static GMARK_CSS_Status read_compiled(const sheet_reader * rd, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Layer_Id layer) {
  const size_t head = sheet->nnamed_imports ? sheet->nnamed_head : 0;
  GMARK_CSS_Status st = add_compiled(rd, sheet, 0, head, layer, true);
  for (size_t k = 0; st == GMARK_CSS_OK && k < sheet->nnamed_imports; k++) {
    const sheet_named_import * import = &sheet->named_imports[k];
    if (import->child == SHEET_NO_IMPORT && !import->layered) {
      continue;
    }
    bool yes = false;
    st = compiled_import_holds(rd->core, sheet, import->cond, &yes);
    GMARK_CSS_Layer_Id inner = layer;
    bool valid = true;
    if (st == GMARK_CSS_OK && yes && import->layered) {
      st = rd->import_layer(rd->user, layer, import->layer, import->layer_length, &inner, &valid);
    }
    if (st == GMARK_CSS_OK && yes && valid && import->child != SHEET_NO_IMPORT) {
      st = read_compiled(rd, sheet->imports[import->child], inner);
    }
  }
  return st == GMARK_CSS_OK ? add_compiled(rd, sheet, head, sheet->nnamed, layer, !head) : st;
}

/// The held rules of a sheet that stand before its first `@import`: `@layer` statements, which order the layers before the imports do.
static size_t before_imports(const css_sheet * sheet, holds_fn holds) {
  size_t n = 0;
  for (const css_rule * r = css_rule_list_first(&sheet->rules); r && r->kind != GMARK_CSSOM_RULE_IMPORT; r = css_rule_list_next(r)) {
    n += holds(r);
  }
  return n;
}

/// Read a sheet, in the layer `layer`, and the sheets it imports, in the order they cascade in: the `@layer` statements before the imports, then each imported sheet whose `@import` conditions
/// hold, in the import's layer, then the sheet's other rules. The layer of an import whose conditions hold is declared whether or not it has a sheet ("The layer is added to the layer order
/// even if the import fails to load the stylesheet, but is subject to any import conditions"). The `disabled` flag of an imported sheet is not looked at: it takes part as the rules of the sheet
/// that imports it do, which is what the cascade does and what Chromium and Firefox do (CSSOM does not say what the flag does to an imported sheet).
static GMARK_CSS_Status read_levels(const sheet_reader * rd, css_sheet * sheet, GMARK_CSS_Layer_Id layer, size_t levels) {
  css_core * core = rd->core;
  snap_ctx local;
  snap_ctx * c = rd->keep ? rd->keep(rd->user) : &local;
  if (!c) {
    return GMARK_CSS_E_OOM;
  }
  memset(c, 0, sizeof *c);
  c->core = core;
  const GMARK_CSS_Rule ** nodes = NULL;
  size_t n = 0;
  GMARK_CSS_Status st = gather_nodes(core, sheet, rd->holds, c, &nodes, &n);
  size_t imports[4];
  css_rule_list_totals(&sheet->rules, imports);
  size_t first = 0;
  bool new_sheet = true;
  if (st == GMARK_CSS_OK && imports[CSS_CLASS_IMPORT]) {
    first = before_imports(sheet, rd->holds);
    if (first > n) {
      first = n;
    }
    if (first) {
      st = rd->sheet ? rd->sheet(rd->user, sheet) : GMARK_CSS_OK;
      st = st == GMARK_CSS_OK ? rd->add(rd->user, nodes, first, layer, true) : st;
      new_sheet = false;
    }
  }
  for (size_t k = 0; st == GMARK_CSS_OK && k < imports[CSS_CLASS_IMPORT]; k++) {
    css_rule * r = (css_rule *)css_rule_list_nth_of_class(&sheet->rules, CSS_CLASS_IMPORT, k);
    if (!r) {
      continue;
    }
    char * name = NULL;
    size_t name_n = 0;
    bool unlayered = true;
    st = import_attribute(r, "layerName", &name, &name_n, &unlayered);
    bool yes = false;
    if (st == GMARK_CSS_OK && (r->import_sheet || !unlayered)) {
      st = import_holds(core, r, &yes);
    }
    GMARK_CSS_Layer_Id inner = layer;
    bool valid = true;
    if (st == GMARK_CSS_OK && yes && !unlayered) {
      st = rd->import_layer(rd->user, layer, name ? name : "", name_n, &inner, &valid);
    }
    gmark_cssom_buffer_free(&core->alloc, name);
    if (st != GMARK_CSS_OK || !yes || !valid || !r->import_sheet) {
      continue;
    }
    if (levels == 0) {
      st = GMARK_CSS_E_LIMIT_RULE_NESTING;
      break;
    }
    st = read_levels(rd, r->import_sheet, inner, levels - 1);
  }
  if (st == GMARK_CSS_OK && n > first) {
    st = rd->sheet ? rd->sheet(rd->user, sheet) : GMARK_CSS_OK;
    st = st == GMARK_CSS_OK ? rd->add(rd->user, nodes + first, n - first, layer, new_sheet) : st;
  }
  gmark_allocator_free(&core->alloc, (void *)nodes);
  if (!rd->keep) {
    ctx_free(c);
  }
  return st;
}

/// Whether a sheet or one it imports has an `@private` rule or an `@apply` rule anywhere: the style rules of a sheet that has neither have no private property (a mixin's parameter is one), and the sheet is not
/// compiled for them.
static bool sheet_has_private(const css_sheet * sheet, size_t levels) {
  css_rule * r = css_rule_list_first(&sheet->rules);
  while (r) {
    if (r->kind == GMARK_CSSOM_RULE_APPLY ||
        (r->kind == GMARK_CSSOM_RULE_PRESERVED && r->node && r->node->kind == GMARK_CSS_RULE_AT && css_ascii_ieq(&r->node->name, "private"))) {
      return true;
    }
    if (r->rules.count) {
      r = css_rule_list_first(&r->rules);
      continue;
    }
    while (r) {
      css_rule * next = css_rule_list_next(r);
      if (next) {
        r = next;
        break;
      }
      css_obj * owner = r->list ? r->list->owner : NULL;
      r = owner && owner != &sheet->obj ? css_rule_from_obj(owner) : NULL;
    }
  }
  size_t imports[4];
  css_rule_list_totals(&sheet->rules, imports);
  for (size_t k = 0; levels && k < imports[CSS_CLASS_IMPORT]; k++) {
    const css_rule * import = css_rule_list_nth_of_class(&sheet->rules, CSS_CLASS_IMPORT, k);
    if (import && import->import_sheet && sheet_has_private(import->import_sheet, levels - 1)) {
      return true;
    }
  }
  return false;
}

static GMARK_CSS_Status snapshot(css_sheet * sheet, size_t levels, GMARK_CSS_Sheet ** out);

/// The set of the registrations, made on its first use.
static GMARK_CSS_Status property_set(css_core * core, GMARK_CSS_At_Property_Set ** set) {
  if (*set) {
    return GMARK_CSS_OK;
  }
  GMARK_Allocator a = core->alloc;
  GMARK_CSS_At_Property_Options o = gmark_css_at_property_options_default();
  o.allocator = &a;
  o.user = core->conditions;
  o.active_status = gmark_css_conditions_active_rule_status;
  return gmark_css_at_property_set_new(core->registry, &o, set);
}

typedef struct {
  css_core * core;
  GMARK_CSS_At_Property_Set ** set;
  GMARK_CSS_Origin origin;
} property_reader;

static GMARK_CSS_Status add_properties(void * user, const GMARK_CSS_Rule * const * nodes, size_t count, GMARK_CSS_Layer_Id layer, bool new_sheet) {
  property_reader * p = user;
  const GMARK_CSS_Status st = property_set(p->core, p->set);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  css_at_property_set_origin(*p->set, p->origin);
  return css_at_property_collect_in_layer(*p->set, nodes, count, layer, new_sheet);
}

static GMARK_CSS_Status property_layer(void * user, GMARK_CSS_Layer_Id parent, const char * name, size_t length, GMARK_CSS_Layer_Id * out, bool * valid) {
  property_reader * p = user;
  const GMARK_CSS_Status st = property_set(p->core, p->set);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  css_at_property_set_origin(*p->set, p->origin);
  return css_at_property_import_layer(*p->set, parent, name, length, out, valid);
}

GMARK_CSS_Status css_sheet_collect_properties(css_core * core, css_sheet * sheet, GMARK_CSS_At_Property_Set ** set) {
  property_reader p = {core, set, GMARK_CSS_ORIGIN_AUTHOR};
  const sheet_reader rd = {core, can_hold_property, &p, add_properties, property_layer, NULL, NULL};
  GMARK_CSS_Status st = read_levels(&rd, sheet, GMARK_CSS_LAYER_NONE, depth_of(sheet));
  if (st == GMARK_CSS_OK && sheet_has_private(sheet, depth_of(sheet))) {
    /* the registrations of the private properties (`@property` inside `@private`) are the compiled sheet's: the names it gave them are its own */
    GMARK_CSS_Sheet * snap = NULL;
    st = snapshot(sheet, depth_of(sheet), &snap);
    if (st == GMARK_CSS_OK) {
      st = property_set(core, set);
    }
    if (st == GMARK_CSS_OK) {
      GMARK_CSS_At_Property_Result res;
      st = gmark_css_at_property_collect_private(*set, snap, &res);
    }
    gmark_css_sheet_free(snap);
  }
  return st;
}

/// Whether a compiled sheet or one it imports registers private properties.
static bool compiled_has_private(const GMARK_CSS_Sheet * sheet) {
  if (sheet->npregs) {
    return true;
  }
  for (size_t i = 0; i < sheet->nimports; i++) {
    if (compiled_has_private(sheet->imports[i])) {
      return true;
    }
  }
  return false;
}

GMARK_CSS_Status css_compiled_collect_properties(css_core * core, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin, GMARK_CSS_At_Property_Set ** set) {
  property_reader p = {core, set, origin};
  const sheet_reader rd = {core, NULL, &p, add_properties, property_layer, NULL, NULL};
  GMARK_CSS_Status st = read_compiled(&rd, sheet, GMARK_CSS_LAYER_NONE);
  if (st == GMARK_CSS_OK && compiled_has_private(sheet)) {
    st = property_set(core, set);
    if (st == GMARK_CSS_OK) {
      css_at_property_set_origin(*set, origin);
      GMARK_CSS_At_Property_Result res;
      st = gmark_css_at_property_collect_private(*set, sheet, &res);
    }
  }
  /* the set reads the author's sheets next unless told otherwise */
  if (*set) {
    css_at_property_set_origin(*set, GMARK_CSS_ORIGIN_AUTHOR);
  }
  return st;
}

/* ---- the @function rules -------------------------------------------------------------------------------------------------------------------------- */

/// Whether a rule of the sheet matters to the reader of `@function` rules (css_custom_function.h): the rule itself (a preserved at-rule), and what matters to `@property`.
static bool can_hold_function(const css_rule * r) {
  return r->kind == GMARK_CSSOM_RULE_PRESERVED || r->kind == GMARK_CSSOM_RULE_FUNCTION || can_hold_property(r);
}

typedef struct {
  css_core * core;
  uint32_t context;
  GMARK_CSS_Function_Set ** set;
  GMARK_CSS_Origin origin;
} function_reader;

/// The set of the functions, made on its first use, reading the tree scope of the sheet: "The name of a @function rule is a tree-scoped name".
static GMARK_CSS_Status function_set(function_reader * f) {
  GMARK_CSS_Status st = GMARK_CSS_OK;
  if (!*f->set) {
    GMARK_Allocator a = f->core->alloc;
    GMARK_CSS_Function_Options o = gmark_css_function_options_default();
    o.allocator = &a;
    o.user = f->core->conditions;
    o.active_status = gmark_css_conditions_active_rule_status;
    o.own_rules = true;   /* the trees here are the sheets' and the snapshots', and a context that borrows the set outlives them */
    st = gmark_css_function_set_new(f->core->registry, &o, f->set);
  }
  if (st != GMARK_CSS_OK) {
    return st;
  }
  css_function_set_origin(*f->set, f->origin);
  return gmark_css_function_set_context(*f->set, f->context);
}

static GMARK_CSS_Status add_functions(void * user, const GMARK_CSS_Rule * const * nodes, size_t count, GMARK_CSS_Layer_Id layer, bool new_sheet) {
  function_reader * f = user;
  const GMARK_CSS_Status st = function_set(f);
  return st != GMARK_CSS_OK ? st : css_function_collect_in_layer(*f->set, nodes, count, layer, new_sheet);
}

static GMARK_CSS_Status function_layer(void * user, GMARK_CSS_Layer_Id parent, const char * name, size_t length, GMARK_CSS_Layer_Id * out, bool * valid) {
  function_reader * f = user;
  const GMARK_CSS_Status st = function_set(f);
  return st != GMARK_CSS_OK ? st : css_function_import_layer(*f->set, parent, name, length, out, valid);
}

GMARK_CSS_Status css_sheet_collect_functions(css_core * core, css_sheet * sheet, uint32_t context, GMARK_CSS_Function_Set ** set) {
  function_reader f = {core, context, set, GMARK_CSS_ORIGIN_AUTHOR};
  const sheet_reader rd = {core, can_hold_function, &f, add_functions, function_layer, NULL, NULL};
  return read_levels(&rd, sheet, GMARK_CSS_LAYER_NONE, depth_of(sheet));
}

GMARK_CSS_Status css_compiled_collect_functions(css_core * core, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin, GMARK_CSS_Function_Set ** set) {
  function_reader f = {core, 0, set, origin};   /* a sheet of these origins is the document's: no tree scope's own */
  const sheet_reader rd = {core, NULL, &f, add_functions, function_layer, NULL, NULL};
  return read_compiled(&rd, sheet, GMARK_CSS_LAYER_NONE);
}

/* ---- the @mixin rules ----------------------------------------------------------------------------------------------------------------------------- */

/// Whether a rule of the sheet matters to the reader of `@mixin` rules (css_custom_function.h): the rule itself, a group rule it enters, and an `@layer` rule of either form.
static bool can_hold_mixin(const css_rule * r) {
  return r->kind == GMARK_CSSOM_RULE_MIXIN || can_hold_property(r);
}

struct css_mixin_scan {
  css_core * core;
  GMARK_CSS_Function_Set * set;
  snap_ctx ** ctxs;               ///< The trees of the rules read again, one context for each sheet read: the set's rules point into them.
  size_t nctx, capctx;
};

GMARK_CSS_Status css_mixin_scan_new(css_core * core, css_mixin_scan ** out) {
  GMARK_Allocator a = core->alloc;
  css_mixin_scan * scan = gmark_allocator_calloc(&a, 1, sizeof *scan);
  if (!scan) {
    return GMARK_CSS_E_OOM;
  }
  scan->core = core;
  GMARK_CSS_Function_Options o = gmark_css_function_options_default();
  o.allocator = &a;
  o.mixins = true;
  o.no_functions = true;
  /* the document's conditions say which conditional group rules are entered, and so which mixins and layers there are; its live sheets are compiled again when the conditions change
     (css_index_dependency()) */
  o.user = core->conditions;
  o.active_status = gmark_css_conditions_active_rule_status;
  const GMARK_CSS_Status st = gmark_css_function_set_new(core->registry, &o, &scan->set);
  if (st != GMARK_CSS_OK) {
    gmark_allocator_free(&a, scan);
    return st;
  }
  *out = scan;
  return GMARK_CSS_OK;
}

void css_mixin_scan_free(css_mixin_scan * scan) {
  if (!scan) {
    return;
  }
  GMARK_Allocator a = scan->core->alloc;
  gmark_css_function_set_free(scan->set);
  for (size_t i = 0; i < scan->nctx; i++) {
    ctx_free(scan->ctxs[i]);
    gmark_allocator_free(&a, scan->ctxs[i]);
  }
  gmark_allocator_free(&a, scan->ctxs);
  gmark_allocator_free(&a, scan);
}

const GMARK_CSS_Function_Set * css_mixin_scan_set(const css_mixin_scan * scan) {
  return scan ? scan->set : NULL;
}

/// A context the scan keeps until it is freed: the set's rules point into the trees of the rules that were read again.
static snap_ctx * mixin_keep(void * user) {
  css_mixin_scan * scan = user;
  GMARK_Allocator a = scan->core->alloc;
  if (scan->nctx == scan->capctx) {
    const size_t cap = scan->capctx ? scan->capctx * 2 : 4;
    snap_ctx ** grown = gmark_allocator_realloc(&a, scan->ctxs, cap * sizeof *grown);
    if (!grown) {
      return NULL;
    }
    scan->ctxs = grown;
    scan->capctx = cap;
  }
  snap_ctx * c = gmark_allocator_calloc(&a, 1, sizeof *c);
  if (!c) {
    return NULL;
  }
  c->core = scan->core;
  scan->ctxs[scan->nctx++] = c;
  return c;
}

static GMARK_CSS_Status add_mixins(void * user, const GMARK_CSS_Rule * const * nodes, size_t count, GMARK_CSS_Layer_Id layer, bool new_sheet) {
  css_mixin_scan * scan = user;
  return css_function_collect_in_layer(scan->set, nodes, count, layer, new_sheet);
}

static GMARK_CSS_Status mixin_layer(void * user, GMARK_CSS_Layer_Id parent, const char * name, size_t length, GMARK_CSS_Layer_Id * out, bool * valid) {
  css_mixin_scan * scan = user;
  return css_function_import_layer(scan->set, parent, name, length, out, valid);
}

GMARK_CSS_Status css_mixin_scan_enter(css_mixin_scan * scan, uint32_t context, uint32_t parent, bool home) {
  GMARK_CSS_Status st = gmark_css_function_set_context(scan->set, context);
  if (st == GMARK_CSS_OK && context != 0) {
    st = gmark_css_function_set_link(scan->set, context, parent);
  }
  if (st == GMARK_CSS_OK && home) {
    st = gmark_css_function_set_home(scan->set, context);
  }
  return st;
}

GMARK_CSS_Status css_mixin_scan_compiled(css_mixin_scan * scan, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin) {
  GMARK_CSS_Status st = gmark_css_function_set_context(scan->set, 0);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  const sheet_reader rd = {scan->core, NULL, scan, add_mixins, mixin_layer, NULL, NULL};
  css_function_set_origin(scan->set, origin);
  st = read_compiled(&rd, sheet, GMARK_CSS_LAYER_NONE);
  css_function_set_origin(scan->set, GMARK_CSS_ORIGIN_AUTHOR);
  return st;
}

GMARK_CSS_Status css_mixin_scan_sheet(css_mixin_scan * scan, css_sheet * sheet) {
  const sheet_reader rd = {scan->core, can_hold_mixin, scan, add_mixins, mixin_layer, mixin_keep, NULL};
  return read_levels(&rd, sheet, GMARK_CSS_LAYER_NONE, depth_of(sheet));
}

/* ---- the @keyframes rules ------------------------------------------------------------------------------------------------------------------------- */

/// Whether a rule of the sheet matters to the reader of `@keyframes` rules: the rule itself, a group rule it enters, and an `@layer` rule (a statement puts layers in their order, which orders the rules).
static bool can_hold_keyframes(const css_rule * r) {
  return r->kind == GMARK_CSSOM_RULE_KEYFRAMES || can_hold_property(r);
}

typedef enum { WANT_KEYFRAMES, WANT_COUNTER_STYLES, WANT_RESOURCES, WANT_CUSTOM_MEDIA } atrule_want;

typedef struct {
  css_core * core;
  uint32_t context;
  atrule_want want;                 ///< Which rules the set holds.
  GMARK_CSS_Atrule_Set ** set;
  GMARK_CSS_Origin origin;
} atrule_reader;

static GMARK_CSS_Status atrule_set(atrule_reader * r) {
  if (*r->set) {
    return GMARK_CSS_OK;
  }
  GMARK_Allocator a = r->core->alloc;
  GMARK_CSS_Atrule_Set_Options o = gmark_css_atrule_set_options_default();
  o.allocator = &a;
  o.conditions = r->core->conditions;
  o.keyframes_only = r->want == WANT_KEYFRAMES;
  o.context = r->context;
  const GMARK_CSS_Status st = gmark_css_atrule_set_new(r->core->registry, &o, r->set);
  if (st == GMARK_CSS_OK && r->want == WANT_COUNTER_STYLES) {
    css_atrule_set_only_counter_styles(*r->set);
  }
  if (st == GMARK_CSS_OK && r->want == WANT_RESOURCES) {
    css_atrule_set_only_resources(*r->set);
  }
  if (st == GMARK_CSS_OK && r->want == WANT_CUSTOM_MEDIA) {
    css_atrule_set_only_custom_media(*r->set);
  }
  return st;
}

static GMARK_CSS_Status add_atrules(void * user, const GMARK_CSS_Rule * const * nodes, size_t count, GMARK_CSS_Layer_Id layer, bool new_sheet) {
  (void)new_sheet;
  atrule_reader * r = user;
  const GMARK_CSS_Status st = atrule_set(r);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  css_atrule_set_origin(*r->set, r->origin);
  return css_atrule_set_add_rules_in_layer(*r->set, nodes, count, layer);
}

static GMARK_CSS_Status atrule_layer(void * user, GMARK_CSS_Layer_Id parent, const char * name, size_t length, GMARK_CSS_Layer_Id * out, bool * valid) {
  atrule_reader * r = user;
  const GMARK_CSS_Status st = atrule_set(r);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  css_atrule_set_origin(*r->set, r->origin);
  return css_atrule_set_import_layer(*r->set, parent, name, length, out, valid);
}

/// The base URL of the sheet whose rules come next.
static GMARK_CSS_Status atrule_sheet(void * user, const css_sheet * sheet) {
  atrule_reader * r = user;
  const GMARK_CSS_Status st = atrule_set(r);
  return st != GMARK_CSS_OK ? st : gmark_css_atrule_set_set_base_url(*r->set, sheet->base_url);
}

GMARK_CSS_Status css_sheet_collect_keyframes(css_core * core, css_sheet * sheet, uint32_t context, GMARK_CSS_Atrule_Set ** set) {
  atrule_reader r = {core, context, WANT_KEYFRAMES, set, GMARK_CSS_ORIGIN_AUTHOR};
  const sheet_reader rd = {core, can_hold_keyframes, &r, add_atrules, atrule_layer, NULL, atrule_sheet};
  return read_levels(&rd, sheet, GMARK_CSS_LAYER_NONE, depth_of(sheet));
}

/* ---- the @counter-style rules --------------------------------------------------------------------------------------------------------------------- */

/// A rule that matters to the reader of `@counter-style` rules: the rule itself, a group rule it enters, and `@layer`.
static bool can_hold_counter_style(const css_rule * r) {
  return r->kind == GMARK_CSSOM_RULE_COUNTER_STYLE || (r->kind != GMARK_CSSOM_RULE_PROPERTY && can_hold_property(r));
}

GMARK_CSS_Status css_sheet_collect_counter_styles(css_core * core, css_sheet * sheet, uint32_t context, GMARK_CSS_Atrule_Set ** set) {
  atrule_reader r = {core, context, WANT_COUNTER_STYLES, set, GMARK_CSS_ORIGIN_AUTHOR};
  const sheet_reader rd = {core, can_hold_counter_style, &r, add_atrules, atrule_layer, NULL, NULL};
  return read_levels(&rd, sheet, GMARK_CSS_LAYER_NONE, depth_of(sheet));
}

/* ---- the @custom-media rules ---------------------------------------------------------------------------------------------------------------------- */

static bool can_hold_custom_media(const css_rule * r) {
  return r->kind == GMARK_CSSOM_RULE_CUSTOM_MEDIA || (r->kind != GMARK_CSSOM_RULE_PROPERTY && can_hold_property(r));
}

GMARK_CSS_Status css_sheet_collect_custom_media(css_core * core, css_sheet * sheet, GMARK_CSS_Atrule_Set ** set) {
  atrule_reader r = {core, 0, WANT_CUSTOM_MEDIA, set, GMARK_CSS_ORIGIN_AUTHOR};
  const sheet_reader rd = {core, can_hold_custom_media, &r, add_atrules, atrule_layer, NULL, NULL};
  return read_levels(&rd, sheet, GMARK_CSS_LAYER_NONE, depth_of(sheet));
}

/* ---- the @location rules -------------------------------------------------------------------------------------------------------------------------- */

typedef struct {
  GMARK_CSS_Locations * set;
  const char * base_url; ///< Of the sheet whose rules the next `add` gives.
} location_reader;

static bool can_hold_location(const css_rule * r) {
  return r->kind == GMARK_CSSOM_RULE_PRESERVED;
}

static GMARK_CSS_Status add_locations(void * user, const GMARK_CSS_Rule * const * nodes, size_t count, GMARK_CSS_Layer_Id layer, bool new_sheet) {
  (void)layer;
  (void)new_sheet;
  location_reader * r = user;
  return gmark_css_locations_add_rules(r->set, nodes, count, r->base_url);
}

/* `@location` is not placed in layers: an import's layer changes nothing. */
static GMARK_CSS_Status location_layer(void * user, GMARK_CSS_Layer_Id parent, const char * name, size_t length, GMARK_CSS_Layer_Id * out, bool * valid) {
  (void)user;
  (void)name;
  (void)length;
  *out = parent;
  *valid = true;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status location_sheet(void * user, const css_sheet * sheet) {
  ((location_reader *)user)->base_url = sheet->base_url;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_sheet_collect_locations(css_core * core, css_sheet * sheet, GMARK_CSS_Locations * set) {
  location_reader r = {set, NULL};
  const sheet_reader rd = {core, can_hold_location, &r, add_locations, location_layer, NULL, location_sheet};
  return read_levels(&rd, sheet, GMARK_CSS_LAYER_NONE, depth_of(sheet));
}

GMARK_CSS_Status css_compiled_collect_locations(css_core * core, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Locations * set) {
  location_reader r = {set, sheet->base_url};
  const sheet_reader rd = {core, NULL, &r, add_locations, location_layer, NULL, NULL};
  return read_compiled(&rd, sheet, GMARK_CSS_LAYER_NONE);
}

/* ---- the resources: the font, color profile and page rules ----------------------------------------------------------------------------------------- */

static bool can_hold_resource(const css_rule * r) {
  switch (r->kind) {
    case GMARK_CSSOM_RULE_FONT_FACE:
    case GMARK_CSSOM_RULE_FONT_FEATURE_VALUES:
    case GMARK_CSSOM_RULE_FONT_PALETTE_VALUES:
    case GMARK_CSSOM_RULE_COLOR_PROFILE:
    case GMARK_CSSOM_RULE_PAGE:
    case GMARK_CSSOM_RULE_POSITION_TRY:
    case GMARK_CSSOM_RULE_VIEW_TRANSITION:
      return true;
    default:
      return r->kind != GMARK_CSSOM_RULE_PROPERTY && can_hold_property(r);
  }
}

GMARK_CSS_Status css_sheet_collect_resources(css_core * core, css_sheet * sheet, uint32_t context, GMARK_CSS_Atrule_Set ** set) {
  atrule_reader r = {core, context, WANT_RESOURCES, set, GMARK_CSS_ORIGIN_AUTHOR};
  const sheet_reader rd = {core, can_hold_resource, &r, add_atrules, atrule_layer, NULL, atrule_sheet};
  return read_levels(&rd, sheet, GMARK_CSS_LAYER_NONE, depth_of(sheet));
}

/// The `@keyframes`, the `@counter-style` or the resource rules of a compiled sheet, into the document's own set, with no base URL.
static GMARK_CSS_Status compiled_atrules(css_core * core, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin, atrule_want want, GMARK_CSS_Atrule_Set ** set) {
  atrule_reader r = {core, 0, want, set, origin};
  const sheet_reader rd = {core, NULL, &r, add_atrules, atrule_layer, NULL, NULL};
  const GMARK_CSS_Status st = read_compiled(&rd, sheet, GMARK_CSS_LAYER_NONE);
  if (*set) {
    css_atrule_set_origin(*set, GMARK_CSS_ORIGIN_AUTHOR);
  }
  return st;
}

GMARK_CSS_Status css_compiled_collect_keyframes(css_core * core, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin, GMARK_CSS_Atrule_Set ** set) {
  return compiled_atrules(core, sheet, origin, WANT_KEYFRAMES, set);
}

GMARK_CSS_Status css_compiled_collect_custom_media(css_core * core, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin, GMARK_CSS_Atrule_Set ** set) {
  return compiled_atrules(core, sheet, origin, WANT_CUSTOM_MEDIA, set);
}

GMARK_CSS_Status css_compiled_collect_counter_styles(css_core * core, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin, GMARK_CSS_Atrule_Set ** set) {
  return compiled_atrules(core, sheet, origin, WANT_COUNTER_STYLES, set);
}

GMARK_CSS_Status css_compiled_collect_resources(css_core * core, const GMARK_CSS_Sheet * sheet, GMARK_CSS_Origin origin, GMARK_CSS_Atrule_Set ** set) {
  return compiled_atrules(core, sheet, origin, WANT_RESOURCES, set);
}

/* ---- the compile ---------------------------------------------------------------------------------------------------------------------------------- */

static GMARK_CSS_Status snapshot(css_sheet * sheet, size_t levels, GMARK_CSS_Sheet ** out);

/// The compile asks for the sheet of each `@import`, in order; the answer is the snapshot of the sheet the live import rule holds.
static GMARK_CSS_Sheet * import_thunk(void * user, const GMARK_CSS_Import_Request * request) {
  snap_ctx * c = user;
  if (c->error != GMARK_CSS_OK) {
    return NULL;
  }
  while (c->cursor < c->count && c->sources[c->cursor].rule != request->rule) {
    c->cursor++;
  }
  if (c->cursor >= c->count) {
    c->error = GMARK_CSS_E_INTERNAL;   /* an import the compile read that is not among the sources it was given */
    return NULL;
  }
  css_sheet * child = c->live[c->cursor]->import_sheet;
  c->cursor++;
  if (!child) {
    return NULL;
  }
  if (c->levels == 0) {
    c->error = GMARK_CSS_E_INTERNAL;   /* composite() refused a sheet with an import below the last level before the compile began; the graph does not change during a call */
    return NULL;
  }
  GMARK_CSS_Sheet * got = NULL;
  const GMARK_CSS_Status st = snapshot(child, c->levels - 1, &got);
  if (st != GMARK_CSS_OK) {
    c->error = st;
    return NULL;
  }
  return got;
}

/// What the compile of a sheet asks of the document for its `@apply` rules.
typedef struct {
  css_core * core;
  css_sheet * target;
  css_mixin_scan * scan;
} mixin_source;

static const GMARK_CSS_Function_Set * mixin_thunk(void * user, GMARK_CSS_Status * status) {
  mixin_source * ms = user;
  *status = css_index_mixin_scan(ms->core, ms->target, &ms->scan);
  return *status == GMARK_CSS_OK ? css_mixin_scan_set(ms->scan) : NULL;
}

/// The snapshot of the sheet and a reference for the caller; compiled when the cache is not current.
static GMARK_CSS_Status snapshot(css_sheet * sheet, size_t levels, GMARK_CSS_Sheet ** out) {
  css_core * core = sheet->obj.core;
  uint64_t stamp = 0;
  GMARK_CSS_Status st = composite(sheet, levels, &stamp);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  uint64_t dep[4] = {0, 0, 0, 0};
  const bool applies = sheet->snap && css_sheet_uses_mixins(sheet->snap);
  if (applies) {
    css_index_dependency(core, dep);   /* an `@apply` is replaced by rules of other sheets: the snapshot is current only while they are */
  }
  if (sheet->snap && sheet->snap_stamp == stamp && (!applies || memcmp(dep, sheet->snap_dep, sizeof dep) == 0)) {
    core->counters.snapshot_hits++;
    *out = gmark_css_sheet_retain(sheet->snap);
    return GMARK_CSS_OK;
  }
  snap_ctx c;
  memset(&c, 0, sizeof c);
  c.core = core;
  c.levels = levels;
  st = build_sources(&c, sheet);
  if (st != GMARK_CSS_OK) {
    ctx_free(&c);
    return st;
  }
  GMARK_CSS_Sheet_Options o = gmark_css_sheet_options_default();
  o.allocator = &core->alloc;
  o.base_url = sheet->base_url;
  o.import = import_thunk;
  o.import_user = &c;
  mixin_source ms;
  memset(&ms, 0, sizeof ms);
  ms.core = core;
  ms.target = sheet;
  o.mixins = mixin_thunk;
  o.mixins_user = &ms;
  o.max_rule_depth = core->config.max_rule_nesting;
  o.max_mixin_depth = core->config.max_mixin_depth;
  o.max_mixin_expansions = core->config.max_mixin_expansions;
  o.max_diagnostics = core->config.max_diagnostics;
  o.max_import_depth = levels ? levels : 1;   /* the compile counts the depth of the sheets below this one against it (0 would be its default; at 0 the callback has refused already) */
  GMARK_CSS_Sheet * made = NULL;
  GMARK_CSS_Sheet_Result result;
  st = gmark_css_sheet_compile_rules(c.sources, c.count, core->registry, &o, &made, &result);
  if (st == GMARK_CSS_OK && c.error != GMARK_CSS_OK) {
    gmark_css_sheet_free(made);
    st = c.error;
  }
  css_mixin_scan_free(ms.scan);
  ctx_free(&c);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  core->counters.snapshot_compiles++;
  GMARK_CSS_Sheet * old = sheet->snap;
  sheet->snap = made;
  sheet->snap_stamp = stamp;
  if (css_sheet_uses_mixins(made)) {
    css_index_dependency(core, sheet->snap_dep);
  }
  gmark_css_sheet_free(old);
  *out = gmark_css_sheet_retain(made);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_sheet_snapshot(GMARK_CSSOM_Sheet * sheet, GMARK_CSS_Sheet ** out) {
  if (!sheet || !out) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Sheet * got = NULL;
  const GMARK_CSS_Status st = snapshot(sheet, depth_of(sheet), &got);
  if (st == GMARK_CSS_OK) {
    *out = got;
  }
  return st;
}

/* ---- imports ------------------------------------------------------------------------------------------------------------------------------------ */

GMARK_CSS_Status gmark_cssom_sheet_owner_rule(const GMARK_CSSOM_Sheet * sheet, GMARK_CSSOM_Rule ** out) {
  if (!sheet || !out) {
    return GMARK_CSS_E_INVALID;
  }
  *out = gmark_cssom_rule_retain(sheet->owner_rule);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_import_rule_sheet(const GMARK_CSSOM_Rule * rule, GMARK_CSSOM_Sheet ** out) {
  if (!rule || !out) {
    return GMARK_CSS_E_INVALID;
  }
  if (rule->kind != GMARK_CSSOM_RULE_IMPORT) {
    return GMARK_CSS_E_UNSUPPORTED;
  }
  *out = gmark_cssom_sheet_retain(rule->import_sheet);
  return GMARK_CSS_OK;
}

/// Whether `candidate` is `host` or holds it, through the imports above it.
static bool reaches(const css_sheet * candidate, const css_sheet * host) {
  for (const css_sheet * x = host; x; x = x->owner_rule ? css_rule_sheet(x->owner_rule) : NULL) {
    if (x == candidate) {
      return true;
    }
  }
  return false;
}

GMARK_CSS_Status css_import_check(const css_sheet * host, const css_sheet * candidate) {
  if (host && candidate->obj.core != host->obj.core) {
    return GMARK_CSS_E_INVALID;
  }
  if (candidate->owner_rule || candidate->owner_node || candidate->constructed || candidate->scope) {
    return GMARK_CSS_E_INVALID_STATE;   /* single owner: the sheet has one already */
  }
  if (reaches(candidate, host)) {
    return GMARK_CSS_E_HIERARCHY;   /* CSS Cascade 5's cycle, applied to the live graph */
  }
  return GMARK_CSS_OK;
}

void css_import_attach(css_rule * rule, css_sheet * sheet) {
  css_obj_retain_internal(&sheet->obj);
  sheet->owner_rule = rule;
  css_obj_set_parent(&sheet->obj, &rule->obj);
  rule->import_sheet = sheet;
  rule->import_pending = false;
}

bool css_sheet_diag_reserve(css_sheet * sheet, size_t more) {
  css_core * core = sheet->obj.core;
  if (sheet->ndiags + more > core->config.max_diagnostics) {
    more = core->config.max_diagnostics > sheet->ndiags ? core->config.max_diagnostics - sheet->ndiags : 0;
  }
  if (sheet->ndiags + more <= sheet->capdiags) {
    return true;
  }
  size_t cap = sheet->capdiags ? sheet->capdiags : 16;
  while (cap < sheet->ndiags + more) {
    cap *= 2;
  }
  css_parse_diag * grown = gmark_allocator_realloc(&core->alloc, sheet->diags, cap * sizeof *grown);
  if (!grown) {
    return false;
  }
  sheet->diags = grown;
  sheet->capdiags = cap;
  return true;
}

void css_sheet_diag_push(css_sheet * sheet, GMARK_CSSOM_Parse_Diag_Kind kind, GMARK_CSS_Span span, const char * reference) {
  sheet->diag_total++;
  if (sheet->ndiags >= sheet->obj.core->config.max_diagnostics || sheet->ndiags >= sheet->capdiags) {
    return;
  }
  sheet->diags[sheet->ndiags].kind = kind;
  sheet->diags[sheet->ndiags].span = span;
  sheet->diags[sheet->ndiags].reference = reference;
  sheet->ndiags++;
}

#define IMPORT_NESTING_LIMIT 64u

/// A text of the rule's attribute, or NULL (and `*is_null` true) when it has none.
static GMARK_CSS_Status import_attribute(css_rule * rule, const char * name, char ** out, size_t * length, bool * is_null) {
  *out = NULL;
  *length = 0;
  *is_null = true;
  return gmark_cssom_rule_get_attribute(rule, name, strlen(name), out, length, is_null);
}

GMARK_CSS_Status css_import_ask(css_sheet * sheet, css_rule * rule, bool * asked, css_sheet ** made, bool * pending, bool * nesting_refused) {
  css_core * core = sheet->obj.core;
  *asked = false;
  *made = NULL;
  *pending = false;
  *nesting_refused = false;
  if (!core->config.import) {
    return GMARK_CSS_OK;
  }
  *asked = true;
  if (core->import_depth >= IMPORT_NESTING_LIMIT) {
    core->counters.import_refused++;
    *nesting_refused = true;
    return GMARK_CSS_OK;
  }
  char * href = NULL;
  char * layer = NULL;
  char * supports = NULL;
  char * media = NULL;
  size_t href_n = 0, layer_n = 0, supports_n = 0, media_n = 0;
  bool href_null = true, layer_null = true, supports_null = true;
  GMARK_CSS_Status st = import_attribute(rule, "href", &href, &href_n, &href_null);
  if (st == GMARK_CSS_OK) {
    st = import_attribute(rule, "layerName", &layer, &layer_n, &layer_null);
  }
  if (st == GMARK_CSS_OK) {
    st = import_attribute(rule, "supportsText", &supports, &supports_n, &supports_null);
  }
  if (st == GMARK_CSS_OK) {
    st = css_rule_media_text(rule, &media, &media_n);   /* without the MediaList object, which would take an id the callback has no use for */
  }
  if (st == GMARK_CSS_OK) {
    GMARK_CSSOM_Import_Request req;
    memset(&req, 0, sizeof req);
    req.size = sizeof req;
    req.rule = rule;
    req.sheet = sheet;
    req.href = href ? href : "";
    req.href_length = href_n;
    req.base_url = sheet->base_url;
    req.media = media ? media : "";
    req.supports = supports_null ? NULL : supports;
    req.layer = layer_null ? NULL : (layer ? layer : "");
    req.depth = core->import_depth;
    GMARK_CSSOM_Import_Outcome outcome = GMARK_CSSOM_IMPORT_FAILED;
    css_sheet * got = NULL;
    core->import_depth++;
    core->in_callback++;
    core->counters.import_requests++;
    st = core->config.import(core->config.import_user, &req, &got, &outcome);
    core->in_callback--;
    core->import_depth--;
    if (st != GMARK_CSS_OK) {
      gmark_cssom_sheet_release(got);
    }
    else if (got) {
      *made = got;
    }
    else {
      *pending = outcome == GMARK_CSSOM_IMPORT_PENDING;
    }
  }
  gmark_cssom_buffer_free(&core->alloc, href);
  gmark_cssom_buffer_free(&core->alloc, layer);
  gmark_cssom_buffer_free(&core->alloc, supports);
  gmark_cssom_buffer_free(&core->alloc, media);
  return st;
}

GMARK_CSS_Status css_sheet_ask_imports(css_sheet * sheet) {
  css_core * core = sheet->obj.core;
  if (!core->config.import) {
    return GMARK_CSS_OK;
  }
  size_t n[4];
  css_rule_list_totals(&sheet->rules, n);
  for (size_t k = 0; k < n[CSS_CLASS_IMPORT]; k++) {
    css_rule * rule = css_rule_list_nth_of_class(&sheet->rules, CSS_CLASS_IMPORT, k);
    if (!rule || rule->kind != GMARK_CSSOM_RULE_IMPORT || rule->import_sheet || rule->import_pending) {
      continue;
    }
    bool asked = false, pending = false, nesting = false;
    css_sheet * made = NULL;
    GMARK_CSS_Status st = css_import_ask(sheet, rule, &asked, &made, &pending, &nesting);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    GMARK_CSS_Status chk = GMARK_CSS_OK;
    if (made) {
      chk = css_import_check(sheet, made);
    }
    if (nesting || (made && chk != GMARK_CSS_OK)) {
      if (!css_sheet_diag_reserve(sheet, 1)) {
        gmark_cssom_sheet_release(made);
        return GMARK_CSS_E_OOM;
      }
      css_sheet_diag_push(sheet, GMARK_CSSOM_PARSE_IMPORT_REFUSED, css_rule_span(rule),
          nesting ? "the import callbacks are nested deeper than the library follows"
                  : "CSS Cascade 5, @import: the sheet of an import has one owner and cannot hold the sheet that holds it");
      if (made) {
        core->counters.import_refused++;
      }
    }
    else if (made) {
      css_import_attach(rule, made);
    }
    else if (pending) {
      rule->import_pending = true;
    }
    gmark_cssom_sheet_release(made);
  }
  return GMARK_CSS_OK;
}

size_t gmark_cssom_sheet_pending_imports(const GMARK_CSSOM_Sheet * sheet) {
  if (!sheet) {
    return 0;
  }
  size_t n[4];
  css_rule_list_totals(&sheet->rules, n);
  size_t pending = 0;
  for (size_t k = 0; k < n[CSS_CLASS_IMPORT]; k++) {
    const css_rule * r = css_rule_list_nth_of_class(&sheet->rules, CSS_CLASS_IMPORT, k);
    pending += r && r->import_pending;
  }
  return pending;
}

bool gmark_cssom_import_rule_pending(const GMARK_CSSOM_Rule * rule) {
  return rule && rule->kind == GMARK_CSSOM_RULE_IMPORT && rule->import_pending;
}

GMARK_CSS_Status gmark_cssom_import_rule_complete(GMARK_CSSOM_Rule * rule, GMARK_CSSOM_Sheet * sheet, GMARK_CSSOM_Outcome * outcome) {
  if (!rule) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = rule->obj.core;
  GMARK_CSSOM_Outcome local;
  GMARK_CSSOM_Outcome * out = outcome ? outcome : &local;
  css_outcome_reset(out, core);
  if (rule->kind != GMARK_CSSOM_RULE_IMPORT) {
    return GMARK_CSS_E_UNSUPPORTED;
  }
  GMARK_CSS_Status st = css_cssom_enter(core);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  css_sheet * host = css_rule_sheet(rule);
  if (sheet) {
    if (sheet->obj.core != core) {
      return GMARK_CSS_E_INVALID;
    }
    if (sheet == rule->import_sheet) {
      return GMARK_CSS_OK;   /* UNCHANGED */
    }
    st = css_import_check(host, sheet);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  else if (!rule->import_sheet && !rule->import_pending) {
    return GMARK_CSS_OK;   /* UNCHANGED */
  }
  /* nothing below can fail: a pending import is answered (a sheet or none) and is a change either way */
  css_sheet * old = rule->import_sheet;
  if (sheet) {
    css_import_attach(rule, sheet);
  }
  else {
    rule->import_sheet = NULL;
    rule->import_pending = false;
  }
  if (old) {
    old->owner_rule = NULL;
    css_obj_set_parent(&old->obj, NULL);
  }
  css_cssom_event ev;
  memset(&ev, 0, sizeof ev);
  ev.kind = GMARK_CSSOM_EVENT_IMPORT_COMPLETED;
  ev.rule = rule;
  ev.rule_id = rule->obj.id;
  if (host) {
    css_sheet_bump(host);
    ev.sheet = host;
    ev.sheet_id = host->obj.id;
  }
  else {
    ev.silent = true;   /* a rule that no sheet holds: nothing that evaluates the document can see it */
  }
  out->kind = GMARK_CSSOM_CHANGED;
  css_obj_retain_external(&rule->obj);
  css_cssom_commit(core, &ev, out);
  css_obj_release_external(&rule->obj);
  if (old) {
    css_obj_release_internal(&old->obj);
  }
  return GMARK_CSS_OK;
}
