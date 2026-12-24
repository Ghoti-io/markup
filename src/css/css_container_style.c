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
 * `style()` queries (Conditional 5, 6.2): a style feature is a declaration, a property name, or a range, asked of the computed values of the query container.
 *
 * "A <style-feature-plain> evaluates to true if the computed value of the given property on the query container matches the given value (which is also computed with respect
 * to the query container)". The queried value is computed by the ordinary computation: a block of the one declaration is computed as the child of the container (so `em`
 * is the container's font size and `var()` reads the container's custom properties), and its computed value is compared with the container's own by the canonical
 * serialization of the computed value (the dump's equality), a color in it with css_cs_equivalent(). A CSS-wide keyword is computed as it would be on the container itself (its parent is the container's
 * parent), and `revert` and `revert-layer` are cascade-dependent, so they make the query false. A shorthand is true when every longhand matches.
 *
 * A style feature without a value is true if the computed value differs from the initial value (a custom property: if it is not the guaranteed-invalid value). A range is
 * evaluated by the steps of the draft: each operand is substituted (a custom property name as `var()`), read as a number, percentage, length, angle, time, frequency or
 * resolution, and compared when the types are alike.
 */

#include <ghoti.io/markup/css/css_condition.h>
#include <ghoti.io/markup/css/css_custom.h>
#include <ghoti.io/markup/css/css_parse.h>
#include <ghoti.io/markup/css/css_shorthand.h>
#include <ghoti.io/markup/css/css_value.h>

#include <string.h>

#include "css_cascade_internal.h"
#include "css_color_space.h"
#include "css_compute_internal.h"
#include "css_container_internal.h"
#include "css_container_reads.h"
#include "css_substitute_internal.h"
#include "css_element_internal.h"
#include "css_registry_internal.h"
#include "css_style_range.h"

void css_cq_style_free(struct GMARK_CSS_Condition_Call_Internal * ci) {
  (void)ci; /* a style query keeps nothing in the call: the compute context is the caller's */
}

void css_cq_style_reset(struct GMARK_CSS_Condition_Call_Internal * ci) {
  (void)ci;
}

/// The compute context the container's style was computed with: the style knows it, and it is the one that can compute a child of that style (a document replaces its context when
/// its registrations or functions change, after the interface was handed out). Without a style, the interface's.
static GMARK_CSS_Status compute_context(css_cq_ctx * cq, const GMARK_CSS_Compute_Context ** out) {
  if (cq->style) {
    *out = cq->style->cc;
    return GMARK_CSS_OK;
  }
  if (!cq->c->container.compute_context) {
    cq->call->detail = "container.compute_context";
    return GMARK_CSS_E_UNSUPPORTED;
  }
  *out = cq->c->container.compute_context;
  return GMARK_CSS_OK;
}

static bool is_custom(const char * name, size_t len) {
  return len > 2 && name[0] == '-' && name[1] == '-';
}

static bool ieq_n(const char * a, size_t n, const char * lit) {
  if (strlen(lit) != n) {
    return false;
  }
  for (size_t i = 0; i < n; i++) {
    char c = a[i];
    if (c >= 'A' && c <= 'Z') {
      c = (char)(c + 32);
    }
    if (c != lit[i]) {
      return false;
    }
  }
  return true;
}

/// The computed style of the container's inheritance parent (NULL: none, or not computed). The parent of a `::details-content` is its `details`, and the parent of an element in the content of a
/// `details` is the `::details-content`, as it is for inheritance.
static const GMARK_CSS_Computed_Style * parent_style(css_cq_ctx * cq) {
  GMARK_CSS_Element_Handle p = cq->container;
  GMARK_CSS_Container_Pseudo pseudo = GMARK_CSS_CONTAINER_NO_PSEUDO;
  if (cq->container_pseudo == GMARK_CSS_CONTAINER_NO_PSEUDO) {
    p = NULL;
    if (!cq->iface || gmark_css_element_get_inheritance_parent(cq->iface, cq->container, &p, NULL) != GMARK_CSS_OK || !p) {
      return NULL;
    }
    bool content = false;
    const char * callback = NULL;
    if (css_element_in_details_content(cq->iface, cq->container, p, &content, &callback) != GMARK_CSS_OK) {
      return NULL;
    }
    pseudo = content ? GMARK_CSS_CONTAINER_DETAILS_CONTENT : GMARK_CSS_CONTAINER_NO_PSEUDO;
  }
  /* the style of the container's parent is read: its change makes the answer stale as the container's own does (and is kept with the answer, for the elements that find it in the memo) */
  (void)css_cq_note(cq->call, cq->subject, p, (uint8_t)pseudo, GMARK_CSS_CONTAINER_READ_STYLE);
  return cq->c->container.computed_style ? cq->c->container.computed_style(cq->c->container.user, p, pseudo) : NULL;
}

typedef enum { DECL_OK = 0, DECL_UNKNOWN, DECL_FALSE } decl_result;

static const GMARK_CSS_Computed_Style * query_parent_cb(void * user) {
  return parent_style(user);
}

/// Compute `name: value` as a declaration of the query container: a child of `parent` (the container, or its parent for a CSS-wide keyword). The block is returned for its items.
static GMARK_CSS_Status compute_decl(css_cq_ctx * cq, const char * name, size_t nlen, const char * value, size_t vlen, const GMARK_CSS_Computed_Style * parent,
    GMARK_CSS_Declaration_Block ** block_out, GMARK_CSS_Computed_Style ** child_out, decl_result * dr) {
  *block_out = NULL;
  *child_out = NULL;
  *dr = DECL_OK;
  const GMARK_CSS_Compute_Context * ctx = NULL;
  GMARK_CSS_Status st = compute_context(cq, &ctx);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_CSS_Declaration_Block * block = NULL;
  st = gmark_css_block_new(cq->c->registry, NULL, &block);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_CSS_Property_Outcome outcome = GMARK_CSS_PROP_RESULT_INVALID;
  st = gmark_css_block_add_text(block, name, nlen, value, vlen, false, NULL, &outcome, NULL);
  if (st == GMARK_CSS_OK) {
    /* the declaration is the rule's: its names are of the rule's tree, and a tree-counting function in it is a reference of that tree to the container (css_cq_tree_contexts()) */
    uint32_t decl = 0, element = 0;
    st = css_cq_tree_contexts(cq, &decl, &element);
    css_block_set_context_since(block, 0, decl);
    css_block_set_tree_context(block, element);
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_block_free(block);
    if (st == GMARK_CSS_E_UNSUPPORTED) {
      *dr = DECL_UNKNOWN;
      return GMARK_CSS_OK;
    }
    return st;
  }
  if (outcome == GMARK_CSS_PROP_RESULT_UNKNOWN) {
    gmark_css_block_free(block);
    *dr = DECL_UNKNOWN;
    return GMARK_CSS_OK;
  }
  if (outcome == GMARK_CSS_PROP_RESULT_INVALID) {
    gmark_css_block_free(block);
    *dr = DECL_FALSE;
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Computed_Style * child = NULL;
  GMARK_CSS_Compute_Result cr;
  memset(&cr, 0, sizeof cr);
  /* "computed with respect to the query container" (Conditional 5, "Style Container Features"): as a declaration of the container, in the mode of its document (`style(font-size: large)` is the
     size `large` is there), a `cq*` unit read from the container's own query container (its ancestors; for a pseudo-element, its element too) */
  const css_query_parent qp = {query_parent_cb, cq};
  st = css_compute_query_style(ctx, block, parent, &qp, cq->container, cq->container_pseudo != GMARK_CSS_CONTAINER_NO_PSEUDO, cq->style && cq->style->quirks, &child, &cr);
  if (st == GMARK_CSS_E_INVALID || st == GMARK_CSS_E_UNSUPPORTED) {
    /* a `revert` (cascade-dependent), or a unit or callback the computation lacks (a `cqw`, an `ex` without a font): the query cannot be answered as true */
    gmark_css_block_free(block);
    *dr = st == GMARK_CSS_E_INVALID ? DECL_FALSE : DECL_UNKNOWN;
    return GMARK_CSS_OK;
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_block_free(block);
    return st;
  }
  *block_out = block;
  *child_out = child;
  return GMARK_CSS_OK;
}

static bool is_name(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '\\' || (unsigned char)c >= 0x80;
}

/// The bytes of the function that begins at `text` (its name, and all to its closing parenthesis), or 0: none does.
static size_t function_length(const char * text, size_t n) {
  size_t i = 0, depth = 0;
  char quote = 0;
  while (i < n && is_name(text[i])) {
    i++;
  }
  if (!i || i == n || text[i] != '(') {
    return 0;
  }
  for (; i < n; i++) {
    if (text[i] == '\\') {
      i++;
    }
    else if (quote) {
      quote = text[i] == quote ? 0 : quote;
    }
    else if (text[i] == '"' || text[i] == '\'') {
      quote = text[i];
    }
    else if (text[i] == '(') {
      depth++;
    }
    else if (text[i] == ')' && --depth == 0) {
      return i + 1;
    }
  }
  return 0;
}

/// The color that `text`, one function, is: `*is` is false for a function that is none, and for a color that depends on the element.
static GMARK_CSS_Status color_of(const GMARK_Allocator * a, const char * text, size_t n, css_cs * out, bool * is) {
  GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
  GMARK_CSS_Color_Options co = gmark_css_color_options_default();
  GMARK_CSS_Color_Paint_Options paint = gmark_css_color_paint_options_default();
  GMARK_CSS_Tree * tree = NULL;
  GMARK_CSS_Color * color = NULL;
  GMARK_CSS_Color_Value v;
  *is = false;
  po.allocator = a;
  co.allocator = a;
  paint.allocator = a;
  GMARK_CSS_Status st = gmark_css_parse_component_value(text, n, &po, &tree, NULL);
  if (st == GMARK_CSS_OK && tree && tree->value_count == 1) {
    st = gmark_css_color_parse(&tree->values[0], &co, is, &color, NULL);
  }
  if (st == GMARK_CSS_OK && *is) {
    st = gmark_css_color_value_of(color, &paint, &v, is);
  }
  if (st == GMARK_CSS_OK && *is) {
    out->space = v.space;
    out->alpha = v.alpha;
    out->none[3] = v.missing[3];
    for (int i = 0; i < 3; i++) {
      out->c[i] = v.c[i];
      out->none[i] = v.missing[i];
    }
  }
  gmark_css_color_free(color);
  gmark_css_tree_free(tree);
  return st == GMARK_CSS_E_OOM ? st : GMARK_CSS_OK; /* (what is no color, or is past a limit of one, is compared as it is written) */
}

/// Whether two computed values, as they are written, are the same: the same text, but for a color, which is the same as any that is equivalent to it (Color 4, "Comparing
/// <color> Values": "This comparison is used, for example, by style() container queries"). A computed color is written as a function, unless it is a keyword.
static GMARK_CSS_Status values_equal(const GMARK_Allocator * alloc, const char * a, size_t la, const char * b, size_t lb, bool * equal) {
  size_t i = 0, j = 0;
  char quote = 0;
  *equal = la == lb && (la == 0 || memcmp(a, b, la) == 0);
  if (*equal) {
    return GMARK_CSS_OK;
  }
  while (i < la && j < lb) {
    const size_t na = !quote && (!i || !is_name(a[i - 1])) ? function_length(a + i, la - i) : 0;
    const size_t nb = na ? function_length(b + j, lb - j) : 0;
    if (nb && (na != nb || memcmp(a + i, b + j, na) != 0)) {
      css_cs ca, cb;
      bool color = false;
      GMARK_CSS_Status st = color_of(alloc, a + i, na, &ca, &color);
      if (st == GMARK_CSS_OK && color) {
        st = color_of(alloc, b + j, nb, &cb, &color);
      }
      if (st != GMARK_CSS_OK) {
        return st;
      }
      if (color) {
        if (!css_cs_equivalent(&ca, &cb)) {
          return GMARK_CSS_OK;
        }
        i += na;
        j += nb;
        continue;
      }
    }
    if (a[i] != b[j]) {
      return GMARK_CSS_OK;
    }
    if (a[i] == '\\' && i + 1 < la && j + 1 < lb && a[i + 1] == b[j + 1]) {
      i++;
      j++;
    }
    else if (quote) {
      quote = a[i] == quote ? 0 : quote;
    }
    else if (a[i] == '"' || a[i] == '\'') {
      quote = a[i];
    }
    i++;
    j++;
  }
  *equal = i == la && j == lb;
  return GMARK_CSS_OK;
}

/// Whether the two styles have the same computed value of a custom property (both none, or the same canonical text; a registered one is of its type, and colors in it are colors).
static GMARK_CSS_Status custom_equal(css_cq_ctx * cq, const GMARK_CSS_Computed_Style * a, const GMARK_CSS_Computed_Style * b, const char * name, size_t nlen, bool * equal) {
  const GMARK_CSS_Custom_Value *va = NULL, *vb = NULL;
  const bool ha = gmark_css_computed_custom_find(a, name, nlen, &va);
  const bool hb = gmark_css_computed_custom_find(b, name, nlen, &vb);
  cq->assumed |= (uint16_t)(gmark_css_computed_custom_assumed(a, name, nlen) | gmark_css_computed_custom_assumed(b, name, nlen));
  *equal = false;
  if (ha != hb) {
    return GMARK_CSS_OK;
  }
  if (!ha) {
    *equal = true;
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.allocator = &cq->c->alloc;
  so.numbers = GMARK_CSS_NUMBERS_EXACT;
  char *ta = NULL, *tb = NULL;
  size_t la = 0, lb = 0;
  GMARK_CSS_Status st = gmark_css_custom_value_text(va, &so, &ta, &la);
  if (st == GMARK_CSS_OK) {
    st = gmark_css_custom_value_text(vb, &so, &tb, &lb);
  }
  if (st == GMARK_CSS_OK) {
    const GMARK_CSS_Compute_Context * cc = NULL;
    *equal = la == lb && (la == 0 || memcmp(ta, tb, la) == 0);
    if (!*equal && compute_context(cq, &cc) == GMARK_CSS_OK) {
      const css_ereg * reg = css_ctx_find_reg(cc, name, nlen, NULL);
      if (reg && !reg->creg->syntax->universal) {
        st = values_equal(&cq->c->alloc, ta, la, tb, lb, equal);
      }
    }
  }
  gmark_css_serialize_buffer_free(&so, ta);
  gmark_css_serialize_buffer_free(&so, tb);
  return st;
}

typedef struct {
  const GMARK_Allocator * alloc;
  char * data;
  size_t len, cap;
  bool failed;
} text_buf;

static GMARK_Tree_Status buf_write(void * user, const char * bytes, size_t n) {
  text_buf * b = user;
  if (b->failed) {
    return GMARK_TREE_E_OOM;
  }
  if (b->len + n + 1 > b->cap) {
    size_t nc = b->cap ? b->cap : 64;
    while (nc < b->len + n + 1) {
      nc *= 2;
    }
    char * nd = gmark_allocator_realloc(b->alloc, b->data, nc);
    if (!nd) {
      b->failed = true;
      return GMARK_TREE_E_OOM;
    }
    b->data = nd;
    b->cap = nc;
  }
  memcpy(b->data + b->len, bytes, n);
  b->len += n;
  b->data[b->len] = 0;
  return GMARK_TREE_OK;
}

/// Whether the two styles have the same computed value of a property (the canonical serialization).
static GMARK_CSS_Status prop_equal(css_cq_ctx * cq, const GMARK_CSS_Computed_Style * a, const GMARK_CSS_Computed_Style * b, GMARK_CSS_Property_Id p, bool * equal) {
  *equal = false;
  cq->assumed |= (uint16_t)(gmark_css_computed_assumed(a, p) | gmark_css_computed_assumed(b, p));
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.allocator = &cq->c->alloc;
  so.numbers = GMARK_CSS_NUMBERS_EXACT;
  text_buf ba = {&cq->c->alloc, NULL, 0, 0, false}, bb = {&cq->c->alloc, NULL, 0, 0, false};
  GMARK_Tree_Sink sa = {buf_write, &ba}, sb = {buf_write, &bb};
  GMARK_CSS_Status st = gmark_css_computed_serialize(a, p, &so, &sa);
  GMARK_CSS_Status st2 = gmark_css_computed_serialize(b, p, &so, &sb);
  if (ba.failed || bb.failed) {
    st = GMARK_CSS_E_OOM;
  }
  else if (st == GMARK_CSS_E_UNSUPPORTED || st2 == GMARK_CSS_E_UNSUPPORTED) {
    st = GMARK_CSS_OK; /* a property with no computed value on a side: unequal */
  }
  else if (st == GMARK_CSS_OK && st2 == GMARK_CSS_OK) {
    st = values_equal(&cq->c->alloc, ba.data, ba.len, bb.data, bb.len, equal);
  }
  else if (st == GMARK_CSS_OK) {
    st = st2;
  }
  gmark_allocator_free(&cq->c->alloc, ba.data);
  gmark_allocator_free(&cq->c->alloc, bb.data);
  return st;
}

/// Compare the container's computed value(s) of the declared property with those of the child: true if every longhand matches.
static GMARK_CSS_Status block_equal(css_cq_ctx * cq, const GMARK_CSS_Declaration_Block * block, const GMARK_CSS_Computed_Style * child, bool * equal) {
  *equal = true;
  const size_t n = gmark_css_block_count(block);
  for (size_t i = 0; i < n && *equal; i++) {
    GMARK_CSS_Declaration_Item it;
    if (!gmark_css_block_item(block, i, &it)) {
      continue;
    }
    GMARK_CSS_Status st;
    if (it.custom_name.data) {
      st = custom_equal(cq, cq->style, child, it.custom_name.data, it.custom_name.length, equal);
    }
    else {
      st = prop_equal(cq, cq->style, child, it.property, equal);
    }
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  return GMARK_CSS_OK;
}

static bool wide_keyword(const char * v, size_t n, bool * cascade_dependent) {
  *cascade_dependent = ieq_n(v, n, "revert") || ieq_n(v, n, "revert-layer");
  return *cascade_dependent || ieq_n(v, n, "initial") || ieq_n(v, n, "inherit") || ieq_n(v, n, "unset");
}

static GMARK_CSS_Tristate tri(bool b) {
  return b ? GMARK_CSS_TRI_TRUE : GMARK_CSS_TRI_FALSE;
}

/// `style(name: value)`.
static GMARK_CSS_Tristate eval_plain(css_cq_ctx * cq, const mq_node * n, GMARK_CSS_Status * status, const char ** detail) {
  bool revert = false;
  const bool wide = wide_keyword(n->value, n->value_length, &revert);
  if (revert) {
    return GMARK_CSS_TRI_FALSE; /* "Cascade-dependent keywords, such as revert and revert-layer, are invalid as values in a style feature, and cause the container style query to be false." */
  }
  const GMARK_CSS_Computed_Style * parent = cq->style;
  if (wide) {
    parent = parent_style(cq); /* the remaining CSS-wide keywords are computed with respect to the query container: as if declared on it */
  }
  GMARK_CSS_Declaration_Block * block = NULL;
  GMARK_CSS_Computed_Style * child = NULL;
  decl_result dr;
  GMARK_CSS_Status st = compute_decl(cq, n->text, n->text_length, n->value, n->value_length, parent, &block, &child, &dr);
  if (st != GMARK_CSS_OK) {
    *status = st;
    *detail = "style()";
    return GMARK_CSS_TRI_UNKNOWN;
  }
  if (dr == DECL_UNKNOWN) {
    return GMARK_CSS_TRI_UNKNOWN;
  }
  if (dr == DECL_FALSE) {
    return GMARK_CSS_TRI_FALSE;
  }
  bool equal = false;
  st = block_equal(cq, block, child, &equal);
  gmark_css_computed_free(child);
  gmark_css_block_free(block);
  if (st != GMARK_CSS_OK) {
    *status = st;
    *detail = "style()";
    return GMARK_CSS_TRI_UNKNOWN;
  }
  return tri(equal);
}

/// `style(name)`: a custom property that is not the guaranteed-invalid value; a property whose computed value is not its initial value.
static GMARK_CSS_Tristate eval_boolean(css_cq_ctx * cq, const mq_node * n, GMARK_CSS_Status * status, const char ** detail) {
  if (is_custom(n->text, n->text_length)) {
    cq->assumed |= (uint16_t)gmark_css_computed_custom_assumed(cq->style, n->text, n->text_length);
    return tri(gmark_css_computed_custom_find(cq->style, n->text, n->text_length, NULL));
  }
  GMARK_CSS_Declaration_Block * block = NULL;
  GMARK_CSS_Computed_Style * child = NULL;
  decl_result dr;
  GMARK_CSS_Status st = compute_decl(cq, n->text, n->text_length, "initial", 7, NULL, &block, &child, &dr);
  if (st != GMARK_CSS_OK) {
    *status = st;
    *detail = "style()";
    return GMARK_CSS_TRI_UNKNOWN;
  }
  if (dr != DECL_OK) {
    return dr == DECL_UNKNOWN ? GMARK_CSS_TRI_UNKNOWN : GMARK_CSS_TRI_FALSE;
  }
  bool equal = true;
  st = block_equal(cq, block, child, &equal);
  gmark_css_computed_free(child);
  gmark_css_block_free(block);
  if (st != GMARK_CSS_OK) {
    *status = st;
    *detail = "style()";
    return GMARK_CSS_TRI_UNKNOWN;
  }
  return tri(!equal);
}

/* ---- substitution ------------------------------------------------------------------------------------------------- */

/// A custom property name that does not occur in `text`, so that no `var()` written there can refer to the declaration that carries the text.
static void carrier_name(const char * text, size_t length, char * name, size_t cap, size_t * name_length) {
  static const char base[] = "--css-container-operand";
  size_t n = sizeof base - 1;
  memcpy(name, base, n);
  for (size_t i = 0; i + n <= length && n + 1 < cap; i++) {
    if (memcmp(text + i, name, n) == 0) {
      name[n++] = '-'; /* what occurred before `i` did not hold the shorter name, so does not hold the longer one */
      i--;
    }
  }
  name[n] = 0;
  *name_length = n;
}

GMARK_CSS_Status css_cq_substitute(css_cq_ctx * cq, const char * text, size_t length, char ** out, size_t * out_length, bool * known) {
  *out = NULL;
  *out_length = 0;
  *known = false;
  if (!cq->style) {
    return GMARK_CSS_OK;
  }
  char name[64];
  size_t nlen = 0;
  carrier_name(text, length, name, sizeof name, &nlen);
  GMARK_CSS_Declaration_Block * block = NULL;
  GMARK_CSS_Computed_Style * child = NULL;
  decl_result dr;
  GMARK_CSS_Status st = compute_decl(cq, name, nlen, text, length, cq->style, &block, &child, &dr);
  if (st != GMARK_CSS_OK || dr != DECL_OK) {
    return st;
  }
  const GMARK_CSS_Custom_Value * cv = NULL;
  cq->assumed |= (uint16_t)gmark_css_computed_custom_assumed(child, name, nlen);
  if (gmark_css_computed_custom_find(child, name, nlen, &cv)) {
    GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
    so.allocator = &cq->c->alloc;
    so.numbers = GMARK_CSS_NUMBERS_EXACT;
    st = gmark_css_custom_value_text(cv, &so, out, out_length);
    *known = st == GMARK_CSS_OK;
  }
  gmark_css_computed_free(child);
  gmark_css_block_free(block);
  return st;
}

/* ---- ranges ------------------------------------------------------------------------------------------------------- */

/// The operand's value computed with respect to the query container and read as a number, a percentage or a dimension; `*ok` false: it cannot be (the comparison is false); `*unknown`: it needs
/// something the caller did not give (a callback, a size), and the comparison is not known.
static GMARK_CSS_Status read_operand(css_cq_ctx * cq, const char * text, size_t len, css_range_operand * op, bool * ok, bool * unknown) {
  *ok = false;
  *unknown = false;
  /* a custom property name is `var(--name)`; any other operand is substituted by being computed as the value of a custom property of the child */
  GMARK_CSS_Declaration_Block * block = NULL;
  GMARK_CSS_Computed_Style * child = NULL;
  decl_result dr;
  GMARK_CSS_Status st;
  char carrier[64];
  size_t carrier_length = 0;
  carrier_name(text, len, carrier, sizeof carrier, &carrier_length);
  if (is_custom(text, len)) {
    const GMARK_CSS_Custom_Value * cv = NULL;
    cq->assumed |= (uint16_t)gmark_css_computed_custom_assumed(cq->style, text, len);
    if (!gmark_css_computed_custom_find(cq->style, text, len, &cv)) {
      return GMARK_CSS_OK;
    }
    GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
    so.allocator = &cq->c->alloc;
    so.numbers = GMARK_CSS_NUMBERS_EXACT;
    char * t = NULL;
    size_t tl = 0;
    st = gmark_css_custom_value_text(cv, &so, &t, &tl);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    st = compute_decl(cq, carrier, carrier_length, t, tl, cq->style, &block, &child, &dr);
    gmark_css_serialize_buffer_free(&so, t);
  }
  else {
    st = compute_decl(cq, carrier, carrier_length, text, len, cq->style, &block, &child, &dr);
  }
  if (st != GMARK_CSS_OK || dr != DECL_OK) {
    *unknown = st == GMARK_CSS_OK && dr == DECL_UNKNOWN;
    return st;
  }
  /* the child has the operand with its substitution functions replaced; "compute each" is then done as the container, as a registered custom property of the range's types is computed, so every
     relative unit is the one a declaration on the container has and a math function is simplified */
  const GMARK_CSS_Custom_Value * cv = NULL;
  cq->assumed |= (uint16_t)gmark_css_computed_custom_assumed(child, carrier, carrier_length);
  if (gmark_css_computed_custom_find(child, carrier, carrier_length, &cv)) {
    GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
    so.allocator = &cq->c->alloc;
    so.numbers = GMARK_CSS_NUMBERS_EXACT;
    char * t = NULL;
    size_t tl = 0;
    st = gmark_css_custom_value_text(cv, &so, &t, &tl);
    uint32_t decl = 0, element = 0;
    if (st == GMARK_CSS_OK) {
      st = css_cq_tree_contexts(cq, &decl, &element);
    }
    if (st == GMARK_CSS_OK) {
      st = css_computed_range_operand(cq->style, cq->container, cq->container_pseudo != GMARK_CSS_CONTAINER_NO_PSEUDO, decl, element, t, tl, op, ok, &cq->assumed);
      if (st == GMARK_CSS_E_UNSUPPORTED) {
        *unknown = true;
        st = GMARK_CSS_OK;
      }
    }
    gmark_css_serialize_buffer_free(&so, t);
  }
  gmark_css_computed_free(child);
  gmark_css_block_free(block);
  return st;
}

static GMARK_CSS_Tristate eval_range(css_cq_ctx * cq, const mq_node * n, GMARK_CSS_Status * status, const char ** detail) {
  const char * txt[3] = {n->text, n->name ? n->name : n->value, n->name ? n->value : NULL};
  const size_t len[3] = {n->text_length, n->name ? n->name_length : n->value_length, n->name ? n->value_length : 0};
  const size_t cnt = n->name ? 3 : 2;
  css_range_operand ops[3];
  for (size_t i = 0; i < cnt; i++) {
    bool ok = false;
    bool unknown = false;
    const GMARK_CSS_Status st = read_operand(cq, txt[i], len[i], &ops[i], &ok, &unknown);
    if (st != GMARK_CSS_OK) {
      *status = st;
      *detail = "style()";
      return GMARK_CSS_TRI_UNKNOWN;
    }
    if (unknown) {
      return GMARK_CSS_TRI_UNKNOWN;
    }
    if (!ok) {
      return GMARK_CSS_TRI_FALSE; /* "If this cannot be done, evaluate to false." */
    }
  }
  /* "If each <style-range-value> from the range have the same type ... a unitless zero must be treated as being a zero-<length> when compared against a <length>. Otherwise evaluate to false." */
  for (size_t i = 1; i < cnt; i++) {
    if (!css_range_comparable(&ops[0], &ops[i])) {
      return GMARK_CSS_TRI_FALSE;
    }
  }
  bool r = css_range_compare(&ops[0], (css_range_cmp)n->op1, &ops[1]);
  if (cnt == 3) {
    r = r && css_range_compare(&ops[1], (css_range_cmp)n->op2, &ops[2]);
  }
  return tri(r);
}

GMARK_CSS_Tristate css_cq_eval_style(css_cq_ctx * cq, const struct GMARK_CSS_Media_List_Internal * in, const mq_node * n, GMARK_CSS_Status * status, const char ** detail) {
  (void)in;
  if (!cq->style) {
    return GMARK_CSS_TRI_UNKNOWN;
  }
  /* the computations of the feature say whether they made a length of a root-relative unit, whose answer is then of the root element's style too */
  const bool outer = css_root_unit_swap(false);
  GMARK_CSS_Tristate answer = GMARK_CSS_TRI_UNKNOWN;
  switch ((mq_form)n->form) {
  case MQFORM_PLAIN: answer = eval_plain(cq, n, status, detail); break;
  case MQFORM_BOOLEAN: answer = eval_boolean(cq, n, status, detail); break;
  case MQFORM_RANGE: answer = eval_range(cq, n, status, detail); break;
  }
  const bool root = css_root_unit_swap(false);
  (void)css_root_unit_swap(outer || root);
  if (root) {
    const GMARK_CSS_Status st = css_cq_note_root(cq);
    if (st != GMARK_CSS_OK) {
      *status = st;
      *detail = "style()";
      return GMARK_CSS_TRI_UNKNOWN;
    }
  }
  return answer;
}
