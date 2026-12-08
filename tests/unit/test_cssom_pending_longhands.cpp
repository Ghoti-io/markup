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
 * A longhand left pending by a shorthand (`var()`, a system font) has no text of its own once the shorthand cannot be written (Values 5: it serializes as the empty string). A rule edited
 * through the object model keeps such longhands in the style it computes, as its declaration block holds them.
 */

#include <string>

#include <gtest/gtest.h>

#include "../cssom_computed_test_support.h"

using namespace cc;

namespace {

std::string page(const std::string & css) {
  return "<!DOCTYPE html><html><head><style id=s>" + css + "</style></head><body><div id=t><span id=c>x</span></div></body></html>";
}

/// The page's sheet and the rules of it.
struct Sheeted {
  Cs m;
  GMARK_CSSOM_Sheet * sheet;
  explicit Sheeted(const std::string & css, std::function<void(GMARK_CSSOM_Config &)> config = {}) : m(page(css), config), sheet(m.sheet(m.el("#s"))) {}
  ~Sheeted() {
    gmark_cssom_sheet_release(sheet);
  }
  cod::Rule rule(size_t i) {
    const GMARK_CSSOM_Rule_List * list = nullptr;
    EXPECT_EQ(gmark_cssom_sheet_rules(sheet, &list), GMARK_CSS_OK);
    return cod::at(list, i);
  }
  static cod::Rule child(const cod::Rule & r, size_t i) {
    return cod::at(gmark_cssom_rule_css_rules(r.r), i);
  }
  /// The four margins of an element, top right bottom left.
  std::string margins(const char * selector = "#t") {
    return m.value(selector, "margin-top") + " " + m.value(selector, "margin-right") + " " + m.value(selector, "margin-bottom") + " " + m.value(selector, "margin-left");
  }
};

}  // namespace

TEST(CssomPendingLonghands, ALonghandSetOnAStyleRuleLeavesTheOthersPending) {
  Sheeted p("#t { --m: 7px; margin: var(--m) }");
  cod::Rule r = p.rule(0);
  cod::Decl style = cod::style_of(r.r);
  EXPECT_EQ(p.margins(), "7px 7px 7px 7px");
  ASSERT_EQ(cod::set(style.d, "margin-top", "1px").o.kind, GMARK_CSSOM_CHANGED);
  EXPECT_EQ(cod::css(r.r), "#t { --m: 7px; margin-top: 1px; margin-right: ; margin-bottom: ; margin-left: ; }");
  EXPECT_EQ(p.margins(), "1px 7px 7px 7px");
  ASSERT_EQ(cod::remove(style.d, "margin-left").st, GMARK_CSS_OK);
  EXPECT_EQ(p.margins(), "1px 7px 7px 0px");
}

TEST(CssomPendingLonghands, AnEditElsewhereInTheRuleKeepsThem) {
  Sheeted p("#t { --m: 7px; margin: var(--m); margin-top: 1px }");
  EXPECT_EQ(p.margins(), "1px 7px 7px 7px");
  cod::Rule r = p.rule(0);
  cod::Decl style = cod::style_of(r.r);
  ASSERT_EQ(cod::set(style.d, "color", "rgb(1, 2, 3)", "important").o.kind, GMARK_CSSOM_CHANGED);
  EXPECT_EQ(p.margins(), "1px 7px 7px 7px");
  EXPECT_EQ(p.m.value("#t", "color"), "rgb(1, 2, 3)");
}

TEST(CssomPendingLonghands, NestedRulesNestedDeclarationsAndGroupRulesKeepTheirsInOrder) {
  Sheeted p("@media all { #t { --m: 7px; --p: 3px; margin: var(--m); & span { margin: var(--p) } padding: var(--m); } @supports (display: grid) { #c { gap: var(--p) } } }");
  cod::Rule media = p.rule(0);
  cod::Rule style = Sheeted::child(media, 0);
  cod::Rule nested = Sheeted::child(style, 0);
  cod::Rule after = Sheeted::child(style, 1);
  cod::Rule supports = Sheeted::child(media, 1);
  cod::Rule gap = Sheeted::child(supports, 0);
  ASSERT_EQ(cod::set(cod::style_of(style.r).d, "margin-top", "1px").o.kind, GMARK_CSSOM_CHANGED);
  ASSERT_EQ(cod::set(cod::style_of(nested.r).d, "margin-left", "2px").o.kind, GMARK_CSSOM_CHANGED);
  ASSERT_EQ(cod::set(cod::style_of(after.r).d, "padding-top", "4px").o.kind, GMARK_CSSOM_CHANGED);
  ASSERT_EQ(cod::set(cod::style_of(gap.r).d, "row-gap", "5px").o.kind, GMARK_CSSOM_CHANGED);
  EXPECT_EQ(p.margins(), "1px 7px 7px 7px");
  EXPECT_EQ(p.m.value("#t", "padding-top"), "4px");
  EXPECT_EQ(p.m.value("#t", "padding-left"), "7px");
  EXPECT_EQ(p.margins("#c"), "3px 3px 3px 2px");
  EXPECT_EQ(p.m.value("#c", "row-gap"), "5px");
  EXPECT_EQ(p.m.value("#c", "column-gap"), "3px");
}

TEST(CssomPendingLonghands, ASystemFontAndAllKeepTheirs) {
  Sheeted p("#t { font: menu; width: 9px } #c { width: 5px; all: var(--none, inherit) }");
  cod::Rule r = p.rule(0);
  ASSERT_EQ(cod::set(cod::style_of(r.r).d, "font-size", "40px").o.kind, GMARK_CSSOM_CHANGED);
  EXPECT_EQ(p.m.value("#t", "font-size"), "40px");
  cod::Rule all = p.rule(1);
  ASSERT_EQ(cod::set(cod::style_of(all.r).d, "display", "block", "important").o.kind, GMARK_CSSOM_CHANGED);
  EXPECT_EQ(p.m.value("#c", "display"), "block");
  EXPECT_EQ(p.m.value("#c", "width"), "9px") << cod::css(all.r).substr(0, 200);
  EXPECT_EQ(p.m.value("#t", "font-family"), p.m.value("#c", "font-family"));
}

TEST(CssomPendingLonghands, AKeyframeRuleEditedThroughTheObjectKeepsThem) {
  Layout layout;
  layout.timeline = true;
  Sheeted p("@keyframes k { from, to { margin: var(--m) } } #t { --m: 7px; animation: k 10s paused }", [&](GMARK_CSSOM_Config & c) { layout.install(c); });
  EXPECT_EQ(p.margins(), "7px 7px 7px 7px");
  cod::Rule k = p.rule(0);
  cod::Rule frame = Sheeted::child(k, 0);
  cod::Decl style = cod::style_of(frame.r);
  ASSERT_EQ(cod::set(style.d, "margin-top", "1px").o.kind, GMARK_CSSOM_CHANGED);
  EXPECT_EQ(p.margins(), "1px 7px 7px 7px") << cod::css(k.r);
  ASSERT_EQ(cod::remove(style.d, "margin-left").st, GMARK_CSS_OK);
  EXPECT_EQ(p.margins(), "1px 7px 7px 0px") << cod::css(k.r);
}

TEST(CssomPendingLonghands, AMixinBodyEditedThroughTheObjectKeepsThem) {
  Sheeted p("@mixin --m() { margin: var(--v) } #t { --v: 7px; @apply --m; }");
  EXPECT_EQ(p.margins(), "7px 7px 7px 7px");
  cod::Rule mixin = p.rule(0);
  cod::Rule body = Sheeted::child(mixin, 0);
  ASSERT_TRUE(static_cast<bool>(body));
  ASSERT_EQ(cod::set(cod::style_of(body.r).d, "margin-top", "1px").o.kind, GMARK_CSSOM_CHANGED);
  EXPECT_EQ(p.margins(), "1px 7px 7px 7px") << cod::css(mixin.r);
}

TEST(CssomPendingLonghands, AnImportedSheetsEditedRuleKeepsThem) {
  cod::Importer imp;
  imp.table = {{"a.css", "#t { --m: 7px; margin: var(--m) }"}};
  Sheeted p("@import 'a.css';", [&](GMARK_CSSOM_Config & c) { imp.install(c); });
  cod::Rule import = p.rule(0);
  GMARK_CSSOM_Sheet * a = nullptr;
  ASSERT_EQ(gmark_cssom_import_rule_sheet(import.r, &a), GMARK_CSS_OK);
  ASSERT_NE(a, nullptr);
  gmark_cssom_sheet_set_origin_clean(a, true);
  const GMARK_CSSOM_Rule_List * list = nullptr;
  ASSERT_EQ(gmark_cssom_sheet_rules(a, &list), GMARK_CSS_OK);
  cod::Rule r = cod::at(list, 0);
  ASSERT_EQ(cod::set(cod::style_of(r.r).d, "margin-top", "1px").o.kind, GMARK_CSSOM_CHANGED);
  EXPECT_EQ(p.margins(), "1px 7px 7px 7px");
  gmark_cssom_sheet_release(a);
}

/* The object of a keyframe or an @page rule holds its declarations as text it reads again: the pending longhands stay in it through every edit. */
TEST(CssomPendingLonghands, TheTypedRulesKeepThemInTheObjectThroughEveryEdit) {
  cod::Doc doc;
  cod::Sheet sheet(doc, "@keyframes k { from { margin: var(--m); margin-top: 1px } } @page { margin: var(--m); size: a4 }");
  cod::Rule keyframes = cod::at(sheet.rules(), 0);
  cod::Rule frame = cod::at(gmark_cssom_rule_css_rules(keyframes.r), 0);
  cod::Decl style = cod::style_of(frame.r);
  const std::string kept = "margin-right: ; margin-bottom: ; margin-left: ; margin-top: 1px;";   /* a parsed list: the later declaration goes last */
  EXPECT_EQ(cod::text_of(style.d), kept);
  ASSERT_EQ(cod::set(style.d, "color", "red").o.kind, GMARK_CSSOM_CHANGED);
  EXPECT_EQ(cod::css(frame.r), "0% { " + kept + " color: red; }");
  GMARK_CSSOM_Outcome o;
  ASSERT_EQ(gmark_cssom_rule_set_key_text(frame.r, "50%", 3, &o), GMARK_CSS_OK);
  EXPECT_EQ(cod::css(frame.r), "50% { " + kept + " color: red; }");
  ASSERT_EQ(cod::remove(style.d, "margin-right").st, GMARK_CSS_OK);
  EXPECT_EQ(cod::css(frame.r), "50% { margin-bottom: ; margin-left: ; margin-top: 1px; color: red; }");
  /* a longhand set to a value of its own is not pending any more */
  ASSERT_EQ(cod::set(style.d, "margin-left", "2px").o.kind, GMARK_CSSOM_CHANGED);
  EXPECT_EQ(cod::get(style.d, "margin-left"), "2px");
  cod::Rule page = cod::at(sheet.rules(), 1);
  cod::Decl ps = cod::style_of(page.r);
  ASSERT_EQ(cod::set(ps.d, "margin-top", "1px").o.kind, GMARK_CSSOM_CHANGED);
  ASSERT_EQ(cod::set(ps.d, "size", "a5").o.kind, GMARK_CSSOM_CHANGED);
  ASSERT_EQ(gmark_cssom_rule_set_selector_text(page.r, ":first", 6, &o), GMARK_CSS_OK);
  EXPECT_EQ(cod::css(page.r), "@page :first { margin-top: 1px; margin-right: ; margin-bottom: ; margin-left: ; size: a5; }");
}

/* The same text pending on another shorthand is another value. */
TEST(CssomPendingLonghands, AShorthandOfTheSameTextReplacesAnother) {
  Sheeted p("#t { --b: solid; border: var(--b) }");
  cod::Rule r = p.rule(0);
  cod::Decl style = cod::style_of(r.r);
  ASSERT_EQ(cod::set(style.d, "border-top", "var(--b)").o.kind, GMARK_CSSOM_CHANGED);
  EXPECT_EQ(p.m.value("#t", "border-top-style"), "solid");
  EXPECT_EQ(p.m.value("#t", "border-left-style"), "solid");
}

/* Every allocation of an edit that carries pending longhands, and of the style computed after it: a failure is memory's, and the next read answers. */
TEST(CssomPendingLonghands, AnAllocationFailureIsAStatusAndLeavesTheNextReadToAnswer) {
  const std::string css = "@keyframes k { from, to { padding: var(--m); padding-top: 1px } } #t { --m: 7px; margin: var(--m); animation: k 10s paused; }";
  FaultAllocator fa;
  long refused = 0;
  bool done = false;
  for (size_t n = 1; n < 20000 && !done; n += n < 500 ? 1 : 7) {
    fa.disarm();
    {
      Layout layout;
      layout.timeline = true;
      Cs m(page(css), [&](GMARK_CSSOM_Config & c) { layout.install(c); }, &fa.alloc);
      GMARK_CSSOM_Sheet * sheet = m.sheet(m.el("#s"));
      const GMARK_CSSOM_Rule_List * list = nullptr;
      ASSERT_EQ(gmark_cssom_sheet_rules(sheet, &list), GMARK_CSS_OK);
      cod::Rule keyframes = cod::at(list, 0);
      cod::Rule rule = cod::at(list, 1);
      cod::Rule frame = cod::at(gmark_cssom_rule_css_rules(keyframes.r), 0);
      cod::Decl sd = cod::style_of(rule.r);
      cod::Decl fd = cod::style_of(frame.r);
      EXPECT_EQ(m.value("#t", "padding-left"), "7px");
      fa.arm(n);
      const cod::Result a = cod::set(sd.d, "margin-top", "2px");
      const cod::Result b = cod::set(fd.d, "padding-right", "3px");
      const GMARK_CSS_Rule_Index * index = nullptr;
      const GMARK_CSS_Status st = gmark_cssom_document_index(m.d(), &index);
      GMARK_CSS_Status read = GMARK_CSS_OK;
      if (st == GMARK_CSS_OK) {
        m.computed("#t", nullptr, &read);
      }
      const bool failed = fa.failed;
      fa.disarm();
      for (GMARK_CSS_Status got : {a.st, b.st, st, read}) {
        EXPECT_TRUE(got == GMARK_CSS_OK || got == GMARK_CSS_E_OOM) << n << " " << gmark_css_status_string(got);
        refused += got == GMARK_CSS_E_OOM;
      }
      done = !failed;
      /* an edit that failed changed nothing; make it again, and the style is the whole one */
      ASSERT_EQ(cod::set(sd.d, "margin-top", "2px").st, GMARK_CSS_OK) << n;
      ASSERT_EQ(cod::set(fd.d, "padding-right", "3px").st, GMARK_CSS_OK) << n;
      EXPECT_EQ(m.value("#t", "margin-left"), "7px") << n;
      EXPECT_EQ(m.value("#t", "padding-left"), "7px") << n;
      EXPECT_EQ(m.value("#t", "padding-right"), "3px") << n;
      gmark_cssom_sheet_release(sheet);
    }
    EXPECT_TRUE(fa.live.empty()) << n;
    if (::testing::Test::HasFailure()) {
      break;
    }
  }
  EXPECT_TRUE(done);
  EXPECT_GT(refused, 20);
}
