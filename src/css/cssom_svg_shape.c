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
 * The SVG shape a url() refers to and its equivalent path (css_svg_shape.h).
 *
 * SVG 2, "Basic Shapes", gives each basic shape as moves, lines and arcs; those are written here with absolute commands and clockwise arcs. Three places where the pages do not agree with
 * themselves, and what is done (both as Chromium 156 and Firefox 158 do):
 * - the construction of a circle and an ellipse says the sweep flag is zero and the direction clockwise; a clockwise arc has the sweep flag one, and is what is written;
 * - "rect" says a percentage of `rx` is of the rectangle's width and of `ry` of its height, and "Geometry properties" says percentages are of the viewport: they are of the viewport;
 * - an odd number of coordinates of `points` drops the last one, and any other fault makes the attribute's value its initial one, no points.
 */

#include <float.h>
#include <stdint.h>
#include <string.h>

#include <ghoti.io/math/basic.h>
#include <ghoti.io/math/elementary.h>
#include <ghoti.io/markup/css/css_computed.h>
#include <ghoti.io/markup/css/css_cssom_computed.h>
#include <ghoti.io/markup/css/css_property.h>
#include <ghoti.io/markup/css/css_svg_shape.h>

#include "css_compute_internal.h"
#include "css_internal.h"
#include "cssom_computed_internal.h"

#define SVG_NS "http://www.w3.org/2000/svg"

/// The longest spelling css_cssom_number() writes, with its NUL.
#define NUMBER_MAX 330

typedef struct {
  css_core * core;
  const GMARK_CSS_Element_Interface * iface;
  GMARK_CSS_Element_Handle element; ///< The shape.
  GMARK_CSS_Computed_Style * style;  ///< Its computed style, or NULL.
  double width, height;              ///< The viewport percentages are of.
  char * d;                          ///< The path so far.
  size_t n, cap;
  GMARK_CSS_Status status;           ///< The first failure: everything after it does nothing.
} shape_ctx;

/* ---- the text ------------------------------------------------------------------------------------------------- */

static void put(shape_ctx * c, const char * text, size_t length) {
  if (c->status != GMARK_CSS_OK) {
    return;
  }
  if (length >= c->cap - c->n) {
    size_t cap = c->cap ? c->cap : 64;
    while (length >= cap - c->n) {
      if (cap > SIZE_MAX / 2) {
        c->status = GMARK_CSS_E_OOM;
        return;
      }
      cap *= 2;
    }
    char * grown = gmark_allocator_realloc(&c->core->alloc, c->d, cap);
    if (!grown) {
      c->status = GMARK_CSS_E_OOM;
      return;
    }
    c->d = grown;
    c->cap = cap;
  }
  memcpy(c->d + c->n, text, length);
  c->n += length;
  c->d[c->n] = '\0';
}

static void put_text(shape_ctx * c, const char * text) {
  put(c, text, strlen(text));
}

/// A coordinate: a float's range, as a browser's geometry has, so that a sum of two large lengths is still a number.
static void put_number(shape_ctx * c, double v) {
  if (!(v >= -(double)FLT_MAX)) {
    v = v < 0 ? -(double)FLT_MAX : 0;
  }
  else if (v > (double)FLT_MAX) {
    v = (double)FLT_MAX;
  }
  char text[NUMBER_MAX];
  const size_t length = css_cssom_number(v, false, text);
  put(c, " ", 1);
  put(c, text, length);
}

/// `command x y`.
static void put_point(shape_ctx * c, const char * command, double x, double y) {
  put_text(c, command);
  put_number(c, x);
  put_number(c, y);
}

/// A clockwise quarter of an ellipse of radii rx, ry, to (x, y).
static void put_arc(shape_ctx * c, double rx, double ry, double x, double y) {
  put_text(c, " A");
  put_number(c, rx);
  put_number(c, ry);
  put_text(c, " 0 0 1");
  put_number(c, x);
  put_number(c, y);
}

/* ---- lengths -------------------------------------------------------------------------------------------------- */

/// A computed length or percentage of `basis`, in px. false, and `*out` 0, for `auto` or no value.
static bool resolve(shape_ctx * c, const GMARK_CSS_Value * v, double basis, double * out) {
  *out = 0;
  if (!v || c->status != GMARK_CSS_OK) {
    return false;
  }
  if (v->kind == GMARK_CSS_VAL_DIMENSION) {
    return gmark_css_unit_to_canonical(v->unit, v->number, out);
  }
  if (v->kind == GMARK_CSS_VAL_PERCENTAGE) {
    return gmark_css_percentage_resolve(v, basis, out);
  }
  if (v->kind == GMARK_CSS_VAL_NUMBER || v->kind == GMARK_CSS_VAL_INTEGER || v->kind == GMARK_CSS_VAL_ZERO) {
    *out = v->number;
    return true;
  }
  if (v->kind == GMARK_CSS_VAL_FUNCTION && v->math) {
    GMARK_CSS_Math_Env env;
    memset(&env, 0, sizeof env);
    env.has_percent_basis = true;
    env.percent_basis = basis;
    bool resolved = false;
    double value = 0;
    const GMARK_CSS_Status st = gmark_css_math_resolve(v->math, &env, NULL, &value, &resolved);
    if (st == GMARK_CSS_E_OOM) {
      c->status = st;
      return false;
    }
    if (st != GMARK_CSS_OK || !resolved) {
      return false;
    }
    *out = gmark_css_math_clamp(value, v->range_lo, v->range_hi);
    return true;
  }
  return false;
}

static const GMARK_CSS_Value * computed(const shape_ctx * c, const char * name) {
  const GMARK_CSS_Property_Id id = gmark_css_registry_find_property(c->core->registry, name, strlen(name));
  return id ? gmark_css_computed_root(c->style, id) : NULL;
}

/// A geometry property of the shape, a percentage of `basis`; false for `auto`.
static bool geometry(shape_ctx * c, const char * name, double basis, double * out) {
  return resolve(c, computed(c, name), basis, out);
}

/// The diagonal a percentage of `r` is of (SVG 2, "Units": the diagonal over the square root of two).
static double diagonal(const shape_ctx * c) {
  return gmath_hypot(c->width, c->height) / gmath_sqrt(2.0);
}

static bool attribute(shape_ctx * c, const char * name, GMARK_CSS_String * out) {
  out->data = NULL;
  out->length = 0;
  if (c->status != GMARK_CSS_OK) {
    return false;
  }
  const GMARK_CSS_String key = {name, strlen(name)};
  bool found = false;
  const GMARK_CSS_Status st = gmark_css_element_get_attribute(c->iface, c->element, NULL, &key, out, &found, NULL);
  if (st != GMARK_CSS_OK) {
    c->status = st;
    return false;
  }
  return found && out->data;
}

/// A coordinate that is an attribute and not a property (`x1`): read as the value of `property` (`x` or `y`) is, numbers being px, and computed against the shape's style, so that its units are
/// those of a geometry property. Initial (0) when the attribute is absent or is not a length.
static double coordinate(shape_ctx * c, const char * name, const char * property, double basis) {
  GMARK_CSS_String text;
  double px = 0;
  if (!attribute(c, name, &text)) {
    return 0;
  }
  const GMARK_CSS_Property_Id id = gmark_css_registry_find_property(c->core->registry, property, strlen(property));
  GMARK_CSS_Property_Options options;
  memset(&options, 0, sizeof options);
  options.unitless_lengths = true;
  GMARK_CSS_Property_Value parsed;
  memset(&parsed, 0, sizeof parsed);
  GMARK_CSS_Status st = gmark_css_parse_property_text(c->core->registry, property, strlen(property), text.data, text.length, &options, &parsed);
  const GMARK_CSS_Value * root = st == GMARK_CSS_OK && parsed.outcome == GMARK_CSS_PROP_RESULT_VALID && parsed.set ? gmark_css_value_set_root(parsed.set) : NULL;
  /* a length or a percentage, written as such: not a CSS-wide keyword and not a var(), which an attribute that is no presentation attribute does not have */
  if (root && (root->kind == GMARK_CSS_VAL_DIMENSION || root->kind == GMARK_CSS_VAL_PERCENTAGE || root->kind == GMARK_CSS_VAL_NUMBER || root->kind == GMARK_CSS_VAL_INTEGER ||
                  root->kind == GMARK_CSS_VAL_ZERO || (root->kind == GMARK_CSS_VAL_FUNCTION && root->math))) {
    GMARK_CSS_Value_Set * made = NULL;
    GMARK_CSS_Compute_Result result;
    memset(&result, 0, sizeof result);
    const css_cq_resolver * const was = css_computed_cq_begin(c->core);
    st = css_computed_value_of(c->style, c->element, false, id, parsed.set, &made, &result);
    css_cq_resolver_set(was);
    if (st != GMARK_CSS_OK) {
      css_computed_note_failure(c->core, st, result.name, css_name_length(result.name, sizeof result.name), result.property);
    }
    else if (made) {
      (void)resolve(c, gmark_css_value_set_root(made), basis, &px);
    }
    gmark_css_value_set_free(made);
  }
  gmark_css_property_value_free(&parsed);
  if (st != GMARK_CSS_OK && c->status == GMARK_CSS_OK) {
    c->status = st;
  }
  return px;
}

/* ---- the shapes ----------------------------------------------------------------------------------------------- */

static void path_shape(shape_ctx * c) {
  const GMARK_CSS_Value * v = computed(c, "d");
  const GMARK_CSS_Value * text = NULL;
  if (v && v->kind == GMARK_CSS_VAL_STRING) {
    text = v; /* from the attribute */
  }
  else if (v) {
    for (size_t i = 0; i < v->child_count && !text; i++) {
      if (v->children[i].kind == GMARK_CSS_VAL_STRING) {
        text = &v->children[i]; /* path("...") */
      }
    }
  }
  if (text) {
    put(c, text->text.data, css_svg_path_prefix(text->text.data, text->text.length));
  }
}

static void rect_shape(shape_ctx * c) {
  double x, y, w, h, rx, ry;
  (void)geometry(c, "x", c->width, &x);
  (void)geometry(c, "y", c->height, &y);
  (void)geometry(c, "width", c->width, &w);
  (void)geometry(c, "height", c->height, &h);
  const bool has_rx = geometry(c, "rx", c->width, &rx);
  const bool has_ry = geometry(c, "ry", c->height, &ry);
  w = w > 0 ? w : 0;
  h = h > 0 ? h : 0;
  if (!has_rx) {
    rx = has_ry ? ry : 0;
  }
  if (!has_ry) {
    ry = has_rx ? rx : 0;
  }
  rx = gmath_fmin(rx, w / 2);
  ry = gmath_fmin(ry, h / 2);
  const bool round = rx > 0 && ry > 0;
  if (!round) {
    rx = 0;
    ry = 0;
  }
  put_point(c, "M", x + rx, y);
  put_text(c, " H");
  put_number(c, x + w - rx);
  if (round) {
    put_arc(c, rx, ry, x + w, y + ry);
  }
  put_text(c, " V");
  put_number(c, y + h - ry);
  if (round) {
    put_arc(c, rx, ry, x + w - rx, y + h);
  }
  put_text(c, " H");
  put_number(c, x + rx);
  if (round) {
    put_arc(c, rx, ry, x, y + h - ry);
  }
  put_text(c, " V");
  put_number(c, y + ry);
  if (round) {
    put_arc(c, rx, ry, x + rx, y);
  }
  put_text(c, " Z");
}

static void ellipse_outline(shape_ctx * c, double cx, double cy, double rx, double ry) {
  put_point(c, "M", cx + rx, cy);
  put_arc(c, rx, ry, cx, cy + ry);
  put_arc(c, rx, ry, cx - rx, cy);
  put_arc(c, rx, ry, cx, cy - ry);
  put_arc(c, rx, ry, cx + rx, cy);
  put_text(c, " Z");
}

static void circle_shape(shape_ctx * c) {
  double cx, cy, r;
  (void)geometry(c, "cx", c->width, &cx);
  (void)geometry(c, "cy", c->height, &cy);
  (void)geometry(c, "r", diagonal(c), &r);
  r = r > 0 ? r : 0;
  ellipse_outline(c, cx, cy, r, r);
}

static void ellipse_shape(shape_ctx * c) {
  double cx, cy, rx, ry;
  (void)geometry(c, "cx", c->width, &cx);
  (void)geometry(c, "cy", c->height, &cy);
  const bool has_rx = geometry(c, "rx", c->width, &rx);
  const bool has_ry = geometry(c, "ry", c->height, &ry);
  if (!has_rx) {
    rx = has_ry ? ry : 0;
  }
  if (!has_ry) {
    ry = has_rx ? rx : 0;
  }
  ellipse_outline(c, cx, cy, rx > 0 ? rx : 0, ry > 0 ? ry : 0);
}

static void line_shape(shape_ctx * c) {
  const double x1 = coordinate(c, "x1", "x", c->width);
  const double y1 = coordinate(c, "y1", "y", c->height);
  const double x2 = coordinate(c, "x2", "x", c->width);
  const double y2 = coordinate(c, "y2", "y", c->height);
  put_point(c, "M", x1, y1);
  put_point(c, " L", x2, y2);
}

/// polyline and polygon: `points` is `[ <number>+ ]#`, numbers separated by white space, by one comma, or by nothing where one ends and the next begins.
static void poly_shape(shape_ctx * c, bool closed) {
  GMARK_CSS_String points;
  if (!attribute(c, "points", &points)) {
    return;
  }
  const char * const end = points.data + points.length;
  /* once to judge the whole value, which a fault anywhere in makes no points, and once to write the pairs */
  size_t count = 0;
  for (int pass = 0; pass < 2; pass++) {
    const char * p = points.data;
    double x = 0;
    size_t k = 0;
    while (p < end && css_svg_is_space(*p)) {
      p++;
    }
    while (p < end) {
      double v = 0;
      if (!css_svg_number(&p, end, &v)) {
        return;
      }
      if (pass == 1 && k < count) {
        if (k % 2 == 0) {
          x = v;
        }
        else {
          put_point(c, k == 1 ? "M" : " L", x, v);
        }
      }
      k++;
      if (css_svg_separator(&p, end) && p == end) {
        return; /* a comma with nothing after it */
      }
    }
    count = k - k % 2; /* "If an odd number of coordinates is provided ... drop the last, odd coordinate" */
  }
  if (closed && count) {
    put_text(c, " Z");
  }
}

/* ---- the reference -------------------------------------------------------------------------------------------- */

static int hex(char c) {
  return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/// The fragment of a url that is a fragment alone, percent-decoded into `out` (of at least `length` bytes); 0 when it is not one.
static size_t fragment(const char * url, size_t length, char * out) {
  size_t b = 0, e = length;
  while (b < e && (unsigned char)url[b] <= 0x20) {
    b++;
  }
  while (e > b && (unsigned char)url[e - 1] <= 0x20) {
    e--;
  }
  if (b == e || url[b] != '#') {
    return 0;
  }
  size_t n = 0;
  for (size_t i = b + 1; i < e; i++) {
    if (url[i] == '%' && i + 2 < e && hex(url[i + 1]) >= 0 && hex(url[i + 2]) >= 0) {
      out[n++] = (char)(hex(url[i + 1]) * 16 + hex(url[i + 2]));
      i += 2;
    }
    else {
      out[n++] = url[i];
    }
  }
  return n;
}

typedef GMARK_CSS_Status (*step_fn)(const GMARK_CSS_Element_Interface *, GMARK_CSS_Element_Handle, GMARK_CSS_Element_Handle *, GMARK_CSS_Element_Result *);

/// The first element in tree order, of the tree `from` is in, whose id is `id`; NULL when there is none.
static GMARK_CSS_Status element_by_id(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle from, const char * id, size_t length, GMARK_CSS_Element_Handle * out) {
  *out = NULL;
  GMARK_CSS_Element_Handle cur = from, next = NULL;
  /* to the first of the tree's roots: a shadow root's children have no parent and are each other's siblings */
  const step_fn back[2] = {gmark_css_element_get_parent, gmark_css_element_get_previous_sibling};
  for (int i = 0; i < 2; i++) {
    while (true) {
      const GMARK_CSS_Status st = back[i](iface, cur, &next, NULL);
      if (st != GMARK_CSS_OK) {
        return st;
      }
      if (!next) {
        break;
      }
      cur = next;
    }
  }
  while (cur) {
    GMARK_CSS_String has = {NULL, 0};
    bool found = false;
    GMARK_CSS_Status st = gmark_css_element_get_id(iface, cur, &has, &found, NULL);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    if (found && has.length == length && memcmp(has.data, id, length) == 0) {
      *out = cur;
      return GMARK_CSS_OK;
    }
    st = gmark_css_element_get_first_child(iface, cur, &next, NULL);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    while (!next && cur) {
      st = gmark_css_element_get_next_sibling(iface, cur, &next, NULL);
      if (st == GMARK_CSS_OK && !next) {
        st = gmark_css_element_get_parent(iface, cur, &cur, NULL);
      }
      if (st != GMARK_CSS_OK) {
        return st;
      }
    }
    cur = next;
  }
  return GMARK_CSS_OK;
}

typedef enum { SHAPE_NONE, SHAPE_PATH, SHAPE_RECT, SHAPE_CIRCLE, SHAPE_ELLIPSE, SHAPE_LINE, SHAPE_POLYLINE, SHAPE_POLYGON } shape_kind;

static GMARK_CSS_Status kind_of(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, shape_kind * out) {
  static const char * const names[] = {"path", "rect", "circle", "ellipse", "line", "polyline", "polygon"};
  *out = SHAPE_NONE;
  GMARK_CSS_String ns = {NULL, 0}, local = {NULL, 0};
  bool found = false;
  GMARK_CSS_Status st = gmark_css_element_get_namespace_uri(iface, element, &ns, &found, NULL);
  if (st != GMARK_CSS_OK || !found || ns.length != sizeof SVG_NS - 1 || memcmp(ns.data, SVG_NS, ns.length) != 0) {
    return st;
  }
  st = gmark_css_element_get_local_name(iface, element, &local, &found, NULL);
  if (st != GMARK_CSS_OK || !found) {
    return st;
  }
  for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
    if (local.length == strlen(names[i]) && memcmp(local.data, names[i], local.length) == 0) {
      *out = (shape_kind)(i + 1);
    }
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_document_svg_shape(GMARK_CSSOM_Document * document, const void * element, const char * url, size_t url_length, double viewport_width,
    double viewport_height, GMARK_CSS_SVG_Shape * out) {
  if (!document || !element || !out || (!url && url_length) || !(viewport_width >= 0 && viewport_width <= DBL_MAX) || !(viewport_height >= 0 && viewport_height <= DBL_MAX)) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  if (!core->config.element_interface) {
    return GMARK_CSS_E_UNSUPPORTED;
  }
  shape_ctx c;
  memset(&c, 0, sizeof c);
  c.core = core;
  c.iface = core->config.element_interface;
  c.width = viewport_width;
  c.height = viewport_height;
  GMARK_CSS_Element_Handle target = NULL;
  shape_kind kind = SHAPE_NONE;
  char * id = gmark_allocator_malloc(&core->alloc, url_length + 1);
  if (!id) {
    return GMARK_CSS_E_OOM;
  }
  const size_t id_length = url_length ? fragment(url, url_length, id) : 0;
  if (id_length) {
    c.status = element_by_id(c.iface, element, id, id_length, &target);
  }
  gmark_allocator_free(&core->alloc, id);
  if (c.status == GMARK_CSS_OK && target) {
    c.status = kind_of(c.iface, target, &kind);
  }
  if (c.status == GMARK_CSS_OK && kind != SHAPE_NONE) {
    c.element = target;
    c.status = gmark_cssom_document_computed_style(document, target, NULL, 0, &c.style);
  }
  /* no style: the element is not in the flat tree, and has no computed geometry */
  if (c.status == GMARK_CSS_OK && c.style) {
    switch (kind) {
    case SHAPE_PATH: path_shape(&c); break;
    case SHAPE_RECT: rect_shape(&c); break;
    case SHAPE_CIRCLE: circle_shape(&c); break;
    case SHAPE_ELLIPSE: ellipse_shape(&c); break;
    case SHAPE_LINE: line_shape(&c); break;
    case SHAPE_POLYLINE: poly_shape(&c, false); break;
    case SHAPE_POLYGON: poly_shape(&c, true); break;
    case SHAPE_NONE: break;
    }
  }
  gmark_css_computed_free(c.style);
  if (c.n == 0) {
    put_text(&c, "M 0 0"); /* Motion Path 1: "this behaves as path("m 0 0")" */
  }
  if (c.status != GMARK_CSS_OK) {
    gmark_allocator_free(&core->alloc, c.d);
    return c.status;
  }
  out->element = target;
  out->is_shape = kind != SHAPE_NONE;
  out->path = c.d;
  out->path_length = c.n;
  return GMARK_CSS_OK;
}
