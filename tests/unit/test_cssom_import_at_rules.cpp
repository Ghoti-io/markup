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
 * The at-rules of the sheets a style sheet imports, in a CSSOM document: `@keyframes`, `@property`, `@function` and `@mixin` rules (and the private registrations) take part as the
 * style rules of those sheets do - under the `@import`'s conditions, in its layer, before the importing sheet's own rules. What `disabled` does to an imported sheet is what Chromium 156 and
 * Firefox 158 do: nothing.
 */

#include <memory>
#include <string>

#include <gtest/gtest.h>

#include "../cssom_computed_test_support.h"

using namespace cc;
using cod::Importer;

namespace {

std::string page(const std::string & css) {
  return "<!DOCTYPE html><html><head><style id=s>" + css + "</style></head><body><div id=t></div></body></html>";
}

/// A page whose `<style>` sheet imports from the table, with a timeline for its animations.
struct Imp {
  Importer imp;
  Layout layout;
  std::unique_ptr<Cs> m;
  Imp(const std::map<std::string, std::string> & table, const std::string & css) {
    imp.table = table;
    layout.timeline = true;
    m = std::make_unique<Cs>(page(css), [&](GMARK_CSSOM_Config & c) {
      imp.install(c);
      layout.install(c);
    });
  }
  std::string value(const std::string & property) {
    return m->value("#t", property);
  }
  GMARK_CSSOM_Sheet * top() {
    return m->sheet(m->el("#s"));
  }
  /// The sheet of the `@import` at `index` of `sheet`, retained.
  static GMARK_CSSOM_Sheet * imported(GMARK_CSSOM_Sheet * sheet, size_t index) {
    const GMARK_CSSOM_Rule_List * list = nullptr;
    EXPECT_EQ(gmark_cssom_sheet_rules(sheet, &list), GMARK_CSS_OK);
    cod::Rule r = cod::at(list, index);
    GMARK_CSSOM_Sheet * out = nullptr;
    EXPECT_EQ(gmark_cssom_import_rule_sheet(r.r, &out), GMARK_CSS_OK);
    return out;
  }
};

const char * kAll = "@keyframes k { from, to { gap: 7px } }"
                    "@property --p { syntax: \"<length>\"; inherits: false; initial-value: 5px }"
                    "@function --f() { result: 33px; }";

}  // namespace

TEST(CssomImportAtRules, KeyframesPropertiesAndFunctionsOfAnImportedSheetApply) {
  Imp w({{"a.css", kAll}}, std::string("@import 'a.css'; #t { animation: k 10s paused; margin-top: --f(); --q: var(--p) }"));
  EXPECT_EQ(w.value("column-gap"), "7px");
  EXPECT_EQ(w.value("--p"), "5px");
  EXPECT_EQ(w.value("--q"), "5px");
  EXPECT_EQ(w.value("margin-top"), "33px");
  const GMARK_CSS_At_Property_Set * props = nullptr;
  bool applied = false;
  ASSERT_EQ(gmark_cssom_document_property_rules(w.m->d(), &props, &applied), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_at_property_count(props), 1u);
}

TEST(CssomImportAtRules, TheyApplyThroughAChainOfImportsAndAChangeInAnyOfThemIsSeen) {
  Imp w({{"a.css", "@import 'b.css';"}, {"b.css", kAll}}, "@import 'a.css'; #t { animation: k 10s paused; margin-top: --f() }");
  EXPECT_EQ(w.value("column-gap"), "7px");
  EXPECT_EQ(w.value("--p"), "5px");
  EXPECT_EQ(w.value("margin-top"), "33px");
  GMARK_CSSOM_Sheet * top = w.top();
  GMARK_CSSOM_Sheet * a = Imp::imported(top, 0);
  GMARK_CSSOM_Sheet * b = Imp::imported(a, 0);
  ASSERT_NE(b, nullptr);
  gmark_cssom_sheet_set_origin_clean(b, true);
  const char * rules[] = {"@keyframes k { from, to { gap: 8px } }", "@property --p { syntax: \"<length>\"; inherits: false; initial-value: 6px }", "@function --f() { result: 34px; }"};
  for (const char * rule : rules) {
    const GMARK_CSSOM_Rule_List * list = nullptr;
    ASSERT_EQ(gmark_cssom_sheet_rules(b, &list), GMARK_CSS_OK);
    ASSERT_EQ(cod::insert_rule(b, rule, gmark_cssom_rule_list_length(list)).st, GMARK_CSS_OK) << rule;
  }
  EXPECT_EQ(w.value("column-gap"), "8px");
  EXPECT_EQ(w.value("--p"), "6px");
  EXPECT_EQ(w.value("margin-top"), "34px");
  gmark_cssom_sheet_release(b);
  gmark_cssom_sheet_release(a);
  gmark_cssom_sheet_release(top);
}

TEST(CssomImportAtRules, TheImportingSheetsOwnRulesComeAfterTheImportedOnes) {
  Imp w({{"a.css", kAll}}, "@import 'a.css'; @keyframes k { from, to { gap: 1px } } @property --p { syntax: \"<length>\"; inherits: false; initial-value: 2px }"
                           "@function --f() { result: 3px; } #t { animation: k 10s paused; margin-top: --f() }");
  EXPECT_EQ(w.value("column-gap"), "1px");
  EXPECT_EQ(w.value("--p"), "2px");
  EXPECT_EQ(w.value("margin-top"), "3px");
}

TEST(CssomImportAtRules, AnImportsConditionsDecideWhetherTheyTakePart) {
  for (const char * condition : {"print", "supports(display: nothing-at-all)", "(max-width: 1px)"}) {
    Imp w({{"a.css", kAll}}, std::string("@import 'a.css' ") + condition + "; #t { animation: k 10s paused; margin-top: --f() }");
    EXPECT_EQ(w.value("column-gap"), "normal") << condition;
    EXPECT_EQ(w.value("--p"), "") << condition;
    EXPECT_EQ(w.value("margin-top"), "0px") << condition;
  }
  Imp on({{"a.css", kAll}}, "@import 'a.css' supports(display: grid) screen; #t { animation: k 10s paused }");
  EXPECT_EQ(on.value("column-gap"), "7px");
  EXPECT_EQ(on.value("--p"), "5px");
}

TEST(CssomImportAtRules, AnImportsLayerOrdersThemAgainstTheOthers) {
  const std::string low = "@keyframes k { from, to { gap: 1px } } @property --p { syntax: \"<length>\"; inherits: false; initial-value: 1px } @function --f() { result: 1px; }";
  const std::string use = " #t { animation: k 10s paused; margin-top: --f() }";
  const std::string later = "@layer high { @keyframes k { from, to { gap: 2px } } @property --p { syntax: \"<length>\"; inherits: false; initial-value: 2px } @function --f() { result: 2px; } }";
  struct Case {
    const char * sheet;
    const char * want;
    const char * why;
  };
  const Case cases[] = {
      /* the layer of an import is where the rules after it can be weaker than it */
      {"@layer high, low; @import 'a.css' layer(low);", "1px", "`low` is declared after `high`, so it is the stronger"},
      {"@layer low, high; @import 'a.css' layer(low);", "2px", "`high` is the stronger"},
      {"@import 'a.css' layer(low);", "2px", "`high` is declared after the import's layer"},
      {"@import 'a.css' layer;", "2px", "an anonymous layer, declared first"},
      {"@import 'a.css';", "1px", "unlayered over layered"},
      {"@import 'missing.css' layer(high); @import 'a.css' layer(low);", "1px", "an import with no sheet still declares its layer: `low` is after `high`"},
      {"@import 'missing.css' layer(high) print; @import 'a.css' layer(low);", "2px", "...unless its conditions are false"},
      /* a statement after the imports does not order the layers before them */
      {"@import 'a.css' layer(low); @layer high, low;", "2px", "the import declared `low` first"},
  };
  for (const Case & c : cases) {
    Imp w({{"a.css", low}}, std::string(c.sheet) + later + use);
    EXPECT_EQ(w.value("column-gap"), c.want) << c.sheet << " " << c.why;
    EXPECT_EQ(w.value("--p"), c.want) << c.sheet << " " << c.why;
    EXPECT_EQ(w.value("margin-top"), c.want) << c.sheet << " " << c.why;
  }
}

TEST(CssomImportAtRules, DisablingAnImportedSheetChangesNothing) {
  Imp w({{"a.css", std::string(kAll) + "#t { color: rgb(1, 2, 3) }"}}, "@import 'a.css'; #t { animation: k 10s paused; margin-top: --f() }");
  GMARK_CSSOM_Sheet * top = w.top();
  GMARK_CSSOM_Sheet * a = Imp::imported(top, 0);
  ASSERT_EQ(gmark_cssom_sheet_set_disabled(a, true, nullptr), GMARK_CSS_OK);
  EXPECT_TRUE(gmark_cssom_sheet_disabled(a));
  EXPECT_EQ(w.value("color"), "rgb(1, 2, 3)");
  EXPECT_EQ(w.value("column-gap"), "7px");
  EXPECT_EQ(w.value("--p"), "5px");
  EXPECT_EQ(w.value("margin-top"), "33px");
  /* the importing sheet's flag takes all of it away */
  ASSERT_EQ(gmark_cssom_sheet_set_disabled(top, true, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(w.value("color"), "canvastext");
  EXPECT_EQ(w.value("column-gap"), "normal");
  EXPECT_EQ(w.value("--p"), "");
  gmark_cssom_sheet_release(a);
  gmark_cssom_sheet_release(top);
}

TEST(CssomImportAtRules, AnImportedSheetsMixinsFollowTheImportsConditionsAndLayer) {
  const std::string mixin = "@mixin --m() { --out: imported; }";
  Imp plain({{"a.css", mixin}}, "@import 'a.css'; #t { @apply --m; }");
  EXPECT_EQ(plain.value("--out"), "imported");
  Imp print({{"a.css", mixin}}, "@import 'a.css' print; #t { @apply --m; }");
  EXPECT_EQ(print.value("--out"), "");
  Imp layered({{"a.css", mixin}}, "@import 'a.css' layer(low); @layer high { @mixin --m() { --out: own; } } #t { @apply --m; }");
  EXPECT_EQ(layered.value("--out"), "own");
  Imp stronger({{"a.css", mixin}}, "@layer own, imported; @import 'a.css' layer(imported); @layer own { @mixin --m() { --out: own; } } #t { @apply --m; }");
  EXPECT_EQ(stronger.value("--out"), "imported");
}

TEST(CssomImportAtRules, APrivateRegistrationInAnImportedSheetIsMade) {
  Imp w({{"a.css", "#t { @private { @property --x { syntax: \"<length>\"; inherits: false; initial-value: 4px } } --out: var(--x); }"}}, "@import 'a.css';");
  EXPECT_EQ(w.value("--out"), "4px");
}

TEST(CssomImportAtRules, AnAllocationFailureReadingThemIsAStatusAndLeavesTheNextReadToAnswer) {
  FaultAllocator fa;
  long refused = 0;
  bool done = false;
  for (size_t n = 1; n < 6000 && !done; n += n < 400 ? 1 : 7) {
    fa.disarm();
    Importer imp;
    imp.table["a.css"] = std::string(kAll) + "@mixin --m() { --out: mixed; }";
    imp.table["b.css"] = "@private { --hidden: 1px; } @layer inner { @keyframes j { to { gap: 1px } } }";
    Cs m(page("@layer first; @import 'a.css' layer(low); @import 'b.css'; #t { animation: k 10s paused; margin-top: --f(); @apply --m; }"),
        [&](GMARK_CSSOM_Config & c) { imp.install(c); }, &fa.alloc);
    fa.arm(n);
    const GMARK_CSS_Rule_Index * index = nullptr;
    const GMARK_CSS_Status st = gmark_cssom_document_index(m.d(), &index);
    const bool failed = fa.failed;
    fa.disarm();
    if (!failed) {
      ASSERT_EQ(st, GMARK_CSS_OK);
      done = true;
    }
    else if (st != GMARK_CSS_OK) {
      EXPECT_EQ(st, GMARK_CSS_E_OOM) << n;
      refused++;
    }
    EXPECT_EQ(m.value("#t", "--p"), "5px") << n;
    EXPECT_EQ(m.value("#t", "margin-top"), "33px") << n;
    EXPECT_EQ(m.value("#t", "--out"), "mixed") << n;
    if (::testing::Test::HasFailure()) {
      break;
    }
  }
  EXPECT_TRUE(done);
  EXPECT_GT(refused, 20);
}
