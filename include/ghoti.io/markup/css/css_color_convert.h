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
 * @file css_color_convert.h
 * @brief A computed color as straight RGBA numbers in a named color space, with CSS gamut mapping, and the mix of two colors at a fraction: what a painter needs of a color.
 *
 * Reference: CSS Color Module Level 4, Editor's Draft (pinned in tools/css/DRAFTS_COMMIT): section 13 "Interpolation" (premultiplied, the interpolation space, missing
 * components, the hue methods), 14 "Gamut Mapping" (the CSS gamut mapping algorithm: constant-lightness, constant-hue chroma reduction in OkLCh, with the local clip of
 * "Binary Search Gamut Mapping with Local MINDE"), 11 "Color Conversion" and the "Missing color components" subsection of section 4 ("a missing component behaves as a zero value", the alpha
 * channel's included); CSS Color 5, 3 and 4 for `color-mix()` and relative colors, CSS Color Adjust 1, 2.3 for the scheme of `light-dark()`.
 *
 * ## What it answers
 *
 * A computed style keeps a color as *what was written* (css_color.h), and computes `color-mix()`, relative colors and `light-dark()` into the color the standard names,
 * in the space the standard names, **without gamut mapping** (css_computed.h). A painter needs the numbers: red, green, blue and alpha, as `double`s, in the space of the
 * surface it draws on. gmark_css_color_to_rgba() gives them for any form of color:
 *
 * - `lab()`, `lch()`, `oklab()`, `oklch()`, `hsl()`, `hwb()`, `rgb()`, hex and named colors, and `color()` in every predefined space (`srgb`, `srgb-linear`, `display-p3`,
 *   `display-p3-linear`, `a98-rgb`, `prophoto-rgb`, `rec2020`, `xyz-d50`, `xyz-d65`);
 * - `color-mix()` and relative colors (`rgb(from red r g b)`), `alpha()` and `contrast-color()`, with `light-dark()` taking the side of GMARK_CSS_Color_Paint_Options::scheme;
 * - `currentcolor`, through GMARK_CSS_Color_Paint_Options::current_color (the caller's replacement: the element's used color, gmark_css_computed_used_color()), also inside a
 *   mix or a relative color;
 * - a system color, `device-cmyk()` and a `color()` in a custom space, through GMARK_CSS_Color_Paint_Options::resolve_color (the environment's callback, whose answer is sRGB),
 *   or, with GMARK_CSS_Color_Paint_Options::system_color_palette, the library's default palette of the scheme;
 * - `none` (a missing component) is zero, in the unit of the component, wherever the color is rendered or converted ("a missing component behaves as a zero value").
 *
 * The result is **unclamped**: a color outside the gamut of the destination has channels below 0 or above 1 (a Lab color in sRGB, `color(rec2020 0 1 0)` in Display P3), as
 * a conversion makes them. With a GMARK_CSS_Gamut it is instead brought into the gamut by the CSS gamut mapping algorithm (the binary search with local MINDE, the first
 * of the three algorithms the draft allows, "implementations may choose any"): a color that is in gamut is returned unchanged (relative colorimetric intent), and one that is not
 * keeps its OkLCh lightness and hue while its chroma is reduced until it falls in the gamut (or, where the clipped color is within one just noticeable difference of 0.02 in
 * OkLab, is clipped). A lightness of 1 or more is white, and 0 or less is black, in the destination.
 *
 * ## Mixing
 *
 * gmark_css_color_value_mix() mixes two colors at a fraction in an interpolation space with a hue method: both are converted to the space (a component that is missing stays
 * missing where the two spaces share it), a component missing in one color takes the other's value, the channels (but not the hue) are premultiplied by the alpha, and the hue
 * is fixed up by the method and normalized. That is `color-mix()` of two colors at `fraction` and the interpolation of a gradient between two stops (CSS Images 4's gradient
 * color interpolation is Color 4's, section 13), so a gradient's subdivision is `mix` at each fraction and `convert` of the result.
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_COLOR_CONVERT_H
#define GHOTI_IO_GMARK_CSS_CSS_COLOR_CONVERT_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/css/css_color.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_element.h>
#include <ghoti.io/markup/macros.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief A color in one space: three channels in the space's own units (sRGB, Display P3, A98, Rec. 2020 and their linear forms 0 to 1 in gamut; XYZ as numbers; `lab` L 0
 *   to 100, `oklab` L 0 to 1; `lch` and `oklch` C and a hue in degrees; `hsl` and `hwb` hue in degrees and the other two as percentages 0 to 100), an alpha 0 to 1, and which of the four
 *   are missing.
 *
 * `missing[i]` marks channel `i` (and `missing[3]` the alpha) as the keyword `none`; the number there is 0. A missing component is zero wherever the color is rendered
 * or converted, and is told apart only by gmark_css_color_value_mix() (and by a caller that serializes it).
 */
typedef struct {
  GMARK_CSS_Color_Space space; ///< The space the channels are in (never GMARK_CSS_SPACE_CUSTOM).
  double c[3];                 ///< The channels.
  double alpha;                ///< The alpha, 0 to 1.
  bool missing[4];             ///< The three channels and the alpha.
} GMARK_CSS_Color_Value;

/** @brief The gamut a conversion maps the color into (CSS Color 4, 14). */
typedef enum {
  GMARK_CSS_GAMUT_NONE = 0,     ///< No mapping: the channels may fall outside 0 to 1.
  GMARK_CSS_GAMUT_DESTINATION,  ///< The gamut of the destination space of the conversion (none, hence no mapping, for a space that has no gamut limits: XYZ, Lab, LCH, Oklab, OkLCh).
  GMARK_CSS_GAMUT_SRGB,         ///< sRGB (also the gamut of `hsl` and `hwb`).
  GMARK_CSS_GAMUT_DISPLAY_P3,   ///< Display P3.
  GMARK_CSS_GAMUT_A98_RGB,      ///< Adobe RGB (1998).
  GMARK_CSS_GAMUT_PROPHOTO_RGB, ///< ProPhoto RGB.
  GMARK_CSS_GAMUT_REC2020       ///< ITU-R BT.2020.
} GMARK_CSS_Gamut;

/** @brief What reading a computed color for painting may ask of its caller. A zeroed struct is the default (light, no replacement for `currentcolor`, no resolver). */
typedef struct {
  const GMARK_Allocator * allocator;  ///< NULL for the default.
  GMARK_CSS_Color_Scheme scheme;      ///< The scheme `light-dark()` and the default palette use: the element's (gmark_css_computed_used_color_scheme()).
  const GMARK_CSS_Color * current_color; ///< `currentcolor` is this color (the element's used color, never `currentcolor` itself: one inside it is unresolved), also inside a mix or a relative color. NULL: `currentcolor` is unresolved.
  /** A color the library cannot compute (a system color, `device-cmyk()`, `color()` in a custom space, also inside a mix): its sRGB value, red, green and blue 0 to 255, alpha 0 to 1,
   *  as GMARK_CSS_Environment::resolve_color answers. NULL, or false: such a color is unresolved, unless `system_color_palette` gives it. */
  bool (*resolve_color)(void * user, const GMARK_CSS_Color * color, GMARK_CSS_Color_Scheme scheme, double rgba[4]);
  void * user;                        ///< Passed to `resolve_color`.
  bool system_color_palette;          ///< A system color `resolve_color` did not resolve is the color of the library's default palette of `scheme` (as GMARK_CSS_Environment::system_color_palette).
} GMARK_CSS_Color_Paint_Options;

/** @brief The defaults, spelled out. */
GMARK_API GMARK_CSS_Color_Paint_Options gmark_css_color_paint_options_default(void);

/**
 * @brief The computed color in the space the standard computes it in, with its missing components marked: `color-mix()`, a relative color, `alpha()` and `contrast-color()`
 *   computed, `light-dark()` and `currentcolor` replaced, a system color resolved.
 *
 * The space is the color's own for a function (`oklch()` is OKLCH, `color(display-p3 ...)` DISPLAY_P3), sRGB for a hex color, a named color and a legacy `rgb()`, `hsl()` or `hwb()`
 * (which keep HSL and HWB), the mixing space (OKLAB by default) for `color-mix()`, the origin's for `alpha()` and the function's for a relative color, sRGB for a resolved
 * system color and for `contrast-color()`.
 *
 * @param color The color. Not NULL.
 * @param options NULL for the defaults.
 * @param out Receives the color when `*resolved`. Not NULL.
 * @param resolved Receives whether the color could be computed: false for a `currentcolor` with no `current_color`, a system color nobody resolved, a calculation in a channel that
 *   needs an element (a font-relative or container length: those a computed style has already made numbers), a custom color space with no resolver, or a color too deep to compute
 *   (`out` is then left alone). Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL argument); GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_color_value_of(const GMARK_CSS_Color * color, const GMARK_CSS_Color_Paint_Options * options, GMARK_CSS_Color_Value * out, bool * resolved);

/**
 * @brief Convert a color to a destination space as four numbers, red, green, blue and alpha (or the three channels of the space and alpha), with a missing component as zero.
 *
 * @param value The color. Not NULL; its space is not GMARK_CSS_SPACE_CUSTOM, its channels and alpha are finite.
 * @param destination The space of `out`: sRGB, Display P3, A98 RGB, Rec. 2020, XYZ-D65 and the others of GMARK_CSS_Color_Space but a custom one (a polar space gives its hue in degrees).
 * @param gamut The gamut to map into (GMARK_CSS_GAMUT_NONE: unclamped, as a conversion makes it).
 * @param out Receives the three channels and then the alpha, which is clamped to 0 to 1. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL argument, a custom or unknown space, a channel that is not finite, a gamut that is not one).
 */
GMARK_API GMARK_CSS_Status gmark_css_color_value_convert(const GMARK_CSS_Color_Value * value, GMARK_CSS_Color_Space destination, GMARK_CSS_Gamut gamut, double out[4]);

/**
 * @brief gmark_css_color_value_of() and gmark_css_color_value_convert(): the numbers a painter needs of one computed color.
 *
 * @param color The color. Not NULL.
 * @param options NULL for the defaults.
 * @param destination The space of `rgba`.
 * @param gamut The gamut to map into.
 * @param rgba Receives red, green, blue (or the space's three channels) and alpha when `*resolved`. Not NULL.
 * @param resolved Receives whether the color could be computed (see gmark_css_color_value_of()). Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_color_to_rgba(const GMARK_CSS_Color * color, const GMARK_CSS_Color_Paint_Options * options, GMARK_CSS_Color_Space destination,
    GMARK_CSS_Gamut gamut, double rgba[4], bool * resolved);

/**
 * @brief Mix two colors at a fraction (CSS Color 4, 13): the color `fraction` of the way from `a` to `b` in an interpolation space with a hue method.
 *
 * `fraction` 0 is `a` and 1 is `b` (as a gradient's position between two stops and as `color-mix(in <space>, a (1 - fraction), b fraction)`); a fraction outside 0 to 1 extrapolates.
 * The colors are converted to `space` first; a component that is missing in one color takes the other's value and is missing in the result when it is missing in both; the channels
 * other than the hue are premultiplied by the alpha unless the alpha is missing in both; the hue is fixed up by `method` (GMARK_CSS_HUE_UNSPECIFIED is `shorter`) and normalized to
 * 0 up to 360.
 *
 * @param a The color at fraction 0. Not NULL.
 * @param b The color at fraction 1. Not NULL.
 * @param fraction The share of `b`; finite.
 * @param space The interpolation space (any but a custom one). A hue method means something only in a space with a hue (`lch`, `oklch`, `hsl`, `hwb`).
 * @param method The hue method.
 * @param out Receives the mix, in `space`. Not NULL; it may be `a` or `b`.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL argument, a custom space, a fraction or a channel that is not finite).
 */
GMARK_API GMARK_CSS_Status gmark_css_color_value_mix(const GMARK_CSS_Color_Value * a, const GMARK_CSS_Color_Value * b, double fraction, GMARK_CSS_Color_Space space,
    GMARK_CSS_Hue_Method method, GMARK_CSS_Color_Value * out);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_COLOR_CONVERT_H
