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
 * `calc-size()` (CSS Sizing 4, 7): the parts of a computed one and its used size (gmark_css_calc_size_parts(), gmark_css_calc_size_resolve()), and the interpolation of sizing values with
 * it and, under `interpolate-size: allow-keywords`, of a size keyword with a `<length-percentage>` (7.3 and 7.4). The expected interpolations are the pinned
 * css-values/calc-size/animation/calc-size-interpolation-expansion.html, which reads them through the typed object model, except where the pinned text says otherwise (the two tests that say why).
 */

#include <cstring>
#include <string>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css.h>

#include "../../src/css/css_anim_internal.h"
#include "../css_compute_test_support.h"

using namespace cmp;

namespace {

/// The computed value of `property: text`.
std::string computed(Context & ctx, const std::string & property, const std::string & text) {
  Block b(R(), property + ": " + text);
  Style s;
  s.compute(ctx, &b);
  return s.value(property);
}

/// The interpolation of two values of a property at `p` for an element whose `interpolate-size` is `isize`, as its computed value; " [discrete]" is appended when the pair is not interpolated.
std::string blend(const std::string & property, const std::string & a, const std::string & b, double p, const std::string & isize = "numeric-only") {
  Context ctx(R());
  Block blk(R(), "interpolate-size: " + isize);
  Style element;
  element.compute(ctx, &blk);
  char * t = nullptr;
  size_t n = 0;
  bool discrete = false;
  const GMARK_CSS_Status st = css_blend_key_text(ctx.c, element.s, find(R(), property), nullptr, 0, a.data(), a.size(), b.data(), b.size(), p, nullptr, &t, &n, &discrete);
  if (st != GMARK_CSS_OK) {
    return "<status " + std::to_string(static_cast<int>(st)) + ">";
  }
  std::string text(t, n);
  gmark_css_serialize_buffer_free(nullptr, t);
  return computed(ctx, property, text) + (discrete ? " [discrete]" : "");
}

/// The used size of the computed `property: text`.
GMARK_CSS_Status used(const std::string & property, const std::string & text, double basis_size, bool definite, double percent_basis, double * px) {
  Context ctx(R());
  Block b(R(), property + ": " + text);
  Style s;
  s.compute(ctx, &b);
  return gmark_css_calc_size_resolve(gmark_css_computed_root(s.s, find(R(), property)), basis_size, definite, percent_basis, px);
}

}  // namespace

/* "Before used value time, calc-size() functions are not resolved or simplified": the computed value keeps the basis and the calculation, and the two are what the parts give. */
TEST(CssCalcSize, ThePartsAreTheBasisAndTheCalculation) {
  Context ctx(R());
  Block b(R(), "width: calc-size(calc-size(min-content, size + 20px), 2 * size); height: calc-size(30% + 1em, size); min-width: 10px");
  Style s;
  s.compute(ctx, &b);
  const GMARK_CSS_Value *basis = nullptr, *calculation = nullptr;
  ASSERT_TRUE(gmark_css_calc_size_parts(gmark_css_computed_root(s.s, find(R(), "width")), &basis, &calculation));
  const GMARK_CSS_Value *inner_basis = nullptr, *inner_calc = nullptr;
  ASSERT_TRUE(gmark_css_calc_size_parts(basis, &inner_basis, &inner_calc)) << "a nested calc-size() is kept as the basis";
  EXPECT_EQ(inner_basis->kind, GMARK_CSS_VAL_KEYWORD);
  EXPECT_EQ(std::string(inner_basis->text.data, inner_basis->text.length), "min-content");
  ASSERT_NE(calculation->math, nullptr);
  EXPECT_TRUE(calculation->flags & GMARK_CSS_VFLAG_MATH_BARE);
  EXPECT_TRUE(calculation->math->has_symbols) << "`size` is a symbol of the tree";
  ASSERT_TRUE(gmark_css_calc_size_parts(gmark_css_computed_root(s.s, find(R(), "height")), &basis, nullptr));
  ASSERT_NE(basis->math, nullptr) << "a <length-percentage> basis is a calculation";
  EXPECT_EQ(s.value("height"), "calc-size(30% + 16px, size)");
  EXPECT_FALSE(gmark_css_calc_size_parts(gmark_css_computed_root(s.s, find(R(), "min-width")), &basis, &calculation));
  EXPECT_FALSE(gmark_css_calc_size_parts(nullptr, &basis, &calculation));
}

/* "the calc-size calculation is resolved just like the value of a calc() expression, by substituting in the used value of the calc-size basis for the size keyword in the calc-size
   calculation, and evaluating any percentages normally (if they are definite) or against 0px (if they are not)". */
TEST(CssCalcSize, TheUsedSizeSubstitutesTheBasisAndResolvesThePercentages) {
  double px = -1;
  ASSERT_EQ(used("height", "calc-size(auto, size / 2)", 300, true, 1000, &px), GMARK_CSS_OK);
  EXPECT_EQ(px, 150);
  ASSERT_EQ(used("height", "calc-size(auto, size + 10px)", 300, true, 1000, &px), GMARK_CSS_OK);
  EXPECT_EQ(px, 310);
  ASSERT_EQ(used("height", "calc-size(auto, 50%)", 300, true, 1000, &px), GMARK_CSS_OK);
  EXPECT_EQ(px, 500);
  ASSERT_EQ(used("height", "calc-size(auto, 50% + size)", 300, false, 1000, &px), GMARK_CSS_OK);
  EXPECT_EQ(px, 300) << "a percentage that is not definite is against 0px";
  ASSERT_EQ(used("width", "calc-size(any, 2em)", 999, true, 1000, &px), GMARK_CSS_OK);
  EXPECT_EQ(px, 32) << "the calculation's lengths are computed px";
  ASSERT_EQ(used("width", "calc-size(any, 1em + 30%)", 999, true, 1000, &px), GMARK_CSS_OK);
  EXPECT_EQ(px, 316);
  ASSERT_EQ(used("width", "calc-size(any, 0px)", 999, true, 1000, &px), GMARK_CSS_OK);
  EXPECT_EQ(px, 0) << "a calculation that computed to a length (the pinned calc-size-parsing.html refuses calc-size(0px, 0): a number is not a length)";
  ASSERT_EQ(used("width", "calc-size(min-content, round(up, size, 20px))", 41, true, 0, &px), GMARK_CSS_OK);
  EXPECT_EQ(px, 60);
  EXPECT_EQ(used("width", "100px", 1, true, 1, &px), GMARK_CSS_E_INVALID) << "not a calc-size()";
  EXPECT_EQ(gmark_css_calc_size_resolve(nullptr, 1, true, 1, &px), GMARK_CSS_E_INVALID);
}

/* 7.3: each side is prepared for interpolation (a calc-size() basis is replaced by its basis with its calculation substituted for `size`; a length basis is `any` with the length substituted;
   a percentage basis is `100%`, de-percentified and substituted), and two prepared bases that are the same or of which one is `any` interpolate their calculations. The expected values are
   the pinned page's, which is read through the typed object model: the computed value here serializes the same way. */
TEST(CssCalcSize, CalcSizeValuesArePreparedAndInterpolated) {
  EXPECT_EQ(blend("height", "auto", "calc-size(any, 0px)", 0.75), "calc-size(auto, 0px + (0.25 * size))") << "a keyword with a compatible calc-size() needs no interpolate-size";
  EXPECT_EQ(blend("width", "calc-size(fit-content, 20px)", "calc-size(calc-size(fit-content, 40px), size)", 0.75), "calc-size(fit-content, 35px)");
  EXPECT_EQ(blend("width", "calc-size(any, 20px)", "calc-size(calc-size(fit-content, 40px), size)", 0.75), "calc-size(fit-content, 35px)");
  EXPECT_EQ(blend("width", "calc-size(calc-size(any, 30px), 20px)", "calc-size(calc-size(fit-content, 40px), size)", 0.75), "calc-size(fit-content, 35px)");
  EXPECT_EQ(blend("width", "calc-size(fit-content, 20px)", "calc-size(calc-size(fit-content, 3 * size + 10px), min(size + 20px, 2 * size - 30px) + ((2 * size) + 80px))", 0.75),
      "calc-size(fit-content, 5px + (0.75 * (80px + min(30px + (3 * size), -30px + (2 * (10px + (3 * size)))) + (2 * (10px + (3 * size))))))");
  EXPECT_EQ(blend("width", "calc-size(50%, size)", "calc-size(calc-size(45%, (2 * size)), size + 20px)", 0.75), "calc-size(100%, (0.125 * size) + (0.75 * (20px + (0.9 * size))))");
  EXPECT_EQ(blend("width", "calc-size(40%, size)", "calc-size(calc-size(10px, (2 * size)), size + 20px)", 0.75), "calc-size(100%, 30px + (0.1 * size))");
  EXPECT_EQ(blend("width", "calc-size(80px, size)", "calc-size(calc-size(10px, (2 * size)), size + 20px)", 0.75), "calc-size(any, 50px)");
  EXPECT_EQ(blend("width", "calc-size(80px, size)", "calc-size(calc-size(any, 20px), size + 20px)", 0.75), "calc-size(any, 50px)");
  // the ends are the values themselves
  EXPECT_EQ(blend("height", "auto", "calc-size(any, 0px)", 0), "auto");
  EXPECT_EQ(blend("height", "auto", "calc-size(any, 0px)", 1), "calc-size(any, 0px)");
}

/* Two results of the pinned page that the pinned text does not give. "0px" and a nested calc-size(): the text makes `0px` `calc-size(any, 0px)` and prepares the other side, whose nested
   basis is replaced by its basis with its calculation substituted ("The calc-size basis of the outer function is replaced with that of the inner function"), where the page keeps the
   nesting: the two are the same size. And `(4 * size) * 0.25`: the simplification of a product multiplies its numbers and returns the product ("If root has multiple children that are
   numbers ... replace them with a single number"; a product of a number and `size` is not "only numeric values"), so it is `(1 * size)` where the page has `size`. */
TEST(CssCalcSize, ThePreparationIsTheTextsWhereThePinnedPageDiffers) {
  EXPECT_EQ(blend("height", "0px", "calc-size(calc-size(min-content, size + 20px), 2 * size)", 0.75), "calc-size(min-content, 0px + (1.5 * (20px + size)))")
      << "the page has calc-size(calc-size(min-content, 20px + size), 0px + (1.5 * size))";
  EXPECT_EQ(blend("height", "calc-size(min-content, size * 4)", "calc-size(calc-size(min-content, size + 20px), 2 * size)", 0.75), "calc-size(min-content, (1 * size) + (1.5 * (20px + size)))")
      << "the page has calc-size(min-content, size + (1.5 * (20px + size)))";
}

/* "If they are identical, the result's calc-size basis is that basis. If either is any, the result's calc-size basis is the non-any basis. Otherwise (if they don't match and neither side is
   any), the values cannot be interpolated." */
TEST(CssCalcSize, BasesThatDoNotMatchAreDiscrete) {
  EXPECT_EQ(blend("width", "calc-size(min-content, size)", "calc-size(max-content, size)", 0.25), "calc-size(min-content, size) [discrete]");
  EXPECT_EQ(blend("width", "calc-size(min-content, size)", "calc-size(max-content, size)", 0.5), "calc-size(max-content, size) [discrete]");
  EXPECT_EQ(blend("width", "auto", "calc-size(fit-content, size)", 0.75), "calc-size(fit-content, size) [discrete]");
  EXPECT_EQ(blend("width", "calc-size(50%, size)", "calc-size(min-content, size)", 0.5), "calc-size(min-content, size) [discrete]") << "a percentage basis is 100%, which is no keyword";
  EXPECT_EQ(blend("width", "fit-content(10px)", "calc-size(fit-content(20px), size)", 0.5), "calc-size(fit-content(20px), size) [discrete]") << "fit-content() of two lengths are two bases";
  EXPECT_EQ(blend("width", "fit-content(10px)", "calc-size(any, 10px)", 0.75), "calc-size(fit-content(10px), 7.5px + (0.25 * size))");
}

/* 7.4: "numeric-only: A <size-keyword> can only be combined with a compatible <calc-size()>"; "allow-keywords: Sizing values can also be combined if one of them is an <size-keyword> and the
   other is a <length-percentage>", the keyword being `calc-size(keyword, size)` and the length `calc-size(any, length)`. Two keywords, `none` and a property that is no sizing property are
   not. */
TEST(CssCalcSize, InterpolateSizeLetsAKeywordCombineWithALengthPercentage) {
  EXPECT_EQ(blend("width", "auto", "100px", 0.75), "100px [discrete]");
  EXPECT_EQ(blend("width", "auto", "100px", 0.75, "allow-keywords"), "calc-size(auto, 75px + (0.25 * size))");
  EXPECT_EQ(blend("width", "100px", "auto", 0.75, "allow-keywords"), "calc-size(auto, 25px + (0.75 * size))");
  EXPECT_EQ(blend("block-size", "min-content", "50%", 0.75, "allow-keywords"), "calc-size(min-content, 37.5% + (0.25 * size))");
  EXPECT_EQ(blend("max-height", "fit-content", "calc(10px + 5%)", 0.5, "allow-keywords"), "calc-size(fit-content, 2.5% + 5px + (0.5 * size))");
  EXPECT_EQ(blend("width", "auto", "min-content", 0.75, "allow-keywords"), "min-content [discrete]");
  EXPECT_EQ(blend("max-width", "none", "100px", 0.25, "allow-keywords"), "none [discrete]");
  EXPECT_EQ(blend("flex-basis", "auto", "100px", 0.75, "allow-keywords"), "100px [discrete]") << "flex-basis is not one of the sizing properties";
  EXPECT_EQ(blend("flex-basis", "content", "calc-size(any, 100px)", 0.75), "calc-size(content, 75px + (0.25 * size))") << "a calc-size() of it interpolates all the same";
}

/* Addition (a composite operation) of a size keyword and a length under allow-keywords is the sum of the two calculations: the pinned interpolate-size-width-composition.html
   adds 100px to `auto` (200px) for 300px. */
TEST(CssCalcSize, AdditionOfAKeywordAndALengthAddsTheCalculations) {
  Context ctx(R());
  Block blk(R(), "width: auto; min-width: 100px; max-width: fit-content; height: min-content");
  Style s;
  s.compute(ctx, &blk);
  const GMARK_CSS_Value * a = gmark_css_computed_root(s.s, find(R(), "min-width"));
  const GMARK_CSS_Value * b = gmark_css_computed_root(s.s, find(R(), "width"));
  char * t = nullptr;
  size_t n = 0;
  bool discrete = false, handled = false;
  ASSERT_EQ(css_interp_calc_size(nullptr, CSS_BLEND_ADD, a, b, 1.0, true, true, &t, &n, &discrete, &handled), GMARK_CSS_OK);
  ASSERT_TRUE(handled);
  EXPECT_FALSE(discrete);
  EXPECT_EQ(computed(ctx, "width", std::string(t, n)), "calc-size(auto, 100px + size)");
  gmark_css_serialize_buffer_free(nullptr, t);
  t = nullptr;
  ASSERT_EQ(css_interp_calc_size(nullptr, CSS_BLEND_ADD, gmark_css_computed_root(s.s, find(R(), "height")), b, 1.0, true, true, &t, &n, &discrete, &handled), GMARK_CSS_OK);
  EXPECT_FALSE(handled) << "two keywords are not combined: the addition is css_interp_text()'s, which replaces";
  ASSERT_EQ(css_interp_calc_size(nullptr, CSS_BLEND_ADD, a, b, 1.0, true, false, &t, &n, &discrete, &handled), GMARK_CSS_OK);
  EXPECT_FALSE(handled) << "numeric-only";
}

/* "If this substitution would produce a value larger than an UA-defined limit, return failure": a calculation that grows past the limit when it is substituted is discrete. */
TEST(CssCalcSize, ASubstitutionPastTheLimitIsDiscrete) {
  const std::string inner = "calc-size(min-content, size + 1px + 2px + 3px + 4px + 5px + 6px + 7px + 8px + 9px + 10px)";
  const auto with_terms = [&](int levels) {
    std::string calc = "size";
    for (int i = 0; i < levels; i++) {
      calc = "(" + calc + " + " + calc + " + " + calc + " + " + calc + ")";
    }
    return "calc-size(" + inner + ", " + calc + ")";
  };
  Context ctx(R());
  // 4^2 substitutions of the inner calculation are within the limit (the control); 4^6 are past it, and the value itself is a calc-size() all the same
  const std::string small = blend("width", "calc-size(min-content, size)", with_terms(2), 0.25);
  EXPECT_EQ(small.find("[discrete]"), std::string::npos) << small.substr(0, 200);
  EXPECT_EQ(small.rfind("calc-size(min-content, ", 0), 0u) << small.substr(0, 200);
  const std::string big = with_terms(6);
  EXPECT_EQ(computed(ctx, "width", big).rfind("calc-size(calc-size(min-content, ", 0), 0u);
  const std::string out = blend("width", "calc-size(min-content, size)", big, 0.25);
  EXPECT_NE(out.find("[discrete]"), std::string::npos) << out.substr(0, 200);
  EXPECT_EQ(out.rfind("calc-size(min-content, size)", 0), 0u) << "below 0.5 the start";
}
