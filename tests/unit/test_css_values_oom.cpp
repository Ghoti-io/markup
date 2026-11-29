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
 * Allocation failure in the Value Definition Syntax engine: parsing a
 * definition, linking it, matching with the typed value, writing the value and
 * the grammar hook, each with the n-th allocation failed for every n up to the
 * last one the call makes.
 *
 * A failed run is GMARK_CSS_E_OOM with nothing returned, or the answer of the
 * run that failed nothing. Either way the allocator holds no block afterwards
 * and was never asked to free one it did not make.
 */

#include <string>

#include <gtest/gtest.h>

#include "../css_values_test_support.h"
#include "../tree_test_support.h"

using namespace gv;

namespace {

const char * kGrammar =
    "[ <length-percentage [0,∞]> | auto | <rgb()> ]{1,4} [ / <number>#{1,3} ]? [ foo( <ident>? ) || bar | <url> ]? , <string>*";
const char * kInput = "10px auto rgb(1,2,3) 5% / 1, 2 bar , 'a' 'b'";

void fill(Defs & d) {
  d.types["length-percentage"] = "<length> | <percentage>";
  d.types["rgb()"] = "rgb( <number>#{3} )";
}

TEST(CssValuesOom, ParsingADefinitionSweptOverEveryAllocation) {
  const std::string text = kGrammar;
  size_t failures = 0;
  for (size_t n = 1; n < 4000; n++) {
    FaultAllocator fa;
    GMARK_CSS_Grammar_Options o = gmark_css_grammar_options_default();
    o.allocator = &fa.alloc;
    GMARK_CSS_Definition * d = nullptr;
    GMARK_CSS_Grammar_Result r{};
    fa.arm(n);
    const GMARK_CSS_Status st = gmark_css_definition_parse(text.data(), text.size(), &o, &d, &r);
    fa.disarm();
    if (!fa.failed) {
      EXPECT_EQ(st, GMARK_CSS_OK);
      gmark_css_definition_free(d);
      EXPECT_TRUE(fa.live.empty());
      break;
    }
    failures++;
    EXPECT_EQ(st, GMARK_CSS_E_OOM) << n;
    EXPECT_EQ(d, nullptr) << n;
    EXPECT_EQ(r.status, GMARK_CSS_E_OOM);
    EXPECT_TRUE(fa.live.empty()) << n << ": a block is left";
    EXPECT_EQ(fa.bad_frees, 0u);
  }
  EXPECT_GT(failures, 5u);
}

TEST(CssValuesOom, LinkingSweptOverEveryAllocation) {
  size_t failures = 0;
  for (size_t n = 1; n < 4000; n++) {
    FaultAllocator fa;
    Defs d;
    fill(d);
    GMARK_CSS_Grammar_Options o = gmark_css_grammar_options_default();
    o.allocator = &fa.alloc;
    GMARK_CSS_Compiled * c = nullptr;
    GMARK_CSS_Grammar_Result r{};
    fa.arm(n);
    const GMARK_CSS_Status st = gmark_css_compile(kGrammar, strlen(kGrammar), Defs::resolve, &d, &o, &c, &r);
    fa.disarm();
    if (!fa.failed) {
      EXPECT_EQ(st, GMARK_CSS_OK);
      gmark_css_compiled_free(c);
      EXPECT_TRUE(fa.live.empty());
      break;
    }
    failures++;
    EXPECT_EQ(st, GMARK_CSS_E_OOM) << n << " " << gmark_css_status_string(st);
    EXPECT_EQ(c, nullptr) << n;
    EXPECT_TRUE(fa.live.empty()) << n << ": a block is left";
    EXPECT_EQ(fa.bad_frees, 0u) << n;
  }
  EXPECT_GT(failures, 20u);
}

// A chain of seventy types, each referring to the next twice: more definitions than the linker's index of their texts first holds,
// so that the index grows (its first table holds 32 at half full), and an allocation can fail as it does.
TEST(CssValuesOom, LinkingAChainSweptOverEveryAllocation) {
  const size_t kChain = 70;
  const std::string grammar = "<t0>";
  size_t failures = 0;
  for (size_t n = 1; n < 20000; n++) {
    FaultAllocator fa;
    Defs d;
    for (size_t i = 0; i < kChain; i++) {
      const std::string next = "<t" + std::to_string(i + 1) + ">?";
      d.types["t" + std::to_string(i)] = i + 1 < kChain ? next + " a" + std::to_string(i) + " " + next : std::string("<length>");
    }
    GMARK_CSS_Grammar_Options o = gmark_css_grammar_options_default();
    o.allocator = &fa.alloc;
    GMARK_CSS_Compiled * c = nullptr;
    GMARK_CSS_Grammar_Result r{};
    fa.arm(n);
    const GMARK_CSS_Status st = gmark_css_compile(grammar.data(), grammar.size(), Defs::resolve, &d, &o, &c, &r);
    fa.disarm();
    if (!fa.failed) {
      ASSERT_EQ(st, GMARK_CSS_OK) << gmark_css_status_string(st);
      gmark_css_compiled_free(c);
      EXPECT_TRUE(fa.live.empty());
      break;
    }
    failures++;
    EXPECT_EQ(st, GMARK_CSS_E_OOM) << n << " " << gmark_css_status_string(st);
    EXPECT_EQ(c, nullptr) << n;
    EXPECT_TRUE(fa.live.empty()) << n << ": a block is left";
    EXPECT_EQ(fa.bad_frees, 0u) << n;
  }
  EXPECT_GT(failures, 20u);
}

TEST(CssValuesOom, MatchingAndTheTypedValueSweptOverEveryAllocation) {
  Defs d;
  fill(d);
  Grammar g;
  compile_into(g, kGrammar, &d);
  ASSERT_TRUE(g.ok());
  css_test::Parsed p;
  css_test::parse_into(p, gmark_css_parse_component_values, kInput);
  ASSERT_EQ(p.status, GMARK_CSS_OK);
  Matched want;
  match_values(want, g, p.tree->values, p.tree->value_count);
  ASSERT_TRUE(want.matched) << want.dump();
  const std::string expected = want.dump();
  size_t failures = 0;
  for (size_t n = 1; n < 20000; n++) {
    FaultAllocator fa;
    GMARK_CSS_Match_Options o = gmark_css_match_options_default();
    o.allocator = &fa.alloc;
    bool matched = false;
    GMARK_CSS_Value_Set * set = nullptr;
    GMARK_CSS_Match_Result r{};
    fa.arm(n);
    const GMARK_CSS_Status st = gmark_css_match(g.c, p.tree->values, p.tree->value_count, &o, &matched, &set, &r);
    fa.disarm();
    if (!fa.failed) {
      EXPECT_EQ(st, GMARK_CSS_OK);
      EXPECT_TRUE(matched);
      EXPECT_EQ(dump(gmark_css_value_set_root(set)), expected);
      gmark_css_value_set_free(set);
      EXPECT_TRUE(fa.live.empty());
      break;
    }
    failures++;
    EXPECT_EQ(st, GMARK_CSS_E_OOM) << n;
    EXPECT_EQ(set, nullptr) << n;
    EXPECT_EQ(r.status, GMARK_CSS_E_OOM);
    EXPECT_TRUE(fa.live.empty()) << n << ": a block is left";
    EXPECT_EQ(fa.bad_frees, 0u) << n;
  }
  EXPECT_GT(failures, 50u);
}

TEST(CssValuesOom, APendingValueAndWritingAValueSweptOverEveryAllocation) {
  Grammar g;
  compile_into(g, "<length>");
  ASSERT_TRUE(g.ok());
  css_test::Parsed p;
  css_test::parse_into(p, gmark_css_parse_component_values, "calc(var(--a) + 1px)");
  size_t failures = 0, completions = 0;
  for (size_t n = 1; n < 200; n++) {
    FaultAllocator fa;
    GMARK_CSS_Match_Options o = gmark_css_match_options_default();
    o.allocator = &fa.alloc;
    bool matched = false;
    GMARK_CSS_Value_Set * set = nullptr;
    fa.arm(n);
    const GMARK_CSS_Status st = gmark_css_match(g.c, p.tree->values, p.tree->value_count, &o, &matched, &set, nullptr);
    fa.disarm();
    if (st == GMARK_CSS_OK) {
      completions++;
      EXPECT_TRUE(matched);
      EXPECT_EQ(dump(gmark_css_value_set_root(set)), "pending:calc(var(--a) + 1px)") << n;
      EXPECT_EQ(serialize(gmark_css_value_set_root(set)), "calc(var(--a) + 1px)") << n;
      gmark_css_value_set_free(set);
      EXPECT_TRUE(fa.live.empty());
      if (!fa.failed) {
        break;
      }
    }
    else {
      failures++;
      EXPECT_EQ(st, GMARK_CSS_E_OOM);
      EXPECT_EQ(set, nullptr);
      EXPECT_TRUE(fa.live.empty()) << n;
    }
  }
  EXPECT_GE(failures, 3u) << "the sweep must fail something";
  EXPECT_GE(completions, 1u);
}

TEST(CssValuesOom, TheGrammarHookKeepsNothingWhenAMatchFails) {
  Grammar g;
  compile_into(g, "<length> | auto");
  ASSERT_TRUE(g.ok());
  for (size_t n = 1; n < 100; n++) {
    FaultAllocator fa;
    GMARK_CSS_Match_Options o = gmark_css_match_options_default();
    o.allocator = &fa.alloc;
    GMARK_CSS_Matcher mt;
    ASSERT_EQ(gmark_css_matcher_init(&mt, g.c, &o), GMARK_CSS_OK);
    const GMARK_CSS_Grammar hook = gmark_css_matcher_grammar(&mt);
    css_test::Parsed p;
    css_test::parse_into(p, gmark_css_parse_component_values, "12px");
    fa.arm(n);
    const bool hit = gmark_css_match_grammar(p.tree->values, p.tree->value_count, &hook);
    fa.disarm();
    if (hit) {
      EXPECT_NE(gmark_css_matcher_value_set(&mt, 0), nullptr);
    }
    else if (fa.failed) {
      EXPECT_EQ(mt.status, GMARK_CSS_E_OOM);
      EXPECT_EQ(gmark_css_matcher_value_set(&mt, 0), nullptr);
    }
    gmark_css_matcher_free(&mt);
    EXPECT_TRUE(fa.live.empty()) << n;
    if (!fa.failed) {
      break;
    }
  }
}

} // namespace
