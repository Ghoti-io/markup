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
 * The properties whose computed value the specification writes as prose (css_computed.h, GMARK_CSS_COMPUTE_ALGORITHM). Each function here is the
 * sentence of the specification quoted in tools/css/computed_rules.tsv, as code. They read the earlier properties of the element and the
 * parent's style through css_st_get() and css_st_parent_root(), which trap a read of a property that is not yet computed.
 *
 * A computed value is a new set that points into the sets it was made from (the specified value, or the result of computing it by its types) and
 * keeps them alive, so a value that is mostly the specified one costs the nodes that differ.
 */

#include <float.h>
#include <string.h>

#include <ghoti.io/math/math.h>

#include "css_cascade_internal.h"
#include "css_compute_internal.h"
#include "css_exact.h"
#include "css_shorthand_internal.h"

static GMARK_CSS_Status emit_keyword(css_state * st, const char * word, GMARK_CSS_Value_Set ** out) {
  return css_algo_emit_keyword(st, word, out);
}

/* ---- building -------------------------------------------------------------------------------------------- */

typedef struct {
  css_state * st;
  css_vb vb;
} ab;

static GMARK_CSS_Status ab_open(ab * a, css_state * st) {
  a->st = st;
  if (!css_vb_begin(&a->vb, &st->cc->alloc, st->cc->options.max_value_nodes)) {
    return css_st_fail(st, a->vb.status, NULL, NULL);
  }
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status ab_close(ab * a, const GMARK_CSS_Value * root, const GMARK_CSS_Value_Set * dep1, const GMARK_CSS_Value_Set * dep2,
    GMARK_CSS_Value_Set ** out) {
  if (a->vb.status == GMARK_CSS_OK && dep1) {
    css_vb_dep(&a->vb, dep1);
  }
  if (a->vb.status == GMARK_CSS_OK && dep2) {
    css_vb_dep(&a->vb, dep2);
  }
  if (a->vb.status != GMARK_CSS_OK) {
    const GMARK_CSS_Status s = a->vb.status;
    css_vb_abort(&a->vb);
    return css_st_fail(a->st, s, NULL, NULL);
  }
  *out = css_vb_finish(&a->vb, root);
  return *out ? GMARK_CSS_OK : css_st_fail(a->st, GMARK_CSS_E_OOM, NULL, NULL);
}

/// A set holding the two keywords `a b`.
GMARK_CSS_Status css_algo_emit_keyword_pair(css_state * st, const char * a, const char * b, GMARK_CSS_Value_Set ** out) {
  ab ab_;
  GMARK_CSS_Status s = ab_open(&ab_, st);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  GMARK_CSS_Value * kids = css_vb_values(&ab_.vb, 2);
  GMARK_CSS_Value * root = css_vb_value(&ab_.vb);
  if (kids && root) {
    css_v_keyword(&ab_.vb, &kids[0], a);
    css_v_keyword(&ab_.vb, &kids[1], b);
    css_v_list(root, kids, 2, GMARK_CSS_SEP_SPACE);
  }
  return ab_close(&ab_, root, NULL, NULL, out);
}

bool css_value_has_url(const GMARK_CSS_Value * v) {
  if (!v) {
    return false;
  }
  if (v->kind == GMARK_CSS_VAL_URL || (v->kind == GMARK_CSS_VAL_FUNCTION && v->text.data && v->text.length >= 3 && (v->text.data[0] | 0x20) == 'u' &&
      (v->text.data[1] | 0x20) == 'r' && (v->text.data[2] | 0x20) == 'l' && v->text.length == 3)) {
    return true;
  }
  for (size_t i = 0; i < v->child_count; i++) {
    if (css_value_has_url(&v->children[i])) {
      return true;
    }
  }
  return false;
}

static GMARK_CSS_Status bytype(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  return css_cv_by_type(st, src, id, out);
}

/// A set holding one keyword.
GMARK_CSS_Status css_algo_emit_keyword(css_state * st, const char * word, GMARK_CSS_Value_Set ** out) {
  ab a;
  GMARK_CSS_Status s = ab_open(&a, st);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  GMARK_CSS_Value * v = css_vb_value(&a.vb);
  if (v) {
    css_v_keyword(&a.vb, v, word);
  }
  return ab_close(&a, v, NULL, NULL, out);
}

static GMARK_CSS_Status emit_dimension(css_state * st, double number, GMARK_CSS_Unit unit, GMARK_CSS_Value_Set ** out) {
  ab a;
  GMARK_CSS_Status s = ab_open(&a, st);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  GMARK_CSS_Value * v = css_vb_value(&a.vb);
  if (v) {
    css_v_dimension(v, number, unit);
  }
  return ab_close(&a, v, NULL, NULL, out);
}

static GMARK_CSS_Status emit_flagged_number(css_state * st, double number, bool integer, uint32_t flags, GMARK_CSS_Value_Set ** out) {
  ab a;
  GMARK_CSS_Status s = ab_open(&a, st);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  GMARK_CSS_Value * v = css_vb_value(&a.vb);
  if (v) {
    if (integer) {
      css_v_integer(v, number);
    }
    else {
      css_v_number(v, number);
    }
    v->flags |= flags;
  }
  return ab_close(&a, v, NULL, NULL, out);
}

static GMARK_CSS_Status emit_number(css_state * st, double number, bool integer, GMARK_CSS_Value_Set ** out) {
  return emit_flagged_number(st, number, integer, 0, out);
}

static GMARK_CSS_Status emit_percentage(css_state * st, double number, GMARK_CSS_Value_Set ** out) {
  ab a;
  GMARK_CSS_Status s = ab_open(&a, st);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  GMARK_CSS_Value * v = css_vb_value(&a.vb);
  if (v) {
    css_v_percentage(v, number);
  }
  return ab_close(&a, v, NULL, NULL, out);
}

static bool is_number(const GMARK_CSS_Value * v) {
  return v && (v->kind == GMARK_CSS_VAL_NUMBER || v->kind == GMARK_CSS_VAL_INTEGER) && !(v->flags & GMARK_CSS_VFLAG_MATH);
}

static bool is_px(const GMARK_CSS_Value * v) {
  return v && v->kind == GMARK_CSS_VAL_DIMENSION && v->unit == GMARK_CSS_UNIT_PX && !(v->flags & GMARK_CSS_VFLAG_MATH);
}

static bool is_math(const GMARK_CSS_Value * v) {
  return v && (v->flags & GMARK_CSS_VFLAG_MATH) && v->math;
}

static bool is_pct(const GMARK_CSS_Value * v) {
  return v && v->kind == GMARK_CSS_VAL_PERCENTAGE;
}

/// Compare a keyword with a lower-case word.
static bool kw(const GMARK_CSS_Value * v, const char * word) {
  return css_val_is_keyword(v, word);
}

/* ---- calculations resolved against a basis ------------------------------------------------------------------ */

typedef struct {
  css_state * st;
} unit_ctx;

static bool unit_size_cb(void * user, GMARK_CSS_Unit unit, double * canonical) {
  unit_ctx * c = user;
  return css_st_unit_px(c->st, unit, canonical);
}

static bool unit_ratio_cb(void * user, GMARK_CSS_Unit unit, double * num, double * den) {
  unit_ctx * c = user;
  return css_st_unit_ratio(c->st, unit, num, den);
}

/// The value of a calculation in px, with a percentage resolved against `basis` (Values 4, 10.11); false (and the failure set) when it cannot be.
static bool resolve_math_px(css_state * st, const GMARK_CSS_Value * v, double basis, double * px) {
  unit_ctx uc = {st};
  GMARK_CSS_Math_Env env;
  memset(&env, 0, sizeof env);
  env.unit_size = unit_size_cb;
  env.unit_ratio = unit_ratio_cb;
  env.user = &uc;
  env.has_percent_basis = true;
  env.percent_basis = basis;
  bool resolved = false;
  double value = 0.0;
  GMARK_Allocator alloc = st->cc->alloc;
  GMARK_CSS_Status s = gmark_css_math_resolve(v->math, &env, &alloc, &value, &resolved);
  if (s != GMARK_CSS_OK) {
    css_st_fail(st, s, NULL, NULL);
    return false;
  }
  if (!resolved) {
    if (st->status == GMARK_CSS_OK) {
      css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, NULL, "a calculation holds something this environment cannot resolve");
    }
    return false;
  }
  *px = css_value_clamp(v, value);
  return true;
}

double css_value_clamp(const GMARK_CSS_Value * src, double v) {
  if (!src->range_set || src->range_set_count == 0) {
    return gmark_css_math_clamp(v, src->range_lo, src->range_hi);
  }
  if (v != v) {
    v = 0.0;
  }
  double best = 0.0, best_d = 0.0;
  bool have = false;
  for (size_t i = 0; i < src->range_set_count; i++) {
    const double lo = src->range_set[2 * i], hi = src->range_set[2 * i + 1];
    if (v >= lo && v <= hi) {
      return v == 0.0 ? 0.0 : v; /* inside a range: nothing to clamp */
    }
    const double cand[2] = {lo, hi};
    for (int k = 0; k < 2; k++) {
      const double d = v > cand[k] ? v - cand[k] : cand[k] - v;
      if (!have || d < best_d || (d == best_d && cand[k] > best)) {
        best = cand[k];
        best_d = d;
        have = true;
      }
    }
  }
  return best == 0.0 ? 0.0 : best;
}

/* ---- the font properties -------------------------------------------------------------------------------------- */

/*
 * The absolute-size keywords at a default font size of 9 to 16 whole pixels, `xx-small` to `xxx-large`, in standards mode and in quirks mode. CSS Fonts 4 gives scaling factors as
 * "user agent guidelines", says the user agent "may fine-tune these values", and asks it to avoid sizes under 9 pixels. These are the sizes that Chromium 156 and Firefox 158 both give,
 * read from the two browsers (each default font size set as the user's preference). At the default of 16 the factors would make `x-small` 12px and `large` 19.2px; browsers give 10 and 18.
 */
#define SIZE_TABLE_FIRST 9
#define SIZE_TABLE_LAST 16
static const unsigned char size_table[2][SIZE_TABLE_LAST - SIZE_TABLE_FIRST + 1][8] = {
  {{9, 9, 9, 9, 11, 14, 18, 27}, {9, 9, 9, 10, 12, 15, 20, 30}, {9, 9, 10, 11, 13, 17, 22, 33}, {9, 9, 10, 12, 14, 18, 24, 36},
   {9, 10, 12, 13, 16, 20, 26, 39}, {9, 10, 12, 14, 17, 21, 28, 42}, {9, 10, 13, 15, 18, 23, 30, 45}, {9, 10, 13, 16, 18, 24, 32, 48}},
  {{9, 9, 9, 9, 11, 14, 18, 28}, {9, 9, 9, 10, 12, 15, 20, 31}, {9, 9, 9, 11, 13, 17, 22, 34}, {9, 9, 10, 12, 14, 18, 24, 37},
   {9, 9, 10, 13, 16, 20, 26, 40}, {9, 9, 11, 14, 17, 21, 28, 42}, {9, 10, 12, 15, 17, 23, 30, 45}, {9, 10, 13, 16, 18, 24, 32, 48}},
};

/// The integer of a computed `math-depth` (0 for a value that is none, which the initial value is not).
static double math_depth_of(const GMARK_CSS_Value * v) {
  return v && (v->kind == GMARK_CSS_VAL_INTEGER || v->kind == GMARK_CSS_VAL_NUMBER) ? v->number : 0.0;
}

/*
 * `font-size: math`. MathML Core, "The math-depth property" (pinned): "If the specified value of font-size is math then the computed value of font-size is obtained by multiplying the
 * inherited value of font-size by a nonzero scale factor calculated by the following procedure": A is the inherited math-depth and B the computed one, C is 0.71 and S 1.0; if A = B,
 * S; if B < A the two are swapped and the factor inverted; E = B - A; "If the inherited first available font has an OpenType MATH table", S is multiplied by scriptScriptPercentScaleDown
 * (E less 2) where A <= 0 and B >= 2, else by scriptScriptPercentScaleDown / scriptPercentScaleDown (E less 1) where A = 1, else by scriptPercentScaleDown (E less 1) where B = 1; then
 * S times C to the E. The two constants are 0.71 and 0.5041 when the table has them null or not at all ("Layout constants (MathConstants)"), which is C and C squared: a table
 * without them scales as a font without a table, so the font is asked (GMARK_CSS_Environment::math_constants) only where one of the three branches applies, and where nothing answers
 * the size is that of a font without a table and is marked as assumed. `math-depth` is computed before `font-size` (tools/css/compute_order.tsv).
 */
static GMARK_CSS_Status font_size_math(css_state * st, double parent, GMARK_CSS_Value_Set ** out) {
  const GMARK_CSS_Property_Id depth = st->cc->pid[CSS_P_MATH_DEPTH];
  double a = depth ? math_depth_of(css_st_parent_root(st, depth)) : 0.0;
  double b = depth ? math_depth_of(css_st_root(st, depth)) : 0.0;
  if (a == b) {
    return emit_dimension(st, parent, GMARK_CSS_UNIT_PX, out);
  }
  const bool invert = b < a;
  if (invert) {
    const double t = a;
    a = b;
    b = t;
  }
  double e = b - a;
  double scale = 1.0;
  if ((a <= 0.0 && b >= 2.0) || a == 1.0 || b == 1.0) {
    GMARK_CSS_Math_Constants mc;
    memset(&mc, 0, sizeof mc);
    bool answered = false;
    if (st->env->math_constants) {
      GMARK_CSS_Font_Query q;
      css_st_inherited_font_query(st, &q);
      answered = st->env->math_constants(st->env->user, &q, &mc);
    }
    if (!answered) {
      st->assumed |= GMARK_CSS_ASSUMED_MATH;
    }
    else if (mc.has_math_table) {
      if (mc.script_percent_scale_down < 0 || mc.script_script_percent_scale_down < 0) {
        return css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, "math_constants", "the math_constants callback gave a negative scale-down percentage");
      }
      const double script = mc.script_percent_scale_down ? mc.script_percent_scale_down / 100.0 : 0.71;
      const double script_script = mc.script_script_percent_scale_down ? mc.script_script_percent_scale_down / 100.0 : 0.5041;
      if (a <= 0.0 && b >= 2.0) {
        scale *= script_script;
        e -= 2.0;
      }
      else if (a == 1.0) {
        scale *= script_script / script;
        e -= 1.0;
      }
      else {
        scale *= script;
        e -= 1.0;
      }
    }
  }
  scale *= gmath_pow(0.71, e);
  /* the levels are 32-bit integers, so the factor can leave the range of a double: a size that overflows is the largest one, and one that underflows is 0 */
  double px = parent == 0.0 ? 0.0 : invert ? parent / scale : parent * scale;
  if (!(px <= DBL_MAX)) {
    px = DBL_MAX;
  }
  return emit_dimension(st, px, GMARK_CSS_UNIT_PX, out);
}

static GMARK_CSS_Status algo_font_size(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  /* the factor of each size is a ratio, so that the size is the default font size times it rounded once */
  static const struct { const char * word; double num, den; } table[] = {
    {"xx-small", 3.0, 5.0}, {"x-small", 3.0, 4.0}, {"small", 8.0, 9.0}, {"medium", 1.0, 1.0},
    {"large", 6.0, 5.0}, {"x-large", 3.0, 2.0}, {"xx-large", 2.0, 1.0}, {"xxx-large", 3.0, 1.0},
  };
  const GMARK_CSS_Value * v = gmark_css_value_set_root(src);
  const double parent = css_st_parent_font_px_quiet(st);   /* noted where it is used: an absolute size rests on nothing of the parent's */
  double px = 0.0;
  if (v && v->kind == GMARK_CSS_VAL_KEYWORD) {
    bool found = false;
    for (size_t i = 0; i < sizeof table / sizeof *table; i++) {
      if (kw(v, table[i].word)) {
        const double medium = st->env->default_font_size;
        if (medium >= SIZE_TABLE_FIRST && medium <= SIZE_TABLE_LAST && medium == (double)(int)medium) {
          px = size_table[st->quirks ? 1 : 0][(int)medium - SIZE_TABLE_FIRST][i];
        }
        else {
          px = css_exact_mul_div(medium, table[i].num, table[i].den);
        }
        found = true;
        break;
      }
    }
    if (!found) {
      css_st_note_parent_font(st);
      if (kw(v, "larger")) {
        px = css_exact_mul_div(parent, 6.0, 5.0);
      }
      else if (kw(v, "smaller")) {
        px = css_exact_mul_div(parent, 5.0, 6.0);
      }
      else if (kw(v, "math")) {
        return font_size_math(st, parent, out);
      }
      else {
        return css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, NULL, "a font-size keyword this library does not know");
      }
    }
  }
  else if (is_pct(v)) {
    css_st_note_parent_font(st);
    px = css_exact_mul_div(v->number, parent, 100.0);
  }
  else if (is_math(v) && v->math->has_percent) {
    css_st_note_parent_font(st);
    if (!resolve_math_px(st, v, parent, &px)) {
      return st->status;
    }
  }
  else {
    GMARK_CSS_Value_Set * bt = NULL;
    GMARK_CSS_Status s = bytype(st, id, src, &bt);
    if (s != GMARK_CSS_OK) {
      return s;
    }
    const GMARK_CSS_Value * b = gmark_css_value_set_root(bt);
    if (!is_px(b)) {
      gmark_css_value_set_free(bt);
      return css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, NULL, "a font-size that is not a keyword, a percentage or a length");
    }
    *out = bt;
    return GMARK_CSS_OK;
  }
  if (px < 0.0) {
    px = 0.0;
  }
  return emit_dimension(st, px, GMARK_CSS_UNIT_PX, out);
}

static GMARK_CSS_Status algo_font_weight(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  const GMARK_CSS_Value * v = gmark_css_value_set_root(src);
  if (is_number(v) || is_math(v)) {
    GMARK_CSS_Value_Set * bt = NULL;
    GMARK_CSS_Status s = bytype(st, id, src, &bt);
    if (s != GMARK_CSS_OK) {
      return s;
    }
    const GMARK_CSS_Value * b = gmark_css_value_set_root(bt);
    if (b && b->kind == GMARK_CSS_VAL_NUMBER && b->number >= 1.0 && b->number <= 1000.0) {
      *out = bt;
      return GMARK_CSS_OK;
    }
    const double n = b && (b->kind == GMARK_CSS_VAL_NUMBER || b->kind == GMARK_CSS_VAL_INTEGER) ? b->number : 400.0;
    gmark_css_value_set_free(bt);
    return emit_number(st, n < 1.0 ? 1.0 : n > 1000.0 ? 1000.0 : n, false, out);
  }
  if (kw(v, "normal")) {
    return emit_number(st, 400.0, false, out);
  }
  if (kw(v, "bold")) {
    return emit_number(st, 700.0, false, out);
  }
  /* bolder and lighter against the inherited weight (Fonts 4, 2.2) */
  const GMARK_CSS_Value * pv = css_st_parent_root(st, id);
  const double w = pv && (pv->kind == GMARK_CSS_VAL_NUMBER || pv->kind == GMARK_CSS_VAL_INTEGER) ? pv->number : 400.0;
  double r;
  if (kw(v, "bolder")) {
    r = w < 350 ? 400 : w < 550 ? 700 : w < 750 ? 900 : w < 900 ? 900 : w;
  }
  else if (kw(v, "lighter")) {
    r = w < 100 ? w : w < 550 ? 100 : w < 750 ? 400 : 700;
  }
  else {
    return css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, NULL, "a font-weight that is not a number or a keyword");
  }
  return emit_number(st, r, false, out);
}

static GMARK_CSS_Status algo_font_width(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  static const struct { const char * word; double pct; } table[] = {
    {"ultra-condensed", 50.0}, {"extra-condensed", 62.5}, {"condensed", 75.0}, {"semi-condensed", 87.5}, {"normal", 100.0},
    {"semi-expanded", 112.5}, {"expanded", 125.0}, {"extra-expanded", 150.0}, {"ultra-expanded", 200.0},
  };
  const GMARK_CSS_Value * v = gmark_css_value_set_root(src);
  if (v && v->kind == GMARK_CSS_VAL_KEYWORD) {
    for (size_t i = 0; i < sizeof table / sizeof *table; i++) {
      if (kw(v, table[i].word)) {
        return emit_percentage(st, table[i].pct, out);
      }
    }
    return css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, NULL, "a font-width keyword that is not in the table");
  }
  return bytype(st, id, src, out);
}

static GMARK_CSS_Status algo_font_style(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  const GMARK_CSS_Value * v = gmark_css_value_set_root(src);
  if (!v || v->kind != GMARK_CSS_VAL_LIST || v->child_count == 0 || !kw(&v->children[0], "oblique")) {
    *out = gmark_css_value_set_retain(src);
    return GMARK_CSS_OK;
  }
  /* Fonts 4: "the keyword specified, plus angle in degrees if specified": a bare `oblique` stays the keyword (the angle it stands for, 14deg, is the
     consumer's) */
  if (v->child_count < 2) {
    *out = gmark_css_value_set_retain(src);
    return GMARK_CSS_OK;
  }
  double deg = 14.0;
  if (v->child_count >= 2) {
    GMARK_CSS_Value_Set * bt = NULL;
    GMARK_CSS_Status s = bytype(st, id, src, &bt);
    if (s != GMARK_CSS_OK) {
      return s;
    }
    const GMARK_CSS_Value * b = gmark_css_value_set_root(bt);
    if (b && b->kind == GMARK_CSS_VAL_LIST && b->child_count >= 2 && b->children[1].kind == GMARK_CSS_VAL_DIMENSION) {
      deg = b->children[1].number;
    }
    gmark_css_value_set_free(bt);
  }
  if (deg < -90.0) {
    deg = -90.0;
  }
  if (deg > 90.0) {
    deg = 90.0;
  }
  ab a;
  GMARK_CSS_Status s = ab_open(&a, st);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  GMARK_CSS_Value * kids = css_vb_values(&a.vb, 2);
  GMARK_CSS_Value * root = css_vb_value(&a.vb);
  if (kids && root) {
    css_v_keyword(&a.vb, &kids[0], "oblique");
    css_v_dimension(&kids[1], deg, GMARK_CSS_UNIT_DEG);
    css_v_list(root, kids, 2, GMARK_CSS_SEP_SPACE);
  }
  return ab_close(&a, root, NULL, NULL, out);
}

static GMARK_CSS_Status algo_line_height(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  const GMARK_CSS_Value * v = gmark_css_value_set_root(src);
  if (is_math(v) && v->math->has_percent) {
    double px = 0;
    if (!resolve_math_px(st, v, css_st_em(st), &px)) {
      return st->status;
    }
    return emit_dimension(st, px, GMARK_CSS_UNIT_PX, out);
  }
  GMARK_CSS_Value_Set * bt = NULL;
  GMARK_CSS_Status s = bytype(st, id, src, &bt);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  const GMARK_CSS_Value * b = gmark_css_value_set_root(bt);
  if (is_pct(b)) {
    const double px = css_exact_mul_div(b->number, css_st_em(st), 100.0);
    gmark_css_value_set_free(bt);
    return emit_dimension(st, px, GMARK_CSS_UNIT_PX, out);
  }
  *out = bt;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status algo_font_size_adjust(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  const GMARK_CSS_Value * v = gmark_css_value_set_root(src);
  GMARK_CSS_Value_Set * bt = NULL;
  GMARK_CSS_Status s = bytype(st, id, src, &bt);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  const GMARK_CSS_Value * b = gmark_css_value_set_root(bt);
  if (b && b->kind == GMARK_CSS_VAL_LIST && b->child_count == 1) {
    b = &b->children[0];
  }
  if (!is_number(b) || v == NULL) {
    *out = bt;
    return GMARK_CSS_OK;
  }
  /* a lone number is `ex-height` and the number (Fonts 5) */
  ab a;
  s = ab_open(&a, st);
  if (s != GMARK_CSS_OK) {
    gmark_css_value_set_free(bt);
    return s;
  }
  GMARK_CSS_Value * kids = css_vb_values(&a.vb, 2);
  GMARK_CSS_Value * root = css_vb_value(&a.vb);
  if (kids && root) {
    css_v_keyword(&a.vb, &kids[0], "ex-height");
    kids[1] = *b;
    css_v_list(root, kids, 2, GMARK_CSS_SEP_SPACE);
  }
  s = ab_close(&a, root, bt, NULL, out);
  gmark_css_value_set_free(bt);
  return s;
}

/* ---- widths ---------------------------------------------------------------------------------------------- */

static double snap_border(css_state * st, double px) {
  if (!(px > 0.0)) {
    return 0.0;
  }
  /* Values 4, "snap a length as a line width": the length is a whole number of device pixels. The computed length is unscaled, and CSS Viewport 1 pre-multiplies its used value by the used
     value of 'zoom' ("The used value for zoom is always its effective zoom"), so a device pixel of this element is 1 / (device pixel ratio x effective zoom) of its computed px: the used
     width is the whole number of device pixels. Chromium 156 and Firefox 158 agree (1.5px under an effective zoom of 3 is 1.33333px, 0.3px under 4 is 0.25px, 1.5px under
     0.5 is 2px). */
  const double dpr = st->env->device_pixel_ratio * css_st_effective_zoom(st);
  double dev = px * dpr;
  if (!(dev <= DBL_MAX) || !(dpr <= DBL_MAX) || !(dpr >= DBL_MIN)) {
    return px; /* a width of more device pixels than a double holds is a whole number of them already, and a device pixel larger than a double's range has no width to snap to */
  }
  if (dev < 16777216.0) {
    /* Both pinned browsers hold a length in single precision, so a width that is a whole device pixel less the rounding error of the interpolation that made it (a transition's 13px as 12.999999999999998) is that
       pixel and not the one below. The text says "snapped" and no more; below 2^24 every whole number is one a single has. */
    dev = (double)(float)dev;
  }
  if (dev < 1.0) {
    dev = 1.0;
  }
  else {
    dev = gmath_floor(dev); /* down to a whole device pixel (a width of 2^63 px or more is a whole number already: no cast to an integer) */
  }
  return dev / dpr;
}

static bool line_width_keyword(const GMARK_CSS_Value * v, double * px) {
  if (kw(v, "thin")) {
    *px = 1.0;
  }
  else if (kw(v, "medium")) {
    *px = 3.0;
  }
  else if (kw(v, "thick")) {
    *px = 5.0;
  }
  else {
    return false;
  }
  return true;
}

static GMARK_CSS_Status algo_border_width(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src,
    GMARK_CSS_Value_Set ** out) {
  GMARK_CSS_Value_Set * bt = NULL;
  GMARK_CSS_Status s = bytype(st, id, src, &bt);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  const GMARK_CSS_Value * b = gmark_css_value_set_root(bt);
  double px = 0.0;
  if (!line_width_keyword(b, &px)) {
    if (is_px(b)) {
      px = b->number;
    }
    else {
      gmark_css_value_set_free(bt);
      return css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, NULL, "a border width that is not a keyword or a length");
    }
  }
  gmark_css_value_set_free(bt);
  /* Backgrounds 3, 4.3 (and Borders 4) and UI 4: the computed value of a border width and of an outline width is "absolute length, snapped as a border width", whatever the style is. That the used
   * width of a border is 0 when its style is `none` or `hidden` is a fact of the used value, which is the resolved value of getComputedStyle() (css_resolved_border_width); so a child that inherits
   * the width of a parent whose border is not drawn inherits the length, as both pinned browsers do. */
  px = snap_border(st, px);
  return emit_dimension(st, px, GMARK_CSS_UNIT_PX, out);
}

/* `outline-offset`. UI 4 as served has "absolute length"; the CSS Working Group resolved on 2026-02-25 (w3c/csswg-drafts issue 12906) to round it as `outline-width` and `border-width` are, and
 * Values 4 has steps for a negative length since: by its absolute value, away from zero to one device pixel or toward zero to a whole number of them. */
static GMARK_CSS_Status algo_line_offset(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  GMARK_CSS_Value_Set * bt = NULL;
  GMARK_CSS_Status s = bytype(st, id, src, &bt);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  const GMARK_CSS_Value * b = gmark_css_value_set_root(bt);
  if (!b || !is_px(b)) {
    *out = bt;
    return GMARK_CSS_OK;
  }
  const double px = b->number;
  const double snapped = px < 0.0 ? -snap_border(st, -px) : snap_border(st, px);
  if (snapped == px) {
    *out = bt;
    return GMARK_CSS_OK;
  }
  gmark_css_value_set_free(bt);
  return emit_dimension(st, snapped, GMARK_CSS_UNIT_PX, out);
}

typedef struct {
  bool snap;
  bool numbers_are_px;
} width_ctx;

/* Whether a function is `repeat()`, in any case. */
static bool is_repeat_function(const GMARK_CSS_Value * v) {
  static const char word[] = "repeat";
  if (v->kind != GMARK_CSS_VAL_FUNCTION || v->text.length != sizeof word - 1) {
    return false;
  }
  for (size_t i = 0; i < sizeof word - 1; i++) {
    const char c = v->text.data[i];
    if ((c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c) != word[i]) {
      return false;
    }
  }
  return true;
}

/* One item of a list of widths, and the list that holds it: a comma list of widths is a list, the values after a repeater are lists inside it, and `repeat(count, values)` is a function whose
   arguments are a list (CSS Gaps 1: "list of absolute lengths, snapped as a border width"). The count is an integer or `auto` and is neither a keyword of a width nor a length. */
static GMARK_CSS_Status width_value(css_state * st, ab * a, const width_ctx * c, const GMARK_CSS_Value * in, GMARK_CSS_Value * out, bool * changed, unsigned depth) {
  double px;
  *out = *in;
  if (in->kind == GMARK_CSS_VAL_LIST || is_repeat_function(in)) {
    if (depth >= 8 || in->child_count > st->cc->options.max_list_items) {
      return css_st_fail(st, GMARK_CSS_E_LIMIT_LIST, NULL, "a list of widths has more items than max_list_items, or is nested too deeply");
    }
    GMARK_CSS_Value * kids = css_vb_values(&a->vb, in->child_count);
    if (!kids) {
      return GMARK_CSS_OK;   /* the builder holds the status; ab_close() reports it */
    }
    bool any = false;
    for (size_t i = 0; i < in->child_count; i++) {
      const GMARK_CSS_Status s = width_value(st, a, c, &in->children[i], &kids[i], &any, depth + 1);
      if (s != GMARK_CSS_OK) {
        return s;
      }
    }
    if (any) {
      out->children = kids;
      *changed = true;
    }
    return GMARK_CSS_OK;
  }
  if (line_width_keyword(in, &px)) {
    css_v_dimension(out, c->snap ? snap_border(st, px) : px, GMARK_CSS_UNIT_PX);
    out->slot = in->slot;
    *changed = true;
  }
  else if (c->numbers_are_px && is_number(in)) {
    css_v_dimension(out, in->number, GMARK_CSS_UNIT_PX);
    out->slot = in->slot;
    *changed = true;
  }
  else if (c->snap && is_px(in)) {
    const double snapped = snap_border(st, in->number);
    if (snapped != in->number) {
      out->number = snapped;
      *changed = true;
    }
  }
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status algo_width_list(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, bool snap, bool numbers,
    GMARK_CSS_Value_Set ** out) {
  GMARK_CSS_Value_Set * bt = NULL;
  GMARK_CSS_Status s = bytype(st, id, src, &bt);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  const width_ctx c = {snap, numbers};
  const GMARK_CSS_Value * root = gmark_css_value_set_root(bt);
  if (!root) {
    *out = bt;
    return GMARK_CSS_OK;
  }
  ab a;
  s = ab_open(&a, st);
  if (s != GMARK_CSS_OK) {
    gmark_css_value_set_free(bt);
    return s;
  }
  GMARK_CSS_Value * rv = css_vb_value(&a.vb);
  bool any = false;
  s = rv ? width_value(st, &a, &c, root, rv, &any, 0) : GMARK_CSS_OK;
  if (s != GMARK_CSS_OK) {
    css_vb_abort(&a.vb);
  }
  else if (rv && !any && a.vb.status == GMARK_CSS_OK) {
    css_vb_abort(&a.vb);
    *out = gmark_css_value_set_retain(bt);
  }
  else {
    s = ab_close(&a, rv, bt, NULL, out);
  }
  gmark_css_value_set_free(bt);
  return s;
}

/* ---- simple scalar properties --------------------------------------------------------------------------------- */

/// The keywords of a display value: a keyword, or a list of one to three of them. False for anything else.
static bool display_words(const GMARK_CSS_Value * v, const char * words[3], size_t * n) {
  *n = 0;
  if (!v) {
    return false;
  }
  if (v->kind == GMARK_CSS_VAL_KEYWORD) {
    words[(*n)++] = v->text.data;
    return true;
  }
  if (v->kind == GMARK_CSS_VAL_LIST && v->child_count >= 1 && v->child_count <= 3) {
    for (size_t i = 0; i < v->child_count; i++) {
      if (v->children[i].kind != GMARK_CSS_VAL_KEYWORD) {
        return false;
      }
      words[(*n)++] = v->children[i].text.data;
    }
    return true;
  }
  return false;
}

/* Display 3 (2.5): "This value computes to display: none on replaced elements and other elements whose rendering is not entirely controlled by CSS; see Appendix B", which says which those are.
   HTML: the elements of `unboxed_html` below; every other HTML element, `button`, `details`, `fieldset` and `legend` included, "behaves as normal". MathML: "For all MathML elements,
   display: contents computes to display: none." SVG: every element but a container that is rendered (`g`, `a`, a nested `svg`: not `symbol` and `pattern`, which are never rendered,
   and not `switch`, which both browsers compute to none), a text content child (`tspan`, `textPath`) or `use`; on the `svg` element with CSS box layout too, and "display: contents on
   text prevents the entire text element from being rendered", which is what `none` is. The rule is about the element's own box: it is not applied to a pseudo-element of the element,
   and not to a computation that knows no element. It comes before the root's blockification, as in both browsers for an HTML root of the list and in Firefox for a MathML or SVG one. */
static bool ns_is(const GMARK_CSS_String * ns, const char * uri) {
  return ns->data && ns->length == strlen(uri) && memcmp(ns->data, uri, ns->length) == 0;
}

static bool name_among(const GMARK_CSS_String * name, const char * const * list, size_t count) {
  for (size_t i = 0; i < count; i++) {
    if (name->length == strlen(list[i]) && memcmp(name->data, list[i], name->length) == 0) {
      return true;
    }
  }
  return false;
}

#define SVG_NS "http://www.w3.org/2000/svg"
#define MATHML_NS "http://www.w3.org/1998/Math/MathML"

static bool contents_is_none(css_state * st) {
  static const char * const unboxed_html[] = {"br", "wbr", "meter", "progress", "canvas", "embed", "object", "audio", "iframe", "img", "video", "frame", "frameset", "input",
      "textarea", "select"};
  static const char * const svg_keeps[] = {"a", "g", "use", "tspan", "textPath"};
  if (st->of_pseudo || !st->iface || !st->element) {
    return false;
  }
  GMARK_CSS_String ns, name;
  bool found_ns = false, found_name = false;
  GMARK_CSS_Element_Result er;
  if (gmark_css_element_get_namespace_uri(st->iface, st->element, &ns, &found_ns, &er) != GMARK_CSS_OK || !found_ns) {
    return false;
  }
  if (ns_is(&ns, MATHML_NS)) {
    return true;
  }
  const bool html = ns_is(&ns, "http://www.w3.org/1999/xhtml");
  if (!html && !ns_is(&ns, SVG_NS)) {
    return false;
  }
  if (gmark_css_element_get_local_name(st->iface, st->element, &name, &found_name, &er) != GMARK_CSS_OK || !found_name) {
    return false;
  }
  if (html) {
    return name_among(&name, unboxed_html, sizeof unboxed_html / sizeof *unboxed_html);
  }
  if (name_among(&name, svg_keeps, sizeof svg_keeps / sizeof *svg_keeps)) {
    return false;
  }
  if (name.length == 3 && memcmp(name.data, "svg", 3) == 0) {
    /* "The svg element (when it has CSS box layout)": the outermost one; a nested svg is a container that is rendered, and is hoisted like a g */
    GMARK_CSS_Element_Handle parent = NULL;
    GMARK_CSS_String pns;
    bool found_pns = false;
    if (gmark_css_element_get_parent(st->iface, st->element, &parent, &er) == GMARK_CSS_OK && parent &&
        gmark_css_element_get_namespace_uri(st->iface, parent, &pns, &found_pns, &er) == GMARK_CSS_OK && found_pns && ns_is(&pns, SVG_NS)) {
      return false;
    }
  }
  return true;
}

/* The inner type `math` is for MathML boxes: on any other element, and on a pseudo-element, it computes to `flow` (web-platform-tests, css-display/display-math-on-non-mathml-elements and
   display-math-on-pseudo-elements, which the pinned Display 3 lists; Chromium 156 does so, Firefox 158 does not take the value). False where no element is known to ask about. */
static bool math_is_flow(css_state * st) {
  if (st->of_pseudo) {
    return true;
  }
  if (!st->iface || !st->element) {
    return false;
  }
  GMARK_CSS_String ns;
  bool found = false;
  GMARK_CSS_Element_Result er;
  if (gmark_css_element_get_namespace_uri(st->iface, st->element, &ns, &found, &er) != GMARK_CSS_OK) {
    return false;
  }
  return !found || !ns_is(&ns, MATHML_NS);
}

/* MathML Core, "The display: block math and display: inline math value": "For elements that are not MathML elements, if the specified value of display is block math or inline math then the
   computed value is block flow and inline flow respectively. For the mtable element the computed value is block table and inline table respectively. For the mtr element, the computed
   value is table-row. For the mtd element, the computed value is table-cell." Which of the three tabular elements the element is: 'T' (mtable), 'R' (mtr), 'D' (mtd), or 0. */
static char math_tabular(css_state * st) {
  if (!st->iface || !st->element || st->of_pseudo) {
    return 0;
  }
  GMARK_CSS_String ns, name;
  bool found_ns = false, found_name = false;
  GMARK_CSS_Element_Result er;
  if (gmark_css_element_get_namespace_uri(st->iface, st->element, &ns, &found_ns, &er) != GMARK_CSS_OK || !found_ns || !ns_is(&ns, MATHML_NS) ||
      gmark_css_element_get_local_name(st->iface, st->element, &name, &found_name, &er) != GMARK_CSS_OK || !found_name) {
    return 0;
  }
  static const struct { const char * name; char kind; } tabular[] = {{"mtable", 'T'}, {"mtr", 'R'}, {"mtd", 'D'}};
  for (size_t i = 0; i < sizeof tabular / sizeof *tabular; i++) {
    if (name.length == strlen(tabular[i].name) && memcmp(name.data, tabular[i].name, name.length) == 0) {
      return tabular[i].kind;
    }
  }
  return 0;
}

/* The legacy `-webkit-box` and `-webkit-inline-box` (Compatibility Standard; Overflow 4, `continue: -webkit-legacy`: "it only takes effect if the specified value of the display property is
   -webkit-box or -webkit-inline-box and the value of the -webkit-box-orient property is vertical"). Both pinned browsers keep the keyword as the computed value, blockify `-webkit-inline-box`
   to `-webkit-box` and do not blockify the children; and a box of either that is vertical and has a `continue` that clamps (`collapse`, `discard`, `-webkit-legacy`; not Overflow 5's `overflow`, `paginate` and `fragments`) computes to `flow-root`, or `inline-block` for an
   inline-level one (web-platform-tests, css-overflow/parsing/webkit-box-computed.html). */
static GMARK_CSS_Status display_legacy_box(css_state * st, const GMARK_CSS_Value_Set * src, bool inline_level, bool blockify, bool inlinify, GMARK_CSS_Value_Set ** out) {
  const GMARK_CSS_Compute_Context * cc = st->cc;
  const bool vertical = cc->pid[CSS_P_BOX_ORIENT] && kw(css_st_root(st, cc->pid[CSS_P_BOX_ORIENT]), "vertical");
  const GMARK_CSS_Value * more = cc->pid[CSS_P_CONTINUE] ? css_st_root(st, cc->pid[CSS_P_CONTINUE]) : NULL;
  const bool clamps = vertical && more && (kw(more, "collapse") || kw(more, "discard") || kw(more, "-webkit-legacy"));
  const bool still_inline = inlinify || (inline_level && !blockify);
  if (!st->read_only) {
    st->style->legacy_clamp = clamps;
  }
  if (clamps) {
    return emit_keyword(st, still_inline ? "inline-block" : "flow-root", out);
  }
  if (inline_level && !still_inline) {
    return emit_keyword(st, "-webkit-box", out);
  }
  if (inlinify && !inline_level) {
    return emit_keyword(st, "-webkit-inline-box", out);
  }
  *out = gmark_css_value_set_retain(src);
  return GMARK_CSS_OK;
}

/* The words of a `display` that make a container whose in-flow children are blockified flex or grid items (Flexbox 1, 4; Grid; Grid 3: "Grid items are formed and blockified exactly the
   same as in a regular grid container" of a grid lanes container). */
static bool display_makes_items(const char * const * words, size_t n) {
  static const char * const containers[] = {"flex", "inline-flex", "grid", "inline-grid", "grid-lanes", "inline-grid-lanes"};
  for (size_t i = 0; i < n; i++) {
    for (size_t k = 0; k < sizeof containers / sizeof *containers; k++) {
      if (strcmp(words[i], containers[k]) == 0) {
        return true;
      }
    }
  }
  return false;
}

static bool display_is_ruby_internal(const char * word) {
  return strcmp(word, "ruby-base") == 0 || strcmp(word, "ruby-text") == 0 || strcmp(word, "ruby-base-container") == 0 || strcmp(word, "ruby-text-container") == 0;
}

/* What the children of the element are told (the style keeps no parent): written only when the style is being made. */
static void set_inlinifies(css_state * st, bool inlinifies) {
  if (!st->read_only) {
    st->style->inlinifies_children = inlinifies;
  }
}

/* Writing Modes 4, 3.2: "If a box has a different writing-mode value than its parent box (i.e. nearest ancestor without display: contents)". The element's own computed
   `writing-mode` as a number that two styles can compare; 0, `horizontal-tb`, where the registry has no such property. */
static uint8_t writing_mode_of(css_state * st) {
  static const char * const modes[] = {"horizontal-tb", "vertical-rl", "vertical-lr", "sideways-rl", "sideways-lr"};
  const GMARK_CSS_Property_Id id = st->cc->pid[CSS_P_WRITING_MODE];
  const GMARK_CSS_Value * v = id ? css_st_root(st, id) : NULL;
  for (size_t i = 0; v && i < sizeof modes / sizeof *modes; i++) {
    if (kw(v, modes[i])) {
      return (uint8_t)i;
    }
  }
  return 0;
}

/* What the children of the element are told: the writing mode of the nearest box at or above it, which is its own unless it is `display: contents` and so has none. */
static void set_box_writing_mode(css_state * st, uint8_t mode) {
  if (!st->read_only) {
    st->style->box_writing_mode = mode;
  }
}

/* Whether `float` or `position` blockifies the box (Display 3, 2.7): a float, unless the parent is a math box (MathML Core: "The float property does not create floating of elements whose
   parent's computed display value is block math or inline math"), and an absolutely positioned box. */
static bool out_of_flow_blockifies(css_state * st, bool parent_is_math) {
  const GMARK_CSS_Compute_Context * cc = st->cc;
  if (cc->pid[CSS_P_FLOAT] && !parent_is_math) {
    const GMARK_CSS_Value * f = css_st_root(st, cc->pid[CSS_P_FLOAT]);
    if (f && f->kind == GMARK_CSS_VAL_KEYWORD && !kw(f, "none")) {
      return true;
    }
  }
  if (cc->pid[CSS_P_POSITION]) {
    const GMARK_CSS_Value * p = css_st_root(st, cc->pid[CSS_P_POSITION]);
    return kw(p, "absolute") || kw(p, "fixed");
  }
  return false;
}

/* Display 3, 2.7, "Automatic Box Type Transformations", and the specifications that ask for one. Blockification: the root, a floated or absolutely positioned box, a flex or grid item.
   Inlinification: an in-flow box directly contained by a ruby box (Ruby 1, "Anonymous Ruby Box Generation": "Any in-flow boxes directly contained by a ruby container, ruby base
   container, ruby annotation container, ruby base box, or ruby annotation box are inlinified"), by a run-in box (Display 3, run-in layout), or by an inline box that was itself inlinified
   ("it recursively inlinifies all of its in-flow children"). A `display: contents` element has no box, so what it holds is held by its parent's box. */
static GMARK_CSS_Status display_type(css_state * st, const GMARK_CSS_Value_Set * src, bool unpositioned, GMARK_CSS_Value_Set ** out) {
  const GMARK_CSS_Compute_Context * cc = st->cc;
  const GMARK_CSS_Value * v = gmark_css_value_set_root(src);
  const char * words[3] = {NULL, NULL, NULL};
  size_t nw = 0;
  if (!st->read_only) {
    st->style->legacy_clamp = false;
  }
  set_inlinifies(st, false);
  /* the root has no parent box, and so no writing mode to differ from */
  const uint8_t writing_mode = writing_mode_of(st);
  const bool turned = st->parent && writing_mode != st->parent->box_writing_mode;
  set_box_writing_mode(st, writing_mode);
  const bool in_inlinifying = st->parent && st->parent->inlinifies_children;
  if (!display_words(v, words, &nw)) {
    *out = gmark_css_value_set_retain(src);
    return GMARK_CSS_OK;
  }
  if (nw == 1 && strcmp(words[0], "contents") == 0 && contents_is_none(st)) {
    if (!st->read_only) {
      st->style->item_container = false;   /* no box, and nothing under it is an item of anything */
    }
    return emit_keyword(st, "none", out);
  }
  /* CSS Positioned Layout 4, "Top Layer Styling": "If its specified display property is display/contents, it computes to display/block." An element that `contents` makes `none` (a
     replaced element, above) stays so, as in both pinned browsers. It is then a block box of its own: nothing under it is an item of its parent's container. */
  if (nw == 1 && strcmp(words[0], "contents") == 0 && css_st_top_layer_styled(st)) {
    if (!st->read_only) {
      st->style->item_container = false;
    }
    return emit_keyword(st, "block", out);
  }
  /* MathML Core: the tabular elements are tables, rows and cells where the display is of the math kind, whatever MathML box that would have been (Chromium 156 keeps `block math`; the
     page decides). It comes before the blockification below, as `contents` does above: a floated or positioned row is then a layout-internal box that blockification converts. */
  bool converted_row = false;
  if (nw >= 1 && nw <= 2) {
    bool math_display = false;
    for (size_t i = 0; i < nw; i++) {
      math_display = math_display || strcmp(words[i], "math") == 0;
    }
    const char tab = math_display ? math_tabular(st) : 0;
    if (tab == 'R' || tab == 'D') {
      words[0] = tab == 'R' ? "table-row" : "table-cell";
      nw = 1;
      converted_row = true;
    }
    else if (tab == 'T') {
      /* `math` alone is `inline math`: an inline table; `block math` keeps its outer type, and the inner type is the table's */
      if (nw == 1) {
        words[0] = "inline-table";
      }
      for (size_t i = 0; i < nw; i++) {
        words[i] = strcmp(words[i], "math") == 0 ? "table" : words[i];
      }
    }
  }
  /* `-webkit-flex` and `-webkit-inline-flex` are `flex` and `inline-flex` in the computed value */
  if (nw == 1 && strcmp(words[0], "-webkit-flex") == 0) {
    words[0] = "flex";
  }
  else if (nw == 1 && strcmp(words[0], "-webkit-inline-flex") == 0) {
    words[0] = "inline-flex";
  }
  /* whether the children of this element are items of a flex or grid container (Display 3: an element with `display: contents` generates no box, so its children are the items
     of the container above it, through any number of them), remembered in the style for the children's blockification below */
  bool parent_makes_items = false;
  if (st->parent) {
    parent_makes_items = st->parent->item_container;
    if (!parent_makes_items && cc->pid[CSS_P_DISPLAY]) {
      const char * pw[3] = {NULL, NULL, NULL};
      size_t pn = 0;
      if (display_words(gmark_css_value_set_root(st->parent->vals[cc->pid[CSS_P_DISPLAY] - 1]), pw, &pn)) {
        parent_makes_items = display_makes_items(pw, pn);
      }
    }
  }
  const bool is_contents = nw == 1 && strcmp(words[0], "contents") == 0;
  if (!st->read_only) {
    st->style->item_container = display_makes_items(words, nw) || (is_contents && parent_makes_items);
  }
  /* blockification (Display 3, 2.7): a floated, absolutely positioned or root box, and a flex or grid item. MathML Core: "The float property does not create floating of elements whose
     parent's computed display value is block math or inline math, and does not take them out-of-flow", so a float there is no reason to blockify. */
  bool parent_is_math = false;
  if (st->parent && cc->pid[CSS_P_DISPLAY]) {
    const char * pw[3] = {NULL, NULL, NULL};
    size_t pn = 0;
    if (display_words(gmark_css_value_set_root(st->parent->vals[cc->pid[CSS_P_DISPLAY] - 1]), pw, &pn)) {
      for (size_t i = 0; i < pn; i++) {
        parent_is_math = parent_is_math || strcmp(pw[i], "math") == 0;
      }
    }
  }
  bool blockify = st->parent == NULL || parent_makes_items;
  if (!blockify && !unpositioned) {
    blockify = out_of_flow_blockifies(st, parent_is_math);
  }
  /* only an in-flow box is inlinified, and one that is not is blockified: the two do not meet */
  const bool inlinify = in_inlinifying && !blockify;
  if (nw == 1 && (strcmp(words[0], "-webkit-box") == 0 || strcmp(words[0], "-webkit-inline-box") == 0)) {
    return display_legacy_box(st, src, strcmp(words[0], "-webkit-inline-box") == 0, blockify, inlinify, out);
  }
  /* the model: outer (0 inline, 1 block, 2 run-in), inner, list-item */
  enum { OUT_NONE = -1, OUT_INLINE = 0, OUT_BLOCK = 1, OUT_RUNIN = 2 };
  static const char * const inner_words[] = {"flow", "flow-root", "table", "flex", "grid", "ruby", "math", "grid-lanes"};
  int outer = OUT_NONE, inner = -1;
  bool li = false, other = false;
  static const struct { const char * w; int outer; int inner; bool li; } legacy[] = {
    {"inline", OUT_INLINE, 0, false}, {"block", OUT_BLOCK, 0, false}, {"inline-block", OUT_INLINE, 1, false}, {"flow-root", OUT_BLOCK, 1, false},
    {"flex", OUT_BLOCK, 3, false}, {"inline-flex", OUT_INLINE, 3, false}, {"grid", OUT_BLOCK, 4, false}, {"inline-grid", OUT_INLINE, 4, false},
    {"table", OUT_BLOCK, 2, false}, {"inline-table", OUT_INLINE, 2, false}, {"list-item", OUT_BLOCK, 0, true}, {"ruby", OUT_INLINE, 5, false},
    {"math", OUT_INLINE, 6, false}, {"grid-lanes", OUT_BLOCK, 7, false}, {"inline-grid-lanes", OUT_INLINE, 7, false},
    {"run-in", OUT_RUNIN, 0, false}, {"flow", OUT_BLOCK, 0, false}, /* alone, its outside is `block` (Display 3, 2) */
  };
  for (size_t i = 0; i < nw && !other; i++) {
    const char * w = words[i];
    bool matched = false;
    if (nw == 1) {
      for (size_t k = 0; k < sizeof legacy / sizeof *legacy; k++) {
        if (strcmp(w, legacy[k].w) == 0) {
          outer = legacy[k].outer;
          inner = legacy[k].inner;
          li = legacy[k].li;
          matched = true;
          break;
        }
      }
    }
    else if (strcmp(w, "inline") == 0) {
      outer = OUT_INLINE;
      matched = true;
    }
    else if (strcmp(w, "block") == 0) {
      outer = OUT_BLOCK;
      matched = true;
    }
    else if (strcmp(w, "run-in") == 0) {
      outer = OUT_RUNIN;
      matched = true;
    }
    else if (strcmp(w, "list-item") == 0) {
      li = true;
      matched = true;
    }
    else {
      for (size_t k = 0; k < sizeof inner_words / sizeof *inner_words; k++) {
        if (strcmp(w, inner_words[k]) == 0) {
          inner = (int)k;
          matched = true;
        }
      }
    }
    if (!matched) {
      other = true; /* none, contents, a table-internal or ruby-internal box: not a pair */
    }
  }
  if (other) {
    /* the root element is blockified, and `contents` generates no box to be one: it computes to `block` there and nowhere else (a floated, positioned or item `contents` stays) */
    if (is_contents && st->parent == NULL) {
      return emit_keyword(st, "block", out);
    }
    /* `contents` passes on what its parent's box does; a ruby box inlinifies what it holds, unless it is blockified and so no ruby box. Inlinification has no effect on a
       layout-internal box (Display 3, 2.7). */
    set_inlinifies(st, (is_contents && in_inlinifying) || (nw == 1 && display_is_ruby_internal(words[0]) && !blockify));
    if (is_contents) {
      set_box_writing_mode(st, st->parent->box_writing_mode);
    }
    /* Display 3, 2.7: "If a layout-internal box is blockified, its inner display type converts to flow so that it becomes a block container." */
    static const char * const layout_internal[] = {"table-row-group", "table-header-group", "table-footer-group", "table-row", "table-cell",
        "table-column-group", "table-column", "table-caption", "ruby-base", "ruby-text", "ruby-base-container", "ruby-text-container"};
    if (blockify && nw == 1) {
      for (size_t k = 0; k < sizeof layout_internal / sizeof *layout_internal; k++) {
        if (strcmp(words[0], layout_internal[k]) == 0) {
          /* `ruby-base` and `ruby-text` have the inner type `flow` (Display 3, 2, the table of values): see below; a cell and a caption are `flow-root` already */
          const bool flows = strcmp(words[0], "ruby-base") == 0 || strcmp(words[0], "ruby-text") == 0;
          return emit_keyword(st, turned && flows ? "flow-root" : "block", out);
        }
      }
    }
    if (converted_row) {
      return emit_keyword(st, words[0], out);
    }
    *out = gmark_css_value_set_retain(src);
    return GMARK_CSS_OK;
  }
  if (inner < 0) {
    inner = 0;
  }
  if (outer == OUT_NONE) {
    outer = inner == 5 ? OUT_INLINE : OUT_BLOCK;
  }
  if (inner == 6 && math_is_flow(st)) {
    inner = 0;   /* before every other adjustment: the box is a flow box */
  }
  const bool specified_flow = inner == 0;
  if (blockify && outer != OUT_BLOCK) {
    /* Display 3, 2.7: "For legacy reasons, if an inline block box (inline flow-root) is blockified, it becomes a block box (losing its flow-root
       nature)", and "a run-in flow-root box also blockifies to a block box" */
    if (inner == 1) {
      inner = 0;
    }
    outer = OUT_BLOCK;
  }
  if (inlinify && outer != OUT_INLINE) {
    /* "If a block box (block flow) is inlinified, its inner display type is set to flow-root so that it remains a block container." */
    if (outer == OUT_BLOCK && inner == 0) {
      inner = 1;
    }
    outer = OUT_INLINE;
  }
  /* Writing Modes 4, 3.2, of a box whose writing mode is not its parent box's: "if its specified inner display type is flow, then its computed inner display type becomes flow-root".
     That covers the other rule there, that an in-flow `inline` computes to `inline-block`. The inner type is the specified one: an `inline-block` that blockification made a `block`
     stays one. */
  if (turned && specified_flow) {
    inner = 1;
  }
  /* A ruby box inlinifies what it holds, whatever its outer type (a non-inline ruby holds an inline ruby container, which holds the children); so does a run-in box with a flow inner
     type; so does an inline box that is itself held by one of these. A replaced element is no inline box, and nothing in it is a box of its own. */
  set_inlinifies(st, inner == 5 || (outer == OUT_RUNIN && inner == 0) || (inlinify && outer == OUT_INLINE && inner == 0 && !contents_is_none(st)));
  /* the shortest spelling */
  static const struct { int outer; int inner; bool li; const char * w; } shortest[] = {
    {OUT_INLINE, 0, false, "inline"}, {OUT_BLOCK, 0, false, "block"}, {OUT_BLOCK, 1, false, "flow-root"}, {OUT_INLINE, 1, false, "inline-block"},
    {OUT_BLOCK, 3, false, "flex"}, {OUT_INLINE, 3, false, "inline-flex"}, {OUT_BLOCK, 4, false, "grid"}, {OUT_INLINE, 4, false, "inline-grid"},
    {OUT_BLOCK, 2, false, "table"}, {OUT_INLINE, 2, false, "inline-table"}, {OUT_INLINE, 5, false, "ruby"}, {OUT_BLOCK, 0, true, "list-item"},
    {OUT_RUNIN, 0, false, "run-in"}, {OUT_BLOCK, 7, false, "grid-lanes"}, {OUT_INLINE, 7, false, "inline-grid-lanes"},
    {OUT_INLINE, 6, false, "math"},
  };
  for (size_t k = 0; k < sizeof shortest / sizeof *shortest; k++) {
    if (shortest[k].outer == outer && shortest[k].inner == inner && shortest[k].li == li) {
      if (nw == 1 && v->kind == GMARK_CSS_VAL_KEYWORD && strcmp(v->text.data, shortest[k].w) == 0) {
        *out = gmark_css_value_set_retain(src);
        return GMARK_CSS_OK;
      }
      return emit_keyword(st, shortest[k].w, out);
    }
  }
  static const char * const outer_words[] = {"inline", "block", "run-in"};
  ab a;
  GMARK_CSS_Status s = ab_open(&a, st);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  const size_t n = li ? 3 : 2;
  GMARK_CSS_Value * kids = css_vb_values(&a.vb, n);
  GMARK_CSS_Value * root = css_vb_value(&a.vb);
  if (kids && root) {
    css_v_keyword(&a.vb, &kids[0], outer_words[outer]);
    css_v_keyword(&a.vb, &kids[1], inner_words[inner]);
    if (li) {
      css_v_keyword(&a.vb, &kids[2], "list-item");
    }
    css_v_list(root, kids, n, GMARK_CSS_SEP_SPACE);
  }
  return ab_close(&a, root, NULL, NULL, out);
}

/* Ruby 1, "ruby-position": whether a `ruby-text` child of the element, whose computed `display` this is, is an inter-character annotation. The annotation's container is the
   element when it is a `ruby-text-container`, and otherwise an anonymous box in it (or in an anonymous ruby in it), which inherits the element's `ruby-position`. "If the writing
   mode of the enclosing ruby container is vertical, this value has the same effect as over": that is the writing mode of the box above a `ruby-text-container`, and otherwise the
   element's own, which is what an anonymous ruby container in it inherits. */
static GMARK_CSS_Status annotations_turn(css_state * st, const GMARK_CSS_Value * display, bool * turn) {
  const GMARK_CSS_Property_Id position = st->cc->pid[CSS_P_RUBY_POSITION];
  const char * words[3] = {NULL, NULL, NULL};
  size_t n = 0;
  *turn = false;
  if (!position || !display_words(display, words, &n)) {
    return GMARK_CSS_OK;
  }
  if (n == 1 && strcmp(words[0], "contents") == 0) {
    *turn = st->parent && st->parent->annotations_vertical;   /* no box: its children are in its parent's */
    return GMARK_CSS_OK;
  }
  bool cycle = false;
  const GMARK_CSS_Status status = css_st_ensure(st, position, &cycle);
  if (status != GMARK_CSS_OK || cycle || !kw(css_st_root(st, position), "inter-character")) {
    return status;
  }
  const bool container = n == 1 && strcmp(words[0], "ruby-text-container") == 0 && st->parent;
  *turn = (container ? st->parent->box_writing_mode : st->style->box_writing_mode) == GMARK_CSS_WRITING_MODE_HORIZONTAL_TB;
  return GMARK_CSS_OK;
}

static bool display_same(const GMARK_CSS_Value * a, const GMARK_CSS_Value * b) {
  const char * wa[3] = {NULL, NULL, NULL}, * wb[3] = {NULL, NULL, NULL};
  size_t na = 0, nb = 0;
  if (!display_words(a, wa, &na) || !display_words(b, wb, &nb) || na != nb) {
    return false;
  }
  for (size_t i = 0; i < na; i++) {
    if (strcmp(wa[i], wb[i]) != 0) {
      return false;
    }
  }
  return true;
}

/* Positioned Layout 3, "Calculating the Static Position and the Static-Position Rectangle": "Finding the static position and the static-position rectangle assumes that both float and
   clear (as well as position) have their initial values, and can consequently require assuming a different hypothetical value for display as well." The computed `display` of a box that
   is floated or positioned is already blockified, so the value the box would have had is made again, without them, and kept where it differs. A box that is blockified anyway (the root,
   a flex or grid item) has the one value. */
static GMARK_CSS_Status make_static_display(css_state * st, const GMARK_CSS_Value_Set * src, const GMARK_CSS_Value_Set * computed) {
  gmark_css_value_set_free(st->style->static_display);
  st->style->static_display = NULL;
  GMARK_CSS_Value_Set * made = NULL;
  st->read_only = true;
  const GMARK_CSS_Status status = display_type(st, src, true, &made);
  st->read_only = false;
  if (status == GMARK_CSS_OK && !display_same(gmark_css_value_set_root(made), gmark_css_value_set_root(computed))) {
    st->style->static_display = made;
  }
  else {
    gmark_css_value_set_free(made);
  }
  return status;
}

static GMARK_CSS_Status display_box(css_state * st, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  GMARK_CSS_Status status = display_type(st, src, false, out);
  if (status == GMARK_CSS_OK && !st->read_only) {
    status = make_static_display(st, src, *out);
    if (status != GMARK_CSS_OK) {
      gmark_css_value_set_free(*out);
      *out = NULL;
    }
  }
  if (status == GMARK_CSS_OK && !st->read_only) {
    bool turn = false;
    status = annotations_turn(st, gmark_css_value_set_root(*out), &turn);
    st->style->annotations_vertical = turn;
  }
  return status;
}

/* Overflow 5, "Styling of fragments": "Specifying other values of display, position, or float is permitted, but is not allowed to change the inner display type. (Since continue only
   applies to block containers, flex containers, and grid containers). Issue: Need to specify exactly how this works". What a rule of the fragment box says is read for its outer type; the inner one, and
   whether it is a list item, are the element's (css_style.h, GMARK_CSS_Style_Options::fragment_element, has the reading). `*made` is the value to go on with. */
static GMARK_CSS_Status display_of_fragment(css_state * st, const GMARK_CSS_Value_Set * src, const GMARK_CSS_Value_Set * of_element, GMARK_CSS_Value_Set ** made) {
  static const struct { const char * w; const char * as_inline; const char * as_block; } boxes[] = {
    {"block", "inline-block", "block"}, {"flow-root", "inline-block", "flow-root"}, {"inline-block", "inline-block", "flow-root"}, {"flex", "inline-flex", "flex"},
    {"inline-flex", "inline-flex", "flex"}, {"grid", "inline-grid", "grid"}, {"inline-grid", "inline-grid", "grid"}, {"grid-lanes", "inline-grid-lanes", "grid-lanes"},
    {"inline-grid-lanes", "inline-grid-lanes", "grid-lanes"}, {"-webkit-box", "-webkit-inline-box", "-webkit-box"}, {"-webkit-inline-box", "-webkit-inline-box", "-webkit-box"},
  };
  static const char * const no_outer[] = {"contents", "run-in", "table-row-group", "table-header-group", "table-footer-group", "table-row", "table-cell", "table-column-group", "table-column",
      "table-caption", "ruby-base", "ruby-text", "ruby-base-container", "ruby-text-container"};
  const char * said[3] = {NULL, NULL, NULL}, * own[3] = {NULL, NULL, NULL};
  size_t ns = 0, no = 0;
  *made = gmark_css_value_set_retain(of_element);
  if (!display_words(gmark_css_value_set_root(src), said, &ns) || !display_words(gmark_css_value_set_root(of_element), own, &no)) {
    return GMARK_CSS_OK;
  }
  bool in_line = false, block = false, item = false;
  for (size_t i = 0; i < ns; i++) {
    if (strcmp(said[i], "none") == 0) {
      gmark_css_value_set_free(*made);
      *made = gmark_css_value_set_retain(src);
      return GMARK_CSS_OK;
    }
    if (name_among(&(GMARK_CSS_String){said[i], strlen(said[i])}, no_outer, sizeof no_outer / sizeof *no_outer)) {
      return GMARK_CSS_OK;
    }
    block = block || strcmp(said[i], "block") == 0;
    in_line = in_line || strncmp(said[i], "inline", 6) == 0 || strncmp(said[i], "-webkit-inline", 14) == 0;
    item = item || (ns == 1 && (strcmp(said[i], "ruby") == 0 || strcmp(said[i], "math") == 0));   /* the two whose outer type is `inline` when none is said */
  }
  in_line = !block && (in_line || item);
  const char * as = NULL;
  if (no == 1) {
    for (size_t i = 0; i < sizeof boxes / sizeof *boxes && !as; i++) {
      as = strcmp(own[0], boxes[i].w) == 0 ? (in_line ? boxes[i].as_inline : boxes[i].as_block) : NULL;
    }
  }
  bool list_item = false;
  for (size_t i = 0; i < no; i++) {
    list_item = list_item || strcmp(own[i], "list-item") == 0;
  }
  if (!as && !list_item) {
    return GMARK_CSS_OK;   /* a table, a ruby or math box, or no box: `continue` does not apply to it */
  }
  gmark_css_value_set_free(*made);
  *made = NULL;
  if (as) {
    return emit_keyword(st, as, made);
  }
  bool root = in_line;   /* an inline list item is a block container only with the inner type `flow-root` */
  for (size_t i = 0; i < no; i++) {
    root = root || strcmp(own[i], "flow-root") == 0;
  }
  if (!in_line && !root) {
    return emit_keyword(st, "list-item", made);
  }
  ab a;
  const GMARK_CSS_Status s = ab_open(&a, st);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  GMARK_CSS_Value * kids = css_vb_values(&a.vb, 3);
  GMARK_CSS_Value * list = css_vb_value(&a.vb);
  if (kids && list) {
    css_v_keyword(&a.vb, &kids[0], in_line ? "inline" : "block");
    css_v_keyword(&a.vb, &kids[1], "flow-root");
    css_v_keyword(&a.vb, &kids[2], "list-item");
    css_v_list(list, kids, 3, GMARK_CSS_SEP_SPACE);
  }
  return ab_close(&a, list, NULL, NULL, made);
}

static GMARK_CSS_Status algo_display(css_state * st, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  const GMARK_CSS_Property_Id display = st->cc->pid[CSS_P_DISPLAY];
  const GMARK_CSS_Computed_Style * of_element = display ? css_block_fragment_element(st->block) : NULL;
  if (of_element && of_element->vals[display - 1] && css_block_fragment_declares(st->block, display, NULL, 0)) {
    GMARK_CSS_Value_Set * made = NULL;
    GMARK_CSS_Status fs = display_of_fragment(st, src, of_element->vals[display - 1], &made);
    if (fs == GMARK_CSS_OK) {
      fs = display_box(st, made, out);
    }
    gmark_css_value_set_free(made);
    return fs;
  }
  return display_box(st, src, out);
}

/* Ruby 1, "Bidi Reordering": "Bidi isolation is forced on all internal ruby boxes and the ruby container: the normal and embed values of unicode-bidi compute to isolate, and bidi-override
   computes to isolate-override." What box the element generates is its computed `display`. */
static GMARK_CSS_Status algo_bidi(css_state * st, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  const GMARK_CSS_Value * v = gmark_css_value_set_root(src);
  const char * forced = v && (kw(v, "normal") || kw(v, "embed")) ? "isolate" : v && kw(v, "bidi-override") ? "isolate-override" : NULL;
  if (forced && st->cc->pid[CSS_P_DISPLAY]) {
    const char * words[3] = {NULL, NULL, NULL};
    size_t n = 0;
    if (display_words(css_st_root(st, st->cc->pid[CSS_P_DISPLAY]), words, &n)) {
      for (size_t i = 0; i < n; i++) {
        if (strcmp(words[i], "ruby") == 0 || display_is_ruby_internal(words[i])) {
          return emit_keyword(st, forced, out);
        }
      }
    }
  }
  *out = gmark_css_value_set_retain(src);
  return GMARK_CSS_OK;
}

/* CSS Positioned Layout 3: "A position value of absolute or fixed blockifies the box, causes float to compute to none, and forces the box to establish an
   independent formatting context." */
static GMARK_CSS_Status algo_float(css_state * st, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  const GMARK_CSS_Value * p = st->cc->pid[CSS_P_POSITION] ? css_st_root(st, st->cc->pid[CSS_P_POSITION]) : NULL;
  if (p && (kw(p, "absolute") || kw(p, "fixed"))) {
    const GMARK_CSS_Value * f = gmark_css_value_set_root(src);
    if (f && f->kind == GMARK_CSS_VAL_KEYWORD && kw(f, "none")) {
      *out = gmark_css_value_set_retain(src);
      return GMARK_CSS_OK;
    }
    return emit_keyword(st, "none", out);
  }
  *out = gmark_css_value_set_retain(src);
  return GMARK_CSS_OK;
}

/* Color 4, 4.4 and 15.5: "The currentcolor keyword computes to itself. In the color property, the used value of currentcolor is the resolved inherited value." The computed value of `color` keeps the
   keyword (and `light-dark()` is resolved to its branch, which may be it); its used value is the parent's, which the style records (gmark_css_computed_used_color()). */
static GMARK_CSS_Status algo_color(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  return bytype(st, id, src, out);
}

/// The number a calculation stands for in an <alpha-value> slot: a calculation of percentages (type percentage) counts 100% as 1, one of numbers is the number. False
/// when it cannot be resolved without an element (a unit) or mixes the two types.
static bool opacity_math(css_state * st, const GMARK_CSS_Value * v, double * n) {
  GMARK_CSS_Math_Env env;
  memset(&env, 0, sizeof env);
  env.has_percent_basis = true;
  env.percent_basis = 100.0;
  bool resolved = false;
  double value = 0.0;
  GMARK_Allocator alloc = st->cc->alloc;
  if (gmark_css_math_resolve(v->math, &env, &alloc, &value, &resolved) != GMARK_CSS_OK || !resolved) {
    return false;
  }
  const GMARK_CSS_Math_Type * t = &v->math->type;
  bool other = false;
  for (int i = 0; i < GMARK_CSS_MATH_BASE_COUNT; i++) {
    if (i != GMARK_CSS_MATH_BASE_PERCENT && t->exponent[i] != 0) {
      other = true;
    }
  }
  if (other || t->exponent[GMARK_CSS_MATH_BASE_PERCENT] > 1 || t->exponent[GMARK_CSS_MATH_BASE_PERCENT] < 0) {
    return false;
  }
  *n = t->exponent[GMARK_CSS_MATH_BASE_PERCENT] == 1 ? value / 100.0 : value;
  return true;
}

static GMARK_CSS_Status algo_opacity(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  GMARK_CSS_Value_Set * bt = NULL;
  GMARK_CSS_Status s = bytype(st, id, src, &bt);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  const GMARK_CSS_Value * b = gmark_css_value_set_root(bt);
  const uint32_t written = b ? b->flags & GMARK_CSS_VFLAG_WRITTEN_SMALL : 0;
  double n;
  if (is_pct(b)) {
    n = b->number / 100.0;
  }
  else if (is_number(b)) {
    n = b->number;
  }
  else if (is_math(b) && opacity_math(st, b, &n)) {
    /* a calculation of percentages (min(50%, 60%), clamp(50%, 0%, 70%)) is a number here: Color 4's <alpha-value> is "<number> | <percentage>", and both
       pinned browsers write 0.5 (tools/conformance/css_browser_answers.jsonl, cases opacity.*) */
  }
  else {
    *out = bt;
    return GMARK_CSS_OK;
  }
  gmark_css_value_set_free(bt);
  n = gmark_css_math_clamp(n, 0.0, 1.0);
  return emit_flagged_number(st, n, false, written, out);
}

/* Text 3: the computed value of `word-spacing` is "an absolute length", and `normal` is no additional spacing, which is zero. */
static GMARK_CSS_Status algo_word_spacing(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  GMARK_CSS_Value_Set * bt = NULL;
  GMARK_CSS_Status s = bytype(st, id, src, &bt);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  if (kw(gmark_css_value_set_root(bt), "normal")) {
    gmark_css_value_set_free(bt);
    return emit_dimension(st, 0.0, GMARK_CSS_UNIT_PX, out);
  }
  *out = bt;
  return GMARK_CSS_OK;
}

/* Text 4: the value `normal` of `letter-spacing` is "no additional spacing" and the browsers and the tests of the pin write a zero length as `normal`. */
static GMARK_CSS_Status algo_letter_spacing(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  GMARK_CSS_Value_Set * bt = NULL;
  GMARK_CSS_Status s = bytype(st, id, src, &bt);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  const GMARK_CSS_Value * b = gmark_css_value_set_root(bt);
  if (b && b->kind == GMARK_CSS_VAL_DIMENSION && b->number == 0.0 && !(b->flags & GMARK_CSS_VFLAG_MATH)) {
    gmark_css_value_set_free(bt);
    return emit_keyword(st, "normal", out);
  }
  *out = bt;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status algo_zoom(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  GMARK_CSS_Value_Set * bt = NULL;
  GMARK_CSS_Status s = bytype(st, id, src, &bt);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  const GMARK_CSS_Value * b = gmark_css_value_set_root(bt);
  /* CSS Viewport 1 (pinned), zoom: "A 0 value is treated as if it was 1." and "A 0 percentage is treated as if it was 100%."; the computed value line ("as specified, but with
     <percentage> converted to the equivalent <number>") is silent on whether that is written, so the answer both pinned browsers give decides (recorded case zoom.2): 1. `normal` is in
     neither the pin nor the grammar; both browsers accept it as 1 (recorded case zoom.1). The effective zoom, the product down the tree, is css_compute.c's (effective_zoom_of()). */
  if (kw(b, "normal") || (b && (is_pct(b) || is_number(b)) && b->number == 0.0)) {
    gmark_css_value_set_free(bt);
    return emit_number(st, 1.0, false, out);
  }
  if (is_pct(b)) {
    const double n = b->number / 100.0;
    gmark_css_value_set_free(bt);
    return emit_number(st, n, false, out);
  }
  *out = bt;
  return GMARK_CSS_OK;
}

/* Positioned Layout 4 (served 2026-10-30), overlay: "none | auto"; the computed value is "as specified", but `auto` is the state of the top layer: an element that is not in it
   has `none`. Both pinned browsers write none for an element that is not in the top layer (recorded case overlay.1). The `* { overlay: none !important }` of the sheet of the CSS modules
   says so of a document that has the sheet; this says it of one that does not. A transition's value is taken as it is (css_anim_sample.c): it holds `auto` on the way out. */
static GMARK_CSS_Status algo_overlay(css_state * st, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  const GMARK_CSS_Value * v = gmark_css_value_set_root(src);
  if (kw(v, "auto")) {
    /* the user agent's rule targets the element, never a pseudo-element of it (a `::backdrop` is styled as the top layer styles without it, css_st_top_layer_styled()) */
    bool in_top_layer = false;
    if (!st->of_pseudo && st->iface && st->element && gmark_css_element_has(st->iface, GMARK_CSS_ELEMENT_CB_TOP_LAYER)) {
      const GMARK_CSS_Status s = gmark_css_element_get_top_layer(st->iface, st->element, &in_top_layer, NULL);
      if (s != GMARK_CSS_OK) {
        return css_st_fail(st, s, "top_layer", NULL);
      }
    }
    if (!in_top_layer) {
      return emit_keyword(st, "none", out);
    }
  }
  *out = gmark_css_value_set_retain(src);
  return GMARK_CSS_OK;
}

/// MathML Core, "The math-depth property": `auto-add` is the inherited value plus one where the inherited `math-style` is `compact`, `add(<integer>)` the inherited value plus the integer,
/// an integer itself. A calculation (`calc(3 * 4 - 5)`, in `add()` too) is its integer first (Values 4, rounded to the nearest).
static GMARK_CSS_Status algo_math_depth(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  const double parent = math_depth_of(css_st_parent_root(st, id));
  const GMARK_CSS_Value * v = gmark_css_value_set_root(src);
  if (kw(v, "auto-add")) {
    const GMARK_CSS_Value * ps = st->cc->pid[CSS_P_MATH_STYLE] ? css_st_parent_root(st, st->cc->pid[CSS_P_MATH_STYLE]) : NULL;
    return emit_number(st, kw(ps, "compact") ? parent + 1.0 : parent, true, out);
  }
  GMARK_CSS_Value_Set * bt = NULL;
  const GMARK_CSS_Status s = bytype(st, id, src, &bt);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  v = gmark_css_value_set_root(bt);
  GMARK_CSS_Status r;
  if (v && v->kind == GMARK_CSS_VAL_FUNCTION && v->child_count == 1 && is_number(&v->children[0])) {
    r = emit_number(st, parent + v->children[0].number, true, out);
  }
  else if (is_number(v)) {
    r = emit_number(st, v->number, true, out);
  }
  else {
    r = css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, NULL, "a math-depth that is not auto-add, add() or an integer");
  }
  gmark_css_value_set_free(bt);
  return r;
}

static GMARK_CSS_Status algo_text_align(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  const GMARK_CSS_Value * v = gmark_css_value_set_root(src);
  if (!kw(v, "match-parent")) {
    *out = gmark_css_value_set_retain(src);
    return GMARK_CSS_OK;
  }
  /* match-parent: the parent's value, with start and end made left and right by the parent's direction (Text 4, 7.1) */
  if (!st->parent) {
    return emit_keyword(st, "start", out);
  }
  const GMARK_CSS_Value * pv = css_st_parent_root(st, id);
  const bool rtl = st->parent->flow.direction == GMARK_CSS_DIRECTION_RTL;
  if (kw(pv, "start")) {
    return emit_keyword(st, rtl ? "right" : "left", out);
  }
  if (kw(pv, "end")) {
    return emit_keyword(st, rtl ? "left" : "right", out);
  }
  *out = gmark_css_value_set_retain(css_st_parent_get(st, id));
  return GMARK_CSS_OK;
}

static bool voice_keyword_is(const GMARK_CSS_Value * v, const char * word) {
  return v->kind == GMARK_CSS_VAL_KEYWORD && strlen(word) == v->text.length && memcmp(v->text.data, word, v->text.length) == 0;
}

/* CSS Speech 1, voice-pitch and voice-range: "one of the predefined pitch keywords if only the keyword is specified by itself, otherwise an absolute
   frequency calculated by converting the keyword value (if any) to a fixed frequency based on the current voice-family and by applying the specified
   relative offset (if any)". The value is a sequence of its components (the grammar is `||` and `&&` of them, so even one keyword is a sequence of
   one). A keyword by itself is its own computed value; a frequency with `absolute` is already an absolute frequency (in hertz, as every frequency
   computes); a keyword or an offset with the other needs the frequency table of the voice, which the environment does not have. */
static GMARK_CSS_Status algo_voice_pitch(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  const GMARK_CSS_Value * v = gmark_css_value_set_root(src);
  if (v && v->kind == GMARK_CSS_VAL_KEYWORD) {
    *out = gmark_css_value_set_retain(src);
    return GMARK_CSS_OK;
  }
  if (v && v->kind == GMARK_CSS_VAL_DIMENSION && gmark_css_unit_type(v->unit) == GMARK_CSS_UNIT_TYPE_FREQUENCY) {
    return bytype(st, id, src, out);   /* a frequency: "Computed absolute frequencies that are negative are clamped to zero Hertz" is the grammar's [0Hz,inf] */
  }
  if (v && v->child_count == 1 && v->children[0].kind == GMARK_CSS_VAL_KEYWORD) {
    *out = gmark_css_value_set_retain(src);   /* the keyword by itself */
    return GMARK_CSS_OK;
  }
  if (v && v->child_count == 2) {
    const GMARK_CSS_Value * a = &v->children[0];
    const GMARK_CSS_Value * b = &v->children[1];
    if ((a->kind == GMARK_CSS_VAL_DIMENSION && voice_keyword_is(b, "absolute")) || (b->kind == GMARK_CSS_VAL_DIMENSION && voice_keyword_is(a, "absolute"))) {
      return bytype(st, id, src, out);   /* an absolute frequency */
    }
  }
  return css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, st->cc->meta[id - 1].name,
      "a pitch keyword with an offset, or an offset by itself, needs the frequency table of the voice");
}

static GMARK_CSS_Status algo_voice_balance(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  const GMARK_CSS_Value * v = gmark_css_value_set_root(src);
  double n;
  if (kw(v, "left")) {
    n = -100.0;
  }
  else if (kw(v, "center")) {
    n = 0.0;
  }
  else if (kw(v, "right")) {
    n = 100.0;
  }
  else if (kw(v, "leftwards") || kw(v, "rightwards")) {
    const GMARK_CSS_Value * pv = css_st_parent_root(st, id);
    const double base = is_number(pv) ? pv->number : 0.0;
    n = base + (kw(v, "leftwards") ? -20.0 : 20.0);
  }
  else {
    GMARK_CSS_Value_Set * bt = NULL;
    GMARK_CSS_Status s = bytype(st, id, src, &bt);
    if (s != GMARK_CSS_OK) {
      return s;
    }
    const GMARK_CSS_Value * b = gmark_css_value_set_root(bt);
    n = is_number(b) ? b->number : 0.0;
    gmark_css_value_set_free(bt);
  }
  return emit_number(st, gmark_css_math_clamp(n, -100.0, 100.0), false, out);
}

/* CSS Speech 1, 6.1, voice-volume: "silent, or a keyword value and optionally also a decibel offset (if not zero)". A <decibel> is "a change (positive or
   negative) relative to the given keyword value, or otherwise to the inherited volume level"; "When the inherited volume level is silent, this voice-volume
   resolves to silent too, regardless of the specified <decibel> value"; and when the inherited value already has an offset "the decibel values are combined
   additively". So an offset by itself is the inherited keyword with the sum of the offsets, and a keyword with an offset is that keyword and that offset. */
/// Whether a voice-family item is a voice name written as identifiers (an identifier, or a space list of them) and not a `<generic-voice>`, whose gender is a keyword.
static bool voice_name_run(const GMARK_CSS_Value * v) {
  /* a run of identifiers is always a list (one identifier is a list of one), which is how the grammar builds `<custom-ident>+` */
  if (v->kind != GMARK_CSS_VAL_LIST || v->separator != GMARK_CSS_SEP_SPACE || v->child_count == 0) {
    return false;
  }
  for (size_t i = 0; i < v->child_count; i++) {
    if (v->children[i].kind != GMARK_CSS_VAL_CUSTOM_IDENT) {
      return false;
    }
  }
  return true;
}

/// `voice-family` (Speech 1, 11.1): "If a sequence of identifiers is given as a voice name, the computed value is the name converted to a string by joining all the identifiers in
/// the sequence by single spaces." The other items are kept (a string, a `<generic-voice>`). `preserve` "behaves as inherit when applied to the root element": at the root it is the
/// inherited value, which there is the initial one.
static GMARK_CSS_Status voice_family_names(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  const GMARK_CSS_Value * root = gmark_css_value_set_root(src);
  if (!root) {
    *out = gmark_css_value_set_retain(src);
    return GMARK_CSS_OK;
  }
  if (!st->parent && kw(root, "preserve")) {
    *out = gmark_css_value_set_retain(css_st_parent_get(st, id));
    return GMARK_CSS_OK;
  }
  const bool comma = root->kind == GMARK_CSS_VAL_LIST && root->separator == GMARK_CSS_SEP_COMMA;
  const size_t n = comma ? root->child_count : 1;
  const GMARK_CSS_Value * items = comma ? root->children : root;
  bool any = false;
  for (size_t i = 0; i < n && !any; i++) {
    any = voice_name_run(&items[i]);
  }
  if (!any) {
    *out = gmark_css_value_set_retain(src);
    return GMARK_CSS_OK;
  }
  ab a;
  GMARK_CSS_Status s = ab_open(&a, st);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  GMARK_CSS_Value * kids = css_vb_values(&a.vb, n);
  for (size_t i = 0; kids && i < n; i++) {
    const GMARK_CSS_Value * it = &items[i];
    if (!voice_name_run(it)) {
      kids[i] = *it;
      continue;
    }
    const size_t parts = it->kind == GMARK_CSS_VAL_LIST ? it->child_count : 1;
    size_t length = 0;
    for (size_t k = 0; k < parts; k++) {
      length += (it->kind == GMARK_CSS_VAL_LIST ? it->children[k].text.length : it->text.length) + (k ? 1 : 0);
    }
    char * joined = gmark_allocator_calloc(&st->cc->alloc, length + 1, 1);
    if (!joined) {
      css_vb_fail(&a.vb, GMARK_CSS_E_OOM);
      break;
    }
    size_t at = 0;
    for (size_t k = 0; k < parts; k++) {
      const GMARK_CSS_Value * word = it->kind == GMARK_CSS_VAL_LIST ? &it->children[k] : it;
      if (k) {
        joined[at++] = ' ';
      }
      memcpy(joined + at, word->text.data, word->text.length);
      at += word->text.length;
    }
    kids[i].kind = GMARK_CSS_VAL_STRING;
    kids[i].interp = GMARK_CSS_INTERP_DISCRETE;
    kids[i].text.data = css_vb_str(&a.vb, joined, length);
    kids[i].text.length = kids[i].text.data ? length : 0;
    gmark_allocator_free(&st->cc->alloc, joined);
  }
  GMARK_CSS_Value * top = kids && comma ? css_vb_value(&a.vb) : kids;
  if (top && comma) {
    css_v_list(top, kids, n, GMARK_CSS_SEP_COMMA);
  }
  return ab_close(&a, top, src, NULL, out);
}

/* The integer of a `<generic-voice>` is computed as any integer is (a calculation of one is its number), so the values go through the by-type computation first and the names are
   joined in what it gives. The result holds on to the set it was made from. */
static GMARK_CSS_Status algo_voice_family(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  GMARK_CSS_Value_Set * bt = NULL;
  GMARK_CSS_Status s = bytype(st, id, src, &bt);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  s = voice_family_names(st, id, bt, out);
  gmark_css_value_set_free(bt);
  return s;
}

static GMARK_CSS_Status algo_voice_volume(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  const GMARK_CSS_Value * v = gmark_css_value_set_root(src);
  if (!v) {
    *out = gmark_css_value_set_retain(src);
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Value * level = NULL;
  double offset = 0.0;
  if (v->kind == GMARK_CSS_VAL_KEYWORD) {
    level = v;
  }
  else if (v->kind == GMARK_CSS_VAL_DIMENSION) {
    offset = v->number;
  }
  else {
    for (size_t i = 0; i < v->child_count; i++) {
      if (v->children[i].kind == GMARK_CSS_VAL_KEYWORD) {
        level = &v->children[i];
      }
      else if (v->children[i].kind == GMARK_CSS_VAL_DIMENSION) {
        offset = v->children[i].number;
      }
    }
  }
  if (level && kw(level, "silent")) {
    return emit_keyword(st, "silent", out);
  }
  const char * word = NULL;
  char buf[24];
  if (!level) {
    /* an offset by itself: the inherited level (medium, the initial value, at the root) */
    const GMARK_CSS_Value * pv = css_st_parent_root(st, id);
    const GMARK_CSS_Value * plevel = NULL;
    double poffset = 0.0;
    if (pv && pv->kind == GMARK_CSS_VAL_KEYWORD) {
      plevel = pv;
    }
    else if (pv) {
      for (size_t i = 0; i < pv->child_count; i++) {
        if (pv->children[i].kind == GMARK_CSS_VAL_KEYWORD) {
          plevel = &pv->children[i];
        }
        else if (pv->children[i].kind == GMARK_CSS_VAL_DIMENSION) {
          poffset = pv->children[i].number;
        }
      }
    }
    if (plevel && kw(plevel, "silent")) {
      return emit_keyword(st, "silent", out);
    }
    if (plevel && plevel->text.length < sizeof buf) {
      memcpy(buf, plevel->text.data, plevel->text.length);
      buf[plevel->text.length] = '\0';
      word = buf;
    }
    else {
      word = "medium";
    }
    offset += poffset;
  }
  else if (level->text.length < sizeof buf) {
    memcpy(buf, level->text.data, level->text.length);
    buf[level->text.length] = '\0';
    word = buf;
  }
  else {
    word = "medium";
  }
  if (offset == 0.0) {
    return emit_keyword(st, word, out);
  }
  ab a;
  GMARK_CSS_Status s = ab_open(&a, st);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  GMARK_CSS_Value * kids = css_vb_values(&a.vb, 2);
  GMARK_CSS_Value * root = css_vb_value(&a.vb);
  if (kids && root) {
    css_v_keyword(&a.vb, &kids[0], word);
    css_v_dimension(&kids[1], offset, GMARK_CSS_UNIT_DB);
    css_v_list(root, kids, 2, GMARK_CSS_SEP_SPACE);
  }
  return ab_close(&a, root, NULL, NULL, out);
}

static GMARK_CSS_Status algo_wrap_flow(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  (void)id;
  /* as specified, except for an element whose float is not none: auto */
  const GMARK_CSS_Value * f = st->cc->pid[CSS_P_FLOAT] ? css_st_root(st, st->cc->pid[CSS_P_FLOAT]) : NULL;
  if (f && f->kind == GMARK_CSS_VAL_KEYWORD && !kw(f, "none")) {
    return emit_keyword(st, "auto", out);
  }
  *out = gmark_css_value_set_retain(src);
  return GMARK_CSS_OK;
}

/* Whether the element has layout containment (Contain 2): `contain: layout`, `content` or `strict`, or a `content-visibility` of `auto` ("changes the used value of the contain property so as to turn
   on layout containment, style containment, and paint containment") or `hidden` (an element that skips its contents has them too). */
static bool layout_contained(css_state * st) {
  const GMARK_CSS_Property_Id contain = st->cc->pid[CSS_P_CONTAIN], visibility = st->cc->pid[CSS_P_CONTENT_VISIBILITY];
  const GMARK_CSS_Value * v = visibility ? css_st_root(st, visibility) : NULL;
  if (v && (kw(v, "auto") || kw(v, "hidden"))) {
    return true;
  }
  v = contain ? css_st_root(st, contain) : NULL;
  if (!v) {
    return false;
  }
  if (v->kind == GMARK_CSS_VAL_LIST) {
    for (size_t i = 0; i < v->child_count; i++) {
      if (kw(&v->children[i], "layout")) {
        return true;
      }
    }
    return false;
  }
  return kw(v, "layout") || kw(v, "content") || kw(v, "strict");
}

/* Overflow 5, "Fragmentation of overflow": "On elements or pseudo-elements with layout containment, if the specified value is auto or fragments then the computed value is overflow. ... Otherwise,
   if the specified value is fragments, on a page the computed value is paginate" (no page box is styled by this layer) "Otherwise, the computed value is the specified value". `auto` is no value of
   the grammar in the pin, whose initial value is Overflow 4's `normal`. */
static GMARK_CSS_Status algo_continue(css_state * st, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  if (kw(gmark_css_value_set_root(src), "fragments") && layout_contained(st)) {
    return emit_keyword(st, "overflow", out);
  }
  *out = gmark_css_value_set_retain(src);
  return GMARK_CSS_OK;
}

/* ---- shapes of values --------------------------------------------------------------------------------------- */

#define FLAT_MAX 64u

/// The leaves of a value in order, whatever lists they are nested in.
static GMARK_CSS_Status flatten(css_state * st, const GMARK_CSS_Value * root, const GMARK_CSS_Value ** leaves, size_t * n) {
  struct { const GMARK_CSS_Value * node; size_t i; } stack[32];
  size_t sp = 0;
  *n = 0;
  if (!root) {
    return GMARK_CSS_OK;
  }
  if (root->kind != GMARK_CSS_VAL_LIST || (root->flags & GMARK_CSS_VFLAG_MATH)) {
    leaves[(*n)++] = root;
    return GMARK_CSS_OK;
  }
  stack[sp].node = root;
  stack[sp].i = 0;
  sp++;
  while (sp) {
    const GMARK_CSS_Value * node = stack[sp - 1].node;
    if (stack[sp - 1].i >= node->child_count) {
      sp--;
      continue;
    }
    const GMARK_CSS_Value * kid = &node->children[stack[sp - 1].i++];
    if (kid->kind == GMARK_CSS_VAL_LIST && !(kid->flags & GMARK_CSS_VFLAG_MATH)) {
      if (sp == 32) {
        return css_st_fail(st, GMARK_CSS_E_LIMIT_DEPTH, NULL, "a value is nested deeper than the algorithms read");
      }
      stack[sp].node = kid;
      stack[sp].i = 0;
      sp++;
    }
    else {
      if (*n == FLAT_MAX) {
        return css_st_fail(st, GMARK_CSS_E_LIMIT_LIST, NULL, "a value has more components than the algorithms read");
      }
      leaves[(*n)++] = kid;
    }
  }
  return GMARK_CSS_OK;
}

/// Whether `v` is the line number of a `<grid-line>` (the slot of two ranges with a gap between them: the count of a `span` has one range) written as a calculation of constants that is
/// zero once it is rounded. A NaN is "censored into a zero value" (Values 4, "Infinities, NaN, and Signed Zero").
static bool constant_zero_line(const GMARK_CSS_Value * v) {
  if (!(v->flags & GMARK_CSS_VFLAG_MATH) || !v->math || !v->range_set || v->math->root->op != GMARK_CSS_MATH_NUMBER) {
    return false;
  }
  const double n = v->math->root->value;
  return n != n || gmath_floor(n + 0.5) == 0.0;
}

/* Grid 2, 8.3: a line number is `<integer [-inf,-1]> | <integer [1,inf]>`, and "An <integer> value of zero makes the declaration invalid." Values 4, "Numeric Functions": those "returning
   out-of-range values never cause a declaration to become invalid. Instead, the value of a numeric function is clamped to the range allowed in the context it is used", and does not say to
   which of the two ranges a zero between them goes. Every browser makes the line of `calc(0)` `auto`, so a zero that the text of the value decides is that, with a name beside it or
   without. A zero that depends on the element (`calc(sibling-index() - 1)`, `calc(1em / 1px - 16)`) is clamped as other values are, to line 1 (css_value_clamp()). A count of 1 that a
   calculation gives a named span (`span calc(0) foo`) is the default and is not written, as the canonical form of `span 1 foo` has it. */
static GMARK_CSS_Status algo_grid_line(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  const GMARK_CSS_Value * leaves[FLAT_MAX];
  size_t n = 0;
  GMARK_CSS_Status s = flatten(st, gmark_css_value_set_root(src), leaves, &n);
  bool zero = false;
  for (size_t i = 0; s == GMARK_CSS_OK && !zero && i < n; i++) {
    zero = constant_zero_line(leaves[i]);
  }
  if (s != GMARK_CSS_OK || zero) {
    return zero ? emit_keyword(st, "auto", out) : s;
  }
  s = css_cv_by_type_ex(st, src, id, CV_MATH_NUMBERS_ONLY, out);
  if (s != GMARK_CSS_OK || n != 3) {
    return s;
  }
  s = flatten(st, gmark_css_value_set_root(*out), leaves, &n);
  const GMARK_CSS_Value * span = NULL, * name = NULL;
  bool one = false;
  for (size_t i = 0; s == GMARK_CSS_OK && i < n; i++) {
    if (leaves[i]->kind == GMARK_CSS_VAL_INTEGER || leaves[i]->kind == GMARK_CSS_VAL_NUMBER) {
      one = leaves[i]->number == 1.0;
    }
    else if (kw(leaves[i], "span")) {
      span = leaves[i];
    }
    else {
      name = leaves[i];
    }
  }
  if (!span || !name || !one) {
    return s;
  }
  GMARK_CSS_Value_Set * whole = *out;
  *out = NULL;
  ab a;
  s = ab_open(&a, st);
  if (s == GMARK_CSS_OK) {
    GMARK_CSS_Value * kids = css_vb_values(&a.vb, 2);
    GMARK_CSS_Value * pair = css_vb_value(&a.vb);
    if (kids && pair) {
      kids[0] = *span;
      kids[1] = *name;
      css_v_list(pair, kids, 2, GMARK_CSS_SEP_SPACE);
    }
    s = ab_close(&a, pair, whole, NULL, out);
  }
  gmark_css_value_set_free(whole);
  return s;
}

static GMARK_CSS_Status run_build(css_state * st, GMARK_CSS_Property_Id id, const GMARK_CSS_Value_Set * src, unsigned bytype_flags,
    GMARK_CSS_Status (*fn)(css_state *, ab *, const GMARK_CSS_Value_Set *, const GMARK_CSS_Value *, const css_pmeta *, GMARK_CSS_Value **),
    const css_pmeta * m, GMARK_CSS_Value_Set ** out) {
  GMARK_CSS_Value_Set * bt = NULL;
  GMARK_CSS_Status s = css_cv_by_type_ex(st, src, id, bytype_flags, &bt);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  ab a;
  s = ab_open(&a, st);
  if (s != GMARK_CSS_OK) {
    gmark_css_value_set_free(bt);
    return s;
  }
  GMARK_CSS_Value * root = NULL;
  s = fn(st, &a, bt, gmark_css_value_set_root(bt), m, &root);
  if (s != GMARK_CSS_OK) {
    css_vb_abort(&a.vb);
    gmark_css_value_set_free(bt);
    return s;
  }
  if (!root) {
    /* nothing to rewrite: the value as computed by its types */
    css_vb_abort(&a.vb);
    *out = bt;
    return GMARK_CSS_OK;
  }
  s = ab_close(&a, root, bt, NULL, out);
  gmark_css_value_set_free(bt);
  return s;
}

/// Rewrite the items of a comma list (or the one item): `item(a, ctx, in_leaves..)` fills `out`. The list node is copied with the new items.
typedef GMARK_CSS_Status (*per_item_fn)(css_state * st, ab * a, const css_pmeta * m, const GMARK_CSS_Value * item, GMARK_CSS_Value * out, bool * keep);

static GMARK_CSS_Status build_items(css_state * st, ab * a, const css_pmeta * m, const GMARK_CSS_Value * root, per_item_fn fn,
    GMARK_CSS_Value ** out_root) {
  GMARK_CSS_Value * rv = css_vb_value(&a->vb);
  if (!rv) {
    return a->vb.status;
  }
  if (root->kind == GMARK_CSS_VAL_LIST && root->separator == GMARK_CSS_SEP_COMMA) {
    if (root->child_count > st->cc->options.max_list_items) {
      return css_st_fail(st, GMARK_CSS_E_LIMIT_LIST, NULL, "a list has more items than max_list_items");
    }
    GMARK_CSS_Value * kids = css_vb_values(&a->vb, root->child_count);
    if (!kids) {
      return a->vb.status;
    }
    for (size_t i = 0; i < root->child_count; i++) {
      bool keep = false;
      GMARK_CSS_Status s = fn(st, a, m, &root->children[i], &kids[i], &keep);
      if (s != GMARK_CSS_OK) {
        return s;
      }
      if (keep) {
        kids[i] = root->children[i];
      }
    }
    *rv = *root;
    rv->children = kids;
  }
  else {
    bool keep = false;
    GMARK_CSS_Status s = fn(st, a, m, root, rv, &keep);
    if (s != GMARK_CSS_OK) {
      return s;
    }
    if (keep) {
      *rv = *root;
    }
  }
  *out_root = rv;
  return GMARK_CSS_OK;
}

/* ---- calculations that are made (positions) -------------------------------------------------------------------- */

static void mb_start(mbuilder * mb, ab * a, css_state * st) {
  memset(mb, 0, sizeof *mb);
  mb->arena = &a->vb.set->arena;
  mb->alloc = st->cc->alloc;
  mb->max_depth = 65536;
  mb->max_nodes = st->cc->options.max_value_nodes;
  mb->status = GMARK_CSS_OK;
}

static const mnode * value_mnode(mbuilder * mb, const GMARK_CSS_Value * v) {
  if (v->flags & GMARK_CSS_VFLAG_MATH && v->math) {
    return v->math->root;
  }
  switch (v->kind) {
  case GMARK_CSS_VAL_PERCENTAGE: {
    const mnode * p = mk_percent(mb, v->number);
    if (p && v->number_lo != 0.0) {
      ((mnode *)p)->value_lo = v->number_lo; /* made just above, not shared yet */
    }
    return p;
  }
  case GMARK_CSS_VAL_DIMENSION: return mk_dimension(mb, v->number, v->unit);
  case GMARK_CSS_VAL_ZERO: return mk_dimension(mb, 0.0, GMARK_CSS_UNIT_PX);
  case GMARK_CSS_VAL_NUMBER:
  case GMARK_CSS_VAL_INTEGER: return mk_number(mb, v->number);
  default: return NULL;
  }
}

static GMARK_CSS_Status emit_mnode(css_state * st, ab * a, mbuilder * mb, const mnode * root, GMARK_CSS_Value * out) {
  if (!root || mb->status != GMARK_CSS_OK) {
    return css_st_fail(st, mb->status != GMARK_CSS_OK ? mb->status : GMARK_CSS_E_INTERNAL, NULL, "a calculation could not be made");
  }
  memset(out, 0, sizeof *out);
  if (root->op == GMARK_CSS_MATH_PERCENT) {
    css_v_percentage_dd(out, root->value, root->value_lo);
    return GMARK_CSS_OK;
  }
  if (root->op == GMARK_CSS_MATH_DIMENSION) {
    css_v_dimension(out, root->value, root->unit);
    return GMARK_CSS_OK;
  }
  if (root->op == GMARK_CSS_MATH_NUMBER) {
    css_v_number(out, root->value);
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Math * nm = css_arena_alloc(&a->vb.set->arena, sizeof *nm);
  if (!nm) {
    return css_st_fail(st, GMARK_CSS_E_OOM, NULL, NULL);
  }
  memset(nm, 0, sizeof *nm);
  nm->root = root;
  nm->type = root->type;
  nm->category = css_math_type_category(&root->type);
  nm->has_percent = true;
  nm->node_count = mb->nodes;
  char * text = NULL;
  size_t tl = 0;
  GMARK_Allocator alloc = st->cc->alloc;
  GMARK_CSS_Status s = css_math_kept_text(nm, false, &alloc, (size_t)1 << 24, &text, &tl);
  if (s != GMARK_CSS_OK) {
    return css_st_fail(st, s, NULL, NULL);
  }
  out->kind = GMARK_CSS_VAL_FUNCTION;
  out->flags = GMARK_CSS_VFLAG_MATH | GMARK_CSS_VFLAG_MATH_PERCENT;
  out->interp = GMARK_CSS_INTERP_LENGTH;
  out->math = nm;
  out->range_lo = -1.0 / 0.0;
  out->range_hi = 1.0 / 0.0;
  out->text.data = css_vb_str(&a->vb, text, tl);
  out->text.length = out->text.data ? tl : 0;
  gmark_allocator_free(&alloc, text);
  return a->vb.status;
}

/* ---- positions ------------------------------------------------------------------------------------------------- */

typedef enum { T_NONE, T_LEFT, T_RIGHT, T_TOP, T_BOTTOM, T_CENTER, T_LOGICAL, T_LP } tok_t;

static tok_t classify_tok(const GMARK_CSS_Value * v) {
  if (v->kind == GMARK_CSS_VAL_KEYWORD) {
    /* Values 5, 4.2: x-start, x-end, y-start and y-end "compute the same as the physical edge keyword corresponding to the start/end side in the y/x axis" */
    if (kw(v, "left") || kw(v, "x-start")) return T_LEFT;
    if (kw(v, "right") || kw(v, "x-end")) return T_RIGHT;
    if (kw(v, "top") || kw(v, "y-start")) return T_TOP;
    if (kw(v, "bottom") || kw(v, "y-end")) return T_BOTTOM;
    if (kw(v, "center")) return T_CENTER;
    return T_LOGICAL;
  }
  if (v->kind == GMARK_CSS_VAL_DIMENSION || v->kind == GMARK_CSS_VAL_PERCENTAGE || v->kind == GMARK_CSS_VAL_ZERO || ((v->flags & GMARK_CSS_VFLAG_MATH) && v->math)) {
    return T_LP;
  }
  return T_NONE;
}

/// One axis of a position: the edge it is measured from (0 start, 1 end, 2 center) and an offset, as a length-percentage from the start edge.
static GMARK_CSS_Status axis_value(css_state * st, ab * a, int edge, const GMARK_CSS_Value * off, GMARK_CSS_Value * out) {
  memset(out, 0, sizeof *out);
  if (edge == 2) {
    css_v_percentage(out, 50.0);
    return GMARK_CSS_OK;
  }
  if (edge == 0) {
    if (off) {
      *out = *off;
    }
    else {
      css_v_percentage(out, 0.0);
    }
    return GMARK_CSS_OK;
  }
  if (!off) {
    css_v_percentage(out, 100.0);
    return GMARK_CSS_OK;
  }
  if (off->kind == GMARK_CSS_VAL_PERCENTAGE && !(off->flags & GMARK_CSS_VFLAG_MATH)) {
    css_v_percentage(out, 100.0 - off->number);
    return GMARK_CSS_OK;
  }
  /* calc(100% - offset) */
  mbuilder mb;
  mb_start(&mb, a, st);
  const mnode * on = value_mnode(&mb, off);
  if (!on) {
    return css_st_fail(st, GMARK_CSS_E_INTERNAL, NULL, "a position offset that is not a length or a percentage");
  }
  const mnode * terms[2];
  terms[0] = mk_percent(&mb, 100.0);
  terms[1] = mk_negate(&mb, on);
  const mnode * sum = terms[0] && terms[1] ? mk_sum(&mb, terms, 2) : NULL;
  return emit_mnode(st, a, &mb, sum, out);
}

static GMARK_CSS_Status position_pair(css_state * st, ab * a, const GMARK_CSS_Value ** t, size_t n, bool origin, GMARK_CSS_Value out[3],
    size_t * nout) {
  tok_t k[FLAT_MAX];
  for (size_t i = 0; i < n; i++) {
    k[i] = classify_tok(t[i]);
    if (k[i] == T_NONE) {
      return css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, NULL, "a position component that is not a keyword, a length or a percentage");
    }
    if (k[i] == T_LOGICAL) {
      return css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, t[i]->text.data,
          "a flow-relative position keyword needs the writing mode of the containing block");
    }
  }
  *nout = 2;
  const GMARK_CSS_Value *xo = NULL, *yo = NULL;
  int xe = 2, ye = 2;
  if (n == 1) {
    switch (k[0]) {
    case T_LEFT: xe = 0; break;
    case T_RIGHT: xe = 1; break;
    case T_TOP: ye = 0; break;
    case T_BOTTOM: ye = 1; break;
    case T_LP: xe = 0; xo = t[0]; break;
    default: break;
    }
  }
  else if (n == 2 || (origin && n == 3)) {
    size_t a0 = 0, a1 = 1;
    if (k[0] == T_TOP || k[0] == T_BOTTOM || k[1] == T_LEFT || k[1] == T_RIGHT) {
      a0 = 1;
      a1 = 0;
    }
    /* x from the token a0, y from a1 */
    switch (k[a0]) {
    case T_LEFT: xe = 0; break;
    case T_RIGHT: xe = 1; break;
    case T_CENTER: xe = 2; break;
    default: xe = 0; xo = t[a0]; break;
    }
    switch (k[a1]) {
    case T_TOP: ye = 0; break;
    case T_BOTTOM: ye = 1; break;
    case T_CENTER: ye = 2; break;
    default: ye = 0; yo = t[a1]; break;
    }
    if (origin && n == 3) {
      if (k[2] != T_LP) {
        return css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, NULL, "the third component of an origin is a length");
      }
      *nout = 3;
    }
  }
  else {
    /* three or four components: an edge keyword, with an offset or without, for each axis */
    struct { tok_t kt; const GMARK_CSS_Value * off; } g[2];
    size_t ng = 0, i = 0;
    while (i < n) {
      if (k[i] == T_LP || ng == 2) {
        return css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, NULL, "a position that is not an edge and an offset for each axis");
      }
      g[ng].kt = k[i];
      g[ng].off = NULL;
      i++;
      if (i < n && k[i] == T_LP) {
        g[ng].off = t[i];
        i++;
      }
      ng++;
    }
    int edge_of[2] = {-1, -1};
    const GMARK_CSS_Value * off_of[2] = {NULL, NULL};
    for (size_t j = 0; j < ng; j++) {
      if (g[j].kt == T_CENTER) {
        continue;
      }
      const int axis = (g[j].kt == T_LEFT || g[j].kt == T_RIGHT) ? 0 : 1;
      if (edge_of[axis] >= 0) {
        return css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, NULL, "a position that names an axis twice");
      }
      edge_of[axis] = (g[j].kt == T_RIGHT || g[j].kt == T_BOTTOM) ? 1 : 0;
      off_of[axis] = g[j].off;
    }
    for (size_t j = 0; j < ng; j++) {
      if (g[j].kt != T_CENTER) {
        continue;
      }
      const int axis = edge_of[0] < 0 ? 0 : (edge_of[1] < 0 ? 1 : -1);
      if (axis < 0 || g[j].off) {
        return css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, NULL, "a position that names an axis twice");
      }
      edge_of[axis] = 2;
    }
    xe = edge_of[0] < 0 ? 2 : edge_of[0];
    ye = edge_of[1] < 0 ? 2 : edge_of[1];
    xo = off_of[0];
    yo = off_of[1];
  }
  GMARK_CSS_Status s = axis_value(st, a, xe, xo, &out[0]);
  if (s == GMARK_CSS_OK) {
    s = axis_value(st, a, ye, yo, &out[1]);
  }
  if (s == GMARK_CSS_OK && *nout == 3) {
    out[2] = *t[2];
  }
  return s;
}

static GMARK_CSS_Status position_item(css_state * st, ab * a, const css_pmeta * m, const GMARK_CSS_Value * item, GMARK_CSS_Value * out, bool * keep) {
  const GMARK_CSS_Value * leaves[FLAT_MAX];
  size_t n = 0;
  GMARK_CSS_Status s = flatten(st, item, leaves, &n);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  if (n == 1 && (kw(leaves[0], "normal") || kw(leaves[0], "auto") || kw(leaves[0], "none"))) {
    *keep = true;
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Value comp[3];
  size_t nc = 0;
  const bool origin = m->name_length == 16 && memcmp(m->name, "transform-origin", 16) == 0;
  s = position_pair(st, a, leaves, n, origin, comp, &nc);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  /* "If one or two values are specified, the third value is assumed to be 0px": the computed value of an origin has its three, and a depth of zero, written or assumed, is marked as
     one the shortest serialization leaves out (both browsers write two) */
  const size_t total = origin ? 3 : nc;
  GMARK_CSS_Value * kids = css_vb_values(&a->vb, total);
  if (!kids) {
    return a->vb.status;
  }
  for (size_t i = 0; i < nc; i++) {
    kids[i] = comp[i];
  }
  if (origin) {
    if (nc == 2) {
      css_v_dimension(&kids[2], 0.0, GMARK_CSS_UNIT_PX);
    }
    css_value_mark_omittable_zero(&kids[2]);
    nc = total;
  }
  memset(out, 0, sizeof *out);
  css_v_list(out, kids, nc, GMARK_CSS_SEP_SPACE);
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status build_position(css_state * st, ab * a, const GMARK_CSS_Value_Set * bt, const GMARK_CSS_Value * root, const css_pmeta * m,
    GMARK_CSS_Value ** out_root) {
  (void)bt;
  if (!root) {
    return GMARK_CSS_OK;
  }
  return build_items(st, a, m, root, position_item, out_root);
}

/// `background-position-x` and kin: an offset and the edge it is measured from.
static GMARK_CSS_Status axis_item(css_state * st, ab * a, const css_pmeta * m, const GMARK_CSS_Value * item, GMARK_CSS_Value * out, bool * keep) {
  (void)keep;
  const GMARK_CSS_Value * leaves[FLAT_MAX];
  size_t n = 0;
  GMARK_CSS_Status s = flatten(st, item, leaves, &n);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  const char * name = m->name;
  const size_t nl = m->name_length;
  const char * lo = "left";
  const char * hi = "right";
  const char * lo_logical = "x-start";   /* Values 5, 4.2: the start/end side of the axis, as the physical edge keyword */
  const char * hi_logical = "x-end";
  if (nl && name[nl - 1] == 'y') {
    lo = "top";
    hi = "bottom";
    lo_logical = "y-start";
    hi_logical = "y-end";
  }
  else if (nl >= 5 && (memcmp(name + nl - 5, "block", 5) == 0 || (nl >= 6 && memcmp(name + nl - 6, "inline", 6) == 0))) {
    lo = "start";
    hi = "end";
  }
  const GMARK_CSS_Value *offset = NULL;
  const char * edge = lo;
  bool center = false;
  for (size_t i = 0; i < n; i++) {
    const tok_t k = classify_tok(leaves[i]);
    if (k == T_LP) {
      offset = leaves[i];
    }
    else if (k == T_CENTER) {
      center = true;
    }
    else if (leaves[i]->kind == GMARK_CSS_VAL_KEYWORD && (kw(leaves[i], lo) || kw(leaves[i], hi) || kw(leaves[i], lo_logical) || kw(leaves[i], hi_logical))) {
      edge = (kw(leaves[i], hi) || kw(leaves[i], hi_logical)) ? hi : lo;
    }
    else {
      return css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, leaves[i]->text.data, "a flow-relative position keyword needs the writing mode");
    }
  }
  GMARK_CSS_Value * kids = css_vb_values(&a->vb, 2);
  if (!kids) {
    return a->vb.status;
  }
  css_v_keyword(&a->vb, &kids[0], edge);
  if (center) {
    css_v_percentage(&kids[1], 50.0);
  }
  else if (offset) {
    kids[1] = *offset;
  }
  else {
    css_v_percentage(&kids[1], 0.0);
  }
  memset(out, 0, sizeof *out);
  css_v_list(out, kids, 2, GMARK_CSS_SEP_SPACE);
  return a->vb.status;
}

/// The physical side an origin keyword of a `background-position-*` longhand names: `left right top bottom` for the physical members, `start end` for a flow-relative one
/// (the start or end of its axis in `flow`). -1 for a word that is neither.
static int axis_keyword_side(const GMARK_CSS_Value * v, bool logical, bool block, const GMARK_CSS_Flow * flow) {
  if (v->kind != GMARK_CSS_VAL_KEYWORD) {
    return -1;
  }
  if (!logical) {
    return kw(v, "left") ? (int)GMARK_CSS_SIDE_LEFT : kw(v, "right") ? (int)GMARK_CSS_SIDE_RIGHT : kw(v, "top") ? (int)GMARK_CSS_SIDE_TOP :
        kw(v, "bottom") ? (int)GMARK_CSS_SIDE_BOTTOM : -1;
  }
  if (!kw(v, "start") && !kw(v, "end")) {
    return -1;
  }
  const bool end = kw(v, "end");
  return (int)(block ? gmark_css_flow_block_side(flow, end) : gmark_css_flow_inline_side(flow, end));
}

typedef struct {
  bool from_logical, from_block, to_logical, to_block;
  const GMARK_CSS_Flow * flow;
  bool ok;   ///< every item had the shape of a computed origin and an offset
} axis_map;

static const char * axis_word(const axis_map * am, int side) {
  if (!am->to_logical) {
    return side == (int)GMARK_CSS_SIDE_LEFT ? "left" : side == (int)GMARK_CSS_SIDE_RIGHT ? "right" : side == (int)GMARK_CSS_SIDE_TOP ? "top" : "bottom";
  }
  const int end_side = (int)(am->to_block ? gmark_css_flow_block_side(am->flow, true) : gmark_css_flow_inline_side(am->flow, true));
  return side == end_side ? "end" : "start";
}

/// One item of a computed `background-position-*` (an origin keyword and an offset) with the keyword said in the words of another member of the slot.
static GMARK_CSS_Status axis_remap_item(ab * a, axis_map * am, const GMARK_CSS_Value * item, GMARK_CSS_Value * out) {
  int side = -1;
  if (item->kind == GMARK_CSS_VAL_LIST && item->child_count == 2) {
    side = axis_keyword_side(&item->children[0], am->from_logical, am->from_block, am->flow);
  }
  if (side < 0) {
    am->ok = false;
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Value * kids = css_vb_values(&a->vb, 2);
  if (!kids) {
    return a->vb.status;
  }
  css_v_keyword(&a->vb, &kids[0], axis_word(am, side));
  kids[1] = item->children[1];
  memset(out, 0, sizeof *out);
  css_v_list(out, kids, 2, GMARK_CSS_SEP_SPACE);
  return a->vb.status;
}

GMARK_CSS_Status css_algo_axis_remap(css_state * st, const GMARK_CSS_Value_Set * set, bool from_logical, bool from_block, bool to_logical, bool to_block,
    GMARK_CSS_Value_Set ** out) {
  *out = NULL;
  const GMARK_CSS_Value * root = gmark_css_value_set_root(set);
  if (!root) {
    return GMARK_CSS_OK;
  }
  axis_map am = {from_logical, from_block, to_logical, to_block, &st->style->flow, true};
  ab a;
  GMARK_CSS_Status s = ab_open(&a, st);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  GMARK_CSS_Value * rv = css_vb_value(&a.vb);
  if (!rv) {
    s = a.vb.status;
  }
  else if (root->kind == GMARK_CSS_VAL_LIST && root->separator == GMARK_CSS_SEP_COMMA) {
    GMARK_CSS_Value * kids = css_vb_values(&a.vb, root->child_count);
    if (!kids) {
      s = a.vb.status;
    }
    for (size_t i = 0; s == GMARK_CSS_OK && am.ok && i < root->child_count; i++) {
      s = axis_remap_item(&a, &am, &root->children[i], &kids[i]);
    }
    if (s == GMARK_CSS_OK && am.ok) {
      *rv = *root;
      rv->children = kids;
    }
  }
  else {
    s = axis_remap_item(&a, &am, root, rv);
  }
  if (s != GMARK_CSS_OK || !am.ok) {
    css_vb_abort(&a.vb);
    return s;
  }
  return ab_close(&a, rv, set, NULL, out);
}

static GMARK_CSS_Status build_axis(css_state * st, ab * a, const GMARK_CSS_Value_Set * bt, const GMARK_CSS_Value * root, const css_pmeta * m,
    GMARK_CSS_Value ** out_root) {
  (void)bt;
  return root ? build_items(st, a, m, root, axis_item, out_root) : GMARK_CSS_OK;
}

/// One item of a computed `background-position-x` (an origin keyword and an offset) as the offset from the start edge alone: the form the shorthand's computed value holds.
static GMARK_CSS_Status axis_offset_item(css_state * st, ab * a, const css_pmeta * m, const GMARK_CSS_Value * item, GMARK_CSS_Value * out, bool * keep) {
  (void)m;
  if (item->kind != GMARK_CSS_VAL_LIST || item->child_count != 2 || item->children[0].kind != GMARK_CSS_VAL_KEYWORD) {
    *keep = true;
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Value * edge = &item->children[0];
  const bool at_far_edge = kw(edge, "right") || kw(edge, "bottom") || kw(edge, "end");
  return axis_value(st, a, at_far_edge ? 1 : 0, &item->children[1], out);
}

GMARK_CSS_Status css_algo_axis_offsets(const GMARK_CSS_Compute_Context * cc, const GMARK_CSS_Value_Set * src, GMARK_CSS_Value_Set ** out) {
  css_state st;
  memset(&st, 0, sizeof st);
  st.cc = cc;
  st.env = &cc->env;
  st.status = GMARK_CSS_OK;
  const GMARK_CSS_Value * root = gmark_css_value_set_root(src);
  if (!root) {
    return GMARK_CSS_E_INVALID;
  }
  ab a;
  GMARK_CSS_Status s = ab_open(&a, &st);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  GMARK_CSS_Value * nroot = NULL;
  s = build_items(&st, &a, NULL, root, axis_offset_item, &nroot);
  if (s != GMARK_CSS_OK) {
    css_vb_abort(&a.vb);
    return s;
  }
  return ab_close(&a, nroot, src, NULL, out);
}

/* ---- sizes, repeats, lists of four -------------------------------------------------------------------------------- */

static GMARK_CSS_Status size_item(css_state * st, ab * a, const css_pmeta * m, const GMARK_CSS_Value * item, GMARK_CSS_Value * out, bool * keep) {
  (void)m;
  const GMARK_CSS_Value * leaves[FLAT_MAX];
  size_t n = 0;
  GMARK_CSS_Status s = flatten(st, item, leaves, &n);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  if (n == 1 && (kw(leaves[0], "cover") || kw(leaves[0], "contain"))) {
    *keep = true;
    return GMARK_CSS_OK;
  }
  if (n < 1 || n > 2) {
    *keep = true;
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Value * kids = css_vb_values(&a->vb, 2);
  if (!kids) {
    return a->vb.status;
  }
  kids[0] = *leaves[0];
  if (n == 2) {
    kids[1] = *leaves[1];
  }
  else {
    css_v_keyword(&a->vb, &kids[1], "auto");
  }
  memset(out, 0, sizeof *out);
  css_v_list(out, kids, 2, GMARK_CSS_SEP_SPACE);
  return a->vb.status;
}

static GMARK_CSS_Status build_size(css_state * st, ab * a, const GMARK_CSS_Value_Set * bt, const GMARK_CSS_Value * root, const css_pmeta * m,
    GMARK_CSS_Value ** out_root) {
  (void)bt;
  return root ? build_items(st, a, m, root, size_item, out_root) : GMARK_CSS_OK;
}

static GMARK_CSS_Status repeat_item(css_state * st, ab * a, const css_pmeta * m, const GMARK_CSS_Value * item, GMARK_CSS_Value * out, bool * keep) {
  (void)m;
  const GMARK_CSS_Value * leaves[FLAT_MAX];
  size_t n = 0;
  GMARK_CSS_Status s = flatten(st, item, leaves, &n);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  if (n == 2) {
    *keep = true;
    if (item->kind != GMARK_CSS_VAL_LIST) {
      *keep = true;
    }
    return GMARK_CSS_OK;
  }
  if (n != 1) {
    *keep = true;
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Value * kids = css_vb_values(&a->vb, 2);
  if (!kids) {
    return a->vb.status;
  }
  if (kw(leaves[0], "repeat-x")) {
    css_v_keyword(&a->vb, &kids[0], "repeat");
    css_v_keyword(&a->vb, &kids[1], "no-repeat");
  }
  else if (kw(leaves[0], "repeat-y")) {
    css_v_keyword(&a->vb, &kids[0], "no-repeat");
    css_v_keyword(&a->vb, &kids[1], "repeat");
  }
  else {
    kids[0] = *leaves[0];
    kids[1] = *leaves[0];
  }
  memset(out, 0, sizeof *out);
  css_v_list(out, kids, 2, GMARK_CSS_SEP_SPACE);
  return a->vb.status;
}

static GMARK_CSS_Status build_repeat(css_state * st, ab * a, const GMARK_CSS_Value_Set * bt, const GMARK_CSS_Value * root, const css_pmeta * m,
    GMARK_CSS_Value ** out_root) {
  (void)bt;
  return root ? build_items(st, a, m, root, repeat_item, out_root) : GMARK_CSS_OK;
}

/// 1 to 4 values as 4 (top, right, bottom, left): the box rule of CSS 2.
static void box_expand(const GMARK_CSS_Value * in, size_t n, GMARK_CSS_Value out[4]) {
  switch (n) {
  case 1: out[0] = out[1] = out[2] = out[3] = in[0]; break;
  case 2: out[0] = out[2] = in[0]; out[1] = out[3] = in[1]; break;
  case 3: out[0] = in[0]; out[1] = out[3] = in[1]; out[2] = in[2]; break;
  default: out[0] = in[0]; out[1] = in[1]; out[2] = in[2]; out[3] = in[3]; break;
  }
}

static GMARK_CSS_Status build_box4(css_state * st, ab * a, const GMARK_CSS_Value_Set * bt, const GMARK_CSS_Value * root, const css_pmeta * m,
    GMARK_CSS_Value ** out_root) {
  (void)st;
  (void)bt;
  (void)m;
  if (!root || root->kind != GMARK_CSS_VAL_LIST || root->child_count == 0) {
    return GMARK_CSS_OK;
  }
  /* either the list of values, or a list of that list and `fill` (border-image-slice) */
  const GMARK_CSS_Value * inner = root;
  const GMARK_CSS_Value * fill = NULL;
  if (root->children[0].kind == GMARK_CSS_VAL_LIST) {
    inner = &root->children[0];
    if (root->child_count > 1) {
      fill = &root->children[1];
    }
  }
  else if (root->child_count >= 2 && kw(&root->children[root->child_count - 1], "fill")) {
    return GMARK_CSS_OK;
  }
  if (inner->child_count < 1 || inner->child_count > 4) {
    return GMARK_CSS_OK;
  }
  if (inner->child_count == 4 && inner == root) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Value * four = css_vb_values(&a->vb, 4);
  GMARK_CSS_Value * list = css_vb_value(&a->vb);
  if (!four || !list) {
    return a->vb.status;
  }
  box_expand(inner->children, inner->child_count, four);
  css_v_list(list, four, 4, GMARK_CSS_SEP_SPACE);
  if (inner == root) {
    *out_root = list;
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Value * wrap = css_vb_values(&a->vb, fill ? 2 : 1);
  GMARK_CSS_Value * top = css_vb_value(&a->vb);
  if (!wrap || !top) {
    return a->vb.status;
  }
  wrap[0] = *list;
  if (fill) {
    wrap[1] = *fill;
  }
  *top = *root;
  top->children = wrap;
  top->child_count = fill ? 2 : 1;
  *out_root = top;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status build_pair_dup(css_state * st, ab * a, const GMARK_CSS_Value_Set * bt, const GMARK_CSS_Value * root, const css_pmeta * m,
    GMARK_CSS_Value ** out_root) {
  (void)st;
  (void)bt;
  (void)m;
  if (!root) {
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Value * one = root;
  if (root->kind == GMARK_CSS_VAL_LIST) {
    if (root->child_count != 1) {
      return GMARK_CSS_OK;
    }
    one = &root->children[0];
  }
  GMARK_CSS_Value * kids = css_vb_values(&a->vb, 2);
  GMARK_CSS_Value * list = css_vb_value(&a->vb);
  if (!kids || !list) {
    return a->vb.status;
  }
  kids[0] = kids[1] = *one;
  css_v_list(list, kids, 2, GMARK_CSS_SEP_SPACE);
  *out_root = list;
  return GMARK_CSS_OK;
}

/* Basic UI 4, caret-color: "auto | <color> [auto | <color>]?" and "If the second value is omitted, the behavior is the same as if auto had been specified." The
   computed value of a color followed by `auto` is the color alone (the shortest form that says the same, which is how the pinned tests of caret-color write it). */
static GMARK_CSS_Status build_caret_color(css_state * st, ab * a, const GMARK_CSS_Value_Set * bt, const GMARK_CSS_Value * root, const css_pmeta * m,
    GMARK_CSS_Value ** out_root) {
  (void)st;
  (void)bt;
  (void)m;
  if (!root || root->kind != GMARK_CSS_VAL_LIST || root->child_count != 2 || !kw(&root->children[1], "auto")) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Value * one = css_vb_value(&a->vb);
  if (!one) {
    return a->vb.status;
  }
  *one = root->children[0];
  *out_root = one;
  return GMARK_CSS_OK;
}

/* Box Alignment 3 (served 2026-10-30), 4.1: "flex-start: A legacy value alias for flow-start" and "flex-end: A legacy value alias for flow-end"; the computed value of the alignment
   properties is "specified keyword(s)", and the keyword of an alias is the keyword it stands for. */
static const char * align_alias(const GMARK_CSS_Value * v, const char * property) {
  /* The legacy values of writing-mode and text-orientation are in one table with the cascade's (css_logical.c): they compute to the current keywords, and the specified value stays the
     keyword that was written, as it does for `distribute`. */
  if (strcmp(property, "writing-mode") == 0 || strcmp(property, "text-orientation") == 0) {
    return v->kind == GMARK_CSS_VAL_KEYWORD ? css_flow_legacy_keyword(property, &v->text) : NULL;
  }
  /* `-webkit-fill-available`, which only the sizing properties take (tools/css/consolidate.tsv), is the name content uses for `stretch`: the specified value keeps it, as both pinned
     browsers do, and the computed value is `stretch`, as Chromium's is */
  if (kw(v, "-webkit-fill-available")) {
    return "stretch";
  }
  /* `inline-axis` and `block-axis` of the legacy box are `horizontal` and `vertical` in the computed value of both pinned browsers, whatever the writing mode */
  if (strcmp(property, "-webkit-box-orient") == 0) {
    return kw(v, "inline-axis") ? "horizontal" : kw(v, "block-axis") ? "vertical" : NULL;
  }
  if (kw(v, "flex-start")) {
    return "flow-start";
  }
  if (kw(v, "flex-end")) {
    return "flow-end";
  }
  /* Overflow 3: "User agents must also support the overlay keyword as a legacy value alias of auto" (overflow-x, overflow-y, overflow-block and overflow-inline). */
  if (kw(v, "overlay") && strncmp(property, "overflow-", 9) == 0) {
    return "auto";
  }
  /* Text 4, 7.5 (text-justify): "UAs must also support the alternate keyword distribute which must compute to inter-character". */
  if (kw(v, "distribute")) {
    return "inter-character";
  }
  return NULL;
}

/// Whether an alignment value is or holds the keyword `legacy`.
static bool align_has_legacy(const GMARK_CSS_Value * v) {
  if (!v) {
    return false;
  }
  if (v->kind == GMARK_CSS_VAL_KEYWORD) {
    return kw(v, "legacy");
  }
  for (size_t i = 0; v->kind == GMARK_CSS_VAL_LIST && i < v->child_count; i++) {
    if (kw(&v->children[i], "legacy")) {
      return true;
    }
  }
  return false;
}

/// Whether a value is a `calc-size()` with a basis.
static bool is_calc_size(const GMARK_CSS_Value * v) {
  static const char name[] = "calc-size";
  if (v->kind != GMARK_CSS_VAL_FUNCTION || !v->child_count || v->text.length != sizeof name - 1) {
    return false;
  }
  for (size_t i = 0; i < sizeof name - 1; i++) {
    if ((v->text.data[i] | 0x20) != (name[i] | 0x20)) {
      return false;
    }
  }
  return true;
}

/// Whether the first child of a value leads to a calc-size()'s basis: the function itself, and the list of its arguments.
static bool leads_to_basis(const GMARK_CSS_Value * v) {
  return is_calc_size(v) || (v->kind == GMARK_CSS_VAL_LIST && v->child_count);
}

/* The basis of a calc-size() may itself be a calc-size(): the alias at the end of the chain is replaced, and each function above it is copied, so that no consumer of a computed value
   meets the older name. */
static GMARK_CSS_Status build_calc_size_basis(ab * a, const css_pmeta * m, const GMARK_CSS_Value * root, GMARK_CSS_Value ** out_root) {
  const GMARK_CSS_Value * basis = root;
  while (leads_to_basis(basis)) {
    basis = &basis->children[0];
  }
  const char * to = basis->kind == GMARK_CSS_VAL_KEYWORD ? align_alias(basis, m->name) : NULL;
  if (!to) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Value * top = css_vb_value(&a->vb);
  if (!top) {
    return a->vb.status;
  }
  *top = *root;
  GMARK_CSS_Value * at = top;
  while (leads_to_basis(at)) {
    GMARK_CSS_Value * kids = css_vb_values(&a->vb, at->child_count);
    if (!kids) {
      return a->vb.status;
    }
    memcpy(kids, at->children, at->child_count * sizeof *kids);
    at->children = kids;
    at = &kids[0];
  }
  at->atom = 0;
  css_v_keyword(&a->vb, at, to);
  *out_root = top;
  return a->vb.status;
}

static GMARK_CSS_Status build_align_keyword(css_state * st, ab * a, const GMARK_CSS_Value_Set * bt, const GMARK_CSS_Value * root, const css_pmeta * m,
    GMARK_CSS_Value ** out_root) {
  (void)bt;
  if (!root) {
    return GMARK_CSS_OK;
  }
  /* Box Alignment 3 (served 2026-10-30), justify-items: "if the inherited value of justify-items includes the legacy keyword, this value computes to the inherited
     value"; otherwise a lone legacy computes to normal. Both pinned browsers write normal under a root (recorded case justify-items-legacy). */
  if (root->kind == GMARK_CSS_VAL_KEYWORD && kw(root, "legacy") && strcmp(m->name, "justify-items") == 0) {
    const GMARK_CSS_Value * parent = css_st_parent_root(st, st->current);
    if (!align_has_legacy(parent)) {
      GMARK_CSS_Value * one = css_vb_value(&a->vb);
      if (!one) {
        return a->vb.status;
      }
      *one = *root;
      one->atom = 0;
      css_v_keyword(&a->vb, one, "normal");
      *out_root = one;
      return a->vb.status;
    }
    if (parent->kind == GMARK_CSS_VAL_LIST) {
      GMARK_CSS_Value * kids = css_vb_values(&a->vb, parent->child_count);
      GMARK_CSS_Value * list = css_vb_value(&a->vb);
      if (!kids || !list) {
        return a->vb.status;
      }
      memcpy(kids, parent->children, parent->child_count * sizeof *kids);
      *list = *parent;
      list->children = kids;
      *out_root = list;
    }
    return a->vb.status;
  }
  if (root->kind == GMARK_CSS_VAL_KEYWORD) {
    const char * to = align_alias(root, m->name);
    if (!to) {
      return GMARK_CSS_OK;
    }
    GMARK_CSS_Value * one = css_vb_value(&a->vb);
    if (!one) {
      return a->vb.status;
    }
    *one = *root;
    one->atom = 0;
    css_v_keyword(&a->vb, one, to);
    *out_root = one;
    return a->vb.status;
  }
  if (is_calc_size(root)) {
    return build_calc_size_basis(a, m, root, out_root);
  }
  if (root->kind != GMARK_CSS_VAL_LIST) {
    return GMARK_CSS_OK;
  }
  bool any = false;
  for (size_t i = 0; i < root->child_count; i++) {
    any = any || align_alias(&root->children[i], m->name);
  }
  if (!any) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Value * kids = css_vb_values(&a->vb, root->child_count);
  GMARK_CSS_Value * list = css_vb_value(&a->vb);
  if (!kids || !list) {
    return a->vb.status;
  }
  memcpy(kids, root->children, root->child_count * sizeof *kids);
  for (size_t i = 0; i < root->child_count; i++) {
    const char * to = align_alias(&kids[i], m->name);
    if (to) {
      kids[i].atom = 0;
      css_v_keyword(&a->vb, &kids[i], to);
    }
  }
  *list = *root;
  list->children = kids;
  *out_root = list;
  return a->vb.status;
}

static size_t dash_count(const GMARK_CSS_Value * v) {
  if (v->kind != GMARK_CSS_VAL_LIST) {
    return 1;
  }
  size_t n = 0;
  for (size_t i = 0; i < v->child_count; i++) {
    n += dash_count(&v->children[i]);
  }
  return n;
}

static void dash_fill(const GMARK_CSS_Value * v, GMARK_CSS_Value * dst, size_t * n) {
  if (v->kind != GMARK_CSS_VAL_LIST) {
    dst[(*n)++] = *v;
    return;
  }
  for (size_t i = 0; i < v->child_count; i++) {
    dash_fill(&v->children[i], dst, n);
  }
}

/* SVG 2: the computed value of `stroke-dasharray` is "as comma separated list of absolute lengths or percentages", whichever way the dashes were separated. */
static GMARK_CSS_Status build_dasharray(css_state * st, ab * a, const GMARK_CSS_Value_Set * bt, const GMARK_CSS_Value * root, const css_pmeta * m,
    GMARK_CSS_Value ** out_root) {
  (void)st;
  (void)bt;
  (void)m;
  if (!root || root->kind != GMARK_CSS_VAL_LIST) {
    return GMARK_CSS_OK;
  }
  const size_t n = dash_count(root);
  GMARK_CSS_Value * kids = css_vb_values(&a->vb, n);
  GMARK_CSS_Value * list = css_vb_value(&a->vb);
  if (!kids || !list) {
    return a->vb.status;
  }
  size_t k = 0;
  dash_fill(root, kids, &k);
  css_v_list(list, kids, k, GMARK_CSS_SEP_COMMA);
  *out_root = list;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status build_hyphenate(css_state * st, ab * a, const GMARK_CSS_Value_Set * bt, const GMARK_CSS_Value * root, const css_pmeta * m,
    GMARK_CSS_Value ** out_root) {
  (void)st;
  (void)bt;
  (void)m;
  if (!root) {
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Value * items = root;
  size_t n = 1;
  if (root->kind == GMARK_CSS_VAL_LIST) {
    items = root->children;
    n = root->child_count;
  }
  if (n >= 3 || n == 0) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Value * kids = css_vb_values(&a->vb, 3);
  GMARK_CSS_Value * list = css_vb_value(&a->vb);
  if (!kids || !list) {
    return a->vb.status;
  }
  for (size_t i = 0; i < 3; i++) {
    if (i < n) {
      kids[i] = items[i];
    }
    else if (i == 2 && n == 2) {
      kids[i] = items[1];   /* "If the third value is missing, it is the same as the second." */
    }
    else {
      css_v_keyword(&a->vb, &kids[i], "auto");   /* "If the second value is missing, then it is auto." */
    }
  }
  css_v_list(list, kids, 3, GMARK_CSS_SEP_SPACE);
  *out_root = list;
  return a->vb.status;
}

/* Writing Modes 4, text-combine-upright: `none | all | [ digits <integer [2,4]>? ]`; "If the integer is omitted, it computes to 2." The computed value is "specified keyword, plus
   integer if digits". */
static GMARK_CSS_Status build_text_combine(css_state * st, ab * a, const GMARK_CSS_Value_Set * bt, const GMARK_CSS_Value * root, const css_pmeta * m,
    GMARK_CSS_Value ** out_root) {
  (void)st;
  (void)bt;
  (void)m;
  if (!root) {
    return GMARK_CSS_OK;
  }
  const bool lone = root->kind == GMARK_CSS_VAL_KEYWORD || (root->kind == GMARK_CSS_VAL_LIST && root->child_count == 1);
  const GMARK_CSS_Value * word = root->kind == GMARK_CSS_VAL_LIST && root->child_count == 1 ? &root->children[0] : root;
  if (!lone || !kw(word, "digits")) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Value * kids = css_vb_values(&a->vb, 2);
  GMARK_CSS_Value * list = css_vb_value(&a->vb);
  if (!kids || !list) {
    return a->vb.status;
  }
  kids[0] = *word;
  css_v_integer(&kids[1], 2.0);
  css_v_list(list, kids, 2, GMARK_CSS_SEP_SPACE);
  *out_root = list;
  return a->vb.status;
}

static GMARK_CSS_Status build_image_orientation(css_state * st, ab * a, const GMARK_CSS_Value_Set * bt, const GMARK_CSS_Value * root,
    const css_pmeta * m, GMARK_CSS_Value ** out_root) {
  (void)bt;
  (void)m;
  if (!root || root->kind == GMARK_CSS_VAL_KEYWORD) {
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Value * leaves[FLAT_MAX];
  size_t n = 0;
  GMARK_CSS_Status s = flatten(st, root, leaves, &n);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  double deg = 0.0;
  bool flip = false;
  for (size_t i = 0; i < n; i++) {
    if (leaves[i]->kind == GMARK_CSS_VAL_DIMENSION) {
      deg = leaves[i]->number;
    }
    else if (kw(leaves[i], "flip")) {
      flip = true;
    }
  }
  /* rounded to the nearest quarter turn and normalized to 0 up to 360 (Images 3, 5.2) */
  double q = deg / 90.0 + 0.5;
  const double fl = gmath_floor(q);
  /* the quarter turns, modulo four, in doubles: an angle of 10^30 degrees is no integer to cast */
  double rem = fl - 4.0 * gmath_floor(fl / 4.0);
  if (!(rem >= 0.0 && rem < 4.0)) {
    rem = 0.0;
  }
  const long long quarters = (long long)rem;
  GMARK_CSS_Value ang;
  memset(&ang, 0, sizeof ang);
  css_v_dimension(&ang, (double)quarters * 90.0, GMARK_CSS_UNIT_DEG);
  GMARK_CSS_Value * top = css_vb_value(&a->vb);
  if (!top) {
    return a->vb.status;
  }
  if (!flip) {
    *top = ang;
    *out_root = top;
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Value * kids = css_vb_values(&a->vb, 2);
  if (!kids) {
    return a->vb.status;
  }
  kids[0] = ang;
  css_v_keyword(&a->vb, &kids[1], "flip");
  css_v_list(top, kids, 2, GMARK_CSS_SEP_SPACE);
  *out_root = top;
  return a->vb.status;
}

/* ---- transforms ------------------------------------------------------------------------------------------------------ */

static GMARK_CSS_Status build_translate(css_state * st, ab * a, const GMARK_CSS_Value_Set * bt, const GMARK_CSS_Value * root, const css_pmeta * m,
    GMARK_CSS_Value ** out_root) {
  (void)bt;
  (void)m;
  if (!root || root->kind == GMARK_CSS_VAL_KEYWORD) {
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Value * leaves[FLAT_MAX];
  size_t n = 0;
  GMARK_CSS_Status s = flatten(st, root, leaves, &n);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  if (n < 1 || n > 3) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Value * kids = css_vb_values(&a->vb, 3);
  GMARK_CSS_Value * list = css_vb_value(&a->vb);
  if (!kids || !list) {
    return a->vb.status;
  }
  for (size_t i = 0; i < 3; i++) {
    if (i < n) {
      kids[i] = *leaves[i];
    }
    else {
      css_v_dimension(&kids[i], 0.0, GMARK_CSS_UNIT_PX);
    }
  }
  css_v_list(list, kids, 3, GMARK_CSS_SEP_SPACE);
  *out_root = list;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status build_scale(css_state * st, ab * a, const GMARK_CSS_Value_Set * bt, const GMARK_CSS_Value * root, const css_pmeta * m,
    GMARK_CSS_Value ** out_root) {
  (void)bt;
  (void)m;
  if (!root || root->kind == GMARK_CSS_VAL_KEYWORD) {
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Value * leaves[FLAT_MAX];
  size_t n = 0;
  GMARK_CSS_Status s = flatten(st, root, leaves, &n);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  if (n < 1 || n > 3) {
    return GMARK_CSS_OK;
  }
  double v[3] = {1.0, 1.0, 1.0};
  for (size_t i = 0; i < n; i++) {
    v[i] = leaves[i]->kind == GMARK_CSS_VAL_PERCENTAGE ? leaves[i]->number / 100.0 : leaves[i]->number;
  }
  if (n == 1) {
    v[1] = v[0];
  }
  GMARK_CSS_Value * kids = css_vb_values(&a->vb, 3);
  GMARK_CSS_Value * list = css_vb_value(&a->vb);
  if (!kids || !list) {
    return a->vb.status;
  }
  for (size_t i = 0; i < 3; i++) {
    css_v_number(&kids[i], v[i]);
    if (i < n || n == 1) {
      kids[i].flags |= leaves[n == 1 ? 0 : i]->flags & GMARK_CSS_VFLAG_WRITTEN_SMALL;
    }
  }
  css_v_list(list, kids, 3, GMARK_CSS_SEP_SPACE);
  *out_root = list;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status build_rotate(css_state * st, ab * a, const GMARK_CSS_Value_Set * bt, const GMARK_CSS_Value * root, const css_pmeta * m,
    GMARK_CSS_Value ** out_root) {
  (void)bt;
  (void)m;
  if (!root || root->kind == GMARK_CSS_VAL_KEYWORD) {
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Value * leaves[FLAT_MAX];
  size_t n = 0;
  GMARK_CSS_Status s = flatten(st, root, leaves, &n);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  double axis[3] = {0.0, 0.0, 1.0};
  const GMARK_CSS_Value * angle = NULL;
  size_t nums = 0;
  for (size_t i = 0; i < n; i++) {
    const GMARK_CSS_Value * l = leaves[i];
    if (l->kind == GMARK_CSS_VAL_DIMENSION) {
      angle = l;
    }
    else if (kw(l, "x")) {
      axis[0] = 1; axis[1] = 0; axis[2] = 0;
    }
    else if (kw(l, "y")) {
      axis[0] = 0; axis[1] = 1; axis[2] = 0;
    }
    else if (kw(l, "z")) {
      axis[0] = 0; axis[1] = 0; axis[2] = 1;
    }
    else if (is_number(l) && nums < 3) {
      axis[nums++] = l->number;
    }
  }
  if (!angle) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Value * nums3 = css_vb_values(&a->vb, 3);
  GMARK_CSS_Value * axis_list = css_vb_value(&a->vb);
  GMARK_CSS_Value * kids = css_vb_values(&a->vb, 2);
  GMARK_CSS_Value * top = css_vb_value(&a->vb);
  if (!nums3 || !axis_list || !kids || !top) {
    return a->vb.status;
  }
  for (size_t i = 0; i < 3; i++) {
    css_v_number(&nums3[i], axis[i]);
  }
  css_v_list(axis_list, nums3, 3, GMARK_CSS_SEP_SPACE);
  kids[0] = *axis_list;
  kids[1] = *angle;
  css_v_list(top, kids, 2, GMARK_CSS_SEP_SPACE);
  *out_root = top;
  return GMARK_CSS_OK;
}

/* ---- shadows ------------------------------------------------------------------------------------------------------- */

static GMARK_CSS_Status shadow_item(css_state * st, ab * a, const css_pmeta * m, const GMARK_CSS_Value * item, GMARK_CSS_Value * out, bool * keep) {
  (void)m;
  const GMARK_CSS_Value * leaves[FLAT_MAX];
  size_t n = 0;
  GMARK_CSS_Status s = flatten(st, item, leaves, &n);
  if (s != GMARK_CSS_OK) {
    return s;
  }
  const GMARK_CSS_Value * color = NULL;
  const GMARK_CSS_Value * len[4] = {NULL, NULL, NULL, NULL};
  size_t nl = 0;
  bool inset = false;
  for (size_t i = 0; i < n; i++) {
    const GMARK_CSS_Value * l = leaves[i];
    if (l->kind == GMARK_CSS_VAL_COLOR) {
      color = l;
    }
    else if (kw(l, "inset")) {
      inset = true;
    }
    else if (nl < 4 && (l->kind == GMARK_CSS_VAL_DIMENSION || l->kind == GMARK_CSS_VAL_ZERO || ((l->flags & GMARK_CSS_VFLAG_MATH) && l->math))) {
      len[nl++] = l;
    }
    else {
      *keep = true;
      return GMARK_CSS_OK;
    }
  }
  if (nl < 2) {
    *keep = true;
    return GMARK_CSS_OK;
  }
  const size_t count = 5 + (inset ? 1 : 0);
  GMARK_CSS_Value * kids = css_vb_values(&a->vb, count);
  if (!kids) {
    return a->vb.status;
  }
  if (color) {
    kids[0] = *color;
  }
  else {
    /* an omitted color is currentcolor */
    GMARK_CSS_Property_Options po;
    memset(&po, 0, sizeof po);
    po.allocator = &st->cc->alloc;
    GMARK_CSS_Property_Value pv;
    memset(&pv, 0, sizeof pv);
    const GMARK_CSS_Property_Id cid = st->cc->pid[CSS_P_COLOR];
    GMARK_CSS_Status ps = GMARK_CSS_E_UNSUPPORTED;
    if (cid) {
      ps = gmark_css_parse_property_text(st->cc->registry, st->cc->meta[cid - 1].name, st->cc->meta[cid - 1].name_length, "currentcolor", 12, &po, &pv);
    }
    if (ps != GMARK_CSS_OK || !gmark_css_value_set_root(pv.set)) {
      gmark_css_property_value_free(&pv);
      /* a failed allocation is a failed allocation, not a registry without a color */
      return ps == GMARK_CSS_E_OOM ? css_st_fail(st, GMARK_CSS_E_OOM, NULL, NULL)
                                   : css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, "currentcolor", "the registry cannot make a color");
    }
    kids[0] = *gmark_css_value_set_root(pv.set);
    const bool ok = css_vb_dep(&a->vb, pv.set);
    gmark_css_property_value_free(&pv);
    if (!ok) {
      return a->vb.status;
    }
  }
  for (size_t i = 0; i < 4; i++) {
    if (len[i]) {
      kids[1 + i] = *len[i];
    }
    else {
      css_v_dimension(&kids[1 + i], 0.0, GMARK_CSS_UNIT_PX);
    }
  }
  if (inset) {
    css_v_keyword(&a->vb, &kids[5], "inset");
  }
  memset(out, 0, sizeof *out);
  css_v_list(out, kids, count, GMARK_CSS_SEP_SPACE);
  return a->vb.status;
}

static GMARK_CSS_Status build_shadow(css_state * st, ab * a, const GMARK_CSS_Value_Set * bt, const GMARK_CSS_Value * root, const css_pmeta * m,
    GMARK_CSS_Value ** out_root) {
  (void)bt;
  if (!root || root->kind == GMARK_CSS_VAL_KEYWORD) {
    return GMARK_CSS_OK;
  }
  return build_items(st, a, m, root, shadow_item, out_root);
}

/* ---- the dispatcher ----------------------------------------------------------------------------------------------------- */

GMARK_CSS_Status css_algo_compute(css_state * st, GMARK_CSS_Property_Id id, const css_pmeta * m, const GMARK_CSS_Value_Set * src,
    GMARK_CSS_Value_Set ** out) {
  switch ((GMARK_CSS_Compute_Algorithm)m->algo) {
  case GMARK_CSS_ALGO_FONT_SIZE: return algo_font_size(st, id, src, out);
  case GMARK_CSS_ALGO_FONT_WEIGHT: return algo_font_weight(st, id, src, out);
  case GMARK_CSS_ALGO_FONT_WIDTH: return algo_font_width(st, id, src, out);
  case GMARK_CSS_ALGO_FONT_STYLE: return algo_font_style(st, id, src, out);
  case GMARK_CSS_ALGO_LINE_HEIGHT: return algo_line_height(st, id, src, out);
  case GMARK_CSS_ALGO_FONT_SIZE_ADJUST: return algo_font_size_adjust(st, id, src, out);
  case GMARK_CSS_ALGO_BORDER_WIDTH: return algo_border_width(st, id, src, out);
  case GMARK_CSS_ALGO_LINE_OFFSET: return algo_line_offset(st, id, src, out);
  case GMARK_CSS_ALGO_RULE_WIDTH: return algo_width_list(st, id, src, true, false, out);
  case GMARK_CSS_ALGO_LINE_WIDTH: return algo_width_list(st, id, src, false, true, out);
  case GMARK_CSS_ALGO_DISPLAY: return algo_display(st, src, out);
  case GMARK_CSS_ALGO_BIDI: return algo_bidi(st, src, out);
  case GMARK_CSS_ALGO_FLOAT: return algo_float(st, src, out);
  case GMARK_CSS_ALGO_COLOR: return algo_color(st, id, src, out);
  case GMARK_CSS_ALGO_OPACITY: return algo_opacity(st, id, src, out);
  case GMARK_CSS_ALGO_ZOOM: return algo_zoom(st, id, src, out);
  case GMARK_CSS_ALGO_OVERLAY: return algo_overlay(st, src, out);
  case GMARK_CSS_ALGO_MATH_DEPTH: return algo_math_depth(st, id, src, out);
  case GMARK_CSS_ALGO_TEXT_ALIGN: return algo_text_align(st, id, src, out);
  case GMARK_CSS_ALGO_VOICE_PITCH: return algo_voice_pitch(st, id, src, out);
  case GMARK_CSS_ALGO_VOICE_BALANCE: return algo_voice_balance(st, id, src, out);
  case GMARK_CSS_ALGO_VOICE_VOLUME: return algo_voice_volume(st, id, src, out);
  case GMARK_CSS_ALGO_VOICE_FAMILY: return algo_voice_family(st, id, src, out);
  case GMARK_CSS_ALGO_WRAP_FLOW: return algo_wrap_flow(st, id, src, out);
  case GMARK_CSS_ALGO_CONTINUE: return algo_continue(st, src, out);
  case GMARK_CSS_ALGO_HYPHENATE_CHARS: return run_build(st, id, src, 0, build_hyphenate, m, out);
  case GMARK_CSS_ALGO_IMAGE_ORIENTATION: return run_build(st, id, src, 0, build_image_orientation, m, out);
  case GMARK_CSS_ALGO_PAIR_DUP: return run_build(st, id, src, 0, build_pair_dup, m, out);
  case GMARK_CSS_ALGO_BOX4: return run_build(st, id, src, 0, build_box4, m, out);
  case GMARK_CSS_ALGO_REPEAT: return run_build(st, id, src, 0, build_repeat, m, out);
  case GMARK_CSS_ALGO_POSITION: return run_build(st, id, src, 0, build_position, m, out);
  case GMARK_CSS_ALGO_POSITION_AXIS: return run_build(st, id, src, 0, build_axis, m, out);
  case GMARK_CSS_ALGO_BG_SIZE: return run_build(st, id, src, 0, build_size, m, out);
  case GMARK_CSS_ALGO_TRANSLATE: return run_build(st, id, src, 0, build_translate, m, out);
  case GMARK_CSS_ALGO_SCALE: return run_build(st, id, src, 0, build_scale, m, out);
  case GMARK_CSS_ALGO_ROTATE: return run_build(st, id, src, 0, build_rotate, m, out);
  case GMARK_CSS_ALGO_SHADOW: return run_build(st, id, src, 0, build_shadow, m, out);
  case GMARK_CSS_ALGO_WORD_SPACING: return algo_word_spacing(st, id, src, out);
  case GMARK_CSS_ALGO_LETTER_SPACING: return algo_letter_spacing(st, id, src, out);
  case GMARK_CSS_ALGO_CARET_COLOR: return run_build(st, id, src, 0, build_caret_color, m, out);
  case GMARK_CSS_ALGO_TEXT_COMBINE: return run_build(st, id, src, CV_REJECT_RANGE, build_text_combine, m, out);
  case GMARK_CSS_ALGO_SHAPE: return css_algo_shape(st, id, m, src, out);
  case GMARK_CSS_ALGO_GRID_LINE: return algo_grid_line(st, id, src, out);
  case GMARK_CSS_ALGO_KEYWORD_ALIAS: return run_build(st, id, src, 0, build_align_keyword, m, out);
  case GMARK_CSS_ALGO_DASHARRAY: return run_build(st, id, src, CV_NUMBERS_TO_PX, build_dasharray, m, out);
  case GMARK_CSS_ALGO_NUMBER_LENGTH: return css_cv_by_type_ex(st, src, id, CV_NUMBERS_TO_PX, out);
  default:
    return css_st_fail(st, GMARK_CSS_E_INTERNAL, m->name, "a property has an algorithm that is not implemented");
  }
}
