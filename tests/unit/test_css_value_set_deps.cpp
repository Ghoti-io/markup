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
 * The sets a value set keeps alive: each retained once, however often it is
 * named, and each released once when the set is.
 *
 * A computed value made of many computed parts (a gradient of n stops, each
 * color a set of its own) depends on as many sets. The "retained once" check
 * scanned the list for each, which made building such a value quadratic; past
 * a few entries an index answers it now. These tests hold the check to its
 * contract on both sides of that point and when the index's allocation fails.
 */

#include <vector>

#include <gtest/gtest.h>

#include "../tree_test_support.h"

// The internal headers are C: one of their structures ends in a flexible array member, which ISO C++ has no word for.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#include "../../src/css/css_value_internal.h"
#pragma GCC diagnostic pop

namespace {

int32_t refs(const GMARK_CSS_Value_Set * s) {
  return gcu_atomic_int_load(&s->refs);
}

std::vector<GMARK_CSS_Value_Set *> make_sets(size_t n) {
  const GMARK_Allocator * a = gmark_allocator_default();
  std::vector<GMARK_CSS_Value_Set *> v;
  for (size_t i = 0; i < n; i++) {
    v.push_back(css_vset_new(a));
  }
  return v;
}

void free_sets(std::vector<GMARK_CSS_Value_Set *> & v) {
  for (auto * s : v) {
    EXPECT_EQ(refs(s), 1);
    gmark_css_value_set_free(s);
  }
  v.clear();
}

} // namespace

// Few and many dependencies, each named three times in three orders: one entry and one retain each.
TEST(CssValueSetDeps, EachSetIsRetainedOnceHoweverOftenItIsNamed) {
  for (size_t n : {1u, 3u, 15u, 16u, 17u, 31u, 33u, 100u, 1000u}) {
    const GMARK_Allocator * a = gmark_allocator_default();
    GMARK_CSS_Value_Set * set = css_vset_new(a);
    ASSERT_NE(set, nullptr);
    std::vector<GMARK_CSS_Value_Set *> others = make_sets(n);
    for (size_t i = 0; i < n; i++) {
      ASSERT_TRUE(css_vset_depend(set, others[i]));
      ASSERT_TRUE(css_vset_depend(set, others[i]));
    }
    for (size_t i = n; i-- > 0;) {
      ASSERT_TRUE(css_vset_depend(set, others[i]));
    }
    for (size_t i = 0; i < n; i += 2) {
      ASSERT_TRUE(css_vset_depend(set, others[(i * 7) % n]));
    }
    EXPECT_TRUE(css_vset_depend(set, set));      // a set does not keep itself alive
    EXPECT_TRUE(css_vset_depend(set, nullptr));
    EXPECT_EQ(set->ndeps, n) << n;
    for (size_t i = 0; i < n; i++) {
      EXPECT_EQ(refs(others[i]), 2) << n << " " << i;
    }
    EXPECT_EQ(refs(set), 1);
    gmark_css_value_set_free(set);
    free_sets(others);
  }
}

// Every allocation of naming forty sets may fail: the call says so, what was named before it is still held once, and freeing the set
// releases each and frees every block.
TEST(CssValueSetDeps, EveryAllocationMayFail) {
  const size_t kSets = 40;
  size_t failures = 0;
  for (size_t n = 1; n < 1000; n++) {
    FaultAllocator fa;
    std::vector<GMARK_CSS_Value_Set *> others = make_sets(kSets);
    GMARK_CSS_Value_Set * set = css_vset_new(&fa.alloc);
    ASSERT_NE(set, nullptr);
    fa.arm(n);
    size_t held = 0;
    bool refused = false;
    for (size_t round = 0; round < 2 && !refused; round++) {
      for (size_t i = 0; i < kSets; i++) {
        if (!css_vset_depend(set, others[i])) {
          refused = true;
          break;
        }
        if (round == 0) {
          held++;
        }
      }
    }
    const bool failed = fa.failed;
    fa.disarm();
    EXPECT_EQ(refused, failed) << n;
    EXPECT_EQ(set->ndeps, held) << n;
    for (size_t i = 0; i < kSets; i++) {
      EXPECT_EQ(refs(others[i]), i < held ? 2 : 1) << n << " " << i;
    }
    gmark_css_value_set_free(set);
    EXPECT_TRUE(fa.live.empty()) << n << ": a block is left";
    EXPECT_EQ(fa.bad_frees, 0u) << n;
    free_sets(others);
    if (!failed) {
      break;
    }
    failures++;
  }
  EXPECT_GE(failures, 4u);  // the list's growths and the index's
}
