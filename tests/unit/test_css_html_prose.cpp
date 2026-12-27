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
 * The user-agent rules the Rendering section of the HTML Standard states in prose (css_html_ua.h): the centering of `th`, the margin collapsing quirks and the `unicode-bidi` of an `input` in
 * the Text state with `dir=auto`. The values of the first two are those Firefox 158 gives for the same documents, and those of `th` Chromium 156's too; Chromium leaves the computed margins of
 * the quirks alone and collapses them in its layout, and neither browser has the `input` rule, which is the Standard's.
 */

#include <cstring>
#include <string>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css/css_html_hints.h>

#include "../css_synth_tree.h"
#include "../cssom_computed_test_support.h"

using namespace cc;

namespace {

struct Page : Cs {
  GMARK_CSS_Sheet * standard = nullptr;
  GMARK_CSS_Sheet * quirks = nullptr;
  explicit Page(const std::string & html, bool with_standard = true, bool with_quirks = false) : Cs(html) {
    if (with_standard) {
      EXPECT_EQ(gmark_cssom_document_register_html_ua_sheet(d(), GMARK_CSS_HTML_UA_STANDARD, &standard, nullptr), GMARK_CSS_OK);
    }
    if (with_quirks) {
      EXPECT_EQ(gmark_cssom_document_register_html_ua_sheet(d(), GMARK_CSS_HTML_UA_QUIRKS, &quirks, nullptr), GMARK_CSS_OK);
    }
  }
  ~Page() {
    gmark_css_sheet_free(standard);
    gmark_css_sheet_free(quirks);
  }
  std::string margins(const char * selector) const {
    return value(selector, "margin-top") + " " + value(selector, "margin-bottom");
  }
};

const char * kHead =
    "<!DOCTYPE html><html><head><style>#e th{text-align:revert}#f th{text-align:unset}#i{text-align:right}#i th{text-align:revert}#k{text-align:match-parent}#m th{text-align:end}"
    "#n{text-align-last:right}</style></head><body>";
const char * kCells =
    "<table><tr><th id=a>x</th></tr></table><table style='text-align:right'><tr><th id=b>x</th></tr></table><table style='text-align:start'><tr><th id=c>x</th></tr></table>"
    "<div style='text-align:left'><table><tr><th id=d>x</th></tr></table></div><table id=e><tr><th id=e1>x</th></tr></table><table id=f><tr><th id=f1>x</th></tr></table>"
    "<table id=i><tr><th id=i1>x</th></tr></table><table><tr id=k><th id=k1>x</th></tr></table><table dir=rtl><tr><th id=r>x</th></tr></table><table id=m><tr><th id=m1>x</th></tr></table>"
    "<table id=n><tr><th id=n1>x</th><td id=n2>y</td></tr></table></body></html>";

TEST(CssHtmlProse, AThIsCentredWhenItsParentSaysNothingAboutTextAlign) {
  Page m(std::string(kHead) + kCells);
  EXPECT_EQ(m.value("#a", "text-align"), "center");
  EXPECT_EQ(m.value("#b", "text-align"), "right") << "inherited: no rule matches";
  EXPECT_EQ(m.value("#c", "text-align"), "center") << "the initial value, declared";
  EXPECT_EQ(m.value("#d", "text-align"), "left");
  EXPECT_EQ(m.value("#e1", "text-align"), "center") << "`revert` rolls back to the user-agent rule";
  EXPECT_EQ(m.value("#f1", "text-align"), "start") << "`unset` is what is inherited";
  EXPECT_EQ(m.value("#i1", "text-align"), "right");
  EXPECT_EQ(m.value("#k1", "text-align"), "left") << "`match-parent` computes to a side, which is not the initial value (Firefox; Chromium centres)";
  EXPECT_EQ(m.value("#r", "text-align"), "center");
  EXPECT_EQ(m.value("#m1", "text-align"), "end") << "an author rule beats it";
  EXPECT_EQ(m.value("#n1", "text-align-all"), "center") << "what the last line does is not what is asked of the parent";
  EXPECT_EQ(m.value("#n1", "text-align-last"), "auto") << "the declaration is of the shorthand";
  EXPECT_EQ(m.value("#n2", "text-align-last"), "right");
}

TEST(CssHtmlProse, WithoutTheStandardSheetNoThIsCentred) {
  Page m(std::string(kHead) + kCells, false, true);
  EXPECT_EQ(m.value("#a", "text-align"), "start");
}

TEST(CssHtmlProse, UnregisteringTheSheetTakesTheRuleAway) {
  Page m(std::string(kHead) + kCells);
  EXPECT_EQ(m.value("#a", "text-align"), "center");
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(m.d(), m.standard, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#a", "text-align"), "start");
}

TEST(CssHtmlProse, ATableTakesTheInitialTextAlignOnlyWhereAnAlignmentElementGaveTheInheritedOne) {
  Page m("<!DOCTYPE html><html><body><center><table id=a></table><table id=b style='text-align:right'></table><table id=c style='text-align:inherit'></table></center>"
         "<div align=right><table id=d></table></div><div style='text-align:center'><table id=e></table></div><center><div style='text-align:center'><table id=f></table></div></center>"
         "<div align=justify><table id=g></table></div><center><div id=h><p id=i>x</p></div></center></body></html>");
  ASSERT_EQ(gmark_cssom_document_register_html_presentational_hints(m.d(), nullptr, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#a", "text-align"), "start");
  EXPECT_EQ(m.value("#b", "text-align"), "right");
  EXPECT_EQ(m.value("#c", "text-align"), "start") << "both browsers do this after the cascade, a declared `inherit` included";
  EXPECT_EQ(m.value("#d", "text-align"), "start");
  EXPECT_EQ(m.value("#e", "text-align"), "center") << "a sheet's own value is inherited";
  EXPECT_EQ(m.value("#f", "text-align"), "center");
  EXPECT_EQ(m.value("#g", "text-align"), "justify");
  EXPECT_EQ(m.value("#i", "text-align"), "center") << "inherited through other elements";
}

const char * kQuirks =
    "<html><head><style>#q{margin-top:revert;margin-bottom:5px}</style></head><body><p id=a>x</p><p id=b>y</p><table><tr>"
    "<td><h1 id=c></h1></td><td> <!--c--> <p id=d>x</p> </td><td>t<p id=e>x</p>u</td><td><ul id=f></ul></td><td><p id=g>x</p><i></i></td><td><p id=h> </p></td>"
    "<td><blockquote id=i><!--x--></blockquote></td><td><p id=j></p> </td><td><div id=k>x</div></td><td><i></i><dl id=l></dl></td><td><i></i><p id=n>x</p></td><th><pre id=o>x</pre></th>"
    "<td><span><p id=s>x</p></span></td><td><ol id=q></ol></td><td><dl id=t> </dl></td></tr></table></body></html>";

TEST(CssHtmlProse, TheMarginCollapsingQuirksZeroTheMarginsAtTheEdgesOfABodyOrACell) {
  Page m(kQuirks, true, true);
  EXPECT_EQ(m.margins("#a"), "0px 16px") << "first in the body";
  EXPECT_EQ(m.margins("#b"), "16px 16px") << "an element before it";
  EXPECT_EQ(m.margins("#c"), "0px 0px") << "first and blank";
  EXPECT_EQ(m.margins("#d"), "0px 0px") << "white space and comments are not substantial; a p that is last in a cell loses its end margin";
  EXPECT_EQ(m.margins("#e"), "16px 16px") << "text before and after";
  EXPECT_EQ(m.margins("#f"), "0px 0px");
  EXPECT_EQ(m.margins("#g"), "0px 16px") << "an element after it";
  EXPECT_EQ(m.margins("#h"), "0px 0px") << "white space only is blank";
  EXPECT_EQ(m.margins("#t"), "0px 0px") << "... which a first element that is no p shows";
  EXPECT_EQ(m.margins("#i"), "0px 0px") << "a comment only is blank";
  EXPECT_EQ(m.margins("#j"), "0px 0px");
  EXPECT_EQ(m.margins("#k"), "0px 0px") << "a div has no default margins";
  EXPECT_EQ(m.margins("#l"), "0px 16px") << "blank and last in a cell: the start margin; the end margin of a last element is only a p's";
  EXPECT_EQ(m.margins("#n"), "16px 0px");
  EXPECT_EQ(m.value("#o", "margin-top"), "0px") << "a th";
  EXPECT_EQ(m.margins("#s"), "16px 16px") << "a child of the cell, not a descendant";
  EXPECT_EQ(m.margins("#q"), "0px 5px") << "`revert` rolls back to the rule; an author declaration beats it";
}

TEST(CssHtmlProse, WithoutTheQuirksSheetTheMarginsStay) {
  Page m(kQuirks, true, false);
  EXPECT_EQ(m.margins("#a"), "16px 16px");
  EXPECT_EQ(m.margins("#c"), "21.44px 21.44px");
}

TEST(CssHtmlProse, TheMarginsFollowTheTextAroundTheElement) {
  Page m("<html><body><p id=a>x</p></body></html>", true, true);
  EXPECT_EQ(m.margins("#a"), "0px 16px");
  GMARK_Tree_Node * a = m.el("#a");
  ASSERT_NE(a, nullptr);
  GMARK_Tree_Node * text = nullptr;
  GMARK_Tree_Node * body = gmark_tree_node_parent(a);
  ASSERT_EQ(gmark_tree_create_text(gmark_tree_node_document(body), "t", 1, &text), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_insert_before(body, text, a), GMARK_TREE_OK);
  ASSERT_EQ(m.sync(), GMARK_CSS_OK);
  EXPECT_EQ(m.margins("#a"), "16px 16px");
}

TEST(CssHtmlProse, AnInputInTheTextStateWithDirAutoIsPlaintext) {
  Page m("<!DOCTYPE html><html><body><input id=a dir=auto><input id=b type=TEXT dir=AUTO><input id=c type=bogus dir=auto><input id=d type=password dir=auto>"
         "<input id=e type=search dir=auto><input id=f type=hidden dir=auto><input id=g type=number dir=auto><input id=h dir=ltr><input id=i type='' dir=auto>"
         "<input id=j type=SUBMIT dir=auto><input id=k></body></html>");
  for (const char * id : {"#a", "#b", "#c", "#e", "#i"}) {
    EXPECT_EQ(m.value(id, "unicode-bidi"), "plaintext") << id;
  }
  for (const char * id : {"#d", "#f", "#g", "#h", "#j"}) {
    EXPECT_EQ(m.value(id, "unicode-bidi"), "isolate") << id;
  }
  EXPECT_EQ(m.value("#k", "unicode-bidi"), "normal");
}

/* A rule needs to know of the siblings, and a table that cannot say is not guessed about. */
TEST(CssHtmlProse, AnElementInterfaceThatCannotSayWhatIsBesideAnElementIsUnsupported) {
  synth::Tree t;
  const int body = t.add(0, "body", "b");
  const int p = t.add(body, "p", "p");
  const int div = t.add(body, "div", "v");
  for (synth::El & e : t.e) {
    e.ns = "http://www.w3.org/1999/xhtml";
  }
  GMARK_CSSOM_Config config = gmark_cssom_config_default();
  config.registry = R();
  config.element_interface = &t.table;
  GMARK_CSSOM_Document * doc = nullptr;
  ASSERT_EQ(gmark_cssom_document_new(&config, &doc), GMARK_CSS_OK);
  GMARK_CSS_Sheet * ua = nullptr;
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(doc, GMARK_CSS_HTML_UA_QUIRKS, &ua, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Computed_Style * s = nullptr;
  EXPECT_EQ(gmark_cssom_document_computed_style(doc, synth::Tree::H(p), nullptr, 0, &s), GMARK_CSS_E_UNSUPPORTED);
  EXPECT_EQ(s, nullptr);
  EXPECT_EQ(gmark_cssom_document_computed_style(doc, synth::Tree::H(div), nullptr, 0, &s), GMARK_CSS_OK) << "an element no quirk is of asks nothing";
  gmark_css_computed_free(s);
  gmark_css_sheet_free(ua);
  gmark_cssom_document_release(doc);
}

/* Every allocation of a style a prose rule is part of is failed in turn, with the context of the document made: E_OOM, nothing written, no leak. */
TEST(CssHtmlProse, AFailedAllocationIsOomAndLeavesNothingBehind) {
  size_t failures = 0;
  for (size_t n = 1;; n++) {
    FaultAllocator fa;
    bool fired = false;
    {
      Cs m("<!DOCTYPE html><html><body><table><tbody id=b><tr><th id=a>x</th></tr></tbody></table></body></html>", nullptr, &fa.alloc);
      GMARK_CSS_Sheet * ua = nullptr;
      ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_STANDARD, &ua, nullptr), GMARK_CSS_OK);
      GMARK_CSS_Computed_Style * warm = nullptr;
      ASSERT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle("#b"), nullptr, 0, &warm), GMARK_CSS_OK);
      gmark_css_computed_free(warm);
      GMARK_CSS_Computed_Style * out = nullptr;
      fa.arm(n);
      const GMARK_CSS_Status st = gmark_cssom_document_computed_style(m.d(), m.handle("#a"), nullptr, 0, &out);
      fa.disarm();
      fired = fa.failed;
      if (st != GMARK_CSS_OK) {
        failures++;
        EXPECT_EQ(st, GMARK_CSS_E_OOM) << n;
        EXPECT_EQ(out, nullptr) << n;
      }
      else {
        const GMARK_CSS_Value * v = gmark_css_computed_root(out, gmark_css_registry_find_property(R(), "text-align-all", 14));
        EXPECT_TRUE(v && v->kind == GMARK_CSS_VAL_KEYWORD && std::string(v->text.data, v->text.length) == "center") << "allocation " << n;
      }
      gmark_css_computed_free(out);
      gmark_css_sheet_free(ua);
    }
    EXPECT_TRUE(fa.live.empty()) << "a leak after failing allocation " << n;
    EXPECT_EQ(fa.bad_frees, 0u);
    if (!fired) {
      break;
    }
    ASSERT_LT(n, 20000u);
  }
  EXPECT_GT(failures, 3u);
}

}  // namespace
