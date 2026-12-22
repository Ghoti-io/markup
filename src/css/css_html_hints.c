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

/* The presentational hints of the HTML Standard's Rendering section that it states in prose, and the attribute parsing rules they use. The ones it states as CSS are in
   css_html_ua_table.c and go into a rule index. Every statement of the section is a row of tools/css/html_hints_inventory.tsv. */

#include "css_color_internal.h"
#include "css_html_hints_internal.h"

#include <float.h>
#include <string.h>

#define XHTML "http://www.w3.org/1999/xhtml"
/** The longest local name any hint is given for is `marquee`/`caption`/`textarea`; a longer one is of an element with none. */
#define NAME_MAX_BYTES 16u
/** An ASCII digit string gets at most this many digits in the text of a declaration before it is as large as any number can be. */
#define HINT_TEXT 64u

/* ---- the Standard's microsyntaxes ------------------------------------------------------------------------------ */

static bool is_ws(char c) {
  return c == '\t' || c == '\n' || c == '\f' || c == '\r' || c == ' ';
}

static bool is_digit(char c) {
  return c >= '0' && c <= '9';
}

static char lower(char c) {
  return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

/** ASCII case-insensitive match with a lower-case literal. */
static bool eq(const char * text, size_t length, const char * literal) {
  size_t i = 0;
  for (; i < length && literal[i]; i++) {
    if (lower(text[i]) != literal[i]) {
      return false;
    }
  }
  return i == length && !literal[i];
}

bool gmark_css_html_parse_integer(const char * text, size_t length, int32_t * out) {
  if (!text) {
    return false;
  }
  size_t p = 0;
  while (p < length && is_ws(text[p])) {
    p++;
  }
  bool negative = false;
  if (p < length && (text[p] == '-' || text[p] == '+')) {
    negative = text[p] == '-';
    p++;
  }
  if (p >= length || !is_digit(text[p])) {
    return false;
  }
  const int64_t limit = negative ? -(int64_t)INT32_MIN : INT32_MAX;
  int64_t v = 0;
  for (; p < length && is_digit(text[p]); p++) {
    v = v * 10 + (text[p] - '0');
    if (v > limit) {
      v = limit;
    }
  }
  if (out) {
    *out = (int32_t)(negative ? -v : v);
  }
  return true;
}

bool gmark_css_html_parse_non_negative_integer(const char * text, size_t length, int32_t * out) {
  int32_t v = 0;
  if (!gmark_css_html_parse_integer(text, length, &v) || v < 0) {
    return false;
  }
  if (out) {
    *out = v;
  }
  return true;
}

/** A parsed dimension: the number as the attribute wrote it (`start`, `size`: digits, and a fraction when there is one), its value and whether it is a percentage. */
typedef struct {
  size_t start;
  size_t size;
  double value;
  bool percentage;
} dimension;

static bool parse_dimension(const char * text, size_t length, bool nonzero, dimension * out) {
  size_t p = 0;
  while (p < length && is_ws(text[p])) {
    p++;
  }
  if (p >= length || !is_digit(text[p])) {
    return false;
  }
  out->start = p;
  double v = 0.0;
  for (; p < length && is_digit(text[p]); p++) {
    v = v * 10.0 + (text[p] - '0');
    if (!(v <= DBL_MAX)) {
      v = DBL_MAX;
    }
  }
  out->size = p - out->start;
  if (p < length && text[p] == '.') {
    p++;
    double divisor = 1.0;
    for (; p < length && is_digit(text[p]); p++) {
      divisor *= 10.0;
      v += (text[p] - '0') / divisor;
      if (!(v <= DBL_MAX)) {
        v = DBL_MAX;
      }
      out->size = p + 1 - out->start;
    }
  }
  out->value = v;
  out->percentage = p < length && text[p] == '%';
  return !(nonzero && v == 0.0);
}

bool gmark_css_html_parse_dimension(const char * text, size_t length, bool nonzero, double * value, bool * percentage) {
  dimension d;
  if (!text || !parse_dimension(text, length, nonzero, &d)) {
    return false;
  }
  if (value) {
    *value = d.value;
  }
  if (percentage) {
    *percentage = d.percentage;
  }
  return true;
}

static int hex_value(char c) {
  if (is_digit(c)) {
    return c - '0';
  }
  const char l = lower(c);
  return l >= 'a' && l <= 'f' ? l - 'a' + 10 : -1;
}

bool gmark_css_html_parse_legacy_color(const char * text, size_t length, uint8_t rgb[3]) {
  if (!text || !length) {
    return false;
  }
  size_t a = 0, b = length;
  while (a < b && is_ws(text[a])) {
    a++;
  }
  while (b > a && is_ws(text[b - 1])) {
    b--;
  }
  const char * s = text + a;
  const size_t n = b - a;
  uint8_t out[3] = {0, 0, 0};
  uint32_t named = 0;
  const char * canonical = NULL;
  if (eq(s, n, "transparent")) {
    return false;
  }
  if (n && css_color_named_lookup(s, n, &named, &canonical)) {
    out[0] = (uint8_t)(named >> 16);
    out[1] = (uint8_t)(named >> 8);
    out[2] = (uint8_t)named;
  }
  else if (n == 4 && s[0] == '#' && hex_value(s[1]) >= 0 && hex_value(s[2]) >= 0 && hex_value(s[3]) >= 0) {
    for (int k = 0; k < 3; k++) {
      out[k] = (uint8_t)(hex_value(s[k + 1]) * 17);
    }
  }
  else {
    /* one byte per code point (a code point above U+FFFF is the two characters "00"), no more than 128 of them; a byte of 0x80 and up is a code point that is not a hex digit */
    char digits[128 + 3];
    size_t len = 0;
    for (size_t i = 0; i < n && len < 128;) {
      const unsigned char c = (unsigned char)s[i];
      size_t units = 1, bytes = 1;
      if (c >= 0xF0) {
        units = 2;
        bytes = 4;
      }
      else if (c >= 0xE0) {
        bytes = 3;
      }
      else if (c >= 0xC0) {
        bytes = 2;
      }
      size_t used = 1;
      while (used < bytes && i + used < n && ((unsigned char)s[i + used] & 0xC0) == 0x80) {
        used++;
      }
      for (size_t u = 0; u < units && len < 128; u++) {
        digits[len++] = units == 2 ? '0' : (char)c;
      }
      i += used;
    }
    size_t first = len && digits[0] == '#' ? 1 : 0;
    char * d = digits + first;
    len -= first;
    for (size_t i = 0; i < len; i++) {
      if (hex_value(d[i]) < 0) {
        d[i] = '0';
      }
    }
    while (len == 0 || len % 3) {
      d[len++] = '0';
    }
    size_t part = len / 3;
    const char * c0 = d, * c1 = d + part, * c2 = d + 2 * part;
    if (part > 8) {
      c0 += part - 8;
      c1 += part - 8;
      c2 += part - 8;
      part = 8;
    }
    while (part > 2 && *c0 == '0' && *c1 == '0' && *c2 == '0') {
      c0++;
      c1++;
      c2++;
      part--;
    }
    if (part > 2) {
      part = 2;
    }
    const char * comp[3] = {c0, c1, c2};
    for (int k = 0; k < 3; k++) {
      int v = 0;
      for (size_t i = 0; i < part; i++) {
        v = v * 16 + hex_value(comp[k][i]);
      }
      out[k] = (uint8_t)v;
    }
  }
  if (rgb) {
    memcpy(rgb, out, sizeof out);
  }
  return true;
}

bool gmark_css_html_parse_legacy_font_size(const char * text, size_t length, int * size) {
  if (!text) {
    return false;
  }
  size_t p = 0;
  while (p < length && is_ws(text[p])) {
    p++;
  }
  if (p >= length) {
    return false;
  }
  int mode = 0;
  if (text[p] == '+' || text[p] == '-') {
    mode = text[p] == '+' ? 1 : -1;
    p++;
  }
  if (p >= length || !is_digit(text[p])) {
    return false;
  }
  int64_t v = 0;
  for (; p < length && is_digit(text[p]); p++) {
    v = v * 10 + (text[p] - '0');
    if (v > 1000) {
      v = 1000;
    }
  }
  v = mode > 0 ? v + 3 : mode < 0 ? 3 - v : v;
  if (size) {
    *size = v > 7 ? 7 : v < 1 ? 1 : (int)v;
  }
  return true;
}

/* ---- reading the element --------------------------------------------------------------------------------------- */

typedef struct {
  const GMARK_CSS_Element_Interface * iface;
  GMARK_Allocator alloc;
  css_html_hint_sink sink;
  void * user;
  const char * callback;
  GMARK_CSS_Status status; ///< The first failure; nothing is read or given after it.
} hx;

/** An attribute's value, copied: the strings of the interface are valid until the next call of a callback. `data` NULL: the element has none. */
typedef struct {
  char * data;
  size_t length;
} attr;

static void hx_fail(hx * h, GMARK_CSS_Status status, const char * callback) {
  if (h->status == GMARK_CSS_OK) {
    h->status = status;
    h->callback = callback;
  }
}

static bool lookup(hx * h, GMARK_CSS_Element_Handle e, const char * name, GMARK_CSS_String * out) {
  if (h->status != GMARK_CSS_OK) {
    return false;
  }
  const GMARK_CSS_String n = {name, strlen(name)};
  GMARK_CSS_Element_Result er;
  bool found = false;
  const GMARK_CSS_Status st = gmark_css_element_get_attribute(h->iface, e, NULL, &n, out, &found, &er);
  if (st != GMARK_CSS_OK) {
    hx_fail(h, st, er.callback ? er.callback : "attribute");
    return false;
  }
  return found;
}

static bool has(hx * h, GMARK_CSS_Element_Handle e, const char * name) {
  GMARK_CSS_String v = {NULL, 0};
  return lookup(h, e, name, &v);
}

static attr get(hx * h, GMARK_CSS_Element_Handle e, const char * name) {
  attr a = {NULL, 0};
  GMARK_CSS_String v = {NULL, 0};
  if (!lookup(h, e, name, &v)) {
    return a;
  }
  a.data = gmark_allocator_malloc(&h->alloc, v.length + 1);
  if (!a.data) {
    hx_fail(h, GMARK_CSS_E_OOM, NULL);
    return a;
  }
  if (v.length) {
    memcpy(a.data, v.data, v.length);
  }
  a.data[v.length] = '\0';
  a.length = v.length;
  return a;
}

static void done(hx * h, attr * a) {
  gmark_allocator_free(&h->alloc, a->data);
  a->data = NULL;
}

/** An attribute whose value is an ASCII case-insensitive match for `literal`. */
static bool attr_is(hx * h, GMARK_CSS_Element_Handle e, const char * name, const char * literal) {
  GMARK_CSS_String v = {NULL, 0};
  return lookup(h, e, name, &v) && eq(v.data, v.length, literal);
}

/** The local name of an element of the HTML namespace, or false. */
static bool html_name(hx * h, GMARK_CSS_Element_Handle e, char out[NAME_MAX_BYTES]) {
  if (h->status != GMARK_CSS_OK) {
    return false;
  }
  GMARK_CSS_Element_Result er;
  GMARK_CSS_String s = {NULL, 0};
  bool found = false;
  GMARK_CSS_Status st = gmark_css_element_get_namespace_uri(h->iface, e, &s, &found, &er);
  if (st != GMARK_CSS_OK) {
    hx_fail(h, st, er.callback ? er.callback : "namespace_uri");
    return false;
  }
  if (!found || s.length != sizeof XHTML - 1 || memcmp(s.data, XHTML, sizeof XHTML - 1)) {
    return false;
  }
  st = gmark_css_element_get_local_name(h->iface, e, &s, &found, &er);
  if (st != GMARK_CSS_OK) {
    hx_fail(h, st, er.callback ? er.callback : "local_name");
    return false;
  }
  if (!found || s.length >= NAME_MAX_BYTES) {
    return false;
  }
  memcpy(out, s.data, s.length);
  out[s.length] = '\0';
  return true;
}

static bool one_of(const char * name, const char * list) {
  const size_t n = strlen(name);
  while (*list) {
    const char * end = strchr(list, ' ');
    const size_t w = end ? (size_t)(end - list) : strlen(list);
    if (w == n && !memcmp(list, name, n)) {
      return true;
    }
    list += w;
    while (*list == ' ') {
      list++;
    }
  }
  return false;
}

static GMARK_CSS_Element_Handle parent_of(hx * h, GMARK_CSS_Element_Handle e) {
  GMARK_CSS_Element_Handle p = NULL;
  if (h->status != GMARK_CSS_OK) {
    return NULL;
  }
  GMARK_CSS_Element_Result er;
  const GMARK_CSS_Status st = gmark_css_element_get_parent(h->iface, e, &p, &er);
  if (st != GMARK_CSS_OK) {
    hx_fail(h, st, er.callback ? er.callback : "parent");
    return NULL;
  }
  return p;
}

static bool is_image_button(hx * h, GMARK_CSS_Element_Handle e, const char * name) {
  return !strcmp(name, "input") && attr_is(h, e, "type", "image");
}

/* ---- giving hints ---------------------------------------------------------------------------------------------- */

static void give_full(hx * h, const char * property, const char * value, size_t length, const char * attribute, bool literal) {
  if (h->status != GMARK_CSS_OK) {
    return;
  }
  const css_html_hint hint = {property, value, length, attribute, literal};
  const GMARK_CSS_Status st = h->sink(h->user, &hint);
  if (st != GMARK_CSS_OK) {
    hx_fail(h, st, NULL);
  }
}

static void give(hx * h, const char * property, const char * value, const char * attribute) {
  give_full(h, property, value, strlen(value), attribute, false);
}

static void give_each(hx * h, const char * const * properties, size_t count, const char * value, size_t length, const char * attribute) {
  for (size_t i = 0; i < count; i++) {
    give_full(h, properties[i], value, length, attribute, false);
  }
}

static const char * const BORDER_WIDTHS[] = {"border-top-width", "border-right-width", "border-bottom-width", "border-left-width"};
static const char * const BORDER_STYLES[] = {"border-top-style", "border-right-style", "border-bottom-style", "border-left-style"};
static const char * const BORDER_COLORS[] = {"border-top-color", "border-right-color", "border-bottom-color", "border-left-color"};
static const char * const PADDINGS[] = {"padding-top", "padding-right", "padding-bottom", "padding-left"};
static const char * const MARGINS_X[] = {"margin-left", "margin-right"};
static const char * const MARGINS_Y[] = {"margin-top", "margin-bottom"};
static const char * const WIDTH[] = {"width"};
static const char * const HEIGHT[] = {"height"};

/** Write a signed integer; returns its length. */
static size_t put_integer(char * out, int64_t v) {
  char rev[24];
  size_t n = 0, t = 0;
  uint64_t u = v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v;
  do {
    rev[n++] = (char)('0' + u % 10);
    u /= 10;
  } while (u);
  if (v < 0) {
    out[t++] = '-';
  }
  while (n) {
    out[t++] = rev[--n];
  }
  out[t] = '\0';
  return t;
}

/** `<v>px` (or `<v>.5px`). */
static size_t put_px(char * out, int64_t v, bool half) {
  size_t t = put_integer(out, v);
  memcpy(out + t, half ? ".5px" : "px", half ? 5 : 3);
  return t + (half ? 4 : 2);
}

/** "Maps to the pixel length property": the attribute parsed as a non-negative integer. */
static void pixel_length(hx * h, GMARK_CSS_Element_Handle e, const char * name, const char * const * properties, size_t count) {
  GMARK_CSS_String v = {NULL, 0};
  int32_t n = 0;
  if (lookup(h, e, name, &v) && gmark_css_html_parse_non_negative_integer(v.data, v.length, &n)) {
    char text[HINT_TEXT];
    const size_t len = put_px(text, n, false);
    give_each(h, properties, count, text, len, name);
  }
}

/** "Maps to the dimension property" (`nonzero`: "(ignoring zero)"): the number as written, in pixels or as a percentage. */
static void dimension_property(hx * h, GMARK_CSS_Element_Handle e, const char * name, bool nonzero, const char * const * properties, size_t count) {
  attr a = get(h, e, name);
  dimension d;
  if (a.data && parse_dimension(a.data, a.length, nonzero, &d)) {
    /* the number's own characters are followed by the unit: the buffer has room for both after them */
    char * text = gmark_allocator_malloc(&h->alloc, d.size + 3);
    if (!text) {
      hx_fail(h, GMARK_CSS_E_OOM, NULL);
    }
    else {
      memcpy(text, a.data + d.start, d.size);
      const size_t unit = d.percentage ? 1 : 2;
      memcpy(text + d.size, d.percentage ? "%" : "px", unit + 1);
      give_each(h, properties, count, text, d.size + unit, name);
      gmark_allocator_free(&h->alloc, text);
    }
  }
  done(h, &a);
}

/** "`w` and `h` map to the aspect-ratio property", with the dimension rules or with the non-negative integer ones. `of` holds the attributes. */
static void aspect_ratio(hx * h, GMARK_CSS_Element_Handle of, bool dimensions) {
  attr w = get(h, of, "width"), g = get(h, of, "height");
  if (w.data && g.data) {
    char wi[24], hi[24];
    const char * ws = wi, * hs = hi;
    size_t wn = 0, hn = 0;
    bool ok;
    if (dimensions) {
      dimension dw, dh;
      ok = parse_dimension(w.data, w.length, false, &dw) && parse_dimension(g.data, g.length, false, &dh) && !dw.percentage && !dh.percentage;
      if (ok) {
        ws = w.data + dw.start;
        wn = dw.size;
        hs = g.data + dh.start;
        hn = dh.size;
      }
    }
    else {
      int32_t a = 0, b = 0;
      ok = gmark_css_html_parse_non_negative_integer(w.data, w.length, &a) && gmark_css_html_parse_non_negative_integer(g.data, g.length, &b);
      if (ok) {
        wn = put_integer(wi, a);
        hn = put_integer(hi, b);
      }
    }
    if (ok) {
      char * text = gmark_allocator_malloc(&h->alloc, wn + hn + 9);
      if (!text) {
        hx_fail(h, GMARK_CSS_E_OOM, NULL);
      }
      else {
        size_t t = 0;
        memcpy(text, "auto ", 5);
        t = 5;
        memcpy(text + t, ws, wn);
        t += wn;
        memcpy(text + t, " / ", 3);
        t += 3;
        memcpy(text + t, hs, hn);
        t += hn;
        give_full(h, "aspect-ratio", text, t, "width", false);
        gmark_allocator_free(&h->alloc, text);
      }
    }
  }
  done(h, &w);
  done(h, &g);
}

static void rgb_text(char out[HINT_TEXT], const uint8_t rgb[3]) {
  size_t t = 4;
  memcpy(out, "rgb(", 4);
  for (int k = 0; k < 3; k++) {
    if (k) {
      memcpy(out + t, ", ", 2);
      t += 2;
    }
    t += put_integer(out + t, rgb[k]);
  }
  memcpy(out + t, ")", 2);
}

/** An attribute read as a legacy color, set on each property. */
static void legacy_color(hx * h, GMARK_CSS_Element_Handle e, const char * name, const char * const * properties, size_t count) {
  attr a = get(h, e, name);
  uint8_t rgb[3];
  if (a.data && gmark_css_html_parse_legacy_color(a.data, a.length, rgb)) {
    char text[HINT_TEXT];
    rgb_text(text, rgb);
    give_each(h, properties, count, text, strlen(text), name);
  }
  done(h, &a);
}

static void legacy_color_of(hx * h, GMARK_CSS_Element_Handle e, const char * name, const char * property) {
  legacy_color(h, e, name, &property, 1);
}

/**
 * `background` set to a non-empty value: the URL, "encoding-parsed-and-serialized relative to the element's node document". The library has no URL parser: the text is
 * prepared as the URL parser begins (leading and trailing C0 controls and spaces removed, tabs and newlines removed) and written as a `url()`, which the computed value
 * resolves with the context's base URL and `resolve_url`. A URL that a parser would refuse is not told apart.
 */
static void background(hx * h, GMARK_CSS_Element_Handle e) {
  attr a = get(h, e, "background");
  if (a.data && a.length) {
    size_t i = 0, end = a.length;
    while (i < end && (unsigned char)a.data[i] <= 0x20) {
      i++;
    }
    while (end > i && (unsigned char)a.data[end - 1] <= 0x20) {
      end--;
    }
    const size_t n = end - i;
    char * text = n <= (SIZE_MAX - 8) / 4 ? gmark_allocator_malloc(&h->alloc, n * 4 + 8) : NULL;
    if (!text) {
      hx_fail(h, GMARK_CSS_E_OOM, NULL);
    }
    else {
      static const char HEX[] = "0123456789abcdef";
      size_t t = 5;
      memcpy(text, "url(\"", 5);
      for (; i < end; i++) {
        const unsigned char c = (unsigned char)a.data[i];
        if (c == '\t' || c == '\n' || c == '\r') {
          continue;
        }
        if (c < 0x20 || c == 0x7F) {
          text[t++] = '\\';
          if (c >> 4) {
            text[t++] = HEX[c >> 4];
          }
          text[t++] = HEX[c & 15];
          text[t++] = ' ';
          continue;
        }
        if (c == '"' || c == '\\') {
          text[t++] = '\\';
        }
        text[t++] = (char)c;
      }
      text[t++] = '"';
      text[t++] = ')';
      give_full(h, "background-image", text, t, "background", false);
      gmark_allocator_free(&h->alloc, text);
    }
  }
  done(h, &a);
}

/** The `align` values that center, left-align, right-align and justify text, of `div` and of the table's sections, rows and cells. */
static GMARK_CSS_HTML_Align text_align(hx * h, GMARK_CSS_Element_Handle e, const char ** value) {
  GMARK_CSS_String v = {NULL, 0};
  *value = NULL;
  if (!lookup(h, e, "align", &v)) {
    return GMARK_CSS_HTML_ALIGN_NONE;
  }
  if (eq(v.data, v.length, "center") || eq(v.data, v.length, "middle")) {
    *value = "center";
    return GMARK_CSS_HTML_ALIGN_CENTER;
  }
  if (eq(v.data, v.length, "left")) {
    *value = "left";
    return GMARK_CSS_HTML_ALIGN_LEFT;
  }
  if (eq(v.data, v.length, "right")) {
    *value = "right";
    return GMARK_CSS_HTML_ALIGN_RIGHT;
  }
  if (eq(v.data, v.length, "justify")) {
    *value = "justify";
    return GMARK_CSS_HTML_ALIGN_LEFT; /* "and to align descendants to the left" */
  }
  return GMARK_CSS_HTML_ALIGN_NONE;
}

/* ---- the elements ---------------------------------------------------------------------------------------------- */

/** The margins of `body`: "the first attribute that exists" of the three sources, and 8px when there is none or it does not parse. */
static void body_margins(hx * h, GMARK_CSS_Element_Handle e, const GMARK_CSS_HTML_Hint_Options * o, bool vertical) {
  static const char * const NAMES[2][2] = {{"marginwidth", "leftmargin"}, {"marginheight", "topmargin"}};
  GMARK_CSS_String v = {NULL, 0};
  const char * source = NAMES[vertical][0];
  bool found = lookup(h, e, source, &v);
  if (!found) {
    source = NAMES[vertical][1];
    found = lookup(h, e, source, &v);
  }
  if (!found && o) {
    const char * text = vertical ? o->frame_marginheight : o->frame_marginwidth;
    if (text) {
      source = NAMES[vertical][0];
      v.data = text;
      v.length = vertical ? o->frame_marginheight_length : o->frame_marginwidth_length;
      found = true;
    }
  }
  int32_t n = 0;
  if (!found || !gmark_css_html_parse_non_negative_integer(v.data, v.length, &n)) {
    n = 8;
  }
  char text[HINT_TEXT];
  const size_t len = put_px(text, n, false);
  give_each(h, vertical ? MARGINS_Y : MARGINS_X, 2, text, len, source);
}

static void body(hx * h, GMARK_CSS_Element_Handle e, const GMARK_CSS_HTML_Hint_Options * o) {
  body_margins(h, e, o, true);
  body_margins(h, e, o, false);
  background(h, e);
  legacy_color_of(h, e, "bgcolor", "background-color");
  legacy_color_of(h, e, "text", "color");
}

static void font(hx * h, GMARK_CSS_Element_Handle e) {
  legacy_color_of(h, e, "color", "color");
  attr face = get(h, e, "face");
  if (face.data) {
    give_full(h, "font-family", face.data, face.length, "face", true);
  }
  done(h, &face);
  GMARK_CSS_String v = {NULL, 0};
  int size = 0;
  if (lookup(h, e, "size", &v) && gmark_css_html_parse_legacy_font_size(v.data, v.length, &size)) {
    static const char * const KEYWORDS[] = {"x-small", "small", "medium", "large", "x-large", "xx-large", "xxx-large"};
    give(h, "font-size", KEYWORDS[size - 1], "size");
  }
}

static void li(hx * h, GMARK_CSS_Element_Handle e) {
  GMARK_CSS_String v = {NULL, 0};
  int32_t n = 0;
  if (lookup(h, e, "value", &v) && gmark_css_html_parse_integer(v.data, v.length, &n)) {
    char text[HINT_TEXT];
    memcpy(text, "list-item ", 10);
    put_integer(text + 10, n);
    give(h, "counter-set", text, "value");
  }
}

static void ol(hx * h, GMARK_CSS_Element_Handle e) {
  const bool reversed = has(h, e, "reversed");
  GMARK_CSS_String v = {NULL, 0};
  int32_t n = 0;
  const bool integer = lookup(h, e, "start", &v) && gmark_css_html_parse_integer(v.data, v.length, &n);
  if (!reversed && !integer) {
    return;
  }
  char text[HINT_TEXT];
  const char * head = reversed ? "reversed(list-item)" : "list-item";
  size_t t = strlen(head);
  memcpy(text, head, t + 1);
  if (integer) {
    /* "increment value by 1" for a reversed list, "decrement by 1" for one that is not; the counter is an integer of the range of int32 */
    int64_t value = (int64_t)n + (reversed ? 1 : -1);
    value = value > INT32_MAX ? INT32_MAX : value < INT32_MIN ? INT32_MIN : value;
    text[t++] = ' ';
    put_integer(text + t, value);
  }
  give(h, "counter-reset", text, integer ? "start" : "reversed");
}

/** A cell's table, for `cellpadding` and `bordercolor`: the table whose rows hold it ("elements that have corresponding cells in the table"). */
static GMARK_CSS_Element_Handle cell_table(hx * h, GMARK_CSS_Element_Handle cell) {
  char name[NAME_MAX_BYTES];
  GMARK_CSS_Element_Handle row = parent_of(h, cell);
  if (!row || !html_name(h, row, name) || strcmp(name, "tr")) {
    return NULL;
  }
  GMARK_CSS_Element_Handle p = parent_of(h, row);
  if (!p || !html_name(h, p, name)) {
    return NULL;
  }
  if (!strcmp(name, "table")) {
    return p;
  }
  if (!one_of(name, "thead tbody tfoot")) {
    return NULL;
  }
  p = parent_of(h, p);
  return p && html_name(h, p, name) && !strcmp(name, "table") ? p : NULL;
}

/** The values of `frame` that draw a line. */
static bool is_frame(const GMARK_CSS_String * v) {
  static const char * const FRAMES[] = {"above", "below", "hsides", "lhs", "rhs", "vsides", "box", "border"};
  for (size_t i = 0; i < sizeof FRAMES / sizeof FRAMES[0]; i++) {
    if (eq(v->data, v->length, FRAMES[i])) {
      return true;
    }
  }
  return false;
}

static void table(hx * h, GMARK_CSS_Element_Handle e) {
  static const char * const SPACING[] = {"border-spacing"};
  pixel_length(h, e, "cellspacing", SPACING, 1);
  dimension_property(h, e, "height", false, HEIGHT, 1);
  dimension_property(h, e, "width", true, WIDTH, 1);
  background(h, e);
  legacy_color_of(h, e, "bgcolor", "background-color");
  legacy_color(h, e, "bordercolor", BORDER_COLORS, 4);
  GMARK_CSS_String v = {NULL, 0};
  if (lookup(h, e, "border", &v)) {
    int32_t n = 0;
    if (!gmark_css_html_parse_non_negative_integer(v.data, v.length, &n)) {
      n = 1;
    }
    char text[HINT_TEXT];
    const size_t len = put_px(text, n, false);
    give_each(h, BORDER_WIDTHS, 4, text, len, "border");
  }
  else if (lookup(h, e, "frame", &v) && is_frame(&v)) {
    /* both browsers, and not in the Standard: a frame with no `border` is a line of 1px and not of `medium` */
    give_each(h, BORDER_WIDTHS, 4, "1px", 3, "frame");
  }
}

/** Whether the attributes of table `t` give its cells borders: `rules` where it has one of its values, and else a `border` that is not zero. */
static bool cells_have_borders(hx * h, GMARK_CSS_Element_Handle t) {
  GMARK_CSS_String v = {NULL, 0};
  int32_t n = 0;
  if (attr_is(h, t, "rules", "none") || attr_is(h, t, "rules", "groups")) {
    return false;
  }
  if (attr_is(h, t, "rules", "rows") || attr_is(h, t, "rules", "cols") || attr_is(h, t, "rules", "all")) {
    return true;
  }
  return lookup(h, t, "border", &v) && (!gmark_css_html_parse_non_negative_integer(v.data, v.length, &n) || n != 0);
}

/** `col` and `colgroup`. The Standard has the `width` of `col` alone; both browsers have the rest. */
static void column(hx * h, GMARK_CSS_Element_Handle e) {
  const char * align = NULL;
  dimension_property(h, e, "width", false, WIDTH, 1);
  if (text_align(h, e, &align) != GMARK_CSS_HTML_ALIGN_NONE) {
    give(h, "text-align", align, "align");
  }
  else if (attr_is(h, e, "align", "absmiddle")) {
    give(h, "text-align", "center", "align");
  }
  static const char * const VALIGN[] = {"top", "middle", "bottom", "baseline"};
  for (size_t i = 0; i < sizeof VALIGN / sizeof VALIGN[0]; i++) {
    if (attr_is(h, e, "valign", VALIGN[i])) {
      give(h, "vertical-align", VALIGN[i], "valign");
    }
  }
}

/** `thead`, `tbody`, `tfoot`, `tr`, `td`, `th`. */
static void table_part(hx * h, GMARK_CSS_Element_Handle e, const char * name, bool quirks) {
  const bool cell = one_of(name, "td th");
  dimension_property(h, e, "height", cell, HEIGHT, 1);
  if (cell) {
    dimension_property(h, e, "width", true, WIDTH, 1);
    GMARK_CSS_Element_Handle t = cell_table(h, e);
    if (t) {
      pixel_length(h, t, "cellpadding", PADDINGS, 4);
      if (cells_have_borders(h, t)) {
        legacy_color(h, t, "bordercolor", BORDER_COLORS, 4);   /* both browsers, and not in the Standard */
      }
    }
  }
  const char * align = NULL;
  if (text_align(h, e, &align) != GMARK_CSS_HTML_ALIGN_NONE) {
    give(h, "text-align", align, "align");
  }
  background(h, e);
  legacy_color_of(h, e, "bgcolor", "background-color");
  if (cell && quirks && has(h, e, "nowrap")) {
    GMARK_CSS_String v = {NULL, 0};
    dimension d;
    if (lookup(h, e, "width", &v) && parse_dimension(v.data, v.length, true, &d) && !d.percentage) {
      give(h, "white-space", "normal", "width");
    }
  }
}

static void hr(hx * h, GMARK_CSS_Element_Handle e) {
  const bool solid = has(h, e, "color") || has(h, e, "noshade");
  GMARK_CSS_String v = {NULL, 0};
  int32_t n = 0;
  if (lookup(h, e, "size", &v) && gmark_css_html_parse_non_negative_integer(v.data, v.length, &n)) {
    char text[HINT_TEXT];
    if (solid) {
      const size_t len = put_px(text, n / 2, n % 2 != 0);
      give_each(h, BORDER_WIDTHS, 4, text, len, "size");
    }
    else if (n == 1) {
      give(h, "border-bottom-width", "0px", "size");
    }
    else if (n > 1) {
      put_px(text, n - 2, false);
      give(h, "height", text, "size");
    }
  }
  dimension_property(h, e, "width", false, WIDTH, 1);
  legacy_color_of(h, e, "color", "color");
}

/** `embed`, `iframe`, `img`, `object`, `video`, `canvas` and the image button. */
static void replaced(hx * h, GMARK_CSS_Element_Handle e, const char * name, bool button, const GMARK_CSS_HTML_Hint_Options * o) {
  if (button || one_of(name, "embed img object")) {
    dimension_property(h, e, "hspace", false, MARGINS_X, 2);
    dimension_property(h, e, "vspace", false, MARGINS_Y, 2);
  }
  if (!strcmp(name, "iframe")) {
    GMARK_CSS_String v = {NULL, 0};
    int32_t n = 0;
    if (lookup(h, e, "frameborder", &v) && (!gmark_css_html_parse_integer(v.data, v.length, &n) || n == 0)) {
      give_each(h, BORDER_WIDTHS, 4, "0px", 3, "frameborder");
    }
  }
  if (button || one_of(name, "img object")) {
    GMARK_CSS_String v = {NULL, 0};
    int32_t n = 0;
    if (lookup(h, e, "border", &v) && gmark_css_html_parse_non_negative_integer(v.data, v.length, &n) && n > 0) {
      char text[HINT_TEXT];
      const size_t len = put_px(text, n, false);
      give_each(h, BORDER_WIDTHS, 4, text, len, "border");
      give_each(h, BORDER_STYLES, 4, "solid", 5, "border");
    }
  }
  if (!strcmp(name, "canvas")) {
    aspect_ratio(h, e, false);
    return;
  }
  GMARK_CSS_Element_Handle source = e;
  if (!strcmp(name, "img") && o && o->dimension_source) {
    GMARK_CSS_Element_Handle other = o->dimension_source(o->user, e);
    source = other ? other : e;
  }
  dimension_property(h, source, "width", false, WIDTH, 1);
  dimension_property(h, source, "height", false, HEIGHT, 1);
  if (button || one_of(name, "img video")) {
    aspect_ratio(h, source, true);
  }
}

static void marquee(hx * h, GMARK_CSS_Element_Handle e) {
  legacy_color_of(h, e, "bgcolor", "background-color");
  dimension_property(h, e, "width", false, WIDTH, 1);
  dimension_property(h, e, "height", false, HEIGHT, 1);
  dimension_property(h, e, "vspace", false, MARGINS_Y, 2);
  dimension_property(h, e, "hspace", false, MARGINS_X, 2);
}

GMARK_CSS_Status css_html_hints_element(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, const GMARK_CSS_HTML_Hint_Options * options, bool quirks,
    const GMARK_Allocator * allocator, css_html_hint_sink sink, void * user, const char ** callback) {
  hx h = {iface, *allocator, sink, user, NULL, GMARK_CSS_OK};
  char name[NAME_MAX_BYTES];
  if (html_name(&h, element, name)) {
    const bool button = is_image_button(&h, element, name);
    if (!strcmp(name, "body")) {
      body(&h, element, options);
    }
    else if (!strcmp(name, "center")) {
      give(&h, "text-align", "center", "center");
    }
    else if (!strcmp(name, "div")) {
      const char * align = NULL;
      if (text_align(&h, element, &align) != GMARK_CSS_HTML_ALIGN_NONE) {
        give(&h, "text-align", align, "align");
      }
    }
    else if (!strcmp(name, "font")) {
      font(&h, element);
    }
    else if (!strcmp(name, "li")) {
      li(&h, element);
    }
    else if (!strcmp(name, "ol")) {
      ol(&h, element);
    }
    else if (!strcmp(name, "table")) {
      table(&h, element);
    }
    else if (one_of(name, "col colgroup")) {
      column(&h, element);
    }
    else if (one_of(name, "thead tbody tfoot tr td th")) {
      table_part(&h, element, name, quirks);
    }
    else if (!strcmp(name, "hr")) {
      hr(&h, element);
    }
    else if (button || one_of(name, "embed iframe img object video canvas")) {
      replaced(&h, element, name, button, options);
    }
    else if (!strcmp(name, "marquee")) {
      marquee(&h, element);
    }
    else if (!strcmp(name, "textarea")) {
      if (attr_is(&h, element, "wrap", "off")) {
        give(&h, "white-space", "pre", "wrap");
      }
    }
  }
  if (callback) {
    *callback = h.callback;
  }
  return h.status;
}

GMARK_CSS_Status css_html_hints_table_has_border(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, bool * out, const char ** callback) {
  hx h = {iface, {0}, NULL, NULL, NULL, GMARK_CSS_OK};
  *out = false;
  for (GMARK_CSS_Element_Handle e = element; e; e = parent_of(&h, e)) {
    char name[NAME_MAX_BYTES];
    if (html_name(&h, e, name) && !strcmp(name, "table")) {
      GMARK_CSS_String v = {NULL, 0};
      int32_t n = 0;
      if (lookup(&h, e, "border", &v)) {
        *out = !gmark_css_html_parse_non_negative_integer(v.data, v.length, &n) || n != 0;
      }
      break;
    }
  }
  if (callback) {
    *callback = h.callback;
  }
  return h.status;
}

/* ---- the alignment query --------------------------------------------------------------------------------------- */

GMARK_CSS_Status gmark_css_html_alignment(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, GMARK_CSS_HTML_Alignment * out) {
  if (!iface || !element || !out) {
    return GMARK_CSS_E_INVALID;
  }
  memset(out, 0, sizeof *out);
  hx h = {iface, {0}, NULL, NULL, NULL, GMARK_CSS_OK};
  char name[NAME_MAX_BYTES];
  if (!html_name(&h, element, name)) {
    return h.status;
  }
  GMARK_CSS_String v = {NULL, 0};
  if (!strcmp(name, "center")) {
    out->descendants = GMARK_CSS_HTML_ALIGN_CENTER;
    return h.status;
  }
  const bool button = is_image_button(&h, element, name);
  if (one_of(name, "div thead tbody tfoot tr td th")) {
    const char * value = NULL;
    out->descendants = text_align(&h, element, &value);
    out->applicable_align = out->descendants != GMARK_CSS_HTML_ALIGN_NONE;
    if (strcmp(name, "div") && attr_is(&h, element, "align", "absmiddle")) {
      out->applicable_align = true;
    }
  }
  else if (lookup(&h, element, "align", &v)) {
    /* the values the Standard gives a meaning to on the element */
    const char * values = NULL;
    if (button || one_of(name, "embed iframe img object")) {
      values = "left right top baseline texttop absmiddle abscenter bottom center middle";
      out->middle_on_baseline = eq(v.data, v.length, "center") || eq(v.data, v.length, "middle");
    }
    else if (!strcmp(name, "table") || !strcmp(name, "hr") || !strcmp(name, "legend")) {
      values = "left right center";
    }
    else if (one_of(name, "p h1 h2 h3 h4 h5 h6")) {
      values = "left right center justify";
    }
    else if (!strcmp(name, "caption")) {
      values = "bottom";
    }
    char word[16];
    if (values && v.length < sizeof word) {
      for (size_t i = 0; i < v.length; i++) {
        word[i] = lower(v.data[i]);
      }
      word[v.length] = '\0';
      out->applicable_align = strlen(word) == v.length && !strchr(word, ' ') && one_of(word, values);
    }
  }
  return h.status;
}

/* ---- link colors ----------------------------------------------------------------------------------------------- */

/// The body element of the document `element` is in: the first `body` or `frameset` child of its root element, `*is_body` whether it is a `body`. NULL where there is none.
static GMARK_CSS_Element_Handle document_body(hx * h, GMARK_CSS_Element_Handle element, bool * is_body) {
  *is_body = false;
  /* the root: up the parents, and out of any shadow tree */
  GMARK_CSS_Element_Handle root = element;
  while (root && h->status == GMARK_CSS_OK) {
    GMARK_CSS_Element_Handle up = parent_of(h, root);
    if (!up && gmark_css_element_has(h->iface, GMARK_CSS_ELEMENT_CB_CONTAINING_HOST)) {
      GMARK_CSS_Element_Result er;
      if (gmark_css_element_get_containing_host(h->iface, root, &up, &er) != GMARK_CSS_OK) {
        up = NULL;
      }
    }
    if (!up) {
      break;
    }
    root = up;
  }
  GMARK_CSS_Element_Handle e = NULL;
  if (root && h->status == GMARK_CSS_OK) {
    GMARK_CSS_Element_Result er;
    const GMARK_CSS_Status st = gmark_css_element_get_first_child(h->iface, root, &e, &er);
    if (st != GMARK_CSS_OK) {
      hx_fail(h, st, er.callback ? er.callback : "first_child");
    }
  }
  while (e && h->status == GMARK_CSS_OK) {
    char name[NAME_MAX_BYTES];
    if (html_name(h, e, name) && one_of(name, "body frameset")) {
      *is_body = !strcmp(name, "body");
      return e;
    }
    GMARK_CSS_Element_Result er;
    GMARK_CSS_Element_Handle next = NULL;
    const GMARK_CSS_Status st = gmark_css_element_get_next_sibling(h->iface, e, &next, &er);
    if (st != GMARK_CSS_OK) {
      hx_fail(h, st, er.callback ? er.callback : "next_sibling");
    }
    e = next;
  }
  return NULL;
}

GMARK_CSS_Status css_html_document_body(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, const GMARK_Allocator * allocator, GMARK_CSS_Element_Handle * body,
    const char ** callback) {
  hx h = {iface, *allocator, NULL, NULL, NULL, GMARK_CSS_OK};
  bool is_body = false;
  *body = document_body(&h, element, &is_body);
  *callback = h.callback;
  return h.status;
}

GMARK_CSS_Status css_html_hints_link_colors(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, const GMARK_Allocator * allocator, css_html_link_colors * out,
    const char ** callback) {
  hx h = {iface, *allocator, NULL, NULL, NULL, GMARK_CSS_OK};
  memset(out, 0, sizeof *out);
  bool is_body = false;
  const GMARK_CSS_Element_Handle body = document_body(&h, element, &is_body);
  for (int k = 0; body && is_body && k < 3; k++) {
    static const char * const ATTRIBUTES[3] = {"link", "vlink", "alink"};
    GMARK_CSS_String v = {NULL, 0};
    out->has[k] = lookup(&h, body, ATTRIBUTES[k], &v) && gmark_css_html_parse_legacy_color(v.data, v.length, out->rgb[k]);
  }
  if (callback) {
    *callback = h.callback;
  }
  return h.status;
}

bool css_html_link_color(const css_html_link_colors * colors, const char * name, size_t length, double rgba[4]) {
  static const char * const NAMES[3] = {"linktext", "visitedtext", "activetext"};
  for (int k = 0; k < 3; k++) {
    if (colors->has[k] && name && eq(name, length, NAMES[k])) {
      for (int c = 0; c < 3; c++) {
        rgba[c] = colors->rgb[k][c];
      }
      rgba[3] = 1.0;
      return true;
    }
  }
  return false;
}

/* ---- the options ----------------------------------------------------------------------------------------------- */

GMARK_CSS_Status css_html_hint_config_set(css_html_hint_config * out, const GMARK_CSS_HTML_Hint_Options * options, const GMARK_Allocator * allocator) {
  memset(out, 0, sizeof *out);
  out->options.size = sizeof out->options;
  if (!options) {
    return GMARK_CSS_OK;
  }
  if (options->size < sizeof options->size) {
    return GMARK_CSS_E_INVALID;
  }
  memcpy(&out->options, options, options->size < sizeof out->options ? options->size : sizeof out->options);
  out->options.size = sizeof out->options;
  const size_t w = out->options.frame_marginwidth_length, g = out->options.frame_marginheight_length;
  if ((!out->options.frame_marginwidth && w) || (!out->options.frame_marginheight && g) || w > SIZE_MAX / 4 || g > SIZE_MAX / 4) {
    return GMARK_CSS_E_INVALID;
  }
  out->strings = gmark_allocator_malloc(allocator, w + g + 2);
  if (!out->strings) {
    return GMARK_CSS_E_OOM;
  }
  if (out->options.frame_marginwidth) {
    if (w) {
      memcpy(out->strings, out->options.frame_marginwidth, w);
    }
    out->options.frame_marginwidth = out->strings;
  }
  if (out->options.frame_marginheight) {
    if (g) {
      memcpy(out->strings + w + 1, out->options.frame_marginheight, g);
    }
    out->options.frame_marginheight = out->strings + w + 1;
  }
  out->strings[w] = '\0';
  out->strings[w + 1 + g] = '\0';
  return GMARK_CSS_OK;
}

void css_html_hint_config_free(css_html_hint_config * config, const GMARK_Allocator * allocator) {
  gmark_allocator_free(allocator, config->strings);
  config->strings = NULL;
}
