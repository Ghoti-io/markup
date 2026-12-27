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
 * The used color scheme of an element (gmark_css_computed_used_color_scheme(), gmark_css_computed_page_color_scheme()): CSS Color Adjust 1, 2.3, "To determine the
 * used color scheme", as a function of the computed `color-scheme`, the user's preference and the page's scheme. The sentence that decides each case is in its test.
 */

#include <string>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css/css_media.h>

#include "../css_compute_test_support.h"

using namespace cmp;

namespace {

struct Used {
  GMARK_CSS_Used_Color_Scheme u{};
  GMARK_CSS_Used_Color_Scheme page{};
};

/// Compute a root with `root_decl` and a child with `child_decl` under the preference, and read the child's used scheme and the page's.
Used child(const std::string & root_decl, const std::string & child_decl, GMARK_CSS_Color_Scheme preference) {
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.color_scheme = preference;
  Context ctx(R(), &env);
  Block rb(R(), root_decl), cb(R(), child_decl);
  Style root, leaf;
  root.compute(ctx, &rb);
  leaf.compute(ctx, &cb, &root);
  Used r;
  EXPECT_EQ(gmark_css_computed_used_color_scheme(leaf.s, &r.u), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_computed_page_color_scheme(leaf.s, &r.page), GMARK_CSS_OK);
  return r;
}

const GMARK_CSS_Color_Scheme L = GMARK_CSS_SCHEME_LIGHT, D = GMARK_CSS_SCHEME_DARK;

}  // namespace

/* "If support is null, or none of the color schemes in support are supported by the UA, return the UA default color scheme, and annotate that this color scheme was
   defaulted": a page that declares nothing is light and defaulted, whatever the user prefers. */
TEST(CssUsedColorScheme, APageThatDeclaresNothingIsTheDefaultedLightScheme) {
  for (GMARK_CSS_Color_Scheme pref : {L, D}) {
    const Used r = child("", "", pref);
    EXPECT_EQ(r.u.scheme, L);
    EXPECT_TRUE(r.u.defaulted);
    EXPECT_EQ(r.page.scheme, L);
    EXPECT_TRUE(r.page.defaulted);
  }
}

/* "If preference's color scheme is in support and supported by the UA, return that color scheme", else "return the first supported color scheme in support". */
TEST(CssUsedColorScheme, TheUsersPreferenceWinsWhereTheSupportNamesIt) {
  EXPECT_EQ(child("color-scheme: light dark", "", D).u.scheme, D);
  EXPECT_EQ(child("color-scheme: light dark", "", L).u.scheme, L);
  EXPECT_EQ(child("color-scheme: dark light", "", L).u.scheme, L) << "the preference is in the support";
  EXPECT_FALSE(child("color-scheme: light dark", "", D).u.defaulted);
}

TEST(CssUsedColorScheme, ASupportThatLacksThePreferenceUsesItsFirstScheme) {
  EXPECT_EQ(child("color-scheme: dark", "", L).u.scheme, D);
  EXPECT_EQ(child("color-scheme: light", "", D).u.scheme, L);
  EXPECT_EQ(child("color-scheme: only dark", "", L).u.scheme, D) << "sole support: the first supported scheme";
  EXPECT_EQ(child("color-scheme: dark light", "", GMARK_CSS_SCHEME_LIGHT).page.scheme, L);
  EXPECT_FALSE(child("color-scheme: dark", "", L).u.defaulted);
}

/* "none of the color schemes in support are supported by the UA": a list of custom identifiers alone is no support. */
TEST(CssUsedColorScheme, ACustomIdentifierIsNoSupport) {
  const Used r = child("color-scheme: sepia", "", D);
  EXPECT_EQ(r.u.scheme, L);
  EXPECT_TRUE(r.u.defaulted);
  EXPECT_EQ(child("color-scheme: sepia dark", "", L).u.scheme, D) << "the unknown one is skipped";
}

/* color-scheme: normal -- "The element color scheme is the same as the page color scheme. (This includes noting whether the color scheme was defaulted.)" */
TEST(CssUsedColorScheme, NormalIsThePageSchemeAndItsDefaultedAnnotation) {
  Used r = child("color-scheme: dark", "color-scheme: normal", L);
  EXPECT_EQ(r.u.scheme, D);
  EXPECT_FALSE(r.u.defaulted);
  r = child("", "color-scheme: normal", D);
  EXPECT_EQ(r.u.scheme, L);
  EXPECT_TRUE(r.u.defaulted);
  r = child("color-scheme: dark", "color-scheme: light", L);
  EXPECT_EQ(r.u.scheme, L) << "an element's own support";
  EXPECT_EQ(r.page.scheme, D);
}

/* "The page color scheme is determined by finding the used color scheme, given the preferred color scheme and the page's supported color schemes": a root that says
   `normal` has a null support. */
TEST(CssUsedColorScheme, ARootThatSaysNormalIsTheDefault) {
  const Used r = child("color-scheme: normal", "", D);
  EXPECT_EQ(r.page.scheme, L);
  EXPECT_TRUE(r.page.defaulted);
}

/* A subtree computed without its ancestors takes the caller's page scheme (GMARK_CSS_Compute_Options::root_scheme), which is not the default. */
TEST(CssUsedColorScheme, ASubtreeTakesThePageSchemeTheCallerGives) {
  GMARK_CSS_Compute_Options o = gmark_css_compute_options_default();
  o.has_root_scheme = true;
  o.root_scheme = D;
  Context ctx(R(), nullptr, &o);
  Block b(R(), ""), own(R(), "color-scheme: light");
  Style s, t;
  s.compute(ctx, &b);
  t.compute(ctx, &own);
  GMARK_CSS_Used_Color_Scheme u{};
  ASSERT_EQ(gmark_css_computed_used_color_scheme(s.s, &u), GMARK_CSS_OK);
  EXPECT_EQ(u.scheme, D);
  EXPECT_FALSE(u.defaulted);
  ASSERT_EQ(gmark_css_computed_used_color_scheme(t.s, &u), GMARK_CSS_OK);
  EXPECT_EQ(u.scheme, L) << "its own support";
}

/* The accessor and light-dark() read the same scheme: whichever side of light-dark() the computed color took is the used scheme's. */
TEST(CssUsedColorScheme, TheAccessorAgreesWithLightDarkInTheComputedColor) {
  for (const char * root : {"", "color-scheme: dark", "color-scheme: light dark", "color-scheme: light", "color-scheme: normal"}) {
    for (const char * leaf : {"", "color-scheme: dark", "color-scheme: light dark", "color-scheme: normal", "color-scheme: only light"}) {
      for (GMARK_CSS_Color_Scheme pref : {L, D}) {
        GMARK_CSS_Environment env = gmark_css_environment_default();
        env.color_scheme = pref;
        Context ctx(R(), &env);
        Block rb(R(), root), cb(R(), std::string(leaf) + (*leaf ? "; " : "") + "color: light-dark(red, blue)");
        Style rs, ls;
        rs.compute(ctx, &rb);
        ls.compute(ctx, &cb, &rs);
        GMARK_CSS_Used_Color_Scheme u{};
        ASSERT_EQ(gmark_css_computed_used_color_scheme(ls.s, &u), GMARK_CSS_OK);
        EXPECT_EQ(ls.value("color"), u.scheme == D ? "rgb(0, 0, 255)" : "rgb(255, 0, 0)") << "root {" << root << "} leaf {" << leaf << "} pref " << (pref == D ? "dark" : "light");
      }
    }
  }
}

TEST(CssUsedColorScheme, ANullArgumentIsInvalid) {
  GMARK_CSS_Used_Color_Scheme u{};
  Context ctx(R());
  Block b(R(), "");
  Style s;
  s.compute(ctx, &b);
  EXPECT_EQ(gmark_css_computed_used_color_scheme(nullptr, &u), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_computed_used_color_scheme(s.s, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_computed_page_color_scheme(nullptr, &u), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_computed_page_color_scheme(s.s, nullptr), GMARK_CSS_E_INVALID);
}

/* "page's supported color schemes": a root whose `color-scheme` is `normal` takes what the page says outside its sheets (GMARK_CSS_Environment::page_color_schemes). */
TEST(CssUsedColorScheme, ARootThatSaysNothingTakesWhatThePageSupports) {
  auto used = [](GMARK_CSS_Page_Color_Schemes schemes, GMARK_CSS_Color_Scheme preference, const char * root_decl) {
    GMARK_CSS_Environment env = gmark_css_environment_default();
    env.color_scheme = preference;
    env.page_color_schemes = schemes;
    Context ctx(R(), &env);
    Block rb(R(), root_decl);
    Style root;
    root.compute(ctx, &rb);
    GMARK_CSS_Used_Color_Scheme u{};
    EXPECT_EQ(gmark_css_computed_used_color_scheme(root.s, &u), GMARK_CSS_OK);
    return u;
  };
  EXPECT_EQ(used(GMARK_CSS_PAGE_SCHEMES_DARK, L, "").scheme, D);
  EXPECT_EQ(used(GMARK_CSS_PAGE_SCHEMES_DARK, L, "color-scheme: normal").scheme, D);
  EXPECT_FALSE(used(GMARK_CSS_PAGE_SCHEMES_DARK, L, "").defaulted);
  EXPECT_EQ(used(GMARK_CSS_PAGE_SCHEMES_LIGHT_DARK, D, "").scheme, D);
  EXPECT_EQ(used(GMARK_CSS_PAGE_SCHEMES_DARK_LIGHT, L, "").scheme, L);
  EXPECT_EQ(used(GMARK_CSS_PAGE_SCHEMES_DARK, L, "color-scheme: light").scheme, L) << "the root's own support";
  EXPECT_EQ(used(GMARK_CSS_PAGE_SCHEMES_NONE, D, "").scheme, L);
}

TEST(CssUsedColorScheme, PrefersColorSchemeReflectsAPageOfOneScheme) {
  struct Row { GMARK_CSS_Color_Scheme user; GMARK_CSS_Page_Color_Schemes page; GMARK_CSS_Mq_Scheme want; };
  const Row rows[] = {
    {GMARK_CSS_SCHEME_LIGHT, GMARK_CSS_PAGE_SCHEMES_NONE, GMARK_CSS_MQ_SCHEME_LIGHT},
    {GMARK_CSS_SCHEME_LIGHT, GMARK_CSS_PAGE_SCHEMES_DARK, GMARK_CSS_MQ_SCHEME_DARK},
    {GMARK_CSS_SCHEME_DARK, GMARK_CSS_PAGE_SCHEMES_LIGHT, GMARK_CSS_MQ_SCHEME_LIGHT},
    {GMARK_CSS_SCHEME_DARK, GMARK_CSS_PAGE_SCHEMES_LIGHT_DARK, GMARK_CSS_MQ_SCHEME_DARK},
    {GMARK_CSS_SCHEME_LIGHT, GMARK_CSS_PAGE_SCHEMES_DARK_LIGHT, GMARK_CSS_MQ_SCHEME_LIGHT},
  };
  for (const Row & row : rows) {
    GMARK_CSS_Environment env = gmark_css_environment_default();
    env.color_scheme = row.user;
    env.page_color_schemes = row.page;
    EXPECT_EQ(gmark_css_media_environment_default(&env).prefers_color_scheme, row.want) << row.user << " " << row.page;
  }
}
