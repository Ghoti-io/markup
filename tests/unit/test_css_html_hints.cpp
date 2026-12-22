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
 * The presentational hints of the HTML Standard's Rendering section (css_html_hints.h): the attribute parsing rules (the vectors are worked from the Standard's steps), where the
 * hints are in the cascade, the opt-in on a CSSOM document and what changes it, and each kind of hint through `getComputedStyle()`. tests/unit/test_css_html_hints_inventory.cpp
 * runs the probe of every row of the inventory.
 */

#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../css_synth_tree.h"
#include "../cssom_computed_test_support.h"
#include "../tree_test_support.h"

using namespace cc;

namespace {

std::string color(const std::string & text) {
  uint8_t rgb[3] = {1, 2, 3};
  if (!gmark_css_html_parse_legacy_color(text.data(), text.size(), rgb)) {
    return "failure";
  }
  char out[8];
  std::snprintf(out, sizeof out, "#%02x%02x%02x", rgb[0], rgb[1], rgb[2]);
  return out;
}

std::string dim(const std::string & text, bool nonzero = false) {
  double v = 0;
  bool pct = false;
  if (!gmark_css_html_parse_dimension(text.data(), text.size(), nonzero, &v, &pct)) {
    return "failure";
  }
  char out[64];
  std::snprintf(out, sizeof out, "%g%s", v, pct ? "%" : "px");
  return out;
}

std::string integer(const std::string & text) {
  int32_t v = 0;
  return gmark_css_html_parse_integer(text.data(), text.size(), &v) ? std::to_string(v) : "error";
}

std::string non_negative(const std::string & text) {
  int32_t v = 0;
  return gmark_css_html_parse_non_negative_integer(text.data(), text.size(), &v) ? std::to_string(v) : "error";
}

int font_size(const std::string & text) {
  int v = 0;
  return gmark_css_html_parse_legacy_font_size(text.data(), text.size(), &v) ? v : 0;
}

/// A page and a document over it with the hints registered (and, when asked, the user-agent sheet under them).
struct Hinted : Cs {
  explicit Hinted(const std::string & body, bool ua = false, const GMARK_CSS_HTML_Hint_Options * options = nullptr, const char * doctype = "<!DOCTYPE html>")
      : Cs(std::string(doctype) + body) {
    if (ua) {
      EXPECT_EQ(gmark_cssom_document_register_html_ua_sheet(d(), GMARK_CSS_HTML_UA_STANDARD, nullptr, nullptr), GMARK_CSS_OK);
    }
    EXPECT_EQ(gmark_cssom_document_register_html_presentational_hints(d(), options, nullptr), GMARK_CSS_OK);
  }
  void set(const char * selector, const char * name, const std::string & text) {
    EXPECT_EQ(gmark_tree_element_set_attribute(el(selector), nullptr, nullptr, name, text.data(), text.size()), GMARK_TREE_OK);
  }
};

/// A sheet of the user origin.
void user_sheet(const Cs & m, const std::string & css) {
  GMARK_CSS_Sheet * sheet = nullptr;
  GMARK_CSS_Tree * tree = nullptr;
  ASSERT_EQ(gmark_css_parse_stylesheet(css.data(), css.size(), nullptr, &tree, nullptr), GMARK_CSS_OK);
  const GMARK_CSS_Status st = gmark_css_sheet_compile(tree, R(), nullptr, &sheet, nullptr);
  gmark_css_tree_free(tree);
  ASSERT_EQ(st, GMARK_CSS_OK);
  EXPECT_EQ(gmark_cssom_document_register_sheet(m.d(), GMARK_CSS_ORIGIN_USER, sheet, nullptr), GMARK_CSS_OK);
  gmark_css_sheet_free(sheet);
}

/* ---- the microsyntaxes ---- */

TEST(HtmlHintParsers, Integers) {
  EXPECT_EQ(integer("12"), "12");
  EXPECT_EQ(integer(" \t\n\f\r12abc"), "12");
  EXPECT_EQ(integer("+7"), "7");
  EXPECT_EQ(integer("-7.9"), "-7");
  EXPECT_EQ(integer("-0"), "0");
  EXPECT_EQ(integer(""), "error");
  EXPECT_EQ(integer("   "), "error");
  EXPECT_EQ(integer("+"), "error");
  EXPECT_EQ(integer("-x"), "error");
  EXPECT_EQ(integer("\v1"), "error");
  EXPECT_EQ(integer(".5"), "error");
  EXPECT_EQ(integer("99999999999999999999"), "2147483647");
  EXPECT_EQ(integer("-99999999999999999999"), "-2147483648");
  EXPECT_EQ(non_negative("-0"), "0");
  EXPECT_EQ(non_negative("-1"), "error");
  EXPECT_EQ(non_negative("1%"), "1");
}

TEST(HtmlHintParsers, Dimensions) {
  EXPECT_EQ(dim("100"), "100px");
  EXPECT_EQ(dim("  100px"), "100px");
  EXPECT_EQ(dim("50%"), "50%");
  EXPECT_EQ(dim("1.5"), "1.5px");
  EXPECT_EQ(dim("1.5%x"), "1.5%");
  EXPECT_EQ(dim("1."), "1px");
  EXPECT_EQ(dim("1.%"), "1%");
  EXPECT_EQ(dim("1.x%"), "1px");
  EXPECT_EQ(dim("1 %"), "1px");
  EXPECT_EQ(dim("0"), "0px");
  EXPECT_EQ(dim("0", true), "failure");
  EXPECT_EQ(dim("0.0%", true), "failure");
  EXPECT_EQ(dim("0.5", true), "0.5px");
  EXPECT_EQ(dim("+1"), "failure");
  EXPECT_EQ(dim("-1"), "failure");
  EXPECT_EQ(dim(".5"), "failure");
  EXPECT_EQ(dim(""), "failure");
  EXPECT_EQ(dim("abc"), "failure");
}

TEST(HtmlHintParsers, LegacyColors) {
  EXPECT_EQ(color(""), "failure");
  EXPECT_EQ(color("transparent"), "failure");
  EXPECT_EQ(color(" TransParent "), "failure");
  EXPECT_EQ(color("red"), "#ff0000");
  EXPECT_EQ(color(" ReD\n"), "#ff0000");
  EXPECT_EQ(color("#abc"), "#aabbcc");
  EXPECT_EQ(color("#123456"), "#123456");
  EXPECT_EQ(color("123456"), "#123456");
  /* only the 4 code point form is the short notation: "abc" is three one-digit components */
  EXPECT_EQ(color("abc"), "#0a0b0c");
  EXPECT_EQ(color("chucknorris"), "#c00000");
  EXPECT_EQ(color("crimsonish"), "#c00000"); /* c0 0000 00?? */
  EXPECT_EQ(color("   "), "#000000");
  EXPECT_EQ(color("#"), "#000000");
  EXPECT_EQ(color("ffffff00"), "#ffff00"); /* "fff" "fff" "000" after padding: see the steps */
  EXPECT_EQ(color("currentcolor"), "#c0e000"); /* "c000" "e00c" "0000": the first two of each */
  /* a code point above U+FFFF is two zeros, any other that is no hex digit is one */
  EXPECT_EQ(color("\xF0\x9F\x98\x80"
                  "ff"),
      color("00ff"));
  EXPECT_EQ(color("\xC3\xA9"
                  "ff"),
      color("0ff"));
  /* each component longer than eight keeps its last eight, then leading zeros go while all three have one */
  EXPECT_EQ(color("000000000100000000020000000003"), "#010203");
  EXPECT_EQ(color(std::string(200, 'f')), "#ffffff");
}

TEST(HtmlHintParsers, LegacyFontSizes) {
  EXPECT_EQ(font_size("1"), 1);
  EXPECT_EQ(font_size("7"), 7);
  EXPECT_EQ(font_size("9"), 7);
  EXPECT_EQ(font_size("0"), 1);
  EXPECT_EQ(font_size("+1"), 4);
  EXPECT_EQ(font_size("+99"), 7);
  EXPECT_EQ(font_size("-1"), 2);
  EXPECT_EQ(font_size("-99"), 1);
  EXPECT_EQ(font_size("  3em"), 3);
  EXPECT_EQ(font_size(""), 0);
  EXPECT_EQ(font_size("+"), 0);
  EXPECT_EQ(font_size("big"), 0);
  EXPECT_EQ(font_size("99999999999999999999"), 7);
}

/* ---- the opt-in and the cascade ---- */

TEST(HtmlHints, NothingWithoutTheOptIn) {
  Cs m("<!DOCTYPE html><body id=b bgcolor=red text=blue marginwidth=3><table id=t width=300 border=2 cellpadding=5><tbody><tr><td id=c nowrap>x</td></tr></tbody></table>"
       "<font id=f size=7 color=red>x</font><img id=i width=10 height=20 align=left><pre id=p wrap>x</pre>");
  EXPECT_EQ(m.value("#b", "background-color"), "rgba(0, 0, 0, 0)");
  EXPECT_EQ(m.value("#b", "margin-left"), "0px");
  EXPECT_EQ(m.value("#t", "width"), "auto");
  EXPECT_EQ(m.value("#t", "border-top-width"), "0px");
  EXPECT_EQ(m.value("#c", "padding-top"), "0px");
  EXPECT_EQ(m.value("#c", "white-space"), "normal");
  EXPECT_EQ(m.value("#f", "font-size"), "16px");
  EXPECT_EQ(m.value("#i", "float"), "none");
  EXPECT_EQ(m.value("#i", "width"), "auto");
  EXPECT_EQ(m.value("#p", "white-space"), "normal");
}

TEST(HtmlHints, RegisterAndUnregister) {
  Cs m("<!DOCTYPE html><table id=t width=300></table><pre id=p wrap>x</pre>");
  EXPECT_EQ(gmark_cssom_document_unregister_html_presentational_hints(m.d(), nullptr), GMARK_CSS_E_NOT_FOUND);
  EXPECT_EQ(m.value("#t", "width"), "auto");
  ASSERT_EQ(gmark_cssom_document_register_html_presentational_hints(m.d(), nullptr, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(gmark_cssom_document_register_html_presentational_hints(m.d(), nullptr, nullptr), GMARK_CSS_E_INVALID_STATE);
  EXPECT_EQ(m.value("#t", "width"), "300px");        /* a hint of the prose */
  EXPECT_EQ(m.value("#p", "white-space"), "pre-wrap"); /* a hint written as CSS */
  ASSERT_EQ(gmark_cssom_document_unregister_html_presentational_hints(m.d(), nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#t", "width"), "auto");
  EXPECT_EQ(m.value("#p", "white-space"), "normal");
  ASSERT_EQ(gmark_cssom_document_register_html_presentational_hints(m.d(), nullptr, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#t", "width"), "300px");
}

TEST(HtmlHints, Arguments) {
  EXPECT_EQ(gmark_cssom_document_register_html_presentational_hints(nullptr, nullptr, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_unregister_html_presentational_hints(nullptr, nullptr), GMARK_CSS_E_INVALID);
  Cs m("<!DOCTYPE html>");
  GMARK_CSS_HTML_Hint_Options o{};
  EXPECT_EQ(gmark_cssom_document_register_html_presentational_hints(m.d(), &o, nullptr), GMARK_CSS_E_INVALID);
  o.size = sizeof o;
  o.frame_marginwidth_length = 3;
  EXPECT_EQ(gmark_cssom_document_register_html_presentational_hints(m.d(), &o, nullptr), GMARK_CSS_E_INVALID);
  GMARK_CSS_HTML_Alignment al;
  EXPECT_EQ(gmark_css_html_alignment(nullptr, m.handle("body"), &al), GMARK_CSS_E_INVALID);
  GMARK_CSS_Rule_Index_Result res;
  EXPECT_EQ(gmark_css_rule_index_add_html_presentational_hints(nullptr, nullptr, &res), GMARK_CSS_E_INVALID);
}

TEST(HtmlHints, PlaceInTheCascade) {
  Hinted m("<style>*{width:auto} #weak{height:7px} #imp{width:5px!important} #rv{width:revert} #rl{width:revert-layer} @layer a{#lay{width:9px}} #un{width:unset}"
           "#ua{margin-left:revert}</style>"
           "<table id=beaten width=300></table><table id=kept height=30></table><table id=weak height=30></table><table id=imp width=300></table>"
           "<table id=rv width=300></table><table id=rl width=300></table><table id=lay width=300></table><table id=un width=300></table><img id=att width=40 style='width:3px'>");
  /* any author declaration, however weak, beats a hint */
  EXPECT_EQ(m.value("#beaten", "width"), "auto");
  EXPECT_EQ(m.value("#kept", "height"), "30px");
  EXPECT_EQ(m.value("#weak", "height"), "7px");
  EXPECT_EQ(m.value("#imp", "width"), "5px");
  EXPECT_EQ(m.value("#lay", "width"), "auto"); /* the unlayered `*` rule is above the layer, and both above the hint */
  /* revert takes the hints out with the author origin; revert-layer rolls back to them */
  EXPECT_EQ(m.value("#rv", "width"), "auto");
  EXPECT_EQ(m.value("#rl", "width"), "300px"); /* revert-layer rolls back the unlayered author declarations, `*` with it, to the hint */
  EXPECT_EQ(m.value("#un", "width"), "auto");
  EXPECT_EQ(m.value("#att", "width"), "3px");
}

TEST(HtmlHints, TheRulesWrittenAsCssAreHintsToo) {
  /* a selector of no specificity beats the hint's own `pre[wrap]` and `table[align=left i]` */
  Hinted m("<style>*{white-space-collapse:collapse;float:none}</style><pre id=p wrap>x</pre><table id=t align=left></table>");
  EXPECT_EQ(m.value("#p", "white-space-collapse"), "collapse");
  EXPECT_EQ(m.value("#t", "float"), "none");
}

TEST(HtmlHints, RevertAndRevertLayerWithNoOtherAuthorRule) {
  Hinted m("<style>#rv{width:revert} #rl{width:revert-layer}</style><table id=rv width=300></table><table id=rl width=300></table>");
  EXPECT_EQ(m.value("#rv", "width"), "auto");
  EXPECT_EQ(m.value("#rl", "width"), "300px");
}

TEST(HtmlHints, AboveTheUserAndUserAgentOrigins) {
  Hinted m("<pre id=p wrap>x</pre><table id=t width=300></table><center id=c>x</center>", true);
  user_sheet(m, "table{width:1px} center{text-align:right} #t{height:2px}");
  EXPECT_EQ(m.value("#p", "white-space"), "pre-wrap"); /* the user-agent sheet says `pre` */
  EXPECT_EQ(m.value("#t", "width"), "300px");          /* the user's loses */
  EXPECT_EQ(m.value("#t", "height"), "2px");           /* where no hint is, the user's is the value */
  EXPECT_EQ(m.value("#c", "text-align"), "center");
  Hinted n("<table id=t width=300></table>");
  user_sheet(n, "table{width:1px!important}");
  EXPECT_EQ(n.value("#t", "width"), "1px");
}

TEST(HtmlHints, OnlyHtmlElements) {
  Hinted m("<svg width=10><table id=inside width=300></table></svg><math><mi id=mi bgcolor=red></mi></math><div id=d></div>");
  EXPECT_EQ(m.value("#mi", "background-color"), "rgba(0, 0, 0, 0)");
  EXPECT_EQ(m.value("svg", "width"), "10px"); /* SVG's own presentation attribute, not a hint of HTML */
}

TEST(HtmlHints, AttributeChangesAreSeen) {
  Hinted m("<body id=b link=red><table id=t width=100 border=1 cellpadding=2><tbody><tr><td id=c>x</td></tr></tbody></table><a id=a href=x>a</a>", true);
  EXPECT_EQ(m.value("#t", "width"), "100px");
  EXPECT_EQ(m.value("#c", "padding-left"), "2px");
  EXPECT_EQ(m.value("#c", "border-left-style"), "inset");
  EXPECT_EQ(m.value("#a", "color"), "rgb(255, 0, 0)");
  m.set("#t", "width", "200");
  m.set("#t", "cellpadding", "6");
  m.set("#t", "border", "0");
  m.set("#b", "link", "#00ff00");
  EXPECT_EQ(m.value("#t", "width"), "200px");
  EXPECT_EQ(m.value("#c", "padding-left"), "6px");
  EXPECT_EQ(m.value("#c", "border-left-style"), "none");
  EXPECT_EQ(m.value("#a", "color"), "rgb(0, 255, 0)");
  EXPECT_TRUE(gmark_tree_element_remove_attribute(m.el("#t"), nullptr, "width"));
  EXPECT_TRUE(gmark_tree_element_remove_attribute(m.el("#b"), nullptr, "link"));
  EXPECT_EQ(m.value("#t", "width"), "auto");
  EXPECT_EQ(m.value("#a", "color"), "linktext");
}

TEST(HtmlHints, LinkColorsOfTheDocument) {
  Hinted m("<style>#q{color:LinkText;background-color:color-mix(in srgb, VisitedText, VisitedText);border-top-color:activetext}</style>"
           "<body link=#010203 vlink=#040506 alink=#070809><div id=q>x</div>");
  EXPECT_EQ(m.value("#q", "color"), "rgb(1, 2, 3)");
  EXPECT_EQ(m.value("#q", "background-color"), "color(srgb 0.0156863 0.0196078 0.0235294)");
  EXPECT_EQ(m.value("#q", "border-top-color"), "rgb(7, 8, 9)");
  ASSERT_EQ(gmark_cssom_document_unregister_html_presentational_hints(m.d(), nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#q", "color"), "linktext");
}

/// The computed value of a property in a style made with the caller's own rule index (no CSSOM document).
std::string of_style(const GMARK_CSS_Computed_Style * style, const char * property) {
  const GMARK_CSS_Property_Id id = gmark_css_registry_find_property(R(), property, std::strlen(property));
  std::string out;
  GMARK_Tree_Sink sink;
  sink.user = &out;
  sink.write = [](void * u, const char * bytes, size_t n) -> GMARK_Tree_Status {
    static_cast<std::string *>(u)->append(bytes, n);
    return GMARK_TREE_OK;
  };
  if (gmark_css_computed_serialize(style, id, nullptr, &sink) != GMARK_CSS_OK) {
    return "<none>";
  }
  return out;
}

// A rule index of the caller's own: the user-agent sheet, the hint rules and the hints of the prose, for an element in a shadow tree, which the document's user-agent, user and hint rules
// reach and the document's author rules do not.
TEST(HtmlHints, ShadowTreesHaveTheUserAgentRulesAndTheHints) {
  synth::Tree t;
  const int host = t.add(0, "div", "host");
  const int root = t.attach_shadow(host);
  const int pre = t.add_in_shadow(root, "pre", "p");
  const int div = t.add_in_shadow(root, "div", "d");
  const int table = t.add_in_shadow(root, "table", "t");
  for (synth::El & e : t.e) {
    e.ns = "http://www.w3.org/1999/xhtml";
  }
  t.e[pre].attrs["wrap"] = "x";
  t.e[table].attrs["width"] = "30";
  GMARK_CSS_Rule_Index * index = nullptr;
  GMARK_CSS_Conditions * conditions = nullptr;
  ASSERT_EQ(gmark_css_conditions_new(R(), nullptr, &conditions), GMARK_CSS_OK);
  GMARK_CSS_Rule_Index_Options io = gmark_css_rule_index_options_default();
  io.conditions = conditions; /* the user-agent sheet has `@media (scripting)` */
  ASSERT_EQ(gmark_css_rule_index_new(R(), &io, &index), GMARK_CSS_OK);
  gmark_css_conditions_free(conditions);
  GMARK_CSS_Sheet * ua = nullptr;
  ASSERT_EQ(gmark_css_html_ua_sheet_new(R(), GMARK_CSS_HTML_UA_STANDARD, nullptr, &ua, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Sheet_Registration reg{};
  reg.origin = GMARK_CSS_ORIGIN_USER_AGENT;
  ASSERT_EQ(gmark_css_rule_index_add_sheet(index, ua, &reg, nullptr), GMARK_CSS_OK);
  gmark_css_sheet_free(ua);
  GMARK_CSS_Tree * tree = nullptr;
  const std::string author = "div{display:flex}table{width:99px!important}";
  ASSERT_EQ(gmark_css_parse_stylesheet(author.data(), author.size(), nullptr, &tree, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Sheet * sheet = nullptr;
  ASSERT_EQ(gmark_css_sheet_compile(tree, R(), nullptr, &sheet, nullptr), GMARK_CSS_OK);
  gmark_css_tree_free(tree);
  reg.origin = GMARK_CSS_ORIGIN_AUTHOR;
  ASSERT_EQ(gmark_css_rule_index_add_sheet(index, sheet, &reg, nullptr), GMARK_CSS_OK);
  gmark_css_sheet_free(sheet);
  ASSERT_EQ(gmark_css_rule_index_add_html_presentational_hints(index, nullptr, nullptr), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_rule_index_freeze(index, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Selector_Match_Context * match = nullptr;
  ASSERT_EQ(gmark_css_selector_match_context_new(&t.table, nullptr, &match), GMARK_CSS_OK);
  GMARK_CSS_Compute_Options co = gmark_css_compute_options_default();
  co.elements = &t.table;
  GMARK_CSS_Compute_Context * cc = nullptr;
  ASSERT_EQ(gmark_css_compute_context_new(R(), nullptr, &co, &cc, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Style_Options so = gmark_css_style_options_default();
  so.sources |= GMARK_CSS_STYLE_HTML_PRESENTATIONAL_HINTS;
  so.rules = index;
  so.match = match;
  struct Want {
    int element;
    const char * property;
    const char * value;
  };
  for (const Want & w : {Want{pre, "white-space-collapse", "preserve"}, Want{pre, "text-wrap-mode", "wrap"}, Want{pre, "display", "block"}, Want{div, "display", "block"}, Want{table, "width", "30px"}, Want{table, "display", "table"},
           Want{host, "display", "flex"}}) {
    GMARK_CSS_Computed_Style * above = nullptr;
    GMARK_CSS_Computed_Style * style = nullptr;
    GMARK_CSS_Compute_Result cr{};
    /* with a parent style, or the display of a root element would be blockified */
    ASSERT_EQ(gmark_css_style_compute(cc, synth::Tree::H(host), nullptr, nullptr, 0, &so, &above, &cr), GMARK_CSS_OK) << cr.name;
    ASSERT_EQ(gmark_css_style_compute(cc, synth::Tree::H(w.element), above, nullptr, 0, &so, &style, &cr), GMARK_CSS_OK) << cr.name;
    gmark_css_computed_free(above);
    EXPECT_EQ(of_style(style, w.property), w.value) << w.element << " " << w.property;
    gmark_css_computed_free(style);
  }
  gmark_css_compute_context_free(cc);
  gmark_css_selector_match_context_free(match);
  gmark_css_rule_index_free(index);
}

// Every allocation of a style computed with hints, failed in turn: the call says so, nothing leaks, and the next call is whole.
TEST(HtmlHints, EveryAllocationOfAStyleWithHintsCanFail) {
  synth::Tree t;
  const int body = t.add(0, "body");
  const int table = t.add(body, "table");
  const int row = t.add(table, "tr");
  const int cell = t.add(row, "td");
  const int img = t.add(body, "img");
  const int font = t.add(body, "font");
  const int list = t.add(body, "ol");
  const int hr = t.add(body, "hr");
  for (synth::El & e : t.e) {
    e.ns = "http://www.w3.org/1999/xhtml";
  }
  t.e[body].attrs = {{"marginwidth", "2"}, {"background", "a.png"}, {"bgcolor", "red"}, {"text", "blue"}, {"link", "red"}};
  t.e[table].attrs = {{"border", "2"}, {"cellpadding", "3"}, {"cellspacing", "4"}, {"width", "50%"}, {"bordercolor", "green"}, {"rules", "all"}};
  t.e[cell].attrs = {{"align", "center"}, {"width", "10"}, {"nowrap", "x"}};
  t.e[img].attrs = {{"width", "10"}, {"height", "20"}, {"hspace", "2"}, {"border", "1"}, {"align", "left"}};
  t.e[font].attrs = {{"face", "monospace"}, {"size", "5"}, {"color", "abc"}};
  t.e[list].attrs = {{"start", "3"}, {"reversed", "x"}};
  t.e[hr].attrs = {{"size", "5"}, {"noshade", "x"}, {"width", "10"}};
  FaultAllocator fa;
  GMARK_CSS_Rule_Index * index = nullptr;
  ASSERT_EQ(gmark_css_rule_index_new(R(), nullptr, &index), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_rule_index_add_html_presentational_hints(index, nullptr, nullptr), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_rule_index_freeze(index, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Selector_Match_Options mo = gmark_css_selector_match_options_default();
  mo.allocator = &fa.alloc;
  GMARK_CSS_Compute_Options co = gmark_css_compute_options_default();
  co.elements = &t.table;
  co.allocator = &fa.alloc;
  GMARK_CSS_Compute_Context * cc = nullptr;
  ASSERT_EQ(gmark_css_compute_context_new(R(), nullptr, &co, &cc, nullptr), GMARK_CSS_OK);
  for (int element : {body, table, cell, img, font, list, hr}) {
    size_t failures = 0;
    for (size_t n = 1; n < 100000; n++) {
      GMARK_CSS_Selector_Match_Context * match = nullptr;
      ASSERT_EQ(gmark_css_selector_match_context_new(&t.table, &mo, &match), GMARK_CSS_OK);
      GMARK_CSS_Style_Options so = gmark_css_style_options_default();
      so.sources |= GMARK_CSS_STYLE_HTML_PRESENTATIONAL_HINTS;
      so.rules = index;
      so.match = match;
      GMARK_CSS_Computed_Style * style = nullptr;
      const size_t before = fa.live.size();
      fa.arm(n);
      const GMARK_CSS_Status st = gmark_css_style_compute(cc, synth::Tree::H(element), nullptr, nullptr, 0, &so, &style, nullptr);
      const bool failed = fa.failed;
      fa.disarm();
      if (st == GMARK_CSS_OK) {
        gmark_css_computed_free(style);
      }
      else {
        EXPECT_EQ(st, GMARK_CSS_E_OOM) << element << " allocation " << n;
        EXPECT_EQ(style, nullptr);
        failures++;
      }
      gmark_css_selector_match_context_free(match);
      EXPECT_LE(fa.live.size(), before) << element << " allocation " << n;
      if (!failed) {
        break;
      }
    }
    EXPECT_GT(failures, 3u) << element;
  }
  gmark_css_compute_context_free(cc);
  gmark_css_rule_index_free(index);
  EXPECT_EQ(fa.live.size(), 0u);
  EXPECT_EQ(fa.bad_frees, 0u);
}

TEST(HtmlHints, BodyMarginSources) {
  Hinted a("<body marginheight=1 topmargin=2 marginwidth=x leftmargin=4>");
  EXPECT_EQ(a.value("body", "margin-top"), "1px");
  EXPECT_EQ(a.value("body", "margin-bottom"), "1px");
  EXPECT_EQ(a.value("body", "margin-left"), "8px"); /* the first attribute that exists, and it does not parse */
  Hinted b("<body topmargin=2 leftmargin=4>");
  EXPECT_EQ(b.value("body", "margin-top"), "2px");
  EXPECT_EQ(b.value("body", "margin-right"), "4px");
  Hinted c("<body>");
  EXPECT_EQ(c.value("body", "margin-top"), "8px");
  GMARK_CSS_HTML_Hint_Options o{};
  o.size = sizeof o;
  o.frame_marginwidth = "11";
  o.frame_marginwidth_length = 2;
  o.frame_marginheight = "12";
  o.frame_marginheight_length = 2;
  Hinted d("<body leftmargin=4>", false, &o);
  EXPECT_EQ(d.value("body", "margin-left"), "4px");
  EXPECT_EQ(d.value("body", "margin-top"), "12px");
  Hinted e("<body>", false, &o);
  EXPECT_EQ(e.value("body", "margin-left"), "11px");
}

TEST(HtmlHints, DimensionAttributeSource) {
  struct Source {
    GMARK_CSS_Element_Handle other = nullptr;
    static GMARK_CSS_Element_Handle of(void * user, GMARK_CSS_Element_Handle) {
      return static_cast<Source *>(user)->other;
    }
  } source;
  GMARK_CSS_HTML_Hint_Options o{};
  o.size = sizeof o;
  o.dimension_source = &Source::of;
  o.user = &source;
  Hinted m("<picture><source id=s width=30 height=40><img id=i width=1 height=2></picture>", false, &o);
  EXPECT_EQ(m.value("#i", "width"), "1px");
  source.other = m.handle("#s");
  m.set("#i", "alt", "x");
  EXPECT_EQ(m.value("#i", "width"), "30px");
  EXPECT_EQ(m.value("#i", "height"), "40px");
  EXPECT_EQ(m.value("#i", "aspect-ratio"), "auto 30 / 40");
}

TEST(HtmlHints, TableCellsOfNestedTables) {
  Hinted m("<table cellpadding=3 border=1><tr><td id=outer><table cellpadding=7><tr><td id=inner>x</td></tr></table></td></tr></table>", true);
  EXPECT_EQ(m.value("#outer", "padding-top"), "3px");
  EXPECT_EQ(m.value("#inner", "padding-top"), "7px");
  EXPECT_EQ(m.value("#outer", "border-top-width"), "1px");
  /* the inner table has no border: the outer table's rule does not reach through it */
  EXPECT_EQ(m.value("#inner", "border-top-width"), "0px");
}

/* What both browsers do with the attributes of tables and the Standard does not say, or says otherwise. */
TEST(HtmlHints, TablesAsBothBrowsersHaveThem) {
  const struct {
    const char *table, *colgroup, *col;
    const char *what, *property, *expected;
  } rows[] = {
      {"", "width=50", "", "#g", "width", "50px"}, {"", "width=0", "", "#g", "width", "0px"}, {"", "width=25%", "", "#g", "width", "25%"}, {"", "width=x", "", "#g", "width", "auto"},
      {"", "width=50", "", "#k", "width", "auto"}, {"", "", "width=0", "#k", "width", "0px"},
      {"", "align=center", "", "#g", "text-align", "center"}, {"", "align=right", "", "#k", "text-align", "right"}, {"", "", "align=ABSMIDDLE", "#k", "text-align", "center"}, {"", "", "align=char", "#k", "text-align", "start"},
      {"", "", "align=right", "#c", "text-align", "start"},
      {"", "valign=TOP", "", "#g", "vertical-align", "top"}, {"", "valign=top", "", "#k", "vertical-align", "baseline"}, {"", "", "valign=middle", "#k", "vertical-align", "middle"},
      {"", "", "valign=bottom", "#k", "vertical-align", "bottom"}, {"", "", "valign=center", "#k", "vertical-align", "baseline"}, {"valign=top", "", "", "#t", "vertical-align", "baseline"},
      {"frame=box", "", "", "#t", "border-top-width", "1px"}, {"frame=ABOVE", "", "", "#t", "border-top-width", "1px"}, {"frame=above", "", "", "#t", "border-left-width", "0px"},
      {"frame=box border=4", "", "", "#t", "border-top-width", "4px"}, {"frame=box border=0", "", "", "#t", "border-top-width", "0px"}, {"frame=boxes border=2", "", "", "#t", "border-top-width", "2px"},
      {"border=2 bordercolor=red", "", "", "#c", "border-top-color", "rgb(255, 0, 0)"}, {"border=x bordercolor=red", "", "", "#c", "border-top-color", "rgb(255, 0, 0)"},
      {"rules=all bordercolor=red", "", "", "#c", "border-left-color", "rgb(255, 0, 0)"}, {"rules=ROWS bordercolor=red", "", "", "#c", "border-left-color", "rgb(255, 0, 0)"},
      {"rules=cols border=0 bordercolor=red", "", "", "#c", "border-left-color", "rgb(255, 0, 0)"},
      {"border=0 bordercolor=red", "", "", "#c", "border-top-color", "rgb(0, 128, 0)"}, {"bordercolor=red", "", "", "#c", "border-top-color", "rgb(0, 128, 0)"},
      {"border=2 rules=none bordercolor=red", "", "", "#c", "border-top-color", "rgb(0, 128, 0)"}, {"rules=groups bordercolor=red", "", "", "#c", "border-top-color", "rgb(0, 128, 0)"},
      {"border=2 bordercolor=transparent", "", "", "#c", "border-top-color", "rgb(0, 128, 0)"},
      {"rules=all", "", "", "#c", "border-top-color", "rgb(0, 128, 0)"}, {"frame=box", "", "", "#t", "border-top-color", "rgb(0, 128, 0)"},   // the text's color, and not black
  };
  for (const auto & r : rows) {
    Hinted m(std::string("<div style='color:green;display:none'><table id=t ") + r.table + "><colgroup id=g " + r.colgroup + "><col id=k " + r.col + "></colgroup><tr><td id=c>x</td></tr></table></div>", true);
    EXPECT_EQ(m.value(r.what, r.property), r.expected) << r.what << ' ' << r.property << " of <table " << r.table << "><colgroup " << r.colgroup << "><col " << r.col << ">";
  }
  /* an inner table's cells do not have the outer one's color */
  Hinted m("<table border=1 bordercolor=red><tr><td id=outer><table border=1 style='color:green'><tr><td id=inner>x</td></tr></table></td></tr></table>", true);
  EXPECT_EQ(m.value("#outer", "border-top-color"), "rgb(255, 0, 0)");
  EXPECT_EQ(m.value("#inner", "border-top-color"), "rgb(0, 128, 0)");
}

TEST(HtmlHints, QuirksNowrapWithAWidth) {
  const char * body = "<table><tr><td id=a nowrap width=100>x</td><td id=b nowrap width=50%>x</td><td id=c nowrap width=0>x</td><td id=d nowrap>x</td></tr></table>";
  Hinted quirks(body, false, nullptr, "");
  EXPECT_EQ(quirks.value("#a", "white-space"), "normal");
  EXPECT_EQ(quirks.value("#b", "white-space"), "nowrap");
  EXPECT_EQ(quirks.value("#c", "white-space"), "nowrap");
  EXPECT_EQ(quirks.value("#d", "white-space"), "nowrap");
  Hinted standard(body);
  EXPECT_EQ(standard.value("#a", "white-space"), "nowrap");
}

TEST(HtmlHints, ValuesThatAreNoValueAreDropped) {
  /* the user's family shows through where the attribute is no value: a keyword or a substitution that was taken would give another */
  Hinted m("<style>:root{--x:fantasy}</style><font id=a face=inherit>x</font><font id=b face='var(--x)'>x</font><font id=c face='a;b'>x</font><font id=d face=''>x</font>"
           "<font id=e face='a !important'>x</font><font id=ok face='\"Foo Bar\", monospace'>x</font>");
  user_sheet(m, "font{font-family:cursive}");
  for (const char * id : {"#a", "#b", "#c", "#d", "#e"}) {
    EXPECT_EQ(m.value(id, "font-family"), "cursive") << id;
  }
  EXPECT_EQ(m.value("#ok", "font-family"), "Foo Bar, monospace");
}

TEST(HtmlHints, BackgroundUrls) {
  Hinted m("<body background=' a\"b\\c.png '><table id=t background=''></table><table id=u background='x&#10;y&#1;z&#1;'></table>");
  EXPECT_EQ(m.value("body", "background-image"), "url(\"a\\\"b\\\\c.png\")");
  EXPECT_EQ(m.value("#t", "background-image"), "none");
  EXPECT_EQ(m.value("#u", "background-image"), "url(\"xy\\1 z\")");
}

TEST(HtmlHints, AspectRatioNeedsTwoLengths) {
  Hinted m("<img id=a width=10% height=5><img id=b width=10 height=5%><img id=c width=10><canvas id=d width=10 height=x></canvas><img id=e width=0 height=0>");
  for (const char * id : {"#a", "#b", "#c", "#d"}) {
    EXPECT_EQ(m.value(id, "aspect-ratio"), "auto") << id;
  }
  EXPECT_EQ(m.value("#e", "aspect-ratio"), "auto 0 / 0");
}

TEST(HtmlHints, ZeroIsIgnoredWhereTheStandardSays) {
  Hinted m("<table id=t width=0 height=0><tbody><tr><td id=c width=0 height=0.0>x</td></tr></tbody></table><img id=i width=0>");
  EXPECT_EQ(m.value("#t", "width"), "auto");
  EXPECT_EQ(m.value("#t", "height"), "0px");
  EXPECT_EQ(m.value("#c", "width"), "auto");
  EXPECT_EQ(m.value("#c", "height"), "auto");
  EXPECT_EQ(m.value("#i", "width"), "0px");
}

TEST(HtmlHints, Alignment) {
  Cs m("<!DOCTYPE html><center id=c></center><div id=m align=MIDDLE></div><div id=j align=justify></div><div id=r align=right></div><div id=n align=nope></div>"
       "<table id=t align=left><tbody id=tb align=absmiddle><tr id=tr align=left><td id=td align=center></td></tr></tbody></table><img id=i align=middle><img id=l align=left>"
       "<p id=p align=justify></p><hr id=hr align=justify><svg><g id=g align=center></g></svg>");
  const GMARK_CSS_Element_Interface * iface = gmark_css_markup_interface(m.page->adapter);
  auto of = [&](const char * s) {
    GMARK_CSS_HTML_Alignment a;
    EXPECT_EQ(gmark_css_html_alignment(iface, m.handle(s), &a), GMARK_CSS_OK);
    return std::to_string(static_cast<int>(a.descendants)) + (a.middle_on_baseline ? " middle" : "") + (a.applicable_align ? " align" : "");
  };
  EXPECT_EQ(of("#c"), "2");
  EXPECT_EQ(of("#m"), "2 align");
  EXPECT_EQ(of("#j"), "1 align");
  EXPECT_EQ(of("#r"), "3 align");
  EXPECT_EQ(of("#n"), "0");
  EXPECT_EQ(of("#t"), "0 align");
  EXPECT_EQ(of("#tb"), "0 align");
  EXPECT_EQ(of("#tr"), "1 align");
  EXPECT_EQ(of("#td"), "2 align");
  EXPECT_EQ(of("#i"), "0 middle align");
  EXPECT_EQ(of("#l"), "0 align");
  EXPECT_EQ(of("#p"), "0 align");
  EXPECT_EQ(of("#hr"), "0");
  EXPECT_EQ(of("#g"), "0");
}

}  // namespace
