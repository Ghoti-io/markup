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
 * Serializing a calculation (Values 4, 10.13, "serialize a math function" and
 * "serialize a calculation tree"), with an explicit stack: a tree as deep as the
 * limit allows is written without recursion.
 *
 * An operator node is written in parentheses; a function's arguments are
 * written without the outer ones (the draft strips them from the text of each
 * argument, which is the same as not writing them). The children of a sum or a
 * product are ordered as the draft says: the number, the percentage, the
 * dimensions by unit (ASCII case-insensitively), and the rest as they were.
 */

#include <float.h>
#include <string.h>

#include "css_math_internal.h"
#include "css_shorthand_internal.h"

typedef struct {
  GMARK_Allocator alloc;
  char * data;
  size_t len, cap, max;
  GMARK_CSS_Status status;
} obuf;

static bool put(obuf * b, const char * s, size_t n) {
  if (b->status != GMARK_CSS_OK) {
    return false;
  }
  if (n > b->max - b->len) {
    b->status = GMARK_CSS_E_LIMIT_OUTPUT;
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

static bool puts_(obuf * b, const char * s) {
  return put(b, s, strlen(s));
}

static bool is_finite_(double v) {
  return v == v && v <= DBL_MAX && v >= -DBL_MAX;
}

static const char * keyword_of(double v) {
  if (v != v) {
    return "NaN";
  }
  return v > 0 ? "infinity" : "-infinity";
}

static const char * canonical_unit_text(GMARK_CSS_Math_Category cat) {
  switch (cat) {
  case GMARK_CSS_MATH_CAT_PERCENTAGE: return "%";
  case GMARK_CSS_MATH_CAT_NUMBER: return NULL;
  default: return gmark_css_unit_name(css_math_category_unit(cat));
  }
}

static bool put_number(obuf * b, double v) {
  char t[340];
  const size_t n = css_cssom_number(v, false, t);
  return put(b, t, n);
}

/// One operand of an anchor function.
static bool put_operand(obuf * b, const mnode * n) {
  char * text = NULL;
  size_t len = 0;
  const GMARK_CSS_Status st = css_math_node_text(n, &b->alloc, b->max, &text, &len);
  if (st != GMARK_CSS_OK) {
    b->status = st;
    return false;
  }
  const bool ok = put(b, text, len);
  gmark_allocator_free(&b->alloc, text);
  return ok;
}

/// A leaf that is its text: a keyword, or a function that is not resolved. The text of an anchor function has the numbers that are shown, so an exact scope writes the function again from
/// its parts (as mk_anchor() does; a fallback that is an anchor function too is a C call, which the budget of the parser bounds).
static bool put_leaf_text(obuf * b, const mnode * n) {
  const GMARK_CSS_Anchor_Function * a = n->anchor;
  if (n->op != GMARK_CSS_MATH_UNRESOLVED || !a || !css_exact_numbers_active()) {
    return put(b, n->text.data, n->text.length);
  }
  bool ok = puts_(b, a->is_size ? "anchor-size(" : "anchor(") && put(b, a->name.data, a->name.length);
  bool any = a->name.length != 0;
  const char * word = css_math_anchor_word(a);
  if (a->side_calculation || word) {
    ok = ok && (!any || puts_(b, " ")) && (a->side_calculation ? put_operand(b, a->side_calculation) : puts_(b, word));
    any = true;
  }
  if (a->fallback) {
    ok = ok && (!any || puts_(b, ", ")) && put_operand(b, a->fallback);
  }
  return ok && puts_(b, ")");
}

/// A numeric leaf: `12px`, `5%`, `3`, or when it is infinite or NaN `infinity * 1px`.
static bool put_leaf(obuf * b, const mnode * n, bool paren) {
  if (!is_finite_(n->value)) {
    if (paren && !puts_(b, "(")) {
      return false;
    }
    if (!puts_(b, keyword_of(n->value))) {
      return false;
    }
    if (n->op == GMARK_CSS_MATH_PERCENT) {
      if (!puts_(b, " * 1%")) {
        return false;
      }
    }
    else if (n->op == GMARK_CSS_MATH_DIMENSION) {
      const char * u = gmark_css_unit_name(n->unit);
      if (!puts_(b, " * 1") || !puts_(b, u)) {
        return false;
      }
    }
    return !paren || puts_(b, ")");
  }
  if (!put_number(b, n->value)) {
    return false;
  }
  if (n->op == GMARK_CSS_MATH_PERCENT) {
    return puts_(b, "%");
  }
  if (n->op == GMARK_CSS_MATH_DIMENSION) {
    return puts_(b, gmark_css_unit_name(n->unit));
  }
  return true;
}

static int ascii_icmp(const char * a, const char * b) {
  for (;; a++, b++) {
    char x = *a, y = *b;
    if (x >= 'A' && x <= 'Z') {
      x = (char)(x + 32);
    }
    if (y >= 'A' && y <= 'Z') {
      y = (char)(y + 32);
    }
    if (x != y) {
      return (unsigned char)x < (unsigned char)y ? -1 : 1;
    }
    if (!x) {
      return 0;
    }
  }
}

/// The order of a sum's or a product's children: number, percentage, dimensions by unit, the rest.
static size_t * child_order(obuf * b, const mnode * n) {
  size_t * order = gmark_allocator_malloc(&b->alloc, (n->kid_count ? n->kid_count : 1) * sizeof *order);
  if (!order) {
    b->status = GMARK_CSS_E_OOM;
    return NULL;
  }
  size_t m = 0;
  for (size_t i = 0; i < n->kid_count; i++) {
    if (n->kids[i]->op == GMARK_CSS_MATH_NUMBER) {
      order[m++] = i;
    }
  }
  for (size_t i = 0; i < n->kid_count; i++) {
    if (n->kids[i]->op == GMARK_CSS_MATH_PERCENT) {
      order[m++] = i;
    }
  }
  const size_t dim_start = m;
  for (size_t i = 0; i < n->kid_count; i++) {
    if (n->kids[i]->op == GMARK_CSS_MATH_DIMENSION) {
      /* insertion sort by unit name, stable */
      size_t j = m++;
      while (j > dim_start && ascii_icmp(gmark_css_unit_name(n->kids[order[j - 1]]->unit), gmark_css_unit_name(n->kids[i]->unit)) > 0) {
        order[j] = order[j - 1];
        j--;
      }
      order[j] = i;
    }
  }
  for (size_t i = 0; i < n->kid_count; i++) {
    const GMARK_CSS_Math_Op op = n->kids[i]->op;
    if (op != GMARK_CSS_MATH_NUMBER && op != GMARK_CSS_MATH_PERCENT && op != GMARK_CSS_MATH_DIMENSION) {
      order[m++] = i;
    }
  }
  return order;
}

typedef struct {
  const mnode * n;
  size_t idx;
  size_t * order;
  bool paren;
} sframe;

typedef struct {
  sframe * v;
  size_t n, cap;
} sstack;

static const char * strategy_text(GMARK_CSS_Math_Round r) {
  switch (r) {
  case GMARK_CSS_MATH_ROUND_UP: return "up";
  case GMARK_CSS_MATH_ROUND_DOWN: return "down";
  case GMARK_CSS_MATH_ROUND_TO_ZERO: return "to-zero";
  case GMARK_CSS_MATH_ROUND_LINE_WIDTH: return "line-width";
  default: return "nearest";
  }
}

/// Write `n`, or open a frame for it. `paren`: an operator node is written in parentheses.
static bool start(obuf * b, sstack * st, const mnode * n, bool paren) {
  switch (n->op) {
  case GMARK_CSS_MATH_NUMBER: case GMARK_CSS_MATH_DIMENSION: case GMARK_CSS_MATH_PERCENT:
    return put_leaf(b, n, paren);
  case GMARK_CSS_MATH_SYMBOL: case GMARK_CSS_MATH_UNRESOLVED:
    return put_leaf_text(b, n);
  default:
    break;
  }
  if (st->n == st->cap) {
    const size_t cap = st->cap ? st->cap * 2 : 32;
    sframe * p = gmark_allocator_realloc(&b->alloc, st->v, cap * sizeof *p);
    if (!p) {
      b->status = GMARK_CSS_E_OOM;
      return false;
    }
    st->v = p;
    st->cap = cap;
  }
  sframe * f = &st->v[st->n];
  f->n = n;
  f->idx = 0;
  f->order = NULL;
  f->paren = paren;
  switch (n->op) {
  case GMARK_CSS_MATH_SUM: case GMARK_CSS_MATH_PRODUCT:
    f->order = child_order(b, n);
    if (!f->order || (paren && !puts_(b, "("))) {
      gmark_allocator_free(&b->alloc, f->order);
      return false;
    }
    break;
  case GMARK_CSS_MATH_NEGATE:
    if (!puts_(b, paren ? "(-1 * " : "-1 * ")) {
      return false;
    }
    break;
  case GMARK_CSS_MATH_INVERT:
    if (!puts_(b, paren ? "(1 / " : "1 / ")) {
      return false;
    }
    break;
  default:
    if (!puts_(b, gmark_css_math_op_name(n->op)) || !puts_(b, "(")) {
      return false;
    }
    if (n->op == GMARK_CSS_MATH_ROUND && n->strategy_written) {
      if (!puts_(b, strategy_text(n->round)) || !puts_(b, ", ")) {
        return false;
      }
    }
    if (n->op == GMARK_CSS_MATH_PROGRESS && n->no_clamp && !puts_(b, "no-clamp ")) {
      return false;
    }
    if (n->op == GMARK_CSS_MATH_RANDOM && n->text.length && (!put(b, n->text.data, n->text.length) || !puts_(b, ", "))) {
      return false;
    }
    break;
  }
  st->n++;
  return true;
}

/* A term written with a minus sign: negative, and not so small that the six decimals a small number is written with make it the zero (`- 0px` reads back as `+ 0px`: the
 * simplification negates 0px as 0 - value, a positive zero, so the text would not be a fixed point). */
static bool is_negative_leaf(const mnode * n) {
  return css_math_is_numeric(n) && n->value <= -0.0000005;
}

static bool write_tree(obuf * b, const mnode * root, bool paren) {
  sstack st = {NULL, 0, 0};
  bool ok = start(b, &st, root, paren);
  while (ok && st.n > 0) {
    sframe * f = &st.v[st.n - 1];
    const mnode * n = f->n;
    switch (n->op) {
    case GMARK_CSS_MATH_SUM: {
      if (f->idx >= n->kid_count) {
        gmark_allocator_free(&b->alloc, f->order);
        ok = !f->paren || puts_(b, ")");
        st.n--;
        continue;
      }
      const mnode * c = n->kids[f->order[f->idx]];
      const bool first = f->idx == 0;
      f->idx++;
      /* a term that is an infinite number, percentage or dimension is written `infinity * 1px` without parentheses beside the others (both pinned browsers write
         `calc(-infinity * 1% + infinity * 1px)`); Values 4's serialization of a numeric value that is infinite is for the root of a calculation only */
      const bool leaf = c->op == GMARK_CSS_MATH_NUMBER || c->op == GMARK_CSS_MATH_DIMENSION || c->op == GMARK_CSS_MATH_PERCENT;
      if (first) {
        ok = start(b, &st, c, !leaf);
      }
      else if (c->op == GMARK_CSS_MATH_NEGATE) {
        ok = puts_(b, " - ") && start(b, &st, c->kids[0], true);
      }
      else if (is_negative_leaf(c)) {
        mnode neg = *c;
        neg.value = -c->value;
        ok = puts_(b, " - ") && put_leaf(b, &neg, false);
      }
      else if (css_math_is_numeric(c) && !is_finite_(c->value) && c->value < 0.0) {
        mnode neg = *c;
        neg.value = -c->value;
        ok = puts_(b, " - ") && put_leaf(b, &neg, false);
      }
      else {
        ok = puts_(b, " + ") && start(b, &st, c, !leaf);
      }
      continue;
    }
    case GMARK_CSS_MATH_PRODUCT: {
      if (f->idx >= n->kid_count) {
        gmark_allocator_free(&b->alloc, f->order);
        ok = !f->paren || puts_(b, ")");
        st.n--;
        continue;
      }
      const mnode * c = n->kids[f->order[f->idx]];
      const bool first = f->idx == 0;
      f->idx++;
      if (first) {
        ok = start(b, &st, c, true);
      }
      else if (c->op == GMARK_CSS_MATH_INVERT) {
        ok = puts_(b, " / ") && start(b, &st, c->kids[0], true);
      }
      else {
        ok = puts_(b, " * ") && start(b, &st, c, true);
      }
      continue;
    }
    case GMARK_CSS_MATH_NEGATE: case GMARK_CSS_MATH_INVERT:
      if (f->idx == 0) {
        f->idx = 1;
        ok = start(b, &st, n->kids[0], true);
      }
      else {
        ok = !f->paren || puts_(b, ")");
        st.n--;
      }
      continue;
    default:
      if (f->idx >= n->kid_count) {
        ok = puts_(b, ")");
        st.n--;
        continue;
      }
      {
        const mnode * c = n->kids[f->idx];
        const bool first = f->idx == 0;
        f->idx++;
        ok = (first || puts_(b, ", ")) && start(b, &st, c, false);
      }
      continue;
    }
  }
  for (size_t i = 0; i < st.n; i++) {
    gmark_allocator_free(&b->alloc, st.v[i].order);
  }
  gmark_allocator_free(&b->alloc, st.v);
  return ok && b->status == GMARK_CSS_OK;
}

static GMARK_CSS_Status serialize_ex(const GMARK_CSS_Math * math, const GMARK_Allocator * alloc, size_t max_bytes, bool bare,
    char ** out, size_t * out_len) {
  obuf b;
  memset(&b, 0, sizeof b);
  b.alloc = *alloc;
  b.max = max_bytes;
  b.status = GMARK_CSS_OK;
  const mnode * root = math->root;
  bool ok;
  if (css_math_is_numeric(root) && !is_finite_(root->value)) {
    ok = puts_(&b, "calc(") && puts_(&b, keyword_of(root->value));
    const char * u = canonical_unit_text(css_math_type_category(&math->type));
    if (ok && u) {
      ok = puts_(&b, " * 1") && puts_(&b, u);
    }
    ok = ok && puts_(&b, ")");
  }
  else if (root->op == GMARK_CSS_MATH_UNRESOLVED) {
    ok = put_leaf_text(&b, root);
  }
  else if (css_math_is_numeric(root) || root->op == GMARK_CSS_MATH_SYMBOL || root->op == GMARK_CSS_MATH_SUM || root->op == GMARK_CSS_MATH_PRODUCT ||
           root->op == GMARK_CSS_MATH_NEGATE || root->op == GMARK_CSS_MATH_INVERT) {
    /* (a calc-size() argument is the inside of the calc(): "serialize a calculation tree", with no calc( around it) */
    ok = bare ? write_tree(&b, root, false) : (puts_(&b, "calc(") && write_tree(&b, root, false) && puts_(&b, ")"));
  }
  else {
    ok = write_tree(&b, root, false);
  }
  if (!ok) {
    gmark_allocator_free(&b.alloc, b.data);
    return b.status == GMARK_CSS_OK ? GMARK_CSS_E_INTERNAL : b.status;
  }
  if (!b.data) {
    b.data = gmark_allocator_malloc(&b.alloc, 1);
    if (!b.data) {
      return GMARK_CSS_E_OOM;
    }
    b.data[0] = '\0';
  }
  *out = b.data;
  *out_len = b.len;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_math_serialize_to(const GMARK_CSS_Math * math, const GMARK_Allocator * alloc, size_t max_bytes,
    char ** out, size_t * out_len) {
  return serialize_ex(math, alloc, max_bytes, false, out, out_len);
}

GMARK_CSS_Status css_math_serialize_bare_to(const GMARK_CSS_Math * math, const GMARK_Allocator * alloc, size_t max_bytes,
    char ** out, size_t * out_len) {
  return serialize_ex(math, alloc, max_bytes, true, out, out_len);
}

GMARK_CSS_Status gmark_css_math_serialize_buffer(const GMARK_CSS_Math * math, const GMARK_CSS_Serialize_Options * options,
    char ** out, size_t * out_length) {
  if (!math || !math->root || !out || !out_length) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_Allocator * a = options && options->allocator ? options->allocator : gmark_allocator_default();
  const size_t max = options && options->max_output_bytes ? options->max_output_bytes : (size_t)256 << 20;
  const bool exact = options && options->numbers == GMARK_CSS_NUMBERS_EXACT;
  if (exact) {
    css_exact_numbers_enter();
  }
  const GMARK_CSS_Status st = css_math_serialize_to(math, a, max, out, out_length);
  if (exact) {
    css_exact_numbers_leave();
  }
  return st;
}

GMARK_CSS_Status gmark_css_math_serialize(const GMARK_CSS_Math * math, const GMARK_CSS_Serialize_Options * options,
    const GMARK_Tree_Sink * sink) {
  if (!sink || !sink->write) {
    return GMARK_CSS_E_INVALID;
  }
  char * buf = NULL;
  size_t len = 0;
  const GMARK_CSS_Status st = gmark_css_math_serialize_buffer(math, options, &buf, &len);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  const bool wrote = sink->write(sink->user, buf, len) == GMARK_TREE_OK;
  const GMARK_Allocator * a = options && options->allocator ? options->allocator : gmark_allocator_default();
  gmark_allocator_free(a, buf);
  return wrote ? GMARK_CSS_OK : GMARK_CSS_E_WRITE;
}

GMARK_CSS_Status css_math_node_text(const mnode * n, const GMARK_Allocator * alloc, size_t max_bytes, char ** out, size_t * out_len) {
  GMARK_CSS_Math m;
  memset(&m, 0, sizeof m);
  m.root = n;
  m.type = n->type;
  m.category = css_math_type_category(&n->type);
  return serialize_ex(&m, alloc, max_bytes, css_math_is_numeric(n) || n->op == GMARK_CSS_MATH_UNRESOLVED, out, out_len);
}

GMARK_CSS_Status css_math_kept_text(const GMARK_CSS_Math * math, bool bare, const GMARK_Allocator * alloc, size_t max_bytes, char ** out, size_t * out_len) {
  const unsigned depth = css_exact_numbers_suspend();
  const GMARK_CSS_Status st = serialize_ex(math, alloc, max_bytes, bare, out, out_len);
  css_exact_numbers_resume(depth);
  return st;
}
