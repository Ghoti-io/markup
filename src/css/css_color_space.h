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
 * The color spaces of CSS Color 4 and the conversions between them (private). Every conversion goes through XYZ-D65, with a Bradford adaptation to and
 * from D50 where a space is defined against D50 (Lab, LCH, XYZ-D50, ProPhoto), in IEEE double arithmetic and the `math` library's functions only (no
 * `<math.h>`: a color means the same number on every host). A channel that is missing (`none`) is carried as a flag beside the number, never as a NaN.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_COLOR_SPACE_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_COLOR_SPACE_H

#include <stdbool.h>

#include <ghoti.io/markup/css/css_color.h>

#include <ghoti.io/markup/macros.h>

#ifdef __cplusplus
extern "C" {
#endif

/// A color in one space: three channels in the space's own units (sRGB 0 to 1, Lab L 0 to 100, a hue in degrees ...), an alpha 0 to 1, and which are missing.
typedef struct {
  GMARK_CSS_Color_Space space;
  double c[3];
  double alpha;
  bool none[4]; ///< The three channels and the alpha.
} css_cs;

/// The matrices of tools/css/gen-color-tables.py (src/css/css_color_tables.c).
GMARK_INTERNAL_API extern const double css_cs_srgb_to_xyz[3][3];
GMARK_INTERNAL_API extern const double css_cs_xyz_to_srgb[3][3];
GMARK_INTERNAL_API extern const double css_cs_display_p3_to_xyz[3][3];
GMARK_INTERNAL_API extern const double css_cs_xyz_to_display_p3[3][3];
GMARK_INTERNAL_API extern const double css_cs_a98_rgb_to_xyz[3][3];
GMARK_INTERNAL_API extern const double css_cs_xyz_to_a98_rgb[3][3];
GMARK_INTERNAL_API extern const double css_cs_prophoto_rgb_to_xyz[3][3];
GMARK_INTERNAL_API extern const double css_cs_xyz_to_prophoto_rgb[3][3];
GMARK_INTERNAL_API extern const double css_cs_rec2020_to_xyz[3][3];
GMARK_INTERNAL_API extern const double css_cs_xyz_to_rec2020[3][3];
GMARK_INTERNAL_API extern const double css_cs_d65_to_d50[3][3];
GMARK_INTERNAL_API extern const double css_cs_d50_to_d65[3][3];
GMARK_INTERNAL_API extern const double css_cs_xyz_to_lms[3][3];
GMARK_INTERNAL_API extern const double css_cs_lms_to_xyz[3][3];
GMARK_INTERNAL_API extern const double css_cs_lmsp_to_oklab[3][3];
GMARK_INTERNAL_API extern const double css_cs_oklab_to_lmsp[3][3];

/// Whether the space has a hue channel (LCH, OKLCH, HSL, HWB) and which index it is (0 for HSL and HWB, 2 for LCH and OKLCH); -1 for none.
GMARK_INTERNAL_API int css_cs_hue_index(GMARK_CSS_Color_Space space);
/// Whether the space is one of the polar ones.
GMARK_INTERNAL_API bool css_cs_is_polar(GMARK_CSS_Color_Space space);
/// Whether the space is one that the legacy `rgb()`, `hsl()` and `hwb()` forms are in (sRGB, HSL, HWB).
GMARK_INTERNAL_API bool css_cs_is_legacy(GMARK_CSS_Color_Space space);

/// Convert. `in` and `out` may not be the same object. Missing channels: a channel that is missing in the source stays missing in the target only where the two spaces
/// share it (Color 4, "Missing color components and the none keyword": the analogous components); every other channel of the target is computed from the values
/// in which the missing ones are 0. A hue that is powerless is missing in the result of a conversion into a polar space.
GMARK_INTERNAL_API void css_cs_convert(const css_cs * in, GMARK_CSS_Color_Space to, css_cs * out);

/// Whether the two are equivalent colors (Color 4, "Comparing <color> Values"). Two of one space are compared channel by channel, a missing one being equal to a missing one
/// alone; two of different spaces as Oklab, and a color written with a missing channel is equal to none of another space. A hue that is only powerless does not make the color
/// one of those: `oklch(0 0 0)` is `black`, as the test of that section has it, though its steps, read by the letter, have the hue missing.
GMARK_INTERNAL_API bool css_cs_equivalent(const css_cs * a, const css_cs * b);

/// To XYZ-D65 and from it (the channels as numbers; no flags).
GMARK_INTERNAL_API void css_cs_to_xyz65(GMARK_CSS_Color_Space from, const double in[3], double out[3]);
GMARK_INTERNAL_API void css_cs_from_xyz65(GMARK_CSS_Color_Space to, const double in[3], double out[3]);

/// Whether the space has a gamut (an RGB space, and HSL and HWB, which are sRGB written another way) and not "no gamut limits" (XYZ, Lab, LCH, Oklab, OkLCh).
GMARK_INTERNAL_API bool css_cs_has_gamut(GMARK_CSS_Color_Space space);
/// The space whose gamut `space` has: sRGB for HSL and HWB, else `space`.
GMARK_INTERNAL_API GMARK_CSS_Color_Space css_cs_gamut_space(GMARK_CSS_Color_Space space);
/// CSS gamut mapping of `in` to the gamut of `gamut` (Color 4, 14.3: the binary search with local MINDE): `out` is in `gamut`'s space, in its gamut, missing components as 0.
/// A space with no gamut limits converts without mapping.
GMARK_INTERNAL_API void css_cs_gamut_map(const css_cs * in, GMARK_CSS_Color_Space gamut, css_cs * out);

#ifdef __cplusplus
}
#endif

#endif
