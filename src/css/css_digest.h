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
 * The digest of a *sequence* that can be made from the digests of its parts. Private.
 *
 * What styles share is digested once: a value set (css_value_internal.h) keeps its digest for every style that holds it, and the digest of a style's values is a sequence of those
 * (css_style_version_hash()). A style of an element deep in a tree has its ancestors' custom properties, so to hash them all anew for each element costs the square of the depth. The custom properties are a persistent map
 * (css_cmap.h) whose subtrees are shared between a style and its parent's; a digest that a node can keep for its subtree, and that its parent's digest is made from, is made once for each node.
 * A cryptographic hash does not concatenate, and a tree hash over the map would depend on the map's shape (hidden names, the seed of its priorities), which is not part of the value.
 *
 * So each entry is hashed with SHA-256 (its name, value and marks), the hash is cut into eight numbers below the prime 2^31 - 1, and a sequence e1 .. en is, in each of the eight,
 * e1 x^(n-1) + e2 x^(n-2) + .. + en modulo that prime, x a number drawn from the system's generator once in a process and never given out. Two sequences joined are
 * `digest(a b) = digest(a) x^length(b) + digest(b)`, whatever tree they were read from. Two different sequences of up to n entries give the same number in one of the eight for at most n - 1
 * values of x, so for all eight with a probability below (n / 2^31)^8: under 2^-128 for 32,000 entries.
 *
 * The same holds against someone who chooses the sequences. A sum whose weights are public, or that has none, is open to a generalized birthday search: with some hundreds of positions and a
 * free choice of what stands in each, sums of 256 bits collide in far fewer than 2^128 steps, and only a sum of thousands of bits would do. Here the weights are the powers of x, which is not
 * known: the bound is over the draw of x for any two sequences fixed before it, no search helps to find them, and nothing that is given out (a version is a count) tells of x or of a sum. What is
 * left to search for is two entries with one digest, that is a collision of SHA-256 cut to eight numbers below 2^31 - 1: about 2^124 steps.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_DIGEST_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_DIGEST_H

#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/macros.h>

#include <ghoti.io/cutil/atomic.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CSS_DIGEST_LANES 8

/// The digest of a sequence of `n` entries; zeroed, the empty one.
typedef struct {
  uint32_t lane[CSS_DIGEST_LANES];
  size_t n;
} css_digest;

/**
 * A digest made at the first read and kept with what it is the digest of, which may be shared between threads: the one that claims the empty state writes it and publishes it, any other that
 * comes meanwhile makes its own and keeps nothing. Initialise with css_digest_cache_init().
 */
typedef struct {
  GCU_Atomic_Int state;
  uint32_t lane[CSS_DIGEST_LANES];
} css_digest_cache;

/// The empty cache.
void css_digest_cache_init(css_digest_cache * cache);

/// Copy the kept digest to `lane`; false when there is none.
bool css_digest_cache_get(const css_digest_cache * cache, uint32_t lane[CSS_DIGEST_LANES]);

/// Keep a digest, unless one is kept or being written.
void css_digest_cache_put(css_digest_cache * cache, const uint32_t lane[CSS_DIGEST_LANES]);

/// Draw the number the digests are made with, once in the process. GMARK_CSS_E_INTERNAL when the system gives none: no digest may be made then.
GMARK_CSS_Status css_digest_ready(void);

/// A sequence of one entry, from the 32 bytes of a SHA-256 of it.
void css_digest_entry(const unsigned char hash[32], css_digest * out);

/// Append one entry, its eight numbers in `lane`, each below the prime (css_digest_entry()): css_digest_append() of a sequence of one.
void css_digest_push(css_digest * digest, const uint32_t lane[CSS_DIGEST_LANES]);

/// Append the sequence `tail` to `digest`.
void css_digest_append(css_digest * digest, const css_digest * tail);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_SRC_CSS_CSS_DIGEST_H
