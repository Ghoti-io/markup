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
 * Computing a value by its types (css_computed.h, "by-type"): a walk over a typed value that rewrites what Values 4 says a computed value is
 * different from its specified one, and shares the rest.
 *
 * - a length is absolute (px): a font-relative length against the font-size of the element (the parent's for `font-size` itself), a viewport
 *   length against the environment, a container length by its callback; an angle is in `deg`, a time in `s`, a frequency in `Hz`, a resolution in
 *   `dppx`; a percentage is kept;
 * - a math function is rebuilt with its relative lengths made px and simplified again; when the whole is one number or one quantity it is
 *   that value, clamped to the range of its slot, and a calculation that still has a percentage in it stays a calculation;
 * - `light-dark()` is resolved, a color the library cannot compute without conversion goes to the environment's callback or stays flagged;
 * - a relative URL is resolved against the base URL (RFC 3986); a reference to the document itself (`url(#id)`) stays;
 * - lists, functions and blocks are rewritten item by item.
 *
 * Nothing recurses: the walk has an explicit stack of frames, and the rebuild of a calculation another. A value that no rule changes is not copied:
 * the result is the source set itself (retained), and a value that is changed is a new set that keeps the source alive and points into it for
 * every subtree it did not change.
 */

#include <stddef.h>
#include <string.h>

#include <ghoti.io/math/math.h>

#include "css_color_compute.h"
#include "css_color_internal.h"
#include "css_compute_internal.h"
#include "css_exact.h"
#include "css_substitute_internal.h"

typedef struct {
  const GMARK_CSS_Value * src;  ///< The node being walked.
  size_t i;                     ///< The next child to walk.
  GMARK_CSS_Value * kids;       ///< The new children, once one has changed (in the new set's arena).
  bool changed;
} cv_frame;

typedef struct {
  css_state * st;
  css_vb vb;
  const GMARK_CSS_Value_Set * srcset;
  GMARK_CSS_Property_Id property;
  const GMARK_CSS_Compiled * compiled;
  bool compiled_tried;
  size_t max_list;
  bool numbers_px;                ///< A number is a length in px (CV_NUMBERS_TO_PX).
  bool math_numbers_only;         ///< Only a calculation of numbers or percentages is computed (CV_MATH_NUMBERS_ONLY): a specified value that is otherwise kept.
  bool reject_range;              ///< A result outside the range of its slot makes the value invalid at computed-value time instead of being clamped (CV_REJECT_RANGE).
} cv_walk;

/* ---- helpers ------------------------------------------------------------------------------------------- */

static bool slot_is_integer(cv_walk * w, const GMARK_CSS_Value * v) {
  if (!w->compiled_tried) {
    w->compiled_tried = true;
    GMARK_CSS_Grammar_State gs;
    if (w->property) {
      css_registry_property_compiled(w->st->cc->registry, w->property, &gs, &w->compiled, NULL);
    }
  }
  if (!w->compiled) {
    return false;
  }
  size_t len = 0;
  const char * text = gmark_css_compiled_slot_text(w->compiled, v->slot, &len);
  return text && len >= 8 && memcmp(text, "<integer", 8) == 0;
}

static double clamp_range(double v, double lo, double hi) {
  return gmark_css_math_clamp(v, lo, hi);
}

/// Whether `v` is inside the range of the slot `src` (inside one of its ranges when it has several).
static bool outside_ok(const GMARK_CSS_Value * src, double v) {
  if (v != v) {
    return false;
  }
  if (src->range_set && src->range_set_count) {
    for (size_t i = 0; i < src->range_set_count; i++) {
      if (v >= src->range_set[2 * i] && v <= src->range_set[2 * i + 1]) {
        return true;
      }
    }
    return false;
  }
  return v >= src->range_lo && v <= src->range_hi;
}

bool css_cv_length_px(css_state * st, const GMARK_CSS_Value * v, double * px) {
  if (!v) {
    return false;
  }
  if (v->kind == GMARK_CSS_VAL_ZERO) {
    *px = 0.0;
    return true;
  }
  if (v->kind != GMARK_CSS_VAL_DIMENSION || gmark_css_unit_type(v->unit) != GMARK_CSS_UNIT_TYPE_LENGTH) {
    return false;
  }
  if (gmark_css_unit_is_absolute(v->unit)) {
    return gmark_css_unit_to_canonical(v->unit, v->number, px);
  }
  double num = 0.0, den = 1.0;
  if (!css_st_unit_ratio(st, v->unit, &num, &den)) {
    return false;
  }
  /* the length is `number * num / den` rounded once: a viewport or container unit is a hundredth of a size, and a hundredth is not a double; a number a calculation
     folded (`10em / 3`) is the sum of two doubles, which is what is multiplied */
  if (v->number_lo != 0.0 && v->number != 0.0 && css_exact_ok3(v->number, num, den)) {
    *px = css_dd_value(css_dd_div(css_dd_mul_d(((css_dd){v->number, v->number_lo}), num), css_dd_from(den)));
    return true;
  }
  *px = den == 1.0 ? v->number * num : css_exact_mul_div(v->number, num, den);
  return true;
}

bool gmark_css_percentage_resolve(const GMARK_CSS_Value * value, double basis, double * px) {
  if (!value || !px || value->kind != GMARK_CSS_VAL_PERCENTAGE) {
    return false;
  }
  if (value->number_lo != 0.0 && value->number != 0.0 && basis != 0.0 && css_exact_ok3(value->number, basis, 100.0)) {
    *px = css_dd_value(css_dd_div(css_dd_mul_d(((css_dd){value->number, value->number_lo}), basis), css_dd_from(100.0)));
    return true;
  }
  *px = css_exact_mul_div(value->number, basis, 100.0);
  return true;
}

/* ---- the leaves ------------------------------------------------------------------------------------------ */

static GMARK_CSS_Status leaf_dimension(cv_walk * w, const GMARK_CSS_Value * src, GMARK_CSS_Value * out, bool * changed) {
  const GMARK_CSS_Unit_Type type = gmark_css_unit_type(src->unit);
  GMARK_CSS_Unit target = GMARK_CSS_UNIT_NONE;
  double number = src->number;
  switch (type) {
  case GMARK_CSS_UNIT_TYPE_LENGTH:
    target = GMARK_CSS_UNIT_PX;
    if (src->unit == GMARK_CSS_UNIT_PX) {
      return GMARK_CSS_OK;
    }
    if (!css_cv_length_px(w->st, src, &number)) {
      return w->st->status != GMARK_CSS_OK ? w->st->status : css_st_fail(w->st, GMARK_CSS_E_INTERNAL, NULL, "a length has no pixel size");
    }
    break;
  case GMARK_CSS_UNIT_TYPE_ANGLE: target = GMARK_CSS_UNIT_DEG; break;
  case GMARK_CSS_UNIT_TYPE_TIME: target = GMARK_CSS_UNIT_S; break;
  case GMARK_CSS_UNIT_TYPE_FREQUENCY: target = GMARK_CSS_UNIT_HZ; break;
  case GMARK_CSS_UNIT_TYPE_RESOLUTION: target = GMARK_CSS_UNIT_DPPX; break;
  default:
    return GMARK_CSS_OK; /* a flex value and an unknown unit stay */
  }
  if (src->unit == target) {
    return GMARK_CSS_OK;
  }
  if (type != GMARK_CSS_UNIT_TYPE_LENGTH && !gmark_css_unit_to_canonical(src->unit, src->number, &number)) {
    return GMARK_CSS_OK;
  }
  *out = *src;
  out->number = number;
  out->unit = target;
  *changed = true;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status leaf_url(cv_walk * w, const GMARK_CSS_Value * src, GMARK_CSS_Value * out, bool * changed) {
  const GMARK_CSS_Environment * env = w->st->env;
  if (!env->base_url || !src->text.data || src->text.length == 0) {
    return GMARK_CSS_OK;
  }
  const size_t bl = strlen(env->base_url);
  if (env->resolve_url) {
    GMARK_CSS_String r = {NULL, 0};
    if (env->resolve_url(env->user, env->base_url, bl, src->text.data, src->text.length, &r) && r.data) {
      *out = *src;
      out->text.data = css_vb_str(&w->vb, r.data, r.length);
      out->text.length = out->text.data ? r.length : 0;
      *changed = true;
      return w->vb.status;
    }
    return GMARK_CSS_OK;
  }
  char * resolved = NULL;
  size_t rl = 0;
  const int rc = css_resolve_url(&w->st->cc->alloc, env->base_url, bl, src->text.data, src->text.length, &resolved, &rl);
  if (rc < 0) {
    return css_st_fail(w->st, GMARK_CSS_E_OOM, NULL, NULL);
  }
  if (rc == 0) {
    return GMARK_CSS_OK;
  }
  *out = *src;
  out->text.data = css_vb_str(&w->vb, resolved, rl);
  out->text.length = out->text.data ? rl : 0;
  GMARK_Allocator a = w->st->cc->alloc;
  gmark_allocator_free(&a, resolved);
  *changed = true;
  return w->vb.status;
}

/// Serialize a color into the arena (its declared form).
static GMARK_CSS_Status color_text(cv_walk * w, const GMARK_CSS_Color * c, GMARK_CSS_String * out) {
  char * buf = NULL;
  size_t len = 0;
  GMARK_CSS_Status st = css_color_serialize_to(c, &w->st->cc->alloc, (size_t)1 << 20, &buf, &len);
  if (st != GMARK_CSS_OK) {
    return css_st_fail(w->st, st, NULL, NULL);
  }
  out->data = css_vb_str(&w->vb, buf, len);
  out->length = out->data ? len : 0;
  GMARK_Allocator a = w->st->cc->alloc;
  gmark_allocator_free(&a, buf);
  return w->vb.status;
}

/// Replace the color by the one a text (a computed color's) reads as: parsed as the `color` property is, so that it is a fixed point of the declared form.
static GMARK_CSS_Status color_text(cv_walk * w, const GMARK_CSS_Color * c, GMARK_CSS_String * out);

static GMARK_CSS_Status color_from_text(cv_walk * w, const GMARK_CSS_Value * src, const char * text, size_t t, const css_cs * exact, GMARK_CSS_Value * out,
    bool * changed, bool * made) {
  css_state * st = w->st;
  *made = false;
  GMARK_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  po.allocator = &st->cc->alloc;
  GMARK_CSS_Property_Value pv;
  memset(&pv, 0, sizeof pv);
  const GMARK_CSS_Property_Id color_id = st->cc->pid[CSS_P_COLOR];
  GMARK_CSS_Status ps = color_id ? gmark_css_parse_property_text(st->cc->registry, st->cc->meta[color_id - 1].name,
      st->cc->meta[color_id - 1].name_length, text, t, &po, &pv) : GMARK_CSS_E_UNSUPPORTED;
  if (ps == GMARK_CSS_OK && pv.outcome == GMARK_CSS_PROP_RESULT_VALID && gmark_css_value_set_root(pv.set)) {
    const GMARK_CSS_Value * pr = gmark_css_value_set_root(pv.set);
    *out = *src;
    out->color = pr->color;
    out->text = pr->text;
    out->flags &= ~(uint32_t)GMARK_CSS_VFLAG_COLOR_UNRESOLVED;
    if (exact && pr->color->kind == GMARK_CSS_COLOR_FUNCTION && pr->color->function != GMARK_CSS_COLOR_FN_RGB &&
        pr->color->function != GMARK_CSS_COLOR_FN_HSL && pr->color->function != GMARK_CSS_COLOR_FN_HWB && pr->color->component_count == 3) {
      /* Reading the text clamped what a literal is clamped to (the lightness of lab() to 0 to 100, a hue to 0 up to 360). The color computed here is the converted or mixed one, which Color 4, 13
         says is "interpolated as-is": its channels are put back into the object, which is the one made a moment ago for this value and is shared with nobody. */
      GMARK_CSS_Color * mine = (GMARK_CSS_Color *)pr->color;
      for (size_t k = 0; k < 3; k++) {
        if (mine->components[k].kind == GMARK_CSS_COMP_NUMBER && !exact->none[k] && exact->c[k] - exact->c[k] == 0.0) {
          mine->components[k].value = exact->c[k];
        }
      }
      const GMARK_CSS_Status ts = color_text(w, mine, &out->text);
      if (ts != GMARK_CSS_OK) {
        gmark_css_property_value_free(&pv);
        return ts;
      }
    }
    if (!css_vb_dep(&w->vb, pv.set)) {
      gmark_css_property_value_free(&pv);
      return w->vb.status;
    }
    gmark_css_property_value_free(&pv);
    *changed = true;
    *made = true;
    return GMARK_CSS_OK;
  }
  gmark_css_property_value_free(&pv);
  return ps == GMARK_CSS_E_OOM ? css_st_fail(st, ps, NULL, NULL) : GMARK_CSS_OK;
}

/// Whether a color has to be computed here: `color-mix()`, `contrast-color()`, `alpha()`, a relative color, and a function whose channels are calculations of the environment.
static bool color_needs_compute(const GMARK_CSS_Color * c) {
  return c->kind == GMARK_CSS_COLOR_MIX || c->kind == GMARK_CSS_COLOR_CONTRAST || c->kind == GMARK_CSS_COLOR_ALPHA ||
      (c->kind == GMARK_CSS_COLOR_FUNCTION && (c->has_unresolved || c->origin != NULL));
}

/// A unit of a channel's calculation: a container unit the environment cannot give leaves the color as written (it is never guessed). A font-relative one always has a value.
static bool color_unit_cb(void * user, GMARK_CSS_Unit unit, double * canonical) {
  css_state * st = user;
  switch (unit) {
  case GMARK_CSS_UNIT_CQW: case GMARK_CSS_UNIT_CQH: case GMARK_CSS_UNIT_CQI: case GMARK_CSS_UNIT_CQB: case GMARK_CSS_UNIT_CQMIN: case GMARK_CSS_UNIT_CQMAX:
    if (!css_st_cq_available(st)) {
      return false;
    }
    break;
  default:
    break;
  }
  return css_st_unit_px(st, unit, canonical);
}

/// `sibling-index()` and `sibling-count()` in a channel's calculation: the element tree's answer. A tree that cannot answer fails the computation naming the callback, as it does
/// in every other property (css_st_sibling() records the failure in the state, which is the computation's status).
static bool color_tree_cb(void * user, bool index, double * value) {
  return css_st_sibling(user, index, value) == GMARK_CSS_OK;
}

/// A color only the caller can resolve (a system color, `device-cmyk()`, a custom color space): its callback's answer.
/// Whether the environment asks for the default light palette of the system colors (the field is appended: an environment of a caller built before it has no such field).
static bool env_system_palette(const GMARK_CSS_Environment * env) {
  return env && env->size >= offsetof(GMARK_CSS_Environment, system_color_palette) + sizeof env->system_color_palette && env->system_color_palette;
}

/// A system color the document sets (the `link`, `vlink` and `alink` of an HTML `body`), else the caller's answer.
static bool resolve_for(css_state * st, const GMARK_CSS_Color * c, GMARK_CSS_Color_Scheme scheme, double rgba[4]) {
  const GMARK_CSS_Forced_Colors forced = css_env_forced_colors(st->env);
  if ((forced == GMARK_CSS_FORCED_COLORS_LIGHT || forced == GMARK_CSS_FORCED_COLORS_DARK) && c->kind == GMARK_CSS_COLOR_KEYWORD &&
      (c->keyword == GMARK_CSS_COLOR_KW_SYSTEM || c->keyword == GMARK_CSS_COLOR_KW_DEPRECATED)) {
    /* an emulated forced colors theme: its palette is the one the system colors have, "the user agent should bypass the above operating system color themes" (Color Adjust 1), and a
       document's own link colors are author colors that forced colors mode overrides */
    int rgb[3];
    if (css_color_forced_default(c->name.data, c->name.length, forced == GMARK_CSS_FORCED_COLORS_DARK, rgb)) {
      for (int k = 0; k < 3; k++) {
        rgba[k] = rgb[k];
      }
      rgba[3] = 1.0;
      return true;
    }
  }
  if (c->kind == GMARK_CSS_COLOR_KEYWORD && (c->keyword == GMARK_CSS_COLOR_KW_SYSTEM || c->keyword == GMARK_CSS_COLOR_KW_DEPRECATED) &&
      css_html_link_color(&st->cc->link_colors, c->name.data, c->name.length, rgba)) {
    return true;
  }
  return st->env->resolve_color && st->env->resolve_color(st->env->user, c, scheme, rgba);
}

static bool color_resolve_cb(void * user, const GMARK_CSS_Color * c, double rgba[4]) {
  css_state * st = user;
  return resolve_for(st, c, css_st_used_scheme(st), rgba);
}

void css_st_color_environment(css_state * st, css_color_ctx * cx) {
  cx->scheme = css_st_used_scheme(st);
  cx->resolve = color_resolve_cb;
  cx->system_palette = env_system_palette(st->env);
  cx->user = st;
}

/// The used value of the element's `color` (the parent's while `color` itself is computed: "the resolved inherited value"), for `currentcolor`.
static GMARK_CSS_Status current_color(css_state * st, css_color_ctx * base, bool * have) {
  *have = false;
  const GMARK_CSS_Property_Id id = st->cc->pid[CSS_P_COLOR];
  if (!id) {
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Value * root = NULL;
  if (st->current == id) {
    root = gmark_css_value_set_root(css_st_parent_used_color(st));
  }
  else {
    bool cycle = false;
    const GMARK_CSS_Status s = css_st_ensure(st, id, &cycle);
    if (s != GMARK_CSS_OK) {
      return s;
    }
    root = cycle || !css_st_is_done(st, id) ? NULL : css_st_used_color_root(st);
  }
  if (!root || root->kind != GMARK_CSS_VAL_COLOR || !root->color || (root->flags & GMARK_CSS_VFLAG_COLOR_UNRESOLVED)) {
    return GMARK_CSS_OK;
  }
  css_color_ctx inner = *base;
  inner.has_current = false;
  bool done = false;
  css_cc_value v;
  const GMARK_CSS_Status s = css_color_compute(&inner, root->color, &v, &done);
  if (s == GMARK_CSS_OK && done) {
    base->current = v;
    *have = true;
  }
  return s;
}

static GMARK_CSS_Status leaf_color(cv_walk * w, const GMARK_CSS_Value * src, GMARK_CSS_Value * out, bool * changed) {
  css_state * st = w->st;
  const GMARK_CSS_Color * c = src->color;
  if (!c) {
    return GMARK_CSS_OK;
  }
  bool resolved_light_dark = false;
  size_t guard = 0;
  /* light-dark() takes the element's color scheme (Color Adjust 1, 2.4: "The element color scheme affects ... the value of the light-dark() function") */
  const GMARK_CSS_Color_Scheme scheme = css_st_used_scheme(st);
  while (c->kind == GMARK_CSS_COLOR_LIGHT_DARK && c->item_count == 2 && c->items[0] && c->items[1]) {
    c = c->items[scheme == GMARK_CSS_SCHEME_DARK ? 1 : 0];
    resolved_light_dark = true;
    if (++guard > 100000) {
      break;
    }
  }
  if (color_needs_compute(c) && !(src->flags & GMARK_CSS_VFLAG_COLOR_UNRESOLVED && !resolved_light_dark && c == src->color)) {
    /* Color 5, 10.1 and 10.2: the computed value is the mixed or the relative color, in the space the served text names (css_color_compute.h) */
    css_color_ctx cx;
    memset(&cx, 0, sizeof cx);
    cx.alloc = &st->cc->alloc;
    cx.scheme = scheme;
    cx.unit_size = color_unit_cb;
    cx.resolve = color_resolve_cb;
    cx.system_palette = env_system_palette(st->env);
    cx.tree_count = color_tree_cb;
    cx.user = st;
    cx.current_anywhere = st->in_registered || st->current == st->cc->pid[CSS_P_COLOR];   /* Color 4, 15.5: in `color` it is "the resolved inherited value" */
    GMARK_CSS_Status cs = current_color(st, &cx, &cx.has_current);
    if (cs != GMARK_CSS_OK) {
      return cs;
    }
    css_cc_value v;
    bool done = false;
    cs = css_color_compute(&cx, c, &v, &done);
    if (cs != GMARK_CSS_OK) {
      return css_st_fail(st, cs, NULL, NULL);
    }
    if (done) {
      char text[CSS_CC_TEXT_MAX + 1];
      css_cs written;
      const size_t n = css_color_value_text(&v, text, &written);
      bool made = false;
      cs = color_from_text(w, src, text, n, v.legacy ? NULL : &written, out, changed, &made);
      if (cs != GMARK_CSS_OK || made) {
        return cs;
      }
    }
    else if (c->kind == GMARK_CSS_COLOR_FUNCTION && c->origin) {
      /* a relative color that stays a function (its origin has a `currentcolor` that is the element's, Color 5, 10.2) keeps what the environment already says: the scheme's side of every
         `light-dark()` of the origin, and a calculation that needs nothing of the origin as the number it is */
      char * resolved = NULL;
      size_t rn = 0;
      char * plain = NULL;
      size_t pn = 0;
      cs = css_color_resolved_text(&cx, c, &resolved, &rn);
      if (cs == GMARK_CSS_OK) {
        cs = css_color_serialize_to(c, &st->cc->alloc, (size_t)64 << 20, &plain, &pn);
      }
      bool made = false;
      if (cs == GMARK_CSS_OK && (rn != pn || memcmp(resolved, plain, rn) != 0)) {
        cs = color_from_text(w, src, resolved, rn, NULL, out, changed, &made);
        if (cs == GMARK_CSS_OK && made) {
          out->flags |= GMARK_CSS_VFLAG_COLOR_UNRESOLVED;
        }
      }
      gmark_allocator_free(&st->cc->alloc, resolved);
      gmark_allocator_free(&st->cc->alloc, plain);
      if (cs != GMARK_CSS_OK || made) {
        return cs == GMARK_CSS_E_OOM ? css_st_fail(st, cs, NULL, NULL) : cs;
      }
    }
  }
  const bool needs = c->kind == GMARK_CSS_COLOR_MIX || c->kind == GMARK_CSS_COLOR_CONTRAST || c->kind == GMARK_CSS_COLOR_ALPHA ||
      c->kind == GMARK_CSS_COLOR_DEVICE_CMYK || (c->kind == GMARK_CSS_COLOR_KEYWORD && (c->keyword == GMARK_CSS_COLOR_KW_SYSTEM || c->keyword == GMARK_CSS_COLOR_KW_DEPRECATED)) ||
      (c->kind == GMARK_CSS_COLOR_FUNCTION && (c->has_unresolved || c->origin != NULL));
  /* what only the caller can resolve is the caller's (system colors, device-cmyk(), a custom space); the rest of what needs computing and could not be stays as written */
  const bool callers = c->kind == GMARK_CSS_COLOR_DEVICE_CMYK || (c->kind == GMARK_CSS_COLOR_KEYWORD && (c->keyword == GMARK_CSS_COLOR_KW_SYSTEM || c->keyword == GMARK_CSS_COLOR_KW_DEPRECATED)) ||
      (c->kind == GMARK_CSS_COLOR_FUNCTION && c->function == GMARK_CSS_COLOR_FN_COLOR && c->space == GMARK_CSS_SPACE_CUSTOM);
  if (callers) {
    double rgba[4];
    if (resolve_for(st, c, scheme, rgba)) {
      for (int k = 0; k < 4; k++) {
        if (!(rgba[k] - rgba[k] == 0.0)) {
          return css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, "resolve_color", "the resolve_color callback gave a component that is not a finite number");
        }
      }
      for (int k = 0; k < 3; k++) {
        rgba[k] = rgba[k] < 0.0 ? 0.0 : rgba[k] > 255.0 ? 255.0 : rgba[k];   /* the documented range: 0 to 255 */
      }
      rgba[3] = rgba[3] < 0.0 ? 0.0 : rgba[3] > 1.0 ? 1.0 : rgba[3];
      char num[4][336];
      size_t nl[4];
      for (int k = 0; k < 4; k++) {
        nl[k] = css_cssom_number(rgba[k], false, num[k]);
      }
      char text[1400];
      size_t t = 0;
      memcpy(text + t, "rgb(", 4);
      t += 4;
      for (int k = 0; k < 4; k++) {
        if (k == 3) {
          memcpy(text + t, " / ", 3);
          t += 3;
        }
        else if (k > 0) {
          text[t++] = ' ';
        }
        memcpy(text + t, num[k], nl[k]);
        t += nl[k];
      }
      text[t++] = ')';
      bool made = false;
      const GMARK_CSS_Status ps = color_from_text(w, src, text, t, NULL, out, changed, &made);
      if (ps != GMARK_CSS_OK || made) {
        return ps;
      }
    }
  }
  if (c->kind == GMARK_CSS_COLOR_KEYWORD && (c->keyword == GMARK_CSS_COLOR_KW_NAMED || c->keyword == GMARK_CSS_COLOR_KW_TRANSPARENT || c->keyword == GMARK_CSS_COLOR_KW_SYSTEM ||
                                           c->keyword == GMARK_CSS_COLOR_KW_DEPRECATED) && !(src->flags & GMARK_CSS_VFLAG_COLOR_UNRESOLVED)) {
    /* Color 4, 4.1 "The computed and used value is the corresponding sRGB color", and for `transparent` "a fully transparent black": a name computes to the color it names, written as the
       legacy sRGB color CSSOM serializes (`rgb(255, 0, 0)`, `rgba(0, 0, 0, 0)`). Typed OM reifies a <named-color> or `transparent` as a CSSRGB ("reify a color value", step 9), so the computed layer
       has no reason to keep the declared keyword. `currentcolor` computes to itself. A system color is the caller's (the callback above); with none, or when it declines, it is the color of the
       default light palette (css_color_system_default()). */
    char text[64];
    size_t t = 0;
    int palette[3];
    const bool system = c->keyword == GMARK_CSS_COLOR_KW_SYSTEM || c->keyword == GMARK_CSS_COLOR_KW_DEPRECATED;
    if (system && (!env_system_palette(st->env) || !css_color_system_default(c->name.data, c->name.length, css_st_used_scheme(st) == GMARK_CSS_SCHEME_DARK, palette))) {
      goto no_srgb_color;
    }
    if (c->keyword == GMARK_CSS_COLOR_KW_TRANSPARENT || (!system && c->component_count != 3)) {
      memcpy(text, "rgba(0, 0, 0, 0)", 16);
      t = 16;
    }
    else {
      int channel[3];
      for (int k = 0; k < 3; k++) {
        const double v = system ? (double)palette[k] : c->components[k].value;
        channel[k] = v < 0.0 ? 0 : v > 255.0 ? 255 : (int)(v + 0.5);
      }
      memcpy(text, "rgb(", 4);
      t = 4;
      for (int k = 0; k < 3; k++) {
        if (k > 0) {
          text[t++] = ',';
          text[t++] = ' ';
        }
        if (channel[k] >= 100) {
          text[t++] = (char)('0' + channel[k] / 100);
        }
        if (channel[k] >= 10) {
          text[t++] = (char)('0' + channel[k] / 10 % 10);
        }
        text[t++] = (char)('0' + channel[k] % 10);
      }
      text[t++] = ')';
    }
    bool made = false;
    const GMARK_CSS_Status ns = color_from_text(w, src, text, t, NULL, out, changed, &made);
    if (ns != GMARK_CSS_OK || made) {
      return ns;
    }
  }
no_srgb_color:
  if (!resolved_light_dark && !needs) {
    return GMARK_CSS_OK;
  }
  if (!resolved_light_dark && (src->flags & GMARK_CSS_VFLAG_COLOR_UNRESOLVED)) {
    return GMARK_CSS_OK;
  }
  *out = *src;
  out->color = c;
  if (resolved_light_dark) {
    GMARK_CSS_Status ts = color_text(w, c, &out->text);
    if (ts != GMARK_CSS_OK) {
      return ts;
    }
  }
  if (needs) {
    out->flags |= GMARK_CSS_VFLAG_COLOR_UNRESOLVED;
  }
  *changed = true;
  return GMARK_CSS_OK;
}

/* ---- calculations ---------------------------------------------------------------------------------------- */

typedef struct {
  const GMARK_CSS_Math_Node * n;
  size_t i;
  size_t base;
} mframe;

typedef struct {
  mbuilder mb;
  const GMARK_CSS_Math_Node ** res;
  size_t nres, capres;
  mframe * frames;
  size_t nframes, capframes;
  bool has_symbols;
  bool oom;
} mrebuild;

static bool mr_push_result(mrebuild * r, GMARK_Allocator * a, const GMARK_CSS_Math_Node * n) {
  if (r->nres == r->capres) {
    const size_t cap = r->capres ? r->capres * 2 : 32;
    if (cap > SIZE_MAX / sizeof *r->res) {
      r->oom = true;
      return false;
    }
    const GMARK_CSS_Math_Node ** grown = gmark_allocator_realloc(a, (void *)r->res, cap * sizeof *r->res);
    if (!grown) {
      r->oom = true;
      return false;
    }
    r->res = grown;
    r->capres = cap;
  }
  r->res[r->nres++] = n;
  return true;
}

static bool mr_push_frame(mrebuild * r, GMARK_Allocator * a, const GMARK_CSS_Math_Node * n) {
  if (r->nframes == r->capframes) {
    const size_t cap = r->capframes ? r->capframes * 2 : 32;
    if (cap > SIZE_MAX / sizeof *r->frames) {
      r->oom = true;
      return false;
    }
    mframe * grown = gmark_allocator_realloc(a, r->frames, cap * sizeof *r->frames);
    if (!grown) {
      r->oom = true;
      return false;
    }
    r->frames = grown;
    r->capframes = cap;
  }
  r->frames[r->nframes].n = n;
  r->frames[r->nframes].i = 0;
  r->frames[r->nframes].base = r->nres;
  r->nframes++;
  return true;
}

/// "If its <anchor-side> specifies a physical keyword, it's specified in an inset property applicable to that axis. (For example, anchor()/left can only be used in 'left', 'right', or a
/// logical inset property in the horizontal axis.)": a function that is not is unresolvable, whatever the tree holds. `side` is the side the function names (NULL for `anchor-size()` and for a
/// percentage); one that is not physical (`start`, `inside` ...) is of the property's own axis and is never in the wrong one.
static bool anchor_side_in_the_wrong_axis(css_state * st, GMARK_CSS_Property_Id property, const char * side, size_t n) {
  if (!side) {
    return false;
  }
  static const struct {
    const char * name;
    int kind;   /* 0 vertical, 1 horizontal, 2 the block axis, 3 the inline axis */
  } axes[] = {{"top", 0}, {"bottom", 0}, {"left", 1}, {"right", 1}, {"inset-block-start", 2}, {"inset-block-end", 2}, {"inset-inline-start", 3}, {"inset-inline-end", 3}};
  int want = -1;
  for (size_t k = 0; k < 4; k++) {
    if (n == strlen(axes[k].name) && memcmp(side, axes[k].name, n) == 0) {
      want = axes[k].kind;
    }
  }
  if (want < 0) {
    return false;
  }
  GMARK_CSS_Property_Info info;
  if (!gmark_css_registry_property_info(st->cc->registry, property, &info)) {
    return false;
  }
  for (size_t k = 0; k < sizeof axes / sizeof *axes; k++) {
    if (info.name_length != strlen(axes[k].name) || memcmp(info.name, axes[k].name, info.name_length) != 0) {
      continue;
    }
    const GMARK_CSS_Axis has = axes[k].kind < 2 ? (axes[k].kind == 0 ? GMARK_CSS_AXIS_VERTICAL : GMARK_CSS_AXIS_HORIZONTAL)
                                                : gmark_css_flow_axis(&st->style->flow, axes[k].kind == 3);
    return has != (want == 0 ? GMARK_CSS_AXIS_VERTICAL : GMARK_CSS_AXIS_HORIZONTAL);
  }
  return false;
}

/// The word of a physical side, as anchor_side_in_the_wrong_axis() reads it; NULL for any other side.
static const char * physical_side_word(GMARK_CSS_Anchor_Side side) {
  return side == GMARK_CSS_ANCHOR_SIDE_TOP ? "top" : side == GMARK_CSS_ANCHOR_SIDE_BOTTOM ? "bottom" : side == GMARK_CSS_ANCHOR_SIDE_LEFT ? "left" :
         side == GMARK_CSS_ANCHOR_SIDE_RIGHT ? "right" : NULL;
}

/// Anchor Positioning 1, "Resolution of anchor()" and "Resolution of anchor-size()": "An anchor() function is a resolvable anchor function only if all the following conditions are true: It's
/// applied to an absolutely positioned box ... There is a target anchor element for the box it's used on, and the <anchor-name> value specified in the function. If any of these conditions
/// are false, the anchor() function computes to its specified fallback value. If no fallback value is specified, it makes the declaration referencing it invalid at computed-value time."
/// Three of the conditions are facts of the computed style of the box and are decided here: the box is absolutely positioned when its `position` is `absolute` or `fixed`; a physical side
/// is in an inset property of its own axis (anchor_side_in_the_wrong_axis()); and a function with no
/// <anchor-name> is for the default anchor element ("If |anchor spec| was not passed, return the default anchor element if it exists, otherwise return nothing"), which 'position-anchor' gives:
/// `none` is no anchor, and `normal` "behaves as none" when 'position-area' is `none`. Whether an anchor that a name, `auto` or `match-parent` gives exists and is acceptable is a fact of the
/// tree and of the boxes, which is the layout's: a function that may resolve there is left as it is. The properties are read only when they are computed (tools/css/compute_order.tsv puts them
/// ahead of every property an anchor function is valid in).
static bool anchor_unresolvable(css_state * st, GMARK_CSS_Property_Id property, bool is_anchor, bool named, const char * side, size_t side_len) {
  const GMARK_CSS_Registry * reg = st->cc->registry;
  const GMARK_CSS_Property_Id position = gmark_css_registry_find_property(reg, "position", 8);
  if (!position || !st->done[position - 1]) {
    return false;
  }
  const GMARK_CSS_Value * pv = gmark_css_value_set_root(st->style->vals[position - 1]);
  if (!css_val_is_keyword(pv, "absolute") && !css_val_is_keyword(pv, "fixed")) {
    return true;
  }
  if (is_anchor && anchor_side_in_the_wrong_axis(st, property, side, side_len)) {
    return true;
  }
  if (named) {
    return false;
  }
  const GMARK_CSS_Property_Id anchor = gmark_css_registry_find_property(reg, "position-anchor", 15);
  const GMARK_CSS_Property_Id area = gmark_css_registry_find_property(reg, "position-area", 13);
  if (!anchor || !area || !st->done[anchor - 1] || !st->done[area - 1]) {
    return false;
  }
  const GMARK_CSS_Value * av = gmark_css_value_set_root(st->style->vals[anchor - 1]);
  if (css_val_is_keyword(av, "none")) {
    return true;
  }
  return css_val_is_keyword(av, "normal") && css_val_is_keyword(gmark_css_value_set_root(st->style->vals[area - 1]), "none");
}

/// A leaf the rebuild just made, with the remainder of the leaf it stands for (GMARK_CSS_Math_Node::value_lo); the node is not shared yet.
static const GMARK_CSS_Math_Node * mr_with_lo(const GMARK_CSS_Math_Node * n, double lo) {
  if (n && lo != 0.0) {
    ((GMARK_CSS_Math_Node *)n)->value_lo = lo;
  }
  return n;
}

static const GMARK_CSS_Math_Node * mr_tree(cv_walk * w, mrebuild * r, const GMARK_CSS_Math_Node * root);

/// The text of a node as it is written inside an anchor function: a quantity or an anchor function alone, a calculation in its calc().
static GMARK_CSS_Status mr_node_text(const GMARK_CSS_Math_Node * n, const GMARK_Allocator * alloc, char ** text, size_t * len) {
  GMARK_CSS_Math m;
  memset(&m, 0, sizeof m);
  m.root = n;
  m.type = n->type;
  m.category = css_math_type_category(&n->type);
  return css_math_is_numeric(n) || n->op == GMARK_CSS_MATH_UNRESOLVED ? css_math_serialize_bare_to(&m, alloc, (size_t)1 << 24, text, len)
                                                                    : css_math_serialize_to(&m, alloc, (size_t)1 << 24, text, len);
}

/// An anchor function that stays for the layout, made again with what of it is computed: the fallback (`fallback`, the rebuilt operand, NULL when it has none) and the percentage of its side,
/// with their lengths absolute as every computed length is.
static const GMARK_CSS_Math_Node * mr_anchor(cv_walk * w, mrebuild * r, const GMARK_CSS_Math_Node * n, const GMARK_CSS_Math_Node * fallback) {
  static const char * const sides[] = {"inside", "outside", "top", "left", "right", "bottom", "start", "end", "self-start", "self-end", "center"};
  static const char * const sizes[] = {"width", "height", "block", "inline", "self-block", "self-inline"};
  const GMARK_Allocator * alloc = &w->st->cc->alloc;
  GMARK_CSS_Anchor_Function parts = *n->anchor;
  const char * word = NULL;
  char * side_text = NULL, * fallback_text = NULL;
  size_t word_len = 0, fallback_len = 0, side_len = 0;
  GMARK_CSS_Status status = GMARK_CSS_OK;
  if (parts.side_calculation) {
    const bool saw = r->mb.saw_percent; /* a percentage of the side is none of the property's */
    const GMARK_CSS_Math_Node * side = mr_tree(w, r, parts.side_calculation);
    r->mb.saw_percent = saw;
    if (!side) {
      return NULL;
    }
    parts.side_calculation = side;
    parts.side_percentage = side->op == GMARK_CSS_MATH_PERCENT ? side->value : gmath_nan("");
    status = mr_node_text(side, alloc, &side_text, &side_len);
    word = side_text;
    word_len = side_len;
  }
  else if (parts.side >= GMARK_CSS_ANCHOR_SIDE_INSIDE) {
    word = sides[parts.side - GMARK_CSS_ANCHOR_SIDE_INSIDE];
    word_len = strlen(word);
  }
  else if (parts.size != GMARK_CSS_ANCHOR_SIZE_OMITTED) {
    word = sizes[parts.size - GMARK_CSS_ANCHOR_SIZE_WIDTH];
    word_len = strlen(word);
  }
  if (status == GMARK_CSS_OK && fallback) {
    status = mr_node_text(fallback, alloc, &fallback_text, &fallback_len);
  }
  const GMARK_CSS_Math_Node * made = NULL;
  if (status == GMARK_CSS_OK) {
    made = mk_anchor(&r->mb, &parts, parts.name.data, parts.name.length, word, word_len, fallback_text, fallback_len, fallback);
  }
  else {
    css_st_fail(w->st, status, NULL, NULL);
  }
  gmark_allocator_free(alloc, side_text);
  gmark_allocator_free(alloc, fallback_text);
  return made;
}

/// One node of the calculation with its operands (already rebuilt) made again.
static const GMARK_CSS_Math_Node * mr_node(cv_walk * w, mrebuild * r, const GMARK_CSS_Math_Node * n, const GMARK_CSS_Math_Node * const * args) {
  mbuilder * mb = &r->mb;
  switch (n->op) {
  case GMARK_CSS_MATH_NUMBER:
    return mr_with_lo(mk_number(mb, n->value), n->value_lo);
  case GMARK_CSS_MATH_PERCENT:
    mb->saw_percent = true;
    return mr_with_lo(mk_percent(mb, n->value), n->value_lo);
  case GMARK_CSS_MATH_DIMENSION: {
    double v = n->value;
    double lo = n->value_lo;
    GMARK_CSS_Unit unit = n->unit;
    if (!gmark_css_unit_is_absolute(unit)) {
      GMARK_CSS_Value tmp;
      memset(&tmp, 0, sizeof tmp);
      tmp.kind = GMARK_CSS_VAL_DIMENSION;
      tmp.number = n->value;
      tmp.number_lo = n->value_lo;
      tmp.unit = unit;
      double px = 0;
      if (!css_cv_length_px(w->st, &tmp, &px)) {
        css_st_fail(w->st, GMARK_CSS_E_UNSUPPORTED, gmark_css_unit_name(unit), "a unit inside a calculation has no size in this environment");
        return NULL;
      }
      v = px;
      lo = 0.0; /* the length in px is the one rounding */
      unit = GMARK_CSS_UNIT_PX;
    }
    return mr_with_lo(mk_dimension(mb, v, unit), lo);
  }
  case GMARK_CSS_MATH_UNRESOLVED: {
    /* sibling-index() and sibling-count() are numbers the element tree answers (the callbacks of that name); a computation with no table for the tree fails
       naming the callback, and a value that is not a number is never kept */
    const bool index = n->text.length >= 13 && memcmp(n->text.data, "sibling-index", 13) == 0;
    const bool count = n->text.length >= 13 && memcmp(n->text.data, "sibling-count", 13) == 0;
    if (index || count) {
      double v = 0;
      if (css_st_sibling(w->st, index, &v) != GMARK_CSS_OK) {
        return NULL;
      }
      return mk_number(mb, v);
    }
    /* an anchor function that cannot be resolved is its fallback (the operand it holds, rebuilt), or, with none, makes the whole value invalid at computed-value time */
    if (n->anchor) {
      const char * side = physical_side_word(n->anchor->side);
      if (anchor_unresolvable(w->st, w->property, !n->anchor->is_size, n->anchor->name.length > 0, side, side ? strlen(side) : 0)) {
        if (n->kid_count == 1 && args) {
          return args[0];
        }
        w->st->range_invalid = true;
      }
      r->has_symbols = true;
      return mr_anchor(w, r, n, n->kid_count == 1 && args ? args[0] : NULL);
    }
    r->has_symbols = true;
    return n; /* shared: it lives in the source set */
  }
  case GMARK_CSS_MATH_RANDOM: {
    /* random(): with literal arguments of one kind it is the number its random base value picks; with anything else (a percentage against a length ...) it is kept
       for the math layer */
    const GMARK_CSS_Math_Node * const * kids = args;
    if ((n->kid_count == 2 || n->kid_count == 3) && kids) {
      bool literal = true;
      const GMARK_CSS_Math_Node * k0 = kids[0];
      for (size_t i = 0; i < n->kid_count; i++) {
        literal = literal && (kids[i]->op == k0->op) && (k0->op == GMARK_CSS_MATH_NUMBER || k0->op == GMARK_CSS_MATH_PERCENT || k0->op == GMARK_CSS_MATH_DIMENSION);
        literal = literal && (k0->op != GMARK_CSS_MATH_DIMENSION || gmark_css_unit_type(kids[i]->unit) == gmark_css_unit_type(k0->unit));
      }
      double v[3] = {0, 0, 0};
      for (size_t i = 0; literal && i < n->kid_count; i++) {
        v[i] = kids[i]->value;
        if (k0->op == GMARK_CSS_MATH_DIMENSION && !gmark_css_unit_to_canonical(kids[i]->unit, kids[i]->value, &v[i])) {
          literal = false;
        }
      }
      if (literal) {
        double R = 0;
        if (!css_st_random_base(w->st, n->text.data ? n->text.data : "", n->text.length, &R)) {
          css_st_fail(w->st, GMARK_CSS_E_INVALID, "random", "the key of a random() is not a <random-key>");
          return NULL;
        }
        const double result = css_random_pick(v[0], v[1], v[2], n->kid_count == 3, R);
        if (k0->op == GMARK_CSS_MATH_NUMBER) {
          return mk_number(mb, result);
        }
        if (k0->op == GMARK_CSS_MATH_PERCENT) {
          return mk_percent(mb, result);
        }
        return mk_dimension(mb, result, gmark_css_unit_canonical(k0->unit));
      }
    }
    mfn_opts opts;
    memset(&opts, 0, sizeof opts);
    opts.key = n->text.data;
    opts.key_len = n->text.length;
    return mk_fn(mb, n->op, args, n->kid_count, &opts);
  }
  case GMARK_CSS_MATH_SYMBOL:
    r->has_symbols = true;
    return n; /* shared: it lives in the source set */
  case GMARK_CSS_MATH_SUM:
    return mk_sum(mb, args, n->kid_count);
  case GMARK_CSS_MATH_PRODUCT:
    return mk_product(mb, args, n->kid_count);
  case GMARK_CSS_MATH_NEGATE:
    return mk_negate(mb, args[0]);
  case GMARK_CSS_MATH_INVERT:
    return mk_invert(mb, args[0]);
  default: {
    mfn_opts opts;
    memset(&opts, 0, sizeof opts);
    opts.round = n->round;
    opts.strategy_written = n->strategy_written;
    opts.no_clamp = n->no_clamp;
    opts.key = n->text.data;
    opts.key_len = n->text.length;
    return mk_fn(mb, n->op, args, n->kid_count, &opts);
  }
  }
}

/// A calculation tree made again, node by node from the leaves, in the builder of `r`; its own stacks, so that it can be made within a node of another (the percentage of an anchor
/// function's side). NULL with the status of the walk or of the builder set.
static const GMARK_CSS_Math_Node * mr_tree(cv_walk * w, mrebuild * outer, const GMARK_CSS_Math_Node * tree_root) {
  css_state * st = w->st;
  GMARK_Allocator alloc = st->cc->alloc;
  mrebuild r;
  memset(&r, 0, sizeof r);
  r.mb = outer->mb;
  GMARK_CSS_Status status = GMARK_CSS_OK;
  if (!mr_push_frame(&r, &alloc, tree_root)) {
    status = GMARK_CSS_E_OOM;
  }
  while (status == GMARK_CSS_OK && r.nframes) {
    mframe * f = &r.frames[r.nframes - 1];
    if (f->i < f->n->kid_count) {
      const GMARK_CSS_Math_Node * kid = f->n->kids[f->i++];
      if (!mr_push_frame(&r, &alloc, kid)) {
        status = GMARK_CSS_E_OOM;
      }
      continue;
    }
    const GMARK_CSS_Math_Node * n = f->n;
    const size_t base = f->base;
    const GMARK_CSS_Math_Node * made = mr_node(w, &r, n, (const GMARK_CSS_Math_Node * const *)(r.res ? r.res + base : NULL));
    if (!made) {
      status = st->status != GMARK_CSS_OK ? st->status : (r.mb.status != GMARK_CSS_OK ? r.mb.status : GMARK_CSS_E_INTERNAL);
      break;
    }
    r.nframes--;
    r.nres = base;
    if (!mr_push_result(&r, &alloc, made)) {
      status = GMARK_CSS_E_OOM;
    }
    st->work++;
  }
  const GMARK_CSS_Math_Node * root = status == GMARK_CSS_OK && r.nres == 1 ? r.res[0] : NULL;
  gmark_allocator_free(&alloc, (void *)r.res);
  gmark_allocator_free(&alloc, r.frames);
  outer->mb = r.mb;
  outer->has_symbols = outer->has_symbols || r.has_symbols;
  if (status != GMARK_CSS_OK) {
    css_st_fail(st, r.mb.status != GMARK_CSS_OK ? r.mb.status : status, NULL, NULL);
    return NULL;
  }
  return root;
}

static GMARK_CSS_Status leaf_math(cv_walk * w, const GMARK_CSS_Value * src, GMARK_CSS_Value * out, bool * changed) {
  css_state * st = w->st;
  GMARK_Allocator alloc = st->cc->alloc;
  mrebuild r;
  memset(&r, 0, sizeof r);
  r.mb.arena = &w->vb.set->arena;
  r.mb.alloc = alloc;
  r.mb.max_depth = 65536;
  r.mb.max_nodes = st->cc->options.max_value_nodes;
  r.mb.status = GMARK_CSS_OK;
  const GMARK_CSS_Math * m = src->math;
  const GMARK_CSS_Math_Node * root = mr_tree(w, &r, m->root);
  if (!root) {
    return st->status != GMARK_CSS_OK ? st->status : css_st_fail(st, r.mb.status != GMARK_CSS_OK ? r.mb.status : GMARK_CSS_E_INTERNAL, NULL, "a calculation was not rebuilt");
  }
  st->work += r.mb.work; /* the nodes the builder made and looked at: the walk's own steps are counted above */
  /* one number or one quantity: the plain value, clamped to the range of the slot */
  if (!r.has_symbols && (root->op == GMARK_CSS_MATH_NUMBER || root->op == GMARK_CSS_MATH_PERCENT || root->op == GMARK_CSS_MATH_DIMENSION)) {
    *out = *src;
    out->flags &= ~(uint32_t)(GMARK_CSS_VFLAG_MATH | GMARK_CSS_VFLAG_MATH_PERCENT | GMARK_CSS_VFLAG_MATH_BARE);
    out->math = NULL;
    out->text.data = NULL;
    out->text.length = 0;
    out->children = NULL;
    out->child_count = 0;
    out->range_set = NULL;
    out->range_set_count = 0;
    if (w->reject_range && !outside_ok(src, root->value)) {
      /* a slot that is not clamped: "Integers outside the range 2-4 are invalid" (Writing Modes 4, text-combine-upright). The value is invalid at computed-value time, which compute_value()
         makes of it; what is written here is not used */
      w->st->range_invalid = true;
    }
    double v = src->range_set ? (root->value != root->value ? 0.0 : root->value) : clamp_range(root->value, src->range_lo, src->range_hi);
    if (root->op == GMARK_CSS_MATH_NUMBER) {
      if (slot_is_integer(w, src)) {
        css_v_integer(out, (double)0);
        /* round half toward +infinity (Values 4, 10.2: "rounded to the nearest integer") */
        double t = v + 0.5;
        const double f = gmath_floor(t);
        out->number = css_value_clamp(src, f);
        if (out->number > 2147483647.0 || out->number < -2147483648.0) {
          out->number = out->number > 0 ? 2147483647.0 : -2147483648.0;
        }
      }
      else {
        css_v_number(out, v);
      }
    }
    else if (root->op == GMARK_CSS_MATH_PERCENT) {
      /* the remainder is kept only for the value the leaf has: a value the slot's range clamped is another number */
      css_v_percentage_dd(out, v, v == root->value ? root->value_lo : 0.0);
    }
    else {
      css_v_dimension(out, v, root->unit);
    }
    out->slot = src->slot;
    *changed = true;
    return GMARK_CSS_OK;
  }
  /* still a calculation (a percentage, or a keyword that is not known yet) */
  GMARK_CSS_Math * nm = css_arena_alloc(&w->vb.set->arena, sizeof *nm);
  if (!nm) {
    return css_st_fail(st, GMARK_CSS_E_OOM, NULL, NULL);
  }
  memset(nm, 0, sizeof *nm);
  nm->root = root;
  nm->type = root->type;
  nm->category = css_math_type_category(&root->type);
  nm->has_percent = m->has_percent || r.mb.saw_percent;   /* a fallback that stood for an anchor function may have brought the percentage */
  nm->has_symbols = r.has_symbols;
  nm->node_count = r.mb.nodes;
  char * text = NULL;
  size_t tl = 0;
  GMARK_CSS_Status status = (src->flags & GMARK_CSS_VFLAG_MATH_BARE) ? css_math_serialize_bare_to(nm, &alloc, (size_t)1 << 24, &text, &tl)
                                                      : css_math_serialize_to(nm, &alloc, (size_t)1 << 24, &text, &tl);
  if (status != GMARK_CSS_OK) {
    return css_st_fail(st, status, NULL, NULL);
  }
  *out = *src;
  out->math = nm;
  if (src->range_set) { /* the ranges live in the source's set; the new value keeps its own copy */
    double * rs = css_arena_alloc(&w->vb.set->arena, src->range_set_count * 2 * sizeof(double));
    if (!rs) {
      gmark_allocator_free(&alloc, text);
      return css_st_fail(st, GMARK_CSS_E_OOM, NULL, NULL);
    }
    memcpy(rs, src->range_set, src->range_set_count * 2 * sizeof(double));
    out->range_set = rs;
  }
  out->text.data = css_vb_str(&w->vb, text, tl);
  out->text.length = out->text.data ? tl : 0;
  gmark_allocator_free(&alloc, text);
  *changed = true;
  return w->vb.status;
}

/* ---- the walk -------------------------------------------------------------------------------------------- */

static GMARK_CSS_Status leaf_base(cv_walk * w, const GMARK_CSS_Value * src, GMARK_CSS_Value * out, bool * changed) {
  if ((src->flags & GMARK_CSS_VFLAG_MATH) && src->math) {
    if (w->math_numbers_only && src->math->category != GMARK_CSS_MATH_CAT_NUMBER && src->math->category != GMARK_CSS_MATH_CAT_PERCENTAGE) {
      return GMARK_CSS_OK;
    }
    return leaf_math(w, src, out, changed);
  }
  if (w->math_numbers_only) {
    return GMARK_CSS_OK;
  }
  switch (src->kind) {
  case GMARK_CSS_VAL_DIMENSION:
    return leaf_dimension(w, src, out, changed);
  case GMARK_CSS_VAL_COLOR:
    return leaf_color(w, src, out, changed);
  case GMARK_CSS_VAL_URL:
    return leaf_url(w, src, out, changed);
  default:
    return GMARK_CSS_OK;
  }
}

static GMARK_CSS_Status leaf(cv_walk * w, const GMARK_CSS_Value * src, GMARK_CSS_Value * out, bool * changed) {
  GMARK_CSS_Status s = leaf_base(w, src, out, changed);
  if (s == GMARK_CSS_OK) {
    /* "Integer values outside the implementation's supported range are clamped": the range of a 32-bit integer, as every browser reads it */
    const GMARK_CSS_Value * cur = *changed ? out : src;
    if (cur->kind == GMARK_CSS_VAL_INTEGER && !((cur->flags & GMARK_CSS_VFLAG_MATH) && cur->math) && (cur->number > 2147483647.0 || cur->number < -2147483648.0)) {
      GMARK_CSS_Value v = *cur;
      v.number = cur->number > 0 ? 2147483647.0 : -2147483648.0;
      *out = v;
      *changed = true;
    }
  }
  if (s != GMARK_CSS_OK || !w->numbers_px) {
    return s;
  }
  const GMARK_CSS_Value * now = *changed ? out : src;
  if ((now->kind == GMARK_CSS_VAL_NUMBER || now->kind == GMARK_CSS_VAL_INTEGER) && !((now->flags & GMARK_CSS_VFLAG_MATH) && now->math)) {
    GMARK_CSS_Value v = *now;
    v.kind = GMARK_CSS_VAL_DIMENSION;
    v.unit = GMARK_CSS_UNIT_PX;
    v.interp = GMARK_CSS_INTERP_LENGTH;
    *out = v;
    *changed = true;
  }
  return GMARK_CSS_OK;
}

/// Whether a value is a calculation or a dimension of the resolution type: a resolution that an `<image-set-option>` has.
static bool is_resolution_value(const GMARK_CSS_Value * v) {
  return (v->flags & GMARK_CSS_VFLAG_MATH) || (v->kind == GMARK_CSS_VAL_DIMENSION && gmark_css_unit_type(v->unit) == GMARK_CSS_UNIT_TYPE_RESOLUTION);
}

/// An `<image-set-option>` (a space list of an image and, in a list of its own, a resolution and a type()) with no resolution: "If not specified, it behaves as 1x" (Images 4,
/// 2.4), and the computed value of a resolution is in `dppx`, so the computed option holds `1dppx` where the author wrote none, as both pinned browsers (Chromium
/// 156.0.8078.47, Firefox 158.0.1) write `image-set("a")` computed as `image-set(url("a") 1dppx)`. The new node goes after the image, ahead of a type().
static GMARK_CSS_Status image_set_give_resolution(cv_walk * w, GMARK_CSS_Value * option, bool * changed) {
  const size_t n = option->child_count;
  if (n < 1 || n > 2) {
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Value * kids = option->children;
  if (n == 2) {
    if (is_resolution_value(&kids[1])) {
      return GMARK_CSS_OK;
    }
    if (kids[1].kind != GMARK_CSS_VAL_LIST) {
      return GMARK_CSS_OK;
    }
    for (size_t i = 0; i < kids[1].child_count; i++) {
      if (is_resolution_value(&kids[1].children[i])) {
        return GMARK_CSS_OK;
      }
    }
  }
  GMARK_CSS_Value dim;
  memset(&dim, 0, sizeof dim);
  dim.kind = GMARK_CSS_VAL_DIMENSION;
  dim.number = 1.0;
  dim.unit = GMARK_CSS_UNIT_DPPX;
  GMARK_CSS_Value * nk = css_vb_values(&w->vb, 2);
  GMARK_CSS_Value * inner = css_vb_values(&w->vb, n == 2 ? kids[1].child_count + 1 : 1);
  if (!nk || !inner) {
    return w->vb.status != GMARK_CSS_OK ? w->vb.status : GMARK_CSS_E_OOM;
  }
  GMARK_CSS_Value list = n == 2 ? kids[1] : *option;
  inner[0] = dim;
  if (n == 2) {
    memcpy(inner + 1, kids[1].children, kids[1].child_count * sizeof *inner);
    list.child_count = kids[1].child_count + 1;
  }
  else {
    list.child_count = 1;
  }
  list.children = inner;
  nk[0] = kids[0];
  nk[1] = list;
  option->children = nk;
  option->child_count = 2;
  *changed = true;
  return GMARK_CSS_OK;
}

static bool is_image_set_function(const GMARK_CSS_Value * v) {
  if (v->kind != GMARK_CSS_VAL_FUNCTION || !v->text.data) {
    return false;
  }
  const GMARK_CSS_String name = {v->text.data, v->text.length};
  return css_ascii_ieq(&name, "image-set") || css_ascii_ieq(&name, "-webkit-image-set");
}

static bool has_children(const GMARK_CSS_Value * v) {
  if ((v->flags & GMARK_CSS_VFLAG_MATH) && v->math) {
    return false;
  }
  /* a <ratio> with a calculation in it holds its two components as children (css_grammar_match.c) */
  if (v->kind == GMARK_CSS_VAL_RATIO) {
    return (v->flags & GMARK_CSS_VFLAG_MATH) && v->child_count == 2;
  }
  return (v->kind == GMARK_CSS_VAL_LIST || v->kind == GMARK_CSS_VAL_FUNCTION || v->kind == GMARK_CSS_VAL_BLOCK) && v->child_count > 0;
}

GMARK_CSS_Status css_cv_by_type(css_state * st, const GMARK_CSS_Value_Set * srcset, GMARK_CSS_Property_Id property, GMARK_CSS_Value_Set ** out) {
  return css_cv_by_type_ex(st, srcset, property, 0, out);
}

static GMARK_CSS_Status by_type_impl(css_state * st, const GMARK_CSS_Value_Set * srcset, GMARK_CSS_Property_Id property, const GMARK_CSS_Compiled * compiled,
    unsigned flags, GMARK_CSS_Value_Set ** out);

GMARK_CSS_Status css_cv_by_type_ex(css_state * st, const GMARK_CSS_Value_Set * srcset, GMARK_CSS_Property_Id property, unsigned flags,
    GMARK_CSS_Value_Set ** out) {
  return by_type_impl(st, srcset, property, NULL, flags, out);
}

GMARK_CSS_Status css_cv_by_type_with(css_state * st, const GMARK_CSS_Value_Set * srcset, const GMARK_CSS_Compiled * compiled, unsigned flags,
    GMARK_CSS_Value_Set ** out) {
  return by_type_impl(st, srcset, 0, compiled, flags, out);
}

static GMARK_CSS_Status by_type_impl(css_state * st, const GMARK_CSS_Value_Set * srcset, GMARK_CSS_Property_Id property, const GMARK_CSS_Compiled * compiled,
    unsigned flags, GMARK_CSS_Value_Set ** out) {
  *out = NULL;
  const GMARK_CSS_Value * root = gmark_css_value_set_root(srcset);
  if (!root) {
    *out = gmark_css_value_set_retain(srcset);
    return GMARK_CSS_OK;
  }
  cv_walk w;
  memset(&w, 0, sizeof w);
  w.st = st;
  w.srcset = srcset;
  w.property = property;
  if (compiled) {
    w.compiled = compiled; /* the grammar that matched the value is not a property's: a registered custom property's component */
    w.compiled_tried = true;
  }
  w.max_list = st->cc->options.max_list_items;
  w.numbers_px = (flags & CV_NUMBERS_TO_PX) != 0;
  w.math_numbers_only = (flags & CV_MATH_NUMBERS_ONLY) != 0;
  w.reject_range = (flags & CV_REJECT_RANGE) != 0;
  GMARK_Allocator alloc = st->cc->alloc;
  if (!css_vb_begin(&w.vb, &alloc, st->cc->options.max_value_nodes)) {
    return css_st_fail(st, GMARK_CSS_E_OOM, NULL, NULL);
  }
  cv_frame * frames = NULL;
  size_t nframes = 0, capframes = 0;
  GMARK_CSS_Status status = GMARK_CSS_OK;
  GMARK_CSS_Value result;
  bool changed = false;
  memset(&result, 0, sizeof result);

  /* the root: a leaf is done at once; a node with children gets a frame */
  if (!has_children(root)) {
    status = leaf(&w, root, &result, &changed);
  }
  else {
    capframes = 16;
    frames = gmark_allocator_malloc(&alloc, capframes * sizeof *frames);
    if (!frames) {
      status = GMARK_CSS_E_OOM;
    }
    else {
      if (root->child_count > w.max_list) {
        status = GMARK_CSS_E_LIMIT_LIST;
      }
      frames[0] = (cv_frame){root, 0, NULL, false};
      nframes = 1;
    }
    while (status == GMARK_CSS_OK && nframes) {
      cv_frame * f = &frames[nframes - 1];
      if (f->i < f->src->child_count) {
        const GMARK_CSS_Value * kid = &f->src->children[f->i];
        GMARK_CSS_Value kres;
        bool kchanged = false;
        memset(&kres, 0, sizeof kres);
        if (has_children(kid)) {
          if (kid->child_count > w.max_list) {
            status = GMARK_CSS_E_LIMIT_LIST;
            break;
          }
          if (nframes == capframes) {
            if (capframes > SIZE_MAX / 2 / sizeof *frames) {
              status = GMARK_CSS_E_OOM;
              break;
            }
            cv_frame * grown = gmark_allocator_realloc(&alloc, frames, capframes * 2 * sizeof *frames);
            if (!grown) {
              status = GMARK_CSS_E_OOM;
              break;
            }
            frames = grown;
            capframes *= 2;
            f = &frames[nframes - 1];
          }
          frames[nframes++] = (cv_frame){kid, 0, NULL, false};
          continue;
        }
        status = leaf(&w, kid, &kres, &kchanged);
        if (status != GMARK_CSS_OK) {
          break;
        }
        st->work++;
        if (kchanged) {
          if (!f->kids) {
            f->kids = css_vb_values(&w.vb, f->src->child_count);
            if (!f->kids) {
              status = w.vb.status;
              break;
            }
            memcpy(f->kids, f->src->children, f->src->child_count * sizeof *f->kids);
          }
          f->kids[f->i] = kres;
          f->changed = true;
        }
        f->i++;
        continue;
      }
      /* a node whose children are all done */
      GMARK_CSS_Value done = *f->src;
      bool node_changed = f->changed;
      if (node_changed) {
        done.children = f->kids;
        if (done.kind == GMARK_CSS_VAL_RATIO && done.child_count == 2 && done.children[0].kind == GMARK_CSS_VAL_NUMBER && done.children[1].kind == GMARK_CSS_VAL_NUMBER) {
          /* both components of a <ratio> came to numbers: it is the plain ratio (Values 4: "a <ratio> is always serialized with both components") */
          done.number = done.children[0].number;
          done.number2 = done.children[1].number;
          done.flags &= ~(uint32_t)GMARK_CSS_VFLAG_MATH;
          done.children = NULL;
          done.child_count = 0;
        }
      }
      if (nframes >= 3 && done.kind == GMARK_CSS_VAL_LIST && done.separator == GMARK_CSS_SEP_SPACE && frames[nframes - 2].src->kind == GMARK_CSS_VAL_LIST &&
          frames[nframes - 2].src->separator == GMARK_CSS_SEP_COMMA && is_image_set_function(frames[nframes - 3].src)) {
        status = image_set_give_resolution(&w, &done, &node_changed);
        if (status != GMARK_CSS_OK) {
          break;
        }
      }
      GMARK_CSS_Anchor_Function anchor;
      if (done.kind == GMARK_CSS_VAL_FUNCTION && !done.math && gmark_css_value_anchor(&done, &anchor)) {
        /* a function of the property's grammar (`<anchor()>`, `<anchor-size()>`): a calculation holds its own as a leaf (mr_node()) */
        const char * side = physical_side_word(anchor.side);
        if (anchor_unresolvable(st, w.property, !anchor.is_size, anchor.name.length > 0, side, side ? strlen(side) : 0)) {
          if (anchor.fallback_value) {
            done = *anchor.fallback_value;
            node_changed = true;
          }
          else {
            st->range_invalid = true;
          }
        }
      }
      nframes--;
      if (nframes == 0) {
        result = done;
        changed = node_changed;
        break;
      }
      cv_frame * parent = &frames[nframes - 1];
      if (node_changed) {
        if (!parent->kids) {
          parent->kids = css_vb_values(&w.vb, parent->src->child_count);
          if (!parent->kids) {
            status = w.vb.status;
            break;
          }
          memcpy(parent->kids, parent->src->children, parent->src->child_count * sizeof *parent->kids);
        }
        parent->kids[parent->i] = done;
        parent->changed = true;
      }
      parent->i++;
      st->work++;
    }
  }
  gmark_allocator_free(&alloc, frames);
  if (status == GMARK_CSS_OK && w.vb.status != GMARK_CSS_OK) {
    status = w.vb.status;
  }
  if (status != GMARK_CSS_OK) {
    css_vb_abort(&w.vb);
    if (st->status == GMARK_CSS_OK) {
      css_st_fail(st, status, NULL, status == GMARK_CSS_E_LIMIT_LIST ? "a list has more items than max_list_items" : NULL);
    }
    return st->status;
  }
  if (!changed) {
    css_vb_abort(&w.vb);
    *out = gmark_css_value_set_retain(srcset);
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Value * rv = css_vb_value(&w.vb);
  if (!rv || !css_vb_dep(&w.vb, srcset)) {
    status = w.vb.status ? w.vb.status : GMARK_CSS_E_OOM;
    css_vb_abort(&w.vb);
    return css_st_fail(st, status, NULL, NULL);
  }
  *rv = result;
  GMARK_CSS_Value_Set * set = css_vb_finish(&w.vb, rv);
  if (!set) {
    return css_st_fail(st, GMARK_CSS_E_OOM, NULL, NULL);
  }
  *out = set;
  return GMARK_CSS_OK;
}
