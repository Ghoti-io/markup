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
 * The at-rules of the sheets registered for the user-agent and user origins, in a CSSOM document: `@keyframes`, `@property` (and the private registrations), `@function`, `@mixin` and
 * `@counter-style`. A name of a later origin wins, whatever the layers (Cascade 5: origin before layer); within an origin the layers decide, then the order of registration. The registered
 * sheet is compiled and immutable, so what it holds takes part until it is taken out.
 */

#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../cssom_computed_test_support.h"

using namespace cc;

namespace {

/// A compiled sheet whose imports come from a table. The tree is freed as soon as the sheet is made: what the sheet needs of it is its own.
struct Registered {
  GMARK_CSS_Sheet * s = nullptr;
  GMARK_CSS_Status status = GMARK_CSS_E_INTERNAL;
  std::map<std::string, std::string> table;
  const GMARK_Allocator * alloc = nullptr;
  explicit Registered(const std::string & text, const std::map<std::string, std::string> & imports = {}, const GMARK_Allocator * a = nullptr, size_t max_bytes = 0) :
      table(imports), alloc(a) {
    status = compile(text, max_bytes, &s);
    if (!a && !max_bytes) {
      EXPECT_EQ(status, GMARK_CSS_OK);
    }
  }
  Registered(const Registered &) = delete;
  Registered & operator=(const Registered &) = delete;
  ~Registered() {
    gmark_css_sheet_free(s);
  }
  GMARK_CSS_Status compile(const std::string & text, size_t max_bytes, GMARK_CSS_Sheet ** out) {
    GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
    po.allocator = alloc;
    GMARK_CSS_Tree * tree = nullptr;
    GMARK_CSS_Status st = gmark_css_parse_stylesheet(text.data(), text.size(), &po, &tree, nullptr);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    GMARK_CSS_Sheet_Options o = gmark_css_sheet_options_default();
    o.allocator = alloc;
    if (max_bytes) {
      o.max_compiled_bytes = max_bytes;
    }
    o.import_user = this;
    o.import = [](void * user, const GMARK_CSS_Import_Request * request) -> GMARK_CSS_Sheet * {
      Registered * self = static_cast<Registered *>(user);
      const auto it = self->table.find(std::string(request->url.data, request->url.length));
      if (it == self->table.end()) {
        return nullptr;
      }
      GMARK_CSS_Sheet * child = nullptr;
      return self->compile(it->second, 0, &child) == GMARK_CSS_OK ? child : nullptr;
    };
    st = gmark_css_sheet_compile(tree, R(), &o, out, nullptr);
    gmark_css_tree_free(tree);
    return st;
  }
};

std::string page(const std::string & css) {
  return "<!DOCTYPE html><html><head><style id=s>" + css + "</style></head><body><div id=t></div></body></html>";
}

struct Doc3 {
  Layout layout;
  std::unique_ptr<Cs> m;
  explicit Doc3(const std::string & css = "", const GMARK_Allocator * alloc = nullptr) {
    layout.timeline = true;
    m = std::make_unique<Cs>(page(css), [&](GMARK_CSSOM_Config & c) { layout.install(c); }, alloc);
  }
  void add(GMARK_CSS_Origin origin, const Registered & r) {
    ASSERT_EQ(gmark_cssom_document_register_sheet(m->d(), origin, r.s, nullptr), GMARK_CSS_OK);
  }
  void remove(const Registered & r) {
    ASSERT_EQ(gmark_cssom_document_unregister_sheet(m->d(), r.s, nullptr), GMARK_CSS_OK);
  }
  std::string value(const std::string & property) {
    return m->value("#t", property);
  }
  /// The first symbol of the counter style of a name ("<none>" for none).
  std::string symbol(const std::string & name, uint64_t * version = nullptr) {
    const GMARK_CSS_Counter_Style * style = nullptr;
    EXPECT_EQ(gmark_cssom_document_counter_style(m->d(), name.data(), name.size(), 0, &style, version), GMARK_CSS_OK);
    if (!style) {
      return "<none>";
    }
    const GMARK_CSS_Counter_Style * from = style->base ? style->base : style;
    return from->symbol_count ? std::string(from->symbols[0].text.data, from->symbols[0].text.length) : std::string("<no symbols>");
  }
};

/// The five kinds of name, all saying `n`.
std::string named(const std::string & n) {
  return "@keyframes k { from, to { gap: " + n + "px } }"
         "@property --p { syntax: \"<length>\"; inherits: false; initial-value: " + n + "px }"
         "@function --f() { result: " + n + "px; }"
         "@mixin --m() { --out: m" + n + "; }"
         "@counter-style c { system: cyclic; symbols: s" + n + "; }";
}

const char * kUse = "#t { animation: k 10s paused; margin-top: --f(); @apply --m; }";

#define EXPECT_ALL(w, n)                                  \
  do {                                                    \
    EXPECT_EQ((w).value("column-gap"), n "px");           \
    EXPECT_EQ((w).value("--p"), n "px");                  \
    EXPECT_EQ((w).value("margin-top"), n "px");           \
    EXPECT_EQ((w).value("--out"), "m" n);                 \
    EXPECT_EQ((w).symbol("c"), "s" n);                    \
  } while (0)

#define EXPECT_NONE(w)                                    \
  do {                                                    \
    EXPECT_EQ((w).value("column-gap"), "normal");         \
    EXPECT_EQ((w).value("--p"), "");                      \
    EXPECT_EQ((w).value("margin-top"), "0px");            \
    EXPECT_EQ((w).value("--out"), "");                    \
    EXPECT_EQ((w).symbol("c"), "<none>");                 \
  } while (0)

}  // namespace

TEST(CssomOriginAtRules, TheNamesOfAUserAgentOrAUserSheetApplyAndGoWithTheSheet) {
  for (const GMARK_CSS_Origin origin : {GMARK_CSS_ORIGIN_USER_AGENT, GMARK_CSS_ORIGIN_USER}) {
    Doc3 w(kUse);
    EXPECT_NONE(w);
    Registered r(named("7"));
    uint64_t before = 0, with = 0, after = 0;
    w.symbol("c", &before);
    w.add(origin, r);
    EXPECT_ALL(w, "7");
    w.symbol("c", &with);
    EXPECT_NE(with, before);
    const GMARK_CSS_At_Property_Set * props = nullptr;
    bool applied = false;
    ASSERT_EQ(gmark_cssom_document_property_rules(w.m->d(), &props, &applied), GMARK_CSS_OK);
    EXPECT_EQ(gmark_css_at_property_count(props), 1u);
    w.remove(r);
    EXPECT_NONE(w);
    w.symbol("c", &after);
    EXPECT_NE(after, with);
  }
}

TEST(CssomOriginAtRules, ALaterOriginWinsWhateverTheOrderOfRegistrationAndTheLayers) {
  const std::string layered = "@layer l {" + named("2") + "}";
  Registered agent(named("1")), user(layered);
  Doc3 w(kUse);
  w.add(GMARK_CSS_ORIGIN_USER, user);
  w.add(GMARK_CSS_ORIGIN_USER_AGENT, agent);
  EXPECT_ALL(w, "2");   /* the user's layered rules over the user agent's unlayered ones */
  Doc3 authored("@layer a {" + named("3") + "}" + kUse);
  authored.add(GMARK_CSS_ORIGIN_USER_AGENT, agent);
  authored.add(GMARK_CSS_ORIGIN_USER, user);
  EXPECT_ALL(authored, "3");
  /* and an origin that is the later one loses nothing to an earlier layer order of the same names */
  Registered agent_layers("@layer x, a;" + std::string("@layer a {") + named("4") + "}");
  Doc3 mixed("@layer a, x; @layer x {" + named("5") + "}" + kUse);
  mixed.add(GMARK_CSS_ORIGIN_USER_AGENT, agent_layers);
  EXPECT_ALL(mixed, "5");
}

TEST(CssomOriginAtRules, WithinAnOriginTheLayersDecideAndThenTheOrderOfRegistration) {
  Registered first(named("1")), second(named("2"));
  Doc3 w(kUse);
  w.add(GMARK_CSS_ORIGIN_USER_AGENT, first);
  w.add(GMARK_CSS_ORIGIN_USER_AGENT, second);
  EXPECT_ALL(w, "2");
  /* a statement of one registered sheet orders the layers of another of its origin */
  Registered order("@layer high, low; p { color: red }");
  Registered order_other("@layer low, high;");
  Registered rules("@layer low {" + named("3") + "} @layer high {" + named("4") + "}");
  Doc3 a(kUse);
  a.add(GMARK_CSS_ORIGIN_USER, order);
  a.add(GMARK_CSS_ORIGIN_USER, rules);
  EXPECT_ALL(a, "3");
  Doc3 b(kUse);
  b.add(GMARK_CSS_ORIGIN_USER, order_other);
  b.add(GMARK_CSS_ORIGIN_USER, rules);
  EXPECT_ALL(b, "4");
  /* unlayered over layered */
  Registered both(named("5") + "@layer l {" + named("6") + "}");
  Doc3 c(kUse);
  c.add(GMARK_CSS_ORIGIN_USER_AGENT, both);
  EXPECT_ALL(c, "5");
  /* a group rule whose condition holds is entered, a layer inside it included */
  Registered grouped("@media screen { @supports (display: grid) { @layer l {" + named("7") + "} } } @media print {" + named("8") + "}");
  Doc3 d(kUse);
  d.add(GMARK_CSS_ORIGIN_USER_AGENT, grouped);
  EXPECT_EQ(d.value("column-gap"), "7px");
  EXPECT_EQ(d.value("--p"), "7px");
  EXPECT_EQ(d.value("margin-top"), "7px");
  EXPECT_EQ(d.symbol("c"), "s7");
}

TEST(CssomOriginAtRules, TheImportsOfARegisteredSheetFollowTheirConditionsAndLayers) {
  struct Case {
    const char * sheet;
    const char * want;
    const char * why;
  };
  const std::string later = "@layer high {" + named("2") + "}";
  const Case cases[] = {
      {"@import 'a.css';", "1", "unlayered over layered"},
      {"@layer high, low; @import 'a.css' layer(low);", "1", "`low` is declared after `high`"},
      {"@layer low, high; @import 'a.css' layer(low);", "2", "`high` is the stronger"},
      {"@import 'a.css' layer;", "2", "an anonymous layer, declared first"},
      {"@import 'missing.css' layer(high); @import 'a.css' layer(low);", "1", "an import with no sheet declares its layer"},
      {"@import 'missing.css' layer(high) print; @import 'a.css' layer(low);", "2", "unless its conditions are false"},
      {"@import 'a.css' print;", "2", "a false media query"},
      {"@import 'a.css' supports(display: nothing-at-all);", "2", "a false supports()"},
      {"@import 'a.css' supports(display: grid) screen;", "1", "both hold"},
      {"@import 'b.css';", "1", "a chain"},
  };
  for (const Case & c : cases) {
    Registered r(std::string(c.sheet) + later, {{"a.css", named("1")}, {"b.css", "@import 'a.css';"}});
    Doc3 w(kUse);
    w.add(GMARK_CSS_ORIGIN_USER_AGENT, r);
    EXPECT_EQ(w.value("column-gap"), std::string(c.want) + "px") << c.why;
    EXPECT_EQ(w.value("--p"), std::string(c.want) + "px") << c.why;
    EXPECT_EQ(w.value("margin-top"), std::string(c.want) + "px") << c.why;
    EXPECT_EQ(w.value("--out"), "m" + std::string(c.want)) << c.why;
    EXPECT_EQ(w.symbol("c"), "s" + std::string(c.want)) << c.why;
  }
  /* the sheet's own rules are after what it imports */
  Registered own("@import 'a.css';" + named("3"), {{"a.css", named("1")}});
  Doc3 w(kUse);
  w.add(GMARK_CSS_ORIGIN_USER, own);
  EXPECT_ALL(w, "3");
}

TEST(CssomOriginAtRules, APrivateRegistrationOfARegisteredSheetIsMade) {
  Registered r("#t { @private { @property --x { syntax: \"<length>\"; inherits: false; initial-value: 4px } } --out: var(--x); }");
  Registered importer("@import 'a.css';", {{"a.css", "#t { @private { @property --y { syntax: \"<length>\"; inherits: false; initial-value: 6px } } --other: var(--y); }"}});
  Doc3 w;
  w.add(GMARK_CSS_ORIGIN_USER_AGENT, r);
  w.add(GMARK_CSS_ORIGIN_USER, importer);
  EXPECT_EQ(w.value("--out"), "4px");
  EXPECT_EQ(w.value("--other"), "6px");
}

TEST(CssomOriginAtRules, ACounterStyleOfTheseOriginsReplacesAPredefinedOneThatMayBe) {
  Registered agent("@counter-style lower-roman { system: cyclic; symbols: u; } @counter-style decimal { system: cyclic; symbols: u; } @counter-style mine { system: extends lower-alpha; }"
                   "@counter-style lower-alpha { system: cyclic; symbols: v; }");
  Doc3 w;
  const std::string roman = w.symbol("lower-roman"), decimal = w.symbol("decimal");
  w.add(GMARK_CSS_ORIGIN_USER_AGENT, agent);
  EXPECT_EQ(w.symbol("lower-roman"), "u");
  EXPECT_EQ(w.symbol("decimal"), decimal) << "a non-overridable name: the rule is ignored";
  EXPECT_EQ(w.symbol("mine"), "v") << "extends sees the document's rule of the name";
  Registered user("@counter-style lower-roman { system: cyclic; symbols: w; }");
  w.add(GMARK_CSS_ORIGIN_USER, user);
  EXPECT_EQ(w.symbol("lower-roman"), "w");
  w.remove(user);
  w.remove(agent);
  EXPECT_EQ(w.symbol("lower-roman"), roman);
}

TEST(CssomOriginAtRules, AChangeOfTheEnvironmentReadsTheRulesAgain) {
  Registered r("@media (max-width: 500px) {" + named("1") + "}");
  Doc3 w(kUse);
  w.add(GMARK_CSS_ORIGIN_USER, r);
  EXPECT_NONE(w);
  cod::Cond narrow(400);
  ASSERT_EQ(gmark_cssom_document_set_conditions(w.m->d(), narrow.c, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(w.value("column-gap"), "1px");
  EXPECT_EQ(w.value("--p"), "1px");
  EXPECT_EQ(w.value("margin-top"), "1px");
  EXPECT_EQ(w.symbol("c"), "s1");
  EXPECT_EQ(w.value("--out"), "m1");
  cod::Cond wide(1280);
  ASSERT_EQ(gmark_cssom_document_set_conditions(w.m->d(), wide.c, nullptr), GMARK_CSS_OK);
  EXPECT_NONE(w);
}

namespace {

/// `$` is where the rules go. With `want` "7" they are read; with "" none is; with "1" the rules of the text's own, which say 1, win or stand alone.
struct Wrapper {
  const char * text;
  const char * want;
};

std::string wrapped(const char * text, const std::string & rules) {
  std::string out(text);
  out.replace(out.find('$'), 1, rules);
  return out;
}

}  // namespace

// css-conditional-5: `@media` and `@supports` (and `@when` and `@else`, one rule of a chain at most) say whether a name-defining rule is there; a container query does not constrain it, and
// `@scope` and `@starting-style` are about style rules. The same of every kind of name and every origin.
TEST(CssomOriginAtRules, WhichGroupRulesConstrainANameDefiningRule) {
  const std::string one = named("1");
  const std::vector<Wrapper> cases = {
      {"@container (min-width: 99999px) { $ }", "7"},
      {"@container nothing (min-width: 1px) { $ }", "7"},
      {"@scope (#nothing) { $ }", "7"},
      {"@starting-style { $ }", "7"},
      {"@media all { $ }", "7"},
      {"@supports (display: block) { $ }", "7"},
      {"@when media(min-width: 1px) { $ }", "7"},
      {"@media print { $ }", ""},
      {"@supports (nothing: 1) { $ }", ""},
      {"@when media(max-width: 1px) { $ }", ""},
      {"@when media(max-width: 1px) { } @else { $ }", "7"},
      {"@when media(max-width: 1px) { } @else media(min-width: 1px) { $ }", "7"},
      {"@when media(max-width: 1px) { } @else media(max-width: 1px) { } @else { $ }", "7"},
      {"@when media(max-width: 1px) { } @else media(max-width: 1px) { $ }", ""},
      {"@when media(min-width: 1px) { } @else { $ }", ""},
      {"@when media(max-width: 1px) { } @else media(min-width: 1px) { } @else { $ }", ""},
      {"@else { $ }", ""},
      {"@when media(max-width: 1px) { } .x { } @else { $ }", ""},
      {"@when media(max-width: 1px) { } @keyframes other { } @else { $ }", ""},
      {"@media all { @when media(max-width: 1px) { } @else { $ } }", "7"},
      {"@media all { @when media(min-width: 1px) { } @else { $ } }", ""},
      {"@media all { @else { $ } }", ""},
      {"@container (min-width: 99999px) { @media print { $ } }", ""},
      {"@media print { @container (min-width: 1px) { $ } }", ""},
  };
  for (const Wrapper & c : cases) {
    const std::string css = wrapped(c.text, named("7"));
    {
      SCOPED_TRACE("author: " + std::string(c.text));
      Doc3 w(css + kUse);
      if (*c.want) {
        EXPECT_ALL(w, "7");
      }
      else {
        EXPECT_NONE(w);
      }
    }
    for (const GMARK_CSS_Origin origin : {GMARK_CSS_ORIGIN_USER_AGENT, GMARK_CSS_ORIGIN_USER}) {
      SCOPED_TRACE("origin " + std::to_string(static_cast<int>(origin)) + ": " + c.text);
      Registered r(css);
      Doc3 w(kUse);
      w.add(origin, r);
      if (*c.want) {
        EXPECT_ALL(w, "7");
      }
      else {
        EXPECT_NONE(w);
      }
    }
  }
}

// Of a chain, the rules of the first branch that holds are read and no other, though a later one comes later in the sheet.
TEST(CssomOriginAtRules, OneBranchOfAConditionalChainIsRead) {
  const std::string css = "@when media(min-width: 1px) {" + named("1") + "} @else {" + named("2") + "} @when media(max-width: 1px) {" + named("3") + "} @else {" + named("4") + "}";
  {
    Doc3 w(css + kUse);
    EXPECT_ALL(w, "4");
  }
  const std::string first = "@when media(min-width: 1px) {" + named("1") + "} @else {" + named("2") + "}";
  Doc3 w(first + kUse);
  EXPECT_ALL(w, "1");
  Registered r(first);
  Doc3 u(kUse);
  u.add(GMARK_CSS_ORIGIN_USER, r);
  EXPECT_ALL(u, "1");
}

// An `@apply` of a user-agent or user sheet names a mixin of the document, as its `animation-name` and its function calls do: of its own sheet, of another registered sheet, or of the author's
// sheets of the document, the later origin winning.
TEST(CssomOriginAtRules, AnApplyOfARegisteredSheetFindsTheMixinsOfTheDocument) {
  const std::string apply = "#t { @apply --m; }";
  for (const GMARK_CSS_Origin origin : {GMARK_CSS_ORIGIN_USER_AGENT, GMARK_CSS_ORIGIN_USER}) {
    SCOPED_TRACE(static_cast<int>(origin));
    Registered user(apply);
    Doc3 w;
    w.add(origin, user);
    EXPECT_EQ(w.value("--out"), "") << "no such mixin yet";
    // a mixin of another registered sheet
    Registered lib("@mixin --m { --out: registered; }");
    w.add(GMARK_CSS_ORIGIN_USER_AGENT, lib);
    EXPECT_EQ(w.value("--out"), "registered");
    // the author's wins, and follows the author's sheet as it changes
    GMARK_CSSOM_Sheet * sheet = w.m->sheet(w.m->el("#s"));
    const std::string rule = "@mixin --m { --out: author; }";
    ASSERT_EQ(gmark_cssom_sheet_insert_rule(sheet, rule.data(), rule.size(), 0, nullptr, nullptr), GMARK_CSS_OK);
    EXPECT_EQ(w.value("--out"), "author");
    ASSERT_EQ(gmark_cssom_sheet_delete_rule(sheet, 0, nullptr), GMARK_CSS_OK);
    EXPECT_EQ(w.value("--out"), "registered");
    w.remove(lib);
    EXPECT_EQ(w.value("--out"), "");
    gmark_cssom_sheet_release(sheet);
  }
}

// The mixin of the sheet's own rules is found as before, one of a later origin replaces it, and the document's conditions say which is there.
TEST(CssomOriginAtRules, ARegisteredSheetsOwnMixinsAreOnesOfTheDocument) {
  Registered r("@mixin --m { --out: own; } @media (max-width: 500px) { @mixin --m { --out: narrow; } } #t { @apply --m; }");
  Doc3 w;
  w.add(GMARK_CSS_ORIGIN_USER_AGENT, r);
  EXPECT_EQ(w.value("--out"), "own");
  cod::Cond narrow(400);
  ASSERT_EQ(gmark_cssom_document_set_conditions(w.m->d(), narrow.c, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(w.value("--out"), "narrow");
  Registered user("@mixin --m { --out: of-the-user; }");
  w.add(GMARK_CSS_ORIGIN_USER, user);
  EXPECT_EQ(w.value("--out"), "of-the-user");
  w.remove(user);
  EXPECT_EQ(w.value("--out"), "narrow");
  // the same sheet in another document, which has no such conditions
  Doc3 other;
  other.add(GMARK_CSS_ORIGIN_USER_AGENT, r);
  EXPECT_EQ(other.value("--out"), "own");
}

// What the application brings is the sheet's: its arguments and the private properties of the mixin's body, in the sheet and in a sheet it imported, with the import's layer.
TEST(CssomOriginAtRules, AnApplyOfAnImportedSheetOfARegisteredSheetIsExpandedToo) {
  Registered r("@import url(a.css) layer(l); @import url(gone.css); #t { --below: yes; }",
      {{"a.css", "@import url(b.css); #t { @apply --m(1px); }"}, {"b.css", "div#t { @apply --n; }"}});
  Registered plain("#t { color: red; }");
  Doc3 w("@mixin --m(--v) { @private { --p: var(--v); } margin-left: var(--p); } @mixin --n { --out: n; }");
  w.add(GMARK_CSS_ORIGIN_USER, r);
  w.add(GMARK_CSS_ORIGIN_USER, plain);
  EXPECT_EQ(w.value("margin-left"), "1px");
  EXPECT_EQ(w.value("--out"), "n");
  EXPECT_EQ(w.value("--below"), "yes");
  EXPECT_EQ(w.value("color"), "rgb(255, 0, 0)");
  // an author's mixin is not the caller's sheet's: what was compiled stays as it was
  Doc3 none;
  none.add(GMARK_CSS_ORIGIN_USER, r);
  EXPECT_EQ(none.value("margin-left"), "0px");
  EXPECT_EQ(none.value("--below"), "yes");
}

// A sheet compiled with a source of mixins of the caller's was told where to look, and stays as it was compiled.
TEST(CssomOriginAtRules, ASheetCompiledWithAMixinSourceStaysAsCompiled) {
  const std::string css = "#t { --out: before; @apply --m; }";
  GMARK_CSS_Tree * tree = nullptr;
  ASSERT_EQ(gmark_css_parse_stylesheet(css.data(), css.size(), nullptr, &tree, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Sheet_Options o = gmark_css_sheet_options_default();
  o.mixins = [](void *, GMARK_CSS_Status *) -> const GMARK_CSS_Function_Set * { return nullptr; };
  GMARK_CSS_Sheet * sheet = nullptr;
  ASSERT_EQ(gmark_css_sheet_compile(tree, R(), &o, &sheet, nullptr), GMARK_CSS_OK);
  gmark_css_tree_free(tree);
  Doc3 w("@mixin --m { --out: author; }");
  ASSERT_EQ(gmark_cssom_document_register_sheet(w.m->d(), GMARK_CSS_ORIGIN_USER, sheet, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(w.value("--out"), "before");
  gmark_css_sheet_free(sheet);
}

TEST(CssomOriginAtRules, TheBytesOfTheTreeThatIsKeptCountAgainstTheLimit) {
  std::string big = "@keyframes k { from, to { --x:";
  for (int i = 0; i < 2000; i++) {
    big += " a";
  }
  big += " } }";
  EXPECT_EQ(Registered(big, {}, nullptr, 4096).status, GMARK_CSS_E_LIMIT_SHEET_SIZE);
  std::string styles = "@media screen { p { --x:";
  for (int i = 0; i < 2000; i++) {
    styles += " a";
  }
  styles += " } }";
  EXPECT_EQ(Registered(styles, {}, nullptr, 1024 * 1024).status, GMARK_CSS_OK);
  // a sheet that applies a mixin keeps its tree to be compiled again, and a tree that also holds a name counts once
  std::string applies = "p { @apply --m; --x:";
  for (int i = 0; i < 2000; i++) {
    applies += " a";
  }
  applies += " }";
  size_t plain = 4096, applying = 4096;
  const std::string unapplied = "p { " + applies.substr(applies.find("--x:"));
  while (Registered(unapplied, {}, nullptr, plain).status != GMARK_CSS_OK) {
    plain += 4096;
  }
  while (Registered(applies, {}, nullptr, applying).status != GMARK_CSS_OK) {
    applying += 4096;
  }
  EXPECT_GT(applying, plain + 8192);
  EXPECT_EQ(Registered("@keyframes k {} " + applies, {}, nullptr, applying + 8192).status, GMARK_CSS_OK);
}

TEST(CssomOriginAtRules, RunningOutOfMemoryIsAStatusAndLeaksNothing) {
  const std::string text = "@layer a, b; @import 'a.css' layer(a) screen; @media screen {" + named("1") + "} div { @apply --m; }";
  bool finished = false;
  for (size_t n = 1; !finished && n < 20000; n += n < 200 ? 1 : 7) {
    FaultAllocator fa;
    {
      fa.arm(n);
      Registered r(text, {{"a.css", named("2")}}, &fa.alloc);
      finished = !fa.failed;
      fa.disarm();
      if (r.status != GMARK_CSS_OK) {
        EXPECT_EQ(r.status, GMARK_CSS_E_OOM) << n;
      }
    }
    EXPECT_TRUE(fa.live.empty()) << n;
    EXPECT_EQ(fa.bad_frees, 0u) << n;
  }
  EXPECT_TRUE(finished);
  /* the document's reading of them */
  Registered r(text, {{"a.css", named("2")}});
  finished = false;
  for (size_t n = 1; !finished && n < 20000; n += n < 300 ? 1 : 11) {
    FaultAllocator fa;
    {
      Doc3 w(kUse, &fa.alloc);
      w.add(GMARK_CSS_ORIGIN_USER_AGENT, r);
      fa.arm(n);
      const GMARK_CSS_Rule_Index * index = nullptr;
      const GMARK_CSS_Status st = gmark_cssom_document_index(w.m->d(), &index);
      const GMARK_CSS_Counter_Style * style = nullptr;
      const GMARK_CSS_Status counters = gmark_cssom_document_counter_style(w.m->d(), "c", 1, 0, &style, nullptr);
      finished = !fa.failed;
      fa.disarm();
      EXPECT_TRUE(st == GMARK_CSS_OK || st == GMARK_CSS_E_OOM) << n << " " << gmark_css_status_string(st);
      EXPECT_TRUE(counters == GMARK_CSS_OK || counters == GMARK_CSS_E_OOM) << n << " " << gmark_css_status_string(counters);
      EXPECT_EQ(w.value("column-gap"), "1px") << n;
      EXPECT_EQ(w.symbol("c"), "s1") << n;
    }
    EXPECT_TRUE(fa.live.empty()) << n;
    EXPECT_EQ(fa.bad_frees, 0u) << n;
  }
  EXPECT_TRUE(finished);
}
