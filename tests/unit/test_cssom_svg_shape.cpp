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
 * The SVG shape a url() refers to (css_svg_shape.h): the reference, the equivalent paths of SVG 2's basic shapes, and allocation failure.
 *
 * The points at which a path starts and ends for `offset-path: url()`, which the reference rules and the degenerate forms come from, are what Chromium 156 and Firefox 158 give.
 */

#include <gtest/gtest.h>

#include <ghoti.io/markup/css/css_computed.h>
#include <ghoti.io/markup/css/css_cssom_computed.h>
#include <ghoti.io/markup/css/css_svg_shape.h>

#include <string>

#include "../cssom_markup_test_support.h"
#include "../tree_test_support.h"

using namespace com;

namespace {

struct Answer {
  GMARK_CSS_Status status = GMARK_CSS_E_INTERNAL;
  bool named = false; ///< An element was found.
  bool shape = false;
  std::string path;
};

Answer ask(Mk & m, const std::string & url, double width = 400, double height = 300, const char * from = "#from") {
  GMARK_CSS_SVG_Shape s = {nullptr, false, nullptr, 0};
  Answer a;
  a.status = gmark_cssom_document_svg_shape(m.d(), gmark_css_markup_handle(m.el(from)), url.data(), url.size(), width, height, &s);
  if (a.status == GMARK_CSS_OK) {
    a.named = s.element != nullptr;
    a.shape = s.is_shape;
    a.path.assign(s.path, s.path_length);
    EXPECT_EQ(std::strlen(s.path), s.path_length);
    gmark_cssom_buffer_free(gmark_cssom_document_allocator(m.d()), s.path);
  }
  return a;
}

std::string page(const std::string & svg, const std::string & css = "") {
  return "<!DOCTYPE html><html><head><style>" + css + "</style></head><body><div id=from></div><svg>" + svg + "</svg></body></html>";
}

/* the path of the one element of `svg`, whose id is p */
std::string path_of(const std::string & svg, const std::string & css = "", double width = 400, double height = 300) {
  Mk m(page(svg, css));
  EXPECT_EQ(m.status, GMARK_CSS_OK);
  EXPECT_EQ(m.sync(), GMARK_CSS_OK);
  const Answer a = ask(m, "#p", width, height);
  EXPECT_EQ(a.status, GMARK_CSS_OK);
  EXPECT_TRUE(a.named) << svg;
  EXPECT_TRUE(a.shape) << svg;
  return a.path;
}

struct Case {
  const char * svg;
  const char * path;
};

void each(const std::vector<Case> & cases) {
  for (const Case & c : cases) {
    SCOPED_TRACE(c.svg);
    EXPECT_EQ(path_of(c.svg), c.path);
  }
}

TEST(CssomSvgShape, APathIsItsDataUpToTheFirstError) {
  each({
      {"<path id=p d='M100 50 H200'/>", "M100 50 H200"},
      {"<path id=p d='m 1 2 3 4 z'/>", "m 1 2 3 4 z"},
      {"<path id=p d='M100 50 H200 X 4'/>", "M100 50 H200"},
      {"<path id=p d='M100 50 L 10'/>", "M100 50"},
      {"<path id=p d='M 1 2 L 3 4 5'/>", "M 1 2 L 3 4"},
      {"<path id=p d='M 0 0 A 5 5 0 2 0 10 10'/>", "M 0 0"},
      {"<path id=p d='M1 2,'/>", "M1 2"},
      {"<path id=p d='M1 2 Z3'/>", "M1 2 Z"},
      // nothing that is a path
      {"<path id=p d='L 1 2'/>", "M 0 0"},
      {"<path id=p d=''/>", "M 0 0"},
      {"<path id=p d='none'/>", "M 0 0"},
      {"<path id=p />", "M 0 0"},
  });
}

TEST(CssomSvgShape, TheDPropertyIsWhatAPathIs) {
  EXPECT_EQ(path_of("<path id=p d='M0 0 H10'/>", "#p { d: path('M 100 90 H 200') }"), "M 100 90 H 200");
  EXPECT_EQ(path_of("<path id=p d='M0 0 H10'/>", "#p { d: none }"), "M 0 0");
  // a declaration that is not valid is dropped, and the attribute stands
  EXPECT_EQ(path_of("<path id=p d='M0 0 H10'/>", "#p { d: path('L 1') }"), "M0 0 H10");
}

TEST(CssomSvgShape, ARectangle) {
  each({
      {"<rect id=p x=10 y=20 width=100 height=50 />", "M 10 20 H 110 V 70 H 10 V 20 Z"},
      {"<rect id=p x=10 y=20 width=100 height=50 rx=20 />", "M 30 20 H 90 A 20 20 0 0 1 110 40 V 50 A 20 20 0 0 1 90 70 H 30 A 20 20 0 0 1 10 50 V 40 A 20 20 0 0 1 30 20 Z"},
      // ry from rx, and each clamped to half its side
      {"<rect id=p width=100 height=50 rx=40 />", "M 40 0 H 60 A 40 25 0 0 1 100 25 V 25 A 40 25 0 0 1 60 50 H 40 A 40 25 0 0 1 0 25 V 25 A 40 25 0 0 1 40 0 Z"},
      {"<rect id=p width=10 height=10 ry=2 />", "M 2 0 H 8 A 2 2 0 0 1 10 2 V 8 A 2 2 0 0 1 8 10 H 2 A 2 2 0 0 1 0 8 V 2 A 2 2 0 0 1 2 0 Z"},
      {"<rect id=p width=100 height=50 rx=80 />", "M 50 0 H 50 A 50 25 0 0 1 100 25 V 25 A 50 25 0 0 1 50 50 H 50 A 50 25 0 0 1 0 25 V 25 A 50 25 0 0 1 50 0 Z"},
      // a radius of zero is no rounding at all
      {"<rect id=p width=10 height=10 rx=0 ry=2 />", "M 0 0 H 10 V 10 H 0 V 0 Z"},
      // nothing wide: the outline is degenerate, and still where the rectangle is
      {"<rect id=p x=10 y=20 width=0 height=50 />", "M 10 20 H 10 V 70 H 10 V 20 Z"},
      {"<rect id=p x=10 y=20 width=-3 />", "M 10 20 H 10 V 20 H 10 V 20 Z"},
  });
  // a percentage is of the viewport the caller gives, the radii too
  EXPECT_EQ(path_of("<rect id=p x='10%' y='10%' width='50%' height='50%'/>", "", 400, 300), "M 40 30 H 240 V 180 H 40 V 30 Z");
  EXPECT_EQ(path_of("<rect id=p width=400 height=200 rx='2%' ry='5%'/>", "", 1000, 600),
      "M 20 0 H 380 A 20 30 0 0 1 400 30 V 170 A 20 30 0 0 1 380 200 H 20 A 20 30 0 0 1 0 170 V 30 A 20 30 0 0 1 20 0 Z");
  // properties of a style sheet, with units and calculations
  EXPECT_EQ(path_of("<rect id=p />", "#p { x: 1em; y: calc(10% + 2px); width: 2em; height: calc(50% - 1em) }", 400, 300), "M 16 32 H 48 V 166 H 16 V 32 Z");
}

/* a layout reads the path: what is written is the number and not the digits that are shown of one */
TEST(CssomSvgShape, APathKeepsEveryDigitOfItsNumbers) {
  EXPECT_EQ(path_of("<rect id=p x=1234.56789012 y=0.0000012345 width=1 height=1 />").substr(0, 28), "M 1234.56789012 0.0000012345");
}

TEST(CssomSvgShape, ACircleAndAnEllipseStartAtTheRightAndGoClockwise) {
  const char * circle = "M 140 60 A 40 40 0 0 1 100 100 A 40 40 0 0 1 60 60 A 40 40 0 0 1 100 20 A 40 40 0 0 1 140 60 Z";
  each({
      {"<circle id=p cx=100 cy=60 r=40 />", circle},
      {"<ellipse id=p cx=100 cy=60 rx=40 />", circle},
      {"<ellipse id=p cx=100 cy=60 ry=40 />", circle},
      {"<ellipse id=p cx=100 cy=60 rx=-4 ry=40 />", circle},
      {"<circle id=p cx=30 cy=40 />", "M 30 40 A 0 0 0 0 1 30 40 A 0 0 0 0 1 30 40 A 0 0 0 0 1 30 40 A 0 0 0 0 1 30 40 Z"},
      {"<ellipse id=p rx=3 ry=2 />", "M 3 0 A 3 2 0 0 1 0 2 A 3 2 0 0 1 -3 0 A 3 2 0 0 1 0 -2 A 3 2 0 0 1 3 0 Z"},
  });
  // cx of the width, cy of the height, r of the diagonal over the square root of two (50 for 40 by 30 is 35.355339...)
  EXPECT_EQ(path_of("<circle id=p cx='50%' cy='50%' r='100%'/>", "", 70, 10).substr(0, 17), "M 85 5 A 50 50 0 ");
  // an ellipse's one radius from a percentage of the other axis
  EXPECT_EQ(path_of("<ellipse id=p ry='10%'/>", "", 1000, 600).substr(0, 17), "M 60 0 A 60 60 0 ");
}

TEST(CssomSvgShape, ALineAndThePolygons) {
  each({
      {"<line id=p x1=10 y1=20 x2=110 y2=20 />", "M 10 20 L 110 20"},
      {"<line id=p x2='-1.5e1' />", "M 0 0 L -15 0"},
      {"<line id=p x1=junk y1=inherit x2='var(--a)' y2=3 />", "M 0 0 L 0 3"},
      {"<line id=p x1=1em y1=1in x2=1 y2=1 />", "M 16 96 L 1 1"},
      {"<polyline id=p points='10,20 110,20 110,70'/>", "M 10 20 L 110 20 L 110 70"},
      {"<polygon id=p points=' 10 20,110 20 110 70 '/>", "M 10 20 L 110 20 L 110 70 Z"},
      // numbers that end where the next begins
      {"<polyline id=p points='0-5 1.5.5'/>", "M 0 -5 L 1.5 0.5"},
      // an odd coordinate is dropped
      {"<polyline id=p points='10,20 110,20 110'/>", "M 10 20 L 110 20"},
      {"<polygon id=p points='5'/>", "M 0 0"},
      {"<polyline id=p points='5 6'/>", "M 5 6"},
      // any other fault makes the value no points
      {"<polyline id=p points='0,0 10,0 x 30,30'/>", "M 0 0"},
      {"<polyline id=p points=',0 0 10 0'/>", "M 0 0"},
      {"<polyline id=p points='0 0 10 0,'/>", "M 0 0"},
      {"<polyline id=p points='0 0,,10 0'/>", "M 0 0"},
      {"<polyline id=p points='0 0 10px 0'/>", "M 0 0"},
      {"<polyline id=p points='1e999 0 1 1'/>", "M 0 0"},
      {"<polyline id=p points=''/>", "M 0 0"},
      {"<polygon id=p />", "M 0 0"},
  });
  EXPECT_EQ(path_of("<line id=p x1='10%' y1='10%' x2='50%' y2='calc(10% + 1px)'/>", "", 40, 30), "M 4 3 L 20 4");
}

TEST(CssomSvgShape, AShapeThatIsNotRenderedHasItsPath) {
  EXPECT_EQ(path_of("<defs><path id=p d='M1 2'/></defs>"), "M1 2");
  EXPECT_EQ(path_of("<path id=p d='M1 2' style='display:none'/>"), "M1 2");
  EXPECT_EQ(path_of("<g style='display:none'><path id=p d='M1 2' transform='translate(9,9)'/></g>"), "M1 2");
}

TEST(CssomSvgShape, WhatAUrlNames) {
  Mk m("<!DOCTYPE html><html><head></head><body><div id=from></div><div id=div></div><svg><g id='a b'></g><path id='a b' d='M9 9'/><path id=du d='M1 1'/>"
       "<path id=du d='M2 2'/><path id=Up d='M3 3'/><path id='c%20d' d='M4 4'/><path id=e%x d='M5 5'/><path id=last d='M6 6'/></svg></body></html>");
  ASSERT_EQ(m.sync(), GMARK_CSS_OK);
  // the first element with the id, whether or not it is a shape
  Answer a = ask(m, "#a%20b");
  EXPECT_TRUE(a.named);
  EXPECT_FALSE(a.shape);
  EXPECT_EQ(a.path, "M 0 0");
  EXPECT_EQ(ask(m, "#du").path, "M1 1");
  EXPECT_EQ(ask(m, "  #last ").path, "M6 6");
  EXPECT_EQ(ask(m, "#e%x").path, "M5 5") << "a percent sign that begins no escape is itself";
  a = ask(m, "#div");
  EXPECT_TRUE(a.named);
  EXPECT_FALSE(a.shape);
  for (const char * url : {"#up", "#c%20d", "#missing", "#", "", "du", "a.svg#du", "http://example.org/#du"}) {
    SCOPED_TRACE(url);
    a = ask(m, url);
    EXPECT_EQ(a.status, GMARK_CSS_OK);
    EXPECT_FALSE(a.named);
    EXPECT_FALSE(a.shape);
    EXPECT_EQ(a.path, "M 0 0");
  }
  // from anywhere in the tree
  EXPECT_EQ(ask(m, "#du", 1, 1, "#last").path, "M1 1");
}

TEST(CssomSvgShape, AShapeOfAnotherNamespaceIsNoShape) {
  Mk m("<!DOCTYPE html><html><head></head><body><div id=from></div><rect id=p width=5></rect></body></html>");
  ASSERT_EQ(m.sync(), GMARK_CSS_OK);
  const Answer a = ask(m, "#p");
  EXPECT_TRUE(a.named);
  EXPECT_FALSE(a.shape);
  EXPECT_EQ(a.path, "M 0 0");
}

TEST(CssomSvgShape, ItFollowsTheDocument) {
  Mk m(page("<rect id=p width=1 height=1 />"));
  ASSERT_EQ(m.sync(), GMARK_CSS_OK);
  EXPECT_EQ(ask(m, "#p").path, "M 0 0 H 1 V 1 H 0 V 0 Z");
  set_attr(m.el("#p"), "width", "7");
  EXPECT_EQ(ask(m, "#p").path, "M 0 0 H 7 V 1 H 0 V 0 Z");
}

TEST(CssomSvgShape, Arguments) {
  Mk m(page("<path id=p d='M1 1'/>"));
  ASSERT_EQ(m.sync(), GMARK_CSS_OK);
  GMARK_CSS_SVG_Shape s;
  const void * h = gmark_css_markup_handle(m.el("#from"));
  EXPECT_EQ(gmark_cssom_document_svg_shape(nullptr, h, "#p", 2, 1, 1, &s), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_svg_shape(m.d(), nullptr, "#p", 2, 1, 1, &s), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_svg_shape(m.d(), h, nullptr, 2, 1, 1, &s), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_svg_shape(m.d(), h, "#p", 2, -1, 1, &s), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_svg_shape(m.d(), h, "#p", 2, 1, std::numeric_limits<double>::infinity(), &s), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_svg_shape(m.d(), h, "#p", 2, std::numeric_limits<double>::quiet_NaN(), 1, &s), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_cssom_document_svg_shape(m.d(), h, "#p", 2, 1, 1, nullptr), GMARK_CSS_E_INVALID);
  Doc none;
  EXPECT_EQ(gmark_cssom_document_svg_shape(none.d, h, "#p", 2, 1, 1, &s), GMARK_CSS_E_UNSUPPORTED);
}

/* The allocations of a call are failed in turn, on a document whose compute context is made (testCssomComputedOom fails the making of it) and in which the shape has no style yet:
 * the call says E_OOM, and the next gives what a healthy run gives. Each of the first 100 is failed, then one in 37. */
TEST(CssomSvgShape, EveryAllocationCanFail) {
  const std::string html = page("<defs><polygon id=p points='1 2 3 4 5 6'/><line id=l x1=1em x2='50%' y2='calc(10% + 1em)'/><rect id=r width=9 height=9 rx=2 />"
                                "<circle id=c r='calc(10% + 1px)'/><path id=d d='M1 2 L 3 4'/></defs>",
      "#c { cx: calc(5% + 1em) }");
  for (const char * url : {"#p", "#l", "#r", "#c", "#d", "#nothing"}) {
    SCOPED_TRACE(url);
    std::string want;
    {
      Mk m(html);
      ASSERT_EQ(m.sync(), GMARK_CSS_OK);
      want = ask(m, url).path;
    }
    size_t failures = 0;
    for (size_t n = 1;; n += n < 100 ? 1 : 37) {
      FaultAllocator fa;
      bool fired = false;
      {
        Mk m(html, nullptr, &fa.alloc);
        ASSERT_EQ(m.sync(), GMARK_CSS_OK);
        ASSERT_EQ(ask(m, "#nothing").status, GMARK_CSS_OK);
        GMARK_CSS_Computed_Style * warm = nullptr;
        ASSERT_EQ(gmark_cssom_document_computed_style(m.d(), gmark_css_markup_handle(m.el("#from")), nullptr, 0, &warm), GMARK_CSS_OK);
        gmark_css_computed_free(warm);
        fa.arm(n);
        const Answer a = ask(m, url);
        fa.disarm();
        fired = fa.failed;
        if (a.status != GMARK_CSS_OK) {
          failures++;
          ASSERT_TRUE(fired) << n;
          ASSERT_EQ(a.status, GMARK_CSS_E_OOM) << n;
        }
        else {
          ASSERT_EQ(a.path, want) << n;
        }
        const Answer again = ask(m, url);
        ASSERT_EQ(again.status, GMARK_CSS_OK) << n;
        ASSERT_EQ(again.path, want) << n;
      }
      EXPECT_EQ(fa.live.size(), 0u) << n;
      EXPECT_EQ(fa.bad_frees, 0u) << n;
      if (!fired) {
        break;
      }
    }
    EXPECT_GT(failures, 0u);
  }
}

/* The ids of a tree are listed once for all the references into it, and again after it changes. */
TEST(CssomSvgShapeReferences, ManyReferencesWalkTheTreeOnce) {
  std::string svg = "<rect id=p width=10 height=10 />";
  for (int i = 0; i < 2000; i++) {
    svg += "<g id=g" + std::to_string(i) + "></g>";
  }
  std::string html = page(svg);
  std::string deep;
  for (int i = 0; i < 200; i++) {
    deep += "<div>";
  }
  html.insert(html.find("</body>"), deep + "<span id=low></span>");
  Mk m(html);
  ASSERT_EQ(m.status, GMARK_CSS_OK);
  ASSERT_EQ(m.sync(), GMARK_CSS_OK);
  const auto steps = [&] {
    GMARK_CSSOM_Counters c;
    EXPECT_EQ(gmark_cssom_document_counters(m.d(), &c), GMARK_CSS_OK);
    return c.svg_reference_steps;
  };
  const uint64_t before = steps();
  for (int i = 0; i < 200; i++) {
    const Answer a = ask(m, i % 2 ? "#p" : "#g7", 400, 300, i % 3 ? "#from" : "#low");
    ASSERT_EQ(a.status, GMARK_CSS_OK);
    ASSERT_TRUE(a.named);
    ASSERT_EQ(a.shape, i % 2 == 1);
  }
  EXPECT_GT(steps() - before, 2000u);
  EXPECT_LE(steps() - before, 3000u) << "the tree once, and the elements above each element that refers once";
}

TEST(CssomSvgShapeReferences, AChangeOfTheTreeIsSeen) {
  Mk m(page("<circle id=a r=5 /><rect id=p width=10 height=10 /><rect id=q width=20 height=20 />"));
  ASSERT_EQ(m.status, GMARK_CSS_OK);
  ASSERT_EQ(m.sync(), GMARK_CSS_OK);
  const std::string p = ask(m, "#p").path, q = ask(m, "#q").path;
  ASSERT_NE(p, q);
  EXPECT_FALSE(ask(m, "#new").named);
  GMARK_Tree_Node * first = m.el("#p"), * second = m.el("#q");
  /* the ids change places */
  ASSERT_EQ(gmark_tree_element_set_attribute(first, nullptr, nullptr, "id", "q", 1), GMARK_TREE_OK);
  ASSERT_EQ(gmark_tree_element_set_attribute(second, nullptr, nullptr, "id", "p", 1), GMARK_TREE_OK);
  ASSERT_EQ(m.sync(), GMARK_CSS_OK);
  EXPECT_EQ(ask(m, "#p").path, q);
  EXPECT_EQ(ask(m, "#q").path, p);
  /* two of one id: the first in the tree, whichever it is now */
  ASSERT_EQ(gmark_tree_element_set_attribute(second, nullptr, nullptr, "id", "q", 1), GMARK_TREE_OK);
  ASSERT_EQ(m.sync(), GMARK_CSS_OK);
  EXPECT_EQ(ask(m, "#q").path, p);
  ASSERT_EQ(gmark_tree_insert_before(gmark_tree_node_parent(first), second, first), GMARK_TREE_OK);
  ASSERT_EQ(m.sync(), GMARK_CSS_OK);
  EXPECT_EQ(ask(m, "#q").path, q);
  ASSERT_EQ(gmark_tree_remove(second), GMARK_TREE_OK);
  ASSERT_EQ(m.sync(), GMARK_CSS_OK);
  EXPECT_EQ(ask(m, "#q").path, p);
}

} // namespace
