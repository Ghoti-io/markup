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
 * Whether anything declares for a pseudo-element (css_cssom_computed.h: gmark_cssom_document_pseudo_element_declared()): for each thing that can give one a value, before and after each edit
 * that adds or removes it, with the style itself as the check: where the answer is no, the style is the one made from no declaration at all. (The effects of script animations are in
 * test_anim_effect.cpp.)
 */

#include <map>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../css_registry_test_support.h"
#include "../css_synth_tree.h"
#include "../cssom_computed_test_support.h"
#include "../cssom_document_test_support.h"
#include "../cssom_transition_test_support.h"

using namespace cc;

namespace {

const char * const kAsked[] = {"::before", "::after", "::first-line", "::first-letter"};

std::string hash_of(GMARK_CSS_Computed_Style * s) {
  unsigned char h[GMARK_CSS_COMPUTED_HASH_LENGTH];
  EXPECT_EQ(gmark_css_computed_hash(s, h), GMARK_CSS_OK);
  gmark_css_computed_free(s);
  return std::string(reinterpret_cast<char *>(h), sizeof h);
}

/// The answer for a pseudo-element of an element of `d`. Where it is no, the style markup makes is the one no declaration goes into (`content` is
/// `normal`, which computes to `none` on a `::before` or `::after`).
bool declared(GMARK_CSSOM_Document * d, const void * element, const char * pseudo) {
  bool out = false, again = false;
  EXPECT_NE(element, nullptr);
  EXPECT_EQ(gmark_cssom_document_pseudo_element_declared(d, element, pseudo, std::strlen(pseudo), &out), GMARK_CSS_OK) << pseudo;
  GMARK_CSS_Computed_Style * style = nullptr;
  EXPECT_EQ(gmark_cssom_document_computed_style(d, element, pseudo, std::strlen(pseudo), &style), GMARK_CSS_OK) << pseudo;
  if (!style) {
    EXPECT_FALSE(out) << pseudo << ": no style, and nothing declares for it";
    return out;
  }
  if (!out) {
    GMARK_CSS_Declaration_Block * none = nullptr;
    GMARK_CSS_Computed_Style * bare = nullptr;
    EXPECT_EQ(gmark_css_block_new(R(), nullptr, &none), GMARK_CSS_OK);
    if (std::strstr(pseudo, "before") || std::strstr(pseudo, "after")) {
      EXPECT_EQ(gmark_css_block_add_text(none, "content", 7, "none", 4, false, nullptr, nullptr, nullptr), GMARK_CSS_OK);
    }
    EXPECT_EQ(gmark_cssom_document_block_style(d, element, none, nullptr, &bare), GMARK_CSS_OK);
    EXPECT_EQ(hash_of(style), hash_of(bare)) << pseudo << ": nothing declares for it and its style is not the inherited one";
    gmark_css_block_free(none);
  }
  else {
    gmark_css_computed_free(style);
  }
  EXPECT_EQ(gmark_cssom_document_pseudo_element_declared(d, element, pseudo, std::strlen(pseudo), &again), GMARK_CSS_OK) << pseudo;
  EXPECT_EQ(again, out) << pseudo << ": asked again";
  return out;
}

/// The answers for the four pseudo-elements, as the letters b, a, l and f of those declared for.
std::string four(GMARK_CSSOM_Document * d, const void * element) {
  std::string out;
  for (size_t i = 0; i < 4; i++) {
    if (declared(d, element, kAsked[i])) {
      out += "balf"[i];
    }
  }
  return out;
}

struct Pg : Cs {
  explicit Pg(const std::string & css, const std::string & body, const std::function<void(GMARK_CSSOM_Config &)> & tweak = nullptr, const GMARK_Allocator * alloc = nullptr)
      : Cs(cc::page(css, body), tweak, alloc) {}
  std::string of(const char * selector) {
    return four(d(), handle(selector));
  }
};

/* ---- the rules ------------------------------------------------------------------------------------------------------------------------------------------ */

TEST(CssomPseudoDeclared, ARuleForThePseudoElementAndOnlyThatOne) {
  Pg p("p{color:red} p::before{content:'b'} .c::after{color:blue} #i:first-line{color:green} p > b:first-letter{float:left} i::before{} *::marker{color:red} u::before::marker{color:red}",
      "<p id=p>x<b id=b>y</b></p><div id=c class=c>z</div><div id=i>w</div><i id=e>v</i><u id=u>t</u>");
  EXPECT_EQ(p.of("#p"), "b");
  EXPECT_EQ(p.of("#b"), "f");
  EXPECT_EQ(p.of("#c"), "a");
  EXPECT_EQ(p.of("#i"), "l");
  EXPECT_EQ(p.of("#e"), "") << "an empty block declares nothing";
  EXPECT_EQ(p.of("#u"), "") << "a rule for the marker of one is not a rule for it";
  EXPECT_TRUE(declared(p.d(), p.handle("#u"), "::before::marker"));
  EXPECT_TRUE(declared(p.d(), p.handle("#p"), ":before")) << "the old spelling";
  EXPECT_TRUE(declared(p.d(), p.handle("#p"), "::marker")) << "asked about any pseudo-element";
  bool selection = true;
  EXPECT_EQ(gmark_cssom_document_pseudo_element_declared(p.d(), p.handle("#p"), "::selection", 11, &selection), GMARK_CSS_OK);
  EXPECT_FALSE(selection);
}

/* what is inherited is the pseudo-element's by no declaration: the elements' own rules, attributes and hints say nothing for it, whatever they are */
TEST(CssomPseudoDeclared, WhatIsInheritedIsNoDeclaration) {
  Pg p("#o{color:red;font:italic 20px serif;--x:3;list-style:upper-roman inside;quotes:'<' '>'} #i{display:list-item;animation-name:k;transition:all 1s;font-size:2em}"
       "@keyframes k{from{color:blue}to{color:green}} #d::before{content:inherit}",
      "<div id=o><div id=i style='color:lime;content:\"x\"' align=right>x</div></div><div id=d>y</div>");
  EXPECT_EQ(p.of("#i"), "");
  EXPECT_EQ(p.of("#o"), "");
  EXPECT_EQ(p.of("#d"), "b") << "`inherit` is a declaration";
}

TEST(CssomPseudoDeclared, ACounterStyleAnAnimationAndATransitionNeedADeclaration) {
  Pg p("@counter-style s{system:cyclic;symbols:'*';suffix:' '} @keyframes k{from{content:'a'}to{content:'b'}} #a::before{content:counter(n, s)} #b::after{animation:k 1s}"
       "#c::first-letter{transition:color 1s}", "<p id=a>x</p><p id=b>x</p><p id=c>x</p><p id=d>x</p>");
  EXPECT_EQ(p.of("#a"), "b");
  EXPECT_EQ(p.of("#b"), "a");
  EXPECT_EQ(p.of("#c"), "f");
  EXPECT_EQ(p.of("#d"), "");
}

TEST(CssomPseudoDeclared, NestedScopedLayeredAndConditionalRules) {
  Pg p("#a{color:red; &::before{content:'n'} .in &::after{content:'m'}} @scope(#s) to (.lim){p::before{content:'s'} :scope::after{content:'r'}} @layer l{#l::after{content:'l'}}"
       "@media (width > 1px){#m::before{content:'m'}} @media (width < 1px){#m::after{content:'m'}} @supports (color: red){#u::before{content:'u'}} @supports (color: nonsense 3){#u::after{content:'u'}}"
       "@starting-style{#t::before{content:'t'}} #l::before{content:revert-layer}",
      "<p id=a>x</p><div class=in><p id=a2>x</p></div><div id=s><p id=s1>x</p><div class=lim><p id=s2>x</p></div></div><p id=s3>x</p><p id=l>x</p><p id=m>x</p><p id=u>x</p><p id=t>x</p>");
  EXPECT_EQ(p.of("#a"), "b");
  EXPECT_EQ(p.of("#s1"), "b");
  EXPECT_EQ(p.of("#s"), "a");
  EXPECT_EQ(p.of("#s2"), "") << "below the scope's limit";
  EXPECT_EQ(p.of("#s3"), "") << "outside the scope";
  EXPECT_EQ(p.of("#l"), "ba");
  EXPECT_EQ(p.of("#m"), "b");
  EXPECT_EQ(p.of("#u"), "b");
  EXPECT_EQ(p.of("#t"), "") << "the starting style's rules are not the style's";
}

TEST(CssomPseudoDeclared, TheUserAgentsAndTheUsersSheets) {
  Pg p("p{color:red}", "<p id=p>x<q id=q>y</q></p>");
  EXPECT_EQ(p.of("#q"), "");
  GMARK_CSS_Sheet * standard = nullptr;
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(p.d(), GMARK_CSS_HTML_UA_STANDARD, &standard, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(p.of("#q"), "ba") << "the quotes of a q element";
  EXPECT_EQ(p.of("#p"), "");
  cod::Compiled user("p::first-line{color:red}");
  ASSERT_EQ(gmark_cssom_document_register_sheet(p.d(), GMARK_CSS_ORIGIN_USER, user.s, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(p.of("#p"), "l");
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(p.d(), user.s, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(p.of("#p"), "");
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(p.d(), standard, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(p.of("#q"), "");
  gmark_css_sheet_free(standard);
}

/* ---- shadow trees --------------------------------------------------------------------------------------------------------------------------------------- */

TEST(CssomPseudoDeclared, HostSlottedAndPartRulesAndTheTreeOfTheElement) {
  synth::Tree t;
  t.table.inheritance_parent = [](void * user, GMARK_CSS_Element_Handle h) -> GMARK_CSS_Element_Handle {
    const synth::El & e = static_cast<synth::Tree *>(user)->e[synth::Tree::idx(h)];
    return synth::Tree::H(e.slot ? e.slot : e.parent ? e.parent : e.host);
  };
  GMARK_CSS_Selector_Match_Options mo = gmark_css_selector_match_options_default();
  mo.html_document = true;
  cod::Doc doc([&](GMARK_CSSOM_Config & c) {
    c.element_interface = &t.table;
    c.match_options = &mo;
    c.computed_trust_tree_changed = true;
  });
  ASSERT_EQ(doc.status, GMARK_CSS_OK);
  const int host = t.add(0, "div", "host");
  const int light = t.add(host, "p", "light");
  const int tree = t.attach_shadow(host);
  const int slot = t.add_in_shadow(tree, "slot", "slot");
  const int part = t.add_in_shadow(tree, "p", "part");
  const int plain = t.add_in_shadow(tree, "p", "plain");
  t.e[light].slot = slot;
  t.e[part].parts.insert({host, "x"});
  cod::Scope scope(doc.d, synth::Tree::scope_handle(tree), true, gmark_cssom_document_scope(doc.d));
  ASSERT_EQ(scope.status, GMARK_CSS_OK);
  std::vector<std::unique_ptr<cod::Sheet>> sheets;
  const auto put = [&](GMARK_CSSOM_Scope * s, const char * text) {
    sheets.push_back(std::make_unique<cod::Sheet>(doc, text));
    ASSERT_EQ(gmark_cssom_scope_insert_sheet(s, sheets.back()->s, gmark_cssom_scope_sheet_count(s), nullptr), GMARK_CSS_OK);
  };
  const auto of = [&](int e) { return four(doc.d, synth::Tree::H(e)); };
  for (const int e : {host, light, slot, part, plain}) {
    EXPECT_EQ(of(e), "") << e;
  }
  put(scope.s, ":host::before{content:'h'}");
  EXPECT_EQ(of(host), "b");
  put(scope.s, "::slotted(p)::after{content:'s'}");
  EXPECT_EQ(of(light), "a");
  put(gmark_cssom_document_scope(doc.d), "::part(x)::first-line{color:red}");
  EXPECT_EQ(of(part), "l");
  EXPECT_EQ(of(plain), "");
  put(gmark_cssom_document_scope(doc.d), "p::before{content:'d'}");
  EXPECT_EQ(of(light), "ba") << "the document's rule for an element of the document's tree";
  EXPECT_EQ(of(plain), "") << "and not for one of the shadow tree";
  put(scope.s, "p::first-letter{color:red}");
  EXPECT_EQ(of(plain), "f");
  EXPECT_EQ(of(part), "lf");
  EXPECT_EQ(of(light), "ba");
  put(scope.s, ":host::part(x)::after{content:'p'}");
  EXPECT_EQ(of(part), "alf");
  EXPECT_EQ(of(slot), "");
  cod::Compiled ua("p::after{content:'u'}");
  ASSERT_EQ(gmark_cssom_document_register_sheet(doc.d, GMARK_CSS_ORIGIN_USER_AGENT, ua.s, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(of(plain), "af") << "the user agent's sheet is of no tree";
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(doc.d, ua.s, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(of(plain), "f");
}

/* ---- edits ---------------------------------------------------------------------------------------------------------------------------------------------- */

TEST(CssomPseudoDeclared, EachEditThatAddsOrRemovesAMatchMovesTheAnswer) {
  Pg p("p{color:red} .on::before{content:'b'} .up p::after{content:'a'} p:first-child::first-line{color:red} [data-x]::first-letter{color:red}", "<div id=o><p id=a>x</p><p id=b>x</p></div>");
  /* an element whose version was asked for is remembered across states of the document, as a layout's are */
  uint64_t version = 0;
  ASSERT_EQ(gmark_cssom_document_computed_style_version(p.d(), p.handle("#b"), nullptr, 0, &version), GMARK_CSS_OK);
  EXPECT_EQ(p.of("#a"), "l");
  EXPECT_EQ(p.of("#b"), "");
  set_attr(p.el("#b"), "class", "on");
  EXPECT_EQ(p.of("#b"), "b");
  set_attr(p.el("#o"), "class", "up");
  EXPECT_EQ(p.of("#b"), "ba") << "an ancestor's class";
  set_attr(p.el("#b"), "data-x", "1");
  EXPECT_EQ(p.of("#b"), "baf");
  set_attr(p.el("#o"), "class", "");
  set_attr(p.el("#b"), "class", "");
  EXPECT_EQ(p.of("#b"), "f");
  ASSERT_EQ(gmark_tree_remove(p.el("#a")), GMARK_TREE_OK);
  EXPECT_EQ(p.of("#b"), "lf") << "it is the first child now";
  GMARK_CSSOM_Sheet * sheet = p.sheet(p.el("#s"));
  ASSERT_NE(sheet, nullptr);
  const char * const rule = "p::before{content:'new'}";
  ASSERT_EQ(gmark_cssom_sheet_insert_rule(sheet, rule, std::strlen(rule), 0, nullptr, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(p.of("#b"), "blf");
  ASSERT_EQ(gmark_cssom_sheet_delete_rule(sheet, 0, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(p.of("#b"), "lf");
  ASSERT_EQ(gmark_cssom_sheet_insert_rule(sheet, "p::after{}", 10, 0, nullptr, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(p.of("#b"), "lf");
  gmark_cssom_sheet_release(sheet);
}

/* ---- the conditions of containers ----------------------------------------------------------------------------------------------------------------------- */

std::map<const void *, double> * g_widths = nullptr;

TEST(CssomPseudoDeclared, AContainerQueryIsReadReportedAndAskedAgain) {
  std::map<const void *, double> widths;
  g_widths = &widths;
  Pg p("#o,#t{container-type:inline-size} @container (width > 50px){#t::before{content:'w'}} @container (width > 500px){#u::after{content:'v'}}", "<div id=o><div id=t>x</div><div id=u>y</div></div>");
  GMARK_CSS_Container_Interface ci;
  ASSERT_EQ(gmark_cssom_document_container_interface(p.d(), &ci), GMARK_CSS_OK);
  ci.content_box = [](void *, GMARK_CSS_Element_Handle element, GMARK_CSS_Container_Pseudo, GMARK_CSS_Container_Metrics * out) {
    const auto it = g_widths->find(element);
    if (it == g_widths->end()) {
      return false;
    }
    *out = {it->second, 10};
    return true;
  };
  GMARK_CSS_Conditions_Options co = gmark_css_conditions_options_default();
  co.element_interface = gmark_css_markup_interface(p.page->adapter);
  co.container = &ci;
  GMARK_CSS_Conditions * conditions = nullptr;
  ASSERT_EQ(gmark_css_conditions_new(R(), &co, &conditions), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_set_conditions(p.d(), conditions, nullptr), GMARK_CSS_OK);
  widths[p.handle("#o")] = 100;
  widths[p.handle("#t")] = 10;
  ASSERT_EQ(gmark_cssom_document_track_container_reads(p.d(), true), GMARK_CSS_OK);
  /* the answer alone, with no style asked for: the report has its reads, and a pseudo-element reads the element it is on */
  bool yes = true;
  ASSERT_EQ(gmark_cssom_document_pseudo_element_declared(p.d(), p.handle("#t"), "::before", 8, &yes), GMARK_CSS_OK);
  EXPECT_FALSE(yes);
  const GMARK_CSS_Condition_Call * call = nullptr;
  ASSERT_EQ(gmark_cssom_document_container_reads(p.d(), &call), GMARK_CSS_OK);
  const auto readers = [&](const char * container) {
    size_t n = 0;
    EXPECT_EQ(gmark_css_condition_call_visit_readers(call, p.handle(container), GMARK_CSS_CONTAINER_NO_PSEUDO, GMARK_CSS_CONTAINER_READ_SIZE,
        [](void * user, const GMARK_CSS_Container_Read *) {
          ++*static_cast<size_t *>(user);
          return true;
        }, &n), GMARK_CSS_OK);
    return n;
  };
  EXPECT_EQ(readers("#t"), 1u);
  EXPECT_EQ(readers("#o"), 0u);
  ASSERT_EQ(gmark_cssom_document_pseudo_element_declared(p.d(), p.handle("#u"), "::after", 7, &yes), GMARK_CSS_OK);
  EXPECT_FALSE(yes);
  EXPECT_EQ(readers("#o"), 1u);
  EXPECT_EQ(p.of("#t"), "");
  widths[p.handle("#t")] = 60;
  gmark_cssom_document_containers_changed(p.d());
  EXPECT_EQ(p.of("#t"), "b");
  EXPECT_EQ(p.of("#u"), "");
  widths[p.handle("#o")] = 600;
  gmark_cssom_document_containers_changed(p.d());
  EXPECT_EQ(p.of("#u"), "a");
  gmark_cssom_document_set_conditions(p.d(), nullptr, nullptr);
  gmark_css_conditions_free(conditions);
  g_widths = nullptr;
}

/* ---- transitions ---------------------------------------------------------------------------------------------------------------------------------------- */

/* A transition outlives the rule that declared for the pseudo-element: the running value is above every rule, and the answer is yes until it is gone. */
TEST(CssomPseudoDeclared, ATransitionThatOutlivesItsRule) {
  Tr t(page("#t.on::before{color:rgb(0,0,100)} #t{color:rgb(0,0,0)} #t::before{content:'x';transition:color 1s linear}"));
  const void * const h = t.m.handle("#t");
  t.at(0);
  t.flush("#t", "::before");
  t.set_class("#t", "on");
  t.flush("#t", "::before");
  t.at(500);
  EXPECT_EQ(t.width("#t", "::before", "color"), "rgb(0, 0, 50)");
  GMARK_CSSOM_Sheet * sheet = t.m.sheet(t.m.el("#s"));
  ASSERT_NE(sheet, nullptr);
  for (int i = 0; i < 3; i++) {
    ASSERT_EQ(gmark_cssom_sheet_delete_rule(sheet, 0, nullptr), GMARK_CSS_OK);
  }
  gmark_cssom_sheet_release(sheet);
  EXPECT_EQ(t.width("#t", "::before", "color"), "rgb(0, 0, 50)") << "no rule is left, and the transition is not flushed away yet";
  EXPECT_TRUE(declared(t.m.d(), h, "::before"));
  EXPECT_FALSE(declared(t.m.d(), h, "::first-line"));
  ASSERT_EQ(gmark_cssom_transition_tracker_forget(t.tracker, h, nullptr), GMARK_CSS_OK);
  EXPECT_FALSE(declared(t.m.d(), h, "::before"));
}

/* ---- no style, bad arguments, the kept answer ----------------------------------------------------------------------------------------------------------- */

TEST(CssomPseudoDeclared, WhereThereIsNoStyleNothingIsDeclaredAndTheElementIsNotAsked) {
  Layout lay;
  Pg p("p::before{content:'b'}", "<p id=a>x</p><p id=b>x</p>", [&](GMARK_CSSOM_Config & c) { lay.install(c); });
  lay.unrendered.insert(p.handle("#b"));
  const void * const a = p.handle("#a");
  EXPECT_EQ(p.of("#a"), "b");
  EXPECT_EQ(p.of("#b"), "");
  lay.unrendered.clear();
  EXPECT_EQ(p.of("#b"), "b");
  bool out = true;
  EXPECT_EQ(gmark_cssom_document_pseudo_element_declared(p.d(), a, "::nonsense", 10, &out), GMARK_CSS_OK);
  EXPECT_FALSE(out);
  EXPECT_EQ(gmark_cssom_document_pseudo_element_declared(p.d(), a, "::nth-fragment(1)", 17, &out), GMARK_CSS_OK);
  EXPECT_TRUE(out) << "a fragment box is styled as its element";
  for (const char * bad : {"", "before"}) {
    EXPECT_EQ(gmark_cssom_document_pseudo_element_declared(p.d(), a, bad, std::strlen(bad), &out), GMARK_CSS_E_INVALID) << bad;
  }
  EXPECT_EQ(gmark_cssom_document_pseudo_element_declared(p.d(), a, nullptr, 0, &out), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_pseudo_element_declared(p.d(), a, "::before", 8, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_pseudo_element_declared(p.d(), nullptr, "::before", 8, &out), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_pseudo_element_declared(nullptr, a, "::before", 8, &out), GMARK_CSS_E_INVALID);
}

TEST(CssomPseudoDeclared, TheRulesAreWalkedOnceInAStateOfTheDocumentAndNoStyleIsMade) {
  Pg p("p{color:red} p::after{content:'a'}", "<p id=a>x</p>");
  const void * const a = p.handle("#a");
  const auto ask = [&] {
    std::string out;
    for (const char * const pseudo : kAsked) {
      bool yes = false;
      EXPECT_EQ(gmark_cssom_document_pseudo_element_declared(p.d(), a, pseudo, std::strlen(pseudo), &yes), GMARK_CSS_OK);
      out += yes ? "1" : "0";
    }
    return out;
  };
  (void)p.value("#a", "color");
  const GMARK_CSSOM_Counters before = p.dc();
  EXPECT_EQ(ask(), "0100");
  EXPECT_EQ(p.dc().computed_pseudo_probes, before.computed_pseudo_probes + 4);
  EXPECT_EQ(ask(), "0100");
  EXPECT_EQ(p.dc().computed_pseudo_probes, before.computed_pseudo_probes + 4);
  EXPECT_EQ(p.dc().computed_computes, before.computed_computes) << "the element's own style was there, and no other is made";
  EXPECT_EQ(p.dc().computed_version_hashes, before.computed_version_hashes);
  gmark_cssom_document_tree_changed(p.d());
  EXPECT_EQ(ask(), "0100");
  EXPECT_EQ(p.dc().computed_pseudo_probes, before.computed_pseudo_probes + 8);
}

/* A callback of the walk moves the containers and reads another style, which begins the next state: the answer is of the state before, and is not kept. */
TEST(CssomPseudoDeclared, AnAnswerFoundWhileTheStateMovedIsNotKept) {
  static GMARK_CSSOM_Document * document = nullptr;
  static const void * other = nullptr;
  static int calls = 0;
  calls = 0;
  GMARK_CSSOM_Layout_Interface iface{};
  iface.size = sizeof iface;
  iface.transition_version = [](void *) -> uint64_t { return 0; };
  iface.transitions = [](void *, const void *, const GMARK_CSS_Selector_List * pseudo, const GMARK_CSS_Transition_Set ** set, double * ms) {
    *set = nullptr;
    *ms = 0;
    if (document && pseudo && calls++ == 0) {
      uint64_t v = 0;
      gmark_cssom_document_containers_changed(document);
      EXPECT_EQ(gmark_cssom_document_computed_style_version(document, other, nullptr, 0, &v), GMARK_CSS_OK);
    }
    return GMARK_CSS_OK;
  };
  Pg p("p{color:red}", "<p id=a>x</p><p id=b>x</p>", [&](GMARK_CSSOM_Config & c) { c.layout = &iface; });
  other = p.handle("#b");
  uint64_t version = 0;   /* the element is remembered across states of the document */
  ASSERT_EQ(gmark_cssom_document_computed_style_version(p.d(), p.handle("#a"), nullptr, 0, &version), GMARK_CSS_OK);
  document = p.d();
  const auto ask = [&] {
    const uint64_t was = p.dc().computed_pseudo_probes;
    bool yes = true;
    EXPECT_EQ(gmark_cssom_document_pseudo_element_declared(p.d(), p.handle("#a"), "::before", 8, &yes), GMARK_CSS_OK);
    EXPECT_FALSE(yes);
    return p.dc().computed_pseudo_probes - was;
  };
  EXPECT_EQ(ask(), 1u);
  EXPECT_EQ(calls, 1);
  EXPECT_EQ(ask(), 1u) << "not kept";
  EXPECT_EQ(ask(), 0u) << "that one is";
  document = nullptr;
}

/* ---- allocation failure --------------------------------------------------------------------------------------------------------------------------------- */

TEST(CssomPseudoDeclared, EveryAllocationIsFailedInTurn) {
  for (const char * const pseudo : {"::before", "::after"}) {
    size_t failed_runs = 0;
    for (size_t n = 1; n < 4000; n++) {
      FaultAllocator fa;
      bool fired = false;
      {
        Pg p("p{color:red} @scope(body){p::before{content:'b'}}", "<p id=a>x</p>", nullptr, &fa.alloc);
        const void * const h = p.handle("#a");
        (void)p.value("#a", "color");   /* the compute context is made: the sweep is of the question */
        gmark_cssom_document_tree_changed(p.d());
        bool out = pseudo[2] == 'a';
        const bool was = out;
        fa.arm(n);
        const GMARK_CSS_Status st = gmark_cssom_document_pseudo_element_declared(p.d(), h, pseudo, std::strlen(pseudo), &out);
        fa.disarm();
        fired = fa.failed;
        if (st != GMARK_CSS_OK) {
          failed_runs++;
          EXPECT_EQ(st, GMARK_CSS_E_OOM) << n;
          EXPECT_EQ(out, was) << "written only on success";
        }
        else {
          EXPECT_EQ(out, !was) << n;
        }
        EXPECT_EQ(declared(p.d(), h, pseudo), !was) << n;
      }
      EXPECT_TRUE(fa.live.empty()) << "a leak after failing allocation " << n;
      EXPECT_EQ(fa.bad_frees, 0u);
      if (!fired) {
        break;
      }
    }
    EXPECT_GT(failed_runs, 0u);
  }
}

}  // namespace

namespace {

/* the wider question and the one about `content`, as two letters; asked before a style of the pseudo-element is made */
std::string both(Pg & p, const char * selector, const char * pseudo) {
  bool any = false, content = false;
  EXPECT_EQ(gmark_cssom_document_pseudo_element_declared(p.d(), p.handle(selector), pseudo, std::strlen(pseudo), &any), GMARK_CSS_OK);
  EXPECT_EQ(gmark_cssom_document_pseudo_element_content_declared(p.d(), p.handle(selector), pseudo, std::strlen(pseudo), &content), GMARK_CSS_OK);
  return std::string(any ? "d" : "-") + (content ? "c" : "-");
}

TEST(CssomPseudoDeclared, TheQuestionAboutContentCountsOnlyWhatCanGiveIt) {
  Pg p("::scroll-button(*){display:inline-block;letter-spacing:initial} @keyframes k{to{content:'z'}} #c::scroll-button(down){content:'v'} #a::scroll-button(down){all:inherit}"
       "#k::scroll-button(down){animation-name:k} #s::scroll-button(down){animation:k 1s}",
      "<div id=n></div><div id=c></div><div id=a></div><div id=k></div><div id=s></div>");
  EXPECT_EQ(both(p, "#n", "::scroll-button(block-end)"), "d-") << "a look for every button, and no content for any";
  EXPECT_EQ(both(p, "#c", "::scroll-button(block-end)"), "dc");
  EXPECT_EQ(both(p, "#c", "::scroll-button(block-start)"), "d-") << "another button's content";
  EXPECT_EQ(both(p, "#a", "::scroll-button(block-end)"), "dc");
  EXPECT_EQ(both(p, "#k", "::scroll-button(block-end)"), "dc");
  EXPECT_EQ(both(p, "#s", "::scroll-button(block-end)"), "dc");
  bool out = true;
  EXPECT_EQ(gmark_cssom_document_pseudo_element_content_declared(p.d(), p.handle("#c"), nullptr, 0, &out), GMARK_CSS_E_INVALID);
  EXPECT_TRUE(out) << "written only on success";
}

}  // namespace
