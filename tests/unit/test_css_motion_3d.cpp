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
 * The computed values of the motion path properties (CSS Motion Path 1) and of the 3D properties of CSS Transforms 2, and the grouping property values and the used value of
 * `transform-style` (gmark_css_computed_grouping(), gmark_css_computed_used_preserve_3d()).
 */

#include <string>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css.h>

#include "../css_compute_test_support.h"

using namespace cmp;

namespace {

/// The style of a child of a block (a root element's `display` is blockified, which would hide the inline cases).
struct Grouped {
  Context ctx{R()};
  Style parent;
  Style s;
  explicit Grouped(const std::string & decls) {
    Block p(R(), "display: block");
    parent.compute(ctx, &p);
    Block b(R(), decls);
    s.compute(ctx, &b, &parent);
  }
  uint32_t grouping(bool replaced = false) const {
    return gmark_css_computed_grouping(s.s, replaced);
  }
  bool preserve(bool replaced = false) const {
    return gmark_css_computed_used_preserve_3d(s.s, replaced);
  }
};

}  // namespace

/* The computed values a layout reads (Motion Path 1: offset-path "as specified" with its lengths computed, offset-distance "a computed <length-percentage>", offset-position "normal or auto
   ... or a computed <position>", offset-anchor "auto ... or a computed <position>", offset-rotate "computed <angle> value, optionally preceded by auto"; Transforms 2: perspective "none or an
   absolute length", transform-style "specified keyword"). Each is what Chromium 156 and Firefox 158 answer, or one of them, except where a comment says. getComputedStyle() answers the
   used `perspective-origin` of a laid-out box (a length pair), which is not this value. */
TEST(CssMotion, TheComputedValuesOfTheMotionAnd3dProperties) {
  const struct {
    const char * property;
    const char * written;
    const char * computed;
  } cases[] = {
      {"offset-path", "none", "none"},
      {"offset-path", "ray(45deg)", "ray(45deg)"},
      {"offset-path", "ray(45deg closest-side contain)", "ray(45deg contain)"},
      {"offset-path", "ray(contain 0.25turn sides at 10px 20%)", "ray(90deg sides contain at 10px 20%)"},
      {"offset-path", "ray(calc(10deg + 0.1turn) farthest-corner)", "ray(46deg farthest-corner)"},
      {"offset-path", "ray(45deg at center)", "ray(45deg at 50% 50%)"},
      {"offset-path", "ray(45deg at left top)", "ray(45deg at 0% 0%)"},
      {"offset-path", "ray(45deg at 1em 50%)", "ray(45deg at 10px 50%)"},
      {"offset-path", "path(\"M 0 0 L 10 10\")", "path(\"M 0 0 L 10 10\")"},
      {"offset-path", "url(#p)", "url(\"#p\")"},
      // both browsers drop the <coord-box>; the value is "<offset-path> || <coord-box>" and computes "as specified"
      {"offset-path", "url(#p) border-box", "url(\"#p\") border-box"},
      {"offset-path", "circle(10px at 20% 30%)", "circle(10px at 20% 30%)"},
      {"offset-path", "circle()", "circle()"},
      {"offset-path", "circle(1em)", "circle(10px)"},
      // both browsers take it; Images 4: "<radial-size> = <radial-extent>{1,2} | <length-percentage [0,∞]>{1,2}"
      {"offset-path", "ellipse(closest-side 2em)", "ellipse(closest-side 20px)"},
      {"offset-path", "inset(10px round 5px)", "inset(10px round 5px)"},
      {"offset-path", "polygon(0 0, 1em 2em, 50% 100%)", "polygon(0px 0px, 10px 20px, 50% 100%)"},
      {"offset-path", "xywh(1px 2px 3px 4px)", "inset(2px calc(100% - 4px) calc(100% - 6px) 1px)"},
      {"offset-path", "rect(1px 2px 3px 4px)", "inset(1px calc(100% - 2px) calc(100% - 3px) 4px)"},
      {"offset-path", "shape(from 0 0, line to 1em 10px)", "shape(from 0px 0px, line to 10px 10px)"},
      {"offset-path", "border-box", "border-box"},
      {"offset-path", "padding-box", "padding-box"},
      {"offset-path", "view-box", "view-box"},
      {"offset-path", "fill-box", "fill-box"},
      {"offset-path", "stroke-box", "stroke-box"},
      {"offset-path", "circle() padding-box", "circle() padding-box"},
      {"offset-path", "padding-box circle()", "circle() padding-box"},
      {"offset-path", "content-box inset(1px)", "inset(1px) content-box"},
      {"offset-path", "margin-box", "none"},
      {"offset-distance", "50%", "50%"},
      {"offset-distance", "2em", "20px"},
      {"offset-distance", "calc(10px + 1em)", "20px"},
      {"offset-distance", "calc(10% + 1em)", "calc(10% + 10px)"},
      {"offset-rotate", "auto", "auto"},
      {"offset-rotate", "reverse", "auto 180deg"},
      {"offset-rotate", "30deg", "30deg"},
      {"offset-rotate", "auto 30deg", "auto 30deg"},
      {"offset-rotate", "30deg auto", "auto 30deg"},
      {"offset-rotate", "reverse 1turn", "auto 540deg"},
      {"offset-rotate", "0.5turn", "180deg"},
      // both browsers write six significant digits, 67.2958deg
      {"offset-rotate", "calc(1rad + 10deg)", "67.2958deg"},
      {"offset-rotate", "reverse 0deg", "auto 180deg"},
      {"offset-anchor", "auto", "auto"},
      {"offset-anchor", "left top", "0% 0%"},
      {"offset-anchor", "10px 20%", "10px 20%"},
      {"offset-anchor", "center", "50% 50%"},
      {"offset-anchor", "right 10px bottom 5%", "calc(100% - 10px) 95%"},
      {"offset-anchor", "1em", "10px 50%"},
      {"offset-anchor", "right", "100% 50%"},
      {"offset-anchor", "bottom", "50% 100%"},
      {"offset-position", "normal", "normal"},
      {"offset-position", "auto", "auto"},
      {"offset-position", "left top", "0% 0%"},
      {"offset-position", "center", "50% 50%"},
      {"offset-position", "1em 2em", "10px 20px"},
      {"offset-position", "right 10px top", "normal"},
      {"offset-position", "right 10px top 5px", "calc(100% - 10px) 5px"},
      {"offset-position", "bottom", "50% 100%"},
      {"perspective", "none", "none"},
      {"perspective", "1em", "10px"},
      {"perspective", "0", "0px"},
      {"perspective", "100px", "100px"},
      {"perspective", "calc(10px + 1em)", "20px"},
      {"perspective-origin", "left", "0% 50%"},
      {"perspective-origin", "10px 20%", "10px 20%"},
      {"perspective-origin", "center bottom", "50% 100%"},
      {"perspective-origin", "right 10px top 5px", "calc(100% - 10px) 5px"},
      {"perspective-origin", "1em", "10px 50%"},
      {"perspective-origin", "top", "50% 0%"},
      {"transform-style", "preserve-3d", "preserve-3d"},
      {"transform-style", "flat", "flat"},
      {"transform-box", "view-box", "view-box"},
  };
  for (const auto & c : cases) {
    Context ctx(R());
    Block b(R(), std::string("font-size: 10px; ") + c.property + ": " + c.written);
    Style s;
    s.compute(ctx, &b);
    EXPECT_EQ(s.value(c.property), c.computed) << c.property << ": " << c.written;
  }
}

/* "The following CSS property values ... force the element to have a used style of flat for preserve-3d": each value of the list, one at a time, and the values that are not on it. */
TEST(CssGrouping, EachGroupingPropertyValueIsABitAndFlattensPreserve3d) {
  const struct {
    const char * decl;
    uint32_t bit;
  } cases[] = {
      {"overflow: hidden", GMARK_CSS_GROUPING_OVERFLOW},
      {"overflow-x: clip; overflow-y: auto", GMARK_CSS_GROUPING_OVERFLOW},
      {"overflow: scroll", GMARK_CSS_GROUPING_OVERFLOW},
      {"overflow: clip", GMARK_CSS_GROUPING_OVERFLOW}, // the text leaves it out, and the browsers flatten (csswg-drafts issue 6374)
      {"overflow-y: clip", GMARK_CSS_GROUPING_OVERFLOW},
      {"opacity: 0.99", GMARK_CSS_GROUPING_OPACITY},
      {"opacity: 0", GMARK_CSS_GROUPING_OPACITY},
      {"filter: blur(1px)", GMARK_CSS_GROUPING_FILTER},
      {"clip: rect(1px, 2px, 3px, 4px)", GMARK_CSS_GROUPING_CLIP},
      {"clip-path: circle()", GMARK_CSS_GROUPING_CLIP_PATH},
      {"clip-path: border-box", GMARK_CSS_GROUPING_CLIP_PATH},
      {"isolation: isolate", GMARK_CSS_GROUPING_ISOLATION},
      {"mask-image: none, linear-gradient(red, blue)", GMARK_CSS_GROUPING_MASK_IMAGE},
      {"mask-border-source: linear-gradient(red, blue)", GMARK_CSS_GROUPING_MASK_BORDER_SOURCE},
      {"mix-blend-mode: multiply", GMARK_CSS_GROUPING_MIX_BLEND_MODE},
      {"view-transition-name: x", GMARK_CSS_GROUPING_VIEW_TRANSITION_NAME},
      {"view-transition-name: match-element", GMARK_CSS_GROUPING_VIEW_TRANSITION_NAME},
      {"contain: paint", GMARK_CSS_GROUPING_PAINT_CONTAINMENT},
      {"contain: layout paint", GMARK_CSS_GROUPING_PAINT_CONTAINMENT},
      {"contain: strict", GMARK_CSS_GROUPING_PAINT_CONTAINMENT},
      {"contain: content", GMARK_CSS_GROUPING_PAINT_CONTAINMENT},
      {"content-visibility: auto", GMARK_CSS_GROUPING_PAINT_CONTAINMENT},
      {"content-visibility: hidden", GMARK_CSS_GROUPING_PAINT_CONTAINMENT},
  };
  for (const auto & c : cases) {
    const Grouped g(std::string("display: block; transform-style: preserve-3d; ") + c.decl);
    EXPECT_EQ(g.grouping(), c.bit) << c.decl;
    EXPECT_FALSE(g.preserve()) << c.decl;
  }
  for (const char * decl : {"overflow: visible", "opacity: 1", "filter: none", "clip: auto", "clip-path: none", "isolation: auto", "mask-image: none, none",
           "mask-border-source: none", "view-transition-name: none", "mix-blend-mode: normal", "contain: layout style size", "contain: inline-size", "content-visibility: visible", "transform: rotate(1deg)",
           "perspective: 10px", "will-change: opacity"}) {
    const Grouped g(std::string("display: block; transform-style: preserve-3d; ") + decl);
    EXPECT_EQ(g.grouping(), 0u) << decl;
    EXPECT_TRUE(g.preserve()) << decl;
  }
  EXPECT_EQ(Grouped("opacity: 0.5; filter: blur(1px); isolation: isolate").grouping(),
      static_cast<unsigned>(GMARK_CSS_GROUPING_OPACITY | GMARK_CSS_GROUPING_FILTER | GMARK_CSS_GROUPING_ISOLATION));
  EXPECT_FALSE(Grouped("transform-style: flat").preserve()) << "the used value of flat is flat";
  EXPECT_FALSE(Grouped("").preserve());
  EXPECT_EQ(gmark_css_computed_grouping(nullptr, false), 0u);
  EXPECT_FALSE(gmark_css_computed_used_preserve_3d(nullptr, false));
}

/* Paint containment "has no effect if ... the element does not generate a principal box ... its principal box is an internal table box other than table-cell ... an internal ruby box or a
   non-atomic inline-level box" (CSS Containment 2); a replaced element's inline box is atomic, and a layout-internal `display` of one "is handled as having a used value of inline". */
TEST(CssGrouping, PaintContainmentCountsWhereItTakesEffect) {
  for (const char * d : {"block", "inline-block", "flow-root", "flex", "inline-grid", "inline grid-lanes", "table", "table-cell", "table-caption", "list-item", "inline flow-root"}) {
    EXPECT_EQ(Grouped(std::string("contain: paint; display: ") + d).grouping(), GMARK_CSS_GROUPING_PAINT_CONTAINMENT) << d;
  }
  for (const char * d : {"none", "contents", "inline", "ruby", "table-row", "table-row-group", "table-column", "ruby-text", "ruby-base-container"}) {
    EXPECT_EQ(Grouped(std::string("contain: paint; display: ") + d).grouping(), 0u) << d;
  }
  for (const char * d : {"inline", "table-row", "ruby-text"}) {
    EXPECT_EQ(Grouped(std::string("contain: paint; display: ") + d).grouping(true), GMARK_CSS_GROUPING_PAINT_CONTAINMENT) << d << " of a replaced element";
  }
  EXPECT_EQ(Grouped("content-visibility: auto; display: inline").grouping(), 0u);
  EXPECT_EQ(Grouped("contain: paint; display: inline; float: left").grouping(), GMARK_CSS_GROUPING_PAINT_CONTAINMENT) << "a float is blockified";
}

/* gmark_css_container_info() and the used value of `transform-style` read a property by name for every element, and keep the id a registry of the pin's
   own gives it. A caller's redefinition of the name is a different id, and is what is read however often the pin's has been asked for first. */
TEST(CssGrouping, ACallersRedefinitionIsReadAfterThePinsOwnWasAskedFor) {
  const Grouped pin("display: block; transform-style: preserve-3d; container-type: size; container-name: a b");
  GMARK_CSS_Container_Info info;
  EXPECT_TRUE(pin.preserve());
  ASSERT_EQ(gmark_css_container_info(pin.s.s, &info), GMARK_CSS_OK);
  EXPECT_EQ(info.types, static_cast<unsigned>(GMARK_CSS_CONTAINER_TYPE_SIZE));
  EXPECT_EQ(info.name_count, 2u);

  GMARK_CSS_Registry_Builder * builder = nullptr;
  ASSERT_EQ(gmark_css_registry_builder_new(nullptr, &builder), GMARK_CSS_OK);
  const char * const redefined[][3] = {{"transform-style", "flat | zzdeep", "flat"}, {"container-type", "normal | zzbox | inline-size", "inline-size"}};
  for (const auto & p : redefined) {
    GMARK_CSS_Property_Def d{};
    d.name = p[0];
    d.grammar = p[1];
    d.initial = p[2];
    d.override = true;
    ASSERT_EQ(gmark_css_registry_register_property(builder, &d, nullptr), GMARK_CSS_OK) << p[0];
  }
  GMARK_CSS_Registry * registry = nullptr;
  ASSERT_EQ(gmark_css_registry_freeze(builder, &registry, nullptr), GMARK_CSS_OK);
  {
    Context ctx{registry};
    Block block(registry, "transform-style: zzdeep; container-name: a b c");
    Style s;
    s.compute(ctx, &block);
    ASSERT_EQ(s.status, GMARK_CSS_OK);
    EXPECT_FALSE(gmark_css_computed_used_preserve_3d(s.s, false));
    ASSERT_EQ(gmark_css_container_info(s.s, &info), GMARK_CSS_OK);
    EXPECT_EQ(info.types, static_cast<unsigned>(GMARK_CSS_CONTAINER_TYPE_INLINE_SIZE)) << "the redefinition's initial value";
    EXPECT_EQ(info.name_count, 3u);
  }
  gmark_css_registry_free(registry);
}
