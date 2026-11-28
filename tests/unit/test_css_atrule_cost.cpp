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
 * Cost shapes of the at-rule layer: a long counter style chain, a long cycle, many keyframe blocks, many unicode ranges and many rules in a set are handled in time linear (or n log n)
 * in their size. The check is a ratio of two runs, 4n against n, bounded well below the quadratic 16.
 */

#include <cstdlib>
#include <functional>
#include <string>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css.h>

#include "../css_cascade_test_support.h"
#include "../css_test_support.h"
#include "../cpu_time.h"

using cas::R;

namespace {

/// GMARK_COST_SCALE multiplies the sizes of the shapes (default 1): tools/css/cost-instructions.py runs the program under callgrind at two scales and compares the instructions.
size_t cost_scale() {
  const char * s = std::getenv("GMARK_COST_SCALE");
  const long v = s ? std::atol(s) : 1;
  return v > 0 ? static_cast<size_t>(v) : 1;
}

// The best of three timings of `reps` calls of fn.
double seconds(const std::function<void()> & fn, int reps) {
  double best = 1e9;
  for (int i = 0; i < 3; i++) {
    const double t0 = test_cpu::seconds();   // processor time (cpu_time.h)
    for (int r = 0; r < reps; r++) {
      fn();
    }
    best = std::min(best, test_cpu::seconds() - t0);
  }
  return best;
}

// Time `make(n)` at n and 4n; linear work grows by about 4, quadratic by 16.
//
// On a clock that moves in coarse steps the run at n can read as no time at all and the one at 4n as two steps, which failed the
// bound with work that had grown by four (a Windows process clock: "0 s at 1000, 0.02 s at 4000"). So each timing is of `reps`
// calls, the same number at both sizes, doubled (to at most 4096) until the calls at n take twenty steps of the clock, and the floor
// of the bound is never below twenty steps. The sizes stay what they are: several shapes meet a limit of the library at a larger n.
// On Linux the clock's step is far below a run's time, reps stays 1, and the test is what it was.
void expect_linear(const char * what, size_t n, const std::function<std::function<void()>(size_t)> & make) {
  n *= cost_scale();
  const double tick = test_cpu::granularity();
  const std::function<void()> at_n = make(n);
  int reps = 1;
  double small = seconds(at_n, reps);
  while (small < 20.0 * tick && reps < 4096) {
    reps *= 2;
    small = seconds(at_n, reps);
  }
  const double big = seconds(make(4 * n), reps);
  EXPECT_LT(big, std::max({small, 0.002 * reps, 20.0 * tick}) * 10.0)
      << what << ": " << small << " s at " << n << ", " << big << " s at " << 4 * n << " (" << reps << " calls each; the clock moves by "
      << tick << " s)";
}

void build_set(const std::string & css, size_t expect_entries) {
  css_test::Parsed p;
  GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
  po.max_rules = 10000000;
  po.max_tokens = 100000000;
  p.status = gmark_css_parse_stylesheet(css.data(), css.size(), &po, &p.tree, &p.result);
  ASSERT_NE(p.tree, nullptr);
  GMARK_CSS_Atrule_Set_Options so = gmark_css_atrule_set_options_default();
  GMARK_CSS_Atrule_Set * set = nullptr;
  ASSERT_EQ(gmark_css_atrule_set_new(R(), &so, &set), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_atrule_set_add_tree(set, p.tree), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_atrule_set_freeze(set), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_atrule_set_count(set), expect_entries);
  gmark_css_atrule_set_free(set);
}

}  // namespace

TEST(CssAtruleCost, CounterStyleChain) {
  expect_linear("a chain of extends", 2000, [](size_t n) {
    std::string css;
    for (size_t i = 0; i < n; i++) {
      css += "@counter-style s" + std::to_string(i) + " { system: extends s" + std::to_string(i + 1) + " }";
    }
    css += "@counter-style s" + std::to_string(n) + " { system: cyclic; symbols: a }";
    return [css, n] { build_set(css, n + 1); };
  });
}

TEST(CssAtruleCost, CounterStyleCycle) {
  expect_linear("a cycle of extends", 2000, [](size_t n) {
    std::string css;
    for (size_t i = 0; i < n; i++) {
      css += "@counter-style s" + std::to_string(i) + " { system: extends s" + std::to_string((i + 1) % n) + " }";
    }
    return [css, n] { build_set(css, n); };
  });
}

TEST(CssAtruleCost, SameNameManyRules) {
  expect_linear("many keyframes of one name", 2000, [](size_t n) {
    std::string css;
    for (size_t i = 0; i < n; i++) {
      css += "@keyframes k { from { color: red } }";
    }
    return [css, n] { build_set(css, n); };
  });
}

TEST(CssAtruleCost, KeyframeBlocks) {
  expect_linear("keyframe blocks of m selectors", 500, [](size_t n) {
    std::string css = "@keyframes k {";
    for (size_t i = 0; i < n; i++) {
      css += " " + std::to_string(i % 100) + "%, " + std::to_string((i * 7) % 100) + "% { color: red; width: " + std::to_string(i) + "px }";
    }
    css += " }";
    return [css] { build_set(css, 1); };
  });
}

TEST(CssAtruleCost, UnicodeRanges) {
  expect_linear("unicode ranges", 2000, [](size_t n) {
    std::string css = "@font-face { font-family: A; src: local(a); unicode-range: ";
    for (size_t i = 0; i < n; i++) {
      char b[40];
      std::snprintf(b, sizeof b, "%sU+%zX-%zX", i ? ", " : "", (n - i) * 4, (n - i) * 4 + 1);
      css += b;
    }
    css += " }";
    GMARK_CSS_Atrule_Options o = gmark_css_atrule_options_default();
    o.max_list = 10000000;
    o.max_descriptors = 10000000;
    return [css, o] {
      css_test::Parsed p;
      GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
      po.max_tokens = 100000000;
      p.status = gmark_css_parse_stylesheet(css.data(), css.size(), &po, &p.tree, &p.result);
      ASSERT_NE(p.tree, nullptr);
      GMARK_CSS_Atrule * a = nullptr;
      GMARK_CSS_Atrule_Result res;
      ASSERT_EQ(gmark_css_atrule_parse(R(), &p.tree->rules[0], &o, &a, &res), GMARK_CSS_OK);
      GMARK_CSS_Font_Face * f = nullptr;
      EXPECT_EQ(gmark_css_font_face_from_atrule(a, &f), GMARK_CSS_OK);
      gmark_css_font_face_free(f);
      gmark_css_atrule_free(a);
    };
  });
}

TEST(CssAtruleCost, ManyDistinctRules) {
  expect_linear("many distinct rules", 2000, [](size_t n) {
    std::string css;
    for (size_t i = 0; i < n; i++) {
      css += "@font-face { font-family: F" + std::to_string(i) + "; src: local(x) } @keyframes k" + std::to_string(i) + " { to { color: red } }";
    }
    return [css, n] { build_set(css, 2 * n); };
  });
}

// An `@property` (or an `@layer`) prelude of many names is read, and registered, in time linear in its length: the names of a typed model are kept in arrays that grow by doubling, and a
// registration is made for each name.
TEST(CssAtruleCost, PropertyRuleOfManyNames) {
  expect_linear("an @property of n names, as a typed model", 2000, [](size_t n) {
    std::string css = "@property --n0";
    for (size_t i = 1; i < n; i++) {
      css += ", --n" + std::to_string(i);
    }
    css += " { syntax: \"<length>\"; inherits: false; initial-value: 1px }";
    return [css, n] {
      css_test::Parsed p;
      GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
      po.max_tokens = 100000000;
      p.status = gmark_css_parse_stylesheet(css.data(), css.size(), &po, &p.tree, &p.result);
      ASSERT_NE(p.tree, nullptr);
      GMARK_CSS_Atrule_Options o = gmark_css_atrule_options_default();
      GMARK_CSS_Atrule * a = nullptr;
      GMARK_CSS_Atrule_Result res;
      ASSERT_EQ(gmark_css_atrule_parse(R(), &p.tree->rules[0], &o, &a, &res), GMARK_CSS_OK);
      EXPECT_TRUE(res.valid);
      EXPECT_EQ(gmark_css_atrule_name_count(a), n);
      gmark_css_atrule_free(a);
    };
  });
  expect_linear("an @property of n names, registered", 1000, [](size_t n) {
    std::string css = "@property --n0";
    for (size_t i = 1; i < n; i++) {
      css += ", --n" + std::to_string(i);
    }
    css += " { syntax: \"<length>\"; inherits: false; initial-value: 1px }";
    return [css, n] {
      css_test::Parsed p;
      GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
      po.max_tokens = 100000000;
      p.status = gmark_css_parse_stylesheet(css.data(), css.size(), &po, &p.tree, &p.result);
      ASSERT_NE(p.tree, nullptr);
      GMARK_CSS_At_Property_Options so = gmark_css_at_property_options_default();
      so.max_properties = 100000000;
      GMARK_CSS_At_Property_Set * set = nullptr;
      ASSERT_EQ(gmark_css_at_property_set_new(R(), &so, &set), GMARK_CSS_OK);
      GMARK_CSS_At_Property_Result res;
      ASSERT_EQ(gmark_css_at_property_collect(set, p.tree, &res), GMARK_CSS_OK);
      EXPECT_EQ(gmark_css_at_property_count(set), n);
      gmark_css_at_property_set_free(set);
    };
  });
}
