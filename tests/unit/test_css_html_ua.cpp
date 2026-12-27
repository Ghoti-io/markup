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
 * The opt-in user-agent sheet of the HTML Standard's Rendering section (css_html_ua.h): the text and its pin, the parse of every kind (no parse error, and exactly the diagnostics the
 * pinned text is known to give), the opt-in on a CSSOM document, and the cascade it makes: `getComputedStyle()` of the same page with and without it, and with an author sheet over it.
 * The expected values are what the Rendering section's rules say (`display: none` for `head`, `display: block` for `div`, `margin-block: 1em` for `p`, `:heading(1)` is `2em`).
 */

#include <cctype>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../css_cascade_test_support.h"
#include "../css_synth_tree.h"
#include "../cssom_computed_test_support.h"

using namespace cc;

namespace {

const char * kPage =
    "<!DOCTYPE html><html><head><title id=t>t</title><style id=st>#ih{display:block}</style><script id=sc>1</script><meta id=m><link id=lk></head>"
    "<body id=bd><div id=d><p id=p>x</p><h1 id=h1>a</h1><h2 id=h2>b</h2><b id=bold>x</b><i id=ital>y</i>"
    "<ul id=ul><li id=li1>a<ul id=ul2><li id=li2>b<ul id=ul3><li id=li3>c</li></ul></li></ul></li></ul><ol id=ol><li id=oli>a</li></ol>"
    "<table id=tb><tbody id=tbody><tr id=tr><td id=td>x</td><th id=th>y</th></tr></tbody></table>"
    "<pre id=pre>x</pre><blockquote id=bq>q</blockquote><div id=hid hidden>h</div><div id=uf hidden=until-found>u</div><input id=ih type=hidden><span id=sp dir=rtl>s</span>"
    "<code id=code>c</code><form id=fm>f</form><li id=lone>l</li></div></body></html>";

/// The text of the diagnostics of a compiled sheet, one entry each: the kind and the declaration or rule as the sheet's text has it, up to its line end.
std::vector<std::string> diagnostics(GMARK_CSS_HTML_UA_Kind kind, const GMARK_CSS_Sheet * sheet) {
  std::vector<std::string> out;
  size_t length = 0;
  const char * text = gmark_css_html_ua_sheet_text(kind, &length);
  const size_t n = gmark_css_sheet_diagnostic_total(sheet);
  for (size_t i = 0; i < n; i++) {
    GMARK_CSS_Sheet_Diagnostic d;
    EXPECT_TRUE(gmark_css_sheet_diagnostic(sheet, i, &d));
    size_t end = d.span.offset;
    while (end < length && text[end] != '\n') {
      end++;
    }
    out.push_back(std::to_string(static_cast<int>(d.kind)) + " " + std::string(text + d.span.offset, end - d.span.offset));
  }
  return out;
}

bool is_hex(const char * s, size_t n) {
  if (std::strlen(s) != n) {
    return false;
  }
  for (size_t i = 0; i < n; i++) {
    if (!std::isxdigit(static_cast<unsigned char>(s[i])) || std::isupper(static_cast<unsigned char>(s[i]))) {
      return false;
    }
  }
  return true;
}

const GMARK_CSS_HTML_UA_Kind kKinds[] = {GMARK_CSS_HTML_UA_STANDARD, GMARK_CSS_HTML_UA_QUIRKS, GMARK_CSS_HTML_UA_ISO_8859_8, GMARK_CSS_HTML_UA_PRESENTATIONAL_HINTS,
                                         GMARK_CSS_HTML_UA_WIDGET_STATE, GMARK_CSS_HTML_UA_DETAILS_SHADOW,
                                         GMARK_CSS_HTML_UA_CSS_MODULES};

/* ---- the text and the pin -------------------------------------------------------------------------------------------------------------------------------- */

TEST(CssHtmlUa, TheTextOfEveryKindIsTheStandardsAndBeginsWithTheXhtmlNamespace) {
  for (GMARK_CSS_HTML_UA_Kind k : kKinds) {
    size_t length = 0;
    const char * text = gmark_css_html_ua_sheet_text(k, &length);
    ASSERT_NE(text, nullptr) << k;
    EXPECT_EQ(std::strlen(text), length) << k << ": terminated, with no NUL inside";
    if (k == GMARK_CSS_HTML_UA_DETAILS_SHADOW) {
      EXPECT_EQ(std::string(text).find("@namespace"), std::string::npos) << "the Standard writes none for the shadow tree";
      EXPECT_EQ(std::string(text, 13), ":host summary") << k;
    }
    else if (k == GMARK_CSS_HTML_UA_CSS_MODULES) {
      EXPECT_EQ(std::string(text).find("@namespace html \"http://www.w3.org/1999/xhtml\";\n@namespace svg \"http://www.w3.org/2000/svg\";\n@namespace math \"http://www.w3.org/1998/Math/MathML\";\n\n"), 0u) << "the drafts' rules are of HTML, of SVG, of MathML and of any element";
    }
    else {
      EXPECT_EQ(std::string(text, 44), "@namespace \"http://www.w3.org/1999/xhtml\";\n\n") << k;
    }
    EXPECT_EQ(text[length - 1], '\n') << k << ": ends with a line end";
    EXPECT_EQ(std::string(text).find('\r'), std::string::npos) << k;
    if (k != GMARK_CSS_HTML_UA_CSS_MODULES) {
      EXPECT_EQ(std::string(text).find("@namespace", 10), std::string::npos) << k << ": one namespace rule, which has to come before every other rule";
    }
    for (const char * markup : {"<!--", "</", "<span", "<a ", "<code", "&lt;", "&gt;", "&amp;"}) {
      EXPECT_EQ(std::string(text).find(markup), std::string::npos) << k << ": no markup or entity of the Standard's source is left: " << markup;
    }
  }
  size_t length = 7;
  EXPECT_EQ(gmark_css_html_ua_sheet_text(GMARK_CSS_HTML_UA_KIND_COUNT, &length), nullptr);
  EXPECT_EQ(length, 0u);
  EXPECT_EQ(gmark_css_html_ua_sheet_text(static_cast<GMARK_CSS_HTML_UA_Kind>(-1), nullptr), nullptr);
  EXPECT_EQ(gmark_css_html_ua_block_count(GMARK_CSS_HTML_UA_KIND_COUNT), 0u);
}

TEST(CssHtmlUa, TheBlocksOfEachKindAreTheNumberTheClassificationWasWrittenFor) {
  // tools/css/gen-html-ua-sheet.py EXPECTED: the 38 blocks of the Rendering section; the 38th, the shadow tree of `details`, is a kind of its own
  EXPECT_EQ(gmark_css_html_ua_block_count(GMARK_CSS_HTML_UA_STANDARD), 19u);
  EXPECT_EQ(gmark_css_html_ua_block_count(GMARK_CSS_HTML_UA_QUIRKS), 5u);
  EXPECT_EQ(gmark_css_html_ua_block_count(GMARK_CSS_HTML_UA_ISO_8859_8), 1u);
  EXPECT_EQ(gmark_css_html_ua_block_count(GMARK_CSS_HTML_UA_PRESENTATIONAL_HINTS), 6u);
  EXPECT_EQ(gmark_css_html_ua_block_count(GMARK_CSS_HTML_UA_WIDGET_STATE), 6u);
  EXPECT_EQ(gmark_css_html_ua_block_count(GMARK_CSS_HTML_UA_DETAILS_SHADOW), 1u);
  // tools/css/modules_ua_inventory.tsv: the rows of the CSS drafts that are in the sheet
  EXPECT_EQ(gmark_css_html_ua_block_count(GMARK_CSS_HTML_UA_CSS_MODULES), 20u);
}

/* css-page-3, "Page-margin boxes and default values": "user agents must behave as though the values in the following table were established by rules in the UA default style sheet". The
   sheet of the CSS modules has them as an `@page` rule of the user-agent origin, so the cascade of each margin box starts from them and an author's `@page` rule overrides them. Both
   properties are shorthands (`text-align` of Text 4, `vertical-align` of Inline 3), so their longhands are what is cascaded. */
TEST(CssHtmlUa, TheSheetOfTheCssModulesGivesEachPageMarginBoxItsDefaultAlignment) {
  Cs m("<!DOCTYPE html><html><head><style>@page { @bottom-center { text-align: left } }</style></head><body></body></html>");
  GMARK_CSS_Sheet * sheet = nullptr;
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_CSS_MODULES, &sheet, nullptr), GMARK_CSS_OK);
  const GMARK_CSS_Atrule_Set * set = nullptr;
  ASSERT_EQ(gmark_cssom_document_resource_rules(m.d(), 0, &set, nullptr), GMARK_CSS_OK);
  ASSERT_NE(set, nullptr);
  GMARK_CSS_Page_Context page;
  std::memset(&page, 0, sizeof page);
  auto value = [&](const char * box, const char * property) {
    cas::Set candidates(gmark_css_atrule_set_layers(set));
    EXPECT_EQ(gmark_css_atrule_set_page_candidates(set, &page, box, box ? std::strlen(box) : 0, candidates.s, nullptr), GMARK_CSS_OK);
    cas::Out out(candidates);
    return out.value(property);
  };
  const struct {
    const char * box, * align, * vertical;
  } table[] = {{"top-left-corner", "right", "middle"}, {"top-left", "left", "middle"}, {"top-center", "center", "middle"}, {"top-right", "right", "middle"},
      {"top-right-corner", "left", "middle"}, {"left-top", "center", "top"}, {"left-middle", "center", "middle"}, {"left-bottom", "center", "bottom"},
      {"right-top", "center", "top"}, {"right-middle", "center", "middle"}, {"right-bottom", "center", "bottom"}, {"bottom-left-corner", "right", "middle"},
      {"bottom-left", "left", "middle"}, {"bottom-right", "right", "middle"}, {"bottom-right-corner", "left", "middle"}};
  for (const auto & row : table) {
    EXPECT_EQ(value(row.box, "text-align-all"), row.align) << row.box;
    // `vertical-align` is a shorthand (Inline 3): `middle` is the alignment baseline, `top` and `bottom` the baseline shift
    const bool middle = std::string(row.vertical) == "middle";
    EXPECT_EQ(value(row.box, "alignment-baseline"), middle ? "middle" : "baseline") << row.box;
    EXPECT_EQ(value(row.box, "baseline-shift"), middle ? "0px" : row.vertical) << row.box;
  }
  EXPECT_EQ(value("bottom-center", "text-align-all"), "left") << "the author's rule wins over the user agent's";
  EXPECT_EQ(value("bottom-center", "alignment-baseline"), "middle") << "and leaves the rest of the user agent's";
  EXPECT_EQ(value(nullptr, "text-align-all"), "-") << "the page context itself has no default";
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(m.d(), sheet, nullptr), GMARK_CSS_OK);
  gmark_css_sheet_free(sheet);
}

TEST(CssHtmlUa, ThePinIsACommitAndTheHashOfTheFileItNames) {
  EXPECT_TRUE(is_hex(gmark_css_html_ua_commit(), 40)) << gmark_css_html_ua_commit();
  EXPECT_TRUE(is_hex(gmark_css_html_ua_source_sha256(), 64)) << gmark_css_html_ua_source_sha256();
}

TEST(CssHtmlUa, EachKindHoldsTheRulesTheStandardSaysAreExpectedForIt) {
  const auto has = [](GMARK_CSS_HTML_UA_Kind k, const char * needle) { return std::string(gmark_css_html_ua_sheet_text(k, nullptr)).find(needle) != std::string::npos; };
  EXPECT_TRUE(has(GMARK_CSS_HTML_UA_STANDARD, "area, base, basefont, datalist, head, link, meta, noembed,\nnoframes, param, rp, script, style, template, title {\n  display: none;"));
  EXPECT_TRUE(has(GMARK_CSS_HTML_UA_STANDARD, ":heading(1) { margin-block: 0.67em; font-size: 2.00em; }"));
  EXPECT_TRUE(has(GMARK_CSS_HTML_UA_STANDARD, "@media (scripting) {\n  noscript { display: none !important; }\n}"));
  EXPECT_FALSE(has(GMARK_CSS_HTML_UA_STANDARD, ":host summary")) << "the shadow tree of details belongs to no sheet of a document";
  EXPECT_TRUE(has(GMARK_CSS_HTML_UA_DETAILS_SHADOW, ":host([open]) summary {"));
  EXPECT_TRUE(has(GMARK_CSS_HTML_UA_STANDARD, "details::details-content { display: block; }\ndetails:not([open])::details-content { content-visibility: hidden; }"));
  EXPECT_FALSE(has(GMARK_CSS_HTML_UA_STANDARD, "pre[wrap]")) << "a presentational hint is not a user-agent rule";
  EXPECT_TRUE(has(GMARK_CSS_HTML_UA_PRESENTATIONAL_HINTS, "pre[wrap] { white-space: pre-wrap; }"));
  EXPECT_FALSE(has(GMARK_CSS_HTML_UA_STANDARD, "border-color: black")) << "the borders of a table with `rules` have the text's color in both browsers";
  EXPECT_TRUE(has(GMARK_CSS_HTML_UA_STANDARD, "thead, tbody, tfoot, tr { border-color: inherit; }"));
  EXPECT_TRUE(has(GMARK_CSS_HTML_UA_QUIRKS, "form { margin-block-end: 1em; }"));
  EXPECT_TRUE(has(GMARK_CSS_HTML_UA_QUIRKS, "li { list-style-position: inside; }"));
  EXPECT_TRUE(has(GMARK_CSS_HTML_UA_ISO_8859_8, "unicode-bidi: bidi-override;"));
  EXPECT_TRUE(has(GMARK_CSS_HTML_UA_WIDGET_STATE, "::picker(select)"));
  EXPECT_FALSE(has(GMARK_CSS_HTML_UA_STANDARD, "::picker(select)")) << "a rule conditioned on the state of the control is not unconditional";
}

/* ---- the parse --------------------------------------------------------------------------------------------------------------------------------------------- */

/* Every rule of every kind is given to the parser and the compile. The Standard's CSS has no parse error, and the whole of what this library does not take is one property: the pinned
   text writes `display-outside` for `br` and `wbr` (the Standard's own comment says "this also has bidi implications"), which is a name no CSS specification of the pin has, so the compile
   drops those two declarations as it drops any unknown property, and keeps them as diagnostics. Nothing else of the sheets is rejected: `:dir()`, `:heading()`, `:is()`, `:popover-open`,
   `::picker()`, `@media (scripting)`, `attr()` with a type, `calc-size()` and the rest are all supported, which the cascade tests below show for the ones they reach. */
TEST(CssHtmlUa, EverySheetParsesWithoutAParseErrorAndTheOnlyDiagnosticsAreTheKnownOnes) {
  for (GMARK_CSS_HTML_UA_Kind k : kKinds) {
    GMARK_CSS_Sheet * sheet = nullptr;
    GMARK_CSS_HTML_UA_Report r;
    ASSERT_EQ(gmark_css_html_ua_sheet_new(R(), k, nullptr, &sheet, &r), GMARK_CSS_OK) << k;
    EXPECT_EQ(r.status, GMARK_CSS_OK);
    EXPECT_EQ(r.parse_errors, 0u) << k;
    EXPECT_GT(r.rules, 0u) << k;
    EXPECT_EQ(r.rules, gmark_css_sheet_record_count(sheet));
    EXPECT_EQ(r.diagnostics, gmark_css_sheet_diagnostic_total(sheet));
    const std::vector<std::string> got = diagnostics(k, sheet);
    std::vector<std::string> want;
    if (k == GMARK_CSS_HTML_UA_STANDARD) {
      want = {std::to_string(static_cast<int>(GMARK_CSS_SHEET_DIAG_UNKNOWN_PROPERTY)) + " display-outside: newline; }",
              std::to_string(static_cast<int>(GMARK_CSS_SHEET_DIAG_UNKNOWN_PROPERTY)) + " display-outside: break-opportunity; }"};
      // the text after the property, up to the line end, is what the Standard wrote after it: a comment follows
      ASSERT_EQ(got.size(), 2u);
      for (size_t i = 0; i < 2; i++) {
        EXPECT_EQ(got[i].substr(0, want[i].size()), want[i]);
        EXPECT_NE(got[i].find("this also has bidi implications"), std::string::npos);
      }
    }
    else {
      EXPECT_TRUE(got.empty()) << "kind " << k << ": " << (got.empty() ? "" : got[0]);
    }
    gmark_css_sheet_free(sheet);
  }
}

/* Nothing is dropped silently: counting the complex selectors of each text apart from the compile (the top-level commas of every prelude that is not an at-rule's) gives 290, 9, 49, 203,
   21, 2 and 119 (the seventh the sheet of the CSS modules, 36 of them MathML Core's and 6 of its links), and the compiled sheets have a record for each of them but two. The two are the rules of `br` and `wbr`, whose only declaration is `display-outside`: a rule with no valid
   declaration has no record, and the diagnostics above say why. */
TEST(CssHtmlUa, EveryComplexSelectorOfTheTextIsARecordOfTheSheetExceptTheTwoRulesWhoseOnlyDeclarationWasDropped) {
  const size_t selectors[] = {290, 9, 49, 203, 21, 2, 119};
  const size_t emptied[] = {2, 0, 0, 0, 0, 0, 0};
  for (GMARK_CSS_HTML_UA_Kind k : kKinds) {
    GMARK_CSS_Sheet * sheet = nullptr;
    GMARK_CSS_HTML_UA_Report r;
    ASSERT_EQ(gmark_css_html_ua_sheet_new(R(), k, nullptr, &sheet, &r), GMARK_CSS_OK);
    EXPECT_EQ(r.rules + emptied[k], selectors[k]) << k;
    gmark_css_sheet_free(sheet);
  }
}

TEST(CssHtmlUa, TheMediaRuleOfTheHiddenElementsIsACondition) {
  GMARK_CSS_Sheet * sheet = nullptr;
  ASSERT_EQ(gmark_css_html_ua_sheet_new(R(), GMARK_CSS_HTML_UA_STANDARD, nullptr, &sheet, nullptr), GMARK_CSS_OK);
  bool conditional = false;
  for (size_t i = 0; i < gmark_css_sheet_record_count(sheet); i++) {
    GMARK_CSS_Sheet_Record rec;
    ASSERT_TRUE(gmark_css_sheet_record(sheet, i, &rec));
    if (rec.condition) {
      conditional = true;
    }
  }
  EXPECT_TRUE(conditional) << "@media (scripting) { noscript { ... } } is under a condition node, and is the only rule of the sheet that is";
  gmark_css_sheet_free(sheet);
}

TEST(CssHtmlUa, ABadArgumentIsInvalidAndLeavesTheOutputAlone) {
  GMARK_CSS_Sheet * sheet = reinterpret_cast<GMARK_CSS_Sheet *>(0x1);
  GMARK_CSS_HTML_UA_Report r;
  EXPECT_EQ(gmark_css_html_ua_sheet_new(nullptr, GMARK_CSS_HTML_UA_STANDARD, nullptr, &sheet, &r), GMARK_CSS_E_INVALID);
  EXPECT_EQ(r.status, GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_html_ua_sheet_new(R(), GMARK_CSS_HTML_UA_KIND_COUNT, nullptr, &sheet, &r), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_html_ua_sheet_new(R(), GMARK_CSS_HTML_UA_STANDARD, nullptr, nullptr, &r), GMARK_CSS_E_INVALID);
  EXPECT_EQ(sheet, reinterpret_cast<GMARK_CSS_Sheet *>(0x1));
}

/* ---- the opt-in ------------------------------------------------------------------------------------------------------------------------------------------------ */

TEST(CssHtmlUa, WithoutTheOptInAnHtmlElementHasTheInitialValuesOfEveryProperty) {
  Cs m(kPage);
  EXPECT_EQ(m.value("#t", "display"), "inline") << "the library ships no user-agent sheet unless it is asked for one";
  EXPECT_EQ(m.value("#d", "display"), "inline");
  EXPECT_EQ(m.value("#p", "margin-top"), "0px");
  EXPECT_EQ(m.value("#h1", "font-size"), "16px");
  EXPECT_EQ(m.value("#h1", "font-weight"), "400");
  EXPECT_EQ(m.value("#li1", "display"), "inline");
  EXPECT_EQ(m.value("#td", "display"), "inline");
}

/* In quirks mode the absolute-size keywords have another table at default font sizes under 16px, which Chromium 156 and Firefox 158 both give; `<font size>` is those keywords. The document's
   mode is the CSSOM configuration's. */
TEST(CssHtmlUa, TheSizeKeywordsFollowTheModeOfTheDocumentAndItsAnimations) {
  static GMARK_CSS_Environment env;
  static GMARK_CSS_Selector_Match_Options match;
  for (const bool quirks : {false, true}) {
    env = gmark_css_environment_default();
    env.default_font_size = 13;
    Layout layout;
    layout.timeline = true;
    Cs m("<!DOCTYPE html><html><head><style>@keyframes k{from,to{font-size:x-small}} #a{font-size:x-small} #s{font-size:small} #x{font-size:xxx-large}"
         "#k{animation:k 10s} #p::before{content:'p';font-size:small}</style></head><body><p id=a>x</p><p id=s>x</p><p id=x>x</p><p id=k>x</p><p id=p>x</p></body></html>",
         [quirks, &layout](GMARK_CSSOM_Config & c) {
           layout.install(c);
           match = *c.match_options;
           match.quirks = quirks;
           c.match_options = &match;
           c.quirks = quirks;
           c.environment = &env;
         });
    EXPECT_EQ(m.value("#a", "font-size"), quirks ? "9px" : "10px") << quirks;
    EXPECT_EQ(m.value("#s", "font-size"), quirks ? "10px" : "12px") << quirks;
    EXPECT_EQ(m.value("#x", "font-size"), quirks ? "40px" : "39px") << quirks;
    EXPECT_EQ(m.value("#k", "font-size"), quirks ? "9px" : "10px") << quirks << ": a keyword of a keyframe";
    Decl before = m.computed("#p", "::before");
    EXPECT_EQ(get(before.d, "font-size"), quirks ? "10px" : "12px") << quirks;
  }
}

/* A `style()` query computes its value with no style options: it is in the mode of the container's style, so `x-small` of a quirks document is the quirks `x-small`. */
TEST(CssHtmlUa, AStyleQueryComputesItsValueInTheModeOfTheDocument) {
  static GMARK_CSS_Environment env;
  static GMARK_CSS_Selector_Match_Options match;
  for (const bool quirks : {false, true}) {
    env = gmark_css_environment_default();
    env.default_font_size = 13;
    Cs m("<!DOCTYPE html><html><head><style>.c{font-size:9px} @container style(font-size: x-small) { #a{--hit: yes} }</style></head><body><div class=c><p id=a>x</p></div></body></html>",
         [quirks](GMARK_CSSOM_Config & c) {
           match = *c.match_options;
           match.quirks = quirks;
           c.match_options = &match;
           c.quirks = quirks;
           c.environment = &env;
         });
    GMARK_CSS_Container_Interface ci;
    ASSERT_EQ(gmark_cssom_document_container_interface(m.d(), &ci), GMARK_CSS_OK);
    GMARK_CSS_Conditions_Options co = gmark_css_conditions_options_default();
    co.element_interface = gmark_css_markup_interface(m.page->adapter);
    co.container = &ci;
    GMARK_CSS_Conditions * conditions = nullptr;
    ASSERT_EQ(gmark_css_conditions_new(R(), &co, &conditions), GMARK_CSS_OK);
    ASSERT_EQ(gmark_cssom_document_set_conditions(m.d(), conditions, nullptr), GMARK_CSS_OK);
    gmark_css_conditions_free(conditions);
    /* 9px is `x-small` in quirks mode at 13px, and 10px in standards mode */
    EXPECT_EQ(m.value("#a", "--hit"), quirks ? "yes" : "") << quirks;
  }
}

/* The sheet of the CSS modules' rules. The values of `::marker`, of the SVG `transform-origin` and of the `writing-mode` attribute are those Chromium 156 and Firefox 158 give with
   their own sheets; neither implements `initial-letter-align`, and neither sets `user-select` on `button`, which CSS UI 4 asks for. */
TEST(CssHtmlUa, TheSheetOfTheCssModulesMakesWhatTheDraftsSayAUserAgentsSheetHas) {
  Cs m("<!DOCTYPE html><html><body><ul style='text-transform:uppercase;white-space:normal'><li id=li>x</li></ul>"
       "<button id=btn>b</button><meter id=mt></meter><progress id=pg></progress><select id=sel></select><textarea id=ta></textarea><ins id=ins>i</ins>"
       "<p lang=ja id=ja>x</p><p lang=zh-Hant id=zh>x</p><p lang=hi id=hi>x</p><p lang=hi-Latn id=hl>x</p><p lang=en id=en>x</p>"
       "<svg id=s><rect id=r /><svg id=s2></svg><foreignObject id=fo><svg id=s3></svg></foreignObject><text id=tx writing-mode=tb>t</text><text id=tl writing-mode=lr>t</text></svg></body></html>");
  Decl before = m.computed("#li", "::marker");
  EXPECT_EQ(get(before.d, "white-space"), "normal") << "no sheet of the library's is registered";
  GMARK_CSS_Sheet * sheet = nullptr;
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_CSS_MODULES, &sheet, nullptr), GMARK_CSS_OK);
  Decl marker = m.computed("#li", "::marker");
  EXPECT_EQ(get(marker.d, "unicode-bidi"), "isolate");
  EXPECT_EQ(get(marker.d, "font-variant-numeric"), "tabular-nums");
  EXPECT_EQ(get(marker.d, "white-space"), "pre");
  EXPECT_EQ(get(marker.d, "text-transform"), "none");
  EXPECT_EQ(m.value("#li", "text-transform"), "uppercase") << "the marker's, not the list item's";
  /* css-gcpm-3's: the call is "styled as a superscripted number" by its example, the marker is inside. */
  Decl call = m.computed("#li", "::footnote-call");
  EXPECT_EQ(get(call.d, "content"), "counter(footnote)");
  EXPECT_EQ(get(call.d, "font-variant-position"), "super");
  Decl note = m.computed("#li", "::footnote-marker");
  EXPECT_EQ(get(note.d, "content"), "counter(footnote) \". \"");
  EXPECT_EQ(get(note.d, "list-style-position"), "inside");
  Decl spelling = m.computed("#li", "::spelling-error");
  EXPECT_EQ(get(spelling.d, "text-decoration-line"), "spelling-error") << "inherited down the highlight tree from the root";
  Decl grammar = m.computed("#li", "::grammar-error");
  EXPECT_EQ(get(grammar.d, "text-decoration-line"), "grammar-error");
  for (const char * id : {"#btn", "#mt", "#pg", "#sel"}) {
    EXPECT_EQ(m.value(id, "user-select"), "none") << id;
  }
  EXPECT_EQ(m.value("#ta", "user-select"), "auto");
  EXPECT_EQ(m.value("#ins", "text-decoration-skip-ink"), "auto") << "the unvetted rule of CSS Text Decoration is not in the sheet";
  EXPECT_EQ(m.value("#ja", "initial-letter-align"), "ideographic");
  EXPECT_EQ(m.value("#zh", "initial-letter-align"), "ideographic");
  EXPECT_EQ(m.value("#hi", "initial-letter-align"), "hanging");
  EXPECT_EQ(m.value("#hl", "initial-letter-align"), "alphabetic") << "the script tag overrides the language";
  EXPECT_EQ(m.value("#en", "initial-letter-align"), "alphabetic");
  for (const char * id : {"#r", "#s2", "#fo", "#tx"}) {
    EXPECT_EQ(m.value(id, "transform-origin"), "0px 0px") << id;
  }
  for (const char * id : {"#s", "#s3", "#li"}) {
    EXPECT_EQ(m.value(id, "transform-origin"), "50% 50%") << id << ": it has a CSS layout box";
  }
  EXPECT_EQ(m.value("#tx", "writing-mode"), "vertical-rl");
  EXPECT_EQ(m.value("#tl", "writing-mode"), "horizontal-tb");
  /* CSS Color Adjust 1: "In order to not break SVG content, UAs are expected to add the following rules to their UA style sheet: svg|svg { forced-color-adjust: preserve-parent-color; }
     svg|foreignObject { forced-color-adjust: auto; }" (the value inherits, so the svg's children have it too, and `auto` is the initial value) */
  EXPECT_EQ(m.value("#s", "forced-color-adjust"), "preserve-parent-color");
  EXPECT_EQ(m.value("#r", "forced-color-adjust"), "preserve-parent-color");
  EXPECT_EQ(m.value("#fo", "forced-color-adjust"), "auto");
  EXPECT_EQ(m.value("#s3", "forced-color-adjust"), "preserve-parent-color") << "an svg inside a foreignObject is an svg again";
  EXPECT_EQ(m.value("#li", "forced-color-adjust"), "auto");
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(m.d(), sheet, nullptr), GMARK_CSS_OK);
  gmark_css_sheet_free(sheet);
}

/* CSS Tables 3 has `thead, tfoot { break-inside: avoid }` in its sheet for every medium. On screen both browsers compute `auto`, and while printing Chromium 159 computes `avoid` (Firefox 162
   `auto`), so the sheet has it for print alone. The medium changes under a live document, and no sheet is compiled again for it. */
/* The Standard's sheet says `sub, sup { line-height: normal; font-size: smaller; }`. In Chromium 159 and Firefox 162 a sub or sup has the line height of the text around it, so the rule here has the
   font size alone. */
TEST(CssHtmlUa, ASubscriptOrSuperscriptInheritsTheLineHeightAndHasASmallerFont) {
  Cs m("<!DOCTYPE html><html><head><style>#d { font-size: 20px; line-height: 10px } #n { line-height: 1.5 } #a sub { line-height: normal }</style></head><body>"
       "<div id=d>x<sub id=b>2</sub><sup id=p>2</sup></div><div id=n>x<sub id=c>2</sub></div><div id=a>x<sub id=e>2</sub></div><div>x<sup id=f>2</sup></div></body></html>");
  GMARK_CSS_Sheet * standard = nullptr;
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_STANDARD, &standard, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#b", "line-height"), "10px");
  EXPECT_EQ(m.value("#p", "line-height"), "10px");
  EXPECT_NE(m.value("#c", "line-height"), "normal") << "a number is inherited as a number";
  EXPECT_EQ(m.value("#e", "line-height"), "normal") << "the author's";
  EXPECT_EQ(m.value("#f", "line-height"), "normal") << "the initial value, inherited";
  EXPECT_NE(m.value("#b", "font-size"), "20px") << "font-size: smaller stays";
  EXPECT_EQ(m.value("#b", "vertical-align"), "sub");
  EXPECT_EQ(m.value("#p", "vertical-align"), "super");
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(m.d(), standard, nullptr), GMARK_CSS_OK);
  gmark_css_sheet_free(standard);
}

TEST(CssHtmlUa, TheHeaderAndFooterOfATableAvoidABreakInsideWhilePrintingUnlessTheAuthorSaysAuto) {
  Cs m("<!DOCTYPE html><html><head><style>#h2, #f2 { break-inside: auto }</style></head><body><table><thead id=h><tr><th>a</th></tr></thead><tbody id=b><tr id=r><td>x</td></tr></tbody>"
       "<tfoot id=f><tr><td>c</td></tr></tfoot></table><table><thead id=h2><tr><th>a</th></tr></thead><tfoot id=f2><tr><td>c</td></tr></tfoot></table></body></html>");
  auto medium = [&](GMARK_CSS_Medium which) {
    GMARK_CSS_Media_Environment env = gmark_css_media_environment_default(nullptr);
    env.medium = which;
    GMARK_CSS_Conditions_Options co = gmark_css_conditions_options_default();
    co.media = &env;
    GMARK_CSS_Conditions * conditions = nullptr;
    ASSERT_EQ(gmark_css_conditions_new(R(), &co, &conditions), GMARK_CSS_OK);
    ASSERT_EQ(gmark_cssom_document_set_conditions(m.d(), conditions, nullptr), GMARK_CSS_OK);
    gmark_css_conditions_free(conditions);
  };
  GMARK_CSS_Sheet * standard = nullptr;
  GMARK_CSS_Sheet * modules = nullptr;
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_STANDARD, &standard, nullptr), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_CSS_MODULES, &modules, nullptr), GMARK_CSS_OK);
  Decl live = m.computed("#h");
  for (const char * id : {"#h", "#f", "#h2", "#f2", "#b", "#r"}) {
    EXPECT_EQ(m.value(id, "break-inside"), "auto") << id << " on screen, the document's first medium";
  }
  for (int again = 0; again < 2; again++) {
    medium(GMARK_CSS_MEDIUM_PRINT);
    EXPECT_EQ(m.value("#h", "break-inside"), "avoid");
    EXPECT_EQ(m.value("#f", "break-inside"), "avoid");
    EXPECT_EQ(get(live.d, "break-inside"), "avoid") << "a declaration taken on screen is live";
    for (const char * id : {"#h2", "#f2"}) {
      EXPECT_EQ(m.value(id, "break-inside"), "auto") << id << ": the author's";
    }
    for (const char * id : {"#b", "#r"}) {
      EXPECT_EQ(m.value(id, "break-inside"), "auto") << id << ": neither a header nor a footer, and the property does not inherit";
    }
    medium(GMARK_CSS_MEDIUM_SCREEN);
    for (const char * id : {"#h", "#f", "#h2", "#f2"}) {
      EXPECT_EQ(m.value(id, "break-inside"), "auto") << id << " on screen again";
    }
    EXPECT_EQ(get(live.d, "break-inside"), "auto");
  }
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(m.d(), modules, nullptr), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(m.d(), standard, nullptr), GMARK_CSS_OK);
  gmark_css_sheet_free(modules);
  gmark_css_sheet_free(standard);
}

/* CSS Positioned Layout 4: "User agents should contain the following rules in a UA-level style sheet: ::backdrop { position: fixed; inset: 0; }" and "User agents must have the following rule
   in their UA stylesheet: * { overlay: none !important; }" (no author or user sets overlay). CSS Overflow 5, recommended: "::scroll-marker-group { contain: size !important; }". */
TEST(CssHtmlUa, TheSheetOfTheCssModulesHasTheRulesOfTheTopLayerAndOfScrollMarkerGroups) {
  Cs m("<!DOCTYPE html><html><head><style>#d { overlay: auto !important } #d::scroll-marker-group { contain: none }</style></head><body><dialog id=d open>x</dialog></body></html>");
  EXPECT_EQ(get(m.computed("#d", "::backdrop").d, "position"), "absolute") << "no sheet of the library's is registered: the top layer's styling alone";
  EXPECT_EQ(get(m.computed("#d", "::backdrop").d, "top"), "auto");
  GMARK_CSS_Sheet * sheet = nullptr;
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_CSS_MODULES, &sheet, nullptr), GMARK_CSS_OK);
  Decl backdrop = m.computed("#d", "::backdrop");
  EXPECT_EQ(get(backdrop.d, "position"), "fixed");
  for (const char * side : {"top", "right", "bottom", "left"}) {
    EXPECT_EQ(get(backdrop.d, side), "0px") << side;
  }
  EXPECT_EQ(m.value("#d", "overlay"), "none") << "the author's is under the user agent's";
  EXPECT_EQ(get(m.computed("#d", "::scroll-marker-group").d, "contain"), "size");
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(m.d(), sheet, nullptr), GMARK_CSS_OK);
  gmark_css_sheet_free(sheet);
}

/* CSS Overflow 5: a scroll marker has "a default style like the HTML <a> element": the color and the underline of a link, which an author's declaration replaces. */
TEST(CssHtmlUa, AScrollMarkerIsStyledAsALink) {
  Cs m("<!DOCTYPE html><html><head><style>#e::scroll-marker { color: red }</style></head><body><div id=d>x</div><div id=e>x</div><a id=a href=#d>x</a></body></html>");
  const std::string column = "::column::scroll-marker";
  bool declared = true;
  ASSERT_EQ(gmark_cssom_document_pseudo_element_declared(m.d(), m.handle("#d"), column.data(), column.size(), &declared), GMARK_CSS_OK);
  EXPECT_FALSE(declared);
  for (GMARK_CSS_HTML_UA_Kind k : {GMARK_CSS_HTML_UA_STANDARD, GMARK_CSS_HTML_UA_CSS_MODULES}) {
    ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), k, nullptr, nullptr), GMARK_CSS_OK);
  }
  /* (getComputedStyle() takes one pseudo-element, so the column's is asked whether a rule reaches it.) */
  ASSERT_EQ(gmark_cssom_document_pseudo_element_declared(m.d(), m.handle("#d"), column.data(), column.size(), &declared), GMARK_CSS_OK);
  EXPECT_TRUE(declared);
  EXPECT_EQ(get(m.computed("#d", "::scroll-marker").d, "color"), get(m.computed("#a").d, "color"));
  EXPECT_EQ(get(m.computed("#d", "::scroll-marker").d, "text-decoration-line"), "underline");
  EXPECT_EQ(get(m.computed("#e", "::scroll-marker").d, "color"), "rgb(255, 0, 0)");
}

/* CSS Text 4, "Default UA Stylesheet" (informative): preformatted text is set on its character grid, whatever it inherits. The appendix's rule for `textarea` is left out: its white space computes as declared. */
TEST(CssHtmlUa, TheSheetOfTheCssModulesKeepsTheGridOfPreformattedText) {
  Cs m("<!DOCTYPE html><html><head><style>body { text-autospace: normal; text-spacing-trim: trim-start; hanging-punctuation: first } textarea { white-space: break-spaces }</style></head>"
       "<body><p id=p>x</p><pre id=pre>x</pre><code id=code>x</code><textarea id=t></textarea></body></html>");
  EXPECT_EQ(m.value("#pre", "text-autospace"), "normal") << "no sheet of the library's is registered";
  GMARK_CSS_Sheet * sheet = nullptr;
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_CSS_MODULES, &sheet, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#p", "text-autospace"), "normal");
  for (const char * id : {"#pre", "#code"}) {
    EXPECT_EQ(m.value(id, "text-autospace"), "no-autospace") << id;
    EXPECT_EQ(m.value(id, "text-spacing-trim"), "space-all") << id;
  }
  EXPECT_EQ(m.value("#pre", "hanging-punctuation"), "none");
  EXPECT_EQ(m.value("#code", "hanging-punctuation"), "first");
  EXPECT_EQ(m.value("#t", "white-space-collapse"), "break-spaces");
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(m.d(), sheet, nullptr), GMARK_CSS_OK);
  gmark_css_sheet_free(sheet);
}

/* CSS View Transitions 2, "User Agent Stylesheet": the global view transition style sheet is a user-agent origin sheet, so the root element is the "root" of every transition, and the
   pseudo-element tree is laid out and animated as the sheet says. Chromium 156 and Firefox 158 both compute `view-transition-name: root` for the root element and `none` for the others. */
TEST(CssHtmlUa, TheSheetOfTheCssModulesHoldsTheGlobalViewTransitionStyleSheet) {
  Cs m("<!DOCTYPE html><html id=h><body><div id=d></div><svg id=s></svg></body></html>");
  EXPECT_EQ(m.value("#h", "view-transition-name"), "none") << "no sheet of the library's is registered";
  GMARK_CSS_Sheet * sheet = nullptr;
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_CSS_MODULES, &sheet, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#h", "view-transition-name"), "root");
  EXPECT_EQ(m.value("#d", "view-transition-name"), "none");
  EXPECT_EQ(m.value("#s", "view-transition-name"), "none");
  Decl tree = m.computed("#h", "::view-transition");
  EXPECT_EQ(get(tree.d, "position"), "absolute");
  EXPECT_EQ(get(tree.d, "top"), "0px");
  Decl group = m.computed("#h", "::view-transition-group(root)");
  EXPECT_EQ(get(group.d, "position"), "absolute");
  EXPECT_EQ(get(group.d, "left"), "0px");
  EXPECT_EQ(get(group.d, "animation-duration"), "0.25s");
  EXPECT_EQ(get(group.d, "animation-fill-mode"), "both");
  Decl old = m.computed("#h", "::view-transition-old(root)");
  EXPECT_EQ(get(old.d, "display"), "block");
  EXPECT_EQ(get(old.d, "width"), "100%");
  EXPECT_EQ(get(old.d, "height"), "auto");
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(m.d(), sheet, nullptr), GMARK_CSS_OK);
  gmark_css_sheet_free(sheet);
  EXPECT_EQ(m.value("#h", "view-transition-name"), "none");
}

/* The rest of MathML Core's appendix "User Agent Stylesheet": the `math` root's font and `math-style` (math.css), `font-size: math` on every MathML element (universal.css) with the `math-depth`
   and `math-style` of the children of fractions, radicals and scripts (mfrac.css, radicals.css, scripts.css), `font-size: inherit` for an accent, the `math-shift` of the lowered children,
   `text-transform: math-auto` for `mi`, the border and background of `merror`, `visibility: hidden` for `mphantom` and the padding and alignment of `mtd`. ms-legacy.css, which the page
   includes in its section on `ms` as rules an author can add, is not in the sheet. Without the font's MATH constants a level is 0.71 (the sizes are marked as assumed, which
   test_css_font_size_math.cpp covers). Chromium 156 computes every value here but two that the library does not compute the same: `mtd`'s `text-align` (it gives `-webkit-center`,
   Firefox 158 `-moz-center`, for the page's `center`) and its `padding-top` (0.5ex of the font that Chromium had; without one CSS Values 4 assumes an ex of 0.5em). Firefox 158 takes the
   sizes, levels and styles of fractions, radicals and scripts and the `merror` and `mphantom` rules, but not `text-transform: math-auto` or `mtd`'s padding, and it gives the over-script
   of a `mover` with no `accent` attribute the size of an accent (level 0, 100px), from the operator dictionary, where the page's sheet gives it level 1. */
TEST(CssHtmlUa, TheSheetOfTheCssModulesHasMathMLCoresFontSizesLevelsStylesAndTheRestOfItsAppendix) {
  Cs m("<!DOCTYPE html><html><body><div style='font-size:100px'><math id=m><mfrac id=fr><mi id=num>a</mi><mn id=den>2</mn></mfrac>"
       "<msup id=sp><mi id=base>x</mi><mn id=sup>2</mn></msup><msub><mi>y</mi><mn id=sub>1</mn></msub><mroot><mi id=rb>z</mi><mn id=ri>3</mn></mroot><msqrt id=sq><mi>w</mi></msqrt>"
       "<msup><mi>q</mi><msup><mi>r</mi><mn id=sup2>2</mn></msup></msup><mover accent=true><mi id=ab>a</mi><mo id=ac>^</mo></mover><mover><mi>a</mi><mo id=nac>^</mo></mover>"
       "<merror id=er><mi>e</mi></merror><mphantom id=ph><mi>p</mi></mphantom><mtable id=tb><mtr id=tr><mtd id=td><mi>t</mi></mtd></mtr></mtable>"
       "<mmultiscripts><mi>m</mi><mn id=ms1>1</mn><mn id=ms2>2</mn><mprescripts/><mn id=mp1>3</mn><mn id=mp2>4</mn></mmultiscripts><ms id=ms>s</ms></math>"
       "<math id=mb display=block><mfrac><mi id=bnum>a</mi><mn>1</mn></mfrac></math></div></body></html>");
  EXPECT_EQ(m.value("#num", "font-size"), "100px") << "no sheet of the library's is registered";
  GMARK_CSS_Sheet * sheet = nullptr;
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_CSS_MODULES, &sheet, nullptr), GMARK_CSS_OK);
  struct Row {
    const char * id;
    const char * font_size;
    const char * depth;
    const char * style;
    const char * shift;
  } rows[] = {
      {"#m", "100px", "0", "compact", "normal"},     {"#mb", "100px", "0", "normal", "normal"},     {"#fr", "100px", "0", "compact", "normal"},
      {"#num", "71px", "1", "compact", "normal"},    {"#den", "71px", "1", "compact", "compact"},   {"#base", "100px", "0", "compact", "normal"},
      {"#sup", "71px", "1", "compact", "normal"},    {"#sub", "71px", "1", "compact", "compact"},   {"#rb", "100px", "0", "compact", "compact"},
      {"#ri", "50.41px", "2", "compact", "compact"}, {"#sup2", "50.41px", "2", "compact", "normal"}, {"#ab", "100px", "0", "compact", "compact"},
      {"#ac", "100px", "1", "compact", "normal"},    {"#nac", "71px", "1", "compact", "normal"},    {"#td", "100px", "0", "compact", "normal"},
      {"#bnum", "100px", "0", "compact", "normal"},  {"#ms1", "71px", "1", "compact", "compact"},   {"#mp1", "71px", "1", "compact", "compact"},
      {"#mp2", "71px", "1", "compact", "normal"},    {"#tb", "100px", "0", "compact", "normal"},
  };
  for (const Row & r : rows) {
    EXPECT_EQ(m.value(r.id, "font-size"), r.font_size) << r.id;
    EXPECT_EQ(m.value(r.id, "math-depth"), r.depth) << r.id;
    EXPECT_EQ(m.value(r.id, "math-style"), r.style) << r.id;
    EXPECT_EQ(m.value(r.id, "math-shift"), r.shift) << r.id;
  }
  EXPECT_EQ(m.value("#m", "font-family"), "math");
  EXPECT_EQ(m.value("#m", "direction"), "ltr");
  EXPECT_EQ(m.value("#m", "line-height"), "normal");
  EXPECT_EQ(m.value("#m", "font-weight"), "400");
  EXPECT_EQ(m.value("#base", "text-transform"), "math-auto");
  EXPECT_EQ(m.value("#den", "text-transform"), "none");
  EXPECT_EQ(m.value("#er", "border-top-style"), "solid");
  EXPECT_EQ(m.value("#er", "border-top-width"), "1px");
  EXPECT_EQ(m.value("#er", "border-top-color"), "rgb(255, 0, 0)");
  EXPECT_EQ(m.value("#er", "background-color"), "rgb(255, 255, 224)");
  EXPECT_EQ(m.value("#ph", "visibility"), "hidden");
  EXPECT_EQ(m.value("#td", "text-align"), "center");
  EXPECT_EQ(m.value("#td", "padding-top"), "25px") << "0.5ex, an ex being 0.5em without a font";
  EXPECT_EQ(m.value("#td", "padding-left"), "40px");
  EXPECT_EQ(m.value("#fr", "padding-left"), "1px");
  EXPECT_EQ(m.value("#sq", "display"), "block math");
  EXPECT_EQ(m.value("#ms", "content"), "normal") << "ms-legacy.css is an author's example";
  EXPECT_EQ(m.value("#ms", "font-size"), "100px");
  size_t length = 0;
  const std::string text = gmark_css_html_ua_sheet_text(GMARK_CSS_HTML_UA_CSS_MODULES, &length);
  EXPECT_EQ(text.find("lquote"), std::string::npos);
  EXPECT_NE(text.find("math|mmultiscripts > math|mprescripts ~ math|*:nth-child(even) {\n  math-shift: inherit;\n}"), std::string::npos) << "the last rule of the appendix";
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(m.d(), sheet, nullptr), GMARK_CSS_OK);
  gmark_css_sheet_free(sheet);
  EXPECT_EQ(m.value("#num", "font-size"), "100px");
}

/* No text gives a MathML link a color. Firefox 162 gives it the link color and the pointer and no underline; Chromium 159 has no MathML links. */
TEST(CssHtmlUa, TheSheetOfTheCssModulesGivesAMathMLLinkTheColorAndTheCursorOfALink) {
  Cs m("<!DOCTYPE html><html><body><math><a id=a href='/x'><mi id=i>x</mi></a><a id=n><mi>y</mi></a><mrow id=r href='/x'></mrow></math><a id=h href='/x'>z</a></body></html>");
  GMARK_CSS_Sheet * sheet = nullptr;
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_CSS_MODULES, &sheet, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#a", "color"), "linktext");
  EXPECT_EQ(m.value("#i", "color"), "linktext");
  EXPECT_EQ(m.value("#a", "cursor"), "pointer");
  EXPECT_EQ(m.value("#a", "text-decoration-line"), "none");
  EXPECT_EQ(m.value("#n", "color"), "canvastext");
  EXPECT_EQ(m.value("#r", "color"), "canvastext");
  EXPECT_EQ(m.value("#h", "color"), "canvastext") << "an HTML link is the standard sheet's";
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(m.d(), sheet, nullptr), GMARK_CSS_OK);
  gmark_css_sheet_free(sheet);
}

/* MathML Core's appendix "User Agent Stylesheet" (its includes universal.css, math.css, semantics.css, maction.css, mtable.css, mtr.css and mtd.css): `block math` for every MathML element,
   `inline math` for the `math` root and `block math` with `display="block"`, `inline-table`, `table-row` and `table-cell` for `mtable`, `mtr` and `mtd`, `none` for all but the first child of
   `maction` and `semantics`, and `writing-mode: horizontal-tb !important` on all of them. Chromium 156 computes the same (its `math` root is `math`, an `mtable` is a `table` there, since it
   blockifies the children of a math box, which the page does not say); Firefox 158 computes `inline` for all and does not take the values. */
TEST(CssHtmlUa, TheSheetOfTheCssModulesGivesMathMLElementsTheirDisplayAndHorizontalWritingMode) {
  Cs m("<!DOCTYPE html><html><body>"
       "<math id=m><mrow id=r style='writing-mode:vertical-rl'><mi id=i>x</mi></mrow><mtable id=tb><mtr id=tr><mtd id=td><mi>a</mi></mtd></mtr></mtable>"
       "<maction id=ma><mi id=ma1>a</mi><mi id=ma2>b</mi><mi id=ma3>c</mi></maction><semantics id=se><mi id=s1>a</mi><annotation id=an>t</annotation></semantics><foo id=unk></foo></math>"
       "<math id=m2 display=block></math><math id=m3 display=BLOCK></math><math id=m4 display=inline></math><math id=m5 display=foo></math>"
       "<div id=d style='writing-mode:vertical-rl'></div></body></html>");
  EXPECT_EQ(m.value("#m", "display"), "inline") << "no sheet of the library's is registered";
  GMARK_CSS_Sheet * sheet = nullptr;
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_CSS_MODULES, &sheet, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#m", "display"), "math");
  for (const char * id : {"#r", "#i", "#ma", "#ma1", "#se", "#s1", "#unk"}) {
    EXPECT_EQ(m.value(id, "display"), "block math") << id;
  }
  EXPECT_EQ(m.value("#tb", "display"), "inline-table");
  EXPECT_EQ(m.value("#tr", "display"), "table-row");
  EXPECT_EQ(m.value("#td", "display"), "table-cell");
  EXPECT_EQ(m.value("#ma2", "display"), "none");
  EXPECT_EQ(m.value("#ma3", "display"), "none");
  EXPECT_EQ(m.value("#an", "display"), "none");
  EXPECT_EQ(m.value("#m2", "display"), "block math");
  EXPECT_EQ(m.value("#m3", "display"), "block math") << "ASCII case-insensitively";
  EXPECT_EQ(m.value("#m4", "display"), "math");
  EXPECT_EQ(m.value("#m5", "display"), "math") << "an invalid value is inline";
  EXPECT_EQ(m.value("#r", "writing-mode"), "horizontal-tb") << "an !important rule of the user-agent origin beats the author's style attribute";
  EXPECT_EQ(m.value("#d", "writing-mode"), "vertical-rl") << "only MathML elements";
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(m.d(), sheet, nullptr), GMARK_CSS_OK);
  gmark_css_sheet_free(sheet);
  EXPECT_EQ(m.value("#r", "writing-mode"), "vertical-rl");
}

/* CSS Ruby 1, Appendix A.1, beside the Rendering section's `ruby`, `rt` and `rp` rules. Firefox 158.0.1 gives the same for `rb`, `rt` and `rtc` but for the zh-TW annotation inside a container,
   which it makes smaller again; Chromium 156.0.8078.47 has the font size of `rt` alone. */
TEST(CssHtmlUa, TheSheetOfTheCssModulesRendersRubyMarkupAsRubyLayout) {
  const char * html = "<!DOCTYPE html><html><body><p style='font-size:20px'><ruby id=ruby>x<rp id=rp>(</rp><rb id=rb>b</rb><rt id=rt>t</rt><rbc id=rbc></rbc>"
      "<rtc id=rtc><rt id=in>u</rt></rtc></ruby></p><p lang=zh-TW style='font-size:20px'><ruby>x<rt id=tw>t</rt><rtc id=twc><rt id=twin>u</rt></rtc></ruby></p>"
      "<p lang=zh-Hant-TW style='font-size:20px'><ruby>x<rt id=hant>t</rt></ruby></p><p lang=zh-Hanb style='font-size:20px'><ruby>x<rt id=hanb>t</rt></ruby></p></body></html>";
  Cs m(html);
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_STANDARD, nullptr, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#rt", "display"), "ruby-text") << "the Rendering section";
  EXPECT_EQ(m.value("#rb", "display"), "inline");
  EXPECT_EQ(m.value("#rt", "font-size"), "20px") << "the Rendering section gives no size";
  GMARK_CSS_Sheet * sheet = nullptr;
  GMARK_CSSOM_Outcome o{};
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_CSS_MODULES, &sheet, &o), GMARK_CSS_OK);
  const struct {
    const char * id;
    const char * display;
  } displays[] = {{"#ruby", "ruby"}, {"#rp", "none"}, {"#rb", "ruby-base"}, {"#rt", "ruby-text"}, {"#rbc", "ruby-base-container"}, {"#rtc", "ruby-text-container"}, {"#in", "ruby-text"}};
  for (const auto & row : displays) {
    EXPECT_EQ(m.value(row.id, "display"), row.display) << row.id;
  }
  for (const char * id : {"#ruby", "#rb", "#rt", "#rbc", "#rtc", "#in"}) {
    EXPECT_EQ(m.value(id, "unicode-bidi"), "isolate") << id;
  }
  EXPECT_EQ(m.value("#rb", "text-wrap-mode"), "nowrap");
  EXPECT_EQ(m.value("#ruby", "text-wrap-mode"), "wrap");
  for (const char * id : {"#rt", "#rtc", "#in"}) {
    EXPECT_EQ(m.value(id, "font-variant-east-asian"), "ruby") << id;
    EXPECT_EQ(m.value(id, "text-justify"), "auto") << id << ": not `ruby`, as browsers";
    EXPECT_EQ(m.value(id, "text-emphasis-style"), "none") << id;
    EXPECT_EQ(m.value(id, "text-wrap-mode"), "nowrap") << id;
    EXPECT_EQ(m.value(id, "font-size"), "10px") << id << ": half, once";
  }
  EXPECT_EQ(m.value("#rt", "text-indent"), "0px") << "what holds the ruby does not indent its annotations (csswg-drafts 14144)";
  EXPECT_EQ(m.value("#rtc", "text-indent"), "0px");
  GMARK_CSS_Computed_Style * style = nullptr;
  ASSERT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle("#rt"), nullptr, 0, &style), GMARK_CSS_OK);
  const GMARK_CSS_Value * lh = gmark_css_computed_root(style, gmark_css_registry_find_property(R(), "line-height", 11));
  ASSERT_NE(lh, nullptr);
  EXPECT_EQ(lh->kind, GMARK_CSS_VAL_NUMBER);
  EXPECT_EQ(lh->number, 1.0);
  gmark_css_computed_free(style);
  for (const char * id : {"#tw", "#twc", "#hant", "#hanb"}) {
    EXPECT_EQ(m.value(id, "font-size"), "6px") << id << ": bopomofo";
  }
  EXPECT_EQ(m.value("#twin", "font-size"), "6px") << "an annotation in a container has the container's size";
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(m.d(), sheet, nullptr), GMARK_CSS_OK);
  gmark_css_sheet_free(sheet);
  EXPECT_EQ(m.value("#rb", "display"), "inline");
}

TEST(CssHtmlUa, TheStandardSheetMakesTheElementsTheStandardNames) {
  Cs m(kPage);
  EXPECT_EQ(m.value("#d", "display"), "inline");
  GMARK_CSSOM_Outcome o{};
  GMARK_CSS_Sheet * sheet = nullptr;
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_STANDARD, &sheet, &o), GMARK_CSS_OK);
  ASSERT_NE(sheet, nullptr);
  EXPECT_EQ(o.kind, GMARK_CSSOM_CHANGED);
  // the elements that are not rendered
  for (const char * id : {"#t", "#st", "#sc", "#m", "#lk", "#hid", "#ih"}) {
    EXPECT_EQ(m.value(id, "display"), "none") << id;
  }
  EXPECT_EQ(m.value("#uf", "display"), "block") << "hidden=until-found is not `display: none`";
  EXPECT_EQ(m.value("#uf", "content-visibility"), "hidden");
  // the page and the flow content
  for (const char * id : {"#bd", "#d", "#p", "#h1", "#h2", "#ul", "#ol", "#pre", "#bq", "#fm"}) {
    EXPECT_EQ(m.value(id, "display"), "block") << id;
  }
  EXPECT_EQ(m.value("#sp", "display"), "inline");
  EXPECT_EQ(m.value("#p", "margin-top"), "16px");
  EXPECT_EQ(m.value("#p", "margin-bottom"), "16px");
  EXPECT_EQ(m.value("#bq", "margin-left"), "40px");
  EXPECT_EQ(m.value("#bq", "margin-top"), "16px");
  EXPECT_EQ(m.value("#pre", "white-space"), "pre");
  EXPECT_EQ(m.value("#pre", "font-family"), "monospace");
  EXPECT_EQ(m.value("#code", "font-family"), "monospace");
  // the headings: `:heading(n)`
  EXPECT_EQ(m.value("#h1", "font-size"), "32px");
  EXPECT_EQ(m.value("#h1", "margin-top"), "21.44px");
  EXPECT_EQ(m.value("#h1", "font-weight"), "700");
  EXPECT_EQ(m.value("#h2", "font-size"), "24px");
  EXPECT_EQ(m.value("#h2", "margin-top"), "19.92px");
  // phrasing content
  EXPECT_EQ(m.value("#bold", "font-weight"), "700");
  EXPECT_EQ(m.value("#ital", "font-style"), "italic");
  // lists: the markers by depth, and the counters
  EXPECT_EQ(m.value("#li1", "display"), "list-item");
  EXPECT_EQ(m.value("#ul", "list-style-type"), "disc");
  EXPECT_EQ(m.value("#ul", "padding-left"), "40px");
  EXPECT_EQ(m.value("#ul", "margin-top"), "16px");
  EXPECT_EQ(m.value("#ul2", "list-style-type"), "circle");
  EXPECT_EQ(m.value("#ul2", "margin-top"), "0px") << "a list in a list has no margin";
  EXPECT_EQ(m.value("#ul3", "list-style-type"), "square");
  EXPECT_EQ(m.value("#ol", "list-style-type"), "decimal");
  // tables
  EXPECT_EQ(m.value("#tb", "display"), "table");
  EXPECT_EQ(m.value("#tbody", "display"), "table-row-group");
  EXPECT_EQ(m.value("#tr", "display"), "table-row");
  EXPECT_EQ(m.value("#td", "display"), "table-cell");
  EXPECT_EQ(m.value("#th", "display"), "table-cell");
  EXPECT_EQ(m.value("#th", "font-weight"), "700");
  EXPECT_EQ(m.value("#td", "padding-top"), "1px");
  EXPECT_EQ(m.value("#tb", "border-top-width"), "0px");
  EXPECT_EQ(m.value("#tb", "border-spacing"), "2px");
  // bidirectional text: `[dir]:dir(rtl)`
  EXPECT_EQ(m.value("#sp", "direction"), "rtl");
  EXPECT_EQ(m.value("#sp", "unicode-bidi"), "isolate");
  gmark_css_sheet_free(sheet);
}

TEST(CssHtmlUa, TheSheetLosesToTheAuthorExceptWhereItIsImportantAndTakingItOutRestoresTheInitialValues) {
  Cs m("<!DOCTYPE html><html><head><style id=st>#d{display:inline} #p{margin-top:3px} #ih{display:block} #sc{display:block}</style></head>"
       "<body><div id=d><p id=p>x</p><input id=ih type=hidden><script id=sc>1</script></div></body></html>");
  GMARK_CSS_Sheet * sheet = nullptr;
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_STANDARD, &sheet, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#d", "display"), "inline") << "an author declaration beats a normal user-agent one";
  EXPECT_EQ(m.value("#p", "margin-top"), "3px");
  EXPECT_EQ(m.value("#p", "margin-bottom"), "16px") << "and only the property it declares";
  EXPECT_EQ(m.value("#sc", "display"), "block") << "(script is display: none without !important)";
  EXPECT_EQ(m.value("#ih", "display"), "none") << "`input[type=hidden i] { display: none !important }`: an important user-agent declaration beats an author one";
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(m.d(), sheet, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#ih", "display"), "block");
  EXPECT_EQ(m.value("#p", "margin-bottom"), "0px");
  EXPECT_EQ(gmark_cssom_document_unregister_sheet(m.d(), sheet, nullptr), GMARK_CSS_E_NOT_FOUND);
  gmark_css_sheet_free(sheet);
}

TEST(CssHtmlUa, TheQuirksSheetIsAnotherUserAgentSheetThatTheCallerRegistersForADocumentInQuirksMode) {
  Cs m(kPage);
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_STANDARD, nullptr, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#fm", "margin-bottom"), "0px");
  EXPECT_EQ(m.value("#lone", "list-style-position"), "outside");
  GMARK_CSS_Sheet * quirks = nullptr;
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_QUIRKS, &quirks, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#fm", "margin-bottom"), "16px") << "`form { margin-block-end: 1em }` in quirks mode";
  EXPECT_EQ(m.value("#lone", "list-style-position"), "inside") << "`li { list-style-position: inside }` for a list item outside a list";
  EXPECT_EQ(m.value("#li1", "list-style-position"), "outside") << "`:is(dir, menu, ol, ul) :is(dir, menu, ol, ul, li) { list-style-position: unset }`: inherited from the list";
  EXPECT_EQ(m.value("#ul2", "list-style-position"), "outside") << "`li :is(dir, menu, ol, ul)` puts it back";
  EXPECT_EQ(m.value("#d", "display"), "block");
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(m.d(), quirks, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#fm", "margin-bottom"), "0px");
  EXPECT_EQ(m.value("#d", "display"), "block") << "the standard sheet stays";
  gmark_css_sheet_free(quirks);
}

// "The tables inherit color from body quirk" (Quirks Mode Standard, 3.12): both browsers show these colors in quirks mode, and the parent's in standards mode.
TEST(CssHtmlUa, InQuirksModeATableHasTheColorOfTheBodyElement) {
  const std::string red = "rgb(255, 0, 0)", green = "rgb(0, 128, 0)", purple = "rgb(128, 0, 128)";
  struct {
    const char * root, * body, * wrapper, * table;
    std::string quirks;
  } const cases[] = {
      {"", "style='color:red'", "color:green", "", red},
      {"", "text=red", "color:green", "", red},
      {"style='color:purple'", "", "color:green", "", purple},
      {"style='color:purple'", "style='color:currentcolor'", "color:green", "", purple},
      {"style='color-scheme:dark'", "style='color:light-dark(blue,red)'", "color:green", "", red},
      {"", "style='color:red'", "color:green", "style='color:orange'", "rgb(255, 165, 0)"},
      {"", "style='color:red'", "color:green", "style='color:inherit'", green},
      {"", "style='color:red'", "color:green", "style='color:unset'", green},
      {"", "style='color:red'", "color:green", "style='color:currentcolor'", green},
      {"", "style='color:red'", "color:green", "style='color:revert'", red},
      {"", "style='color:red'", "color:green", "style='color:revert-layer'", red},
      {"", "style='color:red'", "color:green", "style='color:initial'", "canvastext"},
      {"", "style='color:color(srgb 0.123456789 0.2 0.3)'", "color:green", "", "color(srgb 0.123457 0.2 0.3)"},
  };
  for (const bool in_quirks : {false, true}) {
    for (const auto & c : cases) {
      Cs m(std::string("<html ") + c.root + "><body " + c.body + "><div style='" + c.wrapper + "'><table id=t " + c.table +
               "><tr><td id=c style='border-top:1px solid'>x<table id=n><tr><td>y</td></tr></table></td></tr></table><i id=i style='display:table'>z</i></div></body></html>",
          [](GMARK_CSSOM_Config & config) { config.quirks = true; });
      ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_STANDARD, nullptr, nullptr), GMARK_CSS_OK);
      ASSERT_EQ(gmark_cssom_document_register_html_presentational_hints(m.d(), nullptr, nullptr), GMARK_CSS_OK);
      if (in_quirks) {
        ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_QUIRKS, nullptr, nullptr), GMARK_CSS_OK);
      }
      const std::string label = std::string(c.root) + "|" + c.body + "|" + c.table;
      if (in_quirks) {
        EXPECT_EQ(m.value("#t", "color"), c.quirks) << label;
        EXPECT_EQ(m.value("#c", "border-top-color"), c.quirks == "canvastext" ? "currentcolor" : c.quirks) << label;
        EXPECT_EQ(m.value("#n", "color"), m.value("body", "color")) << "a nested table asks the body again: " << label;
      }
      else if (!*c.table) {
        EXPECT_EQ(m.value("#t", "color"), green) << label;
        EXPECT_EQ(m.value("#n", "color"), green) << label;
      }
      EXPECT_EQ(m.value("#i", "color"), green) << "`display: table` is no table element: " << label;
    }
  }
}

TEST(CssHtmlUa, InQuirksModeATableFollowsTheBodyElementWhenItChanges) {
  Cs m("<html><body style='color:red'><div style='color:green'><table id=t><tr><td id=c>x</td></tr></table></div></body></html>");
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_STANDARD, nullptr, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Sheet * quirks = nullptr;
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_QUIRKS, &quirks, nullptr), GMARK_CSS_OK);
  Decl cell = m.computed("#c");
  uint64_t before = 0, after = 0;
  EXPECT_EQ(get(cell.d, "color"), "rgb(255, 0, 0)");
  ASSERT_EQ(gmark_cssom_document_computed_style_version(m.d(), m.handle("#t"), nullptr, 0, &before), GMARK_CSS_OK);
  set_attr(m.el("body"), "style", "color:teal");
  EXPECT_EQ(get(cell.d, "color"), "rgb(0, 128, 128)") << "though nothing between the body and the table changed";
  ASSERT_EQ(gmark_cssom_document_computed_style_version(m.d(), m.handle("#t"), nullptr, 0, &after), GMARK_CSS_OK);
  EXPECT_NE(before, after) << "a layout that asks for the version styles the table again";
  /* the after-change style is made from the body's after-change style, in the body and out of it */
  const auto after_change = [&] {
    GMARK_CSS_Computed_Style * style = nullptr;
    EXPECT_EQ(gmark_cssom_document_after_change_style(m.d(), m.handle("#t"), nullptr, 0, &style), GMARK_CSS_OK);
    const GMARK_CSS_Value_Set * color = nullptr;
    EXPECT_EQ(gmark_css_computed_used_color(style, &color), GMARK_CSS_OK);
    char * text = nullptr;
    size_t length = 0;
    EXPECT_EQ(gmark_css_serialize_value_buffer(gmark_css_value_set_root(color), nullptr, &text, &length), GMARK_CSS_OK);
    const std::string out(text ? text : "", length);
    gmark_css_serialize_buffer_free(nullptr, text);
    gmark_css_computed_free(style);
    return out;
  };
  EXPECT_EQ(after_change(), "rgb(0, 128, 128)");
  /* outside the body: the styles down to it are made for the table */
  GMARK_Tree_Node * const wrapper = m.el("div");
  ASSERT_EQ(gmark_tree_remove(wrapper), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_append_child(m.el("html"), wrapper), GMARK_TREE_OK);
  EXPECT_EQ(m.value("#t", "color"), "rgb(0, 128, 128)");
  EXPECT_EQ(after_change(), "rgb(0, 128, 128)");
  /* and no body at all: the last step of the algorithm, the initial value */
  GMARK_Tree_Node * const body = m.el("body");
  ASSERT_EQ(gmark_tree_remove(body), GMARK_TREE_OK);
  EXPECT_EQ(m.value("#t", "color"), "canvastext");
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(m.d(), quirks, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#t", "color"), "rgb(0, 128, 0)");
  gmark_css_sheet_free(quirks);
  gmark_tree_node_free(body);
}

TEST(CssHtmlUa, TheEncodingSheetIsRegisteredLikeTheOthers) {
  Cs m("<!DOCTYPE html><html><body><div id=d><p id=p>x</p></div></body></html>");
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_STANDARD, nullptr, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#p", "unicode-bidi"), "isolate");
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_ISO_8859_8, nullptr, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#p", "unicode-bidi"), "bidi-override") << "\"the following rules are additionally expected to apply, following those above\"";
}

TEST(CssHtmlUa, ASheetThatIsNotAUserAgentSheetIsRefusedAndRegistersNothing) {
  Cs m(kPage);
  GMARK_CSS_Sheet * sheet = reinterpret_cast<GMARK_CSS_Sheet *>(0x1);
  GMARK_CSSOM_Outcome o{};
  EXPECT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_PRESENTATIONAL_HINTS, &sheet, &o), GMARK_CSS_E_INVALID) << "the hint origin is not the user agent's";
  EXPECT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_WIDGET_STATE, &sheet, nullptr), GMARK_CSS_E_INVALID) << "conditioned on the state of a control";
  EXPECT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_DETAILS_SHADOW, &sheet, nullptr), GMARK_CSS_E_INVALID) << "the sheet of a shadow tree";
  EXPECT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_KIND_COUNT, &sheet, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_register_html_ua_sheet(nullptr, GMARK_CSS_HTML_UA_STANDARD, &sheet, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(sheet, reinterpret_cast<GMARK_CSS_Sheet *>(0x1));
  EXPECT_EQ(m.value("#d", "display"), "inline");
}

TEST(CssHtmlUa, RegisteringAKindTwiceIsTwoSheetsEachTakenOutByItsOwnHandle) {
  Cs m(kPage);
  GMARK_CSS_Sheet * a = nullptr;
  GMARK_CSS_Sheet * b = nullptr;
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_STANDARD, &a, nullptr), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_STANDARD, &b, nullptr), GMARK_CSS_OK);
  EXPECT_NE(a, b);
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(m.d(), a, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#d", "display"), "block");
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(m.d(), b, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#d", "display"), "inline");
  gmark_css_sheet_free(a);
  gmark_css_sheet_free(b);
}

// The user-agent and user sheets are no tree's own: those registered for the document reach an element of a shadow tree, in which the document's author sheets say nothing.
TEST(CssHtmlUa, TheUserAgentAndUserSheetsOfTheDocumentReachAShadowTree) {
  synth::Tree t;
  const int host = t.add(0, "div", "host");
  const int root = t.attach_shadow(host);
  const int div = t.add_in_shadow(root, "div", "d");
  for (synth::El & e : t.e) {
    e.ns = "http://www.w3.org/1999/xhtml";
  }
  GMARK_CSS_Conditions * conditions = nullptr;
  ASSERT_EQ(gmark_css_conditions_new(R(), nullptr, &conditions), GMARK_CSS_OK);
  GMARK_CSS_Rule_Index_Options io = gmark_css_rule_index_options_default();
  io.conditions = conditions; /* the user-agent sheet has `@media (scripting)` */
  GMARK_CSS_Rule_Index * index = nullptr;
  ASSERT_EQ(gmark_css_rule_index_new(R(), &io, &index), GMARK_CSS_OK);
  gmark_css_conditions_free(conditions);
  GMARK_CSS_Sheet_Registration reg{};
  auto add = [&](GMARK_CSS_Origin origin, const std::string & css) {
    GMARK_CSS_Sheet * sheet = nullptr;
    GMARK_CSS_Tree * tree = nullptr;
    ASSERT_EQ(gmark_css_parse_stylesheet(css.data(), css.size(), nullptr, &tree, nullptr), GMARK_CSS_OK);
    ASSERT_EQ(gmark_css_sheet_compile(tree, R(), nullptr, &sheet, nullptr), GMARK_CSS_OK);
    gmark_css_tree_free(tree);
    reg.origin = origin;
    ASSERT_EQ(gmark_css_rule_index_add_sheet(index, sheet, &reg, nullptr), GMARK_CSS_OK);
    gmark_css_sheet_free(sheet);
  };
  GMARK_CSS_Sheet * ua = nullptr;
  ASSERT_EQ(gmark_css_html_ua_sheet_new(R(), GMARK_CSS_HTML_UA_STANDARD, nullptr, &ua, nullptr), GMARK_CSS_OK);
  reg.origin = GMARK_CSS_ORIGIN_USER_AGENT;
  ASSERT_EQ(gmark_css_rule_index_add_sheet(index, ua, &reg, nullptr), GMARK_CSS_OK);
  gmark_css_sheet_free(ua);
  add(GMARK_CSS_ORIGIN_USER, "div{margin-left:3px}");
  add(GMARK_CSS_ORIGIN_AUTHOR, "div{margin-right:4px}");
  ASSERT_EQ(gmark_css_rule_index_freeze(index, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Selector_Match_Context * match = nullptr;
  ASSERT_EQ(gmark_css_selector_match_context_new(&t.table, nullptr, &match), GMARK_CSS_OK);
  GMARK_CSS_Compute_Options co = gmark_css_compute_options_default();
  co.elements = &t.table;
  GMARK_CSS_Compute_Context * cc = nullptr;
  ASSERT_EQ(gmark_css_compute_context_new(R(), nullptr, &co, &cc, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Style_Options so = gmark_css_style_options_default();
  so.rules = index;
  so.match = match;
  GMARK_CSS_Computed_Style * above = nullptr, * style = nullptr;
  ASSERT_EQ(gmark_css_style_compute(cc, synth::Tree::H(host), nullptr, nullptr, 0, &so, &above, nullptr), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_style_compute(cc, synth::Tree::H(div), above, nullptr, 0, &so, &style, nullptr), GMARK_CSS_OK);
  auto value = [&](const GMARK_CSS_Computed_Style * s, const char * property) {
    std::string out;
    GMARK_Tree_Sink sink;
    sink.user = &out;
    sink.write = [](void * u, const char * bytes, size_t n) -> GMARK_Tree_Status {
      static_cast<std::string *>(u)->append(bytes, n);
      return GMARK_TREE_OK;
    };
    EXPECT_EQ(gmark_css_computed_serialize(s, gmark_css_registry_find_property(R(), property, std::strlen(property)), nullptr, &sink), GMARK_CSS_OK);
    return out;
  };
  EXPECT_EQ(value(style, "display"), "block") << "the user-agent sheet";
  EXPECT_EQ(value(style, "margin-left"), "3px") << "the user sheet";
  EXPECT_EQ(value(style, "margin-right"), "0px") << "the document's author sheet stays out";
  EXPECT_EQ(value(above, "margin-right"), "4px");
  gmark_css_computed_free(style);
  gmark_css_computed_free(above);
  gmark_css_compute_context_free(cc);
  gmark_css_selector_match_context_free(match);
  gmark_css_rule_index_free(index);
}

}  // namespace

/* CSS Overflow 5: a scroll marker's box is a child of the marker group's, and the group and the scroll buttons are beside the scroll container, so none of them is a flex item because the
   originating element is a flex container. Its `::before` is. Chromium 159 computes `inline` for a marker there. */
TEST(CssHtmlUa, AFlexContainerDoesNotBlockifyItsScrollMarker) {
  Cs m("<!DOCTYPE html><html><head><style>#d { display: flex } #d::before, #d::scroll-marker, #d::scroll-marker-group, #d::scroll-button(left) { content: 'x'; display: inline }</style></head>"
       "<body><div id=d></div></body></html>");
  EXPECT_EQ(get(m.computed("#d", "::before").d, "display"), "block");
  for (const char * pseudo : {"::scroll-marker", "::scroll-marker-group", "::scroll-button(left)"}) {
    EXPECT_EQ(get(m.computed("#d", pseudo).d, "display"), "inline") << pseudo;
  }
}

/* CSS Overflow 5, "Scroll Buttons": "They are styled like buttons". */
TEST(CssHtmlUa, AScrollButtonIsStyledAsAButton) {
  Cs m("<!DOCTYPE html><html><body><div id=d></div><button id=b>x</button></body></html>");
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_STANDARD, nullptr, nullptr), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_CSS_MODULES, nullptr, nullptr), GMARK_CSS_OK);
  for (const char * property : {"display", "box-sizing", "text-align", "align-content", "appearance"}) {
    EXPECT_EQ(get(m.computed("#d", "::scroll-button(left)").d, property), get(m.computed("#b").d, property)) << property;
  }
}

/* SVG 2, "User agent style sheet": an `svg` that is not the root hides its overflow, so as a flex item its automatic minimum size is zero. */
TEST(CssHtmlUa, AnInlineSvgHidesItsOverflow) {
  Cs m("<!DOCTYPE html><html><body><svg id=s><svg id=n></svg></svg><div id=d></div></body></html>");
  GMARK_CSS_Sheet * sheet = nullptr;
  ASSERT_EQ(gmark_cssom_document_register_html_ua_sheet(m.d(), GMARK_CSS_HTML_UA_CSS_MODULES, &sheet, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#s", "overflow-x"), "hidden");
  EXPECT_EQ(m.value("#n", "overflow-y"), "hidden");
  EXPECT_EQ(m.value("#d", "overflow-x"), "visible");
  ASSERT_EQ(gmark_cssom_document_unregister_sheet(m.d(), sheet, nullptr), GMARK_CSS_OK);
  gmark_css_sheet_free(sheet);
}
