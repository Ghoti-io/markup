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
 * Specified-value serialization: a typed value written as CSSOM writes it.
 *
 * The walk has an explicit stack (a list in a function in a list is a frame
 * each), numbers are laid out by the CSSOM number idiom the syntax serializer
 * uses (css_cssom_number()), identifiers and strings go through the public
 * serializers of css_serialize.h, and the bytes are counted against the output
 * limit on their way to the caller's sink.
 *
 * Reference: CSSOM, "serialize a CSS component value" (numbers, dimensions,
 * percentages, strings, identifiers, urls) and the separators of "serialize a
 * list": a space, `, ` and ` / `.
 */

#include <ghoti.io/markup/macros.h>

#include <string.h>

#include "css_internal.h"
#include "css_value_internal.h"
#include "css_color_internal.h"
#include "css_math_internal.h"
#include "css_shorthand_internal.h"

typedef struct {
  const GMARK_Tree_Sink * sink;
  size_t max;
  size_t written;
  GMARK_CSS_Status status;
  GMARK_Allocator alloc;
  GMARK_Tree_Sink inner; ///< The sink handed to the identifier and string serializers: it counts.
  bool in_param;           ///< Inside the arguments of a param() (Link Parameters 1): its colon attaches to the name before it, as a comma does.
  size_t param_nest;       ///< The functions open inside that param(), the colon of which is not its own.
  size_t easing_nest;      ///< The functions open from an easing function on: its numbers are written with css_cssom_number_small().
} vwriter;

static GMARK_Tree_Status counting_write(void * user, const char * bytes, size_t len) {
  vwriter * w = user;
  if (w->status != GMARK_CSS_OK) {
    return GMARK_TREE_E_WRITE;
  }
  if (len > w->max - w->written) {
    w->status = GMARK_CSS_E_LIMIT_OUTPUT;
    return GMARK_TREE_E_WRITE;
  }
  if (len && w->sink->write(w->sink->user, bytes, len) != GMARK_TREE_OK) {
    w->status = GMARK_CSS_E_WRITE;
    return GMARK_TREE_E_WRITE;
  }
  w->written += len;
  return GMARK_TREE_OK;
}

static void put(vwriter * w, const char * s, size_t n) {
  if (n && !s) {
    if (w->status == GMARK_CSS_OK) {
      w->status = GMARK_CSS_E_INVALID;
    }
    return;
  }
  (void)counting_write(w, s, n);
}

static void puts_(vwriter * w, const char * s) {
  put(w, s, strlen(s));
}

/* The identifier and string serializers fail for their own reasons as well as the sink's (a text that is NULL with a
   length): what they say is the status, unless the sink already said why. */
static void take_status(vwriter * w, GMARK_CSS_Status st) {
  if (st != GMARK_CSS_OK && w->status == GMARK_CSS_OK) {
    w->status = st;
  }
}

static void put_ident(vwriter * w, const GMARK_CSS_String * s) {
  if (w->status == GMARK_CSS_OK && s->length) {
    take_status(w, gmark_css_serialize_identifier(s->data, s->length, &w->inner));
  }
}

/// A keyword written in lower case. Keywords are ASCII case-insensitive (Values 4, 2.1), the drafts that spell one in camel case (`linearRGB`, `crispEdges`, `visiblePainted`) do
/// not say that it is written so, and Chromium 156 and Firefox 158 both write `linearrgb`, `crispedges` and `visiblepainted`: the text is the spelling of the declaration's keyword
/// with its upper-case letters turned to lower case.
static void put_keyword(vwriter * w, const GMARK_CSS_String * s) {
  char small[64];
  if (s->data && s->length && s->length < sizeof small) {
    bool upper = false;
    for (size_t i = 0; i < s->length; i++) {
      const char c = s->data[i];
      small[i] = c >= 'A' && c <= 'Z' ? (char)(c + ('a' - 'A')) : c;
      upper = upper || (c >= 'A' && c <= 'Z');
    }
    if (upper) {
      if (w->status == GMARK_CSS_OK) {
        take_status(w, gmark_css_serialize_identifier(small, s->length, &w->inner));
      }
      return;
    }
  }
  put_ident(w, s);
}

static void put_string(vwriter * w, const GMARK_CSS_String * s) {
  if (w->status == GMARK_CSS_OK) {
    take_status(w, gmark_css_serialize_string(s->data, s->length, &w->inner));
  }
}

static void put_number(vwriter * w, double v, bool integer) {
  char b[330];
  put(w, b, w->easing_nest && !integer ? css_cssom_number_small(v, b) : css_cssom_number(v, integer, b));
}

/// The number of `v`, which has another form below 1e-9 where the page wrote it than where a calculation gave it.
static void put_quantity(vwriter * w, const GMARK_CSS_Value * v, double number) {
  char b[330];
  if (w->easing_nest || !(v->flags & GMARK_CSS_VFLAG_WRITTEN_SMALL)) {
    put_number(w, number, false);
    return;
  }
  put(w, b, css_cssom_number_written(number, b));
}

static void put_hex(vwriter * w, uint32_t v) {
  static const char hex[] = "0123456789ABCDEF";
  char d[8], b[8];
  size_t k = 0, n = 0;
  do {
    d[k++] = hex[v & 0xF];
    v >>= 4;
  } while (v);
  while (k) {
    b[n++] = d[--k];
  }
  put(w, b, n);
}

typedef struct {
  const GMARK_CSS_Value * v;
  size_t i;
} vframe;

/// Whether a child of a list is the literal comma token (which attaches to the item before it).
static bool is_comma_token(const GMARK_CSS_Value * c) {
  return c->kind == GMARK_CSS_VAL_TOKEN && c->text.length == 1 && c->text.data[0] == ',';
}

/// Whether the first thing written for `c` is the literal comma (so that it attaches to what precedes).
static bool begins_with_comma(const GMARK_CSS_Value * c) {
  while (c->kind == GMARK_CSS_VAL_LIST && c->separator == GMARK_CSS_SEP_SPACE && c->child_count > 0) {
    c = &c->children[0];
  }
  return is_comma_token(c);
}

static bool is_colon_token(const GMARK_CSS_Value * c) {
  return c->kind == GMARK_CSS_VAL_TOKEN && c->text.length == 1 && c->text.data[0] == ':';
}

/// Whether the first thing written for `c` is the literal colon of a param() (see vwriter::in_param).
static bool begins_with_colon(const vwriter * w, const GMARK_CSS_Value * c) {
  if (!w->in_param || w->param_nest) {
    return false;
  }
  while (c->kind == GMARK_CSS_VAL_LIST && c->separator == GMARK_CSS_SEP_SPACE && c->child_count > 0) {
    c = &c->children[0];
  }
  return is_colon_token(c);
}

static bool is_easing_function(const GMARK_CSS_Value * v) {
  return css_ascii_ieq(&v->text, "cubic-bezier") || css_ascii_ieq(&v->text, "linear");
}

static bool is_param_function(const GMARK_CSS_Value * v) {
  return v->kind == GMARK_CSS_VAL_FUNCTION && !v->math && css_ascii_ieq(&v->text, "param");
}

/// The calculation or the color of a value written again with every digit of its numbers: the text the value keeps has those that are shown.
static void put_exact(vwriter * w, const GMARK_CSS_Value * v) {
  char * text = NULL;
  size_t length = 0;
  const GMARK_CSS_Status st = !v->math ? css_color_serialize_to(v->color, &w->alloc, w->max, &text, &length)
                              : (v->flags & GMARK_CSS_VFLAG_MATH_BARE) ? css_math_serialize_bare_to(v->math, &w->alloc, w->max, &text, &length)
                                                                      : css_math_serialize_to(v->math, &w->alloc, w->max, &text, &length);
  take_status(w, st);
  if (st == GMARK_CSS_OK) {
    put(w, text, length);
    gmark_allocator_free(&w->alloc, text);
  }
}

/// What is written for `v` before its children; false if it has none to write after.
static bool open_value(vwriter * w, const GMARK_CSS_Value * v) {
  switch (v->kind) {
  case GMARK_CSS_VAL_KEYWORD:
    if (v->flags & GMARK_CSS_VFLAG_IDENT) {
      put_ident(w, &v->text);
    }
    else {
      put_keyword(w, &v->text);
    }
    return false;
  case GMARK_CSS_VAL_CUSTOM_IDENT: case GMARK_CSS_VAL_DASHED_IDENT:
    put_ident(w, &v->text);
    return false;
  case GMARK_CSS_VAL_STRING:
    put_string(w, &v->text);
    return false;
  case GMARK_CSS_VAL_URL:
    puts_(w, (v->flags & GMARK_CSS_VFLAG_SRC) ? "src(" : "url(");
    put_string(w, &v->text);
    return true;
  case GMARK_CSS_VAL_NUMBER:
    put_quantity(w, v, v->number);
    return false;
  case GMARK_CSS_VAL_INTEGER:
    put_number(w, v->number, true);
    return false;
  case GMARK_CSS_VAL_PERCENTAGE:
    put_quantity(w, v, v->number);
    puts_(w, "%");
    return false;
  case GMARK_CSS_VAL_DIMENSION: {
    put_quantity(w, v, v->number);
    const char * name = gmark_css_unit_name(v->unit);
    if (name) {
      puts_(w, name);
    }
    else {
      put_ident(w, &v->text);
    }
    return false;
  }
  case GMARK_CSS_VAL_RATIO:
    /* "<ratio> is always serialized with both components" (Values 4); a component that is a math function is a child */
    if (v->child_count == 2) {
      return true; /* the walk writes the two, with " / " between (see put_separator) */
    }
    put_quantity(w, v, v->number);
    puts_(w, " / ");
    put_quantity(w, v, v->number2);
    return false;
  case GMARK_CSS_VAL_ZERO:
    puts_(w, "0");
    return false;
  case GMARK_CSS_VAL_UNICODE_RANGE:
    puts_(w, "U+");
    put_hex(w, v->range_start);
    if (v->range_end != v->range_start) {
      puts_(w, "-");
      put_hex(w, v->range_end);
    }
    return false;
  case GMARK_CSS_VAL_PENDING: case GMARK_CSS_VAL_UNPARSED: case GMARK_CSS_VAL_TOKEN:
    put(w, v->text.data, v->text.length);
    return false;
  case GMARK_CSS_VAL_FUNCTION:
    if (v->math) {
      /* a math function is written as its specified value is (the simplified calculation): that text is kept, with the numbers that are shown */
      if (css_exact_numbers_active()) {
        put_exact(w, v);
      }
      else {
        put(w, v->text.data, v->text.length);
      }
      return false;
    }
    if (is_param_function(v)) {
      w->in_param = true;
      w->param_nest = 0;
    }
    else if (w->in_param) {
      w->param_nest++;
    }
    if (w->easing_nest || is_easing_function(v)) {
      w->easing_nest++;
    }
    put_ident(w, &v->text);
    puts_(w, "(");
    return true;
  case GMARK_CSS_VAL_COLOR:
    if (v->color && css_exact_numbers_active()) {
      put_exact(w, v);
    }
    else {
      put(w, v->text.data, v->text.length);
    }
    return false;
  case GMARK_CSS_VAL_BLOCK:
    put(w, v->text.data, v->text.length);
    return true;
  case GMARK_CSS_VAL_LIST:
    return true;
  default:
    w->status = GMARK_CSS_E_INVALID;
    return false;
  }
}

/// Whether `v` is the one-character delimiter `ch` (a literal of a grammar or a delim token).
static bool is_delim_char(const GMARK_CSS_Value * v, char ch) {
  return v && v->kind == GMARK_CSS_VAL_TOKEN && v->text.length == 1 && v->text.data && v->text.data[0] == ch;
}

static bool is_zero_length(const GMARK_CSS_Value * v) {
  return !(v->flags & GMARK_CSS_VFLAG_MATH) && (v->kind == GMARK_CSS_VAL_ZERO || (v->kind == GMARK_CSS_VAL_DIMENSION && v->number == 0.0));
}

void css_value_mark_omittable_zero(GMARK_CSS_Value * v) {
  if (is_zero_length(v)) {
    v->flags |= GMARK_CSS_VFLAG_OMITTABLE;
  }
}

/// Whether the list leaves `v` out (GMARK_CSS_VFLAG_OMITTABLE): only while it is the zero length it was marked for, whatever a later pass made of the number under the same flags.
static bool is_omitted(const GMARK_CSS_Value * v) {
  return (v->flags & GMARK_CSS_VFLAG_OMITTABLE) && is_zero_length(v);
}

bool css_value_omits_an_item(const GMARK_CSS_Value * root) {
  return root && root->kind == GMARK_CSS_VAL_LIST && root->child_count > 1 && is_omitted(&root->children[root->child_count - 1]);
}

static void close_value(vwriter * w, const GMARK_CSS_Value * v) {
  switch (v->kind) {
  case GMARK_CSS_VAL_FUNCTION:
    if (v->math) {
      break;
    }
    /* a comma with nothing after it (`var(--a, )` written as an empty second argument) is followed by the space every comma is: CSSOM writes the arguments separated by ", "; so is the colon of
       a param() that nothing follows (`param(--a: )`, "explicitly gives the link parameter an empty value") */
    const GMARK_CSS_Value * last = v;
    while (last->child_count > 0 && (last == v || last->kind == GMARK_CSS_VAL_LIST)) {
      last = &last->children[last->child_count - 1];
    }
    if (is_delim_char(last, ',') || (is_param_function(v) && is_colon_token(last))) {
      puts_(w, " ");
    }
    if (is_param_function(v)) {
      w->in_param = false;
    }
    else if (w->in_param && w->param_nest) {
      w->param_nest--;
    }
    if (w->easing_nest) {
      w->easing_nest--;
    }
    puts_(w, ")");
    break;
  case GMARK_CSS_VAL_URL:
    puts_(w, ")");
    break;
  case GMARK_CSS_VAL_BLOCK:
    puts_(w, v->text.length && v->text.data[0] == '{' ? "}" : v->text.length && v->text.data[0] == '[' ? "]" : ")");
    break;
  default:
    break;
  }
}

static void put_separator(vwriter * w, const GMARK_CSS_Value * parent, const GMARK_CSS_Value * prev, const GMARK_CSS_Value * child) {
  if (parent->kind == GMARK_CSS_VAL_RATIO) {
    puts_(w, " / ");
    return;
  }
  if (parent->kind == GMARK_CSS_VAL_LIST) {
    switch (parent->separator) {
    case GMARK_CSS_SEP_COMMA: puts_(w, ", "); return;
    case GMARK_CSS_SEP_SLASH: puts_(w, " / "); return;
    default: break;
    }
    if (begins_with_comma(child) || begins_with_colon(w, child)) {
      return;
    }
    /* a type name is written `<color>` (CSS Values and Units 5, <css-type>: "<syntax-single-component> = '<' <syntax-type-name> '>'"): no white space inside the brackets */
    if (prev && (is_delim_char(prev, '<') || (is_delim_char(child, '>') && prev->kind == GMARK_CSS_VAL_KEYWORD))) {
      return;
    }
  }
  puts_(w, " ");
}

static GMARK_CSS_Status serialize_value(const GMARK_CSS_Value * value, const GMARK_CSS_Serialize_Options * options,
    const GMARK_Tree_Sink * sink) {
  if (!value || !sink || !sink->write) {
    return GMARK_CSS_E_INVALID;
  }
  vwriter w;
  memset(&w, 0, sizeof w);
  w.sink = sink;
  w.max = (options && options->max_output_bytes) ? options->max_output_bytes : ((size_t)256 * 1024 * 1024);
  w.alloc = *((options && options->allocator) ? options->allocator : gmark_allocator_default());
  w.inner.write = counting_write;
  w.inner.user = &w;
  vframe * stack = NULL;
  size_t len = 0, cap = 0;
  GMARK_CSS_Status oom = GMARK_CSS_OK;
  if (open_value(&w, value) && value->child_count) {
    cap = 16;
    stack = gmark_allocator_malloc(&w.alloc, cap * sizeof *stack);
    if (!stack) {
      oom = GMARK_CSS_E_OOM;
    }
    else {
      stack[len++] = (vframe){value, 0};
    }
  }
  else if (value->child_count == 0) {
    close_value(&w, value);
  }
  while (len > 0 && w.status == GMARK_CSS_OK && oom == GMARK_CSS_OK) {
    vframe * f = &stack[len - 1];
    if (f->i >= f->v->child_count) {
      close_value(&w, f->v);
      len--;
      continue;
    }
    const GMARK_CSS_Value * c = &f->v->children[f->i];
    if (f->i > 0 && f->v->kind == GMARK_CSS_VAL_LIST && is_omitted(c)) {
      f->i++;
      continue;
    }
    if (f->i > 0 || f->v->kind == GMARK_CSS_VAL_URL) { /* (a ratio's first child has none) */
      put_separator(&w, f->v, f->i > 0 ? &f->v->children[f->i - 1] : NULL, c);
    }
    f->i++;
    if (open_value(&w, c)) {
      if (c->child_count == 0) {
        close_value(&w, c);
        continue;
      }
      if (len == cap) {
        if (cap > SIZE_MAX / 2 / sizeof *stack) {
          oom = GMARK_CSS_E_OOM;
          break;
        }
        vframe * grown = gmark_allocator_realloc(&w.alloc, stack, cap * 2 * sizeof *stack);
        if (!grown) {
          oom = GMARK_CSS_E_OOM;
          break;
        }
        stack = grown;
        cap *= 2;
      }
      stack[len++] = (vframe){c, 0};
    }
  }
  gmark_allocator_free(&w.alloc, stack);
  if (oom != GMARK_CSS_OK) {
    return oom;
  }
  return w.status;
}

GMARK_CSS_Status gmark_css_serialize_value(const GMARK_CSS_Value * value, const GMARK_CSS_Serialize_Options * options,
    const GMARK_Tree_Sink * sink) {
  if (!options || options->numbers != GMARK_CSS_NUMBERS_EXACT) {
    return serialize_value(value, options, sink);
  }
  css_exact_numbers_enter();
  const GMARK_CSS_Status st = serialize_value(value, options, sink);
  css_exact_numbers_leave();
  return st;
}

typedef struct {
  GMARK_Allocator alloc;
  char * data;
  size_t len, cap;
} vmembuf;

static GMARK_Tree_Status vmembuf_write(void * user, const char * bytes, size_t n) {
  vmembuf * b = user;
  if (n > SIZE_MAX - b->len - 1) {
    return GMARK_TREE_E_OOM;
  }
  if (b->len + n + 1 > b->cap) {
    size_t cap = b->cap ? b->cap : 64;
    while (cap < b->len + n + 1) {
      if (cap > SIZE_MAX / 2) {
        return GMARK_TREE_E_OOM;
      }
      cap *= 2;
    }
    char * grown = gmark_allocator_realloc(&b->alloc, b->data, cap);
    if (!grown) {
      return GMARK_TREE_E_OOM;
    }
    b->data = grown;
    b->cap = cap;
  }
  memcpy(b->data + b->len, bytes, n);
  b->len += n;
  return GMARK_TREE_OK;
}

GMARK_CSS_Status gmark_css_serialize_value_buffer(const GMARK_CSS_Value * value,
    const GMARK_CSS_Serialize_Options * options, char ** out, size_t * out_length) {
  if (!out || !out_length) {
    return GMARK_CSS_E_INVALID;
  }
  vmembuf b;
  memset(&b, 0, sizeof b);
  b.alloc = *((options && options->allocator) ? options->allocator : gmark_allocator_default());
  GMARK_Tree_Sink sink = {vmembuf_write, &b};
  GMARK_CSS_Status st = gmark_css_serialize_value(value, options, &sink);
  if (st == GMARK_CSS_E_WRITE) {
    st = GMARK_CSS_E_OOM;
  }
  if (st == GMARK_CSS_OK && !b.data) {
    b.data = gmark_allocator_malloc(&b.alloc, 1);
    if (!b.data) {
      st = GMARK_CSS_E_OOM;
    }
  }
  if (st != GMARK_CSS_OK) {
    gmark_allocator_free(&b.alloc, b.data);
    return st;
  }
  b.data[b.len] = '\0';
  *out = b.data;
  *out_length = b.len;
  return GMARK_CSS_OK;
}
