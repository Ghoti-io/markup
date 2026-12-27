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
 * The canonical dump of a computed style and its SHA-256 (css_computed.h).
 */

#include "css_compute_internal.h"
#include "css_shorthand_internal.h"

#include <ghoti.io/security/sha256.h>
#include <ghoti.io/markup/css/css_registry.h>

#include <stdlib.h>
#include <string.h>

typedef struct {
  const char * name;
  size_t length;
  size_t index;
} named;

static int by_name(const void * x, const void * y) {
  const named * a = x;
  const named * b = y;
  const size_t n = a->length < b->length ? a->length : b->length;
  const int c = n ? memcmp(a->name, b->name, n) : 0;
  if (c != 0) {
    return c;
  }
  return a->length < b->length ? -1 : a->length > b->length ? 1 : 0;
}

static GMARK_CSS_Status put(const GMARK_Tree_Sink * sink, const char * data, size_t n) {
  if (n == 0) {
    return GMARK_CSS_OK;
  }
  return sink->write(sink->user, data, n) == GMARK_TREE_OK ? GMARK_CSS_OK : GMARK_CSS_E_WRITE;
}

/* The dump is one line for each property, and a custom property keeps the white space it was written with, which can hold a line break (a white space token
   is any run of them). A line break in a value is the white space it is, so the value is written with a space for each: the same tokens. */
typedef struct {
  const GMARK_Tree_Sink * out;
} flat_sink;

static GMARK_Tree_Status flat_write(void * user, const char * data, size_t n) {
  const flat_sink * f = user;
  char buf[256];
  while (n) {
    const size_t m = n < sizeof buf ? n : sizeof buf;
    for (size_t i = 0; i < m; i++) {
      buf[i] = data[i] == '\n' || data[i] == '\r' || data[i] == '\f' ? ' ' : data[i];
    }
    const GMARK_Tree_Status st = f->out->write(f->out->user, buf, m);
    if (st != GMARK_TREE_OK) {
      return st;
    }
    data += m;
    n -= m;
  }
  return GMARK_TREE_OK;
}

bool css_context_order_names(GMARK_CSS_Compute_Context * cc) {
  css_digest_cache_init(&cc->names);
  GMARK_Allocator a = cc->alloc;
  const size_t n = cc->nprops ? cc->nprops : 1;
  named * props = gmark_allocator_malloc(&a, n * sizeof *props);
  cc->by_name = gmark_allocator_malloc(&a, n * sizeof *cc->by_name);
  if (!props || !cc->by_name) {
    gmark_allocator_free(&a, props);
    return false;   /* (the context frees `by_name`) */
  }
  const bool overridden = gmark_css_registry_override_count(cc->registry) != 0;
  size_t count = 0;
  for (size_t i = 0; i < cc->nprops; i++) {
    const css_pmeta * m = &cc->meta[i];
    if (m->shorthand || m->alias_of) {
      continue;   /* they have no value of their own in a style */
    }
    if (overridden && gmark_css_registry_find_property(cc->registry, m->name, m->name_length) != (GMARK_CSS_Property_Id)(i + 1)) {
      continue;   /* as css_style_visible() */
    }
    props[count++] = (named){m->name, m->name_length, i};
  }
  qsort(props, count, sizeof *props, by_name);
  for (size_t k = 0; k < count; k++) {
    cc->by_name[k] = (uint32_t)props[k].index;
  }
  cc->nby_name = count;
  gmark_allocator_free(&a, props);
  return true;
}

static GMARK_CSS_Status dump_to(const GMARK_CSS_Computed_Style * style, const GMARK_Tree_Sink * sink) {
  const GMARK_CSS_Compute_Context * cc = style->cc;
  const char * pin = gmark_css_registry_pin_commit();
  GMARK_CSS_Status st = GMARK_CSS_OK;
  {
    static const char first[] = "css-computed 5\nregistry ";
    /* the version in the first line is the header's: a change of one is a change of the other */
    _Static_assert(GMARK_CSS_COMPUTED_DUMP_VERSION == 5, "the first line of the dump names the version");
    st = put(sink, first, sizeof first - 1);
    if (st == GMARK_CSS_OK) {
      st = put(sink, pin ? pin : "", pin ? strlen(pin) : 0);
    }
    if (st == GMARK_CSS_OK) {
      st = put(sink, "\n", 1);
    }
    /* the one thing a style knows that its values do not say: `display` was `-webkit-box` and now reads `flow-root` or `inline-block` (css_compute_algo.c) */
    static const char clamp[] = "(vertical-webkit-box)\n";
    if (st == GMARK_CSS_OK && style->legacy_clamp) {
      st = put(sink, clamp, sizeof clamp - 1);
    }
    /* and the other: the `display` of a floated or positioned box before it was blockified */
    if (st == GMARK_CSS_OK && style->static_display) {
      static const char head[] = "(static-display ";
      st = put(sink, head, sizeof head - 1);
      if (st == GMARK_CSS_OK) {
        st = gmark_css_serialize_value(gmark_css_value_set_root(style->static_display), NULL, sink);
      }
      if (st == GMARK_CSS_OK) {
        st = put(sink, ")\n", 2);
      }
    }
  }
  const size_t customs = gmark_css_computed_custom_count(style);
  size_t pi = 0, ci = 0;
  GMARK_CSS_String cname = {NULL, 0};
  const GMARK_CSS_Custom_Value * cvalue = NULL;
  bool have = false; /* cname and cvalue are the ci'th custom property */
  while (st == GMARK_CSS_OK) {
    while (pi < cc->nby_name && !style->vals[cc->by_name[pi]]) {
      pi++;
    }
    if (pi >= cc->nby_name && ci >= customs) {
      break;
    }
    if (ci < customs && !have) {
      have = gmark_css_computed_custom_at(style, ci, &cname, &cvalue);
      if (!have) {
        ci = customs;
        continue;
      }
    }
    const css_pmeta * m = pi < cc->nby_name ? &cc->meta[cc->by_name[pi]] : NULL;
    bool custom = false;
    if (have) {
      const named x = {cname.data, cname.length, 0};
      const named y = {m ? m->name : NULL, m ? m->name_length : 0, 0};
      custom = !m || by_name(&x, &y) < 0;
    }
    if (custom) {
      ci++;
      have = false;
      st = put(sink, cname.data, cname.length);
      if (st == GMARK_CSS_OK) {
        st = put(sink, ": ", 2);
      }
      if (st == GMARK_CSS_OK) {
        flat_sink f = {sink};
        GMARK_Tree_Sink flat = *sink;
        flat.user = &f;
        flat.write = flat_write;
        st = gmark_css_custom_value_write(cvalue, &flat);
      }
    }
    else {
      const GMARK_CSS_Value * root = gmark_css_value_set_root(style->vals[cc->by_name[pi++]]);
      st = put(sink, m->name, m->name_length);
      if (st == GMARK_CSS_OK) {
        st = put(sink, ": ", 2);
      }
      if (st == GMARK_CSS_OK && root) {
        st = gmark_css_serialize_value(root, NULL, sink);
      }
    }
    if (st == GMARK_CSS_OK) {
      st = put(sink, "\n", 1);
    }
  }
  return st;
}

GMARK_CSS_Status gmark_css_computed_dump(const GMARK_CSS_Computed_Style * style, const GMARK_Tree_Sink * sink) {
  if (!style || !sink || !sink->write) {
    return GMARK_CSS_E_INVALID;
  }
  return dump_to(style, sink);
}

typedef struct {
  GSEC_Sha256 ctx;
  bool failed;
} hasher;

static GMARK_Tree_Status hash_write(void * user, const char * data, size_t n) {
  hasher * h = user;
  if (gsec_sha256_update(&h->ctx, data, n) != GSEC_OK) {
    h->failed = true;
    return GMARK_TREE_E_OOM;
  }
  return GMARK_TREE_OK;
}

GMARK_CSS_Status gmark_css_computed_hash(const GMARK_CSS_Computed_Style * style, unsigned char hash[GMARK_CSS_COMPUTED_HASH_LENGTH]) {
  if (!style || !hash) {
    return GMARK_CSS_E_INVALID;
  }
  hasher h;
  h.failed = false;
  if (gsec_sha256_init(&h.ctx) != GSEC_OK) {
    return GMARK_CSS_E_INTERNAL;
  }
  GMARK_Tree_Sink sink;
  memset(&sink, 0, sizeof sink);
  sink.user = &h;
  sink.write = hash_write;
  css_exact_numbers_enter();   /* two styles that differ in a digit the dump does not show have two hashes */
  const GMARK_CSS_Status st = dump_to(style, &sink);
  css_exact_numbers_leave();
  if (st != GMARK_CSS_OK) {
    return st == GMARK_CSS_E_WRITE ? GMARK_CSS_E_INTERNAL : st;
  }
  if (gsec_sha256_final(&h.ctx, hash) != GSEC_OK) {
    return GMARK_CSS_E_INTERNAL;
  }
  return GMARK_CSS_OK;
}

/// End a SHA-256 as an entry of a sequence, and keep it.
static GMARK_CSS_Status keep_entry(GSEC_Sha256 * ctx, const css_digest_cache * cache, uint32_t lane[CSS_DIGEST_LANES]) {
  unsigned char hash[GSEC_SHA256_DIGEST_LEN];
  if (gsec_sha256_final(ctx, hash) != GSEC_OK) {
    return GMARK_CSS_E_INTERNAL;
  }
  css_digest one;
  css_digest_entry(hash, &one);
  memcpy(lane, one.lane, sizeof one.lane);
  css_digest_cache_put((css_digest_cache *)cache, lane);
  return GMARK_CSS_OK;
}

/// The digest of a value of a style: of the text gmark_css_computed_hash() has for it. The caller is in css_exact_numbers_enter().
static GMARK_CSS_Status value_digest(const GMARK_CSS_Value_Set * set, uint32_t lane[CSS_DIGEST_LANES], size_t * work) {
  if (css_digest_cache_get(&set->digest, lane)) {
    return GMARK_CSS_OK;
  }
  hasher h;
  h.failed = false;
  if (gsec_sha256_init(&h.ctx) != GSEC_OK) {
    return GMARK_CSS_E_INTERNAL;
  }
  GMARK_Tree_Sink sink;
  memset(&sink, 0, sizeof sink);
  sink.user = &h;
  sink.write = hash_write;
  const GMARK_CSS_Value * root = gmark_css_value_set_root(set);
  const GMARK_CSS_Status st = root ? gmark_css_serialize_value(root, NULL, &sink) : GMARK_CSS_OK;
  if (st != GMARK_CSS_OK) {
    return st == GMARK_CSS_E_WRITE ? GMARK_CSS_E_INTERNAL : st;
  }
  if (set->html_align) {
    hash_write(&h, "\0html", 5);
  }
  if (work) {
    (*work)++;
  }
  return keep_entry(&h.ctx, &set->digest, lane);
}

/// The digest of the names the values are in the order of: two contexts of one document may be of registries that have other properties.
static GMARK_CSS_Status names_digest(const GMARK_CSS_Compute_Context * cc, uint32_t lane[CSS_DIGEST_LANES]) {
  if (css_digest_cache_get(&cc->names, lane)) {
    return GMARK_CSS_OK;
  }
  GSEC_Sha256 ctx;
  bool ok = gsec_sha256_init(&ctx) == GSEC_OK;
  for (size_t k = 0; ok && k < cc->nby_name; k++) {
    const css_pmeta * m = &cc->meta[cc->by_name[k]];
    ok = gsec_sha256_update(&ctx, m->name, m->name_length) == GSEC_OK && gsec_sha256_update(&ctx, "\n", 1) == GSEC_OK;
  }
  return ok ? keep_entry(&ctx, &cc->names, lane) : GMARK_CSS_E_INTERNAL;
}

/// The numbers of a digest as bytes in one order on every machine.
static void lanes_out(const uint32_t lane[CSS_DIGEST_LANES], unsigned char out[4 * CSS_DIGEST_LANES]) {
  for (int i = 0; i < 4 * CSS_DIGEST_LANES; i++) {
    out[i] = (unsigned char)(lane[i / 4] >> (24 - 8 * (i % 4)));
  }
}

/* What gmark_css_computed_dump() writes, taken apart: the names, the values in the order of the names, the custom properties, and the two things it says beside them. */
GMARK_CSS_Status css_style_version_hash(const GMARK_CSS_Computed_Style * style, unsigned char hash[GMARK_CSS_COMPUTED_HASH_LENGTH], size_t * customs, size_t * values) {
  static const uint32_t absent[CSS_DIGEST_LANES] = {0};
  const GMARK_CSS_Compute_Context * cc = style->cc;
  GMARK_CSS_Status st = css_digest_ready();
  css_digest own, all;
  memset(&all, 0, sizeof all);
  if (st == GMARK_CSS_OK) {
    st = css_style_custom_digest(style, &own, customs);
  }
  if (st != GMARK_CSS_OK) {
    return st;
  }
  uint32_t names[CSS_DIGEST_LANES], lane[CSS_DIGEST_LANES];
  st = names_digest(cc, names);
  css_exact_numbers_enter();   /* two styles that differ in a digit the dump does not show have two versions */
  for (size_t k = 0; st == GMARK_CSS_OK && k < cc->nby_name; k++) {
    const GMARK_CSS_Value_Set * set = style->vals[cc->by_name[k]];
    if (!set) {
      css_digest_push(&all, absent);
      continue;
    }
    st = value_digest(set, lane, values);
    if (st == GMARK_CSS_OK) {
      css_digest_push(&all, lane);
    }
  }
  unsigned char tail[12 * CSS_DIGEST_LANES + 8 + 2 + 4 * CSS_DIGEST_LANES];
  memset(tail, 0, sizeof tail);
  unsigned char * at = tail + 12 * CSS_DIGEST_LANES;
  at[8] = style->legacy_clamp;
  at[9] = style->static_display != NULL;
  if (st == GMARK_CSS_OK && style->static_display) {
    st = value_digest(style->static_display, lane, values);
    lanes_out(lane, at + 10);
  }
  css_exact_numbers_leave();
  if (st != GMARK_CSS_OK) {
    return st;
  }
  lanes_out(names, tail);
  lanes_out(all.lane, tail + 4 * CSS_DIGEST_LANES);
  lanes_out(own.lane, tail + 8 * CSS_DIGEST_LANES);
  for (int i = 0; i < 8; i++) {
    at[i] = (unsigned char)((uint64_t)own.n >> (56 - 8 * i));
  }
  GSEC_Sha256 ctx;
  if (gsec_sha256_init(&ctx) != GSEC_OK || gsec_sha256_update(&ctx, tail, sizeof tail) != GSEC_OK || gsec_sha256_final(&ctx, hash) != GSEC_OK) {
    return GMARK_CSS_E_INTERNAL;
  }
  return css_style_fold_assumed(style, hash);
}
