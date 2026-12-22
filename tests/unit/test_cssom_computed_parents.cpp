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
 * Computed styles made from parents the caller gives (gmark_cssom_document_computed_style_with_parents(), css_cssom_computed.h), for the two places CSS Pseudo-Elements 4 has a box inherit
 * from something other than its parent in the element tree: the parts of boxes on a first formatted line, and a `::first-letter` whose letter is inside an inline box.
 */

#include <string>

#include <gtest/gtest.h>

#include "../cssom_computed_test_support.h"
#include "../tree_test_support.h"

using namespace cc;

namespace {

/// A style that releases itself.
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

GMARK_CSS_Property_Id id_of(const char * property) {
  return gmark_css_registry_find_property(R(), property, std::strlen(property));
}

/// A longhand of a style as text.
std::string of(const Style & style, const char * property) {
  if (!style.s) {
    return "<no style>";
  }
  const GMARK_CSS_Value * root = gmark_css_computed_root(style.s, id_of(property));
  char * text = nullptr;
  size_t n = 0;
  if (!root || gmark_css_serialize_value_buffer(root, nullptr, &text, &n) != GMARK_CSS_OK) {
    return "<no value>";
  }
  const std::string out(text, n);
  gmark_css_serialize_buffer_free(nullptr, text);
  return out;
}

/// A custom property of a style as text, "-" where it has none.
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

struct Page {
  Cs m;
  explicit Page(const std::string & css, const std::string & body, const std::function<void(GMARK_CSSOM_Config &)> & tweak = nullptr)
      : m("<!DOCTYPE html><html><head><style id=s>" + css + "</style></head><body>" + body + "</body></html>", tweak) {
  }
  Style read(const char * selector, const char * pseudo = nullptr) {
    Style out;
    EXPECT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle(selector), pseudo, pseudo ? std::strlen(pseudo) : 0, &out.s), GMARK_CSS_OK) << selector;
    return out;
  }
  Style with(const char * selector, const char * pseudo, const Style * parent, const Style * line, GMARK_CSS_Status want = GMARK_CSS_OK) {
    Style out;
    EXPECT_EQ(gmark_cssom_document_computed_style_with_parents(m.d(), m.handle(selector), pseudo, pseudo ? std::strlen(pseudo) : 0, parent ? parent->s : nullptr, line ? line->s : nullptr, &out.s), want)
        << selector << " " << (pseudo ? pseudo : "");
    return out;
  }
  uint64_t doc_version() {
    uint64_t v = 0;
    EXPECT_EQ(gmark_cssom_document_computed_style_document_version(m.d(), &v), GMARK_CSS_OK);
    return v;
  }
};

const char * kBlock = "<div id=p><span id=a>a <em id=b>b</em></span></div>";

/* css-pseudo-4: "the fragment of a child that occurs on the first line inherits any standard inherited properties ... from the ::first-line pseudo-element. For all other properties,
   including all custom properties, inheritance is from the non-pseudo parent." */
TEST(CssomComputedParents, AChildOnTheFirstLineInheritsFromTheLineAndTheRestFromItsParent) {
  Page p("#p { color: rgb(1, 1, 1); font-size: 10px; background-color: rgb(2, 2, 2); --c: block }"
         "#p::first-line { color: rgb(3, 3, 3); font-size: 20px; font-weight: 700; background-color: rgb(4, 4, 4); --c: line; text-transform: uppercase }"
         "#a { margin-left: 2em; width: inherit; background-color: inherit }",
      kBlock);
  const Style line = p.read("#p", "::first-line");
  const Style a = p.with("#a", nullptr, nullptr, &line);
  EXPECT_EQ(of(a, "color"), "rgb(3, 3, 3)");
  EXPECT_EQ(of(a, "font-size"), "20px");
  EXPECT_EQ(of(a, "font-weight"), "700");
  EXPECT_EQ(of(a, "text-transform"), "uppercase");
  EXPECT_EQ(of(a, "margin-left"), "40px") << "an em of the element's own font size, which on this line is the line's";
  EXPECT_EQ(of(a, "background-color"), "rgb(2, 2, 2)") << "inherit of a property that is not inherited: the block's, not the pseudo-element's";
  EXPECT_EQ(custom(a, "--c"), "block");
  const Style b = p.with("#b", nullptr, nullptr, &a);
  EXPECT_EQ(of(b, "color"), "rgb(3, 3, 3)") << "and down";
  EXPECT_EQ(of(b, "font-size"), "20px");
  const Style normal = p.read("#a");
  EXPECT_EQ(of(normal, "color"), "rgb(1, 1, 1)") << "the part off the line, and the cache, are as before";
  EXPECT_EQ(of(normal, "font-size"), "10px");
  EXPECT_EQ(of(normal, "margin-left"), "20px");
}

TEST(CssomComputedParents, TheElementsOwnDeclarationsWinAndRelativeOnesAreOfTheLine) {
  Page p("#p { font-size: 10px; font-weight: 300; line-height: 1 }"
         "#p::first-line { font-size: 20px; font-weight: 600; line-height: 30px; color: rgb(3, 3, 3) }"
         "#a { font-size: 150%; font-weight: bolder; letter-spacing: 1lh; word-spacing: 1em; border-top: 1em solid }"
         "#b { font-size: 2lh; color: rgb(9, 9, 9); --u: var(--v); --v: set }",
      kBlock);
  const Style line = p.read("#p", "::first-line");
  const Style a = p.with("#a", nullptr, nullptr, &line);
  EXPECT_EQ(of(a, "font-size"), "30px") << "a percentage of the line's size";
  EXPECT_EQ(of(a, "font-weight"), "900") << "bolder than the line's 600";
  EXPECT_EQ(of(a, "letter-spacing"), "30px");
  EXPECT_EQ(of(a, "word-spacing"), "30px");
  EXPECT_EQ(of(a, "border-top-color"), "currentcolor");
  const GMARK_CSS_Value_Set * used = nullptr;
  ASSERT_EQ(gmark_css_computed_used_color(a.s, &used), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_value_set_root(used)->kind, GMARK_CSS_VAL_COLOR);
  const Style b = p.with("#b", nullptr, nullptr, &a);
  EXPECT_EQ(of(b, "font-size"), "60px") << "lh in font-size is the parent's line height as it is on the line";
  EXPECT_EQ(of(b, "color"), "rgb(9, 9, 9)");
  EXPECT_EQ(custom(b, "--u"), "set");
}

/* "except the properties excluded above": writing-mode, direction, text-orientation. */
TEST(CssomComputedParents, TheFlowComesFromTheNonPseudoParent) {
  Page p("#p { direction: rtl; writing-mode: vertical-rl; text-orientation: upright } #q { color: red }", std::string(kBlock) + "<div id=q></div>");
  const Style other = p.read("#q");
  ASSERT_EQ(of(other, "direction"), "ltr");
  const Style a = p.with("#a", nullptr, nullptr, &other);   /* a line parent whose flow differs, which no real first line has */
  EXPECT_EQ(of(a, "direction"), "rtl");
  EXPECT_EQ(of(a, "writing-mode"), "vertical-rl");
  EXPECT_EQ(of(a, "text-orientation"), "upright");
  EXPECT_EQ(gmark_css_computed_flow(a.s).direction, GMARK_CSS_DIRECTION_RTL);
}

/* "When a first formatted line is represented by multiple ::first-line pseudo-elements, they are nested in the same order as their originating elements", inside the innermost block: the
   example is <P><DIV::first-line><P::first-line>. So on the line #d::first-line is inside #p and takes from it what it does not set, and #p::first-line is inside that. */
const char * kNested = "<div id=d><div id=m><p id=p><span id=k>t</span></p></div></div>";

/// The ::first-line stack of #p and its ancestor #d, and what is on the line.
struct Nest {
  Style block, outer, inner;
  explicit Nest(Page & p) : block(p.read("#p")), outer(p.with("#d", "::first-line", &block, nullptr)), inner(p.with("#p", "::first-line", nullptr, &outer)) {
  }
};

struct Levels {
  const char * property;
  const char * base;      ///< Inherited by everything from body.
  const char * ancestor;  ///< Declared by #d::first-line.
  const char * element;   ///< Declared by #p.
  const char * own;       ///< Declared by #p::first-line.
};

TEST(CssomComputedParents, NestedFirstLinesForEveryCombinationOfWhatSetsAProperty) {
  const Levels table[] = {
      {"color", "rgb(0, 0, 0)", "rgb(1, 1, 1)", "rgb(2, 2, 2)", "rgb(3, 3, 3)"},
      {"line-height", "40px", "60px", "80px", "100px"},
      {"font-size", "20px", "24px", "28px", "32px"},
  };
  for (const Levels & t : table) {
    for (int bits = 0; bits < 8; bits++) {
      const bool ancestor = bits & 4, element = bits & 2, own = bits & 1;
      const auto decl = [&](bool set, const char * value) { return set ? std::string(t.property) + ": " + value : std::string(); };
      /* both pseudo-elements have a rule whether or not it sets the property */
      Page p("body { " + decl(true, t.base) + " } #d::first-line { text-transform: none; " + decl(ancestor, t.ancestor) + " } #p { " + decl(element, t.element)
              + " } #p::first-line { text-transform: none; " + decl(own, t.own) + " }",
          kNested);
      const Nest n(p);
      const char * on_line = own ? t.own : ancestor ? t.ancestor : element ? t.element : t.base;
      const std::string what = std::string(t.property) + " ancestor " + std::to_string(ancestor) + " element " + std::to_string(element) + " own " + std::to_string(own);
      EXPECT_EQ(of(n.outer, t.property), ancestor ? t.ancestor : element ? t.element : t.base) << what;
      EXPECT_EQ(of(n.inner, t.property), on_line) << what;
      EXPECT_EQ(of(p.with("#k", nullptr, nullptr, &n.inner), t.property), on_line) << what << ": a child on the line";
      EXPECT_EQ(of(n.block, t.property), element ? t.element : t.base) << what << ": off the line";
    }
  }
}

TEST(CssomComputedParents, AnInnerBlockWithNoFirstLineRulesTakesTheAncestorsLine) {
  /* as web-platform-tests first-line-on-ancestor-block: an element between the two blocks has a color of its own, and the line has the ancestor's */
  Page p("#d::first-line { color: rgb(1, 1, 1); background-color: rgb(4, 4, 4) } #m { color: rgb(2, 2, 2); letter-spacing: 7px }", kNested);
  const Nest n(p);
  EXPECT_EQ(of(n.block, "color"), "rgb(2, 2, 2)");
  EXPECT_EQ(of(n.inner, "color"), "rgb(1, 1, 1)");
  EXPECT_EQ(of(n.inner, "letter-spacing"), "7px") << "what the ancestor's rules leave alone is the inner block's";
  EXPECT_EQ(of(n.outer, "background-color"), "rgb(4, 4, 4)") << "its own box";
  EXPECT_EQ(of(n.inner, "background-color"), "rgba(0, 0, 0, 0)");
  EXPECT_EQ(of(p.with("#k", nullptr, nullptr, &n.inner), "color"), "rgb(1, 1, 1)");
}

TEST(CssomComputedParents, AnAncestorsFirstLineIsRelativeToTheInnerBlock) {
  Page p("#d { font-size: 10px; color: rgb(8, 8, 8); --c: rgb(9, 9, 9) } #p { font-size: 30px; color: rgb(2, 2, 2); --c: rgb(3, 3, 3) }"
         "#d::first-line { font-size: 2em; color: inherit; border-top-color: var(--c); background-color: var(--c) } #p::first-line { font-size: 150%; text-decoration-color: var(--c) }"
         "#k { font-size: 2em; color: var(--c) }",
      kNested);
  const Nest n(p);
  EXPECT_EQ(of(n.outer, "font-size"), "60px") << "2em of the box it is in, which is #p";
  EXPECT_EQ(of(n.outer, "color"), "rgb(2, 2, 2)") << "inherit";
  EXPECT_EQ(of(n.outer, "background-color"), "rgb(3, 3, 3)") << "custom properties of the non-pseudo parent";
  EXPECT_EQ(of(n.inner, "font-size"), "90px");
  EXPECT_EQ(of(n.inner, "text-decoration-color"), "rgb(3, 3, 3)");
  const Style span = p.with("#k", nullptr, nullptr, &n.inner);
  EXPECT_EQ(of(span, "font-size"), "180px");
  EXPECT_EQ(of(span, "color"), "rgb(3, 3, 3)") ;
}

TEST(CssomComputedParents, ThreeFirstLinesAndAGeneratedBox) {
  Page p("#d::first-line { color: rgb(5, 5, 5); font-size: 30px; letter-spacing: 1px } #m::first-line { font-size: 200%; letter-spacing: 2px } #p { color: rgb(6, 6, 6); word-spacing: 4px }"
         "#p::first-line { font-size: 150% } #p::before { content: 'x' }",
      kNested);
  const Style block = p.read("#p");
  const Style first = p.with("#d", "::first-line", &block, nullptr);
  const Style second = p.with("#m", "::first-line", &block, &first);
  const Style root = p.with("#p", "::first-line", nullptr, &second);
  EXPECT_EQ(of(root, "color"), "rgb(5, 5, 5)");
  EXPECT_EQ(of(root, "font-size"), "90px");
  EXPECT_EQ(of(root, "letter-spacing"), "2px");
  EXPECT_EQ(of(root, "word-spacing"), "4px");
  const Style before = p.with("#p", "::before", nullptr, &root);
  EXPECT_EQ(of(before, "color"), "rgb(5, 5, 5)") << "a generated box on the line inherits like a child";
  EXPECT_EQ(of(before, "content"), "\"x\"");
  /* an ancestor with no ::first-line rules changes nothing that the next one inherits */
  Page q("#d::first-line { color: rgb(5, 5, 5) } #p { word-spacing: 4px }", kNested);
  const Style b = q.read("#p");
  const Style outer = q.with("#d", "::first-line", &b, nullptr);
  const Style skipped = q.with("#m", "::first-line", &b, &outer);
  for (const char * property : {"color", "word-spacing", "font-size", "line-height"}) {
    EXPECT_EQ(of(q.with("#p", "::first-line", nullptr, &skipped), property), of(q.with("#p", "::first-line", nullptr, &outer), property)) << property;
  }
}

/* "When a first-letter text is represented by multiple ::first-letter pseudo-elements, they are nested in the same order as their originating elements", and they are inside every
   ::first-line. */
TEST(CssomComputedParents, NestedFirstLettersForEveryCombinationOfWhatSetsAProperty) {
  const Levels table[] = {
      {"color", "rgb(0, 0, 0)", "rgb(1, 1, 1)", "rgb(2, 2, 2)", "rgb(3, 3, 3)"},
      {"font-size", "20px", "24px", "28px", "32px"},
  };
  for (const Levels & t : table) {
    for (int bits = 0; bits < 8; bits++) {
      const bool ancestor = bits & 4, element = bits & 2, own = bits & 1;
      const auto decl = [&](bool set, const char * value) { return set ? std::string(t.property) + ": " + value : std::string(); };
      Page p("body { " + decl(true, t.base) + " } #d::first-letter { text-transform: none; " + decl(ancestor, t.ancestor) + " } #p { " + decl(element, t.element)
              + " } #p::first-letter { text-transform: none; " + decl(own, t.own) + " }",
          kNested);
      const Style block = p.read("#p");
      const Style outer = p.with("#d", "::first-letter", &block, nullptr);
      const Style inner = p.with("#p", "::first-letter", &outer, nullptr);
      EXPECT_EQ(of(inner, t.property), own ? t.own : ancestor ? t.ancestor : element ? t.element : t.base) << t.property << " " << bits;
    }
  }
}

TEST(CssomComputedParents, NestedFirstLettersInsideNestedFirstLinesAndAnInlineBox) {
  Page p("#d::first-line { color: rgb(1, 1, 1); letter-spacing: 1px; word-spacing: 1px } #p::first-line { word-spacing: 2px; text-indent: 0 }"
         "#d::first-letter { font-size: 2em; word-spacing: 3px; margin-left: 5px; --l: outer } #p::first-letter { font-size: 2em; margin-left: inherit }"
         "#p { font-size: 40px; --c: block } #k { font-size: 10px; text-transform: lowercase }",
      kNested);
  const Nest n(p);
  const Style span = p.read("#k");
  const Style span_on_line = p.with("#k", nullptr, nullptr, &n.inner);
  const Style outer = p.with("#d", "::first-letter", &span, &span_on_line);
  const Style letter = p.with("#p", "::first-letter", &outer, nullptr);
  EXPECT_EQ(of(letter, "color"), "rgb(1, 1, 1)") << "from the ancestor's line, through the span";
  EXPECT_EQ(of(letter, "letter-spacing"), "1px");
  EXPECT_EQ(of(letter, "text-transform"), "lowercase");
  EXPECT_EQ(of(letter, "word-spacing"), "3px") << "a letter is inside the lines, so its declarations win over them";
  EXPECT_EQ(of(letter, "font-size"), "40px") << "twice twice the span's";
  EXPECT_EQ(of(letter, "margin-left"), "5px") << "inherit: the letter around it";
  EXPECT_EQ(custom(letter, "--c"), "block");
  EXPECT_EQ(custom(letter, "--l"), "outer");
}

/* css-pseudo-4: the ::first-letter is "wrapped immediately around the first-letter text it represents, even if that text is in a descendant ... Inheritance behaves accordingly", and it
   "inherits (potentially indirectly) from ::first-line, the same as any inline box on the same line". */
TEST(CssomComputedParents, AFirstLetterInsideAnInlineBoxInheritsFromThatBox) {
  Page p("#p { color: rgb(1, 1, 1); font-size: 10px } #p::first-line { letter-spacing: 3px } #p::first-letter { font-size: 3em; margin-left: inherit; word-spacing: var(--i) }"
         "#a { color: rgb(7, 7, 7); font-size: 20px; margin-left: 4px; --i: 9px }",
      kBlock);
  const Style natural = p.read("#p", "::first-letter");
  EXPECT_EQ(of(natural, "font-size"), "30px");
  const Style span = p.read("#a");
  const Style letter = p.with("#p", "::first-letter", &span, nullptr);
  EXPECT_EQ(of(letter, "color"), "rgb(7, 7, 7)");
  EXPECT_EQ(of(letter, "font-size"), "60px");
  EXPECT_EQ(of(letter, "margin-left"), "4px");
  EXPECT_EQ(of(letter, "word-spacing"), "9px") << "custom properties of the box it is in";
  const Style line = p.read("#p", "::first-line");
  const Style span_on_line = p.with("#a", nullptr, nullptr, &line);
  const Style both = p.with("#p", "::first-letter", &span, &span_on_line);
  EXPECT_EQ(of(both, "letter-spacing"), "3px");
  EXPECT_EQ(of(both, "color"), "rgb(7, 7, 7)");
  EXPECT_EQ(of(both, "margin-left"), "4px");
}

TEST(CssomComputedParents, AnAnimationIsSampledAgainstTheGivenParentsAndNoTransitionStarts) {
  Layout lay;
  lay.timeline = true;
  lay.now = 500;
  Page p("@keyframes k { from { word-spacing: 1em; color: inherit } to { word-spacing: 3em; color: inherit } }"
         "#p { font-size: 10px; color: rgb(1, 1, 1) } #p::first-line { font-size: 20px; color: rgb(3, 3, 3) } #a { animation: k 1s linear; transition: all 1s }",
      kBlock, [&](GMARK_CSSOM_Config & c) { lay.install(c); });
  const Style line = p.read("#p", "::first-line");
  EXPECT_EQ(of(p.read("#a"), "word-spacing"), "20px");
  const Style a = p.with("#a", nullptr, nullptr, &line);
  EXPECT_EQ(of(a, "word-spacing"), "40px");
  EXPECT_EQ(of(a, "color"), "rgb(3, 3, 3)");
}

TEST(CssomComputedParents, AnAssumedMetricIsMarkedThroughTheGivenParents) {
  Page p("#p::first-line { text-indent: 0; letter-spacing: 1ex } #a { word-spacing: 1ch }", kBlock);
  const Style line = p.read("#p", "::first-line");
  const Style a = p.with("#a", nullptr, nullptr, &line);
  EXPECT_EQ(gmark_css_computed_assumed(a.s, id_of("letter-spacing")), (uint32_t)GMARK_CSS_ASSUMED_EX);
  EXPECT_EQ(gmark_css_computed_assumed(a.s, id_of("word-spacing")), (uint32_t)GMARK_CSS_ASSUMED_CH);
  EXPECT_EQ(gmark_css_computed_assumed(p.read("#a").s, id_of("letter-spacing")), 0u);
}

TEST(CssomComputedParents, NothingIsCachedAndTheDocumentVersionIsTheOneThatInvalidates) {
  Page p("#p::first-line { color: rgb(3, 3, 3) } #p.x::first-line { color: rgb(8, 8, 8) }", kBlock);
  Style line = p.read("#p", "::first-line");
  const uint64_t v = p.doc_version();
  const GMARK_CSSOM_Counters before = p.m.dc();
  const Style once = p.with("#b", nullptr, nullptr, &line);
  const Style twice = p.with("#b", nullptr, nullptr, &line);
  EXPECT_NE(once.s, twice.s);
  EXPECT_GE(p.m.dc().computed_computes, before.computed_computes + 2);
  EXPECT_EQ(p.doc_version(), v) << "a computation moves nothing";
  EXPECT_EQ(of(p.read("#b"), "color"), "canvastext") << "and the cache holds the style off the line";
  set_attr(p.m.el("#p"), "class", "x");
  EXPECT_NE(p.doc_version(), v);
  const Style again = p.read("#p", "::first-line");
  EXPECT_EQ(of(p.with("#b", nullptr, nullptr, &again), "color"), "rgb(8, 8, 8)");
}

/* The inherited properties of one style over another: what is not inherited keeps the value it was computed to, an em of the other font size included. */
TEST(CssomComputedParents, InheritedPropertiesOfOneStyleAndTheRestOfAnother) {
  Page p("#p { font-size: 10px; --c: block; writing-mode: vertical-rl }"
         "#p::first-line { color: rgb(3, 3, 3); font-size: 20px }"
         "#a { margin-left: 2em; border-top: 1em solid; letter-spacing: 1em; line-height: 2em; direction: rtl; --c: own }",
      kBlock);
  const Style line = p.read("#p", "::first-line"), off = p.read("#a"), on = p.with("#a", nullptr, nullptr, &line);
  Style made;
  ASSERT_EQ(gmark_css_computed_with_inherited(off.s, on.s, &made.s), GMARK_CSS_OK);
  EXPECT_EQ(of(made, "font-size"), "20px");
  EXPECT_EQ(of(made, "color"), "rgb(3, 3, 3)");
  EXPECT_EQ(of(made, "letter-spacing"), "20px");
  EXPECT_EQ(of(made, "line-height"), "40px");
  EXPECT_EQ(of(on, "margin-left"), "40px");
  EXPECT_EQ(of(made, "margin-left"), "20px");
  EXPECT_EQ(of(made, "border-top-width"), "10px");
  EXPECT_EQ(of(made, "writing-mode"), "vertical-rl");
  EXPECT_EQ(of(made, "direction"), "rtl");
  EXPECT_EQ(custom(made, "--c"), "own");
  EXPECT_EQ(gmark_css_computed_cascaded(made.s), nullptr);
  const GMARK_CSS_Value_Set * used = nullptr;
  const GMARK_CSS_Value_Set * want = nullptr;
  ASSERT_EQ(gmark_css_computed_used_color(made.s, &used), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_computed_used_color(on.s, &want), GMARK_CSS_OK);
  EXPECT_EQ(used, want);
  /* and it is a style like another to inherit from */
  const Style b = p.with("#b", nullptr, &made, nullptr);
  EXPECT_EQ(of(b, "font-size"), "20px");
  EXPECT_EQ(custom(b, "--c"), "own");

  GMARK_CSS_Computed_Style * kept = off.s;
  EXPECT_EQ(gmark_css_computed_with_inherited(nullptr, on.s, &kept), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_computed_with_inherited(off.s, nullptr, &kept), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_computed_with_inherited(off.s, on.s, nullptr), GMARK_CSS_E_INVALID);
  Page q("", kBlock);
  const Style other = q.read("#a");
  EXPECT_EQ(gmark_css_computed_with_inherited(off.s, other.s, &kept), GMARK_CSS_E_INVALID) << "of another context";
  EXPECT_EQ(kept, off.s) << "written only on success";
}

TEST(CssomComputedParents, WithInheritedEveryAllocationIsFailedInTurn) {
  size_t failed_runs = 0;
  for (size_t n = 1; n < 100; n++) {
    FaultAllocator fa;
    bool fired = false;
    {
      Cs m("<!DOCTYPE html><html><head><style>#p::first-line { letter-spacing: 1ex } #a { width: 1ex }</style></head><body>" + std::string(kBlock) + "</body></html>", nullptr, &fa.alloc);
      Style line, span;
      ASSERT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle("#p"), "::first-line", 12, &line.s), GMARK_CSS_OK);
      ASSERT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle("#a"), nullptr, 0, &span.s), GMARK_CSS_OK);
      GMARK_CSS_Computed_Style * out = nullptr;
      fa.arm(n);
      const GMARK_CSS_Status st = gmark_css_computed_with_inherited(span.s, line.s, &out);
      fired = fa.failed;
      fa.disarm();
      if (st == GMARK_CSS_OK) {
        gmark_css_computed_free(out);
      }
      else {
        EXPECT_EQ(st, GMARK_CSS_E_OOM) << n;
        EXPECT_EQ(out, nullptr) << n;
        failed_runs++;
      }
    }
    EXPECT_TRUE(fa.live.empty() && !fa.bad_frees) << n;
    if (!fired) {
      break;
    }
  }
  EXPECT_GT(failed_runs, 0u);
}

TEST(CssomComputedParents, TheRefusals) {
  Page p("#a::selection { color: red } #p::before { content: 'x'; display: list-item }", kBlock);
  const Style block = p.read("#p");
  p.with("html", nullptr, &block, nullptr, GMARK_CSS_E_INVALID);
  p.with("html", nullptr, nullptr, &block, GMARK_CSS_E_INVALID);
  p.with("html", "::first-line", nullptr, &block);
  p.with("#a", "::selection", &block, nullptr, GMARK_CSS_E_INVALID);
  p.with("#a", "::selection", nullptr, &block, GMARK_CSS_E_INVALID);
  EXPECT_EQ(p.with("#a", "::nonsense", nullptr, &block).s, nullptr);
  const Style marker = p.with("#p", "::before::marker", nullptr, &block);
  EXPECT_NE(marker.s, nullptr) << "a chain takes the parents too";
  const Style none = p.with("#a", nullptr, nullptr, nullptr);
  EXPECT_EQ(none.s, p.read("#a").s) << "with no parent given the call is the cached read";
}

/* A style read before the registrations changed is of the context that was replaced: refused, and still the caller's to release. */
TEST(CssomComputedParents, AStyleOfAReplacedContextIsRefused) {
  Page p("#p { color: red }", kBlock);
  const Style old = p.read("#p");
  GMARK_CSSOM_Sheet * sheet = p.m.sheet(p.m.el("#s"));
  const char * rule = "@property --m { syntax: \"<number>\"; inherits: false; initial-value: 1 }";
  ASSERT_EQ(gmark_cssom_sheet_insert_rule(sheet, rule, std::strlen(rule), 0, nullptr, nullptr), GMARK_CSS_OK);
  gmark_cssom_sheet_release(sheet);
  p.with("#a", nullptr, &old, nullptr, GMARK_CSS_E_INVALID);
  p.with("#a", nullptr, nullptr, &old, GMARK_CSS_E_INVALID);
  const Style fresh = p.read("#p");
  p.with("#a", nullptr, &fresh, nullptr);
}

TEST(CssomComputedParents, EveryAllocationOfACallIsFailedInTurn) {
  /* a chain, an element and a pseudo-element, each with registered and marked values for the blend to take */
  const char * css = "@property --r { syntax: \"<length>\"; inherits: true; initial-value: 1px } #p::first-line { letter-spacing: 1ex; --r: 5px } #a { --r: 2px; --c: x }"
                     "#a::before { content: 'x'; display: list-item }";
  for (int what = 0; what < 3; what++) {
    size_t failed_runs = 0;
    for (size_t n = 1; n < 4000; n++) {
      FaultAllocator fa;
      bool fired = false;
      {
        Cs m("<!DOCTYPE html><html><head><style>" + std::string(css) + "</style></head><body>" + kBlock + "</body></html>", nullptr, &fa.alloc);
        Style line, span;
        ASSERT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle("#p"), "::first-line", 12, &line.s), GMARK_CSS_OK);
        ASSERT_EQ(gmark_cssom_document_computed_style(m.d(), m.handle("#a"), nullptr, 0, &span.s), GMARK_CSS_OK);
        const void * h = m.handle(what == 2 ? "#a" : "#b");
        const char * pseudo = what == 1 ? "::first-letter" : what == 2 ? "::before::marker" : nullptr;
        GMARK_CSS_Computed_Style * out = reinterpret_cast<GMARK_CSS_Computed_Style *>(0x1);
        fa.arm(n);
        const GMARK_CSS_Status st = gmark_cssom_document_computed_style_with_parents(m.d(), h, pseudo, pseudo ? std::strlen(pseudo) : 0, what == 1 ? span.s : nullptr, line.s, &out);
        fired = fa.failed;
        fa.disarm();
        if (st == GMARK_CSS_OK) {
          gmark_css_computed_free(out);
        }
        else {
          EXPECT_EQ(st, GMARK_CSS_E_OOM) << what << " at " << n;
          EXPECT_EQ(out, reinterpret_cast<GMARK_CSS_Computed_Style *>(0x1)) << "written only on success";
          failed_runs++;
        }
      }
      EXPECT_TRUE(fa.live.empty() && !fa.bad_frees) << what << " at " << n;
      if (!fired) {
        break;
      }
    }
    EXPECT_GT(failed_runs, 0u) << what;
  }
}

}  // namespace
