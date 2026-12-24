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
 * The arithmetic of computed lengths rounds once (src/css/css_exact.h): the exact helper against values computed in rational numbers, and the lengths a
 * stylesheet writes (an absolute unit, a viewport length, a font-size keyword or percentage, a calculation) against the double nearest the exact value.
 * tools/css/length-audit.py measures the same over a generated population; these are the cases that were one unit in the last place wrong.
 */

#include <cmath>
#include <cstring>
#include <string>

#include <gtest/gtest.h>

#include "../../src/css/css_exact.h"
#include "../css_compute_test_support.h"

using namespace cmp;

namespace {

/// The number of a computed length, as the double it is: the string of a computed value is the shortest text near it, which hides the last place.
double px(const std::string & parent_decls, const std::string & decls, const std::string & property, const GMARK_CSS_Environment * env = nullptr) {
  Context ctx(R(), env);
  Block pb(R(), parent_decls), cb(R(), decls);
  Style parent, child;
  parent.compute(ctx, &pb);
  child.compute(ctx, &cb, &parent);
  const GMARK_CSS_Value_Set * set = nullptr;
  if (!child.s || gmark_css_computed_value(child.s, find(R(), property), &set) != GMARK_CSS_OK || !gmark_css_value_set_root(set)) {
    return NAN;
  }
  const GMARK_CSS_Value * v = gmark_css_value_set_root(set);
  return v->kind == GMARK_CSS_VAL_DIMENSION && v->unit == GMARK_CSS_UNIT_PX ? v->number : NAN;
}

struct Md {
  double a, num, den, expect;  // the expected is the double nearest a * num / den, from rational arithmetic
};

TEST(CssLengthExact, AProductOverAQuotientIsTheDoubleNearestTheExactValue) {
  static const Md cases[] = {
    {0x1.855048830a02dp+11, 0x1.a666666666666p+3, 0x1.9000000000000p+6, 0x1.9b1d7bad317bcp+8},
    {0x1.ce6fc7c08985fp+11, 0x1.c200000000000p+13, 0x1.9000000000000p+6, 0x1.041ee05c4d5b5p+19},
    {0x1.26cc89cbcf979p+12, 0x1.2c00000000000p+13, 0x1.fc00000000000p+7, 0x1.5c30119e136c7p+17},
    {0x1.d0bde9faee827p+10, 0x1.6800000000000p+11, 0x1.8000000000000p+2, 0x1.b3b20b5b3f9a5p+19},
    {0x1.fddf76f51529dp+8, 0x1.e000000000000p+10, 0x1.c000000000000p+2, 0x1.11256d710231dp+17},
    {0x1.0ee996164c03bp+10, 0x1.8600000000000p+8, 0x1.9000000000000p+6, 0x1.0823bf228a1d3p+12},
    {0x1.de94146afbefcp+11, 0x1.5580000000000p+10, 0x1.9000000000000p+6, 0x1.98961a644c35fp+15},
    {0x1.823433aa815e3p+11, 0x1.4000000000000p+2, 0x1.9000000000000p+6, 0x1.34f68fbb9ab1cp+7},
    {0x1.1c028884c91ecp+3, 0x1.2c00000000000p+13, 0x1.9000000000000p+6, 0x1.aa03ccc72dae2p+9},
    {0x1.0d5a063c87c38p+10, 0x1.5580000000000p+10, 0x1.fc00000000000p+9, 0x1.6a23df0fded90p+10},
  };
  for (const Md & c : cases) {
    EXPECT_EQ(css_exact_mul_div(c.a, c.num, c.den), c.expect) << c.a << " * " << c.num << " / " << c.den;
  }
}

TEST(CssLengthExact, ADoubleDoubleSumKeepsWhatARoundedSumLoses) {
  // 1 + 2^-60 - 1: a left to right sum of doubles is 0, the exact sum is 2^-60
  css_dd acc = css_dd_from(1.0);
  acc = css_dd_add_d(acc, 0x1p-60);
  acc = css_dd_add_d(acc, -1.0);
  EXPECT_EQ(css_dd_value(acc), 0x1p-60);
  volatile double plain = 1.0;
  plain = plain + 0x1p-60;
  plain = plain - 1.0;
  EXPECT_EQ(plain, 0.0);
}

TEST(CssLengthExact, ADivisionIsNotAMultiplicationByAReciprocal) {
  // 3 / 49 * 49 is 3 in rational numbers; the double 1/49 times 49 is 1 ulp from it, and the quotient of exact products is 3
  const css_dd q = css_dd_div(css_dd_mul_d(css_dd_from(3.0), 49.0), css_dd_from(49.0));
  EXPECT_EQ(css_dd_value(q), 3.0);
}

TEST(CssLengthExact, OutsideTheSafeRangeThePlainArithmeticIsDone) {
  EXPECT_EQ(css_exact_mul_div(1e200, 3.0, 2.0), 1e200 * 3.0 / 2.0);
  EXPECT_EQ(css_exact_mul_div(1.0, 3.0, 0.0), INFINITY);
  EXPECT_EQ(css_exact_mul_div(0.0, 3.0, 7.0), 0.0);
  EXPECT_TRUE(std::isnan(css_exact_mul_div(NAN, 3.0, 7.0)));
  EXPECT_FALSE(css_dd_safe(1e-101));
  EXPECT_TRUE(css_dd_safe(0.0));
}

/* ---- lengths of a stylesheet ---------------------------------------------------------------------------------- */

TEST(CssLength, AnAbsoluteUnitIsConvertedWithOneRounding) {
  // value * 9600 / 254 rounded after the product and again after the quotient is 41.574803149606296; the nearest double to the exact value is the other
  EXPECT_EQ(px("", "width: 1.1cm", "width"), 41.5748031496063);
  EXPECT_EQ(px("", "width: 2.3cm", "width"), 86.9291338582677);
  EXPECT_EQ(px("", "width: 13.7cm", "width"), 517.7952755905511);
  EXPECT_EQ(px("", "width: 1.1mm", "width"), 4.1574803149606305);
}

TEST(CssLength, AViewportLengthIsTheSizeTimesTheNumberOverAHundredRoundedOnce) {
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.large_viewport.width = 1366;
  EXPECT_EQ(px("", "width: 3vw", "width", &env), 40.98) << "3 * 13.66 is 40.980000000000004";
  env.large_viewport.width = 1920;
  EXPECT_EQ(px("", "width: 3vw", "width", &env), 57.6) << "3 * 19.2 is 57.599999999999994";
  env.large_viewport.width = 390;
  EXPECT_EQ(px("", "width: 13vw", "width", &env), 50.7);
}

TEST(CssLength, ACalculationIsSummedExactlyAndRoundedOnce) {
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.large_viewport.width = 1366;
  EXPECT_EQ(px("", "width: calc(3vw + 1px)", "width", &env), 41.98);
  env.large_viewport.width = 1920;
  EXPECT_EQ(px("", "width: calc(3vw + 0px)", "width", &env), 57.6);
  // the terms cancel to what is left of them, not to what survives their rounding: (1 + 0.3) - 1 in doubles is 0.30000000000000004
  EXPECT_EQ(px("", "width: calc(1px + 0.3px - 1px)", "width"), 0.3);
  EXPECT_EQ(px("", "width: calc(1em + 0.3em - 1em)", "width"), 4.8) << "16 + 4.8 - 16 in doubles is 4.800000000000001";
}

TEST(CssLength, AFontSizeKeywordPercentageAndSteppingAreRoundedOnce) {
  EXPECT_EQ(px("font-size: 12px", "font-size: larger; width: 1em", "width"), 14.4) << "12 * 1.2 is 14.399999999999999";
  EXPECT_EQ(px("font-size: 18px", "font-size: larger; width: 1em", "width"), 21.6);
  EXPECT_EQ(px("font-size: 17px", "font-size: smaller; width: 1em", "width"), 14.166666666666666);
  EXPECT_EQ(px("font-size: 22.7px", "font-size: smaller; width: 1em", "width"), 18.916666666666664);
  EXPECT_EQ(px("font-size: 13px", "font-size: 7.7%; width: 1em", "width"), 1.0010000000000001);
}

/// The tie that a folded percentage leaf put on the wrong side of a boundary of 1/64 px: the basis 0x1.5fff5p-1 is 11 times 0x1.ffff000000000p-5 (65535.5 points of 2^-20,
/// a tie that rounds up to 65536, which is 4/64 px), and `p / 100 * basis` over the double nearest 100 / 11 is a unit in the last place below it, which truncates to 3/64 px.
constexpr double kTieBasis = 0x1.5fff500000000p-1;
constexpr double kTie = 0x1.ffff000000000p-5;

/// The computed value of `margin-left` for a declaration, kept alive with its style.
struct Computed {
  Context ctx;
  Block block;
  Style style;
  const GMARK_CSS_Value_Set * set = nullptr;
  const GMARK_CSS_Value * root = nullptr;
  explicit Computed(const std::string & value) : ctx(R()), block(R(), "margin-left: " + value) {
    style.compute(ctx, &block);
    if (style.s && gmark_css_computed_value(style.s, find(R(), "margin-left"), &set) == GMARK_CSS_OK) {
      root = gmark_css_value_set_root(set);
    }
  }
};

double resolve_math(const GMARK_CSS_Value * v, double basis) {
  GMARK_CSS_Math_Env env;
  std::memset(&env, 0, sizeof env);
  env.has_percent_basis = true;
  env.percent_basis = basis;
  double out = NAN;
  bool resolved = false;
  EXPECT_EQ(gmark_css_math_resolve(v->math, &env, nullptr, &out, &resolved), GMARK_CSS_OK);
  EXPECT_TRUE(resolved);
  return out;
}

TEST(CssLengthPercentage, AFoldedPercentageKeepsWhatADoubleCannotHold) {
  Computed c("calc(100% / 11)");
  ASSERT_NE(c.root, nullptr);
  ASSERT_EQ(c.root->kind, GMARK_CSS_VAL_PERCENTAGE);
  EXPECT_EQ(c.root->flags & GMARK_CSS_VFLAG_MATH, 0u);
  EXPECT_EQ(c.root->number, 100.0 / 11.0);
  EXPECT_NE(c.root->number_lo, 0.0) << "100 / 11 is not a double: the number is its rounding and number_lo the rest";
  // the sum of the two is 100 / 11 to about 104 bits: eleven times it is 100
  const css_dd eleven = css_dd_mul_d(css_dd{c.root->number, c.root->number_lo}, 11.0);
  EXPECT_EQ(eleven.hi, 100.0);
  EXPECT_LT(std::fabs(eleven.lo), 1e-26);
  // a percentage that is written is a double and has no remainder
  Computed t("9.0909090909090917%");
  ASSERT_NE(t.root, nullptr);
  EXPECT_EQ(t.root->number_lo, 0.0);
  // nor does one that a calculation did not fold
  Computed e("calc(25% + 25%)");
  ASSERT_NE(e.root, nullptr);
  EXPECT_EQ(e.root->number, 50.0);
  EXPECT_EQ(e.root->number_lo, 0.0);
}

TEST(CssLengthPercentage, AFoldedPercentageIsResolvedOnceAndAGridTieStaysATie) {
  double px = NAN;
  Computed c("calc(100% / 11)");
  ASSERT_NE(c.root, nullptr);
  ASSERT_TRUE(gmark_css_percentage_resolve(c.root, kTieBasis, &px));
  EXPECT_EQ(px, kTie) << "100% / 11 of 11 * kTie is kTie";
  EXPECT_NE(c.root->number * kTieBasis / 100.0, kTie) << "the double arithmetic over the rounded percentage is not: the case is a discriminating one";
  // a written percentage is the nearest double to p * basis / 100
  Computed w("50%");
  ASSERT_NE(w.root, nullptr);
  ASSERT_TRUE(gmark_css_percentage_resolve(w.root, 3.0, &px));
  EXPECT_EQ(px, 1.5);
  // what is not a percentage, and no place to put the answer, are refused
  Computed len("5px");
  ASSERT_NE(len.root, nullptr);
  px = 7.0;
  EXPECT_FALSE(gmark_css_percentage_resolve(len.root, 3.0, &px));
  EXPECT_EQ(px, 7.0);
  EXPECT_FALSE(gmark_css_percentage_resolve(nullptr, 3.0, &px));
  EXPECT_FALSE(gmark_css_percentage_resolve(c.root, 3.0, nullptr));
}

TEST(CssLengthPercentage, ASumOfFoldedLeavesAndAProductOfFoldedNumbersKeepTheirRemainders) {
  for (const char * text : {"calc(50% / 11 + 50% / 11)", "calc(100% / 11 * 3 / 3)", "calc(-1 * -100% / 11)", "calc(3 * 100% / 11 / 3)"}) {
    Computed c(text);
    ASSERT_NE(c.root, nullptr) << text;
    ASSERT_EQ(c.root->kind, GMARK_CSS_VAL_PERCENTAGE) << text;
    double px = NAN;
    ASSERT_TRUE(gmark_css_percentage_resolve(c.root, kTieBasis, &px)) << text;
    EXPECT_EQ(px, kTie) << text;
  }
}

// Where a percentage is a length, `100% / 10px` is a number: the functions that take a <number> alone take it.
TEST(CssLengthPercentage, APercentageOverALengthIsANumberOfAFunction) {
  const struct {
    const char * text;
    double of_40;
  } cases[] = {
      {"calc(100% / round(up, 100% / 11px))", 10},
      {"calc(1px * round(100% / 11px))", 4},
      {"calc(1px * round(11px * 11px / (100% * 1px)))", 3},
      {"calc(1px * pow(100% / 10px, 2))", 16},
      {"calc(1px * pow(2, 100% / 10px))", 16},
      {"calc(1px * sqrt(100% / 10px))", 2},
      {"calc(1px * log(100% / 5px, 2))", 3},
      {"calc(1px * exp(100% / 1px - 40))", 1},
      {"calc(1px * tan(atan(100% / 10px)))", 4},
      {"calc(1px * cos(100% / 1px - 40))", 1},
      {"calc(1px * mod(100% / 10px, 3))", 1},
  };
  for (const auto & k : cases) {
    Computed c(k.text);
    ASSERT_NE(c.root, nullptr) << k.text;
    ASSERT_TRUE(c.root->flags & GMARK_CSS_VFLAG_MATH) << k.text;
    EXPECT_NEAR(resolve_math(c.root, 40), k.of_40, 1e-9) << k.text;
  }
  // Alone and over a square it is not one.
  for (const char * text : {"calc(1px * round(100%))", "calc(1px * sqrt(100% / (1px * 1px)))"}) {
    Computed c(text);
    ASSERT_NE(c.root, nullptr) << text;
    EXPECT_FALSE(c.root->flags & GMARK_CSS_VFLAG_MATH) << text;
  }
}

TEST(CssLengthPercentage, ATreeThatKeepsAFoldedLeafResolvesItExactly) {
  for (const char * text : {"min(100% / 11, 1000000000px)", "max(100% / 11, -1000000000px)", "clamp(0px, 100% / 11, 1000000000px)"}) {
    Computed c(text);
    ASSERT_NE(c.root, nullptr) << text;
    ASSERT_TRUE(c.root->flags & GMARK_CSS_VFLAG_MATH) << text << ": a calculation with a percentage and a length stays a calculation";
    EXPECT_EQ(resolve_math(c.root, kTieBasis), kTie) << text;
  }
  // The percentage alone is left of a sum whose length is zero, with all the digits of the folded leaf.
  for (const char * text : {"calc(100% / 11 + 0px)", "calc(100% / 11 + 1px - 1px)"}) {
    Computed c(text);
    ASSERT_NE(c.root, nullptr) << text;
    ASSERT_FALSE(c.root->flags & GMARK_CSS_VFLAG_MATH) << text;
    double px = NAN;
    ASSERT_TRUE(gmark_css_percentage_resolve(c.root, kTieBasis, &px)) << text;
    EXPECT_EQ(px, kTie) << text;
  }
}

TEST(CssLengthPercentage, ANegativeFoldedPercentageIsTheTieOfTheOppositeSign) {
  Computed c("calc(-100% / 11)");
  ASSERT_NE(c.root, nullptr);
  double px = NAN;
  ASSERT_TRUE(gmark_css_percentage_resolve(c.root, kTieBasis, &px));
  EXPECT_EQ(px, -kTie);
  Computed n("calc(-1 * (100% / 11 + 0px))");
  ASSERT_NE(n.root, nullptr);
  ASSERT_TRUE(gmark_css_percentage_resolve(n.root, kTieBasis, &px));
  EXPECT_EQ(px, -kTie);
  Computed t("max(-1 * (100% / 11), -1000000000px)");
  ASSERT_NE(t.root, nullptr);
  EXPECT_EQ(resolve_math(t.root, kTieBasis), -kTie);
}

}  // namespace
