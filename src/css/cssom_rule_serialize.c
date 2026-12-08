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
 * `cssText` of every rule and the serialization of a sheet (css_cssom_rule.h, css_cssom_sheet.h): CSSOM's "serialize a CSS rule", one function per kind over the serializers that
 * exist (the selector list, the declaration block, the typed at-rule), and the shape around the rules inside a rule that CSSOM gives (a newline and two spaces before each, a
 * newline and `}` after the last).
 *
 * **No recursion.** The rules inside a rule are written with an explicit stack of frames, so a nest a hundred thousand deep is a status or a long text, never a crash.
 *
 * **The cache.** A rule with no rules inside it keeps its text for as long as its version stays: an unchanged leaf reads in O(1) to reach the buffer. A rule with rules inside
 * does not keep it (its text holds every descendant's, so a nest of depth d would hold O(d x n) bytes), and serializing a sheet or any rule through a sink fills nothing. The
 * cache is bounded by `max_cached_text_bytes`; past it the entries added first are dropped (a clock-free order).
 */

#include <string.h>

#include "css_atrule_internal.h"
#include "css_fndef.h"
#include "css_internal.h"
#include "css_shorthand_internal.h"
#include "css_sheet_internal.h"
#include "cssom_rule_internal.h"
#include "cssom_typed.h"

/* ---- the output ---------------------------------------------------------------------------------------------------------------------------------- */

typedef struct {
  css_core * core;
  const GMARK_Tree_Sink * sink;
  size_t written;
  GMARK_CSS_Status st;
  css_lost_list * lost;   ///< Where the declarations written with no value are noted (css_pending.h), or NULL.
} sw;

static void emit(sw * w, const char * s, size_t n) {
  if (w->st != GMARK_CSS_OK || n == 0) {
    return;
  }
  if (w->written > w->core->config.max_output_bytes || n > w->core->config.max_output_bytes - w->written) {
    w->st = GMARK_CSS_E_LIMIT_OUTPUT;
    return;
  }
  if (w->sink->write(w->sink->user, s, n) != GMARK_TREE_OK) {
    w->st = GMARK_CSS_E_WRITE;
    return;
  }
  w->written += n;
}

static void emitz(sw * w, const char * s) {
  emit(w, s, strlen(s));
}

static GMARK_Tree_Status sw_write(void * user, const char * bytes, size_t n) {
  sw * w = user;
  emit(w, bytes, n);
  return w->st == GMARK_CSS_OK ? GMARK_TREE_OK : GMARK_TREE_E_WRITE;
}

/// A sink that writes into `w`, for the serializers of the layers below.
static GMARK_Tree_Sink sw_sink(sw * w) {
  GMARK_Tree_Sink s;
  memset(&s, 0, sizeof s);
  s.user = w;
  s.write = sw_write;
  return s;
}

typedef struct {
  tbuf b;
} collect;

static GMARK_Tree_Status collect_write(void * user, const char * bytes, size_t n) {
  collect * c = user;
  return tb_put(&c->b, bytes, n) ? GMARK_TREE_OK : GMARK_TREE_E_OOM;
}

/* ---- the cache ------------------------------------------------------------------------------------------------------------------------------------ */

void css_rule_drop_cache(css_rule * rule) {
  css_text_cache * c = rule->cache;
  if (!c) {
    return;
  }
  css_core * core = rule->obj.core;
  if (c->prev) {
    c->prev->next = c->next;
  }
  else {
    core->cache_head = c->next;
  }
  if (c->next) {
    c->next->prev = c->prev;
  }
  else {
    core->cache_tail = c->prev;
  }
  const size_t bytes = c->bytes;
  core->cache_bytes -= bytes;
  core->counters.cached_text_bytes = core->cache_bytes;
  core->counters.live_bytes -= bytes;
  rule->cache = NULL;
  GMARK_Allocator a = core->alloc;
  gmark_allocator_free(&a, c);
}

void css_rule_touch(css_rule * rule) {
  rule->version++;
  css_rule_drop_cache(rule);
  /* its syntax node is no longer its state, nor the node of any rule above it (the invariant: a rule marked has every rule above it marked, so the walk stops at the first) */
  for (css_rule * x = rule; x && !x->mod; x = x->list && x->list->owner->kind == GMARK_CSSOM_OBJECT_RULE ? css_rule_from_obj(x->list->owner) : NULL) {
    x->mod = true;
  }
}

/// Keep the text of a leaf rule, if it fits: the entries added first make room, and a text that cannot be kept is not an error.
static void cache_fill(css_rule * rule, const char * text, size_t length) {
  css_core * core = rule->obj.core;
  const size_t bytes = sizeof(css_text_cache) + length + 1;
  if (bytes > core->config.max_cached_text_bytes) {
    return;
  }
  while (core->cache_head && core->cache_bytes + bytes > core->config.max_cached_text_bytes) {
    css_rule_drop_cache(core->cache_head->rule);
  }
  if (css_core_room_bytes(core, bytes) != GMARK_CSS_OK) {
    return;
  }
  GMARK_Allocator a = core->alloc;
  css_text_cache * c = gmark_allocator_malloc(&a, bytes);
  if (!c) {
    return;
  }
  c->text = (char *)(c + 1);
  memcpy(c->text, text, length);
  c->text[length] = '\0';
  c->length = length;
  c->version = rule->version;
  c->bytes = bytes;
  c->rule = rule;
  c->next = NULL;
  c->prev = core->cache_tail;
  if (core->cache_tail) {
    core->cache_tail->next = c;
  }
  else {
    core->cache_head = c;
  }
  core->cache_tail = c;
  rule->cache = c;
  core->cache_bytes += bytes;
  core->counters.cached_text_bytes = core->cache_bytes;
  core->counters.live_bytes += bytes;
  core->counters.cache_fills++;
}

/* ---- the pieces ------------------------------------------------------------------------------------------------------------------------------------ */

/// The nearest enclosing style rule or `@scope`, and whether any enclosing rule is a scope: what the selectors of a style rule are read relative to.
static void selector_context(const css_rule * rule, bool * relative, bool * in_scope) {
  *relative = rule->nested;
  *in_scope = false;
  bool nearest_seen = false;
  bool scope_anywhere = false;
  for (const css_rule * x = rule->list && rule->list->owner->kind == GMARK_CSSOM_OBJECT_RULE ? css_rule_from_obj_const(rule->list->owner) : NULL; x;
      x = x->list && x->list->owner->kind == GMARK_CSSOM_OBJECT_RULE ? css_rule_from_obj_const(x->list->owner) : NULL) {
    if (x->kind == GMARK_CSSOM_RULE_STYLE || x->kind == GMARK_CSSOM_RULE_SCOPE) {
      if (!nearest_seen) {
        *in_scope = x->kind == GMARK_CSSOM_RULE_SCOPE;
        nearest_seen = true;
      }
      scope_anywhere = scope_anywhere || x->kind == GMARK_CSSOM_RULE_SCOPE;
    }
  }
  if (!*relative && scope_anywhere) {
    *relative = true;   /* a style rule directly in an `@scope` is read relative to it */
  }
}

/// The selectors of a style rule that stands directly in an `@scope`, group by group. A group is read as a selector, and when it is not one (it begins with a combinator) as a relative
/// selector with the implied `&` taken off again: a browser writes `> a` there, and `a` for `a`.
static GMARK_CSS_Status write_scope_selectors(sw * w, const css_rule * rule, const GMARK_CSS_Namespace_Map * map) {
  css_core * core = w->core;
  const GMARK_CSS_Component_Value * p = rule->node->prelude;
  const size_t n = rule->node->prelude_count;
  GMARK_CSS_Selector_Options so = gmark_css_selector_options_default();
  const GMARK_Tree_Sink sink = sw_sink(w);
  size_t gs = 0;
  for (;;) {
    size_t ge = gs;
    while (ge < n && !is_comma(&p[ge])) {
      ge++;
    }
    GMARK_CSS_Selector_List * list = NULL;
    GMARK_CSS_Status st = css_sheet_selector_prelude(&core->alloc, &so, map, p + gs, ge - gs, false, false, &list);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    if (list) {
      st = gmark_css_selector_serialize(list, &sink);
      gmark_css_selector_list_free(list);
      if (st != GMARK_CSS_OK) {
        return w->st != GMARK_CSS_OK ? w->st : st;
      }
    }
    else {
      st = css_sheet_selector_prelude(&core->alloc, &so, map, p + gs, ge - gs, true, true, &list);
      if (st != GMARK_CSS_OK) {
        return st;
      }
      if (!list) {
        return GMARK_CSS_E_INTERNAL;   /* it was valid when the rule was made */
      }
      char * text = NULL;
      size_t length = 0;
      st = gmark_css_selector_serialize_buffer(list, &core->alloc, &text, &length);
      gmark_css_selector_list_free(list);
      if (st != GMARK_CSS_OK) {
        return st;
      }
      const size_t skip = length >= 2 && text[0] == '&' && text[1] == ' ' ? 2 : 0;
      emit(w, text + skip, length - skip);
      gmark_css_selector_buffer_free(&core->alloc, text);
    }
    if (ge >= n) {
      break;
    }
    emitz(w, ", ");
    gs = ge + 1;
  }
  return w->st;
}

/// The serialization of a style rule's selector list, read in the namespaces it was made in.
static GMARK_CSS_Status write_selectors(sw * w, const css_rule * rule) {
  css_core * core = w->core;
  GMARK_CSS_Namespace_Map map;
  css_ns_env_map(rule->source ? rule->source->ns : NULL, &map);
  bool relative = false, in_scope = false;
  selector_context(rule, &relative, &in_scope);
  GMARK_CSS_Selector_Options so = gmark_css_selector_options_default();
  GMARK_CSS_Selector_List * list = NULL;
  /* inside a style rule the selectors are relative and are written with their `&`; a style rule that is not inside one is read as it is, and in an `@scope` it may begin with a
     combinator, which only a relative selector may (see write_scope_selectors) */
  if (in_scope || (relative && !rule->nested)) {
    /* the nearest rule that makes selectors relative is an `@scope` (whatever is above it): they are written as they are */
    return write_scope_selectors(w, rule, &map);
  }
  const bool nested = rule->nested;
  GMARK_CSS_Status st = css_sheet_selector_prelude(&core->alloc, &so, &map, rule->node->prelude, rule->node->prelude_count, nested, false, &list);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!list) {
    return GMARK_CSS_E_INTERNAL;   /* it was valid when the rule was made */
  }
  const GMARK_Tree_Sink sink = sw_sink(w);
  st = gmark_css_selector_serialize(list, &sink);
  gmark_css_selector_list_free(list);
  return w->st != GMARK_CSS_OK ? w->st : st;
}

GMARK_CSS_Status css_rule_selector_list(const css_rule * rule, GMARK_CSS_Selector_List ** out) {
  css_core * core = rule->obj.core;
  *out = NULL;
  GMARK_CSS_Namespace_Map map;
  css_ns_env_map(rule->source ? rule->source->ns : NULL, &map);
  bool relative = false, in_scope = false;
  selector_context(rule, &relative, &in_scope);
  const GMARK_CSS_Selector_Options so = gmark_css_selector_options_default();
  GMARK_CSS_Selector_List * list = NULL;
  GMARK_CSS_Status st;
  if (in_scope || (relative && !rule->nested)) {
    /* a style rule directly in an `@scope`: read relative to it */
    st = css_sheet_selector_prelude(&core->alloc, &so, &map, rule->node->prelude, rule->node->prelude_count, true, true, &list);
  }
  else {
    st = css_sheet_selector_prelude(&core->alloc, &so, &map, rule->node->prelude, rule->node->prelude_count, rule->nested, false, &list);
    if (st == GMARK_CSS_OK && !list) {
      /* a rule that left its parent has lost the context it was read in: read it as relative */
      st = css_sheet_selector_prelude(&core->alloc, &so, &map, rule->node->prelude, rule->node->prelude_count, true, true, &list);
    }
  }
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!list) {
    return GMARK_CSS_E_INTERNAL;   /* it was valid when the rule was made */
  }
  *out = list;
  return GMARK_CSS_OK;
}

/// The text of a style rule's or a nested-declarations rule's own declarations, in `out`; empty when there are none.
static GMARK_CSS_Status declarations_text(css_rule * rule, tbuf * out, css_lost_list * lost) {
  css_core * core = rule->obj.core;
  if (rule->style) {
    return css_block_text_pending(rule->style->block, out, lost);
  }
  const GMARK_CSS_Declaration * decls = NULL;
  size_t n = 0;
  if (!css_rule_declarations(rule, &decls, &n) || n == 0) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Declaration_Block * block = NULL;
  GMARK_CSS_Status st = rule->kind == GMARK_CSSOM_RULE_FUNCTION_DECLARATIONS ? css_decl_block_from_function_declarations(core, decls, n, &block) : css_decl_block_from_declarations(core, decls, n, false, &block);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  st = css_block_text_pending(block, out, lost);
  gmark_css_block_free(block);
  return st;
}

/// Where the rule stands, for the typed parse of an at-rule (a rule is valid in some places only).
static GMARK_CSS_Atrule_Parent typed_parent(const css_rule * rule) {
  if (rule->kind == GMARK_CSSOM_RULE_PAGE_MARGIN) {
    return GMARK_CSS_ATRULE_PARENT_PAGE;
  }
  if (rule->nested) {
    return GMARK_CSS_ATRULE_PARENT_STYLE;
  }
  return rule->list && rule->list->owner->kind == GMARK_CSSOM_OBJECT_RULE ? GMARK_CSS_ATRULE_PARENT_GROUP : GMARK_CSS_ATRULE_PARENT_TOP;
}

/// The typed model of an at-rule. `shallow`: without what is inside its block (a grouping rule's header needs the prelude only, and the rules inside are written from the objects).
static GMARK_CSS_Status typed_rule(css_core * core, const css_rule * rule, bool shallow, GMARK_CSS_Atrule ** out) {
  GMARK_CSS_Rule copy = *rule->node;
  if (shallow) {
    copy.contents = NULL;
    copy.content_count = 0;
    copy.rules = NULL;
    copy.rule_count = 0;
    copy.declarations = NULL;
    copy.declaration_count = 0;
  }
  GMARK_CSS_Atrule_Options o = gmark_css_atrule_options_default();
  o.allocator = &core->alloc;
  o.parent = typed_parent(rule);
  if (rule->source && rule->source->text) {
    /* a rule read from a style sheet's text: the queries of its prelude that keep their text as written (`( a )`) are available from the model */
    o.source = rule->source->text;
    o.source_length = rule->source->text_length;
  }
  GMARK_CSS_Atrule_Result res;
  GMARK_CSS_Atrule * a = NULL;
  GMARK_CSS_Status st = gmark_css_atrule_parse(core->registry, &copy, &o, &a, &res);
  if (st == GMARK_CSS_OK && (!a || !res.valid)) {
    gmark_css_atrule_free(a);
    return GMARK_CSS_E_INTERNAL;   /* it was valid when the rule was made */
  }
  *out = a;
  return st;
}

/// Whether a rule inside another is written as nothing: a nested-declarations rule with no declaration in it. Both browsers write no line for it ("filtering out empty strings").
static bool writes_nothing(css_rule * rule) {
  if (rule->kind != GMARK_CSSOM_RULE_NESTED_DECLARATIONS && rule->kind != GMARK_CSSOM_RULE_FUNCTION_DECLARATIONS) {
    return false;
  }
  if (rule->style) {
    return gmark_css_block_count(rule->style->block) == 0;
  }
  const GMARK_CSS_Declaration * decls = NULL;
  size_t n = 0;
  return !css_rule_declarations(rule, &decls, &n) || n == 0;
}

/// The first rule inside `rule`, at or after `from`, that is written as something (NULL for none).
static css_rule * next_written(css_rule * from) {
  while (from && writes_nothing(from)) {
    from = css_rule_list_next(from);
  }
  return from;
}

/// Whether the rule's cssText has a frame of rules inside it: it is a kind with a `cssRules` and has some that are written.
static bool has_children(const css_rule * rule) {
  return rule->rules.count > 0 && next_written(css_rule_list_first(&rule->rules)) != NULL;
}

typedef enum {
  FORM_DONE = 0,   ///< The rule is fully written.
  FORM_KIDS,       ///< Its opening is written and the rules inside it follow, and then a newline and `}`.
  FORM_KIDS_INLINE ///< Its opening is written and the rules inside it follow, each after a SPACE, and then a SPACE and `}` (the rules of CSS Functions and Mixins 1).
} form;

/* ---- the rules of CSS Functions and Mixins 1 ---------------------------------------------------------------------------------------------------- */

/// "serialize an identifier" on a name, written into `w`.
static GMARK_CSS_Status write_identifier(sw * w, const char * name, size_t length) {
  const GMARK_Tree_Sink sink = sw_sink(w);
  const GMARK_CSS_Status st = css_serialize_identifier_text(name, length, false, &sink);
  return w->st != GMARK_CSS_OK ? w->st : st;
}

/// "serialize a function parameter": the name, a SPACE and the type unless there is none or it is the universal syntax, and a colon, a SPACE and the default when there is one.
static GMARK_CSS_Status write_parameter(sw * w, const css_fn_param * p) {
  GMARK_CSS_Status st = write_identifier(w, p->name, p->name_len);
  const char * type = NULL;
  size_t type_length = 0;
  bool wrapped = false, universal = false;
  if (st == GMARK_CSS_OK && css_fn_param_css_type(p, &type, &type_length, &wrapped, &universal) && !universal) {
    emitz(w, " ");
    if (wrapped) {
      emitz(w, "type(");
    }
    emit(w, type, type_length);
    if (wrapped) {
      emitz(w, ")");
    }
  }
  if (st == GMARK_CSS_OK && p->has_default) {
    emitz(w, ": ");
    emit(w, p->default_text, p->default_len);
  }
  return st != GMARK_CSS_OK ? st : w->st;
}

/// "serialize a function argument": the argument serialized as the specified value of a custom property would be, in braces and spaces when it has a top-level comma or a top-level `{`.
static GMARK_CSS_Status write_argument(sw * w, const css_apply_arg * a) {
  bool wrap = false;
  for (size_t i = 0; i < a->count && !wrap; i++) {
    const GMARK_CSS_Component_Value * v = &a->values[i];
    wrap = (v->kind == GMARK_CSS_VALUE_TOKEN && v->type == GMARK_CSS_TOKEN_COMMA) || (v->kind == GMARK_CSS_VALUE_BLOCK && v->type == GMARK_CSS_TOKEN_OPEN_CURLY);
  }
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.allocator = &w->core->alloc;
  char * text = NULL;
  size_t length = 0;
  GMARK_CSS_Status st = a->count ? gmark_css_serialize_values_buffer(a->values, a->count, &so, &text, &length) : GMARK_CSS_OK;
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (wrap) {
    emitz(w, "{ ");
  }
  emit(w, text, length);
  if (wrap) {
    emitz(w, " }");
  }
  gmark_css_serialize_buffer_free(&so, text);
  return w->st;
}

/// `@mixin --name(<parameters>)`: the opening of a mixin without its brace.
static GMARK_CSS_Status write_mixin_header(sw * w, css_rule * rule) {
  css_fn_def * def = NULL;
  bool valid = false;
  GMARK_CSS_Status st = css_mixin_prelude_read(w->core->registry, &w->core->alloc, rule->node, &def, &valid);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!valid || !def) {
    return GMARK_CSS_E_INTERNAL;   /* a rule is a mixin only when its prelude is one */
  }
  emitz(w, "@mixin ");
  st = write_identifier(w, def->name, def->name_len);
  if (st == GMARK_CSS_OK && def->nparams > 0) {
    emitz(w, "(");
    for (size_t i = 0; i < def->nparams && st == GMARK_CSS_OK; i++) {
      if (i) {
        emitz(w, ", ");
      }
      st = write_parameter(w, &def->params[i]);
    }
    emitz(w, ")");
  }
  css_fn_def_free(def);
  return st != GMARK_CSS_OK ? st : w->st;
}

/// `@function --name(<parameters>) returns <type>`: "serialize a CSSFunctionRule" up to its brace. The parentheses are always written ("a function token followed by the parameters, then a RIGHT
/// PARENTHESIS"), the return type when there is one that is not the universal syntax.
static GMARK_CSS_Status write_function_header(sw * w, css_rule * rule) {
  css_fn_def * def = NULL;
  bool valid = false;
  GMARK_CSS_Status st = css_function_prelude_read(w->core->registry, &w->core->alloc, rule->node, &def, &valid);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!valid || !def) {
    return GMARK_CSS_E_INTERNAL;   /* a rule is a function only when its prelude is one */
  }
  emitz(w, "@function ");
  st = write_identifier(w, def->name, def->name_len);
  emitz(w, "(");
  for (size_t i = 0; i < def->nparams && st == GMARK_CSS_OK; i++) {
    if (i) {
      emitz(w, ", ");
    }
    st = write_parameter(w, &def->params[i]);
  }
  emitz(w, ")");
  if (st == GMARK_CSS_OK && def->returns && !def->returns->syntax->universal) {
    emitz(w, " returns ");
    const bool wrapped = def->returns->syntax->ncomps != 1;
    if (wrapped) {
      emitz(w, "type(");
    }
    emit(w, def->returns->text, def->returns->len);
    if (wrapped) {
      emitz(w, ")");
    }
  }
  css_fn_def_free(def);
  return st != GMARK_CSS_OK ? st : w->st;
}

/// `@apply --name(<arguments>)`: "serialize an @apply prelude", with the `@apply ` before it.
static GMARK_CSS_Status write_apply_header(sw * w, css_rule * rule) {
  css_apply_prelude ap;
  bool valid = false;
  GMARK_CSS_Status st = css_apply_prelude_read(&w->core->alloc, rule->node, &ap, &valid);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!valid) {
    return GMARK_CSS_E_INTERNAL;
  }
  emitz(w, "@apply ");
  st = write_identifier(w, ap.name.data, ap.name.length);
  if (st == GMARK_CSS_OK && ap.nargs > 0) {
    emitz(w, "(");
    for (size_t i = 0; i < ap.nargs && st == GMARK_CSS_OK; i++) {
      if (i) {
        emitz(w, ", ");
      }
      st = write_argument(w, &ap.args[i]);
    }
    emitz(w, ")");
  }
  css_apply_prelude_free(&w->core->alloc, &ap);
  return st != GMARK_CSS_OK ? st : w->st;
}

/// The prelude of an `@scope` inside a style rule: its root list is relative, so it is written with its `&` (`(& .a) to (.b)`); the limit list is written as it was.
static GMARK_CSS_Status write_nested_scope_prelude(sw * w, css_rule * rule, bool * handled) {
  *handled = false;
  css_core * core = w->core;
  const GMARK_CSS_Component_Value * p = rule->node->prelude;
  const size_t n = rule->node->prelude_count;
  size_t i = 0;
  while (i < n && p[i].kind == GMARK_CSS_VALUE_TOKEN && p[i].type == GMARK_CSS_TOKEN_WHITESPACE) {
    i++;
  }
  if (i >= n || p[i].kind != GMARK_CSS_VALUE_BLOCK || p[i].type != GMARK_CSS_TOKEN_OPEN_PAREN) {
    return GMARK_CSS_OK;   /* no root list: the prelude is `to (...)`, which is written as it is */
  }
  *handled = true;
  GMARK_CSS_Namespace_Map map;
  css_ns_env_map(rule->source ? rule->source->ns : NULL, &map);
  GMARK_CSS_Selector_Options so = gmark_css_selector_options_default();
  GMARK_CSS_Selector_List * list = NULL;
  GMARK_CSS_Status st = css_sheet_selector_prelude(&core->alloc, &so, &map, p[i].children, p[i].child_count, true, false, &list);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!list) {
    return GMARK_CSS_E_INTERNAL;
  }
  const GMARK_Tree_Sink sink = sw_sink(w);
  emitz(w, "(");
  st = gmark_css_selector_serialize(list, &sink);
  gmark_css_selector_list_free(list);
  emitz(w, ")");
  if (st != GMARK_CSS_OK) {
    return w->st != GMARK_CSS_OK ? w->st : st;
  }
  GMARK_CSS_Serialize_Options vo = gmark_css_serialize_options_default();
  vo.allocator = &core->alloc;
  char * rest = NULL;
  size_t rest_length = 0;
  st = gmark_css_serialize_values_buffer(p + i + 1, n - i - 1, &vo, &rest, &rest_length);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  while (rest_length && (rest[rest_length - 1] == ' ' || rest[rest_length - 1] == '\n' || rest[rest_length - 1] == '\t')) {
    rest_length--;
  }
  emit(w, rest, rest_length);
  gmark_css_serialize_buffer_free(&vo, rest);
  return w->st;
}

/// The `@name prelude {` of a grouping rule. `@media` always has a space before the queries, even when there are none (the list is empty and serializes as nothing).
static GMARK_CSS_Status write_group_header(sw * w, css_rule * rule) {
  GMARK_CSS_Atrule * a = NULL;
  GMARK_CSS_Status st = typed_rule(w->core, rule, true, &a);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  size_t name_length = 0, prelude_length = 0;
  const char * name = gmark_css_atrule_name(a, &name_length);
  const char * prelude = gmark_css_atrule_prelude_text(a, &prelude_length);
  emitz(w, "@");
  emit(w, name, name_length);
  bool root_in_style = false;
  if (rule->kind == GMARK_CSSOM_RULE_SCOPE && rule->nested) {
    bool relative = false, in_scope = false;
    selector_context(rule, &relative, &in_scope);
    root_in_style = !in_scope;
  }
  bool handled = false;
  if (root_in_style && prelude_length) {
    emitz(w, " ");
    st = write_nested_scope_prelude(w, rule, &handled);
    if (st != GMARK_CSS_OK) {
      gmark_css_atrule_free(a);
      return st;
    }
  }
  if (!handled && (prelude_length || rule->kind == GMARK_CSSOM_RULE_MEDIA)) {
    if (!(root_in_style && prelude_length)) {
      emitz(w, " ");
    }
    if (rule->media_read) {
      /* an `@media` whose last query the end of the input closed is written as it was read (the typed model holds the closed one) */
      tbuf shown;
      tb_init(&shown, &w->core->alloc);
      st = css_rule_prelude_read(rule, prelude, prelude_length, &shown);
      if (st == GMARK_CSS_OK && shown.oom) {
        st = GMARK_CSS_E_OOM;
      }
      if (st == GMARK_CSS_OK) {
        emit(w, shown.data, shown.len);
      }
      tb_free(&shown);
      if (st != GMARK_CSS_OK) {
        gmark_css_atrule_free(a);
        return st;
      }
    }
    else {
      emit(w, prelude, prelude_length);
    }
  }
  emitz(w, " {");
  gmark_css_atrule_free(a);
  return w->st;
}

/// An `@private` rule (Functions and Mixins 1) has no interface in the CSSOM, and its contents are what makes it a rule: its custom properties, the group rules and the `@property` rules in it.
/// They are written as the syntax serializes them, each declaration and rule after a space, so that the text reads back as the rule it is (the rule of a style rule that was changed is read again
/// from its text).
static GMARK_CSS_Status write_private(sw * w, const GMARK_CSS_Rule * node) {
  const GMARK_Tree_Sink sink = sw_sink(w);
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  emitz(w, "@private {");
  for (size_t i = 0; i < node->content_count && w->st == GMARK_CSS_OK; i++) {
    const GMARK_CSS_Block_Item * it = &node->contents[i];
    if (it->kind == GMARK_CSS_ITEM_DECLARATIONS) {
      for (size_t k = 0; k < it->declaration_count && w->st == GMARK_CSS_OK; k++) {
        emitz(w, " ");
        const GMARK_CSS_Status st = gmark_css_serialize_declaration(&it->declarations[k], &so, &sink);
        if (st != GMARK_CSS_OK) {
          return w->st != GMARK_CSS_OK ? w->st : st;
        }
        emitz(w, ";");
      }
    }
    else {
      emitz(w, " ");
      const GMARK_CSS_Status st = gmark_css_serialize_rule(it->rule, true, &so, &sink);
      if (st != GMARK_CSS_OK) {
        return w->st != GMARK_CSS_OK ? w->st : st;
      }
    }
  }
  emitz(w, " }");
  return w->st;
}

/// Write the opening of a rule, and all of it when it holds no rules.
static GMARK_CSS_Status open_rule(sw * w, css_rule * rule, form * out) {
  css_core * core = w->core;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  *out = FORM_DONE;
  switch ((GMARK_CSSOM_Rule_Kind)rule->kind) {
  case GMARK_CSSOM_RULE_STYLE: {
    st = write_selectors(w, rule);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    emitz(w, " {");
    tbuf d;
    tb_init(&d, &core->alloc);
    st = declarations_text(rule, &d, w->lost);
    if (st == GMARK_CSS_OK && d.oom) {
      st = GMARK_CSS_E_OOM;
    }
    if (st == GMARK_CSS_OK) {
      if (!has_children(rule)) {
        if (d.len) {
          emitz(w, " ");
          emit(w, d.data, d.len);
        }
        emitz(w, " }");
      }
      else {
        if (d.len) {
          emitz(w, "\n  ");
          emit(w, d.data, d.len);
        }
        *out = FORM_KIDS;
      }
    }
    tb_free(&d);
    return st != GMARK_CSS_OK ? st : w->st;
  }
  case GMARK_CSSOM_RULE_NESTED_DECLARATIONS:
  case GMARK_CSSOM_RULE_FUNCTION_DECLARATIONS: {
    tbuf d;
    tb_init(&d, &core->alloc);
    st = declarations_text(rule, &d, w->lost);
    if (st == GMARK_CSS_OK && d.oom) {
      st = GMARK_CSS_E_OOM;
    }
    if (st == GMARK_CSS_OK) {
      emit(w, d.data, d.len);
    }
    tb_free(&d);
    return st != GMARK_CSS_OK ? st : w->st;
  }
  case GMARK_CSSOM_RULE_MEDIA:
  case GMARK_CSSOM_RULE_SUPPORTS:
  case GMARK_CSSOM_RULE_CONTAINER:
  case GMARK_CSSOM_RULE_STARTING_STYLE:
  case GMARK_CSSOM_RULE_SCOPE:
  case GMARK_CSSOM_RULE_WHEN:
  case GMARK_CSSOM_RULE_ELSE:
    st = write_group_header(w, rule);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    if (has_children(rule)) {
      *out = FORM_KIDS;
    }
    else {
      emitz(w, "\n}");
    }
    return w->st;
  case GMARK_CSSOM_RULE_FUNCTION:
    st = write_function_header(w, rule);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    emitz(w, " {");
    if (has_children(rule)) {
      *out = FORM_KIDS_INLINE;
    }
    else {
      emitz(w, " }");   /* "{ }": the pinned page's `@function --empty() { }` */
    }
    return w->st;
  case GMARK_CSSOM_RULE_MIXIN:
  case GMARK_CSSOM_RULE_APPLY:
  case GMARK_CSSOM_RULE_CONTENTS:
    /* CSS Functions and Mixins 1, "serialize a CSSMixinRule" and the three that follow it: `@mixin` and the parameters, `{`, a SPACE, the rules inside each after the one before it with a SPACE
       between (an empty string is left out), a SPACE and `}`. The draft writes no SPACE before the `{` of a mixin (the other three have it, as `@function` does): it is written here. */
    if (rule->kind == GMARK_CSSOM_RULE_MIXIN) {
      st = write_mixin_header(w, rule);
    }
    else if (rule->kind == GMARK_CSSOM_RULE_APPLY) {
      st = write_apply_header(w, rule);
    }
    else {
      emitz(w, "@contents");
    }
    if (st != GMARK_CSS_OK) {
      return st;
    }
    if (!rule->has_block && rule->kind != GMARK_CSSOM_RULE_MIXIN) {
      emitz(w, ";");
      return w->st;
    }
    emitz(w, " {");
    if (has_children(rule)) {
      *out = FORM_KIDS_INLINE;
    }
    else {
      emitz(w, "  }");
    }
    return w->st;
  case GMARK_CSSOM_RULE_LAYER:
    if (rule->has_block) {
      st = write_group_header(w, rule);
      if (st != GMARK_CSS_OK) {
        return st;
      }
      if (has_children(rule)) {
        *out = FORM_KIDS;
      }
      else {
        emitz(w, "\n}");
      }
      return w->st;
    }
    break;
  case GMARK_CSSOM_RULE_KEYFRAMES: {
    GMARK_CSS_Atrule * a = NULL;
    st = typed_rule(core, rule, true, &a);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    const GMARK_Tree_Sink sink = sw_sink(w);
    st = css_atrule_serialize_part(a, false, &sink, NULL);
    gmark_css_atrule_free(a);
    if (st != GMARK_CSS_OK) {
      return w->st != GMARK_CSS_OK ? w->st : st;
    }
    emitz(w, " {");
    if (has_children(rule)) {
      *out = FORM_KIDS;
    }
    else {
      emitz(w, " }");
    }
    return w->st;
  }
  case GMARK_CSSOM_RULE_PAGE: {
    GMARK_CSS_Atrule * a = NULL;
    st = typed_rule(core, rule, false, &a);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    const GMARK_Tree_Sink sink = sw_sink(w);
    st = css_atrule_serialize_part(a, false, &sink, NULL);
    if (st == GMARK_CSS_OK) {
      emitz(w, " {");
      collect c;
      tb_init(&c.b, &core->alloc);
      GMARK_Tree_Sink dsink;
      memset(&dsink, 0, sizeof dsink);
      dsink.user = &c;
      dsink.write = collect_write;
      st = css_atrule_serialize_part(a, true, &dsink, w->lost);
      if (c.b.oom) {
        st = GMARK_CSS_E_OOM;
      }
      if (st == GMARK_CSS_OK) {
        if (!has_children(rule)) {
          if (c.b.len) {
            emitz(w, " ");
            emit(w, c.b.data, c.b.len);
          }
          emitz(w, " }");
        }
        else {
          if (c.b.len) {
            emitz(w, "\n  ");
            emit(w, c.b.data, c.b.len);
          }
          *out = FORM_KIDS;
        }
      }
      tb_free(&c.b);
    }
    gmark_css_atrule_free(a);
    return st != GMARK_CSS_OK ? st : w->st;
  }
  case GMARK_CSSOM_RULE_KEYFRAME: {
    GMARK_CSS_Atrule * a = NULL;
    st = css_atrule_parse_keyframe(core->registry, rule->node, &core->alloc, &a);
    if (st == GMARK_CSS_OK && !a) {
      st = GMARK_CSS_E_INTERNAL;
    }
    if (st != GMARK_CSS_OK) {
      return st;
    }
    const GMARK_Tree_Sink sink = sw_sink(w);
    st = css_atrule_serialize_lost(a, &sink, w->lost);
    gmark_css_atrule_free(a);
    return st != GMARK_CSS_OK ? st : w->st;
  }
  case GMARK_CSSOM_RULE_PRESERVED:
    if (rule->node && rule->node->kind == GMARK_CSS_RULE_AT && css_ascii_ieq(&rule->node->name, "private")) {
      return write_private(w, rule->node);
    }
    break;
  default:
    break;
  }
  /* every other kind is its typed model's serialization */
  GMARK_CSS_Atrule * a = NULL;
  st = typed_rule(core, rule, false, &a);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (rule->kind == GMARK_CSSOM_RULE_IMPORT && rule->media_read) {
    /* the typed model writes the media of an `@import` last, and as the canonical text has it: the unclosed ones are put back as they were read */
    collect c;
    tb_init(&c.b, &core->alloc);
    const GMARK_Tree_Sink csink = {collect_write, &c};
    st = gmark_css_atrule_serialize(a, &csink);
    size_t pl = 0;
    const char * prelude = gmark_css_atrule_prelude_text(a, &pl);
    const size_t from = css_import_media_start(prelude, pl);
    if (st == GMARK_CSS_OK && c.b.oom) {
      st = GMARK_CSS_E_OOM;
    }
    if (st == GMARK_CSS_OK) {
      tbuf shown;
      tb_init(&shown, &core->alloc);
      st = css_rule_prelude_read(rule, prelude, pl, &shown);   /* the whole prelude: the pieces before the media are the same text */
      if (st == GMARK_CSS_OK && shown.oom) {
        st = GMARK_CSS_E_OOM;
      }
      const size_t closed = pl - from;
      /* `...<media>;` */
      if (st == GMARK_CSS_OK && c.b.len >= closed + 1 && c.b.data[c.b.len - 1] == ';' && memcmp(c.b.data + c.b.len - 1 - closed, prelude + from, closed) == 0) {
        emit(w, c.b.data, c.b.len - 1 - closed);
        emit(w, shown.data + from, shown.len - from);
        emitz(w, ";");
      }
      else if (st == GMARK_CSS_OK) {
        emit(w, c.b.data, c.b.len);
      }
      tb_free(&shown);
    }
    tb_free(&c.b);
    gmark_css_atrule_free(a);
    return st != GMARK_CSS_OK ? st : w->st;
  }
  const GMARK_Tree_Sink sink = sw_sink(w);
  st = css_atrule_serialize_lost(a, &sink, w->lost);
  gmark_css_atrule_free(a);
  return st != GMARK_CSS_OK ? st : w->st;
}

/* ---- the walk ---------------------------------------------------------------------------------------------------------------------------------------- */

typedef struct {
  css_rule * rule;
  css_rule * next;
  bool inl;          ///< The rules inside are written after a SPACE each and closed by a SPACE and `}` (FORM_KIDS_INLINE).
} sframe;

/// Write a rule and the rules inside it, with an explicit stack.
static GMARK_CSS_Status write_rule(sw * w, css_rule * top) {
  css_core * core = w->core;
  GMARK_Allocator a = core->alloc;
  sframe * stack = NULL;
  size_t sp = 0, cap = 0;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  css_rule * pending = top;   /* a rule to open next */
  for (;;) {
    if (pending) {
      form f = FORM_DONE;
      st = open_rule(w, pending, &f);
      if (st != GMARK_CSS_OK) {
        break;
      }
      if (f == FORM_KIDS || f == FORM_KIDS_INLINE) {
        if (sp == cap) {
          sframe * grown = gmark_allocator_realloc(&a, stack, (cap ? cap * 2 : 16) * sizeof *grown);
          if (!grown) {
            st = GMARK_CSS_E_OOM;
            break;
          }
          stack = grown;
          cap = cap ? cap * 2 : 16;
        }
        stack[sp].rule = pending;
        stack[sp].next = next_written(css_rule_list_first(&pending->rules));
        stack[sp].inl = f == FORM_KIDS_INLINE;
        sp++;
      }
      pending = NULL;
      continue;
    }
    if (sp == 0) {
      break;
    }
    sframe * f = &stack[sp - 1];
    if (!f->next) {
      emitz(w, f->inl ? " }" : "\n}");
      sp--;
      if (w->st != GMARK_CSS_OK) {
        st = w->st;
        break;
      }
      continue;
    }
    pending = f->next;
    f->next = next_written(css_rule_list_next(pending));
    emitz(w, f->inl ? " " : "\n  ");
  }
  gmark_allocator_free(&a, stack);
  return st != GMARK_CSS_OK ? st : w->st;
}

/* ---- the public calls --------------------------------------------------------------------------------------------------------------------------------- */

GMARK_CSS_Status gmark_cssom_rule_serialize(const GMARK_CSSOM_Rule * rule, const GMARK_Tree_Sink * sink) {
  if (!rule || !sink || !sink->write) {
    return GMARK_CSS_E_INVALID;
  }
  css_rule * r = (css_rule *)(uintptr_t)rule;
  css_core * core = r->obj.core;
  sw w = {core, sink, 0, GMARK_CSS_OK, NULL};
  /* the sink is the caller's code, run in the middle of a walk over the rules: a mutation from it is refused, as from any callback */
  core->in_callback++;
  GMARK_CSS_Status st;
  if (r->cache && r->cache->version == r->version) {
    emit(&w, r->cache->text, r->cache->length);
    core->counters.cache_hits++;
    st = w.st;
  }
  else {
    st = write_rule(&w, r);
  }
  core->in_callback--;
  return st;
}

GMARK_CSS_Status css_rule_text_pending(css_rule * rule, char ** out, size_t * length, css_lost_list * lost) {
  css_core * core = rule->obj.core;
  collect c;
  tb_init(&c.b, &core->alloc);
  GMARK_Tree_Sink sink;
  memset(&sink, 0, sizeof sink);
  sink.user = &c;
  sink.write = collect_write;
  sw w = {core, &sink, 0, GMARK_CSS_OK, lost};   /* never the cached text, which has no note of what it could not say */
  GMARK_CSS_Status st = write_rule(&w, rule);
  if (c.b.oom) {
    st = GMARK_CSS_E_OOM;
  }
  if (st != GMARK_CSS_OK) {
    tb_free(&c.b);
    return st;
  }
  *out = tb_take(&c.b, length);
  return *out ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
}

GMARK_CSS_Status gmark_cssom_rule_css_text(GMARK_CSSOM_Rule * rule, char ** out, size_t * length) {
  if (!rule || !out) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = rule->obj.core;
  GMARK_Allocator a = core->alloc;
  const bool leaf = rule->rules.count == 0;   /* a rule whose rules are all written as nothing is not a leaf: its text depends on theirs */
  if (leaf && rule->cache && rule->cache->version == rule->version) {
    char * copy = css_core_dup(core, rule->cache->text, rule->cache->length);
    if (!copy) {
      return GMARK_CSS_E_OOM;
    }
    core->counters.cache_hits++;
    *out = copy;
    if (length) {
      *length = rule->cache->length;
    }
    return GMARK_CSS_OK;
  }
  collect c;
  tb_init(&c.b, &a);
  GMARK_Tree_Sink sink;
  memset(&sink, 0, sizeof sink);
  sink.user = &c;
  sink.write = collect_write;
  sw w = {core, &sink, 0, GMARK_CSS_OK, NULL};
  GMARK_CSS_Status st = write_rule(&w, rule);
  if (c.b.oom) {
    st = GMARK_CSS_E_OOM;   /* the sink that ran out of memory reported a refusal */
  }
  if (st != GMARK_CSS_OK) {
    tb_free(&c.b);
    return st;
  }
  size_t n = 0;
  char * text = tb_take(&c.b, &n);
  if (!text) {
    return GMARK_CSS_E_OOM;
  }
  if (leaf) {
    cache_fill(rule, text, n);
  }
  *out = text;
  if (length) {
    *length = n;
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_sheet_serialize(const GMARK_CSSOM_Sheet * sheet, const GMARK_Tree_Sink * sink) {
  if (!sheet || !sink || !sink->write) {
    return GMARK_CSS_E_INVALID;
  }
  if (!sheet->origin_clean) {
    return GMARK_CSS_E_SECURITY;
  }
  css_core * core = sheet->obj.core;
  sw w = {core, sink, 0, GMARK_CSS_OK, NULL};
  GMARK_CSS_Status st = GMARK_CSS_OK;
  core->in_callback++;   /* the sink is the caller's code, run in the middle of a walk over the rules */
  for (css_rule * r = css_rule_list_first(&sheet->rules); r && st == GMARK_CSS_OK; r = css_rule_list_next(r)) {
    st = write_rule(&w, r);
    if (st == GMARK_CSS_OK) {
      emitz(&w, "\n");
      st = w.st;
    }
  }
  core->in_callback--;
  return st;
}

/* ---- what the setters and the typed declaration block read ------------------------------------------------------------------------------------ */

GMARK_CSS_Status css_rule_typed(css_core * core, const css_rule * rule, bool shallow, GMARK_CSS_Atrule ** out) {
  if (!(css_kind((GMARK_CSSOM_Rule_Kind)rule->kind)->flags & CSS_KIND_LIST_ANY)) {
    shallow = false;   /* only a rule that has rules inside it can be read without them */
  }
  if (rule->kind == GMARK_CSSOM_RULE_KEYFRAME) {
    GMARK_CSS_Atrule * a = NULL;
    GMARK_CSS_Status st = css_atrule_parse_keyframe(core->registry, rule->node, &core->alloc, &a);
    if (st == GMARK_CSS_OK && !a) {
      st = GMARK_CSS_E_INTERNAL;
    }
    *out = a;
    return st;
  }
  return typed_rule(core, rule, shallow, out);
}

GMARK_CSS_Status css_rule_selector_text(css_rule * rule, tbuf * out) {
  sw w;
  memset(&w, 0, sizeof w);
  w.core = rule->obj.core;
  collect c;
  tb_init(&c.b, &w.core->alloc);
  GMARK_Tree_Sink sink;
  memset(&sink, 0, sizeof sink);
  sink.user = &c;
  sink.write = collect_write;
  w.sink = &sink;
  w.st = GMARK_CSS_OK;
  GMARK_CSS_Status st = write_selectors(&w, rule);
  if (st == GMARK_CSS_OK && c.b.oom) {
    st = GMARK_CSS_E_OOM;
  }
  if (st == GMARK_CSS_OK && !tb_put(out, c.b.data, c.b.len)) {
    st = GMARK_CSS_E_OOM;
  }
  tb_free(&c.b);
  return st;
}
