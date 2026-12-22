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
 * The values of custom properties (css_custom.h), the registrations a context computes with, and a style's access to both.
 */

#include <ghoti.io/markup/css/css_custom.h>

#include <ghoti.io/security/sha256.h>

#include <stdlib.h>
#include <string.h>

#include "css_private_internal.h"
#include "css_shorthand_internal.h"
#include "css_substitute_internal.h"

/* ---- a value ----------------------------------------------------------------------------------------- */

GMARK_CSS_Custom_Value * css_cval_new(const GMARK_Allocator * alloc, css_rope * rope) {
  GMARK_CSS_Custom_Value * v = gmark_allocator_calloc((GMARK_Allocator *)alloc, 1, sizeof *v);
  if (!v) {
    return NULL;
  }
  gcu_atomic_int_init(&v->refs, 1);
  v->alloc = *alloc;
  v->rope = css_rope_retain(rope);
  css_digest_cache_init(&v->hash);
  return v;
}

css_rope * css_cval_rope(const GMARK_CSS_Custom_Value * v) {
  return v ? v->rope : NULL;
}

GMARK_CSS_Status css_rope_from_text(const GMARK_Allocator * alloc, const char * text, size_t length, bool tainted, css_rope ** out) {
  *out = NULL;
  GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
  po.allocator = alloc;
  po.count_errors_only = true;
  GMARK_CSS_Tree * tree = NULL;
  GMARK_CSS_Status st = gmark_css_parse_component_values(text, length, &po, &tree, NULL);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  uint64_t tokens = 0;
  css_tokclass first = CSS_TC_SAFE, last = CSS_TC_SAFE;
  if (tree->value_count) {
    st = css_cv_count_tokens(alloc, tree->values, tree->value_count, &tokens);
    if (st == GMARK_CSS_OK) {
      const GMARK_CSS_Component_Value * a = &tree->values[0];
      const GMARK_CSS_Component_Value * b = &tree->values[tree->value_count - 1];
      first = a->span.offset > 0 ? CSS_TC_SAFE : css_cv_first_class(a);
      last = b->span.end < length ? CSS_TC_SAFE : css_cv_last_class(b);
    }
  }
  gmark_css_tree_free(tree);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  *out = css_rope_leaf(alloc, text, length, first, last, tokens, tainted);
  return *out ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
}

GMARK_CSS_Status gmark_css_custom_value_new(const GMARK_Allocator * allocator, const char * text, size_t length, GMARK_CSS_Custom_Value ** out) {
  if (!out || (!text && length)) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_Allocator * a = allocator ? allocator : gmark_allocator_default();
  css_rope * r = NULL;
  GMARK_CSS_Status st = css_rope_from_text(a, text ? text : "", length, false, &r);
  if (st != GMARK_CSS_OK) {
    return st == GMARK_CSS_E_OOM ? st : GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Custom_Value * v = css_cval_new(a, r);
  css_rope_release(r);
  if (!v) {
    return GMARK_CSS_E_OOM;
  }
  *out = v;
  return GMARK_CSS_OK;
}

GMARK_CSS_Custom_Value * gmark_css_custom_value_retain(const GMARK_CSS_Custom_Value * value) {
  GMARK_CSS_Custom_Value * v = (GMARK_CSS_Custom_Value *)value;
  if (v) {
    (void)gcu_atomic_int_fetch_add(&v->refs, 1);
  }
  return v;
}

void gmark_css_custom_value_free(GMARK_CSS_Custom_Value * v) {
  if (!v || gcu_atomic_int_fetch_sub(&v->refs, 1) != 1) {
    return;
  }
  GMARK_Allocator a = v->alloc;
  css_rope_release(v->rope);
  gmark_allocator_free(&a, v);
}

static size_t to_size(uint64_t v) {
  return v > SIZE_MAX ? SIZE_MAX : (size_t)v;
}

size_t gmark_css_custom_value_length(const GMARK_CSS_Custom_Value * v) {
  return v ? to_size(css_rope_bytes(v->rope)) : 0;
}

size_t gmark_css_custom_value_tokens(const GMARK_CSS_Custom_Value * v) {
  return v ? to_size(css_rope_tokens(v->rope)) : 0;
}

bool gmark_css_custom_value_tainted(const GMARK_CSS_Custom_Value * v) {
  return v && css_rope_has_taint(v->rope);
}

static bool sink_write(void * user, const char * bytes, size_t n) {
  const GMARK_Tree_Sink * sink = user;
  return sink->write(sink->user, bytes, n) == GMARK_TREE_OK;
}

GMARK_CSS_Status gmark_css_custom_value_write(const GMARK_CSS_Custom_Value * v, const GMARK_Tree_Sink * sink) {
  if (!v || !sink || !sink->write) {
    return GMARK_CSS_E_INVALID;
  }
  return css_rope_write(&v->alloc, v->rope, sink_write, (void *)sink, NULL);
}

GMARK_CSS_Status gmark_css_custom_value_text(const GMARK_CSS_Custom_Value * v, const GMARK_CSS_Serialize_Options * options, char ** out, size_t * out_length) {
  if (!v || !out || !out_length) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_Allocator * a = options && options->allocator ? options->allocator : gmark_allocator_default();
  const size_t max = options && options->max_output_bytes ? options->max_output_bytes : ((size_t)256 << 20);
  if (options && options->numbers == GMARK_CSS_NUMBERS_EXACT) {
    return css_rope_flatten_exact(a, v->rope, max, out, out_length, NULL);
  }
  return css_rope_flatten(a, v->rope, max, out, out_length, NULL, NULL, NULL);
}

/* ---- the registrations of a context --------------------------------------------------------------------- */

static int name_cmp(const char * a, size_t al, const char * b, size_t bl) {
  const size_t n = al < bl ? al : bl;
  const int c = n ? memcmp(a, b, n) : 0;
  if (c) {
    return c < 0 ? -1 : 1;
  }
  return al < bl ? -1 : al > bl ? 1 : 0;
}

static int ereg_cmp(const void * x, const void * y) {
  const css_ereg * a = x;
  const css_ereg * b = y;
  return name_cmp(a->creg->name, a->creg->name_len, b->creg->name, b->creg->name_len);
}

const css_ereg * css_ctx_find_reg(const GMARK_CSS_Compute_Context * cc, const char * name, size_t length, size_t * index) {
  size_t lo = 0, hi = cc->nregs;
  while (lo < hi) {
    const size_t mid = lo + (hi - lo) / 2;
    const css_ereg * e = &cc->regs[mid];
    const int c = name_cmp(name, length, e->creg->name, e->creg->name_len);
    if (c == 0) {
      if (index) {
        *index = mid;
      }
      return e;
    }
    if (c < 0) {
      hi = mid;
    }
    else {
      lo = mid + 1;
    }
  }
  return NULL;
}

void css_ctx_free_regs(GMARK_CSS_Compute_Context * cc) {
  css_regvals_release(cc->initial_regvals);
  cc->initial_regvals = NULL;
  for (size_t i = 0; i < cc->nregs; i++) {
    gmark_css_custom_value_free(cc->regs[i].initial);
  }
  GMARK_Allocator a = cc->alloc;
  gmark_allocator_free(&a, cc->regs);
  cc->regs = NULL;
  cc->nregs = 0;
}

GMARK_CSS_Status css_rope_from_list(const GMARK_Allocator * alloc, const GMARK_CSS_Component_Value * values, size_t count, bool tainted, css_rope ** out) {
  /* identifiers separated by a space, or by a comma and a space: how a computed list is written (the white space and comments of the source are not kept) */
  GMARK_Allocator a = *alloc;
  size_t cap = 64, len = 0;
  char * text = gmark_allocator_malloc(&a, cap);
  if (!text) {
    return GMARK_CSS_E_OOM;
  }
  bool need_space = false;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
  so.allocator = alloc;
  for (size_t i = 0; i < count && st == GMARK_CSS_OK; i++) {
    const GMARK_CSS_Component_Value * v = &values[i];
    if (v->kind == GMARK_CSS_VALUE_TOKEN && v->type == GMARK_CSS_TOKEN_WHITESPACE) {
      continue;
    }
    char * piece = NULL;
    size_t pl = 0;
    const char * lit = NULL;
    if (v->kind == GMARK_CSS_VALUE_TOKEN && v->type == GMARK_CSS_TOKEN_COMMA) {
      lit = ",";
      pl = 1;
      need_space = false;
    }
    else {
      st = gmark_css_serialize_values_buffer(v, 1, &so, &piece, &pl);
      if (st != GMARK_CSS_OK) {
        break;
      }
      lit = piece;
    }
    const size_t need = len + pl + 3;
    if (need > cap) {
      while (cap < need) {
        cap *= 2;
      }
      char * g = gmark_allocator_realloc(&a, text, cap);
      if (!g) {
        st = GMARK_CSS_E_OOM;
        gmark_css_serialize_buffer_free(&so, piece);
        break;
      }
      text = g;
    }
    if (need_space) {
      text[len++] = ' ';
    }
    memcpy(text + len, lit, pl);
    len += pl;
    need_space = piece != NULL;
    if (!piece) {
      text[len++] = ' ';
    }
    gmark_css_serialize_buffer_free(&so, piece);
  }
  while (len && text[len - 1] == ' ') {
    len--;
  }
  if (st == GMARK_CSS_OK) {
    st = css_rope_from_text(alloc, text, len, tainted, out);
  }
  gmark_allocator_free(&a, text);
  return st;
}

static GMARK_CSS_Status ereg_initial(css_state * st, const css_creg * creg, GMARK_CSS_Custom_Value ** out) {
  *out = NULL;
  if (!creg->has_initial) {
    return GMARK_CSS_OK;
  }
  const GMARK_Allocator * alloc = &st->cc->alloc;
  css_rope * rope = NULL;
  GMARK_CSS_Status status = GMARK_CSS_OK;
  if (creg->syntax->universal) {
    status = css_rope_from_text(alloc, creg->initial, creg->initial_len, false, &rope);
  }
  else {
    GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
    po.allocator = alloc;
    GMARK_CSS_Tree * tree = NULL;
    status = gmark_css_parse_component_values(creg->initial, creg->initial_len, &po, &tree, NULL);
    if (status != GMARK_CSS_OK) {
      return status;
    }
    GMARK_CSS_Match_Options mo = gmark_css_match_options_default();
    mo.allocator = alloc;
    bool matched = false;
    css_syn_match m;
    status = css_syntax_match(creg->syntax, creg->compiled, tree->values, tree->value_count, &mo, &matched, &m);
    if (status == GMARK_CSS_OK && !matched) {
      status = GMARK_CSS_E_INTERNAL; /* it matched when it was registered */
    }
    if (status == GMARK_CSS_OK) {
      GMARK_CSS_Value_Set * computed = NULL;
      if (m.set) {
        status = css_cv_by_type_with(st, m.set, creg->compiled ? creg->compiled[m.component] : NULL, 0, &computed);
      }
      if (status == GMARK_CSS_OK) {
        const GMARK_CSS_Value * root = computed ? gmark_css_value_set_root(computed) : NULL;
        if (root) {
          status = css_registered_rope(st, alloc, root, false, &rope);
        }
        else {
          status = css_rope_from_list(alloc, tree->values, tree->value_count, false, &rope);
        }
      }
      gmark_css_value_set_free(computed);
      gmark_css_value_set_free(m.set);
    }
    gmark_css_tree_free(tree);
  }
  if (status != GMARK_CSS_OK) {
    return status;
  }
  *out = css_cval_new(alloc, rope);
  css_rope_release(rope);
  return *out ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
}

GMARK_CSS_Status css_ereg_initial(css_state * st, const css_creg * creg, GMARK_CSS_Custom_Value ** out) {
  css_exact_numbers_enter();   /* as in the computation of a style: the value is read again from text on the way */
  const GMARK_CSS_Status status = ereg_initial(st, creg, out);
  css_exact_numbers_leave();
  return status;
}

struct css_regvals {
  GCU_Atomic_Int refs;
  GMARK_Allocator alloc;
  size_t n;
  GMARK_CSS_Custom_Value ** v;  ///< n values (retained), allocated with the struct
};

static css_regvals * regvals_new(const GMARK_Allocator * alloc, size_t n);

GMARK_CSS_Status css_ctx_make_regs(GMARK_CSS_Compute_Context * cc, css_state * st) {
  const size_t from_registry = gmark_css_registry_custom_count(cc->registry);
  const css_creg_store * rules = css_at_property_store(cc->rules);
  const css_creg_store * priv = css_at_property_private_store(cc->rules);
  const size_t from_rules = rules ? rules->count : 0;
  const size_t from_private = priv ? priv->count : 0;
  const size_t total = from_registry + from_rules + from_private;
  if (total == 0) {
    return GMARK_CSS_OK;
  }
  GMARK_Allocator a = cc->alloc;
  css_ereg * regs = gmark_allocator_calloc(&a, total, sizeof *regs);
  if (!regs) {
    return GMARK_CSS_E_OOM;
  }
  size_t n = 0;
  for (size_t i = 0; i < from_registry; i++) {
    regs[n++].creg = css_registry_creg_at(cc->registry, i);
  }
  for (size_t i = 0; i < from_rules; i++) {
    const css_creg * c = rules->items[i];
    if (!css_registry_find_creg(cc->registry, c->name, c->name_len, NULL)) { /* the caller's registration wins */
      regs[n++].creg = c;
    }
  }
  for (size_t i = 0; i < from_private; i++) {
    regs[n++].creg = priv->items[i];   /* the names are hidden ones: no caller's registration has one */
  }
  qsort(regs, n, sizeof *regs, ereg_cmp);
  cc->regs = regs;
  cc->nregs = n;
  for (size_t i = 0; i < n; i++) {
    const GMARK_CSS_Status status = css_ereg_initial(st, regs[i].creg, &regs[i].initial);
    if (status != GMARK_CSS_OK) {
      css_ctx_free_regs(cc);
      return status;
    }
  }
  cc->initial_regvals = regvals_new(&cc->alloc, n);
  if (!cc->initial_regvals) {
    css_ctx_free_regs(cc);
    return GMARK_CSS_E_OOM;
  }
  for (size_t i = 0; i < n; i++) {
    cc->initial_regvals->v[i] = gmark_css_custom_value_retain(regs[i].initial);
  }
  return GMARK_CSS_OK;
}

static css_regvals * regvals_new(const GMARK_Allocator * alloc, size_t n) {
  GMARK_Allocator a = *alloc;
  css_regvals * r = gmark_allocator_calloc(&a, 1, sizeof *r + (n ? n : 1) * sizeof *r->v);
  if (!r) {
    return NULL;
  }
  gcu_atomic_int_init(&r->refs, 1);
  r->alloc = a;
  r->n = n;
  void * tail = r + 1;   /* the array is allocated after the struct; converted through void so that no struct pointer becomes a pointer of another type */
  r->v = (GMARK_CSS_Custom_Value **)tail;
  return r;
}

css_regvals * css_regvals_retain(css_regvals * r) {
  if (r) {
    gcu_atomic_int_fetch_add(&r->refs, 1);
  }
  return r;
}

void css_regvals_release(css_regvals * r) {
  if (!r || gcu_atomic_int_fetch_sub(&r->refs, 1) != 1) {
    return;
  }
  for (size_t i = 0; i < r->n; i++) {
    gmark_css_custom_value_free(r->v[i]);
  }
  GMARK_Allocator a = r->alloc;
  gmark_allocator_free(&a, r);
}

const GMARK_CSS_Custom_Value * css_style_regval(const GMARK_CSS_Computed_Style * style, size_t index) {
  return style->regvals ? style->regvals->v[index] : NULL;
}

GMARK_CSS_Status css_style_set_regval(GMARK_CSS_Computed_Style * style, size_t index, const GMARK_CSS_Custom_Value * value) {
  css_regvals * cur = style->regvals;
  if (!cur) {
    return GMARK_CSS_E_INTERNAL;
  }
  if (cur->v[index] == value) {
    return GMARK_CSS_OK;
  }
  if (gcu_atomic_int_load(&cur->refs) > 1) {
    /* copy on write: this style is the only one that will change it (a style under computation is not yet shared) */
    css_regvals * own = regvals_new(&style->alloc, cur->n);
    if (!own) {
      return GMARK_CSS_E_OOM;
    }
    for (size_t i = 0; i < cur->n; i++) {
      own->v[i] = gmark_css_custom_value_retain(cur->v[i]);
    }
    css_regvals_release(cur);
    style->regvals = own;
    cur = own;
  }
  gmark_css_custom_value_free(cur->v[index]);
  cur->v[index] = gmark_css_custom_value_retain(value);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_style_init_regvals(GMARK_CSS_Computed_Style * style, const GMARK_CSS_Computed_Style * parent, bool every_inherits) {
  const GMARK_CSS_Compute_Context * cc = style->cc;
  if (!cc->nregs) {
    return GMARK_CSS_OK;
  }
  if (parent && parent->regvals) {
    /* the parent's array, where it is what this style would start as: no registered value to change */
    bool same = true;
    for (size_t i = 0; i < cc->nregs && same; i++) {
      const css_ereg * e = &cc->regs[i];
      same = parent->regvals->v[i] == (e->creg->inherits || every_inherits ? parent->regvals->v[i] : e->initial);
    }
    if (same) {
      style->regvals = css_regvals_retain(parent->regvals);
      return GMARK_CSS_OK;
    }
  }
  else if (cc->initial_regvals) {
    style->regvals = css_regvals_retain(cc->initial_regvals);
    return GMARK_CSS_OK;
  }
  style->regvals = regvals_new(&style->alloc, cc->nregs);
  if (!style->regvals) {
    return GMARK_CSS_E_OOM;
  }
  for (size_t i = 0; i < cc->nregs; i++) {
    const css_ereg * e = &cc->regs[i];
    const GMARK_CSS_Custom_Value * v = ((e->creg->inherits || every_inherits) && parent && parent->regvals) ? parent->regvals->v[i] : e->initial;
    style->regvals->v[i] = gmark_css_custom_value_retain(v);
  }
  return GMARK_CSS_OK;
}

/* ---- a style's custom properties ---------------------------------------------------------------------- */

static size_t present_regs(const GMARK_CSS_Computed_Style * style) {
  size_t n = 0;
  if (style->regvals) {
    for (size_t i = 0; i < style->cc->nregs; i++) {
      n += style->regvals->v[i] != NULL;
    }
  }
  return n;
}

/// The private properties of a style (css_private_internal.h) are custom properties with names that begin `--` and a code point no author's name has, so they are one run of the names' order. Where
/// that run begins in the order of every name a style has (`*first`) and how many names it holds (`*count`), registered values and the others together: the properties a caller sees are the
/// others, and an index it gives is moved past the run.
static void private_run(const GMARK_CSS_Computed_Style * style, size_t * first, size_t * count) {
  static const char lo[] = "--" CSS_PRIV_MARK;
  static const char hi[] = "--\xF4\x8F\xBF\xBE";
  const size_t lo_len = sizeof lo - 1;
  size_t before = css_cmap_rank(style->custom, lo, lo_len);
  size_t inside = css_cmap_rank(style->custom, hi, lo_len) - before;
  if (style->regvals) {
    for (size_t i = 0; i < style->cc->nregs; i++) {
      if (!style->regvals->v[i]) {
        continue;
      }
      const css_creg * c = style->cc->regs[i].creg;
      if (css_priv_hidden(c->name, c->name_len)) {
        inside++;
      }
      else if (c->name_len < lo_len ? memcmp(c->name, lo, c->name_len) <= 0 : memcmp(c->name, lo, lo_len) < 0) {
        before++;
      }
    }
  }
  *first = before;
  *count = inside;
}

static size_t raw_count(const GMARK_CSS_Computed_Style * style) {
  return css_cmap_count(style->custom) + present_regs(style);
}

static bool raw_at(const GMARK_CSS_Computed_Style * style, size_t index, GMARK_CSS_String * name, const GMARK_CSS_Custom_Value ** value) {
  size_t before = 0; /* the registered values that come before the place `index` asks for */
  size_t k = 0;      /* the registered value being looked at, among those that are present */
  if (style->regvals) {
    for (size_t i = 0; i < style->cc->nregs; i++) {
      if (!style->regvals->v[i]) {
        continue;
      }
      const css_creg * c = style->cc->regs[i].creg;
      const size_t pos = css_cmap_rank(style->custom, c->name, c->name_len) + k;
      if (pos == index) {
        if (name) {
          name->data = c->name;
          name->length = c->name_len;
        }
        if (value) {
          *value = style->regvals->v[i];
        }
        return true;
      }
      if (pos > index) {
        break;
      }
      before++;
      k++;
    }
  }
  const char * n = NULL;
  size_t length = 0;
  if (index < before || !css_cmap_at(style->custom, index - before, &n, &length, value)) {
    return false;
  }
  if (name) {
    name->data = n;
    name->length = length;
  }
  return true;
}

/* ---- the digest of a style's custom properties (css_digest.h) ------------------------------------------ */

/* The text of a value as the dump writes it: a line break is the white space it is. */
static GMARK_Tree_Status hash_text(void * user, const char * data, size_t n) {
  GSEC_Sha256 * ctx = user;
  char buf[256];
  while (n) {
    const size_t m = n < sizeof buf ? n : sizeof buf;
    for (size_t i = 0; i < m; i++) {
      buf[i] = data[i] == '\n' || data[i] == '\r' || data[i] == '\f' ? ' ' : data[i];
    }
    if (gsec_sha256_update(ctx, buf, m) != GSEC_OK) {
      return GMARK_TREE_E_OOM;
    }
    data += m;
    n -= m;
  }
  return GMARK_TREE_OK;
}

/// The SHA-256 of the marks and the text of a value, made once and kept in it (values are shared by every style that inherits them).
static GMARK_CSS_Status value_hash(const GMARK_CSS_Custom_Value * value, uint32_t words[CSS_DIGEST_LANES], size_t * work) {
  if (css_digest_cache_get(&value->hash, words)) {
    return GMARK_CSS_OK;
  }
  GSEC_Sha256 ctx;
  const unsigned char marks[2] = {(unsigned char)(value->assumed >> 8), (unsigned char)value->assumed};
  if (gsec_sha256_init(&ctx) != GSEC_OK || gsec_sha256_update(&ctx, marks, sizeof marks) != GSEC_OK) {
    return GMARK_CSS_E_INTERNAL;
  }
  GMARK_Tree_Sink sink;
  memset(&sink, 0, sizeof sink);
  sink.user = &ctx;
  sink.write = hash_text;
  const GMARK_CSS_Status st = gmark_css_custom_value_write(value, &sink);
  if (st != GMARK_CSS_OK) {
    return st == GMARK_CSS_E_WRITE ? GMARK_CSS_E_INTERNAL : st;
  }
  size_t el = 0;
  const char * exact = css_rope_exact(value->rope, &el);
  if (exact && (gsec_sha256_update(&ctx, "", 1) != GSEC_OK || gsec_sha256_update(&ctx, exact, el) != GSEC_OK)) {
    return GMARK_CSS_E_INTERNAL;   /* (after a zero byte, which no text of a value has) */
  }
  unsigned char hash[GSEC_SHA256_DIGEST_LEN];
  if (gsec_sha256_final(&ctx, hash) != GSEC_OK) {
    return GMARK_CSS_E_INTERNAL;
  }
  for (int i = 0; i < CSS_DIGEST_LANES; i++) {
    const unsigned char * b = hash + 4 * i;
    words[i] = (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
  }
  css_digest_cache_put((css_digest_cache *)&value->hash, words);
  if (work) {
    (*work)++;
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_custom_entry_digest(const char * name, size_t length, const GMARK_CSS_Custom_Value * value, css_digest * out, size_t * work) {
  uint32_t words[CSS_DIGEST_LANES];
  const GMARK_CSS_Status st = value_hash(value, words, work);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  unsigned char size[8];
  for (int i = 0; i < 8; i++) {
    size[i] = (unsigned char)((uint64_t)length >> (56 - 8 * i));
  }
  unsigned char bytes[4 * CSS_DIGEST_LANES];
  for (int i = 0; i < 4 * CSS_DIGEST_LANES; i++) {
    bytes[i] = (unsigned char)(words[i / 4] >> (24 - 8 * (i % 4)));
  }
  GSEC_Sha256 ctx;
  unsigned char hash[GSEC_SHA256_DIGEST_LEN];
  if (gsec_sha256_init(&ctx) != GSEC_OK || gsec_sha256_update(&ctx, size, sizeof size) != GSEC_OK || gsec_sha256_update(&ctx, name, length) != GSEC_OK ||
      gsec_sha256_update(&ctx, bytes, sizeof bytes) != GSEC_OK || gsec_sha256_final(&ctx, hash) != GSEC_OK) {
    return GMARK_CSS_E_INTERNAL;
  }
  css_digest_entry(hash, out);
  return GMARK_CSS_OK;
}

/// Where the private properties are among the names of the map alone: `*lo` to `*hi - 1`.
static void private_in_map(const GMARK_CSS_Computed_Style * style, size_t * lo, size_t * hi) {
  static const char first[] = "--" CSS_PRIV_MARK;
  static const char last[] = "--\xF4\x8F\xBF\xBE";
  *lo = css_cmap_rank(style->custom, first, sizeof first - 1);
  *hi = css_cmap_rank(style->custom, last, sizeof first - 1);
}

/// The names of the map that are `first` to `last - 1`, without the private ones.
static GMARK_CSS_Status map_digest(const GMARK_CSS_Computed_Style * style, size_t first, size_t last, size_t lo, size_t hi, css_digest * digest, size_t * work) {
  GMARK_CSS_Status st = css_cmap_digest(style->custom, first, last < lo ? last : lo, digest, work);
  if (st == GMARK_CSS_OK) {
    st = css_cmap_digest(style->custom, first > hi ? first : hi, last, digest, work);
  }
  return st;
}

GMARK_CSS_Status css_style_custom_digest(const GMARK_CSS_Computed_Style * style, css_digest * out, size_t * work) {
  memset(out, 0, sizeof *out);
  size_t lo = 0, hi = 0;
  private_in_map(style, &lo, &hi);
  size_t at = 0; /* the names of the map before this one are in */
  GMARK_CSS_Status st = GMARK_CSS_OK;
  /* the registered values are apart, in the order of their names; each goes between the names of the map before and after it */
  for (size_t i = 0; st == GMARK_CSS_OK && style->regvals && i < style->cc->nregs; i++) {
    const GMARK_CSS_Custom_Value * value = style->regvals->v[i];
    const css_creg * c = style->cc->regs[i].creg;
    if (!value || css_priv_hidden(c->name, c->name_len)) {
      continue;
    }
    const size_t before = css_cmap_rank(style->custom, c->name, c->name_len);
    st = map_digest(style, at, before, lo, hi, out, work);
    at = before;
    css_digest one;
    if (st == GMARK_CSS_OK) {
      st = css_custom_entry_digest(c->name, c->name_len, value, &one, work);
    }
    if (st == GMARK_CSS_OK) {
      css_digest_append(out, &one);
    }
  }
  if (st == GMARK_CSS_OK) {
    st = map_digest(style, at, css_cmap_count(style->custom), lo, hi, out, work);
  }
  return st;
}

uint16_t css_style_custom_assumed(const GMARK_CSS_Computed_Style * style) {
  size_t lo = 0, hi = 0;
  private_in_map(style, &lo, &hi);
  uint16_t mask = (uint16_t)(css_cmap_assumed(style->custom, 0, lo) | css_cmap_assumed(style->custom, hi, css_cmap_count(style->custom)));
  for (size_t i = 0; style->regvals && i < style->cc->nregs; i++) {
    if (style->regvals->v[i] && !css_priv_hidden(style->cc->regs[i].creg->name, style->cc->regs[i].creg->name_len)) {
      mask |= style->regvals->v[i]->assumed;
    }
  }
  return mask;
}

size_t gmark_css_computed_custom_count(const GMARK_CSS_Computed_Style * style) {
  if (!style) {
    return 0;
  }
  size_t first = 0, hidden = 0;
  private_run(style, &first, &hidden);
  return raw_count(style) - hidden;
}

bool gmark_css_computed_custom_at(const GMARK_CSS_Computed_Style * style, size_t index, GMARK_CSS_String * name, const GMARK_CSS_Custom_Value ** value) {
  if (!style) {
    return false;
  }
  size_t first = 0, hidden = 0;
  private_run(style, &first, &hidden);
  return raw_at(style, index < first ? index : index + hidden, name, value);
}

bool gmark_css_computed_custom_find(const GMARK_CSS_Computed_Style * style, const char * name, size_t length, const GMARK_CSS_Custom_Value ** value) {
  if (!style || !name || css_priv_hidden(name, length)) {
    return false;
  }
  size_t index = 0;
  const GMARK_CSS_Custom_Value * v;
  if (style->cc->nregs && css_ctx_find_reg(style->cc, name, length, &index)) {
    v = css_style_regval(style, index);
  }
  else {
    v = css_cmap_find(style->custom, name, length);
  }
  if (!v) {
    return false;
  }
  if (value) {
    *value = v;
  }
  return true;
}

/* ---- the syntaxes of attr() --------------------------------------------------------------------------------- */

#define SYNTAX_CACHE_MAX 256

GMARK_CSS_Status css_ctx_syntax(const GMARK_CSS_Compute_Context * cc, const char * text, size_t length, const css_compiled_syntax ** out, bool * temporary) {
  GMARK_CSS_Compute_Context * c = (GMARK_CSS_Compute_Context *)cc;
  *temporary = false;
  GCU_MUTEX_LOCK(c->syntax_lock);
  for (size_t i = 0; i < c->nsyntax; i++) {
    if (c->syntax_cache[i]->len == length && memcmp(c->syntax_cache[i]->text, text, length) == 0) {
      *out = c->syntax_cache[i];
      GCU_MUTEX_UNLOCK(c->syntax_lock);
      return GMARK_CSS_OK;
    }
  }
  GCU_MUTEX_UNLOCK(c->syntax_lock);
  css_compiled_syntax * made = NULL;
  const GMARK_CSS_Status st = css_registry_compile_syntax(cc->registry, text, length, &made);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GCU_MUTEX_LOCK(c->syntax_lock);
  for (size_t i = 0; i < c->nsyntax; i++) {
    if (c->syntax_cache[i]->len == length && memcmp(c->syntax_cache[i]->text, text, length) == 0) {
      /* another thread made it first */
      *out = c->syntax_cache[i];
      GCU_MUTEX_UNLOCK(c->syntax_lock);
      css_compiled_syntax_free(made);
      return GMARK_CSS_OK;
    }
  }
  if (c->nsyntax < SYNTAX_CACHE_MAX && length <= 4096 && c->syntax_bytes + length <= ((size_t)1 << 20)) {
    if (c->nsyntax == c->capsyntax) {
      GMARK_Allocator a = c->alloc;
      const size_t cap = c->capsyntax ? c->capsyntax * 2 : 16;
      css_compiled_syntax ** g = gmark_allocator_realloc(&a, c->syntax_cache, cap * sizeof *g);
      if (g) {
        c->syntax_cache = g;
        c->capsyntax = cap;
      }
    }
    if (c->nsyntax < c->capsyntax) {
      c->syntax_cache[c->nsyntax++] = made;
      c->syntax_bytes += length;
      *out = made;
      GCU_MUTEX_UNLOCK(c->syntax_lock);
      return GMARK_CSS_OK;
    }
  }
  GCU_MUTEX_UNLOCK(c->syntax_lock);
  *temporary = true;
  *out = made;
  return GMARK_CSS_OK;
}
