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
 * The persistent map of custom properties (src/css/css_cmap.h): lookup, the order of the names, that a map is never changed by a map made from it,
 * that a hidden name is hidden and not removed, the sharing that makes a long chain cost what it holds, and allocation failure.
 */

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css.h>

#include "../../src/css/css_cmap.h"
#include "../css_compute_test_support.h"
#include "../tree_test_support.h"

using namespace cmp;

namespace {

/// A custom property value for a text.
GMARK_CSS_Custom_Value * value_of(const std::string & text) {
  GMARK_CSS_Custom_Value * v = nullptr;
  if (gmark_css_custom_value_new(nullptr, text.data(), text.size(), &v) != GMARK_CSS_OK) {
    return nullptr;
  }
  return v;
}

struct Map {
  css_cmap * m = nullptr;
  Map() = default;
  explicit Map(css_cmap * made) : m(made) {}
  Map(const Map &) = delete;
  Map & operator=(const Map &) = delete;
  ~Map() {
    css_cmap_release(m);
  }
};

css_cmap * set(css_cmap * base, const std::string & name, const std::string & text, const GMARK_Allocator * alloc = nullptr) {
  GMARK_CSS_Custom_Value * v = text.empty() ? nullptr : value_of(text);
  css_cmap * out = nullptr;
  EXPECT_EQ(css_cmap_set(alloc ? alloc : gmark_allocator_default(), base, name.data(), name.size(), v, 12345, &out, nullptr), GMARK_CSS_OK);
  gmark_css_custom_value_free(v);
  return out;
}

std::string text_of_value(const GMARK_CSS_Custom_Value * v) {
  if (!v) {
    return "<none>";
  }
  char * buf = nullptr;
  size_t n = 0;
  gmark_css_custom_value_text(v, nullptr, &buf, &n);
  std::string s(buf, n);
  gmark_css_serialize_buffer_free(nullptr, buf);
  return s;
}

std::string find(css_cmap * m, const std::string & name) {
  return text_of_value(css_cmap_find(m, name.data(), name.size()));
}

std::vector<std::string> names(css_cmap * m) {
  std::vector<std::string> out;
  for (size_t i = 0; i < css_cmap_count(m); i++) {
    const char * n = nullptr;
    size_t l = 0;
    EXPECT_TRUE(css_cmap_at(m, i, &n, &l, nullptr));
    out.emplace_back(n, l);
  }
  return out;
}

TEST(CssCustomMap, TheEmptyMapHasNothingAndNullIsTheEmptyMap) {
  EXPECT_EQ(css_cmap_count(nullptr), 0u);
  EXPECT_EQ(css_cmap_find(nullptr, "--a", 3), nullptr);
  EXPECT_FALSE(css_cmap_at(nullptr, 0, nullptr, nullptr, nullptr));
  css_cmap_release(nullptr);
  EXPECT_EQ(css_cmap_retain(nullptr), nullptr);
}

TEST(CssCustomMap, NamesAreFoundAndComeInTheOrderOfTheirBytesThenTheirLength) {
  Map a(set(nullptr, "--b", "2"));
  Map b(set(a.m, "--a", "1"));
  Map c(set(b.m, "--ab", "12"));
  Map d(set(c.m, "--A", "upper"));
  EXPECT_EQ(find(d.m, "--a"), "1");
  EXPECT_EQ(find(d.m, "--ab"), "12");
  EXPECT_EQ(find(d.m, "--A"), "upper") << "case is kept";
  EXPECT_EQ(find(d.m, "--nope"), "<none>");
  EXPECT_EQ((names(d.m)), (std::vector<std::string>{"--A", "--a", "--ab", "--b"}));
  const char * n = nullptr;
  size_t l = 0;
  const GMARK_CSS_Custom_Value * v = nullptr;
  EXPECT_TRUE(css_cmap_at(d.m, 3, &n, &l, &v));
  EXPECT_EQ(std::string(n, l), "--b");
  EXPECT_EQ(text_of_value(v), "2");
  EXPECT_FALSE(css_cmap_at(d.m, 4, &n, &l, &v));
}

TEST(CssCustomMap, SettingANameDoesNotChangeTheMapItWasMadeFrom) {
  Map a(set(nullptr, "--x", "1"));
  Map b(set(a.m, "--x", "2"));
  Map c(set(b.m, "--y", "3"));
  EXPECT_EQ(find(a.m, "--x"), "1");
  EXPECT_EQ(find(b.m, "--x"), "2");
  EXPECT_EQ(find(c.m, "--x"), "2");
  EXPECT_EQ(css_cmap_count(a.m), 1u);
  EXPECT_EQ(css_cmap_count(b.m), 1u);
  EXPECT_EQ(css_cmap_count(c.m), 2u);
  EXPECT_EQ(find(a.m, "--y"), "<none>");
}

TEST(CssCustomMap, ANameSetToNothingIsHiddenAndTheMapBeforeStillHasIt) {
  Map a(set(nullptr, "--x", "1"));
  Map b(set(a.m, "--y", "2"));
  Map c(set(b.m, "--x", ""));
  EXPECT_EQ(find(c.m, "--x"), "<none>");
  EXPECT_EQ(css_cmap_count(c.m), 1u);
  EXPECT_EQ((names(c.m)), (std::vector<std::string>{"--y"}));
  EXPECT_EQ(find(b.m, "--x"), "1");
  EXPECT_EQ(css_cmap_count(b.m), 2u);
  Map d(set(c.m, "--x", "again"));
  EXPECT_EQ(find(d.m, "--x"), "again");
  EXPECT_EQ(css_cmap_count(d.m), 2u);
}

TEST(CssCustomMap, ManyNamesStayOrderedAndFindableAndTheTreeStaysShallow) {
  std::map<std::string, std::string> model;
  Map root;
  uint32_t seed = 12345;
  for (int i = 0; i < 3000; i++) {
    seed = seed * 1664525u + 1013904223u;
    const std::string name = "--n" + std::to_string(seed % 1500);
    const std::string value = std::to_string(i);
    css_cmap * next = set(root.m, name, value);
    css_cmap_release(root.m);
    root.m = next;
    model[name] = value;
  }
  EXPECT_EQ(css_cmap_count(root.m), model.size());
  std::vector<std::string> expected;
  for (const auto & kv : model) {
    expected.push_back(kv.first);
  }
  std::sort(expected.begin(), expected.end(), [](const std::string & a, const std::string & b) {
    const int c = std::memcmp(a.data(), b.data(), std::min(a.size(), b.size()));
    return c != 0 ? c < 0 : a.size() < b.size();
  });
  EXPECT_EQ(names(root.m), expected);
  for (const auto & kv : model) {
    EXPECT_EQ(find(root.m, kv.first), kv.second) << kv.first;
  }
}

TEST(CssCustomMap, TheShapeOfTheTreeDependsOnTheNamesAndNotOnTheOrderTheyWereSetIn) {
  // a treap is the one tree its names and priorities make: a rotation to the left that is wrong, or one that is missed, makes another tree for one order
  // of insertion, which the names found and their order do not show
  std::vector<std::string> all;
  for (int i = 0; i < 700; i++) {
    all.push_back("--k" + std::to_string((i * 7919) % 700));
  }
  std::vector<std::vector<std::string>> orders(4, all);
  std::sort(orders[0].begin(), orders[0].end());
  orders[1] = orders[0];
  std::reverse(orders[1].begin(), orders[1].end());
  uint32_t seed = 99;
  for (size_t i = orders[2].size(); i > 1; i--) {
    seed = seed * 1664525u + 1013904223u;
    std::swap(orders[2][i - 1], orders[2][seed % i]);
  }
  for (size_t i = 0; i < orders[3].size(); i++) {   // the middle outward
    orders[3][i] = orders[0][i % 2 ? orders[0].size() / 2 + i / 2 : orders[0].size() / 2 - i / 2 - 1];
  }
  uint64_t shape = 0;
  size_t height = 0;
  for (size_t o = 0; o < orders.size(); o++) {
    Map m;
    for (const std::string & name : orders[o]) {
      css_cmap * next = set(m.m, name, "1");
      css_cmap_release(m.m);
      m.m = next;
    }
    size_t h = 0;
    const uint64_t sh = css_cmap_shape(m.m, &h);
    EXPECT_EQ(css_cmap_count(m.m), 700u) << "order " << o;
    if (o == 0) {
      shape = sh;
      height = h;
    }
    EXPECT_EQ(sh, shape) << "order " << o;
    EXPECT_EQ(h, height) << "order " << o;
    EXPECT_LT(h, 40u) << "700 names, 2 log2 n is 20: order " << o;
    EXPECT_EQ(names(m.m).size(), 700u);
  }
}

TEST(CssCustomMap, ALongChainSharesWhatItInherits) {
  // 4000 maps, each made from the one before with one more name: a copy at every level would hold 8 million nodes; sharing holds about
  // 4000 times the nodes of one path
  FaultAllocator counting;
  Map keep;
  std::vector<css_cmap *> all;
  css_cmap * prev = nullptr;
  for (int i = 0; i < 4000; i++) {
    css_cmap * next = set(prev, "--p" + std::to_string(i), std::to_string(i), &counting.alloc);
    all.push_back(next);
    prev = next;
  }
  // blocks held: nodes and their names (and the value sets, through the default allocator, are not counted here)
  EXPECT_LT(counting.live.size(), (size_t)4000 * 2 * 40) << "the maps share their nodes";
  EXPECT_EQ(css_cmap_count(prev), 4000u);
  EXPECT_EQ(css_cmap_count(all[99]), 100u);
  for (css_cmap * m : all) {
    css_cmap_release(m);
  }
  EXPECT_TRUE(counting.live.empty()) << "every node is freed with the last map that holds it";
  EXPECT_EQ(counting.bad_frees, 0u);
}

TEST(CssCustomMap, RetainedMapsOutliveTheirOwner) {
  Map a(set(nullptr, "--x", "1"));
  css_cmap * extra = css_cmap_retain(a.m);
  css_cmap_release(a.m);
  a.m = nullptr;
  EXPECT_EQ(find(extra, "--x"), "1");
  css_cmap_release(extra);
}

TEST(CssCustomMap, AnAllocationThatFailsLeavesTheMapAsItWasAndLeaksNothing) {
  Map base(set(nullptr, "--q", "1"));
  Map more(set(base.m, "--m", "2"));
  for (size_t n = 1; n < 100; n++) {
    FaultAllocator fa;
    css_cmap * out = nullptr;
    GMARK_CSS_Custom_Value * v = value_of("v");
    fa.arm(n);
    const GMARK_CSS_Status st = css_cmap_set(&fa.alloc, more.m, "--z", 3, v, 12345, &out, nullptr);
    fa.disarm();
    gmark_css_custom_value_free(v);
    if (!fa.failed) {
      EXPECT_EQ(st, GMARK_CSS_OK);
      EXPECT_EQ(find(out, "--z"), "v");
      css_cmap_release(out);
      break;
    }
    EXPECT_EQ(st, GMARK_CSS_E_OOM) << n;
    EXPECT_EQ(out, nullptr) << n;
    EXPECT_EQ(css_cmap_count(more.m), 2u);
    EXPECT_TRUE(fa.live.empty()) << n << ": a node is left";
    EXPECT_EQ(fa.bad_frees, 0u);
  }
}

/* ---- the digest (css_digest.h) --------------------------------------------------------------------------- */

css_cmap * set_seeded(css_cmap * base, const std::string & name, const std::string & text, uint64_t seed) {
  GMARK_CSS_Custom_Value * v = text.empty() ? nullptr : value_of(text);
  css_cmap * out = nullptr;
  EXPECT_EQ(css_cmap_set(gmark_allocator_default(), base, name.data(), name.size(), v, seed, &out, nullptr), GMARK_CSS_OK);
  gmark_css_custom_value_free(v);
  css_cmap_release(base);
  return out;
}

/// The digest of the names `first` to `last - 1` made one entry at a time, with nothing kept: what the map's must be.
css_digest one_at_a_time(css_cmap * m, size_t first, size_t last) {
  css_digest out;
  memset(&out, 0, sizeof out);
  for (size_t i = first; i < last && i < css_cmap_count(m); i++) {
    const char * n = nullptr;
    size_t l = 0;
    const GMARK_CSS_Custom_Value * v = nullptr;
    EXPECT_TRUE(css_cmap_at(m, i, &n, &l, &v));
    css_digest one;
    EXPECT_EQ(css_custom_entry_digest(n, l, v, &one, nullptr), GMARK_CSS_OK);
    css_digest_append(&out, &one);
  }
  return out;
}

bool same(const css_digest & a, const css_digest & b) {
  return a.n == b.n && memcmp(a.lane, b.lane, sizeof a.lane) == 0;
}

css_digest digest_of(css_cmap * m, size_t first, size_t last, size_t * work = nullptr) {
  css_digest out;
  memset(&out, 0, sizeof out);
  EXPECT_EQ(css_cmap_digest(m, first, last, &out, work), GMARK_CSS_OK);
  return out;
}

TEST(CssCustomMapDigest, IsOfTheEntriesAndNotOfTheShapeOfTheMapOrOfWhatIsHidden) {
  ASSERT_EQ(css_digest_ready(), GMARK_CSS_OK);
  std::vector<std::string> names;
  for (int i = 0; i < 300; i++) {
    names.push_back("--n" + std::to_string(i * 7919 % 1000));
  }
  Map forward, backward, hidden;
  for (size_t i = 0; i < names.size(); i++) {
    forward.m = set_seeded(forward.m, names[i], "v" + names[i], 1);
    backward.m = set_seeded(backward.m, names[names.size() - 1 - i], "v" + names[names.size() - 1 - i], 99999);
    hidden.m = set_seeded(hidden.m, names[i], "w", 7);
    hidden.m = set_seeded(hidden.m, "--gone" + std::to_string(i), "x", 7);
  }
  for (size_t i = 0; i < names.size(); i++) {
    hidden.m = set_seeded(hidden.m, "--gone" + std::to_string(i), "", 7);
    hidden.m = set_seeded(hidden.m, names[i], "v" + names[i], 7);
  }
  const size_t n = css_cmap_count(forward.m);
  const css_digest want = one_at_a_time(forward.m, 0, n);
  EXPECT_TRUE(same(digest_of(forward.m, 0, n), want));
  EXPECT_TRUE(same(digest_of(backward.m, 0, n), want));
  EXPECT_TRUE(same(digest_of(hidden.m, 0, n), want));
  for (size_t first = 0; first <= n; first += 37) {
    for (size_t last = first; last <= n; last += 53) {
      ASSERT_TRUE(same(digest_of(hidden.m, first, last), one_at_a_time(forward.m, first, last))) << first << " " << last;
    }
  }
  /* one value, one name or one entry the less, and two values that changed places: all differ */
  Map value(set_seeded(css_cmap_retain(forward.m), names[5], "other", 1));
  Map less(set_seeded(css_cmap_retain(forward.m), names[5], "", 1));
  Map swapped(set_seeded(set_seeded(css_cmap_retain(forward.m), names[5], "v" + names[6], 1), names[6], "v" + names[5], 1));
  EXPECT_FALSE(same(digest_of(value.m, 0, n), want));
  EXPECT_FALSE(same(digest_of(less.m, 0, n - 1), want));
  EXPECT_FALSE(same(digest_of(swapped.m, 0, n), want));
  /* a line break in a value is the white space it is, as in the dump */
  Map a(set(nullptr, "--w", "a b")), b(set(nullptr, "--w", "a\nb"));
  EXPECT_TRUE(same(digest_of(a.m, 0, 1), digest_of(b.m, 0, 1)));
}

TEST(CssCustomMapDigest, AMapMadeFromAnotherDigestsOnlyWhatIsNewInIt) {
  ASSERT_EQ(css_digest_ready(), GMARK_CSS_OK);
  Map m;
  for (int i = 0; i < 4000; i++) {
    m.m = set_seeded(m.m, "--n" + std::to_string(i), "v", 5);
  }
  size_t work = 0;
  (void)digest_of(m.m, 0, 4000, &work);
  EXPECT_GE(work, 8000u) << "every node and every value, once";
  work = 0;
  (void)digest_of(m.m, 0, 4000, &work);
  EXPECT_EQ(work, 0u);
  m.m = set_seeded(m.m, "--last", "v", 5);
  (void)digest_of(m.m, 0, 4001, &work);
  EXPECT_LE(work, 80u) << "the path to the new name, and its value";
}

} // namespace
