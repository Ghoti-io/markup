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
 * Computed values (css_computed.h), each test named for the rule it holds. The first is the I/O matrix of the slice; then each value type
 * (lengths, angles, times, calculations, colors, URLs), each property algorithm of tools/css/computed_rules.tsv with the sentence it is
 * built from, defaulting, the order of computation, sharing and immutability, the limits, and the gates that hold the classification.
 */

#include <cmath>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../css_compute_test_support.h"
#include "../tree_test_support.h"

using namespace cmp;

namespace {

struct Case {
  const char * parent;
  const char * decls;
  const char * property;
  const char * expected;
};

void run_cases(const std::vector<Case> & cases, const GMARK_CSS_Environment * env = nullptr) {
  for (const Case & c : cases) {
    EXPECT_EQ(computed(c.parent, c.decls, c.property, env), c.expected) << "parent {" << c.parent << "} child {" << c.decls << "} " << c.property;
  }
}

/* ---- the matrix of the slice ---------------------------------------------------------------------------------- */

TEST(CssCompute, TheMatrixOfTheSlice) {
  run_cases({
    {"font-size: 20px", "width: 2em", "width", "40px"},                           // a relative length against the computed font-size
    {"", "width: 50%", "width", "50%"},                                           // a percentage is kept
    {"color: red", "color: unset", "color", "rgb(255, 0, 0)"},                               // unset inherits an inherited property
    {"", "width: 10px", "margin-left", "0px"},                                    // and takes the initial value otherwise
    {"", "border-style: none; border-width: 5px", "border-top-width", "5px"},     // a border width under none stays the length: only the used (resolved) value is 0
    {"", "border-style: solid; border-width: 5px", "border-top-width", "5px"},
    {"", "border-style: solid; border-top-width: 12.999999999999998px", "border-top-width", "13px"},      // the rounding error of an interpolation does not make the width the whole pixel below it (both browsers hold a single)
    {"", "border-style: solid; border-top-width: 12.9px", "border-top-width", "12px"},                   // a width that is a whole pixel less something a single can tell is still snapped down
    {"", "margin: 1px 2px", "margin-bottom", "1px"},                              // a shorthand is four longhands
    {"", "margin: 1px 2px", "margin-left", "2px"},
  });
  // the logical row: margin-inline-start in vertical-rl is the top
  EXPECT_EQ(computed("", "writing-mode: vertical-rl; margin-inline-start: 4px", "margin-top"), "4px");
  EXPECT_EQ(computed("", "writing-mode: vertical-rl; margin-inline-start: 4px", "margin-left"), "0px");
  // re-serialize: four equal longhands are one shorthand
  Block b(R(), "margin-top: 1px; margin-right: 1px; margin-bottom: 1px; margin-left: 1px");
  EXPECT_EQ(b.css(), "margin: 1px;");
  // a missing callback that has no substitute
  Context ctx(R());
  Block pb(R(), "");
  Block cb(R(), "width: 2cqw");
  Style parent, child;
  parent.compute(ctx, &pb);
  child.compute(ctx, &cb, &parent);
  EXPECT_EQ(child.status, GMARK_CSS_E_UNSUPPORTED);
  EXPECT_STREQ(child.result.name, "cqw") << "the unit that needed the callback";
  EXPECT_EQ(child.s, nullptr) << "no partial value";
}

/* ---- inheritance through an inheritance parent -------------------------------------------------------------------- */

struct Doc {
  std::vector<int> parent, inherit_from;
  std::vector<std::string> decls;
  std::vector<Block *> blocks;
  ~Doc() {
    for (Block * b : blocks) {
      delete b;
    }
  }
};

int E(GMARK_CSS_Element_Handle h) {
  return static_cast<int>(reinterpret_cast<intptr_t>(h));
}

GMARK_CSS_Element_Handle H(int i) {
  return reinterpret_cast<GMARK_CSS_Element_Handle>(static_cast<intptr_t>(i));
}

GMARK_CSS_Element_Interface table_for(Doc & d, bool with_inheritance_parent) {
  GMARK_CSS_Element_Interface t;
  std::memset(&t, 0, sizeof t);
  t.size = sizeof t;
  t.user = &d;
  t.parent = [](void * u, GMARK_CSS_Element_Handle e) { return H(static_cast<Doc *>(u)->parent[E(e)]); };
  if (with_inheritance_parent) {
    t.inheritance_parent = [](void * u, GMARK_CSS_Element_Handle e) { return H(static_cast<Doc *>(u)->inherit_from[E(e)]); };
  }
  return t;
}

GMARK_CSS_Declaration_Source source_for(Doc & d) {
  GMARK_CSS_Declaration_Source s;
  s.user = &d;
  s.declarations = [](void * u, GMARK_CSS_Element_Handle e, const GMARK_CSS_Declaration_Block ** out) {
    Doc * doc = static_cast<Doc *>(u);
    *out = doc->blocks[E(e)] ? doc->blocks[E(e)]->b : nullptr;
    return GMARK_CSS_OK;
  };
  return s;
}

// Positioned Layout 4 (served 2026-10-30), overlay: an element in the top layer keeps `auto`; one that is not has `none`. The table's `top_layer` says which (a table without it
// has no element in the top layer).
TEST(CssCompute, OverlayAutoIsKeptOnlyInTheTopLayer) {
  Doc d;
  d.parent = {0, 0, 1};
  d.inherit_from = {0, 0, 1};
  d.blocks = {nullptr, new Block(R(), "overlay: auto"), new Block(R(), "overlay: auto")};
  Context ctx(R());
  ASSERT_EQ(ctx.status, GMARK_CSS_OK);
  GMARK_CSS_Declaration_Source src = source_for(d);
  GMARK_CSS_Element_Interface t = table_for(d, true);
  t.top_layer = [](void *, GMARK_CSS_Element_Handle e) { return E(e) == 2; };
  for (int element : {1, 2}) {
    GMARK_CSS_Computed_Style * s = nullptr;
    ASSERT_EQ(gmark_css_compute_element(ctx.c, &t, &src, H(element), false, &s, nullptr), GMARK_CSS_OK);
    Style out;
    out.s = s;
    EXPECT_EQ(out.value("overlay"), element == 2 ? "auto" : "none") << element;
    out.s = nullptr;
    gmark_css_computed_free(s);
  }
}

/* Positioned Layout 4, "add an element to the top layer": the element gets a user-agent !important `overlay: auto`, over the sheet's `* { overlay: none !important }` and whatever the
   author writes; an element the table does not answer for has neither. */
TEST(CssCompute, AnElementInTheTopLayerHasOverlayAutoByAUserAgentRuleOfItsOwn) {
  Doc d;
  d.parent = {0, 0, 1};
  d.inherit_from = {0, 0, 1};
  d.blocks = {nullptr, nullptr, nullptr};
  GMARK_CSS_Element_Interface t = table_for(d, true);
  t.top_layer = [](void *, GMARK_CSS_Element_Handle e) { return E(e) == 2; };
  GMARK_CSS_Compute_Options o = gmark_css_compute_options_default();
  o.elements = &t;
  Context ctx(R(), nullptr, &o);
  ASSERT_EQ(ctx.status, GMARK_CSS_OK);
  const std::string ua = "overlay: none !important", author = "overlay: none !important";
  GMARK_CSS_Style_Entry entries[2];
  std::memset(entries, 0, sizeof entries);
  entries[0].keys.origin = GMARK_CSS_ORIGIN_USER_AGENT;
  entries[0].text.data = ua.data();
  entries[0].text.length = ua.size();
  entries[1].keys.origin = GMARK_CSS_ORIGIN_AUTHOR;
  entries[1].text.data = author.data();
  entries[1].text.length = author.size();
  GMARK_CSS_Style_Options options = gmark_css_style_options_default();
  options.sources = 0;
  for (int element : {1, 2}) {
    Style out;
    ASSERT_EQ(gmark_css_style_compute(ctx.c, H(element), nullptr, entries, 2, &options, &out.s, &out.result), GMARK_CSS_OK);
    EXPECT_EQ(out.value("overlay"), element == 2 ? "auto" : "none") << element;
    Style sheetless;
    ASSERT_EQ(gmark_css_style_compute(ctx.c, H(element), nullptr, nullptr, 0, &options, &sheetless.s, &sheetless.result), GMARK_CSS_OK);
    EXPECT_EQ(sheetless.value("overlay"), element == 2 ? "auto" : "none") << element;
  }
}

TEST(CssCompute, AnElementInheritsFromItsInheritanceParentNotItsTreeParent) {
  // 1 is the root, 2 a child of it with a font-size of its own, 3 a `<use>` clone: its tree parent is 2 and its inheritance parent is 1
  Doc d;
  d.parent = {0, 0, 1, 2};
  d.inherit_from = {0, 0, 1, 1};
  d.blocks = {nullptr, new Block(R(), "font-size: 10px; color: red"), new Block(R(), "font-size: 99px; color: blue"), new Block(R(), "width: 2em")};
  Context ctx(R());
  ASSERT_EQ(ctx.status, GMARK_CSS_OK);
  GMARK_CSS_Declaration_Source src = source_for(d);
  {
    GMARK_CSS_Element_Interface t = table_for(d, true);
    GMARK_CSS_Computed_Style * s = nullptr;
    ASSERT_EQ(gmark_css_compute_element(ctx.c, &t, &src, H(3), false, &s, nullptr), GMARK_CSS_OK);
    Style out;
    out.s = s;
    EXPECT_EQ(out.value("font-size"), "10px") << "from the root, not from the tree parent";
    EXPECT_EQ(out.value("width"), "20px");
    EXPECT_EQ(out.value("color"), "rgb(255, 0, 0)");
    out.s = nullptr;
    gmark_css_computed_free(s);
  }
  {
    GMARK_CSS_Element_Interface t = table_for(d, false);   // no inheritance_parent: the parent
    GMARK_CSS_Computed_Style * s = nullptr;
    ASSERT_EQ(gmark_css_compute_element(ctx.c, &t, &src, H(3), false, &s, nullptr), GMARK_CSS_OK);
    Style out;
    out.s = s;
    EXPECT_EQ(out.value("font-size"), "99px");
    EXPECT_EQ(out.value("width"), "198px");
    EXPECT_EQ(out.value("color"), "rgb(0, 0, 255)");
    out.s = nullptr;
    gmark_css_computed_free(s);
  }
  {
    // neither callback
    GMARK_CSS_Element_Interface t;
    std::memset(&t, 0, sizeof t);
    t.size = sizeof t;
    GMARK_CSS_Computed_Style * s = nullptr;
    GMARK_CSS_Compute_Result r;
    EXPECT_EQ(gmark_css_compute_element(ctx.c, &t, &src, H(3), false, &s, &r), GMARK_CSS_E_UNSUPPORTED);
    EXPECT_STREQ(r.name, "parent");
    EXPECT_EQ(s, nullptr);
  }
}

/* ---- by value type ----------------------------------------------------------------------------------------------- */

TEST(CssCompute, AbsoluteLengthsAreInPixels) {
  run_cases({
    {"", "width: 1in", "width", "96px"},
    {"", "width: 2.54cm", "width", "96px"},
    {"", "width: 25.4mm", "width", "96px"},
    {"", "width: 101.6Q", "width", "96px"},
    {"", "width: 72pt", "width", "96px"},
    {"", "width: 6pc", "width", "96px"},
    {"", "width: 10px", "width", "10px"},
    {"", "width: 0", "width", "0px"},
  });
}

TEST(CssCompute, FontRelativeLengthsAreAgainstTheFontSizeOfTheElementAndRemAgainstTheRoot) {
  run_cases({
    {"font-size: 10px", "font-size: 20px; width: 2em", "width", "40px"},          // the element's own size, not the parent's
    {"font-size: 10px", "font-size: 2em", "font-size", "20px"},                    // font-size itself: the parent's
    {"font-size: 10px", "font-size: 150%", "font-size", "15px"},
    {"font-size: 10px", "width: 3rem", "width", "30px"},                           // the parent here is the root: rem is its 10px
  });
  // the root element: rem is its own font-size (but in font-size itself, the initial one)
  EXPECT_EQ(root_computed("font-size: 20px; width: 2rem", "width"), "40px");
  EXPECT_EQ(root_computed("font-size: 2rem", "font-size"), "32px") << "rem in the root's font-size is the initial font size";
  // a deeper element: rem is still the root's
  Context ctx(R());
  Block rb(R(), "font-size: 10px"), mb(R(), "font-size: 40px"), lb(R(), "width: 2rem; padding-top: 2em");
  Style root, mid, leaf;
  root.compute(ctx, &rb);
  mid.compute(ctx, &mb, &root);
  leaf.compute(ctx, &lb, &mid);
  EXPECT_EQ(leaf.value("width"), "20px");
  EXPECT_EQ(leaf.value("padding-top"), "80px");
}

TEST(CssCompute, ViewportLengthsAreAgainstTheEnvironmentSmallLargeAndDynamic) {
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.small_viewport.width = 300;
  env.small_viewport.height = 200;
  env.large_viewport.width = 500;
  env.large_viewport.height = 400;
  env.dynamic_viewport.width = 400;
  env.dynamic_viewport.height = 300;
  run_cases({
    {"", "width: 10vw", "width", "50px"},
    {"", "width: 10lvw", "width", "50px"},
    {"", "width: 10svw", "width", "30px"},
    {"", "width: 10dvw", "width", "40px"},
    {"", "height: 10vh", "height", "40px"},
    {"", "height: 10svh", "height", "20px"},
    {"", "height: 10dvh", "height", "30px"},
    {"", "width: 10vmin", "width", "40px"},
    {"", "width: 10vmax", "width", "50px"},
    {"", "width: 10svmin", "width", "20px"},
    {"", "width: 10dvmax", "width", "40px"},
    {"", "width: 10vi", "width", "50px"},                                          // the element's inline axis: horizontal
    {"", "width: 10vb", "width", "40px"},
    // vi and vb are in the box's own inline and block axes (Values 4), not the root's
    {"", "writing-mode: vertical-rl; width: 10vi", "width", "40px"},
    {"", "writing-mode: sideways-lr; width: 10vb", "width", "50px"},
    {"writing-mode: vertical-rl", "writing-mode: horizontal-tb; width: 10vi", "width", "50px"},
    {"writing-mode: vertical-rl", "width: 10svi", "width", "20px"},                 // inherited
    {"", "font-size: 10vi; writing-mode: vertical-lr", "font-size", "40px"},        // the writing mode is computed first
  }, &env);
  // a vertical writing mode swaps vi and vb
  EXPECT_EQ(root_computed("writing-mode: vertical-rl; width: 10vi", "width", &env), "40px");
  EXPECT_EQ(root_computed("writing-mode: vertical-rl; width: 10vb", "width", &env), "50px");
  // with no query container, cqi and cqb are the small viewport on that axis of the element
  env.container_size = [](void *, GMARK_CSS_Element_Handle, GMARK_CSS_Container_Axis, double *, bool *) { return GMARK_CSS_OK; };
  run_cases({
    {"", "width: 10cqi", "width", "30px"},
    {"", "writing-mode: vertical-rl; width: 10cqi", "width", "20px"},
    {"writing-mode: vertical-rl", "writing-mode: horizontal-tb; width: 10cqb", "width", "20px"},
  }, &env);
}

TEST(CssCompute, AnglesAreInDegreesTimesInSecondsFrequenciesInHertzAndResolutionsInDppx) {
  run_cases({
    {"", "rotate: 0.5turn", "rotate", "0 0 1 180deg"},
    {"", "rotate: 100grad", "rotate", "0 0 1 90deg"},
    {"", "rotate: 3.141592653589793rad", "rotate", "0 0 1 180deg"},
    {"", "transition-duration: 500ms", "transition-duration", "0.5s"},
    {"", "transition-delay: 2s, 250ms", "transition-delay", "2s, 0.25s"},
    {"", "image-resolution: 2x", "image-resolution", "2dppx"},
    {"", "image-resolution: 96dpi", "image-resolution", "1dppx"},
  });
}

TEST(CssCompute, ACalculationIsSimplifiedAndOneThatResolvesToAValueIsThatValue) {
  run_cases({
    {"font-size: 10px", "width: calc(10px + 2em)", "width", "30px"},
    {"font-size: 10px", "width: calc(10% + 2em)", "width", "calc(10% + 20px)"},    // a percentage keeps it a calculation
    // a zero length beside a percentage goes from a sum that is the whole value (Chromium and Firefox, for which a table cell of such a width has a percentage width)
    {"", "width: calc(10% + 0px)", "width", "10%"},
    {"", "width: calc(0px + 10%)", "width", "10%"},
    {"font-size: 10px", "width: calc(10% + 1em - 10px)", "width", "10%"},
    {"", "text-indent: calc(-1 * (10% + 0px))", "text-indent", "-10%"},
    {"", "background-size: calc(10% + 0px)", "background-size", "10% auto"},
    {"", "clip-path: circle(calc(10% + 0px))", "clip-path", "circle(10%)"},
    {"", "object-position: right 0px top 0px", "object-position", "100% 0px"},
    {"", "flex-basis: calc(0% + 0px)", "flex-basis", "0%"},
    {"", "flex-basis: calc(10% + 0.001px)", "flex-basis", "calc(10% + 0.001px)"},
    {"", "top: calc(0% + 10px)", "top", "calc(0% + 10px)"},                        // the zero percentage stays
    {"", "text-indent: min(10% + 0px, 50px)", "text-indent", "min(10% + 0px, 50px)"},   // and so does a term inside a function
    {"", "width: calc(1px + 2px)", "width", "3px"},
    {"", "width: calc(100% - 100%)", "width", "0%"},                                 // a percentage that is one value is that value
    {"", "padding-top: calc(-5px)", "padding-top", "0px"},                          // clamped to the range of the slot [0, inf)
    {"", "z-index: calc(1.5)", "z-index", "2"},                                      // an integer slot rounds
    {"", "z-index: calc(2.5)", "z-index", "3"},
    {"", "opacity: calc(150%)", "opacity", "1"},                                     // a number clamped to [0,1]
    {"", "margin-left: min(10px, 2em)", "margin-left", "10px"},
    {"font-size: 3px", "margin-left: max(10px, 2em)", "margin-left", "10px"},
    {"font-size: 10px", "margin-left: clamp(1px, 3em, 20px)", "margin-left", "20px"},
  });
}

// Color 4, 4.1 "The computed and used value is the corresponding sRGB color" for a named color, and for `transparent` "a fully transparent black": the computed value of a name is the color it names,
// written as the legacy sRGB color (`rgb(255, 0, 0)`, `rgba(0, 0, 0, 0)`); `currentcolor` "computes to itself" and a system color is the caller's. The pinned Typed OM text reifies a <named-color> as a
// CSSRGB, so the layer keeps no declared keyword for it. (Chromium 156 and Firefox 158 resolve the same way.)
TEST(CssCompute, ANamedColorAndTransparentComputeToTheSrgbColorTheyName) {
  EXPECT_EQ(computed("", "color: red", "color"), "rgb(255, 0, 0)");
  // the gap decoration colors are lists of colors, and the pin says "as specified" of them; Color 4 resolves every color at computed-value time (the pinned grid-gap-decorations-028.html expects rgb(0, 255, 0))
  EXPECT_EQ(computed("", "column-rule-color: lime", "column-rule-color"), "rgb(0, 255, 0)");
  EXPECT_EQ(computed("", "row-rule-color: lime", "row-rule-color"), "rgb(0, 255, 0)");
  EXPECT_EQ(computed("", "color: RebeccaPurple", "color"), "rgb(102, 51, 153)");
  EXPECT_EQ(computed("", "background-color: transparent", "background-color"), "rgba(0, 0, 0, 0)");
  EXPECT_EQ(computed("", "background-color: currentcolor", "background-color"), "currentcolor");
  EXPECT_EQ(computed("", "border-top-color: green", "border-top-color"), "rgb(0, 128, 0)");
  EXPECT_EQ(computed("", "text-shadow: 1px 2px blue", "text-shadow"), "rgb(0, 0, 255) 1px 2px 0px 0px");
}

TEST(CssCompute, AColorHasLightDarkResolvedFromTheSchemeAndCurrentcolorKept) {
  GMARK_CSS_Environment dark = gmark_css_environment_default();
  dark.color_scheme = GMARK_CSS_SCHEME_DARK;
  EXPECT_EQ(computed("", "color: light-dark(red, blue)", "color"), "rgb(255, 0, 0)");
  EXPECT_EQ(computed("", "color: light-dark(red, blue)", "color", &dark), "rgb(255, 0, 0)") << "the page declares no scheme: the user agent default, whatever the preference";
  EXPECT_EQ(computed("color-scheme: light dark", "color: light-dark(red, blue)", "color", &dark), "rgb(0, 0, 255)");
  EXPECT_EQ(computed("color-scheme: light dark", "background-color: light-dark(red, light-dark(green, blue))", "background-color", &dark), "rgb(0, 0, 255)");
  EXPECT_EQ(computed("", "background-color: currentcolor", "background-color"), "currentcolor");
  EXPECT_EQ(computed("color: green", "color: currentcolor", "color"), "currentcolor") << "`currentcolor` computes to itself, in `color` too (its used value is the inherited one)";
  EXPECT_EQ(computed("", "background-color: rgb(1 2 3)", "background-color"), "rgb(1, 2, 3)");
}

TEST(CssCompute, AColorTheLibraryCannotComputeWithoutConversionIsFlaggedOrHandedToTheCallback) {
  // a mix is the library's own (Color 5, 10.1): no callback, no flag
  Context ctx(R());
  Block cb(R(), "background-color: color-mix(in srgb, red, blue)");
  Style s;
  s.compute(ctx, &cb);
  ASSERT_EQ(s.status, GMARK_CSS_OK);
  const GMARK_CSS_Value * v = gmark_css_computed_root(s.s, find(R(), "background-color"));
  ASSERT_NE(v, nullptr);
  EXPECT_EQ(v->flags & GMARK_CSS_VFLAG_COLOR_UNRESOLVED, 0u);
  EXPECT_EQ(s.value("background-color"), "color(srgb 0.5 0 0.5)");
  // a callback is not asked for a color the library computes
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.resolve_color = [](void *, const GMARK_CSS_Color *, GMARK_CSS_Color_Scheme, double rgba[4]) {
    rgba[0] = 128; rgba[1] = 0; rgba[2] = 127; rgba[3] = 1;
    return true;
  };
  EXPECT_EQ(computed("", "background-color: color-mix(in srgb, red, blue)", "background-color", &env), "color(srgb 0.5 0 0.5)");
  // a system color is the callback's, and flagged without
  Style sys;
  Block sb(R(), "background-color: Canvas");
  sys.compute(ctx, &sb);
  const GMARK_CSS_Value * sv = gmark_css_computed_root(sys.s, find(R(), "background-color"));
  ASSERT_NE(sv, nullptr);
  EXPECT_NE(sv->flags & GMARK_CSS_VFLAG_COLOR_UNRESOLVED, 0u);
  EXPECT_EQ(computed("", "background-color: Canvas", "background-color", &env), "rgb(128, 0, 127)");
  // a color the callback refuses stays as written
  env.resolve_color = [](void *, const GMARK_CSS_Color *, GMARK_CSS_Color_Scheme, double[4]) { return false; };
  Context ctx2(R(), &env);
  Style s2;
  Block sb2(R(), "background-color: Canvas");
  s2.compute(ctx2, &sb2);
  const GMARK_CSS_Value * v2 = gmark_css_computed_root(s2.s, find(R(), "background-color"));
  ASSERT_NE(v2, nullptr);
  EXPECT_NE(v2->flags & GMARK_CSS_VFLAG_COLOR_UNRESOLVED, 0u);
}

// Color 4, 4.1: "For system colors, the computed and used value is the corresponding color in its color space", and a deprecated system color "computes to the color of" the modern one. With the environment's system_color_palette and no
// callback the color is the default light palette's: the twelve values that Chromium 156 and Firefox 158 answer alike, and Firefox's (opaque) for the seven they answer differently
// (ButtonBorder, ButtonFace, ActiveText, GrayText, Highlight, SelectedItem, AccentColor).
TEST(CssCompute, ASystemColorIsTheColorOfTheDefaultLightPaletteWhereTheEnvironmentAsksForItAndNoCallbackResolvesIt) {
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.system_color_palette = true;
  run_cases({
    {"", "color: Canvas", "color", "rgb(255, 255, 255)"},
    {"", "color: CanvasText", "color", "rgb(0, 0, 0)"},
    {"", "color: LinkText", "color", "rgb(0, 0, 238)"},
    {"", "color: VisitedText", "color", "rgb(85, 26, 139)"},
    {"", "color: ActiveText", "color", "rgb(238, 0, 0)"},
    {"", "color: ButtonFace", "color", "rgb(233, 233, 237)"},
    {"", "color: ButtonBorder", "color", "rgb(129, 127, 132)"},
    {"", "color: GrayText", "color", "rgb(109, 109, 109)"},
    {"", "color: Highlight", "color", "rgb(51, 153, 255)"},
    {"", "color: SelectedItem", "color", "rgb(51, 153, 255)"},
    {"", "color: AccentColor", "color", "rgb(0, 96, 223)"},
    {"", "color: AccentColorText", "color", "rgb(255, 255, 255)"},
    {"", "color: MARK", "color", "rgb(255, 255, 0)"},
    {"", "color: Window", "color", "rgb(255, 255, 255)"},
    {"", "color: WindowText", "color", "rgb(0, 0, 0)"},
    {"", "color: ThreeDFace", "color", "rgb(233, 233, 237)"},
    {"", "color: ThreeDShadow", "color", "rgb(129, 127, 132)"},
    {"", "color: InactiveCaptionText", "color", "rgb(109, 109, 109)"},
    {"", "background-color: color-mix(in srgb, Canvas, CanvasText)", "background-color", "color(srgb 0.5 0.5 0.5)"},
  }, &env);
  // without the request (the default) the color stays as written and is flagged, which is what a caller that resolves system colors itself reads
  EXPECT_EQ(computed("", "color: Canvas", "color"), "canvas");
  EXPECT_EQ(computed("", "color: initial", "color"), "canvastext");
  // a callback wins, and one that declines leaves the palette when it was asked for
  env.resolve_color = [](void *, const GMARK_CSS_Color *, GMARK_CSS_Color_Scheme, double[4]) { return false; };
  EXPECT_EQ(computed("", "background-color: Canvas", "background-color", &env), "rgb(255, 255, 255)");
}

// Color Adjust 1, 2.4: the element's color scheme picks the palette, and the system color is resolved where it is computed, so a child of another scheme that inherits it keeps the parent's color
// where one that is given the keyword gets its own. The dark values are Firefox 158's, but for AccentColorText, Mark and MarkText, on which the two browsers agree.
TEST(CssCompute, ASystemColorTakesThePaletteOfTheColorSchemeOfTheElementItIsComputedOn) {
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.system_color_palette = true;
  run_cases({
    {"", "color-scheme: dark; color: Canvas", "color", "rgb(28, 27, 34)"},
    {"", "color-scheme: dark; color: CanvasText", "color", "rgb(251, 251, 254)"},
    {"", "color-scheme: dark; color: Menu", "color", "rgb(28, 27, 34)"},
    {"", "color-scheme: dark; color: LinkText", "color", "rgb(0, 202, 219)"},
    {"", "color-scheme: dark; color: HighlightText", "color", "rgb(0, 0, 0)"},
    {"", "color-scheme: dark; color: Mark", "color", "rgb(255, 255, 0)"},
    {"", "color-scheme: light; color: Canvas", "color", "rgb(255, 255, 255)"},
    {"color: Menu; color-scheme: light", "color-scheme: dark; color: inherit", "color", "rgb(255, 255, 255)"},
    {"color: Menu; color-scheme: light", "color-scheme: dark; color: Menu", "color", "rgb(28, 27, 34)"},
    {"", "color-scheme: dark; background-color: color-mix(in srgb, Canvas, Canvas)", "background-color", "color(srgb 0.109804 0.105882 0.133333)"},
  }, &env);
}

TEST(CssCompute, ARelativeUrlIsResolvedAgainstTheBaseAndAFragmentIsNot) {
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.base_url = "http://example.com/a/b/c.css?q#f";
  run_cases({
    {"", "background-image: url(d.png)", "background-image", "url(\"http://example.com/a/b/d.png\")"},
    {"", "background-image: url(../d.png)", "background-image", "url(\"http://example.com/a/d.png\")"},
    {"", "background-image: url(/d.png)", "background-image", "url(\"http://example.com/d.png\")"},
    {"", "background-image: url(//other.org/d.png)", "background-image", "url(\"http://other.org/d.png\")"},
    {"", "background-image: url(?x=1)", "background-image", "url(\"http://example.com/a/b/c.css?x=1\")"},
    {"", "background-image: url(https://x.org/y.png)", "background-image", "url(\"https://x.org/y.png\")"},
    {"", "background-image: url(#frag)", "background-image", "url(\"#frag\")"},
    {"", "background-image: url(./e/../f.png)", "background-image", "url(\"http://example.com/a/b/f.png\")"},
    {"", "background-image: url(../../../../g.png)", "background-image", "url(\"http://example.com/g.png\")"},
  }, &env);
  // no base: the URL stays
  EXPECT_EQ(computed("", "background-image: url(d.png)", "background-image"), "url(\"d.png\")");
  // a resolver of the caller's wins
  env.resolve_url = [](void *, const char *, size_t, const char *, size_t, GMARK_CSS_String * out) {
    out->data = "x://resolved";
    out->length = 12;
    return true;
  };
  EXPECT_EQ(computed("", "background-image: url(d.png)", "background-image", &env), "url(\"x://resolved\")");
}

/* ---- the callbacks of the environment ---------------------------------------------------------------------------------- */

struct Metrics {
  std::vector<GMARK_CSS_Font_Query> queries;
  std::vector<GMARK_CSS_Font_Metric> asked;
  bool refuse = false;
};

GMARK_CSS_Environment env_with_metrics(Metrics & m) {
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.user = &m;
  env.font_metric = [](void * u, const GMARK_CSS_Font_Query * q, GMARK_CSS_Font_Metric metric, double * px) {
    Metrics * mm = static_cast<Metrics *>(u);
    mm->queries.push_back(*q);
    mm->asked.push_back(metric);
    if (mm->refuse) {
      return false;
    }
    switch (metric) {
    case GMARK_CSS_METRIC_EX: *px = q->size_px * 0.5; break;
    case GMARK_CSS_METRIC_CH: *px = q->size_px * 0.6; break;
    case GMARK_CSS_METRIC_CAP: *px = q->size_px * 0.7; break;
    default: *px = q->size_px; break;
    }
    return true;
  };
  env.normal_line_height = [](void *, const GMARK_CSS_Font_Query * q, double * px) {
    *px = q->size_px * 1.2;
    return true;
  };
  return env;
}

TEST(CssCompute, FontMetricsAndTheNormalLineHeightComeFromTheEnvironmentsCallbacks) {
  Metrics m;
  GMARK_CSS_Environment env = env_with_metrics(m);
  EXPECT_EQ(computed("font-size: 20px", "width: 3ex", "width", &env), "30px");
  EXPECT_EQ(computed("font-size: 20px", "width: 2ch", "width", &env), "24px");
  EXPECT_EQ(computed("font-size: 20px", "width: 1cap", "width", &env), "14px");
  EXPECT_EQ(computed("font-size: 20px", "width: 1ic", "width", &env), "20px");
  EXPECT_EQ(computed("font-size: 10px", "font-size: 20px; width: 2rex", "width", &env), "10px") << "rex: the x-height of the root's font";
  ASSERT_FALSE(m.queries.empty());
  EXPECT_EQ(m.asked.front(), GMARK_CSS_METRIC_EX);
  EXPECT_EQ(m.queries.front().size_px, 20.0);
  // lh and rlh: normal goes to the callback, a number or a length does not
  EXPECT_EQ(computed("font-size: 10px", "width: 2lh", "width", &env), "24px");
  EXPECT_EQ(computed("font-size: 10px", "line-height: 2; width: 3lh", "width", &env), "60px");
  EXPECT_EQ(computed("font-size: 10px; line-height: 30px", "font-size: 20px; line-height: 5px; width: 1rlh", "width", &env), "30px");
  // CSS Values 4, "Font-relative Lengths": "when lh or rlh units are used in the value of the line-height property or font-affecting properties on the element they refer to, they resolve against the
  // computed line-height and font metrics of the parent element": in font-size, the line height is the parent's and not the element's own, which depends on the font size being computed
  EXPECT_EQ(computed("font-size: 10px; line-height: 40px", "font-size: 1lh; line-height: 7px", "font-size", &env), "40px");
  EXPECT_EQ(computed("font-size: 10px; line-height: 40px", "font-size: 2lh; line-height: 7px; width: 1em", "width", &env), "80px") << "the font size that follows is the one the parent's line height gave";
  EXPECT_EQ(computed("font-size: 10px", "font-size: 1lh; line-height: 7px", "font-size", &env), "12px") << "a parent whose line height is normal: the environment's metric";
  // a callback that gives no metric: the assumed one (CSS Values 4: "a value of 0.5em must be assumed")
  m.refuse = true;
  m.asked.clear();
  EXPECT_EQ(computed("font-size: 20px", "width: 2ex", "width", &env), "20px");
  EXPECT_EQ(m.asked, (std::vector<GMARK_CSS_Font_Metric>{GMARK_CSS_METRIC_EX})) << "it was asked first, which is how a caller knows";
}

TEST(CssCompute, ALengthThatNeedsACallbackTheEnvironmentLacksIsUnsupportedAndNamesTheUnit) {
  const char * units[] = {"cqw", "cqh", "cqi", "cqb", "cqmin", "cqmax"};
  for (const char * unit : units) {
    Context ctx(R());
    Block cb(R(), std::string("width: 1") + unit);
    ASSERT_TRUE(cb.rejected.empty()) << unit;
    Style s;
    s.compute(ctx, &cb);
    EXPECT_EQ(s.status, GMARK_CSS_E_UNSUPPORTED) << unit;
    EXPECT_STREQ(s.result.name, unit);
    EXPECT_EQ(s.s, nullptr);
  }
}

TEST(CssCompute, ContainerLengthsComeFromTheCallbackAndFallBackToTheSmallViewportWhereThereIsNoContainer) {
  struct Containers { bool have = true; } cont;
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.small_viewport.width = 200;
  env.small_viewport.height = 100;
  env.user = &cont;
  env.container_size = [](void * u, GMARK_CSS_Element_Handle, GMARK_CSS_Container_Axis axis, double * px, bool * found) {
    if (!static_cast<Containers *>(u)->have) {
      return GMARK_CSS_OK;
    }
    switch (axis) {
    case GMARK_CSS_CONTAINER_WIDTH: *px = 500; break;
    default: *px = 300; break;
    }
    *found = true;
    return GMARK_CSS_OK;
  };
  run_cases({
    {"", "width: 10cqw", "width", "50px"},
    {"", "width: 10cqh", "width", "30px"},
    {"", "width: 10cqi", "width", "50px"},
    {"", "width: 10cqb", "width", "30px"},
    {"", "width: 10cqmin", "width", "30px"},
    {"", "width: 10cqmax", "width", "50px"},
    /* the inline and block axes are the element's own: the callback is asked the physical axis they are */
    {"", "writing-mode: vertical-rl; width: 10cqi", "width", "30px"},
    {"", "writing-mode: sideways-lr; width: 10cqb", "width", "50px"},
    {"", "writing-mode: vertical-lr; width: 10cqmin", "width", "30px"},
  }, &env);
  cont.have = false;
  run_cases({
    {"", "width: 10cqw", "width", "20px"},
    {"", "width: 10cqh", "width", "10px"},
  }, &env);
}

/* ---- the algorithms ------------------------------------------------------------------------------------------------ */

TEST(CssCompute, FontSizeKeywordsLargerSmallerAndPercentagesFollowTheTable) {
  run_cases({
    {"", "font-size: medium", "font-size", "16px"},
    {"", "font-size: xx-small", "font-size", "9px"},
    {"", "font-size: x-small", "font-size", "10px"},
    {"", "font-size: small", "font-size", "13px"},
    {"", "font-size: large", "font-size", "18px"},
    {"", "font-size: x-large", "font-size", "24px"},
    {"", "font-size: xx-large", "font-size", "32px"},
    {"", "font-size: xxx-large", "font-size", "48px"},
    {"font-size: 20px", "font-size: larger", "font-size", "24px"},
    {"font-size: 24px", "font-size: smaller", "font-size", "20px"},
    {"font-size: 20px", "font-size: 50%", "font-size", "10px"},
    {"font-size: 20px", "font-size: calc(50% + 2px)", "font-size", "12px"},
    {"font-size: 20px", "font-size: 2em", "font-size", "40px"},
    {"font-size: 20px", "font-size: inherit", "font-size", "20px"},
    {"font-size: 20px", "", "font-size", "20px"},
  });
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.default_font_size = 20;
  EXPECT_EQ(computed("", "font-size: medium", "font-size", &env), "20px") << "medium is the environment's default size";
  EXPECT_EQ(computed("", "font-size: large", "font-size", &env), "24px");
  EXPECT_EQ(computed("", "", "font-size", &env), "20px") << "the initial value of font-size is medium";
}

/* The sizes Chromium 156 and Firefox 158 both give for each default font size set as the user's preference: a table of its own from 9 to 16 whole pixels, the factors of CSS Fonts 4
   (8/9 for `small`) outside it. */
TEST(CssCompute, TheAbsoluteSizeKeywordsAreTheBrowsersSizesAtEveryDefaultFontSize) {
  const char * words[] = {"xx-small", "x-small", "small", "medium", "large", "x-large", "xx-large", "xxx-large"};
  const struct { double medium; const char * sizes[8]; } rows[] = {
    {6, {"3.6px", "4.5px", "5.33333px", "6px", "7.2px", "9px", "12px", "18px"}},
    {8, {"4.8px", "6px", "7.11111px", "8px", "9.6px", "12px", "16px", "24px"}},
    {9, {"9px", "9px", "9px", "9px", "11px", "14px", "18px", "27px"}},
    {10, {"9px", "9px", "9px", "10px", "12px", "15px", "20px", "30px"}},
    {11, {"9px", "9px", "10px", "11px", "13px", "17px", "22px", "33px"}},
    {12, {"9px", "9px", "10px", "12px", "14px", "18px", "24px", "36px"}},
    {13, {"9px", "10px", "12px", "13px", "16px", "20px", "26px", "39px"}},
    {14, {"9px", "10px", "12px", "14px", "17px", "21px", "28px", "42px"}},
    {15, {"9px", "10px", "13px", "15px", "18px", "23px", "30px", "45px"}},
    {16, {"9px", "10px", "13px", "16px", "18px", "24px", "32px", "48px"}},
    {17, {"10.2px", "12.75px", "15.1111px", "17px", "20.4px", "25.5px", "34px", "51px"}},
    {20, {"12px", "15px", "17.7778px", "20px", "24px", "30px", "40px", "60px"}},
    {13.5, {"8.1px", "10.125px", "12px", "13.5px", "16.2px", "20.25px", "27px", "40.5px"}},
  };
  for (const auto & row : rows) {
    GMARK_CSS_Environment env = gmark_css_environment_default();
    env.default_font_size = row.medium;
    for (size_t i = 0; i < 8; i++) {
      EXPECT_EQ(computed("", std::string("font-size: ") + words[i], "font-size", &env), row.sizes[i]) << words[i] << " at " << row.medium;
    }
  }
}

/* The mode of the document is an argument of both entry points that take no style options: for the one element, and for every element of the chain. */
TEST(CssCompute, TheDocumentModeReachesComputeStyleAndEveryElementOfAComputeElementChain) {
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.default_font_size = 13;
  Context ctx(R(), &env);
  Block root_block(R(), "font-size: xxx-large"), child_block(R(), "width: 1em"), small_block(R(), "font-size: x-small");
  for (const bool quirks : {false, true}) {
    GMARK_CSS_Computed_Style * s = nullptr;
    ASSERT_EQ(gmark_css_compute_style(ctx.c, small_block.b, nullptr, nullptr, quirks, &s, nullptr), GMARK_CSS_OK);
    Style one;
    one.s = s;
    EXPECT_EQ(one.value("font-size"), quirks ? "9px" : "10px") << quirks;
    /* the element is 2, its parent 1, the root: the keyword is the root's, so the root's computation must be in the mode too */
    GMARK_CSS_Element_Interface t;
    std::memset(&t, 0, sizeof t);
    t.size = sizeof t;
    t.parent = [](void *, GMARK_CSS_Element_Handle e) { return reinterpret_cast<GMARK_CSS_Element_Handle>(reinterpret_cast<intptr_t>(e) - 1); };
    struct Blocks {
      const GMARK_CSS_Declaration_Block * root, * child;
    } blocks{root_block.b, child_block.b};
    GMARK_CSS_Declaration_Source src;
    src.user = &blocks;
    src.declarations = [](void * u, GMARK_CSS_Element_Handle e, const GMARK_CSS_Declaration_Block ** b) {
      const Blocks * bl = static_cast<const Blocks *>(u);
      *b = reinterpret_cast<intptr_t>(e) == 1 ? bl->root : bl->child;
      return GMARK_CSS_OK;
    };
    s = nullptr;
    ASSERT_EQ(gmark_css_compute_element(ctx.c, &t, &src, reinterpret_cast<GMARK_CSS_Element_Handle>(2), quirks, &s, nullptr), GMARK_CSS_OK);
    Style chain;
    chain.s = s;
    EXPECT_EQ(chain.value("width"), quirks ? "40px" : "39px") << quirks;
  }
}

TEST(CssCompute, FontWeightBolderAndLighterFollowTheTableOfFonts4) {
  struct Row { int inherited; int bolder; int lighter; };
  const Row table[] = {{50, 400, 50}, {99, 400, 99}, {100, 400, 100}, {349, 400, 100}, {350, 700, 100}, {549, 700, 100}, {550, 900, 400},
      {749, 900, 400}, {750, 900, 700}, {899, 900, 700}, {900, 900, 700}, {1000, 1000, 700}};
  for (const Row & r : table) {
    const std::string parent = "font-weight: " + std::to_string(r.inherited);
    EXPECT_EQ(computed(parent, "font-weight: bolder", "font-weight"), std::to_string(r.bolder)) << "bolder from " << r.inherited;
    EXPECT_EQ(computed(parent, "font-weight: lighter", "font-weight"), std::to_string(r.lighter)) << "lighter from " << r.inherited;
  }
  run_cases({
    {"", "font-weight: normal", "font-weight", "400"},
    {"", "font-weight: bold", "font-weight", "700"},
    {"", "font-weight: 650", "font-weight", "650"},
    {"font-weight: bold", "", "font-weight", "700"},
    {"", "", "font-weight", "400"},
  });
}

TEST(CssCompute, FontWidthKeywordsArePercentagesAndFontStyleObliqueHasItsAngleInDegrees) {
  run_cases({
    {"", "font-width: ultra-condensed", "font-width", "50%"},
    {"", "font-width: extra-condensed", "font-width", "62.5%"},
    {"", "font-width: condensed", "font-width", "75%"},
    {"", "font-width: semi-condensed", "font-width", "87.5%"},
    {"", "font-width: normal", "font-width", "100%"},
    {"", "font-width: semi-expanded", "font-width", "112.5%"},
    {"", "font-width: expanded", "font-width", "125%"},
    {"", "font-width: extra-expanded", "font-width", "150%"},
    {"", "font-width: ultra-expanded", "font-width", "200%"},
    {"", "font-width: 130%", "font-width", "130%"},
    {"", "font-style: oblique", "font-style", "oblique"},
    {"", "font-style: oblique 20deg", "font-style", "oblique 20deg"},
    {"", "font-style: oblique 0.25turn", "font-style", "oblique 90deg"},
    {"", "font-style: italic", "font-style", "italic"},
    {"", "font-style: normal", "font-style", "normal"},
  });
}

TEST(CssCompute, LineHeightKeepsAKeywordAndANumberAndMakesALengthOfAPercentage) {
  run_cases({
    {"", "line-height: normal", "line-height", "normal"},
    {"", "line-height: 1.5", "line-height", "1.5"},
    {"", "line-height: 24px", "line-height", "24px"},
    {"font-size: 10px", "line-height: 2em", "line-height", "20px"},
    {"font-size: 10px", "line-height: 150%", "line-height", "15px"},
    {"font-size: 10px", "font-size: 20px; line-height: 150%", "line-height", "30px"},
    {"font-size: 10px; line-height: 1.4", "", "line-height", "1.4"},
    {"font-size: 10px; line-height: 150%", "font-size: 40px", "line-height", "15px"},                   // inherited as a length
  });
}

TEST(CssCompute, BorderWidthsAreKeywordsOrLengthsSnappedToDevicePixelsWhateverTheStyle) {
  run_cases({
    {"", "border-top-style: solid; border-top-width: thin", "border-top-width", "1px"},
    {"", "border-top-style: solid; border-top-width: medium", "border-top-width", "3px"},
    {"", "border-top-style: solid; border-top-width: thick", "border-top-width", "5px"},
    {"", "border-top-style: dashed; border-top-width: 2.7px", "border-top-width", "2px"},
    {"", "border-top-style: dashed; border-top-width: 0.4px", "border-top-width", "1px"},
    {"", "border-top-style: dashed; border-top-width: 0", "border-top-width", "0px"},
    {"", "border-top-style: hidden; border-top-width: 5px", "border-top-width", "5px"},           // Backgrounds 3: the computed value is the snapped length; the used one is 0
    {"", "border-top-style: none; border-top-width: thick", "border-top-width", "5px"},
    {"", "border-left-width: 5px", "border-left-width", "5px"},                                    // the initial style is none
    {"", "outline-style: solid; outline-width: 4px", "outline-width", "4px"},
    {"", "outline-width: 4px", "outline-width", "4px"},                                            // UI 4: "absolute length, snapped as a border width": the initial style (none) does not make it 0
    {"", "border-style: solid; border-block-start-width: 6px", "border-top-width", "6px"},
    {"", "border-top-style: solid; border-top-width: 1em", "border-top-width", "16px"},
  });
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.device_pixel_ratio = 2.0;
  run_cases({
    {"", "border-top-style: solid; border-top-width: 1.7px", "border-top-width", "1.5px"},     // 3.4 device px -> 3 -> 1.5px
    {"", "border-top-style: solid; border-top-width: 0.2px", "border-top-width", "0.5px"},     // less than a device pixel is one
    {"", "border-top-style: solid; border-top-width: 3px", "border-top-width", "3px"},
  }, &env);
}

/* CSS Gaps 1: "Computed value: list of absolute lengths, snapped as a border width". Multicol 2 removed the zero a rule of style none or hidden had (its Changes appendix, csswg-drafts issue 11494);
   Chromium 156 and Firefox 158 keep the length too. The widths inside repeat() are the same widths. */
TEST(CssCompute, RuleWidthsKeepTheirLengthWhateverTheStyleAndSnapInsideRepeat) {
  run_cases({
    {"", "column-rule-width: 10px", "column-rule-width", "10px"},                                  // the initial style is none
    {"", "column-rule-style: hidden; column-rule-width: 10px", "column-rule-width", "10px"},
    {"", "row-rule-style: none; row-rule-width: thick, 4px", "row-rule-width", "5px, 4px"},
    {"column-rule-width: 7px", "column-rule-width: inherit", "column-rule-width", "7px"},
    {"", "font-size: 20px; column-rule-width: repeat(2, thick, 1em, 0.4px, 2.7px)", "column-rule-width", "repeat(2, 5px, 20px, 1px, 2px)"},
    {"", "font-size: 20px; row-rule-width: thin, repeat(auto, medium, 2em), 1.5px", "row-rule-width", "1px, repeat(auto, 3px, 40px), 1px"},
    {"color: lime", "column-rule-color: repeat(2, red, #00f), black", "column-rule-color", "repeat(2, rgb(255, 0, 0), rgb(0, 0, 255)), rgb(0, 0, 0)"},
    {"", "font-size: 20px; column-rule-inset-cap-start: 0.5em", "column-rule-inset-cap-start", "10px"},
  });
}

TEST(CssCompute, DisplayIsBlockifiedUnderFloatPositionTheRootAndAFlexOrGridParent) {
  run_cases({
    {"", "display: inline", "display", "inline"},
    {"display: block", "display: inline", "display", "inline"},
    {"display: block", "display: inline-block", "display", "inline-block"},
    {"display: block", "display: inline; float: left", "display", "block"},
    // Display 3, 2.7: "For legacy reasons, if an inline block box (inline flow-root) is blockified, it becomes a block box (losing its flow-root nature)."
    {"display: block", "display: inline-block; float: right", "display", "block"},
    {"display: block", "display: inline-block; position: absolute", "display", "block"},
    {"display: block", "display: inline flow-root; position: fixed", "display", "block"},
    {"display: block", "display: flow-root; float: left", "display", "flow-root"},
    {"display: block", "display: inline-flex; position: absolute", "display", "flex"},
    {"display: block", "display: inline-table; position: fixed", "display", "table"},
    {"display: block", "display: inline-grid; float: left", "display", "grid"},
    {"display: block", "display: inline; position: relative", "display", "inline"},
    {"display: flex", "display: inline", "display", "block"},
    {"display: inline-flex", "display: inline-block", "display", "block"},
    // "sets the box's computed outer display type to block": the inner type stays, and `math` is one
    {"display: block", "display: inline math; float: left", "display", "block math"},
    {"display: block", "display: inline math; position: absolute", "display", "block math"},
    // `math` is `inline math` (web-platform-tests and Chromium; no element is known here, so the inner type stays)
    {"display: block", "display: inline math", "display", "math"},
    {"display: block", "display: math", "display", "math"},
    {"display: block", "display: block math", "display", "block math"},
    {"display: block", "display: math; float: left", "display", "block math"},
    // "If a layout-internal box is blockified, its inner display type converts to flow so that it becomes a block container."
    {"display: block", "display: table-cell; float: left", "display", "block"},
    {"display: block", "display: table-row; position: absolute", "display", "block"},
    {"display: flex", "display: table-caption", "display", "block"},
    {"display: block", "display: ruby-text; float: right", "display", "block"},
    {"display: block", "display: table-cell", "display", "table-cell"},
    // CSS Positioned Layout 3: "A position value of absolute or fixed blockifies the box, causes float to compute to none, ..."
    {"", "position: absolute; float: left", "float", "none"},
    {"", "position: fixed; float: right", "float", "none"},
    {"", "position: relative; float: right", "float", "right"},
    {"", "position: sticky; float: left", "float", "left"},
    {"", "float: left; position: absolute", "float", "none"},
    {"", "position: absolute; float: inline-start", "float", "none"},
    {"", "position: absolute; float: left; wrap-flow: both", "wrap-flow", "both"},
    {"", "float: left", "wrap-flow", "auto"},
    {"display: grid", "display: inline", "display", "block"},
    {"display: block", "display: none; float: left", "display", "none"},
    {"display: block", "display: contents; float: left", "display", "contents"},
    {"display: block", "display: inline list-item; float: left", "display", "list-item"},
    {"display: block", "display: inline flow; float: left", "display", "block"},
    {"display: block", "display: block ruby", "display", "block ruby"},
    {"display: block", "display: ruby", "display", "ruby"},
    {"display: block", "display: run-in", "display", "run-in"},
  });
  EXPECT_EQ(root_computed("display: inline", "display"), "block") << "the root element is blockified";
  EXPECT_EQ(root_computed("display: inline-flex", "display"), "flex");
  EXPECT_EQ(root_computed("", "display"), "block") << "the initial display of the root: inline, blockified";
}

/// The computed value of a property of the last of a chain of elements, each the child of the one before (the first is a root).
std::string of_chain(const std::vector<std::string> & chain, const std::string & property = "display") {
  Context ctx(R());
  std::vector<std::unique_ptr<Block>> blocks;
  std::vector<std::unique_ptr<Style>> styles;
  for (size_t i = 0; i < chain.size(); i++) {
    blocks.push_back(std::make_unique<Block>(R(), chain[i]));
    styles.push_back(std::make_unique<Style>());
    styles[i]->compute(ctx, blocks[i].get(), i ? styles[i - 1].get() : nullptr);
    if (styles[i]->status != GMARK_CSS_OK) {
      return std::string("<") + gmark_css_status_string(styles[i]->status) + ">";
    }
  }
  return styles.back()->value(property);
}

/// The computed `display` and the static one (gmark_css_computed_static_display()) of the last of a chain of elements, as "computed / static".
std::string displays_of_chain(const std::vector<std::string> & chain) {
  Context ctx(R());
  std::vector<std::unique_ptr<Block>> blocks;
  std::vector<std::unique_ptr<Style>> styles;
  for (size_t i = 0; i < chain.size(); i++) {
    blocks.push_back(std::make_unique<Block>(R(), chain[i]));
    styles.push_back(std::make_unique<Style>());
    styles[i]->compute(ctx, blocks[i].get(), i ? styles[i - 1].get() : nullptr);
    if (styles[i]->status != GMARK_CSS_OK) {
      return std::string("<") + gmark_css_status_string(styles[i]->status) + ">";
    }
  }
  const GMARK_CSS_Value * v = gmark_css_computed_static_display(styles.back()->s);
  char * out = nullptr;
  size_t n = 0;
  if (!v || gmark_css_serialize_value_buffer(v, nullptr, &out, &n) != GMARK_CSS_OK) {
    return "<none>";
  }
  const std::string text(out, n);
  gmark_css_serialize_buffer_free(nullptr, out);
  return styles.back()->value("display") + " / " + text;
}

// Positioned Layout 3, "Calculating the Static Position": "assumes that both float and clear (as well as position) have their initial values, and can consequently require assuming a
// different hypothetical value for display as well". Every other transformation of the box type is kept.
TEST(CssCompute, TheStaticDisplayIsTheDisplayWithoutFloatOrPosition) {
  const struct {
    const char * child;
    const char * result;
  } rows[] = {
    {"display: inline; position: absolute", "block / inline"},
    {"display: inline; position: fixed", "block / inline"},
    {"display: inline; float: left", "block / inline"},
    {"display: inline; float: right; position: absolute", "block / inline"},
    {"display: inline-block; position: absolute", "block / inline-block"},
    {"display: inline flow-root; float: left", "block / inline-block"},
    {"display: inline-flex; position: absolute", "flex / inline-flex"},
    {"display: inline-grid; float: left", "grid / inline-grid"},
    {"display: inline-table; position: fixed", "table / inline-table"},
    {"display: run-in; position: absolute", "block / run-in"},
    {"display: table-cell; float: left", "block / table-cell"},
    {"display: table-row; position: absolute", "block / table-row"},
    {"display: ruby-text; position: absolute", "block / ruby-text"},
    {"display: -webkit-inline-box; position: absolute", "-webkit-box / -webkit-inline-box"},
    {"display: inline math; position: absolute", "block math / math"},
    {"display: inline list-item; float: left", "list-item / inline flow list-item"},
    // the two are one
    {"display: block; position: absolute", "block / block"},
    {"display: inline", "inline / inline"},
    {"display: inline; position: relative", "inline / inline"},
    {"display: inline-block; position: sticky", "inline-block / inline-block"},
    {"display: none; position: absolute", "none / none"},
    {"display: contents; position: absolute", "contents / contents"},
    {"", "inline / inline"},
    {"position: absolute", "block / inline"},
    // an `inherit` is of the parent's computed value
    {"display: inherit; position: absolute", "block / block"},
    {"--d: inline; display: var(--d); position: absolute", "block / inline"},
  };
  for (const auto & r : rows) {
    EXPECT_EQ(displays_of_chain({"display: block", r.child}), r.result) << r.child;
    // the static display is what the same declarations compute to without the float and the position
    const std::string specified(r.child);
    const std::string plain = specified + "; float: none; position: static";
    const std::string result(r.result);
    EXPECT_EQ(of_chain({"display: block", plain}), result.substr(result.find(" / ") + 3)) << plain;
  }
  // every other blockification stays: a flex or grid item (an absolutely positioned child of one is taken as its sole item), and the root
  for (const char * container : {"display: flex", "display: inline-grid", "display: grid-lanes"}) {
    EXPECT_EQ(displays_of_chain({container, "display: inline; position: absolute"}), "block / block") << container;
    EXPECT_EQ(displays_of_chain({container, "display: inline-flex; float: left"}), "flex / flex") << container;
  }
  EXPECT_EQ(displays_of_chain({"display: flex", "display: contents", "display: inline; position: absolute"}), "block / block");
  EXPECT_EQ(displays_of_chain({"display: inline; position: absolute"}), "block / block") << "the root element";
  // and inlinification stays: an in-flow box of a ruby box or a run-in
  EXPECT_EQ(displays_of_chain({"display: block", "display: ruby", "display: block; position: absolute"}), "block / inline-block");
  EXPECT_EQ(displays_of_chain({"display: block", "display: run-in", "display: table; float: left"}), "table / inline-table");
  // a box of another writing mode is turned in both
  EXPECT_EQ(displays_of_chain({"display: block", "writing-mode: vertical-rl; display: inline; position: absolute"}), "flow-root / inline-block");
  // a math parent: no float, and no hypothetical value of its own
  EXPECT_EQ(displays_of_chain({"display: block", "display: block math", "display: inline; float: left"}), "inline / inline");
  // the second computation leaves nothing behind for the children: a positioned inline is a block to them
  EXPECT_EQ(displays_of_chain({"display: block", "display: run-in; float: left", "display: block"}), "block / block") << "a floated run-in is a block, and holds blocks";
  // two styles that differ only in it are not equal
  const auto hash = [](const char * declared) {
    Context ctx(R());
    Block pb(R(), "display: block"), cb(R(), declared);
    Style parent, child;
    parent.compute(ctx, &pb);
    child.compute(ctx, &cb, &parent);
    std::vector<unsigned char> h(GMARK_CSS_COMPUTED_HASH_LENGTH);
    EXPECT_EQ(gmark_css_computed_hash(child.s, h.data()), GMARK_CSS_OK);
    return h;
  };
  EXPECT_NE(hash("display: inline; position: absolute"), hash("display: block; position: absolute"));
  EXPECT_EQ(gmark_css_computed_static_display(nullptr), nullptr);
}

// Writing Modes 4, 3.2: "If a box has a different writing-mode value than its parent box (i.e. nearest ancestor without display: contents)": an in-flow `inline` computes to
// `inline-block`, and "if its specified inner display type is flow, then its computed inner display type becomes flow-root". Chromium 156 and Firefox 158 do only the first.
TEST(CssCompute, ABoxWhoseWritingModeIsNotItsParentBoxsHasAFlowRootForItsFlow) {
  const std::string turn = "writing-mode: vertical-rl; display: ";
  const struct {
    const char * specified;
    const char * computed;
  } rows[] = {
    {"inline", "inline-block"}, {"block", "flow-root"}, {"flow", "flow-root"}, {"list-item", "block flow-root list-item"}, {"inline list-item", "inline flow-root list-item"},
    {"run-in", "run-in flow-root"}, {"inline flow", "inline-block"}, {"inline-block", "inline-block"}, {"flow-root", "flow-root"}, {"flex", "flex"},
    {"inline-grid", "inline-grid"}, {"table", "table"}, {"inline-table", "inline-table"}, {"ruby", "ruby"}, {"block ruby", "block ruby"}, {"table-cell", "table-cell"},
    {"table-caption", "table-caption"}, {"table-row", "table-row"}, {"ruby-text", "ruby-text"}, {"none", "none"}, {"contents", "contents"},
    // blockification first: the inner type asked about is the specified one
    {"inline; float: left", "flow-root"}, {"inline-block; float: left", "block"}, {"block; position: absolute", "flow-root"},
    {"ruby-text; position: absolute", "flow-root"}, {"table-cell; position: absolute", "block"}, {"table-row; float: left", "block"},
  };
  for (const auto & r : rows) {
    EXPECT_EQ(of_chain({"display: block", turn + r.specified}), r.computed) << r.specified;
  }
  // every pair of different values, and no pair of equal ones
  const char * const modes[] = {"horizontal-tb", "vertical-rl", "vertical-lr", "sideways-rl", "sideways-lr"};
  for (const char * above : modes) {
    for (const char * below : modes) {
      EXPECT_EQ(of_chain({std::string("writing-mode: ") + above, std::string("writing-mode: ") + below}), std::string(above) == below ? "inline" : "inline-block")
          << above << " over " << below;
    }
  }
  EXPECT_EQ(of_chain({"writing-mode: vertical-rl", ""}), "inline") << "an inherited writing mode is the same one";
  EXPECT_EQ(of_chain({"writing-mode: vertical-rl", "writing-mode: initial; display: block"}), "flow-root");
  EXPECT_EQ(of_chain({"writing-mode: vertical-rl; display: block"}), "block") << "the root element has no parent box";
  EXPECT_EQ(of_chain({"display: block", "display: flow; position: absolute"}), "block") << "flow alone is a block's";
  EXPECT_EQ(of_chain({"display: block", "display: flow"}), "block");
  EXPECT_EQ(of_chain({"writing-mode: vertical-rl; display: inline"}), "block");
  EXPECT_EQ(of_chain({"writing-mode: vertical-rl; display: contents"}), "block");
}

// CSS Ruby 1, "ruby-position", `inter-character`: "This forces the computed value of 'writing-mode' of the ruby annotation children of this ruby annotation container to be
// vertical-rl", and in a vertical ruby container the value is `over`. Chromium 156 and Firefox 158 do not take the value.
TEST(CssCompute, AnInterCharacterAnnotationIsVerticalRl) {
  const std::string root = "display: block", ruby = "display: ruby; ruby-position: inter-character", rt = "display: ruby-text", rtc = "display: ruby-text-container";
  const auto mode = [](const std::vector<std::string> & chain) { return of_chain(chain, "writing-mode"); };
  // the annotation, what inherits from it, and the boxes in it
  EXPECT_EQ(mode({root, ruby, rt}), "vertical-rl");
  EXPECT_EQ(mode({root, ruby, rt, "padding-left: 1px"}), "vertical-rl");
  EXPECT_EQ(of_chain({root, ruby, rt}), "ruby-text");
  EXPECT_EQ(of_chain({root, ruby, rt, "display: inline"}), "inline") << "the writing mode of the annotation box is not a change";
  EXPECT_EQ(of_chain({root, ruby, rt, "writing-mode: horizontal-tb"}), "inline-block");
  EXPECT_EQ(of_chain({root, ruby, rt, "display: block"}), "inline-block") << "inlinified, and in no other writing mode";
  EXPECT_EQ(of_chain({root, ruby, rt, "margin-inline-start: 3px"}, "margin-top"), "3px") << "what the annotation holds is in its flow";
  EXPECT_EQ(of_chain({root, ruby, rt + "; margin-inline-start: 3px"}, "margin-top"), "3px") << "a logical property of the annotation is mapped by vertical-rl";
  EXPECT_EQ(of_chain({root, ruby, rt + "; margin-block-start: 4px"}, "margin-right"), "4px");
  EXPECT_EQ(of_chain({root, ruby, rt + "; margin-inline-start: 3px"}, "margin-left"), "0px");
  // a computed value that is forced: no declaration changes it
  for (const char * declared : {"writing-mode: horizontal-tb", "writing-mode: vertical-lr", "writing-mode: initial", "writing-mode: inherit", "writing-mode: unset",
           "writing-mode: var(--none, sideways-lr)", "writing-mode: horizontal-tb !important", "all: initial; display: ruby-text", "ruby-position: over"}) {
    EXPECT_EQ(mode({root, ruby, rt + "; " + declared}), "vertical-rl") << declared;
  }
  // the `display` that makes it an annotation, however it was come by
  EXPECT_EQ(mode({root, ruby, "--d: ruby-text; display: var(--d)"}), "vertical-rl");
  EXPECT_EQ(mode({root, ruby, rtc, rt}), "vertical-rl");
  EXPECT_EQ(mode({root, ruby + "; display: ruby-text", "display: inherit"}), "vertical-rl") << "a ruby-text in a ruby-text is in an anonymous ruby of its own";
  EXPECT_EQ(mode({root, ruby, rt + "; position: relative"}), "vertical-rl");
  // blockified, it is no annotation box
  EXPECT_EQ(mode({root, ruby, rt + "; float: left"}), "horizontal-tb");
  EXPECT_EQ(mode({root, ruby, rt + "; position: absolute"}), "horizontal-tb");
  EXPECT_EQ(mode({root, ruby, rt + "; position: fixed"}), "horizontal-tb");
  EXPECT_EQ(of_chain({root, ruby, rt + "; float: left"}), "block");
  EXPECT_EQ(mode({ruby + "; display: ruby-text"}), "horizontal-tb") << "the root element";
  EXPECT_EQ(mode({root, "display: flex; ruby-position: inter-character", rt}), "horizontal-tb");
  // nothing else in the ruby is
  for (const char * other : {"display: inline", "display: ruby-base", "display: ruby-base-container", "display: ruby-text-container", "display: ruby", "display: none",
           "display: contents"}) {
    EXPECT_EQ(mode({root, ruby, other}), "horizontal-tb") << other;
  }
  EXPECT_EQ(mode({root, ruby, rtc, "display: inline"}), "horizontal-tb") << "an anonymous annotation's element inherits from the container";
  // `ruby-position` is the annotation container's: of the element that is one, and otherwise of the box the anonymous one is in
  EXPECT_EQ(mode({root, "display: ruby", rt + "; ruby-position: inter-character"}), "horizontal-tb");
  EXPECT_EQ(mode({root, "display: ruby", rtc + "; ruby-position: inter-character", rt}), "vertical-rl");
  EXPECT_EQ(mode({root, ruby, rtc + "; ruby-position: over", rt}), "horizontal-tb");
  EXPECT_EQ(mode({root, "display: ruby; ruby-position: alternate", rt}), "horizontal-tb");
  EXPECT_EQ(mode({root, "display: ruby; ruby-position: under", rt}), "horizontal-tb");
  EXPECT_EQ(mode({"ruby-position: inter-character", "display: ruby", rt}), "vertical-rl") << "inherited";
  EXPECT_EQ(mode({root, "display: block; ruby-position: inter-character", rt}), "vertical-rl") << "an annotation with no ruby container element";
  EXPECT_EQ(mode({root, ruby, "display: inline", rt}), "vertical-rl") << "in an inline box in the ruby";
  // `display: contents` has no box, so its `ruby-position` is not the anonymous container's
  EXPECT_EQ(mode({root, ruby, "display: contents", rt}), "vertical-rl");
  EXPECT_EQ(mode({root, ruby, "display: contents; ruby-position: over", "display: contents", rt}), "vertical-rl");
  EXPECT_EQ(mode({root, "display: ruby", "display: contents; ruby-position: inter-character", rt}), "horizontal-tb");
  // "If the writing mode of the enclosing ruby container is vertical": every mode but horizontal-tb, and the ruby container's, not the annotation container's
  for (const char * vertical : {"vertical-rl", "vertical-lr", "sideways-rl", "sideways-lr"}) {
    const std::string turned = std::string("; writing-mode: ") + vertical;
    EXPECT_EQ(mode({root, ruby + turned, rt}), vertical) << vertical;
    EXPECT_EQ(mode({root, ruby + turned, rtc + "; writing-mode: horizontal-tb", rt}), "horizontal-tb") << vertical;
    EXPECT_EQ(mode({root, ruby, rtc + turned, rt}), "vertical-rl") << vertical;
    EXPECT_EQ(mode({root, ruby + turned, "display: contents; writing-mode: horizontal-tb", rt}), "horizontal-tb") << "inherited from the contents element, not forced";
    EXPECT_EQ(mode({root, ruby, "display: contents" + turned, rt}), "vertical-rl") << vertical;
  }
  // a ruby inside an inter-character annotation is in a vertical line, where the value is `over`
  EXPECT_EQ(mode({root, ruby, rt, rt + "; writing-mode: horizontal-tb"}), "horizontal-tb");
  EXPECT_EQ(mode({root, ruby, rt, "display: ruby", rt + "; writing-mode: sideways-rl"}), "sideways-rl");
}

// The writing mode is forced before a logical property is mapped by it.
TEST(CssCompute, AnInterCharacterAnnotationsFlowIsTheForcedOne) {
  Context ctx(R());
  Block parent(R(), "display: ruby; ruby-position: inter-character"),
      child(R(), "display: ruby-text; --a: margin-top; margin-inline-start: 5px; padding-inline-start: if(style(--a: margin-top): 6px; else: 1px)");
  Style p, c;
  p.compute(ctx, &parent);
  c.compute(ctx, &child, &p);
  ASSERT_EQ(c.status, GMARK_CSS_OK) << c.result.name << ": " << (c.result.detail ? c.result.detail : "");
  EXPECT_EQ(c.value("writing-mode"), "vertical-rl");
  EXPECT_EQ(c.value("margin-top"), "5px");
  EXPECT_EQ(c.value("padding-top"), "6px");
  EXPECT_EQ(gmark_css_computed_flow(c.s).writing_mode, GMARK_CSS_WRITING_MODE_VERTICAL_RL);
}

TEST(CssCompute, TheParentBoxOfAWritingModeIsTheNearestAncestorWithOne) {
  // `display: contents` has no box: its writing mode is inherited by what it holds and is not what that is compared with
  EXPECT_EQ(of_chain({"", "display: contents; writing-mode: vertical-rl", "display: inline"}), "inline-block");
  EXPECT_EQ(of_chain({"", "display: contents; writing-mode: vertical-rl", "writing-mode: horizontal-tb"}), "inline");
  EXPECT_EQ(of_chain({"writing-mode: vertical-rl", "display: contents; writing-mode: horizontal-tb", ""}), "inline-block");
  EXPECT_EQ(of_chain({"writing-mode: vertical-rl", "display: contents; writing-mode: horizontal-tb", "writing-mode: vertical-rl"}), "inline");
  EXPECT_EQ(of_chain({"", "display: contents; writing-mode: vertical-lr", "display: contents; writing-mode: vertical-rl", "display: block"}), "flow-root") << "through any number";
  EXPECT_EQ(of_chain({"writing-mode: sideways-lr", "display: contents; writing-mode: vertical-rl", "display: contents; writing-mode: horizontal-tb", "writing-mode: sideways-lr"}), "inline");
  // a positioned or floated `contents` element has no box either
  EXPECT_EQ(of_chain({"", "display: contents; position: absolute; writing-mode: vertical-rl", ""}), "inline-block");
  // a box between them is the parent box, whatever its own is compared with
  EXPECT_EQ(of_chain({"", "writing-mode: vertical-rl", ""}), "inline");
  EXPECT_EQ(of_chain({"", "writing-mode: vertical-rl", "writing-mode: horizontal-tb"}), "inline-block");
  // a root that was `contents` computes to `block`, and is the parent box
  EXPECT_EQ(of_chain({"display: contents; writing-mode: vertical-rl", ""}), "inline");
  // what the changed box does to what it holds: an inline box that an inlinification makes a `flow-root` passes none on
  EXPECT_EQ(of_chain({"", "display: ruby", "display: inline", "display: block"}), "inline-block") << "an inlinified inline box inlinifies its children";
  EXPECT_EQ(of_chain({"", "display: ruby", "writing-mode: vertical-rl", "display: block"}), "block") << "a flow-root box does not";
  // a declared `inherit` is adjusted as any other value, and the initial value of `display` is computed in the same place
  EXPECT_EQ(of_chain({"", "display: block", "writing-mode: vertical-rl; display: inherit"}), "flow-root");
  EXPECT_EQ(of_chain({"", "writing-mode: vertical-rl; display: initial"}), "inline-block");
  Context ctx(R());
  Block parent(R(), ""), turned(R(), "writing-mode: vertical-rl"), declared(R(), "writing-mode: vertical-rl; display: block");
  Style p, a, b;
  p.compute(ctx, &parent);
  a.compute(ctx, &turned, &p);
  b.compute(ctx, &declared, &p);
  EXPECT_TRUE(gmark_css_computed_is_initial(a.s, find(R(), "display"))) << "inline-block is the initial value here";
  EXPECT_FALSE(gmark_css_computed_is_initial(b.s, find(R(), "display")));
}

// Color 4, 4.4 and 15.5: "The currentcolor keyword computes to itself. In the color property, the used value of currentcolor is the resolved inherited value." The computed value of `color` keeps the
// keyword (and a child that inherits it inherits the keyword); the used value of it is the parent's used value, the initial color at the root (gmark_css_computed_used_color()).
TEST(CssCompute, ColorCurrentcolorComputesToItselfAndItsUsedValueIsTheInheritedOne) {
  EXPECT_EQ(color_of_chain({"color: red", "color: currentcolor"}), "currentcolor | rgb(255, 0, 0)");
  EXPECT_EQ(color_of_chain({"color: currentcolor"}), "currentcolor | canvastext") << "at the root the inherited value is the initial one";
  EXPECT_EQ(color_of_chain({"color: lime", "color: currentcolor", "color: inherit"}), "currentcolor | rgb(0, 255, 0)") << "inherited as the keyword, used as the color above it";
  EXPECT_EQ(color_of_chain({"color: lime", "color: currentcolor", "color: currentcolor", "color: currentcolor"}), "currentcolor | rgb(0, 255, 0)") << "any depth";
  EXPECT_EQ(color_of_chain({"color: lime", "color: currentcolor", "color: blue"}), "rgb(0, 0, 255) | rgb(0, 0, 255)") << "a color of its own is both";
  EXPECT_EQ(color_of_chain({"color: lime", "color: currentcolor", "color: red", "color: currentcolor"}), "currentcolor | rgb(255, 0, 0)");
  EXPECT_EQ(color_of_chain({"color: lime", "color: light-dark(currentcolor, red)"}), "currentcolor | rgb(0, 255, 0)") << "light-dark() picks the branch, which is the keyword";
  EXPECT_EQ(color_of_chain({"color: lime", "color: currentcolor", "color: unset"}), "currentcolor | rgb(0, 255, 0)") << "`color` is inherited";
  EXPECT_EQ(color_of_chain({"color: lime", "color: currentcolor", "color: initial"}), "canvastext | canvastext");
  // a `currentcolor` inside a mix of `color` is "the resolved inherited value": the parent's used color, whatever the parent's computed value is
  EXPECT_EQ(color_of_chain({"color: rgb(0 128 0)", "color: currentcolor", "color: color-mix(in srgb, currentcolor, blue)"}),
      color_of_chain({"color: rgb(0 128 0)", "color: color-mix(in srgb, rgb(0 128 0), blue)"})) << "through a parent whose own is the keyword";
  EXPECT_EQ(color_of_chain({"color: rgb(0 128 0)", "color: currentcolor", "color: currentcolor", "color: rgb(from currentcolor r g b / 0.5)"}),
      color_of_chain({"color: rgb(0 128 0)", "color: rgb(from rgb(0 128 0) r g b / 0.5)"}));
  EXPECT_EQ(color_of_chain({"color: rgb(0 128 0)", "color: currentcolor", "color: color-mix(in srgb, currentcolor, blue)"}).rfind("color(srgb 0 0.25098", 0), 0u);
}

TEST(CssCompute, OpacityIsANumberClampedToZeroToOne) {
  run_cases({
    {"", "opacity: 50%", "opacity", "0.5"},
    {"", "opacity: 2", "opacity", "1"},
    {"", "opacity: -1", "opacity", "0"},
    {"", "opacity: 0.25", "opacity", "0.25"},
    {"", "fill-opacity: 40%", "fill-opacity", "0.4"},
    {"", "stroke-opacity: 7", "stroke-opacity", "1"},
    {"", "flood-opacity: 25%", "flood-opacity", "0.25"},
    {"", "stop-opacity: 70%", "stop-opacity", "0.7"},
    {"", "", "stop-opacity", "1"},
    {"", "", "stop-color", "rgb(0, 0, 0)"},
    {"", "zoom: 150%", "zoom", "1.5"},
    {"", "zoom: 2", "zoom", "2"},
  });
}

TEST(CssCompute, MathDepthAutoAddAndAddFollowTheParentAndItsMathStyle) {
  run_cases({
    {"math-depth: 2", "math-depth: auto-add", "math-depth", "2"},
    {"math-depth: 2; math-style: compact", "math-depth: auto-add", "math-depth", "3"},
    {"math-depth: 2", "math-depth: add(3)", "math-depth", "5"},
    {"math-depth: 2", "math-depth: add(-5)", "math-depth", "-3"},
    {"math-depth: 2", "math-depth: 7", "math-depth", "7"},
    {"math-depth: 2", "", "math-depth", "2"},
    {"", "", "math-depth", "0"},
  });
}

TEST(CssCompute, TextAlignMatchParentTakesTheParentsValueAndMakesStartAndEndLeftAndRightByTheParentsDirection) {
  run_cases({
    {"text-align-all: center", "text-align-all: match-parent", "text-align-all", "center"},
    {"text-align-all: start", "text-align-all: match-parent", "text-align-all", "left"},
    {"text-align-all: end", "text-align-all: match-parent", "text-align-all", "right"},
    {"direction: rtl; text-align-all: start", "text-align-all: match-parent", "text-align-all", "right"},
    {"direction: rtl; text-align-all: end", "text-align-all: match-parent", "text-align-all", "left"},
    {"text-align-last: justify", "text-align-last: match-parent", "text-align-last", "justify"},
    {"", "text-align-last: end", "text-align-last", "end"},
  });
  EXPECT_EQ(root_computed("text-align-all: match-parent", "text-align-all"), "start") << "no parent: start";
}

TEST(CssCompute, VoiceBalanceIsANumberBetweenMinus100And100AndPitchNeedsATableTheEnvironmentLacks) {
  run_cases({
    {"", "voice-balance: left", "voice-balance", "-100"},
    {"", "voice-balance: right", "voice-balance", "100"},
    {"", "voice-balance: center", "voice-balance", "0"},
    {"", "voice-balance: 500", "voice-balance", "100"},
    {"", "voice-balance: -30", "voice-balance", "-30"},
    {"voice-balance: 10", "voice-balance: leftwards", "voice-balance", "-10"},
    {"voice-balance: 90", "voice-balance: rightwards", "voice-balance", "100"},
  });
}

TEST(CssCompute, ListsAndPairsAreFilledToTheirComputedShape) {
  run_cases({
    {"", "hyphenate-limit-chars: 5", "hyphenate-limit-chars", "5 auto auto"},
    {"", "hyphenate-limit-chars: 5 2", "hyphenate-limit-chars", "5 2 2"},
    {"", "hyphenate-limit-chars: auto 3 4", "hyphenate-limit-chars", "auto 3 4"},
    {"", "image-orientation: none", "image-orientation", "none"},
    {"", "border-spacing: 3px", "border-spacing", "3px 3px"},
    {"", "border-spacing: 3px 4px", "border-spacing", "3px 4px"},
    {"", "border-image-width: 10px", "border-image-width", "10px 10px 10px 10px"},
    {"", "border-image-width: 10px auto", "border-image-width", "10px auto 10px auto"},
    {"", "border-image-outset: 1 2 3", "border-image-outset", "1 2 3 2"},
    {"", "border-image-slice: 10 20% fill", "border-image-slice", "10 20% 10 20% fill"},
    {"", "border-image-repeat: stretch", "border-image-repeat", "stretch stretch"},
    {"", "background-repeat: repeat-x", "background-repeat", "repeat no-repeat"},
    {"", "background-repeat: repeat-y, space", "background-repeat", "no-repeat repeat, space space"},
    {"", "background-repeat: no-repeat round", "background-repeat", "no-repeat round"},
    {"", "background-size: 10px", "background-size", "10px auto"},
    {"", "background-size: cover, 5em 20%", "background-size", "cover, 80px 20%"},
    {"", "background-size: auto", "background-size", "auto auto"},
    {"", "translate: 10px", "translate", "10px 0px 0px"},
    {"", "translate: 1em 20%", "translate", "16px 20% 0px"},
    {"", "translate: none", "translate", "none"},
    {"", "scale: 2", "scale", "2 2 1"},
    {"", "scale: 50% 3", "scale", "0.5 3 1"},
    {"", "scale: 1 2 3", "scale", "1 2 3"},
    {"", "rotate: x 45deg", "rotate", "1 0 0 45deg"},
    {"", "rotate: 1 2 3 0.25turn", "rotate", "1 2 3 90deg"},
    {"", "rotate: none", "rotate", "none"},
    {"", "text-shadow: 1px 2px red", "text-shadow", "rgb(255, 0, 0) 1px 2px 0px 0px"},
    {"", "text-shadow: 1px 2px 3px, 4px 5px 6px 7px blue inset", "text-shadow", "currentcolor 1px 2px 3px 0px, rgb(0, 0, 255) 4px 5px 6px 7px inset"},
    {"", "text-shadow: none", "text-shadow", "none"},
    {"", "font-size-adjust: 0.5", "font-size-adjust", "ex-height 0.5"},
    {"", "font-size-adjust: cap-height 0.7", "font-size-adjust", "cap-height 0.7"},
    {"", "font-size-adjust: none", "font-size-adjust", "none"},
    {"", "stroke-dasharray: 1 2em 3", "stroke-dasharray", "1px, 32px, 3px"},
    {"", "stroke-dashoffset: 4", "stroke-dashoffset", "4px"},
    {"", "stroke-width: 3", "stroke-width", "3px"},
    {"", "stroke-width: thick", "stroke-width", "5px"},
    {"", "stroke-width: 10%", "stroke-width", "10%"},
    {"float: left", "wrap-flow: both", "wrap-flow", "both"},
    {"", "float: left; wrap-flow: both", "wrap-flow", "auto"},
  });
}

TEST(CssCompute, PositionsAreOffsetsFromTheTopLeftAsLengthsAndPercentages) {
  run_cases({
    {"", "object-position: center", "object-position", "50% 50%"},
    {"", "object-position: left", "object-position", "0% 50%"},
    {"", "object-position: right", "object-position", "100% 50%"},
    {"", "object-position: top", "object-position", "50% 0%"},
    {"", "object-position: bottom", "object-position", "50% 100%"},
    {"", "object-position: 10px", "object-position", "10px 50%"},
    {"", "object-position: 10px 20px", "object-position", "10px 20px"},
    {"", "object-position: top left", "object-position", "0% 0%"},
    {"", "object-position: bottom right", "object-position", "100% 100%"},
    {"", "object-position: left 10px top 20px", "object-position", "10px 20px"},
    {"", "object-position: right 10px bottom 20%", "object-position", "calc(100% - 10px) 80%"},
    {"", "object-position: right 3em top 4px", "object-position", "calc(100% - 48px) 4px"},
    {"", "object-position: left 5% bottom 4px", "object-position", "5% calc(100% - 4px)"},
    {"", "background-position-x: right 10px", "background-position-x", "right 10px"},
    {"", "background-position-x: center", "background-position-x", "left 50%"},
    {"", "background-position-x: 30%", "background-position-x", "left 30%"},
    {"", "background-position-x: right", "background-position-x", "right 0%"},
    {"", "background-position-y: bottom 5px, top", "background-position-y", "bottom 5px, top 0%"},
    {"", "transform-origin: left top 5px", "transform-origin", "0% 0% 5px"},
    {"", "transform-origin: bottom", "transform-origin", "50% 100%"},
    {"", "transform-origin: 10px 1em 3px", "transform-origin", "10px 16px 3px"},
    {"", "perspective-origin: right", "perspective-origin", "100% 50%"},
  });
}

} // namespace

/* ---- anchor() and anchor-size() left for a layout -------------------------------------------------------------------- */

namespace {

/// The computed style of an absolutely positioned box (its position-anchor `--a`, font size 20px) with `declarations`.
struct AnchoredStyle {
  Context ctx;
  Block block;
  Style style;
  explicit AnchoredStyle(const std::string & declarations) : ctx(R()), block(R(), "position: absolute; position-anchor: --a; font-size: 20px; " + declarations) {
    style.compute(ctx, &block);
    EXPECT_EQ(style.status, GMARK_CSS_OK) << declarations;
  }
  const GMARK_CSS_Value * root(const char * property) const {
    return gmark_css_computed_root(style.s, find(R(), property));
  }
};

std::string text_of(const GMARK_CSS_String & s) {
  return std::string(s.data ? s.data : "", s.length);
}

/// A layout that knows `--a` and the default anchor: every side is 100px plus its number, every size 200px plus its, and what it was asked is kept.
struct FakeLayout {
  std::vector<std::string> asked;
  bool resolvable = true;
  static bool anchor(void * user, const GMARK_CSS_Anchor_Function * f, double * px) {
    FakeLayout * self = static_cast<FakeLayout *>(user);
    self->asked.push_back((f->is_size ? "size " : "side ") + text_of(f->name) + " " + std::to_string(f->is_size ? static_cast<int>(f->size) : static_cast<int>(f->side)) +
                          (f->side == GMARK_CSS_ANCHOR_SIDE_PERCENTAGE ? " " + std::to_string(static_cast<int>(f->side_percentage)) : ""));
    *px = f->is_size ? 200 + static_cast<int>(f->size) : 100 + static_cast<int>(f->side);
    return self->resolvable;
  }
  GMARK_CSS_Math_Env env() {
    GMARK_CSS_Math_Env e;
    std::memset(&e, 0, sizeof e);
    e.anchor = anchor;
    e.user = this;
    e.has_percent_basis = true;
    e.percent_basis = 1000;
    return e;
  }
};

/// The px of a property of an anchored style in `layout`, or "unresolved".
std::string px_of(const AnchoredStyle & s, const char * property, FakeLayout & layout, const GMARK_Allocator * allocator = nullptr) {
  double px = -1;
  bool resolved = false;
  const GMARK_CSS_Math_Env env = layout.env();
  const GMARK_CSS_Status st = gmark_css_value_resolve_length(s.root(property), &env, allocator, &px, &resolved);
  if (st != GMARK_CSS_OK) {
    return gmark_css_status_string(st);
  }
  return resolved ? std::to_string(static_cast<long long>(px * 100 + (px < 0 ? -0.5 : 0.5))) : "unresolved";
}

} // namespace

TEST(CssComputeAnchor, TheFallbackOfAFunctionInsideACalculationIsComputedAsEveryLengthIs) {
  const struct {
    const char * declared;
    const char * property;
    const char * computed;
  } rows[] = {
    {"top: calc(1px + anchor(--a top, 1em))", "top", "calc(1px + anchor(--a top, 20px))"},
    {"top: calc(1px + anchor(--a calc(10% + 5%), calc(1em + 10%)))", "top", "calc(1px + anchor(--a 15%, calc(10% + 20px)))"},
    {"top: calc(1px + anchor(--a top, 0))", "top", "calc(1px + anchor(--a top, 0px))"},
    // the inner function has no name and there is a default anchor, so it stays
    {"width: min(100px, anchor-size(--a width, anchor-size(height, 1em)))", "width", "min(100px, anchor-size(--a width, anchor-size(height, 20px)))"},
    {"width: min(1in, anchor-size(--a, anchor-size(--b height, 2em)))", "width", "min(96px, anchor-size(--a, anchor-size(--b height, 40px)))"},
    {"width: calc(anchor-size(2em) * 1)", "width", "calc(1 * anchor-size(40px))"},   // no name and no keyword: a lone length is the fallback
  };
  for (const auto & r : rows) {
    const AnchoredStyle s(r.declared);
    EXPECT_EQ(s.style.value(r.property), r.computed) << r.declared;
  }
}

TEST(CssComputeAnchor, TheLeavesOfACalculationGiveTheirParts) {
  const AnchoredStyle s("top: calc(2px + anchor(--edge self-end, 3px)); width: max(10px, anchor-size(inline, 5%)); left: calc(1px + anchor(30%))");
  const auto leaf = [&](const char * property) -> const GMARK_CSS_Math_Node * {
    const GMARK_CSS_Value * v = s.root(property);
    if (!v || !v->math) {
      return nullptr;
    }
    const GMARK_CSS_Math_Node * root = v->math->root;
    for (size_t i = 0; i < root->kid_count; i++) {
      if (root->kids[i]->anchor) {
        return root->kids[i];
      }
    }
    return nullptr;
  };
  const GMARK_CSS_Math_Node * top = leaf("top"), * width = leaf("width"), * left = leaf("left");
  ASSERT_NE(top, nullptr);
  ASSERT_NE(width, nullptr);
  ASSERT_NE(left, nullptr);
  EXPECT_FALSE(top->anchor->is_size);
  EXPECT_EQ(text_of(top->anchor->name), "--edge");
  EXPECT_EQ(top->anchor->side, GMARK_CSS_ANCHOR_SIDE_SELF_END);
  EXPECT_EQ(top->anchor->size, GMARK_CSS_ANCHOR_SIZE_OMITTED);
  ASSERT_NE(top->anchor->fallback, nullptr);
  EXPECT_EQ(top->anchor->fallback->op, GMARK_CSS_MATH_DIMENSION);
  EXPECT_EQ(top->anchor->fallback->value, 3.0);
  EXPECT_EQ(top->anchor->fallback_value, nullptr);
  EXPECT_TRUE(width->anchor->is_size);
  EXPECT_EQ(text_of(width->anchor->name), "");
  EXPECT_EQ(width->anchor->side, GMARK_CSS_ANCHOR_SIDE_NONE);
  EXPECT_EQ(width->anchor->size, GMARK_CSS_ANCHOR_SIZE_INLINE);
  ASSERT_NE(width->anchor->fallback, nullptr);
  EXPECT_EQ(width->anchor->fallback->op, GMARK_CSS_MATH_PERCENT);
  EXPECT_EQ(left->anchor->side, GMARK_CSS_ANCHOR_SIDE_PERCENTAGE);
  EXPECT_EQ(left->anchor->side_percentage, 30.0);
  EXPECT_EQ(left->anchor->fallback, nullptr);
  EXPECT_FALSE(s.root("left")->math->has_percent) << "the percentage of a side is none of the property's";
}

TEST(CssComputeAnchor, AValueThatIsAFunctionGivesTheSameParts) {
  const AnchoredStyle s("top: anchor(--edge inside, 1em); left: anchor(25%); width: anchor-size(--b self-block, anchor-size(10px)); height: anchor-size(2em); margin-top: 3px");
  GMARK_CSS_Anchor_Function f;
  ASSERT_TRUE(gmark_css_value_anchor(s.root("top"), &f));
  EXPECT_FALSE(f.is_size);
  EXPECT_EQ(text_of(f.name), "--edge");
  EXPECT_EQ(f.side, GMARK_CSS_ANCHOR_SIDE_INSIDE);
  ASSERT_NE(f.fallback_value, nullptr);
  EXPECT_EQ(f.fallback_value->kind, GMARK_CSS_VAL_DIMENSION);
  EXPECT_EQ(f.fallback_value->number, 20.0);
  EXPECT_EQ(f.fallback, nullptr);
  ASSERT_TRUE(gmark_css_value_anchor(s.root("left"), &f));
  EXPECT_EQ(f.side, GMARK_CSS_ANCHOR_SIDE_PERCENTAGE);
  EXPECT_EQ(f.side_percentage, 25.0);
  EXPECT_EQ(f.fallback_value, nullptr);
  ASSERT_TRUE(gmark_css_value_anchor(s.root("width"), &f));
  EXPECT_TRUE(f.is_size);
  EXPECT_EQ(text_of(f.name), "--b");
  EXPECT_EQ(f.size, GMARK_CSS_ANCHOR_SIZE_SELF_BLOCK);
  ASSERT_NE(f.fallback_value, nullptr);
  ASSERT_TRUE(gmark_css_value_anchor(f.fallback_value, &f)) << "the fallback is a function itself";
  EXPECT_EQ(f.size, GMARK_CSS_ANCHOR_SIZE_OMITTED);
  ASSERT_TRUE(gmark_css_value_anchor(s.root("height"), &f));
  EXPECT_EQ(f.size, GMARK_CSS_ANCHOR_SIZE_OMITTED);
  ASSERT_NE(f.fallback_value, nullptr) << "a lone length is the fallback";
  EXPECT_EQ(f.fallback_value->number, 40.0);
  EXPECT_FALSE(gmark_css_value_anchor(s.root("margin-top"), &f));
  EXPECT_FALSE(gmark_css_value_anchor(nullptr, &f));
}

TEST(CssComputeAnchor, TheLayoutResolvesTheFunctionsAndTheLibraryWhatIsAroundThem) {
  const AnchoredStyle s("top: calc(2px + anchor(--a top, 3px)); left: anchor(--a left, 7px); right: anchor(--a right); bottom: min(1000px, anchor(--a bottom, calc(10% + 1px)) * 2);"
                        "width: anchor-size(--a width, anchor-size(--b height, 1em)); height: max(anchor-size(--a height), 5px); margin-top: anchor-size(--a width);"
                        "margin-left: 25%; margin-right: 2em; margin-bottom: auto; min-width: max(anchor-size(width, anchor-size(--b height, 9px)), 1px)");
  FakeLayout layout;
  EXPECT_EQ(px_of(s, "top", layout), std::to_string((2 + 100 + GMARK_CSS_ANCHOR_SIDE_TOP) * 100));
  EXPECT_EQ(layout.asked, std::vector<std::string>{"side --a " + std::to_string(GMARK_CSS_ANCHOR_SIDE_TOP)});
  EXPECT_EQ(px_of(s, "left", layout), std::to_string((100 + GMARK_CSS_ANCHOR_SIDE_LEFT) * 100));
  EXPECT_EQ(px_of(s, "bottom", layout), std::to_string((100 + GMARK_CSS_ANCHOR_SIDE_BOTTOM) * 2 * 100));
  EXPECT_EQ(px_of(s, "width", layout), std::to_string((200 + GMARK_CSS_ANCHOR_SIZE_WIDTH) * 100));
  EXPECT_EQ(px_of(s, "height", layout), std::to_string((200 + GMARK_CSS_ANCHOR_SIZE_HEIGHT) * 100));
  EXPECT_EQ(px_of(s, "margin-left", layout), "25000") << "a percentage against the basis";
  EXPECT_EQ(px_of(s, "margin-right", layout), "4000");
  EXPECT_EQ(px_of(s, "margin-bottom", layout), "unresolved") << "a keyword";

  // nothing is resolvable: each is its fallback, and one with none leaves the whole unresolved
  layout.resolvable = false;
  layout.asked.clear();
  EXPECT_EQ(px_of(s, "top", layout), "500");
  EXPECT_EQ(px_of(s, "left", layout), "700");
  EXPECT_EQ(px_of(s, "right", layout), "unresolved");
  EXPECT_EQ(px_of(s, "bottom", layout), std::to_string((100 + 1) * 2 * 100)) << "the percentage of a fallback against the basis";
  EXPECT_EQ(px_of(s, "width", layout), "2000") << "the fallback's fallback";
  EXPECT_EQ(px_of(s, "min-width", layout), "900");
  EXPECT_EQ(px_of(s, "height", layout), "unresolved");
  EXPECT_EQ(px_of(s, "margin-top", layout), "unresolved");

  // an environment with no anchors resolves no function, fallback or not
  GMARK_CSS_Math_Env none = layout.env();
  none.anchor = nullptr;
  for (const char * property : {"top", "left", "width"}) {
    double px = 0;
    bool resolved = true;
    ASSERT_EQ(gmark_css_value_resolve_length(s.root(property), &none, nullptr, &px, &resolved), GMARK_CSS_OK);
    EXPECT_FALSE(resolved) << property;
  }
  double px = 0;
  bool resolved = true;
  EXPECT_EQ(gmark_css_value_resolve_length(nullptr, &none, nullptr, &px, &resolved), GMARK_CSS_E_INVALID);
  ASSERT_EQ(gmark_css_value_resolve_length(s.root("margin-left"), nullptr, nullptr, &px, &resolved), GMARK_CSS_OK);
  EXPECT_FALSE(resolved) << "no percentage basis";
}

TEST(CssComputeAnchor, ResolvingSweptOverEveryAllocation) {
  const AnchoredStyle s("top: min(1000px, max(1px, anchor(--a bottom, calc(10% + 1px))) * 2)");
  FakeLayout layout;
  layout.resolvable = false;
  size_t failures = 0;
  for (size_t n = 1; n < 1000; n++) {
    FaultAllocator fa;
    fa.arm(n);
    const std::string got = px_of(s, "top", layout, &fa.alloc);
    fa.disarm();
    EXPECT_TRUE(fa.live.empty()) << n;
    if (!fa.failed) {
      EXPECT_EQ(got, "20200") << n;
      break;
    }
    failures++;
    EXPECT_EQ(got, gmark_css_status_string(GMARK_CSS_E_OOM)) << n;
  }
  EXPECT_GT(failures, 2u);
}

/* ---- a position option given to gmark_css_style_compute() ------------------------------------------------------------ */

namespace {

bool numbered_environment(void *, const GMARK_CSS_String * name, const uint32_t *, size_t, GMARK_CSS_String * out) {
  static const struct {
    const char * name;
    const char * value;
  } rows[] = {{"safe-area-inset-top", "1px"}, {"safe-area-inset-left", "2px"}, {"safe-area-inset-bottom", "3px"}, {"safe-area-inset-right", "4px"},
    {"keyboard-inset-width", "5px"}, {"keyboard-inset-height", "6px"}, {"titlebar-area-x", "7px"}, {"titlebar-area-y", "8px"}, {"own-thing-top", "9px"}};
  const std::string_view asked(name->data, name->length);
  for (const auto & r : rows) {
    if (asked == r.name) {
      out->data = r.value;
      out->length = std::strlen(r.value);
      return true;
    }
  }
  return false;
}

/// The style of the declarations of one author entry with a position option.
GMARK_CSS_Status compute_option(const Context & ctx, const std::string & declarations, const GMARK_CSS_Position_Option & option, Style & out) {
  GMARK_CSS_Style_Entry entry;
  std::memset(&entry, 0, sizeof entry);
  entry.keys.origin = GMARK_CSS_ORIGIN_AUTHOR;
  entry.text.data = declarations.data();
  entry.text.length = declarations.size();
  GMARK_CSS_Style_Options options = gmark_css_style_options_default();
  options.sources = 0;
  options.position_option = &option;
  gmark_css_computed_free(out.s);
  out.s = nullptr;
  out.status = gmark_css_style_compute(ctx.c, nullptr, nullptr, &entry, 1, &options, &out.s, &out.result);
  return out.status;
}

} // namespace

TEST(CssPositionOption, ADirectionInTheNameOfAnEnvironmentVariableIsSwitched) {
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.env_variable = numbered_environment;
  const Context ctx(R(), &env);
  ASSERT_EQ(ctx.status, GMARK_CSS_OK);
  const std::string declarations = "top: env(safe-area-inset-top); margin-left: env(keyboard-inset-width); right: env(titlebar-area-x); --x: env(safe-area-inset-top); margin-bottom: var(--x); "
                                   "margin-top: env(own-thing-top); bottom: env(safe-area-inset-bottom) !important";
  const GMARK_CSS_Try_Tactic start = GMARK_CSS_TRY_FLIP_START;
  GMARK_CSS_Position_Option option;
  std::memset(&option, 0, sizeof option);
  option.tactics = &start;
  option.tactic_count = 1;
  Style s;
  ASSERT_EQ(compute_option(ctx, declarations, option, s), GMARK_CSS_OK);
  EXPECT_EQ(s.value("left"), "2px");          // top moved to left and reads the left inset
  EXPECT_EQ(s.value("margin-top"), "6px");    // margin-left to margin-top, width to height
  EXPECT_EQ(s.value("margin-right"), "1px");  // a var() is substituted as it was
  EXPECT_EQ(s.value("margin-left"), "9px");   // a variable of the caller's own names no direction
  EXPECT_EQ(s.value("right"), "4px");         // bottom (important) stays; its value, switched, is what right takes
  EXPECT_EQ(s.value("bottom"), "3px");
}

TEST(CssPositionOption, AnOptionThatIsNotOneIsRefusedAndAPositionAreaIsOne) {
  const Context ctx(R());
  GMARK_CSS_Position_Option option;
  std::memset(&option, 0, sizeof option);
  Style s;
  ASSERT_EQ(compute_option(ctx, "position-area: top; position: absolute", option, s), GMARK_CSS_OK) << "a zeroed option is none";
  EXPECT_EQ(s.value("position-area"), "top");
  option.position_area = "bottom span-left";
  option.position_area_length = std::strlen(option.position_area);
  ASSERT_EQ(compute_option(ctx, "position-area: top; position: absolute", option, s), GMARK_CSS_OK);
  EXPECT_EQ(s.value("position-area"), "span-left bottom");
  ASSERT_EQ(compute_option(ctx, "position-area: top !important; position: absolute", option, s), GMARK_CSS_OK);
  EXPECT_EQ(s.value("position-area"), "top");
  const GMARK_CSS_Try_Tactic flip = GMARK_CSS_TRY_FLIP_X;
  option.tactics = &flip;
  option.tactic_count = 1;
  EXPECT_EQ(compute_option(ctx, "top: 1px", option, s), GMARK_CSS_E_INVALID) << "an area and a tactic";
  option.position_area = "top left right";
  option.position_area_length = std::strlen(option.position_area);
  option.tactics = nullptr;
  option.tactic_count = 0;
  EXPECT_EQ(compute_option(ctx, "top: 1px", option, s), GMARK_CSS_E_INVALID);
  option.position_area = nullptr;
  option.tactic_count = 1;
  EXPECT_EQ(compute_option(ctx, "top: 1px", option, s), GMARK_CSS_E_INVALID);
  const GMARK_CSS_Try_Tactic bad = static_cast<GMARK_CSS_Try_Tactic>(99);
  option.tactics = &bad;
  EXPECT_EQ(compute_option(ctx, "top: 1px", option, s), GMARK_CSS_E_INVALID);
}

/* CSS Overflow 5, `continue`: "On elements or pseudo-elements with layout containment, if the specified value is auto or fragments then the computed value is overflow." */
TEST(CssComputeContinue, FragmentsIsOverflowWithLayoutContainment) {
  for (const char * on : {"contain: layout", "contain: size layout", "contain: layout paint", "contain: content", "contain: strict", "content-visibility: auto", "content-visibility: hidden"}) {
    EXPECT_EQ(cmp::computed("", std::string("continue: fragments; ") + on, "continue"), "overflow") << on;
    for (const char * other : {"overflow", "paginate", "discard", "collapse", "normal", "-webkit-legacy"}) {
      EXPECT_EQ(cmp::computed("", std::string("continue: ") + other + "; " + on, "continue"), other) << on;
    }
  }
  for (const char * off : {"", "contain: none", "contain: size", "contain: paint style", "contain: inline-size", "content-visibility: visible"}) {
    EXPECT_EQ(cmp::computed("", std::string("continue: fragments; ") + off, "continue"), "fragments") << off;
  }
}
