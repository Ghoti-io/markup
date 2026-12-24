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
 * The container-query dependency report (css_condition.h, "What an element read of its containers"): the kind of each read, a failed condition and a memoized answer as reads, the
 * `cq*` units where they resolve to a length, the pseudo-elements and the flat tree, the order and thread independence of the set, and the differential that is the report's reason to
 * exist: recomputing only the reported elements after a change gives the styles that recomputing every element does.
 */

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <array>
#include <functional>
#include <map>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css.h>

#include "../css_container_reads_test_support.h"

using rd::Doc;
using rd::Lines;
using rd::Key;
using rd::Units;
using rd::kinds_of;
using rd::lines_text;
using rd::reads_anything;

namespace {

constexpr uint32_t READ_SIZE = GMARK_CSS_CONTAINER_READ_SIZE, READ_SCROLL = GMARK_CSS_CONTAINER_READ_SCROLL_STATE, READ_STYLE = GMARK_CSS_CONTAINER_READ_STYLE, READ_UNIT = GMARK_CSS_CONTAINER_READ_UNIT,
                  READ_ANCHORED = GMARK_CSS_CONTAINER_READ_ANCHORED, READ_UNNAMED = GMARK_CSS_CONTAINER_READ_UNNAMED;

/// A container `c` (a `size` container with a box) that holds the leaf `l`.
struct Basic {
  Doc d;
  int c = 0, l = 0;
  explicit Basic(const std::string & sheet, const std::string & container_style = "container-type: size; --v: 1") {
    c = d.add(0, "div", "c");
    l = d.add(c, "p", "l");
    d.own[c] = container_style;
    d.boxes[c] = {300, 200};
    d.pseudos.clear();
    d.sheets = {{sheet}};
    d.build();
    EXPECT_EQ(d.status, GMARK_CSS_OK);
    EXPECT_EQ(d.compute_all(), GMARK_CSS_OK) << d.last_detail;
  }
};

}  // namespace

// ---- what is a read ------------------------------------------------------------------------------------------------------------------------------------------------------------

TEST(CssContainerReads, AStyleQueryComparesAColorAsAColor) {
  /* Color 4, "Comparing <color> Values": "This comparison is used, for example, by style() container queries". */
  struct {
    const char * own;
    const char * query;
    bool equal;
  } const cases[] = {
      {"red", "rgb(255, 0, 0)", true},
      {"red", "color(srgb 1 0 0)", true},
      {"red", "color(srgb-linear 1 0 0)", true},
      {"red", "color(display-p3 0.91748756 0.20028681 0.13856059)", true},
      {"color(display-p3 1 1 1)", "white", true},
      {"#ff000080", "rgb(255 0 0 / 50%)", false},
      {"hsl(0 0% 50%)", "hsl(200 0% 50%)", true},
      {"white", "hwb(120 100% 0%)", true},
      {"oklch(50% 0 40)", "oklch(50% 0 200)", true},
      {"lch(50% 0.001 30)", "lch(50% 0.001 200)", true},
      {"lch(50% 30 0)", "lch(50% 30 360)", true},
      {"color(srgb none 0.5 0)", "color(srgb 0 0.5 0)", false},
      {"color(srgb none 0.5 0)", "color(srgb none 0.5 0)", true},
      {"oklch(50% 0 none)", "oklab(50% 0 0)", false},
      {"lab(50% 0 0)", "oklab(0.5 0 0)", false},
      {"black", "oklch(0 0 0)", true},
      {"black", "lab(0 0 0)", true},
      {"red", "blue", false},
  };
  for (const auto & t : cases) {
    for (int form = 0; form < 4; form++) {
      const std::string names[4] = {"--c", "background-color", "background-image", "--free"};
      const auto value = [&](const char * color) { return form == 2 ? "linear-gradient(" + std::string(color) + ", lime)" : std::string(color); };
      Doc d;
      const int c = d.add(0, "div", "c");
      const int leaf = d.add(c, "p", "leaf");
      d.properties = "@property --c { syntax: '<color>'; inherits: false; initial-value: lime }";
      d.own[c] = names[form] + ": " + value(t.own);
      d.sheets = {{"@container style(" + names[form] + ": " + value(t.query) + ") { #leaf { margin-top: 1px } }"}};
      d.build();
      ASSERT_EQ(d.status, GMARK_CSS_OK);
      ASSERT_EQ(d.compute_all(), GMARK_CSS_OK);
      const bool same = form < 3 ? t.equal : std::string(t.own) == t.query; /* a property of no type is its tokens */
      EXPECT_EQ(d.get(leaf, "margin-top") == "1px", same) << names[form] << ": " << t.own << " and " << t.query;
    }
  }
}

TEST(CssContainerReads, EachKindOfReadIsKeptApartFromTheOthers) {
  // The triggers differ: a size change makes size features and units stale, a scroll change the scroll-state, a style change the style queries (the plan's "kept apart by the kind of read").
  Basic size("@container (min-width: 100px) { #l { color: green } }");
  EXPECT_EQ(kinds_of(size.d.lines(), size.l, size.c), READ_SIZE) << lines_text(size.d.lines());
  Basic scroll("@container scroll-state(stuck: top) { #l { color: green } }", "container-type: scroll-state");
  scroll.d.scroll[scroll.c] = {};
  scroll.d.build();
  ASSERT_EQ(scroll.d.compute_all(), GMARK_CSS_OK);
  EXPECT_EQ(kinds_of(scroll.d.lines(), scroll.l, scroll.c), READ_SCROLL) << lines_text(scroll.d.lines());
  Basic style("@container style(--v: 1) { #l { color: green } }");
  EXPECT_EQ(kinds_of(style.d.lines(), style.l, style.c), READ_STYLE) << lines_text(style.d.lines());
  Basic unit("#l { width: 10cqw }");
  EXPECT_EQ(kinds_of(unit.d.lines(), unit.l, unit.c), READ_UNIT) << lines_text(unit.d.lines());
  EXPECT_EQ(unit.d.get(unit.l, "width"), "30px");
  Basic both("@container (min-width: 1px) and style(--v: 1) { #l { color: green } }");
  EXPECT_EQ(kinds_of(both.d.lines(), both.l, both.c), READ_SIZE | READ_STYLE) << "a condition of two kinds reads its container in both ways";
  Basic anchored("@container anchored(fallback: none) { #l { color: green } }", "container-type: anchored");
  EXPECT_EQ(kinds_of(anchored.d.lines(), anchored.l, anchored.c), READ_ANCHORED) << lines_text(anchored.d.lines());
  Basic joined("@container (min-width: 1px) { #l { color: green } } #l { width: 1cqw }");
  EXPECT_EQ(kinds_of(joined.d.lines(), joined.l, joined.c), READ_SIZE | READ_UNIT) << "one line for the element and the container, the kinds joined";
  EXPECT_EQ(joined.d.lines().size(), 1u);
}

TEST(CssContainerReads, AConditionThatFailedIsADependencyToo) {
  // The report is made at the read of the container, not at the match: `(min-width: 400px)` on a 300px container is false, and it depends on the size exactly as a true one does.
  Basic b("@container (min-width: 400px) { #l { color: green } }");
  EXPECT_NE(b.d.get(b.l, "color"), "rgb(0, 128, 0)");
  EXPECT_EQ(kinds_of(b.d.lines(), b.l, b.c), READ_SIZE) << lines_text(b.d.lines());
  Basic t("@container (min-width: 100px) { #l { color: green } }");
  EXPECT_EQ(t.d.get(t.l, "color"), "rgb(0, 128, 0)");
  EXPECT_EQ(kinds_of(t.d.lines(), t.l, t.c), READ_SIZE);
  Basic st("@container style(--v: 2) { #l { color: green } }");
  EXPECT_EQ(kinds_of(st.d.lines(), st.l, st.c), READ_STYLE) << "a style() that is false is a read of the container's style";
  Basic unknown_box("@container (min-width: 400px) { #l { color: green } }");
  unknown_box.d.boxes.clear();
  unknown_box.d.free_styles();
  gmark_css_condition_call_reset(&unknown_box.d.call);
  ASSERT_EQ(unknown_box.d.compute_all(), GMARK_CSS_OK);
  EXPECT_EQ(kinds_of(unknown_box.d.lines(), unknown_box.l, unknown_box.c), READ_SIZE) << "a container with no principal box answers unknown, and its size is still what the element reads";
}

TEST(CssContainerReads, AnElementAnsweredFromTheMemoReadsTheContainerToo) {
  // Elements after the first are answered from the call's memo of (container, condition): the read is noted where the container is read, so every one of them is in the report.
  Doc d;
  const int c = d.add(0, "div", "c");
  std::vector<int> leaves;
  for (int i = 0; i < 6; i++) {
    leaves.push_back(d.add(c, "p", "", {"x"}));
  }
  d.own[c] = "container-type: size";
  d.boxes[c] = {300, 200};
  d.sheets = {{".x { color: red } @container (min-width: 400px) { .x { color: green } }"}};
  d.build();
  ASSERT_EQ(d.compute_all(), GMARK_CSS_OK);
  for (int l : leaves) {
    EXPECT_EQ(kinds_of(d.lines(), l, c), READ_SIZE) << "leaf " << l << "\n" << lines_text(d.lines());
  }
  EXPECT_GT(d.call.container_hits + d.call.container_evaluations, 0u);
  EXPECT_EQ(d.call.container_evaluations, 1u) << "the first leaf evaluates the condition; the rest are answered from the memo";
}

TEST(CssContainerReads, NoContainerNoNamedContainerAndAnUnknownFeatureReadNothing) {
  // A container appearing or disappearing is a change of `container-type` or `container-name`: ordinary style invalidation, not this report.
  {
    Doc d;
    const int p = d.add(0, "div", "p");
    const int l = d.add(p, "p", "l");
    d.sheets = {{"@container (min-width: 1px) { #l { color: green } } @container style(--v: 1) and (min-width: 1px) { #l { color: green } }"}};
    d.build();
    ASSERT_EQ(d.compute_all(), GMARK_CSS_OK);
    EXPECT_FALSE(reads_anything(d.lines(), l)) << "no ancestor is a size container\n" << lines_text(d.lines());
  }
  {
    Doc d;
    const int c = d.add(0, "div", "c");
    const int l = d.add(c, "p", "l");
    d.own[c] = "container-type: size; container-name: b";
    d.boxes[c] = {300, 200};
    d.sheets = {{"@container a (min-width: 1px) { #l { color: green } }"}};
    d.build();
    ASSERT_EQ(d.compute_all(), GMARK_CSS_OK);
    EXPECT_FALSE(reads_anything(d.lines(), l)) << "the name filters the containers: none is called a\n" << lines_text(d.lines());
  }
  {
    Doc d;
    const int c = d.add(0, "div", "c");
    const int l = d.add(c, "p", "l");
    d.own[c] = "container-type: size";
    d.boxes[c] = {300, 200};
    d.sheets = {{"@container (asdf) { #l { color: green } } @container (width == 1px) { #l { color: green } } @container (min-width: 1px) { #m { color: green } }"}};
    d.build();
    ASSERT_EQ(d.compute_all(), GMARK_CSS_OK);
    EXPECT_FALSE(reads_anything(d.lines(), l)) << "an unknown feature selects no container; a rule whose selector does not match the element is not evaluated for it\n" << lines_text(d.lines());
  }
  {
    Doc d;
    const int c = d.add(0, "div", "c");
    const int l = d.add(c, "p", "l");
    d.own[c] = "container-type: size; container-name: a";
    d.boxes[c] = {300, 200};
    d.sheets = {{"@container a { #l { color: green } }"}};
    d.build();
    ASSERT_EQ(d.compute_all(), GMARK_CSS_OK);
    EXPECT_EQ(d.get(l, "color"), "rgb(0, 128, 0)");
    EXPECT_FALSE(reads_anything(d.lines(), l)) << "a name alone is true for a container of that name and reads nothing of it\n" << lines_text(d.lines());
  }
}

TEST(CssContainerReads, TheContainerIsNamedNotOnlyTheFact) {
  // Conditional 5, 5.4: the nearest ancestor that qualifies, and for a named query the nearest of that name: the report names the one the answer came from.
  Doc d;
  const int outer = d.add(0, "div", "outer");
  const int inner = d.add(outer, "div", "inner");
  const int l = d.add(inner, "p", "l");
  d.own[outer] = "container-type: size; container-name: a";
  d.own[inner] = "container-type: inline-size";
  d.boxes[outer] = {500, 300};
  d.boxes[inner] = {200, 100};
  d.sheets = {{"@container (min-width: 1px) { #l { color: green } } @container a (min-height: 1px) { #l { background-color: blue } }"}};
  d.build();
  ASSERT_EQ(d.compute_all(), GMARK_CSS_OK);
  EXPECT_EQ(kinds_of(d.lines(), l, inner), READ_SIZE);
  EXPECT_EQ(kinds_of(d.lines(), l, outer), READ_SIZE) << "the named query passes over the unnamed inner container\n" << lines_text(d.lines());
  EXPECT_EQ(d.lines().size(), 2u) << lines_text(d.lines());
}

TEST(CssContainerReads, ANestedConditionReadsTheContainerOfEachLevelAndAListEachOfItsConditions) {
  Doc d;
  const int outer = d.add(0, "div", "outer");
  const int inner = d.add(outer, "div", "inner");
  const int l = d.add(inner, "p", "l");
  d.own[outer] = "container-type: size; container-name: a";
  d.own[inner] = "container-type: size; container-name: b";
  d.boxes[outer] = {500, 300};
  d.boxes[inner] = {200, 100};
  d.sheets = {{"@container b (min-width: 1px) { @container a (min-width: 1px) { #l { color: green } } } @container a (min-width: 9000px), b (min-height: 9000px) { #l { margin-top: 1px } }"}};
  d.build();
  ASSERT_EQ(d.compute_all(), GMARK_CSS_OK);
  EXPECT_EQ(kinds_of(d.lines(), l, inner), READ_SIZE);
  EXPECT_EQ(kinds_of(d.lines(), l, outer), READ_SIZE);
  EXPECT_EQ(d.get(l, "color"), "rgb(0, 128, 0)");
  EXPECT_NE(d.get(l, "margin-top"), "1px") << "both conditions of the list are false, and each is a read of its own container";
}

// ---- the units ----------------------------------------------------------------------------------------------------------------------------------------------------------

TEST(CssContainerReads, AUnitIsAReadWhereItResolvesToALength) {
  // Values 4, 6.1.3: a `cq*` unit is relative to the query container for its axis. cqmin and cqmax ask both axes of one container: one line.
  Basic b("#l { width: 10cqw; height: 10cqh; margin-left: calc(5cqi + 1px); padding-left: 1cqmin; padding-top: 1cqmax }");
  EXPECT_EQ(b.d.get(b.l, "width"), "30px");
  EXPECT_EQ(b.d.get(b.l, "height"), "20px");
  EXPECT_EQ(kinds_of(b.d.lines(), b.l, b.c), READ_UNIT);
  EXPECT_EQ(b.d.lines().size(), 1u) << lines_text(b.d.lines());
}

TEST(CssContainerReads, ARegisteredLengthPropertyReadsWhereItIsComputedAndAnUnregisteredOneWhereItIsSubstituted) {
  // Constraint 4: a registered custom property of `<length>` syntax computes the unit at the element that declares it, and an element that inherits the computed length reads nothing; an
  // unregistered custom property keeps its tokens, and the elements that substitute it are the ones that read the container.
  Doc d;
  d.properties = "@property --len { syntax: '<length>'; inherits: false; initial-value: 0px } @property --ilen { syntax: '<length>'; inherits: true; initial-value: 0px }";
  const int c = d.add(0, "div", "c");
  const int a = d.add(c, "div", "a");       // declares --ilen (registered, inherited) and --raw (unregistered)
  const int b = d.add(a, "p", "b");         // inherits both, uses none
  const int u = d.add(a, "p", "u");         // substitutes --raw
  const int r = d.add(a, "p", "r");         // declares --len (registered)
  d.own[c] = "container-type: size";
  d.boxes[c] = {300, 200};
  d.sheets = {{"#a { --ilen: 10cqw; --raw: 10cqw } #u { margin-left: var(--raw) } #r { --len: 5cqh }"}};
  d.build();
  ASSERT_EQ(d.compute_all(), GMARK_CSS_OK) << d.last_detail;
  EXPECT_EQ(d.get_custom(a, "--ilen"), "30px");
  EXPECT_EQ(d.get_custom(b, "--ilen"), "30px") << "inherited as a computed length";
  EXPECT_EQ(d.get(u, "margin-left"), "30px");
  EXPECT_EQ(d.get_custom(r, "--len"), "10px");
  EXPECT_EQ(kinds_of(d.lines(), a, c), READ_UNIT) << "a registered <length> computes the unit where it is declared";
  EXPECT_FALSE(reads_anything(d.lines(), b)) << "an element that inherits a computed length reads nothing\n" << lines_text(d.lines());
  EXPECT_EQ(kinds_of(d.lines(), u, c), READ_UNIT) << "the element that substitutes an unregistered property reads";
  EXPECT_EQ(kinds_of(d.lines(), r, c), READ_UNIT);
  Doc e;
  e.properties.clear();
  const int ec = e.add(0, "div", "c");
  const int ea = e.add(ec, "div", "a");
  e.own[ec] = "container-type: size";
  e.boxes[ec] = {300, 200};
  e.sheets = {{"#a { --raw: 10cqw }"}};
  e.build();
  ASSERT_EQ(e.compute_all(), GMARK_CSS_OK);
  EXPECT_FALSE(reads_anything(e.lines(), ea)) << "an unregistered custom property keeps its tokens: the element that declares it reads nothing\n" << lines_text(e.lines());
}

TEST(CssContainerReads, AUnitWithNoContainerFallsBackToTheSmallViewportAndReadsNone) {
  // Values 4, 6.1.3: "If no eligible query container is available, then use the small viewport size for that axis". The container appearing is a change of container-type.
  Doc d;
  const int p = d.add(0, "div", "p");
  const int l = d.add(p, "p", "l");
  d.sheets = {{"#l { width: 10cqw }"}};
  d.build();
  ASSERT_EQ(d.compute_all(), GMARK_CSS_OK);
  EXPECT_EQ(d.get(l, "width"), "128px");
  EXPECT_FALSE(reads_anything(d.lines(), l)) << lines_text(d.lines());
  // an inline-size container does not accept the block axis: cqb passes it over, and with no other container the unit falls back
  Doc e;
  const int c = e.add(0, "div", "c");
  const int m = e.add(c, "p", "m");
  e.own[c] = "container-type: inline-size";
  e.boxes[c] = {300, 200};
  e.sheets = {{"#m { width: 10cqi; height: 10cqb }"}};
  e.build();
  ASSERT_EQ(e.compute_all(), GMARK_CSS_OK);
  EXPECT_EQ(e.get(m, "width"), "30px");
  EXPECT_EQ(e.get(m, "height"), "80px");
  EXPECT_EQ(kinds_of(e.lines(), m, c), READ_UNIT) << "the inline axis is read, the block axis is not a read of any container";
}

TEST(CssContainerReads, ASizeFeatureThatHasACqUnitReadsTheContainersOwnQueryContainerToo) {
  // `(min-width: 50cqw)` in a container query is relative to the query container *of the container*: the element depends on both, and an element answered from the memo reads both as well.
  Doc d;
  const int a = d.add(0, "div", "a");
  const int b = d.add(a, "div", "b");
  std::vector<int> leaves;
  for (int i = 0; i < 4; i++) {
    leaves.push_back(d.add(b, "p", "", {"x"}));
  }
  d.own[a] = "container-type: size";
  d.own[b] = "container-type: size";
  d.boxes[a] = {1000, 500};
  d.boxes[b] = {400, 200};
  d.sheets = {{".x { color: red } @container (min-width: 50cqw) { .x { color: green } }"}};
  d.build();
  ASSERT_EQ(d.compute_all(), GMARK_CSS_OK);
  for (int l : leaves) {
    EXPECT_EQ(kinds_of(d.lines(), l, b), READ_SIZE) << lines_text(d.lines());
    EXPECT_EQ(kinds_of(d.lines(), l, a), READ_UNIT) << "leaf " << l << " reads the outer container through the unit of the feature\n" << lines_text(d.lines());
  }
  EXPECT_EQ(d.get(leaves[0], "color"), "rgb(255, 0, 0)") << "400 is less than 500";
}

TEST(CssContainerReads, AStyleQueryWithAWideKeywordReadsTheContainersParentToo) {
  // Conditional 5, 6.2: a CSS-wide keyword is computed as if declared on the container, so the answer depends on the style of its parent; and so does an element answered from the memo.
  Doc d;
  const int p = d.add(0, "div", "p");
  const int c = d.add(p, "div", "c");
  std::vector<int> leaves;
  for (int i = 0; i < 3; i++) {
    leaves.push_back(d.add(c, "p", "", {"x"}));
  }
  d.own[p] = "color: blue";
  d.own[c] = "color: red; --v: 1";
  d.sheets = {{"@container style(color: inherit) { .x { margin-top: 1px } } @container style(--v: 1) { .x { margin-left: 1px } }"}};
  d.build();
  ASSERT_EQ(d.compute_all(), GMARK_CSS_OK);
  for (int l : leaves) {
    EXPECT_EQ(kinds_of(d.lines(), l, c), READ_STYLE);
    EXPECT_EQ(kinds_of(d.lines(), l, p), READ_STYLE) << "leaf " << l << "\n" << lines_text(d.lines());
  }
  Doc e;
  const int ep = e.add(0, "div", "p");
  const int ec = e.add(ep, "div", "c");
  const int el = e.add(ec, "p", "l");
  e.own[ec] = "--v: 1";
  e.sheets = {{"@container style(--v: 1) { #l { margin-left: 1px } }"}};
  e.build();
  ASSERT_EQ(e.compute_all(), GMARK_CSS_OK);
  EXPECT_EQ(kinds_of(e.lines(), el, ec), READ_STYLE);
  EXPECT_EQ(kinds_of(e.lines(), el, ep), 0u) << "without a CSS-wide keyword the parent is not read\n" << lines_text(e.lines());
}

// ---- pseudo-elements and the flat tree ---------------------------------------------------------------------------------------------------------------------------------

TEST(CssContainerReads, APseudoElementIsReportedOnItsElementOncePerPseudoElement) {
  // Constraint 5: reported on the element they belong to, per pseudo-element as compute keys them; the originating element is a candidate container of a pseudo-element.
  Doc d;
  const int o = d.add(0, "div", "o");
  const int c = d.add(o, "div", "c");
  d.own[o] = "container-type: size";
  d.own[c] = "container-type: inline-size";
  d.boxes[o] = {500, 300};
  d.boxes[c] = {100, 100};
  d.pseudos = {"::before", "::after"};
  d.sheets = {{"#c::before { content: 'x' } @container (min-width: 1px) { #c::before { color: green } } #c::after { content: 'x' } @container (min-height: 1px) { #c::after { color: green } } "
               "@container (min-width: 1px) { #c { background-color: blue } }"}};
  d.build();
  ASSERT_EQ(d.compute_all(), GMARK_CSS_OK);
  const Lines l = d.lines();
  EXPECT_EQ(kinds_of(l, c, c, "::before"), READ_SIZE) << "the container of ::before is its originating element\n" << lines_text(l);
  EXPECT_EQ(kinds_of(l, c, o, "::after"), READ_SIZE) << "an inline-size container does not accept a height feature: the outer size container is the one read\n" << lines_text(l);
  EXPECT_EQ(kinds_of(l, c, o, ""), READ_SIZE) << "an element is never its own container, and its own rule reads the outer one";
  EXPECT_EQ(kinds_of(l, c, c, ""), 0u);
  EXPECT_EQ(kinds_of(l, c, o, "::before"), 0u);
}

TEST(CssContainerReads, TheContainerOfAnElementIsFoundUpTheFlatTree) {
  // The flat-tree ancestors (the element interface's inheritance_parent) are the candidates, in the report as in the answer: a slotted element's container is in the shadow tree of its slot.
  for (const bool flat : {true, false}) {
    Doc d;
    d.flat = flat;
    const int h = d.add(0, "x-host");
    const int light = d.add(h, "i", "i");
    const int sc = d.t.attach_shadow(h);
    const int box = d.t.add_in_shadow(sc, "div", "box");
    const int slot = d.add(box, "slot");
    d.t.e[light].slot = slot;
    d.own[h] = "container-type: size";
    d.own[box] = "container-type: size";
    d.boxes[h] = {900, 900};
    d.boxes[box] = {100, 100};
    d.sheets = {{"@container (min-width: 1px) { #i { color: green } }"}};
    d.build();
    ASSERT_EQ(d.compute_all(), GMARK_CSS_OK);
    EXPECT_EQ(kinds_of(d.lines(), light, flat ? box : h), READ_SIZE) << "flat=" << flat << "\n" << lines_text(d.lines());
    EXPECT_EQ(kinds_of(d.lines(), light, flat ? h : box), 0u);
  }
}

TEST(CssContainerReads, ASlottedRuleOfAShadowTreeFindsItsContainerUpTheFlatTree) {
  Doc d;
  const int h = d.add(0, "x-host");
  const int light = d.add(h, "i", "i");
  const int sc = d.t.attach_shadow(h);
  const int box = d.t.add_in_shadow(sc, "div", "box");
  const int slot = d.add(box, "slot");
  d.t.e[light].slot = slot;
  d.own[h] = "container-type: size";
  d.own[box] = "container-type: size";
  d.boxes[h] = {900, 900};
  d.boxes[box] = {100, 100};
  d.sheets = {{"@container (min-width: 5000px) { x-host { margin-top: 1px } }"}, {"::slotted(i) { @container (min-width: 1px) { color: green } }", sc, 1}};
  d.build();
  ASSERT_EQ(d.compute_all(), GMARK_CSS_OK);
  EXPECT_EQ(d.get(light, "color"), "rgb(0, 128, 0)");
  EXPECT_EQ(kinds_of(d.lines(), light, box), READ_SIZE) << lines_text(d.lines());
  EXPECT_EQ(kinds_of(d.lines(), light, h), 0u);
}

// ---- the callbacks ---------------------------------------------------------------------------------------------------------------------------------------------------------

TEST(CssContainerReads, AContainerLengthCallbackThatIsNotTheLibrarysAnswerIsReportedAsReadingAnyContainer) {
  // A `container_size` callback is the caller's; one that never reaches gmark_css_container_environment_size() reads a container the library cannot name, and the element is reported as it.
  for (const Units mode : {Units::Helper, Units::HelperNoCall, Units::Custom}) {
    Doc d;
    d.units = mode;
    const int c = d.add(0, "div", "c");
    const int l = d.add(c, "p", "l");
    d.own[c] = "container-type: size";
    d.size_container[c] = true;
    d.boxes[c] = {300, 200};
    d.sheets = {{"#l { width: 10cqw }"}};
    d.build();
    ASSERT_EQ(d.compute_all(), GMARK_CSS_OK);
    EXPECT_EQ(d.get(l, "width"), "30px") << static_cast<int>(mode);
    const Lines lines = d.lines();
    if (mode == Units::Custom) {
      EXPECT_EQ(kinds_of(lines, l, -1), READ_UNIT | READ_UNNAMED) << lines_text(lines);
      EXPECT_EQ(kinds_of(lines, l, c), 0u);
      // every kind that was asked of any container reaches it, whatever the container
      size_t seen = 0;
      auto count = [](void * u, const GMARK_CSS_Container_Read *) { ++*static_cast<size_t *>(u); return true; };
      ASSERT_EQ(gmark_css_condition_call_visit_readers(&d.call, Doc::H(99), GMARK_CSS_CONTAINER_NO_PSEUDO, READ_UNIT, count, &seen), GMARK_CSS_OK);
      EXPECT_EQ(seen, 1u);
      seen = 0;
      ASSERT_EQ(gmark_css_condition_call_visit_readers(&d.call, Doc::H(99), GMARK_CSS_CONTAINER_NO_PSEUDO, READ_SIZE | READ_SCROLL, count, &seen), GMARK_CSS_OK);
      EXPECT_EQ(seen, 0u) << "the unnamed read is of the kinds it names";
    }
    else {
      EXPECT_EQ(kinds_of(lines, l, c), READ_UNIT) << "mode " << static_cast<int>(mode) << "\n" << lines_text(lines);
      EXPECT_EQ(kinds_of(lines, l, -1), 0u);
    }
  }
}

TEST(CssContainerReads, AContainerConditionOfAFunctionBodyIsReadByTheElementTheFunctionIsCalledOn) {
  // The body of a custom function may hold an `@container` rule, answered through the environment's `condition` callback for the element the function is called on.
  for (const Units mode : {Units::Helper, Units::HelperNoCall, Units::Custom}) {
    Doc d;
    d.units = mode;
    d.functions = "@function --f() { result: 1px; @container (min-width: 1px) { result: 2px } }";
    const int c = d.add(0, "div", "c");
    const int l = d.add(c, "p", "l");
    d.own[c] = "container-type: size";
    d.boxes[c] = {300, 200};
    d.sheets = {{"#l { margin-left: --f() }"}};
    d.build();
    ASSERT_EQ(d.compute_all(), GMARK_CSS_OK) << d.last_detail;
    const Lines lines = d.lines();
    if (mode == Units::Custom) {
      EXPECT_EQ(kinds_of(lines, l, -1) & READ_UNNAMED, READ_UNNAMED) << lines_text(lines);
      EXPECT_EQ(kinds_of(lines, l, -1) & (READ_SIZE | READ_SCROLL | READ_STYLE | READ_ANCHORED), READ_SIZE | READ_SCROLL | READ_STYLE | READ_ANCHORED) << "a condition callback of the caller may have read any kind";
    }
    else {
      EXPECT_EQ(d.get(l, "margin-left"), "2px") << static_cast<int>(mode);
      EXPECT_EQ(kinds_of(lines, l, c), READ_SIZE) << "mode " << static_cast<int>(mode) << "\n" << lines_text(lines);
    }
  }
}

TEST(CssContainerReads, ANamedStyleContainerFarAboveTheReaderIsReadByIt) {
  // A style() query with a name reads the named container, not the parent: its readers are not the children that a change of its style reaches by inheritance.
  Doc d;
  const int c = d.add(0, "div", "c");
  const int mid = d.add(c, "div", "mid");
  const int l = d.add(mid, "p", "l", {"x"});
  d.own[c] = "container-type: size; container-name: n1; --w: 1";
  d.boxes[c] = {300, 200};
  d.properties = "@property --w { syntax: '*'; inherits: false }";
  d.sheets = {{"@container n1 style(--w: 2) { .x { margin-left: 1px } }"}};
  d.pseudos.clear();
  d.build();
  ASSERT_EQ(d.compute_all(), GMARK_CSS_OK) << d.last_detail;
  EXPECT_EQ(kinds_of(d.lines(), l, c), READ_STYLE) << lines_text(d.lines());
  EXPECT_EQ(kinds_of(d.lines(), l, mid), 0u);
  EXPECT_EQ(d.get_custom(c, "--w"), "1");
  EXPECT_EQ(d.get_custom(mid, "--w"), "-") << "--w does not inherit";
  unsigned char h1[GMARK_CSS_COMPUTED_HASH_LENGTH], h2[GMARK_CSS_COMPUTED_HASH_LENGTH];
  ASSERT_EQ(gmark_css_computed_hash(d.styles[{c, ""}], h1), GMARK_CSS_OK);
  d.own[c] = "container-type: size; container-name: n1; --w: 2";
  ASSERT_EQ(d.recompute_all(), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_computed_hash(d.styles[{c, ""}], h2), GMARK_CSS_OK);
  EXPECT_NE(std::memcmp(h1, h2, sizeof h1), 0) << "the hash of a style covers its custom properties";
  EXPECT_EQ(d.get(l, "margin-left"), "1px") << "the query is now true";
}

// ---- the call --------------------------------------------------------------------------------------------------------------------------------------------------------------------

TEST(CssContainerReads, ACallThatWasNotAskedKeepsNothingAndTheResetForgetsTheReport) {
  Basic b("@container (min-width: 1px) { #l { color: green } }");
  size_t n = 0;
  ASSERT_EQ(gmark_css_condition_call_read_count(&b.d.call, &n), GMARK_CSS_OK);
  EXPECT_EQ(n, 1u);
  gmark_css_condition_call_reset(&b.d.call);
  ASSERT_EQ(gmark_css_condition_call_read_count(&b.d.call, &n), GMARK_CSS_OK);
  EXPECT_EQ(n, 0u) << "the reset clears the report with the memo";
  ASSERT_EQ(b.d.recompute_all(), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_condition_call_read_count(&b.d.call, &n), GMARK_CSS_OK);
  EXPECT_EQ(n, 1u);
  ASSERT_EQ(gmark_css_condition_call_track_reads(b.d.cond, &b.d.call, false), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_condition_call_read_count(&b.d.call, &n), GMARK_CSS_E_INVALID) << "tracking is off: the report is freed";
  gmark_css_condition_call_reset(&b.d.call);
  ASSERT_EQ(b.d.recompute_all(), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_condition_call_read_count(&b.d.call, &n), GMARK_CSS_E_INVALID);
  GMARK_CSS_Container_Read r;
  r.size = sizeof r;
  EXPECT_EQ(gmark_css_condition_call_read(&b.d.call, 0, &r), GMARK_CSS_E_INVALID);
  // and one that is a different call than the compute's own: the library made a call of its own and nothing was kept anywhere
  Doc d;
  d.track = false;
  const int c = d.add(0, "div", "c");
  d.add(c, "p", "l");
  d.own[c] = "container-type: size";
  d.boxes[c] = {300, 200};
  d.sheets = {{"@container (min-width: 1px) { #l { color: green } } #l { width: 1cqw }"}};
  d.build();
  ASSERT_EQ(d.compute_all(), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_condition_call_read_count(&d.call, &n), GMARK_CSS_E_INVALID);
}

TEST(CssContainerReads, ACallerBuiltBeforeAFieldWasAddedGetsTheFieldsItKnows) {
  Basic b("@container (min-width: 1px) { #l { color: green } }");
  GMARK_CSS_Container_Read r;
  std::memset(&r, 0xAB, sizeof r);
  r.size = offsetof(GMARK_CSS_Container_Read, container);
  ASSERT_EQ(gmark_css_condition_call_read(&b.d.call, 0, &r), GMARK_CSS_OK);
  EXPECT_EQ(r.size, offsetof(GMARK_CSS_Container_Read, container)) << "the caller's size is left as it was";
  EXPECT_EQ(rd::Doc::idx(r.element), b.l);
  EXPECT_EQ(reinterpret_cast<uintptr_t>(r.container), static_cast<uintptr_t>(0xABABABABABABABABull)) << "the fields past the caller's size are not written";
  GMARK_CSS_Container_Read bad;
  bad.size = 0;
  EXPECT_EQ(gmark_css_condition_call_read(&b.d.call, 0, &bad), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_condition_call_read(&b.d.call, 99, &r), GMARK_CSS_E_INVALID);
}

TEST(CssContainerReads, TheReadersOfAContainerAreFoundByContainerAndKind) {
  Doc d;
  const int a = d.add(0, "div", "a");
  const int b = d.add(a, "div", "b");
  const int x = d.add(b, "p", "x");
  const int y = d.add(b, "p", "y");
  d.own[a] = "container-type: size";
  d.own[b] = "container-type: size; --v: 1";
  d.boxes[a] = {800, 400};
  d.boxes[b] = {300, 200};
  d.pseudos.clear();
  d.sheets = {{"#x { width: 10cqw } #y { height: 10cqh } @container (min-width: 1px) { #x { color: green } } @container style(--v: 1) { #y { color: green } }"}};
  d.build();
  ASSERT_EQ(d.compute_all(), GMARK_CSS_OK);
  auto readers = [&](int container, uint32_t kinds) {
    std::vector<std::pair<int, uint32_t>> out;
    auto cb = [](void * u, const GMARK_CSS_Container_Read * r) {
      static_cast<std::vector<std::pair<int, uint32_t>> *>(u)->push_back({rd::Doc::idx(r->element), r->kinds});
      return true;
    };
    EXPECT_EQ(gmark_css_condition_call_visit_readers(&d.call, Doc::H(container), GMARK_CSS_CONTAINER_NO_PSEUDO, kinds, cb, &out), GMARK_CSS_OK);
    std::sort(out.begin(), out.end());
    return out;
  };
  using V = std::vector<std::pair<int, uint32_t>>;
  EXPECT_EQ(readers(b, READ_SIZE), (V{{x, READ_SIZE | READ_UNIT}})) << "x reads b's size by the feature (and its unit: the line holds the kinds joined)";
  EXPECT_EQ(readers(b, READ_STYLE), (V{{y, READ_UNIT | READ_STYLE}}));
  EXPECT_EQ(readers(b, READ_UNIT), (V{{x, READ_SIZE | READ_UNIT}, {y, READ_UNIT | READ_STYLE}}));
  EXPECT_EQ(readers(b, READ_SCROLL), V{}) << "nothing reads b's scroll-state";
  EXPECT_EQ(readers(a, READ_SIZE | READ_UNIT | READ_STYLE), (V{})) << "b is the container of both";
  EXPECT_EQ(readers(b, READ_SIZE | READ_STYLE | READ_UNIT).size(), 2u);
  size_t seen = 0;
  auto stop = [](void * u, const GMARK_CSS_Container_Read *) { ++*static_cast<size_t *>(u); return false; };
  ASSERT_EQ(gmark_css_condition_call_visit_readers(&d.call, Doc::H(b), GMARK_CSS_CONTAINER_NO_PSEUDO, READ_SIZE | READ_STYLE | READ_UNIT, stop, &seen), GMARK_CSS_OK);
  EXPECT_EQ(seen, 1u) << "the visit ends when the callback says so";
  EXPECT_EQ(gmark_css_condition_call_visit_readers(&d.call, Doc::H(b), GMARK_CSS_CONTAINER_NO_PSEUDO, READ_SIZE, nullptr, nullptr), GMARK_CSS_E_INVALID);
}

TEST(CssContainerReads, TheSetIsTheSameForAnyOrderOfComputationAndAnyThread) {
  // Constraint 6: filling the report does not make the call depend on the order of the computations (ancestors first) or the thread.
  auto setup = [](Doc & d) {
    const int a = d.add(0, "div", "a");
    const int b = d.add(a, "div", "b");
    const int c = d.add(a, "div", "c");
    for (int i = 0; i < 3; i++) {
      d.add(b, "p", "", {"x"});
      d.add(c, "p", "", {"x"});
    }
    d.own[a] = "container-type: size; --v: 1";
    d.own[b] = "container-type: inline-size; container-name: n";
    d.own[c] = "container-type: size; --v: 2";
    d.boxes[a] = {800, 400};
    d.boxes[b] = {300, 200};
    d.boxes[c] = {50, 50};
    d.sheets = {{".x { width: 3cqw } @container n (min-width: 100px) { .x { color: green } } @container (min-width: 60px) { .x { margin-left: 1px } } @container style(--v: 2) { .x { padding-left: 2px } }"}};
    d.pseudos = {"::before"};
    d.build();
  };
  Doc forward;
  setup(forward);
  ASSERT_EQ(forward.compute_all(), GMARK_CSS_OK);
  const Lines want = forward.lines();
  EXPECT_EQ(want.size(), 6u) << lines_text(want);
  Doc reversed;
  setup(reversed);
  // depth first, last child first: an order no walk of indexes gives, ancestors before descendants
  std::function<void(int)> visit = [&](int e) {
    ASSERT_EQ(reversed.compute(e), GMARK_CSS_OK);
    ASSERT_EQ(reversed.compute(e, "::before"), GMARK_CSS_OK);
    std::vector<int> kids;
    for (int k = reversed.t.e[e].first; k; k = reversed.t.e[k].next) {
      kids.push_back(k);
    }
    for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
      visit(*it);
    }
  };
  visit(1);
  EXPECT_EQ(reversed.lines(), want) << lines_text(reversed.lines());
  Doc threaded;
  Lines got;
  std::thread th([&] {
    setup(threaded);
    if (threaded.compute_all() == GMARK_CSS_OK) {
      got = threaded.lines();
    }
  });
  th.join();
  EXPECT_EQ(got, want) << lines_text(got);
  // the same snapshot after a reset gives the same set again
  ASSERT_EQ(forward.recompute_all(), GMARK_CSS_OK);
  EXPECT_EQ(forward.lines(), want);
}

TEST(CssContainerReads, ARequestForTheReportMakesNoAllocationUntilItIsAsked) {
  // The report is filled only when the caller asked for it, so that a caller that does not pays no memory: the same computation allocates less without it.
  size_t calls[2] = {0, 0};
  for (int on = 0; on < 2; on++) {
    FaultAllocator fa;
    Doc d;
    d.alloc = &fa.alloc;
    d.track = on != 0;
    const int c = d.add(0, "div", "c");
    d.add(c, "p", "l");
    d.own[c] = "container-type: size";
    d.boxes[c] = {300, 200};
    d.sheets = {{"@container (min-width: 1px) { #l { color: green } } #l { width: 1cqw }"}};
    fa.arm(0);
    d.build();
    ASSERT_EQ(d.compute_all(), GMARK_CSS_OK);
    calls[on] = fa.calls;
  }
  EXPECT_LT(calls[0], calls[1]);
}

// ---- the differential --------------------------------------------------------------------------------------------------------------------------------------------------------
//
// The report exists so that a change of a container's size, scroll state or style recomputes only the elements that read it. The test is the claim made executable: generate a document
// of nested and named containers with size, scroll-state and style queries, units, failed conditions and pseudo-elements; change containers; recompute everything (the answer) and,
// on a second copy, only what the report names and what depends on a recomputed style (the claim); and require the same bytes. A report that under-reports leaves an element with
// its old style and the hash of its style differs. The plants (tools/conformance/CSS_CONDITIONS_PLANTS) each drop one kind of read and turn this red.

namespace {

using Box = GMARK_CSS_Container_Metrics;

/// One generated document.
struct Spec {
  struct El {
    int parent;            ///< 0 for a child of the root.
    std::string cls;
    bool leaf = false;     ///< Has no child: the class `leaf`, which the rules that must be read of a far container use (a change of a leaf's style reaches no one by inheritance).
    std::string type;      ///< `container-type`, or empty.
    std::string name;      ///< `container-name`, or empty.
    int v;                 ///< `--v`, which inherits.
    int w;                 ///< `--w`, which does not (so that a change of it reaches only a reader of the container's style, never a descendant by inheritance).
    std::string color;
  };
  std::vector<El> els;     ///< Element i + 1.
  std::string sheet;
  std::map<int, Box> boxes;
  std::map<int, GMARK_CSS_Container_Scroll_State> scroll;
  std::map<int, std::string> fallback;
};

/// A change of the containers.
struct Mut {
  std::map<int, Box> resized;
  std::map<int, GMARK_CSS_Container_Scroll_State> scrolled;
  struct Style {
    int v;
    int w;
    std::string color;
  };
  std::map<int, Style> restyled;
  std::map<int, std::string> refallen;  ///< The position-try fallback an anchored container now has.
  bool empty() const {
    return resized.empty() && scrolled.empty() && restyled.empty() && refallen.empty();
  }
};

class Gen {
 public:
  explicit Gen(uint32_t seed) : rng_(seed), profile_(static_cast<int>(seed % 6)) {
  }
  int pick(int n) {
    return static_cast<int>(rng_() % static_cast<uint32_t>(n));
  }
  bool coin(int percent) {
    return pick(100) < percent;
  }
  template <size_t N>
  std::string of(const char * const (&a)[N]) {
    return a[pick(static_cast<int>(N))];
  }
  std::string color() {
    return of({"red", "green", "blue", "black", "white", "gray"});
  }
  Box box() {
    static const double sizes[] = {20, 60, 100, 140, 200, 260, 320, 420, 560};
    return {sizes[pick(9)], sizes[pick(9)]};
  }
  GMARK_CSS_Container_Scroll_State scroll_state() {
    GMARK_CSS_Container_Scroll_State s;
    std::memset(&s, 0, sizeof s);
    s.sticky = coin(50);
    s.scroll_container = coin(60);
    s.stuck = s.sticky && coin(60) ? GMARK_CSS_EDGE_TOP : 0u;
    s.scrollable = s.scroll_container && coin(60) ? GMARK_CSS_EDGE_BOTTOM : 0u;
    s.scrolled = s.scroll_container && coin(40) ? GMARK_CSS_EDGE_TOP : 0u;
    return s;
  }
  std::string px() {
    static const char * const v[] = {"50px", "100px", "150px", "200px", "250px", "300px", "400px", "500px"};
    return v[pick(8)];
  }
  std::string unit_length() {
    static const char * const u[] = {"cqw", "cqh", "cqi", "cqb", "cqmin", "cqmax"};
    return std::to_string(1 + pick(9)) + u[pick(6)];
  }
  std::string property() {
    return of({"width", "height", "margin-left", "margin-top", "margin-right", "padding-left", "padding-top", "padding-right", "min-width"});
  }
  std::string selector() {
    return of({".a", ".b", ".c", "p", "div", ".a.b", "*"});
  }
  /// One condition, of any kind (the `name` is a container name that may exist).
  std::string condition(bool allow_name = true) {
    int which = pick(20);
    if (profile_ == 1 && coin(60)) {
      static const int style_cases[] = {7, 8, 9, 18, 19};
      which = style_cases[pick(5)];  // style queries, none of them with a CSS-wide keyword (which also reads the parent of the container)
    }
    else if (profile_ == 1 && which == 10) {
      which = 7;
    }
    else if (profile_ == 2 && coin(60)) {
      static const int scroll_cases[] = {11, 12, 14, 15, 16};
      which = scroll_cases[pick(5)];
    }
    else if (profile_ == 3 && coin(60)) {
      which = 17;
    }
    else if (profile_ == 4 && coin(50)) {
      static const int size_cases[] = {0, 1, 2, 13};  // 13: a cq unit in the value of a size feature
      which = size_cases[pick(4)];
    }
    else if (profile_ == 5 && coin(70)) {
      which = 10;
    }
    const bool style_query = which == 7 || which == 8 || which == 9 || which == 10 || which == 18 || which == 19;
    // an unnamed style() query reads the parent, which the caller recomputes for its own change; the container that is not the parent is the one that only the report finds
    const std::string name = allow_name && coin(style_query ? 75 : 30) ? of({"n1 ", "n2 "}) : "";
    switch (which) {
      case 0: return name + "(min-width: " + px() + ")";
      case 1: return name + "(max-height: " + px() + ")";
      case 2: return name + "(width > " + px() + ") and (height < " + px() + ")";
      case 3: return name + "not (min-width: " + px() + ")";
      case 4: return name + "(orientation: landscape)";
      case 5: return name + "(min-width: 100000px)";  // a condition that always fails
      case 6: return name + "(min-inline-size: " + px() + ") or (min-block-size: " + px() + ")";
      case 7: return name + "style(--v: " + std::to_string(pick(4)) + ")";
      case 8: return name + "not style(--v: " + std::to_string(pick(4)) + ")";
      case 9: return name + "style(color: " + color() + ")";
      case 10: return name + "style(color: inherit)";
      case 11: case 14: return name + "scroll-state(scrollable: bottom)";
      case 12: case 15: return name + "scroll-state(stuck: top)";
      case 16: return name + "scroll-state(scrolled: top)";
      case 17: return name + "anchored(fallback: " + of({"none", "top", "bottom"}) + ")";
      case 18: return name + "style(--w: " + std::to_string(pick(4)) + ")";
      case 19: return name + "not style(--w: " + std::to_string(pick(4)) + ")";
      default: return name + "(min-width: " + std::to_string(2 + pick(4)) + unit_length().substr(1) + ")";  // a cq unit in a feature value
    }
  }
  std::string declaration(bool with_units) {
    const std::string prop = property();
    if (with_units && coin(55)) {
      return prop + ": " + unit_length();
    }
    if (coin(15)) {
      return "color: " + color();
    }
    return prop + ": " + std::to_string(1 + pick(40)) + "px";
  }
  Spec make() {
    Spec sp;
    const int n = 6 + pick(10);
    for (int i = 0; i < n; i++) {
      Spec::El e;
      e.parent = i == 0 ? 0 : (coin(50) ? i : pick(i + 1));  // a chain often, so that containers nest
      e.cls = of({"a", "b", "c"});
      if (coin(45)) {
        e.type = of({"size", "inline-size", "scroll-state", "size scroll-state", "inline-size scroll-state", "anchored", "size"});
        if (profile_ == 2 && coin(50)) {
          e.type = of({"scroll-state", "size scroll-state"});
        }
        if (profile_ == 3 && coin(60)) {
          e.type = of({"anchored", "size anchored"});
        }
        if (coin(profile_ == 1 ? 80 : 40)) {
          e.name = of({"n1", "n2"});
        }
      }
      e.v = pick(4);
      e.w = profile_ == 1 ? pick(2) : pick(4);
      e.color = color();
      sp.els.push_back(e);
      if (!e.type.empty()) {
        sp.boxes[i + 1] = box();
        sp.scroll[i + 1] = scroll_state();
        sp.fallback[i + 1] = of({"none", "top", "bottom"});
      }
    }
    for (size_t i = 0; i < sp.els.size(); i++) {
      sp.els[i].leaf = true;
    }
    for (size_t i = 0; i < sp.els.size(); i++) {
      if (sp.els[i].parent) {
        sp.els[static_cast<size_t>(sp.els[i].parent) - 1].leaf = false;
      }
    }
    if (profile_ == 5) {
      // a container declares the colour its parent has: `style(color: inherit)` is true, and a change of the parent's colour makes it false without a change of the container's style
      for (size_t i = 0; i < sp.els.size(); i++) {
        if (!sp.els[i].type.empty() && sp.els[i].parent) {
          sp.els[i].color = sp.els[static_cast<size_t>(sp.els[i].parent) - 1].color;
        }
      }
      sp.sheet += "@container n1 style(color: inherit) { .leaf { max-height: 5px } } @container n2 style(color: inherit) { .leaf { max-height: 6px } } @container style(color: inherit) { .leaf { max-width: 7px } }\n";
    }
    if (profile_ == 4) {
      sp.sheet += ".leaf { min-height: 4cqh } .leaf { min-width: 3cqw }\n";
    }
    if (profile_ == 1) {
      sp.sheet += "@container n1 style(--w: 1) { .leaf { max-width: 11px } } @container n2 style(--w: 1) { .leaf { max-width: 22px } } @container style(--w: 1) { .leaf { max-height: 33px } }\n";
    }
    const int rules = 6 + pick(10);
    for (int i = 0; i < rules; i++) {
      const std::string sel = selector();
      const std::string pseudo = coin(15) ? "::before" : "";
      switch (profile_ == 4 && coin(45) ? 8 : pick(10)) {
        case 8:
        case 9:
          sp.sheet += sel + pseudo + " { margin-bottom: " + of({"--f()", "--g()"}) + " }\n";
          break;
        case 0:
          sp.sheet += sel + pseudo + " { " + declaration(true) + " }\n";
          break;
        case 1:
          sp.sheet += sel + " { --len: " + unit_length() + "; padding-top: var(--len) }\n";
          break;
        case 2:
          sp.sheet += sel + " { --u: " + unit_length() + "; margin-top: var(--u) }\n";
          break;
        case 3:
          sp.sheet += "@container " + condition() + " { @container " + condition() + " { " + sel + pseudo + " { " + declaration(true) + " } } }\n";
          break;
        default:
          sp.sheet += "@container " + condition() + " { " + sel + pseudo + " { " + declaration(true) + "; " + declaration(false) + " } }\n";
          break;
      }
    }
    return sp;
  }
  Mut mutate(const Spec & sp) {
    Mut m;
    const int n = static_cast<int>(sp.els.size());
    const int changes = 1 + pick(3);
    for (int i = 0; i < changes; i++) {
      int e = 1 + pick(n);
      if (profile_ == 4) {
        // every container is resized: the length of a unit of a leaf (which nothing inherits from) is stale unless the leaf was reported
        for (const auto & b : sp.boxes) {
          if (coin(70)) {
            m.resized[b.first] = box();
          }
        }
        continue;
      }
      if (profile_ == 5 && coin(80)) {
        // the colour of the parent of a container, whose own colour is declared: the answer of `style(color: inherit)` changes and the style of the container does not
        std::vector<int> parents;
        for (int i = 0; i < n; i++) {
          if (!sp.els[static_cast<size_t>(i)].type.empty() && sp.els[static_cast<size_t>(i)].parent) {
            parents.push_back(sp.els[static_cast<size_t>(i)].parent);
          }
        }
        if (!parents.empty()) {
          e = parents[static_cast<size_t>(pick(static_cast<int>(parents.size())))];
          const Spec::El & el = sp.els[static_cast<size_t>(e) - 1];
          std::string c = color();
          while (c == el.color) {
            c = color();
          }
          m.restyled[e] = {el.v, el.w, c};
          continue;
        }
      }
      if (profile_ == 1 && coin(75)) {
        // the style of a named container: the readers of it are not its children, so the report is the only thing that reaches them
        std::vector<int> named;
        for (int i = 0; i < n; i++) {
          if (!sp.els[static_cast<size_t>(i)].name.empty()) {
            named.push_back(i + 1);
          }
        }
        for (const int q : named) {
          if (coin(70)) {
            const Spec::El & el = sp.els[static_cast<size_t>(q) - 1];
            m.restyled[q] = {el.v, 1 - el.w, el.color};  // `--w` alone: it does not inherit, so no descendant changes by inheritance
          }
        }
        if (!named.empty()) {
          continue;
        }
      }
      switch (profile_ == 2 && coin(70) ? 1 + pick(2) : profile_ == 3 && coin(70) ? 3 : profile_ == 4 && coin(70) ? 0 : pick(5)) {
        case 0:
          if (sp.boxes.count(e)) {
            m.resized[e] = box();
          }
          break;
        case 1:
        case 2:
          if (sp.scroll.count(e)) {
            m.scrolled[e] = scroll_state();
          }
          break;
        case 3:
          if (sp.fallback.count(e)) {
            m.refallen[e] = of({"none", "top", "bottom"});
          }
          break;
        default:
          m.restyled[e] = {pick(4), pick(4), color()};
          break;
      }
    }
    return m;
  }

 private:
  std::mt19937 rng_;
  int profile_;  ///< 0: any condition; 1: style queries of named containers; 2: scroll-state; 3: anchored; 4: the width of a container and the units; 5: `style(color: inherit)`, which reads the parent of the container too.
};

std::string own_of(const Spec::El & e, int v, int w, const std::string & color) {
  std::string s = "--v: " + std::to_string(v) + "; --w: " + std::to_string(w) + "; color: " + color;
  if (!e.type.empty()) {
    s += "; container-type: " + e.type;
    if (!e.name.empty()) {
      s += "; container-name: " + e.name;
    }
  }
  return s;
}

void build_doc(Doc & d, const Spec & sp, Units mode) {
  d.units = mode;
  for (const Spec::El & e : sp.els) {
    d.add(e.parent, e.name.empty() && e.cls == "c" ? "p" : "div", "", e.leaf ? std::vector<std::string>{e.cls, "leaf"} : std::vector<std::string>{e.cls});
  }
  for (size_t i = 0; i < sp.els.size(); i++) {
    d.own[static_cast<int>(i) + 1] = own_of(sp.els[i], sp.els[i].v, sp.els[i].w, sp.els[i].color);
  }
  d.boxes = sp.boxes;
  d.scroll = sp.scroll;
  d.fallback = sp.fallback;
  for (const auto & b : sp.boxes) {
    d.size_container[b.first] = sp.els[static_cast<size_t>(b.first) - 1].type.find("size") != std::string::npos && sp.els[static_cast<size_t>(b.first) - 1].type.find("inline") == std::string::npos;
  }
  d.functions = "@function --f() { result: 1px; @container (min-width: 150px) { result: 2px } } @function --g() { result: 3px; @container style(--w: 1) { result: 4px } }";
  d.properties = "@property --len { syntax: '<length>'; inherits: false; initial-value: 0px } @property --w { syntax: '*'; inherits: false }";
  d.sheets = {{sp.sheet}};
  d.pseudos = {"::before"};
  d.build();
}

void apply(Doc & d, Spec & sp, const Mut & m) {
  for (const auto & r : m.resized) {
    d.boxes[r.first] = r.second;
  }
  for (const auto & r : m.scrolled) {
    d.scroll[r.first] = r.second;
  }
  for (const auto & r : m.refallen) {
    d.fallback[r.first] = r.second;
  }
  for (const auto & r : m.restyled) {
    Spec::El & el = sp.els[static_cast<size_t>(r.first) - 1];
    el.v = r.second.v;
    el.w = r.second.w;
    el.color = r.second.color;
    d.own[r.first] = own_of(el, el.v, el.w, el.color);
  }
}

std::string hash_of(const GMARK_CSS_Computed_Style * s) {
  unsigned char h[GMARK_CSS_COMPUTED_HASH_LENGTH];
  if (!s || gmark_css_computed_hash(s, h) != GMARK_CSS_OK) {
    return "none";
  }
  return std::string(reinterpret_cast<const char *>(h), sizeof h);
}

struct Tally {
  size_t keys = 0, recomputed = 0, by_read = 0, hashes_changed = 0, skipped = 0, rounds = 0;
  size_t far_style = 0, far_style_needed = 0;  ///< Recomputed on the style of a container that is not the element's parent (a parent is recomputed for its own change, whatever the report says): all, and those whose style changed.
  size_t condition_lines = 0;  ///< Lines of an element whose function body asked a container condition of the caller's own callback.
  std::map<uint32_t, size_t> triggered;
  std::map<uint32_t, size_t> needed;  ///< For each kind of read: the elements recomputed on that read alone (not by their own change or their parent's) whose style did change.
};

/// Recompute only what the report names, and what depends on a recomputed style that changed; keep the report of the rest. `stored` is the report as the caller holds it.
void incremental(Doc & inc, Lines & stored, const Mut & m, Tally & tally, bool no_wide_keyword) {
  std::map<Key, std::string> before;
  for (const auto & s : inc.styles) {
    before[s.first] = hash_of(s.second);
  }
  std::map<int, uint32_t> dirty;
  uint32_t any = 0;
  for (const auto & r : m.resized) {
    dirty[r.first] |= READ_SIZE | READ_UNIT;
    any |= READ_SIZE | READ_UNIT;
  }
  for (const auto & r : m.scrolled) {
    dirty[r.first] |= READ_SCROLL;
    any |= READ_SCROLL;
  }
  for (const auto & r : m.refallen) {
    dirty[r.first] |= READ_ANCHORED;
    any |= READ_ANCHORED;
  }
  gmark_css_condition_call_reset(&inc.call);
  std::map<Key, bool> changed;
  std::set<Key> redo;
  std::vector<std::string> keys = {""};
  keys.insert(keys.end(), inc.pseudos.begin(), inc.pseudos.end());
  for (const int e : inc.top_down()) {
    for (const std::string & p : keys) {
      const Key key{e, p};
      tally.keys++;
      const bool direct = p.empty() && m.restyled.count(e);
      const int fp = inc.flat_parent(e);
      const Key parent_key = p.empty() ? Key{fp, ""} : Key{e, ""};
      const bool parent = (!p.empty() || fp != 0) && changed[parent_key];
      bool read = false;
      uint32_t trigger = 0;
      bool distant = false;
      for (const rd::Line & l : stored) {
        if (std::get<0>(l) != e || std::get<1>(l) != p) {
          continue;
        }
        const int c = std::get<2>(l);
        const uint32_t kinds = std::get<3>(l);
        if (c < 0) {
          trigger |= (kinds & (any | READ_STYLE)) ? READ_UNNAMED : 0u;  // the library could not say which container: any change may be one it read
        }
        else {
          trigger |= kinds & (dirty[c] | (changed[{c, ""}] ? READ_STYLE : 0u));
          distant = distant || ((kinds & READ_STYLE) && changed[{c, ""}] && c != (p.empty() ? fp : e));
        }
      }
      read = trigger != 0;
      if (!direct && !parent && !read) {
        tally.skipped++;
        continue;
      }
      ASSERT_EQ(inc.compute(e, p), GMARK_CSS_OK) << inc.last_detail;
      redo.insert(key);
      tally.recomputed++;
      tally.by_read += !direct && !parent;
      const bool differs = hash_of(inc.styles[key]) != before[key];
      if (!direct && !parent) {
        for (const uint32_t bit : {READ_SIZE, READ_SCROLL, READ_STYLE, READ_UNIT, READ_ANCHORED, READ_UNNAMED}) {
          tally.triggered[bit] += (trigger & bit) != 0;
        }
      }
      if (distant && no_wide_keyword && !direct && !parent) {
        tally.far_style++;
        tally.far_style_needed += differs;
      }
      if (differs && !direct && !parent) {
        for (const uint32_t bit : {READ_SIZE, READ_SCROLL, READ_STYLE, READ_UNIT, READ_ANCHORED, READ_UNNAMED}) {
          tally.needed[bit] += (trigger & bit) != 0;
        }
      }
      changed[key] = differs;
      tally.hashes_changed += differs;
      if (differs) {
        any |= READ_STYLE;
      }
    }
  }
  Lines now = inc.lines();
  for (auto it = stored.begin(); it != stored.end();) {
    it = redo.count({std::get<0>(*it), std::get<1>(*it)}) ? stored.erase(it) : std::next(it);
  }
  for (const rd::Line & l : now) {
    EXPECT_TRUE(redo.count({std::get<0>(l), std::get<1>(l)})) << "the report names an element that was not recomputed";
    stored.insert(l);
  }
}

/// The differential over `seeds` documents, each changed `rounds` times.
void differential(Units mode, uint32_t first_seed, uint32_t seeds, int rounds, Tally & tally) {
  const int parts_before = ::testing::UnitTest::GetInstance()->current_test_info()->result()->total_part_count();
  for (uint32_t seed = first_seed; seed < first_seed + seeds; seed++) {
    Gen g(seed);
    Spec sp = g.make();
    Doc full;
    Doc inc;
    Spec sp_inc = sp;
    build_doc(full, sp, mode);
    build_doc(inc, sp_inc, mode);
    ASSERT_EQ(full.status, GMARK_CSS_OK) << "seed " << seed << "\n" << sp.sheet;
    ASSERT_EQ(inc.compute_all(), GMARK_CSS_OK) << "seed " << seed << " " << inc.last_detail << "\n" << sp.sheet;
    ASSERT_EQ(full.compute_all(), GMARK_CSS_OK);
    Lines stored = inc.lines();
    ASSERT_EQ(stored, full.lines());
    for (int r = 0; r < rounds; r++) {
      const Mut m = g.mutate(sp);
      apply(full, sp, m);
      apply(inc, sp_inc, m);
      ASSERT_EQ(full.recompute_all(), GMARK_CSS_OK) << "seed " << seed << " " << full.last_detail;
      incremental(inc, stored, m, tally, sp.sheet.find("inherit") == std::string::npos);
      tally.rounds++;
      for (const rd::Line & l : stored) {
        tally.condition_lines += (std::get<3>(l) & (READ_UNNAMED | READ_SIZE)) == (READ_UNNAMED | READ_SIZE);
      }
      ASSERT_EQ(inc.styles.size(), full.styles.size());
      for (const auto & s : full.styles) {
        auto it = inc.styles.find(s.first);
        ASSERT_NE(it, inc.styles.end());
        EXPECT_EQ(hash_of(it->second), hash_of(s.second))
            << "mode " << static_cast<int>(mode) << " seed " << seed << " round " << r << ": the style of e" << s.first.first << s.first.second << " differs between 'recompute everything' and 'recompute what was reported'"
            << "\n  width " << inc.get(s.first.first, "width", s.first.second) << " vs " << full.get(s.first.first, "width", s.first.second) << ", margin-left "
            << inc.get(s.first.first, "margin-left", s.first.second) << " vs " << full.get(s.first.first, "margin-left", s.first.second) << ", color "
            << inc.get(s.first.first, "color", s.first.second) << " vs " << full.get(s.first.first, "color", s.first.second) << "\n" << sp.sheet;
      }
      EXPECT_EQ(stored, full.lines()) << "mode " << static_cast<int>(mode) << " seed " << seed << " round " << r << "\n  kept:\n" << lines_text(stored) << "  everything:\n" << lines_text(full.lines());
      if (::testing::UnitTest::GetInstance()->current_test_info()->result()->total_part_count() != parts_before) {
        return;
      }
    }
  }
}

}  // namespace

TEST(CssContainerReads, RecomputingOnlyTheReportedElementsGivesTheStylesOfRecomputingEverything) {
  for (const Units mode : {Units::Helper, Units::HelperNoCall, Units::Custom}) {
    Tally t;
    differential(mode, 1, 72, 3, t);
    // not vacuous: the changes changed styles, the report named some of the elements and left others alone
    EXPECT_GT(t.rounds, 0u);
    EXPECT_GT(t.hashes_changed, t.rounds / 2) << "mode " << static_cast<int>(mode) << ": the changes should change many styles";
    EXPECT_GT(t.by_read, t.rounds / 8) << "mode " << static_cast<int>(mode) << ": many elements should be recomputed on the report alone";
    if (mode == Units::Helper) {
      EXPECT_GT(t.far_style_needed, 0u) << "no element that is not a child of the container changed its style only because of a style() read of it (in documents with no CSS-wide keyword in a style(); recomputed on one: " << t.far_style << ")";
    }
    for (const uint32_t bit : {READ_SIZE, READ_SCROLL, READ_STYLE, READ_UNIT, READ_ANCHORED}) {
      if (mode == Units::Custom && (bit == READ_UNIT || bit == READ_SIZE || bit == READ_SCROLL || bit == READ_ANCHORED || bit == READ_STYLE)) {
        continue;  // the caller's own callbacks answer the units and the function bodies; the sheets' rules are still the library's, so the kinds of those are seen in the other modes
      }
      EXPECT_GT(t.needed[bit], 0u) << "mode " << static_cast<int>(mode) << " (recomputed on that read: " << t.triggered[bit] << "): no style changed only because of a read of kind " << rd::kinds_text(bit) << ": the differential cannot see that kind";
    }
    if (mode == Units::Custom) {
      EXPECT_GT(t.condition_lines, 0u) << "no element was left to the caller's own condition callback";
      EXPECT_GT(t.needed[READ_UNNAMED], 0u) << "no style changed only because of a read the library could not name";
    }
    EXPECT_GT(t.skipped, t.recomputed / 4) << "mode " << static_cast<int>(mode) << ": the report should leave elements alone";
  }
}

// ---- a pseudo-element as the container ------------------------------------------------------------------------------------------------------------------------------------------

namespace {

/// `div#outer` > `details#d` > (`summary#s`, `p#c`, `div#w` > `span#g`), every element an HTML element, with a document of the sheet `css`.
struct DetailsPage {
  Doc d;
  int outer = 0, details = 0, s = 0, c = 0, w = 0, g = 0;
  explicit DetailsPage(const std::string & css, const std::string & details_style = "", bool shadow = false) {
    outer = d.add(0, "div", "outer");
    details = d.add(outer, "details", "d");
    s = d.add(details, "summary", "s");
    c = d.add(details, "p", "c");
    w = d.add(details, "div", "w");
    g = d.add(w, "span", "g");
    for (auto & e : d.t.e) {
      e.ns = "http://www.w3.org/1999/xhtml";
    }
    if (shadow) {
      d.t.attach_shadow(details);
    }
    d.own[outer] = "container-type: size; container-name: outer; --k: outer";
    d.own[details] = "--k: details; " + details_style;
    d.boxes[outer] = {400, 300};
    d.boxes[details] = {600, 50};
    d.slot_boxes[details] = {200, 100};
    d.pseudos = {"::details-content"};
    d.sheets = {{css}};
    d.build();
    EXPECT_EQ(d.status, GMARK_CSS_OK);
    EXPECT_EQ(d.compute_all(), GMARK_CSS_OK) << d.last_detail;
  }
};

const char * kSlotSheet = "details::details-content { container-type: inline-size; container-name: slot; --k: slot }"
                          "@container slot (width < 300px) { p, span, summary { --size: slot } }"
                          "@container style(--k: slot) { p, span, summary { --style: slot } }"
                          "@container outer (width > 300px) { span { --outer: yes } }"
                          "p, span, summary { width: 10cqw }";

}  // namespace

TEST(CssContainerReads, TheContentOfADetailsReadsTheDetailsContentPseudoElementAsItsContainer) {
  DetailsPage p(kSlotSheet);
  for (const int e : {p.c, p.g}) {
    EXPECT_EQ(p.d.get_custom(e, "--size"), "slot") << e;
    EXPECT_EQ(p.d.get_custom(e, "--style"), "slot") << e;
    EXPECT_EQ(p.d.get(e, "width"), "20px") << e;
    EXPECT_EQ(kinds_of(p.d.lines(), e, p.details), 0u) << lines_text(p.d.lines());
  }
  EXPECT_EQ(kinds_of(p.d.lines(), p.c, p.details + rd::SLOT), READ_SIZE | READ_STYLE | READ_UNIT) << lines_text(p.d.lines());
  EXPECT_EQ(kinds_of(p.d.lines(), p.g, p.details + rd::SLOT), READ_SIZE | READ_UNIT) << lines_text(p.d.lines());
  EXPECT_EQ(kinds_of(p.d.lines(), p.g, p.w), READ_STYLE) << "the style query of an element reads its parent, which inherits the pseudo-element's property";
  EXPECT_EQ(p.d.get_custom(p.g, "--outer"), "yes") << "a name the pseudo-element does not have is looked for above its element";
  EXPECT_EQ(kinds_of(p.d.lines(), p.g, p.outer), READ_SIZE);
  EXPECT_EQ(p.d.get_custom(p.s, "--size"), "-") << "the summary is not in the content";
  EXPECT_EQ(p.d.get_custom(p.s, "--style"), "-");
  EXPECT_EQ(p.d.get(p.s, "width"), "40px");
  EXPECT_EQ(kinds_of(p.d.lines(), p.s, p.details + rd::SLOT), 0u) << lines_text(p.d.lines());
  EXPECT_EQ(kinds_of(p.d.lines(), p.s, p.details), READ_STYLE);
}

TEST(CssContainerReads, TheReadersOfAPseudoElementContainerAreVisitedApartFromTheElements) {
  DetailsPage p(kSlotSheet);
  const auto readers = [&p](int element, GMARK_CSS_Container_Pseudo pseudo, uint32_t kinds) {
    std::set<int> out;
    bool (*cb)(void *, const GMARK_CSS_Container_Read *) = [](void * u, const GMARK_CSS_Container_Read * r) {
      EXPECT_NE(r->container, nullptr);
      static_cast<std::set<int> *>(u)->insert(Doc::idx(r->element));
      return true;
    };
    EXPECT_EQ(gmark_css_condition_call_visit_readers(&p.d.call, Doc::H(element), pseudo, kinds, cb, &out), GMARK_CSS_OK);
    return out;
  };
  EXPECT_EQ(readers(p.details, GMARK_CSS_CONTAINER_DETAILS_CONTENT, READ_SIZE | READ_UNIT), (std::set<int>{p.c, p.g}));
  EXPECT_EQ(readers(p.details, GMARK_CSS_CONTAINER_NO_PSEUDO, READ_SIZE | READ_UNIT), (std::set<int>{}));
  EXPECT_EQ(readers(p.details, GMARK_CSS_CONTAINER_NO_PSEUDO, READ_STYLE), (std::set<int>{p.s}));
}

TEST(CssContainerReads, AnAxisThePseudoElementDoesNotContainIsLookedForFromItsElementUp) {
  DetailsPage p("details::details-content { container-type: inline-size } p { width: 10cqw; height: 10cqh }", "container-type: size");
  EXPECT_EQ(p.d.get(p.c, "width"), "20px");
  EXPECT_EQ(p.d.get(p.c, "height"), "5px") << "the details itself is the pseudo-element's parent, and the size container of the block axis";
  EXPECT_EQ(kinds_of(p.d.lines(), p.c, p.details + rd::SLOT), READ_UNIT) << lines_text(p.d.lines());
  EXPECT_EQ(kinds_of(p.d.lines(), p.c, p.details), READ_UNIT) << lines_text(p.d.lines());
}

TEST(CssContainerReads, ADetailsWithAShadowTreeOfTheCallersHasNoPseudoElementContainer) {
  DetailsPage p(kSlotSheet, "", true);
  EXPECT_EQ(p.d.get_custom(p.c, "--size"), "-");
  EXPECT_EQ(kinds_of(p.d.lines(), p.c, p.details + rd::SLOT), 0u) << lines_text(p.d.lines());
}
