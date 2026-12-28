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
 * `getComputedStyle()` and the resolved values (css_cssom_computed.h), against the served text of the CSS Object Model (read 2026-10-30; section 7.2 "Extensions to the Window
 * Interface" and section 9 "Resolved Values"), CSS Transforms 1 and 2, CSS Grid 2, CSS Animations 2, CSS Sizing 3, CSS Text 3 and CSS Borders 4. Each test names the sentence it follows.
 */

#include <algorithm>
#include <cstring>

#include <gtest/gtest.h>

#include "../css_values_test_support.h"
#include "../cssom_computed_test_support.h"

using namespace cc;

namespace {

const char * kPage =
    "<!DOCTYPE html><html><head><style id=s>"
    "div{color:rgb(10,20,30);margin-top:7px} p{width:50px;line-height:2;border-top-style:solid;border-top-width:3px;background-color:currentcolor} .x{color:blue}"
    "</style></head><body><div id=d><p id=a class=lead>x</p><p id=b>y</p></div><span id=s1>z</span></body></html>";

/* ---- the first steps ------------------------------------------------------------------------------------------------------------------------------------- */

/* An element with no shadow has a computed box-shadow of none, though its color longhand is a color: both browsers write `none`. */
TEST(CssomComputed, TheBoxShadowOfNoShadowIsNone) {
  Cs m("<!DOCTYPE html><html><head><style>div{display:block} #a{box-shadow: initial; color: red}</style></head><body><div id=a>x</div></body></html>");
  Decl a = m.computed("#a");
  EXPECT_EQ(get(a.d, "box-shadow"), "none");
}

/* getComputedStyle() of a <basic-shape-rect> is the equivalent inset() in every property that takes one (CSS Shapes 1: "All <basic-shape-rect> functions compute to the equivalent
   inset() function"); the specified value keeps the function as written. Chromium 156 answers these (Firefox 158 has no object-view-box). */
TEST(CssomComputed, ARectOrXywhReadsAsItsInsetInEveryPropertyThatTakesOne) {
  Cs m("<!DOCTYPE html><html><head><style>#a{object-view-box: xywh(10px 20px 30px 25px round 0 1px); clip-path: rect(10px auto 20px 30px)}</style></head>"
       "<body><img id=a style='offset-path: xywh(0px 1px 2% 3em)'></body></html>");
  Decl a = m.computed("#a");
  EXPECT_EQ(get(a.d, "object-view-box"), "inset(20px calc(100% - 40px) calc(100% - 45px) 10px round 0px 1px)");
  EXPECT_EQ(get(a.d, "clip-path"), "inset(10px 0% calc(100% - 20px) 30px)");
  EXPECT_EQ(get(a.d, "offset-path"), "inset(1px 98% calc(100% - 49px) 0px)");
}

/* The computed style answers a legacy shorthand as it does any other (Fragmentation 4, "Page Break Aliases"; both browsers): `page` is `always`, and `column` has no old value. */
TEST(CssomComputed, APageBreakPropertyIsReadFromItsBreakProperty) {
  Cs m("<!DOCTYPE html><html><head><style>#a{page-break-before:always;break-after:column}</style></head><body><p id=a>x</p></body></html>");
  Decl a = m.computed("#a");
  EXPECT_EQ(get(a.d, "page-break-before"), "always");
  EXPECT_EQ(get(a.d, "break-before"), "page");
  EXPECT_EQ(get(a.d, "page-break-after"), "");
  EXPECT_EQ(get(a.d, "page-break-inside"), "auto");
}

/* A computed background whose position is the initial one is written without it: the resolved longhands are `0%`, and a shorthand leaves out what omitting changes
   nothing (CSSOM; Firefox writes the same, `rgb(0, 0, 255)`). */
TEST(CssomComputed, TheBackgroundShorthandLeavesOutAnInitialPosition) {
  Cs m("<!DOCTYPE html><html><head><style>#a{background:blue} #b{background:url(x.png) right 10px bottom 20px, red}</style></head><body><p id=a>x</p><p id=b>y</p></body></html>");
  Decl a = m.computed("#a");
  EXPECT_EQ(get(a.d, "background"), "rgb(0, 0, 255)");
  Decl b = m.computed("#b");
  EXPECT_EQ(get(b.d, "background"), "url(\"x.png\") calc(100% - 10px) calc(100% - 20px), rgb(255, 0, 0)");
}

/* CSSOM, 7.2: "If obj is not null, and elt is connected, part of the flat tree, and its shadow-including root has a browsing context which either doesn't have a browsing context
   container, or whose browsing context container is being rendered, set decls to a list of all longhand properties that are supported CSS properties". */
TEST(CssomComputed, ARenderedElementHasEverySupportedLonghandAndNothingElse) {
  Cs m(kPage);
  Decl d = m.computed("#a");
  const size_t n = length(d.d);
  EXPECT_GT(n, 400u) << "the longhands of the registry";
  bool empty = true;
  EXPECT_EQ(gmark_cssom_computed_is_empty(d.d, &empty), GMARK_CSS_OK);
  EXPECT_FALSE(empty);
  EXPECT_EQ(gmark_cssom_decl_owner(d.d), GMARK_CSSOM_DECL_COMPUTED);
  EXPECT_TRUE(gmark_cssom_decl_readonly(d.d));
  for (const std::string & name : names(d.d)) {
    GMARK_CSS_Property_Info info;
    const GMARK_CSS_Property_Id id = gmark_css_registry_find_property(R(), name.data(), name.size());
    ASSERT_NE(id, 0u) << name;
    ASSERT_TRUE(gmark_css_registry_property_info(R(), id, &info));
    EXPECT_FALSE(info.flags & (GMARK_CSS_PROP_SHORTHAND | GMARK_CSS_PROP_ALIAS)) << name << " is not a longhand that is not an alias";
  }
}

/* A document over a registry whose limits leave longhands without a grammar cannot compute a style, and says it is the limit. */
TEST(CssomComputed, ARegistryWhoseLimitsALonghandDoesNotFitIsTheLimitsStatus) {
  Cs m(kPage, use_font_unjudged_registry);
  GMARK_CSS_Computed_Style * style = nullptr;
  EXPECT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle("#a"), nullptr, 0, &style), GMARK_CSS_E_LIMIT_DEFINITION_NODES);
  EXPECT_EQ(style, nullptr);
}

/* The same step: "in lexicographical order". Custom properties come after, "all the custom properties whose computed value for obj is not the guaranteed-invalid value". */
TEST(CssomComputed, TheLonghandsAreInLexicographicOrderAndTheCustomPropertiesFollow) {
  Cs m("<!DOCTYPE html><html><head><style>#a{--b:2; --a:1; --c:var(--missing)}</style></head><body><p id=a>x</p></body></html>");
  Decl d = m.computed("#a");
  const std::vector<std::string> all = names(d.d);
  size_t first_custom = all.size();
  for (size_t i = 0; i < all.size(); i++) {
    if (all[i].rfind("--", 0) == 0) {
      first_custom = i;
      break;
    }
  }
  ASSERT_LT(first_custom, all.size());
  EXPECT_TRUE(std::is_sorted(all.begin() + first_custom, all.end())) << "the custom properties";
  EXPECT_EQ(std::vector<std::string>(all.begin() + first_custom, all.end()), (std::vector<std::string>{"--a", "--b"})) << "--c is the guaranteed-invalid value";
  EXPECT_EQ(get(d.d, "--a"), "1");
  /* the longhands whose names begin with a hyphen come after the others: both browsers list them so (the served text says only "lexicographical order") */
  size_t first_dash = first_custom;
  for (size_t i = 0; i < first_custom; i++) {
    if (all[i][0] == '-') {
      first_dash = i;
      break;
    }
  }
  EXPECT_LT(first_dash, first_custom) << "there are vendor-prefixed longhands";
  EXPECT_GT(first_dash, 100u) << "and they come after the others";
  for (size_t i = first_dash; i < first_custom; i++) {
    EXPECT_EQ(all[i][0], '-') << all[i] << " after a vendor-prefixed name";
  }
  EXPECT_TRUE(std::is_sorted(all.begin(), all.begin() + first_dash));
  EXPECT_TRUE(std::is_sorted(all.begin() + first_dash, all.begin() + first_custom));
  EXPECT_EQ(get(d.d, "--b"), "2");
  EXPECT_EQ(get(d.d, "--c"), "");
}

TEST(CssomComputed, AnElementThatIsNotConnectedInTheFlatTreeOrRenderedHasNoDeclarations) {
  std::set<const void *> down;
  for (unsigned bits : {0u, 1u, 2u, 4u, 3u, 5u, 6u}) {
    SCOPED_TRACE(bits);
    struct S {
      static uint32_t state(void * user, const void *) {
        return *static_cast<uint32_t *>(user);
      }
    };
    uint32_t flags = bits;
    Cs m(kPage, [&](GMARK_CSSOM_Config & c) {
      c.element_state = &S::state;
      c.element_state_user = &flags;
    });
    Decl d = m.computed("#a");
    EXPECT_EQ(length(d.d), 0u);
    EXPECT_EQ(get(d.d, "color"), "");
    bool empty = false;
    EXPECT_EQ(gmark_cssom_computed_is_empty(d.d, &empty), GMARK_CSS_OK);
    EXPECT_TRUE(empty);
    flags = GMARK_CSSOM_ELEMENT_STATE_ALL;
    gmark_cssom_document_tree_changed(m.d());   // the state is a fact of the tree: the declaration is live, it reads again
    EXPECT_GT(length(d.d), 400u) << "live: when the facts hold, the same object has the values";
  }
}

TEST(CssomComputed, AnUnrenderedElementAccordingToTheLayoutIsEmptyAndADisplayNoneElementIsNot) {
  Layout lay;
  Cs m("<!DOCTYPE html><html><head><style>.gone{display:none} p{color:red}</style></head><body><p id=a class=gone>x</p><p id=b>y</p></body></html>",
      [&](GMARK_CSSOM_Config & c) { lay.install(c); });
  Decl none = m.computed("#a");
  EXPECT_EQ(get(none.d, "display"), "none") << "a display: none element is connected and in the tree, so it has its computed values";
  EXPECT_EQ(get(none.d, "color"), "rgb(255, 0, 0)");
  lay.unrendered.insert(m.handle("#b"));
  Decl b = m.computed("#b");
  EXPECT_EQ(length(b.d), 0u) << "the layout says the element is not being rendered";
}

/* CSS Values 4, "Relative URLs": a url() in a style sheet is resolved against the URL of that style sheet, not of the document. */
TEST(CssomComputed, AUrlIsResolvedAgainstTheBaseOfTheSheetItIsDeclaredIn) {
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.base_url = "http://h/doc/page.html";
  Cs m("<!DOCTYPE html><html><head><style>#s{background-image:url(i.png)}</style></head><body><p id=s>x</p><p id=l>x</p><p id=v>x</p><p id=f>x</p><p id=r>x</p>"
       "<p id=u style='background-image:url(i.png)'>x</p></body></html>",
      [&](GMARK_CSSOM_Config & c) { c.environment = &env; });
  GMARK_CSSOM_Sheet_Options so = gmark_cssom_sheet_options_default();
  so.base_url = "http://h/css/a.css";
  Sheet a(*m.doc, "@property --p { syntax: '<url>'; inherits: true; initial-value: url(http://h/none.png) }"
      "#l, #r { background: url(i.png) } #v { --i: url(i.png); background-image: var(--i) } #f { background-image: url(#i) } body { --p: url(p.png) }", &so);
  ASSERT_EQ(a.status, GMARK_CSS_OK);
  so.base_url = "http://h/other/b.css";
  Sheet b(*m.doc, "#r { background-image: var(--p) }", &so);
  ASSERT_EQ(b.status, GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_scope_insert_sheet(m.scope(), a.s, 1, nullptr), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_scope_insert_sheet(m.scope(), b.s, 2, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#s", "background-image"), "url(\"http://h/doc/i.png\")") << "a sheet with no base has the document's";
  EXPECT_EQ(m.value("#u", "background-image"), "url(\"http://h/doc/i.png\")");
  EXPECT_EQ(m.value("#l", "background-image"), "url(\"http://h/css/i.png\")");
  EXPECT_EQ(m.value("#v", "background-image"), "url(\"http://h/css/i.png\")");
  EXPECT_EQ(m.value("#f", "background-image"), "url(\"#i\")") << "a fragment alone is of the document";
  EXPECT_EQ(m.value("#r", "background-image"), "url(\"http://h/css/p.png\")") << "where the registered property is declared, not where it is used";
}

/* CSS Viewport 1: the effective zoom is "the product of its computed value of 'zoom' and all flat tree ancestors' computed values of 'zoom'". A pseudo-element's flat tree parent is its
   originating element; a highlight copies the properties it does not list from it, `zoom` with them, and a style on the first line is the element's own box. */
TEST(CssomComputed, APseudoElementHasTheEffectiveZoomOfWhatItOriginatesFrom) {
  Cs m("<!DOCTYPE html><html><head><style>#d{zoom:2} #a{zoom:1.5} #a::before{content:'b'; zoom:2} #a::selection{zoom:4; color:red}</style></head>"
       "<body><div id=d><p id=a>x</p></div></body></html>");
  auto zoom = [&](const char * pseudo) {
    GMARK_CSS_Computed_Style * s = nullptr;
    EXPECT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle("#a"), pseudo, pseudo ? std::strlen(pseudo) : 0, &s), GMARK_CSS_OK) << (pseudo ? pseudo : "");
    const double z = gmark_css_computed_effective_zoom(s);
    gmark_css_computed_free(s);
    return z;
  };
  EXPECT_EQ(zoom(nullptr), 3.0);
  EXPECT_EQ(zoom("::before"), 6.0) << "its own zoom times its originating element's effective zoom";
  EXPECT_EQ(zoom("::first-line"), 3.0);
  EXPECT_EQ(zoom("::first-letter"), 3.0);
  EXPECT_EQ(zoom("::selection"), 3.0) << "zoom does not apply to a highlight: it is the originating element's";
}

/* CSSOM, 7.2: "If pseudoElt is provided, is not the empty string, and starts with a colon, then: Parse pseudoElt as a <pseudo-element-selector>, and let type be the result. If type is
   failure, or is a ::slotted() or ::part() pseudo-element, let obj be null." and "Otherwise let obj be the given pseudo-element of elt."; "Note: CSS2 pseudo-elements should match both the
   double and single-colon versions." */
TEST(CssomComputed, APseudoElementArgumentThatIsNotOneIsEmptyAndAStringWithoutAColonIsTheElement) {
  Cs m("<!DOCTYPE html><html><head><style>p{color:red} p::before{color:blue} p::after{color:green}</style></head><body><p id=a>x</p></body></html>");
  auto color = [&](const char * pseudo) {
    Decl d = m.computed("#a", pseudo);
    return get(d.d, "color");
  };
  EXPECT_EQ(color(nullptr), "rgb(255, 0, 0)");
  EXPECT_EQ(color(""), "rgb(255, 0, 0)") << "the empty string is not a pseudo-element";
  EXPECT_EQ(color("before"), "rgb(255, 0, 0)") << "no colon: read as no pseudo-element";
  EXPECT_EQ(color("::before"), "rgb(0, 0, 255)");
  EXPECT_EQ(color(":before"), "rgb(0, 0, 255)") << "the single-colon version of a CSS2 pseudo-element";
  EXPECT_EQ(color("::after"), "rgb(0, 128, 0)");
  EXPECT_EQ(color(":after"), "rgb(0, 128, 0)");
  for (const char * bad : {"::slotted(p)", "::part(x)", "::bogus", ":hover", ":", "::", "::before::after", "::before, ::after", ":is(p)", "::before extra", "::before ", "::before\n"}) {
    SCOPED_TRACE(bad);
    Decl d = m.computed("#a", bad);
    EXPECT_EQ(length(d.d), 0u) << "obj is null";
    bool empty = false;
    EXPECT_EQ(gmark_cssom_computed_is_empty(d.d, &empty), GMARK_CSS_OK);
    EXPECT_TRUE(empty);
  }
}

/* Lists 3: "Marker boxes only exist for list items: on any other element, the ::marker pseudo-element's content property must compute to none, which suppresses its creation." Neither
   browser computes it so (both answer the declared string, and `normal` with no rule); the served text decides. What is a list item is the computed `display`, so an element whose
   `display` is `none` or `contents` has none, whatever it is called. */
TEST(CssomComputed, TheContentOfTheMarkerOfWhatIsNotAListItemComputesToNone) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#li, #both, #flow { display: list-item } #both { display: inline list-item } #flow { display: flow-root list-item } #gone { display: none } #boxless { display: contents }"
       ".q::marker { content: 'q' }"
       "</style></head><body><div id=li class=q></div><div id=both class=q></div><div id=flow class=q></div><div id=bare style='display: list-item'></div>"
       "<div id=block class=q></div><div id=plain></div><div id=gone class=q></div><div id=boxless class=q></div></body></html>");
  auto content = [&](const char * element) {
    Decl d = m.computed(element, "::marker");
    return get(d.d, "content");
  };
  for (const char * item : {"#li", "#both", "#flow"}) {
    EXPECT_EQ(content(item), "\"q\"") << item << " is a list item";
  }
  EXPECT_EQ(content("#bare"), "normal") << "a list item with no rule keeps normal";
  for (const char * other : {"#block", "#plain", "#gone", "#boxless"}) {
    EXPECT_EQ(content(other), "none") << other << " is no list item";
  }
}

/* CSS Text 4, 6.1 lists `keep-hangul` among the values of `word-break`; the pinned draft did not yet. */
TEST(CssomComputed, WordBreakTakesKeepHangul) {
  Cs m("<!DOCTYPE html><html><head><style>p { word-break: keep-hangul }</style></head><body><p id=a>x</p></body></html>");
  Decl d = m.computed("#a");
  EXPECT_EQ(get(d.d, "word-break"), "keep-hangul");
}

/* Pseudo-Elements 4, "Styling the ::first-line Pseudo-element": "The following CSS properties apply to a ::first-line pseudo-element: all font properties ... the 'color' and 'opacity'
   properties ... all background properties ... any typesetting properties that apply to inline elements ... all text decoration properties", and "User agents may apply other properties
   as well except for the following excluded properties: writing-mode, direction, text-orientation"; "Styling the First-Letter Pseudo-elements": "margin and padding properties" and "border
   properties and 'box-shadow'"; Lists 3, "Properties Applying to ::marker": "only the following CSS properties actually apply to a marker box: the 'text-combine-upright', 'unicode-bidi',
   and 'direction' properties, the 'content' property, all animation and transition properties" and "Inheritable properties that apply to text can be set on the ::marker pseudo-element".
   A declaration of a property that does not apply takes no part in the cascade of the pseudo-element: both browsers answer the inherited or initial value (css_pseudo_answers.jsonl). */
TEST(CssomComputed, APropertyThatDoesNotApplyToAPseudoElementIsLeftOutOfItsCascade) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "p::first-line, p::first-letter, li::marker, p::before { position: absolute; margin-left: 10px; color: rgb(10, 20, 30); transition: transform 1s; word-break: break-all; overflow-wrap: anywhere; white-space: pre; tab-size: 2; text-emphasis: dot; letter-spacing: 3px; float: right; display: inline-block;"
       " text-decoration-line: underline; text-decoration-skip-ink: none; list-style-type: square; direction: rtl; cursor: move; border-top-style: dashed; }"
       "</style></head><body><p id=a>x</p><ul><li id=b>y</li></ul></body></html>");
  auto read = [&](const char * element, const char * pseudo, const char * property) {
    Decl d = m.computed(element, pseudo);
    return get(d.d, property);
  };
  for (const char * pe : {"::first-line", "::first-letter", "::marker"}) {
    SCOPED_TRACE(pe);
    const char * e = std::string(pe) == "::marker" ? "#b" : "#a";
    EXPECT_EQ(read(e, pe, "color"), "rgb(10, 20, 30)") << "color is a font and color property: it applies";
    EXPECT_EQ(read(e, pe, "position"), "static") << "position does not apply to any of the three";
    EXPECT_EQ(read(e, pe, "display"), std::string(pe) == "::first-letter" ? "block" : "inline")
        << "nor does display: the initial value, the library having no user agent sheet (the float of ::first-letter blockifies it)";
  }
  EXPECT_EQ(read("#a", "::first-line", "margin-left"), "0px") << "margin does not apply to ::first-line";
  EXPECT_EQ(read("#a", "::first-letter", "margin-left"), "10px") << "but it applies to ::first-letter";
  EXPECT_EQ(read("#a", "::first-letter", "border-top-style"), "dashed") << "and so does a border";
  EXPECT_EQ(read("#a", "::first-line", "border-top-style"), "none");
  EXPECT_EQ(read("#a", "::first-line", "transition-property"), "all") << "no transition applies to ::first-line";
  EXPECT_EQ(read("#b", "::marker", "transition-property"), "transform") << "all animation and transition properties apply to ::marker";
  for (const char * pe : {"::first-line", "::first-letter"}) {
    EXPECT_EQ(read("#a", pe, "word-break"), "normal") << "the text lists the typesetting properties; both browsers and the tests leave this one unapplied";
    EXPECT_EQ(read("#a", pe, "overflow-wrap"), "normal");
    EXPECT_EQ(read("#a", pe, "white-space-collapse"), "collapse");
    EXPECT_EQ(read("#a", pe, "tab-size"), "8");
    EXPECT_EQ(read("#a", pe, "text-emphasis-style"), "none");
    EXPECT_EQ(read("#a", pe, "letter-spacing"), "3px") << "a typesetting property that both apply";
  }
  /* nor does `all` or a shorthand reach a property that does not apply: both browsers keep the inherited value */
  Cs w("<!DOCTYPE html><html><head><style>"
       "p, li { cursor: move; word-break: break-all; letter-spacing: 2px; text-align: right; list-style-position: outside; }"
       "p::first-line, li::marker { all: initial; }"
       "</style></head><body><p id=a>x</p><ul><li id=b>y</li></ul></body></html>");
  auto all = [&](const char * element, const char * pseudo, const char * property) {
    Decl d = w.computed(element, pseudo);
    return get(d.d, property);
  };
  EXPECT_EQ(all("#a", "::first-line", "letter-spacing"), "normal") << "the control: all sets what applies";
  EXPECT_EQ(all("#a", "::first-line", "cursor"), "move");
  EXPECT_EQ(all("#a", "::first-line", "word-break"), "break-all");
  EXPECT_EQ(all("#a", "::first-line", "text-align"), "right");
  EXPECT_EQ(all("#b", "::marker", "word-break"), "normal") << "which applies to a marker";
  EXPECT_EQ(read("#b", "::marker", "word-break"), "break-all") << "which a marker takes";
  EXPECT_EQ(read("#b", "::marker", "overflow-wrap"), "anywhere");
  EXPECT_EQ(read("#a", "::first-line", "direction"), "ltr") << "the excluded properties";
  EXPECT_EQ(read("#b", "::marker", "direction"), "rtl") << "direction is listed for ::marker";
  EXPECT_EQ(read("#a", "::first-letter", "float"), "right") << "float applies to ::first-letter";
  EXPECT_EQ(read("#a", "::first-line", "float"), "none");
  EXPECT_EQ(read("#b", "::marker", "text-decoration-line"), "none") << "a property that is not inherited and not listed does not apply to a marker";
  EXPECT_EQ(read("#b", "::marker", "list-style-type"), "disc") << "the list properties belong to the list item";
  EXPECT_EQ(read("#b", "::marker", "text-decoration-skip-ink"), "none")
      << "an inherited property that applies to text can be set on ::marker (Lists 3); Chromium applies it and Firefox leaves it, the served text decides";
  EXPECT_EQ(read("#a", "::before", "position"), "absolute") << "the other pseudo-elements have every property";
}

/* Inline 3, "Applicability": "the 'initial-letter' property applies not just to the CSS-defined ::first-letter pseudo-element, but also to list-style-position/inside-positioned ::marker
   pseudo-elements", and the "Applies to" line of 'initial-letter', 'initial-letter-align' and 'initial-letter-wrap' ends in "and inside ::marker boxes". Lists 3 lists the properties that
   "actually apply to a marker box" and says "UAs may either treat such properties as not applying", and expects that "future specifications will extend this list": Inline 3 is that, so
   it decides, for the markers that are inside and for no other. */
TEST(CssomComputed, TheInitialLetterPropertiesApplyToAMarkerThatIsInside) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "li { initial-letter-align: ideographic; initial-letter-wrap: all; }"
       "li::marker { initial-letter: 3 2; initial-letter-align: hanging; initial-letter-wrap: first; }"
       "#in { list-style-position: inside; }"
       "</style></head><body><ul><li id=in>a</li><li id=out>b</li></ul></body></html>");
  auto read = [&](const char * element, const char * pseudo, const char * property) {
    Decl d = m.computed(element, pseudo);
    return get(d.d, property);
  };
  EXPECT_EQ(read("#in", "::marker", "initial-letter"), "3 2") << "inside: it applies";
  EXPECT_EQ(read("#in", "::marker", "initial-letter-align"), "hanging");
  EXPECT_EQ(read("#in", "::marker", "initial-letter-wrap"), "first");
  EXPECT_EQ(read("#out", "::marker", "initial-letter"), "normal") << "outside: it does not, and the value of a property that is not inherited is the initial one";
  EXPECT_EQ(read("#out", "::marker", "initial-letter-align"), "ideographic") << "the two that are inherited take the list item's";
  EXPECT_EQ(read("#out", "::marker", "initial-letter-wrap"), "all");
  EXPECT_EQ(read("#out", nullptr, "initial-letter"), "normal") << "and an element's own is its own";
  EXPECT_EQ(read("#in", "::marker", "initial-letter-align"), "hanging");
}

/* CSS Pseudo-Elements 4, "Placeholder Pseudo-element": "All properties that apply to the ::first-line pseudo-element also apply to the ::placeholder pseudo-element, except those defined in
   CSS-INLINE-3", and its own Issue that authors want text-align (both browsers apply it, so it does). The Compatibility Standard makes ::-webkit-input-placeholder the same pseudo-element. */
TEST(CssomComputed, ThePlaceholderTakesTheFirstLinePropertiesWithoutThoseOfInline3) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#p::placeholder { color: red; text-align: right; line-height: 3; initial-letter: 2; position: absolute; }"
       "#q::-webkit-input-placeholder { color: blue; }"
       "</style></head><body><input id=p placeholder=x><input id=q placeholder=y></body></html>");
  auto read = [&](const char * element, const char * property) {
    Decl d = m.computed(element, "::placeholder");
    return get(d.d, property);
  };
  EXPECT_EQ(read("#p", "color"), "rgb(255, 0, 0)");
  EXPECT_EQ(read("#p", "text-align"), "right");
  EXPECT_EQ(read("#p", "line-height"), "normal") << "a property of Inline 3 does not apply, so the input's own is inherited";
  EXPECT_EQ(read("#p", "initial-letter"), "normal");
  EXPECT_EQ(read("#p", "position"), "static") << "a property that does not apply to ::first-line does not apply to ::placeholder";
  EXPECT_EQ(read("#q", "color"), "rgb(0, 0, 255)") << "the legacy name is the same pseudo-element";
}

/* The properties whose own "Applies to" names pseudo-elements (tools/conformance/CSS_PSEUDO_APPLIES_TO): string-set ("all elements, but not pseudo-elements") and flow-into ("All elements, but not
   pseudo-elements such as ::first-line, ::first-letter, ::before or ::after") apply to no pseudo-element; copy-into ("all elements and pseudo-elements, but not ::first-line or ::first-letter")
   to the others; link-parameters ("all elements and pseudo-elements") to every one; user-select ("optionally to the ::before and ::after") is left on both. */
TEST(CssomComputed, APropertyThatNamesThePseudoElementsItAppliesToIsKeptToThem) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#a, #a::before, #a::first-line, #a::first-letter, #a::marker { string-set: t 'x'; flow-into: f element; copy-into: c element; link-parameters: param(--a); }"
       "#a::before { content: 'y'; user-select: none; }"
       "#a { display: list-item; }"
       "</style></head><body><div id=a>text</div></body></html>");
  auto read = [&](const char * pseudo, const char * property) {
    Decl d = m.computed("#a", pseudo);
    return get(d.d, property);
  };
  EXPECT_NE(read(nullptr, "string-set"), "none") << "the element has them";
  EXPECT_NE(read(nullptr, "flow-into"), "none");
  EXPECT_NE(read(nullptr, "copy-into"), "none");
  EXPECT_NE(read(nullptr, "link-parameters"), "none");
  for (const char * pe : {"::before", "::first-line", "::first-letter", "::marker"}) {
    EXPECT_EQ(read(pe, "string-set"), "none") << pe;
    EXPECT_EQ(read(pe, "flow-into"), "none") << pe;
    EXPECT_NE(read(pe, "link-parameters"), "none") << pe;
  }
  EXPECT_NE(read("::before", "copy-into"), "none");
  EXPECT_NE(read("::marker", "copy-into"), "none");
  EXPECT_EQ(read("::first-line", "copy-into"), "none");
  EXPECT_EQ(read("::first-letter", "copy-into"), "none");
  EXPECT_EQ(read("::before", "user-select"), "none") << "optionally, and the browsers do";
}

/* Color 4: a named color "computes to the corresponding sRGB color" and `currentcolor` "computes to itself", whose used value is the element's color. */
TEST(CssomComputed, ANamedColorIsItsSrgbColorAndCurrentcolorIsTheElementsColor) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#a { color: red; background-color: currentcolor; border-top-color: transparent; outline-color: currentcolor; }"
       "</style></head><body><div id=a></div></body></html>");
  auto read = [&](const char * element, const char * property) {
    Decl d = m.computed(element, nullptr);
    return get(d.d, property);
  };
  EXPECT_EQ(read("#a", "color"), "rgb(255, 0, 0)");
  EXPECT_EQ(read("#a", "background-color"), "rgb(255, 0, 0)") << "currentcolor is the used color of the element";
  EXPECT_EQ(read("#a", "outline-color"), "rgb(255, 0, 0)");
  EXPECT_EQ(read("#a", "border-top-color"), "rgba(0, 0, 0, 0)");
}

/* Pseudo-Elements 4, "Cascading and Per-Element Highlight Styles": "When any supported property is not given a value by the cascade, or given a value of inherit or unset, its specified value is
   determined by inheritance from the corresponding highlight pseudo-element of its originating element's parent element. This occurs regardless of whether that property is an inherited
   property." and "Additionally, for highlight pseudo-elements originating from the root element the inherited value of 'color' is currentColor, not the initial value." */
TEST(CssomComputed, AHighlightInheritsFromTheSameHighlightOfTheParentElementWhetherOrNotThePropertyIsInherited) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#p::selection { color: red; background-color: yellow; text-decoration-line: underline; }"
       "#c::selection { color: inherit; }"
       "#d::selection { background-color: unset; }"
       "#e::selection { background-color: initial; color: lime; }"
       "#g { color: blue; } #g::selection { color: currentcolor; background-color: currentcolor; } #h { color: green; }"
       "</style></head><body><div id=p><span id=c><b id=d><i id=e>x</i></b></span><s id=g>y<u id=h>z</u></s></div></body></html>");
  auto read = [&](const char * element, const char * pseudo, const char * property) {
    Decl d = m.computed(element, pseudo);
    return get(d.d, property);
  };
  EXPECT_EQ(read("#p", "::selection", "background-color"), "rgb(255, 255, 0)");
  EXPECT_EQ(read("#c", "::selection", "background-color"), "rgb(255, 255, 0)") << "background-color is not inherited, and the highlight inherits it from the parent's highlight";
  EXPECT_EQ(read("#c", "::selection", "text-decoration-line"), "underline") << "so is every supported property";
  EXPECT_EQ(read("#c", "::selection", "color"), "rgb(255, 0, 0)") << "inherit, and no value at all, come to the same";
  EXPECT_EQ(read("#d", "::selection", "background-color"), "rgb(255, 255, 0)") << "unset is inheritance for every supported property";
  EXPECT_EQ(read("#d", "::selection", "color"), "rgb(255, 0, 0)") << "two levels down";
  EXPECT_EQ(read("#e", "::selection", "background-color"), "rgba(0, 0, 0, 0)") << "initial is a value the cascade gave";
  EXPECT_EQ(read("#e", "::selection", "color"), "rgb(0, 255, 0)");
  EXPECT_EQ(read("#e", "::selection", "text-decoration-line"), "underline");
  EXPECT_EQ(read("#g", "::selection", "color"), "rgb(0, 0, 255)") << "color: currentcolor is no inherit here: it is the color below the highlight, the element's";
  EXPECT_EQ(read("#g", "::selection", "background-color"), "rgb(0, 0, 255)") << "and so is currentcolor in another property";
  EXPECT_EQ(read("#h", "::selection", "color"), "rgb(0, 128, 0)") << "the highlight below inherits the keyword, not the color it came to";
  // a highlight of one kind does not inherit from another's
  EXPECT_EQ(read("#c", "::target-text", "background-color"), "rgba(0, 0, 0, 0)");
  // the element's own style is untouched
  EXPECT_EQ(read("#c", nullptr, "background-color"), "rgba(0, 0, 0, 0)");
}

/* Overflow 5, "Scroll Buttons": "Four distinct ::scroll-button() pseudo-elements can exist on a scroll container, each associated with a flow-relative direction, based on their
   originating element's writing mode: in order, block-start, inline-start, inline-end, and block-end." and "The four ::scroll-button() pseudo-elements are individually selected by the
   selector's argument. A '*' arguments selects all four ::scroll-button()s; otherwise the selected pseudo-element is determined by the <scroll-button-direction> value": a physical
   direction "selects the ::scroll-button() corresponding to the given physical direction", a flow-relative one "selects the indicated ::scroll-button() pseudo-element". The page of
   css-overflow/scroll-markers/scroll-button-argument-case-insensitive.html asks the same of getComputedStyle(): neither browser answers it the way its comment says (Chromium answers
   "up" for `down` and Firefox does not know the pseudo-element), so the served text decides. */
TEST(CssomComputed, AScrollButtonIsTheOneItsArgumentNamesInTheFlowOfItsScrollContainerAndTheArgumentIsCaseInsensitive) {
  Cs m("<!DOCTYPE html><html><head><style>"
       ".scroller { width: 100px; height: 100px; overflow: auto; }"
       ".scroller::scroll-button(*) { content: \"*\"; }"
       "#physical::scroll-button(UP) { content: \"up\"; }"
       "#logical::scroll-button(Inline-End) { content: \"inline-end\"; }"
       "#lowercase::scroll-button(up) { content: \"up\"; } #lowercase::scroll-button(inline-end) { content: \"inline-end\"; }"
       "</style></head><body><div id=physical class=scroller></div><div id=logical class=scroller></div><div id=lowercase class=scroller></div></body></html>");
  auto content = [&](const char * element, std::string direction) {
    Decl d = m.computed(element, ("::scroll-button(" + direction + ")").c_str());
    return get(d.d, "content");
  };
  EXPECT_EQ(content("#physical", "up"), "\"up\"") << "::scroll-button(UP) is the up button";
  for (const char * other : {"down", "left", "right"}) {
    EXPECT_EQ(content("#physical", other), "\"*\"") << other << ": only the up button has the rule that says UP";
  }
  EXPECT_EQ(content("#logical", "inline-end"), "\"inline-end\"");
  for (const char * other : {"block-start", "inline-start", "block-end"}) {
    EXPECT_EQ(content("#logical", other), "\"*\"") << other;
  }
  EXPECT_EQ(content("#lowercase", "UP"), "\"up\"") << "the argument of getComputedStyle() is ASCII case-insensitive too";
  EXPECT_EQ(content("#lowercase", "Block-Start"), "\"up\"") << "in a horizontal-tb element the block-start button is the up one";
  EXPECT_EQ(content("#lowercase", "INLINE-END"), "\"inline-end\"");
  EXPECT_EQ(content("#lowercase", "Right"), "\"inline-end\"") << "and with ltr the inline-end button is the right one";
  EXPECT_EQ(content("#lowercase", "Down"), "\"*\"");
  EXPECT_EQ(content("#lowercase", "*"), "\"*\"") << "a request of '*' names no one button: only the rule of '*' is for it";
}

/* The same sentences for every flow: a physical direction names the button that points that way, so which flow-relative button it is depends on `writing-mode` and `direction` of the
   scroll container (Writing Modes 4: block-start is the top of a horizontal-tb box, the right of a vertical-rl one and the left of a vertical-lr one; inline-start is the left of an ltr
   horizontal-tb box and the top of an ltr vertical one, and the other side with rtl). A rule for each of the eight arguments is asked for with each of the eight. */
TEST(CssomComputed, TheButtonAPhysicalDirectionNamesIsTheOneOfTheWritingModeAndDirection) {
  struct Flow {
    const char * style;
    const char * up, * right, * down, * left;   /* the flow-relative button each physical direction is */
  };
  const Flow flows[] = {
      {"writing-mode: horizontal-tb; direction: ltr", "block-start", "inline-end", "block-end", "inline-start"},
      {"writing-mode: horizontal-tb; direction: rtl", "block-start", "inline-start", "block-end", "inline-end"},
      {"writing-mode: vertical-rl; direction: ltr", "inline-start", "block-start", "inline-end", "block-end"},
      {"writing-mode: vertical-rl; direction: rtl", "inline-end", "block-start", "inline-start", "block-end"},
      {"writing-mode: vertical-lr; direction: ltr", "inline-start", "block-end", "inline-end", "block-start"},
      {"writing-mode: vertical-lr; direction: rtl", "inline-end", "block-end", "inline-start", "block-start"},
  };
  const char * const logical[] = {"block-start", "inline-start", "inline-end", "block-end"};
  for (const Flow & f : flows) {
    const std::pair<const char *, const char *> physical[] = {{"up", f.up}, {"right", f.right}, {"down", f.down}, {"left", f.left}};
    for (const auto & p : physical) {
      SCOPED_TRACE(std::string(f.style) + "; ::scroll-button(" + p.first + ")");
      Cs m(std::string("<!DOCTYPE html><html><head><style>#e { overflow: auto; ") + f.style + "; } #e::scroll-button(*) { content: \"*\"; } #e::scroll-button(" + p.first +
           ") { content: \"hit\"; }</style></head><body><div id=e></div></body></html>");
      auto content = [&](const char * direction) {
        Decl d = m.computed("#e", (std::string("::scroll-button(") + direction + ")").c_str());
        return get(d.d, "content");
      };
      EXPECT_EQ(content(p.first), "\"hit\"");
      for (const char * l : logical) {
        EXPECT_EQ(content(l), std::string(l) == p.second ? "\"hit\"" : "\"*\"") << l << " (the " << p.first << " button is the " << p.second << " one)";
      }
      for (const char * q : {"up", "right", "down", "left"}) {
        EXPECT_EQ(content(q), std::string(q) == p.first ? "\"hit\"" : "\"*\"") << q;
      }
    }
  }
}

/* The value `getComputedStyle()` gives of a custom property is the computed value, which substitution made: a declaration's own value is trimmed when it is consumed (Syntax 3) and what a
   var() or an if() left at an end of it is not, and both pinned browsers answer "x " for `x var(--empty)` and " x" for `var(--empty) x` (css/css-values/if-conditionals.html expects
   "true_value " of `if( style( --x : 3 ) : true_value )`, the white space after the value of a branch being part of it). The declaration built for the read does not trim it again. */
TEST(CssomComputed, ACustomPropertyKeepsTheBlankThatSubstitutionLeavesAtAnEnd) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#a { --empty:; --x: 3; --p: x var(--empty); --q: var(--empty) x; --r: if( style( --x : 3 ) : true_value ); --s: if(style(--x: 3): a ; else: b )x; --t: if(style(--x: 3): ); --u: y   z }"
       "</style></head><body><p id=a>x</p></body></html>");
  Decl d = m.computed("#a");
  EXPECT_EQ(get(d.d, "--p"), "x ");
  EXPECT_EQ(get(d.d, "--q"), " x");
  EXPECT_EQ(get(d.d, "--r"), "true_value ");
  EXPECT_EQ(get(d.d, "--s"), "a x");
  EXPECT_EQ(get(d.d, "--t"), "");
  EXPECT_EQ(get(d.d, "--u"), "y   z") << "a declaration's own value is trimmed and its inner white space is as written";
  EXPECT_EQ(get(d.d, "--empty"), "");
}

/* A number is shown with fewer digits than it has, and nothing that is computed is computed from what is shown: here the digits that are not shown are the whole of the answer. */
TEST(CssomComputed, WhatIsComputedKeepsTheDigitsThatAreNotShown) {
  Cs m("<!DOCTYPE html><html><head><style id=s>"
       "#a { font-size: 1px }"
       "@property --w { syntax: '<length>'; inherits: true; initial-value: 0px }"
       "#c { --w: 1.23456789px; text-indent: calc((var(--w) - 1px) * 1000000); --i: if(style(--w: 1.23456781px): wrong; style(--w: 1.23456789px): right) }"
       "@container style(--w: 1.23456781px) { #d { color: red } }"
       "@container style(--w: 1.23456789px) { #d { text-align: right } }"
       "</style></head><body><p id=a>x</p><div id=c><p id=d>x</p></div></body></html>");
  GMARK_CSS_Container_Interface ci;
  ASSERT_EQ(gmark_cssom_document_container_interface(m.d(), &ci), GMARK_CSS_OK);
  GMARK_CSS_Conditions_Options co = gmark_css_conditions_options_default();
  co.element_interface = gmark_css_markup_interface(m.page->adapter);
  co.container = &ci;
  GMARK_CSS_Conditions * conditions = nullptr;
  ASSERT_EQ(gmark_css_conditions_new(R(), &co, &conditions), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_set_conditions(m.d(), conditions, nullptr), GMARK_CSS_OK);
  gmark_css_conditions_free(conditions);
  EXPECT_EQ(m.value("#c", "--i"), "right");
  EXPECT_NE(m.value("#d", "color"), "rgb(255, 0, 0)") << "two lengths that are shown alike are not the same length";
  EXPECT_EQ(m.value("#d", "text-align"), "right");

  /* Except where the specification says so. Properties and Values API 1, "Substitution via var()": a var() that references a registered custom property is replaced with "the token sequence
     that would have been produced by serializing the computed value, and tokenizing the resulting string" */
  const std::string shown = m.value("#c", "--w");
  EXPECT_NE(shown, "1.23456789px") << "shown with the digits of any other value";

  /* a rule changed by a script is read again from its text */
  const GMARK_CSSOM_Rule_List * list = nullptr;
  const std::unique_ptr<GMARK_CSSOM_Sheet, decltype(&gmark_cssom_sheet_release)> sheet(m.sheet(m.el("#s")), &gmark_cssom_sheet_release);
  ASSERT_EQ(gmark_cssom_sheet_rules(sheet.get(), &list), GMARK_CSS_OK);
  const std::unique_ptr<GMARK_CSSOM_Rule, decltype(&gmark_cssom_rule_release)> rule(gmark_cssom_rule_list_at(list, 0), &gmark_cssom_rule_release);
  Decl d = style_of(rule.get());
  ASSERT_NE(d.d, nullptr);
  ASSERT_EQ(set(d.d, "text-indent", "calc((" + shown + " - 1px) * 1000000)").st, GMARK_CSS_OK);
  EXPECT_EQ(m.value("#c", "text-indent"), m.value("#a", "text-indent"));
  ASSERT_EQ(set(d.d, "text-indent", "calc((1em - 10px) * 100000000)").st, GMARK_CSS_OK);
  ASSERT_EQ(set(d.d, "font-size", "10.00000004px").st, GMARK_CSS_OK);
  EXPECT_EQ(m.value("#a", "text-indent"), "4px");
  /* and a text that is shown alike is a change all the same */
  const std::string text = "text-indent: calc((1em - 10px) * 100000000); font-size: 10.00000002px";
  ASSERT_EQ(gmark_cssom_decl_set_css_text(d.d, text.data(), text.size(), nullptr), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#a", "text-indent"), "2px");
}

/* Anchor Positioning 1, "Resolution of anchor()" and "Resolution of anchor-size()": "An anchor() function is a resolvable anchor function only if all the following conditions are true:
   It's applied to an absolutely positioned box ... There is a target anchor element for the box it's used on, and the <anchor-name> value specified in the function. If any of these
   conditions are false, the anchor() function computes to its specified fallback value. If no fallback value is specified, it makes the declaration referencing it invalid at
   computed-value time." and, for a function with no <anchor-name>, "If |anchor spec| was not passed, return the default anchor element if it exists, otherwise return nothing", the
   default anchor element being what 'position-anchor' says: "none: The box has no default anchor element" and "normal: If 'position-area' is none, behaves as none. Otherwise, behaves as
   auto" (the implicit anchor element, which a host language defines). The page css-anchor-position/anchor-invalid-fallback.html asks it of an element that has no position-anchor. */
TEST(CssomComputed, AnAnchorFunctionOfABoxThatCannotHaveAnAnchorComputesToItsFallback) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "div { position: absolute; font-size: 10px; }"
       "#sizes { max-width: anchor-size(width, 28%); max-height: calc(28% + anchor-size(height, 1px)); }"
       "#insets { left: anchor(right, 17px); top: calc(8.5% + anchor(top, 1px)); width: anchor-size(width, 42px); }"
       "#em { max-width: anchor-size(width, 2em); margin-left: anchor-size(height, calc(1px + 1em)); }"
       "#nested { max-width: calc(anchor-size(width, 28%) + anchor-size(width, 4px)); }"
       "#math { max-width: anchor-size(width, min(10px, 20px)); }"
       "#static { position: static; top: anchor(top, 5px); }"
       "#relative { position: relative; max-width: anchor-size(width, 7px); }"
       "#none { position-anchor: none; max-width: anchor-size(width, 6px); }"
       "#area { position-area: top; max-width: anchor-size(width, 6px); }"
       "#named { max-width: anchor-size(--a width, 6px); left: anchor(--a right, 3px); }"
       "#auto { position-anchor: auto; max-width: anchor-size(width, 6px); }"
       "#dashed { position-anchor: --a; max-width: anchor-size(width, 6px); }"
       "#matchparent { position-anchor: match-parent; max-width: anchor-size(width, 6px); }"
       "#nofallback { max-width: 30px; max-width: anchor-size(width); left: 5px; left: anchor(left); margin-left: 3px; margin-left: calc(1px + anchor-size(width)); }"
       "#staticnofallback { position: static; top: 4px; top: anchor(top); }"
       "#axis { left: anchor(--a top, 5px); top: anchor(--a top, 6px); right: anchor(top); bottom: anchor(--a left, 8px); }"
       "#logical { inset-inline-start: anchor(--a top, 7px); inset-block-start: anchor(--a top, 9px); inset-inline-end: anchor(--a start, 10px); }"
       "#vertical { writing-mode: vertical-rl; inset-inline-start: anchor(--a top, 7px); inset-block-start: anchor(--a top, 9px); }"
       "#sizeaxis { width: anchor-size(--a height, 11px); }"
       "#calcs { max-height: calc(1px + anchor-size(--a height, 2px)); left: calc(1px + anchor(--a top, 3px)); top: calc(2px + anchor(--a top, 4px)); }"
       "</style></head><body><div id=sizes></div><div id=insets></div><div id=em></div><div id=nested></div><div id=math></div><div id=static></div><div id=relative></div>"
       "<div id=none></div><div id=area></div><div id=named></div><div id=auto></div><div id=dashed></div><div id=matchparent></div><div id=nofallback></div>"
       "<div id=staticnofallback></div><div id=axis></div><div id=logical></div><div id=vertical></div><div id=sizeaxis></div><div id=calcs></div></body></html>");
  auto read = [&](const char * element, const char * property) {
    Decl d = m.computed(element, nullptr);
    return get(d.d, property);
  };
  EXPECT_EQ(read("#sizes", "max-width"), "28%") << "no position-anchor: normal is none when position-area is none, so there is no default anchor element";
  EXPECT_EQ(read("#sizes", "max-height"), "calc(28% + 1px)") << "the fallback takes the place of the function in the calculation";
  EXPECT_EQ(read("#insets", "left"), "17px");
  EXPECT_EQ(read("#insets", "top"), "calc(8.5% + 1px)");
  EXPECT_EQ(read("#insets", "width"), "42px");
  EXPECT_EQ(read("#em", "max-width"), "20px") << "the fallback is a computed value: em is made px";
  EXPECT_EQ(read("#em", "margin-left"), "11px") << "a calculation of lengths is one length";
  EXPECT_EQ(read("#nested", "max-width"), "calc(28% + 4px)");
  EXPECT_EQ(read("#math", "max-width"), "10px");
  EXPECT_EQ(read("#static", "top"), "5px") << "a box that is not absolutely positioned has no anchor";
  EXPECT_EQ(read("#relative", "max-width"), "7px");
  EXPECT_EQ(read("#none", "max-width"), "6px") << "position-anchor: none";
  EXPECT_EQ(read("#area", "max-width"), "anchor-size(width, 6px)") << "position-anchor: normal behaves as auto when position-area is not none: the implicit anchor element is the host's";
  EXPECT_EQ(read("#named", "max-width"), "anchor-size(--a width, 6px)") << "whether an anchor of that name exists is a fact of the boxes";
  EXPECT_EQ(read("#named", "left"), "anchor(--a right, 3px)");
  EXPECT_EQ(read("#auto", "max-width"), "anchor-size(width, 6px)");
  EXPECT_EQ(read("#dashed", "max-width"), "anchor-size(width, 6px)");
  EXPECT_EQ(read("#matchparent", "max-width"), "anchor-size(width, 6px)");
  EXPECT_EQ(read("#nofallback", "max-width"), "none") << "invalid at computed-value time: the initial value of a property that is not inherited, whatever the cascade had below";
  EXPECT_EQ(read("#nofallback", "left"), "auto");
  EXPECT_EQ(read("#nofallback", "margin-left"), "0px") << "a calculation with an anchor function that has no fallback makes the whole declaration invalid";
  EXPECT_EQ(read("#staticnofallback", "top"), "auto");
  /* "If its <anchor-side> specifies a physical keyword, it's specified in an inset property applicable to that axis. (For example, anchor()/left can only be used in 'left', 'right', or a
     logical inset property in the horizontal axis.)": a function that is not is unresolvable, whether or not an anchor of that name exists */
  EXPECT_EQ(read("#axis", "left"), "5px") << "a vertical side in a horizontal property";
  EXPECT_EQ(read("#axis", "top"), "anchor(--a top, 6px)") << "a vertical side in a vertical one: the anchor may exist";
  EXPECT_EQ(read("#axis", "right"), "auto") << "no fallback: invalid at computed-value time";
  EXPECT_EQ(read("#axis", "bottom"), "8px");
  EXPECT_EQ(read("#logical", "inset-inline-start"), "7px") << "the inline axis of a horizontal-tb box is horizontal";
  EXPECT_EQ(read("#logical", "inset-block-start"), "anchor(--a top, 9px)");
  EXPECT_EQ(read("#logical", "inset-inline-end"), "anchor(--a start, 10px)") << "a side that is not physical is of the property's own axis";
  EXPECT_EQ(read("#vertical", "inset-inline-start"), "anchor(--a top, 7px)") << "the inline axis of a vertical-rl box is vertical";
  EXPECT_EQ(read("#vertical", "inset-block-start"), "9px");
  EXPECT_EQ(read("#sizeaxis", "width"), "anchor-size(--a height, 11px)") << "an anchor-size() may name either dimension in any sizing property";
  EXPECT_EQ(read("#calcs", "max-height"), "calc(1px + anchor-size(--a height, 2px))") << "a named function of a calculation is kept";
  EXPECT_EQ(read("#calcs", "left"), "4px") << "a vertical side in a horizontal property, in a calculation";
  EXPECT_EQ(read("#calcs", "top"), "calc(2px + anchor(--a top, 4px))");
}

/* Anchor Positioning 1: "anchor() ... resolves to a <length>", so the fallback of an anchor function may be one: `anchor(top, anchor(--unknown top))`. The page css-anchor-position/anchor-invalid-fallback.html
   asks "Invalid anchor*() within fallback" of `top:anchor(top, anchor(--unknown top))` and `width:anchor-size(width, anchor-size(--unknown width))`, and both browsers keep the declaration (it is
   valid when it is read) and compute `auto` for it when no layout can resolve the name. Here, where whether `--unknown` names an anchor is a fact of the boxes, the declaration is valid and takes the
   place of the outer function (a box with no default anchor), kept as written for the layout, as `anchor(--a right, 3px)` is: it used to be refused when it was read, so a declaration below it,
   `top: 5px; top: anchor(top, anchor(--unknown top))`, was the one that applied. */
TEST(CssomComputed, AnAnchorFunctionMayBeTheFallbackOfAnotherAndIsKeptForTheLayoutWhenItCannotBeResolvedHere) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "div { position: absolute; font-size: 10px; }"
       "#unknown { top: anchor(top, anchor(--unknown top)); width: anchor-size(width, anchor-size(--unknown width)); }"
       "#below { top: 5px; top: anchor(top, anchor(--unknown top)); }"
       "#resolved { top: anchor(top, anchor(top, 5px)); left: calc(1px + anchor(left, anchor(left, 2px))); max-width: anchor-size(width, anchor-size(height, 6em)); }"
       "#deep { top: anchor(top, anchor(top, anchor(top, anchor(top, 9px)))); }"
       "#cross { left: anchor(left, anchor-size(--a width)); }"
       "#static { position: static; top: anchor(top, anchor(--a top, 3px)); }"
       "#wrong { width: anchor-size(width, anchor(top, 5px)); }"
       "</style></head><body><div id=unknown></div><div id=below></div><div id=resolved></div><div id=deep></div><div id=cross></div><div id=static></div><div id=wrong></div></body></html>");
  auto read = [&](const char * element, const char * property) {
    Decl d = m.computed(element, nullptr);
    return get(d.d, property);
  };
  EXPECT_EQ(read("#unknown", "top"), "anchor(--unknown top)");
  EXPECT_EQ(read("#unknown", "width"), "anchor-size(--unknown width)");
  EXPECT_EQ(read("#below", "top"), "anchor(--unknown top)") << "the declaration is valid, so it is the one that applies and not the 5px below it";
  EXPECT_EQ(read("#resolved", "top"), "5px") << "the inner function has a fallback and no anchor to resolve against";
  EXPECT_EQ(read("#resolved", "left"), "3px");
  EXPECT_EQ(read("#resolved", "max-width"), "60px") << "the fallback of the inner function is a computed value: 6em of a font of 10px";
  EXPECT_EQ(read("#deep", "top"), "9px");
  EXPECT_EQ(read("#cross", "left"), "anchor-size(--a width)") << "an anchor-size() is a length wherever an anchor() is, in an inset property";
  EXPECT_EQ(read("#static", "top"), "3px") << "a box that is not absolutely positioned has no anchor: the outer function is its fallback, and so is the inner one";
  EXPECT_EQ(read("#wrong", "width"), "auto") << "anchor() is for the inset properties: the declaration is invalid";
}

/* "for highlight pseudo-elements originating from the root element the inherited value of 'color' is currentColor": the keyword, which each element that inherits it reads as its own color */
TEST(CssomComputed, TheColorOfARootHighlightIsCurrentColorAndStandsForTheColorOfTheElementThatInheritsIt) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "html { color: green; } #c { color: blue; } #d { color: red; } #f { color: black; }"
       "#d::selection { background-color: currentcolor; }"
       "</style></head><body><div id=c><span id=d>x<u id=f>z</u></span><span id=e>y</span></div></body></html>");
  auto read = [&](const char * element, const char * pseudo, const char * property) {
    Decl d = m.computed(element, pseudo);
    return get(d.d, property);
  };
  EXPECT_EQ(read("html", "::selection", "color"), "rgb(0, 128, 0)") << "the root's highlight: the root's color";
  EXPECT_EQ(read("#c", "::selection", "color"), "rgb(0, 0, 255)") << "not the root highlight's color as it was computed: the keyword, read as this element's";
  EXPECT_EQ(read("#d", "::selection", "color"), "rgb(255, 0, 0)");
  EXPECT_EQ(read("#d", "::selection", "background-color"), "rgb(255, 0, 0)") << "currentcolor in another property is the color of the highlight, which is its element's";
  EXPECT_EQ(read("#e", "::selection", "background-color"), "rgba(0, 0, 0, 0)") << "the parent's highlight has none";
  EXPECT_EQ(read("#f", "::selection", "background-color"), "rgb(0, 0, 0)") << "currentcolor is inherited as the keyword, so it is the color of the element that inherits it, not of the one that wrote it";
}

/* Pseudo-Elements 4, "Highlight Pseudo-elements: Cascading and Per-Element Highlight Styles" (WPT css/css-pseudo/highlight-cascade/highlight-cascade-currentcolor-color-mix.html): a highlight color that
   references `currentcolor` "is inherited down the highlight chain unresolved, so that each element resolves currentcolor against its own color". The page: `#mix::selection { color: color-mix(in
   oklab, teal 50%, currentcolor) }`, `#mix { color: red }`, `#mix span { color: blue }`, and the span's `::selection` color is `color-mix(in oklab, teal 50%, blue)`. */
TEST(CssomComputed, AHighlightColorThatHoldsCurrentColorIsInheritedUnresolvedAndResolvedAgainstEachElementsOwnColor) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#mix, #ldmix { color: red; } #mix span, #ldmix span { color: blue; } #mix span span, #ldmix span span { color: green; } #mix span b, #ldmix span b { color: black; }"
       "#mix::selection { color: color-mix(in oklab, teal 50%, currentcolor); }"
       "#ldmix::selection { color: light-dark(color-mix(in oklab, teal 50%, currentcolor), white); }"
       "#mix::selection { background-color: color-mix(in oklab, white 25%, currentcolor); text-decoration-color: color-mix(in oklab, white 25%, currentcolor); }"
       "#refbg { color: color-mix(in oklab, white 25%, color-mix(in oklab, teal 50%, blue)); } #refbgred { color: color-mix(in oklab, white 25%, color-mix(in oklab, teal 50%, red)); }"
       "#own { color: red; } #own::selection { color: color-mix(in oklab, teal 50%, currentcolor); } #own span { color: blue; } #own span::selection { color: yellow; }"
       "#plain { color: red; } #plain::selection { color: color-mix(in oklab, teal 50%, white); } #plain span { color: blue; }"
       "#cur { color: red; } #cur::selection { color: currentcolor; } #cur span { color: blue; }"
       "#refred { color: color-mix(in oklab, teal 50%, red); } #refblue { color: color-mix(in oklab, teal 50%, blue); } #refgreen { color: color-mix(in oklab, teal 50%, green); }"
       "#refblack { color: color-mix(in oklab, teal 50%, black); } #refyellow { color: yellow; } #refwhite { color: white; }"
       "</style></head><body>"
       "<div id=mix>a<span id=m1>b<span id=m2>c</span><b id=m3>d</b></span></div>"
       "<div id=ldmix>a<span id=l1>b</span></div>"
       "<div id=own>a<span id=o1>b</span></div><div id=plain>a<span id=p1>b</span></div><div id=cur>a<span id=c1>b</span></div>"
       "<p id=refbg></p><p id=refbgred></p><p id=refred></p><p id=refblue></p><p id=refgreen></p><p id=refblack></p><p id=refyellow></p><p id=refwhite></p></body></html>");
  auto hl = [&](const char * element) {
    Decl d = m.computed(element, "::selection");
    return get(d.d, "color");
  };
  auto plain = [&](const char * element) {
    Decl d = m.computed(element);
    return get(d.d, "color");
  };
  ASSERT_NE(plain("#refblue"), plain("#refred")) << "the control: the two mixes are different colors";
  EXPECT_EQ(hl("#mix"), plain("#refred")) << "the element that wrote it: the mix against its own color";
  EXPECT_EQ(hl("#m1"), plain("#refblue")) << "the page's assertion: the span's highlight resolves currentcolor against the span's color, and not against the parent's (red)";
  EXPECT_EQ(hl("#m2"), plain("#refgreen")) << "a chain of two: the grandchild reads its own color";
  EXPECT_EQ(hl("#m3"), plain("#refblack")) << "a sibling of the grandchild, by the same chain";
  EXPECT_EQ(hl("#l1"), plain("#refblue")) << "a mix in light-dark() is inherited unresolved too";
  /* the other colors of a highlight keep `currentcolor` in their computed value, and it is the highlight's own `color` (Pseudo-Elements 4: "currentcolor in another property is the color of the highlight"),
     which is what the chain made of it */
  for (const char * property : {"background-color", "text-decoration-color"}) {
    Decl top = m.computed("#mix", "::selection"), child = m.computed("#m1", "::selection");
    EXPECT_EQ(get(top.d, property), plain("#refbgred")) << property << " of the element that wrote it";
    EXPECT_EQ(get(child.d, property), plain("#refbg")) << property << " of the child: against the child's highlight color, the mix against the child's color";
  }
  EXPECT_EQ(hl("#ldmix"), plain("#refred"));
  EXPECT_EQ(hl("#o1"), plain("#refyellow")) << "a highlight that declares its own color does not inherit";
  EXPECT_EQ(hl("#p1"), hl("#plain")) << "the control: a mix that holds no currentcolor is the same at the child, whatever the child's color";
  EXPECT_EQ(hl("#c1"), "rgb(0, 0, 255)") << "currentcolor alone: the keyword, read as the element's color";
}

/* "highlight-cascade-parent-style-change": a highlight inherits from the current style of its parent's highlight, not from one read before */
TEST(CssomComputed, AHighlightInheritsFromTheCurrentStyleOfTheParentsHighlight) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#parent { font-size: 10px; } #parent::selection { text-shadow: green 1em 0; }"
       "</style></head><body><div id=parent><span id=child>x</span></div></body></html>");
  auto shadow = [&](const char * element) {
    Decl d = m.computed(element, "::selection");
    return get(d.d, "text-shadow");
  };
  EXPECT_EQ(shadow("#parent"), "rgb(0, 128, 0) 10px 0px 0px");
  EXPECT_EQ(shadow("#child"), "rgb(0, 128, 0) 10px 0px 0px");
}

/* "highlight-pseudos-computed-search-text": `::search-text:not(:current)` matches the highlight that is not the current match, and `::search-text:current` does not (the pseudo-element asked for
   is not the focused match instance; the document says nothing of a current match) */
TEST(CssomComputed, TheSearchTextHighlightThatIsNotTheCurrentMatchTakesTheNotCurrentRule) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#target::search-text { background-color: blue; color: lime; }"
       "#target::search-text:not(:current) { background-color: green; }"
       "#target::search-text:current { background-color: red; }"
       "</style></head><body><div id=target></div></body></html>");
  Decl d = m.computed("#target", "::search-text");
  EXPECT_EQ(get(d.d, "background-color"), "rgb(0, 128, 0)");
  EXPECT_EQ(get(d.d, "color"), "rgb(0, 255, 0)");
}

/// The state of every element and of every pseudo-element, as a caller that knows the pointer and the focus would give them.
struct FocusTable {
  static uint64_t element_bits, pseudo_bits;
  static size_t links;
  static GMARK_CSS_Element_Interface table;
  static const GMARK_CSS_Element_Interface * adapter;
  static uint64_t state(void * user, GMARK_CSS_Element_Handle e) {
    return adapter->state(user, e) | element_bits;
  }
  static uint64_t pseudo(void *, GMARK_CSS_Element_Handle, const GMARK_CSS_Selector_List *, size_t n) {
    links = n;
    return pseudo_bits;
  }
  static std::function<void(GMARK_CSSOM_Config &)> tweak(bool with_pseudo) {
    return [with_pseudo](GMARK_CSSOM_Config & c) {
      adapter = c.element_interface;
      table = *c.element_interface;
      table.state = &state;
      table.pseudo_state = with_pseudo ? &pseudo : nullptr;
      c.element_interface = &table;
    };
  }
};
uint64_t FocusTable::element_bits = 0, FocusTable::pseudo_bits = 0;
size_t FocusTable::links = 0;
GMARK_CSS_Element_Interface FocusTable::table;
const GMARK_CSS_Element_Interface * FocusTable::adapter = nullptr;

/* Selectors 4, "Pseudo-classing Pseudo-elements": `::file-selector-button:focus` is represented "only when it is in the corresponding state", the button's, which the caller says. With the input
   focused, Chromium 156 and Firefox 158 apply `#f:focus::file-selector-button` and neither `::file-selector-button:focus` nor `:focus-visible` nor `:focus-within`. Without the callback the
   style of the button is not known, and that of the input is. */
TEST(CssomComputed, AUserActionPseudoClassAfterTheFileSelectorButtonIsTheButtonsStateNotTheInputs) {
  const char * page = "<!DOCTYPE html><html><head><style>"
                      "#f::file-selector-button:focus { --focus: y } #f::file-selector-button:focus-visible { --fv: y } #f::file-selector-button:focus-within { --fw: y }"
                      "#f::file-selector-button:hover { --hover: y } #f:focus::file-selector-button { --input: y }"
                      "</style></head><body><input id=f type=file></body></html>";
  {
    FocusTable::element_bits = GMARK_CSS_STATE_FOCUS | GMARK_CSS_STATE_FOCUS_VISIBLE | GMARK_CSS_STATE_FOCUS_WITHIN;
    FocusTable::pseudo_bits = 0;
    Cs m(page, FocusTable::tweak(true));
    Decl d = m.computed("#f", "::file-selector-button");
    EXPECT_EQ(get(d.d, "--focus"), "");
    EXPECT_EQ(get(d.d, "--fv"), "");
    EXPECT_EQ(get(d.d, "--fw"), "");
    EXPECT_EQ(get(d.d, "--input"), "y");
    EXPECT_EQ(FocusTable::links, 1u);
  }
  {
    FocusTable::element_bits = GMARK_CSS_STATE_HOVER;
    FocusTable::pseudo_bits = GMARK_CSS_STATE_HOVER;
    Cs m(page, FocusTable::tweak(true));
    Decl d = m.computed("#f", "::file-selector-button");
    EXPECT_EQ(get(d.d, "--hover"), "y") << "the pointer is on the button";
    EXPECT_EQ(get(d.d, "--input"), "");
  }
  {
    FocusTable::element_bits = GMARK_CSS_STATE_HOVER;
    Cs m(page, FocusTable::tweak(false));
    GMARK_CSS_Status st = GMARK_CSS_OK;
    Decl d = m.computed("#f", "::file-selector-button", &st);
    size_t n = 0;
    EXPECT_EQ(d.d ? gmark_cssom_decl_length(d.d, &n) : st, GMARK_CSS_E_UNSUPPORTED) << "the button's state is not known, and the input's is not a stand-in";
    GMARK_CSSOM_Computed_Failure f;
    std::memset(&f, 0, sizeof f);
    ASSERT_EQ(gmark_cssom_computed_failure(m.d(), &f), GMARK_CSS_OK);
    EXPECT_STREQ(f.callback, "pseudo_state");
  }
  FocusTable::element_bits = FocusTable::pseudo_bits = 0;
}

/* "For any properties not listed above, but which are required to resolve the values of applicable properties, their computed values are copied from those of the originating element,
   ignoring any values specified on the highlight pseudo-element itself." (font-size, line-height, color-scheme and the like; the list of what a highlight supports ends before it) */
TEST(CssomComputed, AHighlightTakesTheValueOfAnUnsupportedPropertyFromTheOriginatingElementAndIgnoresWhatItDeclares) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#a { font-size: 20px; margin-left: 3px; line-height: 30px; } #b { font-size: 12px; }"
       "#a::selection { font-size: 40px; margin-left: 9px; line-height: 99px; width: 77px; color: red; --x: 4px; }"
       "#b::selection { font-size: inherit; margin-left: inherit; }"
       "</style></head><body><div id=a><span id=b>x</span></div></body></html>");
  auto read = [&](const char * element, const char * pseudo, const char * property) {
    Decl d = m.computed(element, pseudo);
    return get(d.d, property);
  };
  EXPECT_EQ(read("#a", "::selection", "font-size"), "20px") << "the declaration on the highlight is ignored";
  EXPECT_EQ(read("#a", "::selection", "margin-left"), "3px") << "also a property that is not inherited: the originating element's value, not the initial one";
  EXPECT_EQ(read("#a", "::selection", "line-height"), "30px");
  EXPECT_EQ(read("#a", "::selection", "width"), "auto");
  EXPECT_EQ(read("#b", "::selection", "font-size"), "12px") << "the originating element's, not the parent's, which inherit would give";
  EXPECT_EQ(read("#b", "::selection", "margin-left"), "0px");
  EXPECT_EQ(read("#a", "::selection", "color"), "rgb(255, 0, 0)") << "a supported property is still the highlight's own";
  EXPECT_EQ(read("#a", "::selection", "--x"), "4px") << "and a custom property is among the supported ones";
}

/* css/css-content/computed-value.html ("initial computed value of content for elements is not none"): the computed value of `content` of ::before and ::after is `none` where the
   specified value is `normal`, and an element's own is `normal`. CSS Content is not among the pinned drafts; Chromium 156 and Firefox 158 both answer so. */
TEST(CssomComputed, TheContentOfBeforeAndAfterThatIsNormalComputesToNone) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#b::before { content: normal; } #c::after { content: 'x'; } #d { display: list-item } #d::marker { content: normal; }"
       "</style></head><body><div id=a></div><div id=b></div><div id=c></div><div id=d></div></body></html>");
  auto read = [&](const char * element, const char * pseudo) {
    Decl d = m.computed(element, pseudo);
    return get(d.d, "content");
  };
  EXPECT_EQ(read("#a", nullptr), "normal") << "an element's own is normal";
  EXPECT_EQ(read("#a", "::before"), "none") << "no rule: the initial value normal, computed to none";
  EXPECT_EQ(read("#a", "::after"), "none");
  EXPECT_EQ(read("#b", "::before"), "none") << "normal written";
  EXPECT_EQ(read("#c", "::after"), "\"x\"") << "a string stays";
  EXPECT_EQ(read("#d", "::marker"), "normal") << "the other pseudo-elements keep normal";
}

/* ---- the declaration ----------------------------------------------------------------------------------------------------------------------------------------- */

/* CSSOM, 7.2: "Return a live CSSStyleProperties object with the following properties: computed flag Set. readonly flag Set." and 6.6: "Setting the cssText attribute must run these
   steps: If the readonly flag is set, then throw a NoModificationAllowedError exception." and "Getting the cssText attribute must run these steps: If the computed flag is set, then return
   the empty string." */
TEST(CssomComputed, EveryMutatorIsNoModificationAndTheCssTextIsEmpty) {
  Cs m(kPage);
  Decl d = m.computed("#a");
  EXPECT_EQ(text_of(d.d), "");
  EXPECT_EQ(set(d.d, "color", "red").st, GMARK_CSS_E_NO_MODIFICATION);
  EXPECT_EQ(set(d.d, "bogus", "red").st, GMARK_CSS_E_NO_MODIFICATION);
  EXPECT_EQ(set(d.d, "color", "").st, GMARK_CSS_E_NO_MODIFICATION);
  EXPECT_EQ(remove(d.d, "color").st, GMARK_CSS_E_NO_MODIFICATION);
  EXPECT_EQ(set_text(d.d, "color: red").st, GMARK_CSS_E_NO_MODIFICATION);
  GMARK_CSSOM_Outcome o;
  EXPECT_EQ(gmark_cssom_decl_idl_set(d.d, "backgroundColor", 15, "red", 3, &o), GMARK_CSS_E_NO_MODIFICATION);
  EXPECT_EQ(get(d.d, "color"), "rgb(10, 20, 30)") << "unchanged";
  EXPECT_EQ(priority(d.d, "color"), "") << "no declaration of a computed style is important";
  EXPECT_EQ(priority(d.d, "margin"), "");
}

TEST(CssomComputed, TheValuesFollowTheCascadeAndInheritance) {
  Cs m(kPage);
  EXPECT_EQ(m.value("#d", "color"), "rgb(10, 20, 30)");
  EXPECT_EQ(m.value("#a", "color"), "rgb(10, 20, 30)") << "inherited from the div";
  EXPECT_EQ(m.value("#s1", "color"), "canvastext") << "the initial value is a system color; the environment of the default context has no color callback to resolve it, and nothing is guessed";
  EXPECT_EQ(m.value("#d", "margin-top"), "7px");
  EXPECT_EQ(m.value("#a", "margin-top"), "0px");
  EXPECT_EQ(m.value("#a", "COLOR"), "rgb(10, 20, 30)") << "a property name is ASCII case-insensitive";
  EXPECT_EQ(m.value("#a", "bogus"), "");
  EXPECT_EQ(m.value("#a", "--bogus"), "");
}

/* "getPropertyValue of a shorthand builds a declaration block of the resolved longhands": the shorthand is written from them. */
TEST(CssomComputed, AShorthandIsWrittenFromTheResolvedLonghands) {
  Cs m("<!DOCTYPE html><html><head><style>#a{margin:1px 2px 3px 4px;padding:5px} #b{margin:1px}</style></head><body><p id=a>x</p><p id=b>y</p></body></html>");
  EXPECT_EQ(m.value("#a", "margin"), "1px 2px 3px 4px");
  EXPECT_EQ(m.value("#b", "margin"), "1px");
  EXPECT_EQ(m.value("#a", "padding"), "5px");
  EXPECT_EQ(m.value("#a", "margin-block"), "1px 3px");
  Decl d = m.computed("#a");
  EXPECT_EQ(origin(d.d, "margin"), "absent-layout") << "margin is a used value, and no layout was given";
  EXPECT_EQ(origin(d.d, "color"), "computed");
  EXPECT_EQ(origin(d.d, "bogus"), "absent");
}

/* CSS Gaps 1 (pinned): "This shorthand property sets column-rule-visibility-items and row-rule-visibility-items to the same value." and "Omitted values are filled in as follows". The
 * bidirectional shorthands are written from the column and row longhands, and are the empty string when the two differ (the Gaps page gap-decorations-bidirectional-shorthands.html;
 * the pin's data listed only the column longhand of rule-visibility-items, so the shorthand read as whichever column value there was). */
TEST(CssomComputed, TheBidirectionalGapShorthandsAreWrittenFromBothAxesAndEmptyWhenTheyDiffer) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#a{column-rule-visibility-items:around;row-rule-visibility-items:between;"
       "column-rule-inset-cap-start:10px;row-rule-inset-cap-start:10px;column-rule-inset-cap-end:5px;row-rule-inset-cap-end:5px;"
       "column-rule-inset-junction-start:10px;row-rule-inset-junction-start:10px;column-rule-inset-junction-end:5px;row-rule-inset-junction-end:5px}"
       "#b{column-rule-visibility-items:around;row-rule-visibility-items:around;column-rule-inset:3px;row-rule-inset:3px}"
       "</style></head><body><p id=a>x</p><p id=b>y</p></body></html>");
  EXPECT_EQ(m.value("#a", "rule-visibility-items"), "");
  EXPECT_EQ(m.value("#b", "rule-visibility-items"), "around");
  EXPECT_EQ(m.value("#a", "rule-inset"), "10px 5px / 10px 5px");
  EXPECT_EQ(m.value("#a", "column-rule-inset"), "10px 5px / 10px 5px");
  EXPECT_EQ(m.value("#b", "rule-inset"), "3px");
}

/* Every shorthand of CSS Gaps 1 that sets the column and the row property "to the same value" (or `gap`, which sets one of each), a value for it, and what it sets: the longhands of the
 * columns with the value of each, the rows having the same under `row-`. */
struct AxisShorthand {
  const char * name;
  const char * value;
  std::vector<std::pair<const char *, const char *>> longhands; /* without the axis */
};

const std::vector<AxisShorthand> & axis_shorthands() {
  static const std::vector<AxisShorthand> all = {
      {"gap", "4px", {{"gap", "4px"}}},
      {"rule", "2px solid rgb(1, 2, 3)", {{"rule-width", "2px"}, {"rule-style", "solid"}, {"rule-color", "rgb(1, 2, 3)"}}},
      {"rule-width", "11px", {{"rule-width", "11px"}}},
      {"rule-style", "dotted", {{"rule-style", "dotted"}}},
      {"rule-color", "rgb(4, 5, 6)", {{"rule-color", "rgb(4, 5, 6)"}}},
      {"rule-break", "intersection", {{"rule-break", "intersection"}}},
      {"rule-visibility-items", "around", {{"rule-visibility-items", "around"}}},
      {"rule-inset", "1px 2px / 3px 4px",
          {{"rule-inset-cap-start", "1px"}, {"rule-inset-cap-end", "2px"}, {"rule-inset-junction-start", "3px"}, {"rule-inset-junction-end", "4px"}}},
      {"rule-inset-start", "5px", {{"rule-inset-cap-start", "5px"}, {"rule-inset-junction-start", "5px"}}},
      {"rule-inset-end", "6px", {{"rule-inset-cap-end", "6px"}, {"rule-inset-junction-end", "6px"}}},
      {"rule-inset-cap", "7px 8px", {{"rule-inset-cap-start", "7px"}, {"rule-inset-cap-end", "8px"}}},
      {"rule-inset-junction", "9px 10px", {{"rule-inset-junction-start", "9px"}, {"rule-inset-junction-end", "10px"}}}};
  return all;
}

TEST(CssomComputed, AGapShorthandSetsTheColumnsAndTheRows) {
  for (const AxisShorthand & s : axis_shorthands()) {
    const std::string name = s.name;
    Cs m("<!DOCTYPE html><html><head><style>p{column-rule-style:solid;row-rule-style:solid} #a{" + name + ":" + s.value + "} #b{" + name + ":" + s.value + ";row-" +
         s.longhands[0].first + ":initial}</style></head><body><p id=a>x</p><p id=b>y</p></body></html>");
    for (const auto & l : s.longhands) {
      for (const char * axis : {"column-", "row-"}) {
        EXPECT_EQ(m.value("#a", std::string(axis) + l.first), l.second) << name << " sets " << axis << l.first;
      }
    }
    EXPECT_EQ(m.value("#a", name), s.value) << name;
    if (name != "gap") { /* which can say two values */
      EXPECT_EQ(m.value("#b", name), "") << name << " of a column and a row that differ";
    }
  }
}

/* The same through CSSOM's setter and the block's text. */
TEST(CssomComputed, AGapShorthandSetByScriptSetsAndRemovesTheColumnsAndTheRows) {
  for (const AxisShorthand & s : axis_shorthands()) {
    const std::string name = s.name;
    Doc doc;
    Decl d(doc);
    ASSERT_EQ(set(d.d, name, s.value).st, GMARK_CSS_OK) << name;
    EXPECT_EQ(length(d.d), 2 * s.longhands.size()) << name;
    for (const auto & l : s.longhands) {
      EXPECT_EQ(get(d.d, std::string("column-") + l.first), l.second) << name;
      EXPECT_EQ(get(d.d, std::string("row-") + l.first), l.second) << name;
    }
    EXPECT_EQ(text_of(d.d), name + ": " + s.value + ";");
    EXPECT_EQ(remove(d.d, std::string("row-") + s.longhands[0].first).st, GMARK_CSS_OK) << name;
    EXPECT_EQ(get(d.d, name), "") << name << " with one row property removed";
    ASSERT_EQ(set(d.d, name, s.value).st, GMARK_CSS_OK) << name;
    EXPECT_EQ(remove(d.d, name).st, GMARK_CSS_OK) << name;
    EXPECT_EQ(length(d.d), 0u) << name;
  }
}

/* Gaps 1 "Serialization": the rule shorthands are written from lists that are "repeater aligned" (the Gaps page gap-decorations-rule-shorthand-from-longhands.tentative.html). */
TEST(CssomComputed, ARuleShorthandIsWrittenFromAlignedListsOfItsLonghands) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#a{column-rule-width:repeat(auto,5px);column-rule-style:repeat(auto,solid);column-rule-color:repeat(auto,rgb(255,0,0))}"
       "#b{column-rule-width:repeat(auto,thin,medium);column-rule-style:solid;column-rule-color:repeat(8,red,blue)}"
       "</style></head><body><p id=a>x</p><p id=b>y</p></body></html>");
  EXPECT_EQ(m.value("#a", "column-rule"), "repeat(auto, 5px solid rgb(255, 0, 0))");
  EXPECT_EQ(m.value("#b", "column-rule"), "");
}

// Color 5 and Color Adjustment 1: a mix that holds `currentcolor` is finished when it is read, in the element's own color scheme, as one without it is when the style is computed.
TEST(CssomComputed, AMixHoldingCurrentcolorIsFinishedInTheElementsColorScheme) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "div{color:rgb(255,0,0)} .dark{color-scheme:dark}"
       "#a,#c{background-color:color-mix(in srgb, currentcolor, Canvas)}"
       "#b,#d{background-color:color-mix(in srgb, rgb(255,0,0), Canvas)}"
       "</style></head><body><div id=a class=dark></div><div id=b class=dark></div><div id=c></div><div id=d></div></body></html>");
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.system_color_palette = true;
  GMARK_CSS_Compute_Options co = gmark_css_compute_options_default();
  co.elements = gmark_css_markup_interface(m.page->adapter);
  GMARK_CSS_Compute_Context * ctx = nullptr;
  ASSERT_EQ(gmark_css_compute_context_new(R(), &env, &co, &ctx, nullptr), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_set_compute_context(m.d(), ctx), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#a", "background-color"), m.value("#b", "background-color"));
  EXPECT_EQ(m.value("#c", "background-color"), m.value("#d", "background-color"));
  EXPECT_NE(m.value("#a", "background-color"), m.value("#c", "background-color")) << "the two schemes have two canvases";
  EXPECT_EQ(gmark_cssom_document_set_compute_context(m.d(), nullptr), GMARK_CSS_OK);
  gmark_css_compute_context_free(ctx);
}

// The computed `background-position` shorthand is written from the style when it is asked for, and from the style of the state the declaration was last read for: a change is seen.
TEST(CssomComputed, ABackgroundPositionReadAfterAChangeIsTheNewOne) {
  Cs m("<!DOCTYPE html><html><body><div id=a style=\"background-position: 5px 9px\"></div></body></html>");
  Decl a = m.computed("#a");
  EXPECT_EQ(get(a.d, "background-position"), "5px 9px");
  set_attr(m.el("#a"), "style", "background-position: 1px 2px");
  EXPECT_EQ(get(a.d, "background-position"), "1px 2px");
  set_attr(m.el("#a"), "style", "");
  EXPECT_EQ(get(a.d, "background-position"), "0% 0%");
}

/* Color 5: contrast-color(currentcolor) is the keyword until it is used; the inner element inherits the function and resolves it against its own color (the Color page
 * contrast-color-currentcolor-inherited.html: black outer gives white, and a white inner that inherits it gives black). */
TEST(CssomComputed, AnInheritedContrastColorOfCurrentcolorIsResolvedAgainstTheInheritingElement) {
  Cs m("<!DOCTYPE html><html><head><style>#a{color:black;background-color:contrast-color(currentcolor)} #b{color:white;background-color:inherit}"
       "#c{color:black;background-color:color-mix(in srgb,currentcolor,red)} #d{color:white;background-color:inherit}</style></head>"
       "<body><div id=a><div id=b></div></div><div id=c><div id=d></div></div></body></html>");
  EXPECT_EQ(m.value("#a", "background-color"), "rgb(255, 255, 255)");
  EXPECT_EQ(m.value("#b", "background-color"), "rgb(0, 0, 0)");
  EXPECT_EQ(m.value("#c", "background-color"), "color(srgb 0.5 0 0)");
  EXPECT_EQ(m.value("#d", "background-color"), "color(srgb 1 0.5 0.5)");
}

/* Values 5, attr() security: "Using an attr()-tainted value as or in a <url> makes a declaration invalid at computed-value time", the substitution value being tainted as a whole when an
 * attr() took part in it, here by naming the property (the Variables page variable-reference-name-substitution-attr-taint.html): a registered <url> property given such a value is its
 * initial value, and the same value without the attr() is the url. */
TEST(CssomComputed, ARegisteredUrlPropertyGivenAnAttrTaintedValueIsItsInitialValue) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "@property --u { syntax: \"<url>\"; inherits: false; initial-value: url(\"https://x.test/initial.png\"); }"
       "#a{--image:url(\"https://x.test/404.png\");--u:var(attr(data-n type(*)))}"
       "#b{--image:url(\"https://x.test/404.png\");--u:var(--image)}"
       "#c{--image:url(\"https://x.test/404.png\");--r:var(attr(data-n type(*)))}"
       "</style></head><body><div id=a data-n=\"--image\"></div><div id=b data-n=\"--image\"></div><div id=c data-n=\"--image\"></div></body></html>");
  EXPECT_EQ(m.value("#a", "--u"), "url(\"https://x.test/initial.png\")");
  EXPECT_EQ(m.value("#b", "--u"), "url(\"https://x.test/404.png\")");
  EXPECT_EQ(m.value("#c", "--r"), "url(\"https://x.test/404.png\")") << "an unregistered custom property is not a url context";
}

/* The names of an HTML element's attributes are lowercase in an HTML document, whatever case they are written in, so attr() finds one whatever case it names it in, as an attribute
 * selector does; only ASCII letters have a case there. */
TEST(CssomComputed, AttrNamesAnAttributeOfAnHtmlElementInAnyCase) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#a{color:attr(DaTa-C type(<color>), red)} #b{color:attr(C\xC3\x98 type(<color>), green)} #c{color:attr(C\xC3\x98 type(<color>), red)}"
       "svg{color:attr(viewbox type(<color>), green)}"
       "</style></head><body><div id=a data-C=green></div><div id=b c\xC3\xB8=red></div><div id=c C\xC3\x98=green></div><svg id=s viewBox=red></svg></body></html>");
  EXPECT_EQ(m.value("#a", "color"), "rgb(0, 128, 0)");
  EXPECT_EQ(m.value("#b", "color"), "rgb(0, 128, 0)");
  EXPECT_EQ(m.value("#c", "color"), "rgb(0, 128, 0)");
  EXPECT_EQ(m.value("#s", "color"), "rgb(0, 128, 0)") << "an SVG element's names keep their case";
}

/* Display 3, 2.7: the children of a grid or flex container are blockified, and an element with `display: contents` generates no box, so what it has as children are the container's
 * items (the Display pages display-contents-blockify-dynamic.html and display-contents-computed-style.html; Chromium 156.0.8078.47 and Firefox 158.0.1 agree on all of this): the
 * grandchild of a grid whose child is `display: contents` is blockified, through any number of them, a `contents` itself stays `contents` (under a grid, a float, absolutely positioned),
 * and the root element, which is blockified, computes `contents` to `block`. */
TEST(CssomComputed, TheChildrenOfADisplayContentsElementAreItemsOfTheContainerAboveIt) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#g{display:grid} #c1{display:contents} #c2{display:contents} #s1{display:inline} #s2{display:inline-block}"
       "#b{display:block} #bc{display:contents} #bs{display:inline-block}"
       "#fl{display:contents;float:left} #ab{display:contents;position:absolute}"
       "</style></head><body>"
       "<div id=g><div id=c1><div id=c2><span id=s1></span><button id=s2></button></div></div></div>"
       "<div id=b><div id=bc><button id=bs></button></div></div><div id=fl></div><div id=ab></div></body></html>");
  EXPECT_EQ(m.value("#c1", "display"), "contents");
  EXPECT_EQ(m.value("#c2", "display"), "contents");
  EXPECT_EQ(m.value("#s1", "display"), "block");
  EXPECT_EQ(m.value("#s2", "display"), "block");
  EXPECT_EQ(m.value("#bs", "display"), "inline-block");
  EXPECT_EQ(m.value("#fl", "display"), "contents");
  EXPECT_EQ(m.value("#ab", "display"), "contents");
}

/* Ruby 1, "Anonymous Ruby Box Generation": "Any in-flow boxes directly contained by a ruby container, ruby base container, ruby annotation container, ruby base box, or ruby annotation box
 * are inlinified" (Display 3, 2.7: a block flow box becomes an inline flow-root, and inlinification has no effect on layout-internal boxes). Firefox 158.0.1 computes every row of this;
 * Chromium 156.0.8078.47 knows only `ruby` and `ruby-text`, and keeps `inline list-item` for a list item. */
TEST(CssomComputed, TheInFlowChildrenOfARubyBoxAreInlinified) {
  const struct {
    const char * specified;
    const char * computed;
  } rows[] = {{"inline", "inline"}, {"block", "inline-block"}, {"inline-block", "inline-block"}, {"flow-root", "inline-block"}, {"list-item", "inline flow-root list-item"},
      {"inline list-item", "inline list-item"}, {"flow-root list-item", "inline flow-root list-item"}, {"flex", "inline-flex"}, {"grid", "inline-grid"},
      {"grid-lanes", "inline-grid-lanes"}, {"table", "inline-table"}, {"inline-table", "inline-table"}, {"ruby", "ruby"}, {"block ruby", "ruby"}, {"math", "inline"}, {"block math", "inline-block"},
      {"run-in", "inline"}, {"run-in flow-root", "inline-block"}, {"-webkit-box", "-webkit-inline-box"}, {"-webkit-inline-box", "-webkit-inline-box"}, {"-webkit-flex", "inline-flex"},
      {"table-row", "table-row"}, {"table-cell", "table-cell"}, {"table-caption", "table-caption"}, {"ruby-base", "ruby-base"}, {"ruby-text", "ruby-text"},
      {"ruby-base-container", "ruby-base-container"}, {"ruby-text-container", "ruby-text-container"}, {"none", "none"}, {"contents", "contents"}};
  for (const char * parent : {"ruby", "block ruby", "ruby-base", "ruby-text", "ruby-base-container", "ruby-text-container"}) {
    for (const auto & row : rows) {
      SCOPED_TRACE(std::string(parent) + " > " + row.specified);
      Cs m(std::string("<!DOCTYPE html><html><body><div style='display:") + parent + "'><div id=c style='display:" + row.specified + "'></div></div></body></html>");
      EXPECT_EQ(m.value("#c", "display"), row.computed);
    }
  }
}

/* "If an inline box (inline flow) is inlinified, it recursively inlinifies all of its in-flow children"; a `display: contents` element has no box, so what it holds is held by the box
 * above it; a box that is not an inline box stops it; and an element that is not in flow is blockified, not inlinified. Both browsers agree on the first three, Firefox on the fourth. */
TEST(CssomComputed, InlinificationReachesThroughInlineBoxesAndDisplayContentsAndStopsAtEverythingElse) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "div{display:block} #r,#r2,#r3,#r4,#r5{display:ruby} .c{display:contents} .i{display:inline} .ib{display:inline-block} .li{display:inline list-item}"
       "#abs{position:absolute} #fix{position:fixed} #fl{float:left} #rel{position:relative} #sp{position:absolute;display:inline} #flt{display:ruby-text;float:left}"
       "#p::before{content:'x';display:block} #p::after{content:'y';display:table} #ct::before{content:'x';display:block}"
       "</style></head><body>"
       "<div id=r><span id=a><span id=b><div id=c><div id=d></div></div></span></span><span class=c id=e><div id=f></div></span><span class=ib><div id=g></div></span>"
       "<span class=li><div id=h></div></span></div>"
       "<div id=r2><div id=abs></div><div id=fix></div><div id=fl></div><div id=rel></div><span id=sp><div id=insp></div></span><div id=flt><div id=inflt></div></div></div>"
       "<div id=r3><span class=c><span class=c><span id=i1><div id=i2></div></span></span></span></div>"
       "<div id=r4><img id=img style='display:block'><svg id=svg style='display:inline'><g id=gg style='display:block'></g></svg></div>"
       "<div id=r5><div style='display:table-cell'><div id=incell></div></div></div>"
       "<div id=p style='display:ruby-text'></div><div id=r6 style='display:ruby'><span id=ct class=c></span></div>"
       "<span><div id=plain></div></span>"
       "<div style='display:flex'><div id=item style='display:ruby'><div id=initem></div></div></div>"
       "<div id=lone style='display:ruby-text'><div id=inlone></div></div><div id=beside></div>"
       "</body></html>");
  EXPECT_EQ(m.value("#a", "display"), "inline");
  EXPECT_EQ(m.value("#b", "display"), "inline");
  EXPECT_EQ(m.value("#c", "display"), "inline-block") << "through two inline boxes";
  EXPECT_EQ(m.value("#d", "display"), "block") << "an inline-block holds blocks";
  EXPECT_EQ(m.value("#f", "display"), "inline-block") << "through display: contents";
  EXPECT_EQ(m.value("#g", "display"), "block");
  EXPECT_EQ(m.value("#h", "display"), "inline-block") << "an inline list item is an inline box";
  EXPECT_EQ(m.value("#abs", "display"), "block");
  EXPECT_EQ(m.value("#fix", "display"), "block");
  EXPECT_EQ(m.value("#fl", "display"), "block");
  EXPECT_EQ(m.value("#rel", "display"), "inline-block") << "a relatively positioned box is in flow";
  EXPECT_EQ(m.value("#sp", "display"), "block");
  EXPECT_EQ(m.value("#insp", "display"), "block") << "an out-of-flow box starts again";
  EXPECT_EQ(m.value("#flt", "display"), "block") << "a floated internal ruby box is a block (Ruby 1)";
  EXPECT_EQ(m.value("#inflt", "display"), "block") << "and so no ruby box";
  EXPECT_EQ(m.value("#i1", "display"), "inline");
  EXPECT_EQ(m.value("#i2", "display"), "inline-block");
  EXPECT_EQ(m.value("#img", "display"), "inline-block");
  EXPECT_EQ(m.value("#svg", "display"), "inline");
  EXPECT_EQ(m.value("#gg", "display"), "block") << "a replaced element is no inline box";
  EXPECT_EQ(m.value("#incell", "display"), "block") << "a table cell is layout-internal: it is not inlinified and it is no ruby box";
  Decl before = m.computed("#p", "::before");
  Decl after = m.computed("#p", "::after");
  EXPECT_EQ(get(before.d, "display"), "inline-block");
  EXPECT_EQ(get(after.d, "display"), "inline-table");
  Decl through = m.computed("#ct", "::before");
  EXPECT_EQ(get(through.d, "display"), "inline-block") << "the pseudo-element of a contents element is held by the ruby box above";
  EXPECT_EQ(m.value("#plain", "display"), "block") << "an inline box that was not inlinified inlinifies nothing";
  EXPECT_EQ(m.value("#item", "display"), "block ruby") << "a flex item is blockified, and is a ruby still";
  EXPECT_EQ(m.value("#initem", "display"), "inline-block");
  EXPECT_EQ(m.value("#inlone", "display"), "inline-block") << "a misparented annotation is wrapped in an anonymous ruby container, and holds its children";
  EXPECT_EQ(m.value("#beside", "display"), "block") << "which holds nothing beside it";
}

/* Display 3, run-in layout: "A run-in box with a flow inner display type inlinifies its contents." Neither browser has run-in. */
TEST(CssomComputed, ARunInBoxInlinifiesItsContents) {
  Cs m("<!DOCTYPE html><html><body><div id=a style='display:run-in'><div id=b style='display:block'></div></div><div id=c style='display:run-in flow-root'><div id=d style='display:block'></div></div></body></html>");
  EXPECT_EQ(m.value("#a", "display"), "run-in") << "a box with nothing above that inlinifies keeps its type";
  EXPECT_EQ(m.value("#b", "display"), "inline-block");
  EXPECT_EQ(m.value("#d", "display"), "block");
}

/* Writing Modes 4, 3.2, through the document: the parent box is the one above any `display: contents`, for an element and for the pseudo-element of a `contents` element, and a change
 * of its writing mode reaches the box below a `contents` element whose own values do not change. SVG elements and replaced ones are no exception, as in both browsers. */
TEST(CssomComputed, TheWritingModeOfTheBoxAboveDecidesThroughDisplayContents) {
  Cs m("<!DOCTYPE html><html><head><style>.c{display:contents;writing-mode:vertical-rl} .c::before{content:'x'} #root::before{content:'y';writing-mode:vertical-lr}"
       "</style></head><body><div id=top><span id=mid class=c><span id=leaf></span></span></div>"
       "<div id=root><img id=img style='writing-mode:vertical-rl'><svg id=svg><g id=g style='writing-mode:vertical-rl'></g></svg></div></body></html>");
  Decl leaf = m.computed("#leaf");
  Decl before = m.computed("#mid", "::before");
  EXPECT_EQ(get(leaf.d, "display"), "inline-block");
  EXPECT_EQ(get(before.d, "display"), "inline-block");
  Decl own = m.computed("#root", "::before");
  EXPECT_EQ(get(own.d, "display"), "inline-block") << "a pseudo-element with a writing mode of its own";
  EXPECT_EQ(m.value("#img", "display"), "inline-block");
  EXPECT_EQ(m.value("#svg", "display"), "inline");
  EXPECT_EQ(m.value("#g", "display"), "inline-block");
  GMARK_Tree_Node * top = m.el("#top");
  ASSERT_EQ(gmark_tree_element_set_attribute(top, nullptr, nullptr, "style", "writing-mode: vertical-rl", 25), GMARK_TREE_OK);
  ASSERT_EQ(m.sync(), GMARK_CSS_OK);
  EXPECT_EQ(m.value("#mid", "display"), "contents");
  EXPECT_EQ(get(leaf.d, "display"), "inline") << "the contents element between did not change";
  EXPECT_EQ(get(before.d, "display"), "inline");
  EXPECT_EQ(m.value("#top", "display"), "inline-block") << "the box that is now the turned one (no style sheet makes a div a block here)";
}

/* `display: math` off MathML computes to `flow`, as the pinned web-platform-tests css-display/display-math-on-non-mathml-elements and display-math-on-pseudo-elements ask and
 * Chromium 156 does: on an HTML or SVG element and on every pseudo-element, a MathML element's included. A MathML element keeps it. */
TEST(CssomComputed, DisplayMathIsAFlowBoxOffMathML) {
  const struct {
    const char * specified;
    const char * flow;
    const char * mathml;
  } rows[] = {{"math", "inline", "math"}, {"inline math", "inline", "math"}, {"math inline", "inline", "math"}, {"block math", "block", "block math"}, {"math block", "block", "block math"}};
  for (const auto & r : rows) {
    SCOPED_TRACE(r.specified);
    const std::string d = std::string("display:") + r.specified;
    Cs m("<!DOCTYPE html><html><head><style>#h::before,#h::after,#row::before{content:'x';" + d + "}</style></head><body>"
         "<div id=h style='" + d + "'></div><svg id=svg style='" + d + "'></svg><math id=math style='" + d + "'><mrow id=row style='" + d + "'></mrow></math></body></html>");
    EXPECT_EQ(m.value("#h", "display"), r.flow);
    EXPECT_EQ(m.value("#svg", "display"), r.flow);
    EXPECT_EQ(m.value("#math", "display"), r.mathml);
    EXPECT_EQ(m.value("#row", "display"), r.mathml);
    Decl before = m.computed("#h", "::before");
    Decl after = m.computed("#h", "::after");
    Decl of_math = m.computed("#row", "::before");
    EXPECT_EQ(get(before.d, "display"), r.flow);
    EXPECT_EQ(get(after.d, "display"), r.flow);
    EXPECT_EQ(get(of_math.d, "display"), r.flow);
  }
  // as a flow box it is then adjusted as any other: blockified, inlinified, and turned by a writing mode of its own
  Cs m("<!DOCTYPE html><html><body><div><div id=fl style='display:math;float:left'></div><div id=turned style='display:math;writing-mode:vertical-rl'></div>"
       "<div id=turnedblock style='display:block math;writing-mode:vertical-rl'></div></div>"
       "<div style='display:ruby'><span><div id=deep style='display:block'></div></span><span id=through style='display:math'><div id=below style='display:block'></div></span></div></body></html>");
  EXPECT_EQ(m.value("#fl", "display"), "block");
  EXPECT_EQ(m.value("#turned", "display"), "inline-block");
  EXPECT_EQ(m.value("#turnedblock", "display"), "flow-root");
  EXPECT_EQ(m.value("#through", "display"), "inline");
  EXPECT_EQ(m.value("#below", "display"), "inline-block") << "an inlinified inline box, which passes it on";
}

/* MathML Core, "The display: block math and display: inline math value": the tabular elements are tables, rows and cells where `display` is of the math kind, and "The float property does not
 * create floating of elements whose parent's computed display value is block math or inline math". Chromium 156 computes `block math` for all of them (and blockifies the children of a math
 * box), Firefox 158 does not take the value; the page decides. */
TEST(CssomComputed, MathMLTabularElementsAreTablesWhereDisplayIsMath) {
  const struct {
    const char * specified;
    const char * mtable;
    const char * mtr;
    const char * mtd;
    const char * mi;
  } rows[] = {{"math", "inline-table", "table-row", "table-cell", "math"},
              {"inline math", "inline-table", "table-row", "table-cell", "math"},
              {"math inline", "inline-table", "table-row", "table-cell", "math"},
              {"block math", "table", "table-row", "table-cell", "block math"},
              {"math block", "table", "table-row", "table-cell", "block math"},
              {"block", "block", "block", "block", "block"},
              {"inline-table", "inline-table", "inline-table", "inline-table", "inline-table"},
              {"table-cell", "table-cell", "table-cell", "table-cell", "table-cell"}};
  for (const auto & r : rows) {
    SCOPED_TRACE(r.specified);
    const std::string d = std::string("display:") + r.specified;
    Cs m("<!DOCTYPE html><html><body><math><mtable id=tb style='" + d + "'><mtr id=tr style='" + d + "'><mtd id=td style='" + d + "'><mi id=mi style='" + d + "'></mi></mtd></mtr></mtable></math>"
         "<div id=dv style='" + d + "'></div></body></html>");
    EXPECT_EQ(m.value("#tb", "display"), r.mtable);
    EXPECT_EQ(m.value("#tr", "display"), r.mtr);
    EXPECT_EQ(m.value("#td", "display"), r.mtd);
    EXPECT_EQ(m.value("#mi", "display"), r.mi) << "another MathML element keeps the math box";
  }
  // The tabular element of another namespace is no table: `mtable` in HTML
  Cs h("<!DOCTYPE html><html><body><mtable id=tb style='display:block math'></mtable></body></html>");
  EXPECT_EQ(h.value("#tb", "display"), "block") << "an HTML element named mtable";
  // The conversion comes before blockification: a positioned row is a block, as a positioned `table-row` is, and a floated one is no float under a math parent, so stays a row
  Cs b("<!DOCTYPE html><html><body><math style='display:block math'><mtr id=abs style='display:math;position:absolute'></mtr><mtr id=fl style='display:math;float:left'></mtr></math>"
       "<math style='display:block flow'><mtable id=outtable style='display:inline math;float:left'></mtable></math></body></html>");
  EXPECT_EQ(b.value("#abs", "display"), "block");
  EXPECT_EQ(b.value("#fl", "display"), "table-row");
  EXPECT_EQ(b.value("#outtable", "display"), "table") << "the parent is a box that is not of the math kind, so the float blockifies";
}

TEST(CssomComputed, AFloatInAMathBoxIsNoReasonToBlockify) {
  Cs m("<!DOCTYPE html><html><body><div id=host><math id=root style='display:math;float:left'>"
       "<mrow id=a style='display:inline math;float:left'><mi id=b style='display:inline math;float:right'></mi></mrow>"
       "<mrow id=c style='display:inline math;position:absolute'></mrow>"
       "<mrow id=d style='display:inline-block;float:left'></mrow></math></div></body></html>");
  EXPECT_EQ(m.value("#root", "display"), "block math") << "its parent is a div";
  EXPECT_EQ(m.value("#a", "display"), "math") << "its parent is a math box";
  EXPECT_EQ(m.value("#b", "display"), "math");
  EXPECT_EQ(m.value("#c", "display"), "block math") << "a positioned box is blockified wherever it is";
  EXPECT_EQ(m.value("#d", "display"), "inline-block") << "nor is an inline-block under a math box floated";
  EXPECT_EQ(m.value("#a", "float"), "left") << "the computed float is what was specified";
}

/* The children's `display` follows the box above them as it changes, and an inherited `display` is adjusted as a declared one is. */
TEST(CssomComputed, InlinificationFollowsAChangeOfTheBoxAbove) {
  Cs m("<!DOCTYPE html><html><body><div id=top style='display:block'><span id=mid><div id=leaf style='display:block'></div><div id=inh style='display:inherit'></div></span></div></body></html>");
  Decl leaf = m.computed("#leaf");
  EXPECT_EQ(get(leaf.d, "display"), "block");
  GMARK_Tree_Node * top = m.el("#top");
  ASSERT_EQ(gmark_tree_element_set_attribute(top, nullptr, nullptr, "style", "display: ruby", 13), GMARK_TREE_OK);
  ASSERT_EQ(m.sync(), GMARK_CSS_OK);
  EXPECT_EQ(get(leaf.d, "display"), "inline-block") << "the span's own value did not change";
  EXPECT_EQ(m.value("#mid", "display"), "inline");
  EXPECT_EQ(m.value("#inh", "display"), "inline");
  ASSERT_EQ(gmark_tree_element_set_attribute(top, nullptr, nullptr, "style", "display: block", 14), GMARK_TREE_OK);
  ASSERT_EQ(m.sync(), GMARK_CSS_OK);
  EXPECT_EQ(get(leaf.d, "display"), "block");
}

/* `grid-lanes` and `inline-grid-lanes` (Grid 3) in the two words that `grid` and `inline-grid` have (Display 3): in either order they compute to the one word, the shortest form, and are
   blockified and make items as it is. */
TEST(CssomComputed, AGridLanesContainerHasItsTwoKeywordForms) {
  const struct { const char * specified; const char * computed; } rows[] = {{"grid-lanes", "grid-lanes"}, {"block grid-lanes", "grid-lanes"}, {"grid-lanes block", "grid-lanes"},
      {"inline-grid-lanes", "inline-grid-lanes"}, {"inline grid-lanes", "inline-grid-lanes"}, {"grid-lanes inline", "inline-grid-lanes"}};
  for (const auto & row : rows) {
    SCOPED_TRACE(row.specified);
    Cs m(std::string("<!DOCTYPE html><html><body><div id=a style='display:") + row.specified + "'><span id=b></span></div><p id=c style='float:left;display:" + row.specified +
         "'></p><p id=d style='position:absolute;display:" + row.specified + "'></p></body></html>");
    EXPECT_EQ(m.value("#a", "display"), row.computed);
    EXPECT_EQ(m.value("#b", "display"), "block");
    EXPECT_EQ(m.value("#c", "display"), "grid-lanes");
    EXPECT_EQ(m.value("#d", "display"), "grid-lanes");
  }
  for (const char * bad : {"grid-lanes grid", "grid-lanes grid-lanes", "grid-lanes list-item", "inline-grid-lanes block", "inline block grid-lanes", "inline inline-grid-lanes"}) {
    Cs m(std::string("<!DOCTYPE html><html><body><div id=a style='display:flex;display:") + bad + "'></div></body></html>");
    EXPECT_EQ(m.value("#a", "display"), "flex") << bad;
  }
}

/* Grid 3: "Grid items are formed and blockified exactly the same as in a regular grid container". Neither browser has `grid-lanes`. */
TEST(CssomComputed, TheItemsOfAGridLanesContainerAreBlockified) {
  Cs m("<!DOCTYPE html><html><body><div style='display:grid-lanes'><span id=a></span><span id=b style='display:inline-grid-lanes'></span><span style='display:contents'><span id=c></span></span></div>"
       "<div style='display:inline-grid-lanes'><span id=d></span></div><span id=e style='display:inline-grid-lanes;float:left'></span></body></html>");
  EXPECT_EQ(m.value("#a", "display"), "block");
  EXPECT_EQ(m.value("#b", "display"), "grid-lanes");
  EXPECT_EQ(m.value("#c", "display"), "block");
  EXPECT_EQ(m.value("#d", "display"), "block");
  EXPECT_EQ(m.value("#e", "display"), "grid-lanes");
}

/* Ruby 1, "Bidi Reordering": "Bidi isolation is forced on all internal ruby boxes and the ruby container: the normal and embed values of unicode-bidi compute to isolate, and bidi-override
 * computes to isolate-override." Firefox 158.0.1 computes every row; Chromium 156.0.8078.47 forces nothing. */
TEST(CssomComputed, ARubyBoxForcesBidiIsolation) {
  const struct {
    const char * specified;
    const char * forced;
  } rows[] = {{"normal", "isolate"}, {"embed", "isolate"}, {"isolate", "isolate"}, {"bidi-override", "isolate-override"}, {"isolate-override", "isolate-override"}, {"plaintext", "plaintext"}};
  const struct {
    const char * display;
    bool ruby;
  } boxes[] = {{"ruby", true}, {"block ruby", true}, {"ruby-base", true}, {"ruby-text", true}, {"ruby-base-container", true}, {"ruby-text-container", true},
      {"block", false}, {"inline", false}, {"inline-block", false}, {"table-cell", false}, {"contents", false}, {"none", false}};
  for (const auto & box : boxes) {
    for (const auto & row : rows) {
      SCOPED_TRACE(std::string(box.display) + " " + row.specified);
      Cs m(std::string("<!DOCTYPE html><html><body><div id=a style='display:") + box.display + ";unicode-bidi:" + row.specified + "'><span id=b style='unicode-bidi:inherit'></span></div></body></html>");
      const std::string want = box.ruby ? row.forced : row.specified;
      EXPECT_EQ(m.value("#a", "unicode-bidi"), want);
      EXPECT_EQ(m.value("#b", "unicode-bidi"), want) << "the computed value is what is inherited";
    }
  }
}

/* The initial value is forced too, `initial` and `unset` with it, a blockified internal box is no ruby box, and a value inherited into a ruby box is forced there. */
TEST(CssomComputed, TheBidiIsolationOfARubyBoxIsOfItsComputedDisplay) {
  Cs m("<!DOCTYPE html><html><body><div id=a style='display:ruby'></div><div id=b style='display:ruby-text;unicode-bidi:initial'></div><div id=c style='display:ruby-text;float:left'></div>"
       "<div id=d style='display:ruby;float:left;unicode-bidi:bidi-override'></div><div style='unicode-bidi:embed'><div id=e style='display:ruby-base;unicode-bidi:inherit'></div></div>"
       "<div id=f style='display:ruby;unicode-bidi:unset'></div></body></html>");
  EXPECT_EQ(m.value("#a", "unicode-bidi"), "isolate");
  EXPECT_EQ(m.value("#b", "unicode-bidi"), "isolate");
  EXPECT_EQ(m.value("#c", "unicode-bidi"), "normal") << "floated: its display is block";
  EXPECT_EQ(m.value("#d", "unicode-bidi"), "isolate-override") << "a floated ruby is a block ruby, which holds a ruby container";
  EXPECT_EQ(m.value("#e", "unicode-bidi"), "isolate");
  EXPECT_EQ(m.value("#f", "unicode-bidi"), "isolate");
  /* what the style says its initial value is */
  GMARK_CSS_Computed_Style * style = nullptr;
  ASSERT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle("#a"), nullptr, 0, &style), GMARK_CSS_OK);
  const GMARK_CSS_Property_Id bidi = gmark_css_registry_find_property(R(), "unicode-bidi", 12);
  EXPECT_TRUE(gmark_css_computed_is_initial(style, bidi));
  gmark_css_computed_free(style);
  ASSERT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle("#d"), nullptr, 0, &style), GMARK_CSS_OK);
  EXPECT_FALSE(gmark_css_computed_is_initial(style, bidi));
  gmark_css_computed_free(style);
}

TEST(CssomComputed, TheRootElementIsBlockifiedAndDisplayContentsOnItComputesToBlock) {
  Cs m("<!DOCTYPE html><html><head><style>html{display:contents} body{display:contents}</style></head><body><p id=p>x</p></body></html>");
  EXPECT_EQ(m.value("html", "display"), "block");
  EXPECT_EQ(m.value("body", "display"), "contents");
}

/* Display 3, Appendix B, through getComputedStyle(): the value is the computed one, so it is what an inheriting child reads, what a float or a flex item keeps, and what the
 * element computes again after its style changes. A pseudo-element is not the element's own box: it keeps `contents` (Chromium 156.0.8078.47). */
TEST(CssomComputed, DisplayContentsOnAnElementCssDoesNotRenderIsNone) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "img,input,br,math,mi,#c,.c{display:contents} #inh{display:inherit} #fl{float:left} #g{display:grid}"
       "img::before,input::before,math::before,mi::marker,div::before{content:'x';display:contents} details::details-content{display:contents}"
       "</style></head><body><img id=i><input id=in><br id=b><div id=c><img id=inh></div><div id=g><img id=item><span id=s class=c><b id=gc></b></span></div>"
       "<img id=fl><math id=m><mi id=mi>x</mi></math><details id=dt><summary>s</summary>t</details></body></html>");
  EXPECT_EQ(m.value("#i", "display"), "none");
  EXPECT_EQ(m.value("#in", "display"), "none");
  EXPECT_EQ(m.value("#b", "display"), "none");
  EXPECT_EQ(m.value("#c", "display"), "contents");
  EXPECT_EQ(m.value("#inh", "display"), "none") << "an inherited contents is adjusted for the element's own box";
  EXPECT_EQ(m.value("#item", "display"), "none");
  EXPECT_EQ(m.value("#s", "display"), "contents");
  EXPECT_EQ(m.value("#gc", "display"), "block") << "the items of the grid are found through the contents that stayed";
  EXPECT_EQ(m.value("#fl", "display"), "none");
  EXPECT_EQ(m.value("#m", "display"), "none");
  EXPECT_EQ(m.value("#mi", "display"), "none");
  for (const char * sel : {"#i", "#in", "#m", "#c"}) {
    Decl before = m.computed(sel, "::before");
    ASSERT_NE(before.d, nullptr) << sel;
    EXPECT_EQ(get(before.d, "display"), "contents") << sel;
  }
  Decl content = m.computed("#dt", "::details-content");
  ASSERT_NE(content.d, nullptr);
  EXPECT_EQ(get(content.d, "display"), "contents");
  /* the cached style of an element is its own: a change of the element's style is computed again, and the elements beside it are not affected */
  Decl live = m.computed("#i");
  EXPECT_EQ(get(live.d, "display"), "none");
  GMARK_Tree_Node * img = m.el("#i");
  ASSERT_EQ(gmark_tree_element_set_attribute(img, nullptr, nullptr, "style", "display: block", 14), GMARK_TREE_OK);
  ASSERT_EQ(m.sync(), GMARK_CSS_OK);
  EXPECT_EQ(get(live.d, "display"), "block");
  ASSERT_EQ(gmark_tree_element_set_attribute(img, nullptr, nullptr, "style", "display: contents", 17), GMARK_TREE_OK);
  ASSERT_EQ(m.sync(), GMARK_CSS_OK);
  EXPECT_EQ(get(live.d, "display"), "none");
  EXPECT_EQ(m.value("#c", "display"), "contents");
}

TEST(CssomComputed, DisplayContentsOnAFrameAndAFramesetIsNone) {
  Cs m("<!DOCTYPE html><html><head><style>frameset,frame{display:contents}</style></head><frameset id=fs><frame id=f></frameset></html>");
  EXPECT_EQ(m.value("#fs", "display"), "none");
  EXPECT_EQ(m.value("#f", "display"), "none");
}

/* Values 5: "If a property value, after property replacement, contains only a single CSS-wide keyword ..., its value is determined as if that keyword were its specified value
 * all along", and `revert-layer` and `revert-rule` are CSS-wide keywords (Cascade 5), so `var(--unknown, revert-layer)` rolls the cascade back as `revert-layer` written there
 * would (the Variables pages revert-layer-in-fallback.html and revert-rule-in-fallback.html: Chromium 156.0.8078.47 passes them, Firefox 158.0.1 answers FAIL for the custom
 * property and the shorthand). The rolled back declaration is the one the cascade would have chosen without the substituted one and what its layer / rule holds. */
TEST(CssomComputed, ARevertLayerThatASubstitutionMakesRollsTheCascadeBack) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "@layer { #child { --x: PASS; margin: 1px; padding-left: 1px; } }"
       "@layer { #parent { --x: FAIL; margin: -1px; padding-left: -1px; }"
       "        #child { --x: var(--unknown, revert-layer); margin: var(--unknown, revert-layer); padding-left: var(--unknown, revert-layer); } }"
       "</style></head><body><div id=parent><div id=child></div></div></body></html>");
  EXPECT_EQ(m.value("#child", "--x"), "PASS");
  EXPECT_EQ(m.value("#child", "margin"), "1px");
  EXPECT_EQ(m.value("#child", "margin-left"), "1px");
  EXPECT_EQ(m.value("#child", "padding-left"), "1px");
}

TEST(CssomComputed, ARevertRuleThatASubstitutionMakesRollsBackToTheRuleBeforeIt) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#child { --x: PASS; margin: 1px; padding-left: 1px; }"
       "#parent { --x: FAIL; margin: -1px; padding-left: -1px; }"
       "#child { --x: var(--unknown, revert-rule); margin: var(--unknown, revert-rule); padding-left: var(--unknown, revert-rule); }"
       "</style></head><body><div id=parent><div id=child></div></div></body></html>");
  EXPECT_EQ(m.value("#child", "--x"), "PASS");
  EXPECT_EQ(m.value("#child", "margin"), "1px");
  EXPECT_EQ(m.value("#child", "padding-left"), "1px");
}

TEST(CssomComputed, ARolledBackDeclarationMayRollBackAgainOrHoldAFunction) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "@layer a { #c { --y: 7px; margin-left: 3px; padding-left: var(--y); } }"
       "@layer b { #c { padding-left: var(--nope, revert-layer); margin-left: var(--nope, revert-layer); } }"
       "@layer c { #c { padding-left: var(--nope, revert-layer); margin-left: var(--nope, revert-layer); } }"
       "@layer d { #lonely { margin-left: var(--nope, revert-layer); } }"
       "</style></head><body><div id=c></div><div id=lonely></div></body></html>");
  EXPECT_EQ(m.value("#c", "margin-left"), "3px") << "two layers roll back, to the third";
  EXPECT_EQ(m.value("#c", "padding-left"), "7px") << "the declaration it rolls back to holds a var()";
  EXPECT_EQ(m.value("#lonely", "margin-left"), "0px") << "nothing is left to roll back to: the property is unset, which is its initial value";
}

/* Images 4, 2.4: "If not specified, it behaves as 1x", and the computed value of a resolution is in dppx: `image-set("a")` computes to `image-set(url("a") 1dppx)` in both pinned
 * browsers, where the specified value is written with `1x` (the Variables page ...attr-taint.html expects the computed form through a var()). */
TEST(CssomComputed, AnImageSetOptionWithNoResolutionComputesToOneDppx) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#a{background-image:image-set(\"a.png\")} #b{background-image:image-set(url(b.png) type(\"image/png\"), \"c.png\" 2x)}"
       "#c{--n:--image;--image:image-set(\"a.png\");background-image:var(var(--n))}"
       "</style></head><body><div id=a></div><div id=b></div><div id=c></div></body></html>");
  EXPECT_EQ(m.value("#a", "background-image"), "image-set(url(\"a.png\") 1dppx)");
  EXPECT_EQ(m.value("#b", "background-image"), "image-set(url(\"b.png\") 1dppx type(\"image/png\"), url(\"c.png\") 2dppx)");
  EXPECT_EQ(m.value("#c", "background-image"), "image-set(url(\"a.png\") 1dppx)");
}

TEST(CssomComputed, AnAllThatASubstitutionMakesARevertLayerRollsEveryPropertyBack) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "@layer { #c { margin-left: 2px; color: rgb(0, 128, 0); } }"
       "@layer { #c { margin-left: 9px; color: red; all: var(--nope, revert-layer); } }"
       "@layer { #d { margin-left: 9px; all: var(--nope, revert-rule); margin-left: 4px; } }"
       "</style></head><body><div id=c></div><div id=d></div></body></html>");
  EXPECT_EQ(m.value("#c", "margin-left"), "2px");
  EXPECT_EQ(m.value("#c", "color"), "rgb(0, 128, 0)");
  EXPECT_EQ(m.value("#d", "margin-left"), "4px") << "a later declaration of the property is not rolled back";
}

/* Images 4, Appendix A (pinned): "Implementations must accept -webkit-image-set() as a parse-time alias of image-set()", "turned into image-set() during parsing"; both browsers
 * write `-webkit-image-set("a")` computed as `image-set(url("a") 1dppx)`. */
TEST(CssomComputed, AWebkitImageSetIsAnImageSet) {
  Cs m("<!DOCTYPE html><html><head><style>#a{background-image:-webkit-image-set(\"a.png\")} #b{background-image:-webkit-image-set(url(b.png) 2x, \"c.png\")}"
       "</style></head><body><div id=a></div><div id=b></div></body></html>");
  EXPECT_EQ(m.value("#a", "background-image"), "image-set(url(\"a.png\") 1dppx)");
  EXPECT_EQ(m.value("#b", "background-image"), "image-set(url(\"b.png\") 2dppx, url(\"c.png\") 1dppx)");
}

TEST(CssomComputed, ANewObjectEachCallAndTheSameValuesInEachWhileNothingMoves) {
  Cs m(kPage);
  Decl a = m.computed("#a");
  Decl b = m.computed("#a");
  EXPECT_NE(a.d, b.d) << "[NewObject]";
  EXPECT_EQ(names(a.d), names(b.d));
  EXPECT_EQ(get(a.d, "color"), get(b.d, "color"));
  const std::string once = dump(a.d);
  EXPECT_EQ(dump(a.d), once) << "two reads at one state are byte-identical";
}

/* ---- live ------------------------------------------------------------------------------------------------------------------------------------------------------- */

TEST(CssomComputed, ADeclarationIsLiveAfterAMutationOfTheDocument) {
  Cs m(kPage);
  Decl a = m.computed("#a");
  EXPECT_EQ(get(a.d, "color"), "rgb(10, 20, 30)");
  const uint64_t v0 = gmark_cssom_decl_version(a.d);
  GMARK_CSSOM_Sheet * sh = m.sheet(m.el("#s"));
  ASSERT_NE(sh, nullptr);
  EXPECT_EQ(insert_rule(sh, "#a{color:orange}", 0).st, GMARK_CSS_OK);
  EXPECT_EQ(get(a.d, "color"), "rgb(255, 165, 0)") << "the same object, after insertRule";
  EXPECT_GT(gmark_cssom_decl_version(a.d), v0);
  EXPECT_EQ(delete_rule(sh, 0), GMARK_CSS_OK);
  EXPECT_EQ(get(a.d, "color"), "rgb(10, 20, 30)");
  gmark_cssom_sheet_release(sh);
}

TEST(CssomComputed, ADeclarationIsLiveAfterAChangeOfTheTreeThroughTheVersionHook) {
  Cs m(kPage);
  Decl a = m.computed("#a");
  EXPECT_EQ(get(a.d, "color"), "rgb(10, 20, 30)");
  set_attr(m.el("#a"), "class", "x");
  EXPECT_EQ(get(a.d, "color"), "rgb(0, 0, 255)");
  set_attr(m.el("#a"), "style", "color: green !important");
  EXPECT_EQ(get(a.d, "color"), "rgb(0, 128, 0)") << "the style attribute is the element interface's";
  set_attr(m.el("#d"), "style", "margin-top: 9px");
  Decl d = m.computed("#d");
  EXPECT_EQ(get(d.d, "margin-top"), "9px");
}

/* The adapter of the Markup tree keeps the classes of the element it was asked about last; an edit of that element's `class` under it must be seen by the next question (the matcher
   asks a sibling's class last when it tests `.sibling + #a`). */
TEST(CssomComputed, AClassSetOnTheElementTheMatcherAskedAboutLastIsSeen) {
  Cs m("<!DOCTYPE html><html><head><style>div{color:red} .sibling + #a{color:green} .on{color:blue}</style></head><body><div id=h></div><div id=a></div><div id=b></div></body></html>");
  Decl a = m.computed("#a");
  EXPECT_EQ(get(a.d, "color"), "rgb(255, 0, 0)");
  set_attr(m.el("#h"), "class", "sibling");
  EXPECT_EQ(get(a.d, "color"), "rgb(0, 128, 0)") << "the previous sibling was asked about last, with no class";
  set_attr(m.el("#h"), "class", "other");
  EXPECT_EQ(get(a.d, "color"), "rgb(255, 0, 0)");
  set_attr(m.el("#a"), "class", "on");
  EXPECT_EQ(get(a.d, "color"), "rgb(0, 0, 255)") << "and the element itself";
}

/* The cost: "n calls over a chain of depth d cost O(d + n) computes, not O(d x n), asserted by a counter." */
TEST(CssomComputed, TheChainIsComputedOnceAndTheNextReadsCostNothing) {
  std::string html = "<!DOCTYPE html><html><head><style>div{color:rgb(1,2,3)}</style></head><body>";
  const int depth = 60;
  for (int i = 0; i < depth; i++) {
    html += "<div id=d" + std::to_string(i) + ">";
  }
  html += "<p id=leaf>x</p>";
  for (int i = 0; i < depth; i++) {
    html += "</div>";
  }
  html += "</body></html>";
  Cs m(html);
  const uint64_t c0 = m.dc().computed_computes;
  EXPECT_EQ(m.value("#leaf", "color"), "rgb(1, 2, 3)");
  const uint64_t first = m.dc().computed_computes - c0;
  EXPECT_GE(first, static_cast<uint64_t>(depth)) << "the chain, html and body included";
  EXPECT_LE(first, static_cast<uint64_t>(depth) + 4);
  for (int i = 0; i < 50; i++) {
    EXPECT_EQ(m.value("#leaf", "color"), "rgb(1, 2, 3)");
  }
  EXPECT_EQ(m.dc().computed_computes - c0, first) << "n more reads: no more computes";
  // a neighbour in the same chain costs one
  const uint64_t before = m.dc().computed_computes;
  EXPECT_EQ(m.value("#d30", "color"), "rgb(1, 2, 3)");
  EXPECT_EQ(m.dc().computed_computes, before) << "an ancestor is in the cache already";
  // a mutation drops the cache: the chain is computed again, once
  GMARK_CSSOM_Sheet * sh = m.sheet(m.el("style"));
  EXPECT_EQ(insert_rule(sh, "p{margin-top:1px}", 0).st, GMARK_CSS_OK);
  gmark_cssom_sheet_release(sh);
  const uint64_t b2 = m.dc().computed_computes;
  EXPECT_EQ(m.value("#leaf", "margin-top"), "1px");
  EXPECT_GE(m.dc().computed_computes - b2, static_cast<uint64_t>(depth));
  EXPECT_LE(m.dc().computed_computes - b2, static_cast<uint64_t>(depth) + 4);
}

/* "A config with neither the version hook nor `tree_changed` disables cross-call caching: each `getComputedStyle` read recomputes its chain (counted)". */
TEST(CssomComputed, WithNoHookAndNoNotificationEveryReadComputesItsChain) {
  Cs m(kPage, [](GMARK_CSSOM_Config & c) {
    c.tree_version = nullptr;
    c.tree_version_user = nullptr;
  });
  const uint64_t c0 = m.dc().computed_computes;
  EXPECT_EQ(m.value("#a", "color"), "rgb(10, 20, 30)");
  const uint64_t one = m.dc().computed_computes - c0;
  EXPECT_GE(one, 3u);
  EXPECT_EQ(m.value("#a", "color"), "rgb(10, 20, 30)");
  EXPECT_EQ(m.dc().computed_computes - c0, 2 * one) << "nothing is cached across calls";
  // and each call of one object reads again
  Decl a = m.computed("#a");
  const uint64_t before = m.dc().computed_computes;
  (void)get(a.d, "color");
  (void)get(a.d, "width");
  EXPECT_EQ(m.dc().computed_computes - before, 2 * one);
}

TEST(CssomComputed, WithTheNotificationTheCacheIsKeptUntilTheTreeChanges) {
  Cs m(kPage, [](GMARK_CSSOM_Config & c) {
    c.tree_version = nullptr;
    c.tree_version_user = nullptr;
    c.computed_trust_tree_changed = true;
  });
  EXPECT_EQ(m.value("#a", "color"), "rgb(10, 20, 30)");
  const uint64_t c0 = m.dc().computed_computes;
  EXPECT_EQ(m.value("#a", "color"), "rgb(10, 20, 30)");
  EXPECT_EQ(m.dc().computed_computes, c0);
  set_attr(m.el("#a"), "class", "x");
  EXPECT_EQ(m.value("#a", "color"), "rgb(10, 20, 30)") << "the caller has not said: the cache answers";
  gmark_cssom_document_tree_changed(m.d());
  EXPECT_EQ(m.value("#a", "color"), "rgb(0, 0, 255)");
}

TEST(CssomComputed, TheCacheIsBoundedAndTheAnswerDoesNotDependOnIt) {
  std::string html = "<!DOCTYPE html><html><head><style>div{color:rgb(1,2,3)} #leaf{margin-top:3px}</style></head><body>";
  for (int i = 0; i < 40; i++) {
    html += "<div>";
  }
  html += "<p id=leaf>x</p>";
  for (int i = 0; i < 40; i++) {
    html += "</div>";
  }
  html += "</body></html>";
  Cs bounded(html, [](GMARK_CSSOM_Config & c) { c.max_cached_styles = 5; });
  Cs unbounded(html);
  Decl a = bounded.computed("#leaf");
  Decl b = unbounded.computed("#leaf");
  EXPECT_EQ(names(a.d), names(b.d));
  for (const std::string & n : names(a.d)) {
    EXPECT_EQ(get(a.d, n), get(b.d, n)) << n;
  }
  EXPECT_LE(bounded.dc().cached_styles, 5u);
  EXPECT_GT(bounded.dc().computed_cache_evictions, 0u);
  EXPECT_EQ(unbounded.dc().computed_cache_evictions, 0u);
  EXPECT_GE(unbounded.dc().cached_styles, 40u);
}

/* ---- resolved values --------------------------------------------------------------------------------------------------------------------------------------- */

/* CSSOM, 9: "background-color, border-block-end-color, ... box-shadow, caret-color, color, outline-color: A resolved value special case property like color ... The resolved value is
   the used value." The used value of `currentcolor` is the element's color. */
TEST(CssomComputed, TheUsedValueOfCurrentcolorIsTheElementsColor) {
  Cs m(kPage);
  EXPECT_EQ(m.value("#a", "background-color"), "rgb(10, 20, 30)") << "p{background-color: currentcolor}";
  EXPECT_EQ(m.value("#a", "border-top-color"), "rgb(10, 20, 30)") << "the initial value of the border colors is currentcolor";
  EXPECT_EQ(m.value("#a", "outline-color"), "rgb(10, 20, 30)") << "the initial value in the pin is auto, whose used value is the current color: both browsers answer so";
  EXPECT_EQ(m.value("#a", "caret-color"), "rgb(10, 20, 30)");
  EXPECT_EQ(m.value("#a", "text-decoration-color"), "rgb(10, 20, 30)") << "Color 4, 15: \"The resolved value of a <color> is its used value\", in a property section 9 does not list too";
  Decl d = m.computed("#a");
  EXPECT_EQ(origin(d.d, "background-color"), "used");
  EXPECT_EQ(origin(d.d, "border-left-color"), "used");
  EXPECT_EQ(origin(d.d, "color"), "computed");
  EXPECT_EQ(origin(d.d, "text-decoration-color"), "used");
  EXPECT_EQ(origin(d.d, "display"), "computed");
}

/* Color 4, 15.1: "If the sRGB color was explicitly specified by the author as a named color, ... The computed and used value is the corresponding sRGB color"; 16.2: "the serialized
   computed value of transparent is the string rgba(0, 0, 0, 0)". Every <color> in a value is resolved, wherever the value is. */
TEST(CssomComputed, EveryColorInAValueIsItsUsedValue) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#a{color:red;background-image:linear-gradient(red, transparent 50%, currentcolor);text-shadow:1px 2px blue, 3px 4px currentcolor;"
       "text-emphasis-color:navy;border-top-color:transparent;scrollbar-color:red blue;filter:drop-shadow(1px 1px purple)}"
       "</style></head><body><p id=a>x</p></body></html>");
  EXPECT_EQ(m.value("#a", "color"), "rgb(255, 0, 0)");
  EXPECT_EQ(m.value("#a", "background-image"), "linear-gradient(rgb(255, 0, 0), rgba(0, 0, 0, 0) 50%, rgb(255, 0, 0))");
  EXPECT_EQ(m.value("#a", "text-shadow"), "rgb(0, 0, 255) 1px 2px 0px, rgb(255, 0, 0) 3px 4px 0px");
  EXPECT_EQ(m.value("#a", "text-emphasis-color"), "rgb(0, 0, 128)");
  EXPECT_EQ(m.value("#a", "border-top-color"), "rgba(0, 0, 0, 0)");
  EXPECT_EQ(m.value("#a", "scrollbar-color"), "rgb(255, 0, 0) rgb(0, 0, 255)");
  EXPECT_EQ(m.value("#a", "filter"), "drop-shadow(rgb(128, 0, 128) 1px 1px 0px)");
  EXPECT_EQ(m.value("#a", "accent-color"), "auto") << "auto is not a color";
}

/* Filter Effects 1, "Computed Values of Filter Functions": "drop-shadow() starts with the computed value of <color>"; CSSOM and Color 4: "The resolved value of a <color> is its used value", so a named
   color is its sRGB color (Color 4: "The computed and used value is the corresponding sRGB color"), `currentcolor` is the element's color, and a missing color is `currentcolor`. The cases are the
   ones Chromium 156.0.8078.47 and Firefox 158.0.1 answered alike for `getComputedStyle(div).filter` on a `div` with `color: green` and `--c: blue` (probed 2026-11-19; they differ only on the
   system colors, which the environment resolves). Each is a witness: the color first and as `rgb()` or `rgba()`, a color space as its function, the lengths absolute. */
TEST(CssomComputed, TheResolvedValueOfADropShadowIsWhatBothBrowsersAnswer) {
  struct C {
    const char * property;
    const char * specified;
    const char * resolved;
  };
  const C cases[] = {
      {"filter", "drop-shadow(red 1px 2px)", "drop-shadow(rgb(255, 0, 0) 1px 2px 0px)"},
      {"filter", "drop-shadow(1px 2px red)", "drop-shadow(rgb(255, 0, 0) 1px 2px 0px)"},
      {"filter", "drop-shadow(1px 2px)", "drop-shadow(rgb(0, 128, 0) 1px 2px 0px)"},
      {"filter", "drop-shadow(currentcolor 1px 2px)", "drop-shadow(rgb(0, 128, 0) 1px 2px 0px)"},
      {"filter", "drop-shadow(currentColor 1px 2px 3px)", "drop-shadow(rgb(0, 128, 0) 1px 2px 3px)"},
      {"filter", "drop-shadow(1px 2px 3px currentcolor)", "drop-shadow(rgb(0, 128, 0) 1px 2px 3px)"},
      {"filter", "drop-shadow(#f00 1px 2px)", "drop-shadow(rgb(255, 0, 0) 1px 2px 0px)"},
      {"filter", "drop-shadow(#f008 1px 2px)", "drop-shadow(rgba(255, 0, 0, 0.533) 1px 2px 0px)"},
      {"filter", "drop-shadow(rgb(1 2 3) 1px 2px)", "drop-shadow(rgb(1, 2, 3) 1px 2px 0px)"},
      {"filter", "drop-shadow(rgb(1 2 3 / 50%) 1px 2px)", "drop-shadow(rgba(1, 2, 3, 0.5) 1px 2px 0px)"},
      {"filter", "drop-shadow(rgba(1,2,3,0.5) 1px 2px)", "drop-shadow(rgba(1, 2, 3, 0.5) 1px 2px 0px)"},
      {"filter", "drop-shadow(hsl(120 100% 50%) 1px 2px)", "drop-shadow(rgb(0, 255, 0) 1px 2px 0px)"},
      {"filter", "drop-shadow(transparent 1px 2px)", "drop-shadow(rgba(0, 0, 0, 0) 1px 2px 0px)"},
      {"filter", "drop-shadow(lab(50% 20 30) 1px 2px)", "drop-shadow(lab(50 20 30) 1px 2px 0px)"},
      {"filter", "drop-shadow(color(srgb 1 0 0) 1px 2px)", "drop-shadow(color(srgb 1 0 0) 1px 2px 0px)"},
      {"filter", "drop-shadow(color(display-p3 1 0 0) 1px 2px)", "drop-shadow(color(display-p3 1 0 0) 1px 2px 0px)"},
      {"filter", "drop-shadow(oklch(60% 0.2 30) 1px 2px)", "drop-shadow(oklch(0.6 0.2 30) 1px 2px 0px)"},
      {"filter", "drop-shadow(light-dark(red, blue) 1px 2px)", "drop-shadow(rgb(255, 0, 0) 1px 2px 0px)"},
      {"filter", "drop-shadow(color-mix(in srgb, red, blue) 1px 2px)", "drop-shadow(color(srgb 0.5 0 0.5) 1px 2px 0px)"},
      {"filter", "drop-shadow(var(--c) 1px 2px)", "drop-shadow(rgb(0, 0, 255) 1px 2px 0px)"},
      {"filter", "drop-shadow(1px 2px var(--c))", "drop-shadow(rgb(0, 0, 255) 1px 2px 0px)"},
      {"filter", "drop-shadow(rebeccapurple 1px 2px)", "drop-shadow(rgb(102, 51, 153) 1px 2px 0px)"},
      {"filter", "drop-shadow(RED 1px 2px)", "drop-shadow(rgb(255, 0, 0) 1px 2px 0px)"},
      {"filter", "drop-shadow(red 1em 2em)", "drop-shadow(rgb(255, 0, 0) 16px 32px 0px)"},
      {"filter", "drop-shadow(red 0 0)", "drop-shadow(rgb(255, 0, 0) 0px 0px 0px)"},
      {"filter", "drop-shadow(red 1px 2px 0)", "drop-shadow(rgb(255, 0, 0) 1px 2px 0px)"},
      {"filter", "drop-shadow(red calc(1px + 2px) 2px)", "drop-shadow(rgb(255, 0, 0) 3px 2px 0px)"},
      {"filter", "drop-shadow(red 1px 2px) blur(2px)", "drop-shadow(rgb(255, 0, 0) 1px 2px 0px) blur(2px)"},
      {"filter", "blur(2px) drop-shadow(1px 2px)", "blur(2px) drop-shadow(rgb(0, 128, 0) 1px 2px 0px)"},
      {"filter", "drop-shadow(red 1px 2px) drop-shadow(blue 3px 4px)", "drop-shadow(rgb(255, 0, 0) 1px 2px 0px) drop-shadow(rgb(0, 0, 255) 3px 4px 0px)"},
      {"filter", "hue-rotate(0) brightness(150%) contrast(2) grayscale(50%) invert(1) opacity(50%) saturate(2) sepia(1) blur(1px)", "hue-rotate(0deg) brightness(1.5) contrast(2) grayscale(0.5) invert(1) opacity(0.5) saturate(2) sepia(1) blur(1px)"},
      {"filter", "url(#f) drop-shadow(red 1px 2px)", "url(\"#f\") drop-shadow(rgb(255, 0, 0) 1px 2px 0px)"},
      {"filter", "drop-shadow(from-origin 1px 2px)", "none"},
      {"filter", "none", "none"},
  };
  for (const C & c : cases) {
    Cs m(std::string("<!DOCTYPE html><html><body><div id=a style=\"color:green;--c:blue;") + c.property + ":" + c.specified + "\"></div></body></html>");
    EXPECT_EQ(m.value("#a", c.property), c.resolved) << c.property << ": " << c.specified;
  }
}

/* CSSOM, "serialize a CSS value": "If component values can be omitted or replaced with a shorter representation without changing the meaning of the value, omit/replace them." The computed
   value of text-shadow is four lengths (a spread of 0px when none is written) and that of text-emphasis-style a pair of fill and shape; their resolved values are the shortest forms,
   which is what both browsers write (a zero spread is left out and `filled`, which a lone shape means, is left out). The spread stays when it is not zero, `open` stays, and the
   blur stays (Backgrounds 3 has it before the spread, and both browsers keep it). The computed value itself is unchanged. */
TEST(CssomComputed, TheResolvedValueOfAShadowAndAnEmphasisStyleIsTheShortestForm) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#a{text-shadow:red 1px 2px 3px 4px, blue 1px 2px 3px 0px inset, green 5px 6px;text-emphasis-style:filled triangle}"
       "#b{text-shadow:none;text-emphasis-style:open triangle}"
       "#c{text-emphasis-style:filled}"
       "#d{text-emphasis-style:open;text-shadow:red 1px 2px 0 0}"
       "#e{text-emphasis-style:'x'}"
       "#f{text-emphasis:filled dot red}"
       "</style></head><body><p id=a>x</p><p id=b>x</p><p id=c>x</p><p id=d>x</p><p id=e>x</p><p id=f>x</p></body></html>");
  EXPECT_EQ(m.value("#a", "text-shadow"), "rgb(255, 0, 0) 1px 2px 3px 4px, rgb(0, 0, 255) 1px 2px 3px inset, rgb(0, 128, 0) 5px 6px 0px");
  EXPECT_EQ(m.value("#a", "text-emphasis-style"), "triangle");
  EXPECT_EQ(m.value("#b", "text-shadow"), "none");
  EXPECT_EQ(m.value("#b", "text-emphasis-style"), "open triangle");
  EXPECT_EQ(m.value("#c", "text-emphasis-style"), "circle") << "a lone filled computes to circle in a horizontal mode";
  EXPECT_EQ(m.value("#d", "text-emphasis-style"), "open circle");
  EXPECT_EQ(m.value("#d", "text-shadow"), "rgb(255, 0, 0) 1px 2px 0px") << "an explicit zero spread is left out too";
  EXPECT_EQ(m.value("#e", "text-emphasis-style"), "\"x\"");
  EXPECT_EQ(m.value("#f", "text-emphasis-style"), "dot");
  EXPECT_EQ(m.value("#f", "text-emphasis"), "dot rgb(255, 0, 0)");
}

TEST(CssomComputed, ACurrentcolorInsideAColorMixAndABoxShadowIsReplacedAndTheMixComputed) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#a{color:rgb(255,0,0);background-color:color-mix(in srgb, currentcolor, rgb(0,0,255));box-shadow:1px 2px 3px currentcolor}"
       "#b{color:rgb(0,0,255);box-shadow:1px 2px 3px red, 4px 5px currentcolor}</style></head><body><p id=a>x</p><p id=b>y</p></body></html>");
  EXPECT_EQ(m.value("#a", "background-color"), "color(srgb 0.5 0 0.5)") << "color-mix(in srgb) with currentcolor in its place";
  EXPECT_EQ(m.value("#a", "box-shadow-color"), "rgb(255, 0, 0)");
  EXPECT_EQ(m.value("#b", "box-shadow-color"), "rgb(255, 0, 0), rgb(0, 0, 255)");
  Decl d = m.computed("#a");
  EXPECT_EQ(origin(d.d, "background-color"), "used");
  EXPECT_EQ(origin(d.d, "box-shadow"), "used") << "a shorthand is used when a longhand is";
}

/* ---- the used values: the layout interface --------------------------------------------------------------------------------------------------------------- */

/* CSSOM, 9: "height ... A resolved value special case property like height defined in another specification: If the property applies to the element or pseudo-element and the resolved
   value of the display property is not none or contents, then the resolved value is the used value. Otherwise the resolved value is the computed value." */
TEST(CssomComputed, AUsedValueComesFromTheLayoutWhenThePropertyAppliesAndDisplayIsNotNone) {
  Layout lay;
  lay.used["width"] = "49.5px";
  lay.used["margin-top"] = "7px";
  lay.used["height"] = "n/a";   // "does not apply, use computed"
  Cs m("<!DOCTYPE html><html><head><style>p{width:50px;height:12px;margin-top:3px} .n{display:none} .c{display:contents}</style></head><body>"
       "<p id=a>x</p><p id=n class=n>y</p><p id=c class=c>z</p></body></html>",
      [&](GMARK_CSSOM_Config & c) { lay.install(c); });
  Decl a = m.computed("#a");
  EXPECT_EQ(get(a.d, "width"), "49.5px");
  EXPECT_EQ(get(a.d, "margin-top"), "7px");
  EXPECT_EQ(get(a.d, "height"), "12px") << "the layout said it does not apply";
  EXPECT_EQ(origin(a.d, "width"), "used");
  EXPECT_EQ(origin(a.d, "height"), "computed");
  EXPECT_EQ(get(a.d, "min-width"), "0px") << "an auto minimum size of a block is zero (Sizing 3), by the rule of the library, not by layout";
  EXPECT_EQ(origin(a.d, "min-width"), "used");
  Decl n = m.computed("#n");
  EXPECT_EQ(get(n.d, "width"), "50px") << "display: none";
  EXPECT_EQ(origin(n.d, "width"), "computed");
  Decl c = m.computed("#c");
  EXPECT_EQ(get(c.d, "width"), "50px") << "display: contents";
  EXPECT_EQ(get(c.d, "margin-top"), "3px");
  for (const std::string & asked : lay.asked) {
    EXPECT_NE(asked, "min-width");
    EXPECT_NE(asked, "color");
  }
}

TEST(CssomComputed, WithoutALayoutTheComputedValueStandsInAndTheOriginSaysSo) {
  Cs m(kPage);
  EXPECT_EQ(m.value("#a", "width"), "50px");
  Decl a = m.computed("#a");
  EXPECT_EQ(origin(a.d, "width"), "absent-layout");
  EXPECT_EQ(origin(a.d, "line-height"), "absent-layout");
  EXPECT_EQ(origin(a.d, "margin-top"), "absent-layout");
  EXPECT_EQ(origin(a.d, "padding-left"), "absent-layout");
  EXPECT_EQ(origin(a.d, "top"), "computed") << "the element is not positioned: the computed value, and layout is not needed to know it";
  Layout lay;
  lay.has_used = false;
  Cs m2(kPage, [&](GMARK_CSSOM_Config & c) { lay.install(c); });
  Decl b = m2.computed("#a");
  EXPECT_EQ(origin(b.d, "width"), "absent-layout") << "an interface with no used_value is no layout";
}

/* CSSOM, 9: "bottom, left, inset-block-end, ... top: If the property applies to a positioned element and the resolved value of the display property is not none or contents, and the
   property is not over-constrained, then the resolved value is the used value. Otherwise the resolved value is the computed value." */
TEST(CssomComputed, AnInsetIsUsedOnlyForAPositionedElement) {
  Layout lay;
  lay.used["top"] = "11px";
  lay.used["left"] = "n/a";   // over-constrained
  Cs m("<!DOCTYPE html><html><head><style>p{top:5px;left:6px} .rel{position:relative} .st{position:static}</style></head><body>"
       "<p id=a class=rel>x</p><p id=b class=st>y</p><p id=c>z</p></body></html>",
      [&](GMARK_CSSOM_Config & c) { lay.install(c); });
  Decl a = m.computed("#a");
  EXPECT_EQ(get(a.d, "top"), "11px");
  EXPECT_EQ(get(a.d, "left"), "6px") << "over-constrained: the computed value";
  EXPECT_EQ(origin(a.d, "top"), "used");
  Decl b = m.computed("#b");
  EXPECT_EQ(get(b.d, "top"), "5px") << "not positioned";
  EXPECT_EQ(origin(b.d, "top"), "computed");
  EXPECT_EQ(get(m.computed("#c").d, "top"), "5px");
  Layout none;
  Cs m2("<!DOCTYPE html><html><head><style>p{top:5px;position:absolute}</style></head><body><p id=a>x</p></body></html>", [&](GMARK_CSSOM_Config & c) { none.install(c); });
  Decl x = m2.computed("#a");
  EXPECT_EQ(origin(x.d, "top"), "computed") << "no answer from the layout stub for top: it does not apply";
  EXPECT_EQ(none.asked.size() > 0, true);
}

/* CSSOM, 9: "line-height: The resolved value is normal if the computed value is normal, or the used value otherwise." */
TEST(CssomComputed, LineHeightIsNormalOrTheUsedValue) {
  Layout lay;
  lay.used["line-height"] = "24px";
  Cs m(kPage, [&](GMARK_CSSOM_Config & c) { lay.install(c); });
  EXPECT_EQ(m.value("#a", "line-height"), "24px");
  EXPECT_EQ(m.value("#s1", "line-height"), "normal");
  const size_t asked = lay.asked.size();
  Decl s = m.computed("#s1");
  EXPECT_EQ(origin(s.d, "line-height"), "computed");
  EXPECT_EQ(std::count(lay.asked.begin() + static_cast<long>(asked), lay.asked.end(), "line-height"), 0) << "normal is not asked of the layout";
}

/* CSSOM, 9: "line-height: The resolved value is normal if the computed value is normal, or the used value otherwise." The used value of a line-height that is an absolute length is that
   length (CSS Inline 3: "Computed value: for <length> the absolute length"), a fact that needs no box: it is answered without the layout, with or without one, and with a layout the
   layout is not asked. A number is the font size times it, a fact of the layout as before; a percentage is computed to a length, and is answered. */
TEST(CssomComputed, AnAbsoluteLineHeightIsItsOwnUsedValueWithoutALayout) {
  const char * page = "<!DOCTYPE html><html><head><style>"
                      "#a{line-height:35px;font:12px/20px serif} #b{line-height:0px} #c{line-height:3em;font-size:10px} #d{line-height:1.5} #e{line-height:150%}"
                      "</style></head><body><p id=a>x</p><p id=b>x</p><p id=c>x</p><p id=d>x</p><p id=e>x</p></body></html>";
  Cs bare(page);
  EXPECT_EQ(bare.value("#a", "line-height"), "20px");
  EXPECT_EQ(bare.value("#a", "font"), "12px / 20px serif");
  EXPECT_EQ(bare.value("#b", "line-height"), "0px");
  EXPECT_EQ(bare.value("#c", "line-height"), "30px");
  Decl a = bare.computed("#a");
  EXPECT_EQ(origin(a.d, "line-height"), "used") << "no layout was needed, none was missing";
  EXPECT_EQ(origin(a.d, "font-size"), "computed");
  EXPECT_EQ(origin(bare.computed("#d").d, "line-height"), "absent-layout") << "a number is the font size times it";
  EXPECT_EQ(bare.value("#e", "line-height"), "24px") << "a percentage is computed to the absolute length it is of the font size (16px)";
  EXPECT_EQ(origin(bare.computed("#e").d, "line-height"), "used");
  Layout lay;
  lay.used["line-height"] = "99px";
  Cs m(page, [&](GMARK_CSSOM_Config & c) { lay.install(c); });
  EXPECT_EQ(m.value("#a", "line-height"), "20px") << "the layout is not asked for a length";
  EXPECT_EQ(m.value("#d", "line-height"), "99px") << "and is asked for a number";
}

/* A used value the layout refuses fails the read of its own property, and of the shorthands that hold it, and nothing else: a used value is not inherited and no other resolved value reads it */
struct Refusing {
  std::set<std::string> refuse;
  GMARK_CSS_Status with = GMARK_CSS_E_UNSUPPORTED;
  int calls = 0;
  GMARK_CSSOM_Layout_Interface iface{};
  Refusing() {
    iface.size = sizeof iface;
    iface.user = this;
    iface.used_value = &Refusing::used;
  }
  static GMARK_CSS_Status used(void * user, const void *, const GMARK_CSS_Selector_List *, GMARK_CSS_Property_Id property, bool * applies, GMARK_CSS_Value_Set **) {
    Refusing * self = static_cast<Refusing *>(user);
    self->calls++;
    GMARK_CSS_Property_Info info;
    gmark_css_registry_property_info(R(), property, &info);
    *applies = false;
    return self->refuse.count(std::string(info.name, info.name_length)) ? self->with : GMARK_CSS_OK;
  }
};

GMARK_CSS_Status read_status(GMARK_CSSOM_Decl * d, const std::string & property) {
  char * out = nullptr;
  size_t n = 0;
  const GMARK_CSS_Status st = gmark_cssom_decl_get_property_value(d, property.data(), property.size(), &out, &n);
  gmark_cssom_buffer_free(nullptr, out);
  return st;
}

TEST(CssomComputed, ARefusedUsedValueFailsItsOwnPropertyAndNoOther) {
  Refusing lay;
  lay.refuse = {"width", "margin-top"};
  Cs m(kPage, [&](GMARK_CSSOM_Config & c) { c.layout = &lay.iface; });
  Decl a = m.computed("#a");
  EXPECT_GT(length(a.d), 400u) << "the declaration is made, with the refused properties in its list";
  const std::vector<std::string> all = names(a.d);
  EXPECT_NE(std::find(all.begin(), all.end(), "width"), all.end());
  EXPECT_EQ(get(a.d, "display"), "inline");
  EXPECT_EQ(get(a.d, "color"), "rgb(10, 20, 30)");
  GMARK_CSSOM_Computed_Failure f;
  ASSERT_EQ(gmark_cssom_computed_failure(m.d(), &f), GMARK_CSS_OK);
  EXPECT_EQ(f.status, GMARK_CSS_OK) << "no read has failed";
  EXPECT_EQ(read_status(a.d, "width"), GMARK_CSS_E_UNSUPPORTED);
  ASSERT_EQ(gmark_cssom_computed_failure(m.d(), &f), GMARK_CSS_OK);
  EXPECT_EQ(f.status, GMARK_CSS_E_UNSUPPORTED);
  EXPECT_STREQ(f.callback, "used_value");
  EXPECT_EQ(f.property, gmark_css_registry_find_property(R(), "width", 5));
  EXPECT_EQ(read_status(a.d, "WIDTH"), GMARK_CSS_E_UNSUPPORTED) << "a property name is ASCII case-insensitive";
  EXPECT_EQ(read_status(a.d, "margin-top"), GMARK_CSS_E_UNSUPPORTED);
  EXPECT_EQ(read_status(a.d, "margin"), GMARK_CSS_E_UNSUPPORTED) << "a shorthand that holds a refused longhand";
  ASSERT_EQ(gmark_cssom_computed_failure(m.d(), &f), GMARK_CSS_OK);
  EXPECT_EQ(f.property, gmark_css_registry_find_property(R(), "margin-top", 10));
  EXPECT_EQ(read_status(a.d, "margin-left"), GMARK_CSS_OK);
  EXPECT_EQ(read_status(a.d, "padding"), GMARK_CSS_OK) << "a shorthand that holds none";
  EXPECT_EQ(origin(a.d, "width"), std::string("<") + gmark_css_status_string(GMARK_CSS_E_UNSUPPORTED) + ">");
  EXPECT_EQ(origin(a.d, "margin"), origin(a.d, "width"));
  GMARK_CSS_Value_Set * set = nullptr;
  bool found = false;
  EXPECT_EQ(gmark_cssom_decl_value_set(a.d, "width", 5, &set, nullptr, nullptr, &found), GMARK_CSS_E_UNSUPPORTED);
  EXPECT_EQ(set, nullptr);
  const char * priority = nullptr;
  EXPECT_EQ(gmark_cssom_decl_get_property_priority(a.d, "width", 5, &priority), GMARK_CSS_OK) << "a computed declaration has no priority to refuse";
  const int calls = lay.calls;
  EXPECT_EQ(read_status(a.d, "width"), GMARK_CSS_E_UNSUPPORTED);
  EXPECT_EQ(lay.calls, calls) << "a refusal is kept as a value is";
  lay.refuse.clear();
  set_attr(m.el("#a"), "class", "moved");
  EXPECT_EQ(read_status(a.d, "width"), GMARK_CSS_OK) << "and asked again when the state moves";
  EXPECT_EQ(read_status(a.d, "margin"), GMARK_CSS_OK);
}

TEST(CssomComputed, ARefusedUsedValueIsNotDumped) {
  Refusing lay;
  lay.refuse = {"width"};
  Cs m(kPage, [&](GMARK_CSSOM_Config & c) { c.layout = &lay.iface; });
  Decl a = m.computed("#a");
  EXPECT_GT(length(a.d), 400u);
  const std::string out = dump(a.d);
  EXPECT_NE(out.find("decl width normal refused \n"), std::string::npos);
  const size_t at = out.find("\ncssText ");
  ASSERT_NE(at, std::string::npos);
  EXPECT_EQ(out.find(" width:", at), std::string::npos) << "nor in the block's text";
}

TEST(CssomComputed, ALayoutThatRunsOutOfMemoryFailsTheWholeRead) {
  Refusing lay;
  lay.refuse = {"width"};
  lay.with = GMARK_CSS_E_OOM;
  Cs m(kPage, [&](GMARK_CSSOM_Config & c) { c.layout = &lay.iface; });
  Decl a = m.computed("#a");
  size_t n = 0;
  EXPECT_EQ(gmark_cssom_decl_length(a.d, &n), GMARK_CSS_E_OOM);
  GMARK_CSSOM_Computed_Failure f;
  ASSERT_EQ(gmark_cssom_computed_failure(m.d(), &f), GMARK_CSS_OK);
  EXPECT_EQ(f.status, GMARK_CSS_E_OOM);
  EXPECT_STREQ(f.callback, "used_value");
  lay.with = GMARK_CSS_OK;
  EXPECT_GT(length(a.d), 400u) << "the declaration is as it was and reads again";
}

/* CSS Animations 2: "the resolved value of auto for animation-duration is 0s whenever its used value would also be 0s". */
TEST(CssomComputed, AnAutoDurationIsZeroSecondsWhenTheTimelineIsAuto) {
  Cs m("<!DOCTYPE html><html><head><style>#a{animation-duration:auto} #b{animation-duration:auto, 2s} #c{animation-duration:2s}</style></head><body>"
       "<p id=a>x</p><p id=b>y</p><p id=c>z</p></body></html>");
  EXPECT_EQ(m.value("#a", "animation-duration"), "0s");
  EXPECT_EQ(m.value("#b", "animation-duration"), "0s, 2s");
  EXPECT_EQ(m.value("#c", "animation-duration"), "2s");
  Decl a = m.computed("#a");
  EXPECT_EQ(origin(a.d, "animation-duration"), "used");
}

/* CSS Sizing 3: "For backwards-compatibility, the resolved value of this keyword is zero for boxes of all [CSS2] display types ... when aspect-ratio is auto. It also resolves to zero when
   no box is generated." */
TEST(CssomComputed, AnAutoMinimumSizeIsZeroExceptForTheItemsOfAFlexOrGridContainer) {
  Cs m("<!DOCTYPE html><html><head><style>.f{display:flex} .g{display:grid} .n{display:none} .r{aspect-ratio:2} .i{display:inline-block} .ab{position:absolute} div{min-width:auto;min-height:auto}</style></head><body>"
       "<div id=a>x</div><div id=f class=f><div id=fi>y</div><div id=fa class=ab>z</div><div id=fr class=r>q</div></div><div id=g class=g><div id=gi>z</div></div><div id=n class=n>q</div>"
       "<div id=r class=r>r</div><div id=i class=i>i</div><div id=k style='min-width:5px'>k</div></body></html>");
  EXPECT_EQ(m.value("#a", "min-width"), "0px");
  EXPECT_EQ(m.value("#f", "min-width"), "0px") << "a flex container that is not an item: both browsers answer 0px";
  EXPECT_EQ(m.value("#fi", "min-width"), "auto") << "a flex item";
  EXPECT_EQ(m.value("#fi", "min-height"), "auto");
  EXPECT_EQ(m.value("#fa", "min-width"), "0px") << "an absolutely positioned child is no flex item";
  EXPECT_EQ(m.value("#gi", "min-height"), "auto") << "a grid item";
  EXPECT_EQ(m.value("#g", "min-height"), "0px");
  EXPECT_EQ(m.value("#n", "min-width"), "0px") << "no box is generated";
  EXPECT_EQ(m.value("#r", "min-width"), "auto") << "aspect-ratio is not auto: the sentence does not apply (Chromium answers 0px, Firefox auto)";
  EXPECT_EQ(m.value("#i", "min-width"), "0px");
  EXPECT_EQ(m.value("#k", "min-width"), "5px");
  EXPECT_EQ(m.value("#a", "min-inline-size"), "0px");
  Decl fi = m.computed("#fi");
  EXPECT_EQ(origin(fi.d, "min-width"), "computed");
  Decl a = m.computed("#a");
  EXPECT_EQ(origin(a.d, "min-width"), "used");
}

/* CSS Text 3: "a computed letter-spacing of zero yields a resolved value ... of normal"; CSS Borders 4: "The resolved value for the border-width properties is the used value. If the
   border-style corresponding to a given border-width is none or hidden, then the used width is 0." */
TEST(CssomComputed, TheComputedValuesThatAreTheUsedValuesAlready) {
  Cs m("<!DOCTYPE html><html><head><style>#a{letter-spacing:0px;border-left-style:none;border-left-width:5px;border-top-style:solid;border-top-width:thick}</style></head>"
       "<body><p id=a>x</p></body></html>");
  EXPECT_EQ(m.value("#a", "letter-spacing"), "normal");
  EXPECT_EQ(m.value("#a", "border-left-width"), "0px");
  EXPECT_EQ(m.value("#a", "border-top-width"), "5px");
}

/* Backgrounds 3: the computed value of a border width is the snapped length; "the resolved value ... is the used value", and the used width is 0 under `none` and `hidden`. So the
   parent's width resolves to 0px and the child that inherits it has the length (the page border-width-computed.html of the web-platform-tests; both pinned browsers answer 5px). */
TEST(CssomComputed, ABorderWidthResolvesToZeroUnderNoneButIsInheritedAsTheLength) {
  Cs m("<!DOCTYPE html><html><head><style>#p{border-top:5px none;border-bottom:thick hidden}"
       "#q{border-block-start:4px none}"
       "#c{border-top-style:solid;border-top-width:inherit;border-bottom-style:solid;border-bottom-width:inherit;border-inline-start:solid;border-inline-start-width:inherit}"
       "#d{border-top-width:inherit;border-left:3px solid}</style></head><body><div id=p><div id=c><div id=d>x</div></div></div><div id=q>y</div></body></html>");
  EXPECT_EQ(m.value("#p", "border-top-width"), "0px");
  EXPECT_EQ(m.value("#p", "border-bottom-width"), "0px");
  EXPECT_EQ(m.value("#q", "border-block-start-width"), "0px");
  EXPECT_EQ(m.value("#c", "border-top-width"), "5px");
  EXPECT_EQ(m.value("#c", "border-bottom-width"), "5px");
  // a child whose own style is none resolves what it inherited to zero
  EXPECT_EQ(m.value("#d", "border-top-width"), "0px");
  Decl p = m.computed("#p");
  EXPECT_EQ(origin(p.d, "border-top-width"), "used");
  Decl c = m.computed("#c");
  EXPECT_EQ(origin(c.d, "border-top-width"), "computed");
}

/* Nesting 1: "The specificity of the nesting selector is equal to the largest specificity among the complex selectors in the parent style rule's selector list ... or zero if no such
   selector list exists." A top-level `&` matches as `:scope` does and weighs nothing, so the later of two top-level rules wins (the page top-level-parent-pseudo-specificity.html). */
TEST(CssomComputed, ATopLevelNestingSelectorHasNoSpecificity) {
  Cs m("<!DOCTYPE html><html><head><style>& { color: red; } :where(&) { color: green; }</style></head><body><p id=a>x</p></body></html>");
  EXPECT_EQ(m.value("html", "color"), "rgb(0, 128, 0)");
  Cs n("<!DOCTYPE html><html><head><style>:where(&) { color: green; } & { color: red; }</style></head><body><p id=a>x</p></body></html>");
  EXPECT_EQ(n.value("html", "color"), "rgb(255, 0, 0)") << "the later of two rules of no specificity wins";
  Cs o("<!DOCTYPE html><html><head><style>& { color: red; } html { color: green; }</style></head><body><p id=a>x</p></body></html>");
  EXPECT_EQ(o.value("html", "color"), "rgb(0, 128, 0)") << "and any selector outweighs it";
}

/* ---- lifetime -------------------------------------------------------------------------------------------------------------------------------------------------- */

/* CSS Transforms 2: "When the computed value is a <transform-list>, the resolved value is one <matrix()> function or one <matrix3d()> function": the library does not make the matrix, the
   layout does (a percentage in a translation needs the reference box); CSS Grid 2: a grid container's track lists are the used value, "Otherwise ... the resolved value is simply the
   computed value". */
TEST(CssomComputed, TheTransformAndTheTrackListsAreTheLayoutsAndTheComputedValueStandsInWithoutOne) {
  const char * page = "<!DOCTYPE html><html><head><style>p{display:grid;transform:rotate(45deg);grid-template-columns:10px 1fr;transform-origin:10% 20%}</style></head><body><p id=a>x</p></body></html>";
  Cs bare(page);
  Decl none = bare.computed("#a");
  EXPECT_EQ(get(none.d, "transform"), "rotate(45deg)");
  EXPECT_EQ(origin(none.d, "transform"), "absent-layout");
  EXPECT_EQ(origin(none.d, "grid-template-columns"), "absent-layout") << "a grid container's track list is the used value";
  EXPECT_EQ(origin(none.d, "transform-origin"), "absent-layout");
  Layout lay;
  lay.used["transform"] = "matrix(0.707107, 0.707107, -0.707107, 0.707107, 0, 0)";
  lay.used["grid-template-columns"] = "10px 90px";
  lay.used["transform-origin"] = "n/a";
  Cs m(page, [&](GMARK_CSSOM_Config & c) { lay.install(c); });
  Decl d = m.computed("#a");
  EXPECT_EQ(get(d.d, "transform"), "matrix(0.707107, 0.707107, -0.707107, 0.707107, 0, 0)");
  EXPECT_EQ(get(d.d, "grid-template-columns"), "10px 90px");
  EXPECT_EQ(get(d.d, "transform-origin"), "10% 20%") << "does not apply: the computed value";
  EXPECT_EQ(origin(d.d, "transform"), "used");
  EXPECT_EQ(origin(d.d, "transform-origin"), "computed");
}

/* CSSOM writes the shortest form that says the same value, and Transforms 1: "If one or two values are specified, the third value is assumed to be 0px": a depth of zero is not written,
   computed or used, whatever was specified (both browsers); any other depth is, and the value itself has its three */
TEST(CssomComputed, AnOriginOfNoDepthIsWrittenWithTwoComponents) {
  const struct {
    const char * declared;
    const char * computed;
  } cases[] = {{"10px 20px", "10px 20px"}, {"10px 20px 0px", "10px 20px"}, {"10px 20px calc(0px)", "10px 20px"}, {"10px 20px 0", "10px 20px"}, {"left", "0% 50%"},
      {"10px 20px 5px", "10px 20px 5px"}, {"initial", "50% 50%"}};
  for (const auto & c : cases) {
    Cs m(std::string("<!DOCTYPE html><html><body><p id=a style=\"transform-origin:") + c.declared + "\">x</p></body></html>");
    Decl d = m.computed("#a");
    EXPECT_EQ(get(d.d, "transform-origin"), c.computed) << c.declared;
    EXPECT_EQ(get(d.d, "-webkit-transform-origin"), c.computed) << c.declared;
  }
}

TEST(CssomComputed, AUsedOriginOfNoDepthIsWrittenWithTwoComponents) {
  const char * page = "<!DOCTYPE html><html><body><p id=a>x</p></body></html>";
  const struct {
    const char * used;
    const char * resolved;
  } cases[] = {{"60px 30px", "60px 30px"}, {"0px 10px 0px", "0px 10px"}, {"1px 2px 3px", "1px 2px 3px"}};
  for (const auto & c : cases) {
    Layout lay;
    lay.used["transform-origin"] = c.used;
    Cs m(page, [&](GMARK_CSSOM_Config & config) { lay.install(config); });
    Decl d = m.computed("#a");
    EXPECT_EQ(get(d.d, "transform-origin"), c.resolved) << c.used;
    EXPECT_EQ(origin(d.d, "transform-origin"), "used") << c.used;
  }
}

/* the depth of an animated origin is written while it is not zero, and left out when the animation is at zero */
TEST(CssomComputed, AnAnimatedOriginWritesItsDepthWhileItHasOne) {
  const char * page = "<!DOCTYPE html><html><head><style>@keyframes k{from{transform-origin:0px 0px -10px}to{transform-origin:10px 10px 10px}}"
                      "@keyframes e{from{transform-origin:0px 0px}to{transform-origin:10px 10px 10px}}p{animation:10s linear both}#k{animation-name:k}#e{animation-name:e}</style></head>"
                      "<body><p id=k>x</p><p id=e>x</p></body></html>";
  const struct {
    double at;
    const char * k;
    const char * e;
  } cases[] = {{0, "0px 0px -10px", "0px 0px"}, {5000, "5px 5px", "5px 5px 5px"}, {10000, "10px 10px 10px", "10px 10px 10px"}};
  for (const auto & c : cases) {
    Layout lay;
    lay.timeline = true;
    lay.now = c.at;
    Cs m(page, [&](GMARK_CSSOM_Config & config) { lay.install(config); });
    EXPECT_EQ(get(m.computed("#k").d, "transform-origin"), c.k) << c.at;
    EXPECT_EQ(get(m.computed("#e").d, "transform-origin"), c.e) << c.at;
  }
}

/* the same rule in the other properties whose computed value names every component: "If one length is specified, it gives both" (Tables 3), a third value "if missing, is the same as
   the second" (Text 4, hyphenate-limit-chars), the side of an emphasis mark that is `right` when omitted (Text Decoration 3), and the `<x>{1,4}` of the mask border as of the border
   image */
TEST(CssomComputed, AComputedValueIsWrittenInItsShortestForm) {
  const struct {
    const char * property;
    const char * declared;
    const char * resolved;
  } cases[] = {{"border-spacing", "2px 2px", "2px"}, {"border-spacing", "2px", "2px"}, {"border-spacing", "0 0", "0px"}, {"border-spacing", "2px 3px", "2px 3px"},
      {"hyphenate-limit-chars", "auto auto auto", "auto"}, {"hyphenate-limit-chars", "5", "5"}, {"hyphenate-limit-chars", "5 2", "5 2"}, {"hyphenate-limit-chars", "5 2 2", "5 2"},
      {"hyphenate-limit-chars", "5 2 3", "5 2 3"}, {"hyphenate-limit-chars", "5 2 auto", "5 2 auto"}, {"hyphenate-limit-chars", "auto 2", "auto 2"}, {"hyphenate-limit-chars", "5 auto 3", "5 auto 3"},
      {"text-emphasis-position", "over right", "over"}, {"text-emphasis-position", "right under", "under"}, {"text-emphasis-position", "over left", "over left"},
      {"mask-border-outset", "1 1 1 1", "1"}, {"mask-border-width", "2 3 2 3", "2 3"}, {"mask-border-slice", "3 3 fill", "3 fill"}, {"mask-border-repeat", "stretch stretch", "stretch"}};
  for (const auto & c : cases) {
    Cs m(std::string("<!DOCTYPE html><html><body><p id=a style=\"") + c.property + ":" + c.declared + "\">x</p></body></html>");
    EXPECT_EQ(get(m.computed("#a").d, c.property), c.resolved) << c.property << ": " << c.declared;
  }
}

/* Transforms 2: "When the computed value is a <transform-list>, the resolved value is one <matrix()> function or one <matrix3d()> function": `none` is not a list, so it is its own resolved value and no layout is
   asked, with or without one (the pinned animation-play-state-005 page reads the `transform` of a box whose animation has ended). */
TEST(CssomComputed, TheTransformNoneNeedsNoLayout) {
  const char * page = "<!DOCTYPE html><html><head><style>p{transform:none}</style></head><body><p id=a>x</p></body></html>";
  Cs bare(page);
  Decl none = bare.computed("#a");
  EXPECT_EQ(get(none.d, "transform"), "none");
  EXPECT_EQ(origin(none.d, "transform"), "computed");
  Layout lay;
  lay.used["transform"] = "matrix(1, 0, 0, 1, 0, 0)";
  Cs m(page, [&](GMARK_CSSOM_Config & c) { lay.install(c); });
  Decl d = m.computed("#a");
  EXPECT_EQ(get(d.d, "transform"), "none") << "the layout is not asked";
  EXPECT_EQ(origin(d.d, "transform"), "computed");
}

/* CSS Grid 2: "When an element generates a grid container box, the resolved value of its grid-template-rows or grid-template-columns property ... is the used value": an element that does not
   generate one (the pinned grid-template-*-neutral-keyframe pages read the track list of a block) has the computed value, which needs no layout, whether or not the layout gives one. */
TEST(CssomComputed, TheTrackListsOfAnElementThatIsNoGridContainerAreTheComputedValue) {
  const char * block = "<!DOCTYPE html><html><head><style>p{grid-template-columns:10px minmax(20px, 1fr);grid-template-rows:[a] 5px}</style></head><body><p id=a>x</p></body></html>";
  Layout lay;
  lay.used["grid-template-columns"] = "10px 90px";
  lay.used["grid-template-rows"] = "5px";
  for (int with_layout = 0; with_layout < 2; with_layout++) {
    Cs m(block, [&](GMARK_CSSOM_Config & c) { if (with_layout) { lay.install(c); } });
    Decl d = m.computed("#a");
    EXPECT_EQ(get(d.d, "grid-template-columns"), "10px minmax(20px, 1fr)") << with_layout;
    EXPECT_EQ(get(d.d, "grid-template-rows"), "[a] 5px") << with_layout;
    EXPECT_EQ(origin(d.d, "grid-template-columns"), "computed") << with_layout;
    EXPECT_EQ(origin(d.d, "grid-template-rows"), "computed") << with_layout;
  }
  for (const char * display : {"inline-grid", "grid", "grid-lanes", "inline-grid-lanes"}) {
    Cs m(std::string("<!DOCTYPE html><html><head><style>p{display:") + display + ";grid-template-columns:10px 1fr}</style></head><body><p id=a>x</p></body></html>");
    Decl d = m.computed("#a");
    EXPECT_EQ(origin(d.d, "grid-template-columns"), "absent-layout") << display << ": a grid lanes container is a grid container (Grid 3)";
  }
}

/* CSSOM 7.2: "elt is connected": an element that is not in the document the match options name (its chain ends at another top) has the empty declaration. */
TEST(CssomComputed, ALooseElementHasTheEmptyDeclaration) {
  Cs m(kPage);
  GMARK_Tree_Node * loose = make(m.markup(), "p");
  GMARK_CSSOM_Decl * d = nullptr;
  ASSERT_EQ(gmark_cssom_computed_style(m.d(), gmark_css_markup_handle(loose), nullptr, 0, &d), GMARK_CSS_OK);
  Decl hold(d);
  EXPECT_EQ(length(d), 0u);
  bool empty = false;
  EXPECT_EQ(gmark_cssom_computed_is_empty(d, &empty), GMARK_CSS_OK);
  EXPECT_TRUE(empty);
  append(m.el("#d"), loose);   // connected now: the same object has values
  EXPECT_GT(length(d), 400u);
  detach(loose);
  gmark_tree_node_free(loose);
}

TEST(CssomComputed, AFreedElementsDeclarationIsFrozenAndItsCacheEntryGoes) {
  Cs m(kPage);
  Decl a = m.computed("#a");
  EXPECT_EQ(get(a.d, "color"), "rgb(10, 20, 30)");
  const void * handle = m.handle("#a");
  gmark_cssom_document_element_released(m.d(), handle);
  GMARK_Tree_Node * node = m.el("#a");
  set_attr(node, "class", "x");   // a change the frozen declaration must not see
  EXPECT_EQ(get(a.d, "color"), "rgb(10, 20, 30)") << "frozen as it was";
  Decl again = m.computed("#a");
  EXPECT_EQ(get(again.d, "color"), "rgb(0, 0, 255)") << "a declaration made afterwards is of the element as it is";
}

/* "gmark_cssom_document_element_released ... drops that element's inline-style entry and cached styles, so a reused address never answers for the old element." */
TEST(CssomComputed, AReleasedHandleIsComputedAgainEvenWhenNothingElseMoved) {
  Cs m(kPage);
  EXPECT_EQ(m.value("#a", "color"), "rgb(10, 20, 30)");
  const uint64_t before = m.dc().computed_computes;
  EXPECT_EQ(m.value("#a", "color"), "rgb(10, 20, 30)");
  EXPECT_EQ(m.dc().computed_computes, before) << "the cache answers";
  gmark_cssom_document_element_released(m.d(), m.handle("#a"));
  EXPECT_EQ(m.value("#a", "color"), "rgb(10, 20, 30)");
  EXPECT_EQ(m.dc().computed_computes, before + 1) << "the entry of the released handle went: the element is computed again, and only it";
}

/* A callback of the caller's layout is a callback: the mutation guard is held while it runs. */
TEST(CssomComputed, AMutationFromTheLayoutCallbackIsRefused) {
  struct Probe {
    GMARK_CSSOM_Document * doc = nullptr;
    GMARK_CSS_Status seen = GMARK_CSS_OK;
    static GMARK_CSS_Status used(void * user, const void *, const GMARK_CSS_Selector_List *, GMARK_CSS_Property_Id, bool * applies, GMARK_CSS_Value_Set **) {
      Probe * self = static_cast<Probe *>(user);
      GMARK_CSSOM_Decl * free_standing = nullptr;
      if (gmark_cssom_decl_new(self->doc, &free_standing) == GMARK_CSS_OK) {
        GMARK_CSSOM_Outcome o;
        self->seen = gmark_cssom_decl_set_property(free_standing, "color", 5, "red", 3, "", 0, &o);
        gmark_cssom_decl_release(free_standing);
      }
      *applies = false;
      return GMARK_CSS_OK;
    }
  } probe;
  GMARK_CSSOM_Layout_Interface iface{};
  iface.size = sizeof iface;
  iface.user = &probe;
  iface.used_value = &Probe::used;
  Cs m(kPage, [&](GMARK_CSSOM_Config & c) { c.layout = &iface; });
  probe.doc = m.d();
  Decl a = m.computed("#a");
  EXPECT_GT(length(a.d), 400u);
  EXPECT_EQ(probe.seen, GMARK_CSS_E_REENTRANT);
}

/* The document is the caller's to release or to change from inside the read of a computed style: from a callback of the layout the read in flight must still finish on
   what it holds, whatever the callback did to the document. */
namespace {

struct Reenter {
  std::function<void()> act;
  int calls = 0;
  static GMARK_CSS_Status used(void * user, const void *, const GMARK_CSS_Selector_List *, GMARK_CSS_Property_Id, bool * applies, GMARK_CSS_Value_Set **) {
    Reenter * self = static_cast<Reenter *>(user);
    if (self->calls++ == 0 && self->act) {
      self->act();
    }
    *applies = false;
    return GMARK_CSS_OK;
  }
};

}  // namespace

TEST(CssomComputed, TheDocumentReleasedFromTheLayoutCallbackDoesNotEndTheReadInFlight) {
  Reenter r;
  GMARK_CSSOM_Layout_Interface iface{};
  iface.size = sizeof iface;
  iface.user = &r;
  iface.used_value = &Reenter::used;
  UnmapAllocator ua;
  Cs m(kPage, [&](GMARK_CSSOM_Config & c) { c.layout = &iface; }, &ua.alloc);
  r.act = [&] { m.doc->release(); };
  Decl a = m.computed("#a");
  EXPECT_GT(length(a.d), 400u) << "the read finished";
  EXPECT_EQ(r.calls >= 1, true);
}

/* gmark_cssom_document_element_released() is the embedder's call, and an embedder frees an element from wherever it likes, a callback of a read included. The read in
   flight finishes on what it holds, and the release takes effect when the outermost read ends: the record table the read walks is not edited under it. */
namespace {

const char * const kAll[] = {"#a", "#b", "#d", "#s1", "html", "body"};

}  // namespace

TEST(CssomComputed, ReleasingEveryElementFromTheLayoutCallbackOfARead) {
  Reenter r;
  GMARK_CSSOM_Layout_Interface iface{};
  iface.size = sizeof iface;
  iface.user = &r;
  iface.used_value = &Reenter::used;
  UnmapAllocator ua;
  Cs m(kPage, [&](GMARK_CSSOM_Config & c) { c.layout = &iface; }, &ua.alloc);
  Decl a = m.computed("#a");
  Decl b = m.computed("#b");
  EXPECT_EQ(get(b.d, "color"), "rgb(10, 20, 30)");   // the style of #d and its ancestors are cached
  r.calls = 0;
  r.act = [&] {
    for (const char * s : kAll) {
      gmark_cssom_document_element_released(m.d(), m.handle(s));
    }
  };
  EXPECT_GT(length(a.d), 400u) << "the read finished";
  EXPECT_GE(r.calls, 1) << "the callback ran during the read";
  EXPECT_EQ(get(a.d, "color"), "rgb(10, 20, 30)") << "frozen as the read left it";
  const uint64_t before = m.dc().computed_computes;
  Decl again = m.computed("#a");
  EXPECT_EQ(get(again.d, "color"), "rgb(10, 20, 30)");
  EXPECT_GT(m.dc().computed_computes, before) << "the entries of the released handles went when the read ended";
}

TEST(CssomComputed, ReleasingTheElementReadFromTheElementStateCallback) {
  struct S {
    std::function<void()> act;
    int calls = 0;
    static uint32_t state(void * user, const void *) {
      S * self = static_cast<S *>(user);
      if (self->calls++ == 0 && self->act) {
        self->act();
      }
      return GMARK_CSSOM_ELEMENT_STATE_ALL;
    }
  } s;
  UnmapAllocator ua;
  Cs m(kPage, [&](GMARK_CSSOM_Config & c) {
    c.element_state = &S::state;
    c.element_state_user = &s;
  }, &ua.alloc);
  Decl a = m.computed("#a");
  s.calls = 0;
  s.act = [&] {
    for (const char * sel : kAll) {
      gmark_cssom_document_element_released(m.d(), m.handle(sel));
    }
  };
  EXPECT_GT(length(a.d), 400u);
  EXPECT_GE(s.calls, 1) << "the callback ran during the read";
  const uint64_t before = m.dc().computed_computes;
  Decl again = m.computed("#a");
  EXPECT_EQ(get(again.d, "color"), "rgb(10, 20, 30)");
  EXPECT_GT(m.dc().computed_computes, before) << "a style the read made after the release was not kept for the released handle";
}

TEST(CssomComputed, ReplacingTheComputeContextFromTheLayoutCallbackIsRefusedWhileTheReadRuns) {
  Reenter r;
  GMARK_CSSOM_Layout_Interface iface{};
  iface.size = sizeof iface;
  iface.user = &r;
  iface.used_value = &Reenter::used;
  UnmapAllocator ua;
  Cs m(kPage, [&](GMARK_CSSOM_Config & c) { c.layout = &iface; }, &ua.alloc);
  GMARK_CSS_Status seen = GMARK_CSS_OK;
  r.act = [&] { seen = gmark_cssom_document_set_compute_context(m.d(), nullptr); };
  Decl a = m.computed("#a");
  EXPECT_GT(length(a.d), 400u);
  EXPECT_EQ(seen, GMARK_CSS_E_REENTRANT);
}

TEST(CssomComputed, ADeclarationOutlivesTheDocumentHandleAndKeepsWhatItHad) {
  GMARK_CSSOM_Decl * held = nullptr;
  {
    Cs m(kPage);
    Decl a = m.computed("#a");
    EXPECT_EQ(get(a.d, "color"), "rgb(10, 20, 30)");
    held = gmark_cssom_decl_retain(a.d);
    m.doc->release();
  }
  EXPECT_EQ(get(held, "color"), "rgb(10, 20, 30)");
  EXPECT_GT(length(held), 400u);
  EXPECT_EQ(set(held, "color", "red").st, GMARK_CSS_E_NO_MODIFICATION);
  gmark_cssom_decl_release(held);
}

TEST(CssomComputed, AnUnreadDeclarationOutlivesTheDocumentHandleAndIsEmpty) {
  GMARK_CSSOM_Decl * held = nullptr;
  {
    Cs m(kPage);
    Decl a = m.computed("#a");
    held = gmark_cssom_decl_retain(a.d);
    m.doc->release();
  }
  EXPECT_EQ(length(held), 0u);
  gmark_cssom_decl_release(held);
}

TEST(CssomComputed, ReplacingTheComputeContextMakesEveryDeclarationReadAgain) {
  Cs m(kPage);
  Decl a = m.computed("#a");
  EXPECT_EQ(get(a.d, "color"), "rgb(10, 20, 30)");
  const uint64_t c0 = m.dc().computed_computes;
  GMARK_CSS_Compute_Options co = gmark_css_compute_options_default();
  co.elements = gmark_css_markup_interface(m.page->adapter);
  GMARK_CSS_Compute_Context * ctx = nullptr;
  ASSERT_EQ(gmark_css_compute_context_new(R(), nullptr, &co, &ctx, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(gmark_cssom_document_set_compute_context(m.d(), ctx), GMARK_CSS_OK);
  EXPECT_EQ(get(a.d, "color"), "rgb(10, 20, 30)");
  EXPECT_GT(m.dc().computed_computes, c0) << "the cache was dropped";
  EXPECT_EQ(gmark_cssom_document_set_compute_context(m.d(), nullptr), GMARK_CSS_OK);
  gmark_css_compute_context_free(ctx);   // nothing the document holds refers to it
  EXPECT_EQ(get(a.d, "color"), "rgb(10, 20, 30)");
}

TEST(CssomComputed, TheArgumentsAreChecked) {
  Cs m(kPage);
  GMARK_CSSOM_Decl * d = nullptr;
  EXPECT_EQ(gmark_cssom_computed_style(nullptr, m.handle("#a"), nullptr, 0, &d), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_computed_style(m.d(), nullptr, nullptr, 0, &d), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_computed_style(m.d(), m.handle("#a"), nullptr, 3, &d), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_computed_style(m.d(), m.handle("#a"), nullptr, 0, nullptr), GMARK_CSS_E_INVALID);
  Doc bare([](GMARK_CSSOM_Config &) {});
  EXPECT_EQ(gmark_cssom_computed_style(bare.d, m.handle("#a"), nullptr, 0, &d), GMARK_CSS_E_UNSUPPORTED) << "no element interface";
  Decl free_standing(*m.doc);
  bool empty = false;
  EXPECT_EQ(gmark_cssom_computed_is_empty(free_standing.d, &empty), GMARK_CSS_E_INVALID);
  GMARK_CSSOM_Origin o;
  bool found;
  EXPECT_EQ(gmark_cssom_computed_origin(free_standing.d, "color", 5, &o, &found), GMARK_CSS_E_INVALID);
  GMARK_CSSOM_Computed_Failure f;
  EXPECT_EQ(gmark_cssom_computed_failure(nullptr, &f), GMARK_CSS_E_INVALID);
}

/* A context the document makes answers `if(media())` and `if(supports())` with the conditions object the document evaluates with (Values 5, 8.3: "media( <media-feature> | <media-condition> )"),
   and follows an environment change that replaces the object: before, such an `if()` was GMARK_CSS_E_UNSUPPORTED naming `condition`. */
TEST(CssomComputed, AnIfWithAMediaOrSupportsTestIsAnsweredFromTheDocumentsConditions) {
  Cs m("<!DOCTYPE html><html><head><style>"
       "#a{--m: if(media(width >= 1000px): wide; else: narrow); --h: if(media((height: 800px)): tall; else: short); --s: if(supports(display: grid): grid; else: nogrid)}"
       "</style></head><body><p id=a>x</p></body></html>");
  EXPECT_EQ(m.value("#a", "--m"), "wide") << "the default environment is 1280 by 800; a feature without its parentheses is a feature";
  EXPECT_EQ(m.value("#a", "--h"), "tall");
  EXPECT_EQ(m.value("#a", "--s"), "grid");
  GMARK_CSS_Media_Environment env = gmark_css_media_environment_default(nullptr);
  env.viewport.width = 500;
  env.viewport.height = 500;
  GMARK_CSS_Conditions_Options co = gmark_css_conditions_options_default();
  co.media = &env;
  GMARK_CSS_Conditions * narrow = nullptr;
  ASSERT_EQ(gmark_css_conditions_new(R(), &co, &narrow), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_set_conditions(m.d(), narrow, nullptr), GMARK_CSS_OK);
  gmark_css_conditions_free(narrow);
  EXPECT_EQ(m.value("#a", "--m"), "narrow") << "the replaced conditions object is the one asked";
  EXPECT_EQ(m.value("#a", "--h"), "short");
}

/* gmark_cssom_document_container_interface(): the styles the document has computed are what a query container is read from, so a style query of a `@container` rule is answered
   by the document that computes the style it is asked of. Without it the read is GMARK_CSS_E_UNSUPPORTED naming `container.computed_style`. */
TEST(CssomComputed, TheContainerInterfaceOfADocumentAnswersAStyleQueryFromTheStylesItComputes) {
  const char * page = "<!DOCTYPE html><html><head><style>"
                      ".c{--k: 1} @container style(--k: 1) { #a{--hit: yes} } @container style(--k: 2) { #a{--miss: yes} }"
                      "</style></head><body><div class=c><p id=a>x</p></div></body></html>";
  Cs m(page);
  EXPECT_EQ(m.value("#a", "--hit"), "<not supported>");
  GMARK_CSSOM_Computed_Failure f;
  ASSERT_EQ(gmark_cssom_computed_failure(m.d(), &f), GMARK_CSS_OK);
  EXPECT_STREQ(f.callback, "container.computed_style");
  GMARK_CSS_Container_Interface ci;
  ASSERT_EQ(gmark_cssom_document_container_interface(m.d(), &ci), GMARK_CSS_OK);
  EXPECT_EQ(ci.size, sizeof ci);
  EXPECT_EQ(ci.user, m.d());
  ASSERT_NE(ci.computed_style, nullptr);
  EXPECT_EQ(ci.content_box, nullptr) << "a container's box is the caller's";
  EXPECT_EQ(ci.computed_style(ci.user, m.handle("#a"), GMARK_CSS_CONTAINER_NO_PSEUDO), nullptr) << "nothing is computed yet";
  GMARK_CSS_Conditions_Options co = gmark_css_conditions_options_default();
  co.element_interface = gmark_css_markup_interface(m.page->adapter);
  co.container = &ci;
  GMARK_CSS_Conditions * c = nullptr;
  ASSERT_EQ(gmark_css_conditions_new(R(), &co, &c), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_set_conditions(m.d(), c, nullptr), GMARK_CSS_OK);
  gmark_css_conditions_free(c);
  EXPECT_EQ(m.value("#a", "--hit"), "yes");
  EXPECT_EQ(m.value("#a", "--miss"), "") << "the container's --k is 1, not 2";
  EXPECT_NE(ci.computed_style(ci.user, m.handle(".c"), GMARK_CSS_CONTAINER_NO_PSEUDO), nullptr) << "the container's style was computed on the way and is what the query read";
  GMARK_CSSOM_Decl * none = nullptr;
  EXPECT_EQ(gmark_cssom_document_container_interface(nullptr, &ci), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_container_interface(m.d(), nullptr), GMARK_CSS_E_INVALID);
  (void)none;
}

/* Backgrounds 4, 2.7 (the computed value of `background-position` is "a list, each item a pair of offsets (horizontal and vertical) from the top left origin"): the shorthand of a computed
   declaration is that pair, not the origin keywords of the longhands written as a shorthand (both pinned browsers: `5px 9px`, `0% 0%`; web-platform-tests css-values/calc-background-position-002.html). */
TEST(CssomComputed, TheComputedBackgroundPositionIsAPairOfOffsetsFromTheTopLeft) {
  Cs m("<!DOCTYPE html><html><body><div id=a style=\"background-position: 5px 9px\"></div><div id=b></div><div id=c style=\"background-position: right 10px bottom 3px\"></div>"
       "<div id=d style=\"background-position: 5px 9px, center\"></div><div id=e style=\"background-position: calc(10px + 1px) top\"></div></body></html>");
  EXPECT_EQ(m.value("#a", "background-position"), "5px 9px");
  EXPECT_EQ(m.value("#b", "background-position"), "0% 0%") << "the initial value";
  EXPECT_EQ(m.value("#c", "background-position"), "calc(100% - 10px) calc(100% - 3px)");
  EXPECT_EQ(m.value("#d", "background-position"), "5px 9px, 50% 50%");
  EXPECT_EQ(m.value("#e", "background-position"), "11px 0%");
  EXPECT_EQ(m.value("#a", "background-position-x"), "5px") << "and so are the longhands, whose computed value has the origin keyword";
  EXPECT_EQ(m.value("#a", "background-position-y"), "9px");
  EXPECT_EQ(m.value("#b", "background-position-x"), "0%");
  EXPECT_EQ(m.value("#c", "background-position-x"), "calc(100% - 10px)");
  EXPECT_EQ(m.value("#c", "background-position-y"), "calc(100% - 3px)");
  EXPECT_EQ(m.value("#d", "background-position-x"), "5px, 50%") << "as many as were given, however many images there are (w3c/csswg-drafts issue 12791)";
}

/* Writing Modes 4 (pinned), "Supporting SVG1.1 'writing-mode' values in CSS syntax": "UAs that wish to support these values in the context of CSS must compute them as follows": lr, lr-tb, rl and
   rl-tb are horizontal-tb, tb and tb-rl are vertical-rl, and tb-lr is not a value ("replaced by vertical-lr"). The page web-platform-tests css-writing-modes/writing-mode-parsing-svg1-001.html asks
   it of `getComputedStyle()` on a `div`, in an HTML document. Both pinned browsers (Chromium 156.0.8078.47, Firefox 158.0.1) answer the table, in an HTML document and for an SVG element, from the
   `style` attribute, from a rule, and from the presentation attribute of an SVG element (an HTML element has none), and refuse tb-lr. */
TEST(CssomComputed, TheObsoleteSvgWritingModesComputeToTheirCurrentValues) {
  const struct {
    const char * written;
    const char * computed;
  } cases[] = {{"lr", "horizontal-tb"}, {"lr-tb", "horizontal-tb"}, {"rl", "horizontal-tb"}, {"rl-tb", "horizontal-tb"}, {"tb", "vertical-rl"}, {"tb-rl", "vertical-rl"},
               {"TB", "vertical-rl"}, {"Rl-Tb", "horizontal-tb"}};
  for (const auto & c : cases) {
    SCOPED_TRACE(c.written);
    const std::string w = c.written;
    Cs m("<!DOCTYPE html><html><head><style>.r{writing-mode:" + w + "}</style></head><body>"
         "<div id=a style=\"writing-mode: " + w + "\"><span id=child>x</span></div><div id=b class=r></div><div id=c writing-mode=\"" + w + "\"></div>"
         "<svg><text id=t style=\"writing-mode: " + w + "\">x</text><text id=p writing-mode=\"" + w + "\">x</text><g writing-mode=\"" + w + "\"><text id=inh>x</text></g></svg></body></html>");
    EXPECT_EQ(m.value("#a", "writing-mode"), c.computed) << "the style attribute of an HTML element";
    EXPECT_EQ(m.value("#child", "writing-mode"), c.computed) << "the property is inherited as its computed value";
    EXPECT_EQ(m.value("#b", "writing-mode"), c.computed) << "a rule";
    EXPECT_EQ(m.value("#c", "writing-mode"), "horizontal-tb") << "an HTML element has no presentation attribute of the name";
    EXPECT_EQ(m.value("#t", "writing-mode"), c.computed) << "the style attribute of an SVG element";
    EXPECT_EQ(m.value("#p", "writing-mode"), c.computed) << "the presentation attribute of an SVG element";
    EXPECT_EQ(m.value("#inh", "writing-mode"), c.computed) << "the presentation attribute is inherited too";
  }
  Cs m("<!DOCTYPE html><html><body><div id=a style=\"writing-mode: tb-lr\"></div><div id=b style=\"writing-mode: vertical-lr; writing-mode: tb-lr\"></div>"
       "<div id=c style=\"writing-mode: tb; writing-mode: vertical-lr\"></div><div id=d style=\"writing-mode: vertical-lr; writing-mode: tb\"></div>"
       "<svg><text id=t writing-mode=\"tb-lr\">x</text></svg></body></html>");
  EXPECT_EQ(m.value("#a", "writing-mode"), "horizontal-tb") << "tb-lr is not a value: the declaration is dropped";
  EXPECT_EQ(m.value("#b", "writing-mode"), "vertical-lr") << "a dropped declaration leaves the one before it";
  EXPECT_EQ(m.value("#c", "writing-mode"), "vertical-lr") << "the forwards-compatible pair of the draft's note";
  EXPECT_EQ(m.value("#d", "writing-mode"), "vertical-rl");
  EXPECT_EQ(m.value("#t", "writing-mode"), "horizontal-tb") << "a presentation attribute that is not a value is dropped";
}

/* The same: the keyword changes the axes it maps and nothing else. `rl` is not a direction (the table says horizontal-tb; both pinned browsers leave `direction` alone), and the logical
   properties are mapped by the computed writing mode (a vertical box's inline size is its height). */
TEST(CssomComputed, TheObsoleteSvgWritingModesMapTheLogicalPropertiesAsTheirComputedValuesDo) {
  Cs m("<!DOCTYPE html><html><body><div id=a style=\"writing-mode: tb; inline-size: 10px; block-size: 20px\"></div>"
       "<div id=b style=\"writing-mode: rl; inline-size: 10px; block-size: 20px\"></div><div id=c style=\"writing-mode: tb-rl; margin-inline-start: 4px; direction: rtl\"></div></body></html>");
  EXPECT_EQ(m.value("#a", "height"), "10px");
  EXPECT_EQ(m.value("#a", "width"), "20px");
  EXPECT_EQ(m.value("#b", "width"), "10px");
  EXPECT_EQ(m.value("#b", "height"), "20px");
  EXPECT_EQ(m.value("#b", "direction"), "ltr") << "rl is not rtl";
  EXPECT_EQ(m.value("#c", "margin-bottom"), "4px") << "a vertical box with direction rtl starts its inline axis at the bottom";
  EXPECT_EQ(m.value("#c", "writing-mode"), "vertical-rl");
}

/* The specified value is the keyword that was written (the table's first column), as for text-justify's `distribute`; the computed value is the table's second. Chromium keeps the written
   keyword in `style.writingMode` (lower-cased), and Firefox writes the current one (probed 2026-12-03: `style.writingMode = 'tb'` reads `tb` and `vertical-rl`): the draft decides, and it
   says "compute", so the specified value of the declaration and of a rule is the written keyword. */
TEST(CssomComputed, TheSpecifiedValueOfAnObsoleteSvgWritingModeIsTheKeywordThatWasWritten) {
  Cs m("<!DOCTYPE html><html><head><style>.r{writing-mode: TB-RL}</style></head><body><div id=a class=r></div></body></html>");
  GMARK_CSSOM_Decl * made = nullptr;
  ASSERT_EQ(gmark_cssom_decl_new(m.d(), &made), GMARK_CSS_OK);
  Decl d(made);
  for (const char * w : {"lr", "lr-tb", "rl", "rl-tb", "tb", "tb-rl"}) {
    SCOPED_TRACE(w);
    EXPECT_NE(set(d.d, "writing-mode", w).o.kind, GMARK_CSSOM_IGNORED_INVALID_VALUE);
    EXPECT_EQ(get(d.d, "writing-mode"), w);
    EXPECT_EQ(text_of(d.d), std::string("writing-mode: ") + w + ";");
  }
  EXPECT_NE(set(d.d, "writing-mode", "TB").o.kind, GMARK_CSSOM_IGNORED_INVALID_VALUE);
  EXPECT_EQ(get(d.d, "writing-mode"), "tb") << "a keyword is written in lower case";
  EXPECT_EQ(set(d.d, "writing-mode", "tb-lr").o.kind, GMARK_CSSOM_IGNORED_INVALID_VALUE);
  EXPECT_EQ(get(d.d, "writing-mode"), "tb") << "tb-lr is refused, and the declaration is as it was";
  EXPECT_EQ(m.value("#a", "writing-mode"), "vertical-rl");
  EXPECT_NE(set(d.d, "text-orientation", "Sideways-Right").o.kind, GMARK_CSSOM_IGNORED_INVALID_VALUE);
  EXPECT_EQ(get(d.d, "text-orientation"), "sideways-right") << "text-orientation: sideways-right, the same legacy alias, is kept as written and computes to sideways";
}

}  // namespace

/* Counter Styles 3, 2.1: "The names defined in this specification are ASCII lowercased on parse wherever they are used as counter styles". Chromium 156 and Firefox 158 write these. */
TEST(CssomComputed, APredefinedCounterStyleNameIsLowercasedAndAnyOtherIsKept) {
  cc::Cs m("<!DOCTYPE html><html><head><style>div{list-style-type:LOWER-Roman} p{list-style-type:Foo} p::before{content:counter(a, UPPER-ALPHA) counters(b, '.', Disc) counter(c, Bar)}"
           "span{list-style:Square inside}</style></head><body><div id=a>x</div><p id=b></p><span id=c></span></body></html>");
  EXPECT_EQ(m.value("#a", "list-style-type"), "lower-roman");
  EXPECT_EQ(m.value("#b", "list-style-type"), "Foo");
  EXPECT_EQ(m.value("#c", "list-style-type"), "square");
  cc::Decl d = m.computed("#b", "::before");
  EXPECT_EQ(cc::get(d.d, "content"), "counter(a, upper-alpha) counters(b, \".\", disc) counter(c, Bar)");
}

/* ---- position options (css-anchor-position-1, "Applying Position Fallback") ------------------------------------------------------------------------------------------------ */

namespace {

std::string of(const GMARK_CSS_Computed_Style * style, const char * property) {
  if (!style) {
    return "<no style>";
  }
  const GMARK_CSS_Value * v = gmark_css_computed_root(style, gmark_css_registry_find_property(R(), property, std::strlen(property)));
  if (!v) {
    return "<no value>";
  }
  GMARK_CSS_Serialize_Options so;
  std::memset(&so, 0, sizeof so);
  so.numbers = GMARK_CSS_NUMBERS_CSSOM;
  char * text = nullptr;
  size_t length = 0;
  if (gmark_css_serialize_value_buffer(v, &so, &text, &length) != GMARK_CSS_OK) {
    return "<not serialized>";
  }
  std::string out(text, length);
  gmark_css_serialize_buffer_free(&so, text);
  return out;
}

std::string all_of(const GMARK_CSS_Computed_Style * style, std::initializer_list<const char *> properties) {
  std::string out;
  for (const char * p : properties) {
    out += std::string(out.empty() ? "" : " | ") + p + ": " + of(style, p);
  }
  return out;
}

/// A page whose `#a` is an anchor-positioned box with `declarations`, and `rules` beside it.
struct Positioned {
  Cs m;
  explicit Positioned(const std::string & declarations, const std::string & rules = "", const std::function<void(GMARK_CSSOM_Config &)> & tweak = nullptr) :
    m("<!DOCTYPE html><html><head><style>#a{position:absolute; position-anchor:--t; " + declarations + "}" + rules + "</style></head><body><div id=a><div id=c>x</div></div></body></html>", tweak) {}
  std::unique_ptr<GMARK_CSS_Computed_Style, void (*)(GMARK_CSS_Computed_Style *)> option(size_t index, const GMARK_CSS_Flow * flow = nullptr, GMARK_CSS_Status want = GMARK_CSS_OK,
      const char * selector = "#a", const char * pseudo = nullptr) const {
    GMARK_CSS_Computed_Style * s = nullptr;
    EXPECT_EQ(gmark_cssom_document_position_option_style(m.d(), m.handle(selector), pseudo, pseudo ? std::strlen(pseudo) : 0, index, flow, &s), want) << index;
    return {s, gmark_css_computed_free};
  }
  std::unique_ptr<GMARK_CSS_Computed_Style, void (*)(GMARK_CSS_Computed_Style *)> base(const char * selector = "#a") const {
    GMARK_CSS_Computed_Style * s = nullptr;
    EXPECT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle(selector), nullptr, 0, &s), GMARK_CSS_OK);
    return {s, gmark_css_computed_free};
  }
};

const char * const PLACED = "top: anchor(bottom); left: anchor(left, 5px); margin: 1px 2px 3px 4px; width: 10px; height: 20px; align-self: start; justify-self: self-end; ";

} // namespace

TEST(CssomPositionOption, TheTacticsSwapTheAcceptedPropertiesAndTurnWhatTheySay) {
  const Positioned p(std::string(PLACED) + "position-try-fallbacks: flip-block, flip-inline, flip-start, flip-x flip-y, flip-block flip-y");
  const auto base = p.base();
  ASSERT_EQ(gmark_css_computed_position_option_count(base.get()), 5u);
  const std::initializer_list<const char *> props = {"top", "right", "bottom", "left", "margin-top", "margin-right", "margin-bottom", "margin-left", "width", "height", "align-self",
                                                     "justify-self"};
  const std::string as_it_is = "top: anchor(bottom) | right: auto | bottom: auto | left: anchor(left, 5px) | margin-top: 1px | margin-right: 2px | margin-bottom: 3px | margin-left: 4px | "
                               "width: 10px | height: 20px | align-self: start | justify-self: self-end";
  EXPECT_EQ(all_of(base.get(), props), as_it_is);
  EXPECT_EQ(all_of(p.option(0).get(), props),
      "top: auto | right: auto | bottom: anchor(top) | left: anchor(left, 5px) | margin-top: 3px | margin-right: 2px | margin-bottom: 1px | margin-left: 4px | width: 10px | height: 20px | "
      "align-self: end | justify-self: self-end");
  EXPECT_EQ(all_of(p.option(1).get(), props),
      "top: anchor(bottom) | right: anchor(right, 5px) | bottom: auto | left: auto | margin-top: 1px | margin-right: 4px | margin-bottom: 3px | margin-left: 2px | width: 10px | height: 20px | "
      "align-self: start | justify-self: self-start");
  EXPECT_EQ(all_of(p.option(2).get(), props),
      "top: anchor(top, 5px) | right: auto | bottom: auto | left: anchor(right) | margin-top: 4px | margin-right: 3px | margin-bottom: 2px | margin-left: 1px | width: 20px | height: 10px | "
      "align-self: self-end | justify-self: start");
  EXPECT_EQ(all_of(p.option(3).get(), props),
      "top: auto | right: anchor(right, 5px) | bottom: anchor(top) | left: auto | margin-top: 3px | margin-right: 4px | margin-bottom: 1px | margin-left: 2px | width: 10px | height: 20px | "
      "align-self: end | justify-self: self-start");
  EXPECT_EQ(all_of(p.option(4).get(), props), as_it_is) << "two flips are none";
  EXPECT_EQ(all_of(p.base().get(), props), as_it_is) << "the element's style is not replaced";
  EXPECT_EQ(p.m.value("#a", "margin-top"), "1px");
  p.option(5, nullptr, GMARK_CSS_E_INVALID);
}

TEST(CssomPositionOption, TheDirectionsAreThoseOfTheContainingBlocksFlow) {
  const Positioned p(std::string(PLACED) + "position-try-fallbacks: flip-block, flip-start");
  GMARK_CSS_Flow vertical;
  std::memset(&vertical, 0, sizeof vertical);
  vertical.writing_mode = GMARK_CSS_WRITING_MODE_VERTICAL_RL;
  const std::initializer_list<const char *> props = {"top", "right", "bottom", "left", "margin-top", "margin-right", "margin-bottom", "margin-left"};
  /* block is horizontal: flip-block swaps left and right */
  EXPECT_EQ(all_of(p.option(0, &vertical).get(), props),
      "top: anchor(bottom) | right: anchor(right, 5px) | bottom: auto | left: auto | margin-top: 1px | margin-right: 4px | margin-bottom: 3px | margin-left: 2px");
  /* block-start is right and inline-start top: flip-start swaps right with top and left with bottom */
  EXPECT_EQ(all_of(p.option(1, &vertical).get(), props),
      "top: auto | right: anchor(left) | bottom: anchor(bottom, 5px) | left: auto | margin-top: 2px | margin-right: 1px | margin-bottom: 4px | margin-left: 3px");
}

TEST(CssomPositionOption, PercentagesSidesAndSizeKeywordsOfTheAnchorFunctionsFollow) {
  const Positioned p("top: anchor(--t 20%, anchor(--u self-start)); margin-left: anchor-size(--t width); width: calc(anchor-size(width) + 1px); "
                     "left: calc(1px + anchor(start, 2px)); position-try-fallbacks: flip-y, flip-start, flip-x");
  const std::initializer_list<const char *> props = {"top", "bottom", "left", "right", "width", "height", "margin-left", "margin-top"};
  EXPECT_EQ(all_of(p.option(0).get(), props),
      "top: auto | bottom: anchor(--t 80%, anchor(--u self-end)) | left: calc(1px + anchor(start, 2px)) | right: auto | width: calc(1px + anchor-size(width)) | height: auto | "
      "margin-left: anchor-size(--t width) | margin-top: 0px");
  EXPECT_EQ(all_of(p.option(1).get(), props),
      "top: calc(1px + anchor(start, 2px)) | bottom: auto | left: anchor(--t 20%, anchor(--u self-start)) | right: auto | width: auto | height: calc(1px + anchor-size(height)) | "
      "margin-left: 0px | margin-top: anchor-size(--t height)");
  EXPECT_EQ(all_of(p.option(2).get(), props),
      "top: anchor(--t 20%, anchor(--u self-start)) | bottom: auto | left: auto | right: calc(1px + anchor(end, 2px)) | width: calc(1px + anchor-size(width)) | height: auto | "
      "margin-left: 0px | margin-top: 0px");
}

TEST(CssomPositionOption, APositionAreaKeepsItsRelationToTheNewDirection) {
  const struct {
    const char * area;
    const char * block;
    const char * inline_;
    const char * start;
  } rows[] = {
    {"left span-bottom", "left span-top", "right span-bottom", "span-right top"},
    {"top center", "center bottom", "center top", "left center"},
    {"x-start y-end", "x-start y-start", "x-end y-end", "x-end y-start"},
    {"block-start span-inline-end", "end span-end", "start span-start", "span-end start"},
    {"start end", "end", "start", "end start"},
    {"self-start span-self-end", "self-end span-self-end", "self-start span-self-start", "span-self-end self-start"},
    {"span-all left", "left", "right", "top"},
  };
  for (const auto & r : rows) {
    const Positioned p(std::string("position-area: ") + r.area + "; position-try-fallbacks: flip-block, flip-inline, flip-start");
    EXPECT_EQ(of(p.option(0).get(), "position-area"), r.block) << r.area;
    EXPECT_EQ(of(p.option(1).get(), "position-area"), r.inline_) << r.area;
    EXPECT_EQ(of(p.option(2).get(), "position-area"), r.start) << r.area;
  }
}

TEST(CssomPositionOption, ARuleIsAppliedOverTheAuthorsDeclarationsAndUnderTheImportantOnes) {
  const Positioned p("top: 1px; left: 2px; margin-top: 3px !important; width: 4px; color: red; "
                     "position-try-fallbacks: --below, --below flip-block, --missing, --area, top span-left, --reverts",
      "@position-try --below { top: 10px; margin-top: 30px; margin-bottom: 40px; height: calc(2em + 1px) }"
      "@position-try --area { position-area: bottom; justify-self: end }"
      "@position-try --reverts { width: revert; left: revert-layer; top: var(--none, 7px) }");
  const std::initializer_list<const char *> props = {"top", "bottom", "left", "margin-top", "margin-bottom", "width", "height", "position-area", "justify-self"};
  EXPECT_EQ(all_of(p.option(0).get(), props),
      "top: 10px | bottom: auto | left: 2px | margin-top: 3px | margin-bottom: 40px | width: 4px | height: 33px | position-area: none | justify-self: auto");
  /* an important declaration neither moves nor is replaced; its value is still what a property it would move to takes */
  EXPECT_EQ(all_of(p.option(1).get(), props),
      "top: auto | bottom: 10px | left: 2px | margin-top: 3px | margin-bottom: 3px | width: 4px | height: 33px | position-area: none | justify-self: auto");
  EXPECT_EQ(p.option(2).get(), nullptr) << "a name with no rule has no effect";
  EXPECT_EQ(of(p.option(3).get(), "position-area"), "bottom");
  EXPECT_EQ(of(p.option(3).get(), "justify-self"), "end");
  EXPECT_EQ(of(p.option(3).get(), "top"), "1px");
  EXPECT_EQ(of(p.option(4).get(), "position-area"), "span-left top");
  /* `revert` in the position fallback origin reverts as from the author origin; `revert-layer` to what is below the origin */
  EXPECT_EQ(all_of(p.option(5).get(), {"width", "left", "top"}), "width: auto | left: 2px | top: 7px");
}

TEST(CssomPositionOption, AnimationsWinOverTheOptionAndTheirFlippedBaseIsNotMoved) {
  Layout layout;
  layout.timeline = true;
  const Positioned p("top: 1px; margin-left: 5px; animation: k 1000s linear -500s; position-try-fallbacks: --r, flip-block, flip-inline", "@position-try --r { top: 10px; margin-left: 20px }"
                     "@keyframes k { from { margin-left: 100px } to { margin-left: 100px } }", [&](GMARK_CSSOM_Config & c) { layout.install(c); });
  EXPECT_EQ(of(p.base().get(), "margin-left"), "100px");
  const auto ruled = p.option(0);
  EXPECT_EQ(of(ruled.get(), "top"), "10px");
  const auto flipped = p.option(1);
  EXPECT_EQ(of(flipped.get(), "bottom"), "1px");
  EXPECT_EQ(of(flipped.get(), "top"), "auto");
  /* the values a tactic moves are the ones with no animation: the animated margin-left is not what margin-right takes */
  const auto inlined = p.option(2);
  EXPECT_EQ(of(inlined.get(), "margin-right"), "5px");
  EXPECT_EQ(of(inlined.get(), "margin-left"), "100px") << "the animation still wins";
}

TEST(CssomPositionOption, AMovedLengthIsNotZoomedTwice) {
  const Positioned p("zoom: 2; margin-top: 3px; top: anchor(bottom, 4px); position-try-fallbacks: flip-block");
  const auto base = p.base();
  const auto flipped = p.option(0);
  EXPECT_EQ(of(flipped.get(), "margin-bottom"), of(base.get(), "margin-top"));
  EXPECT_EQ(of(flipped.get(), "bottom"), "anchor(top, " + std::string(of(base.get(), "top")).substr(std::strlen("anchor(bottom, ")));
}

/* two tactics that undo each other are the identity: every form a moved property's computed value takes is given back through the cascade unchanged */
TEST(CssomPositionOption, TacticsThatUndoEachOtherGiveEveryValueBack) {
  const Positioned p("zoom: 2; font-size: 10px; position-area: top span-left; align-self: safe end; justify-self: self-start; top: calc(anchor(bottom, 25%) + 1em); left: env(safe-area-inset-left, 3px);"
                     " right: anchor(--a inside, calc(1px + 5%)); margin-top: calc(10% - 2em); margin-left: auto; width: calc-size(fit-content, size + 1em); height: anchor-size(width, 2em);"
                     " min-width: min(5em, 50%); max-height: fit-content(3em); position-try-fallbacks: flip-block flip-y, flip-inline flip-x");
  const auto base = p.base();
  for (size_t index = 0; index < 2; index++) {
    const auto twice = p.option(index);
    for (const char * name : {"position-area", "align-self", "justify-self", "top", "bottom", "left", "right", "margin-top", "margin-bottom", "margin-left", "margin-right", "width", "height",
             "min-width", "min-height", "max-width", "max-height"}) {
      EXPECT_EQ(of(twice.get(), name), of(base.get(), name)) << index << " " << name;
    }
  }
}

TEST(CssomPositionOption, APseudoElementHasItsOwnOptionsAndAChildCanInheritFromAnOption) {
  const Positioned p("top: 1px; position-try-fallbacks: flip-block", "#c{margin-top: inherit} #a{margin-top: 9px} #a::before{content:'b'; position:absolute; left: 3px; position-try-fallbacks: flip-inline}");
  EXPECT_EQ(of(p.option(0, nullptr, GMARK_CSS_OK, "#a", "::before").get(), "right"), "3px");
  const auto option = p.option(0);
  EXPECT_EQ(of(option.get(), "margin-bottom"), "9px");
  GMARK_CSS_Computed_Style * child = nullptr;
  ASSERT_EQ(gmark_cssom_document_computed_style_with_parents(p.m.d(), p.m.handle("#c"), nullptr, 0, option.get(), nullptr, &child), GMARK_CSS_OK);
  EXPECT_EQ(of(child, "margin-top"), "0px") << "what the option moved away";
  gmark_css_computed_free(child);
  p.option(0, nullptr, GMARK_CSS_E_INVALID, "#a", "::selection");
  p.option(0, nullptr, GMARK_CSS_E_INVALID, "#c");
}

TEST(CssomPositionOption, TheRootElementHasOptionsToo) {
  Cs m("<!DOCTYPE html><html><head><style>html{position:absolute; top: 2px; position-try-fallbacks: flip-block}</style></head><body></body></html>");
  GMARK_CSS_Computed_Style * s = nullptr;
  ASSERT_EQ(gmark_cssom_document_position_option_style(m.d(), m.handle("html"), nullptr, 0, 0, nullptr, &s), GMARK_CSS_OK);
  EXPECT_EQ(of(s, "bottom"), "2px");
  gmark_css_computed_free(s);
}

TEST(CssomPositionOption, EveryAllocationCanFail) {
  FaultAllocator fa;
  {
    Cs m("<!DOCTYPE html><html><head><style>#a{position:absolute; position-anchor:--t; top: calc(1px + anchor(bottom)); position-area: left span-bottom; "
         "position-try-fallbacks: --r flip-start, left span-top}@position-try --r { left: anchor(--u 10%, 1em) }</style></head><body><div id=a>x</div></body></html>", nullptr, &fa.alloc);
    GMARK_CSS_Computed_Style * warm = nullptr;
    ASSERT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle("#a"), nullptr, 0, &warm), GMARK_CSS_OK);
    gmark_css_computed_free(warm);
    for (size_t index = 0; index < 2; index++) {
      size_t failures = 0;
      std::string last;
      for (size_t n = 1; n < 100000; n++) {
        GMARK_CSS_Computed_Style * s = nullptr;
        const void * h = m.handle("#a");
        fa.arm(n);
        const GMARK_CSS_Status st = gmark_cssom_document_position_option_style(m.d(), h, nullptr, 0, index, nullptr, &s);
        fa.disarm();
        if (st == GMARK_CSS_OK) {
          last = all_of(s, {"top", "left", "position-area"});
        }
        else {
          EXPECT_EQ(st, GMARK_CSS_E_OOM) << index << " " << n;
          EXPECT_EQ(s, nullptr);
          failures++;
        }
        gmark_css_computed_free(s);
        if (!fa.failed) {
          break;
        }
      }
      EXPECT_EQ(last, index == 0 ? "top: anchor(--u 10%, 16px) | left: calc(1px + anchor(right)) | position-area: span-right top" : "top: calc(1px + anchor(bottom)) | left: auto | position-area: left span-top");
      EXPECT_GT(failures, 20u) << index;
    }
  }
  EXPECT_TRUE(fa.live.empty());
}

/* ---- the recorded position option (css-anchor-position-1, "Recording the last successful position option") ------------------------------------------------------------------- */

namespace {

void record(const Positioned & p, size_t index, const char * selector = "#a", const char * pseudo = nullptr, GMARK_CSS_Status want = GMARK_CSS_OK) {
  EXPECT_EQ(gmark_cssom_document_set_position_option(p.m.d(), p.m.handle(selector), pseudo, pseudo ? std::strlen(pseudo) : 0, index, nullptr), want) << index;
}

/// The recorded entry, and whether there was a fallback-sensitive change.
std::pair<size_t, bool> recorded(const Positioned & p, const char * selector = "#a", const char * pseudo = nullptr) {
  size_t index = 77;
  bool changed = true;
  EXPECT_EQ(gmark_cssom_document_position_option(p.m.d(), p.m.handle(selector), pseudo, pseudo ? std::strlen(pseudo) : 0, &index, &changed), GMARK_CSS_OK);
  return {index, changed};
}

uint64_t document_version(const Positioned & p) {
  uint64_t v = 0;
  EXPECT_EQ(gmark_cssom_document_computed_style_document_version(p.m.d(), &v), GMARK_CSS_OK);
  return v;
}

const std::pair<size_t, bool> NOTHING{GMARK_CSS_POSITION_OPTION_NONE, false};

} // namespace

TEST(CssomPositionRecord, TheRecordedOptionIsTheComputedStyle) {
  const Positioned p("top: 1px; left: 3px; position-try-fallbacks: --r, flip-block", "@position-try --r { top: 10px } #c { top: inherit }", [](GMARK_CSSOM_Config & c) { c.computed_trust_tree_changed = true; });
  gmark_cssom_document_tree_changed(p.m.d());
  EXPECT_EQ(of(p.base().get(), "top"), "1px");
  EXPECT_EQ(recorded(p), NOTHING);
  Decl live = p.m.computed("#a");
  const uint64_t before = document_version(p);
  record(p, 0);
  EXPECT_GT(document_version(p), before);
  EXPECT_EQ(recorded(p), std::make_pair((size_t)0, false));
  EXPECT_EQ(of(p.base().get(), "top"), "10px");
  EXPECT_EQ(get(live.d, "top"), "10px") << "getComputedStyle(), through the object made before";
  EXPECT_EQ(of(p.base("#c").get(), "top"), "10px") << "a descendant inherits from the style with the option";
  const uint64_t same = document_version(p);
  record(p, 0);
  EXPECT_EQ(document_version(p), same) << "what is recorded already changes nothing";
  record(p, 1);
  EXPECT_EQ(of(p.base().get(), "bottom"), "1px");
  EXPECT_EQ(of(p.base().get(), "top"), "auto");
  EXPECT_EQ(of(p.base("#c").get(), "top"), "auto");
  record(p, GMARK_CSS_POSITION_OPTION_NONE);
  EXPECT_EQ(recorded(p), NOTHING);
  EXPECT_EQ(of(p.base().get(), "top"), "1px");
  EXPECT_EQ(of(p.base("#c").get(), "top"), "1px");
}

/* a candidate is made from the base style whatever is recorded, and GMARK_CSS_POSITION_OPTION_NONE asks for the base style itself */
TEST(CssomPositionRecord, TheCandidatesAreMadeFromTheBaseStyle) {
  const Positioned p("top: 1px; position-try-fallbacks: flip-block, --r", "@position-try --r { left: 7px }");
  record(p, 0);
  EXPECT_EQ(of(p.base().get(), "bottom"), "1px");
  EXPECT_EQ(of(p.option(GMARK_CSS_POSITION_OPTION_NONE).get(), "top"), "1px");
  EXPECT_EQ(of(p.option(GMARK_CSS_POSITION_OPTION_NONE).get(), "bottom"), "auto");
  EXPECT_EQ(of(p.option(0).get(), "bottom"), "1px") << "not flipped a second time";
  EXPECT_EQ(of(p.option(1).get(), "top"), "1px") << "the recorded option has no part in another";
  EXPECT_EQ(of(p.option(1).get(), "left"), "7px");
  EXPECT_EQ(recorded(p), std::make_pair((size_t)0, false)) << "asking changes nothing";
}

TEST(CssomPositionRecord, APseudoElementHasItsOwnRecord) {
  const Positioned p("top: 1px; position-try-fallbacks: flip-block", "#a::before{content:'b'; position:absolute; left: 3px; position-try-fallbacks: flip-inline}");
  record(p, 0, "#a", "::before");
  EXPECT_EQ(of(p.base().get(), "top"), "1px");
  EXPECT_EQ(recorded(p), NOTHING);
  EXPECT_EQ(recorded(p, "#a", "::before"), std::make_pair((size_t)0, false));
  GMARK_CSS_Computed_Style * s = nullptr;
  ASSERT_EQ(gmark_cssom_document_computed_style(p.m.d(), p.m.handle("#a"), "::before", 8, &s), GMARK_CSS_OK);
  EXPECT_EQ(of(s, "right"), "3px");
  EXPECT_EQ(of(s, "left"), "auto");
  gmark_css_computed_free(s);
  record(p, 0);
  record(p, GMARK_CSS_POSITION_OPTION_NONE, "#a", "::before");
  EXPECT_EQ(of(p.base().get(), "bottom"), "1px");
  EXPECT_EQ(recorded(p, "#a", "::before"), NOTHING);
}

TEST(CssomPositionRecord, TheRecordOutlivesTheStyleCacheAndGoesWithTheElement) {
  const Positioned p("top: 1px; position-try-fallbacks: flip-block", "#c { color: red }", [](GMARK_CSSOM_Config & c) { c.max_cached_styles = 1; });
  record(p, 0);
  EXPECT_EQ(of(p.base("#c").get(), "color"), "rgb(255, 0, 0)");
  EXPECT_EQ(of(p.base("body").get(), "top"), "auto");
  EXPECT_EQ(of(p.base().get(), "bottom"), "1px");
  gmark_cssom_document_element_released(p.m.d(), p.m.handle("#a"));
  EXPECT_EQ(recorded(p), NOTHING);
  EXPECT_EQ(of(p.base().get(), "top"), "1px");
}

/* "Some changes to a box have a particularly direct effect on determining position fallback styles": they are reported, and the option never stands for another one in the meantime */
TEST(CssomPositionRecord, FallbackSensitiveChangesAreReportedAndNoOtherOptionIsApplied) {
  const Positioned p("top: 1px; margin-left: 2px; position-try-fallbacks: flip-block",
      "#a.color { color: red } #a.margin { margin-left: 9px } #a.order { position-try-order: most-width } #a.list { position-try-fallbacks: flip-inline } #a.more { position-try-fallbacks: flip-block, flip-inline }"
      " #a.static { position: static } #a.animated { animation: k 10s } @keyframes k { from { margin-left: 30px } to { margin-left: 30px } }");
  GMARK_Tree_Node * a = p.m.el("#a");
  const auto with = [&](const char * cls) { set_attr(a, "class", cls); };
  record(p, 0);
  with("color");
  EXPECT_EQ(recorded(p), std::make_pair((size_t)0, false)) << "color is no accepted property";
  with("animated");
  EXPECT_EQ(recorded(p), std::make_pair((size_t)0, false)) << "only the computed base style counts";
  for (const char * cls : {"margin", "order", "more"}) {
    with(cls);
    EXPECT_EQ(recorded(p), std::make_pair((size_t)0, true)) << cls;
    EXPECT_EQ(of(p.base().get(), "bottom"), "1px") << cls << ": the entry still says flip-block";
  }
  with("list");
  EXPECT_EQ(recorded(p), std::make_pair((size_t)0, true));
  EXPECT_EQ(of(p.base().get(), "top"), "1px") << "the entry at 0 says flip-inline now, which was not chosen";
  EXPECT_EQ(of(p.base().get(), "margin-left"), "2px");
  with("static");
  EXPECT_EQ(recorded(p), std::make_pair((size_t)0, true));
  EXPECT_EQ(of(p.base().get(), "top"), "1px") << "a box that is not absolutely positioned has no options";
  with("");
  EXPECT_EQ(recorded(p), std::make_pair((size_t)0, false));
  EXPECT_EQ(of(p.base().get(), "bottom"), "1px");
  /* recorded again after a change, the change is the new state */
  with("margin");
  record(p, 0);
  EXPECT_EQ(recorded(p), std::make_pair((size_t)0, false));
  set_attr(a, "style", "display: none");
  EXPECT_EQ(recorded(p), std::make_pair((size_t)0, true)) << "it generates no box";
}

/* "only changes to the computed base style are considered, i.e. the computed value ignoring any declarations originating from the Transitions or Animations cascade origins" */
TEST(CssomPositionRecord, AnAnimationOfAnAcceptedPropertyIsNoChange) {
  Layout layout;
  layout.timeline = true;
  const Positioned p("margin-left: 2px; position-try-fallbacks: flip-block", "#a.animated { animation: k 1000s linear -500s } @keyframes k { from { margin-left: 30px } to { margin-left: 30px } }",
      [&](GMARK_CSSOM_Config & c) { layout.install(c); });
  record(p, 0);
  set_attr(p.m.el("#a"), "class", "animated");
  EXPECT_EQ(of(p.base().get(), "margin-left"), "30px");
  EXPECT_EQ(recorded(p), std::make_pair((size_t)0, false));
}

TEST(CssomPositionRecord, ARuleThatIsChangedOrRemovedIsSeen) {
  const Positioned p("top: 1px; position-try-fallbacks: --r", "@position-try --r { top: 10px }");
  record(p, 0);
  EXPECT_EQ(of(p.base().get(), "top"), "10px");
  GMARK_CSSOM_Sheet * sh = p.m.sheet(p.m.el("style"));
  ASSERT_NE(sh, nullptr);
  EXPECT_EQ(insert_rule(sh, "@position-try --r { top: 30px }", 2).st, GMARK_CSS_OK);
  EXPECT_EQ(of(p.base().get(), "top"), "30px") << "the rule of that name as it is";
  EXPECT_EQ(recorded(p), std::make_pair((size_t)0, true));
  EXPECT_EQ(delete_rule(sh, 2), GMARK_CSS_OK);
  EXPECT_EQ(delete_rule(sh, 1), GMARK_CSS_OK);
  EXPECT_EQ(of(p.base().get(), "top"), "1px") << "a name with no rule has no effect";
  EXPECT_EQ(recorded(p), std::make_pair((size_t)0, true));
  gmark_cssom_sheet_release(sh);
}

TEST(CssomPositionRecord, WhatCannotBeRecorded) {
  const Positioned p("top: 1px; position-try-fallbacks: flip-block", "#c { display: none; position: absolute; position-try-fallbacks: flip-block }");
  record(p, 1, "#a", nullptr, GMARK_CSS_E_INVALID);
  record(p, 0, "#a", "::selection", GMARK_CSS_E_INVALID);
  record(p, 0, "body", nullptr, GMARK_CSS_E_INVALID);
  record(p, 0, "#a", ":hover");
  record(p, 0, "#c");
  EXPECT_EQ(recorded(p), NOTHING);
  EXPECT_EQ(recorded(p, "#c"), NOTHING);
  EXPECT_EQ(of(p.base().get(), "top"), "1px");
  EXPECT_EQ(gmark_cssom_document_set_position_option(nullptr, p.m.handle("#a"), nullptr, 0, 0, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_set_position_option(p.m.d(), nullptr, nullptr, 0, 0, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_position_option(p.m.d(), p.m.handle("#a"), nullptr, 0, nullptr, nullptr), GMARK_CSS_E_INVALID);
  size_t index = 0;
  EXPECT_EQ(gmark_cssom_document_position_option(p.m.d(), p.m.handle("#a"), nullptr, 0, &index, nullptr), GMARK_CSS_OK);
  EXPECT_EQ(index, GMARK_CSS_POSITION_OPTION_NONE);
}

/* recording is linear in the depth of the box, as a read is: a box far down costs its chain once, and the box itself twice (the base style and the one with the option) */
TEST(CssomPositionRecord, ADeepBoxCostsItsChainOnce) {
  std::string open, close;
  for (int i = 0; i < 400; i++) {
    open += "<div>";
    close += "</div>";
  }
  Cs m("<!DOCTYPE html><html><head><style>#a{position:absolute; top: 1px; position-try-fallbacks: flip-block}</style></head><body>" + open + "<div id=a></div>" + close + "</body></html>");
  const void * a = m.handle("#a");
  ASSERT_EQ(gmark_cssom_document_set_position_option(m.d(), a, nullptr, 0, 0, nullptr), GMARK_CSS_OK);
  const uint64_t before = m.dc().computed_computes;
  GMARK_CSS_Computed_Style * s = nullptr;
  ASSERT_EQ(gmark_cssom_document_computed_style(m.d(), a, nullptr, 0, &s), GMARK_CSS_OK);
  EXPECT_EQ(of(s, "bottom"), "1px");
  gmark_css_computed_free(s);
  EXPECT_LE(m.dc().computed_computes - before, 406u);
}

TEST(CssomPositionRecord, EveryAllocationCanFail) {
  FaultAllocator fa;
  {
    Cs m("<!DOCTYPE html><html><head><style>#a{position:absolute; position-anchor:--t; top: 1px; position-try-fallbacks: --r flip-start, left span-top}"
         "#a::before{content:'b'; position:absolute; left: 2px; position-try-fallbacks: flip-inline}@position-try --r { left: anchor(--u 10%, 1em) }</style></head><body><div id=a>x</div></body></html>",
        nullptr, &fa.alloc);
    const void * h = m.handle("#a");
    GMARK_CSS_Computed_Style * warm = nullptr;
    ASSERT_EQ(gmark_cssom_document_computed_style(m.d(), h, nullptr, 0, &warm), GMARK_CSS_OK);
    gmark_css_computed_free(warm);
    for (const char * pseudo : {(const char *)nullptr, "::before"}) {
      const size_t pl = pseudo ? std::strlen(pseudo) : 0;
      for (int step = 0; step < 3; step++) {
        size_t failures = 0;
        for (size_t n = 1; n < 100000; n++) {
          GMARK_CSS_Computed_Style * s = nullptr;
          size_t index = 0;
          bool changed = false;
          fa.arm(n);
          const GMARK_CSS_Status st = step == 0 ? gmark_cssom_document_set_position_option(m.d(), h, pseudo, pl, 0, nullptr)
                                    : step == 1 ? gmark_cssom_document_computed_style(m.d(), h, pseudo, pl, &s)
                                                : gmark_cssom_document_position_option(m.d(), h, pseudo, pl, &index, &changed);
          fa.disarm();
          gmark_css_computed_free(s);
          if (st != GMARK_CSS_OK) {
            EXPECT_EQ(st, GMARK_CSS_E_OOM) << step << " " << n;
            failures++;
          }
          if (!fa.failed) {
            EXPECT_EQ(st, GMARK_CSS_OK);
            EXPECT_EQ(changed, false);
            break;
          }
          if (step == 1) {
            gmark_cssom_document_containers_changed(m.d());   /* a style kept would hide the next failure */
          }
        }
        EXPECT_GT(failures, step == 1 ? 10u : 3u) << step << " " << (pseudo ? pseudo : "element");
        if (step == 1) {
          gmark_cssom_document_containers_changed(m.d());
        }
      }
    }
  }
  EXPECT_TRUE(fa.live.empty());
}

/* The values an object of getComputedStyle() makes for itself (the used values; the others are the style's) are each a set with an arena, and the first block of an arena has to be of the size of a value: a
   page makes these objects by the hundred. With the default block of an arena, 16 KB, one object was
   more than 400 KB. The declarations are an array made at its size, not one that doubled past it. */
TEST(CssomComputed, AComputedDeclarationHoldsLittleOfItsOwn) {
  std::string large = "<!DOCTYPE html><html><head><style>p{color:red;border:1px solid} .y{margin:1px 2px;background:blue}</style></head><body>";
  for (int i = 0; i < 300; i++) {
    large += "<div class=y><p>x</p></div>";
  }
  large += "<p id=a>x</p></body></html>";
  for (const std::string & html : {std::string("<!DOCTYPE html><html><head><style>p{color:red}</style></head><body><p id=a>x</p></body></html>"), large}) {
    gv::CountingAllocator counted;
    {
      Cs m(html, nullptr, &counted.alloc);
      Decl first = m.computed("#a");
      EXPECT_EQ(get(first.d, "color"), "rgb(255, 0, 0)");   /* the style of the element and what the document keeps are made */
      const size_t before = counted.current;
      Decl second = m.computed("#a");
      EXPECT_EQ(get(second.d, "color"), "rgb(255, 0, 0)");
      const size_t own = counted.current - before;
      EXPECT_GT(own, 1000u);
      EXPECT_LT(own, 80000u);
    }
    EXPECT_TRUE(counted.live.empty());
  }
}

/* A long document is many elements in the same few shapes, and what its styles hold is most of what it takes: the bytes an entry of a list leaves with the document, once every style of it has been read,
   are bounded. The rules are of the kinds that cost: shorthands (their longhand values are of the declaration, not of the element), descendant and child selectors, and a generated box. */
TEST(CssomComputed, AnElementsStyleHoldsABoundedShareOfMemory) {
  const int warm = 20, entries = 200;
  std::string html = "<!DOCTYPE html><html><head><style>.list .e{display:grid;margin:0;border:1px solid #000;padding:1px 2px}.e>*{grid-area:1/1}"
                     ".e .who{padding-left:1em;text-indent:-1em}.e .who::after{content:'';display:inline-block;width:58px}"
                     ".e .nr{place-self:end;background:#fff;padding-left:2px}</style></head><body><div class=list>";
  for (int i = 0; i < warm + entries; i++) {
    html += "<p class=e><span class=who>x</span><span class=nr>1</span></p>";
  }
  html += "</div></body></html>";
  gv::CountingAllocator counted;
  {
    Cs m(html, nullptr, &counted.alloc);
    const std::vector<GMARK_Tree_Node *> p = m.page->all(".e"), who = m.page->all(".who"), nr = m.page->all(".nr");
    ASSERT_EQ(p.size(), size_t(warm + entries));
    auto read = [&](GMARK_Tree_Node * e, const char * pseudo) {
      GMARK_CSS_Computed_Style * style = nullptr;
      ASSERT_EQ(gmark_cssom_document_computed_style(m.d(), gmark_css_markup_handle(e), pseudo, pseudo ? std::strlen(pseudo) : 0, &style), GMARK_CSS_OK);
      ASSERT_NE(style, nullptr);
      gmark_css_computed_free(style);
    };
    size_t before = 0;
    for (size_t i = 0; i < p.size(); i++) {
      if (i == warm) {
        before = counted.current;
      }
      read(p[i], nullptr);
      read(who[i], nullptr);
      read(who[i], "::after");
      read(nr[i], nullptr);
    }
    const size_t each = (counted.current - before) / (entries * 4);
    RecordProperty("bytes_a_style", static_cast<int>(each));
    std::printf("bytes a style: %zu\n", each);
    EXPECT_GT(each, 200u);
    EXPECT_LT(each, 1800u);
  }
  EXPECT_TRUE(counted.live.empty());
}

/* The selector matcher keeps each answer it found so that the next element finds it again. Over a long document with descendant selectors that is a table that grows with the document, so
   the document's own context frees it between elements once it holds too much: no block it holds is large, however many elements have been read. */
TEST(CssomComputed, TheMatchMemoDoesNotGrowWithTheDocument) {
  const int entries = 2500;
  std::string html = "<!DOCTYPE html><html><head><style>";
  for (int i = 0; i < 60; i++) {
    html += "html body div .r" + std::to_string(i) + " span{color:red}";
  }
  html += "</style></head><body><div>";
  for (int i = 0; i < entries; i++) {
    html += "<p class=\"r0 r1 r2\"><span>x</span></p>";
  }
  html += "</div></body></html>";
  gv::CountingAllocator counted;
  {
    Cs m(html, nullptr, &counted.alloc);
    size_t largest = 0;
    for (GMARK_Tree_Node * e : m.page->all("span")) {
      GMARK_CSS_Computed_Style * style = nullptr;
      ASSERT_EQ(gmark_cssom_document_computed_style(m.d(), gmark_css_markup_handle(e), nullptr, 0, &style), GMARK_CSS_OK);
      ASSERT_NE(style, nullptr);
      gmark_css_computed_free(style);
    }
    for (const auto & block : counted.live) {
      largest = std::max(largest, static_cast<size_t>(block.second));
    }
    std::printf("largest block: %zu\n", largest);
    EXPECT_LT(largest, size_t(6) << 20);
  }
  EXPECT_TRUE(counted.live.empty());
}

/* Styles that hold the same values hold one copy of them, which is never changed: an element that changes gets its own, the styles read before keep what they had, and a style outlives the
   document, in whatever order they are let go. */
TEST(CssomComputed, SharedValuesAreNeverChangedAndOutliveTheDocument) {
  std::string html = "<!DOCTYPE html><html><head><style>p { margin-left: 7px; padding-left: calc(1px + 2px) }</style></head><body><div>";
  for (int i = 0; i < 30; i++) {
    html += "<p>x</p>";
  }
  html += "</div></body></html>";
  gv::CountingAllocator counted;
  const GMARK_CSS_Property_Id margin = gmark_css_registry_find_property(R(), "margin-left", 11);
  const GMARK_CSS_Property_Id padding = gmark_css_registry_find_property(R(), "padding-left", 12);
  for (int order = 0; order < 3; order++) {
    std::vector<GMARK_CSS_Computed_Style *> held;
    GMARK_CSS_Computed_Style * changed = nullptr;
    {
      Cs m(html, nullptr, &counted.alloc);
      const std::vector<GMARK_Tree_Node *> p = m.page->all("p");
      auto read = [&](GMARK_Tree_Node * e) {
        GMARK_CSS_Computed_Style * style = nullptr;
        EXPECT_EQ(gmark_cssom_document_computed_style(m.d(), gmark_css_markup_handle(e), nullptr, 0, &style), GMARK_CSS_OK);
        return style;
      };
      for (GMARK_Tree_Node * e : p) {
        held.push_back(read(e));
        ASSERT_NE(held.back(), nullptr);
      }
      /* One copy. */
      EXPECT_EQ(gmark_css_computed_root(held[0], margin), gmark_css_computed_root(held[29], margin));
      EXPECT_EQ(gmark_css_computed_root(held[0], padding), gmark_css_computed_root(held[29], padding));
      EXPECT_EQ(gmark_css_computed_cascaded(held[0]), gmark_css_computed_cascaded(held[29]));
      ASSERT_EQ(gmark_tree_element_set_attribute(p[3], nullptr, nullptr, "style", "margin-left: 9px", 16), GMARK_TREE_OK);
      gmark_cssom_document_tree_changed(m.d());
      changed = read(p[3]);
      ASSERT_NE(changed, nullptr);
      EXPECT_EQ(gmark_css_computed_root(changed, margin)->number, 9.0);
      EXPECT_EQ(gmark_css_computed_root(changed, padding)->number, 3.0);
      EXPECT_NE(gmark_css_computed_cascaded(changed), gmark_css_computed_cascaded(held[0]));
      for (GMARK_CSS_Computed_Style * s : held) {
        EXPECT_EQ(gmark_css_computed_root(s, margin)->number, 7.0);
        EXPECT_EQ(gmark_css_computed_root(s, padding)->number, 3.0);
      }
      if (order == 0) {
        for (GMARK_CSS_Computed_Style * s : held) {
          gmark_css_computed_free(s);
        }
        held.clear();
        gmark_css_computed_free(changed);
        changed = nullptr;
      }
    }
    /* The document is gone. */
    for (GMARK_CSS_Computed_Style * s : held) {
      EXPECT_EQ(gmark_css_computed_root(s, margin)->number, 7.0);
    }
    if (changed) {
      EXPECT_EQ(gmark_css_computed_root(changed, margin)->number, 9.0);
    }
    if (order == 2) {
      std::reverse(held.begin(), held.end());
      gmark_css_computed_free(changed);
      changed = nullptr;
    }
    for (GMARK_CSS_Computed_Style * s : held) {
      gmark_css_computed_free(s);
    }
    gmark_css_computed_free(changed);
    EXPECT_TRUE(counted.live.empty());
  }
}

/* gmark_cssom_document_computed_style_in_state(): the style of a pseudo-element in states the element interface cannot say, one selector standing for several boxes
   (`::column::scroll-marker`, CSS Overflow 5, "Scroll markers": "Such "active" scroll markers match the :target-current pseudo-class"). */
TEST(CssomComputedInState, AColumnMarkerIsAskedInTheStateOfItsBox) {
  Cs m("<!DOCTYPE html><html><head><style>#c::column::scroll-marker { content: \"\"; z-index: 1 } #c::column::scroll-marker:target-current { z-index: 2 }</style></head>"
       "<body><div id=c></div></body></html>");
  const char * const pseudo = "::column::scroll-marker";
  const GMARK_CSS_Property_Id z = gmark_css_registry_find_property(R(), "z-index", 7);
  auto value = [&](uint64_t state) -> std::string {
    GMARK_CSS_Computed_Style * s = nullptr;
    const GMARK_CSS_Status st = state ? gmark_cssom_document_computed_style_in_state(m.d(), m.handle("#c"), pseudo, std::strlen(pseudo), state, &s)
                                      : gmark_cssom_document_computed_style(m.d(), m.handle("#c"), pseudo, std::strlen(pseudo), &s);
    EXPECT_EQ(st, GMARK_CSS_OK);
    char * text = nullptr;
    size_t n = 0;
    const GMARK_CSS_Value * root = s ? gmark_css_computed_root(s, z) : nullptr;
    std::string out = "<none>";
    if (root && gmark_css_serialize_value_buffer(root, nullptr, &text, &n) == GMARK_CSS_OK) {
      out.assign(text, n);
      gmark_css_serialize_buffer_free(nullptr, text);
    }
    gmark_css_computed_free(s);
    return out;
  };
  EXPECT_EQ(value(0), "1");
  EXPECT_EQ(value(GMARK_CSS_STATE_TARGET_CURRENT), "2");
  EXPECT_EQ(value(0), "1") << "the state is of the one call";
  EXPECT_EQ(value(GMARK_CSS_STATE_TARGET_BEFORE), "1");
  GMARK_CSS_Computed_Style * s = nullptr;
  EXPECT_EQ(gmark_cssom_document_computed_style_in_state(m.d(), m.handle("#c"), nullptr, 0, GMARK_CSS_STATE_TARGET_CURRENT, &s), GMARK_CSS_E_INVALID);
}

/* css-values-5, attr(): the name is a `wq-name`, so a prefix is the namespace an `@namespace` rule of the declaration's sheet binds it to, and an unbound one is no name. */
TEST(CssomComputed, APrefixOfAttrIsTheNamespaceTheSheetBindsItTo) {
  Cs m("<!DOCTYPE html><style>@namespace q url(http://www.w3.org/1999/xlink);"
       "#t { width: attr(q|href px, 1px); height: attr(xlink|href px, 2px); --a: attr(q|href); margin-left: var(--b); margin: attr(q|href px) 0 0 var(--none, 0); }"
       "#t { --b: attr(q|href px, 3px); margin-top: var(--b); }</style><style>#t { padding-left: attr(q|href px, 4px) }</style>"
       "<svg><a id=t xlink:href=\"30\"></a></svg>");
  Decl d = m.computed("#t");
  EXPECT_EQ(get(d.d, "width"), "30px");
  EXPECT_EQ(get(d.d, "height"), "2px") << "the attribute's own prefix is not the sheet's";
  EXPECT_EQ(get(d.d, "--a"), "\"30\"");
  EXPECT_EQ(get(d.d, "margin-top"), "30px") << "through a custom property";
  EXPECT_EQ(get(d.d, "padding-left"), "4px") << "the other sheet has no `@namespace`";
}

/* Media Queries 5, "Custom Media Queries": the `@custom-media` rules of a document's sheets are what `(--name)` asks, the last of a name winning, one that
   its own `@media` leaves out not counting. Neither browser has them yet. */
TEST(CssomComputed, AMediaRuleAsksTheCustomMediaOfTheSheets) {
  Cs m("<!DOCTYPE html><html><head><style>@media (--wide) { #a { color: rgb(0, 128, 0) } } @media (--late) { #a { top: 1px } }"
       " @media (--out) { #a { left: 1px } }</style><style>@custom-media --wide (width > 0px); @custom-media --late false; @custom-media --late (width > 0px);"
       " @media (width < 0px) { @custom-media --out true; }</style></head><body><p id=a>x</p></body></html>");
  Decl a = m.computed("#a");
  EXPECT_EQ(get(a.d, "color"), "rgb(0, 128, 0)");
  EXPECT_EQ(get(a.d, "top"), "1px");
  EXPECT_EQ(get(a.d, "left"), "auto");
}

// The definitions are the document's: matchMedia() and a sheet's own `media` ask them too.
TEST(CssomComputed, MatchMediaAndASheetsMediaAskTheCustomMedia) {
  Cs m("<!DOCTYPE html><html><head><style>@custom-media --wide (width > 0px); @custom-media --narrow false;</style>"
       "<style media='(--wide)'>#a { top: 1px }</style><style media='(--narrow)'>#a { left: 1px }</style></head><body><p id=a>x</p></body></html>");
  Decl a = m.computed("#a");
  EXPECT_EQ(get(a.d, "top"), "1px");
  EXPECT_EQ(get(a.d, "left"), "auto");
  for (const auto & [query, want] : {std::pair<const char *, bool>{"(--wide)", true}, {"(--narrow)", false}, {"not (--narrow)", true}, {"(--undefined)", false}}) {
    GMARK_CSSOM_Media_Query_List * list = nullptr;
    ASSERT_EQ(gmark_cssom_match_media(m.d(), query, strlen(query), &list), GMARK_CSS_OK);
    bool matches = !want;
    EXPECT_EQ(gmark_cssom_media_query_list_matches(list, &matches), GMARK_CSS_OK);
    EXPECT_EQ(matches, want) << query;
    gmark_cssom_media_query_list_release(list);
  }
}

/* HTML, "update the rendering": "evaluate media queries and report changes". A custom media's definition changes with the sheets, so the lists that name one are asked again when the caller
   updates the rendering, and told once whatever was read in between. */
TEST(CssomComputed, AChangeOfACustomMediaDefinitionIsReportedToItsListeners) {
  Cs m("<!DOCTYPE html><html><head><style>@custom-media --wide (width > 0px);</style></head><body></body></html>");
  struct Heard {
    std::vector<bool> answers;
    static GMARK_CSS_Status hear(void * user, GMARK_CSSOM_Media_Query_List *, bool matches) {
      static_cast<Heard *>(user)->answers.push_back(matches);
      return GMARK_CSS_OK;
    }
  } wide, idle;
  GMARK_CSSOM_Media_Query_List * list = nullptr, * other = nullptr;
  ASSERT_EQ(gmark_cssom_match_media(m.d(), "(--wide)", 8, &list), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_match_media(m.d(), "(width > 0px)", 13, &other), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(list, Heard::hear, &wide), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_media_query_list_add_listener(other, Heard::hear, &idle), GMARK_CSS_OK);
  auto report = [&](GMARK_CSSOM_Outcome_Kind want) {
    GMARK_CSSOM_Outcome outcome;
    EXPECT_EQ(gmark_cssom_document_report_media_changes(m.d(), &outcome), GMARK_CSS_OK);
    EXPECT_EQ(outcome.kind, want);
  };
  report(GMARK_CSSOM_UNCHANGED);
  GMARK_CSSOM_Sheet * sh = m.sheet(m.el("style"));
  ASSERT_NE(sh, nullptr);
  EXPECT_EQ(insert_rule(sh, "@custom-media --wide false;", 1).st, GMARK_CSS_OK);
  bool matches = true;
  EXPECT_EQ(gmark_cssom_media_query_list_matches(list, &matches), GMARK_CSS_OK);
  EXPECT_FALSE(matches) << "matches is the answer of now";
  EXPECT_TRUE(wide.answers.empty()) << "a change is told where the rendering is updated";
  report(GMARK_CSSOM_CHANGED);
  EXPECT_EQ(wide.answers, std::vector<bool>({false}));
  report(GMARK_CSSOM_UNCHANGED);
  EXPECT_EQ(insert_rule(sh, "#a{color:orange}", 2).st, GMARK_CSS_OK);
  report(GMARK_CSSOM_UNCHANGED);
  EXPECT_EQ(delete_rule(sh, 1), GMARK_CSS_OK);
  report(GMARK_CSSOM_CHANGED);
  EXPECT_EQ(wide.answers, std::vector<bool>({false, true}));
  EXPECT_TRUE(idle.answers.empty()) << "a list that names no custom media changes with the conditions alone";
  gmark_cssom_media_query_list_release(list);
  gmark_cssom_media_query_list_release(other);
  gmark_cssom_sheet_release(sh);
}

/* The table looks first at what it gave the same property last. That answers only what is equal to it, and forgets when the table lets
   sets go: values that alternate, many more distinct values than the table holds before it sweeps (styles let go as they are read), and
   a value that comes back after them are each what was declared, and equal ones are one copy. */
TEST(CssomComputed, SharingFindsEqualValuesThatAlternateAndOutlivesTheSweeps) {
  const int distinct = 1500;
  std::string html = "<!DOCTYPE html><html><body><p style=\"margin-left: 7px\">x</p><p style=\"margin-left: 9px\">x</p>"
                     "<p style=\"margin-left: 7px\">x</p><p style=\"margin-left: 9px\">x</p>";
  for (int i = 0; i < distinct; i++) {
    html += "<p style=\"margin-left: " + std::to_string(100 + i) + "px\">x</p>";
  }
  html += "<p style=\"margin-left: 7px\">x</p></body></html>";
  gv::CountingAllocator counted;
  const GMARK_CSS_Property_Id margin = gmark_css_registry_find_property(R(), "margin-left", 11);
  {
    Cs m(html, nullptr, &counted.alloc);
    const std::vector<GMARK_Tree_Node *> p = m.page->all("p");
    ASSERT_EQ(p.size(), static_cast<size_t>(distinct + 5));
    auto read = [&](GMARK_Tree_Node * e) {
      GMARK_CSS_Computed_Style * style = nullptr;
      EXPECT_EQ(gmark_cssom_document_computed_style(m.d(), gmark_css_markup_handle(e), nullptr, 0, &style), GMARK_CSS_OK);
      return style;
    };
    std::vector<GMARK_CSS_Computed_Style *> first;
    for (int i = 0; i < 4; i++) {
      first.push_back(read(p[i]));
      ASSERT_NE(first.back(), nullptr);
      EXPECT_EQ(gmark_css_computed_root(first.back(), margin)->number, i % 2 ? 9.0 : 7.0);
    }
    EXPECT_EQ(gmark_css_computed_root(first[0], margin), gmark_css_computed_root(first[2], margin));
    EXPECT_EQ(gmark_css_computed_root(first[1], margin), gmark_css_computed_root(first[3], margin));
    EXPECT_NE(gmark_css_computed_root(first[0], margin), gmark_css_computed_root(first[1], margin));
    for (int i = 0; i < distinct; i++) {
      GMARK_CSS_Computed_Style * s = read(p[4 + i]);
      ASSERT_NE(s, nullptr);
      ASSERT_EQ(gmark_css_computed_root(s, margin)->number, 100.0 + i);
      gmark_css_computed_free(s);
    }
    GMARK_CSS_Computed_Style * last = read(p.back());
    ASSERT_NE(last, nullptr);
    EXPECT_EQ(gmark_css_computed_root(last, margin)->number, 7.0);
    EXPECT_EQ(gmark_css_computed_root(last, margin), gmark_css_computed_root(first[0], margin));
    gmark_css_computed_free(last);
    for (GMARK_CSS_Computed_Style * s : first) {
      gmark_css_computed_free(s);
    }
  }
  EXPECT_TRUE(counted.live.empty());
}
