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
 * A computed color as straight RGBA numbers in a named space, with CSS gamut mapping, and the mix of two colors at a fraction (css_color_convert.h). The expected numbers are the
 * draft's own (CSS Color 4: the examples of "Color Conversion" and of "CSS Gamut Mapping to an RGB Destination"), the browsers' (`color-mix()` computed by this library against the
 * mix of two values), or properties the algorithm states (a color in gamut is unchanged, the result is in gamut, lightness 1 is white).
 */

#include <cmath>
#include <string>

#include <gtest/gtest.h>

#include "../css_color_test_support.h"

#include <ghoti.io/markup/css/css_color_convert.h>

namespace {

using Space = GMARK_CSS_Color_Space;

/// The four numbers of the color in `text` in `dest`; false (and `resolved` says which) when it is not a color or does not resolve.
bool to_rgba(const std::string & text, Space dest, GMARK_CSS_Gamut gamut, double out[4], const GMARK_CSS_Color_Paint_Options * o = nullptr, bool * resolved_out = nullptr) {
  gc::Color c;
  gc::read(c, text);
  if (c.status != GMARK_CSS_OK || !c.valid) {
    return false;
  }
  bool resolved = false;
  EXPECT_EQ(gmark_css_color_to_rgba(c.color, o, dest, gamut, out, &resolved), GMARK_CSS_OK) << text;
  if (resolved_out) {
    *resolved_out = resolved;
  }
  return resolved;
}

GMARK_CSS_Color_Value value_of(const std::string & text, const GMARK_CSS_Color_Paint_Options * o = nullptr) {
  gc::Color c;
  gc::read(c, text);
  GMARK_CSS_Color_Value v{};
  bool resolved = false;
  EXPECT_TRUE(c.valid) << text;
  EXPECT_EQ(gmark_css_color_value_of(c.color, o, &v, &resolved), GMARK_CSS_OK);
  EXPECT_TRUE(resolved) << text;
  return v;
}

void near4(const double got[4], double r, double g, double b, double a, double tol, const std::string & what) {
  EXPECT_NEAR(got[0], r, tol) << what;
  EXPECT_NEAR(got[1], g, tol) << what;
  EXPECT_NEAR(got[2], b, tol) << what;
  EXPECT_NEAR(got[3], a, 1e-12) << what;
}

bool in_unit(const double v[4]) {
  for (int i = 0; i < 3; i++) {
    if (!(v[i] >= 0.0 && v[i] <= 1.0)) {
      return false;
    }
  }
  return true;
}

const GMARK_CSS_Gamut NONE = GMARK_CSS_GAMUT_NONE;

}  // namespace

/* Color 4, "Color Conversion" and "Comparing color values": `red` and `color(display-p3 0.91748756 0.20028681 0.13856059)` are equivalent colors. */
TEST(CssColorConvert, ASrgbColorInDisplayP3AndOtherSpaces) {
  double v[4];
  ASSERT_TRUE(to_rgba("red", GMARK_CSS_SPACE_SRGB, NONE, v));
  near4(v, 1, 0, 0, 1, 1e-12, "red in sRGB");
  ASSERT_TRUE(to_rgba("red", GMARK_CSS_SPACE_DISPLAY_P3, NONE, v));
  near4(v, 0.91748756, 0.20028681, 0.13856059, 1, 1e-7, "red in Display P3");
  ASSERT_TRUE(to_rgba("#ff0000", GMARK_CSS_SPACE_DISPLAY_P3, NONE, v));
  near4(v, 0.91748756, 0.20028681, 0.13856059, 1, 1e-7, "#ff0000 in Display P3");
  ASSERT_TRUE(to_rgba("color(display-p3 0.91748756 0.20028681 0.13856059)", GMARK_CSS_SPACE_SRGB, NONE, v));
  near4(v, 1, 0, 0, 1, 1e-6, "the P3 form of red in sRGB");
}

/* The D65 white point: sRGB white is XYZ (0.3127/0.3290, 1, (1 - 0.3127 - 0.3290)/0.3290) in the draft. */
TEST(CssColorConvert, WhiteInXyzD65IsTheD65WhitePoint) {
  double v[4];
  ASSERT_TRUE(to_rgba("white", GMARK_CSS_SPACE_XYZ_D65, NONE, v));
  near4(v, 0.3127 / 0.3290, 1.0, (1.0 - 0.3127 - 0.3290) / 0.3290, 1, 1e-4, "white in XYZ-D65");
}

/* "Color Conversion": out-of-gamut values are kept at every step ("Color Space of Tagged Images" aside): the conversion does not clamp. The draft's example is
   `color(display-p3 0.3731 0.4673 1.105)`, the same color as `oklch(65% 0.25 270)`. */
TEST(CssColorConvert, TheConversionIsNotClamped) {
  double v[4];
  ASSERT_TRUE(to_rgba("oklch(65% 0.25 270)", GMARK_CSS_SPACE_DISPLAY_P3, NONE, v));
  near4(v, 0.3731, 0.4673, 1.105, 1, 2e-3, "oklch(65% 0.25 270) in Display P3");
  EXPECT_GT(v[2], 1.0);
  ASSERT_TRUE(to_rgba("color(rec2020 0 1 0)", GMARK_CSS_SPACE_SRGB, NONE, v));
  EXPECT_LT(v[0], 0.0);
  EXPECT_GT(v[1], 1.0);
}

/* Color 4, "Missing color components": "a missing component behaves as a zero value ... rendering the color directly, converting it to another color space"; the alpha channel's included. */
TEST(CssColorConvert, ANoneComponentIsZero) {
  double v[4];
  ASSERT_TRUE(to_rgba("color(srgb 1 none 0.5)", GMARK_CSS_SPACE_SRGB, NONE, v));
  near4(v, 1, 0, 0.5, 1, 1e-12, "color(srgb 1 none 0.5)");
  ASSERT_TRUE(to_rgba("lab(none 0 0)", GMARK_CSS_SPACE_SRGB, NONE, v));
  near4(v, 0, 0, 0, 1, 1e-9, "lab(none 0 0) is black");
  ASSERT_TRUE(to_rgba("oklch(0.5 0.1 none)", GMARK_CSS_SPACE_OKLCH, NONE, v));
  EXPECT_NEAR(v[2], 0.0, 1e-12) << "a missing hue is 0deg";
  ASSERT_TRUE(to_rgba("color(srgb 1 0 0 / none)", GMARK_CSS_SPACE_SRGB, NONE, v));
  EXPECT_EQ(v[3], 0.0) << "a missing alpha is zero";
}

/* The forms that are not one color of one space: `color-mix()` (in sRGB, half and half), a relative color, `light-dark()`. */
TEST(CssColorConvert, MixesRelativeColorsAndLightDark) {
  double v[4];
  ASSERT_TRUE(to_rgba("color-mix(in srgb, red, blue)", GMARK_CSS_SPACE_SRGB, NONE, v));
  near4(v, 0.5, 0, 0.5, 1, 1e-12, "color-mix(in srgb, red, blue)");
  ASSERT_TRUE(to_rgba("color-mix(in srgb, red 25%, blue)", GMARK_CSS_SPACE_SRGB, NONE, v));
  near4(v, 0.25, 0, 0.75, 1, 1e-12, "25% red");
  ASSERT_TRUE(to_rgba("rgb(from red r g 255)", GMARK_CSS_SPACE_SRGB, NONE, v));
  near4(v, 1, 0, 1, 1, 1e-12, "a relative color");
  ASSERT_TRUE(to_rgba("rgb(from color(display-p3 1 0 0) r g b / 0.5)", GMARK_CSS_SPACE_DISPLAY_P3, NONE, v));
  EXPECT_NEAR(v[3], 0.5, 1e-12);
  GMARK_CSS_Color_Paint_Options o = gmark_css_color_paint_options_default();
  ASSERT_TRUE(to_rgba("light-dark(red, blue)", GMARK_CSS_SPACE_SRGB, NONE, v, &o));
  near4(v, 1, 0, 0, 1, 1e-12, "light");
  o.scheme = GMARK_CSS_SCHEME_DARK;
  ASSERT_TRUE(to_rgba("light-dark(red, blue)", GMARK_CSS_SPACE_SRGB, NONE, v, &o));
  near4(v, 0, 0, 1, 1, 1e-12, "dark");
  ASSERT_TRUE(to_rgba("color-mix(in srgb, light-dark(red, white), blue)", GMARK_CSS_SPACE_SRGB, NONE, v, &o));
  near4(v, 0.5, 0.5, 1, 1, 1e-12, "light-dark() inside a mix takes the scheme");
}

/* `currentcolor` is the caller's replacement, also inside a mix; with none it is unresolved, which is no failure. */
TEST(CssColorConvert, CurrentColorIsTheCallersReplacement) {
  gc::Color cur;
  gc::read(cur, "color(display-p3 0 1 0)");
  ASSERT_TRUE(cur.valid);
  GMARK_CSS_Color_Paint_Options o = gmark_css_color_paint_options_default();
  double v[4];
  bool resolved = true;
  EXPECT_FALSE(to_rgba("currentcolor", GMARK_CSS_SPACE_DISPLAY_P3, NONE, v, &o, &resolved));
  EXPECT_FALSE(resolved);
  EXPECT_FALSE(to_rgba("color-mix(in srgb, currentcolor, white)", GMARK_CSS_SPACE_SRGB, NONE, v, &o, &resolved));
  o.current_color = cur.color;
  ASSERT_TRUE(to_rgba("currentcolor", GMARK_CSS_SPACE_DISPLAY_P3, NONE, v, &o));
  near4(v, 0, 1, 0, 1, 1e-9, "currentcolor");
  ASSERT_TRUE(to_rgba("color-mix(in display-p3, currentcolor, white)", GMARK_CSS_SPACE_DISPLAY_P3, NONE, v, &o));
  near4(v, 0.5, 1, 0.5, 1, 1e-9, "currentcolor inside a mix");
  gc::Color self;
  gc::read(self, "currentcolor");
  o.current_color = self.color;
  EXPECT_FALSE(to_rgba("currentcolor", GMARK_CSS_SPACE_SRGB, NONE, v, &o, &resolved)) << "a replacement that is currentcolor is unresolved";
}

namespace {
struct Palette {
  int calls = 0;
  GMARK_CSS_Color_Scheme last = GMARK_CSS_SCHEME_LIGHT;
};
bool resolver(void * user, const GMARK_CSS_Color *, GMARK_CSS_Color_Scheme scheme, double rgba[4]) {
  Palette * p = static_cast<Palette *>(user);
  p->calls++;
  p->last = scheme;
  rgba[0] = 0;
  rgba[1] = 128;
  rgba[2] = 255;
  rgba[3] = 0.5;
  return true;
}
}  // namespace

/* A system color is the environment's: the callback is asked with the scheme and answers sRGB 0 to 255; with none, and no palette, the color is unresolved; with the default
   palette it is that palette's. */
TEST(CssColorConvert, ASystemColorIsTheEnvironmentsOrThePalettes) {
  double v[4];
  bool resolved = true;
  EXPECT_FALSE(to_rgba("CanvasText", GMARK_CSS_SPACE_SRGB, NONE, v, nullptr, &resolved));
  EXPECT_FALSE(resolved);
  GMARK_CSS_Color_Paint_Options o = gmark_css_color_paint_options_default();
  o.system_color_palette = true;
  ASSERT_TRUE(to_rgba("Canvas", GMARK_CSS_SPACE_SRGB, NONE, v, &o));
  near4(v, 1, 1, 1, 1, 1e-12, "Canvas in the light palette");
  o.scheme = GMARK_CSS_SCHEME_DARK;
  ASSERT_TRUE(to_rgba("CanvasText", GMARK_CSS_SPACE_SRGB, NONE, v, &o));
  EXPECT_GT(v[0], 0.9) << "CanvasText in the dark palette is light";
  EXPECT_NEAR(v[3], 1, 1e-12);
  Palette p;
  o.resolve_color = resolver;
  o.user = &p;
  ASSERT_TRUE(to_rgba("Highlight", GMARK_CSS_SPACE_SRGB, NONE, v, &o));
  near4(v, 0, 128.0 / 255.0, 1, 0.5, 1e-12, "the callback's answer");
  EXPECT_EQ(p.calls, 1);
  EXPECT_EQ(p.last, GMARK_CSS_SCHEME_DARK);
  ASSERT_TRUE(to_rgba("color-mix(in srgb, Highlight, white)", GMARK_CSS_SPACE_SRGB, NONE, v, &o));
  EXPECT_EQ(p.calls, 2) << "inside a mix too";
}

/* Color 4, 14: "relative colorimetric intent, thus colors inside the destination gamut are unchanged". */
TEST(CssColorGamut, AColorInGamutIsUnchanged) {
  for (const char * text : {"red", "color(display-p3 0.3 0.4 0.5)", "oklch(60% 0.1 200)", "lab(50 20 -30)", "color(srgb 0 0 0)", "color(srgb 1 1 1)", "hsl(120 50% 50%)"}) {
    double a[4], b[4];
    ASSERT_TRUE(to_rgba(text, GMARK_CSS_SPACE_SRGB, NONE, a));
    ASSERT_TRUE(in_unit(a)) << text << " is meant to be in the gamut";
    ASSERT_TRUE(to_rgba(text, GMARK_CSS_SPACE_SRGB, GMARK_CSS_GAMUT_SRGB, b));
    near4(b, a[0], a[1], a[2], a[3], 0.0, text);
  }
}

/* The examples of the draft: Display P3 primary yellow to sRGB (`color(srgb 1 1 -0.3463)`, oklch(0.96476 0.24503 110.23): "a similar, but lower chroma color"), and the two examples of
   "CSS Gamut Mapping to an RGB Destination" (`color(display-p3 1.1 0.4 0.2)` and `oklch(76% 0.27 60)` to Display P3). The algorithm's own numbers are "such as", so the check is the
   properties the text states: in gamut, the lightness of the original, the hue of the original, a chroma that is lower. */
TEST(CssColorGamut, AMappedColorKeepsItsLightnessAndHueAndLosesChroma) {
  struct Case { const char * text; Space space; GMARK_CSS_Gamut gamut; };
  const Case cases[] = {
      {"color(display-p3 1 1 0)", GMARK_CSS_SPACE_SRGB, GMARK_CSS_GAMUT_SRGB},
      {"color(display-p3 1.1 0.4 0.2)", GMARK_CSS_SPACE_DISPLAY_P3, GMARK_CSS_GAMUT_DISPLAY_P3},
      {"oklch(76% 0.27 60)", GMARK_CSS_SPACE_DISPLAY_P3, GMARK_CSS_GAMUT_DISPLAY_P3},
      {"oklch(65% 0.25 270)", GMARK_CSS_SPACE_SRGB, GMARK_CSS_GAMUT_SRGB},
      {"color(rec2020 0 1 0)", GMARK_CSS_SPACE_DISPLAY_P3, GMARK_CSS_GAMUT_DISPLAY_P3},
      {"color(prophoto-rgb 0.2 1 0.1)", GMARK_CSS_SPACE_SRGB, GMARK_CSS_GAMUT_SRGB},
      {"lab(60 100 -100)", GMARK_CSS_SPACE_SRGB, GMARK_CSS_GAMUT_SRGB},
  };
  for (const Case & c : cases) {
    SCOPED_TRACE(c.text);
    gc::Color col;
    gc::read(col, c.text);
    ASSERT_TRUE(col.valid);
    bool resolved = false;
    double raw[4], mapped[4];
    ASSERT_EQ(gmark_css_color_to_rgba(col.color, nullptr, c.space, NONE, raw, &resolved), GMARK_CSS_OK);
    ASSERT_EQ(gmark_css_color_to_rgba(col.color, nullptr, c.space, c.gamut, mapped, &resolved), GMARK_CSS_OK);
    EXPECT_FALSE(in_unit(raw)) << "the case is out of gamut";
    EXPECT_TRUE(in_unit(mapped));
    // OkLCh of both, through the library's own conversion of the values
    GMARK_CSS_Color_Value orig = value_of(c.text), mv{};
    mv.space = c.space;
    for (int i = 0; i < 3; i++) {
      mv.c[i] = mapped[i];
    }
    mv.alpha = 1;
    double lo[4], lm[4];
    ASSERT_EQ(gmark_css_color_value_convert(&orig, GMARK_CSS_SPACE_OKLCH, NONE, lo), GMARK_CSS_OK);
    ASSERT_EQ(gmark_css_color_value_convert(&mv, GMARK_CSS_SPACE_OKLCH, NONE, lm), GMARK_CSS_OK);
    EXPECT_NEAR(lm[0], lo[0], 0.03) << "lightness";
    double dh = std::fabs(lm[2] - lo[2]);
    dh = dh > 180 ? 360 - dh : dh;
    EXPECT_LT(dh, 6.0) << "hue";
    EXPECT_LT(lm[1], lo[1]) << "chroma is lower";
  }
}

TEST(CssColorGamut, TheDraftsExamplesOfMappingToDisplayP3) {
  double v[4];
  // "gamut mapping will produce a similar, but lower chroma, color, such as color(display-p3 1 0.473 0.314)"
  ASSERT_TRUE(to_rgba("color(display-p3 1.1 0.4 0.2)", GMARK_CSS_SPACE_DISPLAY_P3, GMARK_CSS_GAMUT_DISPLAY_P3, v));
  near4(v, 1, 0.473, 0.314, 1, 0.03, "the red coordinate is out of range");
  // "such as color(display-p3 1 0.546 0)"
  ASSERT_TRUE(to_rgba("oklch(76% 0.27 60)", GMARK_CSS_SPACE_DISPLAY_P3, GMARK_CSS_GAMUT_DISPLAY_P3, v));
  near4(v, 1, 0.546, 0, 1, 0.03, "the canvas example");
}

/* "if the Lightness of origin_OkLCh is greater than or equal to 100%, convert oklab(1 0 0 / origin.alpha) to destination ... less than or equal to 0%, oklab(0 0 0 / origin.alpha)". */
TEST(CssColorGamut, LightnessBeyondTheRangeIsWhiteOrBlackWithTheAlpha) {
  double v[4];
  ASSERT_TRUE(to_rgba("oklch(1.2 0.3 120 / 0.5)", GMARK_CSS_SPACE_SRGB, GMARK_CSS_GAMUT_SRGB, v));
  near4(v, 1, 1, 1, 0.5, 1e-9, "L over 1");
  ASSERT_TRUE(to_rgba("oklch(1 0.3 120)", GMARK_CSS_SPACE_DISPLAY_P3, GMARK_CSS_GAMUT_DISPLAY_P3, v));
  near4(v, 1, 1, 1, 1, 1e-9, "L = 1");
  ASSERT_TRUE(to_rgba("oklch(-0.2 0.3 120 / 0.25)", GMARK_CSS_SPACE_SRGB, GMARK_CSS_GAMUT_SRGB, v));
  near4(v, 0, 0, 0, 0.25, 1e-9, "L below 0");
  ASSERT_TRUE(to_rgba("lab(120 0 0)", GMARK_CSS_SPACE_SRGB, GMARK_CSS_GAMUT_SRGB, v));
  near4(v, 1, 1, 1, 1, 1e-9, "lab() lightness over 100 is white");
}

/* The flag names the gamut: the destination's own (and none for a space with no limits), or one named; the result is converted to the destination afterwards. */
TEST(CssColorGamut, TheGamutIsTheDestinationsOrANamedOne) {
  double a[4], b[4], c[4], d[4];
  ASSERT_TRUE(to_rgba("color(rec2020 0 1 0)", GMARK_CSS_SPACE_DISPLAY_P3, GMARK_CSS_GAMUT_DESTINATION, a));
  ASSERT_TRUE(to_rgba("color(rec2020 0 1 0)", GMARK_CSS_SPACE_DISPLAY_P3, GMARK_CSS_GAMUT_DISPLAY_P3, b));
  near4(a, b[0], b[1], b[2], b[3], 0.0, "destination is Display P3");
  EXPECT_TRUE(in_unit(a));
  ASSERT_TRUE(to_rgba("color(rec2020 0 1 0)", GMARK_CSS_SPACE_XYZ_D65, GMARK_CSS_GAMUT_DESTINATION, c));
  ASSERT_TRUE(to_rgba("color(rec2020 0 1 0)", GMARK_CSS_SPACE_XYZ_D65, NONE, d));
  near4(c, d[0], d[1], d[2], d[3], 0.0, "XYZ has no gamut limits: no mapping");
  // mapped to sRGB and expressed in Display P3: inside sRGB's gamut, so inside P3's and not all of P3
  ASSERT_TRUE(to_rgba("color(rec2020 0 1 0)", GMARK_CSS_SPACE_DISPLAY_P3, GMARK_CSS_GAMUT_SRGB, a));
  EXPECT_TRUE(in_unit(a));
  ASSERT_TRUE(to_rgba("color(rec2020 0 1 0)", GMARK_CSS_SPACE_SRGB, GMARK_CSS_GAMUT_SRGB, c));
  GMARK_CSS_Color_Value srgb{};
  srgb.space = GMARK_CSS_SPACE_SRGB;
  for (int i = 0; i < 3; i++) {
    srgb.c[i] = c[i];
  }
  srgb.alpha = 1;
  ASSERT_EQ(gmark_css_color_value_convert(&srgb, GMARK_CSS_SPACE_DISPLAY_P3, NONE, b), GMARK_CSS_OK);
  near4(a, b[0], b[1], b[2], 1, 1e-9, "sRGB-mapped, in Display P3");
}

/* The mapping is deterministic, in gamut over a sweep of every space and hue, and idempotent: what is in gamut is unchanged. */
TEST(CssColorGamut, ASweepIsInGamutAndIdempotent) {
  const GMARK_CSS_Gamut gamuts[] = {GMARK_CSS_GAMUT_SRGB, GMARK_CSS_GAMUT_DISPLAY_P3, GMARK_CSS_GAMUT_A98_RGB, GMARK_CSS_GAMUT_PROPHOTO_RGB, GMARK_CSS_GAMUT_REC2020};
  const Space spaces[] = {GMARK_CSS_SPACE_SRGB, GMARK_CSS_SPACE_DISPLAY_P3, GMARK_CSS_SPACE_A98_RGB, GMARK_CSS_SPACE_PROPHOTO_RGB, GMARK_CSS_SPACE_REC2020};
  int mapped = 0;
  for (size_t gi = 0; gi < 5; gi++) {
    for (int l = 5; l <= 95; l += 15) {
      for (int c = 0; c <= 160; c += 20) {
        for (int h = 0; h < 360; h += 30) {
          GMARK_CSS_Color_Value v{};
          v.space = GMARK_CSS_SPACE_LCH;
          v.c[0] = l;
          v.c[1] = c;
          v.c[2] = h;
          v.alpha = 1;
          double m1[4], m2[4];
          ASSERT_EQ(gmark_css_color_value_convert(&v, spaces[gi], gamuts[gi], m1), GMARK_CSS_OK);
          EXPECT_TRUE(in_unit(m1)) << "lch(" << l << " " << c << " " << h << ") gamut " << gi;
          GMARK_CSS_Color_Value w{};
          w.space = spaces[gi];
          for (int i = 0; i < 3; i++) {
            w.c[i] = m1[i];
          }
          w.alpha = 1;
          ASSERT_EQ(gmark_css_color_value_convert(&w, spaces[gi], gamuts[gi], m2), GMARK_CSS_OK);
          for (int i = 0; i < 4; i++) {
            EXPECT_EQ(m1[i], m2[i]) << "idempotent: lch(" << l << " " << c << " " << h << ") gamut " << gi;
          }
          double raw[4];
          ASSERT_EQ(gmark_css_color_value_convert(&v, spaces[gi], NONE, raw), GMARK_CSS_OK);
          if (!in_unit(raw)) {
            mapped++;
          }
          else {
            for (int i = 0; i < 3; i++) {
              EXPECT_EQ(raw[i], m1[i]) << "in gamut: unchanged";
            }
          }
        }
      }
    }
  }
  EXPECT_GT(mapped, 100) << "the sweep reaches outside the gamut";
}

TEST(CssColorConvert, ArgumentsAreChecked) {
  GMARK_CSS_Color_Value v{};
  v.space = GMARK_CSS_SPACE_SRGB;
  double out[4];
  EXPECT_EQ(gmark_css_color_value_convert(nullptr, GMARK_CSS_SPACE_SRGB, NONE, out), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_color_value_convert(&v, GMARK_CSS_SPACE_SRGB, NONE, nullptr), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_color_value_convert(&v, GMARK_CSS_SPACE_CUSTOM, NONE, out), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_color_value_convert(&v, GMARK_CSS_SPACE_SRGB, static_cast<GMARK_CSS_Gamut>(99), out), GMARK_CSS_E_INVALID);
  v.c[1] = std::nan("");
  EXPECT_EQ(gmark_css_color_value_convert(&v, GMARK_CSS_SPACE_SRGB, NONE, out), GMARK_CSS_E_INVALID);
  v.c[1] = 0;
  v.space = GMARK_CSS_SPACE_CUSTOM;
  EXPECT_EQ(gmark_css_color_value_convert(&v, GMARK_CSS_SPACE_SRGB, NONE, out), GMARK_CSS_E_INVALID);
  GMARK_CSS_Color_Value o2{};
  v.space = GMARK_CSS_SPACE_SRGB;
  EXPECT_EQ(gmark_css_color_value_mix(&v, &v, std::nan(""), GMARK_CSS_SPACE_SRGB, GMARK_CSS_HUE_UNSPECIFIED, &o2), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_color_value_mix(&v, &v, 0.5, GMARK_CSS_SPACE_CUSTOM, GMARK_CSS_HUE_UNSPECIFIED, &o2), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_color_value_mix(nullptr, &v, 0.5, GMARK_CSS_SPACE_SRGB, GMARK_CSS_HUE_UNSPECIFIED, &o2), GMARK_CSS_E_INVALID);
  bool resolved = true;
  EXPECT_EQ(gmark_css_color_value_of(nullptr, nullptr, &o2, &resolved), GMARK_CSS_E_INVALID);
  gc::Color c;
  gc::read(c, "red");
  EXPECT_EQ(gmark_css_color_value_of(c.color, nullptr, nullptr, &resolved), GMARK_CSS_E_INVALID);
  EXPECT_EQ(gmark_css_color_to_rgba(c.color, nullptr, GMARK_CSS_SPACE_SRGB, NONE, nullptr, &resolved), GMARK_CSS_E_INVALID);
}

/* ---- mixing ---------------------------------------------------------------------------------------------------- */

/* Color 4, 13: premultiplied; a color of alpha 0 contributes no color: red at alpha 0 and blue at half way is blue at half the alpha. */
TEST(CssColorMix, ChannelsArePremultipliedByAlpha) {
  GMARK_CSS_Color_Value a = value_of("rgb(255 0 0 / 0)"), b = value_of("blue"), m{};
  ASSERT_EQ(gmark_css_color_value_mix(&a, &b, 0.5, GMARK_CSS_SPACE_SRGB, GMARK_CSS_HUE_UNSPECIFIED, &m), GMARK_CSS_OK);
  EXPECT_EQ(m.space, GMARK_CSS_SPACE_SRGB);
  EXPECT_NEAR(m.c[0], 0, 1e-12);
  EXPECT_NEAR(m.c[1], 0, 1e-12);
  EXPECT_NEAR(m.c[2], 1, 1e-12);
  EXPECT_NEAR(m.alpha, 0.5, 1e-12);
  double out[4];
  ASSERT_EQ(gmark_css_color_value_convert(&m, GMARK_CSS_SPACE_SRGB, NONE, out), GMARK_CSS_OK);
  near4(out, 0, 0, 1, 0.5, 1e-12, "straight");
}

TEST(CssColorMix, TheEndsAreTheColors) {
  GMARK_CSS_Color_Value a = value_of("oklch(60% 0.15 30)"), b = value_of("oklch(80% 0.1 200)"), m{};
  ASSERT_EQ(gmark_css_color_value_mix(&a, &b, 0.0, GMARK_CSS_SPACE_OKLCH, GMARK_CSS_HUE_UNSPECIFIED, &m), GMARK_CSS_OK);
  EXPECT_NEAR(m.c[0], 0.6, 1e-12);
  EXPECT_NEAR(m.c[1], 0.15, 1e-12);
  EXPECT_NEAR(m.c[2], 30, 1e-9);
  ASSERT_EQ(gmark_css_color_value_mix(&a, &b, 1.0, GMARK_CSS_SPACE_OKLCH, GMARK_CSS_HUE_UNSPECIFIED, &m), GMARK_CSS_OK);
  EXPECT_NEAR(m.c[0], 0.8, 1e-12);
  EXPECT_NEAR(m.c[2], 200, 1e-9);
}

/* The hue methods of Color 4, 13: shorter (the default), longer, increasing and decreasing, between 10deg and 350deg. */
TEST(CssColorMix, TheHueMethods) {
  GMARK_CSS_Color_Value a = value_of("oklch(0.6 0.1 10)"), b = value_of("oklch(0.6 0.1 350)"), m{};
  struct { GMARK_CSS_Hue_Method method; double hue; } cases[] = {
      {GMARK_CSS_HUE_UNSPECIFIED, 0}, {GMARK_CSS_HUE_SHORTER, 0}, {GMARK_CSS_HUE_LONGER, 180}, {GMARK_CSS_HUE_INCREASING, 180}, {GMARK_CSS_HUE_DECREASING, 0}};
  for (auto & c : cases) {
    ASSERT_EQ(gmark_css_color_value_mix(&a, &b, 0.5, GMARK_CSS_SPACE_OKLCH, c.method, &m), GMARK_CSS_OK);
    EXPECT_NEAR(std::fmod(m.c[2] + 360.0, 360.0), c.hue, 1e-9) << "method " << c.method;
  }
  ASSERT_EQ(gmark_css_color_value_mix(&a, &b, 0.25, GMARK_CSS_SPACE_OKLCH, GMARK_CSS_HUE_SHORTER, &m), GMARK_CSS_OK);
  EXPECT_NEAR(m.c[2], 5, 1e-9) << "a quarter of the way the short way round: 10 to 0";
}

/* Color 4, 13: a missing component takes the other color's value, and a component missing in both is missing in the result. */
TEST(CssColorMix, MissingComponentsTakeTheOthersValue) {
  GMARK_CSS_Color_Value a = value_of("lch(50 20 none)"), b = value_of("lch(70 40 120)"), m{};
  ASSERT_EQ(gmark_css_color_value_mix(&a, &b, 0.5, GMARK_CSS_SPACE_LCH, GMARK_CSS_HUE_UNSPECIFIED, &m), GMARK_CSS_OK);
  EXPECT_NEAR(m.c[0], 60, 1e-9);
  EXPECT_NEAR(m.c[1], 30, 1e-9);
  EXPECT_NEAR(m.c[2], 120, 1e-9) << "the missing hue is the other's";
  EXPECT_FALSE(m.missing[2]);
  GMARK_CSS_Color_Value c = value_of("lch(50 20 none)"), d = value_of("lch(70 40 none)");
  ASSERT_EQ(gmark_css_color_value_mix(&c, &d, 0.5, GMARK_CSS_SPACE_LCH, GMARK_CSS_HUE_UNSPECIFIED, &m), GMARK_CSS_OK);
  EXPECT_TRUE(m.missing[2]) << "missing in both: missing in the result";
}

/* The mix of two colors at a fraction is `color-mix()` of them at that share, which this library computes (and the browsers agree on): every space, hue method and several fractions. */
TEST(CssColorMix, AgreesWithColorMixOfTheSameColors) {
  const char * colors[] = {"rgb(255 0 0)", "hsl(200 70% 40% / 0.6)", "oklch(0.7 0.18 300)", "lab(40 50 -60 / 0.8)", "color(display-p3 0.2 0.9 0.4)", "rgb(10 200 30 / 0.2)", "oklab(0.9 -0.05 0.1)", "hwb(30 20% 10%)"};
  const char * spaces[] = {"srgb", "srgb-linear", "display-p3", "a98-rgb", "prophoto-rgb", "rec2020", "xyz-d65", "xyz-d50", "lab", "oklab", "lch", "oklch", "hsl", "hwb"};
  const Space ids[] = {GMARK_CSS_SPACE_SRGB, GMARK_CSS_SPACE_SRGB_LINEAR, GMARK_CSS_SPACE_DISPLAY_P3, GMARK_CSS_SPACE_A98_RGB, GMARK_CSS_SPACE_PROPHOTO_RGB, GMARK_CSS_SPACE_REC2020,
      GMARK_CSS_SPACE_XYZ_D65, GMARK_CSS_SPACE_XYZ_D50, GMARK_CSS_SPACE_LAB, GMARK_CSS_SPACE_OKLAB, GMARK_CSS_SPACE_LCH, GMARK_CSS_SPACE_OKLCH, GMARK_CSS_SPACE_HSL, GMARK_CSS_SPACE_HWB};
  const char * method_text[] = {"", " shorter hue", " longer hue", " increasing hue", " decreasing hue"};
  const GMARK_CSS_Hue_Method methods[] = {GMARK_CSS_HUE_UNSPECIFIED, GMARK_CSS_HUE_SHORTER, GMARK_CSS_HUE_LONGER, GMARK_CSS_HUE_INCREASING, GMARK_CSS_HUE_DECREASING};
  const double fractions[] = {0.25, 0.5, 0.8};
  int checked = 0;
  for (size_t ai = 0; ai < 8; ai++) {
    for (size_t bi = 0; bi < 8; bi += 3) {
      for (size_t si = 0; si < 14; si++) {
        const bool polar = ids[si] == GMARK_CSS_SPACE_LCH || ids[si] == GMARK_CSS_SPACE_OKLCH || ids[si] == GMARK_CSS_SPACE_HSL || ids[si] == GMARK_CSS_SPACE_HWB;
        for (size_t mi = 0; mi < (polar ? 5u : 1u); mi++) {
          for (double f : fractions) {
            const std::string text = std::string("color-mix(in ") + spaces[si] + method_text[mi] + ", " + colors[ai] + " " + std::to_string((1.0 - f) * 100.0) + "%, " + colors[bi] + " " +
                std::to_string(f * 100.0) + "%)";
            GMARK_CSS_Color_Value expected = value_of(text);
            GMARK_CSS_Color_Value a = value_of(colors[ai]), b = value_of(colors[bi]), got{};
            ASSERT_EQ(gmark_css_color_value_mix(&a, &b, f, ids[si], methods[mi], &got), GMARK_CSS_OK);
            // compare in a common space; the mix in a polar space has a hue that may be missing
            double e[4], g[4];
            ASSERT_EQ(gmark_css_color_value_convert(&expected, GMARK_CSS_SPACE_XYZ_D65, NONE, e), GMARK_CSS_OK);
            ASSERT_EQ(gmark_css_color_value_convert(&got, GMARK_CSS_SPACE_XYZ_D65, NONE, g), GMARK_CSS_OK);
            for (int i = 0; i < 4; i++) {
              EXPECT_NEAR(e[i], g[i], 1e-5) << text << " channel " << i;
            }
            checked++;
          }
        }
      }
    }
  }
  EXPECT_GT(checked, 1000);
}
