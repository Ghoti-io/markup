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
 * Container queries (css_container.h): the parse of `@container` conditions, the query container of an element, the size, style, scroll-state and anchored features,
 * and the sheets and indexes that carry them. Each rule is quoted from Conditional 5 (served 2026-10-28) in the test that checks it.
 */

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css.h>

#include "../css_container_test_support.h"

using cq::Doc;

namespace {

std::string serialized(const char * css) {
  GMARK_CSS_Container_Query * q = nullptr;
  GMARK_CSS_Media_Result r;
  std::memset(&r, 0, sizeof r);
  EXPECT_EQ(gmark_css_container_parse(css, std::strlen(css), nullptr, &q, &r), GMARK_CSS_OK) << css;
  char * buf = nullptr;
  size_t n = 0;
  EXPECT_EQ(gmark_css_media_list_serialize_buffer(q, nullptr, &buf, &n), GMARK_CSS_OK);
  std::string out(buf, n);
  gmark_css_media_buffer_free(nullptr, buf);
  gmark_css_media_list_free(q);
  gmark_css_media_result_free(&r);
  return out;
}

/// Whether the text is a valid `<container-query-list>` (the parse is OK and no condition was replaced).
bool valid(const std::string & css) {
  GMARK_CSS_Container_Query * q = nullptr;
  GMARK_CSS_Media_Result r;
  std::memset(&r, 0, sizeof r);
  const GMARK_CSS_Status st = gmark_css_container_parse(css.data(), css.size(), nullptr, &q, &r);
  const bool ok = st == GMARK_CSS_OK && r.replaced == 0;
  gmark_css_media_list_free(q);
  gmark_css_media_result_free(&r);
  return ok;
}

}  // namespace

TEST(CssContainerParse, TheGrammarOfTheConditionList) {
  /* Conditional 5, 5.4: `@container <container-query-list>`, `<container-condition># = [ <container-name>? <container-query>? ]!`. */
  for (const char * ok : {"(width)", "(min-width: 0px)", "(max-width: 0px)", "(height)", "(aspect-ratio)", "(min-aspect-ratio: 1/2)", "(orientation: portrait)", "(inline-size)",
           "(min-inline-size: 0px)", "(block-size)", "(max-block-size: 0px)", "(width: 100px)", "((width: 100px))", "(not (width: 100px))", "((width: 100px) and (height: 100px))",
           "(((width: 40px) or (width: 50px)) and (height: 100px))", "(width < 100px)", "(width >= 100px)", "(100px < width)", "(100px < width <= 200px)", "(100px > width >= 200px)",
           "(width: calc(10px))", "(width < max(10px, 10em))", "(width: 100px) and (height: 100px)", "(width: 100px) or (height: 100px)", "not (width: 100px)", "name not (width <= 500px)",
           "(width: 100px), (height: 100px)", "(width),(height)  , (inline-size > 20px)", "(width), name (height)", "--foo", "container", "container, container2", "normal", "auto"}) {
    EXPECT_TRUE(valid(ok)) << ok;
  }
  /* A name alone, a query alone and both are valid; nothing at all, an empty entry and a stray comma are not. */
  for (const char * bad : {"", "(width),", ",(width)", "(width),,(height)", "screen and (width: 100px)", "screen or (width: 100px)", "not screen and (width: 100px)", "foo bar (width: 100px)",
           "foo foo", "1px", "\"foo\"", "inherit", "INITIAL", "Unset", "deFAULT", "none", "None", "and", "or", "and (width)", "or (width)", "(width) and (height) or (width)"}) {
    EXPECT_FALSE(valid(bad)) << bad;
  }
  /* "The keywords none, and, not, and or are excluded from this <custom-ident>": `not` begins the query. */
  EXPECT_TRUE(valid("not (width)"));
  EXPECT_FALSE(valid("not not (width)"));
}

TEST(CssContainerParse, AnUnknownFeatureIsGeneralEnclosedAndSelectsNoContainer) {
  /* "If the <container-query> contains unknown or unsupported container features, no query container will be selected for that <container-condition>." They parse. */
  for (const char * unknown : {"foo(width)", "size(width)", "(asdf)", "(resolution > 100dpi)", "(resolution: 150dpi)", "(color)", "(min-color: 1)", "(grid)", "(width == 100px)", "(100px == width)",
           "(100px = width = 200px)", "(100px < width > 200px)", "(100px <= width >= 200px)", "(100px : width : 200px)"}) {
    EXPECT_TRUE(valid(std::string("name ") + unknown)) << unknown;
    GMARK_CSS_Container_Query * q = nullptr;
    const std::string css = std::string("name ") + unknown;
    ASSERT_EQ(gmark_css_container_parse(css.data(), css.size(), nullptr, &q, nullptr), GMARK_CSS_OK);
    EXPECT_TRUE(gmark_css_container_query_kinds(q, 0) & GMARK_CSS_CONTAINER_ASKS_UNKNOWN) << unknown;
    gmark_css_media_list_free(q);
  }
}

/* css_container.h: "The kinds of feature the `index`th condition asks of its container (GMARK_CSS_CONTAINER_ASKS_*; 0 for a name alone)": those bits and no other, whichever axis a size
   feature reads. */
TEST(CssContainerParse, TheKindsAConditionAsksAreTheDocumentedBitsAndNoOther) {
  const struct {
    const char * text;
    uint32_t kinds;
  } cases[] = {{"(min-width: 1px)", GMARK_CSS_CONTAINER_ASKS_SIZE}, {"(inline-size > 1px)", GMARK_CSS_CONTAINER_ASKS_SIZE}, {"(height)", GMARK_CSS_CONTAINER_ASKS_SIZE},
      {"(aspect-ratio: 1/1)", GMARK_CSS_CONTAINER_ASKS_SIZE}, {"style(--a: 1)", GMARK_CSS_CONTAINER_ASKS_STYLE}, {"name", 0u}};
  for (const auto & c : cases) {
    SCOPED_TRACE(c.text);
    GMARK_CSS_Container_Query * q = nullptr;
    ASSERT_EQ(gmark_css_container_parse(c.text, std::strlen(c.text), nullptr, &q, nullptr), GMARK_CSS_OK);
    EXPECT_EQ(gmark_css_container_query_kinds(q, 0), c.kinds);
    gmark_css_media_list_free(q);
  }
}

/* A value with a substitution function is kept as it was written, and the condition still says which axes it asks of its container. */
TEST(CssContainerParse, AValueWithASubstitutionFunctionIsKeptAndTheFeatureIsKnown) {
  for (const char * text : {"(min-width: var(--w))", "(var(--a) < width <= calc(var(--b) * 2))", "card (aspect-ratio: var(--r) / 2)", "(inline-size > env(x, 1px))"}) {
    EXPECT_EQ(serialized(text), text);
    GMARK_CSS_Container_Query * q = nullptr;
    ASSERT_EQ(gmark_css_container_parse(text, std::strlen(text), nullptr, &q, nullptr), GMARK_CSS_OK) << text;
    EXPECT_EQ(gmark_css_container_query_kinds(q, 0), GMARK_CSS_CONTAINER_ASKS_SIZE) << text;
    gmark_css_media_list_free(q);
  }
}

/* A `cq*` unit in a feature value looks for the container's own query container. A search that fails is a failure of the evaluation, not the answer that there is none (which would be the small
   viewport's). The condition takes one request of the call, and the unit's search is a second one. */
TEST(CssContainerUnitsInQueries, ASearchThatFailsFailsTheEvaluation) {
  for (const char * text : {"(width > 1cqw)", "(width > 1cqmin)", "(width > calc(1cqi + 1px))", "(1cqh < width)"}) {
    Doc d;
    d.max_container_requests = 1;
    const int outer = d.add(0, "div", "o");
    const int container = d.add(outer, "div", "c");
    const int child = d.add(container, "div", "t");
    d.own[outer] = "container-type: size";
    d.own[container] = "container-type: size";
    d.boxes[outer] = {800, 600};
    d.boxes[container] = {400, 300};
    d.build();
    ASSERT_EQ(d.status, GMARK_CSS_OK);
    GMARK_CSS_Container_Query * q = nullptr;
    ASSERT_EQ(gmark_css_container_parse(text, std::strlen(text), nullptr, &q, nullptr), GMARK_CSS_OK);
    GMARK_CSS_Condition_Call call;
    gmark_css_condition_call_init(&call);
    bool matches = false;
    EXPECT_EQ(gmark_css_conditions_evaluate_container(d.cond, q, synth::Tree::H(child), false, &call, &matches), GMARK_CSS_E_LIMIT_CONTAINER) << text;
    gmark_css_condition_call_free(&call);
    gmark_css_media_list_free(q);
  }
}

/* The cascade walks the tree it matches in, so a conditions object needs no element interface for a rule's condition, and the search for a unit in a feature value is part of that evaluation.
   What walks from the conditions object alone says it cannot. */
TEST(CssContainerUnitsInQueries, TheSearchForAUnitWalksTheTreeOfTheEvaluation) {
  for (const bool given : {true, false}) {
    Doc d;
    d.give_element_interface = given;
    const int outer = d.add(0, "div", "o");
    const int container = d.add(outer, "div", "c");
    const int child = d.add(container, "div", "t");
    d.own[outer] = "container-type: size";
    d.own[container] = "container-type: size";
    d.boxes[outer] = {800, 600};
    d.boxes[container] = {400, 300};
    d.sheets.push_back("@container (width > 40cqw) { #t { color: rgb(1, 2, 3) } } @container (width > calc(60cqi + 1px)) { #t { background-color: rgb(1, 2, 3) } }");
    d.build();
    ASSERT_EQ(d.status, GMARK_CSS_OK) << given << " " << d.last_name;
    EXPECT_EQ(d.get(child, "color"), "rgb(1, 2, 3)") << given << ": 400px is more than 40% of 800px";
    EXPECT_NE(d.get(child, "background-color"), "rgb(1, 2, 3)") << given << ": and not more than 60% of it";
    GMARK_CSS_Container_Query * q = nullptr;
    ASSERT_EQ(gmark_css_container_parse("(width > 1px)", 13, nullptr, &q, nullptr), GMARK_CSS_OK);
    GMARK_CSS_Condition_Call call;
    gmark_css_condition_call_init(&call);
    bool matches = false;
    const GMARK_CSS_Status want = given ? GMARK_CSS_OK : GMARK_CSS_E_UNSUPPORTED;
    EXPECT_EQ(gmark_css_conditions_evaluate_container(d.cond, q, synth::Tree::H(child), false, &call, &matches), want);
    if (!given) {
      EXPECT_STREQ(call.detail, "element_interface");
    }
    double px = 0;
    bool found = false;
    EXPECT_EQ(gmark_css_container_environment_size(d.cond, &call, synth::Tree::H(child), GMARK_CSS_CONTAINER_WIDTH, &px, &found), want);
    gmark_css_condition_call_free(&call);
    gmark_css_media_list_free(q);
  }
}

TEST(CssConditionsOptions, AnObjectsOptionsReadBackAndMakeAnother) {
  Doc d;
  const int container = d.add(0, "div", "c");
  const int child = d.add(container, "div", "t");
  d.own[container] = "container-type: size";
  d.boxes[container] = {400, 300};
  d.max_container_requests = 7;
  d.env.viewport.width = 321;
  d.build();
  ASSERT_EQ(d.status, GMARK_CSS_OK);
  GMARK_CSS_Conditions_Options o;
  ASSERT_EQ(gmark_css_conditions_options(d.cond, &o), GMARK_CSS_OK);
  EXPECT_EQ(o.element_interface, &d.iface);
  EXPECT_EQ(o.max_container_requests, 7u);
  EXPECT_EQ(o.max_work, static_cast<size_t>(1) << 24);
  EXPECT_TRUE(o.custom_media);
  ASSERT_NE(o.media, nullptr);
  EXPECT_EQ(o.media->viewport.width, 321);
  ASSERT_NE(o.allocator, nullptr);
  ASSERT_NE(o.defs, nullptr);
  ASSERT_NE(o.policy, nullptr);
  EXPECT_EQ(o.policy->property_supported, nullptr);
  ASSERT_NE(o.container, nullptr);
  EXPECT_EQ(o.container->size, sizeof(GMARK_CSS_Container_Interface));
  EXPECT_EQ(o.container->user, &d);
  EXPECT_EQ(o.container->content_box, d.ci.content_box);
  EXPECT_EQ(o.container->computed_style, d.ci.computed_style);
  EXPECT_EQ(o.container->compute_context, d.cc);
  /* another made from them, with one thing changed, answers for itself after the first is gone */
  GMARK_CSS_Container_Interface changed = *o.container;
  changed.content_box = nullptr;
  o.container = &changed;
  GMARK_CSS_Conditions * other = nullptr;
  ASSERT_EQ(gmark_css_conditions_new(nullptr, &o, &other), GMARK_CSS_OK);
  GMARK_CSS_Container_Query * q = nullptr;
  ASSERT_EQ(gmark_css_container_parse("(width > 1px)", 13, nullptr, &q, nullptr), GMARK_CSS_OK);
  bool matches = false;
  EXPECT_EQ(gmark_css_conditions_evaluate_container(other, q, synth::Tree::H(child), false, nullptr, &matches), GMARK_CSS_E_UNSUPPORTED);
  GMARK_CSS_Conditions_Options again;
  ASSERT_EQ(gmark_css_conditions_options(other, &again), GMARK_CSS_OK);
  EXPECT_EQ(again.media->viewport.width, 321);
  EXPECT_EQ(again.container->content_box, nullptr);
  gmark_css_conditions_free(other);
  gmark_css_media_list_free(q);
  /* an object made with nothing says what the defaults are */
  GMARK_CSS_Conditions * plain = nullptr;
  ASSERT_EQ(gmark_css_conditions_new(nullptr, nullptr, &plain), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_conditions_options(plain, &o), GMARK_CSS_OK);
  EXPECT_EQ(o.container, nullptr);
  EXPECT_EQ(o.element_interface, nullptr);
  EXPECT_EQ(o.max_container_requests, 4096u);
  EXPECT_NE(o.media, nullptr);
  EXPECT_EQ(gmark_css_conditions_options(nullptr, &o), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_conditions_options(plain, nullptr), GMARK_CSS_E_INVALID);
  gmark_css_conditions_free(plain);
}

/* A chain an `@container` begins is decided element by element: the `@else` applies where the container condition is not true, which unknown is not. */
TEST(CssContainerChain, AnElseAfterAContainerRuleIsTheElementsOwn) {
  Doc d;
  const int big = d.add(0, "div", "big");
  const int small = d.add(0, "div", "small");
  const int in_big = d.add(big, "p", "a");
  const int in_small = d.add(small, "p", "b");
  const int outside = d.add(0, "p", "c");
  d.own[big] = "container-type: size";
  d.own[small] = "container-type: size";
  d.boxes[big] = {800, 600};
  d.boxes[small] = {200, 100};
  d.sheets.push_back("@container (width > 500px) { p { color: rgb(1, 1, 1) } } @else { p { color: rgb(2, 2, 2) } }"
                     /* an @else with a condition of its own after the container, and a last one: neither is reached where the container rule holds */
                     "@container (width > 500px) { p {} } @else supports(display: grid) { p { background-color: rgb(3, 3, 3) } } @else { p { background-color: rgb(4, 4, 4) } }"
                     "@container (width > 500px) {} @else media(width < 0px) { p { outline-color: rgb(5, 5, 5) } } @else { p { outline-color: rgb(6, 6, 6) } }"
                     /* nested rules inside the @else are the element's too */
                     "@container (width > 500px) {} @else { @media screen { p { border-top-color: rgb(7, 7, 7) } } }");
  d.build();
  ASSERT_EQ(d.status, GMARK_CSS_OK) << d.last_name;
  EXPECT_EQ(d.get(in_big, "color"), "rgb(1, 1, 1)");
  EXPECT_NE(d.get(in_big, "background-color"), "rgb(3, 3, 3)");
  EXPECT_NE(d.get(in_big, "background-color"), "rgb(4, 4, 4)");
  EXPECT_NE(d.get(in_big, "outline-color"), "rgb(6, 6, 6)");
  EXPECT_NE(d.get(in_big, "border-top-color"), "rgb(7, 7, 7)");
  for (const int e : {in_small, outside}) {
    EXPECT_EQ(d.get(e, "color"), "rgb(2, 2, 2)") << e;
    EXPECT_EQ(d.get(e, "background-color"), "rgb(3, 3, 3)") << e;
    EXPECT_EQ(d.get(e, "outline-color"), "rgb(6, 6, 6)") << e;
    EXPECT_NE(d.get(e, "outline-color"), "rgb(5, 5, 5)") << e;
    EXPECT_EQ(d.get(e, "border-top-color"), "rgb(7, 7, 7)") << e;
  }
}

TEST(CssContainerParse, SerializationIsCanonicalAndAFixedPoint) {
  EXPECT_EQ(serialized("card (min-width:400px) and (max-width:  900px)"), "card (min-width: 400px) and (max-width: 900px)");
  EXPECT_EQ(serialized("(INLINE-SIZE > 10px), NAME"), "(inline-size > 10px), NAME");
  EXPECT_EQ(serialized("STYLE(--foo: bar)"), "style(--foo: bar)");
  EXPECT_EQ(serialized("style(--a: 1) and style(--b)"), "style(--a: 1) and style(--b)");
  EXPECT_EQ(serialized("not style(--b)"), "not style(--b)");
  EXPECT_EQ(serialized("style((--a: 1) or (--b: 2))"), "style((--a: 1) or (--b: 2))");
  EXPECT_EQ(serialized("scroll-state(stuck: top)"), "scroll-state(stuck: top)");
  EXPECT_EQ(serialized("scroll-state((stuck: top) and (scrollable: block-end))"), "scroll-state((stuck: top) and (scrollable: block-end))");
  EXPECT_EQ(serialized("anchored(fallback: --a flip-block)"), "anchored(fallback: --a flip-block)");
  EXPECT_EQ(serialized("(100px<=width<200px)"), "(100px <= width < 200px)");
  EXPECT_EQ(serialized("(aspect-ratio: 16/9)"), "(aspect-ratio: 16 / 9)");
  for (const char * css : {"card (min-width: 400px) and (max-width: 900px)", "style(--a: 1 < 2)", "style(--a > 5)", "(orientation: landscape), --x", "not (width)"}) {
    const std::string once = serialized(css);
    EXPECT_EQ(serialized(once.c_str()), once) << css;
  }
  /* an invalid rule is `not all` */
  EXPECT_EQ(serialized("screen"), "screen") << "a name";
  EXPECT_EQ(serialized("(width),"), "not all");
}

TEST(CssContainerResolve, TheNearestAncestorThatIsAContainerAnswers) {
  /* Conditional 5, 5.4: a container query is true for an element if it is true for its query container, the nearest ancestor that is a container for the features asked. */
  Doc d;
  const int outer = d.add(0, "div", "outer");
  const int inner = d.add(outer, "div", "inner");
  const int leaf = d.add(inner, "p", "leaf");
  d.own[outer] = "container-type: inline-size";
  d.own[inner] = "container-type: inline-size";
  d.boxes[outer] = {500, 300};
  d.boxes[inner] = {200, 100};
  d.sheets = {"#leaf { color: red } @container (min-width: 400px) { #leaf { color: green } } @container (max-width: 250px) { #leaf { background-color: blue } }"};
  d.build();
  ASSERT_EQ(d.status, GMARK_CSS_OK);
  EXPECT_EQ(d.get(leaf, "color"), "rgb(255, 0, 0)") << "the inner container is 200px wide: the outer one is not asked";
  EXPECT_EQ(d.get(leaf, "background-color"), "rgb(0, 0, 255)");
  d.boxes[inner] = {450, 100};
  d.build();
  EXPECT_EQ(d.get(leaf, "color"), "rgb(0, 128, 0)");
  EXPECT_NE(d.get(leaf, "background-color"), "blue");
}

TEST(CssContainerResolve, ANamedQueryFiltersTheContainers) {
  /* "The <container-name> filters the set of query containers considered to just those with a matching query container name." */
  Doc d;
  const int far = d.add(0, "div", "far");
  const int near = d.add(far, "div", "near");
  const int leaf = d.add(near, "p", "leaf");
  d.own[far] = "container-type: inline-size; container-name: card";
  d.own[near] = "container-type: inline-size";
  d.boxes[far] = {600, 100};
  d.boxes[near] = {100, 100};
  d.sheets = {"#leaf { color: red } @container card (min-width: 500px) { #leaf { color: green } } @container (min-width: 500px) { #leaf { background-color: blue } }"};
  d.build();
  ASSERT_EQ(d.status, GMARK_CSS_OK);
  EXPECT_EQ(d.get(leaf, "color"), "rgb(0, 128, 0)") << "the card container answers, not the nearer unnamed one";
  EXPECT_NE(d.get(leaf, "background-color"), "blue") << "the nearer one is 100px wide";
}

TEST(CssContainerResolve, NoContainerIsUnknownSoFalseAndANameAloneNeedsOne) {
  /* "If no ancestor is an eligible query container, then the container query is unknown for that element." */
  Doc d;
  const int a = d.add(0, "div", "a");
  const int leaf = d.add(a, "p", "leaf");
  d.sheets = {"#leaf { color: red } @container (width > 1px) { #leaf { color: green } } @container (not (width > 1px)) { #leaf { background-color: blue } } @container card { #leaf { margin-top: 1px } }"};
  d.build();
  ASSERT_EQ(d.status, GMARK_CSS_OK);
  EXPECT_EQ(d.get(leaf, "color"), "rgb(255, 0, 0)");
  EXPECT_NE(d.get(leaf, "background-color"), "blue") << "not unknown is unknown";
  d.own[a] = "container-type: size; container-name: card";
  d.boxes[a] = {10, 10};
  d.build();
  EXPECT_EQ(d.get(leaf, "margin-top"), "1px") << "a name alone: eligible as long as the name matches";
}

TEST(CssContainerResolve, AFeatureOfAnAxisTheContainerDoesNotContainIsUnknown) {
  /* "...or the query container does not support container size queries on the relevant axes, then the result of evaluating the size feature is unknown." */
  Doc d;
  const int c = d.add(0, "div", "c");
  const int leaf = d.add(c, "p", "leaf");
  d.own[c] = "container-type: inline-size";
  d.boxes[c] = {500, 300};
  d.sheets = {"#leaf { color: red } @container (height > 100px) { #leaf { color: green } } @container (not (height > 100px)) { #leaf { background-color: blue } } "
              "@container (width > 100px) { #leaf { margin-top: 2px } } @container (block-size > 100px) { #leaf { margin-left: 3px } } @container (inline-size > 100px) { #leaf { margin-right: 4px } } "
              "@container (aspect-ratio > 1) { #leaf { margin-bottom: 5px } } @container (orientation: landscape) { #leaf { padding-top: 6px } }"};
  d.build();
  ASSERT_EQ(d.status, GMARK_CSS_OK);
  EXPECT_EQ(d.get(leaf, "color"), "rgb(255, 0, 0)");
  EXPECT_NE(d.get(leaf, "background-color"), "blue") << "not unknown is unknown";
  EXPECT_EQ(d.get(leaf, "margin-top"), "2px");
  EXPECT_NE(d.get(leaf, "margin-left"), "3px") << "the block axis is not contained";
  EXPECT_EQ(d.get(leaf, "margin-right"), "4px");
  EXPECT_NE(d.get(leaf, "margin-bottom"), "5px") << "the ratio needs both axes";
  EXPECT_NE(d.get(leaf, "padding-top"), "6px");
}

TEST(CssContainerResolve, AContainerIsSelectedForTheWholeConditionSoAnInlineSizeOneIsPassedOverByABlockAxisFeature) {
  /* Both browsers select the query container among those that support every axis the condition asks about: `(width < 301px) or (height > 301px)` skips an inline-size
   * container (it has no block axis), finds none, and is unknown, though the width alone would have been true. An outer size container is chosen instead. */
  Doc d;
  const int outer = d.add(0, "div", "outer");
  const int inner = d.add(outer, "section", "inner");
  const int leaf = d.add(inner, "p", "leaf");
  const int alone = d.add(0, "div", "alone");
  const int alone_container = d.add(alone, "section", "ac");
  const int alone_leaf = d.add(alone_container, "p", "alone-leaf");
  d.own[outer] = "container-type: size";
  d.boxes[outer] = {900, 200};
  d.own[inner] = "container-type: inline-size";
  d.boxes[inner] = {250, 300};
  d.own[alone_container] = "container-type: inline-size";
  d.boxes[alone_container] = {250, 300};
  d.sheets = {"@container (width < 301px) or (height > 301px) { p { margin-left: 3px } } @container (width < 301px) { p { margin-top: 4px } } "
              "@container (aspect-ratio > 1) { p { margin-right: 5px } }"};
  d.build();
  ASSERT_EQ(d.status, GMARK_CSS_OK);
  EXPECT_NE(d.get(alone_leaf, "margin-left"), "3px") << "no container supports both axes: unknown, whatever the width says";
  EXPECT_EQ(d.get(alone_leaf, "margin-top"), "4px") << "the width alone is the inline axis";
  EXPECT_NE(d.get(alone_leaf, "margin-right"), "5px");
  EXPECT_NE(d.get(leaf, "margin-left"), "3px") << "the outer container is 900 wide and 200 tall: neither side holds";
  EXPECT_EQ(d.get(leaf, "margin-top"), "4px") << "the inner container answers the width alone";
  EXPECT_EQ(d.get(leaf, "margin-right"), "5px") << "the ratio needs both axes: the outer container answers, 900 by 200";
}

TEST(CssContainerResolve, LogicalFeaturesFollowTheWritingModeOfTheContainer) {
  /* inline-size is the size in the container's inline axis: the height of a vertical writing mode. */
  Doc d;
  const int c = d.add(0, "div", "c");
  const int leaf = d.add(c, "p", "leaf");
  d.own[c] = "container-type: size; writing-mode: vertical-rl";
  d.boxes[c] = {100, 700};
  d.sheets = {"@container (inline-size > 500px) { #leaf { color: green } } @container (block-size < 200px) { #leaf { background-color: blue } } @container (width < 200px) { #leaf { margin-top: 1px } }"};
  d.build();
  ASSERT_EQ(d.status, GMARK_CSS_OK);
  EXPECT_EQ(d.get(leaf, "color"), "rgb(0, 128, 0)");
  EXPECT_EQ(d.get(leaf, "background-color"), "rgb(0, 0, 255)");
  EXPECT_EQ(d.get(leaf, "margin-top"), "1px");
}

TEST(CssContainerResolve, ASizeQueryWithoutTheContentBoxCallbackIsUnsupportedNamingIt) {
  Doc d;
  const int c = d.add(0, "div", "c");
  const int leaf = d.add(c, "p", "leaf");
  d.own[c] = "container-type: size";
  d.give_content_box = false;
  d.sheets = {"@container (width > 1px) { #leaf { color: green } }"};
  d.build();
  EXPECT_EQ(d.status, GMARK_CSS_E_UNSUPPORTED);
  EXPECT_EQ(d.last_name, "container.size");
  (void)leaf;
}

TEST(CssContainerResolve, AContainerWithNoPrincipalBoxAnswersUnknown) {
  Doc d;
  const int c = d.add(0, "div", "c");
  const int leaf = d.add(c, "p", "leaf");
  d.own[c] = "container-type: size";
  d.sheets = {"#leaf { color: red } @container (width > 1px) { #leaf { color: green } }"};
  d.build(); /* no box for c */
  ASSERT_EQ(d.status, GMARK_CSS_OK);
  EXPECT_EQ(d.get(leaf, "color"), "rgb(255, 0, 0)");
}

TEST(CssContainerResolve, TheCostOfAWalkOverATreeIsTheRequestsTimesTheElements) {
  /* The resolution is memoized: the container of an element for a request is its parent's answer when the parent is not one, so n elements in a chain cost O(n) steps for each request. */
  for (int n : {50, 200, 800}) {
    Doc d;
    int parent = 0;
    std::string css;
    for (int i = 0; i < n; i++) {
      parent = d.add(parent, "div", "e" + std::to_string(i));
      if (i % 3 == 0) {
        d.own[parent] = std::string("container-type: inline-size; container-name: n") + std::to_string(i % 9);
        d.boxes[parent] = {100.0 + i, 50};
      }
    }
    const int leaf = parent;
    /* every div asks for its container, for four requests: the answer of an element is its parent's when the parent is not one, which is what the cache keeps */
    css = "@container n0 (min-width: 1px) { div { color: red } } @container n3 (min-width: 1px) { div { margin-top: 1px } } @container n6 (min-width: 1px) { div { margin-left: 1px } } "
          "@container (min-width: 1px) { div { margin-right: 1px } }";
    d.sheets = {css};
    d.build();
    ASSERT_EQ(d.status, GMARK_CSS_OK);
    EXPECT_LE(d.call.container_requests, 4u);
    EXPECT_LE(d.call.container_steps, static_cast<size_t>(n) * 4 + 8) << "n = " << n << ": at most the elements times the requests";
    (void)leaf;
  }
}

TEST(CssContainerStyle, AStyleQueryComparesComputedValues) {
  /* Conditional 5, 6.2: "A <style-feature-plain> evaluates to true if the computed value of the given property on the query container matches the given value (which is also computed with
     respect to the query container)". "A style feature without a value evaluates to true if the computed value is different from the initial value." */
  Doc d;
  const int c = d.add(0, "div", "c");
  const int leaf = d.add(c, "p", "leaf");
  d.own[c] = "--theme: dark; --n: 7; color: red; font-size: 20px; --w: 2em";
  d.sheets = {"@container style(--theme: dark) { #leaf { margin-top: 1px } } @container style(--theme: light) { #leaf { margin-bottom: 1px } } "
              "@container style(--theme) { #leaf { margin-left: 1px } } @container style(--absent) { #leaf { margin-right: 1px } } @container style(color: red) { #leaf { padding-top: 1px } } "
              "@container style(color: blue) { #leaf { padding-bottom: 1px } } @container style(color) { #leaf { padding-left: 1px } } @container style(font-size: 20px) { #leaf { padding-right: 1px } } "
              "@container style(--n > 5) { #leaf { order: 1 } } @container style(--n < 5) { #leaf { flex-grow: 1 } } @container style(3 < --n <= 7) { #leaf { z-index: 1 } } "
              "@container style(font-size: 30px) { #leaf { text-indent: 5px } } @container style(--w: 2em) { #leaf { flex-shrink: 4 } } @container style(--w: 40px) { #leaf { outline-offset: 1px } } "
              "@container not style(--theme: light) { #leaf { top: 1px } } @container style((--theme: dark) and (color: red)) { #leaf { left: 1px } } @container style(--theme: dark) and style(color: blue) { #leaf { right: 1px } } "
              "@container style(1em = 20px) { #leaf { column-gap: 3px } } @container style(1em > 20px) { #leaf { row-gap: 3px } } @container style(2em > 39px) { #leaf { flex-basis: 3px } }"};
  d.build();
  ASSERT_EQ(d.status, GMARK_CSS_OK);
  EXPECT_EQ(d.get(leaf, "margin-top"), "1px");
  EXPECT_NE(d.get(leaf, "margin-bottom"), "1px");
  EXPECT_EQ(d.get(leaf, "margin-left"), "1px") << "a custom property that is not the guaranteed-invalid value";
  EXPECT_NE(d.get(leaf, "margin-right"), "1px");
  EXPECT_EQ(d.get(leaf, "padding-top"), "1px");
  EXPECT_NE(d.get(leaf, "padding-bottom"), "1px");
  EXPECT_NE(d.get(leaf, "text-indent"), "5px") << "30px is not 20px, though the two are written with as many characters";
  EXPECT_EQ(d.get(leaf, "padding-left"), "1px") << "the color differs from its initial value";
  EXPECT_EQ(d.get(leaf, "padding-right"), "1px");
  EXPECT_EQ(d.get(leaf, "order"), "1") << "style-range: 7 > 5";
  EXPECT_NE(d.get(leaf, "flex-grow"), "1");
  EXPECT_EQ(d.get(leaf, "z-index"), "1") << "3 < 7 <= 7";
  EXPECT_EQ(d.get(leaf, "flex-shrink"), "4") << "2em is 40px on a 20px container: the value is computed on the container";
  EXPECT_NE(d.get(leaf, "outline-offset"), "1px");
  EXPECT_EQ(d.get(leaf, "top"), "1px");
  EXPECT_EQ(d.get(leaf, "left"), "1px");
  EXPECT_NE(d.get(leaf, "right"), "1px");
  EXPECT_EQ(d.get(leaf, "column-gap"), "3px") << "a range operand's font-relative length is the query container's: 1em is 20px";
  EXPECT_NE(d.get(leaf, "row-gap"), "3px");
  EXPECT_EQ(d.get(leaf, "flex-basis"), "3px");
}

TEST(CssContainerStyle, ARevertedValueIsFalseAndAWideKeywordIsComputedOnTheContainer) {
  /* "Cascade-dependent keywords, such as revert and revert-layer, are invalid as values in a style feature, and cause the container style query to be false." "The remaining non-cascade-dependent
     CSS-wide keywords are computed with respect to the query container." */
  Doc d;
  const int c = d.add(0, "div", "c");
  const int leaf = d.add(c, "p", "leaf");
  d.own[c] = "color: red";
  d.sheets = {"@container style(color: revert) { #leaf { margin-top: 1px } } @container style(color: inherit) { #leaf { margin-bottom: 1px } } @container style(color: initial) { #leaf { margin-left: 1px } }"};
  d.build();
  ASSERT_EQ(d.status, GMARK_CSS_OK);
  EXPECT_NE(d.get(leaf, "margin-top"), "1px");
  EXPECT_NE(d.get(leaf, "margin-bottom"), "1px") << "the container's parent (the root of the tree) has the initial color, the container red";
  EXPECT_NE(d.get(leaf, "margin-left"), "1px");
}

TEST(CssContainerScroll, ScrollStateQueriesReadThePhysicalStateThroughTheFlow) {
  /* Conditional 5, 6.3: "The logical edges map to physical based on the direction and writing-mode of the query container. None of the values match if the query container is not sticky positioned." */
  Doc d;
  const int c = d.add(0, "div", "c");
  const int leaf = d.add(c, "p", "leaf");
  d.own[c] = "container-type: scroll-state";
  GMARK_CSS_Container_Scroll_State st;
  std::memset(&st, 0, sizeof st);
  st.sticky = true;
  st.stuck = GMARK_CSS_EDGE_TOP;
  st.scroll_container = true;
  st.scrollable = GMARK_CSS_EDGE_BOTTOM;
  d.scroll[c] = st;
  d.sheets = {"@container scroll-state(stuck: top) { #leaf { margin-top: 1px } } @container scroll-state(stuck: left) { #leaf { margin-left: 1px } } @container scroll-state(stuck: block-start) { #leaf { margin-right: 1px } } "
              "@container scroll-state(scrollable: block-end) { #leaf { margin-bottom: 1px } } @container scroll-state(scrollable: y) { #leaf { padding-top: 1px } } @container scroll-state(scrollable: x) { #leaf { padding-left: 1px } } "
              "@container scroll-state(stuck: none) { #leaf { padding-right: 1px } } @container scroll-state((stuck: top) and (scrollable: bottom)) { #leaf { padding-bottom: 1px } } "
              "@container (width > 1px) { #leaf { top: 1px } } @container scroll-state(snapped: none) { #leaf { left: 1px } }"};
  d.build();
  ASSERT_EQ(d.status, GMARK_CSS_OK);
  EXPECT_EQ(d.get(leaf, "margin-top"), "1px");
  EXPECT_NE(d.get(leaf, "margin-left"), "1px");
  EXPECT_EQ(d.get(leaf, "margin-right"), "1px") << "block-start is top in horizontal-tb";
  EXPECT_EQ(d.get(leaf, "margin-bottom"), "1px");
  EXPECT_EQ(d.get(leaf, "padding-top"), "1px");
  EXPECT_NE(d.get(leaf, "padding-left"), "1px");
  EXPECT_NE(d.get(leaf, "padding-right"), "1px") << "the container is stuck, so `none` does not match";
  EXPECT_EQ(d.get(leaf, "padding-bottom"), "1px");
  EXPECT_NE(d.get(leaf, "top"), "1px") << "a size query needs a size container: this one is a scroll-state container";
  EXPECT_EQ(d.get(leaf, "left"), "1px") << "not a snap target";
}

TEST(CssContainerScroll, ScrollStateWithoutTheCallbackIsUnsupportedNamingIt) {
  Doc d;
  const int c = d.add(0, "div", "c");
  d.add(c, "p", "leaf");
  d.own[c] = "container-type: scroll-state";
  d.give_scroll = false;
  d.sheets = {"@container scroll-state(stuck: top) { #leaf { color: green } }"};
  d.build();
  EXPECT_EQ(d.status, GMARK_CSS_E_UNSUPPORTED);
  EXPECT_EQ(d.last_name, "container.scroll_state");
}

TEST(CssContainerAnchored, AnAnchoredQueryAsksTheCallerAboutTheFallback) {
  Doc d;
  const int c = d.add(0, "div", "c");
  const int leaf = d.add(c, "p", "leaf");
  d.own[c] = "container-type: normal";
  d.sheets = {"@container anchored(fallback: right) { #leaf { margin-top: 1px } } @container anchored(fallback: none) { #leaf { margin-left: 1px } } @container anchored(fallback) { #leaf { margin-right: 1px } }"};
  d.build();
  ASSERT_EQ(d.status, GMARK_CSS_OK) << "no container has the anchored type: nothing is selected";
  EXPECT_NE(d.get(leaf, "margin-left"), "1px");
}

TEST(CssContainerPseudo, TheOriginatingElementOfAPseudoElementIsACandidateContainer) {
  /* Conditional 5, 5: "::before, ::after, ::marker, and ::backdrop query their originating elements". */
  Doc d;
  const int c = d.add(0, "div", "c");
  d.own[c] = "container-type: inline-size";
  d.boxes[c] = {100, 100};
  d.sheets = {"#c::before { content: 'x' } @container (width < 150px) { #c::before { color: green } } @container (width < 150px) { #c { background-color: blue } }"};
  d.build();
  ASSERT_EQ(d.status, GMARK_CSS_OK);
  GMARK_CSS_Status st = GMARK_CSS_OK;
  GMARK_CSS_Computed_Style * before = d.compute(c, "::before", &st);
  ASSERT_EQ(st, GMARK_CSS_OK);
  EXPECT_EQ(cq::value_of(before, "color"), "rgb(0, 128, 0)") << "the container is the element itself";
  gmark_css_computed_free(before);
  EXPECT_NE(d.get(c, "background-color"), "blue") << "an element is never its own query container";
}

TEST(CssContainerStarting, StartingStyleRecordsTakePartOnlyWhenAsked) {
  /* Transitions 2: the starting style is the style the element would have had with the rules of @starting-style as ordinary rules. */
  Doc d;
  const int a = d.add(0, "div", "a");
  d.sheets = {"#a { opacity: 1 } @starting-style { #a { opacity: 0 } } #a { color: red }"};
  d.build();
  ASSERT_EQ(d.status, GMARK_CSS_OK);
  EXPECT_EQ(d.get(a, "opacity"), "1");
  d.starting_style = true;
  d.build();
  EXPECT_EQ(d.get(a, "opacity"), "0") << "the later of the two in the cascade";
  EXPECT_EQ(d.get(a, "color"), "rgb(255, 0, 0)");
}

TEST(CssContainerLimits, TooManyDistinctRequestsIsALimitNotAWrongAnswer) {
  Doc d;
  d.add(0, "div", "a");
  std::string css;
  for (int i = 0; i < 12; i++) {
    css += "@container n" + std::to_string(i) + " (width > 1px) { #a { color: red } } ";
  }
  d.sheets = {css};
  GMARK_CSS_Conditions_Options co = gmark_css_conditions_options_default();
  co.max_container_requests = 8;
  /* the Doc builds its own conditions object; build the index by hand with this one */
  GMARK_CSS_Conditions * c = nullptr;
  ASSERT_EQ(gmark_css_conditions_new(cq::R(), &co, &c), GMARK_CSS_OK);
  GMARK_CSS_Rule_Index_Options io = gmark_css_rule_index_options_default();
  io.conditions = c;
  GMARK_CSS_Rule_Index * ix = nullptr;
  ASSERT_EQ(gmark_css_rule_index_new(cq::R(), &io, &ix), GMARK_CSS_OK);
  css_test::Parsed p;
  css_test::parse_into(p, gmark_css_parse_stylesheet, css);
  GMARK_CSS_Sheet * s = nullptr;
  ASSERT_EQ(gmark_css_sheet_compile(p.tree, cq::R(), nullptr, &s, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Sheet_Registration reg;
  std::memset(&reg, 0, sizeof reg);
  reg.origin = GMARK_CSS_ORIGIN_AUTHOR;
  GMARK_CSS_Rule_Index_Result res;
  EXPECT_EQ(gmark_css_rule_index_add_sheet(ix, s, &reg, &res), GMARK_CSS_E_LIMIT_CONTAINER);
  EXPECT_STREQ(res.name, "max_container_requests");
  gmark_css_sheet_free(s);
  gmark_css_rule_index_free(ix);
  gmark_css_conditions_free(c);
}

TEST(CssContainerCache, ACallThatIsSharedAnswersAsOneThatIsNot) {
  Doc d;
  const int a = d.add(0, "div", "a");
  const int b = d.add(a, "div", "b");
  const int c = d.add(b, "p", "c");
  d.own[a] = "container-type: inline-size; container-name: x";
  d.own[b] = "container-type: inline-size";
  d.boxes[a] = {300, 10};
  d.boxes[b] = {120, 10};
  d.sheets = {"@container x (width > 200px) { #c { color: green } } @container (width > 200px) { #c { background-color: blue } }"};
  d.build();
  ASSERT_EQ(d.status, GMARK_CSS_OK);
  const std::string shared = d.get(c, "color") + "/" + d.get(c, "background-color");
  /* the same document with a fresh call for every element */
  GMARK_CSS_Status st;
  gmark_css_condition_call_free(&d.call);
  GMARK_CSS_Computed_Style * again = d.compute(c, nullptr, &st);
  ASSERT_EQ(st, GMARK_CSS_OK);
  EXPECT_EQ(cq::value_of(again, "color") + "/" + cq::value_of(again, "background-color"), shared);
  gmark_css_computed_free(again);
  EXPECT_EQ(shared, "rgb(0, 128, 0)/" + d.get(c, "background-color"));
  EXPECT_NE(d.get(c, "background-color"), "blue");
}

namespace {

/* An allocator that gives back, for a request, the block most recently freed with the same size (and only then a new one): what a C library's free list tends to do, made certain, so that a
 * query parsed after another was freed is at the first one's address whatever the C library does (a test that waited for the library to do it passed in two runs of three). */
struct ReuseAllocator {
  struct Block { size_t n; Block * next; };
  std::vector<Block *> freed, all;
  static void * get(void * c, size_t n) {
    auto * self = static_cast<ReuseAllocator *>(c);
    for (size_t i = self->freed.size(); i-- > 0;) {
      if (self->freed[i]->n == n) {
        Block * b = self->freed[i];
        self->freed.erase(self->freed.begin() + static_cast<std::ptrdiff_t>(i));
        return reinterpret_cast<char *>(b) + 16;
      }
    }
    auto * b = static_cast<Block *>(std::malloc(16 + n));
    if (!b) {
      return nullptr;
    }
    b->n = n;
    self->all.push_back(b);
    return reinterpret_cast<char *>(b) + 16;
  }
  static void * m(void * c, size_t n) { return get(c, n ? n : 1); }
  static void * z(void * c, size_t k, size_t n) {
    if (n && k > SIZE_MAX / n) {
      return nullptr;
    }
    const size_t total = k * n;
    void * p = get(c, total != 0 ? total : 1);
    if (p) {
      std::memset(p, 0, total);
    }
    return p;
  }
  static void f(void * c, void * p) {
    if (p) {
      static_cast<ReuseAllocator *>(c)->freed.push_back(reinterpret_cast<Block *>(static_cast<char *>(p) - 16));
    }
  }
  static void * r(void * c, void * p, size_t n) {
    void * q = get(c, n ? n : 1);
    if (q && p) {
      const size_t old = reinterpret_cast<Block *>(static_cast<char *>(p) - 16)->n;
      std::memcpy(q, p, old < n ? old : n);
      f(c, p);
    }
    return q;
  }
  GMARK_Allocator allocator() { return GMARK_Allocator{this, m, z, r, f}; }
  ~ReuseAllocator() {
    for (Block * b : all) {
      std::free(b);
    }
  }
};

bool eval_transient(Doc & d, const std::string & q, int element, GMARK_CSS_Condition_Call * call, GMARK_CSS_Status * st) {
  static ReuseAllocator reuse;
  static const GMARK_Allocator alloc = reuse.allocator();
  GMARK_CSS_Media_Options options = gmark_css_media_options_default();
  options.allocator = &alloc;
  GMARK_CSS_Container_Query * query = nullptr;
  EXPECT_EQ(gmark_css_container_parse(q.data(), q.size(), &options, &query, nullptr), GMARK_CSS_OK);
  bool m = false;
  *st = gmark_css_conditions_evaluate_container(d.cond, query, synth::Tree::H(element), false, call, &m);
  gmark_css_media_list_free(query);
  return m;
}

}  // namespace

TEST(CssContainerCache, AQueryFreedAndAnotherMadeInItsPlaceIsNotAnsweredFromTheMemo) {
  /* The memo of a call is keyed by the serial of the list a query is of, not by its address: a parsed query that is freed leaves its address for the next
   * one (the allocator gives the same block back), and an answer remembered for the first must not be given to the second. 200 transient queries, true and
   * false alternately, one call, and the container named by a copy of the name the call owns. */
  Doc d;
  const int outer = d.add(0, "div", "outer");
  const int leaf = d.add(outer, "p", "leaf");
  d.own[outer] = "container-type: inline-size; container-name: card";
  d.boxes[outer] = {500, 300};
  d.build();
  ASSERT_EQ(d.status, GMARK_CSS_OK);
  GMARK_CSS_Condition_Call call;
  gmark_css_condition_call_init(&call);
  GMARK_CSS_Status st = GMARK_CSS_OK;
  int wrong = 0;
  for (int i = 0; i < 200; i++) {
    const bool want = (i % 2) != 0;
    /* a name of a different length each time, so that a borrowed name pointer would read freed memory (a sanitizer sees it) */
    const std::string name = i % 3 == 0 ? "card" : (i % 3 == 1 ? "card" : "");
    const std::string q = (name.empty() ? "" : name + " ") + (want ? "(width > 100px)" : "(width > 900px)");
    const bool got = eval_transient(d, q, leaf, &call, &st);
    ASSERT_EQ(st, GMARK_CSS_OK);
    wrong += got != want;
  }
  EXPECT_EQ(wrong, 0);
  EXPECT_EQ(call.container_requests, 2u) << "two requests: any container, and the one named card";
  gmark_css_condition_call_free(&call);
}

TEST(CssContainerCache, AQueryThatIsKeptKeepsItsMemo) {
  /* The other side: the same parsed query asked twice by one call is answered once. */
  Doc d;
  const int outer = d.add(0, "div", "outer");
  const int leaf = d.add(outer, "p", "leaf");
  d.own[outer] = "container-type: inline-size";
  d.boxes[outer] = {500, 300};
  d.build();
  ASSERT_EQ(d.status, GMARK_CSS_OK);
  GMARK_CSS_Container_Query * query = nullptr;
  ASSERT_EQ(gmark_css_container_parse("(width > 100px)", 15, nullptr, &query, nullptr), GMARK_CSS_OK);
  GMARK_CSS_Condition_Call call;
  gmark_css_condition_call_init(&call);
  bool m = false;
  ASSERT_EQ(gmark_css_conditions_evaluate_container(d.cond, query, synth::Tree::H(leaf), false, &call, &m), GMARK_CSS_OK);
  EXPECT_TRUE(m);
  const size_t first = call.container_evaluations;
  ASSERT_EQ(gmark_css_conditions_evaluate_container(d.cond, query, synth::Tree::H(leaf), false, &call, &m), GMARK_CSS_OK);
  EXPECT_TRUE(m);
  EXPECT_EQ(call.container_evaluations, first) << "answered from the memo";
  gmark_css_condition_call_free(&call);
  gmark_css_media_list_free(query);
}

TEST(CssContainerResolve, TheElementBitOfANodeIsReadForTheRecordsOwnNode) {
  /* The index keeps what it learned of each condition node (does it hold, does it depend on the element) by node, and a record reads the node it is inside: a
     container record that sits after records of other groups is still asked of its container. */
  Doc d;
  const int c = d.add(0, "div", "c");
  const int leaf = d.add(c, "p", "leaf", {"leaf"});
  d.own[c] = "container-type: inline-size";
  d.boxes[c] = {500, 100};
  d.sheets = {".a { color: red } @media (min-width: 1px) { .b { margin-top: 1px } .leaf { margin-left: 2px } } @container (min-width: 99999px) { .leaf { padding-top: 7px } } "
              "@container (min-width: 1px) { .leaf { padding-left: 8px } } @media (min-width: 2px) { .d { margin-right: 3px } }"};
  d.build();
  ASSERT_EQ(d.status, GMARK_CSS_OK);
  EXPECT_EQ(d.get(leaf, "margin-left"), "2px");
  EXPECT_NE(d.get(leaf, "padding-top"), "7px") << "the container is 500px wide";
  EXPECT_EQ(d.get(leaf, "padding-left"), "8px");
}
