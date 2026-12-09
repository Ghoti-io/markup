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
 * `details` and `summary` (HTML, "The details and summary elements"; css_html_ua.h): the rules of the standard sheet for the element, its first summary and `::details-content`, the
 * inheritance of the content from that pseudo-element, and the style of the default summary. The expected values are those Chromium 156 and Firefox 158 give for the same documents.
 */

#include <cstring>
#include <map>
#include <string>

#include <gtest/gtest.h>

#include "../css_synth_tree.h"
#include "../cssom_computed_test_support.h"

using namespace cc;

namespace {

const char * kPage =
    "<!DOCTYPE html><html><head><style>#a{color:blue}#a::details-content{color:red}#d::details-content{display:flex}#e::details-content{display:none}"
    "#f::details-content{content-visibility:visible;display:inline}#c{display:flex}#h::details-content{color:green}#h > *{color:revert}</style></head><body>"
    "<details id=a><span id=a1>x</span><summary id=a2>s</summary><summary id=a3>t</summary><p id=a4>p</p></details>"
    "<details id=b open><summary id=b2>s</summary><span id=b1>x</span></details>"
    "<details id=c open><summary id=c2>s</summary><span id=c1>x</span></details>"
    "<details id=d open><summary id=d2>s</summary><span id=d1>x</span></details>"
    "<details id=e><summary id=e2 style='display:flex'><i id=e6>z</i></summary><span id=e1><b id=e3>y</b></span><div style='display:flex'><i id=e5>z</i></div></details>"
    "<details id=f><span id=f1>x</span></details>"
    "<details id=h><b id=h1>x</b></details>"
    "<details id=g style='--v:1'><div id=g1 style='display:contents'><span id=g2>y</span></div></details>"
    "<div id=n><summary id=n1>x</summary></div></body></html>";

struct Page : Cs {
  GMARK_CSS_Sheet * ua = nullptr;
  explicit Page(const std::string & html, bool sheet = true, const std::function<void(GMARK_CSSOM_Config &)> & tweak = nullptr) : Cs(html, tweak) {
    if (sheet) {
      EXPECT_EQ(gmark_cssom_document_register_html_ua_sheet(d(), GMARK_CSS_HTML_UA_STANDARD, &ua, nullptr), GMARK_CSS_OK);
    }
  }
  ~Page() {
    gmark_css_sheet_free(ua);
  }
  std::string pseudo(const char * selector, const char * pe, const std::string & property) {
    Decl x = computed(selector, pe);
    return x.d ? get(x.d, property) : "<no declaration>";
  }
};

std::string style_value(const GMARK_CSS_Computed_Style * s, const char * property) {
  std::string out;
  GMARK_Tree_Sink sink;
  sink.user = &out;
  sink.write = [](void * u, const char * bytes, size_t n) -> GMARK_Tree_Status {
    static_cast<std::string *>(u)->append(bytes, n);
    return GMARK_TREE_OK;
  };
  EXPECT_EQ(gmark_css_computed_serialize(s, gmark_css_registry_find_property(R(), property, std::strlen(property)), nullptr, &sink), GMARK_CSS_OK) << property;
  return out;
}

/// The computed value of a custom property of a style, as its text; "<absent>" for the guaranteed-invalid value.
std::string custom_value(const GMARK_CSS_Computed_Style * s, const char * name) {
  const GMARK_CSS_Custom_Value * v = nullptr;
  if (!gmark_css_computed_custom_find(s, name, std::strlen(name), &v) || !v) {
    return "<absent>";
  }
  char * text = nullptr;
  size_t n = 0;
  EXPECT_EQ(gmark_css_custom_value_text(v, nullptr, &text, &n), GMARK_CSS_OK);
  const std::string out(text ? text : "", text ? n : 0);
  gmark_css_serialize_buffer_free(nullptr, text);
  return out;
}

TEST(CssHtmlDetails, TheDetailsItsFirstSummaryAndTheOthersAreWhatTheStandardsRulesSay) {
  Page m(kPage);
  EXPECT_EQ(m.value("#a", "display"), "block");
  EXPECT_EQ(m.value("#a2", "display"), "list-item") << "the first summary, wherever it is among the children";
  EXPECT_EQ(m.value("#a2", "list-style-type"), "disclosure-closed");
  EXPECT_EQ(m.value("#a2", "list-style-position"), "inside");
  EXPECT_EQ(m.value("#a2", "counter-increment"), "list-item 0");
  EXPECT_EQ(m.value("#b2", "list-style-type"), "disclosure-open");
  EXPECT_EQ(m.value("#a3", "display"), "block") << "a second summary is not a list item";
  EXPECT_EQ(m.value("#a3", "list-style-type"), "disc");
  EXPECT_EQ(m.value("#n1", "display"), "block");
}

TEST(CssHtmlDetails, TheContentSlotIsABlockThatHidesItsContentWhileTheDetailsIsNotOpen) {
  Page m(kPage);
  EXPECT_EQ(m.pseudo("#a", "::details-content", "display"), "block");
  EXPECT_EQ(m.pseudo("#a", "::details-content", "content-visibility"), "hidden");
  EXPECT_EQ(m.pseudo("#b", "::details-content", "display"), "block");
  EXPECT_EQ(m.pseudo("#b", "::details-content", "content-visibility"), "visible");
  EXPECT_EQ(m.pseudo("#a", "::details-content", "color"), "rgb(255, 0, 0)");
  EXPECT_EQ(m.pseudo("#f", "::details-content", "content-visibility"), "visible") << "an author declaration beats the user-agent rule of the closed state";
  EXPECT_EQ(m.pseudo("#f", "::details-content", "display"), "inline");
  EXPECT_EQ(m.pseudo("#n", "::details-content", "display"), "inline") << "only a details";
  EXPECT_EQ(m.pseudo("#n", "::details-content", "content-visibility"), "visible");
}

TEST(CssHtmlDetails, TheContentInheritsFromTheContentSlotAndTheFirstSummaryFromTheDetails) {
  Page m(kPage);
  EXPECT_EQ(m.value("#a1", "color"), "rgb(255, 0, 0)");
  EXPECT_EQ(m.value("#a3", "color"), "rgb(255, 0, 0)") << "a second summary is content";
  EXPECT_EQ(m.value("#a4", "color"), "rgb(255, 0, 0)");
  EXPECT_EQ(m.value("#a2", "color"), "rgb(0, 0, 255)") << "the first summary is in the first slot";
  EXPECT_EQ(m.value("#h1", "color"), "rgb(0, 128, 0)") << "`revert` rolls back to what is inherited";
  EXPECT_EQ(m.value("#g2", "--v"), "1") << "through the slot and a contents box";
  // blockification is by the box that is the parent: the content slot
  EXPECT_EQ(m.value("#c1", "display"), "inline") << "`details { display: flex }` makes the slot the flex item, not the content";
  EXPECT_EQ(m.value("#d1", "display"), "block") << "`::details-content { display: flex }` makes the content flex items";
  EXPECT_EQ(m.value("#e1", "display"), "inline");
}

TEST(CssHtmlDetails, ContentUnderASlotThatIsNotDisplayedIsUnderDisplayNone) {
  Page m(kPage);
  EXPECT_EQ(m.pseudo("#e", "::details-content", "display"), "none");
  // `min-width: auto` stays `auto` for a flex item and resolves to zero where no box is generated
  EXPECT_EQ(m.value("#e5", "min-width"), "0px") << "an item of a flex box that is itself under the slot";
  EXPECT_EQ(m.value("#e6", "min-width"), "auto") << "the first summary is not under it";
}

TEST(CssHtmlDetails, TheContentSlotInheritanceIsTheTreesAndNeedsNoSheet) {
  Page m(kPage, false);
  EXPECT_EQ(m.value("#a1", "color"), "rgb(255, 0, 0)");
  EXPECT_EQ(m.value("#a2", "color"), "rgb(0, 0, 255)");
  EXPECT_EQ(m.value("#a", "display"), "inline") << "the sheet is opt-in";
  EXPECT_EQ(m.pseudo("#a", "::details-content", "content-visibility"), "visible");
}

TEST(CssHtmlDetails, OpeningTheDetailsChangesTheSlotAndTheSummary) {
  Page m(kPage);
  EXPECT_EQ(m.pseudo("#a", "::details-content", "content-visibility"), "hidden");
  EXPECT_EQ(m.value("#a2", "list-style-type"), "disclosure-closed");
  GMARK_Tree_Node * a = m.el("#a");
  ASSERT_NE(a, nullptr);
  set_attr(a, "open", "");
  ASSERT_EQ(m.sync(), GMARK_CSS_OK);
  EXPECT_EQ(m.pseudo("#a", "::details-content", "content-visibility"), "visible");
  EXPECT_EQ(m.value("#a2", "list-style-type"), "disclosure-open");
}

TEST(CssHtmlDetails, ADetailsThatIsNotHtmlHasNoSlot) {
  Page m("<!DOCTYPE html><html><body><svg><details id=s><g id=t></g></details></svg></body></html>");
  EXPECT_EQ(m.pseudo("#s", "::details-content", "display"), "inline");
  EXPECT_EQ(m.value("#t", "display"), "inline");
}

TEST(CssHtmlDetails, TheAfterChangeStyleOfContentInheritsFromTheSlotToo) {
  Page m(kPage);
  GMARK_CSS_Computed_Style * s = nullptr;
  ASSERT_EQ(gmark_cssom_document_after_change_style(m.d(), m.handle("#a1"), nullptr, 0, &s), GMARK_CSS_OK);
  ASSERT_NE(s, nullptr);
  EXPECT_EQ(style_value(s, "color"), "rgb(255, 0, 0)");
  gmark_css_computed_free(s);
  s = nullptr;
  ASSERT_EQ(gmark_cssom_document_starting_style(m.d(), m.handle("#a2"), nullptr, 0, &s), GMARK_CSS_OK);
  ASSERT_NE(s, nullptr);
  EXPECT_EQ(style_value(s, "color"), "rgb(0, 0, 255)");
  gmark_css_computed_free(s);
}

TEST(CssHtmlDetails, TheDefaultSummaryIsAListItemWithADisclosureMarkerThatInheritsFromTheDetails) {
  for (const bool sheet : {true, false}) {
    Page m("<!DOCTYPE html><html><head><style>#a{color:blue;font-size:20px}summary{color:red!important;display:none!important}</style></head>"
           "<body><details id=a></details><details id=b open></details></body></html>", sheet);
    for (const char * id : {"#a", "#b"}) {
      const bool open = id[1] == 'b';
      GMARK_CSS_Computed_Style * s = nullptr;
      ASSERT_EQ(gmark_cssom_document_html_default_summary_style(m.d(), m.handle(id), nullptr, 0, &s), GMARK_CSS_OK);
      ASSERT_NE(s, nullptr);
      EXPECT_EQ(style_value(s, "display"), "list-item") << id << sheet;
      EXPECT_EQ(style_value(s, "list-style-type"), open ? "disclosure-open" : "disclosure-closed") << id;
      EXPECT_EQ(style_value(s, "list-style-position"), "inside");
      EXPECT_EQ(style_value(s, "counter-increment"), "list-item 0");
      EXPECT_EQ(style_value(s, "unicode-bidi"), "isolate");
      EXPECT_EQ(style_value(s, "color"), open ? "canvastext" : "rgb(0, 0, 255)") << "inherited; no sheet of the document reaches it";
      EXPECT_EQ(style_value(s, "font-size"), open ? "16px" : "20px");
      gmark_css_computed_free(s);
      s = nullptr;
      ASSERT_EQ(gmark_cssom_document_html_default_summary_style(m.d(), m.handle(id), "::marker", 8, &s), GMARK_CSS_OK);
      ASSERT_NE(s, nullptr);
      EXPECT_EQ(style_value(s, "color"), open ? "canvastext" : "rgb(0, 0, 255)");
      EXPECT_EQ(style_value(s, "display"), "inline");
      gmark_css_computed_free(s);
    }
  }
}

TEST(CssHtmlDetails, TheDefaultSummaryRefusesWhatIsNotADetailsAndHasNoOtherPseudoElement) {
  Page m(kPage);
  GMARK_CSS_Computed_Style * s = reinterpret_cast<GMARK_CSS_Computed_Style *>(0x1);
  EXPECT_EQ(gmark_cssom_document_html_default_summary_style(m.d(), m.handle("#n"), nullptr, 0, &s), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_html_default_summary_style(nullptr, m.handle("#a"), nullptr, 0, &s), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_html_default_summary_style(m.d(), nullptr, nullptr, 0, &s), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_html_default_summary_style(m.d(), m.handle("#a"), nullptr, 0, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(s, reinterpret_cast<GMARK_CSS_Computed_Style *>(0x1)) << "written only on success";
  ASSERT_EQ(gmark_cssom_document_html_default_summary_style(m.d(), m.handle("#a"), "::before", 8, &s), GMARK_CSS_OK);
  EXPECT_EQ(s, nullptr);
}

TEST(CssHtmlDetails, ACallerThatModelsTheShadowTreeIsLeftToIt) {
  synth::Tree t;
  const int details = t.add(0, "details", "d");
  const int child = t.add(details, "span", "c");
  for (synth::El & e : t.e) {
    e.ns = "http://www.w3.org/1999/xhtml";
  }
  t.attach_shadow(details);
  GMARK_CSSOM_Config config = gmark_cssom_config_default();
  config.element_interface = &t.table;
  GMARK_CSSOM_Document * doc = nullptr;
  config.registry = R();
  ASSERT_EQ(gmark_cssom_document_new(&config, &doc), GMARK_CSS_OK);
  const std::string css = "details::details-content{color:red}";
  GMARK_CSS_Tree * tree = nullptr;
  GMARK_CSS_Sheet * sheet = nullptr;
  ASSERT_EQ(gmark_css_parse_stylesheet(css.data(), css.size(), nullptr, &tree, nullptr), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_sheet_compile(tree, R(), nullptr, &sheet, nullptr), GMARK_CSS_OK);
  gmark_css_tree_free(tree);
  ASSERT_EQ(gmark_cssom_document_register_sheet(doc, GMARK_CSS_ORIGIN_USER, sheet, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Computed_Style * s = nullptr;
  ASSERT_EQ(gmark_cssom_document_computed_style(doc, synth::Tree::H(child), nullptr, 0, &s), GMARK_CSS_OK);
  ASSERT_NE(s, nullptr);
  EXPECT_EQ(style_value(s, "color"), "canvastext") << "the host carries a shadow tree of the caller's: the content slot is its business";
  gmark_css_computed_free(s);
  gmark_css_sheet_free(sheet);
  gmark_cssom_document_release(doc);
}

/* What both pinned browsers give: the content of a details queries its ::details-content; the summary, details::before and the pseudo-element itself query the details and up. */
std::map<const void *, double> * g_slot_widths = nullptr;
std::map<const void *, double> * g_element_widths = nullptr;
GMARK_CSS_Conditions * g_conditions = nullptr;

/* The container query lengths of a document are the answer of its environment's callback, which the caller gives. */
void with_container_lengths(GMARK_CSSOM_Config & config) {
  static GMARK_CSS_Environment env;
  env = gmark_css_environment_default();
  env.container_size = [](void *, GMARK_CSS_Element_Handle h, GMARK_CSS_Container_Axis axis, double * px, bool * found) {
    return gmark_css_container_environment_size(g_conditions, nullptr, h, axis, px, found);
  };
  config.environment = &env;
}

const char * kQueryPage =
    "<!DOCTYPE html><html><head><style>"
    ".o{container-type:inline-size} .d{--k:details;--same:1;--other:1}"
    ".d::details-content{--k:slot;--same:inherit;--other:2} .sized::details-content{container-type:inline-size;container-name:slot}"
    "@container style(--k: slot){ span, summary, .d::before, .d::details-content { --style: slot } }"
    "@container style(--same: inherit){ .t { --same-as-details: yes } } @container style(--other: inherit){ .t { --other-as-details: yes } }"
    "@container slot (width < 300px){ span, span::before, summary, .d::before, .d::details-content { --size: slot } }"
    "span, span::before, summary, .d::before { width: 10cqw; content: 'x' }"
    "</style></head><body><div class=o id=o>"
    "<details class='d sized' id=a><summary id=a1>s</summary><span class=t id=a2>x</span><div><span id=a3>y</span></div></details>"
    "<details class=d id=b open><summary id=b1>s</summary><span id=b2>x</span></details>"
    "</div></body></html>";

struct Queries : Page {
  std::map<const void *, double> slots, elements;
  Queries() : Page(kQueryPage, true, with_container_lengths) {
    g_slot_widths = &slots;
    g_element_widths = &elements;
    slots[handle("#a")] = 200;
    elements[handle("#o")] = 400;
    GMARK_CSS_Container_Interface ci;
    EXPECT_EQ(gmark_cssom_document_container_interface(d(), &ci), GMARK_CSS_OK);
    ci.content_box = [](void *, GMARK_CSS_Element_Handle h, GMARK_CSS_Container_Pseudo pseudo, GMARK_CSS_Container_Metrics * out) {
      const std::map<const void *, double> & of = pseudo == GMARK_CSS_CONTAINER_DETAILS_CONTENT ? *g_slot_widths : *g_element_widths;
      const auto it = of.find(h);
      if (it == of.end()) {
        return false;
      }
      *out = {it->second, 100};
      return true;
    };
    GMARK_CSS_Conditions_Options co = gmark_css_conditions_options_default();
    co.element_interface = gmark_css_markup_interface(page->adapter);
    co.container = &ci;
    EXPECT_EQ(gmark_css_conditions_new(R(), &co, &g_conditions), GMARK_CSS_OK);
    EXPECT_EQ(gmark_cssom_document_set_conditions(d(), g_conditions, nullptr), GMARK_CSS_OK);
  }
  ~Queries() {
    gmark_css_conditions_free(g_conditions);
    g_conditions = nullptr;
  }
};

TEST(CssHtmlDetails, TheContentSlotIsAQueryContainerOfTheContent) {
  Queries m;
  for (const char * id : {"#a2", "#a3"}) {
    EXPECT_EQ(m.value(id, "--style"), "slot") << id;
    EXPECT_EQ(m.value(id, "--size"), "slot") << id;
    EXPECT_EQ(m.value(id, "width"), "20px") << id;
  }
  EXPECT_EQ(m.pseudo("#a2", "::before", "--size"), "slot");
  EXPECT_EQ(m.pseudo("#a2", "::before", "width"), "20px");
  EXPECT_EQ(m.value("#a1", "--style"), "");
  EXPECT_EQ(m.value("#a1", "--size"), "");
  EXPECT_EQ(m.value("#a1", "width"), "40px");
  EXPECT_EQ(m.pseudo("#a", "::before", "--style"), "");
  EXPECT_EQ(m.pseudo("#a", "::before", "width"), "40px");
  EXPECT_EQ(m.pseudo("#a", "::details-content", "--style"), "") << "its own query is of the details and above";
  EXPECT_EQ(m.pseudo("#a", "::details-content", "--size"), "");
}

TEST(CssHtmlDetails, ASlotThatContainsNoSizeIsStillAStyleContainer) {
  Queries m;
  EXPECT_EQ(m.value("#b2", "--style"), "slot");
  EXPECT_EQ(m.value("#b2", "--size"), "");
  EXPECT_EQ(m.value("#b2", "width"), "40px") << "no size container but the outer one";
  EXPECT_EQ(m.value("#b1", "--style"), "");
}

TEST(CssHtmlDetails, TheParentOfTheSlotInAStyleQueryIsTheDetails) {
  Queries m;
  EXPECT_EQ(m.value("#a2", "--same-as-details"), "yes");
  EXPECT_EQ(m.value("#a2", "--other-as-details"), "");
}

/* ---- pseudo-elements of ::details-content ------------------------------------------------------------------------------------------------------------- */

/// The computed style of a pseudo-element or chain that getComputedStyle() does not take: a longhand of it, "<none>" with no style.
std::string chain_value(Page & m, const char * selector, const char * pseudo, const char * property) {
  GMARK_CSS_Computed_Style * s = nullptr;
  EXPECT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle(selector), pseudo, std::strlen(pseudo), &s), GMARK_CSS_OK) << pseudo;
  if (!s) {
    return "<none>";
  }
  const std::string out = std::strncmp(property, "--", 2) == 0 ? custom_value(s, property) : style_value(s, property);
  gmark_css_computed_free(s);
  return out;
}

const char * kChains =
    "<!DOCTYPE html><html><head><style>#a{color:blue;font-size:20px}#a::details-content{font-size:30px;--k:slot;display:list-item}"
    "#a::details-content::before{content:'b';color:rgb(1, 2, 3)}#a::details-content::after{content:'a'}#a::details-content::marker{color:rgb(4, 5, 6)}"
    "#a::details-content:lang(fr)::before{padding-left:1px}#a::details-content:dir(rtl)::after{padding-left:2px}"
    "#a::details-content::first-line{color:rgb(7, 8, 9)}#b::details-content::before{content:'b'}"
    "#c::selection{color:rgb(1, 1, 1)}#c::details-content::selection{color:rgb(2, 2, 2)}#d::selection{color:rgb(3, 3, 3)}"
    "#e::details-content{color:rgb(4, 4, 4)}#e::details-content::selection{background-color:rgb(5, 5, 5)}</style></head><body>"
    "<details id=a open lang=fr dir=rtl><summary>s</summary><p id=a1>x</p></details><details id=b open><p>x</p></details>"
    "<details id=c open><summary id=c2>s</summary><p id=c1>x</p></details><details id=d open><summary>s</summary><p id=d1>x</p></details>"
    "<details id=e open><summary>s</summary><p id=e1>x</p></details></body></html>";

/* CSS Pseudo-Elements 4: ::details-content is an element-backed pseudo-element, and "all pseudo-elements ... are syntactically allowed" after one but ::part() and ::slotted(); its
   ::before, ::after and ::marker are those of the slot, which they inherit from. What both pinned browsers do: CSS.supports() takes these chains and :lang() and :dir() on the slot, and
   refuses ::part(), ::slotted(), a structural pseudo-class and :has() (the pinned CSS-supports-details-content-pseudo-parsing.html has the same); the ::before and ::after of the slot
   inherit its font-size and custom properties, and its ::marker shows when it is a list item. */
TEST(CssHtmlDetails, ThePseudoElementsOfTheContentSlotHaveStylesThatInheritFromIt) {
  for (const char * ok : {"details::details-content::before", "details::details-content::after", "details::details-content::marker", "details::details-content::first-line",
                          "details::details-content::first-letter", "details::details-content::selection", "details::details-content::placeholder", "details::details-content::before::marker",
                          "details::details-content:hover", "details::details-content:lang(en)", "details::details-content:dir(ltr)"}) {
    GMARK_CSS_Selector_List * list = nullptr;
    ASSERT_EQ(gmark_css_selector_parse(ok, std::strlen(ok), nullptr, &list, nullptr), GMARK_CSS_OK) << ok;
    EXPECT_NE(list, nullptr) << ok << " is valid";
    gmark_css_selector_list_free(list);
  }
  for (const char * bad : {"details::details-content::part(x)", "details::details-content::slotted(*)", "details::details-content:first-child", "details::details-content:nth-of-type(1)",
                           "details::details-content:has(p)"}) {
    GMARK_CSS_Selector_List * list = nullptr;
    ASSERT_EQ(gmark_css_selector_parse(bad, std::strlen(bad), nullptr, &list, nullptr), GMARK_CSS_OK) << bad;
    EXPECT_EQ(list, nullptr) << bad << " is not valid";
    gmark_css_selector_list_free(list);
  }
  Page m(kChains);
  EXPECT_EQ(chain_value(m, "#a", "::details-content::before", "color"), "rgb(1, 2, 3)");
  EXPECT_EQ(chain_value(m, "#a", "::details-content::before", "font-size"), "30px") << "the slot's, which it inherits from";
  EXPECT_EQ(chain_value(m, "#a", "::details-content::before", "--k"), "slot");
  EXPECT_EQ(chain_value(m, "#a", "::details-content::before", "content"), "\"b\"");
  EXPECT_EQ(chain_value(m, "#a", "::details-content::before", "padding-left"), "1px") << ":lang() after the slot is its host's language";
  EXPECT_EQ(chain_value(m, "#a", "::details-content::after", "color"), "rgb(0, 0, 255)") << "the slot's, which is the details'";
  EXPECT_EQ(chain_value(m, "#a", "::details-content::after", "font-size"), "30px");
  EXPECT_EQ(chain_value(m, "#a", "::details-content::after", "padding-left"), "2px") << ":dir() after the slot is its host's direction";
  EXPECT_EQ(chain_value(m, "#a", "::details-content::marker", "color"), "rgb(4, 5, 6)");
  EXPECT_EQ(chain_value(m, "#a", "::details-content::marker", "font-size"), "30px");
  EXPECT_EQ(chain_value(m, "#a", "::details-content::first-line", "color"), "rgb(7, 8, 9)");
  EXPECT_EQ(chain_value(m, "#b", "::details-content::before", "content"), "\"b\"") << "on a details with no summary too";
  EXPECT_EQ(chain_value(m, "#b", "::details-content::after", "content"), "none");
  EXPECT_EQ(chain_value(m, "#a", "::before", "content"), "none") << "the details' own ::before is another pseudo-element";
  EXPECT_EQ(chain_value(m, "#a", "::details-content::part(x)", "color"), "<none>");
  /* CSSOM's getComputedStyle() takes one <pseudo-element-selector>: a chain is an empty declaration in both browsers */
  for (const char * pseudo : {"::details-content::before", "::details-content::marker"}) {
    Decl d = m.computed("#a", pseudo);
    ASSERT_NE(d.d, nullptr) << pseudo;
    bool empty = false;
    EXPECT_EQ(gmark_cssom_computed_is_empty(d.d, &empty), GMARK_CSS_OK);
    EXPECT_TRUE(empty) << pseudo;
  }
}

/* CSS Pseudo-Elements 4: ::details-content represents a real element, the content slot, so "all pseudo-classes ... not otherwise disallowed ... match as they would on that real
   element"; the structural ones, :has(), :scope and the :host ones never match (both pinned browsers and the pinned CSS-supports-details-content-pseudo-parsing.html refuse them). What
   Chromium 156 answers for these documents: the slot is :defined, :read-only (with a contenteditable details too), has :focus-within when
   the content has the focus and not when the summary has, and is never :open, :focus, :checked or a link; :lang() and :dir() are the details'. Firefox 158 answers none of these as on a
   slot (it matches :not(:defined)). :has-slotted is CSS Scoping's ("matches slot elements which have a non-empty list of flattened slotted nodes"): Chromium 156 does not have it. */
TEST(CssHtmlDetails, APseudoClassAfterTheContentSlotIsTheSlots) {
  for (const char * ok : {"details::details-content:open", "details::details-content:focus", "details::details-content:defined", "details::details-content:has-slotted",
                          "details::details-content:state(x)", "details::details-content:heading", "details::details-content:is(:open, :defined)", "details::details-content:not(:defined)",
                          "details::details-content:checked", "details::details-content:read-only", "details::details-content:popover-open::before"}) {
    GMARK_CSS_Selector_List * list = nullptr;
    ASSERT_EQ(gmark_css_selector_parse(ok, std::strlen(ok), nullptr, &list, nullptr), GMARK_CSS_OK) << ok;
    EXPECT_NE(list, nullptr) << ok << " is valid";
    if (list) {
      GMARK_CSS_Selector_Requires req;
      gmark_css_selector_requires(list, &req);
      EXPECT_EQ(req.callbacks & (1ull << GMARK_CSS_ELEMENT_CB_STATE), 0u) << ok << ": not the details' state";
    }
    gmark_css_selector_list_free(list);
  }
  for (const char * bad : {"details::details-content:root", "details::details-content:scope", "details::details-content:empty", "details::details-content:host",
                           "details::details-content:not(:first-child)", "details::details-content:not(:has(p))"}) {
    GMARK_CSS_Selector_List * list = nullptr;
    ASSERT_EQ(gmark_css_selector_parse(bad, std::strlen(bad), nullptr, &list, nullptr), GMARK_CSS_OK) << bad;
    EXPECT_EQ(list, nullptr) << bad << " is not valid";
    gmark_css_selector_list_free(list);
  }
  GMARK_CSS_Selector_List * list = nullptr;
  ASSERT_EQ(gmark_css_selector_parse("details:hover::details-content:hover", 36, nullptr, &list, nullptr), GMARK_CSS_OK);
  ASSERT_NE(list, nullptr);
  GMARK_CSS_Selector_Requires req;
  gmark_css_selector_requires(list, &req);
  EXPECT_NE(req.callbacks & (1ull << GMARK_CSS_ELEMENT_CB_STATE), 0u) << "the first :hover is the details'";
  EXPECT_NE(req.callbacks & (1ull << GMARK_CSS_ELEMENT_CB_BACKING_STATE), 0u) << "the second the slot's";
  gmark_css_selector_list_free(list);

  Page m("<!DOCTYPE html><html><head><style>"
         "details::details-content:defined{--defined:y}details::details-content:not(:open){--not-open:y}details::details-content:open{--open:y}"
         "details::details-content:read-only{--ro:y}details::details-content:read-write{--rw:y}details::details-content:has-slotted{--hs:y}"
         "details::details-content:heading{--h:y}details::details-content:state(x){--st:y}details::details-content:is(:defined):where(:read-only){--is:y}"
         "details::details-content:checked{--checked:y}details::details-content:lang(fr){--lang:y}details::details-content:dir(rtl){--dir:y}"
         "details::details-content:not(:defined)::before{content:'n'}details::details-content:defined::after{content:'d'}"
         "</style></head><body><details id=a open contenteditable lang=fr dir=rtl><summary>s</summary><p id=a1>x</p></details>"
         "<details id=b><summary>s</summary></details><details id=c><summary>s</summary> </details><details id=e><summary>s</summary><summary>t</summary></details>"
         "</body></html>");
  EXPECT_EQ(chain_value(m, "#a", "::details-content", "--defined"), "y");
  EXPECT_EQ(chain_value(m, "#a", "::details-content", "--not-open"), "y") << "the details is open, the slot is not";
  EXPECT_EQ(chain_value(m, "#a", "::details-content", "--open"), "<absent>");
  EXPECT_EQ(chain_value(m, "#a", "::details-content", "--ro"), "y") << "the details is editable, the slot is not";
  EXPECT_EQ(chain_value(m, "#a", "::details-content", "--rw"), "<absent>");
  EXPECT_EQ(chain_value(m, "#a", "::details-content", "--hs"), "y");
  EXPECT_EQ(chain_value(m, "#a", "::details-content", "--h"), "<absent>");
  EXPECT_EQ(chain_value(m, "#a", "::details-content", "--st"), "<absent>");
  EXPECT_EQ(chain_value(m, "#a", "::details-content", "--is"), "y");
  EXPECT_EQ(chain_value(m, "#a", "::details-content", "--checked"), "<absent>");
  EXPECT_EQ(chain_value(m, "#a", "::details-content", "--lang"), "y");
  EXPECT_EQ(chain_value(m, "#a", "::details-content", "--dir"), "y");
  EXPECT_EQ(chain_value(m, "#a", "::details-content::before", "content"), "none");
  EXPECT_EQ(chain_value(m, "#a", "::details-content::after", "content"), "\"d\"");
  EXPECT_EQ(m.value("#a1", "--defined"), "y") << "the content inherits what the slot matched";
  EXPECT_EQ(chain_value(m, "#b", "::details-content", "--hs"), "<absent>") << "the summary is in the other slot";
  EXPECT_EQ(chain_value(m, "#c", "::details-content", "--hs"), "y") << "a white space text node is slotted";
  EXPECT_EQ(chain_value(m, "#e", "::details-content", "--hs"), "y") << "a second summary is slotted";
}

/// The adapter's table with a `state` and a `backing_state` of the test's: what the caller knows of the focus and the pointer.
struct Dynamic {
  static uint64_t element_bits, slot_bits;
  static GMARK_CSS_Element_Interface table;
  static const GMARK_CSS_Element_Interface * adapter;
  static uint64_t state(void * user, GMARK_CSS_Element_Handle e) {
    return adapter->state(user, e) | element_bits;
  }
  static uint64_t backing(void * user, GMARK_CSS_Element_Handle e, GMARK_CSS_Backed_Pseudo pseudo) {
    return adapter->backing_state(user, e, pseudo) | slot_bits;
  }
};
uint64_t Dynamic::element_bits = 0, Dynamic::slot_bits = 0;
GMARK_CSS_Element_Interface Dynamic::table;
const GMARK_CSS_Element_Interface * Dynamic::adapter = nullptr;

const char * kDynamic = "<!DOCTYPE html><html><head><style>details::details-content:hover{--hover:y}details::details-content:focus-within{--fw:y}"
                        "details:focus-within::details-content{--details-fw:y}details::details-content:is(:active){--active:y}</style></head>"
                        "<body><details id=a open><summary>s</summary><input id=i></details></body></html>";

std::function<void(GMARK_CSSOM_Config &)> dynamic_table(bool with_backing) {
  return [with_backing](GMARK_CSSOM_Config & c) {
    Dynamic::adapter = c.element_interface;
    Dynamic::table = *c.element_interface;
    Dynamic::table.state = &Dynamic::state;
    Dynamic::table.backing_state = with_backing ? &Dynamic::backing : nullptr;
    c.element_interface = &Dynamic::table;
  };
}

TEST(CssHtmlDetails, TheDynamicStatesOfTheContentSlotAreAskedOfTheCallerAndNeverTakenFromTheDetails) {
  {
    Dynamic::element_bits = GMARK_CSS_STATE_HOVER | GMARK_CSS_STATE_FOCUS_WITHIN | GMARK_CSS_STATE_ACTIVE; // the pointer and the focus are on the summary
    Dynamic::slot_bits = 0;
    Page m(kDynamic, true, dynamic_table(true));
    EXPECT_EQ(chain_value(m, "#a", "::details-content", "--hover"), "<absent>");
    EXPECT_EQ(chain_value(m, "#a", "::details-content", "--fw"), "<absent>");
    EXPECT_EQ(chain_value(m, "#a", "::details-content", "--active"), "<absent>");
    EXPECT_EQ(chain_value(m, "#a", "::details-content", "--details-fw"), "y") << "before the pseudo-element it is the details'";
  }
  {
    Dynamic::element_bits = GMARK_CSS_STATE_HOVER | GMARK_CSS_STATE_FOCUS_WITHIN | GMARK_CSS_STATE_ACTIVE; // on the content
    Dynamic::slot_bits = GMARK_CSS_STATE_HOVER | GMARK_CSS_STATE_FOCUS_WITHIN | GMARK_CSS_STATE_ACTIVE;
    Page m(kDynamic, true, dynamic_table(true));
    EXPECT_EQ(chain_value(m, "#a", "::details-content", "--hover"), "y");
    EXPECT_EQ(chain_value(m, "#a", "::details-content", "--fw"), "y");
    EXPECT_EQ(chain_value(m, "#a", "::details-content", "--active"), "y");
    EXPECT_EQ(m.value("#i", "--fw"), "y") << "and the content inherits it";
  }
  {
    Dynamic::element_bits = GMARK_CSS_STATE_HOVER;
    Dynamic::slot_bits = 0;
    Page m(kDynamic, true, dynamic_table(false));
    GMARK_CSS_Computed_Style * s = nullptr;
    EXPECT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle("#a"), "::details-content", 17, &s), GMARK_CSS_E_UNSUPPORTED)
        << "without backing_state the slot's state is not known, and the details' is not a stand-in";
    EXPECT_EQ(s, nullptr);
    GMARK_CSSOM_Computed_Failure f;
    ASSERT_EQ(gmark_cssom_computed_failure(m.d(), &f), GMARK_CSS_OK);
    EXPECT_STREQ(f.callback, "backing_state");
    ASSERT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle("#a"), nullptr, 0, &s), GMARK_CSS_OK) << "the details itself needs no slot";
    gmark_css_computed_free(s);
  }
  Dynamic::element_bits = Dynamic::slot_bits = 0;
}

TEST(CssHtmlDetails, APseudoElementOfTheContentSlotHasAVersionOfItsOwnAndAnAfterChangeStyle) {
  Page m(kChains);
  uint64_t chain = 0, slot = 0, before = 0;
  ASSERT_EQ(gmark_cssom_document_computed_style_version(m.d(), m.handle("#a"), "::details-content::before", 25, &chain), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_computed_style_version(m.d(), m.handle("#a"), "::details-content", 17, &slot), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_computed_style_version(m.d(), m.handle("#a"), "::before", 8, &before), GMARK_CSS_OK);
  EXPECT_NE(chain, 0u);
  EXPECT_NE(chain, slot);
  EXPECT_NE(chain, before);
  set_attr(m.el("#a"), "lang", "en");
  ASSERT_EQ(m.sync(), GMARK_CSS_OK);
  uint64_t moved = 0;
  ASSERT_EQ(gmark_cssom_document_computed_style_version(m.d(), m.handle("#a"), "::details-content::before", 25, &moved), GMARK_CSS_OK);
  EXPECT_NE(moved, chain) << "its padding went with the language";
  EXPECT_EQ(chain_value(m, "#a", "::details-content::before", "padding-left"), "0px");
  GMARK_CSS_Computed_Style * after = nullptr;
  ASSERT_EQ(gmark_cssom_document_after_change_style(m.d(), m.handle("#a"), "::details-content::before", 25, &after), GMARK_CSS_OK);
  ASSERT_NE(after, nullptr);
  EXPECT_EQ(style_value(after, "font-size"), "30px");
  gmark_css_computed_free(after);
}

/* CSS Pseudo-Elements 4, "Highlight Inheritance": a highlight inherits from the same highlight of the parent in the flat tree, and the content of a details is in its content slot, so it
   inherits from `details::details-content::selection`, which inherits from `details::selection`. Chromium 156 answers each value here; Firefox 158 has no highlight inheritance (every
   ::selection without its own rule is `rgb(0, 0, 0)`). */
TEST(CssHtmlDetails, AHighlightOfTheContentInheritsThroughTheContentSlot) {
  Page m(kChains);
  EXPECT_EQ(m.pseudo("#c1", "::selection", "color"), "rgb(2, 2, 2)") << "through the slot's";
  EXPECT_EQ(m.pseudo("#c2", "::selection", "color"), "rgb(1, 1, 1)") << "the first summary is not in the slot";
  EXPECT_EQ(m.pseudo("#d1", "::selection", "color"), "rgb(3, 3, 3)") << "the slot's inherits from the details'";
  EXPECT_EQ(m.pseudo("#e1", "::selection", "background-color"), "rgb(5, 5, 5)");
  EXPECT_EQ(m.pseudo("#e1", "::selection", "color"), "rgb(4, 4, 4)") << "a highlight's color with no rule is the originating element's";
  EXPECT_EQ(m.pseudo("#c", "::selection", "color"), "rgb(1, 1, 1)");
  EXPECT_EQ(chain_value(m, "#c", "::details-content::selection", "color"), "rgb(2, 2, 2)");
  EXPECT_EQ(chain_value(m, "#d", "::details-content::selection", "color"), "rgb(3, 3, 3)");
  GMARK_CSS_Computed_Style * s = reinterpret_cast<GMARK_CSS_Computed_Style *>(0x1);
  GMARK_CSS_Computed_Style * parent = nullptr;
  ASSERT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle("#c"), nullptr, 0, &parent), GMARK_CSS_OK);
  EXPECT_EQ(gmark_cssom_document_computed_style_with_parents(m.d(), m.handle("#c"), "::details-content::selection", 28, parent, nullptr, &s), GMARK_CSS_E_INVALID)
      << "a highlight inherits down a chain of its own";
  EXPECT_EQ(s, reinterpret_cast<GMARK_CSS_Computed_Style *>(0x1));
  gmark_css_computed_free(parent);
}

/* The default summary with the parents of a caller's layout, as gmark_cssom_document_computed_style_with_parents() gives an element: `parent` for the details (for the summary) or the
   summary (for its marker), and the first line's inherited properties. */
TEST(CssHtmlDetails, TheDefaultSummaryTakesTheParentsOfTheCallersLayout) {
  Page m("<!DOCTYPE html><html><head><style>#a{color:blue;font-size:20px;--k:a}#p{color:green;font-size:12px;--k:p;direction:rtl}"
         "#l::first-line{color:rgb(7, 8, 9);font-size:40px}</style></head><body><details id=a></details><p id=p>p</p><p id=l>l</p></body></html>");
  GMARK_CSS_Computed_Style * parent = nullptr;
  GMARK_CSS_Computed_Style * line = nullptr;
  ASSERT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle("#p"), nullptr, 0, &parent), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle("#l"), "::first-line", 12, &line), GMARK_CSS_OK);
  ASSERT_NE(line, nullptr);
  GMARK_CSS_Computed_Style * s = nullptr;
  ASSERT_EQ(gmark_cssom_document_html_default_summary_style_with_parents(m.d(), m.handle("#a"), nullptr, 0, parent, nullptr, &s), GMARK_CSS_OK);
  ASSERT_NE(s, nullptr);
  EXPECT_EQ(style_value(s, "color"), "rgb(0, 128, 0)");
  EXPECT_EQ(style_value(s, "font-size"), "12px");
  EXPECT_EQ(custom_value(s, "--k"), "p");
  EXPECT_EQ(style_value(s, "display"), "list-item") << "its own cascade, whatever the parent";
  EXPECT_EQ(style_value(s, "list-style-type"), "disclosure-closed") << "the details' open state, not the parent's";
  GMARK_CSS_Computed_Style * marker = nullptr;
  ASSERT_EQ(gmark_cssom_document_html_default_summary_style_with_parents(m.d(), m.handle("#a"), "::marker", 8, s, nullptr, &marker), GMARK_CSS_OK);
  ASSERT_NE(marker, nullptr);
  EXPECT_EQ(style_value(marker, "color"), "rgb(0, 128, 0)") << "from the summary given";
  gmark_css_computed_free(marker);
  marker = nullptr;
  gmark_css_computed_free(s);
  s = nullptr;
  /* on the first line: the line's inherited properties, the details' custom properties and direction */
  ASSERT_EQ(gmark_cssom_document_html_default_summary_style_with_parents(m.d(), m.handle("#a"), nullptr, 0, nullptr, line, &s), GMARK_CSS_OK);
  ASSERT_NE(s, nullptr);
  EXPECT_EQ(style_value(s, "color"), "rgb(7, 8, 9)");
  EXPECT_EQ(style_value(s, "font-size"), "40px");
  EXPECT_EQ(custom_value(s, "--k"), "a");
  ASSERT_EQ(gmark_cssom_document_html_default_summary_style_with_parents(m.d(), m.handle("#a"), "::marker", 8, nullptr, line, &marker), GMARK_CSS_OK);
  ASSERT_NE(marker, nullptr);
  EXPECT_EQ(style_value(marker, "color"), "rgb(7, 8, 9)");
  EXPECT_EQ(custom_value(marker, "--k"), "a");
  gmark_css_computed_free(marker);
  marker = nullptr;
  gmark_css_computed_free(s);
  s = nullptr;
  ASSERT_EQ(gmark_cssom_document_html_default_summary_style_with_parents(m.d(), m.handle("#a"), nullptr, 0, parent, line, &s), GMARK_CSS_OK);
  ASSERT_NE(s, nullptr);
  EXPECT_EQ(style_value(s, "color"), "rgb(7, 8, 9)");
  EXPECT_EQ(custom_value(s, "--k"), "p");
  EXPECT_EQ(style_value(s, "direction"), "rtl") << "direction is never the line's";
  gmark_css_computed_free(s);
  s = nullptr;
  /* both NULL: gmark_cssom_document_html_default_summary_style() */
  GMARK_CSS_Computed_Style * plain = nullptr;
  ASSERT_EQ(gmark_cssom_document_html_default_summary_style_with_parents(m.d(), m.handle("#a"), nullptr, 0, nullptr, nullptr, &s), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_html_default_summary_style(m.d(), m.handle("#a"), nullptr, 0, &plain), GMARK_CSS_OK);
  ASSERT_NE(s, nullptr);
  ASSERT_NE(plain, nullptr);
  EXPECT_EQ(style_value(s, "color"), "rgb(0, 0, 255)");
  unsigned char h1[GMARK_CSS_COMPUTED_HASH_LENGTH], h2[GMARK_CSS_COMPUTED_HASH_LENGTH];
  ASSERT_EQ(gmark_css_computed_hash(s, h1), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_computed_hash(plain, h2), GMARK_CSS_OK);
  EXPECT_EQ(std::memcmp(h1, h2, sizeof h1), 0);
  gmark_css_computed_free(s);
  gmark_css_computed_free(plain);
  /* a style of another compute context */
  Page other("<!DOCTYPE html><html><body><p id=p>p</p></body></html>");
  GMARK_CSS_Computed_Style * foreign = nullptr;
  ASSERT_EQ(gmark_cssom_document_computed_style(other.d(), other.handle("#p"), nullptr, 0, &foreign), GMARK_CSS_OK);
  s = reinterpret_cast<GMARK_CSS_Computed_Style *>(0x1);
  EXPECT_EQ(gmark_cssom_document_html_default_summary_style_with_parents(m.d(), m.handle("#a"), nullptr, 0, foreign, nullptr, &s), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_html_default_summary_style_with_parents(m.d(), m.handle("#a"), "::marker", 8, nullptr, foreign, &s), GMARK_CSS_E_INVALID);
  EXPECT_EQ(s, reinterpret_cast<GMARK_CSS_Computed_Style *>(0x1)) << "written only on success";
  gmark_css_computed_free(foreign);
  gmark_css_computed_free(parent);
  gmark_css_computed_free(line);
}

/* Every allocation of the default summary's style and of the style of content under the slot is failed in turn, with the context of the document made: E_OOM, nothing written, no leak. */
TEST(CssHtmlDetails, AFailedAllocationIsOomAndLeavesNothingBehind) {
  for (const int what : {0, 1, 2, 3}) {
    const bool summary = what == 0;
    size_t failures = 0;
    for (size_t n = 1;; n++) {
      FaultAllocator fa;
      bool fired = false;
      {
        Cs m(kPage, nullptr, &fa.alloc);
        GMARK_CSS_Computed_Style * warm = nullptr;
        ASSERT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle("#b"), nullptr, 0, &warm), GMARK_CSS_OK);
        gmark_css_computed_free(warm);
        const void * h = m.handle(summary || what == 2 ? "#a" : "#a1");
        GMARK_CSS_Computed_Style * out = nullptr;
        fa.arm(n);
        /* the summary's marker; content under the slot; a chain on the slot; a highlight of content, which is made through the slot's */
        const GMARK_CSS_Status st = summary     ? gmark_cssom_document_html_default_summary_style(m.d(), h, "::marker", 8, &out)
                                    : what == 1 ? gmark_cssom_document_computed_style(m.d(), h, nullptr, 0, &out)
                                    : what == 2 ? gmark_cssom_document_computed_style(m.d(), h, "::details-content::marker", 25, &out)
                                                : gmark_cssom_document_computed_style(m.d(), h, "::selection", 11, &out);
        fa.disarm();
        fired = fa.failed;
        if (st != GMARK_CSS_OK) {
          failures++;
          EXPECT_EQ(st, GMARK_CSS_E_OOM) << n;
          EXPECT_EQ(out, nullptr) << n;
        }
        else {
          ASSERT_NE(out, nullptr);
          EXPECT_EQ(style_value(out, "color"), summary ? "rgb(0, 0, 255)" : what == 3 ? "currentcolor" : "rgb(255, 0, 0)") << "allocation " << n << " " << what;
        }
        gmark_css_computed_free(out);
      }
      EXPECT_TRUE(fa.live.empty()) << "a leak after failing allocation " << n;
      EXPECT_EQ(fa.bad_frees, 0u);
      if (!fired) {
        break;
      }
      ASSERT_LT(n, 20000u);
    }
    EXPECT_GT(failures, 3u) << what;
  }
}

}  // namespace
