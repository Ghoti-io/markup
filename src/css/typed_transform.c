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
 * CSSTransformValue and the CSSTransformComponents of CSS Typed OM (the draft's "CSSTransformValue objects", their constructors, `toMatrix()`, and "CSSTransformValue and CSSTransformComponent
 * Serialization"). The equivalent matrices are those of css-transforms-1 "Mathematical Description of Transform Functions", in DOMMatrix order (column-major: m11, m12, m13, m14, m21 ...).
 */

#include "css_internal.h"
#include "css_shorthand_internal.h"
#include "typed_internal.h"

#include <string.h>

#include <ghoti.io/math/math.h>

/* ---- helpers -------------------------------------------------------------------------------------------------------------------------------------- */

static bool is_component_kind(GMARK_Typed_Kind k) {
  return k >= GMARK_TYPED_TRANSLATE && k <= GMARK_TYPED_MATRIX;
}

bool gmark_typed_is_transform_component(const GMARK_Typed_Value * value) {
  return value && is_component_kind(value->kind);
}

/// The operands a kind holds.
static size_t slots_of(GMARK_Typed_Kind k) {
  switch (k) {
  case GMARK_TYPED_TRANSLATE: return 3;
  case GMARK_TYPED_ROTATE: return 4;
  case GMARK_TYPED_SCALE: return 3;
  case GMARK_TYPED_SKEW: return 2;
  case GMARK_TYPED_SKEWX:
  case GMARK_TYPED_SKEWY:
  case GMARK_TYPED_PERSPECTIVE: return 1;
  default: return 0;
  }
}

static size_t depth_of(const GMARK_Typed_Value * v) {
  size_t d = 0;
  for (size_t i = 0; i < v->count; i++) {
    if (v->items[i] && v->items[i]->depth > d) {
      d = v->items[i]->depth;
    }
  }
  return d + 1;
}

/// A component or transform value of `kind` holding the operands (retained), `count` of them.
static GMARK_CSS_Status make(const GMARK_Allocator * allocator, GMARK_Typed_Kind kind, GMARK_Typed_Value * const * operands, size_t count, bool is_2d, GMARK_Typed_Value ** out) {
  GMARK_Typed_Value * v = typed_node_new(allocator, kind);
  if (!v) {
    return GMARK_CSS_E_OOM;
  }
  v->is_2d = is_2d;
  if (count) {
    v->items = gmark_allocator_calloc(&v->alloc, count, sizeof *v->items);
    if (!v->items) {
      gmark_typed_release(v);
      return GMARK_CSS_E_OOM;
    }
    for (size_t i = 0; i < count; i++) {
      v->items[i] = gmark_typed_retain(operands[i]);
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

static GMARK_CSS_Status need(GMARK_Typed_Value * v, GMARK_Typed_Base base, bool percentages) {
  if (!v) {
    return GMARK_CSS_E_INVALID;
  }
  if (!gmark_typed_is_numeric(v)) {
    return GMARK_CSS_E_TYPE_ERROR;
  }
  bool ok = false;
  const GMARK_CSS_Status st = gmark_typed_numeric_matches(v, base, percentages, &ok);
  return st != GMARK_CSS_OK ? (st == GMARK_CSS_E_INVALID ? GMARK_CSS_E_TYPE_ERROR : st) : (ok ? GMARK_CSS_OK : GMARK_CSS_E_TYPE_ERROR);
}

/// `<length-percentage>`.
static GMARK_CSS_Status need_length_percentage(GMARK_Typed_Value * v) {
  GMARK_CSS_Status st = need(v, GMARK_TYPED_BASE_LENGTH, true);
  if (st == GMARK_CSS_E_TYPE_ERROR && v && gmark_typed_is_numeric(v)) {
    st = need(v, GMARK_TYPED_BASE_PERCENT, true);
  }
  return st;
}

/// The operands rectified from numberish values, which the caller releases (NULL entries for an operand not passed).
static GMARK_CSS_Status rectify_number(const GMARK_Allocator * a, const GMARK_Typed_Numberish * n, GMARK_Typed_Value ** out) {
  if (!n) {
    *out = NULL;
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Status st = typed_rectify(a, n, out);
  if (st == GMARK_CSS_OK) {
    st = need(*out, GMARK_TYPED_BASE_COUNT, false);
    if (st != GMARK_CSS_OK) {
      gmark_typed_release(*out);
      *out = NULL;
    }
  }
  return st;
}

static GMARK_Typed_Value * unit(const GMARK_Allocator * a, double n, const char * u, GMARK_CSS_Status * st) {
  GMARK_Typed_Value * v = NULL;
  if (*st == GMARK_CSS_OK) {
    *st = gmark_typed_unit_new(a, n, u, strlen(u), &v);
  }
  return v;
}

/* ---- the constructors ----------------------------------------------------------------------------------------------------------------------------- */

GMARK_CSS_Status gmark_typed_translate_new(const GMARK_Allocator * allocator, GMARK_Typed_Value * x, GMARK_Typed_Value * y, GMARK_Typed_Value * z, GMARK_Typed_Value ** out) {
  if (!out || !x || !y) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Status st = need_length_percentage(x);
  if (st == GMARK_CSS_OK) {
    st = need_length_percentage(y);
  }
  if (st == GMARK_CSS_OK && z) {
    st = need(z, GMARK_TYPED_BASE_LENGTH, false);
  }
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_Typed_Value * zero = NULL;
  if (!z) {
    zero = unit(allocator, 0, "px", &st);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  GMARK_Typed_Value * ops[3] = {x, y, z ? z : zero};
  st = make(allocator, GMARK_TYPED_TRANSLATE, ops, 3, z == NULL, out);
  gmark_typed_release(zero);
  return st;
}

GMARK_CSS_Status gmark_typed_rotate_new(const GMARK_Allocator * allocator, GMARK_Typed_Value * angle, GMARK_Typed_Value ** out) {
  if (!out || !angle) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Status st = need(angle, GMARK_TYPED_BASE_ANGLE, false);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_Typed_Value * x = unit(allocator, 0, "number", &st);
  GMARK_Typed_Value * y = unit(allocator, 0, "number", &st);
  GMARK_Typed_Value * z = unit(allocator, 1, "number", &st);
  if (st == GMARK_CSS_OK) {
    GMARK_Typed_Value * ops[4] = {x, y, z, angle};
    st = make(allocator, GMARK_TYPED_ROTATE, ops, 4, true, out);
  }
  gmark_typed_release(x);
  gmark_typed_release(y);
  gmark_typed_release(z);
  return st;
}

GMARK_CSS_Status gmark_typed_rotate3d_new(const GMARK_Allocator * allocator, const GMARK_Typed_Numberish * x, const GMARK_Typed_Numberish * y, const GMARK_Typed_Numberish * z, GMARK_Typed_Value * angle,
    GMARK_Typed_Value ** out) {
  if (!out || !x || !y || !z || !angle) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Status st = need(angle, GMARK_TYPED_BASE_ANGLE, false);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_Typed_Value * ops[4] = {NULL, NULL, NULL, angle};
  st = rectify_number(allocator, x, &ops[0]);
  if (st == GMARK_CSS_OK) {
    st = rectify_number(allocator, y, &ops[1]);
  }
  if (st == GMARK_CSS_OK) {
    st = rectify_number(allocator, z, &ops[2]);
  }
  if (st == GMARK_CSS_OK) {
    st = make(allocator, GMARK_TYPED_ROTATE, ops, 4, false, out);
  }
  for (int i = 0; i < 3; i++) {
    gmark_typed_release(ops[i]);
  }
  return st;
}

GMARK_CSS_Status gmark_typed_scale_new(const GMARK_Allocator * allocator, const GMARK_Typed_Numberish * x, const GMARK_Typed_Numberish * y, const GMARK_Typed_Numberish * z, GMARK_Typed_Value ** out) {
  if (!out || !x || !y) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_Typed_Value * ops[3] = {NULL, NULL, NULL};
  GMARK_CSS_Status st = rectify_number(allocator, x, &ops[0]);
  if (st == GMARK_CSS_OK) {
    st = rectify_number(allocator, y, &ops[1]);
  }
  if (st == GMARK_CSS_OK) {
    if (z) {
      st = rectify_number(allocator, z, &ops[2]);
    }
    else {
      ops[2] = unit(allocator, 1, "number", &st);
    }
  }
  if (st == GMARK_CSS_OK) {
    st = make(allocator, GMARK_TYPED_SCALE, ops, 3, z == NULL, out);
  }
  for (int i = 0; i < 3; i++) {
    gmark_typed_release(ops[i]);
  }
  return st;
}

GMARK_CSS_Status gmark_typed_skew_new(const GMARK_Allocator * allocator, GMARK_Typed_Kind kind, GMARK_Typed_Value * first, GMARK_Typed_Value * second, GMARK_Typed_Value ** out) {
  if (!out || !first || (kind != GMARK_TYPED_SKEW && kind != GMARK_TYPED_SKEWX && kind != GMARK_TYPED_SKEWY) || (kind == GMARK_TYPED_SKEW && !second)) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Status st = need(first, GMARK_TYPED_BASE_ANGLE, false);
  if (st == GMARK_CSS_OK && kind == GMARK_TYPED_SKEW) {
    st = need(second, GMARK_TYPED_BASE_ANGLE, false);
  }
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_Typed_Value * ops[2] = {first, second};
  return make(allocator, kind, ops, kind == GMARK_TYPED_SKEW ? 2 : 1, true, out);
}

static bool is_none(const GMARK_Typed_Value * v) {
  return v->kind == GMARK_TYPED_KEYWORD && v->text_length == 4 && (v->text[0] | 32) == 'n' && (v->text[1] | 32) == 'o' && (v->text[2] | 32) == 'n' && (v->text[3] | 32) == 'e';
}

static GMARK_CSS_Status need_perspective(GMARK_Typed_Value * v) {
  if (!v) {
    return GMARK_CSS_E_INVALID;
  }
  if (v->kind == GMARK_TYPED_KEYWORD) {
    return is_none(v) ? GMARK_CSS_OK : GMARK_CSS_E_TYPE_ERROR;
  }
  return need(v, GMARK_TYPED_BASE_LENGTH, false);
}

GMARK_CSS_Status gmark_typed_perspective_new(const GMARK_Allocator * allocator, GMARK_Typed_Value * length, GMARK_Typed_Value ** out) {
  if (!out) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_CSS_Status st = need_perspective(length);
  return st != GMARK_CSS_OK ? st : make(allocator, GMARK_TYPED_PERSPECTIVE, &length, 1, false, out);
}

GMARK_CSS_Status gmark_typed_matrix_new(const GMARK_Allocator * allocator, const double m[16], bool matrix_is_2d, const bool * is2d_option, GMARK_Typed_Value ** out) {
  if (!out || !m) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_Typed_Value * v = NULL;
  GMARK_CSS_Status st = make(allocator, GMARK_TYPED_MATRIX, NULL, 0, is2d_option ? *is2d_option : matrix_is_2d, &v);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  v->matrix = gmark_allocator_malloc(&v->alloc, 16 * sizeof *v->matrix);
  if (!v->matrix) {
    gmark_typed_release(v);
    return GMARK_CSS_E_OOM;
  }
  memcpy(v->matrix, m, 16 * sizeof *m);
  *out = v;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_typed_matrix_get(const GMARK_Typed_Value * component, double m[16]) {
  if (!component || component->kind != GMARK_TYPED_MATRIX || !m) {
    return GMARK_CSS_E_INVALID;
  }
  memcpy(m, component->matrix, 16 * sizeof *m);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_typed_matrix_set(GMARK_Typed_Value * component, const double m[16]) {
  if (!component || component->kind != GMARK_TYPED_MATRIX || !m) {
    return GMARK_CSS_E_INVALID;
  }
  memcpy(component->matrix, m, 16 * sizeof *m);
  return GMARK_CSS_OK;
}

/* ---- the transform value ------------------------------------------------------------------------------------------------------------------------- */

GMARK_CSS_Status gmark_typed_transform_new(const GMARK_Allocator * allocator, GMARK_Typed_Value * const * components, size_t count, GMARK_Typed_Value ** out) {
  if (!out || (!components && count)) {
    return GMARK_CSS_E_INVALID;
  }
  if (count == 0) {
    return GMARK_CSS_E_TYPE_ERROR;
  }
  for (size_t i = 0; i < count; i++) {
    if (!gmark_typed_is_transform_component(components[i])) {
      return GMARK_CSS_E_TYPE_ERROR;
    }
  }
  return make(allocator, GMARK_TYPED_TRANSFORM, components, count, false, out);
}

size_t gmark_typed_transform_length(const GMARK_Typed_Value * value) {
  return value && value->kind == GMARK_TYPED_TRANSFORM ? value->count : 0;
}

GMARK_Typed_Value * gmark_typed_transform_at(const GMARK_Typed_Value * value, size_t index) {
  return value && value->kind == GMARK_TYPED_TRANSFORM && index < value->count ? value->items[index] : NULL;
}

GMARK_CSS_Status gmark_typed_transform_set(GMARK_Typed_Value * value, size_t index, GMARK_Typed_Value * component) {
  if (!value || value->kind != GMARK_TYPED_TRANSFORM || !component) {
    return GMARK_CSS_E_INVALID;
  }
  if (index > value->count) {
    return GMARK_CSS_E_RANGE_ERROR;
  }
  if (!gmark_typed_is_transform_component(component) || component->depth + 1 > TYPED_MAX_DEPTH) {
    return GMARK_CSS_E_TYPE_ERROR;
  }
  if (index == value->count) {
    GMARK_Typed_Value ** grown = gmark_allocator_realloc(&value->alloc, value->items, (value->count + 1) * sizeof *grown);
    if (!grown) {
      return GMARK_CSS_E_OOM;
    }
    value->items = grown;
    value->items[value->count++] = gmark_typed_retain(component);
  }
  else {
    GMARK_Typed_Value * old = value->items[index];
    value->items[index] = gmark_typed_retain(component);
    gmark_typed_release(old);
  }
  value->depth = depth_of(value);
  return GMARK_CSS_OK;
}

bool gmark_typed_component_is_2d(const GMARK_Typed_Value * component) {
  return component && is_component_kind(component->kind) && component->is_2d;
}

bool gmark_typed_transform_is_2d(const GMARK_Typed_Value * value) {
  if (!value || value->kind != GMARK_TYPED_TRANSFORM) {
    return false;
  }
  for (size_t i = 0; i < value->count; i++) {
    if (!value->items[i]->is_2d) {
      return false;
    }
  }
  return true;
}

GMARK_CSS_Status gmark_typed_component_set_is_2d(GMARK_Typed_Value * component, bool is_2d) {
  if (!component || !is_component_kind(component->kind)) {
    return GMARK_CSS_E_INVALID;
  }
  if (component->kind != GMARK_TYPED_SKEW && component->kind != GMARK_TYPED_SKEWX && component->kind != GMARK_TYPED_SKEWY && component->kind != GMARK_TYPED_PERSPECTIVE) {
    component->is_2d = is_2d;
  }
  return GMARK_CSS_OK;
}

GMARK_Typed_Value * gmark_typed_component_get(const GMARK_Typed_Value * component, GMARK_Typed_Slot slot) {
  if (!component || !is_component_kind(component->kind) || (size_t)slot >= slots_of(component->kind)) {
    return NULL;
  }
  return component->items[slot];
}

GMARK_CSS_Status gmark_typed_component_set(GMARK_Typed_Value * component, GMARK_Typed_Slot slot, const GMARK_Typed_Numberish * value) {
  if (!component || !is_component_kind(component->kind) || !value || (size_t)slot >= slots_of(component->kind)) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_Typed_Value * made = NULL;
  GMARK_CSS_Status st;
  const GMARK_Allocator * a = &component->alloc;
  switch (component->kind) {
  case GMARK_TYPED_ROTATE:
  case GMARK_TYPED_SCALE:
    if (component->kind == GMARK_TYPED_ROTATE && slot == GMARK_TYPED_SLOT_ANGLE) {
      made = value->value ? gmark_typed_retain(value->value) : NULL;
      st = need(made, GMARK_TYPED_BASE_ANGLE, false);
    }
    else {
      st = rectify_number(a, value, &made);   /* "rectify a numberish value" from val */
    }
    break;
  case GMARK_TYPED_TRANSLATE:
    made = value->value ? gmark_typed_retain(value->value) : NULL;
    st = slot == GMARK_TYPED_SLOT_Z ? need(made, GMARK_TYPED_BASE_LENGTH, false) : need_length_percentage(made);
    break;
  case GMARK_TYPED_SKEW:
  case GMARK_TYPED_SKEWX:
  case GMARK_TYPED_SKEWY:
    made = value->value ? gmark_typed_retain(value->value) : NULL;
    st = need(made, GMARK_TYPED_BASE_ANGLE, false);
    break;
  case GMARK_TYPED_PERSPECTIVE:
    made = value->value ? gmark_typed_retain(value->value) : NULL;
    st = need_perspective(made);
    break;
  default:
    return GMARK_CSS_E_INVALID;
  }
  if (st == GMARK_CSS_E_INVALID) {
    st = GMARK_CSS_E_TYPE_ERROR;   /* a missing or non-numeric value */
  }
  if (st != GMARK_CSS_OK) {
    gmark_typed_release(made);
    return st;
  }
  GMARK_Typed_Value * old = component->items[slot];
  component->items[slot] = made;
  gmark_typed_release(old);
  component->depth = depth_of(component);
  return GMARK_CSS_OK;
}

/* ---- matrices ------------------------------------------------------------------------------------------------------------------------------------- */

static void identity(double m[16]) {
  memset(m, 0, 16 * sizeof *m);
  m[0] = m[5] = m[10] = m[15] = 1;
}

/// `out = a * b` (DOMMatrix's multiply: `b` applies first to a point).
static void multiply(const double a[16], const double b[16], double out[16]) {
  double r[16];
  for (int c = 0; c < 4; c++) {
    for (int row = 0; row < 4; row++) {
      double sum = 0;
      for (int k = 0; k < 4; k++) {
        sum += a[k * 4 + row] * b[c * 4 + k];
      }
      r[c * 4 + row] = sum;
    }
  }
  memcpy(out, r, sizeof r);
}

/// The value of a numeric operand in a unit ("compatible units with px" is what `to()` decides): GMARK_CSS_E_TYPE_ERROR when it has none.
static GMARK_CSS_Status in_unit(const GMARK_Typed_Value * v, const char * unit_name, double * out) {
  GMARK_Typed_Value * u = NULL;
  const GMARK_CSS_Status st = gmark_typed_numeric_to(v, unit_name, strlen(unit_name), &u);
  if (st != GMARK_CSS_OK) {
    return st == GMARK_CSS_E_SYNTAX ? GMARK_CSS_E_TYPE_ERROR : st;
  }
  *out = u->number;
  gmark_typed_release(u);
  return GMARK_CSS_OK;
}

#define TYPED_PI 3.14159265358979323846

static GMARK_CSS_Status component_matrix(const GMARK_Typed_Value * c, double m[16]) {
  identity(m);
  GMARK_CSS_Status st = GMARK_CSS_OK;
  double a = 0, b = 0, z = 0;
  switch (c->kind) {
  case GMARK_TYPED_TRANSLATE:
    st = in_unit(c->items[0], "px", &a);
    if (st == GMARK_CSS_OK) {
      st = in_unit(c->items[1], "px", &b);
    }
    if (st == GMARK_CSS_OK && !c->is_2d) {
      st = in_unit(c->items[2], "px", &z);
    }
    m[12] = a;
    m[13] = b;
    m[14] = z;
    return st;
  case GMARK_TYPED_SCALE:
    z = 1;
    st = in_unit(c->items[0], "number", &a);
    if (st == GMARK_CSS_OK) {
      st = in_unit(c->items[1], "number", &b);
    }
    if (st == GMARK_CSS_OK && !c->is_2d) {
      st = in_unit(c->items[2], "number", &z);
    }
    m[0] = a;
    m[5] = b;
    m[10] = z;
    return st;
  case GMARK_TYPED_ROTATE: {
    double x = 0, y = 0, rad = 0;
    z = 1;
    if (!c->is_2d) {
      st = in_unit(c->items[0], "number", &x);
      if (st == GMARK_CSS_OK) {
        st = in_unit(c->items[1], "number", &y);
      }
      if (st == GMARK_CSS_OK) {
        st = in_unit(c->items[2], "number", &z);
      }
    }
    if (st == GMARK_CSS_OK) {
      st = in_unit(c->items[3], "rad", &rad);
    }
    if (st != GMARK_CSS_OK) {
      return st;
    }
    const double len = gmath_sqrt(x * x + y * y + z * z);
    if (len == 0) {
      return GMARK_CSS_OK;   /* a zero axis is no rotation */
    }
    x /= len;
    y /= len;
    z /= len;
    const double s = gmath_sin(rad / 2), co = gmath_cos(rad / 2);
    const double sc = s * co, sq = s * s;
    m[0] = 1 - 2 * (y * y + z * z) * sq;
    m[1] = 2 * (x * y * sq + z * sc);
    m[2] = 2 * (x * z * sq - y * sc);
    m[4] = 2 * (x * y * sq - z * sc);
    m[5] = 1 - 2 * (x * x + z * z) * sq;
    m[6] = 2 * (y * z * sq + x * sc);
    m[8] = 2 * (x * z * sq + y * sc);
    m[9] = 2 * (y * z * sq - x * sc);
    m[10] = 1 - 2 * (x * x + y * y) * sq;
    return GMARK_CSS_OK;
  }
  case GMARK_TYPED_SKEW:
    st = in_unit(c->items[0], "rad", &a);
    if (st == GMARK_CSS_OK) {
      st = in_unit(c->items[1], "rad", &b);
    }
    m[4] = gmath_tan(a);
    m[1] = gmath_tan(b);
    return st;
  case GMARK_TYPED_SKEWX:
    st = in_unit(c->items[0], "rad", &a);
    m[4] = gmath_tan(a);
    return st;
  case GMARK_TYPED_SKEWY:
    st = in_unit(c->items[0], "rad", &a);
    m[1] = gmath_tan(a);
    return st;
  case GMARK_TYPED_PERSPECTIVE:
    if (c->items[0]->kind == GMARK_TYPED_KEYWORD) {
      return GMARK_CSS_OK;   /* none: no perspective */
    }
    st = in_unit(c->items[0], "px", &a);
    if (st == GMARK_CSS_OK) {
      m[11] = -1 / (a < 1 ? 1 : a);   /* css-transforms-2: a distance under 1px is 1px */
    }
    return st;
  case GMARK_TYPED_MATRIX:
    if (c->is_2d) {
      /* flattened to the six numbers of the 2D matrix */
      m[0] = c->matrix[0];
      m[1] = c->matrix[1];
      m[4] = c->matrix[4];
      m[5] = c->matrix[5];
      m[12] = c->matrix[12];
      m[13] = c->matrix[13];
    }
    else {
      memcpy(m, c->matrix, 16 * sizeof *m);
    }
    return GMARK_CSS_OK;
  default:
    return GMARK_CSS_E_INVALID;
  }
}

GMARK_CSS_Status gmark_typed_to_matrix(const GMARK_Typed_Value * value, double m[16], bool * is_2d) {
  if (!value || !m || !is_2d) {
    return GMARK_CSS_E_INVALID;
  }
  if (is_component_kind(value->kind)) {
    double r[16];
    const GMARK_CSS_Status st = component_matrix(value, r);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    memcpy(m, r, sizeof r);
    *is_2d = value->is_2d;
    return GMARK_CSS_OK;
  }
  if (value->kind != GMARK_TYPED_TRANSFORM) {
    return GMARK_CSS_E_INVALID;
  }
  double acc[16];
  identity(acc);
  bool flat = true;
  for (size_t i = 0; i < value->count; i++) {
    double f[16];
    const GMARK_CSS_Status st = component_matrix(value->items[i], f);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    multiply(acc, f, acc);
    flat = flat && value->items[i]->is_2d;
  }
  memcpy(m, acc, sizeof acc);
  *is_2d = flat;
  return GMARK_CSS_OK;
}

/* ---- serialization -------------------------------------------------------------------------------------------------------------------------------- */

typedef struct {
  const GMARK_Allocator * a;
  char * data;
  size_t len, cap;
  bool oom;
  bool declaration;   /* the text is for a declaration, not for a person: a length is wrapped in calc() only when it is known to be below the minimum */
} text;

static void put(text * t, const char * s, size_t n) {
  if (t->oom) {
    return;
  }
  if (t->len + n + 1 > t->cap) {
    size_t cap = t->cap ? t->cap * 2 : 64;
    while (cap < t->len + n + 1) {
      cap *= 2;
    }
    char * grown = gmark_allocator_realloc(t->a, t->data, cap);
    if (!grown) {
      t->oom = true;
      return;
    }
    t->data = grown;
    t->cap = cap;
  }
  memcpy(t->data + t->len, s, n);
  t->len += n;
  t->data[t->len] = '\0';
}

static void puts_(text * t, const char * s) {
  put(t, s, strlen(s));
}

/// An operand's serialization; with `minimum_zero` a length that is below 0px, or whose size against 0px cannot be known, is wrapped in `calc()`.
static void operand(text * t, const GMARK_Typed_Value * v, bool minimum_zero) {
  char * s = NULL;
  size_t n = 0;
  if (gmark_typed_to_string(v, &s, &n) != GMARK_CSS_OK) {
    t->oom = true;
    return;
  }
  bool wrap = false;
  if (minimum_zero && v->kind == GMARK_TYPED_UNIT) {
    double px = 0;
    /* "or the relative size ... can't be determined with the available information at this time": the text a person reads says so; the text of a declaration keeps `10em`, which is not below 0px */
    wrap = t->declaration ? gmark_typed_unit_value(v) < 0 : (in_unit(v, "px", &px) != GMARK_CSS_OK || px < 0);
  }
  if (wrap) {
    puts_(t, "calc(");
  }
  put(t, s, n);
  if (wrap) {
    puts_(t, ")");
  }
  gmark_typed_string_free(&v->alloc, s);
}

static void number(text * t, double v) {
  char buf[400];
  if (v != v) {
    puts_(t, "NaN");
  }
  else if (v - v != 0.0) {
    puts_(t, v > 0 ? "Infinity" : "-Infinity");
  }
  else {
    put(t, buf, css_exact_number(v, buf));
  }
}

static bool is_zero_unit(const GMARK_Typed_Value * v) {
  return v->kind == GMARK_TYPED_UNIT && v->number == 0;
}

static void args(text * t, const GMARK_Typed_Value * c, size_t first, size_t count) {
  for (size_t i = 0; i < count; i++) {
    if (i) {
      puts_(t, ", ");
    }
    operand(t, c->items[first + i], false);
  }
}

static void component(text * t, const GMARK_Typed_Value * c) {
  switch (c->kind) {
  case GMARK_TYPED_TRANSLATE:
    puts_(t, c->is_2d ? "translate(" : "translate3d(");
    args(t, c, 0, c->is_2d ? 2 : 3);
    puts_(t, ")");
    break;
  case GMARK_TYPED_ROTATE:
    if (c->is_2d) {
      puts_(t, "rotate(");
      operand(t, c->items[3], false);
    }
    else {
      /* the draft writes "," with no space before the angle; the pinned cssTransformValue.tentative.html and Chromium write ", " as between the others */
      puts_(t, "rotate3d(");
      args(t, c, 0, 4);
    }
    puts_(t, ")");
    break;
  case GMARK_TYPED_SCALE: {
    puts_(t, c->is_2d ? "scale(" : "scale3d(");
    bool same = false;
    if (c->is_2d && !c->from_cssom) {
      /* the draft's rule for a value made by a constructor; a value of a declaration is written as the CSSOM writes it (`scale(1.5, 1.5)`, as the pinned transform-interpolation-computed-value.html has it) */
      gmark_typed_numeric_equals(c->items[0], &(GMARK_Typed_Numberish){0, c->items[1]}, 1, &same);
    }
    args(t, c, 0, c->is_2d ? (same ? 1 : 2) : 3);
    puts_(t, ")");
    break;
  }
  case GMARK_TYPED_SKEW:
    puts_(t, "skew(");
    args(t, c, 0, is_zero_unit(c->items[1]) ? 1 : 2);
    puts_(t, ")");
    break;
  case GMARK_TYPED_SKEWX:
    puts_(t, "skewX(");
    operand(t, c->items[0], false);
    puts_(t, ")");
    break;
  case GMARK_TYPED_SKEWY:
    puts_(t, "skewY(");
    operand(t, c->items[0], false);
    puts_(t, ")");
    break;
  case GMARK_TYPED_PERSPECTIVE:
    puts_(t, "perspective(");
    operand(t, c->items[0], true);
    puts_(t, ")");
    break;
  case GMARK_TYPED_MATRIX:
    /* the stringification of a DOMMatrix: the six numbers of a 2D matrix, else the sixteen */
    if (c->is_2d) {
      static const int idx[6] = {0, 1, 4, 5, 12, 13};
      puts_(t, "matrix(");
      for (int i = 0; i < 6; i++) {
        if (i) {
          puts_(t, ", ");
        }
        number(t, c->matrix[idx[i]]);
      }
    }
    else {
      puts_(t, "matrix3d(");
      for (int i = 0; i < 16; i++) {
        if (i) {
          puts_(t, ", ");
        }
        number(t, c->matrix[i]);
      }
    }
    puts_(t, ")");
    break;
  default:
    break;
  }
}

GMARK_CSS_Status typed_transform_serialize_decl(const GMARK_Typed_Value * v, bool declaration, char ** out, size_t * length) {
  text t = {&v->alloc, NULL, 0, 0, false, declaration};
  if (v->kind == GMARK_TYPED_TRANSFORM) {
    for (size_t i = 0; i < v->count; i++) {
      if (i) {
        puts_(&t, " ");
      }
      component(&t, v->items[i]);
    }
  }
  else {
    component(&t, v);
  }
  if (t.oom) {
    gmark_allocator_free(&v->alloc, t.data);
    return GMARK_CSS_E_OOM;
  }
  if (!t.data) {
    t.data = gmark_allocator_calloc(&v->alloc, 1, 1);
    if (!t.data) {
      return GMARK_CSS_E_OOM;
    }
  }
  *out = t.data;
  *length = t.len;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status typed_transform_serialize(const GMARK_Typed_Value * v, char ** out, size_t * length) {
  return typed_transform_serialize_decl(v, false, out, length);
}
