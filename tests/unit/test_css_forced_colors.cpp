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
 * Forced colors mode (css_forced_colors.h): CSS Color Adjust 1, "Properties Affected by Forced Colors Mode" and "Opting Out of a Forced Color Palette". The sentence that decides each
 * case is in its test.
 */

#include <cstring>
#include <string>

#include <gtest/gtest.h>

#include "../css_compute_test_support.h"

using namespace cmp;

namespace {

GMARK_CSS_Environment forced_env(GMARK_CSS_Forced_Colors mode) {
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.forced_colors = mode;
  return env;
}

/// The value of one property of a child of a parent computed in the environment.
std::string in(const GMARK_CSS_Environment & env, const std::string & parent, const std::string & child, const std::string & property) {
  return computed(parent, child, property, &env);
}

const GMARK_CSS_Forced_Colors OFF = GMARK_CSS_FORCED_COLORS_NONE, PAL = GMARK_CSS_FORCED_COLORS_PALETTE, LIGHT = GMARK_CSS_FORCED_COLORS_LIGHT, DARK = GMARK_CSS_FORCED_COLORS_DARK;

}  // namespace

/* "'box-shadow' and 'text-shadow' compute to none; 'background-image' computes to none unless the original value contains a url() function; 'color-scheme' computes to light dark;
   'scrollbar-color' computes to auto; 'accent-color' computes to auto". */
TEST(CssForcedColors, TheAdditionalPropertiesComputeAsTheDraftSays) {
  const GMARK_CSS_Environment env = forced_env(PAL);
  const std::string decls = "box-shadow: 1px 1px red; text-shadow: 1px 1px red; background-image: linear-gradient(red, blue); color-scheme: dark; scrollbar-color: red blue; accent-color: red";
  /* `box-shadow` is a shorthand of the pinned Backgrounds 4: `none` is the initial value of each longhand */
  const GMARK_CSS_Environment off0 = forced_env(OFF);
  for (const char * p : {"box-shadow-color", "box-shadow-offset", "box-shadow-blur", "box-shadow-spread", "box-shadow-position"}) {
    EXPECT_EQ(root_computed(decls, p, &env), root_computed("", p, &off0)) << p;
  }
  EXPECT_EQ(root_computed(decls, "text-shadow", &env), "none");
  EXPECT_EQ(root_computed(decls, "background-image", &env), "none");
  EXPECT_EQ(root_computed(decls, "color-scheme", &env), "light dark");
  EXPECT_EQ(root_computed(decls, "scrollbar-color", &env), "auto");
  EXPECT_EQ(root_computed(decls, "accent-color", &env), "auto");
  /* the same declarations outside forced colors mode compute as written */
  const GMARK_CSS_Environment off = forced_env(OFF);
  EXPECT_EQ(root_computed(decls, "box-shadow-offset", &off), "1px 1px");
  EXPECT_EQ(root_computed(decls, "box-shadow-color", &off), "rgb(255, 0, 0)");
  EXPECT_EQ(root_computed(decls, "color-scheme", &off), "dark");
  EXPECT_EQ(root_computed(decls, "accent-color", &off), "rgb(255, 0, 0)");
}

/* "unless the original value contains a url() function": the whole value stays, including its gradient. */
TEST(CssForcedColors, ABackgroundImageWithAUrlIsKept) {
  const GMARK_CSS_Environment env = forced_env(PAL);
  EXPECT_EQ(root_computed("background-image: url(a.png)", "background-image", &env), "url(\"a.png\")");
  EXPECT_NE(root_computed("background-image: url(a.png), linear-gradient(red, blue)", "background-image", &env), "none");
  EXPECT_EQ(root_computed("background-image: image-set(url(a.png) 1x)", "background-image", &env).find("none"), std::string::npos);
  EXPECT_EQ(root_computed("background-image: linear-gradient(red, blue), none", "background-image", &env), "none");
}

/* "If 'font-variant-emoji' computes to normal or unicode, UAs should force any emoji on the page to its monochrome variant ... by forcing the computed value to text." */
TEST(CssForcedColors, EmojiAreForcedToTheirMonochromeVariant) {
  const GMARK_CSS_Environment env = forced_env(PAL);
  EXPECT_EQ(root_computed("", "font-variant-emoji", &env), "text");
  EXPECT_EQ(root_computed("font-variant-emoji: unicode", "font-variant-emoji", &env), "text");
  EXPECT_EQ(root_computed("font-variant-emoji: emoji", "font-variant-emoji", &env), "emoji");
}

/* "none: The element's colors are not automatically adjusted by the UA in forced colors mode." */
TEST(CssForcedColors, ForcedColorAdjustNoneOptsOut) {
  const GMARK_CSS_Environment env = forced_env(PAL);
  const std::string decls = "forced-color-adjust: none; box-shadow: 1px 1px red; color-scheme: dark; accent-color: red";
  EXPECT_EQ(root_computed(decls, "box-shadow-offset", &env), "1px 1px");
  EXPECT_EQ(root_computed(decls, "color-scheme", &env), "dark");
  EXPECT_EQ(root_computed(decls, "accent-color", &env), "rgb(255, 0, 0)");
  /* it inherits: a child of an opted-out element is opted out */
  EXPECT_EQ(in(env, "forced-color-adjust: none", "box-shadow: 1px 1px red", "box-shadow-offset"), "1px 1px");
  EXPECT_EQ(in(env, "forced-color-adjust: none", "forced-color-adjust: auto; box-shadow: 1px 1px red", "box-shadow-offset"), root_computed("", "box-shadow-offset"));
}

/* "preserve-parent-color: In forced colors mode, if the 'color' property inherits from its parent ... it computes to the used color of the parent's color property. Otherwise it behaves as none." */
TEST(CssForcedColors, PreserveParentColorTakesTheParentsUsedColor) {
  const GMARK_CSS_Environment env = forced_env(LIGHT);
  /* the parent is adjusted: its used color is the forced one, CanvasText, however it was written */
  EXPECT_EQ(in(env, "color: red", "forced-color-adjust: preserve-parent-color", "color"), "rgb(0, 0, 0)");
  /* a color of its own is its own, and the rest is as none */
  EXPECT_EQ(in(env, "color: red", "forced-color-adjust: preserve-parent-color; color: blue; box-shadow: 1px 1px red", "color"), "rgb(0, 0, 255)");
  EXPECT_EQ(in(env, "color: red", "forced-color-adjust: preserve-parent-color; box-shadow: 1px 1px red", "box-shadow-offset"), "1px 1px");
  /* currentcolor inherits too */
  EXPECT_EQ(in(env, "color: red", "forced-color-adjust: preserve-parent-color; color: currentcolor", "color"), "rgb(0, 0, 0)");
  /* a parent that is not adjusted: its own used color */
  EXPECT_EQ(in(env, "forced-color-adjust: none; color: red", "forced-color-adjust: preserve-parent-color", "color"), "rgb(255, 0, 0)");
  /* outside forced colors mode nothing changes */
  const GMARK_CSS_Environment off = forced_env(OFF);
  EXPECT_EQ(in(off, "color: red", "forced-color-adjust: preserve-parent-color", "color"), "rgb(255, 0, 0)");
}

/* "Authors may still use features such as color-mix() in forced colors mode. In such cases, the computed value will behave as it would normally, but the used value will be overridden with
   an appropriate system color": the computed values of the color properties are not changed. */
TEST(CssForcedColors, ComputedColorsAreNotChanged) {
  const GMARK_CSS_Environment env = forced_env(LIGHT);
  EXPECT_EQ(root_computed("color: red", "color", &env), "rgb(255, 0, 0)");
  EXPECT_EQ(root_computed("background-color: color-mix(in srgb, CanvasText, Canvas)", "background-color", &env), "color(srgb 0.5 0.5 0.5)");
}

/* The theme's palette is the draft's: its tables, in place of the callback and of the default palette; Mark is not adjusted. */
TEST(CssForcedColors, TheSystemColorsTakeTheEmulationPalette) {
  const GMARK_CSS_Environment light = forced_env(LIGHT), dark = forced_env(DARK);
  EXPECT_EQ(root_computed("color: LinkText", "color", &light), "rgb(0, 0, 159)");
  EXPECT_EQ(root_computed("color: LinkText", "color", &dark), "rgb(255, 255, 0)");
  EXPECT_EQ(root_computed("color: GrayText", "color", &light), "rgb(96, 0, 0)");
  EXPECT_EQ(root_computed("color: GrayText", "color", &dark), "rgb(63, 242, 63)");
  EXPECT_EQ(root_computed("color: Highlight", "color", &dark), "rgb(26, 235, 255)");
  EXPECT_EQ(root_computed("color: ButtonBorder", "color", &dark), "rgb(0, 0, 0)");
  EXPECT_EQ(root_computed("color: Canvas", "color", &dark), "rgb(0, 0, 0)");
  EXPECT_EQ(root_computed("color: ThreeDFace", "color", &dark), "rgb(0, 0, 0)") << "a deprecated system color is its modern color's";
  /* the theme beats the caller's callback */
  GMARK_CSS_Environment env = forced_env(LIGHT);
  env.resolve_color = [](void *, const GMARK_CSS_Color *, GMARK_CSS_Color_Scheme, double rgba[4]) {
    rgba[0] = 1; rgba[1] = 2; rgba[2] = 3; rgba[3] = 1;
    return true;
  };
  EXPECT_EQ(root_computed("color: Canvas", "color", &env), "rgb(255, 255, 255)");
  EXPECT_EQ(root_computed("color: Mark", "color", &env), "rgb(1, 2, 3)") << "Mark is not in the draft's palette: the callback's";
}

/* "if the UA determines ... that the Canvas color is clearly either dark (L < 33%) or light (L > 67%), then it must match the appropriate value of prefers-color-scheme and express a
   corresponding user preference for color-scheme": the theme's preference decides, and `color-scheme` is `light dark` where adjusted. */
TEST(CssForcedColors, TheSchemePreferenceIsTheThemes) {
  for (GMARK_CSS_Color_Scheme caller : {GMARK_CSS_SCHEME_LIGHT, GMARK_CSS_SCHEME_DARK}) {
    GMARK_CSS_Environment env = forced_env(DARK);
    env.color_scheme = caller;
    Context ctx(R(), &env);
    Block b(R(), "");
    Style s;
    s.compute(ctx, &b);
    GMARK_CSS_Used_Color_Scheme u{};
    ASSERT_EQ(gmark_css_computed_used_color_scheme(s.s, &u), GMARK_CSS_OK);
    EXPECT_EQ(u.scheme, GMARK_CSS_SCHEME_DARK);
    EXPECT_FALSE(u.defaulted) << "`light dark` names a supported scheme";
    GMARK_CSS_Environment light = forced_env(LIGHT);
    light.color_scheme = caller;
    Context lctx(R(), &light);
    Style ls;
    ls.compute(lctx, &b);
    ASSERT_EQ(gmark_css_computed_used_color_scheme(ls.s, &u), GMARK_CSS_OK);
    EXPECT_EQ(u.scheme, GMARK_CSS_SCHEME_LIGHT);
  }
  /* a palette that is the caller's keeps the caller's preference */
  GMARK_CSS_Environment pal = forced_env(PAL);
  pal.color_scheme = GMARK_CSS_SCHEME_DARK;
  Context ctx(R(), &pal);
  Block b(R(), "");
  Style s;
  s.compute(ctx, &b);
  GMARK_CSS_Used_Color_Scheme u{};
  ASSERT_EQ(gmark_css_computed_used_color_scheme(s.s, &u), GMARK_CSS_OK);
  EXPECT_EQ(u.scheme, GMARK_CSS_SCHEME_DARK);
}

namespace {
struct Forced {
  GMARK_CSS_Forced_Color f{};
  GMARK_CSS_Status status;
};
/// The forced used value of `property` for an element declared `decls`.
Forced forced_of(const GMARK_CSS_Environment & env, const std::string & decls, const std::string & property, const std::string & ua_decls = "") {
  Context ctx(R(), &env);
  Block b(R(), decls), ub(R(), ua_decls);
  Style s, ua;
  s.compute(ctx, &b);
  ua.compute(ctx, &ub);
  Forced out;
  out.status = gmark_css_computed_forced_color(s.s, ua_decls.empty() ? nullptr : ua.s, find(R(), property), &out.f);
  return out;
}
}  // namespace

/* "if its computed value is a color other than a system color, its used value is instead forced to a system color": with no UA information the forced color is CanvasText; the
   background is "the color opposite the 'color' property's system color value in the system color pairings, using CanvasText as the opposite of Canvas". */
TEST(CssForcedColors, TheUsedColorsAreForcedToSystemColors) {
  const GMARK_CSS_Environment env = forced_env(LIGHT);
  Forced c = forced_of(env, "color: red", "color");
  ASSERT_EQ(c.status, GMARK_CSS_OK);
  EXPECT_TRUE(c.f.forced);
  EXPECT_STREQ(c.f.system_color, "CanvasText");
  EXPECT_EQ(c.f.rgba[0], 0.0);
  Forced b = forced_of(env, "background-color: red", "background-color");
  EXPECT_TRUE(b.f.forced);
  EXPECT_STREQ(b.f.system_color, "Canvas");
  EXPECT_EQ(b.f.rgba[0], 1.0);
  EXPECT_EQ(b.f.rgba[3], 1.0);
  const GMARK_CSS_Environment dark = forced_env(DARK);
  b = forced_of(dark, "background-color: red", "background-color");
  EXPECT_EQ(b.f.rgba[0], 0.0) << "the dark theme's Canvas is black";
  for (const char * p : {"border-top-color", "outline-color", "caret-color", "text-decoration-color", "column-rule-color"}) {
    Forced o = forced_of(env, "color: red", p);
    EXPECT_TRUE(o.f.forced) << p;
    EXPECT_STREQ(o.f.system_color, "CanvasText") << p;
  }
}

/* "However, its alpha channel is taken from the original 'background-color' value so that transparent backgrounds remain transparent." */
TEST(CssForcedColors, TheBackgroundKeepsItsAlpha) {
  const GMARK_CSS_Environment env = forced_env(LIGHT);
  Forced b = forced_of(env, "background-color: transparent", "background-color");
  EXPECT_TRUE(b.f.forced);
  EXPECT_EQ(b.f.rgba[3], 0.0);
  b = forced_of(env, "background-color: rgb(1 2 3 / 0.25)", "background-color");
  EXPECT_NEAR(b.f.rgba[3], 0.25, 1e-9);
  EXPECT_EQ(b.f.rgba[0], 1.0) << "rgb of the Canvas";
}

/* "a color other than a system color" is forced: a system color stays; and nothing is forced for forced-color-adjust: none, outside the mode, or for the properties that computed to auto. */
TEST(CssForcedColors, WhatIsNotForced) {
  const GMARK_CSS_Environment env = forced_env(PAL);
  EXPECT_FALSE(forced_of(env, "color: red; forced-color-adjust: none", "color").f.forced);
  EXPECT_FALSE(forced_of(forced_env(OFF), "color: red", "color").f.forced);
  EXPECT_FALSE(forced_of(env, "accent-color: red", "accent-color").f.forced);
  EXPECT_FALSE(forced_of(env, "scrollbar-color: red blue", "scrollbar-color").f.forced);
  EXPECT_FALSE(forced_of(env, "color: red", "width").f.forced) << "not a color property";
  EXPECT_FALSE(forced_of(env, "color: red", "box-shadow-color").f.forced);
  EXPECT_FALSE(forced_of(env, "color: red; forced-color-adjust: preserve-parent-color", "color").f.forced);
  Forced sys = forced_of(env, "background-color: Highlight", "background-color");
  EXPECT_FALSE(sys.f.forced) << "a system color stays";
}

/* "which should match the color that would result from an empty author style sheet": the user agent's colors, given as a style of its own declarations. */
TEST(CssForcedColors, TheUserAgentsOwnColorsAreWhatAnEmptyAuthorSheetGives) {
  const GMARK_CSS_Environment env = forced_env(LIGHT);
  Forced c = forced_of(env, "color: red", "color", "color: LinkText");
  EXPECT_TRUE(c.f.forced);
  EXPECT_STREQ(c.f.system_color, "LinkText");
  EXPECT_NEAR(c.f.rgba[2], 159.0 / 255.0, 1e-9);
  Forced b = forced_of(env, "background-color: red; color: red", "background-color", "color: LinkText");
  EXPECT_STREQ(b.f.system_color, "Canvas") << "the opposite of LinkText";
  Forced o = forced_of(env, "color: red; outline-color: red", "outline-color", "color: ButtonText; outline-color: ButtonBorder");
  EXPECT_NEAR(o.f.rgba[0], 0.0, 1e-9);
  Forced bb = forced_of(env, "background-color: red", "background-color", "color: ButtonText");
  EXPECT_EQ(bb.f.rgba[0], 1.0) << "ButtonFace of the light theme (the name is the first of the palette's equal colors)";
  /* the used `color` of the style is the forced one, so currentcolor in any property reads it */
  Context ctx(R(), &env);
  Block blk(R(), "color: red");
  Style s;
  s.compute(ctx, &blk);
  EXPECT_TRUE(gmark_css_computed_forced_colors(s.s));
  const GMARK_CSS_Value_Set * used = nullptr;
  ASSERT_EQ(gmark_css_computed_used_color(s.s, &used), GMARK_CSS_OK);
  char * text = nullptr;
  size_t n = 0;
  ASSERT_EQ(gmark_css_serialize_value_buffer(gmark_css_value_set_root(used), nullptr, &text, &n), GMARK_CSS_OK);
  EXPECT_EQ(std::string(text, n), "rgb(0, 0, 0)");
  gmark_css_serialize_buffer_free(nullptr, text);
}

TEST(CssForcedColors, TheBackplateIsTheOppositeOfTheForcedText) {
  const GMARK_CSS_Environment env = forced_env(DARK);
  Context ctx(R(), &env);
  Block blk(R(), "color: red");
  Style s;
  s.compute(ctx, &blk);
  GMARK_CSS_Forced_Color f;
  ASSERT_EQ(gmark_css_computed_forced_backplate(s.s, nullptr, &f), GMARK_CSS_OK);
  EXPECT_TRUE(f.forced);
  EXPECT_STREQ(f.system_color, "Canvas");
  EXPECT_EQ(f.rgba[0], 0.0);
  EXPECT_EQ(f.rgba[3], 1.0);
  Block none(R(), "forced-color-adjust: none");
  Style n;
  n.compute(ctx, &none);
  ASSERT_EQ(gmark_css_computed_forced_backplate(n.s, nullptr, &f), GMARK_CSS_OK);
  EXPECT_FALSE(f.forced);
}

/* Color 4, "system color pairings". */
TEST(CssForcedColors, TheSystemColorPairings) {
  struct { const char * a; const char * b; } pairs[] = {{"Canvas", "CanvasText"}, {"ButtonFace", "ButtonText"}, {"Field", "FieldText"}, {"Mark", "MarkText"}, {"Highlight", "HighlightText"},
      {"SelectedItem", "SelectedItemText"}, {"AccentColor", "AccentColorText"}};
  for (auto & p : pairs) {
    EXPECT_STREQ(gmark_css_forced_system_color_pair(p.a, strlen(p.a)), p.b);
    EXPECT_STREQ(gmark_css_forced_system_color_pair(p.b, strlen(p.b)), p.a);
  }
  for (const char * fg : {"LinkText", "visitedtext", "ACTIVETEXT", "GrayText", "ButtonBorder"}) {
    EXPECT_STREQ(gmark_css_forced_system_color_pair(fg, strlen(fg)), "Canvas") << fg;
  }
  EXPECT_EQ(gmark_css_forced_system_color_pair("red", 3), nullptr);
  EXPECT_EQ(gmark_css_forced_system_color_pair(nullptr, 0), nullptr);
}

/* A painter's own system colors (a selection's Highlight) are those of the environment the style was computed in: the theme's here, not the default palette's. */
TEST(CssForcedColors, AStylesSystemColorIsItsEnvironments) {
  const GMARK_CSS_Environment light = forced_env(LIGHT), dark = forced_env(DARK);
  for (const GMARK_CSS_Environment * env : {&light, &dark}) {
    Context ctx(R(), env);
    Block b(R(), "");
    Style s;
    s.compute(ctx, &b);
    double rgba[4];
    ASSERT_TRUE(gmark_css_computed_system_color(s.s, "Highlight", 9, rgba));
    EXPECT_EQ(rgba[0] * 255.0, env == &light ? 0x37 : 0x1A);
    EXPECT_FALSE(gmark_css_computed_system_color(s.s, "red", 3, rgba));
    EXPECT_FALSE(gmark_css_computed_system_color(s.s, nullptr, 0, rgba));
  }
  double rgba[4];
  EXPECT_FALSE(gmark_css_computed_system_color(nullptr, "Highlight", 9, rgba));
}

TEST(CssForcedColors, ArgumentsAreChecked) {
  GMARK_CSS_Forced_Color f;
  EXPECT_EQ(gmark_css_computed_forced_color(nullptr, nullptr, 1, &f), GMARK_CSS_E_INVALID);
  GMARK_CSS_Environment env = forced_env(PAL);
  Context ctx(R(), &env);
  Block b(R(), "");
  Style s;
  s.compute(ctx, &b);
  EXPECT_EQ(gmark_css_computed_forced_color(s.s, nullptr, 0, &f), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_computed_forced_color(s.s, nullptr, find(R(), "color"), nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_computed_forced_backplate(nullptr, nullptr, &f), GMARK_CSS_E_INVALID);
  EXPECT_FALSE(gmark_css_computed_forced_colors(nullptr));
  const char * detail = nullptr;
  env.forced_colors = static_cast<GMARK_CSS_Forced_Colors>(9);
  EXPECT_EQ(gmark_css_environment_check(&env, &detail), GMARK_CSS_E_INVALID);
  double rgba[4];
  EXPECT_FALSE(gmark_css_forced_system_color(nullptr, GMARK_CSS_SCHEME_LIGHT, "Canvas", 6, rgba));
  GMARK_CSS_Environment light = forced_env(LIGHT);
  EXPECT_TRUE(gmark_css_forced_system_color(&light, GMARK_CSS_SCHEME_DARK, "CANVAS", 6, rgba));
  EXPECT_EQ(rgba[0], 1.0) << "a theme's palette has one scheme";
  EXPECT_FALSE(gmark_css_forced_system_color(&light, GMARK_CSS_SCHEME_LIGHT, "red", 3, rgba));
}
