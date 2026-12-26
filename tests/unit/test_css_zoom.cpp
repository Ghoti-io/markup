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
 * `zoom` (CSS Viewport 1, "The zoom property"): the computed value, the effective zoom multiplied down the tree (gmark_css_computed_effective_zoom()), computed lengths that stay unscaled
 * (em, rem, lh, viewport units, inherited lengths), the snapping of a border width in the element's own device pixels, the interpolation of `zoom`. The expected snapped widths are what
 * Chromium 156 and Firefox 158 answer alike.
 */

#include <cfloat>
#include <cmath>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/markup/css.h>

#include "../../src/css/css_anim_internal.h"
#include "../css_compute_test_support.h"

using namespace cmp;

namespace {

/// A chain of elements, each the child of the one before, declared `decls[i]`, computed in one context.
struct Chain {
  Context ctx;
  std::vector<Block *> blocks;
  std::vector<Style *> styles;
  explicit Chain(const std::vector<std::string> & decls, const GMARK_CSS_Environment * env = nullptr) : ctx(R(), env) {
    for (const std::string & d : decls) {
      blocks.push_back(new Block(R(), d));
      styles.push_back(new Style());
      styles.back()->compute(ctx, blocks.back(), styles.size() > 1 ? styles[styles.size() - 2] : nullptr);
      EXPECT_EQ(styles.back()->status, GMARK_CSS_OK) << d;
    }
  }
  ~Chain() {
    for (Style * s : styles) {
      delete s;
    }
    for (Block * b : blocks) {
      delete b;
    }
  }
  Chain(const Chain &) = delete;
  Chain & operator=(const Chain &) = delete;
  double zoom() const {
    return gmark_css_computed_effective_zoom(styles.back()->s);
  }
  std::string value(const std::string & property) const {
    return styles.back()->value(property);
  }
};

std::string last(const std::vector<std::string> & decls, const std::string & property, const GMARK_CSS_Environment * env = nullptr) {
  Chain c(decls, env);
  return c.value(property);
}

double zoom_of(const std::vector<std::string> & decls) {
  Chain c(decls);
  return c.zoom();
}

TEST(CssZoom, TheComputedValueIsANumberAndZeroIsOne) {
  EXPECT_EQ(root_computed("zoom: 2", "zoom"), "2");
  EXPECT_EQ(root_computed("zoom: 50%", "zoom"), "0.5");
  EXPECT_EQ(root_computed("zoom: 0", "zoom"), "1") << "\"A 0 value is treated as if it was 1.\"";
  EXPECT_EQ(root_computed("zoom: 0%", "zoom"), "1") << "\"A 0 percentage is treated as if it was 100%.\"";
  EXPECT_EQ(root_computed("zoom: calc(2 * 3)", "zoom"), "6");
  EXPECT_EQ(root_computed("", "zoom"), "1");
  EXPECT_EQ(computed("zoom: 2", "", "zoom"), "1") << "zoom is not inherited";
  EXPECT_EQ(computed("zoom: 2", "zoom: 2", "zoom"), "2") << "the nested element's computed value is its own (css-viewport/computedStyle-zoom.html)";
}

TEST(CssZoom, TheEffectiveZoomIsTheProductDownTheTree) {
  EXPECT_EQ(gmark_css_computed_effective_zoom(nullptr), 1.0);
  EXPECT_EQ(zoom_of({""}), 1.0);
  EXPECT_EQ(zoom_of({"zoom: 2"}), 2.0);
  EXPECT_EQ(zoom_of({"zoom: 2", ""}), 2.0) << "a child with no zoom of its own";
  EXPECT_EQ(zoom_of({"zoom: 2", "zoom: 2", "zoom: 2"}), 8.0) << "css-viewport/zoom/length-implicit-and-explicit-inheritance.html: inherited 4 times specified 2";
  EXPECT_EQ(zoom_of({"zoom: 2", "zoom: 50%"}), 1.0);
  EXPECT_EQ(zoom_of({"zoom: 3", "zoom: 0"}), 3.0) << "a 0 is 1";
  EXPECT_EQ(zoom_of({"zoom: 0.5", "", "zoom: 4"}), 2.0);
}

TEST(CssZoom, AStyleSaysTheDevicePixelRatioItsBorderWidthsAreWholeAt) {
  EXPECT_EQ(gmark_css_computed_device_pixel_ratio(nullptr), 1.0);
  for (double ratio : {1.0, 1.25, 1.5, 2.25, 3.0}) {
    SCOPED_TRACE(ratio);
    GMARK_CSS_Environment env = gmark_css_environment_default();
    env.device_pixel_ratio = ratio;
    const Chain c({"zoom: 2", "zoom: 1.5; border-left: 5.3px solid"}, &env);
    const GMARK_CSS_Computed_Style * s = c.styles.back()->s;
    EXPECT_EQ(gmark_css_computed_device_pixel_ratio(s), ratio) << "the context's, whatever the zoom";
    const GMARK_CSS_Value * w = gmark_css_computed_root(s, gmark_css_registry_find_property(R(), "border-left-width", 17));
    ASSERT_NE(w, nullptr);
    EXPECT_NEAR(w->number * gmark_css_computed_effective_zoom(s) * ratio, std::floor(5.3 * 3 * ratio), 1e-9);
  }
  const Chain c({""});
  EXPECT_EQ(gmark_css_computed_device_pixel_ratio(c.styles.back()->s), 1.0) << "the default environment's";
}

TEST(CssZoom, TheEffectiveZoomStaysAPositiveFiniteNumber) {
  EXPECT_EQ(zoom_of({"zoom: 1e300", "zoom: 1e300"}), DBL_MAX) << "the product is kept in range, so a layout can divide by it";
  EXPECT_EQ(zoom_of({"zoom: 1e-300", "zoom: 1e-300"}), DBL_MIN);
  const double z = zoom_of({"zoom: 1e300", "zoom: 1e300", "zoom: 1e-300"});
  EXPECT_TRUE(std::isfinite(z) && z > 0) << z;
}

TEST(CssZoom, ComputedLengthsAreUnscaled) {
  // "Computed style APIs ... that are non-auto and non-percentage lengths must be unscaled" and the used value is pre-multiplied: nothing of the computed value moves.
  EXPECT_EQ(last({"zoom: 2", "zoom: 2; width: 100px"}, "width"), "100px");
  EXPECT_EQ(last({"zoom: 2; width: 50px", "zoom: 2; width: inherit"}, "width"), "50px") << "css-viewport/zoom/inherited-length.html";
  EXPECT_EQ(last({"zoom: 2", "zoom: 2; word-spacing: 100px", "zoom: 2"}, "word-spacing"), "100px") << "implicitly inherited";
  EXPECT_EQ(last({"zoom: 2; font-size: 10px", "zoom: 2; text-indent: 1em"}, "text-indent"), "10px");
  EXPECT_EQ(last({"zoom: 2; font-size: 10px", "zoom: 2; font-size: 1.5em"}, "font-size"), "15px");
  EXPECT_EQ(last({"zoom: 2; font-size: 10px", "zoom: 2; text-indent: 1rem"}, "text-indent"), "10px") << "rem is the root's computed size, unscaled";
  EXPECT_EQ(last({"zoom: 2", "zoom: 2; text-indent: 10vw"}, "text-indent"), "128px") << "the viewport is CSS pixels (1280 wide by default)";
  EXPECT_EQ(last({"line-height: 20px; zoom: 2", "font-size: 1lh; line-height: 1lh"}, "font-size"), "20px") << "css-viewport/zoom/line-height-computed.html";
  EXPECT_EQ(last({"zoom: 2", "zoom: 2; text-indent: calc(10% + 10px)"}, "text-indent"), "calc(10% + 10px)") << "css-viewport/zoom/calc-computed.html";
}

TEST(CssZoom, ABorderWidthIsSnappedInTheElementsDevicePixels) {
  // Chromium 156 and Firefox 158: 1.5px under an effective zoom of 4 is 6 device pixels; under 3, 4.5 is 4 (1.33333px); under 0.5, 0.75 rounds up to 1 (2px).
  EXPECT_EQ(last({"zoom: 2", "zoom: 2; border-top: solid 1.5px"}, "border-top-width"), "1.5px");
  EXPECT_EQ(last({"zoom: 2", "zoom: 2; border-top: solid 0.3px"}, "border-top-width"), "0.25px");
  EXPECT_EQ(last({"zoom: 2", "zoom: 1.5; border-top: solid 1.5px"}, "border-top-width"), "1.33333px");
  EXPECT_EQ(last({"zoom: 0.5", "border-top: solid 1.5px"}, "border-top-width"), "2px");
  EXPECT_EQ(last({"zoom: 0.5", "border-top: solid 0.3px"}, "border-top-width"), "2px");
  EXPECT_EQ(last({"zoom: 0.5", "border-top: solid 3.7px"}, "border-top-width"), "2px");
  EXPECT_EQ(last({"zoom: 2", "border-top: solid 1.25px"}, "border-top-width"), "1px") << "2.5 device pixels are 2";
  EXPECT_EQ(last({"", "border-top: solid 1.25px"}, "border-top-width"), "1px");
  EXPECT_EQ(last({"zoom: 2", "zoom: 2; outline: solid 1.5px"}, "outline-width"), "1.5px");
  EXPECT_EQ(last({"zoom: 2", "zoom: 2; column-rule: solid 1.5px"}, "column-rule-width"), "1.5px");
  EXPECT_EQ(last({"zoom: 2", "zoom: 2; border-top: solid thin"}, "border-top-width"), "1px") << "css-viewport/zoom/computed-border-width-keywords.html";
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.device_pixel_ratio = 2;
  EXPECT_EQ(last({"zoom: 0.75", "border-top: solid 1.5px"}, "border-top-width", &env), "1.33333px") << "1.5 x 0.75 x 2 = 2.25 device pixels are 2";
  EXPECT_EQ(last({"zoom: 1e300", "zoom: 1e300; border-top: solid 1.5px"}, "border-top-width"), "1.5px") << "past a double's device pixels the width is kept";
}

TEST(CssZoom, AnOutlineOffsetIsSnappedAsABorderWidthOnEitherSideOfZero) {
  // Chromium 159 snaps it and Firefox 162 does not; the working group's resolution (w3c/csswg-drafts issue 12906) has it as `outline-width`.
  EXPECT_EQ(last({"outline-offset: 2.7px"}, "outline-offset"), "2px");
  EXPECT_EQ(last({"outline-offset: -2.7px"}, "outline-offset"), "-2px");
  EXPECT_EQ(last({"outline-offset: 0.3px"}, "outline-offset"), "1px");
  EXPECT_EQ(last({"outline-offset: -0.3px"}, "outline-offset"), "-1px");
  EXPECT_EQ(last({"outline-offset: 0px"}, "outline-offset"), "0px");
  EXPECT_EQ(last({"outline-offset: -3px"}, "outline-offset"), "-3px");
  EXPECT_EQ(last({"outline-offset: calc(1px + 0.5px)"}, "outline-offset"), "1px");
  EXPECT_EQ(last({"zoom: 2; outline-offset: -1.25px"}, "outline-offset"), "-1px") << "2.5 device pixels are 2";
  EXPECT_EQ(last({"zoom: 2; outline-offset: 1.25px", "outline-offset: inherit"}, "outline-offset"), "1px");
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.device_pixel_ratio = 1.5;
  EXPECT_EQ(last({"outline-offset: 1px"}, "outline-offset", &env), "0.666667px");
  EXPECT_EQ(last({"outline-offset: -1px"}, "outline-offset", &env), "-0.666667px");
}

TEST(CssZoom, AnInitialBorderWidthIsSnappedAtEveryPixelRatio) {
  // 3px at a ratio of 2 is a whole number of device pixels under a zoom of 1.5, and not under one of 0.1 (0.6 of a device pixel, rounded up to one: 5px).
  GMARK_CSS_Environment env = gmark_css_environment_default();
  env.device_pixel_ratio = 2;
  EXPECT_EQ(last({"zoom: 10%"}, "border-top-width", &env), "5px") << "a border with no style has its width too";
  EXPECT_EQ(last({"zoom: 10%"}, "outline-width", &env), "5px");
  EXPECT_EQ(last({"zoom: 10%; border-top-style: solid"}, "border-top-width", &env), "5px");
  EXPECT_EQ(last({"zoom: 10%; border-top: solid 3px"}, "border-top-width", &env), "5px") << "the same width declared";
}

TEST(CssZoom, AnInitialBorderWidthIsSnappedInTheElementsDevicePixelsToo) {
  // The initial `medium` is 3px, snapped as any other width: under an effective zoom of 1.5 that is 4.5 device pixels, 4 (2.66667px). The context's shared initial value is the one of an
  // effective zoom of 1; before, an element that declared no width took it under any zoom (3px), and the same 3px written as a declaration computed to 2.66667px, which the compute
  // fuzzer's fixed point refused (seed family-plain-088, `zoom: 150%`). Chromium 156 answers 2.66667px for every case here; Firefox 158 takes the
  // keywords as device pixels (2px, and 4.28571px under 0.7), and both answer 2.66667px for a declared 3px. The text makes `medium` a length, 3px, so Chromium's answer is the one kept.
  EXPECT_EQ(last({"zoom: 1.5; border-top-style: solid"}, "border-top-width"), "2.66667px");
  EXPECT_EQ(last({"zoom: 150%; border-top-style: solid"}, "border-top-width"), "2.66667px");
  EXPECT_EQ(last({"zoom: 150%; border-top: solid 3px"}, "border-top-width"), "2.66667px") << "the same width declared";
  EXPECT_EQ(last({"zoom: 1.5; border-top-style: solid; border-top-width: initial"}, "border-top-width"), "2.66667px");
  EXPECT_EQ(last({"zoom: 1.5; border-top-style: solid; border-top-width: medium"}, "border-top-width"), "2.66667px");
  EXPECT_EQ(last({"zoom: 1.5"}, "outline-width"), "2.66667px");
  EXPECT_EQ(last({"zoom: 1.5; column-rule-style: solid"}, "column-rule-width"), "2.66667px");
  EXPECT_EQ(last({"zoom: 0.7; border-top-style: solid"}, "border-top-width"), "2.85714px") << "2.1 device pixels are 2";
  EXPECT_EQ(last({"zoom: 2", "zoom: 0.75; border-top-style: solid"}, "border-top-width"), "2.66667px") << "the effective zoom, not the element's own";
  EXPECT_EQ(last({"zoom: 1.5", "border-top-style: solid"}, "border-top-width"), "2.66667px") << "a zoom inherited through the effective zoom alone";
  EXPECT_EQ(last({"zoom: 2; border-top-style: solid"}, "border-top-width"), "3px") << "6 device pixels are whole";
  EXPECT_EQ(last({"border-top-style: solid"}, "border-top-width"), "3px");
  // the width is still the initial value: what `initial` gives on this element
  Chain c({"zoom: 1.5; border-top-style: solid"});
  bool initial = false;
  ASSERT_EQ(gmark_css_computed_is_initial_status(c.styles.back()->s, find(R(), "border-top-width"), &initial), GMARK_CSS_OK);
  EXPECT_TRUE(initial);
  Chain d({"zoom: 1.5; border-top-style: solid; border-top-width: 3px"});
  ASSERT_EQ(gmark_css_computed_is_initial_status(d.styles.back()->s, find(R(), "border-top-width"), &initial), GMARK_CSS_OK);
  EXPECT_TRUE(initial) << "3px snapped is what `medium` snaps to here";
  Chain e({"zoom: 1.5; border-top-style: solid; border-top-width: 2px"});
  ASSERT_EQ(gmark_css_computed_is_initial_status(e.styles.back()->s, find(R(), "border-top-width"), &initial), GMARK_CSS_OK);
  EXPECT_FALSE(initial);
}

TEST(CssZoom, ZoomInterpolatesAsANumber) {
  Context ctx(R());
  Block a(R(), "zoom: 1"), b(R(), "zoom: 200%");
  Style x, y;
  x.compute(ctx, &a);
  y.compute(ctx, &b);
  char * text = nullptr;
  size_t n = 0;
  ASSERT_EQ(css_interp_text(nullptr, CSS_BLEND_LERP, gmark_css_computed_root(x.s, find(R(), "zoom")), gmark_css_computed_root(y.s, find(R(), "zoom")), 0.25, nullptr, &text, &n,
                nullptr),
      GMARK_CSS_OK);
  EXPECT_EQ(std::string(text, n), "1.25") << "Animation type: by computed value type";
  gmark_css_serialize_buffer_free(nullptr, text);
}

} // namespace

TEST(CssZoom, AnOutlineOffsetOfInsetComputesToItself) {
  // CSS UI 4: "this value must always compute to itself rather than to an absolute length".
  EXPECT_EQ(last({"outline: solid 3px; outline-offset: inset"}, "outline-offset"), "inset");
  EXPECT_EQ(last({"zoom: 2; outline-offset: inset"}, "outline-offset"), "inset");
  EXPECT_EQ(last({"outline-offset: inset", "outline-offset: inherit"}, "outline-offset"), "inset");
}
