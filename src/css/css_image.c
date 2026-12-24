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
 * Images (CSS Images 3 and 4), the <position> type they use, and the color interpolation method of gradients.
 *
 * Reference: CSS Images Module Level 4, Editor's Draft of 8 October 2026 (served 2026-10-22); CSS Values 4 section 8.3; CSS Color 5 section 9.1.
 *
 * The grammars are the drafts' own (Value Definition Syntax), retrieved 2026-10-22; where the
 * served draft differs from an older text the served one is followed and the difference is noted
 * beside the entry.
 * **Implicitly omitted commas are written out.** Values 4, 2.2 omits a comma from the match when the terms around it are omitted
 * (`steps(4)` for `steps( <integer> , <step-position>? )`). The engine keeps a literal comma that separates a possibly empty term
 * as a token, so the grammars here say it with a group (`steps( <integer> [ , <step-position> ]? )`), which matches the same inputs.
 *
 * They are matched by the Value Definition Syntax engine; nothing here is code.
 */

#include "css_function_internal.h"

static const css_fn_type TYPES[] = {
  /* Values 4, 8.3.2: the position, in its four forms (the three-value form is not in it, the draft says so) */
  {"position", GMARK_CSS_REF_TYPE,
      "[ [ left | center | right | top | bottom | <length-percentage> ] | [ left | center | right ] && [ top | center | bottom ] | [ left | center | right | <length-percentage> ] [ top | center | bottom | <length-percentage> ] | [ [ left | right ] <length-percentage> ] && [ [ top | bottom ] <length-percentage> ] ]"},
  /* Images 4, 2: <image>; paint() is CSS Painting API Level 1; -webkit-image-set() is Images 4 appendix A's alias */
  {"image", GMARK_CSS_REF_TYPE,
      "<url> | <image()> | <image-set()> | <-webkit-image-set()> | <cross-fade()> | <element()> | <paint()> | <filter()> | <gradient>"},
  /* Images 4, 2.5: the served draft has only this form (the older annotations moved to Images 5) */
  {"image()", GMARK_CSS_REF_TYPE,
      "image( <color> )"},
  {"image-set()", GMARK_CSS_REF_TYPE,
      "image-set( <image-set-option># )"},
  /* Images 4, appendix A: accepted as image-set() */
  {"-webkit-image-set()", GMARK_CSS_REF_TYPE,
      "-webkit-image-set( <image-set-option># )"},
  {"image-set-option", GMARK_CSS_REF_TYPE,
      "[ <image> | <string> ] [ <resolution> || type( <string> ) ]?"},
  {"cross-fade()", GMARK_CSS_REF_TYPE,
      "cross-fade( <cf-image># )"},
  {"cf-image", GMARK_CSS_REF_TYPE,
      "[ <image> | <color> ] && <percentage [0,100]>?"},
  /* Images 4, 3: <id-selector>, an ID selector, which is a hash token */
  {"element()", GMARK_CSS_REF_TYPE,
      "element( <hash-token> )"},
  /* CSS Painting API 1: paint( <ident>, <declaration-value>? ) */
  {"paint()", GMARK_CSS_REF_TYPE,
      "paint( <ident> [ , <declaration-value>? ]? )"},
  /* Filter Effects 1, "Filter CSS <image> values", without the <string> it had (w3c/csswg-drafts issue 14833, resolved 2026-12-14: "Remove <string> from filter() function") */
  {"filter()", GMARK_CSS_REF_TYPE,
      "filter( <image>, <filter-value-list> )"},
  {"filter-value-list", GMARK_CSS_REF_TYPE,
      "[ <filter-function> | <url> ]+"},
  {"filter-function", GMARK_CSS_REF_TYPE,
      "<blur()> | <brightness()> | <contrast()> | <drop-shadow()> | <grayscale()> | <hue-rotate()> | <invert()> | <opacity()> | <sepia()> | <saturate()>"},
  /* 6.1: "Negative values are not allowed" for each amount but the angle, and the deviation of a shadow is read as
     the blur radius of `box-shadow`, whose range is [0,∞]; the grammars there write no range */
  {"blur()", GMARK_CSS_REF_TYPE,
      "blur( <length [0,∞]>? )"},
  {"brightness()", GMARK_CSS_REF_TYPE,
      "brightness( [ <number [0,∞]> | <percentage [0,∞]> ]? )"},
  {"contrast()", GMARK_CSS_REF_TYPE,
      "contrast( [ <number [0,∞]> | <percentage [0,∞]> ]? )"},
  {"drop-shadow()", GMARK_CSS_REF_TYPE,
      "drop-shadow( [ <color>? && [ <length>{2} <length [0,∞]>? ] ] )"},
  {"grayscale()", GMARK_CSS_REF_TYPE,
      "grayscale( [ <number [0,∞]> | <percentage [0,∞]> ]? )"},
  {"hue-rotate()", GMARK_CSS_REF_TYPE,
      "hue-rotate( [ <angle> | <zero> ]? )"},
  {"invert()", GMARK_CSS_REF_TYPE,
      "invert( [ <number [0,∞]> | <percentage [0,∞]> ]? )"},
  {"opacity()", GMARK_CSS_REF_TYPE,
      "opacity( [ <number [0,∞]> | <percentage [0,∞]> ]? )"},
  {"sepia()", GMARK_CSS_REF_TYPE,
      "sepia( [ <number [0,∞]> | <percentage [0,∞]> ]? )"},
  {"saturate()", GMARK_CSS_REF_TYPE,
      "saturate( [ <number [0,∞]> | <percentage [0,∞]> ]? )"},
  /* Images 4, 3 */
  {"gradient", GMARK_CSS_REF_TYPE,
      "<linear-gradient()> | <repeating-linear-gradient()> | <radial-gradient()> | <repeating-radial-gradient()> | <conic-gradient()> | <repeating-conic-gradient()> | <legacy-gradient()>"},
  /* Compatibility Standard, "CSS Gradient Functions": each of the four prefixed gradients "must be treated as an alias of" the unprefixed one "as defined in [css3-images-20110217]",
     whose syntax (5.1.1 and 5.2.1 of that draft) is the one below: the side or corner a linear gradient starts at, or an angle counted counterclockwise from east, and a radial
     gradient's position, then a shape and a size or two lengths. It has no `to`, no `at`, no color interpolation method and no color hint. */
  {"legacy-gradient()", GMARK_CSS_REF_TYPE,
      "<-webkit-linear-gradient()> | <-webkit-repeating-linear-gradient()> | <-webkit-radial-gradient()> | <-webkit-repeating-radial-gradient()>"},
  {"-webkit-linear-gradient()", GMARK_CSS_REF_TYPE,
      "-webkit-linear-gradient( <legacy-linear-syntax> )"},
  {"-webkit-repeating-linear-gradient()", GMARK_CSS_REF_TYPE,
      "-webkit-repeating-linear-gradient( <legacy-linear-syntax> )"},
  {"legacy-linear-syntax", GMARK_CSS_REF_TYPE,
      "[ [ <legacy-side-or-corner> | <angle> | <zero> ] , ]? <legacy-color-stop>#{2,}"},
  {"legacy-side-or-corner", GMARK_CSS_REF_TYPE,
      "[ left | right ] || [ top | bottom ]"},
  {"-webkit-radial-gradient()", GMARK_CSS_REF_TYPE,
      "-webkit-radial-gradient( <legacy-radial-syntax> )"},
  {"-webkit-repeating-radial-gradient()", GMARK_CSS_REF_TYPE,
      "-webkit-repeating-radial-gradient( <legacy-radial-syntax> )"},
  {"legacy-radial-syntax", GMARK_CSS_REF_TYPE,
      "[ <position> , ]? [ [ [ circle | ellipse ] || <legacy-radial-size> | <length-percentage [0,∞]>{2} ] , ]? <legacy-color-stop>#{2,}"},
  {"legacy-radial-size", GMARK_CSS_REF_TYPE,
      "closest-side | closest-corner | farthest-side | farthest-corner | contain | cover"},
  {"legacy-color-stop", GMARK_CSS_REF_TYPE,
      "<color> <length-percentage>?"},
  {"linear-gradient()", GMARK_CSS_REF_TYPE,
      "linear-gradient( <linear-gradient-syntax> )"},
  {"repeating-linear-gradient()", GMARK_CSS_REF_TYPE,
      "repeating-linear-gradient( <linear-gradient-syntax> )"},
  {"linear-gradient-syntax", GMARK_CSS_REF_TYPE,
      "[ [ [ <angle> | <zero> | to <side-or-corner> ] || <color-interpolation-method> ] , ]? <color-stop-list>"},
  {"side-or-corner", GMARK_CSS_REF_TYPE,
      "[ left | right ] || [ top | bottom ]"},
  {"radial-gradient()", GMARK_CSS_REF_TYPE,
      "radial-gradient( <radial-gradient-syntax> )"},
  {"repeating-radial-gradient()", GMARK_CSS_REF_TYPE,
      "repeating-radial-gradient( <radial-gradient-syntax> )"},
  {"radial-gradient-syntax", GMARK_CSS_REF_TYPE,
      "[ [ [ [ [ circle || [ <radial-extent> | <length [0,∞]> ] ] | [ ellipse || [ <radial-extent>{1,2} | <length-percentage [0,∞]>{2} ] ] ]? [ at <position> ]? ]! "
      "|| <color-interpolation-method> ] , ]? <color-stop-list>"},
  /* Images 4, 3.2: what the shapes take. A gradient's size, above, is no single percentage, and an ellipse's no single length: both browsers drop these */
  {"radial-size", GMARK_CSS_REF_TYPE,
      "<radial-extent>{1,2} | <length-percentage [0,∞]>{1,2}"},
  {"radial-extent", GMARK_CSS_REF_TYPE,
      "closest-corner | closest-side | farthest-corner | farthest-side"},
  {"conic-gradient()", GMARK_CSS_REF_TYPE,
      "conic-gradient( <conic-gradient-syntax> )"},
  {"repeating-conic-gradient()", GMARK_CSS_REF_TYPE,
      "repeating-conic-gradient( <conic-gradient-syntax> )"},
  {"conic-gradient-syntax", GMARK_CSS_REF_TYPE,
      "[ [ [ [ from [ <angle> | <zero> ] ]? [ at <position> ]? ]! || <color-interpolation-method> ] , ]? <angular-color-stop-list>"},
  {"color-stop-list", GMARK_CSS_REF_TYPE,
      "<linear-color-stop> [ , [ [ <linear-color-hint> , ]? <linear-color-stop> ]# ]?"},
  {"linear-color-stop", GMARK_CSS_REF_TYPE,
      "<color> <color-stop-length>?"},
  {"linear-color-hint", GMARK_CSS_REF_TYPE,
      "<length-percentage>"},
  {"color-stop-length", GMARK_CSS_REF_TYPE,
      "<length-percentage>{1,2}"},
  {"angular-color-stop-list", GMARK_CSS_REF_TYPE,
      "<angular-color-stop> [ , [ [ <angular-color-hint> , ]? <angular-color-stop> ]# ]?"},
  {"angular-color-stop", GMARK_CSS_REF_TYPE,
      "<color> <color-stop-angle>?"},
  {"angular-color-hint", GMARK_CSS_REF_TYPE,
      "<angle-percentage> | <zero>"},
  {"color-stop-angle", GMARK_CSS_REF_TYPE,
      "[ <angle-percentage> | <zero> ]{1,2}"},
  /* Color 5, 9.1 */
  {"color-interpolation-method", GMARK_CSS_REF_TYPE,
      "in [ <rectangular-color-space> | <polar-color-space> <hue-interpolation-method>? | <custom-color-space> ]"},
  {"rectangular-color-space", GMARK_CSS_REF_TYPE,
      "srgb | srgb-linear | display-p3 | display-p3-linear | a98-rgb | prophoto-rgb | rec2020 | lab | oklab | <xyz-space>"},
  {"polar-color-space", GMARK_CSS_REF_TYPE,
      "hsl | hwb | lch | oklch"},
  {"custom-color-space", GMARK_CSS_REF_TYPE,
      "<dashed-ident>"},
  {"xyz-space", GMARK_CSS_REF_TYPE,
      "xyz | xyz-d50 | xyz-d65"},
  {"hue-interpolation-method", GMARK_CSS_REF_TYPE,
      "[ shorter | longer | increasing | decreasing ] hue"},
};

const css_fn_type * css_image_types(size_t * count) {
  *count = sizeof TYPES / sizeof TYPES[0];
  return TYPES;
}

/* ---- the typed views ------------------------------------------------------------------------ */

#include <string.h>

#include <ghoti.io/markup/css/css_color.h>

GMARK_CSS_Image_Kind gmark_css_image_kind(const GMARK_CSS_Value * v) {
  if (!v) {
    return GMARK_CSS_IMAGE_NONE;
  }
  if (v->kind == GMARK_CSS_VAL_URL) {
    return GMARK_CSS_IMAGE_URL;
  }
  if (v->kind != GMARK_CSS_VAL_FUNCTION || v->math) {
    return GMARK_CSS_IMAGE_NONE;
  }
  if (css_fn_name_is(&v->text, "url") || css_fn_name_is(&v->text, "src")) {
    return GMARK_CSS_IMAGE_URL;
  }
  if (css_fn_name_is(&v->text, "image")) {
    return GMARK_CSS_IMAGE_IMAGE;
  }
  if (css_fn_name_is(&v->text, "image-set") || css_fn_name_is(&v->text, "-webkit-image-set")) {
    return GMARK_CSS_IMAGE_IMAGE_SET;
  }
  if (css_fn_name_is(&v->text, "cross-fade")) {
    return GMARK_CSS_IMAGE_CROSS_FADE;
  }
  if (css_fn_name_is(&v->text, "filter")) {
    return GMARK_CSS_IMAGE_FILTER;
  }
  if (css_fn_name_is(&v->text, "element")) {
    /* `content` has a function of the same name that takes the name of a running element and is no image (Generated Content for Paged Media 3, 1.2.3) */
    const GMARK_CSS_Value * first = v->child_count ? &v->children[0] : NULL;
    while (first && first->kind == GMARK_CSS_VAL_LIST) {
      first = first->child_count ? &first->children[0] : NULL;
    }
    return first && first->kind == GMARK_CSS_VAL_CUSTOM_IDENT ? GMARK_CSS_IMAGE_NONE : GMARK_CSS_IMAGE_ELEMENT;
  }
  if (css_fn_name_is(&v->text, "paint")) {
    return GMARK_CSS_IMAGE_PAINT;
  }
  if (gmark_css_function_family(v->text.data, v->text.length) == GMARK_CSS_FN_FAMILY_GRADIENT) {
    return GMARK_CSS_IMAGE_GRADIENT;
  }
  return GMARK_CSS_IMAGE_NONE;
}

GMARK_CSS_Status gmark_css_image_set_options(const GMARK_CSS_Value * value, const GMARK_Allocator * allocator, bool * valid,
    GMARK_CSS_Image_Set_Option ** options, size_t * count) {
  if (!value || !valid || !options || !count) {
    return GMARK_CSS_E_INVALID;
  }
  *valid = false;
  *options = NULL;
  *count = 0;
  if (gmark_css_image_kind(value) != GMARK_CSS_IMAGE_IMAGE_SET) {
    return GMARK_CSS_OK;
  }
  const GMARK_Allocator * a = allocator ? allocator : gmark_allocator_default();
  css_leafvec lv;
  if (!css_fn_leaves(a, value, &lv)) {
    return GMARK_CSS_E_OOM;
  }
  size_t segs = 1;
  for (size_t i = 0; i < lv.n; i++) {
    if (!lv.v[i]) {
      segs++;
    }
  }
  GMARK_CSS_Image_Set_Option * o = gmark_allocator_calloc(a, segs, sizeof *o);
  if (!o) {
    css_fn_leaves_free(a, &lv);
    return GMARK_CSS_E_OOM;
  }
  size_t n = 0;
  bool have = false;
  for (size_t i = 0; i <= lv.n; i++) {
    if (i == lv.n || !lv.v[i]) {
      if (have) {
        n++;
        have = false;
      }
      continue;
    }
    const GMARK_CSS_Value * v = lv.v[i];
    GMARK_CSS_Image_Set_Option * cur = &o[n];
    if (!have) {
      cur->image = v;
      cur->resolution = 1.0;
      have = true;
      continue;
    }
    double x;
    if (v->kind == GMARK_CSS_VAL_FUNCTION && !v->math && css_fn_name_is(&v->text, "type")) {
      cur->type = v;
    }
    else if (css_fn_leaf_number(v, &x, NULL) == 5) {
      cur->resolution = x;
      cur->resolution_written = true;
    }
  }
  css_fn_leaves_free(a, &lv);
  if (n == 0) {
    gmark_allocator_free(a, o);
    return GMARK_CSS_OK; /* an image-set() with no option: not valid */
  }
  *options = o;
  *count = n;
  *valid = true;
  return GMARK_CSS_OK;
}

/* ---- gradients -------------------------------------------------------------------------------- */

/// The kind of a gradient from its function name, compared by length: `repeating-` and then `linear-`, `radial-` or `conic-` and `gradient`.
static bool gradient_kind(const GMARK_CSS_String * name, GMARK_CSS_Gradient_Kind * kind, bool * repeating) {
  static const char REP[] = "repeating-";
  GMARK_CSS_String s = *name;
  *repeating = false;
  if (s.length > 8 && css_fn_name_is(&(GMARK_CSS_String){s.data, 8}, "-webkit-")) {
    s.data += 8;   /* the prefixed gradients are the same kinds (their configuration is the one of css3-images-20110217: GMARK_CSS_Gradient::legacy) */
    s.length -= 8;
  }
  if (s.length > sizeof REP - 1 && css_fn_name_is(&(GMARK_CSS_String){s.data, sizeof REP - 1}, REP)) {
    *repeating = true;
    s.data += sizeof REP - 1;
    s.length -= sizeof REP - 1;
  }
  if (css_fn_name_is(&s, "linear-gradient")) {
    *kind = GMARK_CSS_GRADIENT_LINEAR;
  }
  else if (css_fn_name_is(&s, "radial-gradient")) {
    *kind = GMARK_CSS_GRADIENT_RADIAL;
  }
  else if (css_fn_name_is(&s, "conic-gradient")) {
    *kind = GMARK_CSS_GRADIENT_CONIC;
  }
  else {
    return false;
  }
  return true;
}

GMARK_CSS_Status gmark_css_gradient_from_value(const GMARK_CSS_Value * value, size_t max_stops, const GMARK_Allocator * allocator,
    bool * valid, GMARK_CSS_Gradient ** out) {
  if (!value || !valid || !out) {
    return GMARK_CSS_E_INVALID;
  }
  *valid = false;
  *out = NULL;
  GMARK_CSS_Gradient_Kind kind = GMARK_CSS_GRADIENT_LINEAR;
  bool repeating = false;
  if (value->kind != GMARK_CSS_VAL_FUNCTION || value->math || !gradient_kind(&value->text, &kind, &repeating)) {
    return GMARK_CSS_OK; /* not a gradient */
  }
  const GMARK_Allocator * a = allocator ? allocator : gmark_allocator_default();
  if (max_stops == 0) {
    max_stops = 65536;
  }
  css_leafvec lv;
  if (!css_fn_leaves(a, value, &lv)) {
    return GMARK_CSS_E_OOM;
  }
  /* segments between the commas: the first without a color is the configuration, the others without a color are hints */
  size_t segs = 1;
  for (size_t i = 0; i < lv.n; i++) {
    if (!lv.v[i]) {
      segs++;
    }
  }
  GMARK_CSS_Gradient * g = gmark_allocator_calloc(a, 1, sizeof *g);
  GMARK_CSS_Gradient_Stop * stops = gmark_allocator_calloc(a, segs, sizeof *stops);
  if (!g || !stops) {
    gmark_allocator_free(a, g);
    gmark_allocator_free(a, stops);
    css_fn_leaves_free(a, &lv);
    return GMARK_CSS_E_OOM;
  }
  g->allocator_ = *a;
  g->kind = kind;
  g->repeating = repeating;
  g->legacy = value->text.length > 8 && css_fn_name_is(&(GMARK_CSS_String){value->text.data, 8}, "-webkit-");
  g->value = value;
  g->stops = stops;
  size_t n = 0, seg_index = 0;
  size_t begin = 0;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  bool good = true;
  for (size_t i = 0; i <= lv.n && good; i++) {
    if (i < lv.n && lv.v[i]) {
      continue;
    }
    /* the segment is leaves begin..i-1 */
    const GMARK_CSS_Value * color = NULL;
    const GMARK_CSS_Value * pos[2] = {NULL, NULL};
    size_t np = 0, ncolor = 0, other = 0;
    for (size_t k = begin; k < i; k++) {
      if (lv.v[k]->kind == GMARK_CSS_VAL_COLOR) {
        color = lv.v[k];
        ncolor++;
      }
      else {
        double x;
        if ((css_fn_leaf_number(lv.v[k], &x, NULL) >= 0 || (lv.v[k]->kind == GMARK_CSS_VAL_FUNCTION && lv.v[k]->math)) && np < 2) {
          pos[np++] = lv.v[k];
        }
        else {
          other++;
        }
      }
    }
    /* the first segment without a color is the configuration; a prefixed radial gradient has two (its position, then its shape and size), and no hint, so every segment before its first stop is one */
    const bool config = !color && (seg_index == 0 || (g->legacy && kind == GMARK_CSS_GRADIENT_RADIAL && n == 0 && seg_index < 2));
    if (!config) {
      /* a stop is a color and up to two positions; a hint is one position; anything else in the segment is no stop */
      if (ncolor > 1 || other > 0 || (color ? false : np != 1)) {
        good = false;
        break;
      }
      if (n >= max_stops) {
        st = GMARK_CSS_E_LIMIT_STOPS;
        break;
      }
      stops[n].color = color;
      stops[n].position = pos[0];
      stops[n].position2 = pos[1];
      n++;
    }
    seg_index++;
    begin = i + 1;
  }
  css_fn_leaves_free(a, &lv);
  if (st != GMARK_CSS_OK || !good) {
    gmark_css_gradient_free(g);
    return st;
  }
  g->stop_count = n;
  *out = g;
  *valid = true;
  return GMARK_CSS_OK;
}

void gmark_css_gradient_free(GMARK_CSS_Gradient * g) {
  if (!g) {
    return;
  }
  GMARK_Allocator a = g->allocator_;
  gmark_allocator_free(&a, g->stops);
  gmark_allocator_free(&a, g);
}

typedef struct {
  GMARK_Allocator alloc;
  char * data;
  size_t len, cap;
  GMARK_CSS_Status status;
} gbuf;

static bool gput(gbuf * b, const char * s, size_t n) {
  if (b->status != GMARK_CSS_OK) {
    return false;
  }
  if (b->len + n + 1 > b->cap) {
    size_t cap = b->cap ? b->cap : 64;
    while (cap < b->len + n + 1) {
      cap *= 2;
    }
    char * p = gmark_allocator_realloc(&b->alloc, b->data, cap);
    if (!p) {
      b->status = GMARK_CSS_E_OOM;
      return false;
    }
    b->data = p;
    b->cap = cap;
  }
  memcpy(b->data + b->len, s, n);
  b->len += n;
  b->data[b->len] = '\0';
  return true;
}

static bool gvalue(gbuf * b, const GMARK_CSS_Value * v) {
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.allocator = &b->alloc;
  char * t = NULL;
  size_t n = 0;
  const GMARK_CSS_Status st = gmark_css_serialize_value_buffer(v, &so, &t, &n);
  if (st != GMARK_CSS_OK) {
    b->status = st;
    return false;
  }
  const bool ok = gput(b, t, n);
  gmark_css_serialize_buffer_free(&so, t);
  return ok;
}

/// A position that is the default of the first stop (0) or of the last (100%).
static bool position_is(const GMARK_CSS_Value * p, double pct_or_zero) {
  if (!p) {
    return false;
  }
  if (p->kind == GMARK_CSS_VAL_PERCENTAGE) {
    return p->number == pct_or_zero;
  }
  if (pct_or_zero == 0.0 && (p->kind == GMARK_CSS_VAL_ZERO || (p->kind == GMARK_CSS_VAL_DIMENSION && p->number == 0.0 && !p->math))) {
    return true;
  }
  return false;
}

GMARK_CSS_Status gmark_css_gradient_serialize_buffer(const GMARK_CSS_Gradient * g, const GMARK_Allocator * allocator, char ** out,
    size_t * out_length) {
  if (!g || !out || !out_length) {
    return GMARK_CSS_E_INVALID;
  }
  gbuf b;
  memset(&b, 0, sizeof b);
  b.alloc = *(allocator ? allocator : gmark_allocator_default());
  const GMARK_Allocator * a = &b.alloc;
  css_leafvec lv;
  if (!css_fn_leaves(a, g->value, &lv)) {
    return GMARK_CSS_E_OOM;
  }
  gput(&b, g->value->text.data, g->value->text.length);
  gput(&b, "(", 1);
  /* the configuration: everything in the first segment when it has no color */
  size_t first_end = 0;
  while (first_end < lv.n && lv.v[first_end]) {
    first_end++;
  }
  bool config = false;
  for (size_t k = 0; k < first_end; k++) {
    if (lv.v[k]->kind == GMARK_CSS_VAL_COLOR) {
      config = false;
      first_end = 0;
      break;
    }
    config = true;
  }
  bool wrote_any = false;
  if (config) {
    const bool to_bottom = g->kind == GMARK_CSS_GRADIENT_LINEAR && first_end == 2 && css_fn_leaf_is_keyword(lv.v[0], "to") &&
        css_fn_leaf_is_keyword(lv.v[1], "bottom");
    if (!to_bottom) {
      for (size_t k = 0; k < first_end; k++) {
        if (k) {
          gput(&b, " ", 1);
        }
        gvalue(&b, lv.v[k]);
      }
      wrote_any = true;
    }
  }
  for (size_t i = 0; i < g->stop_count; i++) {
    const GMARK_CSS_Gradient_Stop * s = &g->stops[i];
    if (wrote_any) {
      gput(&b, ", ", 2);
    }
    wrote_any = true;
    if (s->color) {
      gvalue(&b, s->color);
      const bool drop = !s->position2 && ((i == 0 && position_is(s->position, 0.0)) ||
          (i + 1 == g->stop_count && position_is(s->position, 100.0)));
      if (s->position && !drop) {
        gput(&b, " ", 1);
        gvalue(&b, s->position);
        if (s->position2) {
          gput(&b, " ", 1);
          gvalue(&b, s->position2);
        }
      }
    }
    else if (s->position) {
      gvalue(&b, s->position);
    }
  }
  gput(&b, ")", 1);
  css_fn_leaves_free(a, &lv);
  if (b.status != GMARK_CSS_OK) {
    gmark_allocator_free(&b.alloc, b.data);
    return b.status;
  }
  *out = b.data;
  *out_length = b.len;
  return GMARK_CSS_OK;
}
