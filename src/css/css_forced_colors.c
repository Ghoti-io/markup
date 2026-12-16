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
 * Forced colors mode, the part that is a used value (css_forced_colors.h; the computed part is in css_compute.c).
 */

#include <string.h>

#include <ghoti.io/markup/css/css_forced_colors.h>
#include <ghoti.io/markup/css/css_color_convert.h>

#include "css_color_internal.h"
#include "css_compute_internal.h"

static char fold(char c) {
  return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

static bool name_is(const char * name, size_t length, const char * word) {
  const size_t n = strlen(word);
  if (length != n) {
    return false;
  }
  for (size_t i = 0; i < n; i++) {
    if (fold(name[i]) != word[i]) {
      return false;
    }
  }
  return true;
}

/* Color 4, "system color pairings": the first name of each pair is a foreground, the second its background. */
static const struct {
  const char * name;
  const char * pair;
} PAIRS[] = {
  {"canvastext", "Canvas"}, {"linktext", "Canvas"}, {"visitedtext", "Canvas"}, {"activetext", "Canvas"}, {"graytext", "Canvas"}, {"buttonborder", "Canvas"},
  {"canvas", "CanvasText"},
  {"buttontext", "ButtonFace"}, {"buttonface", "ButtonText"},
  {"fieldtext", "Field"}, {"field", "FieldText"},
  {"marktext", "Mark"}, {"mark", "MarkText"},
  {"highlighttext", "Highlight"}, {"highlight", "HighlightText"},
  {"selecteditemtext", "SelectedItem"}, {"selecteditem", "SelectedItemText"},
  {"accentcolortext", "AccentColor"}, {"accentcolor", "AccentColorText"},
};

const char * gmark_css_forced_system_color_pair(const char * name, size_t length) {
  if (!name) {
    return NULL;
  }
  for (size_t i = 0; i < sizeof PAIRS / sizeof PAIRS[0]; i++) {
    if (name_is(name, length, PAIRS[i].name)) {
      return PAIRS[i].pair;
    }
  }
  return NULL;
}

bool gmark_css_forced_system_color(const GMARK_CSS_Environment * env, GMARK_CSS_Color_Scheme scheme, const char * name, size_t length, double rgba[4]) {
  if (!env || !name || !rgba || length == 0 || length >= 32) {
    return false;
  }
  char lower[32];
  for (size_t i = 0; i < length; i++) {
    lower[i] = fold(name[i]);
  }
  lower[length] = '\0';
  int rgb[3];
  const GMARK_CSS_Forced_Colors forced = css_env_forced_colors(env);
  const bool dark = forced == GMARK_CSS_FORCED_COLORS_DARK || (forced != GMARK_CSS_FORCED_COLORS_LIGHT && scheme == GMARK_CSS_SCHEME_DARK);
  if ((forced == GMARK_CSS_FORCED_COLORS_LIGHT || forced == GMARK_CSS_FORCED_COLORS_DARK) && css_color_forced_default(lower, length, dark, rgb)) {
    for (int k = 0; k < 3; k++) {
      rgba[k] = rgb[k] / 255.0;
    }
    rgba[3] = 1.0;
    return true;
  }
  if (env->resolve_color) {
    GMARK_CSS_Color c;
    memset(&c, 0, sizeof c);
    c.kind = GMARK_CSS_COLOR_KEYWORD;
    c.keyword = GMARK_CSS_COLOR_KW_SYSTEM;
    c.name.data = lower;
    c.name.length = length;
    double got[4];
    if (env->resolve_color(env->user, &c, scheme, got)) {
      for (int k = 0; k < 3; k++) {
        rgba[k] = (got[k] < 0.0 ? 0.0 : got[k] > 255.0 ? 255.0 : got[k]) / 255.0;
      }
      rgba[3] = got[3] < 0.0 ? 0.0 : got[3] > 1.0 ? 1.0 : got[3];
      return true;
    }
  }
  if (css_color_system_default(lower, length, dark, rgb)) {
    for (int k = 0; k < 3; k++) {
      rgba[k] = rgb[k] / 255.0;
    }
    rgba[3] = 1.0;
    return true;
  }
  return false;
}

bool gmark_css_computed_forced_colors(const GMARK_CSS_Computed_Style * style) {
  return style && style->forced_adjusted;
}

/* ---- the roles of the properties -------------------------------------------------------------------------------- */

enum role { ROLE_NONE = 0, ROLE_COLOR, ROLE_BACKGROUND, ROLE_OTHER, ROLE_AUTO };

static bool ends_with(const char * s, size_t n, const char * suffix) {
  const size_t k = strlen(suffix);
  return n >= k && memcmp(s + n - k, suffix, k) == 0;
}

static enum role role_of(const char * name, size_t n) {
  if (name_is(name, n, "color")) {
    return ROLE_COLOR;
  }
  if (name_is(name, n, "background-color")) {
    return ROLE_BACKGROUND;
  }
  if (name_is(name, n, "accent-color") || name_is(name, n, "scrollbar-color")) {
    return ROLE_AUTO;
  }
  static const char * const others[] = {"outline-color", "caret-color", "column-rule-color", "row-rule-color", "text-decoration-color", "text-emphasis-color", "flood-color",
      "lighting-color", "stop-color", "fill", "stroke", "-webkit-tap-highlight-color"};
  for (size_t i = 0; i < sizeof others / sizeof others[0]; i++) {
    if (name_is(name, n, others[i])) {
      return ROLE_OTHER;
    }
  }
  if (n > 13 && memcmp(name, "border-", 7) == 0 && ends_with(name, n, "-color")) {
    return ROLE_OTHER;   /* border-top-color ... border-inline-end-color */
  }
  return ROLE_NONE;
}

/* ---- reading a computed color ----------------------------------------------------------------------------------- */

/// The straight sRGB color (0 to 1) of a computed color value in the environment of `style`, with `current` the color `currentcolor` is (NULL: it is not resolved). False if the value is no
/// color or none of its parts can be resolved.
static bool value_rgba(const GMARK_CSS_Computed_Style * style, const GMARK_CSS_Value * v, const double * current, GMARK_CSS_Color_Scheme scheme, double rgba[4], GMARK_CSS_Status * status) {
  *status = GMARK_CSS_OK;
  if (!v || v->kind != GMARK_CSS_VAL_COLOR || !v->color) {
    return false;
  }
  const GMARK_CSS_Color * c = v->color;
  if (c->kind == GMARK_CSS_COLOR_KEYWORD && c->keyword == GMARK_CSS_COLOR_KW_CURRENTCOLOR) {
    if (!current) {
      return false;
    }
    memcpy(rgba, current, 4 * sizeof *rgba);
    return true;
  }
  const GMARK_CSS_Environment * env = &style->cc->env;
  GMARK_CSS_Color_Paint_Options po = gmark_css_color_paint_options_default();
  po.allocator = &style->cc->alloc;
  po.scheme = scheme;
  po.system_color_palette = true;
  po.resolve_color = env->resolve_color;
  po.user = env->user;
  bool resolved = false;
  *status = gmark_css_color_to_rgba(c, &po, GMARK_CSS_SPACE_SRGB, GMARK_CSS_GAMUT_SRGB, rgba, &resolved);
  return *status == GMARK_CSS_OK && resolved;
}

/// The color of the used `color` of a style: its forced color or its used color.
static bool used_color_rgba(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Color_Scheme scheme, double rgba[4], GMARK_CSS_Status * status) {
  *status = GMARK_CSS_OK;
  if (!style->used_color) {
    return false;
  }
  return value_rgba(style, gmark_css_value_set_root(style->used_color), NULL, scheme, rgba, status);
}

/// The system color whose palette value is `rgba`, among the foregrounds of the pairings, in the order of the pairings; NULL if there is none.
static const char * foreground_named(const GMARK_CSS_Environment * env, GMARK_CSS_Color_Scheme scheme, const double rgba[4]) {
  static const char * const fg[] = {"CanvasText", "LinkText", "VisitedText", "ActiveText", "ButtonText", "FieldText", "HighlightText", "SelectedItemText", "AccentColorText", "MarkText", "GrayText"};
  for (size_t i = 0; i < sizeof fg / sizeof fg[0]; i++) {
    double p[4];
    if (gmark_css_forced_system_color(env, scheme, fg[i], strlen(fg[i]), p) && p[0] == rgba[0] && p[1] == rgba[1] && p[2] == rgba[2]) {
      return fg[i];
    }
  }
  return NULL;
}

bool gmark_css_computed_system_color(const GMARK_CSS_Computed_Style * style, const char * name, size_t length, double rgba[4]) {
  GMARK_CSS_Used_Color_Scheme us;
  if (!style || gmark_css_computed_used_color_scheme(style, &us) != GMARK_CSS_OK) {
    return false;
  }
  return gmark_css_forced_system_color(&style->cc->env, us.scheme, name, length, rgba);
}

static void unforced(GMARK_CSS_Forced_Color * out) {
  memset(out, 0, sizeof *out);
}

/// The forced `color` of the element: the user agent's or CanvasText.
static GMARK_CSS_Status forced_text(const GMARK_CSS_Computed_Style * style, const GMARK_CSS_Computed_Style * ua_style, GMARK_CSS_Color_Scheme scheme, GMARK_CSS_Forced_Color * out) {
  const GMARK_CSS_Environment * env = &style->cc->env;
  GMARK_CSS_Status status = GMARK_CSS_OK;
  out->forced = true;
  out->system_color = "CanvasText";
  /* the user agent's own `color` is its computed value: the used color of that style is itself forced */
  const GMARK_CSS_Property_Id color = ua_style ? ua_style->cc->pid[CSS_P_COLOR] : 0;
  if (color && ua_style->vals[color - 1] && value_rgba(ua_style, gmark_css_value_set_root(ua_style->vals[color - 1]), NULL, scheme, out->rgba, &status)) {
    out->system_color = foreground_named(env, scheme, out->rgba);
    return GMARK_CSS_OK;
  }
  if (status != GMARK_CSS_OK) {
    return status;
  }
  if (!gmark_css_forced_system_color(env, scheme, "CanvasText", 10, out->rgba)) {
    out->rgba[0] = out->rgba[1] = out->rgba[2] = 0.0;
    out->rgba[3] = 1.0;
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_computed_forced_color(const GMARK_CSS_Computed_Style * style, const GMARK_CSS_Computed_Style * ua_style, GMARK_CSS_Property_Id property,
    GMARK_CSS_Forced_Color * out) {
  if (!style || !out) {
    return GMARK_CSS_E_INVALID;
  }
  unforced(out);
  if (property == 0 || property > style->cc->nprops) {
    return GMARK_CSS_E_INVALID;
  }
  const css_pmeta * m = &style->cc->meta[property - 1];
  const enum role role = role_of(m->name, m->name_length);
  if (!style->forced_adjusted || role == ROLE_NONE || role == ROLE_AUTO) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Used_Color_Scheme us;
  GMARK_CSS_Status status = gmark_css_computed_used_color_scheme(style, &us);
  if (status != GMARK_CSS_OK) {
    return status;
  }
  const GMARK_CSS_Value * computed = style->vals[property - 1] ? gmark_css_value_set_root(style->vals[property - 1]) : NULL;
  if (role != ROLE_COLOR && computed && computed->kind == GMARK_CSS_VAL_COLOR && computed->color && computed->color->kind == GMARK_CSS_COLOR_KEYWORD &&
      (computed->color->keyword == GMARK_CSS_COLOR_KW_SYSTEM || computed->color->keyword == GMARK_CSS_COLOR_KW_DEPRECATED)) {
    return GMARK_CSS_OK;   /* "a color other than a system color" is forced */
  }
  if (role == ROLE_COLOR) {
    if (computed && computed->kind == GMARK_CSS_VAL_COLOR && computed->color && computed->color->kind == GMARK_CSS_COLOR_KEYWORD &&
        (computed->color->keyword == GMARK_CSS_COLOR_KW_SYSTEM || computed->color->keyword == GMARK_CSS_COLOR_KW_DEPRECATED)) {
      return GMARK_CSS_OK;
    }
    return forced_text(style, ua_style, us.scheme, out);
  }
  GMARK_CSS_Forced_Color text;
  memset(&text, 0, sizeof text);
  status = forced_text(style, ua_style, us.scheme, &text);
  if (status != GMARK_CSS_OK) {
    return status;
  }
  if (role == ROLE_BACKGROUND) {
    const GMARK_CSS_Environment * env = &style->cc->env;
    const char * pair = text.system_color ? gmark_css_forced_system_color_pair(text.system_color, strlen(text.system_color)) : "Canvas";
    if (!pair) {
      pair = "Canvas";
    }
    double original[4] = {0, 0, 0, 1};
    double current[4];
    const bool have_current = used_color_rgba(style, us.scheme, current, &status);
    if (status != GMARK_CSS_OK) {
      return status;
    }
    if (computed && value_rgba(style, computed, have_current ? current : NULL, us.scheme, original, &status)) {
      /* the alpha of the original value */
    }
    else {
      if (status != GMARK_CSS_OK) {
        return status;
      }
      original[3] = 1.0;
    }
    if (!gmark_css_forced_system_color(env, us.scheme, pair, strlen(pair), out->rgba)) {
      return GMARK_CSS_OK;
    }
    out->forced = true;
    out->system_color = pair;
    out->rgba[3] = original[3];
    return GMARK_CSS_OK;
  }
  /* every other property: the user agent's value for it, with `currentcolor` the forced color */
  *out = text;
  if (ua_style && ua_style->vals[property - 1]) {
    double ua[4];
    if (value_rgba(ua_style, gmark_css_value_set_root(ua_style->vals[property - 1]), text.rgba, us.scheme, ua, &status)) {
      memcpy(out->rgba, ua, sizeof ua);
      out->system_color = foreground_named(&style->cc->env, us.scheme, ua);
    }
    else if (status != GMARK_CSS_OK) {
      return status;
    }
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_computed_forced_backplate(const GMARK_CSS_Computed_Style * style, const GMARK_CSS_Computed_Style * ua_style, GMARK_CSS_Forced_Color * out) {
  if (!style || !out) {
    return GMARK_CSS_E_INVALID;
  }
  unforced(out);
  if (!style->forced_adjusted) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Used_Color_Scheme us;
  GMARK_CSS_Status status = gmark_css_computed_used_color_scheme(style, &us);
  if (status != GMARK_CSS_OK) {
    return status;
  }
  GMARK_CSS_Forced_Color text;
  memset(&text, 0, sizeof text);
  status = forced_text(style, ua_style, us.scheme, &text);
  if (status != GMARK_CSS_OK) {
    return status;
  }
  const char * pair = text.system_color ? gmark_css_forced_system_color_pair(text.system_color, strlen(text.system_color)) : "Canvas";
  if (!pair) {
    pair = "Canvas";
  }
  if (!gmark_css_forced_system_color(&style->cc->env, us.scheme, pair, strlen(pair), out->rgba)) {
    return GMARK_CSS_OK;
  }
  out->forced = true;
  out->system_color = pair;
  out->rgba[3] = 1.0;
  return GMARK_CSS_OK;
}
