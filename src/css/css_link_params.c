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
 * Link parameters (CSS Linked Parameters 1, 2): the `param()` of a value or of a fragment directive, made the value the linked document is given.
 */

#include <string.h>

#include <ghoti.io/markup/css/css_custom.h>
#include <ghoti.io/markup/css/css_link_params.h>
#include <ghoti.io/markup/css/css_parse.h>
#include <ghoti.io/markup/css/css_registry.h>
#include <ghoti.io/markup/css/css_serialize.h>

#include "css_compute_internal.h"
#include "css_internal.h"

void gmark_css_link_parameters_init(GMARK_CSS_Link_Parameters * list, const GMARK_Allocator * allocator) {
  memset(list, 0, sizeof *list);
  list->allocator = allocator ? *allocator : *gmark_allocator_default();
}

void gmark_css_link_parameters_clear(GMARK_CSS_Link_Parameters * list) {
  if (!list) {
    return;
  }
  for (size_t i = 0; i < list->count; i++) {
    gmark_allocator_free(&list->allocator, (char *)list->items[i].name.data);
  }
  gmark_allocator_free(&list->allocator, list->items);
  list->items = NULL;
  list->count = list->capacity = 0;
}

/// Add a parameter, in place of an earlier one of its name: "If multiple link parameters exist with the same name, the last one in the list is used".
static GMARK_CSS_Status add(GMARK_CSS_Link_Parameters * list, const GMARK_CSS_String * name, const char * value, size_t length) {
  /* one block holds both strings */
  char * text = gmark_allocator_malloc(&list->allocator, name->length + length + 2);
  if (!text) {
    return GMARK_CSS_E_OOM;
  }
  memcpy(text, name->data, name->length);
  text[name->length] = '\0';
  if (length) {
    memcpy(text + name->length + 1, value, length);
  }
  text[name->length + 1 + length] = '\0';
  size_t at = 0;
  while (at < list->count && (list->items[at].name.length != name->length || memcmp(list->items[at].name.data, name->data, name->length) != 0)) {
    at++;
  }
  if (at < list->count) {
    gmark_allocator_free(&list->allocator, (char *)list->items[at].name.data);
    memmove(&list->items[at], &list->items[at + 1], (list->count - at - 1) * sizeof *list->items);
    list->count--;
  }
  if (list->count == list->capacity) {
    const size_t capacity = list->capacity ? list->capacity * 2 : 4;
    GMARK_CSS_Link_Parameter * items = gmark_allocator_realloc(&list->allocator, list->items, capacity * sizeof *items);
    if (!items) {
      gmark_allocator_free(&list->allocator, text);
      return GMARK_CSS_E_OOM;
    }
    list->items = items;
    list->capacity = capacity;
  }
  GMARK_CSS_Link_Parameter * p = &list->items[list->count++];
  p->name.data = text;
  p->name.length = name->length;
  p->value.data = text + name->length + 1;
  p->value.length = length;
  return GMARK_CSS_OK;
}

static bool is_token(const GMARK_CSS_Component_Value * v, GMARK_CSS_Token_Type type) {
  return v->kind == GMARK_CSS_VALUE_TOKEN && v->type == type;
}

/// Leave out the white space at both ends of `*v`[0, *n).
static void trim(const GMARK_CSS_Component_Value ** v, size_t * n) {
  while (*n && is_token(&(*v)[0], GMARK_CSS_TOKEN_WHITESPACE)) {
    (*v)++;
    (*n)--;
  }
  while (*n && is_token(&(*v)[*n - 1], GMARK_CSS_TOKEN_WHITESPACE)) {
    (*n)--;
  }
}

/// The element's value of `name` for a `param()` that gives none: "the value of color on the element", "of the custom property with the specified name". `*text` stays NULL where it has none.
static GMARK_CSS_Status default_value(const GMARK_CSS_Computed_Style * style, const GMARK_CSS_String * name, bool custom, const GMARK_CSS_Serialize_Options * so, char ** text, size_t * length) {
  if (custom) {
    const GMARK_CSS_Custom_Value * v = NULL;
    return gmark_css_computed_custom_find(style, name->data, name->length, &v) && v ? gmark_css_custom_value_text(v, so, text, length) : GMARK_CSS_OK;
  }
  const GMARK_CSS_Property_Id id = gmark_css_registry_find_property(style->cc->registry, name->data, name->length);
  const GMARK_CSS_Value * v = id ? gmark_css_computed_root(style, id) : NULL;
  return v ? gmark_css_serialize_value_buffer(v, so, text, length) : GMARK_CSS_OK;
}

/// Read the arguments `a`[0, n) of one `param()`: `<param-spec> [ ':' <declaration-value>? ]?`.
static GMARK_CSS_Status add_param(GMARK_CSS_Link_Parameters * list, const GMARK_CSS_Computed_Style * style, const GMARK_CSS_Component_Value * a, size_t n) {
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.allocator = &list->allocator;
  so.numbers = GMARK_CSS_NUMBERS_EXACT;
  size_t spec_n = 0;
  while (spec_n < n && !is_token(&a[spec_n], GMARK_CSS_TOKEN_COLON)) {
    spec_n++;
  }
  const GMARK_CSS_Component_Value *spec = a, *given = a + spec_n + (spec_n < n);
  size_t given_n = spec_n < n ? n - spec_n - 1 : 0;
  size_t left = spec_n;
  trim(&spec, &left);
  trim(&given, &given_n);
  if (!left || !is_token(&spec[0], GMARK_CSS_TOKEN_IDENT)) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_String name = spec[0].value;
  const bool custom = name.length >= 2 && name.data[0] == '-' && name.data[1] == '-';
  char *syntax = NULL, *text = NULL, *computed = NULL;
  size_t syntax_n = 0, length = 0, computed_n = 0;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  if (!custom) {
    /* the two keywords, in any case, of the type <color> */
    static const char * const keywords[] = {"color", "accent-color"};
    size_t k = 0;
    while (k < 2 && !css_ascii_ieq(&name, keywords[k])) {
      k++;
    }
    if (k == 2 || left != 1) {
      return GMARK_CSS_OK;
    }
    name.data = keywords[k];
  }
  else if (left > 1) {
    const GMARK_CSS_Component_Value * type = spec + 1;
    size_t type_n = left - 1;
    trim(&type, &type_n);
    if (type_n == 1 && type->kind == GMARK_CSS_VALUE_FUNCTION && css_ascii_ieq(&type->value, "type")) {
      type_n = type->child_count;
      type = type->children;
      trim(&type, &type_n);
    }
    if (type_n == 1 && is_token(type, GMARK_CSS_TOKEN_STRING)) {
      /* `type("<length> | auto")`: the syntax string */
      syntax = gmark_allocator_malloc(&list->allocator, type->value.length + 1);
      if (!syntax) {
        return GMARK_CSS_E_OOM;
      }
      if (type->value.length) {
        memcpy(syntax, type->value.data, type->value.length);
      }
      syntax_n = type->value.length;
      syntax[syntax_n] = '\0';
    }
    else {
      st = gmark_css_serialize_values_buffer(type, type_n, &so, &syntax, &syntax_n);
    }
  }
  if (st == GMARK_CSS_OK) {
    st = spec_n < n ? gmark_css_serialize_values_buffer(given, given_n, &so, &text, &length) : default_value(style, &name, custom, &so, &text, &length);
  }
  if (st == GMARK_CSS_OK && text) {
    if (custom && !syntax) {
      st = add(list, &name, text, length);
    }
    else {
      bool matched = false;
      st = css_computed_typed_text(style, syntax ? syntax : "<color>", syntax ? syntax_n : 7, text, length, &list->allocator, &computed, &computed_n, &matched);
      if (st == GMARK_CSS_OK && matched) {
        st = add(list, &name, computed, computed_n);
      }
    }
  }
  gmark_allocator_free(&list->allocator, syntax);
  gmark_allocator_free(&list->allocator, text);
  gmark_allocator_free(&list->allocator, computed);
  return st;
}

/// Read text that holds one `param()`; anything else is not one, and adds nothing. `*substitutes` says that it has a substitution function in it, and it is then not read either.
static GMARK_CSS_Status add_text(GMARK_CSS_Link_Parameters * list, const GMARK_CSS_Computed_Style * style, const char * text, size_t length, bool * substitutes) {
  GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
  po.allocator = &list->allocator;
  po.count_errors_only = true;
  GMARK_CSS_Tree * tree = NULL;
  GMARK_CSS_Status st = gmark_css_parse_component_values(text, length, &po, &tree, NULL);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  const GMARK_CSS_Component_Value * v = tree->values;
  size_t n = tree->value_count;
  trim(&v, &n);
  if (n == 1 && v->kind == GMARK_CSS_VALUE_FUNCTION && css_ascii_ieq(&v->value, "param")) {
    st = gmark_css_has_arbitrary_substitution(v->children, v->child_count, &list->allocator, substitutes);
    if (st == GMARK_CSS_OK && !*substitutes) {
      st = add_param(list, style, v->children, v->child_count);
    }
  }
  gmark_css_tree_free(tree);
  return st;
}

GMARK_CSS_Status gmark_css_link_parameters_add_value(GMARK_CSS_Link_Parameters * list, const GMARK_CSS_Computed_Style * style, const GMARK_CSS_Value * value) {
  if (!list || !style) {
    return GMARK_CSS_E_INVALID;
  }
  if (!value) {
    return GMARK_CSS_OK;
  }
  const bool holds = value->kind == GMARK_CSS_VAL_LIST || value->kind == GMARK_CSS_VAL_URL;
  const GMARK_CSS_Value * items = holds ? value->children : value;
  const size_t count = holds ? value->child_count : 1;
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.allocator = &list->allocator;
  so.numbers = GMARK_CSS_NUMBERS_EXACT;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  for (size_t i = 0; st == GMARK_CSS_OK && i < count; i++) {
    /* A value's var() and attr() are replaced already; one that a `param()` still has (an env() nobody knows) is passed as written. */
    char * text = NULL;
    size_t length = 0;
    bool substitutes = false;
    if (items[i].kind == GMARK_CSS_VAL_KEYWORD) {
      continue;
    }
    st = gmark_css_serialize_value_buffer(&items[i], &so, &text, &length);
    if (st == GMARK_CSS_OK) {
      st = add_text(list, style, text, length, &substitutes);
    }
    gmark_css_serialize_buffer_free(&so, text);
    if (st == GMARK_CSS_OK && substitutes) {
      st = GMARK_CSS_E_UNSUPPORTED;
    }
  }
  return st;
}

GMARK_CSS_Status gmark_css_link_parameters_add_element(GMARK_CSS_Link_Parameters * list, const GMARK_CSS_Computed_Style * style) {
  if (!list || !style) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_CSS_Property_Id id = gmark_css_registry_find_property(style->cc->registry, "link-parameters", strlen("link-parameters"));
  return gmark_css_link_parameters_add_value(list, style, id ? gmark_css_computed_root(style, id) : NULL);
}

static int hex(char c) {
  return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

GMARK_CSS_Status gmark_css_link_parameters_add_fragment(GMARK_CSS_Link_Parameters * list, const GMARK_CSS_Computed_Style * style, const char * fragment, size_t length) {
  if (!list || !style) {
    return GMARK_CSS_E_INVALID;
  }
  size_t at = 0;
  while (fragment && at + 3 <= length && memcmp(fragment + at, ":~:", 3) != 0) {
    at++;
  }
  if (!fragment || at + 3 > length) {
    return GMARK_CSS_OK;
  }
  char * text = gmark_allocator_malloc(&list->allocator, length + 1);
  if (!text) {
    return GMARK_CSS_E_OOM;
  }
  GMARK_CSS_Status st = GMARK_CSS_OK;
  for (at += 3; st == GMARK_CSS_OK && at <= length;) {
    /* the directives are separated by `&`, and each is decoded by itself */
    size_t n = 0;
    while (at < length && fragment[at] != '&') {
      if (fragment[at] == '%' && at + 2 < length && hex(fragment[at + 1]) >= 0 && hex(fragment[at + 2]) >= 0) {
        text[n++] = (char)(hex(fragment[at + 1]) * 16 + hex(fragment[at + 2]));
        at += 3;
      }
      else {
        text[n++] = fragment[at++];
      }
    }
    at++;
    bool substitutes = false;
    st = add_text(list, style, text, n, &substitutes);
    if (st == GMARK_CSS_OK && substitutes) {
      st = GMARK_CSS_E_UNSUPPORTED;
    }
  }
  gmark_allocator_free(&list->allocator, text);
  return st;
}
