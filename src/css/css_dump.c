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

static GMARK_CSS_Status dump_to(const GMARK_CSS_Computed_Style * style, const GMARK_Tree_Sink * sink, bool with_customs) {
  GMARK_Allocator a = style->alloc;
  size_t count = 0;
  for (size_t i = 0; i < style->n; i++) {
    if (css_style_visible(style, i)) {
      count++;
    }
  }
  named * props = gmark_allocator_malloc(&a, (count ? count : 1) * sizeof *props);
  if (!props) {
    return GMARK_CSS_E_OOM;
  }
  size_t k = 0;
  for (size_t i = 0; i < style->n; i++) {
    if (css_style_visible(style, i)) {
      props[k].name = style->cc->meta[i].name;
      props[k].length = style->cc->meta[i].name_length;
      props[k].index = i;
      k++;
    }
  }
  qsort(props, count, sizeof *props, by_name);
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
  const size_t customs = with_customs ? gmark_css_computed_custom_count(style) : 0;
  size_t pi = 0, ci = 0;
  GMARK_CSS_String cname = {NULL, 0};
  const GMARK_CSS_Custom_Value * cvalue = NULL;
  bool have = false; /* cname and cvalue are the ci'th custom property */
  while (st == GMARK_CSS_OK && (pi < count || ci < customs)) {
    if (ci < customs && !have) {
      have = gmark_css_computed_custom_at(style, ci, &cname, &cvalue);
      if (!have) {
        ci = customs;
      }
    }
    bool custom = false;
    if (have) {
      named x = {cname.data, cname.length, 0};
      custom = pi >= count || by_name(&x, &props[pi]) < 0;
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
      const named * p = &props[pi++];
      st = put(sink, p->name, p->length);
      if (st == GMARK_CSS_OK) {
        st = put(sink, ": ", 2);
      }
      const GMARK_CSS_Value * root = gmark_css_value_set_root(style->vals[p->index]);
      if (st == GMARK_CSS_OK && root) {
        st = gmark_css_serialize_value(root, NULL, sink);
      }
    }
    if (st == GMARK_CSS_OK) {
      st = put(sink, "\n", 1);
    }
  }
  gmark_allocator_free(&a, props);
  return st;
}

GMARK_CSS_Status gmark_css_computed_dump(const GMARK_CSS_Computed_Style * style, const GMARK_Tree_Sink * sink) {
  if (!style || !sink || !sink->write) {
    return GMARK_CSS_E_INVALID;
  }
  return dump_to(style, sink, true);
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
  const GMARK_CSS_Status st = dump_to(style, &sink, true);
  css_exact_numbers_leave();
  if (st != GMARK_CSS_OK) {
    return st == GMARK_CSS_E_WRITE ? GMARK_CSS_E_INTERNAL : st;
  }
  if (gsec_sha256_final(&h.ctx, hash) != GSEC_OK) {
    return GMARK_CSS_E_INTERNAL;
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_style_version_hash(const GMARK_CSS_Computed_Style * style, unsigned char hash[GMARK_CSS_COMPUTED_HASH_LENGTH], size_t * work) {
  GMARK_CSS_Status st = css_digest_ready();
  if (st != GMARK_CSS_OK) {
    return st;
  }
  css_digest customs;
  st = css_style_custom_digest(style, &customs, work);
  if (st != GMARK_CSS_OK) {
    return st;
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
  css_exact_numbers_enter();
  st = dump_to(style, &sink, false);
  css_exact_numbers_leave();
  if (st != GMARK_CSS_OK) {
    return st == GMARK_CSS_E_WRITE ? GMARK_CSS_E_INTERNAL : st;
  }
  unsigned char tail[8 + 4 * CSS_DIGEST_LANES];
  for (int i = 0; i < 8; i++) {
    tail[i] = (unsigned char)((uint64_t)customs.n >> (56 - 8 * i));
  }
  for (int i = 0; i < 4 * CSS_DIGEST_LANES; i++) {
    tail[8 + i] = (unsigned char)(customs.lane[i / 4] >> (24 - 8 * (i % 4)));
  }
  if (gsec_sha256_update(&h.ctx, tail, sizeof tail) != GSEC_OK || gsec_sha256_final(&h.ctx, hash) != GSEC_OK) {
    return GMARK_CSS_E_INTERNAL;
  }
  return css_style_fold_assumed(style, hash);
}
