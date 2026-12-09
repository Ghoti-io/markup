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
 * `font-size: math` and `math-depth` (MathML Core, "The math-depth property"): the scale between the inherited and the computed level, the constants of the inherited font's MATH table
 * through GMARK_CSS_Environment::math_constants, the mark of a size made without them, and the integers of `math-depth`. The expected sizes are those of the pinned
 * css/css-fonts/math-script-level-and-math-style pages (math-script-level-002 for a font without a MATH table, -004 for the constants).
 */

#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css.h>

#include "../css_compute_test_support.h"
#include "../css_test_support.h"

using namespace cmp;

namespace {

constexpr uint32_t MATH = GMARK_CSS_ASSUMED_MATH;

/// A parent and its child computed in one context; the child's font size in px, and the marks.
struct Pair {
  Context ctx;
  Block pb, cb;
  Style parent, child;
  Pair(const std::string & parent_decls, const std::string & decls, const GMARK_CSS_Environment * env = nullptr)
      : ctx(R(), env), pb(R(), parent_decls), cb(R(), decls) {
    parent.compute(ctx, &pb);
    EXPECT_EQ(parent.status, GMARK_CSS_OK) << parent_decls;
    child.compute(ctx, &cb, &parent);
  }
  double px(const Style & s) const {
    const GMARK_CSS_Value_Set * set = nullptr;
    if (!s.s || gmark_css_computed_value(s.s, find(R(), "font-size"), &set) != GMARK_CSS_OK) {
      return std::nan("");
    }
    const GMARK_CSS_Value * v = gmark_css_value_set_root(set);
    return v && v->kind == GMARK_CSS_VAL_DIMENSION && v->unit == GMARK_CSS_UNIT_PX ? v->number : std::nan("");
  }
  double size() const {
    return px(child);
  }
  uint32_t mark(const std::string & property = "font-size") const {
    return gmark_css_computed_assumed(child.s, find(R(), property));
  }
};

/// The size of an element `font-size: math; math-depth: <child>` under a parent of `parent_px` at `math-depth: <parent>`.
double scaled(double parent_px, const std::string & parent, const std::string & child, const GMARK_CSS_Environment * env = nullptr, uint32_t * mark = nullptr) {
  char px[64];
  std::snprintf(px, sizeof px, "%.17g", parent_px);
  Pair p(std::string("font-size: ") + px + "px; math-depth: " + parent, "font-size: math; math-depth: " + child, env);
  EXPECT_EQ(p.child.status, GMARK_CSS_OK) << parent << " to " << child;
  if (mark) {
    *mark = p.mark();
  }
  return p.size();
}

void near(double got, double want, const std::string & what) {
  EXPECT_NEAR(got, want, std::fabs(want) * 1e-12) << what;
}

/// What the callback answers, and what it was asked.
struct Font {
  GMARK_CSS_Math_Constants answer{};
  bool declines = false;
  int calls = 0;
  double asked_size = -1;
  std::string asked_family = "<none>";
};

bool constants(void * user, const GMARK_CSS_Font_Query * q, GMARK_CSS_Math_Constants * out) {
  Font * f = static_cast<Font *>(user);
  f->calls++;
  f->asked_size = q->size_px;
  f->asked_family = "<none>";
  if (q->family) {
    char * text = nullptr;
    size_t n = 0;
    if (gmark_css_serialize_value_buffer(q->family, nullptr, &text, &n) == GMARK_CSS_OK) {
      f->asked_family.assign(text, n);
      gmark_css_serialize_buffer_free(nullptr, text);
    }
  }
  if (f->declines) {
    return false;
  }
  EXPECT_FALSE(out->has_math_table) << "the library zeroes the answer";
  *out = f->answer;
  return true;
}

GMARK_CSS_Environment with(Font & f) {
  GMARK_CSS_Environment e = gmark_css_environment_default();
  e.math_constants = constants;
  e.user = &f;
  return e;
}

TEST(CssFontSizeMath, AFontWithoutAMathTableScalesBy071ALevel) {
  // math-script-level-002: Ahem has no MATH table, "so the font-size scale factor is always 0.71^{computed - inherited math script level}"
  const double c = 0.71;
  EXPECT_EQ(computed("font-size: 200px; math-style: normal", "font-size: math; math-depth: auto-add", "font-size"), "200px");
  EXPECT_EQ(computed("font-size: 500px; math-style: compact", "font-size: math; math-depth: auto-add", "font-size"), "355px");
  near(scaled(200, "0", "add(0)"), 200, "add(0)");
  near(scaled(71, "0", "add(-1)"), 71 / c, "add(-1)");
  near(scaled(500, "0", "add(1)"), 500 * c, "add(1)");
  near(scaled(200, "0", "add(-2)"), 200 / (c * c), "add(-2)");
  near(scaled(1000, "0", "add(2)"), 1000 * c * c, "add(2)");
  near(scaled(30, "0", "add(-9)"), 30 / std::pow(c, 9), "add(-9)");
  near(scaled(2000, "0", "add(9)"), 2000 * std::pow(c, 9), "add(9)");
  EXPECT_NEAR(scaled(30, "0", "add(-9)"), 654, 1) << "the page's figure";
  EXPECT_NEAR(scaled(2000, "0", "add(9)"), 92, 1) << "the page's figure";
  // the same steps from level 3 and level 50, as add() and as an integer
  near(scaled(500, "3", "add(1)"), 500 * c, "add(1) from 3");
  near(scaled(200, "3", "add(-2)"), 200 / (c * c), "add(-2) from 3");
  near(scaled(500, "50", "51"), 500 * c, "51 from 50");
  near(scaled(30, "50", "41"), 30 / std::pow(c, 9), "41 from 50");
  // auto-add from level 7 (page: "auto ; starting from level 7")
  Pair display("font-size: 2000px; math-style: normal; math-depth: 7", "font-size: math; math-depth: auto-add");
  near(display.size(), 2000, "auto-add under normal is the same level");
  Pair inline_("font-size: 2000px; math-style: compact; math-depth: 7", "font-size: math; math-depth: auto-add");
  near(inline_.size(), 2000 * c, "auto-add under compact is one level more");
}

TEST(CssFontSizeMath, OnlyASpecifiedMathScalesAndTheSameLevelIsTheInheritedSize) {
  EXPECT_EQ(computed("font-size: 20px", "math-depth: 3", "font-size"), "20px") << "an inherited font-size is not scaled by a change of level";
  EXPECT_EQ(computed("font-size: 20px", "math-depth: 3; font-size: 12px", "font-size"), "12px");
  EXPECT_EQ(computed("font-size: 13px; math-depth: 4", "font-size: math", "font-size"), "13px") << "no change of level";
  EXPECT_EQ(computed("font-size: 13px; math-depth: 4", "font-size: math; math-depth: 4", "font-size"), "13px");
  EXPECT_EQ(computed("font-size: 20px", "font-size: math; math-depth: 1; width: 2em", "width"), computed("font-size: 20px", "font-size: 14.2px; width: 2em", "width"))
      << "em is the scaled size";
  EXPECT_EQ(root_computed("font-size: math; math-depth: 1", "font-size"), "11.36px") << "the root inherits the default size and level 0";
  EXPECT_EQ(computed("font-size: 0px", "font-size: math; math-depth: -4", "font-size"), "0px");
}

TEST(CssFontSizeMath, TheConstantsOfTheInheritedFontsMathTableScaleTheFirstLevels) {
  // math-script-level-004, scriptPercentScaleDown=80, scriptScriptPercentScaleDown=40, at 3000px from -3 and at 150px from 5
  const double c = 0.71, big = 3000, small = 150;
  Font f;
  f.answer.has_math_table = true;
  f.answer.script_percent_scale_down = 80;
  f.answer.script_script_percent_scale_down = 40;
  GMARK_CSS_Environment e = with(f);
  const struct {
    const char * from;
    const char * to;
    double want;
  } down[] = {
      {"-3", "-3", big},
      {"-3", "-1", big * c * c},
      {"-3", "0", big * c * c * c},
      {"-3", "1", big * c * c * c * .8},
      {"-3", "2", big * c * c * c * .4},
      {"-3", "3", big * c * c * c * .4 * c},
      {"-3", "5", big * c * c * c * .4 * c * c * c},
  };
  for (const auto & d : down) {
    near(scaled(big, d.from, d.to, &e), d.want, std::string(d.from) + " to " + d.to);
  }
  const struct {
    const char * to;
    double want;
  } up[] = {
      {"5", small},
      {"3", small / (c * c)},
      {"2", small / (c * c * c)},
      {"1", small / (c * c * c * (.4 / .8))},
      {"0", small / (c * c * c * .4)},
      {"-1", small / (c * c * c * .4 * c)},
      {"-3", small / (c * c * c * .4 * c * c * c)},
  };
  for (const auto & u : up) {
    near(scaled(small, "5", u.to, &e), u.want, std::string("5 to ") + u.to);
  }
  // the path does not matter: from -1 and from 0 and 1 the steps compose to the same sizes
  near(scaled(big * c * c, "-1", "5", &e), big * c * c * c * .4 * c * c * c, "-1 to 5");
  near(scaled(big * c * c * c, "0", "1", &e), big * c * c * c * .8, "0 to 1");
  near(scaled(big * c * c * c * .8, "1", "2", &e), big * c * c * c * .4, "1 to 2: scriptScript over script");
  near(scaled(big * c * c * c * .4, "2", "3", &e), big * c * c * c * .4 * c, "2 to 3: no constant");
}

TEST(CssFontSizeMath, AConstantTheTableHoldsAsNullIsMathMLCoresDefault) {
  const double c = 0.71, big = 3000;
  Font f;
  f.answer.has_math_table = true;
  f.answer.script_percent_scale_down = 0;
  f.answer.script_script_percent_scale_down = 40;
  GMARK_CSS_Environment e = with(f);
  near(scaled(big, "-3", "1", &e), big * c * c * c * .71, "scriptPercentScaleDown=0 is 0.71");
  near(scaled(big, "-3", "2", &e), big * c * c * c * .4, "the other one is read");
  f.answer.script_percent_scale_down = 80;
  f.answer.script_script_percent_scale_down = 0;
  near(scaled(big, "-3", "1", &e), big * c * c * c * .8, "scriptPercentScaleDown is read");
  near(scaled(big, "-3", "2", &e), big * c * c * c * .5041, "scriptScriptPercentScaleDown=0 is 0.5041");
  near(scaled(150, "5", "1", &e), 150 / (c * c * c * (.5041 / .8)), "and in the ratio going up");
  uint32_t mark = 1;
  near(scaled(big, "-3", "2", &e, &mark), big * c * c * c * .5041, "");
  EXPECT_EQ(mark, 0u) << "a constant the font has as null is the defined default, not a guess";
}

TEST(CssFontSizeMath, WithoutTheConstantsTheSizeIsAFontWithoutATablesAndMarkedWhereATableWouldMatter) {
  const double c = 0.71;
  Font none;
  none.answer.has_math_table = false;
  GMARK_CSS_Environment no_table = with(none);
  Font declining;
  declining.declines = true;
  GMARK_CSS_Environment declines = with(declining);
  const GMARK_CSS_Environment absent = gmark_css_environment_default();
  struct Case {
    const char * from;
    const char * to;
    double factor;
    bool font_matters;
  } cases[] = {
      {"0", "1", c, true},         // B = 1
      {"0", "2", c * c, true},     // A <= 0, B >= 2
      {"-5", "4", std::pow(c, 9), true},
      {"1", "3", c * c, true},     // A = 1
      {"3", "1", 1 / (c * c), true},
      {"2", "5", c * c * c, false}, // none of the branches: the font cannot change it
      {"-3", "0", c * c * c, false},
      {"7", "7", 1, false},
  };
  for (const auto & k : cases) {
    const std::string what = std::string(k.from) + " to " + k.to;
    uint32_t mark = 0;
    near(scaled(100, k.from, k.to, &absent, &mark), 100 * k.factor, what + " (no callback)");
    EXPECT_EQ(mark, k.font_matters ? MATH : 0u) << what << " (no callback)";
    mark = 0;
    near(scaled(100, k.from, k.to, &declines, &mark), 100 * k.factor, what + " (declined)");
    EXPECT_EQ(mark, k.font_matters ? MATH : 0u) << what << " (declined)";
    mark = 1;
    const int before = none.calls;
    near(scaled(100, k.from, k.to, &no_table, &mark), 100 * k.factor, what + " (no table)");
    EXPECT_EQ(mark, 0u) << what << ": a font that has no table is the answer, not a guess";
    EXPECT_EQ(none.calls - before, k.font_matters ? 1 : 0) << what << ": the font is asked only where it can matter";
  }
  // the mark follows the size into what is made from it, and into the children that inherit it
  Pair p("font-size: 20px", "font-size: math; math-depth: 1; width: 2em; height: 3px");
  EXPECT_EQ(p.mark(), MATH);
  EXPECT_EQ(p.mark("width"), MATH);
  EXPECT_EQ(p.mark("height"), 0u);
  EXPECT_STREQ(gmark_css_assumed_metric_name(MATH), "math");
}

TEST(CssFontSizeMath, TheFontAskedIsTheInheritedOne) {
  Font f;
  f.answer.has_math_table = true;
  GMARK_CSS_Environment e = with(f);
  Pair p("font-family: \"Latin Modern Math\"; font-size: 30px", "font-family: serif; font-size: math; math-depth: 1", &e);
  EXPECT_EQ(p.child.status, GMARK_CSS_OK);
  EXPECT_EQ(f.calls, 1);
  EXPECT_EQ(f.asked_size, 30);
  EXPECT_EQ(f.asked_family, "\"Latin Modern Math\"") << "the parent's family, not the element's own";
  // the root inherits the initial font: no family, the default size
  f.calls = 0;
  EXPECT_EQ(root_computed("font-family: \"Latin Modern Math\"; font-size: math; math-depth: 2", "font-size", &e), "8.0656px");
  EXPECT_EQ(f.calls, 1);
  EXPECT_EQ(f.asked_size, 16);
  EXPECT_EQ(f.asked_family, "<none>");
}

TEST(CssFontSizeMath, ANegativeConstantFailsTheComputationNamingTheCallback) {
  Font f;
  f.answer.has_math_table = true;
  f.answer.script_percent_scale_down = -5;
  GMARK_CSS_Environment e = with(f);
  Pair p("font-size: 20px", "font-size: math; math-depth: 1", &e);
  EXPECT_EQ(p.child.status, GMARK_CSS_E_UNSUPPORTED);
  ASSERT_NE(p.child.result.name, nullptr);
  EXPECT_STREQ(p.child.result.name, "math_constants");
  EXPECT_EQ(p.child.s, nullptr);
}

TEST(CssFontSizeMath, ASizeTheLevelsCarryOutOfTheRangeOfADoubleIsTheLargestOneOrZero) {
  Pair up("font-size: 16px", "font-size: math; math-depth: -2147483648");
  EXPECT_EQ(up.child.status, GMARK_CSS_OK);
  EXPECT_EQ(up.size(), DBL_MAX);
  Pair down("font-size: 16px", "font-size: math; math-depth: 2147483647");
  EXPECT_EQ(down.child.status, GMARK_CSS_OK);
  EXPECT_EQ(down.size(), 0.0);
}

TEST(CssFontSizeMath, MathDepthTakesTheIntegerOfACalculationAndItsEmIsTheParents) {
  // math-script-level-001: "Specified math-depth: calc() expressions"
  EXPECT_EQ(computed("math-depth: 9", "--css-variable: 3; math-depth: calc(var(--css-variable)/2 + 10)", "math-depth"), "12");
  EXPECT_EQ(computed("math-depth: 9", "math-depth: add(calc(3*4 - 5))", "math-depth"), "16");
  EXPECT_EQ(computed("math-depth: 5", "math-depth: add(-15)", "math-depth"), "-10");
  EXPECT_EQ(computed("math-depth: 3", "math-depth: add(3.14)", "math-depth"), "3") << "invalid: inherited";
  EXPECT_EQ(computed("math-depth: 3", "math-depth: 3.14", "math-depth"), "3");
  EXPECT_EQ(computed("math-depth: 3", "math-depth: auto", "math-depth"), "3");
  EXPECT_EQ(computed("math-depth: 2147483647", "math-depth: add(5)", "math-depth"), "2147483647") << "held in 32 bits";
  // a font-affecting property (CSS Values 4): its em is the parent's, which a cycle through font-size: math would otherwise make
  EXPECT_EQ(computed("font-size: 7px", "font-size: math; math-depth: calc(1em / 1px)", "math-depth"), "7");
  near(Pair("font-size: 7px", "font-size: math; math-depth: calc(1em / 1px)").size(), 7 * std::pow(0.71, 7), "em in math-depth");
}

} // namespace
