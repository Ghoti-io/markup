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
 * The matcher (css_match.h) and the Markup queries (tree_query.h), each test named for the rule it holds and quoting the sentence of the served drafts that decides it
 * where it is short. The tree is parsed from HTML or XML text and queried by selector, so every test goes through the adapter and the queries as a caller does.
 */

#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css.h>
#include <ghoti.io/markup/tree/tree_query.h>

#include "../css_match_test_support.h"
#include "../cpu_time.h"

using cmatch::all;
using cmatch::Doc;
using cmatch::matches;
using cmatch::within;

namespace {

const char * const kPage = R"(<!DOCTYPE html>
<html lang="en"><head><title>t</title></head>
<body id="body">
<div id="root" class="a b">
 <p id="p1" class="x">one</p>
 <p id="p2" class="x y" title="Hello World">two</p>
 <span id="s1" data-k="a-b" data-t="Foo">s</span>
 <p id="p3">three <b id="b1">b</b></p>
 <ul id="ul"><li id="l1" class="x">1</li><li id="l2">2</li><li id="l3" class="x">3</li><li id="l4">4</li><li id="l5" class="x">5</li></ul>
 <div id="empty"></div>
 <div id="wsonly"> </div>
 <a id="a1" href="u">link</a><a id="a2">nolink</a>
</div>
<form id="f"><input id="i1" type="checkbox" checked><input id="i2" type="TEXT" disabled required placeholder="p"><fieldset id="fs" disabled><legend id="lg"><input id="i3"></legend><input id="i4"></fieldset><input id="i5" readonly></form>
<my-el id="ce"></my-el>
<p id="pde" lang="de-CH">de</p><p id="pun" lang="">un</p>
<div id="rtl" dir="rtl"><p id="pr">x</p></div><p id="pa" dir="auto">&#x5E9;&#x5DC;&#x5D5;&#x5DD;</p>
</body></html>
)";

class CssMatch : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(d.html(kPage));
  }
  Doc d;
};

}  // namespace

TEST_F(CssMatch, TypeClassIdAndAttributeSelectors) {
  EXPECT_EQ(all(d, ".x"), "p1 p2 l1 l3 l5");
  EXPECT_EQ(all(d, "p.x"), "p1 p2");
  EXPECT_EQ(all(d, ".x.y"), "p2");
  EXPECT_EQ(all(d, "#p3"), "p3");
  EXPECT_EQ(all(d, "div#root.a.b"), "root");
  EXPECT_EQ(all(d, "[title]"), "p2");
  EXPECT_EQ(all(d, "[title=\"Hello World\"]"), "p2");
  EXPECT_EQ(all(d, "[title|=Hello]"), "") << "\"Hello World\" is neither \"Hello\" nor \"Hello-\" and more";
  EXPECT_EQ(all(d, "[data-k|=a]"), "s1");
  EXPECT_EQ(all(d, "[title~=World]"), "p2");
  EXPECT_EQ(all(d, "[title~=\"Hello World\"]"), "") << "a word has no white space";
  EXPECT_EQ(all(d, "[title^=Hel]"), "p2");
  EXPECT_EQ(all(d, "[title$=ld]"), "p2");
  EXPECT_EQ(all(d, "[title*=\"o W\"]"), "p2");
  EXPECT_EQ(all(d, "[title*=\"\"]"), "") << "\"If the value is the empty string then the selector does not represent anything\"";
  EXPECT_EQ(all(d, "[title^=\"\"]"), "");
  EXPECT_EQ(all(d, "[title$=\"\"]"), "");
  EXPECT_EQ(all(d, "[class~=\"\"]"), "");
  EXPECT_EQ(all(d, "*|p.x"), "p1 p2");
  EXPECT_EQ(all(d, "|p"), "") << "no namespace: an HTML element is in the HTML namespace";
}

TEST_F(CssMatch, TheHtmlCaseRulesForNamesAndTheValuesOfAListedAttribute) {
  // HTML Standard, "Case-sensitivity of selectors": the type selector and the attribute name are lowercased for an HTML element in an HTML document
  EXPECT_EQ(all(d, "P.x"), "p1 p2");
  EXPECT_EQ(all(d, "[TITLE]"), "p2");
  EXPECT_EQ(all(d, "[data-t=foo]"), "") << "data-t is not on the list of attributes whose values are compared ignoring case";
  EXPECT_EQ(all(d, "[data-t=foo i]"), "s1");
  EXPECT_EQ(all(d, "[data-t=Foo s]"), "s1");
  EXPECT_EQ(all(d, "[data-t=FOO s]"), "");
  EXPECT_EQ(all(d, "input[type=text]"), "i2") << "type is on the list, and the value is TEXT";
  EXPECT_EQ(all(d, "input[type=text s]"), "") << "\"An explicit flag, such as s, can force case-sensitive matching\"";
  EXPECT_EQ(all(d, "input[type=TEXT]"), "i2");
  EXPECT_EQ(all(d, ".X"), "") << "classes are case-sensitive in standards mode";
  EXPECT_EQ(all(d, "#ROOT"), "");
  Doc x;
  ASSERT_TRUE(x.xml("<r><P id=\"u\"/><p id=\"l\" Foo=\"1\"/></r>"));
  EXPECT_EQ(all(x, "p"), "l") << "an XML document compares names exactly";
  EXPECT_EQ(all(x, "P"), "u");
  EXPECT_EQ(all(x, "[foo]"), "");
  EXPECT_EQ(all(x, "[Foo]"), "l");
}

TEST_F(CssMatch, QuirksModeCompareClassAndIdIgnoringCaseAndStandardsModeDoesNot) {
  Doc q;
  ASSERT_TRUE(q.html("<html><body><div id=\"Box\" class=\"Foo bar\"></div></body></html>"));
  EXPECT_EQ(gmark_tree_document_mode(q.doc), GMARK_TREE_MODE_QUIRKS) << "no doctype";
  EXPECT_EQ(all(q, "#box"), "Box");
  EXPECT_EQ(all(q, ".foo"), "Box");
  EXPECT_EQ(all(q, "[class=\"foo bar\"]"), "") << "\"This doesn't apply to [id] or [class] attribute selectors\"";
  EXPECT_EQ(all(d, "#BODY"), "");
}

TEST_F(CssMatch, Combinators) {
  EXPECT_EQ(within(d, "root", ":scope > p"), "p1 p2 p3");
  EXPECT_EQ(all(d, "#root > p"), "p1 p2 p3");
  EXPECT_EQ(all(d, "#root p"), "p1 p2 p3");
  EXPECT_EQ(all(d, "body p"), "p1 p2 p3 pde pun pr pa");
  EXPECT_EQ(all(d, "div > p"), "p1 p2 p3 pr");
  EXPECT_EQ(all(d, "p + span"), "s1");
  EXPECT_EQ(all(d, "#p1 + p"), "p2");
  EXPECT_EQ(all(d, "#p1 ~ p"), "p2 p3");
  EXPECT_EQ(all(d, "#p2 ~ *"), "s1 p3 ul empty wsonly a1 a2");
  EXPECT_EQ(all(d, "a + a"), "a2");
  EXPECT_EQ(all(d, "html body div ul li"), "l1 l2 l3 l4 l5");
  EXPECT_EQ(all(d, "div ul > li"), "l1 l2 l3 l4 l5");
  EXPECT_EQ(all(d, "#root > li"), "") << "an li is not a child of the root";
  EXPECT_EQ(all(d, "p ~ p + a"), "") << "after a p comes a span";
  EXPECT_EQ(all(d, "span ~ ul > li + li"), "l2 l3 l4 l5");
  EXPECT_EQ(all(d, "a || b"), "") << "\"the column combinator ... never matches\" here: no tree interface has columns";
}

TEST(CssMatchMemo, AnAnswerKeptForAnAncestorIsNotWrittenOverTheOnesAboveIt) {
  // found by the fuzz harness with a naive reference: the climb past an ancestor whose answer was already kept stored its own answer for every element above that one too
  Doc d;
  ASSERT_TRUE(d.html("<!DOCTYPE html><c><p id=\"p\"><a id=\"a\"><b id=\"b1\"><b id=\"b2\"></b></b></a><b id=\"b3\"></b></p></c>"));
  EXPECT_EQ(all(d, "a b"), "b1 b2");
  EXPECT_EQ(all(d, ":is(a b)"), "b1 b2");
  EXPECT_EQ(all(d, "a ~ b"), "b3") << "the same climb along the earlier siblings";
  EXPECT_EQ(all(d, "a ~ b ~ b"), "");
  Doc s;
  ASSERT_TRUE(s.html("<!DOCTYPE html><x><a id=\"a\"></a><b id=\"b1\"></b><b id=\"b2\"></b></x><x><b id=\"b3\"></b><b id=\"b4\"></b></x>"));
  EXPECT_EQ(all(s, "a ~ b"), "b1 b2");
  EXPECT_EQ(all(s, "a ~ b ~ b"), "b2");
}

TEST_F(CssMatch, StructuralPseudoClasses) {
  EXPECT_EQ(all(d, "li:first-child"), "l1");
  EXPECT_EQ(all(d, "li:last-child"), "l5");
  EXPECT_EQ(all(d, "li:only-child"), "");
  EXPECT_EQ(all(d, "#pr:only-child"), "pr");
  EXPECT_EQ(all(d, "li:nth-child(2n+1)"), "l1 l3 l5");
  EXPECT_EQ(all(d, "li:nth-child(even)"), "l2 l4");
  EXPECT_EQ(all(d, "li:nth-child(-n+2)"), "l1 l2");
  EXPECT_EQ(all(d, "li:nth-child(n+4)"), "l4 l5");
  EXPECT_EQ(all(d, "li:nth-child(0n+3)"), "l3");
  EXPECT_EQ(all(d, "li:nth-child(3n-1)"), "l2 l5");
  EXPECT_EQ(all(d, "li:nth-last-child(1)"), "l5");
  EXPECT_EQ(all(d, "li:nth-last-child(2n)"), "l2 l4");
  EXPECT_EQ(all(d, "li:nth-child(2n+1 of .x)"), "l1 l5") << "positions among the siblings that match S: l1, l3, l5 are 1, 2, 3";
  EXPECT_EQ(all(d, "li:nth-child(2 of .x)"), "l3");
  EXPECT_EQ(all(d, "li:nth-last-child(1 of .x)"), "l5");
  EXPECT_EQ(all(d, "li:nth-child(1 of :not(.x))"), "l2");
  EXPECT_EQ(all(d, "li:nth-child(1 of .x, #l4)"), "l1");
  EXPECT_EQ(all(d, ":nth-child(1 of .x)"), "p1 l1") << "an element that does not match S is not counted and has no position: the others in the document order";
  EXPECT_EQ(all(d, "li:nth-of-type(3)"), "l3");
  EXPECT_EQ(all(d, "#root > p:nth-of-type(2)"), "p2");
  EXPECT_EQ(all(d, "#root > p:nth-last-of-type(1)"), "p3");
  EXPECT_EQ(all(d, "#root > p:first-of-type"), "p1");
  EXPECT_EQ(all(d, "#root > p:last-of-type"), "p3");
  EXPECT_EQ(all(d, "#root span:only-of-type"), "s1");
  EXPECT_EQ(all(d, "#root > div:only-of-type"), "") << "two divs below the root";
  EXPECT_EQ(all(d, ":root"), "<html>");
  EXPECT_EQ(all(d, "div:empty"), "empty") << "\"only element nodes and content nodes whose data has a non-zero length must be considered as affecting emptiness\"";
  EXPECT_EQ(all(d, "#wsonly:empty"), "");
  EXPECT_EQ(all(d, "html:first-child"), "<html>") << "the root element is first among its (one) siblings";
}

TEST_F(CssMatch, LogicalPseudoClasses) {
  EXPECT_EQ(all(d, ":is(p, li).x"), "p1 p2 l1 l3 l5");
  EXPECT_EQ(all(d, ":where(p, li):not(.x)"), "p3 l2 l4 pde pun pr pa");
  EXPECT_EQ(all(d, "li:not(.x, #l2)"), "l4");
  EXPECT_EQ(all(d, ":is()"), "");
  EXPECT_EQ(all(d, "li:is(.x, ::bogus)"), "l1 l3 l5") << "the entry that is not a selector never matches";
  EXPECT_EQ(all(d, "li:not(:is(.x))"), "l2 l4");
  EXPECT_EQ(all(d, ":is(ul, ol) > li:nth-child(1)"), "l1");
  EXPECT_EQ(all(d, ":not(:not(#l1))#l1"), "l1");
  EXPECT_EQ(all(d, ":is(div p, section p) b"), "b1");
}

TEST_F(CssMatch, ScopeIsTheElementTheQueryIsOnAndTheRootElseWhere) {
  EXPECT_EQ(within(d, "root", ":scope > p"), "p1 p2 p3");
  EXPECT_EQ(within(d, "root", ":scope"), "") << "the results are descendants, not the scope itself";
  EXPECT_EQ(all(d, ":scope"), "<html>") << "\"if there is no scoping root, :scope is :root\"";
  EXPECT_EQ(within(d, "ul", ":scope > li:first-child"), "l1");
  EXPECT_EQ(within(d, "ul", "div :scope > li"), "l1 l2 l3 l4 l5") << "a selector may reach above the scope; only its results may not";
  EXPECT_EQ(within(d, "ul", ":not(:scope) li"), "l1 l2 l3 l4 l5");
  const GMARK_Tree_Node * el = d.at("l3");
  EXPECT_TRUE(matches(el, ":scope"));
  EXPECT_TRUE(matches(el, ":scope.x"));
  EXPECT_TRUE(matches(el, "ul > :scope"));
  EXPECT_FALSE(matches(el, "ul > :scope + li")) << "matches() has :scope = the element itself, and l3 follows l2";
  GMARK_Tree_Node * out = nullptr;
  ASSERT_EQ(gmark_tree_closest(el, ":scope", 6, nullptr, &out, nullptr), GMARK_TREE_OK);
  EXPECT_EQ(out, el);
}

TEST_F(CssMatch, ClosestIsInclusiveOfTheElementAndMatchesAndNoMatchAreAnswers) {
  GMARK_Tree_Node * out = nullptr;
  const GMARK_Tree_Node * l3 = d.at("l3");
  ASSERT_EQ(gmark_tree_closest(l3, "li", 2, nullptr, &out, nullptr), GMARK_TREE_OK);
  EXPECT_EQ(out, l3) << "\"closest\" of a matching element is itself";
  ASSERT_EQ(gmark_tree_closest(l3, "ul", 2, nullptr, &out, nullptr), GMARK_TREE_OK);
  EXPECT_EQ(cmatch::id_of(out), "ul");
  ASSERT_EQ(gmark_tree_closest(l3, "div", 3, nullptr, &out, nullptr), GMARK_TREE_OK);
  EXPECT_EQ(cmatch::id_of(out), "root");
  ASSERT_EQ(gmark_tree_closest(l3, "table", 5, nullptr, &out, nullptr), GMARK_TREE_OK);
  EXPECT_EQ(out, nullptr);
  ASSERT_EQ(gmark_tree_closest(l3, "#root > ul > :scope", 19, nullptr, &out, nullptr), GMARK_TREE_OK);
  EXPECT_EQ(out, l3);
  EXPECT_TRUE(matches(l3, "li.x"));
  EXPECT_FALSE(matches(l3, "li.y"));
  EXPECT_FALSE(matches(l3, "li::before")) << "a pseudo-element never matches in a query";
  EXPECT_FALSE(matches(l3, "li:visited"));
}

// Selectors 4, "forgiving selector list": an invalid entry is kept and never matches, and a comma inside the arguments of an unknown pseudo-class or inside an attribute selector's brackets is not the list's:
// css/selectors/forgiving-selector-list-comma-in-block.html asks `:is(:unknown-pseudo(1, .b, .c))` and `:is(.x[a, .b, .c])` to match nothing, and `:is(:unknown-pseudo(1, .x), .b)` to match `.b`.
TEST_F(CssMatch, AForgivingListSplitsAtTopLevelCommasOnly) {
  for (const char * pseudo : {"is", "where"}) {
    for (const char * invalid : {":unknown-pseudo(1, p, li)", ":unknown-pseudo(p, li, p)", ":unknown-pseudo(p, li) p", ".x[a, p, li]"}) {
      const std::string selector = std::string(":") + pseudo + "(" + invalid + ")";
      EXPECT_EQ(all(d, selector.c_str()), "") << selector;
    }
    const std::string rescued = std::string(":") + pseudo + "(:unknown-pseudo(1, x), li)";
    EXPECT_EQ(all(d, rescued.c_str()), all(d, "li")) << rescued << ": a valid entry after an invalid one that holds a comma still matches";
  }
}

TEST_F(CssMatch, SyntaxErrorsAreReportedAsAnErrorWithTheDiagnosticAndNothingElse) {
  GMARK_Tree_Node * out = nullptr;
  GMARK_Tree_Query_Result r;
  std::memset(&r, 0, sizeof r);
  EXPECT_EQ(gmark_tree_query_selector(d.root(), "p:", 2, nullptr, &out, &r), GMARK_TREE_E_SELECTOR);
  EXPECT_EQ(out, nullptr);
  EXPECT_GE(gmark_css_selector_result_diagnostic_count(&r.selector), 1u);
  gmark_tree_query_result_free(&r);
  EXPECT_EQ(all(d, ""), "!syntax");
  EXPECT_EQ(all(d, "div,"), "!syntax");
  EXPECT_EQ(all(d, "ns|div"), "!syntax") << "an undeclared namespace is a syntax error";
  EXPECT_EQ(all(d, ">*"), "!syntax") << "a relative selector is not a selector";
  EXPECT_EQ(all(d, "div::example"), "!syntax");
  EXPECT_EQ(all(d, ".5cm"), "!syntax");
  EXPECT_EQ(all(d, "div % address, p"), "!syntax");
  EXPECT_EQ(all(d, ":is(.a, ::b), .x"), "root p1 p2 l1 l3 l5") << "a forgiving list inside does not make the query fail";
  // Selectors 4, "Compatibility": qS and qSA do not throw for a ::-webkit- pseudo-element, which matches nothing; "webkit-prefix without dash is invalid" and so is a second pseudo-element
  EXPECT_EQ(all(d, "li::-webkit-something-invalid"), "");
  EXPECT_EQ(all(d, "li::-webkit-something-invalid:hover"), "");
  EXPECT_EQ(all(d, "li::-webkit-something-invalid:active"), "");
  EXPECT_EQ(all(d, "li::-webkit-something-invalid, li"), "l1 l2 l3 l4 l5") << "the rest of the list still matches";
  EXPECT_EQ(all(d, "li::-webkit-something-invalid::before"), "!syntax");
  EXPECT_EQ(all(d, "li::-webkitfoo"), "!syntax");
}

TEST_F(CssMatch, LinkStatesWithVisitedNeverMatching) {
  EXPECT_EQ(all(d, "a:link"), "a1");
  EXPECT_EQ(all(d, ":any-link"), "a1");
  EXPECT_EQ(all(d, "a:visited"), "");
  EXPECT_EQ(all(d, "a:not(:link)"), "a2");
  EXPECT_EQ(all(d, ":hover"), "") << "hover is never set by the adapter";
  EXPECT_EQ(all(d, ":focus, :active, :target, :focus-within"), "");
}

// The Selectors page placeholder-shown.html: a placeholder attribute with no value, or with the empty string, shows a placeholder as one with text does (both pinned browsers match all
// three for a text-like input, and a textarea with no content), and a value or content stops it. A checkbox has no placeholder to show.
TEST_F(CssMatch, AnEmptyPlaceholderAttributeStillShowsAPlaceholder) {
  Doc o;
  ASSERT_TRUE(o.html("<!DOCTYPE html><input id=\"a\" type=\"text\" placeholder><input id=\"b\" type=\"text\" placeholder=\"\"><input id=\"c\" type=\"text\" placeholder=\"x\">"
                     "<input id=\"d\" type=\"text\"><input id=\"e\" type=\"text\" placeholder=\"\" value=\"v\"><textarea id=\"f\" placeholder=\"\"></textarea>"
                     "<textarea id=\"g\" placeholder=\"\">x</textarea><input id=\"h\" type=\"checkbox\" placeholder=\"\"><input id=\"i\" type=\"password\" placeholder=\"\">"));
  EXPECT_EQ(all(o, ":placeholder-shown"), "a b c f i");
}

TEST_F(CssMatch, FormStatesFromTheAttributes) {
  EXPECT_EQ(all(d, ":checked"), "i1");
  EXPECT_EQ(all(d, "input:disabled"), "i2 i4") << "i4 is in a disabled fieldset; i3 is in its first legend, which is exempt";
  EXPECT_EQ(all(d, "fieldset:disabled"), "fs");
  EXPECT_EQ(all(d, "input:enabled"), "i1 i3 i5");
  EXPECT_EQ(all(d, ":required"), "i2");
  EXPECT_EQ(all(d, "input:optional"), "i1 i3 i4 i5");
  EXPECT_EQ(all(d, "input:read-write"), "i3");
  EXPECT_EQ(all(d, "input:read-only"), "i1 i2 i4 i5");
  EXPECT_EQ(all(d, ":placeholder-shown"), "i2");
  EXPECT_EQ(all(d, ":default"), "i1");
  EXPECT_EQ(all(d, "my-el:defined, p:defined"), "p1 p2 p3 pde pun pr pa");
  EXPECT_EQ(all(d, ":not(:defined)"), "ce") << "no custom element is upgraded in a static tree";
  Doc o;
  ASSERT_TRUE(o.html("<!DOCTYPE html><details id=\"dt\" open></details><details id=\"dn\"></details><progress id=\"pg\"></progress><progress id=\"pv\" value=\"1\"></progress>"));
  EXPECT_EQ(all(o, ":open"), "dt");
  EXPECT_EQ(all(o, ":indeterminate"), "pg");
}

TEST_F(CssMatch, LangUsesExtendedFilteringOnTheNearestLanguage) {
  // Selectors 4, 7.2: "`:lang()` performs implicit wildcard matching on trailing subtags"; "`:lang(\"\")` matches only elements whose language is not tagged"
  EXPECT_EQ(all(d, "#root:lang(en)"), "root");
  EXPECT_EQ(all(d, "p:lang(en)"), "p1 p2 p3 pr pa");
  EXPECT_EQ(all(d, "p:lang(de)"), "pde");
  EXPECT_EQ(all(d, "p:lang(de-CH)"), "pde");
  EXPECT_EQ(all(d, "p:lang(de-CH-1996)"), "");
  EXPECT_EQ(all(d, "p:lang(d)"), "") << "a range matches whole subtags";
  EXPECT_EQ(all(d, "p:lang(\"*-CH\")"), "pde");
  EXPECT_EQ(all(d, "p:lang(\"*\")"), "p1 p2 p3 pde pr pa") << "\"The wildcard `*` does not match elements whose language is not tagged\"";
  EXPECT_EQ(all(d, "p:lang(\"\")"), "pun");
  EXPECT_EQ(all(d, "p:lang(en, de)"), "p1 p2 p3 pde pr pa");
  EXPECT_EQ(all(d, "p:lang(EN)"), "p1 p2 p3 pr pa") << "ASCII case-insensitive";
  EXPECT_EQ(all(d, "p:lang(\"de--CH\")"), "") << "a range that is not well-formed matches nothing";
  EXPECT_EQ(all(d, "p:lang(\"waytoolongsubtag\")"), "");
  Doc l;
  ASSERT_TRUE(l.html("<!DOCTYPE html><p id=\"a\" lang=\"zh-Hant-TW\">x</p><p id=\"b\" lang=\"zh-x-private\">y</p><p id=\"c\" lang=\"und\">z</p>"));
  EXPECT_EQ(all(l, "p:lang(zh)"), "a b");
  EXPECT_EQ(all(l, "p:lang(zh-TW)"), "a") << "RFC 4647 3.3.2: a range subtag may match later in the tag";
  EXPECT_EQ(all(l, "p:lang(\"zh-*-TW\")"), "a");
  EXPECT_EQ(all(l, "p:lang(zh-private)"), "") << "a singleton subtag ends the matching";
  EXPECT_EQ(all(l, "p:lang(\"*\")"), "a b c") << "\"The wildcard does match elements tagged as undetermined\"";
}

TEST_F(CssMatch, DirIsTheDirAttributeInheritedAndAutoLooksForTheFirstStrongCharacter) {
  EXPECT_EQ(all(d, "#rtl:dir(rtl)"), "rtl");
  EXPECT_EQ(all(d, "#pr:dir(rtl)"), "pr") << "inherited";
  EXPECT_EQ(all(d, "#pa:dir(rtl)"), "pa") << "dir=auto and Hebrew text";
  EXPECT_EQ(all(d, "#p1:dir(ltr)"), "p1");
  EXPECT_EQ(all(d, "p:dir(ltr)"), "p1 p2 p3 pde pun");
}

TEST_F(CssMatch, DirOfBdiInputsAndTheOthersFollowsTheHtmlStandard) {
  Doc x;
  ASSERT_TRUE(x.html("<!DOCTYPE html><div id=\"top\"><bdi id=\"b1\">\xD7\x90</bdi><bdi id=\"b2\">abc</bdi><bdi id=\"b3\"></bdi><span id=\"s\">x</span></div>"
                     "<div dir=\"rtl\"><bdi id=\"b4\">abc</bdi><span id=\"s2\">x</span><input id=\"tel\" type=\"tel\"><input id=\"ia\" dir=\"auto\" value=\"\xD7\x90\">"
                     "<input id=\"ib\" dir=\"auto\" type=\"text\" value=\"abc\"><input id=\"ic\" dir=\"auto\" type=\"checkbox\" value=\"\xD7\x90\"></div>"
                     "<div id=\"a\" dir=\"auto\"><i id=\"a1\">1</i><i id=\"a2\">\xD7\x90</i></div><div dir=\"foo\" id=\"inv\"></div>"));
  EXPECT_EQ(all(x, "bdi:dir(rtl)"), "b1") << "a bdi without dir is auto";
  EXPECT_EQ(all(x, "bdi:dir(ltr)"), "b2 b3 b4");
  EXPECT_EQ(all(x, "#tel:dir(ltr)"), "tel") << "a telephone input is ltr unless dir says otherwise";
  EXPECT_EQ(all(x, "#s2:dir(rtl)"), "s2");
  EXPECT_EQ(all(x, "input:dir(rtl)"), "ia") << "the value of a text input; a checkbox with dir=auto has no text, so it is ltr";
  EXPECT_EQ(all(x, "#ib:dir(ltr)"), "ib");
  EXPECT_EQ(all(x, "#a1:dir(rtl)"), "a1") << "the digit is neutral, the Hebrew letter after it is the first strong character, and the child inherits the parent's";
  EXPECT_EQ(all(x, "#a:dir(rtl)"), "a");
  EXPECT_EQ(all(x, ":dir(foo)"), "") << "valid, and matches nothing";
  EXPECT_EQ(all(x, "#inv:not(:dir(foo))"), "inv");
}

TEST_F(CssMatch, DirAutoIsReadOncePerElementAndNotOncePerChild) {
  // the parent's text was scanned for each child that asked: 8,000 children took two seconds, and the time grew with the square
  std::string h = "<!DOCTYPE html><div dir=\"auto\">";
  for (int i = 0; i < 20000; i++) {
    h += "<i>1</i>";
  }
  h += "\xD7\x90</div>";
  Doc x;
  ASSERT_TRUE(x.html(h.c_str()));
  const double t0 = test_cpu::seconds();
  const std::string got = all(x, "i:dir(rtl)");
  const double sec = test_cpu::seconds() - t0;   // processor time (cpu_time.h)
  EXPECT_GT(got.size(), 20000u) << "the answer is every i, and not an error";
  EXPECT_NE(got[0], '!');
  EXPECT_LT(sec, 2.0) << "the answer was found once for the parent, not once for each of 20,000 children";
}

TEST_F(CssMatch, XhtmlReadAsXmlIsCaseSensitiveAndTheSameTextReadAsHtmlIsNot) {
  const char * text = "<html xmlns=\"http://www.w3.org/1999/xhtml\"><body><P id=\"u\"/><p id=\"l\"/></body></html>";
  Doc x;
  ASSERT_TRUE(x.xml(text));
  EXPECT_TRUE(gmark_tree_document_parsed_as_xml(x.doc));
  EXPECT_EQ(all(x, "p"), "l") << "the XML parser's document: exact names";
  EXPECT_EQ(all(x, "P"), "u");
  Doc h;
  ASSERT_TRUE(h.html("<!DOCTYPE html><html><body><P id=\"u\"><p id=\"l\">"));
  EXPECT_FALSE(gmark_tree_document_parsed_as_xml(h.doc));
  EXPECT_EQ(all(h, "P"), "u l") << "an HTML document compares the names of HTML elements ignoring case";
}

TEST_F(CssMatch, AnAttributeNameOfAnyLengthIsFoldedForAnHtmlElement) {
  const std::string name(300, 'a');
  Doc x;
  ASSERT_TRUE(x.html("<!DOCTYPE html><p id=\"s\" " + name + "=\"1\"><p id=\"n\">"));
  std::string upper = name;
  upper[0] = 'A';
  EXPECT_EQ(all(x, "[" + upper + "]"), "s") << "300 bytes, past the 127 that were folded in a fixed buffer";
  EXPECT_EQ(all(x, "[" + upper.substr(0, 100) + "]"), "");
  EXPECT_EQ(all(x, "li:nth-child(2n+1/**/of .x)"), "") << "a comment between the formula and `of` is a valid selector";
  EXPECT_NE(all(x, "li:nth-child(2n+1/**/of .x)"), "!syntax");
}

TEST_F(CssMatch, DefaultIncludesTheFirstSubmitButtonAndIndeterminateTheRadioGroupsWithNothingChecked) {
  Doc x;
  ASSERT_TRUE(x.html("<!DOCTYPE html><form id=\"f1\"><input id=\"t\" type=\"text\"><button id=\"b1\">go</button><input id=\"b2\" type=\"submit\"><button id=\"rs\" type=\"reset\"></button>"
                     "<input id=\"r1\" type=\"radio\" name=\"g\"><input id=\"r2\" type=\"radio\" name=\"g\"><input id=\"r3\" type=\"radio\" name=\"h\" checked>"
                     "<input id=\"r4\" type=\"radio\" name=\"h\"><input id=\"r5\" type=\"radio\"></form>"
                     "<form id=\"f2\"><input id=\"i1\" type=\"image\"><button id=\"bb\" type=\"button\"></button></form><button id=\"loose\"></button>"
                     "<input id=\"r6\" type=\"radio\" name=\"g\">"));
  EXPECT_EQ(all(x, ":default"), "b1 r3 i1") << "the first submit button of each form, and a checked radio";
  EXPECT_EQ(all(x, "input[type=radio]:indeterminate"), "r1 r2 r5 r6") << "the group g of the first form has nothing checked, h has; a radio without a name is its own group; r6 is outside the form";
}

TEST_F(CssMatch, TheTwoOfSListsOfOneSelectorDoNotShareTheirPositions) {
  Doc x;
  ASSERT_TRUE(x.html("<!DOCTYPE html><ul><li id=\"c1\" class=\"a b\"><li id=\"c2\" class=\"b\"><li id=\"c3\" class=\"a\"></ul>"));
  EXPECT_EQ(all(x, "li:nth-child(2 of .b)"), "c2");
  EXPECT_EQ(all(x, "li:nth-child(2 of .a)"), "c3");
  EXPECT_EQ(all(x, "li:nth-child(2 of .b), li:nth-child(2 of .a)"), "c2 c3");
  EXPECT_EQ(all(x, "li:nth-child(1 of .a):nth-child(1 of .b)"), "c1");
  EXPECT_EQ(all(x, "li:nth-child(1 of .a):nth-child(2 of .b)"), "");
  EXPECT_EQ(all(x, "li:nth-last-child(1 of .b), li:nth-last-child(1 of .a)"), "c2 c3");
}

TEST_F(CssMatch, VisitedNeverMatchesAndLinkDoes) {
  Doc x;
  ASSERT_TRUE(x.html("<!DOCTYPE html><a id=\"a\" href=\"/x\">x</a><a id=\"n\">y</a>"));
  EXPECT_EQ(all(x, "a:visited"), "");
  EXPECT_EQ(all(x, "a:link"), "a");
  EXPECT_EQ(all(x, "a:any-link"), "a");
  EXPECT_EQ(all(x, "a:not(:visited)"), "a n");
}

/* MathML Core, "Linking <a>": the `href` of an `a`; "it was possible to make any element linkable via href or xlink:href attributes [...] not available in MathML Core".
   Chromium 159 has no MathML links; Firefox 162 matches the `mrow` too. */
TEST_F(CssMatch, TheLinksOfMathMLAreItsAElementsWithAnHref) {
  Doc x;
  ASSERT_TRUE(x.html("<!DOCTYPE html><math><a id=\"a\" href=\"/x\"><mi>x</mi></a><a id=\"e\" href=\"\"></a><a id=\"n\"></a><a id=\"l\" xlink:href=\"/x\"></a>"
                     "<mrow id=\"r\" href=\"/x\"></mrow></math>"));
  EXPECT_EQ(all(x, ":link"), "a e");
  EXPECT_EQ(all(x, ":any-link"), "a e");
}

TEST_F(CssMatch, TheIndexOptionsOfAnAdapterAreTheMatchOptionsAndAContextThatFoldsOtherwiseIsRefused) {
  Doc q, n;
  ASSERT_TRUE(q.html("<p class=\"Foo\">x</p>"));   // no doctype: quirks mode
  ASSERT_TRUE(n.html("<!DOCTYPE html><p class=\"Foo\">x</p>"));
  GMARK_CSS_Markup_Adapter *aq = nullptr, *an = nullptr;
  ASSERT_EQ(gmark_css_markup_adapter_new(q.doc, nullptr, &aq), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_markup_adapter_new(n.doc, nullptr, &an), GMARK_CSS_OK);
  const GMARK_CSS_Rule_Index_Options iq = gmark_css_markup_rule_index_options(aq), in = gmark_css_markup_rule_index_options(an);
  EXPECT_TRUE(iq.quirks);
  EXPECT_FALSE(in.quirks);
  EXPECT_TRUE(iq.html_document);
  EXPECT_TRUE(in.html_document);
  EXPECT_EQ(gmark_css_markup_rule_index_options(nullptr).quirks, gmark_css_rule_index_options_default().quirks);
  const GMARK_CSS_Selector_Match_Options mq = gmark_css_markup_match_options(aq);
  EXPECT_EQ(mq.quirks, iq.quirks);
  EXPECT_EQ(mq.html_document, iq.html_document);
  gmark_css_markup_adapter_free(aq);
  gmark_css_markup_adapter_free(an);
}

TEST_F(CssMatch, HasAndItsFourRelations) {
  EXPECT_EQ(all(d, "div:has(> p)"), "root rtl");
  EXPECT_EQ(all(d, "div:has(p)"), "root rtl");
  EXPECT_EQ(all(d, "ul:has(li.x)"), "ul");
  EXPECT_EQ(all(d, "li:has(+ li.x)"), "l2 l4");
  EXPECT_EQ(all(d, "li:has(~ li.x)"), "l1 l2 l3 l4");
  EXPECT_EQ(all(d, "p:has(b)"), "p3");
  EXPECT_EQ(all(d, "body:has(#i3)"), "body");
  EXPECT_EQ(all(d, "div:not(:has(*))"), "empty wsonly");
  EXPECT_EQ(all(d, "ul:not(:has(.zzz))"), "ul");
  EXPECT_EQ(all(d, "#root:has(> p + span + p > b)"), "root") << "a chain below the anchor";
  EXPECT_EQ(all(d, "#root:has(> p ~ ul > li:nth-child(5))"), "root");
  EXPECT_EQ(all(d, "#root:has(> ul > li + li + li + li + li + li)"), "");
  EXPECT_EQ(all(d, "li:has(> :scope)"), "") << "an anchor-dependent chain";
  EXPECT_EQ(within(d, "l2", ":scope:has(+ li)"), "");
  EXPECT_TRUE(matches(d.at("l2"), ":scope:has(+ li.x)"));
  EXPECT_EQ(all(d, ":has(> a:link)"), "root");
  EXPECT_EQ(all(d, "li:has(:is(.x, .y))"), "");
  EXPECT_EQ(all(d, "ul:has(:is(li.x))"), "ul");
  EXPECT_EQ(all(d, "ul:has(.zzz, .x)"), "ul") << "the answer for a step of one relative selector is not the answer for the step of the next";
  EXPECT_EQ(all(d, "ul:has(> li.y, > li.x)"), "ul");
  EXPECT_EQ(all(d, "ul:has(.x ~ .y, .y ~ .x, li + li.x)"), "ul");
  EXPECT_EQ(all(d, "ul:has(.y ~ .x)"), "");
}

TEST_F(CssMatch, ShadowSelectorsMatchNothingInATreeWithNoShadowTrees) {
  EXPECT_EQ(all(d, ":host"), "");
  EXPECT_EQ(all(d, ":host(div)"), "");
  EXPECT_EQ(all(d, ":host-context(body) p"), "");
  EXPECT_EQ(all(d, "::slotted(p)"), "");
  EXPECT_EQ(all(d, "div::part(x)"), "");
  EXPECT_EQ(all(d, ":state(foo)"), "");
}

TEST_F(CssMatch, HeadingLevels) {
  Doc h;
  ASSERT_TRUE(h.html("<!DOCTYPE html><h1 id=\"a\">x</h1><h2 id=\"b\">x</h2><h6 id=\"c\">x</h6><p id=\"d\">x</p>"));
  EXPECT_EQ(all(h, ":heading"), "a b c");
  EXPECT_EQ(all(h, ":heading(2, 6)"), "b c");
  EXPECT_EQ(all(h, ":heading(0, 7)"), "");
}

TEST_F(CssMatch, NamespacesThroughACompiledSelectorWithAMap) {
  Doc x;
  ASSERT_TRUE(x.xml("<r xmlns=\"urn:a\" xmlns:b=\"urn:b\"><x id=\"a1\" class=\"k\"/><b:x id=\"b1\" class=\"k\"/><y xmlns=\"\" id=\"n1\" class=\"k\"/></r>"));
  const GMARK_CSS_Namespace entries[] = {{"a", "urn:a"}, {"b", "urn:b"}};
  GMARK_CSS_Namespace_Map map{entries, 2, nullptr};
  auto run = [&](const char * sel, const GMARK_CSS_Namespace_Map * m) {
    GMARK_CSS_Selector_Options o = gmark_css_selector_options_default();
    o.namespaces = m;
    GMARK_CSS_Selector_List * l = nullptr;
    GMARK_CSS_Selector_Result r;
    std::memset(&r, 0, sizeof r);
    EXPECT_EQ(gmark_css_selector_parse(sel, std::strlen(sel), &o, &l, &r), GMARK_CSS_OK);
    gmark_css_selector_result_free(&r);
    std::string s;
    if (!l) {
      return std::string("!invalid");
    }
    GMARK_Tree_Node ** out = nullptr;
    size_t n = 0;
    EXPECT_EQ(gmark_tree_query_selector_all_compiled(x.root(), l, nullptr, &out, &n, nullptr), GMARK_TREE_OK);
    for (size_t i = 0; i < n; i++) {
      s += (i ? " " : "") + cmatch::id_of(out[i]);
    }
    gmark_tree_query_free(nullptr, out);
    gmark_css_selector_list_free(l);
    return s;
  };
  EXPECT_EQ(run("x", &map), "a1 b1") << "no default namespace: a type selector with no prefix matches any namespace";
  EXPECT_EQ(run("a|x", &map), "a1");
  EXPECT_EQ(run("b|x", &map), "b1");
  EXPECT_EQ(run("*|x", &map), "a1 b1");
  EXPECT_EQ(run("|y", &map), "n1") << "an empty prefix is no namespace";
  EXPECT_EQ(run("|x", &map), "");
  EXPECT_EQ(run("a|*", &map), "<r> a1") << "the root (in urn:a) and its x";
  EXPECT_EQ(run("*|*", &map), "<r> a1 b1 n1");
  GMARK_CSS_Namespace_Map withdefault{entries, 2, "urn:a"};
  EXPECT_EQ(run("x", &withdefault), "a1") << "\"A type selector with no prefix uses the default namespace\"";
  EXPECT_EQ(run("*|x", &withdefault), "a1 b1");
  EXPECT_EQ(run("y", &withdefault), "");
  /* "a compound with no type selector written out behaves as though it has an implied universal selector": a default namespace puts it in that namespace, so `.k` is `urn:a|*.k` there (the
     pinned featureless-007 page, both engines), and it is every namespace where there is no default one. */
  EXPECT_EQ(run(".k", &map), "a1 b1 n1") << "no default namespace: the implied universal selector is of every namespace";
  EXPECT_EQ(run(".k", &withdefault), "a1");
  EXPECT_EQ(run(":is(.k)", &withdefault), "a1") << "each compound of a list has its own";
  EXPECT_EQ(run(":not(.k)", &withdefault), "<r>") << "the compound :not(.k) has the implied universal selector too: the elements of urn:a that are not .k";
  EXPECT_EQ(run("*|*.k", &withdefault), "a1 b1 n1") << "an explicit universal selector in any namespace";
  /* Selectors 4, `:is()` and `:not()`: a default namespace does not affect the subject of a selector within them unless it has a type or universal selector written out */
  EXPECT_EQ(run("*|*:is(.k)", &withdefault), "a1 b1 n1");
  EXPECT_EQ(run("*|*:where(.k)", &withdefault), "a1 b1 n1");
  EXPECT_EQ(run("*|*:is(:is(.k))", &withdefault), "a1 b1 n1");
  EXPECT_EQ(run("*|*:is(*.k)", &withdefault), "a1");
  EXPECT_EQ(run("*|x:not(.k)", &withdefault), "") << "every x has the class, in any namespace";
  EXPECT_EQ(run("*|x:not(*.k)", &withdefault), "b1") << "only urn:a's x is `*.k`";
  EXPECT_EQ(run("*|*:is(:root .k)", &withdefault), "a1 b1 n1") << "the root is in urn:a";
  EXPECT_EQ(run("*|*:is(.none .k)", &withdefault), "");
  EXPECT_EQ(run("|*.k", &withdefault), "n1");
  EXPECT_EQ(run("b|*.k", &withdefault), "b1");
  EXPECT_EQ(run("b|x", nullptr), "!invalid");
}

/* Overflow 5, "Scroll Buttons": the four ::scroll-button() pseudo-elements of a scroll container are each "associated with a flow-relative direction, based on their originating element's
   writing mode", and a physical direction in the argument "selects the ::scroll-button() corresponding to the given physical direction". A pseudo-element asked for is the button of one
   direction in the flow of its originating element, and a selector matches it when it names the same one. */
TEST(CssMatchInterface, AScrollButtonSelectorMatchesTheButtonItNamesInTheFlowItIsAskedIn) {
  Doc d;
  ASSERT_TRUE(d.html(kPage));
  GMARK_CSS_Markup_Adapter * ad = nullptr;
  ASSERT_EQ(gmark_css_markup_adapter_new(d.doc, nullptr, &ad), GMARK_CSS_OK);
  GMARK_CSS_Selector_Match_Options mo = gmark_css_markup_match_options(ad);
  GMARK_CSS_Selector_Match_Context * ctx = nullptr;
  ASSERT_EQ(gmark_css_selector_match_context_new(gmark_css_markup_interface(ad), &mo, &ctx), GMARK_CSS_OK);
  auto parse = [](const char * text) {
    GMARK_CSS_Selector_List * l = nullptr;
    EXPECT_EQ(gmark_css_selector_parse(text, strlen(text), nullptr, &l, nullptr), GMARK_CSS_OK) << text;
    return l;
  };
  auto asks = [&](const char * rule, const char * button, const GMARK_CSS_Flow * flow) {
    GMARK_CSS_Selector_List * l = parse(rule);
    GMARK_CSS_Selector_List * q = parse(button);
    GMARK_CSS_Selector_Match_Result r;
    EXPECT_EQ(flow ? gmark_css_selector_match_in_flow(l, ctx, d.at("p1"), q, flow, &r) : gmark_css_selector_match(l, ctx, d.at("p1"), q, &r), GMARK_CSS_OK);
    gmark_css_selector_list_free(l);
    gmark_css_selector_list_free(q);
    return r.matched;
  };
  GMARK_CSS_Flow horizontal;
  memset(&horizontal, 0, sizeof horizontal);
  GMARK_CSS_Flow vertical = horizontal;
  vertical.writing_mode = GMARK_CSS_WRITING_MODE_VERTICAL_RL;
  GMARK_CSS_Flow rtl = horizontal;
  rtl.direction = GMARK_CSS_DIRECTION_RTL;
  EXPECT_TRUE(asks("p::scroll-button(up)", "::scroll-button(up)", nullptr));
  EXPECT_TRUE(asks("p::scroll-button(up)", "::scroll-button(block-start)", nullptr)) << "no flow: horizontal-tb and ltr";
  EXPECT_FALSE(asks("p::scroll-button(up)", "::scroll-button(inline-start)", nullptr));
  EXPECT_TRUE(asks("p::scroll-button(up)", "::scroll-button(block-start)", &horizontal));
  EXPECT_FALSE(asks("p::scroll-button(up)", "::scroll-button(block-start)", &vertical)) << "in a vertical-rl box the up button is the inline-start one";
  EXPECT_TRUE(asks("p::scroll-button(up)", "::scroll-button(inline-start)", &vertical));
  EXPECT_TRUE(asks("p::scroll-button(right)", "::scroll-button(block-start)", &vertical)) << "and the right one is block-start";
  EXPECT_TRUE(asks("p::scroll-button(right)", "::scroll-button(inline-end)", &horizontal));
  EXPECT_TRUE(asks("p::scroll-button(right)", "::scroll-button(inline-start)", &rtl)) << "with rtl the right button is the inline-start one";
  EXPECT_TRUE(asks("p::scroll-button(block-end)", "::scroll-button(DOWN)", &horizontal)) << "the argument is read ignoring ASCII case";
  EXPECT_TRUE(asks("p::scroll-button(*)", "::scroll-button(left)", &vertical)) << "'*' selects all four";
  EXPECT_TRUE(asks("p::scroll-button(*)", "::scroll-button(inline-end)", &rtl));
  EXPECT_FALSE(asks("p::scroll-button(left)", "::scroll-button(*)", &horizontal)) << "a request of '*' is no one button";
  EXPECT_FALSE(asks("p::scroll-button(up)", "::before", &horizontal)) << "another pseudo-element";
  EXPECT_FALSE(asks("p::scroll-button(up)", "::scroll-marker", &horizontal));
  /* View Transitions 2: a named view transition pseudo-element selector "only matches a corresponding pseudo-element if its <pt-name-selector> matches that pseudo-element's view transition
     name, i.e. if it is either `*` or a matching <custom-ident>", and with classes only where the captured element has all of them. The request carries the name and the classes. */
  EXPECT_TRUE(asks("p::view-transition-group(*)", "::view-transition-group(root)", nullptr));
  EXPECT_TRUE(asks("p::view-transition-group(root)", "::view-transition-group(root)", nullptr));
  EXPECT_FALSE(asks("p::view-transition-group(root)", "::view-transition-group(other)", nullptr));
  EXPECT_FALSE(asks("p::view-transition-group(root)", "::view-transition-group(*)", nullptr)) << "a request of '*' is no one name";
  EXPECT_FALSE(asks("p::view-transition-group(*)", "::view-transition-old(root)", nullptr)) << "another pseudo-element";
  EXPECT_TRUE(asks("p::view-transition-group(.a)", "::view-transition-group(x.a.b)", nullptr));
  EXPECT_TRUE(asks("p::view-transition-group(x.b.a)", "::view-transition-group(x.a.b)", nullptr)) << "all of the classes, in any order";
  EXPECT_FALSE(asks("p::view-transition-group(.a.c)", "::view-transition-group(x.a.b)", nullptr)) << "the captured element lacks one";
  EXPECT_FALSE(asks("p::view-transition-group(.a)", "::view-transition-group(x)", nullptr));
  EXPECT_FALSE(asks("p::view-transition-group(y.a)", "::view-transition-group(x.a)", nullptr));
  EXPECT_TRUE(asks("p::view-transition-group-children(x)", "::view-transition-group-children(x)", nullptr));
  gmark_css_selector_match_context_free(ctx);
  gmark_css_markup_adapter_free(ad);
}

/* Selectors 4, "Pseudo-classing Pseudo-elements": a pseudo-element followed by pseudo-classes "is represented only when it is in the corresponding state". So `::file-selector-button:focus` is the
   button's focus, which the caller says (`pseudo_state`), and not the `input`'s: with the input focused, Chromium 156 and Firefox 158 match `#f:focus::file-selector-button` and not
   `#f::file-selector-button:focus`. The callback is given the pseudo-element asked for and how many of its pseudo-elements the state is of; without it a selector that needs it fails naming it. */
struct PseudoStates {
  static uint64_t element, pseudo;
  static size_t asked_links;
  static const GMARK_CSS_Selector_List * asked;
  static uint64_t state(void *, const GMARK_Tree_Node *) {
    return element;
  }
  static uint64_t of_pseudo(void *, const GMARK_Tree_Node *, const GMARK_CSS_Selector_List * list, size_t links) {
    asked = list;
    asked_links = links;
    return links == 1 ? pseudo : 0;
  }
};
uint64_t PseudoStates::element = 0, PseudoStates::pseudo = 0;
size_t PseudoStates::asked_links = 0;
const GMARK_CSS_Selector_List * PseudoStates::asked = nullptr;

TEST(CssMatchInterface, APseudoClassAfterAPseudoElementIsThePseudoElementsStateNotTheElements) {
  Doc d;
  ASSERT_TRUE(d.html(kPage));
  GMARK_CSS_Markup_Options o;
  memset(&o, 0, sizeof o);
  o.state = &PseudoStates::state;
  o.pseudo_state = &PseudoStates::of_pseudo;
  GMARK_CSS_Markup_Adapter * ad = nullptr;
  ASSERT_EQ(gmark_css_markup_adapter_new(d.doc, &o, &ad), GMARK_CSS_OK);
  GMARK_CSS_Selector_Match_Options mo = gmark_css_markup_match_options(ad);
  GMARK_CSS_Selector_Match_Context * ctx = nullptr;
  ASSERT_EQ(gmark_css_selector_match_context_new(gmark_css_markup_interface(ad), &mo, &ctx), GMARK_CSS_OK);
  auto parse = [](const char * text) {
    GMARK_CSS_Selector_List * l = nullptr;
    EXPECT_EQ(gmark_css_selector_parse(text, strlen(text), nullptr, &l, nullptr), GMARK_CSS_OK) << text;
    EXPECT_NE(l, nullptr) << text;
    return l;
  };
  GMARK_CSS_Selector_List * button = parse("::file-selector-button");
  auto asks = [&](const char * rule, const GMARK_CSS_Selector_List * q) {
    GMARK_CSS_Selector_List * l = parse(rule);
    GMARK_CSS_Selector_Match_Result r;
    EXPECT_EQ(gmark_css_selector_match(l, ctx, d.at("p1"), q, &r), GMARK_CSS_OK) << rule;
    gmark_css_selector_list_free(l);
    return r.matched;
  };
  PseudoStates::element = GMARK_CSS_STATE_FOCUS | GMARK_CSS_STATE_FOCUS_VISIBLE | GMARK_CSS_STATE_FOCUS_WITHIN | GMARK_CSS_STATE_HOVER;
  PseudoStates::pseudo = 0;
  EXPECT_FALSE(asks("p::file-selector-button:focus", button)) << "the element's focus is not the button's";
  EXPECT_FALSE(asks("p::file-selector-button:focus-visible", button));
  EXPECT_FALSE(asks("p::file-selector-button:focus-within", button));
  EXPECT_FALSE(asks("p::file-selector-button:hover", button));
  EXPECT_TRUE(asks("p:focus::file-selector-button", button)) << "before the pseudo-element it is the element's";
  EXPECT_TRUE(asks("p::file-selector-button:not(:hover)", button)) << "a logical combination is about the pseudo-element too";
  EXPECT_EQ(PseudoStates::asked, button) << "the callback is given the pseudo-element asked for";
  EXPECT_EQ(PseudoStates::asked_links, 1u);
  PseudoStates::element = GMARK_CSS_STATE_HOVER;
  PseudoStates::pseudo = GMARK_CSS_STATE_HOVER | GMARK_CSS_STATE_ACTIVE;
  EXPECT_TRUE(asks("p::file-selector-button:hover", button));
  EXPECT_TRUE(asks("p::file-selector-button:is(:active):hover", button));
  EXPECT_FALSE(asks("p::file-selector-button:not(:hover)", button));
  EXPECT_FALSE(asks("p::file-selector-button:focus", button));
  EXPECT_FALSE(asks("p::file-selector-button:hover", nullptr)) << "the element itself is not the pseudo-element";
  GMARK_CSS_Selector_List * marker = parse("::before::marker");
  EXPECT_FALSE(asks("p::before::marker:hover", marker)) << "the state of the marker of the ::before, links 2";
  EXPECT_EQ(PseudoStates::asked_links, 2u);
  EXPECT_TRUE(asks("p::before:hover::marker", marker)) << "the state of the ::before, links 1";
  EXPECT_EQ(PseudoStates::asked_links, 1u);
  GMARK_CSS_Selector_List * scroll = parse("::scroll-button(up)");
  PseudoStates::pseudo = GMARK_CSS_STATE_DISABLED;
  PseudoStates::element = GMARK_CSS_STATE_ENABLED;
  EXPECT_TRUE(asks("p::scroll-button(up):disabled", scroll)) << "the button is disabled, whatever the element is";
  EXPECT_FALSE(asks("p::scroll-button(up):enabled", scroll));
  gmark_css_selector_list_free(scroll);
  gmark_css_selector_list_free(marker);
  GMARK_CSS_Selector_List * l = parse("p::file-selector-button:hover");
  GMARK_CSS_Selector_Requires req;
  gmark_css_selector_requires(l, &req);
  EXPECT_NE(req.callbacks & (1ull << GMARK_CSS_ELEMENT_CB_PSEUDO_STATE), 0u);
  EXPECT_EQ(req.callbacks & (1ull << GMARK_CSS_ELEMENT_CB_STATE), 0u) << "no state of the element is read";
  gmark_css_selector_list_free(l);
  l = parse("::part(x):hover");
  gmark_css_selector_requires(l, &req);
  EXPECT_EQ(req.callbacks & (1ull << GMARK_CSS_ELEMENT_CB_PSEUDO_STATE), 0u) << "a part is an element";
  EXPECT_NE(req.callbacks & (1ull << GMARK_CSS_ELEMENT_CB_STATE), 0u);
  gmark_css_selector_list_free(l);
  gmark_css_selector_match_context_free(ctx);
  gmark_css_markup_adapter_free(ad);
  gmark_css_selector_list_free(button);
  PseudoStates::element = PseudoStates::pseudo = 0;
}

/* Without `pseudo_state` the state of a pseudo-element is not known, and the element's is not a stand-in: GMARK_CSS_E_UNSUPPORTED naming the callback. */
TEST(CssMatchInterface, APseudoClassAfterAPseudoElementWithoutThePseudoStateCallbackFailsNamingIt) {
  Doc d;
  ASSERT_TRUE(d.html(kPage));
  GMARK_CSS_Markup_Adapter * ad = nullptr;
  ASSERT_EQ(gmark_css_markup_adapter_new(d.doc, nullptr, &ad), GMARK_CSS_OK);
  GMARK_CSS_Element_Interface table = *gmark_css_markup_interface(ad);
  table.pseudo_state = nullptr;
  GMARK_CSS_Selector_Match_Options mo = gmark_css_markup_match_options(ad);
  GMARK_CSS_Selector_Match_Context * ctx = nullptr;
  ASSERT_EQ(gmark_css_selector_match_context_new(&table, &mo, &ctx), GMARK_CSS_OK);
  GMARK_CSS_Selector_List * l = nullptr;
  ASSERT_EQ(gmark_css_selector_parse("p::file-selector-button:hover", 29, nullptr, &l, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Selector_List * q = nullptr;
  ASSERT_EQ(gmark_css_selector_parse("::file-selector-button", 22, nullptr, &q, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Selector_Match_Result r;
  EXPECT_EQ(gmark_css_selector_match(l, ctx, d.at("p1"), q, &r), GMARK_CSS_E_UNSUPPORTED);
  EXPECT_STREQ(r.callback, "pseudo_state");
  gmark_css_selector_list_free(q);
  gmark_css_selector_list_free(l);
  gmark_css_selector_match_context_free(ctx);
  gmark_css_markup_adapter_free(ad);
}

/* An adapter keeps the classes of the element it was asked about last (and the form and radio group asked about last). An edit of the tree under it must be seen by the next question,
   whichever element was asked about last: `.z + #p2` asks the class of `p1`, the previous sibling, last. The generation of the document decides whether what it kept is still true. */
TEST(CssMatchInterface, TheAdapterSeesAnEditOfTheElementItWasAskedAboutLast) {
  Doc d;
  ASSERT_TRUE(d.html(kPage));
  GMARK_CSS_Markup_Adapter * ad = nullptr;
  ASSERT_EQ(gmark_css_markup_adapter_new(d.doc, nullptr, &ad), GMARK_CSS_OK);
  GMARK_CSS_Selector_Match_Options mo = gmark_css_markup_match_options(ad);
  GMARK_CSS_Selector_List * l = nullptr;
  ASSERT_EQ(gmark_css_selector_parse(".z + #p2", 8, nullptr, &l, nullptr), GMARK_CSS_OK);
  auto asks = [&]() {
    GMARK_CSS_Selector_Match_Context * ctx = nullptr;
    EXPECT_EQ(gmark_css_selector_match_context_new(gmark_css_markup_interface(ad), &mo, &ctx), GMARK_CSS_OK);
    GMARK_CSS_Selector_Match_Result r;
    EXPECT_EQ(gmark_css_selector_match(l, ctx, d.at("p2"), nullptr, &r), GMARK_CSS_OK);
    gmark_css_selector_match_context_free(ctx);
    return r.matched;
  };
  EXPECT_FALSE(asks());
  GMARK_Tree_Node * p1 = const_cast<GMARK_Tree_Node *>(d.at("p1"));
  ASSERT_EQ(gmark_tree_element_set_attribute(p1, nullptr, nullptr, "class", "z", 1), GMARK_TREE_OK);
  EXPECT_TRUE(asks()) << "the class of the element asked about last was set";
  ASSERT_EQ(gmark_tree_element_set_attribute(p1, nullptr, nullptr, "class", "other", 5), GMARK_TREE_OK);
  EXPECT_FALSE(asks());
  gmark_css_selector_list_free(l);
  gmark_css_markup_adapter_free(ad);
}

/* `sibling-index()` and `sibling-count()` (Values 5, 8.2 "Tree Counting Functions") count the element's siblings, itself included: the adapter answers them for the matcher and for
   the computed layer. They are found by stepping from the last answer, so the test asks in document order, backwards, at random and across an edit, and against a count made here. */
TEST(CssMatchInterface, TheAdapterCountsTheSiblingsOfAnElementFromOneAndTheirNumberItselfIncluded) {
  Doc d;
  ASSERT_TRUE(d.html(kPage));
  GMARK_CSS_Markup_Adapter * ad = nullptr;
  ASSERT_EQ(gmark_css_markup_adapter_new(d.doc, nullptr, &ad), GMARK_CSS_OK);
  const GMARK_CSS_Element_Interface * iface = gmark_css_markup_interface(ad);
  ASSERT_NE(iface->sibling_index, nullptr);
  ASSERT_NE(iface->sibling_count, nullptr);
  auto element_children = [](const GMARK_Tree_Node * parent) {
    std::vector<const GMARK_Tree_Node *> v;
    for (const GMARK_Tree_Node * c = gmark_tree_node_first_child(parent); c; c = gmark_tree_node_next_sibling(c)) {
      if (gmark_tree_node_kind(c) == GMARK_TREE_KIND_ELEMENT) {
        v.push_back(c);
      }
    }
    return v;
  };
  // every element of the page, asked in document order, then backwards, then in a scrambled order, against the count made here
  std::vector<const GMARK_Tree_Node *> all_elements;
  std::function<void(const GMARK_Tree_Node *)> walk = [&](const GMARK_Tree_Node * n) {
    for (const GMARK_Tree_Node * c : element_children(n)) {
      all_elements.push_back(c);
      walk(c);
    }
  };
  walk(gmark_tree_document_root(d.doc));
  ASSERT_GT(all_elements.size(), 30u);
  auto check = [&](const GMARK_Tree_Node * e) {
    const GMARK_Tree_Node * parent = gmark_tree_node_parent(e);
    const std::vector<const GMARK_Tree_Node *> sibs = element_children(parent);
    size_t at = 0;
    while (sibs[at] != e) {
      at++;
    }
    EXPECT_EQ(iface->sibling_index(iface->user, e), at + 1) << gmark_tree_element_local_name(e);
    EXPECT_EQ(iface->sibling_count(iface->user, e), sibs.size()) << gmark_tree_element_local_name(e);
  };
  for (size_t i = 0; i < all_elements.size(); i++) {
    check(all_elements[i]);
  }
  for (size_t i = all_elements.size(); i-- > 0;) {
    check(all_elements[i]);
  }
  for (size_t i = 0, j = 7; i < all_elements.size() * 3; i++, j = (j * 31 + 11) % all_elements.size()) {
    check(all_elements[j]);
  }
  EXPECT_EQ(iface->sibling_index(iface->user, d.at("l3")), 3u);
  EXPECT_EQ(iface->sibling_count(iface->user, d.at("l3")), 5u);
  EXPECT_EQ(iface->sibling_index(iface->user, gmark_tree_document_element(d.doc)), 1u) << "the root element is the only element of the document";
  EXPECT_EQ(iface->sibling_count(iface->user, gmark_tree_document_element(d.doc)), 1u);
  // an edit is seen by the next question, whichever element was asked about last
  GMARK_Tree_Node * ul = const_cast<GMARK_Tree_Node *>(d.at("ul"));
  GMARK_Tree_Node * fresh = nullptr;
  ASSERT_EQ(gmark_tree_create_element(d.doc, GMARK_TREE_NS_HTML, nullptr, "li", &fresh), GMARK_TREE_OK);
  EXPECT_EQ(iface->sibling_index(iface->user, d.at("l5")), 5u);
  EXPECT_EQ(iface->sibling_count(iface->user, d.at("l5")), 5u);
  EXPECT_EQ(iface->sibling_count(iface->user, fresh), 1u) << "a detached element is alone";
  ASSERT_EQ(gmark_tree_insert_before(ul, fresh, const_cast<GMARK_Tree_Node *>(d.at("l1"))), GMARK_TREE_OK);
  EXPECT_EQ(iface->sibling_index(iface->user, d.at("l5")), 6u);
  EXPECT_EQ(iface->sibling_count(iface->user, d.at("l5")), 6u);
  EXPECT_EQ(iface->sibling_index(iface->user, fresh), 1u);
  ASSERT_EQ(gmark_tree_remove(fresh), GMARK_TREE_OK);
  EXPECT_EQ(iface->sibling_index(iface->user, d.at("l5")), 5u);
  EXPECT_EQ(iface->sibling_count(iface->user, d.at("l1")), 5u);
  gmark_css_markup_adapter_free(ad);
}

TEST(CssMatchInterface, ACallbackThatIsNeededAndAbsentIsUnsupportedAndNamedNeverWorkedAround) {
  Doc d;
  ASSERT_TRUE(d.html("<!DOCTYPE html><div id=\"a\"><p id=\"b\">x</p></div>"));
  GMARK_CSS_Markup_Adapter * ad = nullptr;
  ASSERT_EQ(gmark_css_markup_adapter_new(d.doc, nullptr, &ad), GMARK_CSS_OK);
  GMARK_CSS_Element_Interface table = *gmark_css_markup_interface(ad);
  table.child_content = nullptr;
  GMARK_CSS_Selector_Match_Context * ctx = nullptr;
  GMARK_CSS_Selector_Match_Options mo = gmark_css_markup_match_options(ad);
  ASSERT_EQ(gmark_css_selector_match_context_new(&table, &mo, &ctx), GMARK_CSS_OK);
  GMARK_CSS_Selector_List * l = nullptr;
  ASSERT_EQ(gmark_css_selector_parse("p:empty", 7, nullptr, &l, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Selector_Match_Result r;
  EXPECT_EQ(gmark_css_selector_match(l, ctx, d.at("b"), nullptr, &r), GMARK_CSS_E_UNSUPPORTED);
  EXPECT_STREQ(r.callback, "child_content");
  EXPECT_FALSE(r.matched);
  gmark_css_selector_list_free(l);
  ASSERT_EQ(gmark_css_selector_parse("p:current(.a)", 13, nullptr, &l, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_selector_match(l, ctx, d.at("b"), nullptr, &r), GMARK_CSS_E_UNSUPPORTED);
  EXPECT_STREQ(r.selector, ":current()");
  gmark_css_selector_list_free(l);
  // an older table, from before the callbacks of selectors
  table = *gmark_css_markup_interface(ad);
  table.size = offsetof(GMARK_CSS_Element_Interface, direction) + sizeof table.direction;
  gmark_css_selector_match_context_free(ctx);
  ASSERT_EQ(gmark_css_selector_match_context_new(&table, &mo, &ctx), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_selector_parse("div p", 5, nullptr, &l, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_selector_match(l, ctx, d.at("b"), nullptr, &r), GMARK_CSS_OK) << "what a caller built before needs is still there";
  EXPECT_TRUE(r.matched);
  gmark_css_selector_list_free(l);
  ASSERT_EQ(gmark_css_selector_parse("p:has(a)", 8, nullptr, &l, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_selector_match(l, ctx, d.at("b"), nullptr, &r), GMARK_CSS_E_UNSUPPORTED);
  EXPECT_STREQ(r.callback, "first_child");
  gmark_css_selector_list_free(l);
  gmark_css_selector_match_context_free(ctx);
  gmark_css_markup_adapter_free(ad);
}

TEST(CssMatchOptions, VisitedAsStateAndTheHoverAndActiveQuirk) {
  Doc d;
  ASSERT_TRUE(d.html("<!DOCTYPE html><a id=\"l\" href=\"x\">a</a><span id=\"s\">b</span><a id=\"n\">c</a>"));
  GMARK_CSS_Markup_Options mo;
  std::memset(&mo, 0, sizeof mo);
  mo.state = [](void *, const GMARK_Tree_Node * e) -> uint64_t {
    GMARK_Tree_Attribute a;
    const bool l = gmark_tree_element_get_attribute(e, nullptr, "id", &a) && a.value[0] == 'l';
    return GMARK_CSS_STATE_HOVER | (l ? GMARK_CSS_STATE_VISITED : 0u);
  };
  GMARK_CSS_Markup_Adapter * ad = nullptr;
  ASSERT_EQ(gmark_css_markup_adapter_new(d.doc, &mo, &ad), GMARK_CSS_OK);
  auto run = [&](const char * sel, bool quirks, GMARK_CSS_Visited_Mode visited) {
    GMARK_CSS_Selector_Match_Options o = gmark_css_markup_match_options(ad);
    o.quirks = quirks;
    o.visited = visited;
    GMARK_CSS_Selector_Match_Context * ctx = nullptr;
    EXPECT_EQ(gmark_css_selector_match_context_new(gmark_css_markup_interface(ad), &o, &ctx), GMARK_CSS_OK);
    GMARK_CSS_Selector_List * l = nullptr;
    EXPECT_EQ(gmark_css_selector_parse(sel, std::strlen(sel), nullptr, &l, nullptr), GMARK_CSS_OK);
    std::string out;
    for (const char * id : {"l", "s", "n"}) {
      GMARK_CSS_Selector_Match_Result r;
      EXPECT_EQ(gmark_css_selector_match(l, ctx, d.at(id), nullptr, &r), GMARK_CSS_OK);
      if (r.matched) {
        out += id;
      }
    }
    gmark_css_selector_list_free(l);
    gmark_css_selector_match_context_free(ctx);
    return out;
  };
  EXPECT_EQ(run(":hover", false, GMARK_CSS_VISITED_NEVER), "lsn");
  EXPECT_EQ(run(":hover", true, GMARK_CSS_VISITED_NEVER), "l") << "Quirks Mode Standard 4.1: \"must not match elements that wouldn't also match :any-link\"";
  EXPECT_EQ(run("a:hover", true, GMARK_CSS_VISITED_NEVER), "ln") << "the quirk applies only to a compound of nothing but :hover and :active";
  EXPECT_EQ(run(".z, :hover:active", true, GMARK_CSS_VISITED_NEVER), "") << ":active is not set";
  EXPECT_EQ(run(":visited", false, GMARK_CSS_VISITED_AS_STATE), "l") << "the caller says visited";
  EXPECT_EQ(run(":visited", false, GMARK_CSS_VISITED_NEVER), "");
  EXPECT_EQ(run(":link", false, GMARK_CSS_VISITED_AS_STATE), "l");
  EXPECT_EQ(run(":link", false, GMARK_CSS_VISITED_NEVER), "l") << "never: \":link\" matches any link, a visited one too";
  EXPECT_EQ(run(":any-link", false, GMARK_CSS_VISITED_AS_STATE), "l");
  gmark_css_markup_adapter_free(ad);
}

TEST(CssMatchOptions, TheMemoAndTheFilterNeverChangeAnAnswer) {
  Doc d;
  ASSERT_TRUE(d.html(kPage));
  GMARK_CSS_Markup_Adapter * ad = nullptr;
  ASSERT_EQ(gmark_css_markup_adapter_new(d.doc, nullptr, &ad), GMARK_CSS_OK);
  const char * const sels[] = {"body div p", "html body div ul li:nth-child(2n+1)", "#root .x ~ a", "div > p + span ~ p b", "ul li.x:has(~ li)", "body :not(.x) + li",
      "div div p", ".a .b", "#root :is(p, li):nth-of-type(2)", "html > body p:last-child", "form input:not(:disabled)"};
  std::vector<std::string> baseline;
  for (int mode = 0; mode < 4; mode++) {
    GMARK_CSS_Selector_Match_Options o = gmark_css_markup_match_options(ad);
    o.disable_memo = mode & 1;
    o.disable_bloom = mode & 2;
    GMARK_CSS_Selector_Match_Context * ctx = nullptr;
    ASSERT_EQ(gmark_css_selector_match_context_new(gmark_css_markup_interface(ad), &o, &ctx), GMARK_CSS_OK);
    std::vector<std::string> got;
    for (const char * sel : sels) {
      GMARK_CSS_Selector_List * l = nullptr;
      ASSERT_EQ(gmark_css_selector_parse(sel, std::strlen(sel), nullptr, &l, nullptr), GMARK_CSS_OK);
      std::string out;
      struct V {
        GMARK_CSS_Selector_List * l;
        GMARK_CSS_Selector_Match_Context * c;
        std::string * out;
      } v{l, ctx, &out};
      GMARK_CSS_Selector_Match_Result r;
      ASSERT_EQ(gmark_css_selector_match_walk(ctx, gmark_css_markup_handle(gmark_tree_document_element(d.doc)),
                    [](void * u, GMARK_CSS_Element_Handle e) {
                      V * v = static_cast<V *>(u);
                      GMARK_CSS_Selector_Match_Result r;
                      EXPECT_EQ(gmark_css_selector_match(v->l, v->c, e, nullptr, &r), GMARK_CSS_OK);
                      if (r.matched) {
                        *v->out += cmatch::id_of(static_cast<const GMARK_Tree_Node *>(e)) + " ";
                      }
                      return true;
                    },
                    &v, &r),
          GMARK_CSS_OK);
      got.push_back(out);
      gmark_css_selector_list_free(l);
    }
    if (mode == 0) {
      baseline = got;
    }
    EXPECT_EQ(got, baseline) << "mode " << mode;
    if (mode == 0) {
      EXPECT_GT(gmark_css_selector_match_counters(ctx).bloom_rejects, 0u) << "the filter did reject something, so the comparison shows it harmless";
      EXPECT_GT(gmark_css_selector_match_counters(ctx).memo_hits, 0u);
    }
    if (mode & 2) {
      EXPECT_EQ(gmark_css_selector_match_counters(ctx).bloom_rejects, 0u);
    }
    gmark_css_selector_match_context_free(ctx);
  }
  EXPECT_NE(baseline[0], "");
  gmark_css_markup_adapter_free(ad);
}

TEST(CssMatchLimits, WorkAndMemoEntriesAreStatusesAndNeverAWrongAnswer) {
  std::string html = "<!DOCTYPE html><div>";
  for (int i = 0; i < 400; i++) {
    html += "<p class=\"x\"></p>";
  }
  html += "</div>";
  Doc d;
  ASSERT_TRUE(d.html(html));
  GMARK_Tree_Query_Options o = gmark_tree_query_options_default();
  o.max_work = 300;
  EXPECT_EQ(all(d.root(), "div p.x:nth-child(odd of .x) ~ p", &o), "!" + std::string(gmark_tree_status_string(GMARK_TREE_E_LIMIT)));
  o = gmark_tree_query_options_default();
  o.max_memo_entries = 20;
  // (a plain `:nth-child()` is answered from the adapter's sibling_index and sibling_count and keeps nothing in the memo; `of S` is what does)
  EXPECT_EQ(all(d.root(), "div p.x:nth-child(odd of .x) ~ p", &o), "!" + std::string(gmark_tree_status_string(GMARK_TREE_E_LIMIT)));
  GMARK_Tree_Node ** out = nullptr;
  size_t n = 0;
  GMARK_Tree_Query_Result r;
  std::memset(&r, 0, sizeof r);
  EXPECT_EQ(gmark_tree_query_selector_all(d.root(), "p:nth-child(odd of .x)", 22, &o, &out, &n, &r), GMARK_TREE_E_LIMIT);
  EXPECT_EQ(r.css_status, GMARK_CSS_E_LIMIT_MATCH_MEMO);
  EXPECT_EQ(out, nullptr);
  gmark_tree_query_result_free(&r);
}

TEST(CssMatchQueries, TheArrayTheIteratorAndTheFirstAreTheSameMatchesInDocumentOrderWithNoDuplicates) {
  Doc d;
  ASSERT_TRUE(d.html(kPage));
  const std::string sel = ".x, li, p.x, #l2";
  GMARK_Tree_Node ** arr = nullptr;
  size_t n = 0;
  ASSERT_EQ(gmark_tree_query_selector_all(d.root(), sel.data(), sel.size(), nullptr, &arr, &n, nullptr), GMARK_TREE_OK);
  std::string a;
  for (size_t i = 0; i < n; i++) {
    a += (i ? " " : "") + cmatch::id_of(arr[i]);
  }
  gmark_tree_query_free(nullptr, arr);
  EXPECT_EQ(a, "p1 p2 l1 l2 l3 l4 l5") << "document order, each once, whatever order the selector lists them";
  std::string it;
  ASSERT_EQ(gmark_tree_query_selector_each(d.root(), sel.data(), sel.size(), nullptr, [](void * u, const GMARK_Tree_Node * e) {
    *static_cast<std::string *>(u) += cmatch::id_of(e) + " ";
    return true;
  }, &it, nullptr), GMARK_TREE_OK);
  EXPECT_EQ(it, "p1 p2 l1 l2 l3 l4 l5 ");
  GMARK_Tree_Node * first = nullptr;
  ASSERT_EQ(gmark_tree_query_selector(d.root(), sel.data(), sel.size(), nullptr, &first, nullptr), GMARK_TREE_OK);
  EXPECT_EQ(cmatch::id_of(first), "p1");
  ASSERT_EQ(gmark_tree_query_selector(d.at("l1"), "ul", 2, nullptr, &first, nullptr), GMARK_TREE_OK);
  EXPECT_EQ(first, nullptr) << "an ancestor is not a descendant";
  // a compiled selector is used many times
  GMARK_CSS_Selector_List * l = nullptr;
  ASSERT_EQ(gmark_css_selector_parse("li", 2, nullptr, &l, nullptr), GMARK_CSS_OK);
  for (const char * id : {"ul", "root", "body"}) {
    ASSERT_EQ(gmark_tree_query_selector_all_compiled(d.at(id), l, nullptr, &arr, &n, nullptr), GMARK_TREE_OK);
    EXPECT_EQ(n, 5u) << id;
    gmark_tree_query_free(nullptr, arr);
  }
  gmark_css_selector_list_free(l);
  // the scope may be a fragment or the document, but not a text node
  ASSERT_EQ(gmark_tree_query_selector_all(gmark_tree_node_first_child(d.at("p1")), "x", 1, nullptr, &arr, &n, nullptr), GMARK_TREE_E_INVALID);
}

TEST(CssMatchHas, ScopeInsideHasIsTheScopeOfTheQueryNotTheAnchor) {
  /* web-platform-tests' css/selectors/has-argument-with-explicit-scope.html: `.a:has(:scope) .c` called on an element selects the `.c` under the `.a` that contains it. */
  Doc d;
  ASSERT_TRUE(d.html("<div class=a id=a1><div id=sc><div class=c id=c1></div></div><div class=c id=c2></div></div><div class=a id=a2><div class=c id=c3></div></div>"));
  EXPECT_EQ(within(d, "sc", ".a:has(:scope) .c"), "c1") << "the .a that has the scope inside it, and the .c below it that is in the scope";
  EXPECT_EQ(within(d, "a1", ".a:has(:scope) .c"), "") << "no .a has a1 as a descendant";
  EXPECT_EQ(all(d.root(), ".a:has(:scope) .c"), "") << "the scope of a query on the document is the root, which no .a contains";
  EXPECT_EQ(all(d.at("sc"), ":scope .c"), "c1");
  EXPECT_EQ(all(d.root(), ".c:is(.a:has(:scope) *)"), "");
}

TEST(CssMatchQueries, AFragmentWithSeveralTopElementsIsQueriedInOrderAndAStoppedWalkStops) {
  Doc d;
  ASSERT_TRUE(d.html("<!DOCTYPE html><p id=base></p>"));
  GMARK_Tree_Node * frag = nullptr;
  ASSERT_EQ(gmark_tree_create_fragment(d.doc, &frag), GMARK_TREE_OK);
  for (const char * id : {"f1", "f2", "f3"}) {
    GMARK_Tree_Node * p = nullptr;
    ASSERT_EQ(gmark_tree_create_element(d.doc, "http://www.w3.org/1999/xhtml", nullptr, "p", &p), GMARK_TREE_OK);
    ASSERT_EQ(gmark_tree_element_set_attribute(p, nullptr, nullptr, "id", id, std::strlen(id)), GMARK_TREE_OK);
    ASSERT_EQ(gmark_tree_element_set_attribute(p, nullptr, nullptr, "class", "x", 1), GMARK_TREE_OK);
    ASSERT_EQ(gmark_tree_append_child(frag, p), GMARK_TREE_OK);
  }
  GMARK_Tree_Node * first = nullptr;
  ASSERT_EQ(gmark_tree_query_selector(frag, ".x", 2, nullptr, &first, nullptr), GMARK_TREE_OK);
  EXPECT_EQ(cmatch::id_of(first), "f1") << "the first match in document order, not the last of the roots";
  size_t calls = 0;
  ASSERT_EQ(gmark_tree_query_selector_each(frag, ".x", 2, nullptr, [](void * u, const GMARK_Tree_Node *) {
    ++*static_cast<size_t *>(u);
    return false;
  }, &calls, nullptr), GMARK_TREE_OK);
  EXPECT_EQ(calls, 1u) << "a callback that returned false is not called again, in the next top element either";
  EXPECT_EQ(all(frag, ".x"), "f1 f2 f3");
}
