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
 * The container query lengths (`cqw`, `cqh`, `cqi`, `cqb`, `cqmin`, `cqmax`) of the styles a CSSOM document computes (css_cssom_computed.h, "Container query lengths"): the query container of
 * each axis, the fallback to the small viewport, the caller's own `container_size`, what a caller with no layout gets, the pseudo-elements, the invalidation and the dependency report.
 */

#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "../cssom_computed_test_support.h"
#include "../tree_test_support.h"

using namespace cc;

namespace {

/* The default environment's small viewport is 1280 by 800. */

std::string html(const std::string & css, const std::string & body) {
  return "<!DOCTYPE html><html><head><style>" + css + "</style></head><body>" + body + "</body></html>";
}

const char * kUnits = "#t { width: 1cqw; height: 1cqh; margin-left: 1cqi; margin-top: 1cqb; margin-right: 1cqmin; margin-bottom: 1cqmax }";
const char * kNested = "<div id=o><div id=i><div id=t>x</div></div></div>";

std::string nested_page(const std::string & more = "") {
  return html(std::string("#o { container-type: size } #i { container-type: inline-size } ") + kUnits + more, kNested);
}

/// The boxes a layout would have: the content box of each container, by element; every call counted.
struct Boxes {
  std::map<const void *, GMARK_CSS_Container_Metrics> of;
  size_t asked = 0;
  static bool box(void * user, GMARK_CSS_Element_Handle element, GMARK_CSS_Container_Pseudo, GMARK_CSS_Container_Metrics * out);
};

/* The interface's `user` is the document's, so the test's table is found through a global, as a caller with a table of its own would keep it. */
Boxes * g_boxes = nullptr;
/* whether the conditions object of a Page is given the tree; the document has it either way */
bool g_conditions_tree = true;

/// The box tree of a layout: the pairs (candidate, querying element) whose boxes are not one inside the other, and what was asked.
struct BoxTree {
  std::set<std::pair<const void *, const void *>> outside;
  std::set<std::string> outside_pseudo;   ///< Pseudo-elements, by name, that sit outside every candidate.
  struct Asked {
    const void * container;
    const void * element;
    bool of_pseudo;
    std::string pseudo;
  };
  std::vector<Asked> asked;
  static bool contains(void * user, GMARK_CSS_Element_Handle container, GMARK_CSS_Container_Pseudo, GMARK_CSS_Element_Handle element, bool of_pseudo, const GMARK_CSS_Selector_List * pseudo);
  bool was_asked(const void * container, const void * element, const std::string & pseudo = "") const {
    for (const Asked & a : asked) {
      if (a.container == container && a.element == element && a.pseudo == pseudo && a.of_pseudo == !pseudo.empty()) {
        return true;
      }
    }
    return false;
  }
};
/* a Page gives its conditions object the box tree when one is set here as it is made */
BoxTree * g_tree = nullptr;

bool BoxTree::contains(void *, GMARK_CSS_Element_Handle container, GMARK_CSS_Container_Pseudo, GMARK_CSS_Element_Handle element, bool of_pseudo, const GMARK_CSS_Selector_List * pseudo) {
  std::string name;
  if (pseudo) {
    char * buffer = nullptr;
    size_t n = 0;
    EXPECT_EQ(gmark_css_selector_serialize_buffer(pseudo, nullptr, &buffer, &n), GMARK_CSS_OK);
    name.assign(buffer, n);
    gmark_css_selector_buffer_free(nullptr, buffer);
  }
  g_tree->asked.push_back({container, element, of_pseudo, name});
  return !g_tree->outside_pseudo.count(name) && !g_tree->outside.count({container, element});
}

bool Boxes::box(void *, GMARK_CSS_Element_Handle element, GMARK_CSS_Container_Pseudo, GMARK_CSS_Container_Metrics * out) {
  g_boxes->asked++;
  const auto it = g_boxes->of.find(element);
  if (it == g_boxes->of.end()) {
    return false;
  }
  *out = it->second;
  return true;
}

/// A page, with the document's container interface given to a conditions object: with the layout's `content_box`, or without it (a caller with no layout).
struct Page : Cs {
  GMARK_CSS_Conditions * conditions = nullptr;
  Boxes boxes;
  explicit Page(const std::string & source, bool with_boxes = true, const std::function<void(GMARK_CSSOM_Config &)> & tweak = nullptr, const GMARK_Allocator * alloc = nullptr)
      : Cs(source, tweak, alloc) {
    g_boxes = &boxes;
    GMARK_CSS_Container_Interface ci;
    EXPECT_EQ(gmark_cssom_document_container_interface(d(), &ci), GMARK_CSS_OK);
    if (with_boxes) {
      ci.content_box = &Boxes::box;
    }
    if (g_tree) {
      ci.box_contains = &BoxTree::contains;
    }
    GMARK_CSS_Conditions_Options co = gmark_css_conditions_options_default();
    co.element_interface = g_conditions_tree ? gmark_css_markup_interface(page->adapter) : nullptr;
    co.container = &ci;
    EXPECT_EQ(gmark_css_conditions_new(R(), &co, &conditions), GMARK_CSS_OK);
    EXPECT_EQ(gmark_cssom_document_set_conditions(d(), conditions, nullptr), GMARK_CSS_OK);
  }
  ~Page() {
    gmark_cssom_document_set_conditions(d(), nullptr, nullptr);
    gmark_css_conditions_free(conditions);
  }
  void size(const char * selector, double width, double height) {
    boxes.of[handle(selector)] = {width, height};
  }
  std::string of(const char * selector, const std::string & property, const char * pseudo = nullptr) {
    Decl x = computed(selector, pseudo);
    return x.d ? get(x.d, property) : "<no declaration>";
  }
  /// The status of a read of `property`, and the name the failure gives.
  GMARK_CSS_Status read_status(const char * selector, std::string * callback, const char * pseudo = nullptr) {
    Decl x = computed(selector, pseudo);
    size_t n = 0;
    const GMARK_CSS_Status st = gmark_cssom_decl_length(x.d, &n);
    GMARK_CSSOM_Computed_Failure f;
    std::memset(&f, 0, sizeof f);
    EXPECT_EQ(gmark_cssom_computed_failure(d(), &f), GMARK_CSS_OK);
    *callback = st == GMARK_CSS_OK ? "" : f.callback;
    return st;
  }
  std::string six(const char * selector = "#t") {
    return of(selector, "width") + " " + of(selector, "height") + " " + of(selector, "margin-left") + " " + of(selector, "margin-top") + " " + of(selector, "margin-right") + " " +
        of(selector, "margin-bottom");
  }
};

struct Line {
  const void * element;
  const void * container;
  uint32_t kinds;
  uint32_t assumed;
};

std::vector<Line> report(GMARK_CSSOM_Document * document) {
  const GMARK_CSS_Condition_Call * call = nullptr;
  EXPECT_EQ(gmark_cssom_document_container_reads(document, &call), GMARK_CSS_OK);
  size_t n = 0;
  EXPECT_EQ(gmark_css_condition_call_read_count(call, &n), GMARK_CSS_OK);
  std::vector<Line> out;
  for (size_t i = 0; i < n; i++) {
    GMARK_CSS_Container_Read r;
    std::memset(&r, 0, sizeof r);
    r.size = sizeof r;
    EXPECT_EQ(gmark_css_condition_call_read(call, i, &r), GMARK_CSS_OK);
    EXPECT_EQ(r.pseudo, nullptr) << "the document reports a pseudo-element's reads as lines of its element";
    out.push_back({r.element, r.container, r.kinds, r.assumed});
  }
  return out;
}

uint32_t kinds_of(const std::vector<Line> & lines, const void * element, const void * container) {
  uint32_t kinds = 0;
  for (const Line & l : lines) {
    if (l.element == element && l.container == container) {
      kinds |= l.kinds;
    }
  }
  return kinds;
}

TEST(CssomContainerUnits, EachAxisHasTheNearestContainerThatAcceptsIt) {
  Page p(nested_page());
  p.size("#o", 800, 600);
  p.size("#i", 400, 300);
  /* the inline-size container answers the width and the inline axis; the height and the block axis are the size container's */
  EXPECT_EQ(p.six(), "4px 6px 4px 6px 4px 6px");
}

/* `cqi` and `cqb` are the inline and block axes of the element that reads them, as in both browsers; each physical axis then has its own query container. */
TEST(CssomContainerUnits, TheInlineAndBlockAxesAreTheElementsOwn) {
  Page p(nested_page(" #i, #o { writing-mode: vertical-rl } #t { writing-mode: horizontal-tb }"));
  p.size("#o", 800, 600);
  p.size("#i", 400, 300);
  /* the containers write vertically, so `#i` (inline-size) contains the height only: cqw and, the element writing horizontally, cqi are the width and come from `#o`; cqh and cqb from `#i` */
  EXPECT_EQ(p.six(), "8px 3px 8px 3px 3px 8px");
  Page q(nested_page(" #t { writing-mode: vertical-lr }"));
  q.size("#o", 800, 600);
  q.size("#i", 400, 300);
  /* the containers write horizontally: `#i` contains the width. The element's inline axis is the height (from `#o`), its block axis the width (from `#i`) */
  EXPECT_EQ(q.six(), "4px 6px 6px 4px 4px 6px");
}

TEST(CssomContainerUnits, AContainerThatDoesNotAcceptTheElementsAxisIsPassedOver) {
  Page p(html("#v { container-type: inline-size; writing-mode: vertical-rl } #u { writing-mode: horizontal-tb; width: 10cqh; height: 10cqi }", "<div id=v><div id=u></div></div>"));
  p.size("#v", 60, 150);
  EXPECT_EQ(p.of("#u", "width"), "15px") << "the container's inline axis is the height";
  EXPECT_EQ(p.of("#u", "height"), "128px") << "the element's inline axis is the width, which no container accepts: the small viewport's";
}

TEST(CssomContainerUnits, APseudoElementReadsItsOwnAxes) {
  Page p(html("#o { container-type: size } #t::before { content: 'x'; writing-mode: vertical-rl; width: 1cqi; height: 1cqb }", "<div id=o><div id=t></div></div>"));
  p.size("#o", 800, 600);
  EXPECT_EQ(p.of("#t", "width", "::before"), "6px");
  EXPECT_EQ(p.of("#t", "height", "::before"), "8px");
}

/* A registered custom property is computed before the properties of the element, the writing mode among them: its units of the inline and block axes still know which way the element writes. */
TEST(CssomContainerUnits, ARegisteredLengthReadsTheElementsAxes) {
  Page p(html("@property --i { syntax: '<length>'; inherits: false; initial-value: 0px } @property --v { syntax: '<length>'; inherits: false; initial-value: 0px }"
              "#o { container-type: size } #t { --i: 1cqi; --v: 1vi; writing-mode: vertical-rl }",
             "<div id=o><div id=t></div></div>"));
  p.size("#o", 800, 600);
  EXPECT_EQ(p.of("#t", "--i"), "6px");
  EXPECT_EQ(p.of("#t", "--v"), "8px");
}

/* So does a `style()` range of an `if()` in a custom property, which is computed there too. */
TEST(CssomContainerUnits, AnIfOfACustomPropertyReadsTheElementsAxes) {
  Page p(html("#o { container-type: size } #t { --q: if(style(1cqi < 7px): height; else: width); writing-mode: vertical-rl }", "<div id=o><div id=t></div></div>"));
  p.size("#o", 800, 600);
  EXPECT_EQ(p.of("#t", "--q"), "height");
}

/* A writing mode that reads the value that reads the writing mode is a cycle. */
TEST(CssomContainerUnits, AWritingModeThatDependsOnItsOwnAxisIsACycle) {
  Page p(html("@property --i { syntax: '<length>'; inherits: false; initial-value: 7px } #t { --i: 1cqi; writing-mode: var(--i) }", "<div id=t></div>"));
  EXPECT_EQ(p.of("#t", "writing-mode"), "horizontal-tb");
  EXPECT_EQ(p.of("#t", "--i"), "7px");
}

/* A unit in a feature value is read by the query container, so it is that container's axes. */
TEST(CssomContainerUnits, AUnitInASizeFeatureReadsTheQueryContainersAxes) {
  const std::string css =
      "#o { container-type: size } #c { container: c / size; writing-mode: vertical-rl }"
      "#t { writing-mode: horizontal-tb }"
      "@container c (width > 1cqi) { #t { --i: over } }"   /* 1cqi on #c is 1% of the height of #o: 6px */
      "@container c (width <= 1cqi) { #t { --i: under } }"
      "@container c (width > 1cqb) { #t { --b: over } }"   /* 1% of the width: 8px */
      "@container c (width <= 1cqb) { #t { --b: under } }";
  Page p(html(css, "<div id=o><div id=c><div id=t></div></div></div>"));
  p.size("#o", 800, 600);
  p.size("#c", 7, 7);
  ASSERT_EQ(gmark_cssom_document_track_container_reads(p.d(), true), GMARK_CSS_OK);
  EXPECT_EQ(p.of("#t", "--i"), "over");
  EXPECT_EQ(p.of("#t", "--b"), "under");
  EXPECT_NE(kinds_of(report(p.d()), p.handle("#t"), p.handle("#c")) & GMARK_CSS_CONTAINER_READ_STYLE, 0u) << "which axis is which is the container's writing mode";
}

TEST(CssomContainerUnits, WithNoContainerAUnitIsOfTheSmallViewport) {
  Page p(html(kUnits, kNested));
  EXPECT_EQ(p.six(), "12.8px 8px 12.8px 8px 8px 12.8px");
  EXPECT_EQ(p.boxes.asked, 0u);
}

TEST(CssomContainerUnits, AnAxisWithNoContainerFallsBackAloneAndSoDoesTheOnlyContainerWithNoBox) {
  Page p(html(std::string("#i { container-type: inline-size } ") + kUnits, kNested));
  p.size("#i", 400, 300);
  EXPECT_EQ(p.six(), "4px 8px 4px 8px 4px 8px");
  /* `content_box` says false: the container has no principal box */
  p.boxes.of.clear();
  gmark_cssom_document_containers_changed(p.d());
  EXPECT_EQ(p.six(), "12.8px 8px 12.8px 8px 8px 12.8px");
}

/* Conditional 5: "The query container for each axis is the nearest ancestor container that accepts container size queries on that axis", and a size feature of a container with no principal
   box is unknown, so such a container accepts none: both browsers give the units of the container above it, while a condition that selects it stays unknown. */
TEST(CssomContainerUnits, AContainerWithNoBoxAcceptsNoSizeQueriesSoTheSearchGoesOnAboveIt) {
  Page p(html(std::string("#o, #i { container-type: size } @container (width > 0px) { #t { --q: yes } } @container not (width > 0px) { #t { --q: no } } ") + kUnits, kNested));
  p.size("#o", 800, 600);
  EXPECT_EQ(p.six(), "8px 6px 8px 6px 6px 8px") << "`#i` has no box: `#o` answers";
  EXPECT_EQ(p.of("#t", "--q"), "") << "the condition selects `#i` and is unknown";
  p.size("#i", 400, 300);
  gmark_cssom_document_containers_changed(p.d());
  EXPECT_EQ(p.six(), "4px 3px 4px 3px 3px 4px");
  EXPECT_EQ(p.of("#t", "--q"), "yes");
  p.boxes.of.clear();
  gmark_cssom_document_containers_changed(p.d());
  EXPECT_EQ(p.six(), "12.8px 8px 12.8px 8px 8px 12.8px") << "neither has a box";
}

/* A caller with no layout: no `content_box`. Where nothing is a container the viewport is the answer the specification gives; where something is, only the caller knows its size. */
TEST(CssomContainerUnits, ACallerWithNoLayoutGetsTheViewportOrIsToldWhatIsMissing) {
  Page p(html("#o { container-type: size } #t { width: 1cqw } #u { width: 1cqw; color: rgb(1 2 3) }", "<div id=o><div id=t></div></div><div id=u></div>"), false);
  EXPECT_EQ(p.of("#u", "width"), "12.8px");
  std::string callback;
  EXPECT_EQ(p.read_status("#t", &callback), GMARK_CSS_E_UNSUPPORTED);
  EXPECT_EQ(callback, "container.size");
  /* and with no conditions object given at all, which is the default of a document */
  Cs bare(html("#o { container-type: size } #t { width: 1cqw }", "<div id=o><div id=t></div></div><div id=u></div>"));
  Decl x = bare.computed("#t");
  size_t n = 0;
  EXPECT_EQ(gmark_cssom_decl_length(x.d, &n), GMARK_CSS_E_UNSUPPORTED);
  GMARK_CSSOM_Computed_Failure f;
  ASSERT_EQ(gmark_cssom_computed_failure(bare.doc->d, &f), GMARK_CSS_OK);
  EXPECT_STREQ(f.callback, "container.size");
  EXPECT_EQ(bare.value("#u", "width"), "auto") << "an element that uses no unit is read as before";
}

TEST(CssomContainerUnits, AColorThatCannotBeAnsweredStaysAsWritten) {
  Page p(html("#o { container-type: size } #t { color: rgb(calc(1cqw / 1px) 0 0) }", "<div id=o><div id=t></div></div>"), false);
  const std::string without = p.of("#t", "color");
  EXPECT_NE(without.find("cqw"), std::string::npos) << without;
  Page q(html("#o { container-type: size } #t { color: rgb(calc(1cqw / 1px) 0 0) }", "<div id=o><div id=t></div></div>"));
  q.size("#o", 800, 600);
  EXPECT_EQ(q.of("#t", "color"), "rgb(8, 0, 0)");
}

/* The caller's own `container_size` answers every unit and the document asks nothing; its `found` of false is "no eligible container". */
struct Override {
  static std::map<int, double> by_axis;
  static size_t asked;
  static GMARK_CSS_Status size(void *, GMARK_CSS_Element_Handle, GMARK_CSS_Container_Axis axis, double * px, bool * found) {
    asked++;
    const auto it = by_axis.find(static_cast<int>(axis));
    if (it != by_axis.end()) {
      *px = it->second;
      *found = true;
    }
    return GMARK_CSS_OK;
  }
  static void install(GMARK_CSSOM_Config & config) {
    static GMARK_CSS_Environment env;
    env = gmark_css_environment_default();
    env.container_size = &Override::size;
    config.environment = &env;
  }
};
std::map<int, double> Override::by_axis;
size_t Override::asked = 0;

TEST(CssomContainerUnits, TheCallersContainerSizeWins) {
  Override::by_axis = {{GMARK_CSS_CONTAINER_WIDTH, 1000}};
  Override::asked = 0;
  Page p(nested_page(), true, &Override::install);
  p.size("#o", 800, 600);
  p.size("#i", 400, 300);
  EXPECT_EQ(p.six(), "10px 8px 10px 8px 8px 10px") << "the height and the block axis got no container: the small viewport, not the document's containers";
  EXPECT_GT(Override::asked, 0u);
  EXPECT_EQ(p.boxes.asked, 0u) << "the document has no size source of its own beside the caller's";
}

TEST(CssomContainerUnits, AComputeContextOfTheCallersWithoutContainerSizeIsAnsweredByTheDocument) {
  Page p(nested_page());
  p.size("#o", 800, 600);
  p.size("#i", 400, 300);
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.small_viewport.width = 1000;
  GMARK_CSS_Compute_Context * context = nullptr;
  GMARK_CSS_Compute_Options options = gmark_css_compute_options_default();
  options.elements = gmark_css_markup_interface(p.page->adapter);
  ASSERT_EQ(gmark_css_compute_context_new(R(), &env, &options, &context, nullptr), GMARK_CSS_OK);
  ASSERT_EQ(gmark_cssom_document_set_compute_context(p.d(), context), GMARK_CSS_OK);
  EXPECT_EQ(p.six(), "4px 6px 4px 6px 4px 6px");
  ASSERT_EQ(gmark_cssom_document_set_compute_context(p.d(), nullptr), GMARK_CSS_OK);
  gmark_css_compute_context_free(context);
}

TEST(CssomContainerUnits, APseudoElementQueriesItsOriginatingElementButTheScrollerPseudoElementsDoNot) {
  const std::string css =
      "#o { container-type: inline-size } #t { container-type: inline-size }"
      "#t::before, #t::after { content: 'x'; width: 1cqw } #t::scroll-marker-group { width: 1cqw }";
  Page p(html(css, "<div id=o><div id=t></div></div>"));
  p.size("#o", 800, 600);
  p.size("#t", 200, 100);
  EXPECT_EQ(p.of("#t", "width", "::before"), "2px");
  EXPECT_EQ(p.of("#t", "width", "::after"), "2px");
  EXPECT_EQ(p.of("#t", "width", "::scroll-marker-group"), "8px");
}

/* CSS Overflow 5: "When originating from the root element, the generated pseudo-element's box is the first child [for the buttons and a marker group before; the last for after] of the originating
   element", so the root's scroller pseudo-elements query the root, where those of any other element skip it. Both ways of reading a size: an @container condition and a cq* unit. */
TEST(CssomContainerUnits, TheScrollerPseudoElementsOfTheRootQueryTheRootWhoseChildrenTheirBoxesAre) {
  const std::string css =
      "html { container-type: inline-size }"
      "@container (width = 500px) { html::scroll-marker-group { --q: root } html::scroll-button(left) { --q: root } }"
      "html::scroll-marker-group, html::scroll-button(left) { width: 1cqw }"
      "#o { container-type: inline-size } #t { container-type: inline-size }"
      "@container (width = 800px) { #t::scroll-marker-group { --q: outer } #t::scroll-button(left) { --q: outer } }"
      "#t::scroll-button(left) { width: 1cqw }";
  Page p(html(css, "<div id=o><div id=t></div></div>"));
  p.size("html", 500, 400);
  p.size("#o", 800, 600);
  p.size("#t", 200, 100);
  for (const char * pseudo : {"::scroll-marker-group", "::scroll-button(left)"}) {
    EXPECT_EQ(p.of("html", "--q", pseudo), "root") << pseudo;
    EXPECT_EQ(p.of("html", "width", pseudo), "5px") << pseudo;
    EXPECT_EQ(p.of("#t", "--q", pseudo), "outer") << pseudo;
  }
  EXPECT_EQ(p.of("#t", "width", "::scroll-button(left)"), "8px");
}

/* A search that failed is not "no container": gmark_css_container_environment_size() says which, and a `container_size` that returns the failure fails the computation with it, where
 * the small viewport would have been a wrong size. */
TEST(CssomContainerUnits, AFailedSearchIsToldFromNoContainerByTheHelperAndFailsTheStyle) {
  static GMARK_CSS_Conditions * conditions;
  static GMARK_CSS_Status answered;
  static bool had;
  static GMARK_CSS_Status forced;
  struct Through {
    static GMARK_CSS_Status size(void *, GMARK_CSS_Element_Handle element, GMARK_CSS_Container_Axis axis, double * px, bool * found) {
      if (forced != GMARK_CSS_OK) {
        return forced;
      }
      answered = gmark_css_container_environment_size(conditions, nullptr, element, axis, px, found);
      had = *found;
      return answered;
    }
    static void install(GMARK_CSSOM_Config & config) {
      static GMARK_CSS_Environment env;
      env = gmark_css_environment_default();
      env.container_size = &Through::size;
      config.environment = &env;
    }
  };
  forced = GMARK_CSS_OK;
  Page p(html("#o { container-type: inline-size } #t, #alone { width: 1cqw }", "<div id=o><div id=t></div></div><div id=alone></div>"), true, &Through::install);
  conditions = p.conditions;
  p.size("#o", 800, 600);
  EXPECT_EQ(p.of("#t", "width"), "8px");
  EXPECT_EQ(answered, GMARK_CSS_OK);
  EXPECT_TRUE(had);
  EXPECT_EQ(p.of("#alone", "width"), "12.8px") << "no container: the small viewport";
  EXPECT_EQ(answered, GMARK_CSS_OK);
  EXPECT_FALSE(had);

  // the helper's own refusals write neither output
  double px = -1;
  bool found = true;
  EXPECT_EQ(gmark_css_container_environment_size(nullptr, nullptr, p.handle("#t"), GMARK_CSS_CONTAINER_WIDTH, &px, &found), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_container_environment_size(conditions, nullptr, nullptr, GMARK_CSS_CONTAINER_WIDTH, &px, &found), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_container_environment_size(conditions, nullptr, p.handle("#t"), GMARK_CSS_CONTAINER_WIDTH, nullptr, &found), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_container_environment_size(conditions, nullptr, p.handle("#t"), GMARK_CSS_CONTAINER_WIDTH, &px, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(px, -1);
  EXPECT_TRUE(found);

  for (const GMARK_CSS_Status status : {GMARK_CSS_E_LIMIT_CONTAINER, GMARK_CSS_E_OOM, GMARK_CSS_E_UNSUPPORTED}) {
    forced = status;
    Page q(html("#t { width: 1cqw }", "<div id=t></div>"), true, &Through::install);
    std::string callback;
    EXPECT_EQ(q.read_status("#t", &callback), status);
    EXPECT_EQ(callback, "container_size");
  }
}

/* The public helper, called from the caller's `container_size`, begins the search where the style being computed says. */
TEST(CssomContainerUnits, TheHelperOfTheCallersCallbackKnowsThatTheStyleIsAPseudoElements) {
  static GMARK_CSS_Conditions * conditions;
  struct Through {
    static GMARK_CSS_Status size(void *, GMARK_CSS_Element_Handle element, GMARK_CSS_Container_Axis axis, double * px, bool * found) {
      return gmark_css_container_environment_size(conditions, nullptr, element, axis, px, found);
    }
    static void install(GMARK_CSSOM_Config & config) {
      static GMARK_CSS_Environment env;
      env = gmark_css_environment_default();
      env.container_size = &Through::size;
      config.environment = &env;
    }
  };
  Page p(html("#o { container-type: inline-size } #t { container-type: inline-size; width: 1cqw } #t::before { content: 'x'; width: 1cqw }", "<div id=o><div id=t></div></div>"), true,
      &Through::install);
  conditions = p.conditions;
  p.size("#o", 800, 600);
  p.size("#t", 200, 100);
  EXPECT_EQ(p.of("#t", "width"), "8px");
  EXPECT_EQ(p.of("#t", "width", "::before"), "2px");
  conditions = nullptr;
}

/* "the values of style() queries are computed with respect to the query container": a cq unit in the queried value is of the container's own query container. */
TEST(CssomContainerUnits, AUnitInAStyleQueryValueIsOfTheQueryContainersContainer) {
  const std::string css =
      "@property --w { syntax: '<length>'; inherits: false; initial-value: 0px }"
      "#o { container-type: inline-size } #c { --w: 8px; container-name: c }"
      "@container c style(--w: 1cqw) { #t { --hit: yes } }";
  Page p(html(css, "<div id=o><div id=c><div id=t></div></div></div>"));
  p.size("#o", 800, 600);
  EXPECT_EQ(p.of("#t", "--hit"), "yes");
}

TEST(CssomContainerUnits, AChangedBoxIsReadAfterContainersChanged) {
  Page p(nested_page());
  p.size("#o", 800, 600);
  p.size("#i", 400, 300);
  EXPECT_EQ(p.of("#t", "width"), "4px");
  uint64_t version = 0;
  ASSERT_EQ(gmark_cssom_document_computed_style_document_version(p.d(), &version), GMARK_CSS_OK);
  p.size("#i", 500, 300);
  const size_t asked = p.boxes.asked;
  EXPECT_EQ(p.of("#t", "width"), "4px") << "the document cannot see a box change: the cached style stands until it is told";
  EXPECT_EQ(p.boxes.asked, asked);
  gmark_cssom_document_containers_changed(p.d());
  uint64_t after = 0;
  ASSERT_EQ(gmark_cssom_document_computed_style_document_version(p.d(), &after), GMARK_CSS_OK);
  EXPECT_NE(after, version);
  EXPECT_EQ(p.of("#t", "width"), "5px");
  Decl held = p.computed("#t");
  EXPECT_EQ(get(held.d, "width"), "5px");
  p.size("#i", 600, 300);
  gmark_cssom_document_containers_changed(p.d());
  EXPECT_EQ(get(held.d, "width"), "6px") << "a declaration is live";
  gmark_cssom_document_containers_changed(nullptr);
}

/* A style that read a container through `@container` is invalidated the same way. */
TEST(CssomContainerUnits, AContainerConditionIsReadAgainToo) {
  Page p(html("#o { container-type: inline-size } @container (width > 500px) { #t { --wide: yes } }", "<div id=o><div id=t></div></div>"));
  p.size("#o", 400, 100);
  EXPECT_EQ(p.of("#t", "--wide"), "");
  p.size("#o", 600, 100);
  gmark_cssom_document_containers_changed(p.d());
  EXPECT_EQ(p.of("#t", "--wide"), "yes");
}

TEST(CssomContainerUnits, TheDocumentReportsWhoReadWhichContainer) {
  Page p(html(std::string("#o { container-type: size } #i { container-type: inline-size } @container (width > 1px) { #u { color: red } } #t::before { content: 'x'; height: 1cqh }") + kUnits,
      "<div id=o><div id=i><div id=t></div><div id=u></div></div></div>"));
  p.size("#o", 800, 600);
  p.size("#i", 400, 300);
  const GMARK_CSS_Condition_Call * call = nullptr;
  EXPECT_EQ(gmark_cssom_document_container_reads(p.d(), &call), GMARK_CSS_E_INVALID) << "not asked for";
  EXPECT_EQ(p.of("#t", "width"), "4px");   /* cached before the report is turned on */
  ASSERT_EQ(gmark_cssom_document_track_container_reads(p.d(), true), GMARK_CSS_OK);
  EXPECT_EQ(report(p.d()).size(), 0u);
  EXPECT_EQ(p.of("#t", "width"), "4px");
  EXPECT_EQ(p.of("#t", "height", "::before"), "6px");
  EXPECT_EQ(p.of("#u", "color"), "rgb(255, 0, 0)");
  const std::vector<Line> lines = report(p.d());
  EXPECT_EQ(kinds_of(lines, p.handle("#t"), p.handle("#i")), GMARK_CSS_CONTAINER_READ_UNIT);
  EXPECT_EQ(kinds_of(lines, p.handle("#t"), p.handle("#o")), GMARK_CSS_CONTAINER_READ_UNIT);
  EXPECT_EQ(kinds_of(lines, p.handle("#u"), p.handle("#i")), GMARK_CSS_CONTAINER_READ_SIZE);
  EXPECT_EQ(kinds_of(lines, p.handle("#u"), p.handle("#o")), 0u);
  /* a change of a container does not clear the report */
  gmark_cssom_document_containers_changed(p.d());
  EXPECT_EQ(report(p.d()).size(), lines.size());
  size_t readers = 0;
  ASSERT_EQ(gmark_cssom_document_container_reads(p.d(), &call), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_condition_call_visit_readers(call, p.handle("#o"), GMARK_CSS_CONTAINER_NO_PSEUDO, GMARK_CSS_CONTAINER_READ_UNIT,
      [](void * user, const GMARK_CSS_Container_Read *) {
        ++*static_cast<size_t *>(user);
        return true;
      }, &readers), GMARK_CSS_OK);
  EXPECT_EQ(readers, 1u) << "#t, its own style and its ::before on one line";
  ASSERT_EQ(gmark_cssom_document_track_container_reads(p.d(), false), GMARK_CSS_OK);
  EXPECT_EQ(gmark_cssom_document_container_reads(p.d(), &call), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_track_container_reads(nullptr, true), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_container_reads(p.d(), nullptr), GMARK_CSS_E_INVALID);
}

/* The report is the caller's until it is turned off, and a compute context made again (a change of the `@property` rules, a context given or taken back) is not that. */
TEST(CssomContainerUnits, TheReportOutlivesTheComputeContext) {
  Page p(html("#o { container-type: size } #t { width: 1cqw } #u { height: 1cqh }", "<div id=o><div id=t></div><div id=u></div></div>"));
  p.size("#o", 800, 600);
  ASSERT_EQ(gmark_cssom_document_track_container_reads(p.d(), true), GMARK_CSS_OK);
  EXPECT_EQ(p.of("#t", "width"), "8px");
  EXPECT_EQ(report(p.d()).size(), 1u);
  GMARK_CSSOM_Sheet * sheet = p.sheet(p.el("style"));
  ASSERT_NE(sheet, nullptr);
  const char * rule = "@property --x { syntax: '<length>'; inherits: false; initial-value: 1px }";
  ASSERT_EQ(gmark_cssom_sheet_insert_rule(sheet, rule, std::strlen(rule), 0, nullptr, nullptr), GMARK_CSS_OK);
  gmark_cssom_sheet_release(sheet);
  EXPECT_EQ(p.of("#u", "height"), "6px");
  EXPECT_EQ(p.dc().property_context_rebuilds, 1u) << "the context was made again";
  std::vector<Line> lines = report(p.d());
  EXPECT_EQ(kinds_of(lines, p.handle("#t"), p.handle("#o")), GMARK_CSS_CONTAINER_READ_UNIT) << "read before the change";
  EXPECT_EQ(kinds_of(lines, p.handle("#u"), p.handle("#o")), GMARK_CSS_CONTAINER_READ_UNIT) << "read after it";
  GMARK_CSS_Compute_Options options = gmark_css_compute_options_default();
  options.elements = gmark_css_markup_interface(p.page->adapter);
  GMARK_CSS_Compute_Context * mine = nullptr;
  ASSERT_EQ(gmark_css_compute_context_new(R(), nullptr, &options, &mine, nullptr), GMARK_CSS_OK);
  for (const GMARK_CSS_Compute_Context * given : {static_cast<const GMARK_CSS_Compute_Context *>(mine), static_cast<const GMARK_CSS_Compute_Context *>(nullptr)}) {
    ASSERT_EQ(gmark_cssom_document_set_compute_context(p.d(), given), GMARK_CSS_OK);
    EXPECT_EQ(report(p.d()).size(), lines.size()) << "before any read in the new context";
    EXPECT_EQ(p.of("#t", "width"), "8px");
    EXPECT_EQ(report(p.d()).size(), lines.size());
  }
  gmark_css_compute_context_free(mine);
}

/* A conditions object need not be given the tree for a document to answer with it: the document walks its own, for a `@container` rule, a unit in a feature value of one, a unit in a style, and
   an `@container` rule of a function body. */
TEST(CssomContainerUnits, TheDocumentsTreeServesAConditionsObjectWithout) {
  for (const bool given : {true, false}) {
    g_conditions_tree = given;
    Page p(html("#o { container-type: size } #c { container-type: size; width: 400px } @container (width > 40cqw) { #t { --rule: yes } }"
                "@function --f() { result: no; @container (width > 1px) { result: yes } } #t { --body: --f(); width: 1cqw }",
        "<div id=o><div id=c><div id=t></div></div></div>"));
    g_conditions_tree = true;
    p.size("#o", 800, 600);
    p.size("#c", 400, 300);
    EXPECT_EQ(p.of("#t", "--rule"), "yes") << given;
    EXPECT_EQ(p.of("#t", "--body"), "yes") << given;
    EXPECT_EQ(p.of("#t", "width"), "4px") << given;
  }
}

/* ---- the box tree: "An ancestor element that generates a box is not an eligible container for container size queries if that box is not an ancestor box of any boxes generated by the querying
   element." ------------------------------------------------------------------------------------------------------------------------------------------------------------------------ */

struct WithBoxTree {
  BoxTree tree;
  WithBoxTree() {
    g_tree = &tree;
  }
  ~WithBoxTree() {
    g_tree = nullptr;
  }
};

const char * kTwoBelow = "<div id=o><div id=i><div id=t></div><div id=u></div></div></div>";

TEST(CssomContainerBoxTree, ARefusedContainerIsPassedOverByConditionsAndUnits) {
  for (const bool first_refused : {true, false}) {
    WithBoxTree w;
    Page p(html("#o, #i { container-type: size; --c: yes } #t, #u { width: 10cqw; height: 10cqh } @container (width = 400px) { #t, #u { --q: inner } }"
                "@container (width = 800px) { #t, #u { --q: outer } } @container style(--c: yes) { #t, #u { --s: asked } }", kTwoBelow));
    p.size("#o", 800, 600);
    p.size("#i", 400, 300);
    const char * refused = first_refused ? "#t" : "#u";
    const char * kept = first_refused ? "#u" : "#t";
    w.tree.outside.insert({p.handle("#i"), p.handle(refused)});
    ASSERT_EQ(gmark_cssom_document_track_container_reads(p.d(), true), GMARK_CSS_OK);
    /* in both orders: what one element was refused is not what its sibling gets, whichever is computed first */
    for (const char * id : {"#t", "#u"}) {
      const bool out = std::string(id) == refused;
      EXPECT_EQ(p.of(id, "width"), out ? "80px" : "40px") << id;
      EXPECT_EQ(p.of(id, "height"), out ? "60px" : "30px") << id;
      EXPECT_EQ(p.of(id, "--q"), out ? "outer" : "inner") << id;
      EXPECT_EQ(p.of(id, "--s"), "asked") << id;
      EXPECT_TRUE(w.tree.was_asked(p.handle("#i"), p.handle(id))) << id;
    }
    const std::vector<Line> lines = report(p.d());
    EXPECT_EQ(kinds_of(lines, p.handle(refused), p.handle("#i")) & (GMARK_CSS_CONTAINER_READ_BOX_TREE | GMARK_CSS_CONTAINER_READ_SIZE | GMARK_CSS_CONTAINER_READ_UNIT),
        GMARK_CSS_CONTAINER_READ_BOX_TREE) << "asked about, and read for neither";
    EXPECT_EQ(kinds_of(lines, p.handle(refused), p.handle("#o")), GMARK_CSS_CONTAINER_READ_BOX_TREE | GMARK_CSS_CONTAINER_READ_SIZE | GMARK_CSS_CONTAINER_READ_UNIT);
    EXPECT_EQ(kinds_of(lines, p.handle(kept), p.handle("#i")) & GMARK_CSS_CONTAINER_READ_BOX_TREE, GMARK_CSS_CONTAINER_READ_BOX_TREE);
    EXPECT_EQ(kinds_of(lines, p.handle(kept), p.handle("#o")), 0u) << "the search ended at the inner one";
    /* with no container left, the condition is unknown and the unit is the small viewport's */
    w.tree.outside.insert({p.handle("#o"), p.handle(refused)});
    gmark_cssom_document_containers_changed(p.d());
    EXPECT_EQ(p.of(refused, "width"), "128px");
    EXPECT_EQ(p.of(refused, "--q"), "");
    EXPECT_EQ(p.of(kept, "width"), "40px");
  }
}

/* A condition with no size feature is not a size query: the box tree is not asked. */
TEST(CssomContainerBoxTree, OnlySizeQueriesAsk) {
  WithBoxTree w;
  Page p(html("#o { container-type: size; container-name: n; --c: yes } @container style(--c: yes) { #t { --s: yes } } @container n { #t { --n: yes } }", "<div id=o><div id=t></div></div>"));
  p.size("#o", 800, 600);
  w.tree.outside.insert({p.handle("#o"), p.handle("#t")});
  EXPECT_EQ(p.of("#t", "--s"), "yes");
  EXPECT_EQ(p.of("#t", "--n"), "yes");
  EXPECT_TRUE(w.tree.asked.empty());
}

/* A pseudo-element is named to the callback, and its originating element is a candidate. A unit in the value of a size feature is asked for the container whose condition it is. */
TEST(CssomContainerBoxTree, PseudoElementsAndTheContainersOfAFeatureValue) {
  WithBoxTree w;
  Page p(html("#o { container-type: size } #t { container-type: size; width: 10cqw } #t::before, #t::after { content: 'x'; width: 10cqw }"
              "#c { container-type: size } @container (width > 25cqw) { #d { --f: yes } }",
      "<div id=o><div id=t></div><div id=c><div id=d></div></div></div>"));
  p.size("#o", 800, 600);
  p.size("#t", 200, 100);
  p.size("#c", 300, 100);
  w.tree.outside_pseudo.insert("::after");
  EXPECT_EQ(p.of("#t", "width", "::before"), "20px");
  EXPECT_TRUE(w.tree.was_asked(p.handle("#t"), p.handle("#t"), "::before"));
  EXPECT_EQ(p.of("#t", "width", "::after"), "128px") << "outside every candidate";
  EXPECT_TRUE(w.tree.was_asked(p.handle("#t"), p.handle("#t"), "::after"));
  EXPECT_TRUE(w.tree.was_asked(p.handle("#o"), p.handle("#t"), "::after"));
  EXPECT_EQ(p.of("#t", "width"), "80px");
  EXPECT_TRUE(w.tree.was_asked(p.handle("#o"), p.handle("#t")));
  /* 300px > 25% of 800px */
  EXPECT_EQ(p.of("#d", "--f"), "yes");
  EXPECT_TRUE(w.tree.was_asked(p.handle("#c"), p.handle("#d")));
  EXPECT_TRUE(w.tree.was_asked(p.handle("#o"), p.handle("#c"))) << "the unit's container is looked for from the container of the condition";
  w.tree.outside.insert({p.handle("#o"), p.handle("#c")});
  gmark_cssom_document_containers_changed(p.d());
  EXPECT_EQ(p.of("#d", "--f"), "") << "300px is not more than 25% of the small viewport's 1280px";
}

/* The operand of a `style()` range is computed as the container's, whoever's style is being made: a unit in it is asked for the container. */
TEST(CssomContainerBoxTree, AStyleRangeOperandAsksForItsContainer) {
  WithBoxTree w;
  Page p(html("#o { container-type: size } #t { --w: 100px } #t::before { content: 'x' } @container style(--w > 10cqw) { #t::before { --big: yes } }", "<div id=o><div id=t></div></div>"));
  p.size("#o", 800, 600);
  EXPECT_EQ(p.of("#t", "--big", "::before"), "yes");
  EXPECT_TRUE(w.tree.was_asked(p.handle("#o"), p.handle("#t")));
  EXPECT_FALSE(w.tree.was_asked(p.handle("#o"), p.handle("#t"), "::before"));
}

/* The entry points a caller has of its own: the element is the querying one, and a search that begins with it is for a pseudo-element the library cannot name. */
TEST(CssomContainerBoxTree, ACallersOwnQueriesAskTheSameWay) {
  WithBoxTree w;
  Page p(html("#o, #i { container-type: size }", kNested));
  p.size("#o", 800, 600);
  p.size("#i", 400, 300);
  EXPECT_NE(p.of("#t", "color"), "");   /* the styles are made */
  w.tree.outside.insert({p.handle("#i"), p.handle("#t")});
  GMARK_CSS_Container_Query * q = nullptr;
  ASSERT_EQ(gmark_css_container_parse("(width = 800px)", 15, nullptr, &q, nullptr), GMARK_CSS_OK);
  bool matches = false;
  ASSERT_EQ(gmark_css_conditions_evaluate_container(p.conditions, q, p.handle("#t"), false, nullptr, &matches), GMARK_CSS_OK);
  EXPECT_TRUE(matches);
  EXPECT_TRUE(w.tree.was_asked(p.handle("#i"), p.handle("#t")));
  double px = 0;
  bool found = false;
  ASSERT_EQ(gmark_css_container_environment_size(p.conditions, nullptr, p.handle("#t"), GMARK_CSS_CONTAINER_WIDTH, &px, &found), GMARK_CSS_OK);
  EXPECT_TRUE(found);
  EXPECT_EQ(px, 800);
  w.tree.asked.clear();
  ASSERT_EQ(gmark_css_conditions_evaluate_container(p.conditions, q, p.handle("#t"), true, nullptr, &matches), GMARK_CSS_OK);
  bool unnamed = false;
  for (const BoxTree::Asked & a : w.tree.asked) {
    unnamed = unnamed || (a.of_pseudo && a.pseudo.empty());
  }
  EXPECT_TRUE(unnamed);
  gmark_css_media_list_free(q);
}

/* The cache is bounded; a style of an ancestor that was evicted must not stop the ancestor being a container. */
TEST(CssomContainerUnits, ASmallStyleCacheKeepsTheContainers) {
  for (size_t bound : {1, 2, 3}) {
    static size_t max;
    max = bound;
    Page p(nested_page(), true, [](GMARK_CSSOM_Config & c) { c.max_cached_styles = max; });
    p.size("#o", 800, 600);
    p.size("#i", 400, 300);
    EXPECT_EQ(p.six(), "4px 6px 4px 6px 4px 6px") << bound;
    EXPECT_EQ(p.of("#t", "width"), "4px") << bound;
  }
}

TEST(CssomContainerUnits, ASmallStyleCacheKeepsTheContainersOfAPseudoElement) {
  for (size_t bound : {1, 2}) {
    static size_t max;
    max = bound;
    Page p(html("#o { container-type: inline-size } #t::before { content: 'x'; width: 1cqw }", "<div id=o><div><div id=t></div></div></div>"), true,
        [](GMARK_CSSOM_Config & c) { c.max_cached_styles = max; });
    p.size("#o", 800, 600);
    EXPECT_EQ(p.of("#t", "width", "::before"), "8px") << bound;
    EXPECT_EQ(p.of("#t", "width", "::before"), "8px") << bound;
  }
}

/* A style of declarations the caller gives (gmark_cssom_document_block_style()): a length that is in no declaration of the element, such as a MathML attribute. */

std::string style_text(const GMARK_CSS_Computed_Style * style, const std::string & property) {
  const GMARK_CSS_Value * root = gmark_css_computed_root(style, gmark_css_registry_find_property(R(), property.data(), property.size()));
  char * text = nullptr;
  size_t n = 0;
  if (!root || gmark_css_serialize_value_buffer(root, nullptr, &text, &n) != GMARK_CSS_OK) {
    return "<no value>";
  }
  const std::string out(text, n);
  gmark_css_serialize_buffer_free(nullptr, text);
  return out;
}

/// The computed text of `property` of the style that `property: text` alone gives a box inside `parent` (NULL: the element's own style), or the status.
std::string block_value(Page & p, const char * selector, const std::string & property, const std::string & text, const GMARK_CSS_Computed_Style * parent = nullptr,
    GMARK_CSS_Status * status = nullptr) {
  GMARK_CSS_Property_Value value;
  EXPECT_EQ(gmark_css_parse_property_text(R(), property.data(), property.size(), text.data(), text.size(), nullptr, &value), GMARK_CSS_OK);
  EXPECT_EQ(value.outcome, GMARK_CSS_PROP_RESULT_VALID) << text;
  GMARK_CSS_Declaration_Block * block = nullptr;
  EXPECT_EQ(gmark_css_block_new(R(), nullptr, &block), GMARK_CSS_OK);
  EXPECT_EQ(gmark_css_block_add(block, &value, false, nullptr), GMARK_CSS_OK);
  gmark_css_property_value_free(&value);
  GMARK_CSS_Computed_Style * style = nullptr;
  const GMARK_CSS_Status st = gmark_cssom_document_block_style(p.d(), p.handle(selector), block, parent, &style);
  gmark_css_block_free(block);
  if (status) {
    *status = st;
  }
  else {
    EXPECT_EQ(st, GMARK_CSS_OK) << text;
  }
  if (!style) {
    return "<no style>";
  }
  const std::string shown = style_text(style, property);
  gmark_css_computed_free(style);
  return shown;
}

TEST(CssomBlockStyle, AContainerUnitIsAnsweredAsInADeclarationOfTheElement) {
  Page p(nested_page(" #t { font-size: 20px }"));
  p.size("#o", 800, 600);
  p.size("#i", 400, 300);
  const std::pair<const char *, const char *> rows[] = {{"10cqw", "40px"}, {"10cqh", "60px"}, {"10cqi", "40px"}, {"10cqb", "60px"}, {"10cqmin", "40px"}, {"10cqmax", "60px"},
      {"calc(10cqw + 1em)", "60px"}, {"calc(50% - 10cqw)", "calc(50% - 40px)"}, {"3px", "3px"}, {"25%", "25%"}};
  for (const auto & row : rows) {
    EXPECT_EQ(block_value(p, "#t", "offset-distance", row.first), row.second) << row.first;
  }
  /* the element is not its own container: #i reads #o on both axes */
  EXPECT_EQ(block_value(p, "#i", "offset-distance", "10cqw"), "80px");
  /* no container of the axis: the small viewport */
  EXPECT_EQ(block_value(p, "#o", "offset-distance", "10cqw"), "128px");
}

TEST(CssomBlockStyle, OnlyTheBlocksDeclarationsAreInItAndTheRestIsInherited) {
  Page p(html("#o { container-type: size; writing-mode: vertical-rl } #t { color: red; font-size: 20px; width: 7px; offset-distance: 9px }", "<div id=o><div id=t style='margin-left: 5px'></div></div>"));
  p.size("#o", 800, 600);
  GMARK_CSS_Declaration_Block * block = nullptr;
  ASSERT_EQ(gmark_css_block_new(R(), nullptr, &block), GMARK_CSS_OK);
  GMARK_CSS_Computed_Style * style = nullptr;
  ASSERT_EQ(gmark_cssom_document_block_style(p.d(), p.handle("#t"), block, nullptr, &style), GMARK_CSS_OK);
  gmark_css_block_free(block);
  ASSERT_NE(style, nullptr);
  for (const auto & row : std::vector<std::pair<std::string, std::string>>{{"color", "rgb(255, 0, 0)"}, {"font-size", "20px"}, {"width", "auto"}, {"margin-left", "0px"}, {"offset-distance", "0px"}}) {
    EXPECT_EQ(style_text(style, row.first), row.second) << row.first;
  }
  gmark_css_computed_free(style);
  /* the inline axis is the inherited writing mode's */
  EXPECT_EQ(block_value(p, "#t", "offset-distance", "10cqi"), "60px");
}

TEST(CssomBlockStyle, AGivenParentIsWhatItIsRelativeTo) {
  Page p(nested_page(" #t { font-size: 20px } #t::before { content: 'x'; font-size: 30px; writing-mode: vertical-rl }"));
  p.size("#o", 800, 600);
  p.size("#i", 400, 300);
  GMARK_CSS_Computed_Style * before = nullptr;
  ASSERT_EQ(gmark_cssom_document_computed_style(p.d(), p.handle("#t"), "::before", 8, &before), GMARK_CSS_OK);
  ASSERT_NE(before, nullptr);
  EXPECT_EQ(block_value(p, "#t", "offset-distance", "calc(1em + 10cqi)", before), "90px") << "a font of 30px, and the inline axis is #o's height";
  EXPECT_EQ(block_value(p, "#t", "offset-distance", "calc(1em + 10cqi)"), "60px");
  gmark_css_computed_free(before);
}

TEST(CssomBlockStyle, AChangedContainerIsAskedAgainAndTheReadIsReported) {
  Page p(html("#o { container-type: inline-size }", "<div id=o><div id=t></div></div>"));
  p.size("#o", 800, 600);
  ASSERT_EQ(gmark_cssom_document_track_container_reads(p.d(), true), GMARK_CSS_OK);
  EXPECT_EQ(block_value(p, "#t", "offset-distance", "1px"), "1px");
  EXPECT_EQ(report(p.d()).size(), 0u);
  EXPECT_EQ(block_value(p, "#t", "offset-distance", "10cqw"), "80px");
  EXPECT_EQ(kinds_of(report(p.d()), p.handle("#t"), p.handle("#o")), GMARK_CSS_CONTAINER_READ_UNIT);
  p.size("#o", 500, 600);
  gmark_cssom_document_containers_changed(p.d());
  EXPECT_EQ(block_value(p, "#t", "offset-distance", "10cqw"), "50px");
}

/* The styles of the containers may have been dropped from a small cache when the block is computed. */
TEST(CssomBlockStyle, ASmallStyleCacheKeepsTheContainers) {
  for (size_t bound : {1, 2, 3}) {
    static size_t max;
    max = bound;
    Page p(nested_page(), true, [](GMARK_CSSOM_Config & c) { c.max_cached_styles = max; });
    p.size("#o", 800, 600);
    p.size("#i", 400, 300);
    EXPECT_EQ(block_value(p, "#t", "offset-distance", "10cqw"), "40px") << bound;
    EXPECT_EQ(block_value(p, "#t", "offset-distance", "10cqh"), "60px") << bound;
  }
}

TEST(CssomBlockStyle, WhatCannotBeAnsweredIsAStatus) {
  const std::string page = html("#o { container-type: size }", "<div id=o><div id=t></div></div>");
  Page p(page, false);
  GMARK_CSS_Status st = GMARK_CSS_OK;
  EXPECT_EQ(block_value(p, "#t", "offset-distance", "10cqw", nullptr, &st), "<no style>");
  EXPECT_EQ(st, GMARK_CSS_E_UNSUPPORTED) << "a container and no layout to give its size";
  GMARK_CSSOM_Computed_Failure f;
  ASSERT_EQ(gmark_cssom_computed_failure(p.d(), &f), GMARK_CSS_OK);
  EXPECT_STREQ(f.callback, "container.size");
  EXPECT_EQ(block_value(p, "#t", "offset-distance", "10px"), "10px") << "a unit of no container needs none";

  GMARK_CSS_Declaration_Block * block = nullptr;
  ASSERT_EQ(gmark_css_block_new(R(), nullptr, &block), GMARK_CSS_OK);
  GMARK_CSS_Computed_Style * const mark = reinterpret_cast<GMARK_CSS_Computed_Style *>(&f);
  GMARK_CSS_Computed_Style * style = mark;
  const void * t = p.handle("#t");
  EXPECT_EQ(gmark_cssom_document_block_style(nullptr, t, block, nullptr, &style), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_block_style(p.d(), nullptr, block, nullptr, &style), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_block_style(p.d(), t, nullptr, nullptr, &style), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_block_style(p.d(), t, block, nullptr, nullptr), GMARK_CSS_E_INVALID);
  /* a style of another document's context */
  Page other(page, false);
  GMARK_CSS_Computed_Style * foreign = nullptr;
  ASSERT_EQ(gmark_cssom_document_computed_style(other.d(), other.handle("#t"), nullptr, 0, &foreign), GMARK_CSS_OK);
  EXPECT_EQ(gmark_cssom_document_block_style(p.d(), t, block, foreign, &style), GMARK_CSS_E_INVALID);
  gmark_css_computed_free(foreign);
  EXPECT_EQ(style, mark) << "written only on success";
  gmark_css_block_free(block);
}

/* The after-change style, the starting style and a style change event see the containers too. */
TEST(CssomContainerUnits, TheStylesOfAStyleChangeEventSeeTheContainers) {
  static GMARK_CSSOM_Transition_Tracker * tracker;
  static GMARK_CSSOM_Layout_Interface iface;
  struct Hooks {
    static GMARK_CSS_Status sets(void *, const void * element, const GMARK_CSS_Selector_List * pseudo, const GMARK_CSS_Transition_Set ** set, double * ms) {
      *set = nullptr;
      *ms = 0;
      return tracker ? gmark_cssom_transition_tracker_lookup(tracker, element, pseudo, set, ms) : GMARK_CSS_OK;
    }
    static uint64_t version(void *) {
      return tracker ? gmark_cssom_transition_tracker_version(tracker) : 0;
    }
    static void install(GMARK_CSSOM_Config & c) {
      iface = {};
      iface.size = sizeof iface;
      iface.transitions = &Hooks::sets;
      iface.transition_version = &Hooks::version;
      c.layout = &iface;
    }
  };
  for (size_t bound : {0, 1}) {
    static size_t max;
    max = bound;
    tracker = nullptr;
    Page p(html("#o { container-type: inline-size } #t { transition: width 1s linear; width: 10cqw } @starting-style { #t { width: 1cqw } }", "<div id=o><div><div id=t></div></div></div>"), true,
        [](GMARK_CSSOM_Config & c) {
          Hooks::install(c);
          if (max) {
            c.max_cached_styles = max;
          }
        });
    p.size("#o", 1000, 100);
    GMARK_CSS_Computed_Style * after = nullptr;
    ASSERT_EQ(gmark_cssom_document_after_change_style(p.d(), p.handle("#t"), nullptr, 0, &after), GMARK_CSS_OK) << bound;
    ASSERT_NE(after, nullptr) << bound;
    std::string width;
    GMARK_Tree_Sink sink;
    sink.user = &width;
    sink.write = [](void * u, const char * bytes, size_t n) -> GMARK_Tree_Status {
      static_cast<std::string *>(u)->append(bytes, n);
      return GMARK_TREE_OK;
    };
    ASSERT_EQ(gmark_css_computed_serialize(after, gmark_css_registry_find_property(R(), "width", 5), nullptr, &sink), GMARK_CSS_OK) << bound;
    EXPECT_EQ(width, "100px") << bound;
    gmark_css_computed_free(after);
    ASSERT_EQ(gmark_cssom_transition_tracker_new(p.d(), nullptr, &tracker), GMARK_CSS_OK);
    gmark_cssom_transition_tracker_set_time(tracker, 0);
    ASSERT_EQ(gmark_cssom_transition_tracker_flush(tracker, p.handle("#t"), nullptr, 0), GMARK_CSS_OK) << bound;
    gmark_cssom_transition_tracker_set_time(tracker, 500);
    EXPECT_EQ(p.of("#t", "width"), "55px") << bound << ": half way from the starting 10px to 100px";
    /* a container that changed size is a change of the computed value: the event after it starts a transition from the value before */
    gmark_cssom_transition_tracker_set_time(tracker, 2000);
    ASSERT_EQ(gmark_cssom_transition_tracker_flush(tracker, p.handle("#t"), nullptr, 0), GMARK_CSS_OK) << bound;
    p.size("#o", 2000, 100);
    gmark_cssom_document_containers_changed(p.d());
    ASSERT_EQ(gmark_cssom_transition_tracker_flush(tracker, p.handle("#t"), nullptr, 0), GMARK_CSS_OK) << bound;
    gmark_cssom_transition_tracker_set_time(tracker, 2500);
    EXPECT_EQ(p.of("#t", "width"), "150px") << bound;
    gmark_cssom_transition_tracker_free(tracker);
    tracker = nullptr;
  }
}

/* An after-change style is made without transitions, so the answer a query had for the shown styles is not its answer, and its answers are not a read's either. */
TEST(CssomContainerUnits, AnAfterChangeStyleAsksItsContainersAgain) {
  static GMARK_CSSOM_Transition_Tracker * tracker;
  static GMARK_CSSOM_Layout_Interface iface;
  tracker = nullptr;
  Page p(html("#c { container-type: inline-size; font-size: 10px; transition: font-size 1s linear } #c.on { font-size: 20px } #t { --wide: no } @container (width > 15em) { #t { --wide: yes } }",
             "<div id=c><div id=t></div></div>"),
      true, [](GMARK_CSSOM_Config & c) {
        iface = {};
        iface.size = sizeof iface;
        iface.transitions = [](void *, const void * element, const GMARK_CSS_Selector_List * pseudo, const GMARK_CSS_Transition_Set ** set, double * ms) {
          *set = nullptr;
          *ms = 0;
          return tracker ? gmark_cssom_transition_tracker_lookup(tracker, element, pseudo, set, ms) : GMARK_CSS_OK;
        };
        iface.transition_version = [](void *) -> uint64_t { return tracker ? gmark_cssom_transition_tracker_version(tracker) : 0; };
        c.layout = &iface;
      });
  p.size("#c", 200, 100);
  ASSERT_EQ(gmark_cssom_transition_tracker_new(p.d(), nullptr, &tracker), GMARK_CSS_OK);
  gmark_cssom_transition_tracker_set_time(tracker, 0);
  ASSERT_EQ(gmark_cssom_transition_tracker_flush(tracker, p.handle("#c"), nullptr, 0), GMARK_CSS_OK);
  ASSERT_EQ(gmark_tree_element_set_attribute(p.el("#c"), nullptr, nullptr, "class", "on", 2), GMARK_TREE_OK);
  ASSERT_EQ(gmark_cssom_transition_tracker_flush(tracker, p.handle("#c"), nullptr, 0), GMARK_CSS_OK);
  EXPECT_EQ(p.of("#t", "--wide"), "yes") << "the transition shows 10px at its start, and 200px is wider than 15 of those";
  auto after_wide = [&] {
    GMARK_CSS_Computed_Style * after = nullptr;
    EXPECT_EQ(gmark_cssom_document_after_change_style(p.d(), p.handle("#t"), nullptr, 0, &after), GMARK_CSS_OK);
    std::string out;
    GMARK_Tree_Sink sink;
    sink.user = &out;
    sink.write = [](void * u, const char * bytes, size_t n) -> GMARK_Tree_Status {
      static_cast<std::string *>(u)->append(bytes, n);
      return GMARK_TREE_OK;
    };
    EXPECT_EQ(gmark_css_computed_dump(after, &sink), GMARK_CSS_OK);
    gmark_css_computed_free(after);
    return out.find("--wide: yes") != std::string::npos ? std::string("yes") : out.find("--wide: no") != std::string::npos ? std::string("no") : out;
  };
  EXPECT_EQ(after_wide(), "no") << "after the change the font is 20px";
  EXPECT_EQ(p.of("#t", "--wide"), "yes");
  gmark_cssom_transition_tracker_free(tracker);
  tracker = nullptr;
}

TEST(CssomContainerUnits, KeyframesOfAPseudoElementAreComputedAgainstItsOriginatingElement) {
  static Layout lay;
  lay.timeline = true;
  lay.now = 500;
  Page p(html("@keyframes k { from { width: 0px } to { width: 10cqw } }"
              "#t { container-type: inline-size; animation: k 1s linear } #t::before { content: 'x'; animation: k 1s linear } #o { container-type: inline-size }",
              "<div id=o><div id=t></div></div>"),
      true, [](GMARK_CSSOM_Config & c) {
        lay.has_used = false;
        lay.install(c);
      });
  p.size("#o", 1000, 100);
  p.size("#t", 200, 100);
  EXPECT_EQ(p.of("#t", "width"), "50px");
  EXPECT_EQ(p.of("#t", "width", "::before"), "10px");
}

/* Every allocation of a read that finds a container fails in turn: the read says so, nothing leaks, and the same read afterwards is right. */
TEST(CssomContainerUnitsOom, EveryAllocationOfAReadThroughAContainerFailsCleanly) {
  size_t failures = 0;
  for (size_t n = 1; n < 100000; n++) {
    FaultAllocator fa;
    bool done = false;
    {
      Page p(nested_page(), true, nullptr, &fa.alloc);
      p.size("#o", 800, 600);
      p.size("#i", 400, 300);
      ASSERT_EQ(gmark_cssom_document_track_container_reads(p.d(), true), GMARK_CSS_OK);
      fa.arm(n);
      GMARK_CSSOM_Decl * d = nullptr;
      GMARK_CSS_Status st = gmark_cssom_computed_style(p.d(), p.handle("#t"), nullptr, 0, &d);
      std::string shown;
      if (st == GMARK_CSS_OK) {
        Decl dd(d);
        size_t count = 0;
        st = gmark_cssom_decl_length(dd.d, &count);
        if (st == GMARK_CSS_OK && !fa.failed) {
          shown = get(dd.d, "width");
        }
      }
      fa.disarm();
      if (!fa.failed) {
        EXPECT_EQ(st, GMARK_CSS_OK) << n;
        EXPECT_EQ(shown, "4px") << n;
        done = true;
      }
      else {
        failures++;
        EXPECT_TRUE(st == GMARK_CSS_OK || st == GMARK_CSS_E_OOM) << n << ": " << st;
        EXPECT_EQ(p.of("#t", "width"), "4px") << n;
      }
    }
    EXPECT_EQ(fa.live.size(), 0u) << n << ": a block is left";
    EXPECT_EQ(fa.bad_frees, 0u) << n;
    if (done || ::testing::Test::HasFailure()) {
      break;
    }
  }
  EXPECT_GT(failures, 10u);
}

TEST(CssomContainerUnitsOom, EveryAllocationOfABlockStyleFailsCleanly) {
  GMARK_CSS_Property_Value value;
  ASSERT_EQ(gmark_css_parse_property_text(R(), "offset-distance", 15, "10cqw", 5, nullptr, &value), GMARK_CSS_OK);
  GMARK_CSS_Declaration_Block * block = nullptr;
  ASSERT_EQ(gmark_css_block_new(R(), nullptr, &block), GMARK_CSS_OK);
  ASSERT_EQ(gmark_css_block_add(block, &value, false, nullptr), GMARK_CSS_OK);
  gmark_css_property_value_free(&value);
  size_t failures = 0;
  for (size_t n = 1; n < 100000; n++) {
    FaultAllocator fa;
    bool done = false;
    {
      Page p(nested_page(), true, nullptr, &fa.alloc);
      p.size("#o", 800, 600);
      p.size("#i", 400, 300);
      ASSERT_EQ(gmark_cssom_document_track_container_reads(p.d(), true), GMARK_CSS_OK);
      fa.arm(n);
      GMARK_CSS_Computed_Style * style = nullptr;
      const GMARK_CSS_Status st = gmark_cssom_document_block_style(p.d(), p.handle("#t"), block, nullptr, &style);
      fa.disarm();
      EXPECT_EQ(st == GMARK_CSS_OK, style != nullptr) << n;
      gmark_css_computed_free(style);
      if (!fa.failed) {
        EXPECT_EQ(st, GMARK_CSS_OK) << n;
        done = true;
      }
      else {
        failures++;
        EXPECT_TRUE(st == GMARK_CSS_OK || st == GMARK_CSS_E_OOM) << n << ": " << st;
      }
      EXPECT_EQ(block_value(p, "#t", "offset-distance", "10cqw"), "40px") << n;
    }
    EXPECT_EQ(fa.live.size(), 0u) << n << ": a block is left";
    EXPECT_EQ(fa.bad_frees, 0u) << n;
    if (done || ::testing::Test::HasFailure()) {
      break;
    }
  }
  gmark_css_block_free(block);
  EXPECT_GT(failures, 10u);
}

/* ---- relative units in the conditions of `@container` ---------------------------------------------------------- */

/* A font whose metrics depend on its weight, so that the root's font (400) and the container's (700) answer differently. */
bool weighed_metric(void *, const GMARK_CSS_Font_Query * q, GMARK_CSS_Font_Metric metric, double * px) {
  const double base = q->weight == 700 ? 0.7 : 0.4;
  *px = q->size_px * (base + (metric == GMARK_CSS_METRIC_EX ? 0.0 : metric == GMARK_CSS_METRIC_CH ? 0.05 : metric == GMARK_CSS_METRIC_CAP ? 0.12 : 0.15));
  return true;
}

bool weighed_line(void *, const GMARK_CSS_Font_Query * q, double * px) {
  *px = q->size_px * (q->weight == 700 ? 2.0 : 1.5);
  return true;
}

GMARK_CSS_Environment weighed_environment() {
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.font_metric = &weighed_metric;
  env.normal_line_height = &weighed_line;
  env.small_viewport = {500, 400};
  env.large_viewport = {1000, 800};
  env.dynamic_viewport = {700, 600};
  return env;
}

/// A page that asks, for each unit, whether one of it is that many px in a condition of `@container` on `#c`, which is 1000 px wide and 600 px high.
struct Asked {
  std::string css;
  std::vector<std::pair<std::string, std::string>> rows; ///< The custom property of a row, and what the row says.
  void one(const std::string & unit, const std::string & px, const std::string & rule = "@container") {
    const std::string name = "--q" + std::to_string(rows.size());
    const std::string width = rule == "@media" ? "1280px" : "1000px";
    css += rule + " (min-width: calc(" + width + " + 1" + unit + " - " + px + " - 0.001px)) and (max-width: calc(" + width + " + 1" + unit + " - " + px + " + 0.001px)) { #t { " + name + ": yes } }\n";
    rows.emplace_back(name, rule + " 1" + unit + " = " + px);
  }
  void check(const std::string & page_css) {
    GMARK_CSS_Environment env = weighed_environment();
    Page p(html(page_css + css, "<div id=c><div id=t>x</div></div>"), true, [&](GMARK_CSSOM_Config & c) { c.environment = &env; });
    p.size("#c", 1000, 600);
    for (const auto & row : rows) {
      EXPECT_EQ(p.of("#t", row.first), "yes") << row.second;
    }
  }
};

TEST(CssomContainerQueryUnits, FontRelativeUnitsAreThoseOfTheContainerAndRootRelativeOnesTheRoots) {
  Asked a;
  a.one("em", "20px");
  a.one("rem", "10px");
  a.one("ex", "14px");
  a.one("ch", "15px");
  a.one("cap", "16.4px");
  a.one("ic", "17px");
  a.one("rex", "4px");
  a.one("rch", "4.5px");
  a.one("rcap", "5.2px");
  a.one("ric", "5.5px");
  a.one("lh", "40px");   /* `normal` in the container's font */
  a.one("rlh", "30px");  /* the root's `line-height: 3` */
  a.check("html { font-size: 10px; line-height: 3 } #c { container-type: size; font-size: 20px; font-weight: 700; line-height: normal }\n");
}

TEST(CssomContainerQueryUnits, TheLineHeightIsTheContainersComputedValue) {
  Asked a;
  a.one("lh", "50px");
  a.one("rlh", "15px");  /* `normal` in the root's font */
  a.check("html { font-size: 10px } #c { container-type: size; font-size: 20px; line-height: 2.5 }\n");
  Asked b;
  b.one("lh", "7px");
  b.check("#c { container-type: size; line-height: 7px }\n");
}

TEST(CssomContainerQueryUnits, ViewportUnitsAreThoseADeclarationOnTheContainerHas) {
  Asked a;
  a.one("vw", "10px");
  a.one("svw", "5px");
  a.one("lvh", "8px");
  a.one("dvh", "6px");
  /* the container is vertical: its inline axis is the viewport's height */
  a.one("vi", "8px");
  a.one("vb", "10px");
  a.one("svi", "4px");
  a.one("dvb", "7px");
  a.one("vmin", "8px");
  a.one("svmax", "5px");
  /* no container above `#c`: the small viewport, on the axis asked */
  a.one("cqw", "5px");
  a.one("cqh", "4px");
  a.one("cqi", "4px");
  a.one("cqb", "5px");
  a.one("cqmin", "4px");
  a.one("cqmax", "5px");
  a.check("#c { container-type: size; writing-mode: vertical-rl }\n");
}

TEST(CssomContainerQueryUnits, EachAxisOfAContainerUnitFallsBackOnItsOwn) {
  /* `#o` accepts the inline axis alone: in a condition on `#c` below it, cqi is `#o`'s and cqb is the small viewport's */
  GMARK_CSS_Environment env = weighed_environment();
  Asked a;
  a.one("cqi", "2px");
  a.one("cqb", "4px");
  a.one("cqmin", "2px");
  a.one("cqmax", "4px");
  Page p(html("#o { container-type: inline-size } #c { container-type: size }\n" + a.css, "<div id=o><div id=c><div id=t>x</div></div></div>"), true,
      [&](GMARK_CSSOM_Config & c) { c.environment = &env; });
  p.size("#o", 200, 900);
  p.size("#c", 1000, 600);
  for (const auto & row : a.rows) {
    EXPECT_EQ(p.of("#t", row.first), "yes") << row.second;
  }
}

TEST(CssomContainerQueryUnits, AFontCallbackThatAnswersWithNoLengthFailsTheReadByName) {
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.font_metric = [](void *, const GMARK_CSS_Font_Query *, GMARK_CSS_Font_Metric, double * px) {
    *px = -1;
    return true;
  };
  Page p(html("#c { container-type: size } @container (width > 1ex) { #t { --a: yes } }", "<div id=c><div id=t>x</div></div>"), true,
      [&](GMARK_CSSOM_Config & c) { c.environment = &env; });
  p.size("#c", 1000, 600);
  std::string callback;
  EXPECT_EQ(p.read_status("#t", &callback), GMARK_CSS_E_UNSUPPORTED);
  EXPECT_EQ(callback, "ex");
}

/// A `style()` range that holds when one `unit` is `px` pixels, for the custom property `name` of `#t`.
std::string range_row(const std::string & name, const std::string & operand, double px) {
  return "@container style(" + std::to_string(px - 0.001) + "px < " + operand + " < " + std::to_string(px + 0.001) + "px) { #t { " + name + ": yes } }\n";
}

TEST(CssomContainerQueryUnits, AStyleRangeComputesEveryRelativeUnitAsTheContainers) {
  const std::vector<std::pair<std::string, double>> rows = {
      {"1em", 20}, {"1rem", 10}, {"1ex", 14}, {"1ch", 15}, {"1cap", 16.4}, {"1ic", 17}, {"1rex", 4}, {"1rch", 4.5}, {"1rcap", 5.2}, {"1ric", 5.5}, {"1lh", 40}, {"1rlh", 30},
      {"1vw", 10}, {"1svh", 4}, {"1dvh", 6}, {"1vi", 8}, {"1vb", 10}, {"1cqw", 5}, {"1cqi", 4}, {"1cm", 96 / 2.54},
      {"calc(1ex + 1rem)", 24}, {"calc(2 * 1lh - 1rlh)", 50}, {"--len", 70}, {"var(--len)", 70}, {"calc(var(--len) + 1ch)", 85}};
  std::string css = "html { font-size: 10px; line-height: 3 } #c { container-type: size; font-size: 20px; font-weight: 700; line-height: normal; writing-mode: vertical-rl; --len: 5ex }\n";
  for (size_t i = 0; i < rows.size(); i++) {
    css += range_row("--q" + std::to_string(i), rows[i].first, rows[i].second);
  }
  GMARK_CSS_Environment env = weighed_environment();
  Page p(html(css, "<div id=c><div id=t>x</div></div>"), true, [&](GMARK_CSSOM_Config & c) { c.environment = &env; });
  p.size("#c", 1000, 600);
  for (size_t i = 0; i < rows.size(); i++) {
    EXPECT_EQ(p.of("#t", "--q" + std::to_string(i)), "yes") << rows[i].first;
  }
}

TEST(CssomContainerQueryUnits, AStyleRangeOperandThatCannotBeComputedIsNotKnown) {
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.font_metric = [](void *, const GMARK_CSS_Font_Query *, GMARK_CSS_Font_Metric, double * px) {
    *px = -1;
    return true;
  };
  Page p(html("#c { container-type: size }\n@container style(1ex > 0px) { #t { --a: yes } }\n@container not style(1ex > 0px) { #t { --b: yes } }\n"
              "@container style(1em > 0px) { #t { --c: yes } }\n@container style(1fr > 0px) { #t { --d: yes } }\n@container not style(1fr > 0px) { #t { --e: yes } }",
             "<div id=c><div id=t>x</div></div>"),
      true, [&](GMARK_CSSOM_Config & c) { c.environment = &env; });
  p.size("#c", 1000, 600);
  EXPECT_EQ(p.of("#t", "--a"), "");
  EXPECT_EQ(p.of("#t", "--b"), "") << "unknown, not false";
  EXPECT_EQ(p.of("#t", "--c"), "yes");
  EXPECT_EQ(p.of("#t", "--d"), "");
  EXPECT_EQ(p.of("#t", "--e"), "yes") << "a flex is none of the types: false";
}

TEST(CssomContainerQueryUnits, EveryAllocationOfAReadWithStyleRangesIsFailedInTurn) {
  size_t failed = 0;
  for (size_t n = 1; n < 20000; n++) {
    FaultAllocator fa;
    bool fired = false;
    {
      Page p(html("#c { container-type: size; --len: 5ex } @container style(1px < calc(1lh + 1rex) < 900px) and style(--len > 1rem) { #t { --a: yes } }", "<div id=c><div id=t>x</div></div>"), true,
          nullptr, &fa.alloc);
      p.size("#c", 1000, 600);
      GMARK_CSS_Computed_Style * container = nullptr;
      ASSERT_EQ(gmark_cssom_document_computed_style(p.d(), p.handle("#c"), nullptr, 0, &container), GMARK_CSS_OK);
      gmark_css_computed_free(container);
      GMARK_CSS_Computed_Style * style = nullptr;
      fa.arm(n);
      const GMARK_CSS_Status st = gmark_cssom_document_computed_style(p.d(), p.handle("#t"), nullptr, 0, &style);
      fired = fa.failed;
      fa.disarm();
      if (st == GMARK_CSS_OK) {
        EXPECT_TRUE(gmark_css_computed_custom_find(style, "--a", 3, nullptr)) << "an allocation that failed unnoticed changed the answer, at " << n;
        gmark_css_computed_free(style);
      }
      else {
        EXPECT_EQ(st, GMARK_CSS_E_OOM) << n;
        failed++;
      }
    }
    EXPECT_TRUE(fa.live.empty() && !fa.bad_frees) << n;
    if (!fired) {
      break;
    }
  }
  EXPECT_GT(failed, 0u);
}

TEST(CssomContainerQueryUnits, AStyleQueryReadsTheContainersValueOfAPropertyThatDoesNotInherit) {
  Page p(html("@property --n { syntax: \"<length>\"; inherits: false; initial-value: 1px } #c { container-type: size; --n: 50px; --x: 50px }\n"
              "@container style(var(--n) > 40px) { #t { --a: yes } } @container style(calc(var(--n) + 1px) = 51px) { #t { --b: yes } } @container style(--x: var(--n)) { #t { --c: yes } }\n"
              "@container style(--n: 50px) { #t { --d: yes } } @container style(width: var(--n)) { #t { --e: yes } } #c { width: 50px }",
             "<div id=c><div id=t>x</div></div>"));
  p.size("#c", 1000, 600);
  for (const char * name : {"--a", "--b", "--c", "--d", "--e"}) {
    EXPECT_EQ(p.of("#t", name), "yes") << name;
  }
  EXPECT_EQ(p.of("#t", "--n"), "1px") << "the element itself does not inherit it";
}

/// `@container` conditions and whether each holds for `#t`, a child of the size container `#c`, whose content box is 100px by 50px.
void expect_conditions(const std::string & page_css, const std::vector<std::pair<std::string, bool>> & rows, const std::string & rule = "@container",
    const std::string & body = "<div id=c><div id=t>x</div></div>") {
  std::string css = page_css + "\n";
  for (size_t i = 0; i < rows.size(); i++) {
    css += rule + " " + rows[i].first + " { #t { --q" + std::to_string(i) + ": yes } }\n";
  }
  Page p(html(css, body));
  p.size("#c", 100, 50);
  for (size_t i = 0; i < rows.size(); i++) {
    EXPECT_EQ(p.of("#t", "--q" + std::to_string(i)), rows[i].second ? "yes" : "") << rule << " " << rows[i].first;
  }
}

const char * kVarPage =
    "@property --reg { syntax: \"<length>\"; inherits: false; initial-value: 1px }\n"
    "#c { container-type: size; font-size: 20px; --w: 100px; --n: 50px; --em: 5em; --zero: 0; --two: 2; --empty: ; --many: 10px 20px; --word: wide; --land: landscape; --reg: 100px; "
    "--cyc: var(--cyc); --css-container-operand: 100px; --op: <; --name: width }\n"
    "#t { font-size: 10px; --w: 7px; --only-here: 100px; --reg: 3px }";

TEST(CssomContainerQueryVar, ASizeFeatureReadsTheContainersValue) {
  expect_conditions(kVarPage, {
      {"(width: var(--w))", true},
      {"(min-width: var(--w))", true},
      {"(max-width: var(--n))", false},
      {"(width >= var(--w))", true},
      {"(var(--w) <= width)", true},
      {"(var(--n) < width <= var(--w))", true},
      {"(var(--n) < width < var(--w))", false},
      {"(height: var(--n))", true},
      {"(width: calc(var(--n) * 2))", true},
      {"(width: min(var(--w), 200px))", true},
      {"(width: var(--em))", true}, /* `em` is the container's */
      {"(width: calc(var(--n) + 2.5em))", true},
      {"(width: var(--reg))", true}, /* a registered property that does not inherit: the container's value */
      {"(width: VAR(--w))", true},
      {"(width: var(--missing, 100px))", true},
      {"(width: var(--missing, var(--w)))", true},
      {"(width: var(--empty) 100px)", true},
      {"(width: env(safe-area-inset-top, 100px))", true},
      {"(width: env(no-such-variable, var(--w)))", true},
      {"(min-width: var(--zero))", true},
      {"(aspect-ratio: var(--two))", true},
      {"(aspect-ratio: var(--two) / 1)", true},
      {"(aspect-ratio: calc(var(--two) * 2) / var(--two))", true},
      {"(orientation: var(--land))", true},
      {"(width: var(--css-container-operand))", true}, /* a property of any name is the container's */
      {"(width: var(--w)) and (height: var(--n))", true},
  });
}

TEST(CssomContainerQueryVar, ASubstitutionThatLeavesNoValueOfTheFeatureIsUnknown) {
  std::vector<std::pair<std::string, bool>> rows;
  for (const char * value : {"var(--missing)", "var(--only-here)", "var(--empty)", "var(--many)", "var(--word)", "var(--two)", "var(--cyc)", "env(no-such-variable)",
           "var(--w) var(--w)"}) {
    rows.push_back({std::string("(min-width: ") + value + ")", false});
    rows.push_back({std::string("not (min-width: ") + value + ")", false}); /* unknown, not false */
    rows.push_back({std::string("(min-width: ") + value + ") or (height: 50px)", true});
  }
  expect_conditions(kVarPage, rows);
}

/// kVarPage with #c inside #p, whose values differ from the container's, and attributes on the container.
const char * kSubPage = "#p { --w: 100px; --n: 7px } #c { --n: 50px; --w: 7px } @function --f(--x <length>: 100px) returns <length> { result: var(--x) } "
                        "@function --g() { result: inherit(--w) } @function --h() { result: var(--w) } @function --k(--x <length>) { result: var(--x) }";
const char * kSubBody = "<div id=p><div id=c data-w=100 data-word=wide data-len=100px><div id=t>x</div></div></div>";

TEST(CssomContainerQueryVar, EveryArbitrarySubstitutionFunctionInAFeatureIsTheContainers) {
  /* Conditional 5: what a size feature's value substitutes is "based on the computed values of the query container", as in a declaration on it (Values 5 attr(), if(), inherit(); Mixins 1
     custom functions): attr() reads the container's attributes, if() tests its values, inherit() reads its parent's, and a custom function is called from it */
  expect_conditions(std::string("#c { container-type: size }") + kSubPage,
      {
          {"(width: attr(data-w px))", true},
          {"(width: attr(data-len type(<length>)))", true},
          {"(width: attr(data-missing px, 100px))", true},
          {"(width: attr(data-word px, 1px))", false},
          {"(width: if(style(--n: 50px): 100px; else: 1px))", true},
          {"(width: if(style(--n: 7px): 100px; else: 1px))", false},
          {"(width: inherit(--w))", true},                 /* #p's, not #c's own 7px */
          {"(height: inherit(--n, 1px))", false},
          {"(width: inherit(--missing, 100px))", true},
          {"(width: --f())", true},
          {"(width: --f(var(--n)))", false},
          {"(width: --f(red))", true},                     /* Mixins 1: an argument its type refuses takes the default */
          {"(height: --f(var(--n)))", true},
          {"(width: --g())", false},                        /* inherit() in a function is the calling context's: the container's 7px */
          {"(width: --h())", false},
          {"(width: calc(--f() - attr(data-w px) + inherit(--w)))", true},
          {"(var(--n) < width <= inherit(--w))", true},
          {"(width: var(--missing, attr(data-w px)))", true},
      },
      "@container", kSubBody);
}

TEST(CssomContainerQueryVar, AFeatureWhoseSubstitutionLeavesNoValueIsUnknown) {
  /* a substitution that leaves nothing the feature takes: unknown, so `or` a true feature is true */
  std::vector<std::pair<std::string, bool>> rows;
  for (const char * condition : {"(width: attr(data-missing px))", "(width: attr(data-word px))", "(width: if(style(--n: 1px): 100px))", "(width: inherit(--missing))", "(width: --nope())",
           "(width: --k(red))", "(width: --k())"}) {
    rows.push_back({condition, false});
    rows.push_back({std::string("not ") + condition, false});
    rows.push_back({std::string(condition) + " or (height: 50px)", true});
  }
  /* a substitution function that is not a value's, and one written wrongly: no container is selected */
  for (const char * condition : {"(var(--name): 100px)", "(width var(--op) 200px)", "(width: var())", "(width: var(w))", "(width: attr())", "(width: inherit())", "(--w)"}) {
    rows.push_back({condition, false});
    rows.push_back({std::string("not ") + condition, false});
  }
  expect_conditions(std::string("#c { container-type: size; --op: <; --name: width }") + kSubPage, rows, "@container", kSubBody);
}

TEST(CssomContainerQueryVar, AnInheritInAStyleQueryIsTheContainersParentsValue) {
  /* style() computes its value "with respect to the query container", as a declaration on it: inherit() there is the container's parent's value, and var() the container's own */
  expect_conditions(std::string("#c { container-type: normal; --x: 7px; --y: 100px }") + kSubPage,
      {
          {"style(--x: inherit(--n))", true},
          {"style(--x: inherit(--w))", false},
          {"style(--y: inherit(--w))", true},
          {"style(--x: var(--w))", true},
          {"style(var(--y) = inherit(--w))", true},
          {"style(inherit(--w) > var(--w))", true},
          {"style(--y: inherit(--missing))", false},
      },
      "@container", kSubBody);
}

TEST(CssomContainerQueryVar, AMediaQuerySubstitutesOnlyEnv) {
  std::vector<std::pair<std::string, bool>> rows;
  for (const char * condition : {"(min-width: var(--w))", "(min-width: var(--missing, 1px))", "(width >= var(--w, 1px))", "(min-width: attr(data-w px, 1px))", "(min-width: inherit(--w, 1px))"}) {
    rows.push_back({condition, false});
    rows.push_back({std::string("not all and ") + condition, false}); /* unknown, not false */
  }
  rows.push_back({"(min-width: env(no-such-variable, 1px))", true});
  rows.push_back({"not all and (min-width: env(no-such-variable))", false});
  expect_conditions(std::string(":root { --w: 1px } ") + kVarPage, rows, "@media");
}

TEST(CssomContainerQueryVar, TheReportNamesTheContainerWhoseStyleAnswered) {
  Page p(html("#c { container-type: size; --w: 100px }\n"
              "@container (min-width: var(--w)) { #a { color: red } } @container (min-width: 1em) { #b { color: red } } @container (inline-size > 1px) { #d { color: red } }\n"
              "@container (min-width: 1px) { #e { color: red } } @container (min-width: 1vi) { #f { color: red } } @container (min-width: 1vw) { #g { color: red } }",
             "<div id=c><div id=a></div><div id=b></div><div id=d></div><div id=e></div><div id=f></div><div id=g></div></div>"));
  p.size("#c", 1000, 600);
  ASSERT_EQ(gmark_cssom_document_track_container_reads(p.d(), true), GMARK_CSS_OK);
  for (const char * id : {"#a", "#b", "#d", "#e", "#f", "#g"}) {
    EXPECT_EQ(p.of(id, "color"), "rgb(255, 0, 0)") << id;
  }
  const std::vector<Line> lines = report(p.d());
  const std::vector<std::pair<const char *, uint32_t>> want = {
      {"#a", GMARK_CSS_CONTAINER_READ_SIZE | GMARK_CSS_CONTAINER_READ_STYLE}, {"#b", GMARK_CSS_CONTAINER_READ_SIZE | GMARK_CSS_CONTAINER_READ_STYLE},
      {"#d", GMARK_CSS_CONTAINER_READ_SIZE | GMARK_CSS_CONTAINER_READ_STYLE}, {"#e", GMARK_CSS_CONTAINER_READ_SIZE},
      {"#f", GMARK_CSS_CONTAINER_READ_SIZE | GMARK_CSS_CONTAINER_READ_STYLE}, {"#g", GMARK_CSS_CONTAINER_READ_SIZE}};
  for (const auto & w : want) {
    EXPECT_EQ(kinds_of(lines, p.handle(w.first), p.handle("#c")), w.second) << w.first;
  }
}

TEST(CssomContainerQueryVar, AChangedCustomPropertyOfTheContainerChangesTheAnswer) {
  Page p(html("#c { container-type: size } @container (min-width: var(--w)) { #t { --a: yes } }", "<div id=c style=\"--w: 2000px\"><div id=t>x</div></div>"));
  p.size("#c", 1000, 600);
  EXPECT_EQ(p.of("#t", "--a"), "");
  ASSERT_EQ(gmark_tree_element_set_attribute(p.el("#c"), nullptr, nullptr, "style", "--w: 20px", 9), GMARK_TREE_OK);
  p.sync();
  EXPECT_EQ(p.of("#t", "--a"), "yes");
}

TEST(CssomContainerQueryVar, AChangedAttributeOrParentOfTheContainerChangesTheAnswer) {
  Page p(html("#c { container-type: size } @container (min-width: attr(data-w px)) { #t { --a: yes } } @container (min-width: inherit(--w)) { #t { --b: yes } }",
      "<div id=p style=\"--w: 2000px\"><div id=c data-w=2000><div id=t>x</div></div></div>"));
  p.size("#c", 1000, 600);
  EXPECT_EQ(p.of("#t", "--a"), "");
  EXPECT_EQ(p.of("#t", "--b"), "");
  ASSERT_EQ(gmark_tree_element_set_attribute(p.el("#c"), nullptr, nullptr, "data-w", "20", 2), GMARK_TREE_OK);
  p.sync();
  EXPECT_EQ(p.of("#t", "--a"), "yes");
  ASSERT_EQ(gmark_tree_element_set_attribute(p.el("#p"), nullptr, nullptr, "style", "--w: 20px", 9), GMARK_TREE_OK);
  p.sync();
  EXPECT_EQ(p.of("#t", "--b"), "yes");
}

TEST(CssomContainerQueryVar, EveryAllocationOfAReadWithASubstitutedFeatureIsFailedInTurn) {
  size_t failed = 0;
  for (size_t n = 1; n < 20000; n++) {
    FaultAllocator fa;
    bool fired = false;
    {
      Page p(html("#c { container-type: size; --len: 5px; --two: 2 } @container (var(--len) < width < calc(var(--len) * 1000)) and (aspect-ratio < calc(var(--two) * 2) / 1) { #t { --a: yes } }",
                 "<div id=c><div id=t>x</div></div>"),
          true, nullptr, &fa.alloc);
      p.size("#c", 1000, 600);
      GMARK_CSS_Computed_Style * container = nullptr;
      ASSERT_EQ(gmark_cssom_document_computed_style(p.d(), p.handle("#c"), nullptr, 0, &container), GMARK_CSS_OK);
      gmark_css_computed_free(container);
      GMARK_CSS_Computed_Style * style = nullptr;
      fa.arm(n);
      const GMARK_CSS_Status st = gmark_cssom_document_computed_style(p.d(), p.handle("#t"), nullptr, 0, &style);
      fired = fa.failed;
      fa.disarm();
      if (st == GMARK_CSS_OK) {
        EXPECT_TRUE(gmark_css_computed_custom_find(style, "--a", 3, nullptr)) << "an allocation that failed unnoticed changed the answer, at " << n;
        gmark_css_computed_free(style);
      }
      else {
        EXPECT_EQ(st, GMARK_CSS_E_OOM) << n;
        failed++;
      }
    }
    EXPECT_TRUE(fa.live.empty() && !fa.bad_frees) << n;
    if (!fired) {
      break;
    }
  }
  EXPECT_GT(failed, 0u);
}

/// The union of the marks of the lines of (element, container).
uint32_t assumed_of(const std::vector<Line> & lines, const void * element, const void * container) {
  uint32_t assumed = 0;
  for (const Line & l : lines) {
    if (l.element == element && l.container == container) {
      assumed |= l.assumed;
    }
  }
  return assumed;
}

/// One `@container` condition on `#c` for an element of its own, and what the report says: the marks of the line of the element and `#c`, and whether the root element is named.
struct Reading {
  const char * condition;
  uint32_t assumed;
  bool root;
};

void expect_readings(const std::vector<Reading> & rows) {
  std::string css =
      "@property --ex { syntax: \"<length>\"; inherits: true; initial-value: 0px } @property --rem { syntax: \"<length>\"; inherits: true; initial-value: 0px }\n"
      "#c { container-type: size; width: 40px; --ex: 1ex; --rem: 1rem; --u: 1rem; --plain: 5px; --uex: 1ex }\n";
  std::string body;
  for (size_t i = 0; i < rows.size(); i++) {
    const std::string id = "t" + std::to_string(i);
    css += "@container " + std::string(rows[i].condition) + " { ." + id + " { --a: yes } }\n";
    /* two elements for each rule: the second is answered from the memo of the first */
    body += "<div id=" + id + " class=" + id + "></div><div class=" + id + " id=u" + std::to_string(i) + "></div>";
  }
  Page p(html(css, "<div id=c>" + body + "</div>"));
  p.size("#c", 1000, 600);
  ASSERT_EQ(gmark_cssom_document_track_container_reads(p.d(), true), GMARK_CSS_OK);
  for (size_t i = 0; i < rows.size(); i++) {
    (void)p.of(("#t" + std::to_string(i)).c_str(), "--a");
    (void)p.of(("#u" + std::to_string(i)).c_str(), "--a");
  }
  const std::vector<Line> lines = report(p.d());
  for (size_t i = 0; i < rows.size(); i++) {
    for (const std::string & id : {"#t" + std::to_string(i), "#u" + std::to_string(i)}) {
      EXPECT_EQ(assumed_of(lines, p.handle(id.c_str()), p.handle("#c")), rows[i].assumed) << rows[i].condition << " " << id;
      EXPECT_EQ(kinds_of(lines, p.handle(id.c_str()), p.handle("html")), rows[i].root ? GMARK_CSS_CONTAINER_READ_STYLE : 0u) << rows[i].condition << " " << id;
    }
  }
}

TEST(CssomContainerQueryReport, ARootRelativeUnitNamesTheRootElement) {
  expect_readings({
      {"(width > 1rem)", 0, true},
      {"(width > calc(1px + 1rlh))", GMARK_CSS_ASSUMED_RLH, true},
      {"(1rex < width)", GMARK_CSS_ASSUMED_REX, true},
      {"(width > var(--u))", 0, true},
      {"style(1rem > 1px)", 0, true},
      {"style(width: 2.5rem)", 0, true},
      {"style(--u > 1px)", 0, true},
      {"style(--rem: 1rem)", 0, true},
      {"(width > 1em)", 0, false},
      {"(width > 1px)", 0, false},
      {"style(--plain)", 0, false},
      {"style(--u: 1rem)", 0, false}, /* an unregistered property is compared as its tokens: no length is made */
      {"style(--plain > 1px)", 0, false},
  });
}

TEST(CssomContainerQueryReport, AnAnswerThatRestedOnAnAssumedMetricIsMarked) {
  expect_readings({
      {"(width > 1ex)", GMARK_CSS_ASSUMED_EX, false},
      {"(width < 1ch)", GMARK_CSS_ASSUMED_CH, false}, /* false, and marked as a true one is */
      {"(width > calc(1cap + 1ic))", GMARK_CSS_ASSUMED_CAP | GMARK_CSS_ASSUMED_IC, false},
      {"(height > 1lh)", GMARK_CSS_ASSUMED_LH, false},
      {"(width > var(--ex))", GMARK_CSS_ASSUMED_EX, false},
      {"(width > var(--uex))", GMARK_CSS_ASSUMED_EX, false},
      {"(width > var(--plain))", 0, false},
      {"(width > 1px) and (width > 1em)", 0, false},
      {"style(1ch > 0px)", GMARK_CSS_ASSUMED_CH, false},
      {"style(--ex > 1px)", GMARK_CSS_ASSUMED_EX, false},
      {"style(var(--ex) > 1px)", GMARK_CSS_ASSUMED_EX, false},
      {"style(--ex)", GMARK_CSS_ASSUMED_EX, false},
      {"style(--ex: 8px)", GMARK_CSS_ASSUMED_EX, false},
      {"style(width: 5ex)", GMARK_CSS_ASSUMED_EX, false},
      {"style(--plain: 5px)", 0, false},
      {"style(width: 40px)", 0, false},
  });
}

TEST(CssomContainerQueryReport, EveryAllocationOfARootReadIsFailedInTurn) {
  size_t failed = 0;
  for (size_t n = 1; n < 20000; n++) {
    FaultAllocator fa;
    bool fired = false;
    {
      Page p(html("#c { container-type: size } @container (width > 1rex) and style(1rem > 1px) { #t { --a: yes } }", "<div id=c><div><div id=t>x</div></div></div>"), true, nullptr, &fa.alloc);
      p.size("#c", 1000, 600);
      ASSERT_EQ(gmark_cssom_document_track_container_reads(p.d(), true), GMARK_CSS_OK);
      GMARK_CSS_Computed_Style * container = nullptr;
      ASSERT_EQ(gmark_cssom_document_computed_style(p.d(), p.handle("#c"), nullptr, 0, &container), GMARK_CSS_OK);
      gmark_css_computed_free(container);
      GMARK_CSS_Computed_Style * style = nullptr;
      fa.arm(n);
      const GMARK_CSS_Status st = gmark_cssom_document_computed_style(p.d(), p.handle("#t"), nullptr, 0, &style);
      fired = fa.failed;
      fa.disarm();
      if (st == GMARK_CSS_OK) {
        const std::vector<Line> lines = report(p.d());
        EXPECT_EQ(kinds_of(lines, p.handle("#t"), p.handle("html")), GMARK_CSS_CONTAINER_READ_STYLE) << "an allocation that failed unnoticed lost a line, at " << n;
        gmark_css_computed_free(style);
      }
      else {
        EXPECT_EQ(st, GMARK_CSS_E_OOM) << n;
        failed++;
      }
    }
    EXPECT_TRUE(fa.live.empty() && !fa.bad_frees) << n;
    if (!fired) {
      break;
    }
  }
  EXPECT_GT(failed, 0u);
}

TEST(CssomContainerQueryUnits, MediaQueriesKeepTheInitialValues) {
  Asked a;
  a.one("em", "16px", "@media");
  a.one("rem", "16px", "@media");
  a.one("ex", "8px", "@media");
  a.one("rex", "8px", "@media");
  a.one("ch", "8px", "@media");
  a.one("rch", "8px", "@media");
  a.one("ic", "16px", "@media");
  a.one("lh", "19.2px", "@media");
  a.one("rlh", "19.2px", "@media");
  a.check("html { font-size: 10px; line-height: 3; writing-mode: vertical-rl } #c { container-type: size }\n");
}

// A `::details-content` container is the content slot of the `details`, a real element of its user-agent shadow tree: Values 5 resolves a tree-counting function "for that real element", and a reference from
// any style sheet to an element of a shadow tree below it fails to match (GMARK_CSS_READING_TREE_COUNT_ACROSS_SHADOW, 1). A declaration on `::details-content` is answered the same way. The `details` itself
// is the third child of its parent. In the container query each browser counts in the shadow tree it makes itself (`sibling-count()` is 3 in Chromium 159 and 2 in Firefox 162); in the declaration
// Chromium answers 1 and Firefox the details' own.
TEST(CssomContainerQueryVar, ATreeCountingFunctionOfTheContentSlotOfADetailsIsAReferenceIntoAShadowTree) {
  Page p(html("@property --i { syntax: \"<integer>\"; inherits: true; initial-value: -1 }\n"
              "@property --n { syntax: \"<integer>\"; inherits: false; initial-value: 7 }\n"
              "#d::details-content { container-type: inline-size; --i: sibling-index(); --n: 1 } #d { --j: sibling-index() }\n"
              "@container style(--n: sibling-index()) { #t { --one-plain: yes } }\n"
              "@container (width = calc(100px * sibling-index())) { #t { --three: yes } }\n"
              "@container (width = calc(150px * sibling-index())) { #t { --two: yes } }\n"
              "@container (width = calc(300px * sibling-count())) { #t { --one: yes } }\n"
              "@container style(calc(1px * sibling-index()) = 1px) { #t { --one-style: yes } }\n",
             "<div></div><div></div><details id=d open><summary>s</summary><p id=t>x</p></details>"));
  p.size("#d", 300, 50);
  EXPECT_EQ(p.of("#t", "--three"), "");
  EXPECT_EQ(p.of("#t", "--two"), "");
  EXPECT_EQ(p.of("#t", "--one"), "yes") << "the reference fails to match";
  EXPECT_EQ(p.of("#t", "--one-style"), "yes");
  EXPECT_EQ(p.of("#t", "--one-plain"), "yes") << "a style() feature's value is computed as a declaration on the slot";
  EXPECT_EQ(p.of("#t", "--i"), "1") << "declared on the slot, inherited by its content";
  EXPECT_EQ(p.of("#d", "--j"), "3") << "the details itself counts as usual";
}

TEST(CssomContainerUnits, TheReadsOfAPositionOptionAreInTheReport) {
  Page p(html(std::string("#i { container-type: inline-size } #t { position: absolute; position-try-fallbacks: --r } @position-try --r { left: 10cqw }"), "<div id=i><div id=t></div></div>"));
  p.size("#i", 400, 300);
  ASSERT_EQ(gmark_cssom_document_track_container_reads(p.d(), true), GMARK_CSS_OK);
  GMARK_CSS_Computed_Style * base = nullptr;
  ASSERT_EQ(gmark_cssom_document_computed_style(p.d(), p.handle("#t"), nullptr, 0, &base), GMARK_CSS_OK);
  gmark_css_computed_free(base);
  EXPECT_EQ(kinds_of(report(p.d()), p.handle("#t"), p.handle("#i")), 0u);
  GMARK_CSS_Computed_Style * option = nullptr;
  ASSERT_EQ(gmark_cssom_document_position_option_style(p.d(), p.handle("#t"), nullptr, 0, 0, nullptr, &option), GMARK_CSS_OK);
  EXPECT_NE(option, nullptr);
  gmark_css_computed_free(option);
  EXPECT_EQ(kinds_of(report(p.d()), p.handle("#t"), p.handle("#i")), GMARK_CSS_CONTAINER_READ_UNIT);
}

}  // namespace

TEST(CssomContainerQueryVar, ATreeCountingFunctionInAFeatureCountsTheContainersSiblings) {
  /* Conditional 5: "Tree counting functions ... are evaluated against the container element" (#c is the first of two children of body; the querying element #t is the only child of #c) */
  expect_conditions("#c { container-type: size; --n: 50px } #x { container-type: size }",
      {
          {"(width = calc(100px * sibling-index()))", true},
          {"(width = calc(50px * sibling-count()))", true},
          {"(height = calc(50px * sibling-index()))", true},
          {"(width = calc(100px * sibling-count()))", false},
          {"(width = calc(var(--n) * sibling-count()))", true},
          {"(width: calc(var(--n) * sibling-index()))", false},
      },
      "@container", "<div id=c><div id=t>x</div></div><div id=x></div>");
  /* a media query has no element to count: unknown, and no failure */
  expect_conditions("", {{"(width = calc(1280px * sibling-index()))", false}, {"not all and (width = calc(1280px * sibling-index()))", false}, {"(width = calc(1280px * sibling-index())), (color)", true}},
      "@media");
}

