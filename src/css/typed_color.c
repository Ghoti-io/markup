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
 * CSSColorValue and its subclasses of CSS Typed OM (the draft's "CSSColorValue objects": the rectification of the channel types, the constructors and setters, `CSSColorValue.parse()`, and
 * "reify a color value"). The draft has no stringifier for them ("Issue: TODO add stringifiers"): they are written as the CSS function with the channels separated by spaces and the alpha after a
 * slash, left out when it is 100%.
 */

#include "css_internal.h"
#include "typed_internal.h"
#include "css_shorthand_internal.h"

#include <string.h>

#include <ghoti.io/markup/css/css_color.h>
#include <ghoti.io/markup/css/css_parse.h>

bool gmark_typed_is_color(const GMARK_Typed_Value * value) {
  return value && value->kind >= GMARK_TYPED_RGB && value->kind <= GMARK_TYPED_COLOR;
}

/* ---- rectification -------------------------------------------------------------------------------------------------------------------------------- */

typedef enum { R_RGBCOMP, R_PERCENT, R_NUMBER, R_ANGLE } rectify_kind;

static bool is_none_text(const char * t, size_t n) {
  return n == 4 && (t[0] | 32) == 'n' && (t[1] | 32) == 'o' && (t[2] | 32) == 'n' && (t[3] | 32) == 'e';
}

/// "rectify a CSSColorRGBComp / CSSColorPercent / CSSColorNumber / CSSColorAngle": a retained numeric or keyword value, or GMARK_CSS_E_SYNTAX.
static GMARK_CSS_Status rectify_channel(const GMARK_Allocator * a, const GMARK_Typed_Channel * c, rectify_kind kind, GMARK_Typed_Value ** out) {
  *out = NULL;
  if (!c) {
    return GMARK_CSS_E_SYNTAX;   /* undefined is none of them */
  }
  switch (c->kind) {
  case GMARK_TYPED_CHANNEL_NUMBER:
    switch (kind) {
    case R_RGBCOMP:
    case R_PERCENT: return gmark_typed_unit_new(a, c->number * 100, "percent", 7, out);
    case R_NUMBER: return gmark_typed_unit_new(a, c->number, "number", 6, out);
    default: return gmark_typed_unit_new(a, c->number, "deg", 3, out);
    }
  case GMARK_TYPED_CHANNEL_STRING:
    if (!c->text && c->length) {
      return GMARK_CSS_E_INVALID;
    }
    if (!is_none_text(c->text, c->length)) {
      return GMARK_CSS_E_SYNTAX;   /* "rectifying a keywordish value" gives a keyword, and only none is one */
    }
    return gmark_typed_keyword_new(a, c->text, c->length, out);
  case GMARK_TYPED_CHANNEL_VALUE: {
    GMARK_Typed_Value * v = c->value;
    if (!v) {
      return GMARK_CSS_E_SYNTAX;
    }
    if (v->kind == GMARK_TYPED_KEYWORD) {
      if (!is_none_text(v->text, v->text_length)) {
        return GMARK_CSS_E_SYNTAX;
      }
      *out = gmark_typed_retain(v);
      return GMARK_CSS_OK;
    }
    if (!gmark_typed_is_numeric(v)) {
      return GMARK_CSS_E_SYNTAX;
    }
    bool number = false, percent = false, angle = false;
    GMARK_CSS_Status st = gmark_typed_numeric_matches(v, GMARK_TYPED_BASE_COUNT, false, &number);
    if (st == GMARK_CSS_OK) {
      st = gmark_typed_numeric_matches(v, GMARK_TYPED_BASE_PERCENT, false, &percent);
    }
    if (st == GMARK_CSS_OK) {
      st = gmark_typed_numeric_matches(v, GMARK_TYPED_BASE_ANGLE, false, &angle);
    }
    if (st != GMARK_CSS_OK) {
      return GMARK_CSS_E_SYNTAX;
    }
    const bool ok = kind == R_RGBCOMP ? (number || percent) : kind == R_PERCENT ? percent : kind == R_NUMBER ? number : angle;
    if (!ok) {
      return GMARK_CSS_E_SYNTAX;
    }
    *out = gmark_typed_retain(v);
    return GMARK_CSS_OK;
  }
  }
  return GMARK_CSS_E_INVALID;
}

/// The rectification each slot of each kind asks for; `alpha` is slot 3.
static rectify_kind slot_kind(GMARK_Typed_Kind kind, size_t slot) {
  if (slot == 3) {
    return R_PERCENT;
  }
  switch (kind) {
  case GMARK_TYPED_RGB: return R_RGBCOMP;
  case GMARK_TYPED_HSL:
  case GMARK_TYPED_HWB: return slot == 0 ? R_ANGLE : R_PERCENT;
  case GMARK_TYPED_LAB:
  case GMARK_TYPED_OKLAB: return slot == 0 ? R_PERCENT : R_NUMBER;
  case GMARK_TYPED_LCH:
  case GMARK_TYPED_OKLCH: return slot == 2 ? R_ANGLE : R_PERCENT;
  default: return R_PERCENT;   /* the channels of color() */
  }
}

/// The error of a channel the draft's IDL does not take at all: a `CSSHWB` hue is a `CSSNumericValue` (a TypeError for a number, a string or nothing).
static GMARK_CSS_Status hwb_hue_check(const GMARK_Typed_Channel * c) {
  return !c || c->kind != GMARK_TYPED_CHANNEL_VALUE || !c->value || !gmark_typed_is_numeric(c->value) ? GMARK_CSS_E_TYPE_ERROR : GMARK_CSS_OK;
}

static GMARK_CSS_Status rectify_slot(const GMARK_Allocator * a, GMARK_Typed_Kind kind, size_t slot, const GMARK_Typed_Channel * c, GMARK_Typed_Value ** out) {
  if (kind == GMARK_TYPED_HWB && slot == 0) {
    const GMARK_CSS_Status st = hwb_hue_check(c);
    if (st != GMARK_CSS_OK) {
      *out = NULL;
      return st;
    }
  }
  return rectify_channel(a, c, slot_kind(kind, slot), out);
}

/* ---- the objects ---------------------------------------------------------------------------------------------------------------------------------- */

static size_t depth_of(const GMARK_Typed_Value * v) {
  size_t d = 0;
  for (size_t i = 0; i < v->count; i++) {
    if (v->items[i]->depth > d) {
      d = v->items[i]->depth;
    }
  }
  return d + 1;
}

/// A color of `kind` that owns the `count` operands (the caller's references are given up, also on failure).
static GMARK_CSS_Status take(const GMARK_Allocator * a, GMARK_Typed_Kind kind, GMARK_Typed_Value ** items, size_t count, GMARK_Typed_Value ** out) {
  GMARK_Typed_Value * v = typed_node_new(a, kind);
  if (!v) {
    for (size_t i = 0; i < count; i++) {
      gmark_typed_release(items[i]);
    }
    return GMARK_CSS_E_OOM;
  }
  v->items = gmark_allocator_calloc(&v->alloc, count, sizeof *v->items);
  if (!v->items) {
    gmark_typed_release(v);
    for (size_t i = 0; i < count; i++) {
      gmark_typed_release(items[i]);
    }
    return GMARK_CSS_E_OOM;
  }
  for (size_t i = 0; i < count; i++) {
    v->items[i] = items[i];
  }
  v->count = count;
  v->depth = depth_of(v);
  if (v->depth > TYPED_MAX_DEPTH) {
    gmark_typed_release(v);
    return GMARK_CSS_E_LIMIT_DEPTH;
  }
  *out = v;
  return GMARK_CSS_OK;
}

static void release_all(GMARK_Typed_Value ** items, size_t n) {
  for (size_t i = 0; i < n; i++) {
    gmark_typed_release(items[i]);
  }
}

GMARK_CSS_Status gmark_typed_color_new(const GMARK_Allocator * allocator, GMARK_Typed_Kind kind, const GMARK_Typed_Channel * c0, const GMARK_Typed_Channel * c1, const GMARK_Typed_Channel * c2,
    const GMARK_Typed_Channel * alpha, GMARK_Typed_Value ** out) {
  if (!out || kind < GMARK_TYPED_RGB || kind > GMARK_TYPED_OKLCH) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_Typed_Channel * in[4] = {c0, c1, c2, alpha};
  GMARK_Typed_Value * items[4] = {NULL, NULL, NULL, NULL};
  GMARK_CSS_Status st = GMARK_CSS_OK;
  for (size_t i = 0; i < 4 && st == GMARK_CSS_OK; i++) {
    if (i == 3 && !alpha) {
      st = gmark_typed_unit_new(allocator, 100, "percent", 7, &items[3]);   /* "optional alpha = 1": a CSSColorPercent of 1 is 100% */
    }
    else {
      st = rectify_slot(allocator, kind, i, in[i], &items[i]);
    }
  }
  if (st != GMARK_CSS_OK) {
    release_all(items, 4);
    return st;
  }
  return take(allocator, kind, items, 4, out);
}

GMARK_CSS_Status gmark_typed_color_function_new(const GMARK_Allocator * allocator, const GMARK_Typed_Channel * color_space, const GMARK_Typed_Channel * channels, size_t count,
    const GMARK_Typed_Channel * alpha, GMARK_Typed_Value ** out) {
  if (!out || !color_space || (!channels && count)) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_Typed_Value ** items = gmark_allocator_calloc(allocator ? allocator : gmark_allocator_default(), count + 2, sizeof *items);
  if (!items) {
    return GMARK_CSS_E_OOM;
  }
  GMARK_CSS_Status st = GMARK_CSS_OK;
  /* "rectify a keywordish value": a string is a keyword, a keyword value is itself */
  if (color_space->kind == GMARK_TYPED_CHANNEL_NUMBER || (color_space->kind == GMARK_TYPED_CHANNEL_VALUE && (!color_space->value || color_space->value->kind != GMARK_TYPED_KEYWORD))) {
    st = GMARK_CSS_E_TYPE_ERROR;
  }
  else if (color_space->kind == GMARK_TYPED_CHANNEL_STRING) {
    st = gmark_typed_keyword_new(allocator, color_space->text, color_space->length, &items[0]);
  }
  else {
    items[0] = gmark_typed_retain(color_space->value);
  }
  if (st == GMARK_CSS_OK) {
    st = alpha ? rectify_channel(allocator, alpha, R_PERCENT, &items[1]) : gmark_typed_unit_new(allocator, 100, "percent", 7, &items[1]);
  }
  for (size_t i = 0; i < count && st == GMARK_CSS_OK; i++) {
    st = rectify_channel(allocator, &channels[i], R_PERCENT, &items[2 + i]);
  }
  if (st != GMARK_CSS_OK) {
    release_all(items, count + 2);
    gmark_allocator_free(allocator ? allocator : gmark_allocator_default(), items);
    return st;
  }
  const GMARK_CSS_Status made = take(allocator, GMARK_TYPED_COLOR, items, count + 2, out);
  gmark_allocator_free(allocator ? allocator : gmark_allocator_default(), items);
  return made;
}

/// The index in `items` of a slot: a `CSSColor` keeps the space and the alpha in front of its channels.
static size_t item_index(const GMARK_Typed_Value * c, size_t slot, bool * ok) {
  *ok = true;
  if (c->kind == GMARK_TYPED_COLOR) {
    if (slot == 3) {
      return 1;
    }
    *ok = slot + 2 < c->count;
    return slot + 2;
  }
  *ok = slot < 4;
  return slot;
}

GMARK_Typed_Value * gmark_typed_color_get(const GMARK_Typed_Value * color, size_t slot) {
  if (!gmark_typed_is_color(color)) {
    return NULL;
  }
  bool ok;
  const size_t i = item_index(color, slot, &ok);
  return ok ? color->items[i] : NULL;
}

GMARK_CSS_Status gmark_typed_color_set(GMARK_Typed_Value * color, size_t slot, const GMARK_Typed_Channel * value) {
  if (!gmark_typed_is_color(color)) {
    return GMARK_CSS_E_INVALID;
  }
  bool ok;
  const size_t i = item_index(color, slot, &ok);
  if (!ok) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_Typed_Value * made = NULL;
  const GMARK_CSS_Status st = rectify_slot(&color->alloc, color->kind, slot, value, &made);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  gmark_typed_release(color->items[i]);
  color->items[i] = made;
  color->depth = depth_of(color);
  return GMARK_CSS_OK;
}

GMARK_Typed_Value * gmark_typed_color_space(const GMARK_Typed_Value * color) {
  return color && color->kind == GMARK_TYPED_COLOR ? color->items[0] : NULL;
}

GMARK_CSS_Status gmark_typed_color_set_space(GMARK_Typed_Value * color, const GMARK_Typed_Channel * color_space) {
  if (!color || color->kind != GMARK_TYPED_COLOR || !color_space) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_Typed_Value * made = NULL;
  if (color_space->kind == GMARK_TYPED_CHANNEL_STRING) {
    const GMARK_CSS_Status st = gmark_typed_keyword_new(&color->alloc, color_space->text, color_space->length, &made);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  else if (color_space->kind == GMARK_TYPED_CHANNEL_VALUE && color_space->value && color_space->value->kind == GMARK_TYPED_KEYWORD) {
    made = gmark_typed_retain(color_space->value);
  }
  else {
    return GMARK_CSS_E_TYPE_ERROR;
  }
  gmark_typed_release(color->items[0]);
  color->items[0] = made;
  return GMARK_CSS_OK;
}

size_t gmark_typed_color_channel_count(const GMARK_Typed_Value * color) {
  return color && color->kind == GMARK_TYPED_COLOR ? color->count - 2 : 0;
}

GMARK_CSS_Status gmark_typed_color_channel_set(GMARK_Typed_Value * color, size_t index, const GMARK_Typed_Channel * value) {
  if (!color || color->kind != GMARK_TYPED_COLOR || !value) {
    return GMARK_CSS_E_INVALID;
  }
  const size_t n = color->count - 2;
  if (index > n) {
    return GMARK_CSS_E_RANGE_ERROR;
  }
  GMARK_Typed_Value * made = NULL;
  GMARK_CSS_Status st = rectify_channel(&color->alloc, value, R_PERCENT, &made);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (index == n) {
    GMARK_Typed_Value ** grown = gmark_allocator_realloc(&color->alloc, color->items, (color->count + 1) * sizeof *grown);
    if (!grown) {
      gmark_typed_release(made);
      return GMARK_CSS_E_OOM;
    }
    color->items = grown;
    color->items[color->count++] = made;
  }
  else {
    gmark_typed_release(color->items[2 + index]);
    color->items[2 + index] = made;
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_typed_color_channel_delete(GMARK_Typed_Value * color, size_t index) {
  if (!color || color->kind != GMARK_TYPED_COLOR) {
    return GMARK_CSS_E_INVALID;
  }
  if (index >= color->count - 2) {
    return GMARK_CSS_E_RANGE_ERROR;
  }
  gmark_typed_release(color->items[2 + index]);
  memmove(&color->items[2 + index], &color->items[3 + index], (color->count - 3 - index) * sizeof *color->items);
  color->count--;
  return GMARK_CSS_OK;
}

/* ---- serialization -------------------------------------------------------------------------------------------------------------------------------- */

typedef struct {
  const GMARK_Allocator * a;
  char * data;
  size_t len, cap;
  bool oom;
} out_text;

static void put(out_text * t, const char * s, size_t n) {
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

/// A channel's own serialization.
static void put_value(out_text * t, const GMARK_Typed_Value * v) {
  char * s = NULL;
  size_t n = 0;
  if (gmark_typed_to_string(v, &s, &n) != GMARK_CSS_OK) {
    t->oom = true;
    return;
  }
  put(t, s, n);
  gmark_typed_string_free(t->a, s);
}

GMARK_CSS_Status typed_color_serialize(const GMARK_Typed_Value * v, char ** out, size_t * length) {
  static const char * const names[] = {"rgb", "hsl", "hwb", "lab", "lch", "oklab", "oklch", "color"};
  const char * name = names[v->kind - GMARK_TYPED_RGB];
  out_text t = {&v->alloc, NULL, 0, 0, false};
  put(&t, name, strlen(name));
  put(&t, "(", 1);
  const size_t first = v->kind == GMARK_TYPED_COLOR ? 2 : 0;
  const size_t last = v->kind == GMARK_TYPED_COLOR ? v->count : 3;
  bool spaced = false;
  if (v->kind == GMARK_TYPED_COLOR) {
    put(&t, v->items[0]->text, v->items[0]->text_length);
    spaced = true;
  }
  for (size_t i = first; i < last; i++) {
    if (spaced) {
      put(&t, " ", 1);
    }
    spaced = true;
    put_value(&t, v->items[i]);
  }
  const GMARK_Typed_Value * alpha = v->kind == GMARK_TYPED_COLOR ? v->items[1] : v->items[3];
  if (!(alpha->kind == GMARK_TYPED_UNIT && alpha->number == 100 && strcmp(alpha->unit, "percent") == 0)) {
    put(&t, " / ", 3);
    put_value(&t, alpha);
  }
  put(&t, ")", 1);
  if (t.oom) {
    gmark_allocator_free(&v->alloc, t.data);
    return GMARK_CSS_E_OOM;
  }
  *out = t.data;
  *length = t.len;
  return GMARK_CSS_OK;
}

/* ---- "reify a color value" and CSSColorValue.parse() --------------------------------------------------------------------------------------------- */

/// A channel as the page of the color gave it: a number, a percentage, an angle (degrees), none, a calculation. GMARK_CSS_E_UNSUPPORTED for a channel keyword of a relative color.
static GMARK_CSS_Status reify_component(const GMARK_Allocator * a, const GMARK_CSS_Color_Component * c, bool hue, GMARK_Typed_Value ** out) {
  switch (c->kind) {
  case GMARK_CSS_COMP_NUMBER: return hue ? gmark_typed_unit_new(a, c->value, "deg", 3, out) : gmark_typed_unit_new(a, c->value, "number", 6, out);   /* a hue written as a number is in degrees */
  case GMARK_CSS_COMP_PERCENT: return gmark_typed_unit_new(a, c->value, "percent", 7, out);
  case GMARK_CSS_COMP_ANGLE: return gmark_typed_unit_new(a, c->value, "deg", 3, out);
  case GMARK_CSS_COMP_NONE: return gmark_typed_keyword_new(a, "none", 4, out);
  case GMARK_CSS_COMP_MATH: return c->math ? typed_reify_math(a, c->math, out) : GMARK_CSS_E_INVALID;
  default: return GMARK_CSS_E_UNSUPPORTED;
  }
}

/// The alpha of a color, as a percentage when it is a number.
static GMARK_CSS_Status reify_alpha(const GMARK_Allocator * a, const GMARK_CSS_Color * c, GMARK_Typed_Value ** out) {
  if (!c->alpha_written) {
    return gmark_typed_unit_new(a, 100, "percent", 7, out);
  }
  if (c->alpha.kind == GMARK_CSS_COMP_NUMBER) {
    return gmark_typed_unit_new(a, c->alpha.value * 100, "percent", 7, out);
  }
  return reify_component(a, &c->alpha, false, out);
}

static GMARK_CSS_Status style_of_color(const GMARK_Allocator * a, const GMARK_CSS_Color * c, GMARK_Typed_Value ** out) {
  char * text = NULL;
  size_t n = 0;
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.allocator = a;
  css_exact_numbers_enter();
  GMARK_CSS_Status st = gmark_css_color_serialize_buffer(c, &so, &text, &n);
  css_exact_numbers_leave();
  if (st != GMARK_CSS_OK) {
    return st;
  }
  st = gmark_typed_style_new(a, "", 0, text, n, out);
  gmark_css_serialize_buffer_free(&so, text);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  st = gmark_css_color_serialize_buffer(c, &so, &text, &n);
  if (st == GMARK_CSS_OK) {
    st = typed_set_shown(*out, text, n);
    gmark_css_serialize_buffer_free(&so, text);
  }
  if (st != GMARK_CSS_OK) {
    gmark_typed_release(*out);
    *out = NULL;
  }
  return st;
}

static GMARK_CSS_Status reify_color(const GMARK_Allocator * a, const GMARK_CSS_Color * c, GMARK_Typed_Value ** out) {
  GMARK_Typed_Value * items[16];
  size_t n = 0;
  GMARK_Typed_Kind kind = GMARK_TYPED_RGB;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  if (c->kind == GMARK_CSS_COLOR_KEYWORD) {
    if (c->keyword == GMARK_CSS_COLOR_KW_TRANSPARENT) {
      for (int i = 0; i < 3 && st == GMARK_CSS_OK; i++) {
        st = gmark_typed_unit_new(a, 0, "number", 6, &items[n]);
        n += st == GMARK_CSS_OK;
      }
      if (st == GMARK_CSS_OK) {
        st = gmark_typed_unit_new(a, 0, "percent", 7, &items[n]);
        n += st == GMARK_CSS_OK;
      }
    }
    else if (c->keyword == GMARK_CSS_COLOR_KW_NAMED && c->component_count == 3) {
      for (size_t i = 0; i < 3 && st == GMARK_CSS_OK; i++) {
        st = reify_component(a, &c->components[i], false, &items[n]);
        n += st == GMARK_CSS_OK;
      }
      if (st == GMARK_CSS_OK) {
        st = gmark_typed_unit_new(a, 100, "percent", 7, &items[n]);
        n += st == GMARK_CSS_OK;
      }
    }
    else {
      /* any other color keyword: "reify an identifier" */
      return gmark_typed_keyword_new(a, c->name.data, c->name.length, out);
    }
    if (st != GMARK_CSS_OK) {
      release_all(items, n);
      return st;
    }
    return take(a, GMARK_TYPED_RGB, items, 4, out);
  }
  if (c->kind != GMARK_CSS_COLOR_HEX && c->kind != GMARK_CSS_COLOR_FUNCTION) {
    return style_of_color(a, c, out);   /* color-mix(), light-dark()...: no class */
  }
  if (c->origin || c->has_unresolved) {
    return style_of_color(a, c, out);   /* a relative color, a channel keyword: no object can hold it */
  }
  size_t channels = 3;
  if (c->kind == GMARK_CSS_COLOR_HEX) {
    kind = GMARK_TYPED_RGB;
  }
  else {
    switch (c->function) {
    case GMARK_CSS_COLOR_FN_RGB: kind = GMARK_TYPED_RGB; break;
    case GMARK_CSS_COLOR_FN_HSL: kind = GMARK_TYPED_HSL; break;
    case GMARK_CSS_COLOR_FN_HWB: kind = GMARK_TYPED_HWB; break;
    case GMARK_CSS_COLOR_FN_LAB: kind = GMARK_TYPED_LAB; break;
    case GMARK_CSS_COLOR_FN_LCH: kind = GMARK_TYPED_LCH; break;
    case GMARK_CSS_COLOR_FN_OKLAB: kind = GMARK_TYPED_OKLAB; break;
    case GMARK_CSS_COLOR_FN_OKLCH: kind = GMARK_TYPED_OKLCH; break;
    case GMARK_CSS_COLOR_FN_COLOR:
      kind = GMARK_TYPED_COLOR;
      channels = c->component_count;
      break;
    default: return style_of_color(a, c, out);
    }
  }
  if (c->component_count != channels || channels + 2 > 16) {
    return style_of_color(a, c, out);
  }
  GMARK_Typed_Value * space = NULL;
  if (kind == GMARK_TYPED_COLOR) {
    const char * name = c->space == GMARK_CSS_SPACE_CUSTOM ? NULL : gmark_css_color_space_name(c->space);
    st = name ? gmark_typed_keyword_new(a, name, strlen(name), &space) : GMARK_CSS_E_UNSUPPORTED;
    if (st != GMARK_CSS_OK && st != GMARK_CSS_E_UNSUPPORTED) {
      return st;
    }
    if (st == GMARK_CSS_E_UNSUPPORTED) {
      return style_of_color(a, c, out);   /* a custom color space: a --name: no class */
    }
  }
  GMARK_Typed_Value * alpha = NULL;
  st = reify_alpha(a, c, &alpha);
  for (size_t i = 0; i < channels && st == GMARK_CSS_OK; i++) {
    const bool hue = ((kind == GMARK_TYPED_HSL || kind == GMARK_TYPED_HWB) && i == 0) || ((kind == GMARK_TYPED_LCH || kind == GMARK_TYPED_OKLCH) && i == 2);
    st = reify_component(a, &c->components[i], hue, &items[n]);
    n += st == GMARK_CSS_OK;
  }
  if (st == GMARK_CSS_E_UNSUPPORTED) {
    release_all(items, n);
    gmark_typed_release(space);
    gmark_typed_release(alpha);
    return style_of_color(a, c, out);
  }
  if (st != GMARK_CSS_OK) {
    release_all(items, n);
    gmark_typed_release(space);
    gmark_typed_release(alpha);
    return st;
  }
  if (kind == GMARK_TYPED_COLOR) {
    GMARK_Typed_Value * all[16];
    all[0] = space;
    all[1] = alpha;
    for (size_t i = 0; i < n; i++) {
      all[2 + i] = items[i];
    }
    return take(a, kind, all, n + 2, out);
  }
  items[3] = alpha;
  return take(a, kind, items, 4, out);
}

GMARK_CSS_Status gmark_typed_color_parse(const GMARK_Allocator * allocator, const char * text, size_t length, GMARK_Typed_Value ** out) {
  if (!out || (!text && length)) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_Allocator * a = allocator ? allocator : gmark_allocator_default();
  GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
  po.allocator = a;
  GMARK_CSS_Tree * tree = NULL;
  GMARK_CSS_Status st = gmark_css_parse_component_value(text ? text : "", length, &po, &tree, NULL);
  if (st != GMARK_CSS_OK || !tree || tree->value_count != 1) {
    gmark_css_tree_free(tree);
    return st == GMARK_CSS_OK || st == GMARK_CSS_E_SYNTAX ? GMARK_CSS_E_SYNTAX : st;
  }
  GMARK_CSS_Color_Options co = gmark_css_color_options_default();
  co.allocator = a;
  bool valid = false;
  GMARK_CSS_Color * color = NULL;
  st = gmark_css_color_parse(&tree->values[0], &co, &valid, &color, NULL);
  if (st == GMARK_CSS_OK && !valid) {
    st = GMARK_CSS_E_SYNTAX;
  }
  if (st == GMARK_CSS_OK) {
    st = reify_color(a, color, out);
  }
  gmark_css_color_free(color);
  gmark_css_tree_free(tree);
  return st;
}
