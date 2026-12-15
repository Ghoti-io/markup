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
 * A computed color as straight RGBA numbers in a named space, with CSS gamut mapping, and the mix of two colors at a fraction (css_color_convert.h).
 */

#include <ghoti.io/math/math.h>

#include <string.h>

#include <ghoti.io/markup/css/css_color_convert.h>

#include "css_color_compute.h"
#include "css_color_space.h"

GMARK_CSS_Color_Paint_Options gmark_css_color_paint_options_default(void) {
  GMARK_CSS_Color_Paint_Options o;
  memset(&o, 0, sizeof o);
  o.scheme = GMARK_CSS_SCHEME_LIGHT;
  return o;
}

static bool finite(double v) {
  return v - v == 0.0;
}

static bool real_space(GMARK_CSS_Color_Space s) {
  return (unsigned)s < (unsigned)GMARK_CSS_SPACE_CUSTOM;
}

static void from_cs(const css_cs * c, GMARK_CSS_Color_Value * v) {
  v->space = c->space;
  for (int i = 0; i < 3; i++) {
    v->missing[i] = c->none[i];
    v->c[i] = c->none[i] ? 0.0 : c->c[i];
  }
  v->missing[3] = c->none[3];
  v->alpha = c->none[3] ? 0.0 : c->alpha;
}

static void to_cs(const GMARK_CSS_Color_Value * v, css_cs * c) {
  c->space = v->space;
  for (int i = 0; i < 3; i++) {
    c->none[i] = v->missing[i];
    c->c[i] = v->missing[i] ? 0.0 : v->c[i];
  }
  c->none[3] = v->missing[3];
  c->alpha = v->missing[3] ? 0.0 : v->alpha;
}

static bool valid_value(const GMARK_CSS_Color_Value * v) {
  return real_space(v->space) && finite(v->c[0]) && finite(v->c[1]) && finite(v->c[2]) && finite(v->alpha);
}

/* ---- computing a color ---------------------------------------------------------------------------------------- */

typedef struct {
  const GMARK_CSS_Color_Paint_Options * options;
} resolve_user;

static bool resolve_adapter(void * user, const GMARK_CSS_Color * color, double rgba[4]) {
  const GMARK_CSS_Color_Paint_Options * o = ((const resolve_user *)user)->options;
  return o->resolve_color && o->resolve_color(o->user, color, o->scheme, rgba);
}

GMARK_CSS_Status gmark_css_color_value_of(const GMARK_CSS_Color * color, const GMARK_CSS_Color_Paint_Options * options, GMARK_CSS_Color_Value * out, bool * resolved) {
  if (!color || !out || !resolved) {
    return GMARK_CSS_E_INVALID;
  }
  *resolved = false;
  GMARK_CSS_Color_Paint_Options defaults;
  if (!options) {
    defaults = gmark_css_color_paint_options_default();
    options = &defaults;
  }
  resolve_user ru = {options};
  css_color_ctx cx;
  memset(&cx, 0, sizeof cx);
  cx.alloc = options->allocator ? options->allocator : gmark_allocator_default();
  cx.scheme = options->scheme == GMARK_CSS_SCHEME_DARK ? GMARK_CSS_SCHEME_DARK : GMARK_CSS_SCHEME_LIGHT;
  cx.resolve = resolve_adapter;
  cx.system_palette = options->system_color_palette;
  cx.user = &ru;
  if (options->current_color) {
    /* the replacement of `currentcolor` is a color of its own, computed without one */
    css_color_ctx inner = cx;
    css_cc_value cur;
    bool done = false;
    const GMARK_CSS_Status s = css_color_compute(&inner, options->current_color, &cur, &done);
    if (s != GMARK_CSS_OK) {
      return s;
    }
    if (done) {
      cx.has_current = true;
      cx.current = cur;
      cx.current_anywhere = true;
    }
  }
  css_cc_value v;
  bool done = false;
  const GMARK_CSS_Status s = css_color_compute(&cx, color, &v, &done);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  if (!done) {
    return GMARK_CSS_OK;
  }
  from_cs(&v.cs, out);
  *resolved = true;
  return GMARK_CSS_OK;
}

/* ---- converting ----------------------------------------------------------------------------------------------- */

GMARK_CSS_Status gmark_css_color_value_convert(const GMARK_CSS_Color_Value * value, GMARK_CSS_Color_Space destination, GMARK_CSS_Gamut gamut, double out[4]) {
  if (!value || !out || !valid_value(value) || !real_space(destination) || (unsigned)gamut > (unsigned)GMARK_CSS_GAMUT_REC2020) {
    return GMARK_CSS_E_INVALID;
  }
  css_cs s;
  to_cs(value, &s);
  GMARK_CSS_Color_Space map_to = GMARK_CSS_SPACE_SRGB;
  bool map = true;
  switch (gamut) {
  case GMARK_CSS_GAMUT_NONE: map = false; break;
  case GMARK_CSS_GAMUT_DESTINATION: map_to = css_cs_gamut_space(destination); map = css_cs_has_gamut(map_to); break;
  case GMARK_CSS_GAMUT_SRGB: map_to = GMARK_CSS_SPACE_SRGB; break;
  case GMARK_CSS_GAMUT_DISPLAY_P3: map_to = GMARK_CSS_SPACE_DISPLAY_P3; break;
  case GMARK_CSS_GAMUT_A98_RGB: map_to = GMARK_CSS_SPACE_A98_RGB; break;
  case GMARK_CSS_GAMUT_PROPHOTO_RGB: map_to = GMARK_CSS_SPACE_PROPHOTO_RGB; break;
  default: map_to = GMARK_CSS_SPACE_REC2020; break;
  }
  css_cs r;
  if (map) {
    css_cs m;
    css_cs_gamut_map(&s, map_to, &m);
    css_cs_convert(&m, destination, &r);
  }
  else {
    for (int i = 0; i < 3; i++) {
      s.none[i] = false;
    }
    s.none[3] = false;
    css_cs_convert(&s, destination, &r);
  }
  for (int i = 0; i < 3; i++) {
    out[i] = r.none[i] ? 0.0 : r.c[i];
  }
  const double a = r.none[3] ? 0.0 : r.alpha;
  out[3] = !(a > 0.0) ? 0.0 : a > 1.0 ? 1.0 : a;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_color_to_rgba(const GMARK_CSS_Color * color, const GMARK_CSS_Color_Paint_Options * options, GMARK_CSS_Color_Space destination, GMARK_CSS_Gamut gamut,
    double rgba[4], bool * resolved) {
  if (!color || !rgba || !resolved) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Color_Value v;
  GMARK_CSS_Status s = gmark_css_color_value_of(color, options, &v, resolved);
  if (s != GMARK_CSS_OK || !*resolved) {
    return s;
  }
  s = gmark_css_color_value_convert(&v, destination, gamut, rgba);
  if (s != GMARK_CSS_OK) {
    *resolved = false;
  }
  return s;
}

/* ---- mixing --------------------------------------------------------------------------------------------------- */

GMARK_CSS_Status gmark_css_color_value_mix(const GMARK_CSS_Color_Value * a, const GMARK_CSS_Color_Value * b, double fraction, GMARK_CSS_Color_Space space,
    GMARK_CSS_Hue_Method method, GMARK_CSS_Color_Value * out) {
  if (!a || !b || !out || !valid_value(a) || !valid_value(b) || !real_space(space) || !finite(fraction) || (unsigned)method > (unsigned)GMARK_CSS_HUE_DECREASING) {
    return GMARK_CSS_E_INVALID;
  }
  css_cs x, y, r;
  to_cs(a, &x);
  to_cs(b, &y);
  css_cs_mix(&x, &y, fraction, space, method, &r);
  from_cs(&r, out);
  return GMARK_CSS_OK;
}
