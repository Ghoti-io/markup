// SPDX-License-Identifier: LGPL-3.0-only
//
// Copyright (C) 2026 Corey Pennycuff
//
// This file is part of Ghoti.io Markup.
//
// Ghoti.io Markup is free software: you can redistribute it and/or modify it
// under the terms of the GNU Lesser General Public License version 3 as
// published by the Free Software Foundation.
//
// Ghoti.io Markup is distributed in the hope that it will be useful, but
// WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
// or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
// License for more details.
//
// You should have received a copy of the GNU Lesser General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.

/**
 * @file
 *
 * The legacy flexible box: the five `-webkit-box-*` properties of the Compatibility Standard and `-webkit-box-direction`, which no pinned text lists, the `display` values `-webkit-box`, `-webkit-inline-box`, `-webkit-flex` and
 * `-webkit-inline-flex`, and what a vertical box that clamps its lines computes to (CSS Overflow 4, `continue: -webkit-legacy`).
 *
 * The expected values are what Chromium 156 and Firefox 158 do (measured 2026-12-06); where the two differ the test says which is followed. The pin lists the five properties as names
 * alone and the Compatibility Standard's prose is not pinned. The display cases of a clamping box are those of web-platform-tests css/css-overflow/parsing/webkit-box-computed.html.
 */

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../css_compute_test_support.h"
#include "../css_registry_test_support.h"

using namespace cmp;
using reg::parse;

namespace {

struct Box {
  const char * name;
  std::vector<const char *> values;    ///< every keyword, or sample numbers
  const char * initial;
  const char * other;                  ///< a value that is not the initial one
  std::vector<const char *> invalid;   ///< among them every value of the flexbox or alignment property of a similar name
  GMARK_CSS_Animation animation;
};

const std::vector<Box> & boxes() {
  static const std::vector<Box> all = {
      {"-webkit-box-align", {"start", "end", "center", "baseline", "stretch"}, "stretch", "center",
          {"normal", "flex-start", "flex-end", "self-start", "first baseline", "safe center", "auto", "none", "left", "justify", "1", "start end"}, GMARK_CSS_ANIM_DISCRETE},
      {"-webkit-box-direction", {"normal", "reverse"}, "normal", "reverse", {"row-reverse", "column-reverse", "row", "inherit reverse", "auto", "none", "1", "normal reverse"},
          GMARK_CSS_ANIM_DISCRETE},
      {"-webkit-box-flex", {"0", "1", "2.5"}, "0", "2.5", {"-1", "-0.5", "auto", "none", "1px", "10%", "1 2", "center"}, GMARK_CSS_ANIM_BY_COMPUTED_VALUE},
      {"-webkit-box-ordinal-group", {"1", "2", "7"}, "1", "3", {"0", "-1", "1.5", "auto", "none", "1px", "1 2"}, GMARK_CSS_ANIM_DISCRETE},
      {"-webkit-box-orient", {"horizontal", "vertical", "inline-axis", "block-axis"}, "horizontal", "vertical",
          {"row", "column", "row-reverse", "column-reverse", "auto", "none", "normal", "1", "vertical horizontal"}, GMARK_CSS_ANIM_DISCRETE},
      {"-webkit-box-pack", {"start", "end", "center", "justify"}, "start", "justify",
          {"flex-start", "flex-end", "space-between", "space-around", "space-evenly", "normal", "stretch", "baseline", "left", "safe center", "1"}, GMARK_CSS_ANIM_DISCRETE},
  };
  return all;
}

std::string initial_of(const std::string & decls, const std::string & property) {
  Context ctx(R());
  Block cb(R(), decls);
  Style s;
  s.compute(ctx, &cb);
  bool out = false;
  const GMARK_CSS_Status st = gmark_css_computed_is_initial_status(s.s, find(R(), property), &out);
  return st != GMARK_CSS_OK ? std::string(gmark_css_status_string(st)) : out ? "t" : "f";
}

/// The styles of a chain of elements, each the child of the one before; the first is the root.
struct Chain {
  Context ctx{R()};
  std::vector<std::unique_ptr<Block>> blocks;
  std::vector<std::unique_ptr<Style>> styles;
  explicit Chain(const std::vector<std::string> & decls) {
    for (size_t i = 0; i < decls.size(); i++) {
      blocks.push_back(std::make_unique<Block>(R(), decls[i]));
      EXPECT_TRUE(blocks.back()->rejected.empty()) << decls[i];
      styles.push_back(std::make_unique<Style>());
      styles[i]->compute(ctx, blocks[i].get(), i ? styles[i - 1].get() : nullptr);
      EXPECT_EQ(styles[i]->status, GMARK_CSS_OK) << decls[i];
    }
  }
  const Style & last() const {
    return *styles.back();
  }
};

/// The computed `display` of an element declared `decls` that is not the root.
std::string display_of(const std::string & decls, const std::string & parent = "") {
  return Chain({"", parent, decls}).last().value("display");
}

bool vertical_box(const std::string & decls) {
  return gmark_css_computed_is_vertical_webkit_box(Chain({"", decls}).last().s);
}

// ---- the six properties ----------------------------------------------------------------------------------------------------------------

TEST(CssWebkitBox, EachIsALonghandOfItsOwnThatIsNotInheritedWithAGrammarAndAnInitialValue) {
  for (const Box & b : boxes()) {
    const GMARK_CSS_Property_Info i = reg::info(R(), b.name);
    ASSERT_NE(find(R(), b.name), 0u) << b.name;
    EXPECT_FALSE(i.flags & (GMARK_CSS_PROP_ALIAS | GMARK_CSS_PROP_SHORTHAND | GMARK_CSS_PROP_NO_GRAMMAR)) << b.name;
    EXPECT_EQ(gmark_css_registry_resolve_alias(R(), find(R(), b.name)), find(R(), b.name)) << b.name;
    EXPECT_EQ(i.inherited, GMARK_CSS_INHERIT_NO) << b.name;
    EXPECT_EQ(i.animation, b.animation) << b.name;
    ASSERT_NE(i.initial, nullptr) << b.name;
    EXPECT_STREQ(i.initial, b.initial) << b.name;
    GMARK_CSS_Grammar_State state;
    ASSERT_EQ(gmark_css_registry_property_state(R(), find(R(), b.name), &state, nullptr), GMARK_CSS_OK);
    EXPECT_EQ(state, GMARK_CSS_GRAMMAR_OK) << b.name;
  }
}

TEST(CssWebkitBox, EachParsesItsOwnValuesAndNoneOfThePropertyOfASimilarName) {
  for (const Box & b : boxes()) {
    for (const char * v : b.values) {
      EXPECT_EQ(parse(R(), b.name, v), std::string("valid:") + v) << b.name;
    }
    for (const char * v : b.invalid) {
      EXPECT_EQ(parse(R(), b.name, v), "invalid") << b.name << ": " << v;
    }
    for (const char * w : {"initial", "inherit", "unset", "revert", "revert-layer"}) {
      EXPECT_EQ(parse(R(), b.name, w), std::string("wide:") + w) << b.name;
    }
    EXPECT_EQ(parse(R(), b.name, "var(--x)"), "pending:var(--x)") << b.name;
    EXPECT_EQ(parse(R(), b.name, ""), "invalid") << b.name;
  }
  EXPECT_EQ(parse(R(), "-webkit-box-orient", "VERTICAL"), "valid:vertical");
  EXPECT_EQ(parse(R(), "-webkit-box-direction", "REVERSE"), "valid:reverse");
}

TEST(CssWebkitBox, TheComputedValueIsTheKeywordOrNumberAndAnAxisKeywordIsAPhysicalOne) {
  for (const Box & b : boxes()) {
    for (const char * v : b.values) {
      const std::string expect = std::string(v) == "inline-axis" ? "horizontal" : std::string(v) == "block-axis" ? "vertical" : v;
      EXPECT_EQ(computed("", std::string(b.name) + ": " + v, b.name), expect) << b.name << ": " << v;
    }
    EXPECT_EQ(computed("", "", b.name), b.initial) << b.name;
  }
  // whatever the writing mode, as in both browsers
  EXPECT_EQ(computed("", "writing-mode: vertical-rl; -webkit-box-orient: block-axis", "-webkit-box-orient"), "vertical");
  EXPECT_EQ(computed("", "writing-mode: vertical-rl; -webkit-box-orient: inline-axis", "-webkit-box-orient"), "horizontal");
}

TEST(CssWebkitBox, ANumberIsRoundedAndHeldToItsRangeAsACalculationIs) {
  EXPECT_EQ(computed("", "-webkit-box-flex: calc(1 + 0.5)", "-webkit-box-flex"), "1.5");
  EXPECT_EQ(computed("", "-webkit-box-flex: calc(-3)", "-webkit-box-flex"), "0") << "Firefox's range; Chromium takes a negative number";
  EXPECT_EQ(computed("", "-webkit-box-ordinal-group: calc(2.5)", "-webkit-box-ordinal-group"), "3");
  EXPECT_EQ(computed("", "-webkit-box-ordinal-group: calc(1.4)", "-webkit-box-ordinal-group"), "1");
  EXPECT_EQ(computed("", "-webkit-box-ordinal-group: calc(-3)", "-webkit-box-ordinal-group"), "1") << "the range begins at 1, as Chromium's";
}

TEST(CssWebkitBox, EachIsInitialExactlyWhenItsValueIsTheInitialOne) {
  for (const Box & b : boxes()) {
    const std::string n = b.name;
    EXPECT_EQ(initial_of("", n), "t") << n;
    EXPECT_EQ(initial_of(n + ": " + b.initial, n), "t") << n;
    EXPECT_EQ(initial_of(n + ": " + b.other, n), "f") << n;
    EXPECT_EQ(initial_of(n + ": " + b.other + "; " + n + ": initial", n), "t") << n;
    EXPECT_EQ(initial_of(n + ": " + b.other + "; all: initial", n), "t") << n << ": `all` resets it";
  }
  EXPECT_EQ(initial_of("-webkit-box-orient: inline-axis", "-webkit-box-orient"), "t") << "it computes to horizontal";
  EXPECT_EQ(initial_of("-webkit-box-orient: block-axis", "-webkit-box-orient"), "f");
}

TEST(CssWebkitBox, NoneIsInheritedAndInheritTakesTheParentsValue) {
  for (const Box & b : boxes()) {
    const std::string n = b.name;
    const std::string parent = n + ": " + b.other;
    EXPECT_EQ(computed(parent, "", n), b.initial) << n;
    EXPECT_EQ(computed(parent, n + ": unset", n), b.initial) << n;
    EXPECT_EQ(computed(parent, n + ": inherit", n), b.other) << n;
  }
}

TEST(CssWebkitBox, NoneIsTiedToTheFlexboxOrAlignmentPropertyOfASimilarName) {
  const std::string legacy = "-webkit-box-align: center; -webkit-box-direction: reverse; -webkit-box-flex: 2; -webkit-box-ordinal-group: 3; -webkit-box-orient: vertical; -webkit-box-pack: end";
  EXPECT_EQ(computed("", legacy, "align-items"), "normal");
  EXPECT_EQ(computed("", legacy, "flex-grow"), "0");
  EXPECT_EQ(computed("", legacy, "order"), "0");
  EXPECT_EQ(computed("", legacy, "flex-direction"), "row");
  EXPECT_EQ(computed("", legacy, "justify-content"), "normal");
  const std::string modern = "align-items: center; flex-grow: 2; order: 3; flex-direction: column; justify-content: flex-end";
  for (const Box & b : boxes()) {
    EXPECT_EQ(computed("", modern, b.name), b.initial) << b.name;
  }
}

TEST(CssWebkitBox, ADeclarationIsWrittenUnderItsOwnName) {
  const std::string text = "-webkit-box-orient: block-axis; -webkit-box-align: center; -webkit-box-flex: 1; -webkit-box-pack: justify; -webkit-box-ordinal-group: 2; -webkit-box-direction: reverse";
  Block b(R(), text);
  EXPECT_TRUE(b.rejected.empty());
  EXPECT_EQ(b.css(), text + ";") << "the specified keyword is kept: `block-axis` computes to `vertical` and is written as it was";
}

// ---- display ---------------------------------------------------------------------------------------------------------------------------

TEST(CssWebkitBox, DisplayTakesTheFourLegacyValuesAndNoneCombines) {
  for (const char * v : {"-webkit-box", "-webkit-inline-box", "-webkit-flex", "-webkit-inline-flex"}) {
    EXPECT_EQ(parse(R(), "display", v), std::string("valid:") + v);
    EXPECT_EQ(parse(R(), "display", std::string("block ") + v), "invalid") << v;
    EXPECT_EQ(parse(R(), "display", std::string(v) + " list-item"), "invalid") << v;
  }
  EXPECT_EQ(parse(R(), "display", "-WEBKIT-BOX"), "valid:-webkit-box");
  for (const char * v : {"-moz-box", "-moz-inline-box", "-webkit-grid", "-webkit-inline-block", "box", "inline-box", "-ms-flexbox"}) {
    EXPECT_EQ(parse(R(), "display", v), "invalid") << v;
  }
}

TEST(CssWebkitBox, TheLegacyBoxKeepsItsKeywordAndTheLegacyFlexValuesAreFlex) {
  EXPECT_EQ(display_of("display: -webkit-box"), "-webkit-box");
  EXPECT_EQ(display_of("display: -webkit-inline-box"), "-webkit-inline-box");
  EXPECT_EQ(display_of("display: -webkit-flex"), "flex");
  EXPECT_EQ(display_of("display: -webkit-inline-flex"), "inline-flex");
  EXPECT_EQ(initial_of("display: -webkit-box", "display"), "f");
}

TEST(CssWebkitBox, BlockificationMakesAnInlineBoxABox) {
  for (const char * how : {"float: left", "position: absolute", "position: fixed"}) {
    EXPECT_EQ(display_of(std::string("display: -webkit-box; ") + how), "-webkit-box") << how;
    EXPECT_EQ(display_of(std::string("display: -webkit-inline-box; ") + how), "-webkit-box") << how;
    EXPECT_EQ(display_of(std::string("display: -webkit-inline-flex; ") + how), "flex") << how;
  }
  EXPECT_EQ(display_of("display: -webkit-inline-box", "display: flex"), "-webkit-box") << "a flex item";
  EXPECT_EQ(display_of("display: -webkit-box", "display: grid"), "-webkit-box");
  EXPECT_EQ(root_computed("display: -webkit-inline-box", "display"), "-webkit-box") << "the root";
}

TEST(CssWebkitBox, TheChildrenOfALegacyBoxAreNotBlockifiedAndThoseOfALegacyFlexAre) {
  for (const char * parent : {"display: -webkit-box", "display: -webkit-inline-box"}) {
    EXPECT_EQ(display_of("display: inline", parent), "inline") << parent;
    EXPECT_EQ(display_of("display: inline-block", parent), "inline-block") << parent;
    EXPECT_EQ(display_of("display: inline-flex", parent), "inline-flex") << parent;
  }
  EXPECT_EQ(display_of("display: inline", "display: -webkit-flex"), "block");
  EXPECT_EQ(display_of("display: inline", "display: -webkit-inline-flex"), "block");
}

// ---- line clamping ---------------------------------------------------------------------------------------------------------------------

TEST(CssWebkitBox, AVerticalLegacyBoxThatContinuesOtherwiseThanNormalIsABlock) {
  struct Case {
    const char * decls;
    const char * display;
  };
  const std::string v = "-webkit-box-orient: vertical; ";
  // webkit-box-computed.html of web-platform-tests, with each way the library has to say `continue`
  for (const char * clamp : {"-webkit-line-clamp: 3", "line-clamp: 2", "line-clamp: auto", "continue: discard", "continue: collapse", "continue: -webkit-legacy"}) {
    EXPECT_EQ(display_of("display: -webkit-box; " + v + clamp), "flow-root") << clamp;
    EXPECT_EQ(display_of("display: -webkit-inline-box; " + v + clamp), "inline-block") << clamp;
    EXPECT_EQ(display_of("display: -webkit-box; -webkit-box-orient: block-axis; " + std::string(clamp)), "flow-root") << clamp;
    EXPECT_EQ(display_of("display: -webkit-box; " + std::string(clamp)), "-webkit-box") << clamp << ": horizontal";
    EXPECT_EQ(display_of("display: -webkit-box; -webkit-box-orient: horizontal; " + std::string(clamp)), "-webkit-box") << clamp;
    EXPECT_EQ(display_of("display: -webkit-box; -webkit-box-orient: inline-axis; " + std::string(clamp)), "-webkit-box") << clamp;
    EXPECT_EQ(display_of("display: -webkit-inline-box; " + std::string(clamp)), "-webkit-inline-box") << clamp;
    EXPECT_EQ(display_of("display: flex; " + v + clamp), "flex") << clamp;
    EXPECT_EQ(display_of("display: -webkit-flex; " + v + clamp), "flex") << clamp;
    EXPECT_EQ(display_of("display: inline-flex; " + v + clamp), "inline-flex") << clamp;
    EXPECT_EQ(display_of("display: block; " + v + clamp), "block") << clamp;
    EXPECT_EQ(display_of(v + clamp), "inline") << clamp;
  }
  for (const char * none : {"-webkit-line-clamp: none", "line-clamp: none", "continue: normal", "continue: overflow", "continue: paginate", "continue: fragments", ""}) {
    EXPECT_EQ(display_of("display: -webkit-box; " + v + none), "-webkit-box") << none;
    EXPECT_EQ(display_of("display: -webkit-inline-box; " + v + none), "-webkit-inline-box") << none;
  }
  // the order of the declarations does not matter, and a blockified box is `flow-root`, not `block`
  EXPECT_EQ(display_of("-webkit-line-clamp: 3; " + v + "display: -webkit-box"), "flow-root");
  for (const char * how : {"float: left", "position: absolute"}) {
    EXPECT_EQ(display_of("display: -webkit-inline-box; -webkit-line-clamp: 2; " + v + how), "flow-root") << how;
    EXPECT_EQ(display_of("display: -webkit-box; -webkit-line-clamp: 2; " + v + how), "flow-root") << how;
  }
  EXPECT_EQ(root_computed("display: -webkit-inline-box; -webkit-line-clamp: 2; " + v, "display"), "flow-root");
  // the writing mode does not make a horizontal box vertical
  EXPECT_EQ(display_of("display: -webkit-box; writing-mode: vertical-rl; -webkit-line-clamp: 2"), "-webkit-box");
  EXPECT_EQ(display_of("display: -webkit-inline-box; writing-mode: vertical-rl; -webkit-line-clamp: 2; " + v), "inline-block");
}

TEST(CssWebkitBox, WhatLayoutReadsOfAClampingBox) {
  const std::string decls = "display: -webkit-box; -webkit-box-orient: vertical; -webkit-line-clamp: 3";
  const Chain c({"", decls});
  EXPECT_EQ(c.last().value("display"), "flow-root");
  EXPECT_EQ(c.last().value("continue"), "-webkit-legacy");
  EXPECT_EQ(c.last().value("max-lines"), "3");
  EXPECT_EQ(c.last().value("block-ellipsis"), "ellipsis");
  EXPECT_EQ(c.last().value("-webkit-box-orient"), "vertical");
  EXPECT_TRUE(gmark_css_computed_is_vertical_webkit_box(c.last().s));
}

TEST(CssWebkitBox, AVerticalLegacyBoxIsSaidByTheSpecifiedDisplayAndNotByTheComputedOne) {
  const std::string v = "-webkit-box-orient: vertical; ";
  EXPECT_TRUE(vertical_box("display: -webkit-box; " + v));
  EXPECT_TRUE(vertical_box("display: -webkit-inline-box; " + v));
  EXPECT_TRUE(vertical_box("display: -webkit-box; -webkit-box-orient: block-axis"));
  EXPECT_TRUE(vertical_box("display: -webkit-inline-box; " + v + "-webkit-line-clamp: 2"));
  EXPECT_TRUE(vertical_box("display: -webkit-box; " + v + "continue: collapse"));
  EXPECT_FALSE(vertical_box("display: -webkit-box"));
  EXPECT_FALSE(vertical_box("display: -webkit-box; -webkit-line-clamp: 2"));
  EXPECT_FALSE(vertical_box("display: flex; " + v));
  EXPECT_FALSE(vertical_box("display: -webkit-flex; " + v + "-webkit-line-clamp: 2"));
  // web-platform-tests webkit-line-clamp-048: an author's `flow-root` is not the box that `-webkit-box` computes to, though both read the same
  EXPECT_FALSE(vertical_box("display: flow-root; " + v + "-webkit-line-clamp: 2"));
  EXPECT_FALSE(vertical_box("display: inline-block; " + v + "-webkit-line-clamp: 2"));
  EXPECT_FALSE(vertical_box(""));
  EXPECT_FALSE(gmark_css_computed_is_vertical_webkit_box(nullptr));
  // a child that inherits the computed `flow-root` is not one
  const Chain c({"", "display: -webkit-box; " + v + "-webkit-line-clamp: 2", "display: inherit; -webkit-box-orient: inherit; -webkit-line-clamp: inherit"});
  EXPECT_EQ(c.last().value("display"), "flow-root");
  EXPECT_FALSE(gmark_css_computed_is_vertical_webkit_box(c.last().s));
}

TEST(CssWebkitBox, TheDumpAndTheHashTellAClampingBoxFromAnAuthorsFlowRoot) {
  const std::string rest = "-webkit-box-orient: vertical; -webkit-line-clamp: 2";
  const Chain box({"", "display: -webkit-box; " + rest});
  const Chain root({"", "display: flow-root; " + rest});
  EXPECT_NE(box.last().dump(), root.last().dump());
  EXPECT_NE(box.last().dump().find("\n(vertical-webkit-box)\n"), std::string::npos);
  EXPECT_EQ(root.last().dump().find("(vertical-webkit-box)"), std::string::npos);
  unsigned char a[GMARK_CSS_COMPUTED_HASH_LENGTH], b[GMARK_CSS_COMPUTED_HASH_LENGTH];
  ASSERT_EQ(gmark_css_computed_hash(box.last().s, a), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_computed_hash(root.last().s, b), GMARK_CSS_OK);
  EXPECT_NE(std::memcmp(a, b, sizeof a), 0);
  // where the display says it, nothing is added
  EXPECT_EQ(Chain({"", "display: -webkit-box; -webkit-box-orient: vertical"}).last().dump().find("(vertical-webkit-box)"), std::string::npos);
}

// Not a matter of the legacy box alone, which is where it shows too: `inherit` takes the parent's computed value, and the element's own box adjusts it.
TEST(CssWebkitBox, AnInheritedDisplayOrFloatIsAdjustedForTheElementsOwnBox) {
  auto child = [](const std::string & parent, const std::string & decls, const char * property) { return Chain({"", parent, decls}).last().value(property); };
  for (const char * inherit : {"display: inherit", "all: inherit", "display: var(--none, inherit)"}) {
    EXPECT_EQ(child("display: inline", std::string(inherit), "display"), "inline") << inherit;
    EXPECT_EQ(child("display: inline", std::string(inherit) + "; float: left", "display"), "block") << inherit;
    EXPECT_EQ(child("display: inline", std::string(inherit) + "; position: absolute", "display"), "block") << inherit;
  }
  EXPECT_EQ(child("display: inline-table", "display: inherit; position: fixed", "display"), "table");
  EXPECT_EQ(child("display: contents", "display: inherit; float: left", "display"), "contents");
  EXPECT_EQ(root_computed("display: inherit", "display"), "block");
  EXPECT_EQ(child("float: left", "float: inherit", "float"), "left");
  EXPECT_EQ(child("float: left", "float: inherit; position: absolute", "float"), "none");
  EXPECT_EQ(child("float: right", "float: inherit; position: fixed; display: inherit", "float"), "none");
  // a legacy box taken from the parent clamps when the child's own orientation and `continue` say so
  const std::string clamp = "display: inherit; -webkit-box-orient: vertical; -webkit-line-clamp: 2";
  EXPECT_EQ(child("display: -webkit-box", clamp, "display"), "flow-root");
  EXPECT_EQ(child("display: -webkit-inline-box", clamp, "display"), "inline-block");
  EXPECT_TRUE(gmark_css_computed_is_vertical_webkit_box(Chain({"", "display: -webkit-box", clamp}).last().s));
  EXPECT_EQ(child("display: -webkit-box", "display: inherit", "display"), "-webkit-box");
  EXPECT_EQ(child("display: -webkit-inline-box", "display: inherit; float: left", "display"), "-webkit-box");
}

} // namespace
