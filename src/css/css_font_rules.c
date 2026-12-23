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
 * Typed access to the font at-rules (css_font_rules.h). Each reader parses the canonical text of the descriptors the registry already validated and serialized, so the grammar
 * it reads is the registry's own and the same on every platform; what it adds is the meaning (a weight range, merged code point ranges, the folded family key).
 */

#include <ghoti.io/unicode/case.h>

#include <stdlib.h>
#include <string.h>

#include "css_atrule_internal.h"

/// The family name a `<font-family-name>` token run reads: a string, or the idents joined by one space.
static GMARK_CSS_String family_of(holder * h, const GMARK_CSS_Component_Value * v, size_t n, bool * oom) {
  GMARK_CSS_String out = {NULL, 0};
  size_t i = 0;
  const GMARK_CSS_Component_Value * first = next_sig(v, n, &i);
  if (!first) {
    return out;
  }
  if (first->kind == GMARK_CSS_VALUE_TOKEN && first->type == GMARK_CSS_TOKEN_STRING) {
    return copy_string(h, &first->value, oom);
  }
  size_t total = 0;
  for (size_t k = 0; k < n; k++) {
    if (v[k].kind == GMARK_CSS_VALUE_TOKEN && v[k].type == GMARK_CSS_TOKEN_IDENT) {
      total += v[k].value.length + 1;
    }
  }
  char * buf = css_arena_alloc(&h->arena, total + 1);
  if (!buf) {
    *oom = true;
    return out;
  }
  size_t len = 0;
  for (size_t k = 0; k < n; k++) {
    if (v[k].kind == GMARK_CSS_VALUE_TOKEN && v[k].type == GMARK_CSS_TOKEN_IDENT) {
      if (len) {
        buf[len++] = ' ';
      }
      memcpy(buf + len, v[k].value.data, v[k].value.length);
      len += v[k].value.length;
    }
  }
  buf[len] = 0;
  out.data = buf;
  out.length = len;
  return out;
}

/// The family name folded by full case folding (Fonts 4, 5: "Default Caseless Matching ... without normalizing ... and without applying any language-specific tailorings").
static GMARK_CSS_String fold_key(holder * h, const GMARK_CSS_String * s, bool * oom) {
  GMARK_CSS_String out = {NULL, 0};
  const size_t cap = s->length * 12 + 16;
  char * buf = css_arena_alloc(&h->arena, cap);
  if (!buf) {
    *oom = true;
    return out;
  }
  size_t n = 0;
  if (guni_case_fold_utf8(s->data ? s->data : "", s->length, GUNI_INVALID_REPLACE, false, NULL, buf, cap, &n) != GUNI_OK) {
    memcpy(buf, s->data ? s->data : "", s->length);
    n = s->length;
  }
  buf[n] = 0;
  out.data = buf;
  out.length = n;
  return out;
}

static bool oom_status(bool oom) {
  return oom;
}

/* ---- @font-face ----------------------------------------------------------------------------------------------------------------------- */

static const char * const format_names[] = {"collection", "embedded-opentype", "opentype", "svg", "truetype", "woff", "woff2"};
static const char * const tech_names[] = {"features-opentype", "features-aat", "features-graphite", "color-colrv0", "color-colrv1", "color-svg", "color-sbix", "color-cbdt",
    "variations", "palettes", "incremental"};

static uint32_t bit_of(const GMARK_CSS_String * s, const char * const * names, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (css_ascii_ieq(s, names[i])) {
      return (uint32_t)1 << i;
    }
  }
  return 0;
}

/* css-fonts-4 #font-face-src-parsing, the strings that "have the same effect as if the equivalent modern syntax had been used". */
static const struct {
  const char * string;
  uint32_t format, tech;
} format_strings[] = {
    {"woff2", GMARK_CSS_FONT_FORMAT_WOFF2, 0},
    {"woff", GMARK_CSS_FONT_FORMAT_WOFF, 0},
    {"truetype", GMARK_CSS_FONT_FORMAT_TRUETYPE, 0},
    {"opentype", GMARK_CSS_FONT_FORMAT_OPENTYPE, 0},
    {"collection", GMARK_CSS_FONT_FORMAT_COLLECTION, 0},
    {"woff2-variations", GMARK_CSS_FONT_FORMAT_WOFF2, GMARK_CSS_FONT_TECH_VARIATIONS},
    {"woff-variations", GMARK_CSS_FONT_FORMAT_WOFF, GMARK_CSS_FONT_TECH_VARIATIONS},
    {"truetype-variations", GMARK_CSS_FONT_FORMAT_TRUETYPE, GMARK_CSS_FONT_TECH_VARIATIONS},
    {"opentype-variations", GMARK_CSS_FONT_FORMAT_OPENTYPE, GMARK_CSS_FONT_TECH_VARIATIONS},
};

/** The format, and what a string says of the technology, of the argument of `format()`. */
static void take_format(GMARK_CSS_Font_Src * s, const GMARK_CSS_Component_Value * a) {
  if (a->type == GMARK_CSS_TOKEN_IDENT) {
    s->format_bit = bit_of(&a->value, format_names, sizeof format_names / sizeof *format_names);
    return;
  }
  for (size_t i = 0; a->type == GMARK_CSS_TOKEN_STRING && i < sizeof format_strings / sizeof *format_strings; i++) {
    if (css_ascii_ieq(&a->value, format_strings[i].string)) {
      s->format_bit = format_strings[i].format;
      s->tech |= format_strings[i].tech;
      return;
    }
  }
}

static void read_overrides(const GMARK_CSS_Tree * t, GMARK_CSS_Font_Override out[2], bool allow_from_font) {
  size_t k = 0;
  for (size_t i = 0; t && i < t->value_count && k < 2;) {
    const GMARK_CSS_Component_Value * v = next_sig(t->values, t->value_count, &i);
    if (!v) {
      break;
    }
    out[k].kind = 0;
    out[k].percent = 0;
    if (v->kind == GMARK_CSS_VALUE_TOKEN && v->type == GMARK_CSS_TOKEN_PERCENTAGE) {
      out[k].kind = 2;
      out[k].percent = v->number;
    }
    else if (allow_from_font && is_ident(v, "from-font")) {
      out[k].kind = 1;
    }
    k++;
  }
  if (k == 1) {
    out[1] = out[0];
  }
}

static double weight_of(const GMARK_CSS_Component_Value * v) {
  if (v->type == GMARK_CSS_TOKEN_NUMBER) {
    return v->number;
  }
  if (is_ident(v, "bold")) {
    return 700;
  }
  return 400;
}

static double width_of(const GMARK_CSS_Component_Value * v) {
  static const struct {
    const char * n;
    double pc;
  } k[] = {{"ultra-condensed", 50}, {"extra-condensed", 62.5}, {"condensed", 75}, {"semi-condensed", 87.5}, {"normal", 100}, {"semi-expanded", 112.5}, {"expanded", 125},
      {"extra-expanded", 150}, {"ultra-expanded", 200}};
  if (v->type == GMARK_CSS_TOKEN_PERCENTAGE || v->type == GMARK_CSS_TOKEN_NUMBER) {
    return v->number;
  }
  for (size_t i = 0; i < sizeof k / sizeof *k; i++) {
    if (is_ident(v, k[i].n)) {
      return k[i].pc;
    }
  }
  return 100;
}

static int range_cmp(const void * a, const void * b) {
  const GMARK_CSS_Code_Range * x = a;
  const GMARK_CSS_Code_Range * y = b;
  if (x->first != y->first) {
    return x->first < y->first ? -1 : 1;
  }
  return x->last < y->last ? -1 : (x->last > y->last);
}

static GMARK_CSS_Status read_settings(holder * h, const GMARK_CSS_Tree * t, size_t max, const GMARK_CSS_Font_Setting ** out, size_t * count, bool variation) {
  *out = NULL;
  *count = 0;
  if (!t) {
    return GMARK_CSS_OK;
  }
  size_t groups = 1;
  for (size_t i = 0; i < t->value_count; i++) {
    groups += is_comma(&t->values[i]);
  }
  if (groups > max) {
    return GMARK_CSS_E_LIMIT_DESCRIPTORS;
  }
  GMARK_CSS_Font_Setting * arr = css_arena_alloc(&h->arena, groups * sizeof *arr);
  if (!arr) {
    return GMARK_CSS_E_OOM;
  }
  size_t n = 0, i = 0;
  while (i <= t->value_count) {
    size_t j = i;
    while (j < t->value_count && !is_comma(&t->values[j])) {
      j++;
    }
    size_t k = i;
    const GMARK_CSS_Component_Value * tag = next_sig(t->values, j, &k);
    if (tag && tag->kind == GMARK_CSS_VALUE_TOKEN && tag->type == GMARK_CSS_TOKEN_STRING && tag->value.length == 4) {
      GMARK_CSS_Font_Setting * s = &arr[n++];
      memcpy(s->tag, tag->value.data, 4);
      s->tag[4] = 0;
      s->value = 1;
      const GMARK_CSS_Component_Value * val = next_sig(t->values, j, &k);
      if (val) {
        if (val->type == GMARK_CSS_TOKEN_NUMBER) {
          s->value = val->number;
        }
        else if (!variation && is_ident(val, "off")) {
          s->value = 0;
        }
      }
    }
    i = j + 1;
  }
  *out = arr;
  *count = n;
  return GMARK_CSS_OK;
}

void gmark_css_font_face_free(GMARK_CSS_Font_Face * face) {
  if (face) {
    holder * h = face->priv_;
    const GMARK_Allocator a = h->alloc;
    holder_free(h);
    gmark_allocator_free(&a, face);
  }
}

bool gmark_css_font_face_defined(const GMARK_CSS_Font_Face * face) {
  return face && (face->present & GMARK_CSS_FACE_HAS_FAMILY) && (face->present & GMARK_CSS_FACE_HAS_SRC) && face->src_count > 0;
}

GMARK_CSS_Status gmark_css_font_face_from_atrule(const GMARK_CSS_Atrule * rule, GMARK_CSS_Font_Face ** out) {
  if (!rule || !out || gmark_css_atrule_kind(rule) != GMARK_CSS_ATRULE_FONT_FACE) {
    return GMARK_CSS_E_INVALID;
  }
  *out = NULL;
  const GMARK_Allocator * al = &rule->alloc;
  GMARK_CSS_Font_Face * f = gmark_allocator_calloc(al, 1, sizeof *f);
  if (!f) {
    return GMARK_CSS_E_OOM;
  }
  holder * h = holder_new(al);
  if (!h) {
    gmark_allocator_free(al, f);
    return GMARK_CSS_E_OOM;
  }
  f->priv_ = h;
  f->rule = rule;
  f->weight_auto = f->width_auto = f->font_size_auto = f->named_instance_auto = f->language_override_normal = true;
  f->weight_min = f->weight_max = 400;
  f->width_min = f->width_max = 100;
  f->size_adjust = 100;
  f->style = GMARK_CSS_FACE_STYLE_AUTO;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  bool oom = false;
  GMARK_CSS_Tree * t = NULL;
  const size_t max = rule->max_children;
  /* font-family */
  if ((st = css_atrule_tokens(rule, "font-family", &t)) == GMARK_CSS_OK && t) {
    f->present |= GMARK_CSS_FACE_HAS_FAMILY;
    f->family = family_of(h, t->values, t->value_count, &oom);
    f->family_key = fold_key(h, &f->family, &oom);
  }
  gmark_css_tree_free(t);
  t = NULL;
  /* src */
  if (st == GMARK_CSS_OK && (st = css_atrule_tokens(rule, "src", &t)) == GMARK_CSS_OK && t) {
    f->present |= GMARK_CSS_FACE_HAS_SRC;
    size_t groups = 1;
    for (size_t i = 0; i < t->value_count; i++) {
      groups += is_comma(&t->values[i]);
    }
    if (groups > max) {
      st = GMARK_CSS_E_LIMIT_DESCRIPTORS;
    }
    else {
      GMARK_CSS_Font_Src * arr = css_arena_alloc(&h->arena, groups * sizeof *arr);
      if (!arr) {
        oom = true;
      }
      size_t n = 0, i = 0;
      while (arr && i <= t->value_count) {
        size_t j = i;
        while (j < t->value_count && !is_comma(&t->values[j])) {
          j++;
        }
        GMARK_CSS_Font_Src s;
        memset(&s, 0, sizeof s);
        size_t k = i;
        const GMARK_CSS_Component_Value * v;
        bool have = false;
        while ((v = next_sig(t->values, j, &k)) != NULL) {
          if (v->kind == GMARK_CSS_VALUE_TOKEN && (v->type == GMARK_CSS_TOKEN_URL || v->type == GMARK_CSS_TOKEN_STRING)) {
            s.kind = GMARK_CSS_FONT_SRC_URL;
            s.url = copy_string(h, &v->value, &oom);
            have = true;
          }
          else if (v->kind == GMARK_CSS_VALUE_FUNCTION && (css_ascii_ieq(&v->value, "url") || css_ascii_ieq(&v->value, "src"))) {
            bool named = false;
            s.kind = GMARK_CSS_FONT_SRC_URL;
            for (size_t c = 0; c < v->child_count; c++) {
              if (!named && v->children[c].kind == GMARK_CSS_VALUE_TOKEN && v->children[c].type != GMARK_CSS_TOKEN_WHITESPACE) {
                s.url = copy_string(h, &v->children[c].value, &oom);
                named = true;
              }
              else if (named) {
                (void)css_url_modifier_read(&v->children[c], &s.request);
              }
            }
            if (s.request.has_integrity) {
              s.request.integrity = copy_string(h, &s.request.integrity, &oom);
            }
            have = true;
          }
          else if (v->kind == GMARK_CSS_VALUE_FUNCTION && css_ascii_ieq(&v->value, "local")) {
            s.kind = GMARK_CSS_FONT_SRC_LOCAL;
            s.local = family_of(h, v->children, v->child_count, &oom);
            have = true;
          }
          else if (v->kind == GMARK_CSS_VALUE_FUNCTION && css_ascii_ieq(&v->value, "format")) {
            s.has_format = true;
            size_t c = 0;
            const GMARK_CSS_Component_Value * a = next_sig(v->children, v->child_count, &c);
            if (a) {
              s.format = copy_string(h, &a->value, &oom);
              take_format(&s, a);
            }
          }
          else if (v->kind == GMARK_CSS_VALUE_FUNCTION && css_ascii_ieq(&v->value, "tech")) {
            for (size_t c = 0; c < v->child_count; c++) {
              if (v->children[c].kind == GMARK_CSS_VALUE_TOKEN && v->children[c].type == GMARK_CSS_TOKEN_IDENT) {
                s.tech |= bit_of(&v->children[c].value, tech_names, sizeof tech_names / sizeof *tech_names);
              }
            }
          }
        }
        if (have) {
          arr[n++] = s;
        }
        i = j + 1;
      }
      f->src = arr;
      f->src_count = n;
    }
  }
  gmark_css_tree_free(t);
  t = NULL;
  /* font-style */
  if (st == GMARK_CSS_OK && (st = css_atrule_tokens(rule, "font-style", &t)) == GMARK_CSS_OK && t) {
    f->present |= GMARK_CSS_FACE_HAS_STYLE;
    size_t i = 0;
    const GMARK_CSS_Component_Value * v = next_sig(t->values, t->value_count, &i);
    if (v && is_ident(v, "normal")) {
      f->style = GMARK_CSS_FACE_STYLE_NORMAL;
    }
    else if (v && is_ident(v, "italic")) {
      f->style = GMARK_CSS_FACE_STYLE_ITALIC;
    }
    else if (v && is_ident(v, "left")) {
      f->style = GMARK_CSS_FACE_STYLE_LEFT;
    }
    else if (v && is_ident(v, "right")) {
      f->style = GMARK_CSS_FACE_STYLE_RIGHT;
    }
    else if (v && is_ident(v, "oblique")) {
      f->style = GMARK_CSS_FACE_STYLE_OBLIQUE;
      f->oblique_min = f->oblique_max = 14;
      const GMARK_CSS_Component_Value * a = next_sig(t->values, t->value_count, &i);
      if (a && a->type == GMARK_CSS_TOKEN_DIMENSION) {
        f->oblique_min = f->oblique_max = a->number;
        const GMARK_CSS_Component_Value * b = next_sig(t->values, t->value_count, &i);
        if (b && b->type == GMARK_CSS_TOKEN_DIMENSION) {
          f->oblique_max = b->number;
        }
      }
      if (f->oblique_min > f->oblique_max) {
        const double tmp = f->oblique_min;
        f->oblique_min = f->oblique_max;
        f->oblique_max = tmp;
      }
    }
  }
  gmark_css_tree_free(t);
  t = NULL;
  /* font-weight, font-width: auto, or one or two values (a closed range). `font-stretch` is a legacy name alias of font-width
     (css-fonts-4 #font-stretch-desc), so of the two the one declared last counts. */
  const char * width_name = css_atrule_find_index(rule, "font-stretch", 12) > css_atrule_find_index(rule, "font-width", 10) ? "font-stretch" : "font-width";
  for (int pass = 0; pass < 2 && st == GMARK_CSS_OK; pass++) {
    if ((st = css_atrule_tokens(rule, pass ? width_name : "font-weight", &t)) == GMARK_CSS_OK && t) {
      f->present |= pass ? GMARK_CSS_FACE_HAS_WIDTH : GMARK_CSS_FACE_HAS_WEIGHT;
      size_t i = 0;
      const GMARK_CSS_Component_Value * a = next_sig(t->values, t->value_count, &i);
      if (a && is_ident(a, "auto")) {
        (pass ? &f->width_auto : &f->weight_auto)[0] = true;
      }
      else if (a) {
        const double lo = pass ? width_of(a) : weight_of(a);
        const GMARK_CSS_Component_Value * b = next_sig(t->values, t->value_count, &i);
        const double hi = b ? (pass ? width_of(b) : weight_of(b)) : lo;
        if (pass) {
          f->width_auto = false;
          f->width_min = lo < hi ? lo : hi;
          f->width_max = lo < hi ? hi : lo;
        }
        else {
          f->weight_auto = false;
          f->weight_min = lo < hi ? lo : hi;
          f->weight_max = lo < hi ? hi : lo;
        }
      }
    }
    gmark_css_tree_free(t);
    t = NULL;
  }
  /* unicode-range: merged, sorted, non-overlapping. The registry's canonical text spells each range `U+first-last` (wildcards expanded) or `U+code`; it is read here as text,
     because the unicode-range token exists only where the tokenizer is told it is reading that descriptor. */
  {
    GMARK_CSS_Atrule_Descriptor ud;
    if (st == GMARK_CSS_OK && gmark_css_atrule_descriptor_find(rule, "unicode-range", 13, &ud)) {
      f->present |= GMARK_CSS_FACE_HAS_UNICODE_RANGE;
      size_t n = 1;
      for (size_t i = 0; i < ud.text.length; i++) {
        n += ud.text.data[i] == ',';
      }
      if (n > max) {
        st = GMARK_CSS_E_LIMIT_DESCRIPTORS;
      }
      else {
        GMARK_CSS_Code_Range * arr = css_arena_alloc(&h->arena, n * sizeof *arr);
        if (!arr) {
          oom = true;
        }
        else {
          size_t m = 0;
          const char * p = ud.text.data;
          const char * end = p + ud.text.length;
          while (p < end) {
            while (p < end && (*p == ' ' || *p == ',')) {
              p++;
            }
            if (p + 2 > end || (p[0] != 'U' && p[0] != 'u') || p[1] != '+') {
              break;
            }
            p += 2;
            uint32_t v[2] = {0, 0};
            int part = 0;
            for (; p < end && *p != ','; p++) {
              if (*p == '-') {
                part = 1;
                continue;
              }
              const char c = *p;
              const uint32_t d = c >= '0' && c <= '9' ? (uint32_t)(c - '0') : (c >= 'a' && c <= 'f' ? (uint32_t)(c - 'a' + 10) : (c >= 'A' && c <= 'F' ? (uint32_t)(c - 'A' + 10) : 16u));
              if (d < 16 && v[part] < 0x1000000u) {
                v[part] = v[part] * 16 + d;
              }
            }
            if (part == 0) {
              v[1] = v[0];
            }
            if (v[0] <= v[1]) {
              arr[m].first = v[0];
              arr[m].last = v[1];
              m++;
            }
          }
          qsort(arr, m, sizeof *arr, range_cmp);
          size_t w = 0;
          for (size_t i = 0; i < m; i++) {
            if (w && arr[i].first <= arr[w - 1].last + 1) {
              if (arr[i].last > arr[w - 1].last) {
                arr[w - 1].last = arr[i].last;
              }
            }
            else {
              arr[w++] = arr[i];
            }
          }
          f->ranges = arr;
          f->range_count = w;
        }
      }
    }
    else if (st == GMARK_CSS_OK) {
      GMARK_CSS_Code_Range * d = css_arena_alloc(&h->arena, sizeof *d);
      if (!d) {
        oom = true;
      }
      else {
        d->first = 0;
        d->last = 0x10FFFF;
        f->ranges = d;
        f->range_count = 1;
      }
    }
  }
  if (st == GMARK_CSS_OK && (st = css_atrule_tokens(rule, "font-feature-settings", &t)) == GMARK_CSS_OK && t) {
    f->present |= GMARK_CSS_FACE_HAS_FEATURE_SETTINGS;
    st = read_settings(h, t, max, &f->features, &f->feature_count, false);
  }
  gmark_css_tree_free(t);
  t = NULL;
  if (st == GMARK_CSS_OK && (st = css_atrule_tokens(rule, "font-variation-settings", &t)) == GMARK_CSS_OK && t) {
    f->present |= GMARK_CSS_FACE_HAS_VARIATION_SETTINGS;
    st = read_settings(h, t, max, &f->variations, &f->variation_count, true);
  }
  gmark_css_tree_free(t);
  t = NULL;
  /* font-display */
  if (st == GMARK_CSS_OK && (st = css_atrule_tokens(rule, "font-display", &t)) == GMARK_CSS_OK && t) {
    f->present |= GMARK_CSS_FACE_HAS_DISPLAY;
    size_t i = 0;
    const GMARK_CSS_Component_Value * v = next_sig(t->values, t->value_count, &i);
    f->display = !v ? GMARK_CSS_FONT_DISPLAY_AUTO : is_ident(v, "block") ? GMARK_CSS_FONT_DISPLAY_BLOCK : is_ident(v, "swap") ? GMARK_CSS_FONT_DISPLAY_SWAP :
        is_ident(v, "fallback") ? GMARK_CSS_FONT_DISPLAY_FALLBACK : is_ident(v, "optional") ? GMARK_CSS_FONT_DISPLAY_OPTIONAL : GMARK_CSS_FONT_DISPLAY_AUTO;
  }
  gmark_css_tree_free(t);
  t = NULL;
  /* the overrides */
  static const struct {
    const char * name;
    uint32_t bit;
    size_t off;
    bool from_font;
  } ov[] = {{"ascent-override", GMARK_CSS_FACE_HAS_ASCENT_OVERRIDE, offsetof(GMARK_CSS_Font_Face, ascent), false},
      {"descent-override", GMARK_CSS_FACE_HAS_DESCENT_OVERRIDE, offsetof(GMARK_CSS_Font_Face, descent), false},
      {"line-gap-override", GMARK_CSS_FACE_HAS_LINE_GAP_OVERRIDE, offsetof(GMARK_CSS_Font_Face, line_gap), false},
      {"superscript-position-override", GMARK_CSS_FACE_HAS_SUPERSCRIPT_POSITION, offsetof(GMARK_CSS_Font_Face, superscript_position), true},
      {"subscript-position-override", GMARK_CSS_FACE_HAS_SUBSCRIPT_POSITION, offsetof(GMARK_CSS_Font_Face, subscript_position), true},
      {"superscript-size-override", GMARK_CSS_FACE_HAS_SUPERSCRIPT_SIZE, offsetof(GMARK_CSS_Font_Face, superscript_size), true},
      {"subscript-size-override", GMARK_CSS_FACE_HAS_SUBSCRIPT_SIZE, offsetof(GMARK_CSS_Font_Face, subscript_size), true}};
  for (size_t k = 0; k < sizeof ov / sizeof *ov && st == GMARK_CSS_OK; k++) {
    if ((st = css_atrule_tokens(rule, ov[k].name, &t)) == GMARK_CSS_OK && t) {
      f->present |= ov[k].bit;
      read_overrides(t, (GMARK_CSS_Font_Override *)((char *)f + ov[k].off), ov[k].from_font);
    }
    gmark_css_tree_free(t);
    t = NULL;
  }
  /* size-adjust, font-size */
  if (st == GMARK_CSS_OK && (st = css_atrule_tokens(rule, "size-adjust", &t)) == GMARK_CSS_OK && t) {
    f->present |= GMARK_CSS_FACE_HAS_SIZE_ADJUST;
    size_t i = 0;
    const GMARK_CSS_Component_Value * v = next_sig(t->values, t->value_count, &i);
    if (v && v->type == GMARK_CSS_TOKEN_PERCENTAGE) {
      f->size_adjust = v->number;
    }
  }
  gmark_css_tree_free(t);
  t = NULL;
  if (st == GMARK_CSS_OK && (st = css_atrule_tokens(rule, "font-size", &t)) == GMARK_CSS_OK && t) {
    f->present |= GMARK_CSS_FACE_HAS_FONT_SIZE;
    size_t i = 0;
    const GMARK_CSS_Component_Value * a = next_sig(t->values, t->value_count, &i);
    if (a && a->type == GMARK_CSS_TOKEN_NUMBER) {
      const GMARK_CSS_Component_Value * b = next_sig(t->values, t->value_count, &i);
      f->font_size_auto = false;
      f->font_size_min = f->font_size_max = a->number;
      if (b && b->type == GMARK_CSS_TOKEN_NUMBER) {
        f->font_size_max = b->number;
      }
      if (f->font_size_min > f->font_size_max) {
        const double tmp = f->font_size_min;
        f->font_size_min = f->font_size_max;
        f->font_size_max = tmp;
      }
    }
  }
  gmark_css_tree_free(t);
  t = NULL;
  for (int pass = 0; pass < 2 && st == GMARK_CSS_OK; pass++) {
    if ((st = css_atrule_tokens(rule, pass ? "font-language-override" : "font-named-instance", &t)) == GMARK_CSS_OK && t) {
      f->present |= pass ? GMARK_CSS_FACE_HAS_LANGUAGE_OVERRIDE : GMARK_CSS_FACE_HAS_NAMED_INSTANCE;
      size_t i = 0;
      const GMARK_CSS_Component_Value * v = next_sig(t->values, t->value_count, &i);
      if (v && v->type == GMARK_CSS_TOKEN_STRING) {
        if (pass) {
          f->language_override_normal = false;
          f->language_override = copy_string(h, &v->value, &oom);
        }
        else {
          f->named_instance_auto = false;
          f->named_instance = copy_string(h, &v->value, &oom);
        }
      }
    }
    gmark_css_tree_free(t);
    t = NULL;
  }
  if (st == GMARK_CSS_OK && oom_status(oom)) {
    st = GMARK_CSS_E_OOM;
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_font_face_free(f);
    return st;
  }
  *out = f;
  return GMARK_CSS_OK;
}

/* ---- @font-feature-values ------------------------------------------------------------------------------------------------------------- */

void gmark_css_feature_values_free(GMARK_CSS_Feature_Values * v) {
  if (v) {
    holder * h = v->priv_;
    const GMARK_Allocator a = h->alloc;
    holder_free(h);
    gmark_allocator_free(&a, v);
  }
}

GMARK_CSS_Status gmark_css_feature_values_from_atrule(const GMARK_CSS_Atrule * rule, GMARK_CSS_Feature_Values ** out) {
  if (!rule || !out || gmark_css_atrule_kind(rule) != GMARK_CSS_ATRULE_FONT_FEATURE_VALUES) {
    return GMARK_CSS_E_INVALID;
  }
  *out = NULL;
  const GMARK_Allocator * al = &rule->alloc;
  GMARK_CSS_Feature_Values * v = gmark_allocator_calloc(al, 1, sizeof *v);
  if (!v) {
    return GMARK_CSS_E_OOM;
  }
  holder * h = holder_new(al);
  if (!h) {
    gmark_allocator_free(al, v);
    return GMARK_CSS_E_OOM;
  }
  v->priv_ = h;
  v->rule = rule;
  bool oom = false;
  const size_t nf = gmark_css_atrule_name_count(rule);
  GMARK_CSS_String * fam = css_arena_alloc(&h->arena, (nf ? nf : 1) * sizeof *fam);
  GMARK_CSS_String * keys = css_arena_alloc(&h->arena, (nf ? nf : 1) * sizeof *keys);
  if (!fam || !keys) {
    oom = true;
  }
  for (size_t i = 0; !oom && i < nf; i++) {
    GMARK_CSS_String n;
    gmark_css_atrule_name_at(rule, i, &n, NULL);
    fam[i] = copy_string(h, &n, &oom);
    keys[i] = fold_key(h, &n, &oom);
  }
  v->families = fam;
  v->family_keys = keys;
  v->family_count = nf;
  GMARK_CSS_Atrule_Descriptor d;
  if (gmark_css_atrule_descriptor_find(rule, "font-display", 12, &d)) {
    v->has_display = true;
    v->display = css_ascii_ieq(&d.text, "block") ? GMARK_CSS_FONT_DISPLAY_BLOCK : css_ascii_ieq(&d.text, "swap") ? GMARK_CSS_FONT_DISPLAY_SWAP :
        css_ascii_ieq(&d.text, "fallback") ? GMARK_CSS_FONT_DISPLAY_FALLBACK : css_ascii_ieq(&d.text, "optional") ? GMARK_CSS_FONT_DISPLAY_OPTIONAL : GMARK_CSS_FONT_DISPLAY_AUTO;
  }
  static const char * const types[GMARK_CSS_FEATURE_TYPE_COUNT] = {"stylistic", "historical-forms", "styleset", "character-variant", "swash", "ornaments", "annotation"};
  for (size_t ki = 0; !oom && ki < gmark_css_atrule_child_count(rule); ki++) {
    const GMARK_CSS_Atrule * kid = gmark_css_atrule_child_at(rule, ki);
    size_t nl = 0;
    const char * kn = gmark_css_atrule_name(kid, &nl);
    int type = -1;
    for (int t = 0; t < GMARK_CSS_FEATURE_TYPE_COUNT; t++) {
      if (strlen(types[t]) == nl && memcmp(types[t], kn, nl) == 0) {
        type = t;
      }
    }
    if (type < 0) {
      continue;
    }
    const size_t nd = gmark_css_atrule_descriptor_count(kid);
    GMARK_CSS_Feature_Value * arr = css_arena_alloc(&h->arena, (nd ? nd : 1) * sizeof *arr);
    if (!arr) {
      oom = true;
      break;
    }
    size_t m = 0;
    for (size_t di = 0; di < nd; di++) {
      GMARK_CSS_Atrule_Descriptor ds;
      gmark_css_atrule_descriptor_at(kid, di, &ds);
      uint32_t * ints = css_arena_alloc(&h->arena, (ds.text.length / 2 + 2) * sizeof *ints);
      if (!ints) {
        oom = true;
        break;
      }
      size_t ni = 0;
      uint64_t cur = 0;
      bool in = false;
      for (size_t c = 0; c <= ds.text.length; c++) {
        const char ch = c < ds.text.length ? ds.text.data[c] : ' ';
        if (ch >= '0' && ch <= '9') {
          cur = cur * 10 + (uint64_t)(ch - '0');
          in = true;
        }
        else if (in) {
          ints[ni++] = (uint32_t)cur;
          cur = 0;
          in = false;
        }
      }
      arr[m].name.data = ds.name;
      arr[m].name.length = ds.name_length;
      arr[m].values = ints;
      arr[m].value_count = ni;
      m++;
    }
    /* several blocks of one type in one rule: the later of a name wins */
    if (v->value_count[type]) {
      const size_t old = v->value_count[type];
      GMARK_CSS_Feature_Value * merged = css_arena_alloc(&h->arena, (old + m) * sizeof *merged);
      if (!merged) {
        oom = true;
        break;
      }
      memcpy(merged, v->values[type], old * sizeof *merged);
      size_t w = old;
      for (size_t a = 0; a < m; a++) {
        bool replaced = false;
        for (size_t b = 0; b < old; b++) {
          if (merged[b].name.length == arr[a].name.length && memcmp(merged[b].name.data, arr[a].name.data, arr[a].name.length) == 0) {
            merged[b] = arr[a];
            replaced = true;
          }
        }
        if (!replaced) {
          merged[w++] = arr[a];
        }
      }
      v->values[type] = merged;
      v->value_count[type] = w;
    }
    else {
      v->values[type] = arr;
      v->value_count[type] = m;
    }
  }
  if (oom) {
    gmark_css_feature_values_free(v);
    return GMARK_CSS_E_OOM;
  }
  *out = v;
  return GMARK_CSS_OK;
}

/* ---- @font-palette-values -------------------------------------------------------------------------------------------------------------- */

void gmark_css_palette_values_free(GMARK_CSS_Palette_Values * v) {
  if (v) {
    holder * h = v->priv_;
    const GMARK_Allocator a = h->alloc;
    holder_free(h);
    gmark_allocator_free(&a, v);
  }
}

/// A palette index, or that of a palette's entry, in the type it is kept in.
static uint32_t clamp_index(int64_t v) {
  return v >= (int64_t)UINT32_MAX ? UINT32_MAX : (uint32_t)v;
}

GMARK_CSS_Status gmark_css_palette_values_from_atrule(const GMARK_CSS_Atrule * rule, GMARK_CSS_Palette_Values ** out) {
  if (!rule || !out || gmark_css_atrule_kind(rule) != GMARK_CSS_ATRULE_FONT_PALETTE_VALUES) {
    return GMARK_CSS_E_INVALID;
  }
  *out = NULL;
  const GMARK_Allocator * al = &rule->alloc;
  GMARK_CSS_Palette_Values * v = gmark_allocator_calloc(al, 1, sizeof *v);
  if (!v) {
    return GMARK_CSS_E_OOM;
  }
  holder * h = holder_new(al);
  if (!h) {
    gmark_allocator_free(al, v);
    return GMARK_CSS_E_OOM;
  }
  v->priv_ = h;
  v->rule = rule;
  bool oom = false;
  int64_t number = 0;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  GMARK_CSS_String nm;
  if (gmark_css_atrule_name_at(rule, 0, &nm, NULL)) {
    v->name = copy_string(h, &nm, &oom);
  }
  GMARK_CSS_Tree * t = NULL;
  if ((st = css_atrule_tokens(rule, "font-family", &t)) == GMARK_CSS_OK && t) {
    size_t groups = 1;
    for (size_t i = 0; i < t->value_count; i++) {
      groups += is_comma(&t->values[i]);
    }
    GMARK_CSS_String * fam = css_arena_alloc(&h->arena, groups * sizeof *fam);
    GMARK_CSS_String * keys = css_arena_alloc(&h->arena, groups * sizeof *keys);
    if (!fam || !keys) {
      oom = true;
    }
    size_t n = 0, i = 0;
    while (!oom && i <= t->value_count) {
      size_t j = i;
      while (j < t->value_count && !is_comma(&t->values[j])) {
        j++;
      }
      fam[n] = family_of(h, t->values + i, j - i, &oom);
      keys[n] = fold_key(h, &fam[n], &oom);
      n++;
      i = j + 1;
    }
    v->families = fam;
    v->family_keys = keys;
    v->family_count = n;
  }
  gmark_css_tree_free(t);
  t = NULL;
  if (st == GMARK_CSS_OK && (st = css_atrule_tokens(rule, "base-palette", &t)) == GMARK_CSS_OK && t) {
    size_t i = 0;
    const GMARK_CSS_Component_Value * a = next_sig(t->values, t->value_count, &i);
    if (a && is_ident(a, "light")) {
      v->base_kind = GMARK_CSS_BASE_PALETTE_LIGHT;
    }
    else if (a && is_ident(a, "dark")) {
      v->base_kind = GMARK_CSS_BASE_PALETTE_DARK;
    }
    else if (css_descriptor_integer(al, a, 0, &number, &oom)) {
      v->base_kind = GMARK_CSS_BASE_PALETTE_INDEX;
      v->base_index = clamp_index(number);
    }
  }
  gmark_css_tree_free(t);
  t = NULL;
  if (st == GMARK_CSS_OK && (st = css_atrule_tokens(rule, "override-colors", &t)) == GMARK_CSS_OK && t) {
    size_t groups = 1;
    for (size_t i = 0; i < t->value_count; i++) {
      groups += is_comma(&t->values[i]);
    }
    GMARK_CSS_Palette_Override * arr = css_arena_alloc(&h->arena, groups * sizeof *arr);
    if (!arr) {
      oom = true;
    }
    size_t n = 0, i = 0;
    while (!oom && i <= t->value_count) {
      size_t j = i;
      while (j < t->value_count && !is_comma(&t->values[j])) {
        j++;
      }
      size_t k = i;
      const GMARK_CSS_Component_Value * idx = next_sig(t->values, j, &k);
      if (css_descriptor_integer(al, idx, 0, &number, &oom)) {
        GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
        so.allocator = &rule->alloc;
        char * buf = NULL;
        size_t bl = 0;
        st = gmark_css_serialize_values_buffer(t->values + k, j - k, &so, &buf, &bl);
        if (st != GMARK_CSS_OK) {
          break;
        }
        size_t s0 = 0;
        while (s0 < bl && buf[s0] == ' ') {
          s0++;
        }
        arr[n].index = clamp_index(number);
        arr[n].color.data = css_arena_strdup(&h->arena, buf + s0, bl - s0);
        arr[n].color.length = bl - s0;
        gmark_css_serialize_buffer_free(&so, buf);
        if (!arr[n].color.data) {
          oom = true;
        }
        n++;
      }
      i = j + 1;
    }
    v->overrides = arr;
    v->override_count = n;
  }
  gmark_css_tree_free(t);
  if (st == GMARK_CSS_OK && oom) {
    st = GMARK_CSS_E_OOM;
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_palette_values_free(v);
    return st;
  }
  *out = v;
  return GMARK_CSS_OK;
}

/* ---- @color-profile ------------------------------------------------------------------------------------------------------------------- */

void gmark_css_color_profile_free(GMARK_CSS_Color_Profile * v) {
  if (v) {
    holder * h = v->priv_;
    const GMARK_Allocator a = h->alloc;
    holder_free(h);
    gmark_allocator_free(&a, v);
  }
}

GMARK_CSS_Status gmark_css_color_profile_from_atrule(const GMARK_CSS_Atrule * rule, GMARK_CSS_Color_Profile ** out) {
  if (!rule || !out || gmark_css_atrule_kind(rule) != GMARK_CSS_ATRULE_COLOR_PROFILE) {
    return GMARK_CSS_E_INVALID;
  }
  *out = NULL;
  const GMARK_Allocator * al = &rule->alloc;
  GMARK_CSS_Color_Profile * v = gmark_allocator_calloc(al, 1, sizeof *v);
  if (!v) {
    return GMARK_CSS_E_OOM;
  }
  holder * h = holder_new(al);
  if (!h) {
    gmark_allocator_free(al, v);
    return GMARK_CSS_E_OOM;
  }
  v->priv_ = h;
  v->rule = rule;
  bool oom = false;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  GMARK_CSS_String nm;
  if (gmark_css_atrule_name_at(rule, 0, &nm, NULL)) {
    v->name = copy_string(h, &nm, &oom);
    v->device_cmyk = css_ascii_ieq(&nm, "device-cmyk");
  }
  GMARK_CSS_Tree * t = NULL;
  if ((st = css_atrule_tokens(rule, "src", &t)) == GMARK_CSS_OK && t) {
    for (size_t i = 0; i < t->value_count; i++) {
      const GMARK_CSS_Component_Value * c = &t->values[i];
      if (c->kind == GMARK_CSS_VALUE_TOKEN && (c->type == GMARK_CSS_TOKEN_URL || c->type == GMARK_CSS_TOKEN_STRING)) {
        v->src = copy_string(h, &c->value, &oom);
      }
      else if (c->kind == GMARK_CSS_VALUE_FUNCTION) {
        for (size_t k = 0; k < c->child_count; k++) {
          if (c->children[k].kind == GMARK_CSS_VALUE_TOKEN && c->children[k].type != GMARK_CSS_TOKEN_WHITESPACE) {
            v->src = copy_string(h, &c->children[k].value, &oom);
            break;
          }
        }
      }
    }
  }
  gmark_css_tree_free(t);
  t = NULL;
  if (st == GMARK_CSS_OK && (st = css_atrule_tokens(rule, "rendering-intent", &t)) == GMARK_CSS_OK && t) {
    size_t i = 0;
    const GMARK_CSS_Component_Value * a = next_sig(t->values, t->value_count, &i);
    if (a && is_ident(a, "absolute-colorimetric")) {
      v->intent = GMARK_CSS_INTENT_ABSOLUTE_COLORIMETRIC;
    }
    else if (a && is_ident(a, "perceptual")) {
      v->intent = GMARK_CSS_INTENT_PERCEPTUAL;
    }
    else if (a && is_ident(a, "saturation")) {
      v->intent = GMARK_CSS_INTENT_SATURATION;
    }
  }
  gmark_css_tree_free(t);
  t = NULL;
  if (st == GMARK_CSS_OK && (st = css_atrule_tokens(rule, "components", &t)) == GMARK_CSS_OK && t) {
    GMARK_CSS_String * arr = css_arena_alloc(&h->arena, (t->value_count + 1) * sizeof *arr);
    if (!arr) {
      oom = true;
    }
    size_t n = 0;
    for (size_t i = 0; !oom && i < t->value_count; i++) {
      if (t->values[i].kind == GMARK_CSS_VALUE_TOKEN && t->values[i].type == GMARK_CSS_TOKEN_IDENT) {
        arr[n++] = copy_string(h, &t->values[i].value, &oom);
      }
    }
    v->components = arr;
    v->component_count = n;
  }
  gmark_css_tree_free(t);
  if (st == GMARK_CSS_OK && oom) {
    st = GMARK_CSS_E_OOM;
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_color_profile_free(v);
    return st;
  }
  *out = v;
  return GMARK_CSS_OK;
}
