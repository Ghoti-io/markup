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
 * Computed values at their edges: numbers too large for an integer, the color scheme of the element, names chosen against the balance of the custom
 * properties' map, the values a callback of the environment may give, and the properties a root must compute.
 */

#include <cmath>
#include <cstring>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include <gtest/gtest.h>

#include "../css_compute_test_support.h"
#include "../css_custom_test_support.h"

using namespace cmp;

namespace {

TEST(CssComputeEdges, AWidthTooLargeForAnIntegerIsNotNegative) {
  // snapping a border width to a device pixel cast to an integer, which is undefined past 2^63
  EXPECT_EQ(root_computed("border-top-style: solid; border-top-width: 1e300px", "border-top-width").substr(0, 2), "34") << "a width past the writer's limit (the largest single-precision float) is written as the limit";
  EXPECT_EQ(root_computed("border-top-style: solid; border-top-width: 1e19px", "border-top-width"), "10000000000000000000px");
  EXPECT_EQ(root_computed("outline-style: solid; outline-width: 9223372036854775808px", "outline-width"), "9223372036854776000px");
  EXPECT_EQ(root_computed("border-top-style: solid; border-top-width: 2.5px", "border-top-width"), "2px") << "whole device pixels below";
  EXPECT_EQ(root_computed("border-top-style: solid; border-top-width: 0.2px", "border-top-width"), "1px");
  // an integer slot rounding a number too large for a long long, and an angle in quarter turns
  EXPECT_EQ(root_computed("z-index: calc(1e30 + 0.5)", "z-index"), "2147483647") << "an integer past what 32 bits hold is clamped, as every browser reads it (no undefined conversion on the way)";
  EXPECT_EQ(root_computed("z-index: calc(-1e30)", "z-index"), "-2147483648");
}

TEST(CssComputeEdges, LightDarkTakesTheColorSchemeOfTheElement) {
  // Color Adjust 1, 2.3: the used color scheme is the preference where the element's scheme supports it, else the first scheme the element lists;
  // 2.4: "The element color scheme affects ... the value of the light-dark() function"
  const std::string ld = "; color: light-dark(red, blue)";
  GMARK_CSS_Environment dark = gmark_css_environment_default();
  dark.color_scheme = GMARK_CSS_SCHEME_DARK;
  GMARK_CSS_Environment light = gmark_css_environment_default();
  EXPECT_EQ(root_computed("color-scheme: normal" + ld, "color", &light), "rgb(255, 0, 0)");
  EXPECT_EQ(root_computed("color-scheme: normal" + ld, "color", &dark), "rgb(255, 0, 0)") << "Color Adjust 1, 2.3: with no support the user agent default, light, not the preference";
  EXPECT_EQ(root_computed("color-scheme: dark" + ld, "color", &light), "rgb(0, 0, 255)") << "the element supports dark only";
  EXPECT_EQ(root_computed("color-scheme: light" + ld, "color", &dark), "rgb(255, 0, 0)");
  EXPECT_EQ(root_computed("color-scheme: light dark" + ld, "color", &dark), "rgb(0, 0, 255)") << "both: the preference";
  EXPECT_EQ(root_computed("color-scheme: light dark" + ld, "color", &light), "rgb(255, 0, 0)");
  EXPECT_EQ(root_computed("color-scheme: dark light" + ld, "color", &light), "rgb(255, 0, 0)") << "both: the preference, not the first";
  EXPECT_EQ(root_computed("color-scheme: only dark" + ld, "color", &light), "rgb(0, 0, 255)");
  EXPECT_EQ(root_computed("color-scheme: only light" + ld, "color", &dark), "rgb(255, 0, 0)");
  EXPECT_EQ(root_computed("color-scheme: foo" + ld, "color", &dark), "rgb(255, 0, 0)") << "no scheme the user agent supports: its default, light";
  EXPECT_EQ(root_computed("color-scheme: foo dark" + ld, "color", &light), "rgb(0, 0, 255)");
  EXPECT_EQ(root_computed("color-scheme: DARK" + ld, "color", &light), "rgb(0, 0, 255)") << "keywords in any case";
  // color-scheme is inherited, so a child of a dark element is dark, and `normal` on the child is the page's: the root's, which is dark here (Color Adjust 1:
  // "the element color scheme is the same as the page color scheme")
  EXPECT_EQ(computed("color-scheme: dark", "color: light-dark(red, blue)", "color", &light), "rgb(0, 0, 255)");
  EXPECT_EQ(computed("color-scheme: dark", "color-scheme: normal; color: light-dark(red, blue)", "color", &light), "rgb(0, 0, 255)");
  EXPECT_EQ(computed("color-scheme: light", "color-scheme: dark; color: light-dark(red, blue)", "color", &light), "rgb(0, 0, 255)");
  // a background and a border take the same scheme
  EXPECT_EQ(root_computed("color-scheme: dark; background-color: light-dark(white, black)", "background-color", &light), "rgb(0, 0, 0)");
}

/// The old unkeyed priority (FNV-1a over 32 bits and a finalizer): names chosen against it made a chain.
uint32_t old_priority(const std::string & name) {
  uint32_t h = 2166136261u;
  for (unsigned char c : name) {
    h = (h ^ c) * 16777619u;
  }
  h ^= h >> 15;
  h *= 2246822519u;
  h ^= h >> 13;
  return h;
}

/// The longest run of names that grows in name and in old priority together: each is the child of the one before it in the old tree.
std::vector<std::string> chain_against_the_old_hash() {
  std::vector<std::string> names;
  for (int i = 0; i < 120000; i++) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "--k%06d", i);
    names.emplace_back(buf);
  }
  std::vector<size_t> tails;   // tails[k]: the index of the smallest priority ending a run of k + 1
  std::vector<long> prev(names.size(), -1);
  for (size_t i = 0; i < names.size(); i++) {
    const uint32_t p = old_priority(names[i]);
    size_t lo = 0, hi = tails.size();
    while (lo < hi) {
      const size_t mid = (lo + hi) / 2;
      if (old_priority(names[tails[mid]]) < p) {
        lo = mid + 1;
      }
      else {
        hi = mid;
      }
    }
    prev[i] = lo ? (long)tails[lo - 1] : -1;
    if (lo == tails.size()) {
      tails.push_back(i);
    }
    else {
      tails[lo] = i;
    }
  }
  std::vector<std::string> run;
  for (long i = tails.empty() ? -1 : (long)tails.back(); i >= 0; i = prev[(size_t)i]) {
    run.push_back(names[(size_t)i]);
  }
  return run;
}

TEST(CssComputeEdges, NamesChosenAgainstTheBalanceOfTheCustomPropertiesDoNotMakeAnError) {
  const std::vector<std::string> chain = chain_against_the_old_hash();
  ASSERT_GT(chain.size(), 300u) << "the construction finds a chain longer than the old limit on the depth";
  std::string decls;
  for (const std::string & name : chain) {
    decls += name + ": 1; ";
  }
  for (uint64_t seed : {0ull, 1ull, 42ull}) {
    GMARK_CSS_Compute_Options o = gmark_css_compute_options_default();
    o.custom_hash_seed = seed;
    Context ctx(R(), nullptr, &o);
    ASSERT_EQ(ctx.status, GMARK_CSS_OK);
    Block b(R(), decls);
    ASSERT_EQ(gmark_css_block_count(b.b), chain.size());
    Style s;
    s.compute(ctx, &b);
    EXPECT_EQ(s.status, GMARK_CSS_OK) << "seed " << seed << ": " << s.result.name;
    EXPECT_EQ(gmark_css_computed_custom_count(s.s), chain.size());
    // the same names, in the order of the map
    std::set<std::string> want(chain.begin(), chain.end());
    for (size_t i = 0; i < chain.size() && s.s; i++) {
      GMARK_CSS_String name;
      ASSERT_TRUE(gmark_css_computed_custom_at(s.s, i, &name, nullptr));
      EXPECT_EQ(std::string(name.data, name.length), *std::next(want.begin(), (long)i));
    }
  }
}

TEST(CssComputeEdges, AnErrorInACustomPropertyNamesNoneOfTheOtherProperties) {
  Context ctx(R());
  Block b(R(), "--a: 1");
  // a custom property declared revert is refused by the cascade's rule, naming the custom property class and not the last property computed
  GMARK_CSS_Declaration_Block * rb = nullptr;
  ASSERT_EQ(gmark_css_block_new(R(), nullptr, &rb), GMARK_CSS_OK);
  GMARK_CSS_Property_Value pv;
  ASSERT_EQ(gmark_css_parse_property_text(R(), "--b", 3, "revert", 6, nullptr, &pv), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_block_add_custom(rb, "--b", 3, &pv, false), GMARK_CSS_OK);
  gmark_css_property_value_free(&pv);
  GMARK_CSS_Computed_Style * out = nullptr;
  GMARK_CSS_Compute_Result r{};
  EXPECT_EQ(gmark_css_compute_style(ctx.c, rb, nullptr, nullptr, false, &out, &r), GMARK_CSS_E_INVALID);
  EXPECT_EQ(std::string(r.name), "--*");
  gmark_css_block_free(rb);
}

/// The text of a custom property of a style: "<none>" for a name the style does not have.
std::string custom_text(const Style & s, const std::string & name) {
  for (size_t i = 0; i < gmark_css_computed_custom_count(s.s); i++) {
    GMARK_CSS_String n;
    const GMARK_CSS_Custom_Value * v = nullptr;
    if (gmark_css_computed_custom_at(s.s, i, &n, &v) && std::string(n.data, n.length) == name) {
      char * text = nullptr;
      size_t length = 0;
      if (gmark_css_custom_value_text(v, nullptr, &text, &length) != GMARK_CSS_OK) {
        return "<error>";
      }
      std::string out(text, length);
      gmark_css_serialize_buffer_free(nullptr, text);
      return out;
    }
  }
  return "<none>";
}

TEST(CssComputeEdges, ACustomPropertyDeclaredTwiceTakesTheLastAndUnsetInheritsIt) {
  Context ctx(R());
  Block pb(R(), "--a: parent; --b: 2");
  Style parent;
  parent.compute(ctx, &pb);
  Block twice(R(), "--a: 1; --c: x; --a: 2; --a: 3");
  Style s;
  s.compute(ctx, &twice, &parent);
  ASSERT_EQ(s.status, GMARK_CSS_OK);
  EXPECT_EQ(custom_text(s, "--a"), "3") << "the last declaration of a name";
  EXPECT_EQ(custom_text(s, "--b"), "2") << "inherited";
  EXPECT_EQ(custom_text(s, "--c"), "x");
  // unset on an inherited property inherits: the parent's value, and none where the parent has none
  Block unset(R(), "--a: 9; --a: unset; --d: unset");
  Style u;
  u.compute(ctx, &unset, &parent);
  ASSERT_EQ(u.status, GMARK_CSS_OK);
  EXPECT_EQ(custom_text(u, "--a"), "parent");
  EXPECT_EQ(custom_text(u, "--d"), "<none>");
  // initial hides what the parent has, and inherit takes it
  Block initial(R(), "--a: initial; --b: inherit");
  Style i;
  i.compute(ctx, &initial, &parent);
  EXPECT_EQ(custom_text(i, "--a"), "<none>");
  EXPECT_EQ(custom_text(i, "--b"), "2");
  // a child of the hidden name sees it hidden
  Block none(R(), "");
  Style grandchild;
  grandchild.compute(ctx, &none, &i);
  EXPECT_EQ(custom_text(grandchild, "--a"), "<none>");
  EXPECT_EQ(Block(R(), "--a: 1; --b: 2; --a: 3").css(), "--b: 2; --a: 3;") << "cssText writes the last declaration of a name, where it was";
  EXPECT_EQ(Block(R(), "--a: 1; --a: 2").css(), "--a: 2;");
  EXPECT_EQ(Block(R(), "--B: 1; --b: 2").css(), "--B: 1; --b: 2;") << "names are case sensitive";
}

TEST(CssComputeEdges, AllResetsEveryPropertyButDirectionAndUnicodeBidi) {
  // CSS Cascade 5, 3.2: "The all property is a shorthand that resets all CSS properties except direction and unicode-bidi."
  Context ctx(R());
  Block b(R(), "unicode-bidi: embed; direction: rtl; margin-left: 5px; color: red; all: initial");
  Style s;
  s.compute(ctx, &b);
  ASSERT_EQ(s.status, GMARK_CSS_OK);
  EXPECT_EQ(s.value("unicode-bidi"), "embed");
  EXPECT_EQ(s.value("direction"), "rtl");
  EXPECT_EQ(s.value("margin-left"), "0px");
  EXPECT_NE(s.value("color"), "rgb(255, 0, 0)");
  Block c(R(), "unicode-bidi: embed; direction: rtl; all: inherit");
  Style parent, child;
  Block pb(R(), "unicode-bidi: isolate; direction: ltr");
  parent.compute(ctx, &pb);
  child.compute(ctx, &c, &parent);
  EXPECT_EQ(child.value("unicode-bidi"), "embed");
  EXPECT_EQ(child.value("direction"), "rtl");
  // all sets a custom property to nothing: it does not touch them
  Block cust(R(), "--k: 1; all: initial");
  Style k;
  k.compute(ctx, &cust);
  EXPECT_EQ(custom_text(k, "--k"), "1");
}

TEST(CssComputeEdges, FlexFlowIsItsTwoLonghandsInEitherOrder) {
  Context ctx(R());
  struct Case {
    const char * decl;
    const char * direction;
    const char * wrap;
  };
  for (const Case & c : {Case{"flex-flow: row wrap", "row", "wrap"}, Case{"flex-flow: wrap row", "row", "wrap"}, Case{"flex-flow: column", "column", "nowrap"},
           Case{"flex-flow: wrap-reverse", "row", "wrap-reverse"}, Case{"flex-flow: wrap-reverse column-reverse", "column-reverse", "wrap-reverse"},
           Case{"flex-flow: column-reverse nowrap", "column-reverse", "nowrap"}, Case{"flex-flow: initial", "row", "nowrap"}}) {
    Block b(R(), c.decl);
    ASSERT_EQ(gmark_css_block_count(b.b), c.decl == std::string("flex-flow: initial") ? 2u : 2u) << c.decl;
    Style s;
    s.compute(ctx, &b);
    EXPECT_EQ(s.value("flex-direction"), c.direction) << c.decl;
    EXPECT_EQ(s.value("flex-wrap"), c.wrap) << c.decl;
  }
}

TEST(CssComputeEdges, TheInitialColorIsTheElementsOwnSchemeAndAnInitialValueThatDependsOnTheParentIsNotShared) {
  // a property of the caller whose initial value is light-dark(): the initial value is the element's, not one shared by every style
  GMARK_CSS_Registry_Builder * b = nullptr;
  ASSERT_EQ(gmark_css_registry_builder_new(nullptr, &b), GMARK_CSS_OK);
  GMARK_CSS_Property_Def d;
  std::memset(&d, 0, sizeof d);
  d.name = "vector-ink";
  d.grammar = "<color>";
  d.initial = "light-dark(red, blue)";
  d.computed = GMARK_CSS_COMPUTED_COLOR;
  ASSERT_EQ(gmark_css_registry_register_property(b, &d, nullptr), GMARK_CSS_OK);
  reg::Owned o;
  ASSERT_EQ(gmark_css_registry_freeze(b, &o.r, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Environment dark = gmark_css_environment_default();
  dark.color_scheme = GMARK_CSS_SCHEME_DARK;
  GMARK_CSS_Environment light = gmark_css_environment_default();
  struct Case {
    const char * decls;
    const GMARK_CSS_Environment * env;
    const char * ink;
  };
  for (const Case & c : {Case{"", &light, "rgb(255, 0, 0)"}, Case{"", &dark, "rgb(255, 0, 0)"}, Case{"color-scheme: dark", &light, "rgb(0, 0, 255)"}, Case{"color-scheme: light", &dark, "rgb(255, 0, 0)"},
           Case{"color-scheme: light dark", &dark, "rgb(0, 0, 255)"}}) {
    Context ctx(o.r, c.env);
    ASSERT_EQ(ctx.status, GMARK_CSS_OK);
    Block blk(o.r, c.decls);
    Style s;
    s.compute(ctx, &blk);
    ASSERT_EQ(s.status, GMARK_CSS_OK) << c.decls;
    const GMARK_CSS_Value_Set * set = nullptr;
    ASSERT_EQ(gmark_css_computed_value(s.s, find(o.r, "vector-ink"), &set), GMARK_CSS_OK);
    char * text = nullptr;
    size_t n = 0;
    ASSERT_EQ(gmark_css_serialize_value_buffer(gmark_css_value_set_root(set), nullptr, &text, &n), GMARK_CSS_OK);
    EXPECT_EQ(std::string(text, n), c.ink) << "{" << c.decls << "} dark page: " << (c.env == &dark);
    gmark_css_serialize_buffer_free(nullptr, text);
  }
  // display's initial value is blockified at the root and not below it
  EXPECT_EQ(root_computed("", "display"), "block");
  EXPECT_EQ(computed("", "", "display"), "inline");
}

TEST(CssComputeEdges, ASiblingFunctionNamesTheCallbackThatAnswersItAndAVarNamesNothingOfTheKind) {
  Context ctx(R());
  struct Case {
    const char * decl;
    GMARK_CSS_Status status;
    const char * name;
  };
  for (const Case & c : {Case{"width: calc(sibling-index() * 1px)", GMARK_CSS_E_UNSUPPORTED, "sibling_index"},
           Case{"width: calc(1px * SIBLING-COUNT())", GMARK_CSS_E_UNSUPPORTED, "sibling_count"}, Case{"z-index: sibling-index()", GMARK_CSS_E_UNSUPPORTED, "sibling_index"},
           Case{"color: rgb(0 0 calc(sibling-index() * 50))", GMARK_CSS_E_UNSUPPORTED, "sibling_index"},
           Case{"color: lab(50 calc(sibling-count() + 1) 0)", GMARK_CSS_E_UNSUPPORTED, "sibling_count"},
           Case{"width: var(--w)", GMARK_CSS_OK, ""},
           Case{"content: \"sibling-index()\" var(--x)", GMARK_CSS_OK, ""}}) {
    Block b(R(), c.decl);
    ASSERT_EQ(gmark_css_block_count(b.b), 1u) << c.decl;
    Style s;
    s.compute(ctx, &b);
    EXPECT_EQ(s.status, c.status) << c.decl;
    EXPECT_EQ(std::string(s.result.name), c.name) << c.decl;
  }
}

/* CSS Values 4, "Font-relative Lengths": a measure that cannot be determined is assumed (ex 0.5em; ch 0.5em wide by 1em tall; ic 1em; cap the ascent), whether the caller has no callback or
   its callback declines. The ascent (0.8em) and the `normal` line (1.2) are the library's: the specification states no number. */
TEST(CssComputeEdges, AFontMetricThatIsNotKnownIsAssumed) {
  GMARK_CSS_Environment none = gmark_css_environment_default();
  GMARK_CSS_Environment declining = gmark_css_environment_default();
  declining.font_metric = [](void *, const GMARK_CSS_Font_Query *, GMARK_CSS_Font_Metric, double * px) { *px = std::nan(""); return false; };
  declining.normal_line_height = [](void *, const GMARK_CSS_Font_Query *, double * px) { *px = -1; return false; };
  for (const GMARK_CSS_Environment * e : {&none, &declining}) {
    SCOPED_TRACE(e == &none ? "no callback" : "a declining callback");
    const auto width = [&](const std::string & decls, const std::string & root = "font-size: 10px") {
      return computed(root, decls, "width", e);
    };
    EXPECT_EQ(width("font-size: 20px; width: 3ex"), "30px");
    EXPECT_EQ(width("font-size: 20px; width: 3ch"), "30px");
    EXPECT_EQ(width("font-size: 20px; width: 3ic"), "60px");
    EXPECT_EQ(width("font-size: 20px; width: 10cap"), "160px");
    EXPECT_EQ(width("font-size: 20px; width: 10lh"), "240px") << "line-height: normal";
    EXPECT_EQ(width("font-size: 20px; line-height: 2; width: 10lh"), "400px") << "a computed line-height needs nothing";
    EXPECT_EQ(width("font-size: 20px; width: 3rex"), "15px") << "the root's font";
    EXPECT_EQ(width("font-size: 20px; width: 3rch"), "15px");
    EXPECT_EQ(width("font-size: 20px; width: 3ric"), "30px");
    EXPECT_EQ(width("font-size: 20px; width: 10rcap"), "80px");
    EXPECT_EQ(width("font-size: 20px; width: 10rlh"), "120px");
    EXPECT_EQ(width("font-size: 20px; width: calc(2ex + 1ch)"), "30px");
    /* upright glyphs: the advance of "0" is its height */
    for (const char * mode : {"vertical-rl", "vertical-lr"}) {
      EXPECT_EQ(width(std::string("font-size: 20px; text-orientation: upright; width: 3ch; writing-mode: ") + mode), "60px") << mode;
      EXPECT_EQ(width(std::string("font-size: 20px; width: 3ch; writing-mode: ") + mode), "30px") << mode << ", mixed";
      EXPECT_EQ(width(std::string("font-size: 20px; text-orientation: sideways; width: 3ch; writing-mode: ") + mode), "30px") << mode;
      EXPECT_EQ(width(std::string("font-size: 20px; text-orientation: upright; width: 3ex; writing-mode: ") + mode), "30px") << "only ch turns";
    }
    EXPECT_EQ(width("font-size: 20px; text-orientation: upright; width: 3ch"), "30px") << "horizontal";
    EXPECT_EQ(width("font-size: 20px; text-orientation: upright; writing-mode: sideways-rl; width: 3ch"), "30px");
    EXPECT_EQ(width("font-size: 20px; width: 3rch", "font-size: 10px; writing-mode: vertical-rl; text-orientation: upright"), "30px") << "the root is upright";
    /* in font-size they are the parent's (here 10px); and on a root, the initial font's */
    EXPECT_EQ(computed("font-size: 10px", "font-size: 4ex", "font-size", e), "20px");
    EXPECT_EQ(computed("font-size: 10px; writing-mode: vertical-rl; text-orientation: upright", "font-size: 4ch", "font-size", e), "40px");
    EXPECT_EQ(root_computed("font-size: 2ex", "font-size", e), "16px");
  }
}

/* The callback is asked first, and for `cap` the ascent next; what it declines names the element and the font, which is how a caller knows that a value was assumed. */
TEST(CssComputeEdges, AnAscentStandsForACapHeightAndTheQueryNamesTheOrientation) {
  struct Seen {
    std::vector<std::pair<int, bool>> asked;
  } seen;
  GMARK_CSS_Environment e = gmark_css_environment_default();
  e.user = &seen;
  e.font_metric = [](void * u, const GMARK_CSS_Font_Query * q, GMARK_CSS_Font_Metric metric, double * px) {
    static_cast<Seen *>(u)->asked.emplace_back(static_cast<int>(metric), q->text_orientation == GMARK_CSS_TEXT_ORIENTATION_UPRIGHT);
    *px = 7;
    return metric == GMARK_CSS_METRIC_ASCENT;
  };
  EXPECT_EQ(computed("", "width: 3cap", "width", &e), "21px");
  EXPECT_EQ(seen.asked, (std::vector<std::pair<int, bool>>{{GMARK_CSS_METRIC_CAP, false}, {GMARK_CSS_METRIC_ASCENT, false}}));
  seen.asked.clear();
  EXPECT_EQ(computed("", "writing-mode: vertical-rl; text-orientation: upright; width: 3ch", "width", &e), "48px");
  EXPECT_EQ(seen.asked, (std::vector<std::pair<int, bool>>{{GMARK_CSS_METRIC_CH, true}}));
  /* a color's channel takes them too */
  seen.asked.clear();
  EXPECT_EQ(computed("", "color: rgb(calc(10ex / 1px) 0 0)", "color", &e), "rgb(80, 0, 0)");
}

/* A font is chosen by `font-style`'s keyword and angle as given: `italic` is not `oblique`, and `oblique` with no angle is neither `italic` nor `oblique 0deg`. The root's query (`rex`) says the same. */
TEST(CssComputeEdges, TheQueryCarriesTheKeywordOfFontStyleAndTheAngleAsGiven) {
  struct Seen {
    std::vector<std::tuple<int, bool, double>> asked;
  } seen;
  GMARK_CSS_Environment e = gmark_css_environment_default();
  e.user = &seen;
  e.font_metric = [](void * u, const GMARK_CSS_Font_Query * q, GMARK_CSS_Font_Metric, double * px) {
    static_cast<Seen *>(u)->asked.emplace_back(static_cast<int>(q->style), q->has_oblique_angle, q->oblique_degrees);
    *px = 7;
    return true;
  };
  const struct {
    const char * value;
    int style;
    bool has_angle;
    double angle;
  } cases[] = {{"normal", GMARK_CSS_FONT_STYLE_NORMAL, false, 0}, {"italic", GMARK_CSS_FONT_STYLE_ITALIC, false, 0}, {"oblique", GMARK_CSS_FONT_STYLE_OBLIQUE, false, 0},
      {"oblique 0deg", GMARK_CSS_FONT_STYLE_OBLIQUE, true, 0}, {"oblique -20deg", GMARK_CSS_FONT_STYLE_OBLIQUE, true, -20}, {"oblique 0.25turn", GMARK_CSS_FONT_STYLE_OBLIQUE, true, 90},
      {"left", GMARK_CSS_FONT_STYLE_LEFT, false, 0}, {"right", GMARK_CSS_FONT_STYLE_RIGHT, false, 0}};
  for (const auto & c : cases) {
    seen.asked.clear();
    EXPECT_EQ(computed("", std::string("font-style: ") + c.value + "; width: 3ex", "width", &e), "21px") << c.value;
    EXPECT_EQ(seen.asked, (std::vector<std::tuple<int, bool, double>>{{c.style, c.has_angle, c.angle}})) << c.value;
    seen.asked.clear();
    EXPECT_EQ(computed(std::string("font-style: ") + c.value, "font-style: normal; width: 3rex", "width", &e), "21px") << c.value;
    EXPECT_EQ(seen.asked, (std::vector<std::tuple<int, bool, double>>{{c.style, c.has_angle, c.angle}})) << c.value << " (root)";
  }
}

/* How U+6C34 stands, and so which advance `ic` is, depends on `writing-mode` and `text-orientation` together: `mixed` sets it upright in a vertical mode and `sideways` rotates it. The root's
   query (`ric`) says the same. */
TEST(CssComputeEdges, TheQueryCarriesTheWritingModeAndTheTextOrientation) {
  struct Seen {
    std::vector<std::pair<int, int>> asked;
  } seen;
  GMARK_CSS_Environment e = gmark_css_environment_default();
  e.user = &seen;
  e.font_metric = [](void * u, const GMARK_CSS_Font_Query * q, GMARK_CSS_Font_Metric, double * px) {
    static_cast<Seen *>(u)->asked.emplace_back(static_cast<int>(q->writing_mode), static_cast<int>(q->text_orientation));
    *px = 7;
    return true;
  };
  const struct {
    const char * name;
    int value;
  } modes[] = {{"horizontal-tb", GMARK_CSS_WRITING_MODE_HORIZONTAL_TB}, {"vertical-rl", GMARK_CSS_WRITING_MODE_VERTICAL_RL}, {"vertical-lr", GMARK_CSS_WRITING_MODE_VERTICAL_LR},
      {"sideways-rl", GMARK_CSS_WRITING_MODE_SIDEWAYS_RL}, {"sideways-lr", GMARK_CSS_WRITING_MODE_SIDEWAYS_LR}},
    orientations[] = {{"mixed", GMARK_CSS_TEXT_ORIENTATION_MIXED}, {"upright", GMARK_CSS_TEXT_ORIENTATION_UPRIGHT}, {"sideways", GMARK_CSS_TEXT_ORIENTATION_SIDEWAYS}};
  for (const auto & m : modes) {
    for (const auto & o : orientations) {
      for (const char * unit : {"3ic", "3ric"}) {
        seen.asked.clear();
        const std::string flow = std::string("writing-mode: ") + m.name + "; text-orientation: " + o.name;
        const std::string decls = flow + "; width: " + unit;
        if (unit[1] == 'r') {
          EXPECT_EQ(computed(flow, "writing-mode: horizontal-tb; text-orientation: mixed; width: 3ric", "width", &e), "21px") << flow;
        }
        else {
          EXPECT_EQ(computed("", decls, "width", &e), "21px") << decls;
        }
        EXPECT_EQ(seen.asked, (std::vector<std::pair<int, int>>{{m.value, o.value}})) << decls;
      }
    }
  }
}

/// A world whose font callbacks write down the adjustment and the size they are asked with, and answer half the size (a line: twice).
struct Asked : cust::World {
  std::vector<std::string> asked;
  Asked() {
    env.font_metric = [](void * u, const GMARK_CSS_Font_Query * q, GMARK_CSS_Font_Metric, double * px) { return answer(u, q, 0.5, px); };
    env.normal_line_height = [](void * u, const GMARK_CSS_Font_Query * q, double * px) { return answer(u, q, 2, px); };
  }
  static bool answer(void * u, const GMARK_CSS_Font_Query * q, double em, double * px) {
    std::string text = "NULL";
    if (q->size_adjust) {
      char * out = nullptr;
      size_t n = 0;
      EXPECT_EQ(gmark_css_serialize_value_buffer(q->size_adjust, nullptr, &out, &n), GMARK_CSS_OK);
      text.assign(out, n);
      gmark_css_serialize_buffer_free(nullptr, out);
    }
    static_cast<Asked *>(static_cast<cust::World *>(u))->asked.push_back(text + " @" + std::to_string(static_cast<int>(q->size_px)));
    *px = q->size_px * em;
    return true;
  }
  std::string value(const cust::Computed & c, const char * property) const { return c.value(registry.r, property); }
};

/* `font-size-adjust` changes the size a font is used at and not `font-size` (CSS Fonts 5): the query says both, for every unit, for the line of `line-height: normal`, and for the root's units, whose
   record is made when the root's font size is computed, which is before its adjustment. */
TEST(CssComputeEdges, TheQueryCarriesTheSizeAdjust) {
  Asked w;
  ASSERT_EQ(w.build(), GMARK_CSS_OK);
  const std::pair<const char *, const char *> cases[] = {{"none", "none"}, {"0.75", "ex-height 0.75"}, {"cap-height 0.5", "cap-height 0.5"}, {"ch-width from-font", "ch-width from-font"},
      {"from-font", "from-font"}, {"ic-height calc(1 + 1)", "ic-height 2"}};
  for (const auto & c : cases) {
    for (const char * unit : {"ex", "ch", "cap", "ic", "lh"}) {
      const std::string set = std::string("font-size: 20px; font-size-adjust: ") + c.first;
      const std::string wide = unit == std::string("lh") ? "40px" : "10px";
      cust::Computed root, child, below;
      w.asked.clear();
      cust::compute(w, root, set + "; width: 1" + unit);
      EXPECT_EQ(w.value(root, "width"), wide) << c.first;
      EXPECT_EQ(w.asked, (std::vector<std::string>{std::string(c.second) + " @20"})) << c.first << " " << unit;
      w.asked.clear();
      cust::compute(w, child, std::string("font-size: 10px; font-size-adjust: none; width: 1r") + unit, &root);
      EXPECT_EQ(w.value(child, "width"), wide) << c.first;
      EXPECT_EQ(w.asked, (std::vector<std::string>{std::string(c.second) + " @20"})) << c.first << " r" << unit;
      w.asked.clear();
      cust::compute(w, below, std::string("width: 1r") + unit + "; height: 1" + unit, &child);
      EXPECT_EQ(w.asked, (std::vector<std::string>{"none @10", std::string(c.second) + " @20"})) << c.first << " " << unit << ": below, the root's record is handed on";
    }
  }
  /* a font-affecting property reads the parent's font, the adjustment with it */
  cust::Computed root, child;
  cust::compute(w, root, "font-size: 20px; font-size-adjust: 0.75");
  w.asked.clear();
  cust::compute(w, child, "font-size: 1ex; font-size-adjust: 0.25; line-height: 1ex", &root);
  EXPECT_EQ(w.value(child, "font-size"), "10px");
  EXPECT_EQ(w.value(child, "line-height"), "5px");
  EXPECT_EQ(w.asked, (std::vector<std::string>{"ex-height 0.75 @20", "ex-height 0.25 @10"}));
}

/* A registered custom property is computed before the other properties, so a unit in one makes what the unit reads be computed first: the adjustment too. */
TEST(CssComputeEdges, AUnitInACustomPropertyIsAskedWithTheSizeAdjust) {
  for (const char * unit : {"ex", "rex", "lh", "rlh"}) {
    Asked w;
    ASSERT_EQ(w.build({{"--len", "<length>", "0px"}, {"--n", "<number>", "1"}}), GMARK_CSS_OK);
    cust::Computed root;
    cust::compute(w, root, std::string("font-size: 20px; font-size-adjust: 0.75; --len: 1") + unit);
    ASSERT_EQ(root.status, GMARK_CSS_OK);
    EXPECT_EQ(root.custom("--len"), unit == std::string("ex") || unit == std::string("rex") ? "10px" : "40px") << unit;
    EXPECT_EQ(w.asked, (std::vector<std::string>{"ex-height 0.75 @20"})) << unit;
    /* the adjustment made from such a property is a cycle: neither has a value of its own */
    cust::Computed cycle;
    cust::compute(w, cycle, std::string("font-size: 20px; --n: calc(1 + sign(1") + unit + ")); font-size-adjust: var(--n)");
    ASSERT_EQ(cycle.status, GMARK_CSS_OK) << unit;
    EXPECT_EQ(w.value(cycle, "font-size-adjust"), "none") << unit;
  }
}

/* Text that asks for `italic` under `font-synthesis-style: oblique-only` is not set in an oblique face, and a unit is of the face text is set in: the query says so, for the element's units, for the
   root's and for one in a registered custom property, which is computed first. */
TEST(CssComputeEdges, TheQueryCarriesWhetherObliqueStandsForItalic) {
  struct World : cust::World {
    std::string asked;
  } w;
  w.env.font_metric = [](void * u, const GMARK_CSS_Font_Query * q, GMARK_CSS_Font_Metric, double * px) {
    static_cast<World *>(static_cast<cust::World *>(u))->asked += q->oblique_only ? 'y' : 'n';
    *px = 8;
    return true;
  };
  ASSERT_EQ(w.build({{"--len", "<length>", "0px"}}), GMARK_CSS_OK);
  for (const auto & [value, answer] : std::vector<std::pair<std::string, std::string>>{{"auto", "n"}, {"none", "n"}, {"oblique-only", "y"}}) {
    const std::string set = "font-style: italic; font-synthesis-style: " + value;
    cust::Computed root, child, below, custom;
    w.asked.clear();
    cust::compute(w, root, set + "; width: 1ex");
    EXPECT_EQ(w.asked, answer) << value;
    w.asked.clear();
    cust::compute(w, child, "font-synthesis-style: auto; width: 1rex", &root);
    EXPECT_EQ(w.asked, answer) << value << ": the root's";
    w.asked.clear();
    cust::compute(w, below, "width: 1ex", &root);
    EXPECT_EQ(w.asked, answer) << value << ": inherited";
    w.asked.clear();
    cust::compute(w, custom, set + "; --len: 1ex");
    ASSERT_EQ(custom.status, GMARK_CSS_OK);
    EXPECT_EQ(custom.custom("--len"), "8px");
    EXPECT_EQ(w.asked, answer) << value << ": in a custom property";
  }
}

/* An adjustment made from a guessed metric is a guess, and so is every metric read at the size it gives, but not `em`, which it does not change. */
TEST(CssComputeEdges, AnAdjustmentMadeFromAnAssumedMetricMarksWhatIsMeasuredWithIt) {
  GMARK_CSS_Environment e = gmark_css_environment_default();
  e.font_metric = [](void *, const GMARK_CSS_Font_Query * q, GMARK_CSS_Font_Metric metric, double * px) {
    *px = q->size_px;
    return metric != GMARK_CSS_METRIC_IC;
  };
  Context ctx(R(), &e);
  Block pb(R(), "font-size: 20px"), cb(R(), "font-size-adjust: calc(1 + sign(1ic)); width: 1ch; height: 1em; line-height: 2em"), gb(R(), "font-size-adjust: none; width: 1ch");
  Style parent, child, grand;
  parent.compute(ctx, &pb);
  child.compute(ctx, &cb, &parent);
  ASSERT_EQ(child.status, GMARK_CSS_OK);
  const auto mark = [](const Style & s, const char * p) { return gmark_css_computed_assumed(s.s, find(R(), p)); };
  EXPECT_EQ(mark(child, "font-size-adjust"), GMARK_CSS_ASSUMED_IC);
  EXPECT_EQ(mark(child, "width"), GMARK_CSS_ASSUMED_IC);
  EXPECT_EQ(mark(child, "height"), 0u);
  EXPECT_EQ(mark(child, "line-height"), 0u);
  grand.compute(ctx, &gb, &child);
  EXPECT_EQ(mark(grand, "width"), 0u) << "set again";
  /* the root's units */
  Style root, below;
  Block rb(R(), "font-size-adjust: calc(1 + sign(1ic))"), bb(R(), "font-size-adjust: none; width: 1rch; height: 1rem");
  root.compute(ctx, &rb);
  below.compute(ctx, &bb, &root);
  EXPECT_EQ(mark(below, "width"), GMARK_CSS_ASSUMED_IC);
  EXPECT_EQ(mark(below, "height"), 0u);
}

TEST(CssComputeEdges, ValuesAnEnvironmentCallbackGivesAreCheckedAndNamedWhenTheyAreNotLengths) {
  struct Probe {
    double metric = 8.0, line = 20.0, container = 300.0;
  } probe;
  GMARK_CSS_Environment e = gmark_css_environment_default();
  e.user = &probe;
  e.font_metric = [](void * u, const GMARK_CSS_Font_Query *, GMARK_CSS_Font_Metric, double * px) { *px = static_cast<Probe *>(u)->metric; return true; };
  e.normal_line_height = [](void * u, const GMARK_CSS_Font_Query *, double * px) { *px = static_cast<Probe *>(u)->line; return true; };
  e.container_size = [](void * u, GMARK_CSS_Element_Handle, GMARK_CSS_Container_Axis, double * px, bool * found) {
    *px = static_cast<Probe *>(u)->container;
    *found = true;
    return GMARK_CSS_OK;
  };
  e.resolve_color = [](void *, const GMARK_CSS_Color *, GMARK_CSS_Color_Scheme, double rgba[4]) { rgba[0] = rgba[1] = rgba[2] = 300; rgba[3] = 2; return true; };
  const double nan = std::nan("");
  const double inf = HUGE_VAL;
  struct Case {
    double * field;
    double value;
    const char * decl;
    const char * name;
  };
  Context ctx(R(), &e);
  ASSERT_EQ(ctx.status, GMARK_CSS_OK);
  for (const Case & c : {Case{&probe.metric, nan, "width: 2ex", "font_metric"}, Case{&probe.metric, -1, "width: 2ch", "font_metric"},
           Case{&probe.metric, inf, "width: 1cap", "font_metric"}, Case{&probe.line, nan, "width: 1lh", "normal_line_height"},
           Case{&probe.line, -3, "width: 1lh", "normal_line_height"}, Case{&probe.container, nan, "width: 5cqw", "container_size"},
           Case{&probe.container, -10, "width: 5cqw", "container_size"}, Case{&probe.container, inf, "width: 5cqi", "container_size"}}) {
    const double was = *c.field;
    *c.field = c.value;
    Block b(R(), c.decl);
    Style s;
    s.compute(ctx, &b);
    EXPECT_EQ(s.status, GMARK_CSS_E_UNSUPPORTED) << c.decl << " " << c.value;
    EXPECT_EQ(std::string(s.result.name), c.name) << c.decl;
    *c.field = was;
  }
  // zero is a length, and good values still work
  probe.metric = 0;
  Block zero(R(), "width: 2ex");
  Style z;
  z.compute(ctx, &zero);
  EXPECT_EQ(z.status, GMARK_CSS_OK);
  EXPECT_EQ(z.value("width"), "0px");
  probe.metric = 8;
  Block good(R(), "width: 2ex");
  Style g;
  g.compute(ctx, &good);
  EXPECT_EQ(g.value("width"), "16px");
  // a color that resolves to something outside the documented ranges is clamped, and to a NaN is refused naming the callback
  Block color(R(), "color: Canvas");
  Style cs;
  cs.compute(ctx, &color);
  ASSERT_EQ(cs.status, GMARK_CSS_OK);
  EXPECT_EQ(cs.value("color"), "rgb(255, 255, 255)");
  e.resolve_color = [](void *, const GMARK_CSS_Color * c, GMARK_CSS_Color_Scheme, double rgba[4]) {
    rgba[0] = c->kind == GMARK_CSS_COLOR_KEYWORD && c->name.length == 6 ? std::nan("") : 0; /* Canvas, and not CanvasText */
    rgba[1] = rgba[2] = 0;
    rgba[3] = 1;
    return true;
  };
  Context ctx2(R(), &e);
  Style bad;
  bad.compute(ctx2, &color);
  EXPECT_EQ(bad.status, GMARK_CSS_E_UNSUPPORTED);
  EXPECT_EQ(std::string(bad.result.name), "resolve_color");
}

TEST(CssComputeEdges, InheritIsTheParentsComputedValueEvenWhereTheBorderStyleWouldHaveMadeItZero) {
  // CSS Cascade 5: "If the cascaded value of a property is the inherit keyword, the property's specified and computed values are the inherited value."
  // Backgrounds 3: the computed value of a border width is "absolute length, snapped as a border width"; that it is 0 under `none` and `hidden` is the used value (see CssomComputed).
  EXPECT_EQ(computed("border-top-style: solid; border-top-width: 5px", "border-top-style: none; border-top-width: inherit", "border-top-width"), "5px");
  EXPECT_EQ(computed("border-top-style: solid; border-top-width: 5px", "border-top-style: none; border-top-width: 7px", "border-top-width"), "7px");
  EXPECT_EQ(computed("border-top-style: solid; border-top-width: 5px", "border-top-style: none; border-top-width: unset", "border-top-width"), "3px")
      << "unset on a property that is not inherited is initial, which is medium, and the style does not change the computed value";
  // the parent whose border is not drawn still hands its length down: the page border-width-computed.html of the web-platform-tests
  EXPECT_EQ(computed("border-top-style: none; border-top-width: 5px", "border-top-style: solid; border-top-width: inherit", "border-top-width"), "5px");
  // an outline's width is the length whatever its style is: UI 4 gives "absolute length, snapped as a border width" and says nothing of the style, and both pinned browsers keep 3px for `outline: blue`
  EXPECT_EQ(computed("", "outline-style: none; outline-width: 4px", "outline-width"), "4px");
  // a shorthand that holds var() is substituted
  Context ctx(R());
  Block b(R(), "margin: var(--x)");
  Style s;
  s.compute(ctx, &b);
  EXPECT_EQ(s.status, GMARK_CSS_OK) << "a shorthand that holds var() is substituted whole and expanded (it was refused before the substitution layer)";
  // compute_style takes the block in ascending priority and has no use for importance: the last declaration of a property wins, !important or not
  EXPECT_EQ(root_computed("margin-top: 1px !important; margin-top: 2px", "margin-top"), "2px");
  EXPECT_EQ(root_computed("margin-top: 1px; margin-top: 2px !important", "margin-top"), "2px");
}

TEST(CssComputeEdges, ACalculationOfOneNodeWalksWithNoStackOffsetFromNull) {
  // a fuzzer's finding (the reproducer is in tests/fuzz/corpus/css-compute): the rebuild of a calculation offset a null stack by zero, which UBSan refuses
  EXPECT_EQ(root_computed("row-gap: calc(1em + 1px)", "row-gap"), "17px");
  EXPECT_EQ(root_computed("gap: 1px 2px; row-gap: calc(1em + 1px); column-gap: normal; aspect-ratio: 16 / 9", "row-gap"), "17px");
}

TEST(CssComputeEdges, EveryRequiredPropertyComputesOnAnEmptyRootWhetherOrNotItIsDeclared) {
  // the required properties (inherited, or an SVG 2 presentation attribute, or a longhand of one) are the ones a renderer reads: none of them may be
  // answered with "not implemented", declared as its initial value or not declared at all
  Context ctx(R());
  ASSERT_EQ(ctx.status, GMARK_CSS_OK);
  Block empty(R(), "");
  Style undeclared;
  undeclared.compute(ctx, &empty);
  EXPECT_EQ(undeclared.status, GMARK_CSS_OK) << undeclared.result.name;
  const size_t n = gmark_css_registry_property_count(R());
  size_t tried = 0;
  std::vector<std::string> failed;
  for (size_t id = 1; id <= n; id++) {
    GMARK_CSS_Property_Info info;
    ASSERT_TRUE(gmark_css_registry_property_info(R(), static_cast<GMARK_CSS_Property_Id>(id), &info));
    if (!gmark_css_compute_required(R(), static_cast<GMARK_CSS_Property_Id>(id)) || (info.flags & (GMARK_CSS_PROP_ALIAS | GMARK_CSS_PROP_SHORTHAND)) ||
        !info.initial || std::string(info.name) == "--*") {
      continue;
    }
    for (const std::string & value : {std::string(info.initial), std::string("inherit"), std::string("initial"), std::string("unset")}) {
      GMARK_CSS_Declaration_Block * b = nullptr;
      ASSERT_EQ(gmark_css_block_new(R(), nullptr, &b), GMARK_CSS_OK);
      GMARK_CSS_Property_Outcome outcome;
      gmark_css_block_add_text(b, info.name, info.name_length, value.data(), value.size(), false, nullptr, &outcome, nullptr);
      if (gmark_css_block_count(b) != 1) {
        gmark_css_block_free(b);   // the initial value is not a value of the grammar (the pin's prose): not this test's to compute
        continue;
      }
      GMARK_CSS_Computed_Style * out = nullptr;
      GMARK_CSS_Compute_Result r{};
      const GMARK_CSS_Status st = gmark_css_compute_style(ctx.c, b, undeclared.s, nullptr, false, &out, &r);
      tried++;
      if (st != GMARK_CSS_OK) {
        failed.push_back(std::string(info.name) + ": " + value + " -> " + gmark_css_status_string(st) + " " + r.name + " " + (r.detail ? r.detail : ""));
      }
      gmark_css_computed_free(out);
      gmark_css_block_free(b);
    }
  }
  EXPECT_GT(tried, 800u);
  for (const std::string & f : failed) {
    ADD_FAILURE() << f;
  }
}

/// A registry whose grammars for the properties that the pin leaves unresolved are the caller's (the vector pipeline overrides fill and stroke so).
struct OverrideRegistry {
  reg::Owned owned;
  GMARK_CSS_Status status = GMARK_CSS_E_INTERNAL;
  OverrideRegistry() {
    GMARK_CSS_Registry_Builder * b = nullptr;
    if (gmark_css_registry_builder_new(nullptr, &b) != GMARK_CSS_OK) {
      return;
    }
    struct Def {
      const char * name;
      const char * grammar;
      const char * initial;
    };
    const char * paint = "none | <color> | <url> [ none | <color> ]? | context-fill | context-stroke";
    const char * pitch = "<frequency [0Hz,\xe2\x88\x9e]> && absolute | [ [ x-low | low | medium | high | x-high ] || [ <frequency [0Hz,\xe2\x88\x9e]> | <percentage> ] ]";
    for (const Def & d : {Def{"fill", paint, "black"}, Def{"stroke", paint, "none"},
             Def{"voice-family", "[ <string> | <custom-ident>+ | male | female | neutral ]# | preserve", "preserve"},
             Def{"voice-pitch", pitch, "medium"}, Def{"voice-range", pitch, "medium"},
             Def{"voice-volume", "silent | [ [ x-soft | soft | medium | loud | x-loud ] || <number> ]", "medium"}}) {
      GMARK_CSS_Property_Def def;
      std::memset(&def, 0, sizeof def);
      def.name = d.name;
      def.grammar = d.grammar;
      def.initial = d.initial;
      def.override = true;
      def.inherited = true;
      if (gmark_css_registry_register_property(b, &def, nullptr) != GMARK_CSS_OK) {
        return;
      }
    }
    status = gmark_css_registry_freeze(b, &owned.r, nullptr);
  }
};

TEST(CssComputeEdges, TheRequiredPropertiesWhoseGrammarsThePinLeavesUnresolvedComputeUnderTheCallersGrammar) {
  // fill, stroke, voice-family, voice-pitch, voice-range and voice-volume are inherited (or SVG 2 presentation attributes) and have no grammar the
  // pin resolves: a caller that registers one (vector does for fill and stroke) gets a computed value, not GMARK_CSS_E_UNSUPPORTED
  OverrideRegistry o;
  ASSERT_EQ(o.status, GMARK_CSS_OK);
  Context ctx(o.owned.r);
  ASSERT_EQ(ctx.status, GMARK_CSS_OK) << ctx.result.name << ": " << (ctx.result.detail ? ctx.result.detail : "") << " (voice-pitch's initial value is a keyword)";
  struct Case {
    const char * decl;
    GMARK_CSS_Status status;
  };
  for (const Case & c : {Case{"fill: red", GMARK_CSS_OK}, Case{"fill: url(#a) red", GMARK_CSS_OK}, Case{"fill: context-fill", GMARK_CSS_OK},
           Case{"fill: currentcolor", GMARK_CSS_OK}, Case{"stroke: url(#a) none", GMARK_CSS_OK}, Case{"fill: inherit", GMARK_CSS_OK},
           Case{"voice-family: preserve", GMARK_CSS_OK}, Case{"voice-family: male, \"x\", a b", GMARK_CSS_OK},
           Case{"voice-pitch: medium", GMARK_CSS_OK}, Case{"voice-pitch: 200Hz absolute", GMARK_CSS_OK},
           Case{"voice-pitch: absolute 0.2kHz", GMARK_CSS_OK}, Case{"voice-range: x-high", GMARK_CSS_OK},
           Case{"voice-volume: loud 3", GMARK_CSS_OK}, Case{"voice-volume: silent", GMARK_CSS_OK},
           // the table of the voice's frequencies is not the environment's: named, never guessed
           Case{"voice-pitch: high 10%", GMARK_CSS_E_UNSUPPORTED}, Case{"voice-range: 50%", GMARK_CSS_E_UNSUPPORTED},
           Case{"voice-pitch: 20Hz", GMARK_CSS_E_UNSUPPORTED}}) {
    Block b(o.owned.r, c.decl);
    ASSERT_EQ(gmark_css_block_count(b.b), 1u) << c.decl;
    Style s;
    s.compute(ctx, &b);
    EXPECT_EQ(s.status, c.status) << c.decl << ": " << s.result.name;
    if (c.status == GMARK_CSS_E_UNSUPPORTED) {
      EXPECT_EQ(std::string(s.result.name).substr(0, 6), "voice-") << c.decl << " names the property";
    }
  }
  // the value computed for a frequency with `absolute` is in hertz
  Block b(o.owned.r, "voice-pitch: absolute 0.2kHz");
  Style s;
  s.compute(ctx, &b);
  const GMARK_CSS_Value_Set * set = nullptr;
  ASSERT_EQ(gmark_css_computed_value(s.s, find(o.owned.r, "voice-pitch"), &set), GMARK_CSS_OK);
  char * text = nullptr;
  size_t n = 0;
  ASSERT_EQ(gmark_css_serialize_value_buffer(gmark_css_value_set_root(set), nullptr, &text, &n), GMARK_CSS_OK);
  EXPECT_EQ(std::string(text, n), "200hz absolute");
  gmark_css_serialize_buffer_free(nullptr, text);
}

const char * const kSizingProperties[] = {"width", "height", "inline-size", "block-size", "min-width", "min-height", "min-inline-size", "min-block-size",
    "max-width", "max-height", "max-inline-size", "max-block-size"};

/// The specified value of a declaration as it is written back, or "invalid".
std::string specified(const std::string & name, const std::string & value) {
  GMARK_CSS_Registry * registry = nullptr;
  EXPECT_EQ(gmark_css_registry_new(nullptr, &registry), GMARK_CSS_OK);
  GMARK_CSS_Property_Value pv;
  EXPECT_EQ(gmark_css_parse_property_text(registry, name.data(), name.size(), value.data(), value.size(), nullptr, &pv), GMARK_CSS_OK);
  std::string out = "invalid";
  if (pv.outcome == GMARK_CSS_PROP_RESULT_VALID && pv.set) {
    char * text = nullptr;
    size_t n = 0;
    EXPECT_EQ(gmark_css_serialize_value_buffer(gmark_css_value_set_root(pv.set), nullptr, &text, &n), GMARK_CSS_OK);
    out.assign(text, n);
    gmark_css_serialize_buffer_free(nullptr, text);
  }
  gmark_css_property_value_free(&pv);
  gmark_css_registry_free(registry);
  return out;
}

TEST(CssComputeEdges, WebkitFillAvailableIsKeptAsWrittenAndComputesToStretch) {
  for (const char * property : kSizingProperties) {
    SCOPED_TRACE(property);
    const std::string p = property;
    // the specified value keeps the name, lowercased, as both browsers write it; the computed value is the keyword it stands for
    EXPECT_EQ(specified(p, "-WebKit-Fill-Available"), "-webkit-fill-available");
    EXPECT_EQ(root_computed(p + ": -webkit-fill-available", property), "stretch");
    EXPECT_EQ(root_computed("--k: -webkit-fill-available; " + p + ": var(--k)", property), "stretch");
    EXPECT_EQ(computed(p + ": -webkit-fill-available", p + ": inherit", property), "stretch");
    EXPECT_EQ(root_computed(p + ": calc-size(-webkit-fill-available, size)", property), "calc-size(stretch, size)");
    EXPECT_EQ(root_computed(p + ": calc-size(calc-size(-webkit-fill-available, size), size * 2)", property), root_computed(p + ": calc-size(calc-size(stretch, size), size * 2)", property));
    // the other vendor's name is not one of ours (Chromium does not take it either)
    EXPECT_EQ(specified(p, "-moz-available"), "invalid");
    EXPECT_EQ(specified(p, "fill-available"), "invalid");
  }
}

TEST(CssComputeEdges, WebkitFillAvailableIsOnlyOfTheSizingProperties) {
  for (const char * property : {"flex-basis", "column-width", "margin-left", "top", "grid-template-columns"}) {
    EXPECT_EQ(specified(property, "-webkit-fill-available"), "invalid") << property;
  }
  EXPECT_EQ(specified("flex", "1 1 -webkit-fill-available"), "invalid");
}

} // namespace
