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
 * @file css_color.h
 * @brief CSS colors as typed values: the declared space and channels, with
 *   `none` kept as missing, and the serialization of the declared value.
 *
 * Reference: CSS Color Module Level 4, Editor's Draft (served 2026-10-22), sections
 * 4 to 9 for the syntaxes and 16 for serialization; CSS Color Module Level 5, Editor's
 * Draft of 19 August 2026 (`color-mix()`, relative color syntax, `light-dark()`,
 * `contrast-color()`, `alpha()`, `device-cmyk()`, custom color spaces) and its section 11.
 *
 * ## What this holds and what it does not
 *
 * A @ref GMARK_CSS_Color is **what was written**: the function or keyword, the
 * declared color space, the channels as numbers, percentages, angles, math functions or
 * (in a relative color) channel keywords, and the alpha. Nothing is converted
 * to another space and nothing is gamut mapped here. The computed value of a mix, a relative color, `alpha()` and `contrast-color()` is made when a style is
 * computed (css_computed.h), in this library's own conversions on the `math` library, not by the `color` library, which this library does not depend on and which has no CSS spaces.
 * The one conversion here is the one the draft's serialization of the legacy syntaxes
 * needs: `hsl()` and `hwb()` to sRGB, in IEEE double through the `math` library
 * (and rounded to 8 bits, which the draft allows: "at least sufficient to round-trip
 * eight bit values").
 *
 * ## Forms
 *
 * `named` colors, system colors, `transparent`, `currentcolor`; `#rgb #rgba #rrggbb
 * #rrggbbaa`; `rgb() rgba() hsl() hsla() hwb() lab() lch() oklab() oklch()`
 * and `color()` with every predefined space (`xyz` is `xyz-d65`) and a custom
 * space (`--name`); `color-mix()`, `light-dark()`, `contrast-color()`,
 * `alpha(from ...)` and `device-cmyk()`; relative color syntax (`from <color>`, channel keywords,
 * usable inside math); the legacy comma syntax of `rgb()` and `hsl()` and the modern one.
 * `color-layers()` is a CSS Color 6 function and is not in the served Level 5.
 *
 * ## Serialization
 *
 * As Color 4 section 16 and Color 5 section 11 write the *declared value*: a named color
 * stays its keyword; a hex color, `rgb()`, `hsl()` and `hwb()` become `rgb(r, g, b)` or
 * `rgba(r, g, b, a)` unless a channel is `none` (`color(srgb ...)`, or `hsl()`/`hwb()`
 * with `none` kept) or not yet a number (a math function that needs the environment, or
 * a channel keyword: then the function is written with its channels as specified);
 * `lab() lch() oklab() oklch()` and `color()` keep their function, with percentages
 * converted to numbers by their reference ranges, hue angles in degrees from 0 up to 360, and
 * math functions written in their simplified form; alpha of 1 is omitted.
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_COLOR_H
#define GHOTI_IO_GMARK_CSS_CSS_COLOR_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_math.h>
#include <ghoti.io/markup/css/css_serialize.h>
#include <ghoti.io/markup/css/css_value.h>
#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/tree/tree_escape.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief What a color is. */
typedef enum {
  GMARK_CSS_COLOR_KEYWORD = 0, ///< `red`, `transparent`, `currentcolor`, a system color.
  GMARK_CSS_COLOR_HEX,         ///< `#rgb` and its three kin.
  GMARK_CSS_COLOR_FUNCTION,    ///< `rgb()`, `hsl()`, `hwb()`, `lab()`, `lch()`, `oklab()`, `oklch()`, `color()`.
  GMARK_CSS_COLOR_MIX,         ///< `color-mix()`: `items`, `percents` and the method.
  GMARK_CSS_COLOR_LIGHT_DARK,  ///< `light-dark()`: `items`, two.
  GMARK_CSS_COLOR_CONTRAST,    ///< `contrast-color()`: `origin`.
  GMARK_CSS_COLOR_ALPHA,       ///< `alpha(from <color> / <alpha>)`: `origin` and `alpha`.
  GMARK_CSS_COLOR_DEVICE_CMYK  ///< `device-cmyk()`: four components.
} GMARK_CSS_Color_Kind;

/** @brief What a keyword color is. */
typedef enum {
  GMARK_CSS_COLOR_KW_NONE = 0,    ///< Not a keyword color.
  GMARK_CSS_COLOR_KW_NAMED,       ///< A named color (`red`): `components` hold its sRGB value.
  GMARK_CSS_COLOR_KW_TRANSPARENT, ///< `transparent`.
  GMARK_CSS_COLOR_KW_CURRENTCOLOR, ///< `currentcolor`.
  GMARK_CSS_COLOR_KW_SYSTEM,      ///< A system color (`Canvas`).
  GMARK_CSS_COLOR_KW_DEPRECATED   ///< A deprecated system color (`ThreeDFace`).
} GMARK_CSS_Color_Keyword;

/** @brief The function a function-form color was written with. */
typedef enum {
  GMARK_CSS_COLOR_FN_NONE = 0,
  GMARK_CSS_COLOR_FN_RGB, ///< `rgb()` and `rgba()`
  GMARK_CSS_COLOR_FN_HSL, ///< `hsl()` and `hsla()`
  GMARK_CSS_COLOR_FN_HWB,
  GMARK_CSS_COLOR_FN_LAB,
  GMARK_CSS_COLOR_FN_LCH,
  GMARK_CSS_COLOR_FN_OKLAB,
  GMARK_CSS_COLOR_FN_OKLCH,
  GMARK_CSS_COLOR_FN_COLOR ///< `color()`
} GMARK_CSS_Color_Function;

/** @brief A color space (`xyz` is XYZ_D65). */
typedef enum {
  GMARK_CSS_SPACE_SRGB = 0,
  GMARK_CSS_SPACE_SRGB_LINEAR,
  GMARK_CSS_SPACE_DISPLAY_P3,
  GMARK_CSS_SPACE_DISPLAY_P3_LINEAR,
  GMARK_CSS_SPACE_A98_RGB,
  GMARK_CSS_SPACE_PROPHOTO_RGB,
  GMARK_CSS_SPACE_REC2020,
  GMARK_CSS_SPACE_XYZ_D50,
  GMARK_CSS_SPACE_XYZ_D65,
  GMARK_CSS_SPACE_LAB,
  GMARK_CSS_SPACE_LCH,
  GMARK_CSS_SPACE_OKLAB,
  GMARK_CSS_SPACE_OKLCH,
  GMARK_CSS_SPACE_HSL,
  GMARK_CSS_SPACE_HWB,
  GMARK_CSS_SPACE_REC2100_PQ,     ///< CSS Color HDR 1: BT.2020 primaries, the PQ curve; 1.0 linear is HDR reference white (203 cd/m^2).
  GMARK_CSS_SPACE_REC2100_HLG,    ///< The same primaries, the HLG curve; reference white is the signal 0.75.
  GMARK_CSS_SPACE_REC2100_LINEAR, ///< The same primaries, linear light relative to reference white.
  GMARK_CSS_SPACE_CUSTOM ///< A `--name` space: the name is in `GMARK_CSS_Color::name`.
} GMARK_CSS_Color_Space;

/** @brief What a channel is. */
typedef enum {
  GMARK_CSS_COMP_NUMBER = 0, ///< A number.
  GMARK_CSS_COMP_PERCENT,    ///< A percentage (`value` percent).
  GMARK_CSS_COMP_ANGLE,      ///< A hue given as an angle: `value` in degrees.
  GMARK_CSS_COMP_NONE,       ///< `none`: a missing component.
  GMARK_CSS_COMP_MATH,       ///< A math function (`math`), kept as written (simplified).
  GMARK_CSS_COMP_SYMBOL      ///< A channel keyword of a relative color (`text`: `r`, `alpha` ...).
} GMARK_CSS_Color_Comp_Kind;

/** @brief A channel of a color. */
typedef struct {
  GMARK_CSS_Color_Comp_Kind kind;  ///< What it is.
  double value;                    ///< NUMBER, PERCENT, ANGLE.
  const GMARK_CSS_Math * math;     ///< MATH.
  GMARK_CSS_String text;           ///< SYMBOL.
} GMARK_CSS_Color_Component;

/** @brief The hue interpolation method of a `color-mix()`. */
typedef enum {
  GMARK_CSS_HUE_UNSPECIFIED = 0,
  GMARK_CSS_HUE_SHORTER,
  GMARK_CSS_HUE_LONGER,
  GMARK_CSS_HUE_INCREASING,
  GMARK_CSS_HUE_DECREASING
} GMARK_CSS_Hue_Method;

/**
 * @struct GMARK_CSS_Color
 * @brief A color as written (immutable; owned by the value set or the call that made it).
 */
struct GMARK_CSS_Color {
  GMARK_CSS_Color_Kind kind;              ///< What it is.
  GMARK_CSS_Color_Keyword keyword;        ///< KEYWORD.
  GMARK_CSS_Color_Function function;      ///< FUNCTION.
  GMARK_CSS_Color_Space space;            ///< The declared space (the space of a FUNCTION, a HEX or a named color is sRGB).
  bool legacy;                            ///< Written with the comma syntax of `rgb()` or `hsl()`.
  bool alpha_written;                     ///< An alpha was written (`alpha` is then it; otherwise 1).
  bool has_missing;                       ///< Some channel or the alpha is `none`.
  bool has_unresolved;                    ///< Some channel needs an environment: a channel keyword or a math function that is not yet a number.
  GMARK_CSS_String name;                  ///< KEYWORD: the keyword in lower case; a custom space: its name.
  GMARK_CSS_Color_Component * components; ///< The channels (3, 4 for `device-cmyk()`, any number for a custom space); sRGB
                                          ///< values in 0 to 255 for a named color and a hex color.
  size_t component_count;                 ///< Their number.
  GMARK_CSS_Color_Component alpha;        ///< The alpha.
  const GMARK_CSS_Color * origin;         ///< `from <color>` of a relative color; the argument of `contrast-color()`.
  const GMARK_CSS_Color * const * items;  ///< `color-mix()` and `light-dark()`: the colors.
  size_t item_count;                      ///< Their number.
  GMARK_CSS_Color_Component * percents;   ///< `color-mix()`: one for each item; NONE when omitted.
  bool mix_has_space;                     ///< `color-mix()` wrote `in <space>`.
  GMARK_CSS_Color_Space mix_space;        ///< The space it mixes in (OKLAB when not written).
  GMARK_CSS_String mix_custom;            ///< A custom mixing space's name.
  GMARK_CSS_Hue_Method hue_method;        ///< The hue method written, if any.
  GMARK_CSS_Span span;                    ///< The component value it was read from.
  void * owner_;                          ///< Private.
};

/** @brief The allocator and limits of reading a color. A zeroed struct is the default. */
typedef struct {
  const GMARK_Allocator * allocator; ///< NULL for the default.
  size_t max_nesting;                ///< Deepest nesting of colors in colors. Default 32; at most 4096. One more is GMARK_CSS_E_LIMIT_COLOR_NESTING.
  size_t max_math_depth;             ///< For the math functions in channels (see GMARK_CSS_Math_Options). 0: the default.
  size_t max_math_nodes;             ///< 0: the default.
} GMARK_CSS_Color_Options;

/** @brief What reading a color reports. */
typedef struct {
  GMARK_CSS_Status status; ///< What the call returned.
  const char * message;    ///< A static description.
  GMARK_CSS_Span where;    ///< A limit: the component value where it was reached.
  size_t nodes;            ///< Colors made.
  size_t work;             ///< Units of work done.
} GMARK_CSS_Color_Result;

/** @brief The defaults, spelled out. */
GMARK_API GMARK_CSS_Color_Options gmark_css_color_options_default(void);

/**
 * @brief Read a color from one component value.
 *
 * A color is always one component value: an identifier, a hash, or a function.
 *
 * @param value The component value. Not NULL.
 * @param options NULL for the defaults.
 * @param valid Receives whether it is a `<color>`. Written on success. Not NULL.
 * @param out Receives the color when valid; written only on success. Not NULL.
 * @param result NULL, or filled.
 * @return GMARK_CSS_OK (valid or not); GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM;
 *   GMARK_CSS_E_LIMIT_COLOR_NESTING; GMARK_CSS_E_LIMIT_DEPTH; GMARK_CSS_E_LIMIT_MATH_NODES.
 */
GMARK_API GMARK_CSS_Status gmark_css_color_parse(const GMARK_CSS_Component_Value * value,
    const GMARK_CSS_Color_Options * options, bool * valid, GMARK_CSS_Color ** out, GMARK_CSS_Color_Result * result);

/** @brief Free a color made by gmark_css_color_parse(); NULL is ignored. */
GMARK_API void gmark_css_color_free(GMARK_CSS_Color * color);

/**
 * @brief Write the declared value of a color (see the file's description).
 *
 * @param color The color. Not NULL.
 * @param options NULL for the defaults.
 * @param sink Where the text goes. Not NULL, with a `write`.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM; GMARK_CSS_E_WRITE; GMARK_CSS_E_LIMIT_OUTPUT.
 */
GMARK_API GMARK_CSS_Status gmark_css_color_serialize(const GMARK_CSS_Color * color,
    const GMARK_CSS_Serialize_Options * options, const GMARK_Tree_Sink * sink);

/** @brief gmark_css_color_serialize() to a new buffer (NUL-terminated; release with gmark_css_serialize_buffer_free()). */
GMARK_API GMARK_CSS_Status gmark_css_color_serialize_buffer(const GMARK_CSS_Color * color,
    const GMARK_CSS_Serialize_Options * options, char ** out, size_t * out_length);

/**
 * @brief The sRGB value of a color that is one: a named color, a hex color, and `rgb()`, `hsl()` and `hwb()` without
 *   `none` and without anything that needs an environment.
 *
 * @param color The color.
 * @param rgba Receives red, green, blue (0 to 255; `hsl()` and `hwb()` rounded to 8 bits) and alpha (0 to 1). Not NULL.
 * @return Whether the color is such a value; false leaves `rgba` alone.
 */
GMARK_API bool gmark_css_color_srgb(const GMARK_CSS_Color * color, double rgba[4]);

/** The most bytes (without the terminating NUL) gmark_css_color_compute_text() writes. */
#define GMARK_CSS_COLOR_COMPUTED_TEXT_MAX 640

/**
 * @brief The text a color computes to when nothing but the color itself is needed: `color-mix()`, a relative color, `alpha()`,
 *   `contrast-color()` and a function whose channels are calculations of absolute units (Color 5, 10 and 11; Color 4, 15 and 16).
 *
 * This is the used value of such a color, for a caller that resolves a value for the CSSOM (a `currentcolor` inside the color is
 * the caller's to replace by the element's color in the text first). The result is `color(srgb 0.5 0 0.5)` for a mix in sRGB,
 * `rgb(0 0 0)` for `contrast-color()`, `lch(...)` for a mix in lch.
 *
 * @param color The color. Not NULL.
 * @param dark Whether `light-dark()` takes its second argument.
 * @param options NULL for the defaults; only its allocator and its style of numbers are read. The numbers are those a page is shown (six significant
 *   digits) unless the style is GMARK_CSS_NUMBERS_EXACT, which is for a caller that reads the color from the text: every channel and the alpha then
 *   read back as the doubles that were computed (a channel of `rgb()` as 255 times it).
 * @param out Receives the text, NUL-terminated; at least GMARK_CSS_COLOR_COMPUTED_TEXT_MAX + 1 bytes. Not NULL.
 * @param length Receives the length of the text, 0 when the color cannot be computed from itself (a `currentcolor` or a system color
 *   inside it, a custom color space, a unit that needs an element); `out` is then empty. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_color_compute_text(const GMARK_CSS_Color * color, bool dark,
    const GMARK_CSS_Serialize_Options * options, char * out, size_t * length);

/** @brief The name of a color space as `color()` and `in` write it ("srgb", "display-p3", "xyz-d65" ...). Static. */
GMARK_API const char * gmark_css_color_space_name(GMARK_CSS_Color_Space space);

/** @brief The number of named colors (148, `rebeccapurple` included). */
GMARK_API size_t gmark_css_color_named_count(void);

/** @brief The name and the sRGB value (as 0xRRGGBB) of the `index`th named color, in alphabetical order; false when there is none. */
GMARK_API bool gmark_css_color_named_at(size_t index, const char ** name, uint32_t * rgb);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_COLOR_H
