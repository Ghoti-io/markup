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
 * The combination of two computed values by their type (Web Animations 1, "Combining effects"; CSS Values 4, "Combining values: interpolation, addition, and accumulation").
 *
 * **By computed value type.** Two values of one shape are combined leaf by leaf: a number, an integer, a percentage and a dimension by arithmetic on the number (an integer is
 * rounded), a length with a percentage (or a calculation) by a `calc()` that the computed layer simplifies, a color premultiplied in sRGB (legacy colors) or in Oklab (the others),
 * and a list, a function or a block by its items. A pair of another shape, or one whose keywords, strings or identifiers differ, is discrete: "flips at 50%". The result is written as
 * the text of a value, which the caller declares in the animation origin and the computed layer computes.
 */

#include <stdio.h>
#include <string.h>

#include <ghoti.io/math/basic.h>
#include <ghoti.io/math/decimal.h>
#include <ghoti.io/math/elementary.h>

#include "css_anim_internal.h"
#include "css_compute_internal.h"
#include "css_readings.h"
#include "css_shorthand_internal.h"

#define MAX_DEPTH 48

typedef struct {
  css_vb vb;
  css_blend_op op;
  double p;
  const GMARK_CSS_Value * current;   ///< The element's `color`, or NULL.
  GMARK_CSS_Status status;
} bctx;

/* ---- the shape of two values ---------------------------------------------------------------------------------------------------------------------- */

static bool same_text(const GMARK_CSS_String * a, const GMARK_CSS_String * b) {
  if (a->length != b->length) {
    return false;
  }
  for (size_t i = 0; i < a->length; i++) {
    char x = a->data[i], y = b->data[i];
    if (x >= 'A' && x <= 'Z') {
      x = (char)(x + 32);
    }
    if (y >= 'A' && y <= 'Z') {
      y = (char)(y + 32);
    }
    if (x != y) {
      return false;
    }
  }
  return true;
}

static bool exact_text(const GMARK_CSS_String * a, const GMARK_CSS_String * b) {
  return a->length == b->length && (a->length == 0 || memcmp(a->data, b->data, a->length) == 0);
}

/// `currentcolor`, as a color value or as a keyword.
static bool is_current(const GMARK_CSS_Value * v) {
  static const char word[] = "currentcolor";
  if ((v->kind != GMARK_CSS_VAL_COLOR && v->kind != GMARK_CSS_VAL_KEYWORD) || v->text.length != sizeof word - 1) {
    return false;
  }
  GMARK_CSS_String w = {word, sizeof word - 1};
  return same_text(&v->text, &w);
}

static bool color_like(const GMARK_CSS_Value * v) {
  return v->kind == GMARK_CSS_VAL_COLOR || is_current(v);
}

static bool is_length_unit(GMARK_CSS_Unit u) {
  return gmark_css_unit_type(u) == GMARK_CSS_UNIT_TYPE_LENGTH;
}

/// A value that is a length or a percentage or a calculation of them: the pair that makes `calc()` of two different kinds.
static bool is_lp(const GMARK_CSS_Value * v) {
  if (v->math) {
    return true;
  }
  return v->kind == GMARK_CSS_VAL_PERCENTAGE || (v->kind == GMARK_CSS_VAL_DIMENSION && is_length_unit(v->unit)) || (v->kind == GMARK_CSS_VAL_ZERO && (v->flags & GMARK_CSS_VFLAG_ZERO_LENGTH));
}

static bool is_plain_number(const GMARK_CSS_Value * v) {
  return !v->math && (v->kind == GMARK_CSS_VAL_NUMBER || v->kind == GMARK_CSS_VAL_INTEGER || v->kind == GMARK_CSS_VAL_PERCENTAGE || v->kind == GMARK_CSS_VAL_ZERO || v->kind == GMARK_CSS_VAL_DIMENSION);
}

/// The number a ratio is (its first term over its second), or 0 for a degenerate ratio (a term that is zero, negative or not finite: "a ratio is degenerate if either of its numbers is zero or infinite").
static double ratio_value(const GMARK_CSS_Value * v) {
  const double x = v->number, y = v->number2;
  if (!(x > 0.0) || !(y > 0.0) || x > 1e300 || y > 1e300) {
    return 0.0;
  }
  const double r = x / y;
  return r > 0.0 && r < 1e300 ? r : 0.0;
}

/* ---- the data of path() -------------------------------------------------------------------------------------------------------------------------- */

/* CSS Shapes 1, "Interpolating the shape() Function": path() values interpolate where they have the same commands in order ("the same command keyword, and use the same <by-to> keyword",
   which is the letter and its case), each number between its two; an arc whose flags differ is cw and large between the ends. The data is read as written, or as normalized. */

typedef struct {
  const char * p, * end;
  char command;
  unsigned arg;      ///< The index of the next number after the command.
  double number;
} path_reader;

typedef enum { PATH_END, PATH_COMMAND, PATH_NUMBER, PATH_BAD } path_token;

static path_reader path_open(const GMARK_CSS_String * s) {
  path_reader r = {s->data, s->data + s->length, 0, 0, 0.0};
  return r;
}

static path_token path_next(path_reader * r) {
  /* the data as written or as normalized: white space and commas between numbers, and the quotes of a string */
  while (r->p < r->end && (*r->p == ' ' || *r->p == ',' || *r->p == '\t' || *r->p == '\n' || *r->p == '\r' || *r->p == '\f' || *r->p == '"')) {
    r->p++;
  }
  if (r->p >= r->end) {
    return PATH_END;
  }
  if ((*r->p >= 'a' && *r->p <= 'z') || (*r->p >= 'A' && *r->p <= 'Z')) {
    r->command = *r->p++;
    r->command = r->command == 'z' ? 'Z' : r->command;
    r->arg = 0;
    return PATH_COMMAND;
  }
  /* an arc's two flags are one digit each, and need nothing after them */
  if ((r->command == 'a' || r->command == 'A') && (r->arg % 7 == 3 || r->arg % 7 == 4) && (*r->p == '0' || *r->p == '1')) {
    r->number = *r->p++ - '0';
    r->arg++;
    return PATH_NUMBER;
  }
  size_t used = 0;
  if (gmath_decimal_parse(r->p, (size_t)(r->end - r->p), &r->number, &used, NULL) != GMATH_OK) {
    return PATH_BAD;
  }
  r->p += used;
  r->arg++;
  return PATH_NUMBER;
}

static bool path_compat(const GMARK_CSS_String * a, const GMARK_CSS_String * b) {
  path_reader x = path_open(a), y = path_open(b);
  for (;;) {
    const path_token t = path_next(&x);
    if (t == PATH_BAD || path_next(&y) != t || (t == PATH_COMMAND && x.command != y.command)) {
      return false;
    }
    if (t == PATH_END) {
      return true;
    }
  }
}

/// A function `path()`: its data is its last argument, or, after a fill rule, the last of the list that is its argument.
static bool is_path(const GMARK_CSS_Value * f) {
  return f->kind == GMARK_CSS_VAL_FUNCTION && f->child_count > 0 && f->text.length == 4 && memcmp(f->text.data, "path", 4) == 0;
}

/// Whether a value is this word.
static bool fn_is_word(const GMARK_CSS_Value * v, const char * word) {
  const size_t n = strlen(word);
  return v->text.length == n && memcmp(v->text.data, word, n) == 0;
}

/// Whether two arguments of path() match: the data by their commands, and a fill rule by being the same.
static bool path_arg_compat(const GMARK_CSS_Value * a, const GMARK_CSS_Value * b) {
  if (a->kind == GMARK_CSS_VAL_STRING && b->kind == GMARK_CSS_VAL_STRING) {
    return path_compat(&a->text, &b->text);
  }
  if (a->kind != GMARK_CSS_VAL_LIST || b->kind != GMARK_CSS_VAL_LIST || a->separator != b->separator || a->child_count != b->child_count || !a->child_count) {
    return false;
  }
  /* the fill rule and its comma, which both must write alike, before the data */
  const size_t last = a->child_count - 1;
  for (size_t i = 0; i < last; i++) {
    if (a->children[i].kind != b->children[i].kind || !same_text(&a->children[i].text, &b->children[i].text)) {
      return false;
    }
  }
  return a->children[last].kind == GMARK_CSS_VAL_STRING && b->children[last].kind == GMARK_CSS_VAL_STRING && path_compat(&a->children[last].text, &b->children[last].text);
}

static bool compat(const GMARK_CSS_Value * a, const GMARK_CSS_Value * b, int depth, css_blend_op op) {
  if (depth > MAX_DEPTH) {
    return false;
  }
  if (is_lp(a) && is_lp(b)) {
    return true;
  }
  if (color_like(a) && color_like(b)) {
    return true;
  }
  if (a->math || b->math) {
    return a->kind == b->kind && a->math && b->math;
  }
  if (a->kind != b->kind) {
    /* a unitless zero is a number as well as a length */
    return (a->kind == GMARK_CSS_VAL_ZERO && b->kind == GMARK_CSS_VAL_NUMBER) || (a->kind == GMARK_CSS_VAL_NUMBER && b->kind == GMARK_CSS_VAL_ZERO);
  }
  switch (a->kind) {
    case GMARK_CSS_VAL_KEYWORD:
      return same_text(&a->text, &b->text);
    case GMARK_CSS_VAL_CUSTOM_IDENT:
    case GMARK_CSS_VAL_DASHED_IDENT:
    case GMARK_CSS_VAL_STRING:
    case GMARK_CSS_VAL_URL:
    case GMARK_CSS_VAL_UNPARSED:
    case GMARK_CSS_VAL_PENDING:
    case GMARK_CSS_VAL_TOKEN:
      return exact_text(&a->text, &b->text);
    case GMARK_CSS_VAL_NUMBER:
    case GMARK_CSS_VAL_INTEGER:
    case GMARK_CSS_VAL_PERCENTAGE:
    case GMARK_CSS_VAL_ZERO:
      return true;
    case GMARK_CSS_VAL_DIMENSION: {
      if (a->unit == b->unit) {
        return a->unit != GMARK_CSS_UNIT_NONE;
      }
      const GMARK_CSS_Unit_Type t = gmark_css_unit_type(a->unit);
      return t != GMARK_CSS_UNIT_TYPE_NONE && t == gmark_css_unit_type(b->unit) && gmark_css_unit_is_absolute(a->unit) && gmark_css_unit_is_absolute(b->unit) &&
          t != GMARK_CSS_UNIT_TYPE_FLEX;
    }
    case GMARK_CSS_VAL_COLOR:
      return true;
    case GMARK_CSS_VAL_LIST:
      if (a->separator != b->separator || a->child_count != b->child_count) {
        return false;
      }
      for (size_t i = 0; i < a->child_count; i++) {
        if (!compat(&a->children[i], &b->children[i], depth + 1, op)) {
          return false;
        }
      }
      return true;
    case GMARK_CSS_VAL_FUNCTION:
    case GMARK_CSS_VAL_BLOCK:
      if (!same_text(&a->text, &b->text) || a->child_count != b->child_count) {
        return false;
      }
      if (is_path(a)) {
        return a->child_count == 1 && path_arg_compat(&a->children[0], &b->children[0]);
      }
      for (size_t i = 0; i < a->child_count; i++) {
        if (!compat(&a->children[i], &b->children[i], depth + 1, op)) {
          return false;
        }
      }
      return true;
    case GMARK_CSS_VAL_RATIO:
      /* Values 4, "Combination of <ratio>": interpolated over the logarithm of the number a ratio is; "if either ratio is degenerate, the values cannot be interpolated", and "addition of
         ratios is not possible" */
      return op == CSS_BLEND_LERP && !a->child_count && !b->child_count && ratio_value(a) > 0.0 && ratio_value(b) > 0.0;
    default:
      return false;   /* a unicode range ...: discrete */
  }
}

/// Whether a length-percentage value has a percentage in it: a percentage, or a calculation that the parser found one in.
static bool has_percentage(const GMARK_CSS_Value * v) {
  return v->math ? (v->flags & GMARK_CSS_VFLAG_MATH_PERCENT) != 0 : v->kind == GMARK_CSS_VAL_PERCENTAGE;
}

/// Whether two values that are combined have, at some leaf, a percentage on one side and a length on the other: the leaf is then a calculation of both whatever the progress, which keeps
/// the percentage even where its share is nothing.
static bool mixes_percentage(const GMARK_CSS_Value * a, const GMARK_CSS_Value * b, int depth) {
  if (depth > MAX_DEPTH) {
    return false;
  }
  if (is_lp(a) && is_lp(b) && has_percentage(a) != has_percentage(b)) {
    return true;
  }
  if (a->kind == b->kind && (a->kind == GMARK_CSS_VAL_LIST || a->kind == GMARK_CSS_VAL_FUNCTION || a->kind == GMARK_CSS_VAL_BLOCK) && a->child_count == b->child_count) {
    for (size_t i = 0; i < a->child_count; i++) {
      if (mixes_percentage(&a->children[i], &b->children[i], depth + 1)) {
        return true;
      }
    }
  }
  return false;
}

bool css_interp_compatible(const GMARK_CSS_Value * a, const GMARK_CSS_Value * b) {
  return a && b && compat(a, b, 0, CSS_BLEND_LERP);
}

/* ---- arithmetic -------------------------------------------------------------------------------------------------------------------------------- */

static double comb(const bctx * c, double a, double b) {
  return c->op == CSS_BLEND_LERP ? a + (b - a) * c->p : a + b;
}

static double clamp(double v, double lo, double hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

/// A number as the shortest digits that read back as the same double (the math library's), NUL-terminated; `cap` is at least 40.
static size_t num_text(char * buf, size_t cap, double v) {
  (void)cap;
  const size_t n = css_exact_number(v, buf);
  buf[n] = '\0';
  return n;
}

static void free_text(const GMARK_Allocator * alloc, char * text) {
  GMARK_CSS_Serialize_Options so;
  memset(&so, 0, sizeof so);
  so.allocator = alloc;
  gmark_css_serialize_buffer_free(&so, text);
}

static char * value_text(const GMARK_Allocator * alloc, const GMARK_CSS_Value * v, size_t * length) {
  GMARK_CSS_Serialize_Options so;
  memset(&so, 0, sizeof so);
  so.allocator = alloc;
  so.numbers = GMARK_CSS_NUMBERS_EXACT;
  char * out = NULL;
  size_t n = 0;
  if (gmark_css_serialize_value_buffer(v, &so, &out, &n) != GMARK_CSS_OK) {
    return NULL;
  }
  *length = n;
  return out;
}

/* ---- the leaves -------------------------------------------------------------------------------------------------------------------------------- */

static GMARK_CSS_Value * text_node(bctx * c, const char * text, size_t n) {
  GMARK_CSS_Value * v = css_vb_value(&c->vb);
  if (!v) {
    return NULL;
  }
  v->kind = GMARK_CSS_VAL_UNPARSED;
  v->text.data = css_vb_str(&c->vb, text, n);
  v->text.length = n;
  return v->text.data ? v : NULL;
}

/// Whether a value that is combined at a weight is a length that is nothing in the result: a length (not a percentage, and not a calculation that has one) whose share is zero, or a plain length
/// that is zero.
static bool zero_length(const GMARK_CSS_Value * v, double weight) {
  if (!is_lp(v) || has_percentage(v)) {
    return false;
  }
  const bool plain = !v->math && ((v->kind == GMARK_CSS_VAL_DIMENSION && is_length_unit(v->unit)) || (v->kind == GMARK_CSS_VAL_ZERO && (v->flags & GMARK_CSS_VFLAG_ZERO_LENGTH)));
  return weight == 0.0 || (plain && v->number == 0.0);
}

/// A calculation of a pair that is a length and a percentage in some order: `calc((a) * wa + (b) * wb)` for the computed layer to simplify.
static const GMARK_CSS_Value * calc_node(bctx * c, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b) {
  size_t na = 0, nb = 0;
  const GMARK_Allocator * al = &c->vb.alloc;
  char * ta = value_text(al, a, &na);
  char * tb = value_text(al, b, &nb);
  if (!ta || !tb) {
    free_text(al, ta);
    free_text(al, tb);
    css_vb_fail(&c->vb, GMARK_CSS_E_OOM);
    return NULL;
  }
  const double wa = c->op == CSS_BLEND_LERP ? 1.0 - c->p : 1.0;
  const double wb = c->op == CSS_BLEND_LERP ? c->p : 1.0;
  /* a length that is nothing in the result is not in it (`100%` and not `calc(0px + 100%)` for `10px` and `100%` at the end), where a percentage that is nothing stays (`calc(10px + 0%)` at the start):
     the result is a length-percentage because one of the two was, and both engines write it so */
  const bool drop_a = zero_length(a, wa) && !zero_length(b, wb), drop_b = zero_length(b, wb) && !zero_length(a, wa);
  if (drop_a || drop_b) {
    const GMARK_CSS_Value * keep = drop_a ? b : a;
    const double w = drop_a ? wb : wa;
    char one[64];
    const size_t lo = num_text(one, sizeof one, w);
    size_t nk = 0;
    char * tk = value_text(al, keep, &nk);
    if (!tk) {
      css_vb_fail(&c->vb, GMARK_CSS_E_OOM);
      return NULL;
    }
    char * single = gmark_allocator_malloc(al, 5 + 1 + nk + 4 + lo + 1 + 1);
    if (!single) {
      free_text(al, tk);
      css_vb_fail(&c->vb, GMARK_CSS_E_OOM);
      return NULL;
    }
    size_t k = 0;
    memcpy(single, "calc((", 6);
    k = 6;
    memcpy(single + k, tk, nk);
    k += nk;
    memcpy(single + k, ") * ", 4);
    k += 4;
    memcpy(single + k, one, lo);
    k += lo;
    single[k++] = ')';
    free_text(al, ta);
    free_text(al, tb);
    free_text(al, tk);
    GMARK_CSS_Value * v1 = text_node(c, single, k);
    gmark_allocator_free(al, single);
    return v1;
  }
  char na_[64], nb_[64];
  const size_t la = num_text(na_, sizeof na_, wa), lb = num_text(nb_, sizeof nb_, wb);
  const size_t total = 5 + 2 + na + 4 + la + 3 + 2 + nb + 4 + lb + 2 + 1;
  char * buf = gmark_allocator_malloc(al, total + 1);
  if (!buf) {
    free_text(al, ta);
    free_text(al, tb);
    css_vb_fail(&c->vb, GMARK_CSS_E_OOM);
    return NULL;
  }
  size_t at = 0;
#define PUT(s, n) (memcpy(buf + at, (s), (n)), at += (n))
  PUT("calc(", 5);
  PUT("(", 1);
  PUT(ta, na);
  PUT(") * ", 4);
  PUT(na_, la);
  PUT(" + ", 3);
  PUT("(", 1);
  PUT(tb, nb);
  PUT(") * ", 4);
  PUT(nb_, lb);
  PUT(")", 1);
#undef PUT
  free_text(al, ta);
  free_text(al, tb);
  GMARK_CSS_Value * v = text_node(c, buf, at);
  gmark_allocator_free(al, buf);
  return v;
}

/// The color a value stands for when it is combined: the element's own for `currentcolor` ("Interpolating to or from currentcolor is possible. The numerical value used for this
/// purpose is the used value", Color 4).
static const GMARK_CSS_Value * used_color(const bctx * c, const GMARK_CSS_Value * v) {
  return is_current(v) && c->current && c->current->kind == GMARK_CSS_VAL_COLOR && !is_current(c->current) ? c->current : v;
}

static const GMARK_CSS_Value * color_node(bctx * c, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b) {
  double ra[4], rb[4];
  char buf[200];
  a = used_color(c, a);
  b = used_color(c, b);
  if (a->color && b->color && gmark_css_color_srgb(a->color, ra) && gmark_css_color_srgb(b->color, rb)) {
    /* "premultiplied" legacy sRGB interpolation, as both browsers do for colors written as rgb(), hsl(), hex and names */
    const double alpha = clamp(comb(c, ra[3], rb[3]), 0.0, 1.0);
    double ch[3] = {0, 0, 0};
    if (alpha > 0.0) {
      for (int i = 0; i < 3; i++) {
        ch[i] = clamp(comb(c, ra[i] * ra[3], rb[i] * rb[3]) / alpha, 0.0, 255.0);
        if (GMARK_CSS_READING_ANIMATED_SRGB_ROUNDED) {
          ch[i] = gmath_floor(ch[i] + 0.5);   /* to a whole 8-bit value, a half rounded towards +infinity ("rounded towards +∞, not truncated", Color 4) */
        }
      }
    }
    memcpy(buf, "rgb(", 4);
    size_t at = 4;
    for (int i = 0; i < 3; i++) {
      at += num_text(buf + at, 40, ch[i]);
      buf[at++] = i < 2 ? ' ' : (alpha < 1.0 ? ' ' : ')');
      if (i == 2 && alpha < 1.0) {
        buf[at++] = '/';
        buf[at++] = ' ';
        at += num_text(buf + at, 40, alpha);
        buf[at++] = ')';
      }
    }
    return text_node(c, buf, at);
  }
  if (c->op != CSS_BLEND_LERP) {
    return b;   /* "replace": addition of colors outside legacy sRGB is not made here */
  }
  /* any other pair is mixed in Oklab, which is what Color 4 gives the animation of colors that are not both legacy */
  const double p = clamp(c->p, 0.0, 1.0);
  char pa[64], pb[64];
  num_text(pa, sizeof pa, (1.0 - p) * 100.0);
  num_text(pb, sizeof pb, p * 100.0);
  const char * head = "color-mix(in oklab, ";
  size_t la = 0, lb = 0;
  char * ta = value_text(&c->vb.alloc, a, &la), * tb = value_text(&c->vb.alloc, b, &lb);
  char * big = ta && tb ? gmark_allocator_malloc(&c->vb.alloc, la + lb + 160) : NULL;
  if (!big) {
    free_text(&c->vb.alloc, ta);
    free_text(&c->vb.alloc, tb);
    css_vb_fail(&c->vb, GMARK_CSS_E_OOM);
    return NULL;
  }
  size_t at = 0;
#define PUT(s, n) (memcpy(big + at, (s), (n)), at += (n))
  PUT(head, strlen(head));
  PUT(ta, la);
  PUT(" ", 1);
  PUT(pa, strlen(pa));
  PUT("%, ", 3);
  PUT(tb, lb);
  PUT(" ", 1);
  PUT(pb, strlen(pb));
  PUT("%)", 2);
#undef PUT
  free_text(&c->vb.alloc, ta);
  free_text(&c->vb.alloc, tb);
  GMARK_CSS_Value * v = text_node(c, big, at);
  gmark_allocator_free(&c->vb.alloc, big);
  return v;
}

/// Whether the function has this name (ASCII case-insensitive).
static bool fn_is(const GMARK_CSS_Value * f, const char * name) {
  const size_t n = strlen(name);
  if (f->text.length != n) {
    return false;
  }
  for (size_t i = 0; i < n; i++) {
    char c = f->text.data[i];
    if (c >= 'A' && c <= 'Z') {
      c = (char)(c + 32);
    }
    if (c != name[i]) {
      return false;
    }
  }
  return true;
}

/// Clamp the numbers of the lists of a function's arguments that are radii, in the order they are written: `in_radii` starts true for the arguments of circle() and ellipse(), which end at the
/// literal `at`, and false for inset(), rect() and xywh(), whose radii follow the literal `round` (a literal of the grammar is a keyword or a preserved token, inside lists as the grammar
/// nests them).
static void clamp_walk(GMARK_CSS_Value * list, bool circular, bool rounded, bool * in_radii) {
  for (size_t i = 0; i < list->child_count; i++) {
    /* a node of the value being built here, owned by its builder: not the caller's */
    GMARK_CSS_Value * k = (GMARK_CSS_Value *)(uintptr_t)&list->children[i];
    switch (k->kind) {
      case GMARK_CSS_VAL_KEYWORD:
      case GMARK_CSS_VAL_TOKEN:
        if (circular && k->text.length == 2 && k->text.data[0] == 'a' && k->text.data[1] == 't') {
          *in_radii = false;
        }
        else if (rounded && k->text.length == 5 && memcmp(k->text.data, "round", 5) == 0) {
          *in_radii = true;
        }
        break;
      case GMARK_CSS_VAL_LIST:
        clamp_walk(k, circular, rounded, in_radii);
        break;
      case GMARK_CSS_VAL_DIMENSION:
      case GMARK_CSS_VAL_PERCENTAGE:
      case GMARK_CSS_VAL_NUMBER:
        if (*in_radii && k->number < 0) {
          k->number = 0;
        }
        break;
      default:
        break;
    }
  }
}

/// CSS Values 4, "Interpolation": "the result of interpolation is clamped to the allowed range of the value"; in a basic shape (CSS Shapes 1) the radii of circle() and ellipse() (the arguments
/// before `at`) and the corner radii of inset(), rect() and xywh() (those after `round`) are `<length-percentage [0,∞]>`, and a timing function that overshoots (a negative easing) makes them
/// negative: the page basic-shape-interpolation.html expects `circle(0px)` for a radius that the easing took below zero. The offsets of inset() and the position after `at` may be negative.
static void clamp_radii(GMARK_CSS_Value * f) {
  const bool circular = fn_is(f, "circle") || fn_is(f, "ellipse");
  const bool rounded = fn_is(f, "inset") || fn_is(f, "rect") || fn_is(f, "xywh");
  if (!circular && !rounded) {
    return;
  }
  bool in_radii = circular;
  clamp_walk(f, circular, rounded, &in_radii);
}

/// The string of the two path() data that path_compat() said match.
static const GMARK_CSS_Value * path_blend(bctx * c, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b) {
  /* each token is at least one byte of one of the data, and is written in at most 40 and a space */
  const size_t cap = (a->text.length + b->text.length + 1) * 42;
  char * out = gmark_allocator_malloc(&c->vb.alloc, cap);
  GMARK_CSS_Value * v = out ? css_vb_value(&c->vb) : NULL;
  if (!v) {
    gmark_allocator_free(&c->vb.alloc, out);
    css_vb_fail(&c->vb, GMARK_CSS_E_OOM);
    return NULL;
  }
  path_reader x = path_open(&a->text), y = path_open(&b->text);
  size_t n = 0;
  for (path_token t; (t = path_next(&x)) != PATH_END && path_next(&y) == t && n + 42 <= cap;) {
    if (n) {
      out[n++] = ' ';
    }
    if (t == PATH_COMMAND) {
      out[n++] = x.command;
      continue;
    }
    const bool flag = (x.command == 'a' || x.command == 'A') && ((x.arg - 1) % 7 == 3 || (x.arg - 1) % 7 == 4);
    const double r = !flag ? comb(c, x.number, y.number)
        : x.number == y.number || c->p <= 0.0 ? x.number : (c->p >= 1.0 ? y.number : 1.0);
    n += num_text(out + n, cap - n, r);
  }
  *v = *a;
  v->text.data = css_vb_str(&c->vb, out, n);
  v->text.length = n;
  gmark_allocator_free(&c->vb.alloc, out);
  return v->text.data ? v : NULL;
}

/// An argument of path() that path_arg_compat() said match: the data blended, after the fill rule they share.
static const GMARK_CSS_Value * path_arg_blend(bctx * c, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b) {
  if (a->kind == GMARK_CSS_VAL_STRING) {
    return path_blend(c, a, b);
  }
  const size_t last = a->child_count - 1;
  const GMARK_CSS_Value * data = path_blend(c, &a->children[last], &b->children[last]);
  GMARK_CSS_Value * v = data ? css_vb_value(&c->vb) : NULL;
  GMARK_CSS_Value * kids = v ? css_vb_values(&c->vb, a->child_count) : NULL;
  if (!kids) {
    return NULL;
  }
  memcpy(kids, a->children, last * sizeof *kids);
  kids[last] = *data;
  *v = *a;
  v->children = kids;
  return v;
}

static const GMARK_CSS_Value * blend(bctx * c, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b) {
  if (c->vb.status != GMARK_CSS_OK) {
    return NULL;
  }
  /* the two lengths that differ in kind, or a calculation: one calculation */
  const bool both_plain = is_plain_number(a) && is_plain_number(b);
  if (is_lp(a) && is_lp(b) && !(both_plain && a->kind == b->kind && a->unit == b->unit)) {
    return calc_node(c, a, b);
  }
  if (color_like(a) && color_like(b)) {
    return color_node(c, a, b);
  }
  GMARK_CSS_Value * v = css_vb_value(&c->vb);
  if (!v) {
    return NULL;
  }
  *v = *a;
  switch (a->kind) {
    case GMARK_CSS_VAL_NUMBER:
    case GMARK_CSS_VAL_INTEGER:
    case GMARK_CSS_VAL_PERCENTAGE:
    case GMARK_CSS_VAL_ZERO:
    case GMARK_CSS_VAL_DIMENSION: {
      double x = a->number, y = b->number;
      GMARK_CSS_Unit unit = a->unit;
      if (a->kind == GMARK_CSS_VAL_DIMENSION && a->unit != b->unit) {
        if (!gmark_css_unit_to_canonical(a->unit, a->number, &x) || !gmark_css_unit_to_canonical(b->unit, b->number, &y)) {
          css_vb_fail(&c->vb, GMARK_CSS_E_INTERNAL);
          return NULL;
        }
        unit = gmark_css_unit_canonical(a->unit);
      }
      double r = comb(c, x, y);
      v->kind = a->kind;
      if (a->kind == GMARK_CSS_VAL_ZERO) {
        v->kind = GMARK_CSS_VAL_NUMBER;   /* a number between a zero and a number; the other kinds do not reach here */
      }
      if (a->kind == GMARK_CSS_VAL_INTEGER) {
        r = gmath_floor(r + 0.5);
      }
      v->number = r;
      v->number_lo = 0.0; /* the blend of two numbers is a number of its own: the remainder of `a` is not its */
      v->unit = unit;
      v->flags = 0;
      v->component = 0;
      v->text.data = NULL;
      v->text.length = 0;
      return v;
    }
    case GMARK_CSS_VAL_RATIO: {
      /* over the logarithm, and back: "interpreting the result as a <ratio> with the result as the first value and 1 as the second value" */
      const double la = gmath_log(ratio_value(a)), lb = gmath_log(ratio_value(b));
      v->number = gmath_exp(la + (lb - la) * c->p);
      v->number2 = 1.0;
      return v;
    }
    case GMARK_CSS_VAL_LIST:
    case GMARK_CSS_VAL_FUNCTION:
    case GMARK_CSS_VAL_BLOCK: {
      GMARK_CSS_Value * kids = css_vb_values(&c->vb, a->child_count);
      if (!kids) {
        return NULL;
      }
      for (size_t i = 0; i < a->child_count; i++) {
        const GMARK_CSS_Value * k = is_path(a) ? path_arg_blend(c, &a->children[i], &b->children[i]) : blend(c, &a->children[i], &b->children[i]);
        if (!k) {
          return NULL;
        }
        kids[i] = *k;
      }
      v->children = kids;
      v->child_count = a->child_count;
      if (a->kind == GMARK_CSS_VAL_FUNCTION) {
        clamp_radii(v);
      }
      return v;
    }
    default:
      return a;   /* equal keywords, strings, identifiers: the value itself */
  }
}

/* ---- inset() written in its shortest form ------------------------------------------------------------------------------------------------------- */

/* CSS Shapes 1, "Interpolating Basic Shapes": two inset() functions interpolate "between each value in their computed lists". A computed inset() is written in its shortest form (an
   omitted offset or radius repeats one written, a zero radius and its `round` are left out), so `inset(0px)` and `inset(10% 40% 40% 10%)` are trees of different shape although
   their lists are the same length once filled in. Both are filled in before they are compared: four offsets, and, where either has `round`, four horizontal radii and (where either
   has `/`) four vertical ones, a missing radius being zero. The computed layer writes the result in its shortest form again. */

/// A list of one to four values (`a`, `a b`, `a b c`) filled in to four as a box's sides are ("a b" is "a b a b", "a b c" is "a b c b"); NULL when it is not such a list.
static const GMARK_CSS_Value * four_sides(css_vb * vb, const GMARK_CSS_Value * list) {
  if (!list || list->kind != GMARK_CSS_VAL_LIST || list->child_count < 1 || list->child_count > 4) {
    return NULL;
  }
  if (list->child_count == 4) {
    return list;
  }
  static const size_t from[3][4] = {{0, 0, 0, 0}, {0, 1, 0, 1}, {0, 1, 2, 1}};
  GMARK_CSS_Value * kids = css_vb_values(vb, 4);
  GMARK_CSS_Value * v = kids ? css_vb_value(vb) : NULL;
  if (!v) {
    return NULL;
  }
  for (size_t i = 0; i < 4; i++) {
    kids[i] = list->children[from[list->child_count - 1][i]];
  }
  *v = *list;
  v->children = kids;
  v->child_count = 4;
  return v;
}

/// Four zero radii, those of an inset() without `round` (or without `/`) beside the four of the other side, `like`: a zero of each one's own kind, so that a percentage meets `0%`
/// (both pinned browsers write `inset(10px round 5%)` halfway from `inset(10px round 10%)` to `inset(10px)`), and `0px` beside anything else.
static const GMARK_CSS_Value * zero_radii(css_vb * vb, const GMARK_CSS_Value * like) {
  GMARK_CSS_Value * kids = css_vb_values(vb, 4);
  GMARK_CSS_Value * v = kids ? css_vb_value(vb) : NULL;
  if (!v) {
    return NULL;
  }
  for (size_t i = 0; i < 4; i++) {
    const GMARK_CSS_Value * o = like && like->child_count == 4 ? &like->children[i] : NULL;
    if (o && !o->math && o->kind == GMARK_CSS_VAL_PERCENTAGE) {
      kids[i].kind = GMARK_CSS_VAL_PERCENTAGE;
    }
    else {
      kids[i].kind = GMARK_CSS_VAL_DIMENSION;
      kids[i].unit = o && !o->math && o->kind == GMARK_CSS_VAL_DIMENSION ? o->unit : GMARK_CSS_UNIT_PX;
    }
  }
  v->kind = GMARK_CSS_VAL_LIST;
  v->separator = GMARK_CSS_SEP_SPACE;
  v->children = kids;
  v->child_count = 4;
  return v;
}

/// The parts of a computed inset(): its offsets, and the `round` keyword, the horizontal radii, the `/` token and the vertical radii where it has them. False when the function is not of
/// the shape the grammar gives it: `inset( <length-percentage>{1,4} [ round <'border-radius'> ]? )`, one list of the offsets and the optional round part.
typedef struct {
  const GMARK_CSS_Value * offsets;
  const GMARK_CSS_Value * round;
  const GMARK_CSS_Value * h;
  const GMARK_CSS_Value * slash;
  const GMARK_CSS_Value * v;
  GMARK_CSS_List_Separator sep_whole, sep_round, sep_radii, sep_slash;
} inset_parts;

static bool inset_read(const GMARK_CSS_Value * f, inset_parts * out) {
  memset(out, 0, sizeof *out);
  if (f->kind != GMARK_CSS_VAL_FUNCTION || !fn_is(f, "inset") || f->child_count != 1 || f->children[0].kind != GMARK_CSS_VAL_LIST) {
    return false;
  }
  const GMARK_CSS_Value * w = &f->children[0];
  if (w->child_count < 1 || w->child_count > 2 || w->children[0].kind != GMARK_CSS_VAL_LIST) {
    return false;
  }
  out->sep_whole = w->separator;
  out->offsets = &w->children[0];
  if (w->child_count == 1) {
    return true;
  }
  const GMARK_CSS_Value * r = &w->children[1];
  if (r->kind != GMARK_CSS_VAL_LIST || r->child_count != 2 || r->children[0].kind != GMARK_CSS_VAL_KEYWORD || r->children[1].kind != GMARK_CSS_VAL_LIST) {
    return false;
  }
  out->sep_round = r->separator;
  out->round = &r->children[0];
  const GMARK_CSS_Value * radii = &r->children[1];
  if (radii->child_count < 1 || radii->child_count > 2 || radii->children[0].kind != GMARK_CSS_VAL_LIST) {
    return false;
  }
  out->sep_radii = radii->separator;
  out->h = &radii->children[0];
  if (radii->child_count == 2) {
    const GMARK_CSS_Value * sl = &radii->children[1];
    if (sl->kind != GMARK_CSS_VAL_LIST || sl->child_count != 2 || sl->children[0].kind != GMARK_CSS_VAL_TOKEN || sl->children[1].kind != GMARK_CSS_VAL_LIST) {
      return false;
    }
    out->sep_slash = sl->separator;
    out->slash = &sl->children[0];
    out->v = &sl->children[1];
  }
  return true;
}

/// A list of the given items.
static GMARK_CSS_Value * list_of(css_vb * vb, GMARK_CSS_List_Separator sep, const GMARK_CSS_Value * const * items, size_t n) {
  GMARK_CSS_Value * kids = css_vb_values(vb, n);
  GMARK_CSS_Value * v = kids ? css_vb_value(vb) : NULL;
  if (!v) {
    return NULL;
  }
  for (size_t i = 0; i < n; i++) {
    kids[i] = *items[i];
  }
  v->kind = GMARK_CSS_VAL_LIST;
  v->separator = sep;
  v->children = kids;
  v->child_count = n;
  return v;
}

/// inset() `f` (read as `p`) filled in: four offsets; with `round` (its own, or `round` taken from the other side), four radii, and with `slash` four vertical radii.
static const GMARK_CSS_Value * inset_filled(css_vb * vb, const GMARK_CSS_Value * f, const inset_parts * p, const inset_parts * other) {
  const GMARK_CSS_Value * offsets = four_sides(vb, p->offsets);
  if (!offsets) {
    return NULL;
  }
  const GMARK_CSS_Value * round = p->round ? p->round : other->round;
  const GMARK_CSS_Value * slash = p->slash ? p->slash : other->slash;
  const GMARK_CSS_Value * whole_items[2] = {offsets, NULL};
  size_t whole_n = 1;
  if (round) {
    const GMARK_CSS_Value * h = p->h ? four_sides(vb, p->h) : zero_radii(vb, four_sides(vb, other->h));
    const GMARK_CSS_Value * v = p->v ? four_sides(vb, p->v) : !p->h && other->v ? zero_radii(vb, four_sides(vb, other->v)) : h;
    if (!h || !v) {
      return NULL;
    }
    const GMARK_CSS_Value * radii_items[2] = {h, NULL};
    size_t radii_n = 1;
    if (slash) {
      const GMARK_CSS_Value * sl_items[2] = {slash, v};
      radii_items[1] = list_of(vb, p->slash ? p->sep_slash : other->sep_slash, sl_items, 2);
      if (!radii_items[1]) {
        return NULL;
      }
      radii_n = 2;
    }
    const GMARK_CSS_Value * radii = list_of(vb, p->h ? p->sep_radii : other->sep_radii, radii_items, radii_n);
    const GMARK_CSS_Value * r_items[2] = {round, radii};
    whole_items[1] = radii ? list_of(vb, p->round ? p->sep_round : other->sep_round, r_items, 2) : NULL;
    if (!whole_items[1]) {
      return NULL;
    }
    whole_n = 2;
  }
  const GMARK_CSS_Value * whole = list_of(vb, p->sep_whole, whole_items, whole_n);
  GMARK_CSS_Value * fn = whole ? css_vb_value(vb) : NULL;
  if (!fn) {
    return NULL;
  }
  *fn = *f;
  fn->children = whole;
  fn->child_count = 1;
  return fn;
}

/// `a` and `b` with every pair of inset() functions at the same place in both filled in (`*fa`, `*fb`); the values themselves where there is none. False only when memory ran out.
static bool fill_insets(css_vb * vb, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b, const GMARK_CSS_Value ** fa, const GMARK_CSS_Value ** fb, int depth) {
  *fa = a;
  *fb = b;
  if (depth > MAX_DEPTH || a->kind != b->kind) {
    return true;
  }
  inset_parts pa, pb;
  if (inset_read(a, &pa) && inset_read(b, &pb)) {
    *fa = inset_filled(vb, a, &pa, &pb);
    *fb = *fa ? inset_filled(vb, b, &pb, &pa) : NULL;
    if (!*fa || !*fb) {
      *fa = a;
      *fb = b;
      return vb->status == GMARK_CSS_OK;
    }
    return true;
  }
  if ((a->kind != GMARK_CSS_VAL_LIST && a->kind != GMARK_CSS_VAL_FUNCTION && a->kind != GMARK_CSS_VAL_BLOCK) || a->child_count != b->child_count || a->child_count == 0 || a->math || b->math) {
    return true;
  }
  GMARK_CSS_Value * ka = NULL;
  GMARK_CSS_Value * kb = NULL;
  for (size_t i = 0; i < a->child_count; i++) {
    const GMARK_CSS_Value * x = NULL;
    const GMARK_CSS_Value * y = NULL;
    if (!fill_insets(vb, &a->children[i], &b->children[i], &x, &y, depth + 1)) {
      return false;
    }
    if ((x != &a->children[i] || y != &b->children[i]) && !ka) {
      ka = css_vb_values(vb, a->child_count);
      kb = ka ? css_vb_values(vb, a->child_count) : NULL;
      if (!kb) {
        return false;
      }
      for (size_t j = 0; j < a->child_count; j++) {
        ka[j] = a->children[j];
        kb[j] = b->children[j];
      }
    }
    if (ka) {
      ka[i] = *x;
      kb[i] = *y;
    }
  }
  if (ka) {
    GMARK_CSS_Value * na = css_vb_value(vb);
    GMARK_CSS_Value * nb = na ? css_vb_value(vb) : NULL;
    if (!nb) {
      return false;
    }
    *na = *a;
    na->children = ka;
    *nb = *b;
    nb->children = kb;
    *fa = na;
    *fb = nb;
  }
  return true;
}

/* ---- shape() with path(), and with a shape() written otherwise ----------------------------------------------------------------------------------- */

/* CSS Shapes 1, "Interpolating the shape() Function": "shape() and path() functions can be interpolated with each other if their associated list of path data commands is the same length and
   has the same commands, in order, with the first command of the path() function interpolating with the initial <coordinate-pair> in the shape() function"; unless both are path() the result is a
   shape(). "commands are the same if they use the same command keyword, and use the same <by-to> keyword. For curve and smooth, they also must have the same number of control points", and
   an arc whose sweep or size differ is cw or large for a progress between 0 and 1. Each side is read into the same list of commands from its computed text and written out as one shape().
   A control point's reference must be the same on both sides ("from start" on a `by` command and "from origin" on a `to` command are what is meant when none is written): the
   shape() interpolation pages of web-platform-tests have the others discrete. */

typedef struct {
  const char * p;
  size_t n;
} piece;

typedef enum { SHAPE_VERB_MOVE, SHAPE_VERB_LINE, SHAPE_VERB_HLINE, SHAPE_VERB_VLINE, SHAPE_VERB_CURVE, SHAPE_VERB_SMOOTH, SHAPE_VERB_ARC, SHAPE_VERB_CLOSE } shape_verb;
static const char * const SHAPE_VERBS[] = {"move", "line", "hline", "vline", "curve", "smooth", "arc", "close"};

typedef enum { REF_DEFAULT, REF_START, REF_END, REF_ORIGIN } shape_ref;
static const char * const SHAPE_REFS[] = {"", "start", "end", "origin"};

typedef struct {
  shape_verb verb;
  bool by, cw, large;
  unsigned controls, radii;
  shape_ref ref[2];
  piece end[2], control[2][2], radius[2], rotate;
} shape_cmd;

typedef struct {
  const GMARK_Allocator * al;
  bool even_odd, oom;
  piece from[2];
  shape_cmd * cmds;
  size_t count, cap;
  char * numbers;        ///< The dimensions written from path data, which the pieces point into.
  size_t used, room;
  char * text;           ///< The serialization the pieces of a shape() point into.
} shape_list;

static piece piece_of(const char * s) {
  piece r = {s, strlen(s)};
  return r;
}

static bool piece_is(piece a, const char * s) {
  return a.n == strlen(s) && memcmp(a.p, s, a.n) == 0;
}

static bool piece_same(piece a, piece b) {
  return a.n == b.n && (!a.n || memcmp(a.p, b.p, a.n) == 0);
}

static shape_cmd * shape_add(shape_list * l, shape_verb verb, bool by) {
  if (l->count == l->cap) {
    const size_t cap = l->cap ? l->cap * 2 : 8;
    shape_cmd * grown = gmark_allocator_realloc(l->al, l->cmds, cap * sizeof *grown);
    if (!grown) {
      l->oom = true;
      return NULL;
    }
    l->cmds = grown;
    l->cap = cap;
  }
  shape_cmd * c = &l->cmds[l->count++];
  memset(c, 0, sizeof *c);
  c->verb = verb;
  c->by = by;
  c->rotate = piece_of("0deg");
  return c;
}

/// The next word of `*s`, up to a space or a comma that is in no parentheses; a comma is a word of its own. False at the end.
static bool shape_word(piece * s, piece * out) {
  while (s->n && *s->p == ' ') {
    s->p++;
    s->n--;
  }
  if (!s->n) {
    return false;
  }
  size_t i = 0;
  unsigned depth = 0;
  if (*s->p == ',') {
    i = 1;
  }
  else {
    for (; i < s->n; i++) {
      const char c = s->p[i];
      depth += c == '(';
      depth -= c == ')' && depth;
      if (!depth && (c == ' ' || c == ',')) {
        break;
      }
    }
  }
  out->p = s->p;
  out->n = i;
  s->p += i;
  s->n -= i;
  return true;
}

static bool shape_words(piece * s, piece * out, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (!shape_word(s, &out[i]) || piece_is(out[i], ",")) {
      return false;
    }
  }
  return true;
}

/// Read `shape( [<fill-rule>]? from <x> <y>, <command># )` as the computed layer writes it. False when it is not that.
static bool shape_read(shape_list * l, piece s) {
  piece w;
  if (s.n < 7 || memcmp(s.p, "shape(", 6) != 0 || s.p[s.n - 1] != ')') {
    return false;
  }
  s.p += 6;
  s.n -= 7;
  if (!shape_word(&s, &w)) {
    return false;
  }
  if (piece_is(w, "evenodd") || piece_is(w, "nonzero")) {
    l->even_odd = piece_is(w, "evenodd");
    if (!shape_word(&s, &w)) {
      return false;
    }
  }
  if (!piece_is(w, "from") || !shape_words(&s, l->from, 2)) {
    return false;
  }
  bool more = shape_word(&s, &w);
  while (more) {
    if (!piece_is(w, ",") || !shape_word(&s, &w)) {
      return false;
    }
    size_t v = 0;
    while (v <= SHAPE_VERB_CLOSE && !piece_is(w, SHAPE_VERBS[v])) {
      v++;
    }
    if (v > SHAPE_VERB_CLOSE) {
      return false;
    }
    shape_cmd * c = shape_add(l, (shape_verb)v, false);
    if (!c) {
      return false;
    }
    if (v != SHAPE_VERB_CLOSE) {
      if (!shape_word(&s, &w) || !(piece_is(w, "to") || piece_is(w, "by"))) {
        return false;
      }
      c->by = piece_is(w, "by");
      if (!shape_words(&s, c->end, v == SHAPE_VERB_HLINE || v == SHAPE_VERB_VLINE ? 1 : 2)) {
        return false;
      }
    }
    more = shape_word(&s, &w);
    while (more && !piece_is(w, ",")) {
      if (piece_is(w, "with") || piece_is(w, "/")) {
        const unsigned k = c->controls++;
        if (k > 1 || !shape_words(&s, c->control[k], 2)) {
          return false;
        }
        more = shape_word(&s, &w);
        if (more && piece_is(w, "from")) {
          size_t r = 1;
          if (!shape_word(&s, &w)) {
            return false;
          }
          while (r <= REF_ORIGIN && !piece_is(w, SHAPE_REFS[r])) {
            r++;
          }
          if (r > REF_ORIGIN) {
            return false;
          }
          c->ref[k] = r == (c->by ? REF_START : REF_ORIGIN) ? REF_DEFAULT : (shape_ref)r;
          more = shape_word(&s, &w);
        }
        continue;
      }
      if (piece_is(w, "of")) {
        if (!shape_word(&s, &c->radius[0])) {
          return false;
        }
        c->radii = 1;
        more = shape_word(&s, &w);
        /* the second radius is a length, a percentage or a calculation: not one of the words that follow */
        if (more && !piece_is(w, ",") && !piece_is(w, "cw") && !piece_is(w, "ccw") && !piece_is(w, "large") && !piece_is(w, "small") && !piece_is(w, "rotate")) {
          c->radius[c->radii++] = w;
          more = shape_word(&s, &w);
        }
        continue;
      }
      if (piece_is(w, "cw") || piece_is(w, "ccw")) {
        c->cw = piece_is(w, "cw");
      }
      else if (piece_is(w, "large") || piece_is(w, "small")) {
        c->large = piece_is(w, "large");
      }
      else if (!piece_is(w, "rotate") || !shape_word(&s, &c->rotate)) {
        return false;
      }
      more = shape_word(&s, &w);
    }
  }
  return !l->oom;
}

/// A number of the path data as a length or an angle of its own.
static piece shape_number(shape_list * l, double v, const char * unit) {
  piece r = {"", 0};
  if (l->used + 48 > l->room) {
    l->oom = true;   /* the room is for every number the data can have */
    return r;
  }
  r.p = l->numbers + l->used;
  r.n = num_text(l->numbers + l->used, 40, v);
  memcpy(l->numbers + l->used + r.n, unit, strlen(unit));
  r.n += strlen(unit);
  l->used += r.n + 1;
  return r;
}

/// Read the data of a path() as the same list: SVG 2, "Path Data", whose repeated arguments are the same command again (those of a moveto, a lineto). False when the data does not read or does
/// not begin with a moveto.
static bool shape_read_path(shape_list * l, const GMARK_CSS_String * data) {
  /* a number is at least one byte of the data */
  l->room = (data->length + 1) * 48;
  l->numbers = gmark_allocator_malloc(l->al, l->room);
  if (!l->numbers) {
    l->oom = true;
    return false;
  }
  path_reader r = path_open(data);
  path_token t = path_next(&r);
  if (t != PATH_COMMAND || (r.command != 'M' && r.command != 'm')) {
    return false;
  }
  t = path_next(&r);
  bool first = true;
  char command = r.command;
  for (;;) {
    const bool by = command >= 'a';
    const char upper = by ? (char)(command - 32) : command;
    const unsigned want = upper == 'M' || upper == 'L' || upper == 'T' ? 2 : upper == 'H' || upper == 'V' ? 1 : upper == 'C' ? 6
        : upper == 'S' || upper == 'Q' ? 4 : upper == 'A' ? 7 : 0;
    double a[7];
    if (upper == 'Z') {
      if (!shape_add(l, SHAPE_VERB_CLOSE, false)) {
        return false;
      }
    }
    else {
      for (unsigned i = 0; i < want; i++) {
        if (t != PATH_NUMBER) {
          return false;
        }
        a[i] = r.number;
        t = path_next(&r);
      }
      if (first) {
        l->from[0] = shape_number(l, a[0], "px");
        l->from[1] = shape_number(l, a[1], "px");
      }
      else {
        const shape_verb v = upper == 'M' ? SHAPE_VERB_MOVE : upper == 'L' ? SHAPE_VERB_LINE : upper == 'H' ? SHAPE_VERB_HLINE : upper == 'V' ? SHAPE_VERB_VLINE : upper == 'C' || upper == 'Q' ? SHAPE_VERB_CURVE
            : upper == 'S' || upper == 'T' ? SHAPE_VERB_SMOOTH : upper == 'A' ? SHAPE_VERB_ARC : SHAPE_VERB_CLOSE;
        if (!want || v == SHAPE_VERB_CLOSE) {
          return false;
        }
        shape_cmd * c = shape_add(l, v, by);
        if (!c) {
          return false;
        }
        const unsigned ends = want == 1 ? 1 : 2;
        for (unsigned i = 0; i < ends; i++) {
          c->end[i] = shape_number(l, a[want - ends + i], "px");
        }
        if (v == SHAPE_VERB_CURVE || v == SHAPE_VERB_SMOOTH) {
          c->controls = (want - 2) / 2;
          for (unsigned k = 0; k < c->controls; k++) {
            c->control[k][0] = shape_number(l, a[2 * k], "px");
            c->control[k][1] = shape_number(l, a[2 * k + 1], "px");
          }
        }
        if (v == SHAPE_VERB_ARC) {
          /* "if either rx or ry have negative signs, these are dropped; the absolute value is used instead" */
          c->radii = 2;
          c->radius[0] = shape_number(l, a[0] < 0 ? -a[0] : a[0], "px");
          c->radius[1] = shape_number(l, a[1] < 0 ? -a[1] : a[1], "px");
          c->rotate = shape_number(l, a[2], "deg");
          c->large = a[3] != 0;
          c->cw = a[4] != 0;
        }
      }
    }
    first = false;
    if (t == PATH_END) {
      return !l->oom;
    }
    if (t == PATH_BAD) {
      return false;
    }
    if (t == PATH_COMMAND) {
      command = r.command;
      t = path_next(&r);
    }
    else if (upper == 'Z') {
      return false;
    }
    else if (upper == 'M') {
      command = by ? 'l' : 'L';
    }
  }
}

typedef struct {
  bctx * c;
  char * out;
  size_t n, cap;
  bool oom, fail;   ///< `fail`: a pair of operands that cannot be combined.
} shape_out;

static void shape_put(shape_out * o, const char * s, size_t n) {
  if (o->oom) {
    return;
  }
  if (o->n + n + 1 > o->cap) {
    size_t cap = o->cap ? o->cap : 128;
    while (o->n + n + 1 > cap) {
      cap *= 2;
    }
    char * grown = gmark_allocator_realloc(&o->c->vb.alloc, o->out, cap);
    if (!grown) {
      o->oom = true;
      return;
    }
    o->out = grown;
    o->cap = cap;
  }
  memcpy(o->out + o->n, s, n);
  o->n += n;
}

static void shape_puts(shape_out * o, const char * s) {
  shape_put(o, s, strlen(s));
}

/// The number and the unit (`%`, letters or nothing) a piece is; false for a calculation or a word.
static bool shape_dimension(piece s, double * v, piece * unit) {
  size_t used = 0;
  if (gmath_decimal_parse(s.p, s.n, v, &used, NULL) != GMATH_OK || !used || memchr(s.p + used, '(', s.n - used)) {
    return false;
  }
  unit->p = s.p + used;
  unit->n = s.n - used;
  return true;
}

/// One operand of the result, as calc_node() and the leaves have it: two numbers of one unit are one; a length and a percentage (or a calculation) are a calculation of both, from which a
/// length that is nothing is left out.
static void shape_operand(shape_out * o, piece a, piece b) {
  double x = 0.0, y = 0.0;
  piece ux = {NULL, 0}, uy = {NULL, 0};
  const bool na = shape_dimension(a, &x, &ux), nb = shape_dimension(b, &y, &uy);
  char buf[64];
  if (na && nb && piece_same(ux, uy)) {
    shape_put(o, buf, num_text(buf, sizeof buf, comb(o->c, x, y)));
    shape_put(o, ux.p, ux.n);
    return;
  }
  const bool calc_a = a.n > 2 && memchr(a.p, '(', a.n), calc_b = b.n > 2 && memchr(b.p, '(', b.n);
  if ((!na && !calc_a) || (!nb && !calc_b)) {
    if (!piece_same(a, b)) {
      o->fail = true;   /* a keyword */
    }
    shape_put(o, a.p, a.n);
    return;
  }
  const double wa = o->c->op == CSS_BLEND_LERP ? 1.0 - o->c->p : 1.0, wb = o->c->op == CSS_BLEND_LERP ? o->c->p : 1.0;
  const bool nothing_a = na && !piece_is(ux, "%") && (wa == 0.0 || x == 0.0), nothing_b = nb && !piece_is(uy, "%") && (wb == 0.0 || y == 0.0);
  const bool drop_a = nothing_a && !nothing_b, drop_b = nothing_b && !nothing_a;
  shape_puts(o, "calc(");
  if (!drop_a) {
    shape_puts(o, "(");
    shape_put(o, a.p, a.n);
    shape_puts(o, ") * ");
    shape_put(o, buf, num_text(buf, sizeof buf, wa));
  }
  if (!drop_a && !drop_b) {
    shape_puts(o, " + ");
  }
  if (!drop_b) {
    shape_puts(o, "(");
    shape_put(o, b.p, b.n);
    shape_puts(o, ") * ");
    shape_put(o, buf, num_text(buf, sizeof buf, wb));
  }
  shape_puts(o, ")");
}

/// Two operands with a space before each.
static void shape_pair(shape_out * o, const piece a[2], const piece b[2], unsigned n) {
  for (unsigned i = 0; i < n; i++) {
    shape_puts(o, " ");
    shape_operand(o, a[i], b[i]);
  }
}

/// A flag of an arc that the two ends may differ in: `set` (cw, large) between them.
static bool shape_flag(shape_out * o, bool a, bool b) {
  if (a == b) {
    return a;
  }
  if (o->c->op != CSS_BLEND_LERP) {
    o->fail = true;
    return a;
  }
  return o->c->p <= 0.0 ? a : o->c->p >= 1.0 ? b : true;
}

static void shape_write(shape_out * o, const shape_list * a, const shape_list * b) {
  if (a->even_odd != b->even_odd || a->count != b->count) {
    o->fail = true;
    return;
  }
  shape_puts(o, a->even_odd ? "shape(evenodd from" : "shape(from");
  shape_pair(o, a->from, b->from, 2);
  for (size_t i = 0; i < a->count && !o->fail && !o->oom; i++) {
    const shape_cmd * x = &a->cmds[i], * y = &b->cmds[i];
    piece xr[2] = {x->radius[0], x->radius[1]}, yr[2] = {y->radius[0], y->radius[1]};
    unsigned radii = x->radii;
    if (x->radii != y->radii) {
      /* one radius is both, except a percentage, which is then of the box's direction-agnostic size */
      const piece one = x->radii == 1 ? xr[0] : yr[0];
      if (!x->radii || !y->radii || memchr(one.p, '%', one.n)) {
        o->fail = true;
        return;
      }
      (x->radii == 1 ? xr : yr)[1] = one;
      radii = 2;
    }
    if (x->verb != y->verb || x->by != y->by || x->controls != y->controls || x->ref[0] != y->ref[0] || x->ref[1] != y->ref[1]) {
      o->fail = true;
      return;
    }
    shape_puts(o, ", ");
    shape_puts(o, SHAPE_VERBS[x->verb]);
    if (x->verb == SHAPE_VERB_CLOSE) {
      continue;
    }
    shape_puts(o, x->by ? " by" : " to");
    shape_pair(o, x->end, y->end, x->verb == SHAPE_VERB_HLINE || x->verb == SHAPE_VERB_VLINE ? 1 : 2);
    for (unsigned k = 0; k < x->controls; k++) {
      shape_puts(o, k ? " /" : " with");
      shape_pair(o, x->control[k], y->control[k], 2);
      if (x->ref[k] != REF_DEFAULT) {
        shape_puts(o, " from ");
        shape_puts(o, SHAPE_REFS[x->ref[k]]);
      }
    }
    if (x->verb != SHAPE_VERB_ARC) {
      continue;
    }
    if (radii) {
      shape_puts(o, " of");
      shape_pair(o, xr, yr, radii);
    }
    if (shape_flag(o, x->cw, y->cw)) {
      shape_puts(o, " cw");
    }
    if (shape_flag(o, x->large, y->large)) {
      shape_puts(o, " large");
    }
    shape_puts(o, " rotate ");
    shape_operand(o, x->rotate, y->rotate);
  }
  shape_puts(o, ")");
}

/// Whether a function is `shape()`.
static bool is_shape(const GMARK_CSS_Value * f) {
  return f->kind == GMARK_CSS_VAL_FUNCTION && fn_is(f, "shape");
}

/// Read a shape() or a path() value. False when it does not read; `l->oom` says when memory was the reason.
static bool shape_load(bctx * c, shape_list * l, const GMARK_CSS_Value * v) {
  l->al = &c->vb.alloc;
  if (is_shape(v)) {
    size_t n = 0;
    l->text = value_text(l->al, v, &n);
    if (!l->text) {
      l->oom = true;
      return false;
    }
    const piece s = {l->text, n};
    return shape_read(l, s);
  }
  const GMARK_CSS_Value * data = &v->children[0];
  if (data->kind == GMARK_CSS_VAL_LIST && data->child_count) {
    l->even_odd = fn_is_word(&data->children[0], "evenodd");
    data = &data->children[data->child_count - 1];
  }
  return data->kind == GMARK_CSS_VAL_STRING && shape_read_path(l, &data->text);
}

static void shape_free(shape_list * l) {
  if (l->al) {
    gmark_allocator_free(l->al, l->cmds);
    gmark_allocator_free(l->al, l->numbers);
    free_text(l->al, l->text);
  }
}

/// The shape() the two combine to, or NULL where they do not (`c->vb.status` says when it failed instead).
static const GMARK_CSS_Value * shape_blend(bctx * c, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b) {
  shape_list x, y;
  memset(&x, 0, sizeof x);
  memset(&y, 0, sizeof y);
  shape_out o = {c, NULL, 0, 0, false, false};
  const GMARK_CSS_Value * out = NULL;
  const bool read = shape_load(c, &x, a) && shape_load(c, &y, b);
  if (read) {
    shape_write(&o, &x, &y);
  }
  if (x.oom || y.oom || o.oom) {
    css_vb_fail(&c->vb, GMARK_CSS_E_OOM);
  }
  else if (read && !o.fail) {
    out = text_node(c, o.out, o.n);
  }
  gmark_allocator_free(&c->vb.alloc, o.out);
  shape_free(&x);
  shape_free(&y);
  return out;
}

static bool has_shape(const GMARK_CSS_Value * v, int depth) {
  if (depth > MAX_DEPTH) {
    return false;
  }
  if (is_shape(v)) {
    return true;
  }
  if (v->kind == GMARK_CSS_VAL_LIST) {
    for (size_t i = 0; i < v->child_count; i++) {
      if (has_shape(&v->children[i], depth + 1)) {
        return true;
      }
    }
  }
  return false;
}

/// `*a` and `*b` with every shape() that meets a path(), or a shape() of another form, at the same place replaced on both sides by what the two combine to. `*done` says that one was.
static bool mix_shapes(bctx * c, const GMARK_CSS_Value ** a, const GMARK_CSS_Value ** b, bool * done, int depth) {
  const GMARK_CSS_Value * x = *a, * y = *b;
  if (depth > MAX_DEPTH) {
    return true;
  }
  if ((is_shape(x) && (is_path(y) || (is_shape(y) && !compat(x, y, 0, c->op)))) || (is_shape(y) && is_path(x))) {
    const GMARK_CSS_Value * r = shape_blend(c, x, y);
    if (r) {
      *a = *b = r;
      *done = true;
    }
    return c->vb.status == GMARK_CSS_OK;
  }
  if (x->kind != GMARK_CSS_VAL_LIST || y->kind != GMARK_CSS_VAL_LIST || x->child_count != y->child_count) {
    return true;
  }
  GMARK_CSS_Value * kx = css_vb_values(&c->vb, x->child_count), * ky = css_vb_values(&c->vb, x->child_count);
  GMARK_CSS_Value * nx = css_vb_value(&c->vb), * ny = css_vb_value(&c->vb);
  if (!kx || !ky || !nx || !ny) {
    return false;
  }
  bool here = false;
  for (size_t i = 0; i < x->child_count; i++) {
    const GMARK_CSS_Value * u = &x->children[i], * v = &y->children[i];
    if (!mix_shapes(c, &u, &v, &here, depth + 1)) {
      return false;
    }
    kx[i] = *u;
    ky[i] = *v;
  }
  if (here) {
    *nx = *x;
    nx->children = kx;
    *ny = *y;
    ny->children = ky;
    *a = nx;
    *b = ny;
    *done = true;
  }
  return true;
}

/* ---- the entry point ---------------------------------------------------------------------------------------------------------------------------- */

static GMARK_CSS_Status finish(const GMARK_Allocator * alloc, const GMARK_CSS_Value * v, char ** text, size_t * length) {
  GMARK_CSS_Serialize_Options so;
  memset(&so, 0, sizeof so);
  so.allocator = alloc;
  so.numbers = GMARK_CSS_NUMBERS_EXACT;
  return gmark_css_serialize_value_buffer(v, &so, text, length);
}

GMARK_CSS_Status css_interp_discrete(const GMARK_Allocator * alloc, css_blend_op op, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b, double p, char ** text, size_t * length,
    bool * discrete) {
  if (discrete) {
    *discrete = true;
  }
  return finish(alloc, op == CSS_BLEND_LERP && p < 0.5 ? a : b, text, length);
}

GMARK_CSS_Status css_interp_text(const GMARK_Allocator * alloc, css_blend_op op, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b, double p, const GMARK_CSS_Value * current_color,
    char ** text, size_t * length, bool * discrete) {
  if (discrete) {
    *discrete = false;
  }
  if (!a || !b || !text || !length) {
    return GMARK_CSS_E_INVALID;
  }
  if (!alloc) {
    alloc = gmark_allocator_default();
  }
  /* before the ends are taken as they are: between a shape() and a path() an end is a shape() too */
  if (has_shape(a, 0) || has_shape(b, 0)) {
    bctx c;
    c.op = op;
    c.p = p;
    c.current = current_color;
    c.status = GMARK_CSS_OK;
    if (!css_vb_begin(&c.vb, alloc, 0)) {
      return c.vb.status;
    }
    const GMARK_CSS_Value * fa = a, * fb = b;
    bool done = false;
    GMARK_CSS_Status st = mix_shapes(&c, &fa, &fb, &done, 0) ? c.vb.status : (c.vb.status != GMARK_CSS_OK ? c.vb.status : GMARK_CSS_E_OOM);
    done = done && st == GMARK_CSS_OK && compat(fa, fb, 0, op);
    if (done) {
      const GMARK_CSS_Value * r = blend(&c, fa, fb);
      st = c.vb.status != GMARK_CSS_OK ? c.vb.status : r ? finish(alloc, r, text, length) : GMARK_CSS_E_INTERNAL;
    }
    css_vb_abort(&c.vb);
    if (done || st != GMARK_CSS_OK) {
      return st;
    }
  }
  /* "the value at the first or the last progress is the value itself", except where the pair mixes a length with a percentage: the result of combining them is a calculation that has both,
     `calc(10px + 0%)` at 0 for `10px` and `100%` (both engines: the percentage term stays when it is zero and the length term goes when it is, so the end is `100%`) */
  const bool mixed = op == CSS_BLEND_LERP && (p == 0.0 || p == 1.0) && compat(a, b, 0, op) && mixes_percentage(a, b, 0);
  if (op == CSS_BLEND_LERP && p == 0.0 && !mixed) {
    return finish(alloc, a, text, length);
  }
  if (op == CSS_BLEND_LERP && p == 1.0 && !mixed) {
    return finish(alloc, b, text, length);
  }
  {
    /* a list of transform functions (or `none`): Transforms 1 and 2, which combine functions of different names that share a primitive, and the rest through matrices */
    bool handled = false;
    const GMARK_CSS_Status ts = css_interp_transform(alloc, op, a, b, p, text, length, discrete, &handled);
    if (handled || ts != GMARK_CSS_OK) {
      return ts;
    }
  }
  bctx c;
  c.op = op;
  c.p = p;
  c.current = current_color;
  c.status = GMARK_CSS_OK;
  if (!css_vb_begin(&c.vb, alloc, 0)) {
    return c.vb.status;
  }
  const GMARK_CSS_Value * fa = a;
  const GMARK_CSS_Value * fb = b;
  if (!compat(a, b, 0, op) && !fill_insets(&c.vb, a, b, &fa, &fb, 0)) {
    const GMARK_CSS_Status st = c.vb.status != GMARK_CSS_OK ? c.vb.status : GMARK_CSS_E_OOM;
    css_vb_abort(&c.vb);
    return st;
  }
  if (!compat(fa, fb, 0, op)) {
    css_vb_abort(&c.vb);
    return css_interp_discrete(alloc, op, a, b, p, text, length, discrete);
  }
  const GMARK_CSS_Value * r = blend(&c, fa, fb);
  GMARK_CSS_Status st = c.vb.status;
  if (st == GMARK_CSS_OK && r) {
    st = finish(alloc, r, text, length);
  }
  else if (st == GMARK_CSS_OK) {
    st = GMARK_CSS_E_INTERNAL;
  }
  css_vb_abort(&c.vb);
  return st;
}

/* ---- a pair ----------------------------------------------------------------------------------------------------------------------------------------- */

/// A pair of values: a list of two with the space separator.
static bool is_pair(const GMARK_CSS_Value * v) {
  return v->kind == GMARK_CSS_VAL_LIST && v->child_count == 2 && v->separator == GMARK_CSS_SEP_SPACE;
}

/// The value a list of one item stands for (the declaration `20px` of a property of `<length-percentage>{1,2}` is a list of one), or the value itself.
static const GMARK_CSS_Value * member_of(const GMARK_CSS_Value * v) {
  return v->kind == GMARK_CSS_VAL_LIST && v->child_count == 1 ? &v->children[0] : v;
}

GMARK_CSS_Status css_interp_pair(const GMARK_Allocator * alloc, css_blend_op op, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b, double p, const GMARK_CSS_Value * current_color, char ** text,
    size_t * length, bool * discrete) {
  const bool a_is_pair = a && is_pair(a);
  const GMARK_CSS_Value * single = !a || !b ? NULL : member_of(a_is_pair ? b : a);
  if (!single || a_is_pair == is_pair(b) || !is_lp(single) || is_pair(single)) {
    return css_interp_text(alloc, op, a, b, p, current_color, text, length, discrete);
  }
  /* the computed value of the property is a pair ("pair of computed <length-percentage> values"), and a value written with one of them is the pair of it twice: `20px` and `10px 30px` are two
     pairs and are combined by their members */
  css_vb vb;
  if (!css_vb_begin(&vb, alloc ? alloc : gmark_allocator_default(), 0)) {
    return vb.status;
  }
  GMARK_CSS_Value * kids = css_vb_values(&vb, 2);
  GMARK_CSS_Value * doubled = css_vb_value(&vb);
  if (!kids || !doubled) {
    GMARK_CSS_Status st = vb.status;
    css_vb_abort(&vb);
    return st;
  }
  kids[0] = *single;
  kids[1] = *single;
  *doubled = *(a_is_pair ? a : b);
  doubled->children = kids;
  doubled->child_count = 2;
  const GMARK_CSS_Status st = css_interp_text(alloc, op, a_is_pair ? a : doubled, a_is_pair ? doubled : b, p, current_color, text, length, discrete);
  css_vb_abort(&vb);
  return st;
}

/* ---- font-palette -------------------------------------------------------------------------------------------------------------------------------- */

GMARK_CSS_Status css_interp_palette(const GMARK_Allocator * alloc, css_blend_op op, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b, double p, char ** text, size_t * length, bool * discrete) {
  if (discrete) {
    *discrete = false;
  }
  if (!a || !b || !text || !length) {
    return GMARK_CSS_E_INVALID;
  }
  if (!alloc) {
    alloc = gmark_allocator_default();
  }
  /* "Animation type: by computed value" (Fonts 4, `font-palette`): the palette that is the interpolation between the two is a `palette-mix()` of them, "interpolating, per [css-color-4#interpolation],
     for each palette color index", in the color space the function's default names (Oklab), and a mix cannot be outside its two palettes: the progress is clamped to [0, 1] (a percentage is in
     [0, 100]). Addition and accumulation are replacement ("<color> type is not additive", the pinned page), and two palettes that are one palette are that palette ("must be simplified to a
     single keyword or identifier if resulting palette is equivalent"). */
  GMARK_CSS_Serialize_Options so;
  memset(&so, 0, sizeof so);
  so.allocator = alloc;
  so.numbers = GMARK_CSS_NUMBERS_EXACT;
  char *ta = NULL, *tb = NULL;
  size_t na = 0, nb = 0;
  GMARK_CSS_Status st = gmark_css_serialize_value_buffer(a, &so, &ta, &na);
  if (st == GMARK_CSS_OK) {
    st = gmark_css_serialize_value_buffer(b, &so, &tb, &nb);
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_serialize_buffer_free(&so, ta);
    gmark_css_serialize_buffer_free(&so, tb);
    return st;
  }
  if (op != CSS_BLEND_LERP || p >= 1.0) {
    *text = tb;
    *length = nb;
    gmark_css_serialize_buffer_free(&so, ta);
    return GMARK_CSS_OK;
  }
  if (p <= 0.0 || (na == nb && memcmp(ta, tb, na) == 0)) {
    *text = ta;
    *length = na;
    gmark_css_serialize_buffer_free(&so, tb);
    return GMARK_CSS_OK;
  }
  /* the percentages are written by the library's own number writer (no host printf: the text is the same on every host) */
  char pct_b[330], pct_a[330];
  const size_t lb = css_exact_number(p * 100.0, pct_b), la = css_exact_number(100.0 - p * 100.0, pct_a);
  static const char head[] = "palette-mix(in oklab, ";
  const size_t need = (sizeof head - 1) + na + 1 + la + 3 + nb + 1 + lb + 2;
  char * out = gmark_allocator_malloc(alloc, need + 1);
  if (!out) {
    st = GMARK_CSS_E_OOM;
  }
  else {
    size_t k = 0;
    memcpy(out + k, head, sizeof head - 1);
    k += sizeof head - 1;
    memcpy(out + k, ta, na);
    k += na;
    out[k++] = ' ';
    memcpy(out + k, pct_a, la);
    k += la;
    memcpy(out + k, "%, ", 3);
    k += 3;
    memcpy(out + k, tb, nb);
    k += nb;
    out[k++] = ' ';
    memcpy(out + k, pct_b, lb);
    k += lb;
    out[k++] = '%';
    out[k++] = ')';
    out[k] = '\0';
    *text = out;
    *length = k;
  }
  gmark_css_serialize_buffer_free(&so, ta);
  gmark_css_serialize_buffer_free(&so, tb);
  return st;
}
