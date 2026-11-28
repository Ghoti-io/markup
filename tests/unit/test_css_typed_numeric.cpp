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
 * CSS Typed OM, the keyword and numeric values (css_typed.h). The text is CSS Typed OM Level 1 ("Numeric Values", "Numeric Value Typing", the serialization of the numeric classes); each test quotes
 * the sentence it checks, and the cases of the pinned web-platform-tests (css/css-typed-om/stylevalue-subclasses/numeric-objects) are among them.
 */

#include <cmath>
#include <initializer_list>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css/css_typed.h>

namespace {

/// A value that releases itself.
struct V {
  GMARK_Typed_Value * v = nullptr;
  V() = default;
  explicit V(GMARK_Typed_Value * made) : v(made) {}
  V(const V &) = delete;
  V & operator=(const V &) = delete;
  V(V && o) noexcept : v(o.v) { o.v = nullptr; }
  V & operator=(V && o) noexcept {
    if (this != &o) {
      gmark_typed_release(v);
      v = o.v;
      o.v = nullptr;
    }
    return *this;
  }
  ~V() { gmark_typed_release(v); }
  /// The address to give a function that makes a value: what this held is released first, so that a test may reuse one variable.
  GMARK_Typed_Value ** out() {
    gmark_typed_release(v);
    v = nullptr;
    return &v;
  }
};

GMARK_Typed_Numberish N(double x) {
  GMARK_Typed_Numberish n;
  n.number = x;
  n.value = nullptr;
  return n;
}

GMARK_Typed_Numberish N(const V & x) {
  GMARK_Typed_Numberish n;
  n.number = 0;
  n.value = x.v;
  return n;
}

V unit(double x, const char * u) {
  GMARK_Typed_Value * v = nullptr;
  EXPECT_EQ(gmark_typed_unit_new(nullptr, x, u, strlen(u), &v), GMARK_CSS_OK) << u;
  return V(v);
}

V math(GMARK_Typed_Kind kind, std::initializer_list<GMARK_Typed_Numberish> args, GMARK_CSS_Status want = GMARK_CSS_OK) {
  std::vector<GMARK_Typed_Numberish> a(args);
  GMARK_Typed_Value * v = nullptr;
  EXPECT_EQ(gmark_typed_math_new(nullptr, kind, a.data(), a.size(), &v), want);
  return V(v);
}

GMARK_CSS_Status op(const V & self, GMARK_Typed_Op o, std::initializer_list<GMARK_Typed_Numberish> args, V * out) {
  std::vector<GMARK_Typed_Numberish> a(args);
  GMARK_Typed_Value * v = nullptr;
  const GMARK_CSS_Status st = gmark_typed_numeric_op(self.v, o, a.data(), a.size(), &v);
  if (out) {
    *out = V(v);
  }
  else {
    gmark_typed_release(v);
  }
  return st;
}

std::string str(const V & v) {
  char * s = nullptr;
  size_t n = 0;
  if (gmark_typed_to_string(v.v, &s, &n) != GMARK_CSS_OK) {
    return "<error>";
  }
  std::string r(s, n);
  gmark_typed_string_free(nullptr, s);
  return r;
}

std::string type_text(const V & v) {
  GMARK_Typed_Type t;
  if (gmark_typed_numeric_type(v.v, &t) != GMARK_CSS_OK) {
    return "<error>";
  }
  static const char * const names[] = {"length", "angle", "time", "frequency", "resolution", "flex", "percent"};
  std::string r;
  for (int i = 0; i < GMARK_TYPED_BASE_COUNT; i++) {
    if (t.power[i]) {
      r += std::string(r.empty() ? "" : ",") + names[i] + ":" + std::to_string(t.power[i]);
    }
  }
  if (t.percent_hint >= 0) {
    r += std::string(r.empty() ? "" : ",") + "hint=" + names[t.percent_hint];
  }
  return r;
}

const GMARK_CSS_Status TYPE_ERROR = GMARK_CSS_E_TYPE_ERROR;

/* ---- CSSKeywordValue ------------------------------------------------------------------------------------------------------------------------------ */

// "If |value| is the empty string, throw a TypeError."; the serialization of a keyword value is its value.
// stylevalue-serialization/cssKeywordValue.tentative.html: "serializes to escaped strings" (CSS.escape(' Hello World'))
TEST(TypedKeyword, ASerializationIsTheIdentifierItSpells) {
  for (const auto & row : std::vector<std::pair<std::string, std::string>>{{" Hello World", "\\ Hello\\ World"}, {"3", "\\33 "}, {"auto", "auto"}, {"a-b_c", "a-b_c"}, {"--x", "--x"}, {"x\"y", "x\\\"y"}}) {
    GMARK_Typed_Value * k = nullptr;
    ASSERT_EQ(gmark_typed_keyword_new(nullptr, row.first.data(), row.first.size(), &k), GMARK_CSS_OK);
    V keep(k);
    EXPECT_EQ(str(keep), row.second) << row.first;
    size_t n = 0;
    const char * value = gmark_typed_keyword_value(k, &n);
    EXPECT_EQ(std::string(value, n), row.first) << "the value is not escaped";
  }
}

TEST(TypedKeyword, TheValueIsKeptAndAnEmptyOneIsATypeError) {
  GMARK_Typed_Value * k = nullptr;
  ASSERT_EQ(gmark_typed_keyword_new(nullptr, "auto", 4, &k), GMARK_CSS_OK);
  V keep(k);
  EXPECT_EQ(gmark_typed_kind(k), GMARK_TYPED_KEYWORD);
  EXPECT_FALSE(gmark_typed_is_numeric(k));
  size_t n = 0;
  EXPECT_STREQ(gmark_typed_keyword_value(k, &n), "auto");
  EXPECT_EQ(n, 4u);
  EXPECT_EQ(str(keep), "auto");
  EXPECT_EQ(gmark_typed_keyword_set_value(k, "CAPS", 4), GMARK_CSS_OK);
  EXPECT_EQ(str(keep), "CAPS") << "the case is kept";
  EXPECT_EQ(gmark_typed_keyword_set_value(k, "", 0), TYPE_ERROR);
  EXPECT_STREQ(gmark_typed_keyword_value(k, nullptr), "CAPS");
  GMARK_Typed_Value * bad = nullptr;
  EXPECT_EQ(gmark_typed_keyword_new(nullptr, "", 0, &bad), TYPE_ERROR);
  EXPECT_EQ(bad, nullptr);
  EXPECT_STREQ(gmark_typed_error_name(TYPE_ERROR), "TypeError");
}

/* ---- CSSUnitValue --------------------------------------------------------------------------------------------------------------------------------- */

// cssUnitValue.html: "Constructing CSSUnitValue with an unknown unit throws a TypeError", "with a empty string unit throws a TypeError", and the unit is the given one in lower case.
TEST(TypedUnit, AnUnknownOrEmptyUnitIsATypeErrorAndAValidOneIsKeptInLowerCase) {
  GMARK_Typed_Value * v = nullptr;
  EXPECT_EQ(gmark_typed_unit_new(nullptr, 0, "lemon", 5, &v), TYPE_ERROR);
  EXPECT_EQ(gmark_typed_unit_new(nullptr, 0, "", 0, &v), TYPE_ERROR);
  EXPECT_EQ(gmark_typed_unit_new(nullptr, 0, "dB", 2, &v), TYPE_ERROR) << "a unit with no base type of the draft";
  const char * valid[] = {"number", "percent", "em", "Q", "PX", "HZ", "kHz", "dppx", "x", "fr", "turn", "ms", "cqmin", "svh"};
  for (const char * u : valid) {
    V made = unit(-3.14, u);
    EXPECT_EQ(gmark_typed_unit_value(made.v), -3.14) << u;
    std::string low = u;
    for (char & c : low) {
      c = (char)tolower((unsigned char)c);
    }
    EXPECT_EQ(std::string(gmark_typed_unit_name(made.v)), low) << u;
  }
}

// The serialization of a unit value: the number, then `%` for a percent, nothing for a number, else the unit.
TEST(TypedUnit, ASerializationIsTheNumberAndItsUnit) {
  EXPECT_EQ(str(unit(42, "px")), "42px");
  EXPECT_EQ(str(unit(1.5, "number")), "1.5");
  EXPECT_EQ(str(unit(50, "percent")), "50%");
  EXPECT_EQ(str(unit(-0.5, "em")), "-0.5em");
  EXPECT_EQ(str(unit(3, "Q")), "3q");
}

/* ---- types ---------------------------------------------------------------------------------------------------------------------------------------- */

// "create a type": number is the empty map, percent is «[ "percent" → 1 ]», and a unit of a base type is that base type with power 1.
TEST(TypedType, TheTypeOfAUnitValueIsItsBaseType) {
  EXPECT_EQ(type_text(unit(1, "number")), "");
  EXPECT_EQ(type_text(unit(1, "percent")), "percent:1");
  EXPECT_EQ(type_text(unit(1, "px")), "length:1");
  EXPECT_EQ(type_text(unit(1, "deg")), "angle:1");
  EXPECT_EQ(type_text(unit(1, "ms")), "time:1");
  EXPECT_EQ(type_text(unit(1, "khz")), "frequency:1");
  EXPECT_EQ(type_text(unit(1, "dpi")), "resolution:1");
  EXPECT_EQ(type_text(unit(1, "fr")), "flex:1");
}

// Chromium 156 answers {length: 1, percentHint: "length"} for `CSS.px(1).add(CSS.percent(1))`: "add two types" applies the hint of the one that has a base type to the percent.
TEST(TypedType, AddingALengthAndAPercentGivesALengthWithAPercentHint) {
  V sum = math(GMARK_TYPED_SUM, {N(unit(1, "px")), N(unit(1, "percent"))});
  EXPECT_EQ(type_text(sum), "length:1,hint=length");
  V product = math(GMARK_TYPED_PRODUCT, {N(unit(1, "px")), N(unit(1, "px"))});
  EXPECT_EQ(type_text(product), "length:2");
  V quotient;
  EXPECT_EQ(op(unit(1, "px"), GMARK_TYPED_OP_DIV, {N(unit(1, "s"))}, &quotient), GMARK_CSS_OK);
  EXPECT_EQ(type_text(quotient), "length:1,time:-1");
}

// "If |type| is failure, throw a TypeError": px and s do not add; two different percent hints do not add.
TEST(TypedType, TypesThatCannotBeAddedAreATypeError) {
  math(GMARK_TYPED_SUM, {N(unit(1, "px")), N(unit(1, "s"))}, TYPE_ERROR);
  math(GMARK_TYPED_MIN, {N(unit(1, "px")), N(unit(1, "deg"))}, TYPE_ERROR);
  V a = math(GMARK_TYPED_SUM, {N(unit(1, "px")), N(unit(1, "percent"))});
  V b = math(GMARK_TYPED_SUM, {N(unit(1, "deg")), N(unit(1, "percent"))});
  math(GMARK_TYPED_SUM, {N(a), N(b)}, TYPE_ERROR);
  math(GMARK_TYPED_CLAMP, {N(unit(1, "px")), N(unit(2, "px")), N(unit(3, "s"))}, TYPE_ERROR);
}

/* ---- math values and arithmetic ------------------------------------------------------------------------------------------------------------------- */

// "If |args| is empty, throw a SyntaxError" for a sum, a product, a min and a max; the operator names.
TEST(TypedMath, ASumOfNothingIsASyntaxErrorAndTheOperatorsAreNamed) {
  math(GMARK_TYPED_SUM, {}, GMARK_CSS_E_SYNTAX);
  math(GMARK_TYPED_PRODUCT, {}, GMARK_CSS_E_SYNTAX);
  math(GMARK_TYPED_MIN, {}, GMARK_CSS_E_SYNTAX);
  math(GMARK_TYPED_MAX, {}, GMARK_CSS_E_SYNTAX);
  EXPECT_STREQ(gmark_typed_math_operator(math(GMARK_TYPED_SUM, {N(1.0)}).v), "sum");
  EXPECT_STREQ(gmark_typed_math_operator(math(GMARK_TYPED_PRODUCT, {N(1.0)}).v), "product");
  EXPECT_STREQ(gmark_typed_math_operator(math(GMARK_TYPED_NEGATE, {N(1.0)}).v), "negate");
  EXPECT_STREQ(gmark_typed_math_operator(math(GMARK_TYPED_INVERT, {N(1.0)}).v), "invert");
  EXPECT_STREQ(gmark_typed_math_operator(math(GMARK_TYPED_MIN, {N(1.0)}).v), "min");
  EXPECT_STREQ(gmark_typed_math_operator(math(GMARK_TYPED_MAX, {N(1.0)}).v), "max");
  EXPECT_STREQ(gmark_typed_math_operator(math(GMARK_TYPED_CLAMP, {N(1.0), N(2.0), N(3.0)}).v), "clamp");
  EXPECT_EQ(gmark_typed_math_operator(unit(1, "px").v), nullptr);
}

// "If all of the items in |values| are CSSUnitValues and have the same unit, return a new CSSUnitValue ... the sum ... done left to right".
TEST(TypedMath, AddOfTheSameUnitIsAUnitValueAndOfAnotherIsASum) {
  V r;
  ASSERT_EQ(op(unit(1, "px"), GMARK_TYPED_OP_ADD, {N(unit(2, "px")), N(3.0 - 3.0 + 4.0 * 0)}, &r), TYPE_ERROR) << "a bare number is `number`, not px";
  ASSERT_EQ(op(unit(1, "px"), GMARK_TYPED_OP_ADD, {N(unit(2, "px")), N(unit(3, "px"))}, &r), GMARK_CSS_OK);
  EXPECT_EQ(str(r), "6px");
  ASSERT_EQ(op(unit(1, "px"), GMARK_TYPED_OP_ADD, {N(unit(2, "em"))}, &r), GMARK_CSS_OK);
  EXPECT_EQ(gmark_typed_kind(r.v), GMARK_TYPED_SUM);
  EXPECT_EQ(str(r), "calc(1px + 2em)");
  // a sum that is added to keeps its own values in front
  V r2;
  ASSERT_EQ(op(r, GMARK_TYPED_OP_ADD, {N(unit(3, "percent"))}, &r2), GMARK_CSS_OK);
  EXPECT_EQ(gmark_typed_math_count(r2.v), 3u);
  EXPECT_EQ(str(r2), "calc(1px + 2em + 3%)");
  EXPECT_EQ(op(unit(1, "px"), GMARK_TYPED_OP_ADD, {N(unit(1, "s"))}, &r), TYPE_ERROR);
  // left to right: ((0.1 + 0.2) + 0.3) is not 0.1 + (0.2 + 0.3)
  ASSERT_EQ(op(unit(0.1, "px"), GMARK_TYPED_OP_ADD, {N(unit(0.2, "px")), N(unit(0.3, "px"))}, &r), GMARK_CSS_OK);
  EXPECT_EQ(gmark_typed_unit_value(r.v), (0.1 + 0.2) + 0.3);
}

// sub: "[negating] the value" and add; negating a unit value negates its number, negating a negate is its operand, anything else is a CSSMathNegate.
TEST(TypedMath, SubNegatesTheArgumentsAndAddsThem) {
  V r;
  ASSERT_EQ(op(unit(5, "px"), GMARK_TYPED_OP_SUB, {N(unit(2, "px"))}, &r), GMARK_CSS_OK);
  EXPECT_EQ(str(r), "3px");
  ASSERT_EQ(op(unit(5, "px"), GMARK_TYPED_OP_SUB, {N(unit(2, "em"))}, &r), GMARK_CSS_OK);
  EXPECT_EQ(str(r), "calc(5px + -2em)") << "negating a unit value negates its number";
  V built = math(GMARK_TYPED_SUM, {N(unit(5, "px")), N(math(GMARK_TYPED_NEGATE, {N(unit(2, "em"))}))});
  EXPECT_EQ(str(built), "calc(5px - 2em)") << "a CSSMathNegate in a sum is written as a subtraction";
  V neg = math(GMARK_TYPED_NEGATE, {N(unit(2, "em"))});
  V r2;
  ASSERT_EQ(op(unit(5, "px"), GMARK_TYPED_OP_SUB, {N(neg)}, &r2), GMARK_CSS_OK);
  EXPECT_EQ(str(r2), "calc(5px + 2em)") << "the negation of a negate is its value";
}

// mul: "all ... CSSUnitValues with unit number" gives a number; all numbers but one gives that unit; else a CSSMathProduct if the types multiply.
TEST(TypedMath, MulOfNumbersAndAUnitIsAUnitValueAndOfTwoUnitsAProduct) {
  V r;
  ASSERT_EQ(op(unit(2, "number"), GMARK_TYPED_OP_MUL, {N(3.0), N(4.0)}, &r), GMARK_CSS_OK);
  EXPECT_EQ(str(r), "24");
  ASSERT_EQ(op(unit(2, "px"), GMARK_TYPED_OP_MUL, {N(3.0)}, &r), GMARK_CSS_OK);
  EXPECT_EQ(str(r), "6px");
  ASSERT_EQ(op(unit(2, "px"), GMARK_TYPED_OP_MUL, {N(unit(3, "px"))}, &r), GMARK_CSS_OK);
  EXPECT_EQ(str(r), "calc(2px * 3px)");
  EXPECT_EQ(type_text(r), "length:2");
}

// div: "[inverting] the value" then mul; inverting a number is its reciprocal, and 0 or -0 is a RangeError; anything else is a CSSMathInvert.
TEST(TypedMath, DivInvertsTheArgumentsAndAZeroNumberIsARangeError) {
  V r;
  ASSERT_EQ(op(unit(6, "px"), GMARK_TYPED_OP_DIV, {N(2.0)}, &r), GMARK_CSS_OK);
  EXPECT_EQ(str(r), "3px");
  EXPECT_EQ(op(unit(6, "px"), GMARK_TYPED_OP_DIV, {N(0.0)}, &r), GMARK_CSS_E_RANGE_ERROR);
  EXPECT_EQ(op(unit(6, "px"), GMARK_TYPED_OP_DIV, {N(-0.0)}, &r), GMARK_CSS_E_RANGE_ERROR);
  ASSERT_EQ(op(unit(6, "px"), GMARK_TYPED_OP_DIV, {N(unit(2, "s"))}, &r), GMARK_CSS_OK);
  EXPECT_EQ(str(r), "calc(6px / 2s)") << "a CSSMathInvert in a product is written as a division";
  EXPECT_STREQ(gmark_typed_error_name(GMARK_CSS_E_RANGE_ERROR), "RangeError");
}

// min and max: the same unit gives a unit value, else the math value if the types add.
TEST(TypedMath, MinAndMax) {
  V r;
  ASSERT_EQ(op(unit(3, "px"), GMARK_TYPED_OP_MIN, {N(unit(1, "px")), N(unit(2, "px"))}, &r), GMARK_CSS_OK);
  EXPECT_EQ(str(r), "1px");
  ASSERT_EQ(op(unit(3, "px"), GMARK_TYPED_OP_MAX, {N(unit(1, "px")), N(unit(2, "px"))}, &r), GMARK_CSS_OK);
  EXPECT_EQ(str(r), "3px");
  ASSERT_EQ(op(unit(3, "px"), GMARK_TYPED_OP_MIN, {N(unit(1, "em"))}, &r), GMARK_CSS_OK);
  EXPECT_EQ(str(r), "min(3px, 1em)");
  EXPECT_EQ(op(unit(3, "px"), GMARK_TYPED_OP_MAX, {N(unit(1, "s"))}, &r), TYPE_ERROR);
}

// equals: the same interface with equal values in the same order.
TEST(TypedMath, EqualsIsExactStructure) {
  bool eq = false;
  ASSERT_EQ(gmark_typed_numeric_equals(unit(1, "px").v, std::vector<GMARK_Typed_Numberish>{N(unit(1, "px"))}.data(), 1, &eq), GMARK_CSS_OK);
  EXPECT_TRUE(eq);
  V a = math(GMARK_TYPED_SUM, {N(unit(1, "px")), N(unit(2, "px"))});
  V b = math(GMARK_TYPED_SUM, {N(unit(2, "px")), N(unit(1, "px"))});
  V c = math(GMARK_TYPED_SUM, {N(unit(1, "px")), N(unit(2, "px"))});
  ASSERT_EQ(gmark_typed_numeric_equals(a.v, std::vector<GMARK_Typed_Numberish>{N(b)}.data(), 1, &eq), GMARK_CSS_OK);
  EXPECT_FALSE(eq) << "the order of the operands counts";
  ASSERT_EQ(gmark_typed_numeric_equals(a.v, std::vector<GMARK_Typed_Numberish>{N(c)}.data(), 1, &eq), GMARK_CSS_OK);
  EXPECT_TRUE(eq);
  ASSERT_EQ(gmark_typed_numeric_equals(unit(1, "number").v, std::vector<GMARK_Typed_Numberish>{N(1.0)}.data(), 1, &eq), GMARK_CSS_OK);
  EXPECT_TRUE(eq) << "a bare number is the unit value number";
  ASSERT_EQ(gmark_typed_numeric_equals(unit(1, "px").v, std::vector<GMARK_Typed_Numberish>{N(unit(1, "em"))}.data(), 1, &eq), GMARK_CSS_OK);
  EXPECT_FALSE(eq);
}

/* ---- to() and toSum() ----------------------------------------------------------------------------------------------------------------------------- */

// to.tentative.any.js: a unit that has no type is a SyntaxError; "Converting a CSSUnitValue to an incompatible unit throws TypeError"; a unit to its own is itself; compatible units convert.
TEST(TypedConvert, ToConvertsWithinATypeAndRefusesTheRest) {
  V r;
  EXPECT_EQ(gmark_typed_numeric_to(unit(1, "px").v, "lemon", 5, r.out()), GMARK_CSS_E_SYNTAX);
  EXPECT_EQ(gmark_typed_numeric_to(unit(1, "px").v, "number", 6, r.out()), TYPE_ERROR);
  ASSERT_EQ(gmark_typed_numeric_to(unit(1, "in").v, "px", 2, r.out()), GMARK_CSS_OK);
  EXPECT_EQ(str(r), "96px");
  V cm;
  ASSERT_EQ(gmark_typed_numeric_to(unit(1, "in").v, "cm", 2, cm.out()), GMARK_CSS_OK);
  EXPECT_NEAR(gmark_typed_unit_value(cm.v), 2.54, 1e-12);
  V rad;
  ASSERT_EQ(gmark_typed_numeric_to(unit(180, "deg").v, "rad", 3, rad.out()), GMARK_CSS_OK);
  EXPECT_NEAR(gmark_typed_unit_value(rad.v), 3.14159265358979323846 /* pi: M_PI is not standard C++ */, 1e-12);
  V s;
  ASSERT_EQ(gmark_typed_numeric_to(unit(1500, "ms").v, "s", 1, s.out()), GMARK_CSS_OK);
  EXPECT_EQ(str(s), "1.5s");
  V same;
  ASSERT_EQ(gmark_typed_numeric_to(unit(7, "em").v, "em", 2, same.out()), GMARK_CSS_OK);
  EXPECT_EQ(str(same), "7em");
  EXPECT_EQ(gmark_typed_numeric_to(unit(7, "em").v, "px", 2, r.out()), TYPE_ERROR) << "a relative unit has no ratio";
  // a math value with one term converts as the sum of it
  V sum = math(GMARK_TYPED_SUM, {N(unit(1, "px")), N(unit(1, "px"))});
  ASSERT_EQ(gmark_typed_numeric_to(sum.v, "px", 2, r.out()), GMARK_CSS_OK);
  EXPECT_EQ(str(r), "2px");
  V prod = math(GMARK_TYPED_PRODUCT, {N(unit(2, "px")), N(3.0)});
  ASSERT_EQ(gmark_typed_numeric_to(prod.v, "px", 2, r.out()), GMARK_CSS_OK);
  EXPECT_EQ(str(r), "6px");
  // "Converting a CSSNumericValue with invalid sum value throws TypeError", and with more than one term
  V mx = math(GMARK_TYPED_MAX, {N(1.0), N(unit(1, "px"))}, TYPE_ERROR);
  V two = math(GMARK_TYPED_PRODUCT, {N(unit(1, "px")), N(unit(1, "s"))});
  EXPECT_EQ(gmark_typed_numeric_to(two.v, "number", 6, r.out()), TYPE_ERROR);
  V mm = math(GMARK_TYPED_MIN, {N(unit(1, "cm")), N(unit(1, "mm"))});
  ASSERT_EQ(gmark_typed_numeric_to(mm.v, "mm", 2, r.out()), GMARK_CSS_OK);
  EXPECT_EQ(str(r), "1mm");
}

// toSum(): a sum of unit values; with no units, "sort ... in code point order according to the unit"; with units, one of each (the compatible ones added), and a unit not asked for is a TypeError.
TEST(TypedConvert, ToSumGivesOneUnitValueForEachUnit) {
  V r;
  V mixed = math(GMARK_TYPED_SUM, {N(unit(1, "px")), N(unit(2, "em")), N(unit(1, "in"))});
  ASSERT_EQ(gmark_typed_numeric_to_sum(mixed.v, nullptr, nullptr, 0, r.out()), GMARK_CSS_OK);
  EXPECT_EQ(str(r), "calc(2em + 97px)") << "1in is 96px; the units sort";
  const char * units[] = {"px", "em"};
  const size_t lens[] = {2, 2};
  ASSERT_EQ(gmark_typed_numeric_to_sum(mixed.v, units, lens, 2, r.out()), GMARK_CSS_OK);
  EXPECT_EQ(str(r), "calc(97px + 2em)");
  const char * only[] = {"px"};
  const size_t one[] = {2};
  EXPECT_EQ(gmark_typed_numeric_to_sum(mixed.v, only, one, 1, r.out()), TYPE_ERROR) << "this had units that were not asked for";
  const char * bad[] = {"lemon"};
  const size_t blen[] = {5};
  EXPECT_EQ(gmark_typed_numeric_to_sum(mixed.v, bad, blen, 1, r.out()), GMARK_CSS_E_SYNTAX);
  // "Return a new CSSMathSum whose values is result": a sum has one type, so units that do not add (px and s) are a TypeError (the pinned toSum.tentative.html)
  V px = unit(1, "px");
  const char * apart[] = {"px", "s"};
  const size_t alen[] = {2, 1};
  EXPECT_EQ(gmark_typed_numeric_to_sum(px.v, apart, alen, 2, r.out()), TYPE_ERROR);
}

/* ---- serialization --------------------------------------------------------------------------------------------------------------------------------- */

// "serialize a CSSMathValue": calc( at the outside, ( inside, min() and max() with their arguments paren-less, " - " for a negate and " / " for an invert in a sum and a product.
TEST(TypedSerialize, MathValuesAreWrittenAsCalcMinAndMax) {
  V inner = math(GMARK_TYPED_SUM, {N(unit(1, "px")), N(unit(2, "em"))});
  V prod = math(GMARK_TYPED_PRODUCT, {N(inner), N(3.0)});
  EXPECT_EQ(str(prod), "calc((1px + 2em) * 3)");
  V neg = math(GMARK_TYPED_NEGATE, {N(unit(1, "em"))});
  EXPECT_EQ(str(neg), "calc(-1em)");
  V inv = math(GMARK_TYPED_INVERT, {N(unit(2, "number"))});
  EXPECT_EQ(str(inv), "calc(1 / 2)");
  V mn = math(GMARK_TYPED_MIN, {N(unit(1, "px")), N(math(GMARK_TYPED_SUM, {N(unit(1, "em")), N(unit(1, "px"))}))});
  EXPECT_EQ(str(mn), "min(1px, 1em + 1px)");
  V cl = math(GMARK_TYPED_CLAMP, {N(unit(1, "px")), N(unit(2, "em")), N(unit(3, "px"))});
  EXPECT_EQ(str(cl), "clamp(1px, 2em, 3px)");
}

/* ---- parse ---------------------------------------------------------------------------------------------------------------------------------------- */

// "Parse a component value" and reify: a number, a percentage and a dimension token; anything else, and a unit with no type, is a SyntaxError.
TEST(TypedParse, ANumberAPercentageAndADimensionAreUnitValues) {
  struct Row {
    const char * text;
    const char * out;
  };
  const Row ok[] = {{"1", "1"}, {" 1.5 ", "1.5"}, {"-0.25", "-0.25"}, {"+3", "3"}, {"1e3", "1000"}, {"50%", "50%"}, {"10px", "10px"}, {"2.5EM", "2.5em"}, {"90deg", "90deg"}, {"1E2px", "100px"}};
  for (const Row & r : ok) {
    GMARK_Typed_Value * v = nullptr;
    ASSERT_EQ(gmark_typed_numeric_parse(nullptr, r.text, strlen(r.text), &v), GMARK_CSS_OK) << r.text;
    V keep(v);
    EXPECT_EQ(str(keep), r.out) << r.text;
  }
  const char * bad[] = {"", "px", "1px 2px", "1 + 2", "10lemon", "auto", "1dB", "1e", "--1"};
  for (const char * t : bad) {
    GMARK_Typed_Value * v = nullptr;
    const GMARK_CSS_Status st = gmark_typed_numeric_parse(nullptr, t, strlen(t), &v);
    EXPECT_TRUE(st == GMARK_CSS_E_SYNTAX) << t << " " << st;
    EXPECT_EQ(v, nullptr);
  }
}

// parse.tentative.html: a calc() is read as the library simplifies it and reified ("reify a math expression"): a single value is a sum of one, compatible units are added (`calc(1px + 1in)` is
// 97px), min(), max() and clamp() are their classes, a subtraction is a negate and a division an invert.
TEST(TypedParse, ACalcIsTheSimplifiedCalculationAsObjects) {
  struct Row {
    const char * text;
    const char * out;
    const char * op;
  };
  const Row rows[] = {
      {"calc(10px)", "calc(10px)", "sum"},
      {"calc(1px + 1in)", "calc(97px)", "sum"},
      {"calc(1px + 2em)", "calc(1px + 2em)", "sum"},
      {"calc(9em - 8px + 1vh)", "calc(9em - 8px + 1vh)", "sum"},
      {"calc(1 + 4)", "calc(5)", "sum"},
      {"calc(2 * min(10px, 20%))", "calc(2 * min(10px, 20%))", "product"},
      {"calc(9em - 8px + 1vh + (2 * min(10px, 20%)))", "calc(9em - 8px + 1vh + (2 * min(10px, 20%)))", "sum"},
      {"min(10px, 10%)", "min(10px, 10%)", "min"},
      {"max(10px, 10%)", "max(10px, 10%)", "max"},
      {"clamp(10px, 10%, 20px)", "clamp(10px, 10%, 20px)", "clamp"},
      {"calc(1px - 2 * 3em)", "calc(1px - 6em)", "sum"},
      // recorded from Chromium 156 (Firefox 158 has no Typed OM): a negative leaf after the first term is a CSSMathNegate whether it was written `- 8px` or `+ -8px`, a subtracted negative leaf is positive
      {"calc(1em + -8px)", "calc(1em - 8px)", "sum"},
      {"calc(1em - -8px)", "calc(1em + 8px)", "sum"},
      {"calc(-8px + 1em)", "calc(-8px + 1em)", "sum"},
      {"calc(1em + 2px - 3px)", "calc(1em - 1px)", "sum"},
      {"calc(1em - (2px + 3px))", "calc(1em - 5px)", "sum"},
      {"calc(1em / 2)", "calc(0.5em)", "sum"},
      {"calc(2 / 4)", "calc(0.5)", "sum"},
      {"calc(1px + 2px)", "calc(3px)", "sum"},
      {"calc((1em))", "calc(1em)", "sum"},
      {"calc(-1 * 8px + 1em)", "calc(-8px + 1em)", "sum"},
  };
  for (const Row & r : rows) {
    GMARK_Typed_Value * v = nullptr;
    ASSERT_EQ(gmark_typed_numeric_parse(nullptr, r.text, strlen(r.text), &v), GMARK_CSS_OK) << r.text;
    V keep(v);
    EXPECT_STREQ(gmark_typed_math_operator(v), r.op) << r.text;
    EXPECT_EQ(str(keep), r.out) << r.text;
  }
  const char * bad[] = {"%#(", "calc(calc(1px * 2s) + 3%)", "calc(1 / sign(10em - 10rem))", "calc(sign(10em - 10rem))", "calc(sign(10rem - 1px) / 0)", "calc(", "foo(1)", "calc(1px +)", "calc(-(1px))", "calc(1em + -(8px))"};
  for (const char * t : bad) {
    GMARK_Typed_Value * v = nullptr;
    EXPECT_EQ(gmark_typed_numeric_parse(nullptr, t, strlen(t), &v), GMARK_CSS_E_SYNTAX) << t;
    EXPECT_EQ(v, nullptr) << t;
  }
}

}  // namespace
