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

/*
 * CSSUnparsedValue and CSSVariableReferenceValue of CSS Typed OM (the draft's "CSSUnparsedValue objects", "Raw CSS tokens: properties with var() references" and "var() References"):
 * the objects, and the reification of a list of component values into fragments and variable references.
 */

#include "css_internal.h"
#include "typed_internal.h"

#include <string.h>

/* ---- fragments ------------------------------------------------------------------------------------------------------------------------------------ */

static GMARK_CSS_Status copy_text(GMARK_Typed_Value * v, const char * text, size_t length) {
  char * copy = gmark_allocator_malloc(&v->alloc, length + 1);
  if (!copy) {
    return GMARK_CSS_E_OOM;
  }
  if (length) {
    memcpy(copy, text, length);
  }
  copy[length] = '\0';
  gmark_allocator_free(&v->alloc, v->text);
  v->text = copy;
  v->text_length = length;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_typed_string_new(const GMARK_Allocator * allocator, const char * text, size_t length, GMARK_Typed_Value ** out) {
  if (!out || (!text && length)) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_Typed_Value * v = typed_node_new(allocator, GMARK_TYPED_STRING);
  if (!v) {
    return GMARK_CSS_E_OOM;
  }
  const GMARK_CSS_Status st = copy_text(v, text, length);
  if (st != GMARK_CSS_OK) {
    gmark_typed_release(v);
    return st;
  }
  *out = v;
  return GMARK_CSS_OK;
}

const char * gmark_typed_string_text(const GMARK_Typed_Value * value, size_t * length) {
  if (!value || value->kind != GMARK_TYPED_STRING) {
    return NULL;
  }
  if (length) {
    *length = value->text_length;
  }
  return value->text;
}

static bool is_fragment(const GMARK_Typed_Value * v) {
  return v && (v->kind == GMARK_TYPED_STRING || v->kind == GMARK_TYPED_VARREF);
}

/* ---- unparsed values ------------------------------------------------------------------------------------------------------------------------------ */

/// Whether `inner` is `outer` or holds it, at any depth: the fallbacks of a variable reference and the references of an unparsed value are the only edges.
static bool holds(const GMARK_Typed_Value * inner, const GMARK_Typed_Value * outer, size_t depth) {
  if (inner == outer) {
    return true;
  }
  if (depth > TYPED_MAX_DEPTH) {
    return true;   /* so deep that it is refused whatever it holds */
  }
  for (size_t i = 0; i < inner->count; i++) {
    if (holds(inner->items[i], outer, depth + 1)) {
      return true;
    }
  }
  return false;
}

/// The depth of a value made of fragments: 1 for a fragment, 1 + the deepest of what it holds otherwise (a value is refused when it would be deeper than the limit, as the math values are).
static size_t depth_of(const GMARK_Typed_Value * v) {
  size_t d = 0;
  for (size_t i = 0; i < v->count; i++) {
    if (v->items[i]->depth > d) {
      d = v->items[i]->depth;
    }
  }
  return d + 1;
}

GMARK_CSS_Status gmark_typed_unparsed_new(const GMARK_Allocator * allocator, GMARK_Typed_Value * const * members, size_t count, GMARK_Typed_Value ** out) {
  if (!out || (!members && count)) {
    return GMARK_CSS_E_INVALID;
  }
  for (size_t i = 0; i < count; i++) {
    if (!is_fragment(members[i])) {
      return GMARK_CSS_E_TYPE_ERROR;
    }
  }
  GMARK_Typed_Value * v = typed_node_new(allocator, GMARK_TYPED_UNPARSED);
  if (!v) {
    return GMARK_CSS_E_OOM;
  }
  if (count) {
    v->items = gmark_allocator_calloc(&v->alloc, count, sizeof *v->items);
    if (!v->items) {
      gmark_typed_release(v);
      return GMARK_CSS_E_OOM;
    }
    for (size_t i = 0; i < count; i++) {
      v->items[i] = gmark_typed_retain(members[i]);
      v->count = i + 1;
    }
  }
  v->depth = depth_of(v);
  if (v->depth > TYPED_MAX_DEPTH) {
    gmark_typed_release(v);
    return GMARK_CSS_E_LIMIT_DEPTH;
  }
  *out = v;
  return GMARK_CSS_OK;
}

size_t gmark_typed_unparsed_length(const GMARK_Typed_Value * value) {
  return value && value->kind == GMARK_TYPED_UNPARSED ? value->count : 0;
}

GMARK_Typed_Value * gmark_typed_unparsed_at(const GMARK_Typed_Value * value, size_t index) {
  return value && value->kind == GMARK_TYPED_UNPARSED && index < value->count ? value->items[index] : NULL;
}

GMARK_CSS_Status gmark_typed_unparsed_set(GMARK_Typed_Value * value, size_t index, GMARK_Typed_Value * member) {
  if (!value || value->kind != GMARK_TYPED_UNPARSED || !member) {
    return GMARK_CSS_E_INVALID;
  }
  if (index > value->count) {
    return GMARK_CSS_E_RANGE_ERROR;
  }
  if (!is_fragment(member) || holds(member, value, 1) || member->depth + 1 > TYPED_MAX_DEPTH) {
    return GMARK_CSS_E_TYPE_ERROR;
  }
  if (index == value->count) {
    GMARK_Typed_Value ** grown = gmark_allocator_realloc(&value->alloc, value->items, (value->count + 1) * sizeof *grown);
    if (!grown) {
      return GMARK_CSS_E_OOM;
    }
    value->items = grown;
    value->items[value->count++] = gmark_typed_retain(member);
  }
  else {
    GMARK_Typed_Value * old = value->items[index];
    value->items[index] = gmark_typed_retain(member);
    gmark_typed_release(old);
  }
  value->depth = depth_of(value);
  return GMARK_CSS_OK;
}

/* ---- variable references -------------------------------------------------------------------------------------------------------------------------- */

GMARK_CSS_Status gmark_typed_varref_new(const GMARK_Allocator * allocator, const char * variable, size_t length, GMARK_Typed_Value * fallback, GMARK_Typed_Value ** out) {
  if (!out || (!variable && length)) {
    return GMARK_CSS_E_INVALID;
  }
  if (!css_custom_name_ok(variable, length) || (fallback && fallback->kind != GMARK_TYPED_UNPARSED)) {
    return GMARK_CSS_E_TYPE_ERROR;
  }
  if (fallback && fallback->depth + 1 > TYPED_MAX_DEPTH) {
    return GMARK_CSS_E_LIMIT_DEPTH;
  }
  GMARK_Typed_Value * v = typed_node_new(allocator, GMARK_TYPED_VARREF);
  if (!v) {
    return GMARK_CSS_E_OOM;
  }
  GMARK_CSS_Status st = copy_text(v, variable, length);
  if (st == GMARK_CSS_OK && fallback) {
    v->items = gmark_allocator_calloc(&v->alloc, 1, sizeof *v->items);
    if (!v->items) {
      st = GMARK_CSS_E_OOM;
    }
    else {
      v->items[0] = gmark_typed_retain(fallback);
      v->count = 1;
      v->depth = fallback->depth + 1;
    }
  }
  if (st != GMARK_CSS_OK) {
    gmark_typed_release(v);
    return st;
  }
  *out = v;
  return GMARK_CSS_OK;
}

const char * gmark_typed_varref_variable(const GMARK_Typed_Value * value, size_t * length) {
  if (!value || value->kind != GMARK_TYPED_VARREF) {
    return NULL;
  }
  if (length) {
    *length = value->text_length;
  }
  return value->text;
}

GMARK_CSS_Status gmark_typed_varref_set_variable(GMARK_Typed_Value * value, const char * variable, size_t length) {
  if (!value || value->kind != GMARK_TYPED_VARREF || (!variable && length)) {
    return GMARK_CSS_E_INVALID;
  }
  if (!css_custom_name_ok(variable, length)) {
    return GMARK_CSS_E_TYPE_ERROR;
  }
  return copy_text(value, variable, length);
}

GMARK_Typed_Value * gmark_typed_varref_fallback(const GMARK_Typed_Value * value) {
  return value && value->kind == GMARK_TYPED_VARREF && value->count ? value->items[0] : NULL;
}

/* ---- where two tokens would run together --------------------------------------------------------------------------------------------------------- */

/// Whether the serializer (CSS Syntax "Serialization") puts an empty comment between two component values written one after the other, so that they read back as two.
static GMARK_CSS_Status pair_needs_comment(const GMARK_Allocator * a, const GMARK_CSS_Component_Value * first, const GMARK_CSS_Component_Value * second, bool * found) {
  GMARK_CSS_Component_Value pair[2] = {*first, *second};
  pair[0].children = NULL;   /* only the end of the first and the start of the second matter: a function or a block is written as its opening and closing */
  pair[0].child_count = 0;
  pair[1].children = NULL;
  pair[1].child_count = 0;
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.allocator = a;
  char * text = NULL;
  size_t n = 0;
  const GMARK_CSS_Status st = gmark_css_serialize_values_buffer(pair, 2, &so, &text, &n);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  *found = false;
  for (size_t i = 0; i + 4 <= n && !*found; i++) {
    *found = memcmp(text + i, "/**/", 4) == 0;
  }
  gmark_css_serialize_buffer_free(&so, text);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status typed_fragments_need_comment(const GMARK_Allocator * allocator, const char * first, size_t first_length, const char * second, size_t second_length, bool * need) {
  *need = false;
  if (!first_length || !second_length) {
    return GMARK_CSS_OK;
  }
  const GMARK_Allocator * a = allocator ? allocator : gmark_allocator_default();
  GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
  po.allocator = a;
  GMARK_CSS_Tree * t1 = NULL;
  GMARK_CSS_Tree * t2 = NULL;
  GMARK_CSS_Status st = gmark_css_parse_component_values(first, first_length, &po, &t1, NULL);
  if (st == GMARK_CSS_OK && t1 && t1->value_count) {
    st = gmark_css_parse_component_values(second, second_length, &po, &t2, NULL);
    if (st == GMARK_CSS_OK && t2 && t2->value_count) {
      st = pair_needs_comment(a, &t1->values[t1->value_count - 1], &t2->values[0], need);
    }
  }
  gmark_css_tree_free(t1);
  gmark_css_tree_free(t2);
  /* text that is not a list of component values (an unclosed bracket is one, a stray token is too) has no end or start to read: nothing separates it */
  return st == GMARK_CSS_E_OOM ? st : GMARK_CSS_OK;
}

/* ---- reification of a list of component values --------------------------------------------------------------------------------------------------- */

typedef struct {
  const GMARK_Allocator * alloc;
  GMARK_Typed_Value ** items;
  size_t count, cap;
  char * text;      ///< The run of text that is not a reference yet.
  size_t len, tcap;
  const GMARK_CSS_Component_Value * prev;   ///< The last value written into the run, when what follows it could run on into it; else NULL.
} emitter;

static void emitter_free(emitter * e) {
  for (size_t i = 0; i < e->count; i++) {
    gmark_typed_release(e->items[i]);
  }
  gmark_allocator_free(e->alloc, e->items);
  gmark_allocator_free(e->alloc, e->text);
}

static GMARK_CSS_Status push(emitter * e, GMARK_Typed_Value * v) {
  if (e->count == e->cap) {
    const size_t cap = e->cap ? e->cap * 2 : 8;
    GMARK_Typed_Value ** grown = gmark_allocator_realloc(e->alloc, e->items, cap * sizeof *grown);
    if (!grown) {
      gmark_typed_release(v);
      return GMARK_CSS_E_OOM;
    }
    e->items = grown;
    e->cap = cap;
  }
  e->items[e->count++] = v;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status append(emitter * e, const char * s, size_t n) {
  if (e->len + n + 1 > e->tcap) {
    size_t cap = e->tcap ? e->tcap : 64;
    while (cap < e->len + n + 1) {
      cap *= 2;
    }
    char * grown = gmark_allocator_realloc(e->alloc, e->text, cap);
    if (!grown) {
      return GMARK_CSS_E_OOM;
    }
    e->text = grown;
    e->tcap = cap;
  }
  memcpy(e->text + e->len, s, n);
  e->len += n;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status flush(emitter * e) {
  if (!e->len) {
    return GMARK_CSS_OK;
  }
  GMARK_Typed_Value * s = NULL;
  const GMARK_CSS_Status st = gmark_typed_string_new(e->alloc, e->text, e->len, &s);
  e->len = 0;
  e->prev = NULL;
  return st != GMARK_CSS_OK ? st : push(e, s);
}

static bool name_is(const GMARK_CSS_Component_Value * cv, const char * name) {
  const size_t n = strlen(name);
  if (cv->value.length != n) {
    return false;
  }
  for (size_t i = 0; i < n; i++) {
    const char c = cv->value.data[i];
    if ((c >= 'A' && c <= 'Z' ? c + 32 : c) != name[i]) {
      return false;
    }
  }
  return true;
}

static bool is_ws(const GMARK_CSS_Component_Value * cv) {
  return cv->kind == GMARK_CSS_VALUE_TOKEN && cv->type == GMARK_CSS_TOKEN_WHITESPACE;
}

/// Before `next` is written: the empty comment the serializer would put between it and the value before it (a value written alone knows nothing of its neighbors), and not a second white space.
static GMARK_CSS_Status before(emitter * e, const GMARK_CSS_Component_Value * next, bool * skip) {
  *skip = false;
  if (!e->prev) {
    return GMARK_CSS_OK;
  }
  if (is_ws(e->prev) && is_ws(next)) {
    *skip = true;
    return GMARK_CSS_OK;
  }
  bool need = false;
  const GMARK_CSS_Status st = pair_needs_comment(e->alloc, e->prev, next, &need);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  return need ? append(e, "/**/", 4) : GMARK_CSS_OK;
}

static GMARK_CSS_Status serialize_one(emitter * e, const GMARK_CSS_Component_Value * cv, char ** out, size_t * length) {
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.allocator = e->alloc;
  return gmark_css_serialize_values_buffer(cv, 1, &so, out, length);
}

static GMARK_CSS_Status emit(emitter * e, const GMARK_CSS_Component_Value * values, size_t count, size_t depth);

/// The values as an unparsed value of their own (a fallback).
static GMARK_CSS_Status reify_list(const GMARK_Allocator * a, const GMARK_CSS_Component_Value * values, size_t count, size_t depth, GMARK_Typed_Value ** out) {
  emitter e = {a, NULL, 0, 0, NULL, 0, 0, NULL};
  GMARK_CSS_Status st = emit(&e, values, count, depth);
  if (st == GMARK_CSS_OK) {
    st = flush(&e);
  }
  if (st == GMARK_CSS_OK) {
    st = gmark_typed_unparsed_new(a, e.items, e.count, out);
  }
  emitter_free(&e);
  return st;
}

/// A `var()` that is one: a custom property name, then the end or a comma. Its fallback is what follows the comma.
static GMARK_CSS_Status emit_var(emitter * e, const GMARK_CSS_Component_Value * fn, size_t depth, bool * done) {
  size_t i = 0;
  *done = false;
  while (i < fn->child_count && is_ws(&fn->children[i])) {
    i++;
  }
  if (i == fn->child_count || fn->children[i].kind != GMARK_CSS_VALUE_TOKEN || fn->children[i].type != GMARK_CSS_TOKEN_IDENT || !css_custom_name_ok(fn->children[i].value.data, fn->children[i].value.length)) {
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Component_Value * name = &fn->children[i++];
  while (i < fn->child_count && is_ws(&fn->children[i])) {
    i++;
  }
  const GMARK_CSS_Component_Value * comma = NULL;
  if (i < fn->child_count) {
    if (fn->children[i].kind != GMARK_CSS_VALUE_TOKEN || fn->children[i].type != GMARK_CSS_TOKEN_COMMA) {
      return GMARK_CSS_OK;
    }
    comma = &fn->children[i++];
  }
  /* the name is "the serialization of the <custom-ident>": an ident token written as one */
  char * variable = NULL;
  size_t variable_length = 0;
  GMARK_CSS_Status st = serialize_one(e, name, &variable, &variable_length);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_Typed_Value * fallback = NULL;
  if (comma) {
    st = reify_list(e->alloc, fn->children + i, fn->child_count - i, depth + 1, &fallback);
  }
  GMARK_Typed_Value * ref = NULL;
  if (st == GMARK_CSS_OK) {
    st = gmark_typed_varref_new(e->alloc, variable, variable_length, fallback, &ref);
  }
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.allocator = e->alloc;
  gmark_css_serialize_buffer_free(&so, variable);
  gmark_typed_release(fallback);
  if (st == GMARK_CSS_OK) {
    st = flush(e);
  }
  if (st == GMARK_CSS_OK) {
    st = push(e, ref);
    ref = NULL;
  }
  gmark_typed_release(ref);
  *done = st == GMARK_CSS_OK;
  return st;
}

static GMARK_CSS_Status emit(emitter * e, const GMARK_CSS_Component_Value * values, size_t count, size_t depth) {
  if (depth > TYPED_MAX_DEPTH) {
    return GMARK_CSS_E_LIMIT_DEPTH;
  }
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.allocator = e->alloc;
  for (size_t k = 0; k < count; k++) {
    const GMARK_CSS_Component_Value * cv = &values[k];
    GMARK_CSS_Status st;
    if (cv->kind == GMARK_CSS_VALUE_FUNCTION && name_is(cv, "var")) {
      /* what runs on into a reference is kept apart from it when the strings are written (typed_fragments_need_comment), not here */
      bool done = false;
      st = emit_var(e, cv, depth, &done);
      if (st != GMARK_CSS_OK) {
        return st;
      }
      if (done) {
        continue;
      }
    }
    bool skip = false;
    st = before(e, cv, &skip);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    if (skip) {
      continue;
    }
    if (cv->kind != GMARK_CSS_VALUE_TOKEN && cv->child_count) {
      /* a function or a block with something inside: its opening, its contents (which may hold references), its closing. The opening is the value written with nothing inside. */
      GMARK_CSS_Component_Value shell = *cv;
      shell.children = NULL;
      shell.child_count = 0;
      shell.flags &= ~(uint32_t)GMARK_CSS_FLAG_UNCLOSED;
      char * text = NULL;
      size_t length = 0;
      st = serialize_one(e, &shell, &text, &length);
      if (st != GMARK_CSS_OK) {
        return st;
      }
      st = length >= 1 ? append(e, text, length - 1) : GMARK_CSS_E_INVALID;
      const char close = length ? text[length - 1] : ')';
      gmark_css_serialize_buffer_free(&so, text);
      e->prev = NULL;
      if (st == GMARK_CSS_OK) {
        st = emit(e, cv->children, cv->child_count, depth + 1);
      }
      if (st == GMARK_CSS_OK) {
        st = append(e, &close, 1);
      }
      e->prev = NULL;
      if (st != GMARK_CSS_OK) {
        return st;
      }
      continue;
    }
    char * text = NULL;
    size_t length = 0;
    st = serialize_one(e, cv, &text, &length);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    st = append(e, text, length);
    gmark_css_serialize_buffer_free(&so, text);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    e->prev = cv;
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_typed_unparsed_from_text(const GMARK_Allocator * allocator, const char * text, size_t length, GMARK_Typed_Value ** out) {
  if (!out || (!text && length)) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_Allocator * a = allocator ? allocator : gmark_allocator_default();
  GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
  po.allocator = a;
  GMARK_CSS_Tree * tree = NULL;
  GMARK_CSS_Status st = gmark_css_parse_component_values(text ? text : "", length, &po, &tree, NULL);
  if (st != GMARK_CSS_OK || !tree) {
    gmark_css_tree_free(tree);
    return st == GMARK_CSS_OK || st == GMARK_CSS_E_SYNTAX ? GMARK_CSS_E_SYNTAX : st;
  }
  st = reify_list(a, tree->values, tree->value_count, 1, out);
  gmark_css_tree_free(tree);
  return st;
}
