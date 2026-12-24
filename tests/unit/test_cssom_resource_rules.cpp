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
 * The rules a CSSOM document's resources are looked up in: `@font-face`, `@font-feature-values`, `@font-palette-values`, `@color-profile` and `@page`
 * (gmark_cssom_document_resource_rules()), with their precedence by origin, layer, place and tree scope, the conditions they are under, and the page cascade.
 */

#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../css_cascade_test_support.h"
#include "../cssom_computed_test_support.h"

using namespace cc;

namespace {

/// A compiled sheet. The tree is freed as soon as the sheet is made.
struct Registered {
  GMARK_CSS_Sheet * s = nullptr;
  explicit Registered(const std::string & text, const GMARK_Allocator * alloc = nullptr) {
    GMARK_CSS_Parse_Options po = gmark_css_parse_options_default();
    po.allocator = alloc;
    GMARK_CSS_Tree * tree = nullptr;
    EXPECT_EQ(gmark_css_parse_stylesheet(text.data(), text.size(), &po, &tree, nullptr), GMARK_CSS_OK);
    GMARK_CSS_Sheet_Options o = gmark_css_sheet_options_default();
    o.allocator = alloc;
    EXPECT_EQ(gmark_css_sheet_compile(tree, R(), &o, &s, nullptr), GMARK_CSS_OK);
    gmark_css_tree_free(tree);
  }
  Registered(const Registered &) = delete;
  Registered & operator=(const Registered &) = delete;
  ~Registered() {
    gmark_css_sheet_free(s);
  }
};

struct Dox {
  std::unique_ptr<Cs> m;
  explicit Dox(const std::string & css, const GMARK_Allocator * alloc = nullptr) {
    m = std::make_unique<Cs>("<!DOCTYPE html><html><head><style id=s>" + css + "</style></head><body><div id=t></div></body></html>", nullptr, alloc);
  }
  void add(GMARK_CSS_Origin origin, const Registered & r) {
    ASSERT_EQ(gmark_cssom_document_register_sheet(m->d(), origin, r.s, nullptr), GMARK_CSS_OK);
  }
  const GMARK_CSS_Atrule_Set * rules(uint32_t context = 0, uint64_t * version = nullptr) {
    const GMARK_CSS_Atrule_Set * set = nullptr;
    EXPECT_EQ(gmark_cssom_document_resource_rules(m->d(), context, &set, version), GMARK_CSS_OK);
    return set;
  }
};

/// The `src` of every face of a family in cascade order, joined by spaces ("" for none).
std::string faces(const GMARK_CSS_Atrule_Set * set, const char * family) {
  if (!set) {
    return "";
  }
  const GMARK_CSS_Font_Face * out[16];
  const size_t n = gmark_css_atrule_set_font_faces_in(set, family, std::strlen(family), out, 16, nullptr);
  std::string text;
  for (size_t i = 0; i < n && i < 16; i++) {
    GMARK_CSS_Atrule_Descriptor d;
    EXPECT_TRUE(gmark_css_atrule_descriptor_find(out[i]->rule, "src", 3, &d));
    std::string src(d.text.data, d.text.length);
    const size_t from = src.find('"'), to = src.rfind('"');
    text += (text.empty() ? "" : " ") + src.substr(from + 1, to - from - 1);
  }
  return text;
}

unsigned palette(const GMARK_CSS_Atrule_Set * set) {
  const GMARK_CSS_Palette_Values * p = set ? gmark_css_atrule_set_palette_values_in(set, "--p", 3, "f", 1, nullptr) : nullptr;
  return p ? static_cast<unsigned>(p->base_index) : 0u;
}

unsigned styleset(const GMARK_CSS_Atrule_Set * set) {
  const GMARK_CSS_Feature_Values * v = set ? gmark_css_atrule_set_feature_values_in(set, "f", 1, nullptr) : nullptr;
  return v && v->value_count[GMARK_CSS_FEATURE_STYLESET] ? static_cast<unsigned>(v->values[GMARK_CSS_FEATURE_STYLESET][0].values[0]) : 0u;
}

std::string profile(const GMARK_CSS_Atrule_Set * set) {
  if (!set || !gmark_css_atrule_set_color_profile_in(set, "--c", 3, nullptr)) {
    return "";
  }
  const GMARK_CSS_Color_Profile * c = gmark_css_atrule_set_color_profile_in(set, "--c", 3, nullptr);
  GMARK_CSS_Atrule_Descriptor d;
  EXPECT_TRUE(gmark_css_atrule_descriptor_find(c->rule, "src", 3, &d));
  return std::string(d.text.data, d.text.length);
}

/// The four resources that have names, all saying `n`.
std::string named(const std::string & n) {
  return "@font-face { font-family: f; src: url(\"" + n + "\") }"
         "@font-palette-values --p { font-family: f; base-palette: " + n + " }"
         "@font-feature-values f { @styleset { a: " + n + " } }"
         "@color-profile --c { src: url(\"" + n + "\") }";
}

void expect_named(const GMARK_CSS_Atrule_Set * set, unsigned n, const std::string & all_faces) {
  EXPECT_EQ(faces(set, "f"), all_faces);
  EXPECT_EQ(palette(set), n);
  EXPECT_EQ(styleset(set), n);
  EXPECT_EQ(profile(set), "url(\"" + std::to_string(n) + "\")");
}

/// The value of a descriptor or declaration of a rule ("-" for none).
std::string value_of(const GMARK_CSS_Atrule * rule, const char * name) {
  GMARK_CSS_Atrule_Descriptor d;
  if (!rule || !gmark_css_atrule_descriptor_find(rule, name, std::strlen(name), &d)) {
    return "-";
  }
  return std::string(d.text.data, d.text.length);
}

/// The `left` of the `@position-try` rule a reference from `set`'s tree scope finds under a name; `*context` is where it was found.
std::string tried(const GMARK_CSS_Atrule_Set * set, const char * name, uint32_t * context = nullptr) {
  return set ? value_of(gmark_css_atrule_set_position_try_in(set, name, std::strlen(name), context), "left") : "-";
}

/// The `navigation` of the applicable `@view-transition` rule.
std::string navigation(const GMARK_CSS_Atrule_Set * set) {
  return set ? value_of(gmark_css_atrule_set_view_transition(set), "navigation") : "-";
}

/// A rule of each of the two kinds, saying `n`.
std::string anchored(unsigned n) {
  return "@position-try --a { left: " + std::to_string(n) + "px } @view-transition { navigation: " + (n % 2 ? "auto" : "none") + " }";
}

GMARK_CSS_Page_Context page_of(const char * name = nullptr, bool first = false, GMARK_CSS_Page_Side side = GMARK_CSS_PAGE_SIDE_RIGHT) {
  GMARK_CSS_Page_Context p;
  std::memset(&p, 0, sizeof p);
  p.name.data = const_cast<char *>(name);
  p.name.length = name ? std::strlen(name) : 0;
  p.first = first;
  p.side = side;
  return p;
}

/// The cascaded values of a page context or a margin box.
struct Cascade {
  cas::Set candidates;
  std::unique_ptr<cas::Out> out;
  Cascade(const GMARK_CSS_Atrule_Set * set, const GMARK_CSS_Page_Context & page, const char * margin = nullptr) : candidates(gmark_css_atrule_set_layers(set)) {
    EXPECT_EQ(gmark_css_atrule_set_page_candidates(set, &page, margin, margin ? std::strlen(margin) : 0, candidates.s, nullptr), GMARK_CSS_OK);
    out = std::make_unique<cas::Out>(candidates);
  }
  std::string value(const std::string & property) const {
    return out->value(property);
  }
};

std::string descriptor(const GMARK_CSS_Atrule_Set * set, const GMARK_CSS_Page_Context & page, const char * name, const char * margin = nullptr) {
  GMARK_CSS_Atrule_Descriptor d;
  return gmark_css_atrule_set_page_descriptor(set, &page, margin, margin ? std::strlen(margin) : 0, name, std::strlen(name), &d) ? std::string(d.text.data, d.text.length) : std::string("-");
}

}  // namespace

TEST(CssomResourceRules, ADocumentWithNoneHasNoSet) {
  Dox w("p { color: red }");
  EXPECT_EQ(w.rules(), nullptr);
  const GMARK_CSS_Atrule_Set * set = nullptr;
  EXPECT_EQ(gmark_cssom_document_resource_rules(nullptr, 0, &set, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_resource_rules(w.m->d(), 0, nullptr, nullptr), GMARK_CSS_E_INVALID);
}

// Origin before layer, layer before place; the faces of every origin are all there, in that order.
TEST(CssomResourceRules, PrecedenceByOriginLayerAndPlace) {
  Registered agent(named("1")), user("@layer z { " + named("2") + " }");
  Dox w("@layer a, b; @layer b { " + named("3") + " } @layer a { " + named("4") + " }");
  expect_named(w.rules(), 3, "4 3");
  w.add(GMARK_CSS_ORIGIN_USER, user);
  w.add(GMARK_CSS_ORIGIN_USER_AGENT, agent);
  expect_named(w.rules(), 3, "1 2 4 3");
  Dox bare("p {}");
  bare.add(GMARK_CSS_ORIGIN_USER, user);
  bare.add(GMARK_CSS_ORIGIN_USER_AGENT, agent);
  expect_named(bare.rules(), 2, "1 2");
  Dox later(named("5") + named("6") + "@layer l { " + named("7") + " }");
  expect_named(later.rules(), 6, "7 5 6");
}

TEST(CssomResourceRules, TheGroupRulesThatConstrainThemAndThoseThatDoNot) {
  const struct {
    const char * open;
    bool read;
  } cases[] = {{"@media screen", true}, {"@media print", false}, {"@supports (display: block)", true}, {"@supports (nothing: 1)", false}, {"@container (min-width: 99999px)", true},
      {"@scope (#nothing)", true}, {"@starting-style", true}};
  for (const auto & c : cases) {
    SCOPED_TRACE(c.open);
    const std::string css = std::string(c.open) + " { " + named("7") + " @page { margin-top: 7px } }";
    Dox w(css);
    Registered r(css);
    Dox u("p {}");
    u.add(GMARK_CSS_ORIGIN_USER_AGENT, r);
    for (Dox * d : {&w, &u}) {
      const GMARK_CSS_Atrule_Set * set = d->rules();
      if (!c.read) {
        EXPECT_EQ(set, nullptr);
        continue;
      }
      ASSERT_NE(set, nullptr);
      expect_named(set, 7, "7");
      EXPECT_EQ(Cascade(set, page_of()).value("margin-top"), "7px");
    }
  }
}

TEST(CssomResourceRules, TheSetFollowsTheSheetsAndTheConditions) {
  Dox w(named("1") + "@media (max-width: 500px) { " + named("2") + " }");
  uint64_t first = 0, again = 0, changed = 0;
  const GMARK_CSS_Atrule_Set * set = w.rules(0, &first);
  expect_named(set, 1, "1");
  // an edit that touches none of these rules keeps the set and its version
  GMARK_CSSOM_Sheet * sheet = w.m->sheet(w.m->el("#s"));
  ASSERT_EQ(gmark_cssom_sheet_insert_rule(sheet, "p { color: red }", 16, 0, nullptr, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(w.rules(0, &again), set);
  EXPECT_EQ(again, first);
  // one that adds a face moves the version
  const char added[] = "@font-face { font-family: g; src: url(\"8\") }";
  ASSERT_EQ(gmark_cssom_sheet_insert_rule(sheet, added, sizeof added - 1, 0, nullptr, nullptr), GMARK_CSS_OK);
  set = w.rules(0, &again);
  EXPECT_EQ(faces(set, "g"), "8");
  EXPECT_NE(again, first);
  first = again;
  // and a face with no src defines nothing
  const char empty[] = "@font-face { font-family: h }";
  ASSERT_EQ(gmark_cssom_sheet_insert_rule(sheet, empty, sizeof empty - 1, 0, nullptr, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(faces(w.rules(), "h"), "");
  first = 0;
  w.rules(0, &first);
  cod::Cond narrow(400);
  ASSERT_EQ(gmark_cssom_document_set_conditions(w.m->d(), narrow.c, nullptr), GMARK_CSS_OK);
  expect_named(w.rules(0, &changed), 2, "1 2");
  EXPECT_NE(changed, first);
  ASSERT_EQ(gmark_cssom_sheet_set_disabled(sheet, true, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(w.rules(), nullptr);
  gmark_cssom_sheet_release(sheet);
}

TEST(CssomResourceRules, ImportedSheetsTakeTheImportsLayerAndConditions) {
  cod::Importer imp;
  imp.table["a.css"] = named("1");
  imp.table["b.css"] = named("2");
  Cs m("<!DOCTYPE html><html><head><style>@layer top, low; @import url(a.css) layer(low); @import url(b.css) print;</style><style>@layer top { " + named("3") + " }</style></head><body></body></html>",
      [&](GMARK_CSSOM_Config & c) { imp.install(c); });
  const GMARK_CSS_Atrule_Set * set = nullptr;
  ASSERT_EQ(gmark_cssom_document_resource_rules(m.d(), 0, &set, nullptr), GMARK_CSS_OK);
  ASSERT_NE(set, nullptr);
  // `low` was declared after `top`, so it is the stronger layer
  expect_named(set, 1, "3 1");
}

// Each face and profile says which sheet's base URL its `src` is relative to.
TEST(CssomResourceRules, ARuleHasTheBaseUrlOfItsSheet) {
  Dox w(named("1"));
  GMARK_CSSOM_Sheet_Options o = gmark_cssom_sheet_options_default();
  o.base_url = "https://example.test/fonts/";
  GMARK_CSSOM_Sheet * constructed = nullptr;
  ASSERT_EQ(gmark_cssom_sheet_new_constructed(w.m->d(), &o, &constructed), GMARK_CSS_OK);
  const std::string text = named("2");
  ASSERT_EQ(gmark_cssom_sheet_replace_sync(constructed, text.data(), text.size(), nullptr), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_scope_adopted_insert(gmark_cssom_document_scope(w.m->d()), constructed, 0, nullptr), GMARK_CSS_OK);
  Registered agent(named("3"));
  w.add(GMARK_CSS_ORIGIN_USER_AGENT, agent);
  const GMARK_CSS_Atrule_Set * set = w.rules();
  ASSERT_NE(set, nullptr);
  std::string seen;
  for (size_t i = 0; i < gmark_css_atrule_set_count(set); i++) {
    GMARK_CSS_Atrule_Entry e;
    ASSERT_TRUE(gmark_css_atrule_set_entry(set, i, &e));
    if (gmark_css_atrule_kind(e.rule) != GMARK_CSS_ATRULE_FONT_FACE) {
      continue;
    }
    GMARK_CSS_Atrule_Descriptor d;
    ASSERT_TRUE(gmark_css_atrule_descriptor_find(e.rule, "src", 3, &d));
    seen += std::string(d.text.data, d.text.length) + "=" + (e.base_url ? e.base_url : "-") + ";";
  }
  EXPECT_EQ(seen, "url(\"3\")=-;url(\"1\")=-;url(\"2\")=https://example.test/fonts/;");
  gmark_cssom_sheet_release(constructed);
}

// The names are tree-scoped: a shadow tree's reference looks in its own tree first, then in the ones above; the document does not see a shadow tree's. A shadow tree's `@page` styles no page.
TEST(CssomResourceRules, TreeScopes) {
  Dox w(named("1") + "@page { margin-top: 1px }");
  cod::Scope shadow(w.m->d(), w.m->handle("#t"), true);
  cod::Constructed inner(*w.m->doc, named("2") + "@page { margin-top: 2px !important }");
  ASSERT_EQ(gmark_cssom_scope_adopted_insert(shadow.s, inner.s, 0, nullptr), GMARK_CSS_OK);
  const uint32_t context = gmark_cssom_scope_context(shadow.s);
  ASSERT_NE(context, 0u);
  const GMARK_CSS_Atrule_Set * outer = w.rules(0);
  const GMARK_CSS_Atrule_Set * nested = w.rules(context);
  ASSERT_NE(outer, nullptr);
  ASSERT_NE(nested, nullptr);
  expect_named(outer, 1, "1");
  expect_named(nested, 2, "2");
  EXPECT_EQ(Cascade(outer, page_of()).value("margin-top"), "1px");
  GMARK_CSS_Page_Match m[4];
  const GMARK_CSS_Page_Context p = page_of();
  EXPECT_EQ(gmark_css_atrule_set_page_collect(nested, &p, m, 4), 0u);
  // a shadow tree with nothing but a page rule has no set of its own: the document's is the nearest
  ASSERT_EQ(gmark_cssom_sheet_replace_sync(inner.s, "@page { margin-top: 3px }", 25, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(w.rules(context), w.rules(0));
  // a name the shadow tree lacks is the document's
  ASSERT_EQ(gmark_cssom_sheet_replace_sync(inner.s, "@font-face { font-family: g; src: url(\"9\") }", 44, nullptr), GMARK_CSS_OK);
  nested = w.rules(context);
  ASSERT_NE(nested, nullptr);
  expect_named(nested, 1, "1");
  EXPECT_EQ(faces(nested, "g"), "9");
  EXPECT_EQ(faces(w.rules(0), "g"), "");
}

// css-anchor-position-1: the `@position-try` rules "cascade (overriding each other) the same as @keyframes rules do"; css-view-transitions-2 resolves "the last @view-transition rule in |document|".
// Both follow the order of every other name-defining rule: origin, then layer, then place.
TEST(CssomResourceRules, PositionTryAndViewTransitionFollowOriginLayerAndPlace) {
  Registered agent(anchored(1)), user("@layer z { " + anchored(2) + " }");
  Dox w("@layer a, b; @layer b { " + anchored(3) + " } @layer a { " + anchored(5) + " }");
  EXPECT_EQ(tried(w.rules(), "--a"), "3px");
  EXPECT_EQ(navigation(w.rules()), "auto");
  w.add(GMARK_CSS_ORIGIN_USER, user);
  w.add(GMARK_CSS_ORIGIN_USER_AGENT, agent);
  EXPECT_EQ(tried(w.rules(), "--a"), "3px") << "the author's rule beats a user's and a user agent's";
  Dox bare("p {}");
  bare.add(GMARK_CSS_ORIGIN_USER, user);
  bare.add(GMARK_CSS_ORIGIN_USER_AGENT, agent);
  EXPECT_EQ(tried(bare.rules(), "--a"), "2px");
  EXPECT_EQ(navigation(bare.rules()), "none") << "a user rule beats a user agent's";
  // a compiled sheet keeps an unlayered rule of either kind, not only one a `@layer` holds
  Registered flat(anchored(4));
  Dox compiled("p {}");
  compiled.add(GMARK_CSS_ORIGIN_USER, flat);
  EXPECT_EQ(tried(compiled.rules(), "--a"), "4px");
  EXPECT_EQ(navigation(compiled.rules()), "none");
  Dox later(anchored(7) + anchored(8) + "@layer l { " + anchored(9) + " }");
  EXPECT_EQ(tried(later.rules(), "--a"), "8px") << "the unlayered rules beat a layer's, as a keyframes rule's would";
  EXPECT_EQ(navigation(later.rules()), "none");
  Dox plain(anchored(7) + anchored(8));
  EXPECT_EQ(tried(plain.rules(), "--a"), "8px");
  EXPECT_EQ(navigation(plain.rules()), "none");
  // a name is case-sensitive, a dashed ident; another name is another option
  Dox names("@position-try --a { left: 1px } @position-try --A { left: 2px } @position-try --b { left: 3px }");
  EXPECT_EQ(tried(names.rules(), "--a"), "1px");
  EXPECT_EQ(tried(names.rules(), "--A"), "2px");
  EXPECT_EQ(tried(names.rules(), "--b"), "3px");
  EXPECT_EQ(tried(names.rules(), "--c"), "-");
  EXPECT_EQ(navigation(names.rules()), "-");
}

TEST(CssomResourceRules, PositionTryAndViewTransitionGroupRules) {
  const struct {
    const char * open;
    bool read;
  } cases[] = {{"@media screen", true}, {"@media print", false}, {"@supports (display: block)", true}, {"@supports (nothing: 1)", false}, {"@container (min-width: 99999px)", true},
      {"@scope (#nothing)", true}, {"@starting-style", true}};
  for (const auto & c : cases) {
    SCOPED_TRACE(c.open);
    const std::string css = std::string(c.open) + " { " + anchored(1) + " }";
    Dox w(css);
    Registered r(css);
    Dox u("p {}");
    u.add(GMARK_CSS_ORIGIN_USER_AGENT, r);
    for (Dox * d : {&w, &u}) {
      const GMARK_CSS_Atrule_Set * set = d->rules();
      EXPECT_EQ(tried(set, "--a"), c.read ? "1px" : "-");
      EXPECT_EQ(navigation(set), c.read ? "auto" : "-");
    }
  }
  // the example of css-view-transitions-2: a rule that a media query does not constrain, and one it does, are two rules and the later is "the last"
  Dox media("@view-transition { navigation: auto } @media (max-width: 600px) { @view-transition { navigation: none } }");
  EXPECT_EQ(navigation(media.rules()), "auto");
  cod::Cond narrow(400);
  ASSERT_EQ(gmark_cssom_document_set_conditions(media.m->d(), narrow.c, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(navigation(media.rules()), "none");
}

TEST(CssomResourceRules, PositionTryAndViewTransitionFollowTheSheetsAndImports) {
  Dox w("@position-try --a { left: 1px } @view-transition { navigation: auto }");
  uint64_t before = 0, after = 0;
  w.rules(0, &before);
  GMARK_CSSOM_Sheet * sheet = w.m->sheet(w.m->el("#s"));
  const char added[] = "@view-transition { navigation: none }";
  ASSERT_EQ(gmark_cssom_sheet_insert_rule(sheet, added, sizeof added - 1, 2, nullptr, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(navigation(w.rules(0, &after)), "none");
  EXPECT_NE(after, before);
  ASSERT_EQ(gmark_cssom_sheet_set_disabled(sheet, true, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(w.rules(), nullptr);
  gmark_cssom_sheet_release(sheet);
  cod::Importer imp;
  imp.table["a.css"] = anchored(1);
  imp.table["b.css"] = anchored(2);
  Cs m("<!DOCTYPE html><html><head><style>@layer top, low; @import url(a.css) layer(low); @import url(b.css) print;</style><style>@layer top { " + anchored(3) + " }</style></head><body></body></html>",
      [&](GMARK_CSSOM_Config & c) { imp.install(c); });
  const GMARK_CSS_Atrule_Set * set = nullptr;
  ASSERT_EQ(gmark_cssom_document_resource_rules(m.d(), 0, &set, nullptr), GMARK_CSS_OK);
  ASSERT_NE(set, nullptr);
  EXPECT_EQ(tried(set, "--a"), "1px") << "`low` was declared after `top`, so it is the stronger layer";
  EXPECT_EQ(navigation(set), "auto");
}

// `@position-try` names are tree-scoped and global, as a font's: a reference from a shadow tree finds its own tree's rule, then the ones above (web-platform-tests position-try-tree-scoped.html). A
// shadow tree's `@view-transition` is no document's.
TEST(CssomResourceRules, PositionTryTreeScopes) {
  Dox w("@position-try --d { left: 100px } @position-try --both { left: 1px } @view-transition { navigation: auto }");
  cod::Scope shadow(w.m->d(), w.m->handle("#t"), true);
  cod::Constructed inner(*w.m->doc, "@position-try --s { left: 300px } @position-try --both { left: 2px } @view-transition { navigation: none }");
  ASSERT_EQ(gmark_cssom_scope_adopted_insert(shadow.s, inner.s, 0, nullptr), GMARK_CSS_OK);
  const uint32_t context = gmark_cssom_scope_context(shadow.s);
  ASSERT_NE(context, 0u);
  const GMARK_CSS_Atrule_Set * outer = w.rules(0);
  const GMARK_CSS_Atrule_Set * nested = w.rules(context);
  ASSERT_NE(outer, nullptr);
  ASSERT_NE(nested, nullptr);
  uint32_t found = 99;
  EXPECT_EQ(tried(nested, "--s", &found), "300px");
  EXPECT_EQ(found, context);
  EXPECT_EQ(tried(nested, "--both", &found), "2px") << "the nearer tree hides the one above";
  EXPECT_EQ(found, context);
  EXPECT_EQ(tried(nested, "--d", &found), "100px") << "a name the shadow tree lacks is the document's";
  EXPECT_EQ(found, 0u);
  EXPECT_EQ(tried(outer, "--s"), "-") << "the document does not see a shadow tree's rule";
  EXPECT_EQ(tried(outer, "--both"), "1px");
  EXPECT_EQ(navigation(outer), "auto");
  EXPECT_EQ(navigation(nested), "-") << "the shadow tree's rule is in no set: a view transition belongs to the document";
  // a shadow tree with a `@view-transition` and nothing else has no set of its own: the document's is the nearest
  ASSERT_EQ(gmark_cssom_sheet_replace_sync(inner.s, "@view-transition { navigation: none }", 37, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(w.rules(context), w.rules(0));
  EXPECT_EQ(navigation(w.rules(0)), "auto");
}

TEST(CssomResourceRules, ThePageCascadeBySelectorLayerOriginAndImportance) {
  Registered agent("@page { margin-top: 1px; margin-left: 1px !important; margin-right: 1px; size: a4; bleed: 1pt !important; marks: crop }");
  Registered user("@layer u1, u2; @page { bleed: 2pt !important; marks: cross; margin-right: 2px !important; margin-bottom: 2px; margin-left: 2px !important }");
  Dox w("@page { margin: 3px 3px 3px 3px }"
        "@page :first { margin-top: 4px }"
        "@page :left { margin-top: 5px }"
        "@page chapter { margin-top: 6px }"
        "@layer l { @page chapter:first { margin-top: 7px; margin-bottom: 7px !important; padding-top: 7px; size: a5 !important } }"
        "@page { margin-right: 8px !important; --x: y; size: letter }");
  w.add(GMARK_CSS_ORIGIN_USER_AGENT, agent);
  w.add(GMARK_CSS_ORIGIN_USER, user);
  const GMARK_CSS_Atrule_Set * set = w.rules();
  ASSERT_NE(set, nullptr);
  const Cascade plain(set, page_of());
  EXPECT_EQ(plain.value("margin-top"), "3px") << "the author over the user agent";
  EXPECT_EQ(plain.value("margin-right"), "2px") << "!important: the user's over the author's";
  EXPECT_EQ(plain.value("margin-left"), "1px") << "!important: the user agent's over the user's";
  EXPECT_EQ(plain.value("margin-bottom"), "3px") << "a shorthand is expanded";
  EXPECT_EQ(plain.out->custom("--x"), "y");
  EXPECT_EQ(Cascade(set, page_of(nullptr, true)).value("margin-top"), "4px");
  EXPECT_EQ(Cascade(set, page_of(nullptr, false, GMARK_CSS_PAGE_SIDE_LEFT)).value("margin-top"), "5px");
  EXPECT_EQ(Cascade(set, page_of(nullptr, true, GMARK_CSS_PAGE_SIDE_LEFT)).value("margin-top"), "4px") << "(0,1,0) over (0,0,1)";
  const Cascade chapter(set, page_of("chapter", true));
  EXPECT_EQ(chapter.value("margin-top"), "6px") << "the unlayered rule over the layered one, whatever its specificity";
  EXPECT_EQ(chapter.value("padding-top"), "7px");
  EXPECT_EQ(chapter.value("margin-bottom"), "7px") << "!important: the layered declaration";
  EXPECT_EQ(descriptor(set, page_of(), "size"), "letter");
  EXPECT_EQ(descriptor(set, page_of("chapter", true), "SIZE"), "a5");
  EXPECT_EQ(descriptor(set, page_of(), "page-orientation"), "-");
  EXPECT_EQ(descriptor(set, page_of(), "marks"), "cross") << "the user over the user agent";
  EXPECT_EQ(descriptor(set, page_of(), "bleed"), "1pt") << "!important: the user agent's over the user's";
  GMARK_CSS_Page_Match m[16];
  const GMARK_CSS_Page_Context p = page_of("chapter", true);
  const size_t n = gmark_css_atrule_set_page_collect(set, &p, m, 16);
  ASSERT_EQ(n, 7u);
  std::string origins;
  for (size_t i = 0; i < n; i++) {
    origins += std::to_string(static_cast<int>(m[i].origin));
  }
  EXPECT_EQ(origins, "0122222");
}

TEST(CssomResourceRules, TheMarginBoxesCascadeOnTheirOwn) {
  Dox w("@page { color: red; @top-center { content: \"a\"; color: blue } @top-center { color: green } }"
        "@page :first { @TOP-CENTER { content: \"b\" } @bottom-left { content: \"c\" } }");
  const GMARK_CSS_Atrule_Set * set = w.rules();
  ASSERT_NE(set, nullptr);
  const Cascade top(set, page_of(), "top-center");
  EXPECT_EQ(top.value("content"), "\"a\"");
  EXPECT_EQ(top.value("color"), "green");
  const Cascade first(set, page_of(nullptr, true), "Top-Center");
  EXPECT_EQ(first.value("content"), "\"b\"");
  EXPECT_EQ(Cascade(set, page_of(nullptr, true), "bottom-left").value("content"), "\"c\"");
  EXPECT_EQ(Cascade(set, page_of(), "bottom-left").value("content"), "-");
  EXPECT_EQ(Cascade(set, page_of(), nullptr).value("content"), "-") << "a margin box's declarations are not the page's";
}

/* css-gcpm-3: @footnote is a rule of the page context like a margin box's. */
TEST(CssomResourceRules, TheFootnoteAreaCascadesAsAMarginBoxDoes) {
  Dox w("@page { @footnote { float: bottom; color: red } } @page :first { @FOOTNOTE { color: blue } }");
  const GMARK_CSS_Atrule_Set * set = w.rules();
  ASSERT_NE(set, nullptr);
  EXPECT_EQ(Cascade(set, page_of(), "footnote").value("color"), "red");
  EXPECT_EQ(Cascade(set, page_of(), "footnote").value("float"), "bottom");
  EXPECT_EQ(Cascade(set, page_of(nullptr, true), "footnote").value("color"), "blue");
}

TEST(CssomResourceRules, AMarginBoxHasTheDescriptorOfItsSafetyAlone) {
  Dox w("@page { page-margin-safety: add; @top-left { page-margin-safety: clamp !important; size: a4 } @top-left { page-margin-safety: none } @top-right { page-margin-safety: 1px } }"
        "@page :first { @TOP-LEFT { PAGE-MARGIN-SAFETY: add } @top-right { page-margin-safety: Clamp } }");
  const GMARK_CSS_Atrule_Set * set = w.rules();
  ASSERT_NE(set, nullptr);
  EXPECT_EQ(descriptor(set, page_of(nullptr, true), "page-margin-safety"), "add") << "the page's own";
  EXPECT_EQ(descriptor(set, page_of(), "page-margin-safety", "top-left"), "clamp");
  EXPECT_EQ(descriptor(set, page_of(nullptr, true), "page-margin-safety", "Top-Left"), "clamp") << "!important";
  EXPECT_EQ(descriptor(set, page_of(), "page-margin-safety", "top-right"), "-") << "an invalid value is dropped";
  EXPECT_EQ(descriptor(set, page_of(nullptr, true), "page-margin-safety", "top-right"), "clamp");
  EXPECT_EQ(descriptor(set, page_of(), "size", "top-left"), "-");
}

TEST(CssomResourceRules, RunningOutOfMemoryIsAStatusAndLeaksNothing) {
  Registered agent(named("1") + anchored(1) + "@page { margin-top: 1px }");
  bool finished = false;
  for (size_t n = 1; !finished && n < 20000; n += n < 300 ? 1 : 11) {
    FaultAllocator fa;
    {
      Dox w(named("2") + anchored(2) + "@media screen { @page :first { margin-top: 2px; @top-left { content: \"x\" } } }", &fa.alloc);
      w.add(GMARK_CSS_ORIGIN_USER_AGENT, agent);
      fa.arm(n);
      const GMARK_CSS_Atrule_Set * set = nullptr;
      const GMARK_CSS_Status st = gmark_cssom_document_resource_rules(w.m->d(), 0, &set, nullptr);
      finished = !fa.failed;
      fa.disarm();
      EXPECT_TRUE(st == GMARK_CSS_OK || st == GMARK_CSS_E_OOM) << n << " " << gmark_css_status_string(st);
      expect_named(w.rules(), 2, "1 2");
      EXPECT_EQ(tried(w.rules(), "--a"), "2px");
      EXPECT_EQ(navigation(w.rules()), "none");
    }
    EXPECT_TRUE(fa.live.empty()) << n;
    EXPECT_EQ(fa.bad_frees, 0u) << n;
  }
  EXPECT_TRUE(finished);
}
