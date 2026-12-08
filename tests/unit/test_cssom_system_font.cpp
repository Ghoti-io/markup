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
 * The system fonts of `font` (CSS Fonts 4, `<system-font-family-name>`): what a declaration of one serializes as, what it computes to with and without the caller's `system_font`
 * (css_element.h), inheritance, the cascade, substitution, animation and transition, and the notice that the answer changed.
 */

#include <limits>
#include <string>

#include <gtest/gtest.h>

#include "../cssom_computed_test_support.h"

using namespace cc;

namespace {

const char * const kNames[] = {"caption", "icon", "menu", "message-box", "small-caption", "status-bar"};

std::string html(const std::string & css, const std::string & body = "<div id=t><span id=c>x</span></div>") {
  return "<!DOCTYPE html><html><head><style>" + css + "</style></head><body>" + body + "</body></html>";
}

/// The platform: a size that says which font was asked for, and every field set when `full`.
struct Platform {
  double base = 10;
  bool answer = true;
  bool full = false;
  size_t calls = 0;
  GMARK_CSS_System_Font_Description fixed{};
  bool use_fixed = false;
  GMARK_CSS_Environment env = gmark_css_environment_default();

  Platform() {
    env.user = this;
    env.system_font = &Platform::font;
  }
  static bool font(void * user, GMARK_CSS_System_Font which, GMARK_CSS_System_Font_Description * out) {
    Platform * self = static_cast<Platform *>(user);
    self->calls++;
    if (self->use_fixed) {
      *out = self->fixed;
      return self->answer;
    }
    out->family.data = "Platform Sans, system-ui";
    out->family.length = std::strlen(out->family.data);
    out->size_px = self->base + static_cast<int>(which);
    if (self->full) {
      out->weight = 600;
      out->width_percent = 87.5;
      out->line_height_px = 18.25;
      out->style = GMARK_CSS_SYSTEM_FONT_ITALIC;
    }
    return self->answer;
  }
  std::function<void(GMARK_CSSOM_Config &)> install() {
    return [this](GMARK_CSSOM_Config & c) { c.environment = &env; };
  }
};

std::string longhands(const Cs & p, const char * selector) {
  std::string out;
  for (const char * name : {"font-family", "font-size", "font-weight", "font-stretch", "font-style", "font-variant-caps", "line-height"}) {
    out += (out.empty() ? "" : " | ") + p.value(selector, name);
  }
  return out;
}

/// The inline style of an element.
struct Inline {
  Decl decl;
  Inline(const Cs & p, const char * selector) {
    const GMARK_CSSOM_Attribute_Binding binding = gmark_cssom_markup_inline_binding();
    EXPECT_EQ(gmark_cssom_inline_style(p.d(), p.el(selector), &binding, &decl.d), GMARK_CSS_OK);
  }
  GMARK_CSSOM_Decl * d() const {
    return decl.d;
  }
};

/* css/css-fonts/system-fonts-serialization.tentative.html: the keyword serializes as it is, every longhand is set and serializes as the empty string. */
TEST(CssomSystemFont, ADeclarationSetsEveryLonghandAndSerializesAsTheKeyword) {
  Cs p(html(""));
  Inline s(p, "#t");
  ASSERT_EQ(set_text(s.d(), "font: initial").st, GMARK_CSS_OK);
  const std::vector<std::string> all = names(s.d());
  ASSERT_GT(all.size(), 10u);
  for (const char * name : kNames) {
    ASSERT_EQ(set_text(s.d(), "").st, GMARK_CSS_OK);
    ASSERT_EQ(set(s.d(), "font", name).o.kind, GMARK_CSSOM_CHANGED) << name;
    EXPECT_EQ(get(s.d(), "font"), name);
    EXPECT_EQ(text_of(s.d()), std::string("font: ") + name + ";");
    EXPECT_EQ(names(s.d()), all);
    for (const std::string & longhand : all) {
      EXPECT_EQ(get(s.d(), longhand), "") << name << " " << longhand;
    }
    EXPECT_EQ(get(s.d(), "font-variant"), "") << "css/cssom/font-variant-shorthand-serialization.html";
  }
  ASSERT_EQ(set_text(s.d(), "FONT:  CaPtIoN !important").st, GMARK_CSS_OK);
  EXPECT_EQ(text_of(s.d()), "font: caption !important;");
  EXPECT_EQ(set(s.d(), "font-size", "menu").o.kind, GMARK_CSSOM_IGNORED_INVALID_VALUE) << "only the shorthand takes a system font";
  ASSERT_EQ(set(s.d(), "font-family", "menu").o.kind, GMARK_CSSOM_CHANGED) << "in font-family the word is a family name";
  EXPECT_EQ(get(s.d(), "font-family"), "menu");
}

/* No platform: "or substitute a user agent default font" (CSS Fonts 4). */
TEST(CssomSystemFont, WithoutACallbackEveryLonghandIsInitial) {
  Cs p(html("body { font: italic 700 30px/40px fantasy } #t { font-kerning: none; font: menu }"));
  EXPECT_EQ(longhands(p, "#t"), "serif | 16px | 400 | 100% | normal | normal | normal");
  EXPECT_EQ(p.value("#t", "font-kerning"), "auto") << "a property font resets";
  EXPECT_EQ(p.value("#t", "font"), "16px serif");
  static GMARK_CSS_Environment env;
  env = gmark_css_environment_default();
  env.default_font_family = "Verdana, sans-serif";
  env.default_font_size = 13;
  for (const char * name : kNames) {
    Cs q(html(std::string("#t { font: bold 30px fantasy; font: ") + name + " }"), [](GMARK_CSSOM_Config & c) { c.environment = &env; });
    EXPECT_EQ(longhands(q, "#t"), "Verdana, sans-serif | 13px | 400 | 100% | normal | normal | normal") << name;
  }
  Platform none;
  none.answer = false;
  Cs r(html("#t { font: menu }"), none.install());
  EXPECT_EQ(longhands(r, "#t"), "serif | 16px | 400 | 100% | normal | normal | normal") << "what an answer of false wrote is not used";
}

TEST(CssomSystemFont, TheCallbackDecidesEachKeyword) {
  Platform platform;
  platform.full = true;
  for (size_t i = 0; i < GMARK_CSS_SYSTEM_FONT_COUNT; i++) {
    Cs p(html(std::string("#t { font-kerning: none; font: ") + kNames[i] + " }"), platform.install());
    EXPECT_EQ(longhands(p, "#t"), "Platform Sans, system-ui | " + std::to_string(10 + i) + "px | 600 | 87.5% | italic | normal | 18.25px") << kNames[i];
    EXPECT_EQ(p.value("#t", "font-kerning"), "auto");
  }
}

TEST(CssomSystemFont, AFieldLeftZeroIsInitialAndAnObliqueAngleIsKept) {
  Platform platform;
  platform.use_fixed = true;
  platform.fixed.style = GMARK_CSS_SYSTEM_FONT_OBLIQUE;
  platform.fixed.oblique_degrees = -12.5;
  Cs p(html("#t { font: menu }"), platform.install());
  EXPECT_EQ(longhands(p, "#t"), "serif | 16px | 400 | 100% | oblique -12.5deg | normal | normal");
}

TEST(CssomSystemFont, AnAnswerOutOfRangeFailsTheReadAndNamesTheCallback) {
  const auto fails = [](const std::function<void(GMARK_CSS_System_Font_Description &)> & spoil) {
    Platform platform;
    platform.use_fixed = true;
    spoil(platform.fixed);
    Cs p(html("#t { font: menu }"), platform.install());
    Decl x = p.computed("#t");
    size_t n = 0;
    const GMARK_CSS_Status st = gmark_cssom_decl_length(x.d, &n);
    GMARK_CSSOM_Computed_Failure f;
    std::memset(&f, 0, sizeof f);
    EXPECT_EQ(gmark_cssom_computed_failure(p.d(), &f), GMARK_CSS_OK);
    return st == GMARK_CSS_E_INVALID && std::string(f.callback) == "system_font";
  };
  EXPECT_TRUE(fails([](GMARK_CSS_System_Font_Description & d) { d.size_px = -1; }));
  EXPECT_TRUE(fails([](GMARK_CSS_System_Font_Description & d) { d.size_px = std::numeric_limits<double>::quiet_NaN(); }));
  EXPECT_TRUE(fails([](GMARK_CSS_System_Font_Description & d) { d.line_height_px = std::numeric_limits<double>::infinity(); }));
  EXPECT_TRUE(fails([](GMARK_CSS_System_Font_Description & d) { d.width_percent = -5; }));
  EXPECT_TRUE(fails([](GMARK_CSS_System_Font_Description & d) { d.weight = 0.5; }));
  EXPECT_TRUE(fails([](GMARK_CSS_System_Font_Description & d) { d.weight = 1001; }));
  EXPECT_TRUE(fails([](GMARK_CSS_System_Font_Description & d) { d.style = static_cast<GMARK_CSS_System_Font_Style>(7); }));
  EXPECT_TRUE(fails([](GMARK_CSS_System_Font_Description & d) { d.style = GMARK_CSS_SYSTEM_FONT_OBLIQUE; d.oblique_degrees = 91; }));
  EXPECT_TRUE(fails([](GMARK_CSS_System_Font_Description & d) { d.family = {"inherit", 7}; }));
  EXPECT_TRUE(fails([](GMARK_CSS_System_Font_Description & d) { d.family = {"a, 12px", 7}; }));
  EXPECT_TRUE(fails([](GMARK_CSS_System_Font_Description & d) { d.family = {"var(--x)", 8}; }));
  EXPECT_TRUE(fails([](GMARK_CSS_System_Font_Description & d) { d.family = {"", 0}; }));
}

TEST(CssomSystemFont, ComputedValuesInheritAndAreWhatEmIsOf) {
  Platform platform;
  Cs p(html("#t { font: menu; width: 2em; text-indent: 1em } #c { font-size: 50%; width: 2em; display: block }"), platform.install());
  EXPECT_EQ(p.value("#t", "width"), "24px");
  EXPECT_EQ(p.value("#c", "font-family"), "Platform Sans, system-ui");
  EXPECT_EQ(p.value("#c", "font-size"), "6px");
  EXPECT_EQ(p.value("#c", "width"), "12px");
}

TEST(CssomSystemFont, TheLonghandsCascadeLikeAnyOthers) {
  Platform platform;
  platform.full = true;
  Cs p(html("#t { font-weight: 100; font: menu; font-size: 40px; font-style: normal !important } #t { font-style: italic }"), platform.install());
  EXPECT_EQ(longhands(p, "#t"), "Platform Sans, system-ui | 40px | 600 | 87.5% | normal | normal | 18.25px");
  Cs q(html("#t { font: menu !important } #t { font-size: 40px }"), platform.install());
  EXPECT_EQ(q.value("#t", "font-size"), "12px");
}

TEST(CssomSystemFont, ASubstitutionMayGiveASystemFont) {
  Platform platform;
  Cs p(html("#t { --f: MENU; font: var(--f) } #c { font: var(--absent, icon) }"), platform.install());
  EXPECT_EQ(p.value("#t", "font-size"), "12px");
  EXPECT_EQ(p.value("#c", "font-size"), "11px");
  Cs q(html("#t { --f: menu; font-size: var(--f) } body { font-size: 30px }"), platform.install());
  EXPECT_EQ(q.value("#t", "font-size"), "30px") << "invalid at computed-value time in a longhand";
}

/* css/css-fonts/system-fonts-serialization.tentative.html, "Other longhands still work after setting": the element is styled by the declaration, not by what the attribute can say. */
TEST(CssomSystemFont, ALonghandSetAfterASystemFontLeavesTheOthersAsTheyWere) {
  Platform platform;
  platform.full = true;
  Cs p(html(""), platform.install());
  Inline s(p, "#t");
  ASSERT_EQ(set(s.d(), "font", "menu").o.kind, GMARK_CSSOM_CHANGED);
  const std::string before = longhands(p, "#t");
  ASSERT_EQ(set(s.d(), "font-size", "40px").o.kind, GMARK_CSSOM_CHANGED);
  EXPECT_EQ(get(s.d(), "font"), "");
  EXPECT_EQ(get(s.d(), "font-family"), "");
  EXPECT_EQ(longhands(p, "#t"), "Platform Sans, system-ui | 40px | 600 | 87.5% | italic | normal | 18.25px");
  EXPECT_NE(before, longhands(p, "#t"));
  ASSERT_EQ(set(s.d(), "font", "menu").o.kind, GMARK_CSSOM_CHANGED);
  EXPECT_EQ(longhands(p, "#t"), before);
}

/* css/css-fonts/parsing/font-variant-serialization.html: a longhand of `font-variant` set after a system font is what `font-variant` says; the others are known to be initial. */
TEST(CssomSystemFont, FontVariantIsWrittenFromALonghandSetAfterASystemFont) {
  Cs p(html(""));
  Inline s(p, "#t");
  ASSERT_EQ(set(s.d(), "font", "menu").o.kind, GMARK_CSSOM_CHANGED);
  EXPECT_EQ(get(s.d(), "font-variant"), "");
  ASSERT_EQ(set(s.d(), "font-variant-numeric", "tabular-nums").o.kind, GMARK_CSSOM_CHANGED);
  EXPECT_EQ(get(s.d(), "font-variant"), "tabular-nums");
  EXPECT_NE(text_of(s.d()).find("font-variant: tabular-nums;"), std::string::npos) << text_of(s.d());
  EXPECT_EQ(get(s.d(), "font-variant-caps"), "") << "the longhand itself is still pending";
  EXPECT_EQ(get(s.d(), "font"), "");
  ASSERT_EQ(set(s.d(), "font-variant", "tabular-nums").st, GMARK_CSS_OK);
  EXPECT_EQ(get(s.d(), "font-variant"), "tabular-nums");
  EXPECT_EQ(get(s.d(), "font-variant-caps"), "normal");
  // a var() gives no such knowledge
  ASSERT_EQ(set_text(s.d(), "font: var(--f); font-variant-numeric: tabular-nums").st, GMARK_CSS_OK);
  EXPECT_EQ(get(s.d(), "font-variant"), "");
}

TEST(CssomSystemFont, ADocumentThatKeptAStyleIsToldTheAnswerChanged) {
  Platform platform;
  Cs p(html("#t { font: menu }"), platform.install());
  uint64_t first = 0, second = 0;
  EXPECT_EQ(p.value("#t", "font-size"), "12px");
  ASSERT_EQ(gmark_cssom_document_computed_style_document_version(p.d(), &first), GMARK_CSS_OK);
  platform.base = 20;
  EXPECT_EQ(p.value("#t", "font-size"), "12px") << "the document cannot see the platform";
  gmark_cssom_document_environment_changed(p.d());
  ASSERT_EQ(gmark_cssom_document_computed_style_document_version(p.d(), &second), GMARK_CSS_OK);
  EXPECT_NE(first, second);
  EXPECT_EQ(p.value("#t", "font-size"), "22px");
  gmark_cssom_document_environment_changed(nullptr);
}

TEST(CssomSystemFont, AnAnimationToASystemFontInterpolatesItsValues) {
  Platform platform;
  platform.use_fixed = true;
  platform.fixed.size_px = 20;
  platform.fixed.weight = 900;
  Layout layout;
  layout.timeline = true;
  layout.now = 5000;
  Cs p(html("@keyframes k { from { font: 100 10px serif } to { font: menu } } #t { animation: k 10s linear both }"), [&](GMARK_CSSOM_Config & c) {
    c.environment = &platform.env;
    layout.install(c);
  });
  EXPECT_EQ(p.value("#t", "font-size"), "15px");
  EXPECT_EQ(p.value("#t", "font-weight"), "500");
}

/* A rule no mutation has touched, and an inline declaration edited through the object, keep what their text cannot say: a longhand pending from a shorthand beside one set after it.
   The same holds of a shorthand that holds var(). */
TEST(CssomSystemFont, AShorthandPendingBesideALaterLonghandKeepsTheOtherLonghands) {
  Platform platform;
  Cs p(html("#t { --m: 7px; margin: var(--m); margin-top: 1px; font: menu; font-size: 40px } @media all { #c { --m: 3px; margin: var(--m); margin-left: 1px } }"), platform.install());
  EXPECT_EQ(p.value("#t", "margin-top"), "1px");
  EXPECT_EQ(p.value("#t", "margin-left"), "7px");
  EXPECT_EQ(p.value("#t", "font-family"), "Platform Sans, system-ui");
  EXPECT_EQ(p.value("#t", "font-size"), "40px");
  EXPECT_EQ(p.value("#c", "margin-top"), "3px");
  EXPECT_EQ(p.value("#c", "margin-left"), "1px");
  Cs q(html(""));
  Inline s(q, "#t");
  ASSERT_EQ(set(s.d(), "--m", "7px").o.kind, GMARK_CSSOM_CHANGED);
  ASSERT_EQ(set(s.d(), "margin", "var(--m)").o.kind, GMARK_CSSOM_CHANGED);
  ASSERT_EQ(set(s.d(), "margin-top", "1px", "important").o.kind, GMARK_CSSOM_CHANGED);
  EXPECT_EQ(q.value("#t", "margin-top"), "1px");
  EXPECT_EQ(q.value("#t", "margin-left"), "7px");
  /* removing a longhand removes it alone */
  ASSERT_EQ(remove(s.d(), "margin-left").st, GMARK_CSS_OK);
  EXPECT_EQ(q.value("#t", "margin-left"), "0px");
  EXPECT_EQ(q.value("#t", "margin-right"), "7px");
}

TEST(CssomSystemFont, AStyleThatInheritsASystemFontMovesItsVersionWithTheAnswer) {
  Platform platform;
  platform.use_fixed = true;
  platform.fixed.size_px = 20;
  Cs p(html("#t { font: menu } #c { font-size: 2em }"), platform.install());
  EXPECT_EQ(p.value("#c", "font-size"), "40px");
  GMARK_CSS_Computed_Style * before = nullptr;
  ASSERT_EQ(gmark_cssom_document_computed_style(p.d(), p.handle("#t"), nullptr, 0, &before), GMARK_CSS_OK);
  ASSERT_NE(before, nullptr);
  uint64_t v1 = 0, v2 = 0, v3 = 0;
  ASSERT_EQ(gmark_cssom_document_computed_style_version(p.d(), p.handle("#c"), nullptr, 0, &v1), GMARK_CSS_OK);
  gmark_cssom_document_environment_changed(p.d());
  ASSERT_EQ(gmark_cssom_document_computed_style_version(p.d(), p.handle("#c"), nullptr, 0, &v2), GMARK_CSS_OK);
  EXPECT_EQ(v1, v2) << "the same answer is the same value";
  platform.fixed.size_px = 24;
  gmark_cssom_document_environment_changed(p.d());
  ASSERT_EQ(gmark_cssom_document_computed_style_version(p.d(), p.handle("#c"), nullptr, 0, &v3), GMARK_CSS_OK);
  EXPECT_NE(v2, v3);
  gmark_css_computed_free(before);
}

}  // namespace
