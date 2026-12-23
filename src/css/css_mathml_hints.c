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

/* The presentational hints of MathML Core: the attributes of MathML elements that "the user agent is expected to treat ... as a presentational hint". Every sentence of the pinned
   specification that says so is a row of tools/css/mathml_hints_inventory.tsv. And, beyond Core and each asked for by itself, the `selection` of MathML 4's `maction` and the size of its
   `mscarries`. */

#include "css_html_hints_internal.h"

#include <ghoti.io/markup/css/css_style.h>

#include <string.h>

#define MATHML_NS "http://www.w3.org/1998/Math/MathML"
/** The longest local name a hint is given for is `mpadded`; a longer one is of an element with none of its own. */
#define NAME_MAX_BYTES 16u

typedef struct {
  const GMARK_CSS_Element_Interface * iface;
  const GMARK_CSS_Registry * registry;
  GMARK_Allocator alloc;
  css_html_hint_sink sink;
  void * user;
  const char * callback;
  GMARK_CSS_Status status; ///< The first failure; nothing is read or given after it.
} mx;

static void mx_fail(mx * m, GMARK_CSS_Status status, const char * callback) {
  if (m->status == GMARK_CSS_OK) {
    m->status = status;
    m->callback = callback;
  }
}

static char lower(char c) {
  return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

/** "ASCII case-insensitive match" with a lower-case literal: the whole value, no white space trimmed. */
static bool eq(const char * text, size_t length, const char * literal) {
  size_t i = 0;
  for (; i < length && literal[i]; i++) {
    if (lower(text[i]) != literal[i]) {
      return false;
    }
  }
  return i == length && !literal[i];
}

/** An attribute's value, copied (the strings of the interface are valid until its next call). `data` NULL: the element has none. */
typedef struct {
  char * data;
  size_t length;
} attr;

static attr get(mx * m, GMARK_CSS_Element_Handle e, const char * name) {
  attr a = {NULL, 0};
  if (m->status != GMARK_CSS_OK) {
    return a;
  }
  const GMARK_CSS_String n = {name, strlen(name)};
  GMARK_CSS_String v = {NULL, 0};
  GMARK_CSS_Element_Result er;
  bool found = false;
  const GMARK_CSS_Status st = gmark_css_element_get_attribute(m->iface, e, NULL, &n, &v, &found, &er);
  if (st != GMARK_CSS_OK) {
    mx_fail(m, st, er.callback ? er.callback : "attribute");
    return a;
  }
  if (!found) {
    return a;
  }
  a.data = gmark_allocator_malloc(&m->alloc, v.length + 1);
  if (!a.data) {
    mx_fail(m, GMARK_CSS_E_OOM, NULL);
    return a;
  }
  if (v.length) {
    memcpy(a.data, v.data, v.length);
  }
  a.data[v.length] = '\0';
  a.length = v.length;
  return a;
}

static void done(mx * m, attr * a) {
  gmark_allocator_free(&m->alloc, a->data);
  a->data = NULL;
}

/** The local name of an element of the MathML namespace, or false. */
static bool mathml_name(mx * m, GMARK_CSS_Element_Handle e, char out[NAME_MAX_BYTES]) {
  GMARK_CSS_Element_Result er;
  GMARK_CSS_String s = {NULL, 0};
  bool found = false;
  GMARK_CSS_Status st = gmark_css_element_get_namespace_uri(m->iface, e, &s, &found, &er);
  if (st != GMARK_CSS_OK) {
    mx_fail(m, st, er.callback ? er.callback : "namespace_uri");
    return false;
  }
  if (!found || s.length != sizeof MATHML_NS - 1 || memcmp(s.data, MATHML_NS, sizeof MATHML_NS - 1)) {
    return false;
  }
  st = gmark_css_element_get_local_name(m->iface, e, &s, &found, &er);
  if (st != GMARK_CSS_OK) {
    mx_fail(m, st, er.callback ? er.callback : "local_name");
    return false;
  }
  out[0] = '\0';
  if (found && s.length < NAME_MAX_BYTES) {
    memcpy(out, s.data, s.length);
    out[s.length] = '\0';
  }
  return true;
}

static void give(mx * m, const char * property, const char * value, size_t length, const char * attribute, bool literal) {
  if (m->status != GMARK_CSS_OK) {
    return;
  }
  const css_html_hint hint = {property, value, length, attribute, literal};
  const GMARK_CSS_Status st = m->sink(m->user, &hint);
  if (st != GMARK_CSS_OK) {
    mx_fail(m, st, NULL);
  }
}

/** Whether `text` is a valid `<length-percentage>` (the grammar of `offset-distance` is exactly that; a CSS-wide keyword and a substitution function are not one), and whether it is a
 *  `<length>` written as one: neither a percentage nor a math function. */
static bool length_percentage(mx * m, const char * text, size_t length, bool * plain_length) {
  *plain_length = false;
  if (m->status != GMARK_CSS_OK) {
    return false;
  }
  GMARK_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  po.allocator = &m->alloc;
  GMARK_CSS_Property_Value pv;
  const GMARK_CSS_Status st = gmark_css_parse_property_text(m->registry, "offset-distance", 15, text, length, &po, &pv);
  if (st != GMARK_CSS_OK) {
    if (st == GMARK_CSS_E_OOM) {
      mx_fail(m, st, NULL);
    }
    return false;
  }
  bool ok = pv.outcome == GMARK_CSS_PROP_RESULT_VALID && pv.set;
  if (ok) {
    const GMARK_CSS_Value * v = gmark_css_value_set_root(pv.set);
    ok = v != NULL;
    if (ok) {
      *plain_length = v->kind != GMARK_CSS_VAL_PERCENTAGE && !v->math;
    }
  }
  gmark_css_property_value_free(&pv);
  return ok;
}

/** "unsigned-integer: An <integer> value as defined in [[CSS-VALUES-4]], whose first character is neither U+002D HYPHEN-MINUS character (-) nor U+002B PLUS SIGN (+)": one or more ASCII
 *  digits (an <integer> is a number token whose type flag is "integer", so no point and no exponent; the text is the whole of it, no white space). */
static bool unsigned_integer(const char * text, size_t length) {
  if (!length) {
    return false;
  }
  for (size_t i = 0; i < length; i++) {
    if (text[i] < '0' || text[i] > '9') {
      return false;
    }
  }
  return true;
}

/* ---- the global attributes ----------------------------------------------------------------------------------------- */

static void global_attributes(mx * m, GMARK_CSS_Element_Handle e) {
  /* "The dir attribute, if present, must be an ASCII case-insensitive match to ltr or rtl. In that case, the user agent is expected to treat the attribute as a presentational hint setting
     the element's direction property to the corresponding value." */
  attr a = get(m, e, "dir");
  if (a.data && (eq(a.data, a.length, "ltr") || eq(a.data, a.length, "rtl"))) {
    give(m, "direction", eq(a.data, a.length, "rtl") ? "rtl" : "ltr", 3, "dir", false);
  }
  done(m, &a);
  /* "The mathcolor and mathbackground attributes, if present, must have a value that is a <color>. In that case ... setting the element's color and background-color properties to
     the corresponding values": the value is the attribute's own (a CSS-wide keyword or a substitution function in it is no <color>) */
  a = get(m, e, "mathcolor");
  if (a.data) {
    give(m, "color", a.data, a.length, "mathcolor", true);
  }
  done(m, &a);
  a = get(m, e, "mathbackground");
  if (a.data) {
    give(m, "background-color", a.data, a.length, "mathbackground", true);
  }
  done(m, &a);
  /* "The mathsize attribute, if present, must have a value that is a valid <length-percentage>. In that case ... setting the element's font-size property to the corresponding value":
     a keyword of font-size is no <length-percentage>, and a math function is one (Chromium takes it here, Firefox does not) */
  a = get(m, e, "mathsize");
  bool plain = false;
  if (a.data && length_percentage(m, a.data, a.length, &plain)) {
    give(m, "font-size", a.data, a.length, "mathsize", true);
  }
  done(m, &a);
  /* "The displaystyle attribute, if present, must have a value that is a boolean ... an ASCII case-insensitive match to true is mapped to normal while an ASCII case-insensitive match to
     false is mapped to compact." */
  a = get(m, e, "displaystyle");
  if (a.data && eq(a.data, a.length, "true")) {
    give(m, "math-style", "normal", 6, "displaystyle", false);
  }
  else if (a.data && eq(a.data, a.length, "false")) {
    give(m, "math-style", "compact", 7, "displaystyle", false);
  }
  done(m, &a);
  /* "The scriptlevel attribute, if present, must have value +<U>, -<U> or <U> where <U> is an unsigned-integer ... +<U>, -<U> and <U> are respectively mapped to add(<U>), add(<-U>) and
     <U>." */
  a = get(m, e, "scriptlevel");
  if (a.data) {
    const bool sign = a.length && (a.data[0] == '+' || a.data[0] == '-');
    if (unsigned_integer(a.data + sign, a.length - sign)) {
      char * text = gmark_allocator_malloc(&m->alloc, a.length + 8);
      if (!text) {
        mx_fail(m, GMARK_CSS_E_OOM, NULL);
      }
      else {
        size_t n = 0;
        if (sign) {
          memcpy(text, "add(", 4);
          n = 4;
          if (a.data[0] == '-') {
            text[n++] = '-';
          }
        }
        memcpy(text + n, a.data + sign, a.length - sign);
        n += a.length - sign;
        if (sign) {
          text[n++] = ')';
        }
        text[n] = '\0';
        give(m, "math-depth", text, n, "scriptlevel", false);
        gmark_allocator_free(&m->alloc, text);
      }
    }
  }
  done(m, &a);
}

/* ---- the attributes of one element ---------------------------------------------------------------------------------- */

/** The `width` of `mspace` and `mpadded`: "If the width attribute is present, valid and not a percentage then that attribute is used as a presentational hint setting the element's width
 *  property to the corresponding value." The text takes any <length-percentage>, and both browsers have the attribute with a math function in it (`calc(10px)`, `min(1px, 2px)`) as invalid, which
 *  the web-platform-tests ask for too; so it is here, and for `height` and `depth`. */
static void width_hint(mx * m, GMARK_CSS_Element_Handle e) {
  attr a = get(m, e, "width");
  bool plain = false;
  if (a.data && length_percentage(m, a.data, a.length, &plain) && plain) {
    give(m, "width", a.data, a.length, "width", true);
  }
  done(m, &a);
}

/** The `height` and `depth` of `mspace`: "If both the height and depth attributes are present, valid and not a percentage then they are used as a presentational hint setting the element's
 *  height property to the concatenation of the strings "calc(", the height attribute value, " + ", the depth attribute value, and ")". If only one of these attributes is present, valid and
 *  not a percentage then it is treated as a presentational hint setting the element's height property to the corresponding value." */
static void mspace_height(mx * m, GMARK_CSS_Element_Handle e) {
  attr h = get(m, e, "height");
  attr d = get(m, e, "depth");
  bool hl = false, dl = false;
  const bool hv = h.data && length_percentage(m, h.data, h.length, &hl) && hl;
  const bool dv = d.data && length_percentage(m, d.data, d.length, &dl) && dl;
  if (hv && dv) {
    const size_t n = 5 + h.length + 3 + d.length + 1;
    char * text = gmark_allocator_malloc(&m->alloc, n + 1);
    if (!text) {
      mx_fail(m, GMARK_CSS_E_OOM, NULL);
    }
    else {
      memcpy(text, "calc(", 5);
      memcpy(text + 5, h.data, h.length);
      memcpy(text + 5 + h.length, " + ", 3);
      memcpy(text + 8 + h.length, d.data, d.length);
      text[n - 1] = ')';
      text[n] = '\0';
      give(m, "height", text, n, "height", true);
      gmark_allocator_free(&m->alloc, text);
    }
  }
  else if (hv) {
    give(m, "height", h.data, h.length, "height", true);
  }
  else if (dv) {
    give(m, "height", d.data, d.length, "depth", true);
  }
  done(m, &h);
  done(m, &d);
}

/* ---- the selected sub-expression of maction (MathML 4) ------------------------------------------------------------------ */

/** The value of `selection`, a "positive-integer" of MathML 4: ASCII digits, and not only zeros. Anything else is 0, and a number too large for the type the largest one. */
static size_t positive_integer(const char * text, size_t length) {
  size_t n = 0;
  if (!unsigned_integer(text, length)) {
    return 0;
  }
  for (size_t i = 0; i < length; i++) {
    const size_t digit = (size_t)(text[i] - '0');
    n = n > (SIZE_MAX - digit) / 10u ? SIZE_MAX : n * 10u + digit;
  }
  return n;
}

/** The `display` MathML Core's user-agent sheet gives an element that is no child of `maction` or `semantics`. */
static const char * own_display(mx * m, GMARK_CSS_Element_Handle e) {
  char name[NAME_MAX_BYTES];
  if (mathml_name(m, e, name)) {
    if (!strcmp(name, "mtable")) {
      return "inline-table";
    }
    if (!strcmp(name, "mtr")) {
      return "table-row";
    }
    if (!strcmp(name, "mtd")) {
      return "table-cell";
    }
    if (!strcmp(name, "math")) {
      attr a = get(m, e, "display");
      const bool block = a.data && eq(a.data, a.length, "block");
      done(m, &a);
      return block ? "block math" : "inline math";
    }
  }
  return "block math";   /* (computes to `block` on an element of another namespace) */
}

/** MathML 4 has a renderer of `maction` show the selected sub-expression, the child whose number, from 1, `selection` has. Core's user-agent sheet shows the first child and hides the others, so two
 *  children need a word: the first, when another is selected, and the selected one. A value that is no positive integer or is beyond the last child is an error, for which MathML 4 would have an error
 *  message shown and gives none; here Core's first child stays. A child that is not the first asks for its own place alone and the first for the number of them, so that a `maction` of many children costs what they are. */
static void action_selection(mx * m, GMARK_CSS_Element_Handle e) {
  GMARK_CSS_Element_Result er;
  GMARK_CSS_Element_Handle parent = NULL, before = NULL;
  char name[NAME_MAX_BYTES];
  GMARK_CSS_Status st = gmark_css_element_get_parent(m->iface, e, &parent, &er);
  if (st != GMARK_CSS_OK) {
    mx_fail(m, st, er.callback ? er.callback : "parent");
  }
  if (!parent || !mathml_name(m, parent, name) || strcmp(name, "maction")) {
    return;
  }
  attr a = get(m, parent, "selection");
  const size_t selected = a.data ? positive_integer(a.data, a.length) : 0;
  done(m, &a);
  if (m->status != GMARK_CSS_OK || selected < 2) {
    return;
  }
  st = gmark_css_element_get_previous_sibling(m->iface, e, &before, &er);
  if (st != GMARK_CSS_OK) {
    mx_fail(m, st, er.callback ? er.callback : "previous_sibling");
    return;
  }
  size_t n = 0;
  st = before ? gmark_css_element_get_sibling_index(m->iface, e, &n, &er) : gmark_css_element_get_sibling_count(m->iface, e, &n, &er);
  if (st != GMARK_CSS_OK) {
    mx_fail(m, st, er.callback ? er.callback : before ? "sibling_index" : "sibling_count");
    return;
  }
  if (before ? n == selected : n >= selected) {
    const char * display = before ? own_display(m, e) : "none";
    give(m, "display", display, strlen(display), "selection", false);
  }
}

/* ---- the carries of elementary math (MathML 4) -------------------------------------------------------------------------- */

/** A "number" of MathML 4 with no `-` before it: "an optional prefix of '-', followed by an unsigned number", which is digits with at most one `.` among them, not alone. */
static bool unsigned_number(const char * text, size_t length) {
  size_t digits = 0, points = 0;
  for (size_t i = 0; i < length; i++) {
    digits += text[i] >= '0' && text[i] <= '9';
    points += text[i] == '.';
  }
  return digits && points < 2 && digits + points == length;
}

/** "The mscarries element sets displaystyle to false, and increments scriptlevel by 1", and "the default value, inside mscarries, should be 0.6" of the factor its size changes by, which its own
 *  `scriptsizemultiplier` has otherwise. (One inherited from an ancestor is not read: Core has no such attribute, and nothing else here does.) */
static void carries(mx * m, GMARK_CSS_Element_Handle e) {
  char name[NAME_MAX_BYTES];
  if (!mathml_name(m, e, name) || strcmp(name, "mscarries")) {
    return;
  }
  give(m, "math-style", "compact", 7, "displaystyle", false);
  give(m, "math-depth", "add(1)", 6, "scriptlevel", false);
  attr a = get(m, e, "scriptsizemultiplier");
  if (a.data && unsigned_number(a.data, a.length)) {
    char * text = gmark_allocator_malloc(&m->alloc, a.length + 16);
    if (!text) {
      mx_fail(m, GMARK_CSS_E_OOM, NULL);
    }
    else {
      memcpy(text, "calc(100% * 0", 13); /* (a CSS number begins with a digit or has one after its point: `2.` has none) */
      memcpy(text + 13, a.data, a.length);
      size_t n = 13 + a.length;
      if (text[n - 1] == '.') {
        text[n++] = '0';
      }
      text[n++] = ')';
      give(m, "font-size", text, n, "scriptsizemultiplier", false);
      gmark_allocator_free(&m->alloc, text);
    }
  }
  else {
    give(m, "font-size", "60%", 3, "scriptsizemultiplier", false);
  }
  done(m, &a);
}

GMARK_CSS_Status css_mathml_extension_element(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, unsigned extensions, const GMARK_Allocator * allocator,
    css_html_hint_sink sink, void * user, const char ** callback) {
  mx m = {iface, NULL, *allocator, sink, user, NULL, GMARK_CSS_OK};
  if (extensions & GMARK_CSS_STYLE_MATHML_ACTION_SELECTION) {
    action_selection(&m, element);
  }
  if (extensions & GMARK_CSS_STYLE_MATHML_CARRIES) {
    carries(&m, element);
  }
  if (callback) {
    *callback = m.callback;
  }
  return m.status;
}

GMARK_CSS_Status css_mathml_hints_element(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, const GMARK_CSS_Registry * registry, const GMARK_Allocator * allocator,
    css_html_hint_sink sink, void * user, const char ** callback) {
  mx m = {iface, registry, *allocator, sink, user, NULL, GMARK_CSS_OK};
  char name[NAME_MAX_BYTES];
  if (mathml_name(&m, element, name)) {
    global_attributes(&m, element);
    if (!strcmp(name, "mi")) {
      /* "The mathvariant attribute, if present, must be an ASCII case-insensitive match of normal. In that case, the user agent is expected to treat the attribute as a presentational
         hint setting the element's text-transform property to none. Otherwise it has no effects." */
      attr a = get(&m, element, "mathvariant");
      if (a.data && eq(a.data, a.length, "normal")) {
        give(&m, "text-transform", "none", 4, "mathvariant", false);
      }
      done(&m, &a);
    }
    else if (!strcmp(name, "mspace")) {
      width_hint(&m, element);
      mspace_height(&m, element);
    }
    else if (!strcmp(name, "mpadded")) {
      width_hint(&m, element);
    }
  }
  if (callback) {
    *callback = m.callback;
  }
  return m.status;
}
