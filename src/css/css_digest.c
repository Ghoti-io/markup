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
 * The digest of a sequence, made from the digests of its parts (css_digest.h).
 */

#include "css_digest.h"

#include <ghoti.io/cutil/once.h>
#include <ghoti.io/security/random.h>

#include <string.h>

#define PRIME 2147483647u
#define POWERS 48

enum {
  EMPTY = 0,
  WRITING = 1,
  KEPT = 2,
};

static GCU_Once drawn = GCU_ONCE_INIT;
static bool draw_failed;
static uint32_t power[POWERS][CSS_DIGEST_LANES]; /* power[k][i] is x_i^(2^k) */

static uint32_t times(uint32_t a, uint32_t b) {
  const uint64_t p = (uint64_t)a * b;
  uint64_t r = (p & PRIME) + (p >> 31);
  return (uint32_t)(r >= PRIME ? r - PRIME : r);
}

static void draw(void) {
  uint32_t x[CSS_DIGEST_LANES];
  draw_failed = gsec_random_bytes(x, sizeof x, NULL) != GSEC_OK;
  if (draw_failed) {
    return;
  }
  for (int i = 0; i < CSS_DIGEST_LANES; i++) {
    power[0][i] = 2u + x[i] % (PRIME - 3u); /* not 0, 1 or -1, whose powers repeat at once */
  }
  for (int k = 1; k < POWERS; k++) {
    for (int i = 0; i < CSS_DIGEST_LANES; i++) {
      power[k][i] = times(power[k - 1][i], power[k - 1][i]);
    }
  }
}

GMARK_CSS_Status css_digest_ready(void) {
  return gcu_once(&drawn, draw) == 0 && !draw_failed ? GMARK_CSS_OK : GMARK_CSS_E_INTERNAL;
}

void css_digest_cache_init(css_digest_cache * cache) {
  gcu_atomic_int_init(&cache->state, EMPTY);
}

bool css_digest_cache_get(const css_digest_cache * cache, uint32_t lane[CSS_DIGEST_LANES]) {
  if (gcu_atomic_int_load(&cache->state) != KEPT) {
    return false;
  }
  memcpy(lane, cache->lane, sizeof cache->lane);
  return true;
}

void css_digest_cache_put(css_digest_cache * cache, const uint32_t lane[CSS_DIGEST_LANES]) {
  int32_t expected = EMPTY;
  if (!gcu_atomic_int_compare_exchange(&cache->state, &expected, WRITING)) {
    return;
  }
  memcpy(cache->lane, lane, sizeof cache->lane);
  gcu_atomic_int_store(&cache->state, KEPT);
}

void css_digest_entry(const unsigned char hash[32], css_digest * out) {
  for (int i = 0; i < CSS_DIGEST_LANES; i++) {
    const unsigned char * b = hash + 4 * i;
    const uint32_t v = (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
    out->lane[i] = v % PRIME;
  }
  out->n = 1;
}

void css_digest_push(css_digest * digest, const uint32_t lane[CSS_DIGEST_LANES]) {
  for (int i = 0; i < CSS_DIGEST_LANES; i++) {
    const uint32_t sum = times(digest->lane[i], power[0][i]) + lane[i]; /* both below 2^31: no overflow */
    digest->lane[i] = sum >= PRIME ? sum - PRIME : sum;
  }
  digest->n++;
}

void css_digest_append(css_digest * digest, const css_digest * tail) {
  for (int i = 0; i < CSS_DIGEST_LANES; i++) {
    uint32_t v = digest->lane[i];
    size_t n = tail->n;
    for (int k = 0; v && n && k < POWERS; k++, n >>= 1) {
      if (n & 1) {
        v = times(v, power[k][i]);
      }
    }
    const uint32_t sum = v + tail->lane[i];
    digest->lane[i] = sum >= PRIME || sum < v ? sum - PRIME : sum;
  }
  digest->n += tail->n;
}
