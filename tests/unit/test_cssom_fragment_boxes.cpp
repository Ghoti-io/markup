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
 * The fragment boxes of Overflow 5: `::nth-fragment()` in a selector (css_selector.h, css_match.h), the cascade of the style of a fragment box (css_cascade.h, "Fragment boxes"; css_style.h,
 * GMARK_CSS_Style_Options::fragment_element) and the styles of what is in one (gmark_cssom_document_computed_style_in_fragments(), css_cssom_computed.h). No browser has any of it, so the
 * expected values are worked out from the text, which each test quotes.
 */

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css/css_html_ua.h>

#include "../cssom_computed_test_support.h"
#include "../cssom_transition_test_support.h"
#include "../tree_test_support.h"

using namespace cc;

namespace {

struct Style {
  GMARK_CSS_Computed_Style * s = nullptr;
  Style() = default;
  Style(const Style &) = delete;
  Style & operator=(const Style &) = delete;
  Style(Style && o) noexcept : s(o.s) {
    o.s = nullptr;
  }
  ~Style() {
    gmark_css_computed_free(s);
  }
};

std::string of(const Style & style, const char * property) {
  if (!style.s) {
    return "<no style>";
  }
  const GMARK_CSS_Value * root = gmark_css_computed_root(style.s, gmark_css_registry_find_property(R(), property, std::strlen(property)));
  char * text = nullptr;
  size_t n = 0;
  if (!root || gmark_css_serialize_value_buffer(root, nullptr, &text, &n) != GMARK_CSS_OK) {
    return "<no value>";
  }
  const std::string out(text, n);
  gmark_css_serialize_buffer_free(nullptr, text);
  return out;
}

std::string custom(const Style & style, const char * name) {
  const GMARK_CSS_Custom_Value * v = nullptr;
  if (!style.s || !gmark_css_computed_custom_find(style.s, name, std::strlen(name), &v) || !v) {
    return "-";
  }
  char * text = nullptr;
  size_t n = 0;
  if (gmark_css_custom_value_text(v, nullptr, &text, &n) != GMARK_CSS_OK) {
    return "<error>";
  }
  const std::string out(text, n);
  gmark_css_serialize_buffer_free(nullptr, text);
  return out;
}

using Places = std::vector<std::pair<const char *, uint64_t>>;

Style styled(Cs & m, const char * selector, const char * pseudo, const Places & in = {}, const Style * parent = nullptr, GMARK_CSS_Status want = GMARK_CSS_OK) {
  std::vector<GMARK_CSS_Fragment_Place> places;
  for (const auto & p : in) {
    places.push_back({static_cast<GMARK_CSS_Element_Handle>(const_cast<void *>(m.handle(p.first))), p.second});
  }
  Style out;
  EXPECT_EQ(gmark_cssom_document_computed_style_in_fragments(m.d(), m.handle(selector), pseudo, pseudo ? std::strlen(pseudo) : 0, places.data(), places.size(), parent ? parent->s : nullptr, nullptr, &out.s),
      want)
      << selector << " " << (pseudo ? pseudo : "");
  return out;
}

struct Page {
  Cs m;
  explicit Page(const std::string & css, const std::string & body = "<div id=o><div id=t class=a><p id=p><b id=b>b</b></p><i id=i>i</i></div></div>",
      const std::function<void(GMARK_CSSOM_Config &)> & tweak = nullptr)
      : m("<!DOCTYPE html><html><head><style id=s>" + css + "</style></head><body>" + body + "</body></html>", tweak) {
  }
  std::string box(int n, const char * property, const char * selector = "#t") {
    return of(styled(m, selector, ("::nth-fragment(" + std::to_string(n) + ")").c_str()), property);
  }
  std::string in(const Places & places, const char * selector, const char * property, const char * pseudo = nullptr) {
    return of(styled(m, selector, pseudo, places), property);
  }
};

GMARK_CSS_Status parsed(const char * text, GMARK_CSS_Specificity * spec = nullptr, std::string * back = nullptr) {
  GMARK_CSS_Selector_List * l = nullptr;
  GMARK_CSS_Status st = gmark_css_selector_parse(text, std::strlen(text), nullptr, &l, nullptr);
  if (st == GMARK_CSS_OK && !l) {
    st = GMARK_CSS_E_INVALID; /* an invalid selector: a diagnostic, and no list */
  }
  if (st == GMARK_CSS_OK && spec) {
    *spec = l->complex[0].specificity;
  }
  if (st == GMARK_CSS_OK && back) {
    char * s = nullptr;
    size_t n = 0;
    EXPECT_EQ(gmark_css_selector_serialize_buffer(l, nullptr, &s, &n), GMARK_CSS_OK);
    *back = std::string(s, n);
    gmark_css_selector_buffer_free(nullptr, s);
  }
  gmark_css_selector_list_free(l);
  return st;
}

/* "Unlike the ::first-line and ::first-letter pseudo-elements, the ::nth-fragment() pseudo-element can be applied to parts of the selector other than the subject: in particular, it can match
   ancestors of the subject", and it adds "the specificity of a pseudo-class to the specificity calculation". */
TEST(CssomFragmentBoxes, ACombinatorMayFollowTheFragmentPseudoElementAndNoOther) {
  for (const char * good : {".a::nth-fragment(1)", ".a::nth-fragment(1) b", ".a::nth-fragment(2n+1) > b", ".a::nth-fragment(odd) b::before", ".a::nth-fragment(1) c::nth-fragment(2) b",
           "a b::nth-fragment(even) c d"}) {
    std::string back;
    EXPECT_EQ(parsed(good, nullptr, &back), GMARK_CSS_OK) << good;
    EXPECT_EQ(parsed(back.c_str()), GMARK_CSS_OK) << back;
  }
  for (const char * bad : {".a::before b", ".a::first-line b", ".a::nth-fragment(1)::first-line", ".a::nth-fragment(1)::before b", ".a::nth-fragment()", ".a::nth-fragment", ".a::nth-fragment(x)",
           ".a::nth-fragment(2 of b)", ".a:not(.b::nth-fragment(1) c)", ".a::nth-fragment(1) .b::after c", ".a::nth-fragment(1) >"}) {
    GMARK_CSS_Specificity s;
    std::string back;
    const GMARK_CSS_Status st = parsed(bad, &s, &back);
    EXPECT_NE(st, GMARK_CSS_OK) << bad << " " << back;
  }
  /* a forgiving list keeps what is wrong in it as text that matches nothing */
  GMARK_CSS_Selector_List * l = nullptr;
  const char forgiving[] = ":is(.a::nth-fragment(1) b)";
  ASSERT_EQ(gmark_css_selector_parse(forgiving, sizeof forgiving - 1, nullptr, &l, nullptr), GMARK_CSS_OK);
  ASSERT_TRUE(l);
  EXPECT_TRUE(l->complex[0].compounds[0].simples[0].list->complex[0].raw.data);
  gmark_css_selector_list_free(l);
  GMARK_CSS_Specificity s;
  ASSERT_EQ(parsed(".a::nth-fragment(1) b", &s), GMARK_CSS_OK);
  EXPECT_EQ(s.b, 2u);
  EXPECT_EQ(s.c, 1u);
  ASSERT_EQ(parsed(".a::nth-fragment(1) b::before", &s), GMARK_CSS_OK);
  EXPECT_EQ(s.b, 2u);
  EXPECT_EQ(s.c, 2u);
}

/* "the 1-based number of the fragment box matches that ::nth-fragment() pseudo-element" */
TEST(CssomFragmentBoxes, TheArgumentIsCountedFromOne) {
  Page p(".a { width: 0 } .a::nth-fragment(odd) { width: 1px } .a::nth-fragment(3n) { height: 3px } .a::nth-fragment(-n+2) { min-width: 2px } .a::nth-fragment(4) { min-height: 4px }"
         ".a::nth-fragment(0) { max-width: 5px } .a::nth-fragment(n+3) { max-height: 6px }");
  std::string w, h, iw, ih, xw, xh;
  for (int n = 1; n <= 6; n++) {
    w += p.box(n, "width") == "1px" ? '1' : '0';
    h += p.box(n, "height") == "3px" ? '1' : '0';
    iw += p.box(n, "min-width") == "2px" ? '1' : '0';
    ih += p.box(n, "min-height") == "4px" ? '1' : '0';
    xw += p.box(n, "max-width") == "5px" ? '1' : '0';
    xh += p.box(n, "max-height") == "6px" ? '1' : '0';
  }
  EXPECT_EQ(w, "101010");
  EXPECT_EQ(h, "001001");
  EXPECT_EQ(iw, "110000");
  EXPECT_EQ(ih, "000100");
  EXPECT_EQ(xw, "000000") << "no box is the zeroth";
  EXPECT_EQ(xh, "001111");
  EXPECT_EQ(of(styled(p.m, "#t", nullptr), "width"), "0px") << "and the element has none of it";
  EXPECT_EQ(p.box(1, "width", "#p"), "auto") << "nor another element's box";
}

/* "In the absence of rules with ::nth-fragment() pseudo-elements, the computed style for each fragment box is the computed style for the element" */
TEST(CssomFragmentBoxes, WithNoRulesOfItsOwnABoxHasTheStyleOfTheElement) {
  Page p("#o { color: rgb(1, 1, 1); font-size: 10px; width: 50px; --c: o } .a { margin-left: 2em; width: inherit; background-color: rgb(2, 2, 2) !important; content: \"x\" }",
      "<div id=o><div id=t class=a style='padding-top: 3px'>t</div></div>");
  const Style own = styled(p.m, "#t", nullptr), box = styled(p.m, "#t", "::nth-fragment(1)");
  ASSERT_NE(own.s, nullptr);
  ASSERT_NE(box.s, nullptr);
  const size_t n = gmark_css_registry_property_count(R());
  size_t compared = 0;
  for (size_t i = 1; i <= n; i++) {
    const GMARK_CSS_Value_Set * a = nullptr, * b = nullptr;
    (void)a;
    (void)b;
    GMARK_CSS_Property_Info info;
    if (gmark_css_registry_property_info(R(), (GMARK_CSS_Property_Id)i, &info) && !(info.flags & GMARK_CSS_PROP_SHORTHAND) && of(own, info.name) != "<no value>") {
      EXPECT_EQ(of(box, info.name), of(own, info.name)) << info.name;
      compared++;
    }
  }
  EXPECT_GT(compared, 300u);
  EXPECT_EQ(of(box, "width"), "50px") << "`inherit` is from what the element inherits from, and not from the element";
  EXPECT_EQ(of(box, "margin-left"), "20px");
  EXPECT_EQ(of(box, "padding-top"), "3px") << "the style attribute is one of the element's rules";
  EXPECT_EQ(custom(box, "--c"), "o");
}

/* "declarations in ::nth-fragment() pseudo-elements override declarations in rules without the pseudo-element. The relative priority within such declarations is determined by normal
   cascading order" */
TEST(CssomFragmentBoxes, TheDeclarationsOfTheBoxAreOverTheElements) {
  Page p("#t#t { width: 1px; height: 1px !important; color: red !important; min-width: 1px } ::nth-fragment(1) { width: 2px; height: 2px; padding-left: 2px }"
         "div::nth-fragment(1) { width: 3px } .a::nth-fragment(1) { width: 4px } #t::nth-fragment(2) { width: 5px } div::nth-fragment(1) { width: 6px; padding-left: 7px !important }"
         ".a::nth-fragment(1) { padding-left: 8px }",
      "<div id=o><div id=t class=a style='width: 9px !important; min-height: 9px'>t</div></div>");
  EXPECT_EQ(p.box(1, "width"), "4px") << "over an identifier, the style attribute and its importance; the most specific of its own";
  EXPECT_EQ(p.box(2, "width"), "5px");
  EXPECT_EQ(p.box(3, "width"), "9px");
  EXPECT_EQ(p.box(1, "height"), "2px");
  EXPECT_EQ(p.box(1, "padding-left"), "7px") << "importance counts within them";
  EXPECT_EQ(p.box(1, "min-width"), "1px");
  EXPECT_EQ(p.box(1, "min-height"), "9px");
  EXPECT_EQ(p.box(1, "color"), "rgb(255, 0, 0)");
}

/* One rule that reaches the element by one of its selectors and the box by another gives both, each at its place. */
TEST(CssomFragmentBoxes, ARuleForTheElementAndTheBoxGivesBoth) {
  Page p(".a, .a::nth-fragment(1) { width: 1px } #t { width: 2px }");
  EXPECT_EQ(p.box(1, "width"), "1px");
  EXPECT_EQ(p.box(2, "width"), "2px");
  EXPECT_EQ(of(styled(p.m, "#t", nullptr), "width"), "2px");
}

/* What a rolling keyword of a declaration of the box goes back to (css_cascade.h, "Fragment boxes"). */
TEST(CssomFragmentBoxes, ARollingKeywordGoesBackAmongTheBoxesDeclarationsAndThenToTheElements) {
  Page p("@layer l { .a::nth-fragment(n) { width: 1px; height: 1px } .a { height: 7px } } .a { width: 2px; height: 2px; min-width: 2px; min-height: 2px; margin-left: 2px }"
         ".a::nth-fragment(1) { width: revert-layer; min-width: revert-layer; min-height: revert; margin-left: revert-rule }"
         ".a::nth-fragment(2) { height: revert } .a::nth-fragment(n) { padding-top: 3px } .a::nth-fragment(3) { padding-top: revert-rule }");
  EXPECT_EQ(p.box(1, "width"), "1px") << "the layer below, of the box's own";
  EXPECT_EQ(p.box(1, "min-width"), "2px") << "none of its own is left: the element's";
  EXPECT_EQ(p.box(1, "min-height"), "2px");
  EXPECT_EQ(p.box(1, "margin-left"), "2px");
  EXPECT_EQ(p.box(2, "height"), "2px") << "its author declarations are gone, the layered one too";
  EXPECT_EQ(p.box(3, "padding-top"), "3px");
  Page q(".a { width: 1px; width: revert } .a::nth-fragment(1) { width: revert } p { display: inline } p::nth-fragment(1) { margin-top: revert }");
  EXPECT_EQ(gmark_cssom_document_register_html_ua_sheet(q.m.d(), GMARK_CSS_HTML_UA_STANDARD, nullptr, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(q.box(1, "width"), "auto") << "and what the element's own come to may be nothing";
  EXPECT_EQ(q.box(1, "margin-top", "#p"), "16px") << "the user-agent rule of the element";
  /* Of the user-agent origin there is no earlier one: `revert` is `unset` for an element, and for a box what the element has. */
  const std::string agent = "p { margin-top: 5px; margin-bottom: 5px } p::nth-fragment(1) { margin-top: 6px; margin-bottom: revert }";
  GMARK_CSS_Tree * tree = nullptr;
  ASSERT_EQ(gmark_css_parse_stylesheet(agent.data(), agent.size(), nullptr, &tree, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Sheet * sheet = nullptr;
  ASSERT_EQ(gmark_css_sheet_compile(tree, R(), nullptr, &sheet, nullptr), GMARK_CSS_OK);
  gmark_css_tree_free(tree);
  {
    Page u("");
    EXPECT_EQ(gmark_cssom_document_register_sheet(u.m.d(), GMARK_CSS_ORIGIN_USER_AGENT, sheet, nullptr), GMARK_CSS_OK);
    EXPECT_EQ(u.box(1, "margin-top", "#p"), "6px");
    EXPECT_EQ(u.box(1, "margin-bottom", "#p"), "5px");
  }
  gmark_css_sheet_free(sheet);
}

/* "Styling an ::nth-fragment() pseudo-element with the content property has no effect; the computed value of content for the fragment box remains the same as the computed value of content for
   the element." CSS Regions 1: flow-into applies to "All elements, but not pseudo-elements". */
TEST(CssomFragmentBoxes, ContentAndFlowIntoAreTheElements) {
  Page p(".a { content: \"e\"; flow-into: x } .a::nth-fragment(1) { content: \"f\"; flow-into: y; quotes: none }");
  EXPECT_EQ(p.box(1, "content"), "\"e\"");
  EXPECT_EQ(p.box(1, "flow-into"), of(styled(p.m, "#t", nullptr), "flow-into"));
  EXPECT_EQ(p.box(1, "quotes"), "none");
}

/* "Styling an ::nth-fragment() pseudo-element with the continue property does take effect" */
TEST(CssomFragmentBoxes, ContinueTakesEffect) {
  Page p(".a { continue: fragments } .a::nth-fragment(2) { continue: overflow }");
  EXPECT_EQ(p.box(1, "continue"), "fragments");
  EXPECT_EQ(p.box(2, "continue"), "overflow");
  Page q(".a { continue: fragments } .a::nth-fragment(2) { contain: layout }");
  EXPECT_EQ(q.box(1, "continue"), "fragments");
  EXPECT_EQ(q.box(2, "continue"), "overflow") << "by its own containment";
}

/* "Specifying other values of display, position, or float is permitted, but is not allowed to change the inner display type." The reading is css_style.h's. */
TEST(CssomFragmentBoxes, DisplayGivesTheOuterTypeAlone) {
  const struct {
    const char * element, * box, * want;
  } cases[] = {
    {"block", "none", "none"}, {"block", "block", "block"}, {"block", "inline", "inline-block"}, {"block", "inline-flex", "inline-block"}, {"block", "flex", "block"},
    {"block", "grid", "block"}, {"block", "contents", "block"}, {"block", "table-cell", "block"}, {"block", "table", "block"}, {"block", "ruby", "inline-block"},
    {"block", "block ruby", "block"}, {"flow-root", "inline", "inline-block"}, {"flow-root", "list-item", "flow-root"}, {"inline-block", "block", "flow-root"},
    {"inline-block", "contents", "inline-block"}, {"inline-flex", "table-cell", "inline-flex"},
    {"flex", "block", "flex"}, {"flex", "inline", "inline-flex"}, {"inline-flex", "grid", "flex"}, {"grid", "inline-block", "inline-grid"}, {"inline-grid", "block", "grid"},
    {"list-item", "block", "list-item"}, {"list-item", "inline", "inline flow-root list-item"}, {"table", "block", "table"}, {"table", "inline", "table"}, {"none", "block", "none"},
    {"inline", "block", "inline"}, {"flex", "initial", "inline-flex"}, {"flex", "none", "none"},
  };
  for (const auto & c : cases) {
    Page p(std::string(".a { display: ") + c.element + " } .a::nth-fragment(1) { display: " + c.box + " }");
    EXPECT_EQ(p.box(1, "display"), c.want) << c.element << " with " << c.box;
    EXPECT_EQ(p.box(2, "display"), c.element) << c.element;
  }
  Page q(".a::nth-fragment(1) { display: inline; float: left } .a::nth-fragment(2) { position: absolute }");
  EXPECT_EQ(q.box(1, "display"), "block") << "a float is blockified, and a block container still";
  EXPECT_EQ(q.box(1, "float"), "left");
  EXPECT_EQ(q.box(2, "position"), "absolute");
}

/* The root element has boxes too, and no parent. */
TEST(CssomFragmentBoxes, TheRootElementHasBoxes) {
  Page p("html { font-size: 20px } html::nth-fragment(1) { width: 2em; color: rgb(1, 2, 3) }");
  EXPECT_EQ(p.box(1, "width", "html"), "40px");
  EXPECT_EQ(p.box(1, "color", "html"), "rgb(1, 2, 3)");
  EXPECT_EQ(p.box(1, "display", "html"), "block");
}

/* "Styles specified on ::nth-fragment() pseudo-elements do affect inheritance to content within the fragment box." */
TEST(CssomFragmentBoxes, ContentInheritsFromTheBoxItIsIn) {
  Page p(".a { font-size: 10px } .a::nth-fragment(1) { font-size: 15px; --c: one } #p { margin-left: 2em }");
  const Style one = styled(p.m, "#t", "::nth-fragment(1)"), two = styled(p.m, "#t", "::nth-fragment(2)");
  const Style p1 = styled(p.m, "#p", nullptr, {{"#t", 1}}, &one), p2 = styled(p.m, "#p", nullptr, {{"#t", 2}}, &two);
  EXPECT_EQ(of(p1, "font-size"), "15px");
  EXPECT_EQ(of(p1, "margin-left"), "30px");
  EXPECT_EQ(custom(p1, "--c"), "one");
  EXPECT_EQ(of(p2, "font-size"), "10px");
  EXPECT_EQ(of(p2, "margin-left"), "20px");
  EXPECT_EQ(custom(p2, "--c"), "-");
}

/* "for each removed ::nth-fragment() pseudo-element, the fragment lives within a fragment box of the element associated in that association with the selector that the pseudo-element was attached
   to, and whose index matches the pseudo-element" */
TEST(CssomFragmentBoxes, ARuleForTheContentsAsksWhichBoxTheyAreIn) {
  Page p(".a::nth-fragment(1) b { color: rgb(1, 0, 0) } .a::nth-fragment(2) > p > b { color: rgb(2, 0, 0) } #o::nth-fragment(1) .a::nth-fragment(3) b { color: rgb(3, 0, 0) }"
         "b { color: rgb(9, 9, 9) } .a::nth-fragment(1) b::before { color: rgb(4, 0, 0) } .a::nth-fragment(1) + b { color: rgb(5, 0, 0) } .a::nth-fragment(4) > b { color: rgb(6, 0, 0) }"
         ".a::nth-fragment(5) p::nth-fragment(1) { color: rgb(7, 0, 0) }");
  EXPECT_EQ(p.in({{"#t", 1}}, "#i", "color"), "canvastext");
  EXPECT_EQ(of(styled(p.m, "#b", nullptr), "color"), "rgb(9, 9, 9)") << "the places of one call are not the next one's";
  EXPECT_EQ(p.in({{"#t", 1}}, "#b", "color"), "rgb(1, 0, 0)");
  EXPECT_EQ(p.in({{"#t", 2}}, "#b", "color"), "rgb(2, 0, 0)");
  EXPECT_EQ(p.in({{"#t", 3}}, "#b", "color"), "rgb(9, 9, 9)") << "not in the first box of #o";
  EXPECT_EQ(p.in({{"#t", 3}, {"#o", 1}}, "#b", "color"), "rgb(3, 0, 0)");
  EXPECT_EQ(p.in({{"#t", 3}, {"#o", 2}}, "#b", "color"), "rgb(9, 9, 9)");
  EXPECT_EQ(p.in({{"#o", 1}}, "#b", "color"), "rgb(9, 9, 9)") << "a box of another element";
  EXPECT_EQ(p.in({{"#t", 4}}, "#b", "color"), "rgb(9, 9, 9)") << "the combinator is the element tree's: #b is no child of #t";
  EXPECT_EQ(p.in({{"#t", 1}}, "#b", "color", "::before"), "rgb(4, 0, 0)");
  EXPECT_EQ(p.in({{"#t", 2}}, "#b", "color", "::before"), "rgb(9, 9, 9)") << "from the style of #b that the document has, no other parent being given";
  EXPECT_EQ(p.in({{"#t", 5}}, "#p", "color", "::nth-fragment(1)"), "rgb(7, 0, 0)") << "a box in a box";
  EXPECT_EQ(p.in({{"#t", 5}}, "#p", "color", "::nth-fragment(2)"), "canvastext");
  EXPECT_EQ(of(styled(p.m, "#b", nullptr), "color"), "rgb(9, 9, 9)") << "nothing is said of a box in a plain read";
  EXPECT_EQ(p.in({{"#t", 1}}, "#b", "color"), "rgb(1, 0, 0)") << "and the answers of one set of places are not another's";
}

/* "the only CSS properties applied by rules with such selectors are those that apply to the ::first-letter pseudo-element" */
TEST(CssomFragmentBoxes, OnlyWhatAppliesToAFirstLetterAppliesToTheContents) {
  Page p("b { width: 1px } .a::nth-fragment(1) b { color: rgb(1, 0, 0); width: 2px; position: absolute; margin-left: 3px; display: block; --c: x }"
         "i { width: 1px; color: rgb(9, 9, 9) } i, .a::nth-fragment(1) i { width: 4px; color: rgb(1, 0, 0) } i.z, #i { width: 5px; color: rgb(5, 0, 0) } .a.a.a::nth-fragment(1) i, i { color: rgb(6, 0, 0); height: 7px }");
  const Style b = styled(p.m, "#b", nullptr, {{"#t", 1}});
  EXPECT_EQ(of(b, "color"), "rgb(1, 0, 0)");
  EXPECT_EQ(of(b, "margin-left"), "3px");
  EXPECT_EQ(custom(b, "--c"), "x");
  EXPECT_EQ(of(b, "width"), "1px");
  EXPECT_EQ(of(b, "position"), "static");
  EXPECT_EQ(of(b, "display"), "inline");
  /* a rule that reaches the element by a selector without one too gives the others as well, with that selector's specificity */
  const Style i = styled(p.m, "#i", nullptr, {{"#t", 1}});
  EXPECT_EQ(of(i, "height"), "7px");
  EXPECT_EQ(of(i, "width"), "5px");
  EXPECT_EQ(of(i, "color"), "rgb(5, 0, 0)") << "(0,4,1) is under an identifier";
  Page q(".a::nth-fragment(1) i, i { color: rgb(1, 0, 0); width: 1px } .y, .a i { color: rgb(2, 0, 0); width: 2px }");
  const Style j = styled(q.m, "#i", nullptr, {{"#t", 1}});
  EXPECT_EQ(of(j, "color"), "rgb(1, 0, 0)") << "(0,2,1) for the color";
  EXPECT_EQ(of(j, "width"), "2px") << "and (0,0,1) for the width, under (0,1,1)";
}

/* Selectors 4, "Pseudo-classing Pseudo-elements": a pseudo-class after it is about the box, and never about its element. */
TEST(CssomFragmentBoxes, APseudoClassAfterItIsTheStateOfTheBox) {
  static GMARK_CSS_Element_Interface table;
  static const void * hovered = nullptr;
  Page p("b { color: rgb(9, 9, 9) } .a::nth-fragment(n):hover b { color: rgb(1, 0, 0) } .a::nth-fragment(n):hover { width: 1px }", "<div id=o><div id=t class=a><p id=p><b id=b>b</b></p></div></div>",
      [](GMARK_CSSOM_Config & c) {
        table = *c.element_interface;
        table.pseudo_state = [](void *, GMARK_CSS_Element_Handle e, const GMARK_CSS_Selector_List * pseudo, size_t links) -> uint64_t {
          /* the second box is under the pointer */
          return links == 1 && static_cast<const void *>(e) == hovered && pseudo->complex[0].compounds[0].simples[0].anb_a == 0 && pseudo->complex[0].compounds[0].simples[0].anb_b == 2 ? GMARK_CSS_STATE_HOVER : 0;
        };
        c.element_interface = &table;
      });
  hovered = p.m.handle("#t");
  EXPECT_EQ(p.in({{"#t", 1}}, "#b", "color"), "rgb(9, 9, 9)");
  EXPECT_EQ(p.in({{"#t", 2}}, "#b", "color"), "rgb(1, 0, 0)");
  EXPECT_EQ(p.box(1, "width"), "auto");
  EXPECT_EQ(p.box(2, "width"), "1px");
}

/* Nesting 1: "The nesting selector cannot represent pseudo-elements". */
TEST(CssomFragmentBoxes, TheNestingSelectorDoesNotStandForABox) {
  Page p(".a::nth-fragment(1) { width: 1px; & b { color: rgb(1, 0, 0) } } .a { &::nth-fragment(1) i { color: rgb(2, 0, 0) } }");
  EXPECT_EQ(p.box(1, "width"), "1px");
  EXPECT_EQ(p.in({{"#t", 1}}, "#b", "color"), "canvastext");
  EXPECT_EQ(p.in({{"#t", 1}}, "#i", "color"), "rgb(2, 0, 0)");
  /* Nor for an element in a box: it stands for what `:is()` with the rule's selector does, in which none with a pseudo-element is valid. */
  Page q(".a::nth-fragment(1) b { font-style: italic; margin-left: 1px; & { color: rgb(1, 0, 0) } }");
  EXPECT_EQ(q.in({{"#t", 1}}, "#b", "font-style"), "italic");
  EXPECT_EQ(q.in({{"#t", 1}}, "#b", "margin-left"), "1px");
  EXPECT_EQ(q.in({{"#t", 1}}, "#b", "color"), "canvastext");
}

/* An animation of the element is among the declarations "without the pseudo-element"; one the box names is its own. */
TEST(CssomFragmentBoxes, AnAnimationOfTheElementIsUnderTheBoxesDeclarations) {
  Layout l;
  l.timeline = true;
  l.now = 500;
  Page p("@keyframes k { from { width: 0; margin-left: 0; height: 0 } to { width: 100px; margin-left: 100px; height: 100px } }"
         ".a { animation: k 1s linear both } .a::nth-fragment(1) { width: 3px; margin-inline-start: 4px } .a::nth-fragment(2) { width: 3px; animation-name: k }",
      "<div id=o><div id=t class=a>t</div></div>", [&l](GMARK_CSSOM_Config & c) { l.install(c); });
  EXPECT_EQ(of(styled(p.m, "#t", nullptr), "width"), "50px");
  EXPECT_EQ(p.box(1, "width"), "3px");
  EXPECT_EQ(p.box(1, "margin-left"), "4px") << "the logical property is the same margin";
  EXPECT_EQ(p.box(1, "height"), "50px");
  EXPECT_EQ(p.box(2, "width"), "50px");
  EXPECT_EQ(p.box(3, "width"), "50px");
}

TEST(CssomFragmentBoxes, ATransitionOfTheElementIsUnderTheBoxesDeclarations) {
  Tr t(page("#t { width: 100px; height: 100px; transition: width 1s linear, height 1s linear } #t.on { width: 200px; height: 200px } #t::nth-fragment(1) { width: 7px }"));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  t.at(500);
  EXPECT_EQ(of(styled(t.m, "#t", nullptr), "width"), "150px");
  const Style one = styled(t.m, "#t", "::nth-fragment(1)"), two = styled(t.m, "#t", "::nth-fragment(2)");
  EXPECT_EQ(of(one, "width"), "7px");
  EXPECT_EQ(of(one, "height"), "150px");
  EXPECT_EQ(of(two, "width"), "150px");
}

/* getComputedStyle() takes the pseudo-element, and a number names the box. */
TEST(CssomFragmentBoxes, AReadOfAPseudoElementIsTheBoxes) {
  Page p(".a { width: 1px } .a::nth-fragment(2) { width: 2px }");
  Decl d = p.m.computed("#t", "::nth-fragment(2)");
  EXPECT_EQ(get(d.d, "width"), "2px");
  Decl e = p.m.computed("#t", "::nth-fragment(1)");
  EXPECT_EQ(get(e.d, "width"), "1px");
}

TEST(CssomFragmentBoxes, WhatIsNoPlaceIsRefused) {
  Page p(".a::nth-fragment(1) b { color: red }");
  GMARK_CSS_Computed_Style * out = nullptr;
  GMARK_CSS_Fragment_Place place = {nullptr, 1};
  EXPECT_EQ(gmark_cssom_document_computed_style_in_fragments(p.m.d(), p.m.handle("#b"), nullptr, 0, &place, 1, nullptr, nullptr, &out), GMARK_CSS_E_INVALID);
  place.element = static_cast<GMARK_CSS_Element_Handle>(const_cast<void *>(p.m.handle("#t")));
  place.index = 0;
  EXPECT_EQ(gmark_cssom_document_computed_style_in_fragments(p.m.d(), p.m.handle("#b"), nullptr, 0, &place, 1, nullptr, nullptr, &out), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_computed_style_in_fragments(p.m.d(), p.m.handle("#b"), nullptr, 0, nullptr, 1, nullptr, nullptr, &out), GMARK_CSS_E_INVALID);
  EXPECT_EQ(out, nullptr);
  EXPECT_EQ(p.in({{"#t", 1}}, "#b", "color"), "rgb(255, 0, 0)") << "and the next call is right";
}

/* Which boxes the rules with the pseudo-element before their subject tell from one another: 1, 4, 7, ... and 2 here, 0 being no box. */
TEST(CssomFragmentBoxes, TheIndexSaysWhichBoxesTheRulesForTheirContentsTellApart) {
  const auto alike = [](const char * css, uint64_t one, uint64_t other) {
    Page p(css);
    const GMARK_CSS_Rule_Index * index = nullptr;
    EXPECT_EQ(gmark_cssom_document_index(p.m.d(), &index), GMARK_CSS_OK);
    const bool is = gmark_css_rule_index_fragments_alike(index, one, other);
    EXPECT_EQ(is, gmark_css_rule_index_fragments_alike(index, other, one));
    return is;
  };
  const char * const css = ".a::nth-fragment(3n+1) b { color: red } @media all { #o { .a::nth-fragment(2) > b { color: blue } } }";
  EXPECT_TRUE(alike(css, 1, 4));
  EXPECT_TRUE(alike(css, 3, 5));
  EXPECT_TRUE(alike(css, 3, 0));
  EXPECT_FALSE(alike(css, 1, 0));
  EXPECT_FALSE(alike(css, 1, 2)) << "a rule for each, and not the same one";
  EXPECT_FALSE(alike(css, 2, 0));
  EXPECT_FALSE(alike(css, 1, 3));
  /* A rule of the box itself is not of what is in it. */
  EXPECT_TRUE(alike(".a::nth-fragment(1) { color: red } b { color: red }", 1, 0));
  /* The state of one box is not that of another. */
  EXPECT_FALSE(alike(".a::nth-fragment(n):hover b { color: red }", 1, 2));
  EXPECT_TRUE(alike(".a::nth-fragment(n):hover b { color: red }", 2, 2));
  EXPECT_TRUE(alike(".a::nth-fragment(2):hover b { color: red }", 1, 3));
  EXPECT_FALSE(alike(".a::nth-fragment(n) b { color: red }", 1, 0));
  EXPECT_TRUE(alike(".a::nth-fragment(n) b { color: red }", 1, 9));
  EXPECT_TRUE(gmark_css_rule_index_fragments_alike(nullptr, 1, 2));
}

}  // namespace
