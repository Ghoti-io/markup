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
 * The element interface and the environment (css_element.h): the guarded calls over a caller's table, the names of the callbacks, and
 * the default and the check of an environment.
 */

#include <ghoti.io/markup/css/css_element.h>
#include <ghoti.io/markup/css/css_selector.h>

#include <string.h>

#include "css_element_internal.h"
#include "css_internal.h"

/* NaN and the infinities are tested by comparison: src/css takes no <math.h> (make check-css-libm). */

static bool finite_positive(double v) {
  return v == v && v > 0.0 && v < 1.0e300;
}

static const char * const callback_names[GMARK_CSS_ELEMENT_CB_COUNT] = {
  [GMARK_CSS_ELEMENT_CB_PARENT] = "parent",
  [GMARK_CSS_ELEMENT_CB_INHERITANCE_PARENT] = "inheritance_parent",
  [GMARK_CSS_ELEMENT_CB_LOCAL_NAME] = "local_name",
  [GMARK_CSS_ELEMENT_CB_NAMESPACE_URI] = "namespace_uri",
  [GMARK_CSS_ELEMENT_CB_ID] = "id",
  [GMARK_CSS_ELEMENT_CB_CLASS_COUNT] = "class_count",
  [GMARK_CSS_ELEMENT_CB_CLASS_AT] = "class_at",
  [GMARK_CSS_ELEMENT_CB_ATTRIBUTE] = "attribute",
  [GMARK_CSS_ELEMENT_CB_PREVIOUS_SIBLING] = "previous_sibling",
  [GMARK_CSS_ELEMENT_CB_NEXT_SIBLING] = "next_sibling",
  [GMARK_CSS_ELEMENT_CB_SIBLING_INDEX] = "sibling_index",
  [GMARK_CSS_ELEMENT_CB_SIBLING_COUNT] = "sibling_count",
  [GMARK_CSS_ELEMENT_CB_COMPARE_ORDER] = "compare_order",
  [GMARK_CSS_ELEMENT_CB_STATE] = "state",
  [GMARK_CSS_ELEMENT_CB_LANG] = "lang",
  [GMARK_CSS_ELEMENT_CB_DIRECTION] = "direction",
  [GMARK_CSS_ELEMENT_CB_FIRST_CHILD] = "first_child",
  [GMARK_CSS_ELEMENT_CB_LAST_CHILD] = "last_child",
  [GMARK_CSS_ELEMENT_CB_CHILD_CONTENT] = "child_content",
  [GMARK_CSS_ELEMENT_CB_TREE_SCOPE] = "tree_scope",
  [GMARK_CSS_ELEMENT_CB_CONTAINING_HOST] = "containing_host",
  [GMARK_CSS_ELEMENT_CB_SHADOW_SCOPE] = "shadow_scope",
  [GMARK_CSS_ELEMENT_CB_ASSIGNED_SLOT] = "assigned_slot",
  [GMARK_CSS_ELEMENT_CB_HAS_PART] = "has_part",
  [GMARK_CSS_ELEMENT_CB_CUSTOM_STATE] = "custom_state",
  [GMARK_CSS_ELEMENT_CB_COLUMN_CELL] = "column_cell",
  [GMARK_CSS_ELEMENT_CB_TOP_LAYER] = "top_layer",
  [GMARK_CSS_ELEMENT_CB_SUBSTANTIAL_SIBLINGS] = "substantial_siblings",
  [GMARK_CSS_ELEMENT_CB_FLAT_CHILD] = "flat_child",
  [GMARK_CSS_ELEMENT_CB_BACKING_STATE] = "backing_state",
  [GMARK_CSS_ELEMENT_CB_PSEUDO_STATE] = "pseudo_state",
};

const char * gmark_css_element_callback_name(GMARK_CSS_Element_Callback callback) {
  if ((unsigned)callback >= (unsigned)GMARK_CSS_ELEMENT_CB_COUNT) {
    return "unknown";
  }
  return callback_names[callback];
}

/// The byte offset of a callback's field in the table, and the field's size, so that `size` can be compared with where the field ends.
static size_t field_end(GMARK_CSS_Element_Callback cb) {
#define END(field) (offsetof(GMARK_CSS_Element_Interface, field) + sizeof(((GMARK_CSS_Element_Interface *)0)->field))
  switch (cb) {
  case GMARK_CSS_ELEMENT_CB_PARENT: return END(parent);
  case GMARK_CSS_ELEMENT_CB_INHERITANCE_PARENT: return END(inheritance_parent);
  case GMARK_CSS_ELEMENT_CB_LOCAL_NAME: return END(local_name);
  case GMARK_CSS_ELEMENT_CB_NAMESPACE_URI: return END(namespace_uri);
  case GMARK_CSS_ELEMENT_CB_ID: return END(id);
  case GMARK_CSS_ELEMENT_CB_CLASS_COUNT: return END(class_count);
  case GMARK_CSS_ELEMENT_CB_CLASS_AT: return END(class_at);
  case GMARK_CSS_ELEMENT_CB_ATTRIBUTE: return END(attribute);
  case GMARK_CSS_ELEMENT_CB_PREVIOUS_SIBLING: return END(previous_sibling);
  case GMARK_CSS_ELEMENT_CB_NEXT_SIBLING: return END(next_sibling);
  case GMARK_CSS_ELEMENT_CB_SIBLING_INDEX: return END(sibling_index);
  case GMARK_CSS_ELEMENT_CB_SIBLING_COUNT: return END(sibling_count);
  case GMARK_CSS_ELEMENT_CB_COMPARE_ORDER: return END(compare_order);
  case GMARK_CSS_ELEMENT_CB_STATE: return END(state);
  case GMARK_CSS_ELEMENT_CB_LANG: return END(lang);
  case GMARK_CSS_ELEMENT_CB_DIRECTION: return END(direction);
  case GMARK_CSS_ELEMENT_CB_FIRST_CHILD: return END(first_child);
  case GMARK_CSS_ELEMENT_CB_LAST_CHILD: return END(last_child);
  case GMARK_CSS_ELEMENT_CB_CHILD_CONTENT: return END(child_content);
  case GMARK_CSS_ELEMENT_CB_TREE_SCOPE: return END(tree_scope);
  case GMARK_CSS_ELEMENT_CB_CONTAINING_HOST: return END(containing_host);
  case GMARK_CSS_ELEMENT_CB_SHADOW_SCOPE: return END(shadow_scope);
  case GMARK_CSS_ELEMENT_CB_ASSIGNED_SLOT: return END(assigned_slot);
  case GMARK_CSS_ELEMENT_CB_HAS_PART: return END(has_part);
  case GMARK_CSS_ELEMENT_CB_CUSTOM_STATE: return END(custom_state);
  case GMARK_CSS_ELEMENT_CB_COLUMN_CELL: return END(column_cell);
  case GMARK_CSS_ELEMENT_CB_TOP_LAYER: return END(top_layer);
  case GMARK_CSS_ELEMENT_CB_SUBSTANTIAL_SIBLINGS: return END(substantial_siblings);
  case GMARK_CSS_ELEMENT_CB_FLAT_CHILD: return END(flat_child);
  case GMARK_CSS_ELEMENT_CB_BACKING_STATE: return END(backing_state);
  case GMARK_CSS_ELEMENT_CB_PSEUDO_STATE: return END(pseudo_state);
  default: return (size_t)-1;
  }
#undef END
}

bool gmark_css_element_has(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Callback callback) {
  if (!iface || (unsigned)callback >= (unsigned)GMARK_CSS_ELEMENT_CB_COUNT) {
    return false;
  }
  if (iface->size < field_end(callback)) {
    return false;
  }
  switch (callback) {
  case GMARK_CSS_ELEMENT_CB_PARENT: return iface->parent != NULL;
  case GMARK_CSS_ELEMENT_CB_INHERITANCE_PARENT: return iface->inheritance_parent != NULL;
  case GMARK_CSS_ELEMENT_CB_LOCAL_NAME: return iface->local_name != NULL;
  case GMARK_CSS_ELEMENT_CB_NAMESPACE_URI: return iface->namespace_uri != NULL;
  case GMARK_CSS_ELEMENT_CB_ID: return iface->id != NULL;
  case GMARK_CSS_ELEMENT_CB_CLASS_COUNT: return iface->class_count != NULL;
  case GMARK_CSS_ELEMENT_CB_CLASS_AT: return iface->class_at != NULL;
  case GMARK_CSS_ELEMENT_CB_ATTRIBUTE: return iface->attribute != NULL;
  case GMARK_CSS_ELEMENT_CB_PREVIOUS_SIBLING: return iface->previous_sibling != NULL;
  case GMARK_CSS_ELEMENT_CB_NEXT_SIBLING: return iface->next_sibling != NULL;
  case GMARK_CSS_ELEMENT_CB_SIBLING_INDEX: return iface->sibling_index != NULL;
  case GMARK_CSS_ELEMENT_CB_SIBLING_COUNT: return iface->sibling_count != NULL;
  case GMARK_CSS_ELEMENT_CB_COMPARE_ORDER: return iface->compare_order != NULL;
  case GMARK_CSS_ELEMENT_CB_STATE: return iface->state != NULL;
  case GMARK_CSS_ELEMENT_CB_LANG: return iface->lang != NULL;
  case GMARK_CSS_ELEMENT_CB_DIRECTION: return iface->direction != NULL;
  case GMARK_CSS_ELEMENT_CB_FIRST_CHILD: return iface->first_child != NULL;
  case GMARK_CSS_ELEMENT_CB_LAST_CHILD: return iface->last_child != NULL;
  case GMARK_CSS_ELEMENT_CB_CHILD_CONTENT: return iface->child_content != NULL;
  case GMARK_CSS_ELEMENT_CB_TREE_SCOPE: return iface->tree_scope != NULL;
  case GMARK_CSS_ELEMENT_CB_CONTAINING_HOST: return iface->containing_host != NULL;
  case GMARK_CSS_ELEMENT_CB_SHADOW_SCOPE: return iface->shadow_scope != NULL;
  case GMARK_CSS_ELEMENT_CB_ASSIGNED_SLOT: return iface->assigned_slot != NULL;
  case GMARK_CSS_ELEMENT_CB_HAS_PART: return iface->has_part != NULL;
  case GMARK_CSS_ELEMENT_CB_CUSTOM_STATE: return iface->custom_state != NULL;
  case GMARK_CSS_ELEMENT_CB_COLUMN_CELL: return iface->column_cell != NULL;
  case GMARK_CSS_ELEMENT_CB_TOP_LAYER: return iface->top_layer != NULL;
  case GMARK_CSS_ELEMENT_CB_SUBSTANTIAL_SIBLINGS: return iface->substantial_siblings != NULL;
  case GMARK_CSS_ELEMENT_CB_FLAT_CHILD: return iface->flat_child != NULL;
  case GMARK_CSS_ELEMENT_CB_BACKING_STATE: return iface->backing_state != NULL;
  case GMARK_CSS_ELEMENT_CB_PSEUDO_STATE: return iface->pseudo_state != NULL;
  default: return false;
  }
}

static GMARK_CSS_Status element_done(GMARK_CSS_Element_Result * result, GMARK_CSS_Status status, const char * callback) {
  if (result) {
    result->status = status;
    result->message = gmark_css_status_string(status);
    result->callback = callback;
  }
  return status;
}

static GMARK_CSS_Status element_need(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Callback cb,
    GMARK_CSS_Element_Result * result) {
  if (!iface) {
    return element_done(result, GMARK_CSS_E_INVALID, NULL);
  }
  if (!gmark_css_element_has(iface, cb)) {
    return element_done(result, GMARK_CSS_E_UNSUPPORTED, gmark_css_element_callback_name(cb));
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_element_check(const GMARK_CSS_Element_Interface * iface, const GMARK_CSS_Element_Callback * required,
    size_t count, GMARK_CSS_Element_Result * result) {
  if (!iface || (count && !required) || iface->size < offsetof(GMARK_CSS_Element_Interface, user) + sizeof iface->user) {
    return element_done(result, GMARK_CSS_E_INVALID, NULL);
  }
  for (size_t i = 0; i < count; i++) {
    if ((unsigned)required[i] >= (unsigned)GMARK_CSS_ELEMENT_CB_COUNT) {
      return element_done(result, GMARK_CSS_E_INVALID, NULL);
    }
  }
  for (size_t i = 0; i < count; i++) {
    const GMARK_CSS_Element_Callback cb = required[i];
    bool ok = gmark_css_element_has(iface, cb);
    if (!ok && cb == GMARK_CSS_ELEMENT_CB_INHERITANCE_PARENT) {
      ok = gmark_css_element_has(iface, GMARK_CSS_ELEMENT_CB_PARENT);
    }
    if (!ok) {
      return element_done(result, GMARK_CSS_E_UNSUPPORTED, gmark_css_element_callback_name(cb));
    }
  }
  return element_done(result, GMARK_CSS_OK, NULL);
}

GMARK_CSS_Status gmark_css_element_get_parent(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    GMARK_CSS_Element_Handle * out, GMARK_CSS_Element_Result * result) {
  GMARK_CSS_Status st = element_need(iface, GMARK_CSS_ELEMENT_CB_PARENT, result);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!out) {
    return element_done(result, GMARK_CSS_E_INVALID, NULL);
  }
  *out = iface->parent(iface->user, element);
  return element_done(result, GMARK_CSS_OK, NULL);
}

GMARK_CSS_Status gmark_css_element_get_inheritance_parent(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    GMARK_CSS_Element_Handle * out, GMARK_CSS_Element_Result * result) {
  if (iface && gmark_css_element_has(iface, GMARK_CSS_ELEMENT_CB_INHERITANCE_PARENT)) {
    if (!out) {
      return element_done(result, GMARK_CSS_E_INVALID, NULL);
    }
    *out = iface->inheritance_parent(iface->user, element);
    return element_done(result, GMARK_CSS_OK, NULL);
  }
  return gmark_css_element_get_parent(iface, element, out, result);
}

#define STRING_GETTER(fn, cb, field)                                                                                              \
  GMARK_CSS_Status fn(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, GMARK_CSS_String * out,        \
      bool * found, GMARK_CSS_Element_Result * result) {                                                                         \
    GMARK_CSS_Status st = element_need(iface, cb, result);                                                                       \
    if (st != GMARK_CSS_OK) {                                                                                                    \
      return st;                                                                                                                 \
    }                                                                                                                            \
    if (!out || !found) {                                                                                                        \
      return element_done(result, GMARK_CSS_E_INVALID, NULL);                                                                    \
    }                                                                                                                            \
    GMARK_CSS_String s = {NULL, 0};                                                                                              \
    *found = iface->field(iface->user, element, &s) && s.data != NULL;                                                           \
    *out = *found ? s : (GMARK_CSS_String){NULL, 0};                                                                             \
    return element_done(result, GMARK_CSS_OK, NULL);                                                                             \
  }

STRING_GETTER(gmark_css_element_get_local_name, GMARK_CSS_ELEMENT_CB_LOCAL_NAME, local_name)
STRING_GETTER(gmark_css_element_get_namespace_uri, GMARK_CSS_ELEMENT_CB_NAMESPACE_URI, namespace_uri)
STRING_GETTER(gmark_css_element_get_id, GMARK_CSS_ELEMENT_CB_ID, id)
STRING_GETTER(gmark_css_element_get_lang, GMARK_CSS_ELEMENT_CB_LANG, lang)

GMARK_CSS_Status gmark_css_element_get_class_count(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    size_t * out, GMARK_CSS_Element_Result * result) {
  GMARK_CSS_Status st = element_need(iface, GMARK_CSS_ELEMENT_CB_CLASS_COUNT, result);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!out) {
    return element_done(result, GMARK_CSS_E_INVALID, NULL);
  }
  *out = iface->class_count(iface->user, element);
  return element_done(result, GMARK_CSS_OK, NULL);
}

GMARK_CSS_Status gmark_css_element_get_class_at(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    size_t index, GMARK_CSS_String * out, bool * found, GMARK_CSS_Element_Result * result) {
  GMARK_CSS_Status st = element_need(iface, GMARK_CSS_ELEMENT_CB_CLASS_AT, result);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!out || !found) {
    return element_done(result, GMARK_CSS_E_INVALID, NULL);
  }
  GMARK_CSS_String s = {NULL, 0};
  *found = iface->class_at(iface->user, element, index, &s) && s.data != NULL;
  *out = *found ? s : (GMARK_CSS_String){NULL, 0};
  return element_done(result, GMARK_CSS_OK, NULL);
}

GMARK_CSS_Status gmark_css_element_get_attribute(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    const GMARK_CSS_String * ns, const GMARK_CSS_String * name, GMARK_CSS_String * out, bool * found,
    GMARK_CSS_Element_Result * result) {
  GMARK_CSS_Status st = element_need(iface, GMARK_CSS_ELEMENT_CB_ATTRIBUTE, result);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!name || !out || !found) {
    return element_done(result, GMARK_CSS_E_INVALID, NULL);
  }
  GMARK_CSS_String s = {NULL, 0};
  *found = iface->attribute(iface->user, element, ns, name, &s) && s.data != NULL;
  *out = *found ? s : (GMARK_CSS_String){NULL, 0};
  return element_done(result, GMARK_CSS_OK, NULL);
}

#define HANDLE_GETTER(fn, cb, field)                                                                                              \
  GMARK_CSS_Status fn(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,                               \
      GMARK_CSS_Element_Handle * out, GMARK_CSS_Element_Result * result) {                                                       \
    GMARK_CSS_Status st = element_need(iface, cb, result);                                                                       \
    if (st != GMARK_CSS_OK) {                                                                                                    \
      return st;                                                                                                                 \
    }                                                                                                                            \
    if (!out) {                                                                                                                  \
      return element_done(result, GMARK_CSS_E_INVALID, NULL);                                                                    \
    }                                                                                                                            \
    *out = iface->field(iface->user, element);                                                                                   \
    return element_done(result, GMARK_CSS_OK, NULL);                                                                             \
  }

HANDLE_GETTER(gmark_css_element_get_previous_sibling, GMARK_CSS_ELEMENT_CB_PREVIOUS_SIBLING, previous_sibling)
HANDLE_GETTER(gmark_css_element_get_next_sibling, GMARK_CSS_ELEMENT_CB_NEXT_SIBLING, next_sibling)
HANDLE_GETTER(gmark_css_element_get_first_child, GMARK_CSS_ELEMENT_CB_FIRST_CHILD, first_child)
HANDLE_GETTER(gmark_css_element_get_last_child, GMARK_CSS_ELEMENT_CB_LAST_CHILD, last_child)
HANDLE_GETTER(gmark_css_element_get_containing_host, GMARK_CSS_ELEMENT_CB_CONTAINING_HOST, containing_host)
HANDLE_GETTER(gmark_css_element_get_assigned_slot, GMARK_CSS_ELEMENT_CB_ASSIGNED_SLOT, assigned_slot)

#define SCOPE_GETTER(fn, cb, field)                                                                                               \
  GMARK_CSS_Status fn(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, const void ** out,             \
      GMARK_CSS_Element_Result * result) {                                                                                       \
    GMARK_CSS_Status st = element_need(iface, cb, result);                                                                       \
    if (st != GMARK_CSS_OK) {                                                                                                    \
      return st;                                                                                                                 \
    }                                                                                                                            \
    if (!out) {                                                                                                                  \
      return element_done(result, GMARK_CSS_E_INVALID, NULL);                                                                    \
    }                                                                                                                            \
    *out = iface->field(iface->user, element);                                                                                   \
    return element_done(result, GMARK_CSS_OK, NULL);                                                                             \
  }

SCOPE_GETTER(gmark_css_element_get_tree_scope, GMARK_CSS_ELEMENT_CB_TREE_SCOPE, tree_scope)
SCOPE_GETTER(gmark_css_element_get_shadow_scope, GMARK_CSS_ELEMENT_CB_SHADOW_SCOPE, shadow_scope)

GMARK_CSS_Status gmark_css_element_get_top_layer(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, bool * out,
    GMARK_CSS_Element_Result * result) {
  GMARK_CSS_Status st = element_need(iface, GMARK_CSS_ELEMENT_CB_TOP_LAYER, result);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!out) {
    return element_done(result, GMARK_CSS_E_INVALID, NULL);
  }
  *out = iface->top_layer(iface->user, element);
  return element_done(result, GMARK_CSS_OK, NULL);
}

GMARK_CSS_Status gmark_css_element_get_substantial_siblings(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    uint32_t * out, GMARK_CSS_Element_Result * result) {
  GMARK_CSS_Status st = element_need(iface, GMARK_CSS_ELEMENT_CB_SUBSTANTIAL_SIBLINGS, result);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!out) {
    return element_done(result, GMARK_CSS_E_INVALID, NULL);
  }
  *out = iface->substantial_siblings(iface->user, element);
  return element_done(result, GMARK_CSS_OK, NULL);
}

GMARK_CSS_Status gmark_css_element_get_child_content(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    uint32_t * out, GMARK_CSS_Element_Result * result) {
  GMARK_CSS_Status st = element_need(iface, GMARK_CSS_ELEMENT_CB_CHILD_CONTENT, result);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!out) {
    return element_done(result, GMARK_CSS_E_INVALID, NULL);
  }
  *out = iface->child_content(iface->user, element);
  return element_done(result, GMARK_CSS_OK, NULL);
}

GMARK_CSS_Status gmark_css_element_get_has_part(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    GMARK_CSS_Element_Handle host, const GMARK_CSS_String * name, bool * out, GMARK_CSS_Element_Result * result) {
  GMARK_CSS_Status st = element_need(iface, GMARK_CSS_ELEMENT_CB_HAS_PART, result);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!name || !out) {
    return element_done(result, GMARK_CSS_E_INVALID, NULL);
  }
  *out = iface->has_part(iface->user, element, host, name);
  return element_done(result, GMARK_CSS_OK, NULL);
}

GMARK_CSS_Status gmark_css_element_get_custom_state(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    const GMARK_CSS_String * name, bool * out, GMARK_CSS_Element_Result * result) {
  GMARK_CSS_Status st = element_need(iface, GMARK_CSS_ELEMENT_CB_CUSTOM_STATE, result);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!name || !out) {
    return element_done(result, GMARK_CSS_E_INVALID, NULL);
  }
  *out = iface->custom_state(iface->user, element, name);
  return element_done(result, GMARK_CSS_OK, NULL);
}

#define SIZE_GETTER(fn, cb, field)                                                                                                \
  GMARK_CSS_Status fn(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, size_t * out,                  \
      GMARK_CSS_Element_Result * result) {                                                                                       \
    GMARK_CSS_Status st = element_need(iface, cb, result);                                                                       \
    if (st != GMARK_CSS_OK) {                                                                                                    \
      return st;                                                                                                                 \
    }                                                                                                                            \
    if (!out) {                                                                                                                  \
      return element_done(result, GMARK_CSS_E_INVALID, NULL);                                                                    \
    }                                                                                                                            \
    *out = iface->field(iface->user, element);                                                                                   \
    return element_done(result, GMARK_CSS_OK, NULL);                                                                             \
  }

SIZE_GETTER(gmark_css_element_get_sibling_index, GMARK_CSS_ELEMENT_CB_SIBLING_INDEX, sibling_index)
SIZE_GETTER(gmark_css_element_get_sibling_count, GMARK_CSS_ELEMENT_CB_SIBLING_COUNT, sibling_count)

GMARK_CSS_Status gmark_css_element_compare_order(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle a,
    GMARK_CSS_Element_Handle b, int * out, GMARK_CSS_Element_Result * result) {
  GMARK_CSS_Status st = element_need(iface, GMARK_CSS_ELEMENT_CB_COMPARE_ORDER, result);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!out) {
    return element_done(result, GMARK_CSS_E_INVALID, NULL);
  }
  const int c = iface->compare_order(iface->user, a, b);
  *out = c < 0 ? -1 : c > 0 ? 1 : 0;
  return element_done(result, GMARK_CSS_OK, NULL);
}

GMARK_CSS_Status gmark_css_element_get_state(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    uint64_t * out, GMARK_CSS_Element_Result * result) {
  GMARK_CSS_Status st = element_need(iface, GMARK_CSS_ELEMENT_CB_STATE, result);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!out) {
    return element_done(result, GMARK_CSS_E_INVALID, NULL);
  }
  *out = iface->state(iface->user, element);
  return element_done(result, GMARK_CSS_OK, NULL);
}

GMARK_CSS_Status gmark_css_element_get_backing_state(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, GMARK_CSS_Backed_Pseudo pseudo,
    uint64_t * out, GMARK_CSS_Element_Result * result) {
  GMARK_CSS_Status st = element_need(iface, GMARK_CSS_ELEMENT_CB_BACKING_STATE, result);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!out || pseudo != GMARK_CSS_BACKED_DETAILS_CONTENT) {
    return element_done(result, GMARK_CSS_E_INVALID, NULL);
  }
  *out = iface->backing_state(iface->user, element, pseudo);
  return element_done(result, GMARK_CSS_OK, NULL);
}

GMARK_CSS_Status gmark_css_element_get_pseudo_state(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, const GMARK_CSS_Selector_List * pseudo,
    size_t links, uint64_t * out, GMARK_CSS_Element_Result * result) {
  GMARK_CSS_Status st = element_need(iface, GMARK_CSS_ELEMENT_CB_PSEUDO_STATE, result);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!out || !pseudo || pseudo->count != 1 || pseudo->complex[0].compound_count != 1 || pseudo->complex[0].compounds[0].first_pseudo_element != 0 || links == 0 ||
      links > pseudo->complex[0].compounds[0].simple_count) {
    return element_done(result, GMARK_CSS_E_INVALID, NULL);
  }
  *out = iface->pseudo_state(iface->user, element, pseudo, links);
  return element_done(result, GMARK_CSS_OK, NULL);
}

GMARK_CSS_Status gmark_css_element_get_direction(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    GMARK_CSS_Direction * out, GMARK_CSS_Element_Result * result) {
  GMARK_CSS_Status st = element_need(iface, GMARK_CSS_ELEMENT_CB_DIRECTION, result);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!out) {
    return element_done(result, GMARK_CSS_E_INVALID, NULL);
  }
  *out = iface->direction(iface->user, element) == GMARK_CSS_DIRECTION_RTL ? GMARK_CSS_DIRECTION_RTL : GMARK_CSS_DIRECTION_LTR;
  return element_done(result, GMARK_CSS_OK, NULL);
}

GMARK_CSS_Environment gmark_css_environment_default(void) {
  GMARK_CSS_Environment env;
  memset(&env, 0, sizeof env);
  env.size = sizeof env;
  env.small_viewport.width = env.large_viewport.width = env.dynamic_viewport.width = 1280.0;
  env.small_viewport.height = env.large_viewport.height = env.dynamic_viewport.height = 800.0;
  env.default_font_size = 16.0;
  env.device_pixel_ratio = 1.0;
  env.color_scheme = GMARK_CSS_SCHEME_LIGHT;
  return env;
}

GMARK_CSS_Status gmark_css_environment_check(const GMARK_CSS_Environment * env, const char ** detail) {
  const char * why = NULL;
  if (!env) {
    if (detail) {
      *detail = "no environment";
    }
    return GMARK_CSS_E_INVALID;
  }
  if (env->size < offsetof(GMARK_CSS_Environment, default_font_size) + sizeof env->default_font_size) {
    why = "size does not cover the viewports and the default font size";
  }
  else if (!finite_positive(env->small_viewport.width) || !finite_positive(env->small_viewport.height)) {
    why = "small_viewport must be positive and finite";
  }
  else if (!finite_positive(env->large_viewport.width) || !finite_positive(env->large_viewport.height)) {
    why = "large_viewport must be positive and finite";
  }
  else if (!finite_positive(env->dynamic_viewport.width) || !finite_positive(env->dynamic_viewport.height)) {
    why = "dynamic_viewport must be positive and finite";
  }
  else if (!finite_positive(env->default_font_size)) {
    why = "default_font_size must be positive and finite";
  }
  else if (env->size >= offsetof(GMARK_CSS_Environment, device_pixel_ratio) + sizeof env->device_pixel_ratio &&
      !finite_positive(env->device_pixel_ratio)) {
    why = "device_pixel_ratio must be positive and finite";
  }
  else if (env->size >= offsetof(GMARK_CSS_Environment, color_scheme) + sizeof env->color_scheme &&
      env->color_scheme != GMARK_CSS_SCHEME_LIGHT && env->color_scheme != GMARK_CSS_SCHEME_DARK) {
    why = "color_scheme is not a scheme";
  }
  else if (env->size >= offsetof(GMARK_CSS_Environment, forced_colors) + sizeof env->forced_colors && (unsigned)env->forced_colors > (unsigned)GMARK_CSS_FORCED_COLORS_DARK) {
    why = "forced_colors is not a forced colors mode";
  }
  if (detail) {
    *detail = why;
  }
  return why ? GMARK_CSS_E_INVALID : GMARK_CSS_OK;
}

/* ---- the content slot of `details` ------------------------------------------------------------------------------------------------------------------- */

#define XHTML_NS "http://www.w3.org/1999/xhtml"
#define MAX_SIBLINGS 100000u   ///< Most siblings walked back looking for an earlier `summary`.

GMARK_CSS_Status css_element_is_html(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, const char * name, bool * yes, const char ** callback) {
  *yes = false;
  if (!gmark_css_element_has(iface, GMARK_CSS_ELEMENT_CB_LOCAL_NAME) || !gmark_css_element_has(iface, GMARK_CSS_ELEMENT_CB_NAMESPACE_URI)) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_String s = {NULL, 0};
  bool found = false;
  *callback = "local_name";
  GMARK_CSS_Status st = gmark_css_element_get_local_name(iface, element, &s, &found, NULL);
  if (st != GMARK_CSS_OK || !found || s.length != strlen(name) || memcmp(s.data, name, s.length) != 0) {
    return st;
  }
  *callback = "namespace_uri";
  st = gmark_css_element_get_namespace_uri(iface, element, &s, &found, NULL);
  *yes = st == GMARK_CSS_OK && found && s.length == sizeof XHTML_NS - 1 && memcmp(s.data, XHTML_NS, s.length) == 0;
  return st;
}

GMARK_CSS_Status css_element_in_details_content(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, GMARK_CSS_Element_Handle parent, bool * yes,
    const char ** callback) {
  *yes = false;
  bool details = false;
  GMARK_CSS_Status st = css_element_is_html(iface, parent, "details", &details, callback);
  if (st != GMARK_CSS_OK || !details) {
    return st;
  }
  if (gmark_css_element_has(iface, GMARK_CSS_ELEMENT_CB_ASSIGNED_SLOT)) {
    GMARK_CSS_Element_Handle slot = NULL;
    *callback = "assigned_slot";
    st = gmark_css_element_get_assigned_slot(iface, element, &slot, NULL);
    if (st != GMARK_CSS_OK || slot) {
      return st;
    }
  }
  if (gmark_css_element_has(iface, GMARK_CSS_ELEMENT_CB_SHADOW_SCOPE)) {
    const void * scope = NULL;
    *callback = "shadow_scope";
    st = gmark_css_element_get_shadow_scope(iface, parent, &scope, NULL);
    if (st != GMARK_CSS_OK || scope) {
      return st;
    }
  }
  if (gmark_css_element_has(iface, GMARK_CSS_ELEMENT_CB_PARENT)) {
    GMARK_CSS_Element_Handle tree_parent = NULL;
    *callback = "parent";
    st = gmark_css_element_get_parent(iface, element, &tree_parent, NULL);
    if (st != GMARK_CSS_OK || tree_parent != parent) {
      return st;
    }
  }
  bool summary = false;
  st = css_element_is_html(iface, element, "summary", &summary, callback);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (summary) {
    /* the first summary child is the first slot's. The walk back ends at the summary before this one, so a run of many summaries costs their number once */
    if (!gmark_css_element_has(iface, GMARK_CSS_ELEMENT_CB_PREVIOUS_SIBLING)) {
      return GMARK_CSS_OK;
    }
    bool earlier = false;
    GMARK_CSS_Element_Handle e = element;
    for (size_t steps = 0; !earlier && steps < MAX_SIBLINGS; steps++) {
      GMARK_CSS_Element_Handle previous = NULL;
      *callback = "previous_sibling";
      st = gmark_css_element_get_previous_sibling(iface, e, &previous, NULL);
      if (st != GMARK_CSS_OK || !previous) {
        break;
      }
      e = previous;
      st = css_element_is_html(iface, e, "summary", &earlier, callback);
      if (st != GMARK_CSS_OK) {
        break;
      }
    }
    if (st != GMARK_CSS_OK || !earlier) {
      return st;
    }
  }
  *yes = true;
  return GMARK_CSS_OK;
}

/* ---- the walk of the flat tree ------------------------------------------------------------------------------------ */

#define FLAT_DEFAULT_DEPTH ((size_t)100000)
#define FLAT_LIMIT_DEPTH ((size_t)1 << 24)
#define FLAT_DEFAULT_ELEMENTS ((size_t)1 << 26)

GMARK_CSS_Status gmark_css_element_get_flat_child(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    GMARK_CSS_Element_Handle previous, GMARK_CSS_Element_Handle * out, GMARK_CSS_Element_Result * result) {
  if (!out) {
    return element_done(result, GMARK_CSS_E_INVALID, NULL);
  }
  const GMARK_CSS_Status st = element_need(iface, GMARK_CSS_ELEMENT_CB_FLAT_CHILD, result);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  *out = iface->flat_child(iface->user, element, previous);
  return element_done(result, GMARK_CSS_OK, NULL);
}

GMARK_CSS_Status gmark_css_element_walk_flat_tree(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle root,
    const GMARK_CSS_Flat_Walk_Options * options, GMARK_CSS_Flat_Walk_Fn visitor, void * user, GMARK_CSS_Element_Result * result) {
  if (!root || !visitor) {
    return element_done(result, GMARK_CSS_E_INVALID, NULL);
  }
  GMARK_CSS_Status st = element_need(iface, GMARK_CSS_ELEMENT_CB_FLAT_CHILD, result);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_CSS_Element_Handle (*up)(void *, GMARK_CSS_Element_Handle) =
      gmark_css_element_has(iface, GMARK_CSS_ELEMENT_CB_INHERITANCE_PARENT) ? iface->inheritance_parent : NULL;
  if (!up) {
    st = element_need(iface, GMARK_CSS_ELEMENT_CB_PARENT, result);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    up = iface->parent;
  }
  size_t max_depth = options && options->max_depth ? options->max_depth : FLAT_DEFAULT_DEPTH;
  if (max_depth > FLAT_LIMIT_DEPTH) {
    max_depth = FLAT_LIMIT_DEPTH;
  }
  const size_t max_elements = options && options->max_elements ? options->max_elements : FLAT_DEFAULT_ELEMENTS;
  /* No stack: the way back up is the inheritance parent, which every child is checked to have as it is entered. `depth` counts the chain from `root` to `at`. */
  GMARK_CSS_Element_Handle at = root;
  size_t depth = 1, visited = 1;
  if (!visitor(user, root)) {
    return element_done(result, GMARK_CSS_OK, NULL);
  }
  GMARK_CSS_Element_Handle parent = root, previous = NULL; /* the next question: the child of `parent` after `previous` */
  for (;;) {
    const GMARK_CSS_Element_Handle next = iface->flat_child(iface->user, parent, previous);
    if (next) {
      if (up(iface->user, next) != parent) {
        return element_done(result, GMARK_CSS_E_INVALID, "flat_child");
      }
      if (!previous) {
        if (depth == max_depth) {
          return element_done(result, GMARK_CSS_E_LIMIT_ELEMENTS, NULL);
        }
        depth++;
      }
      if (visited == max_elements) {
        return element_done(result, GMARK_CSS_E_LIMIT_WORK, NULL);
      }
      visited++;
      at = next;
      if (!visitor(user, at)) {
        break;
      }
      parent = at;
      previous = NULL;
      continue;
    }
    /* `parent` has no (further) children. If it was just entered it is itself the last one done; else `previous` was its last child. */
    if (previous) {
      at = parent;
      depth--;
    }
    if (depth == 1) {
      break;
    }
    parent = up(iface->user, at);
    previous = at;
    if (!parent) {
      return element_done(result, GMARK_CSS_E_INVALID, "flat_child");
    }
  }
  return element_done(result, GMARK_CSS_OK, NULL);
}
