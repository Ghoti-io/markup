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

}  // namespace
