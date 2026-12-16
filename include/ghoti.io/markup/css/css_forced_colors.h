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
 * @file css_forced_colors.h
 * @brief Forced colors mode (CSS Color Adjust 1, "Forced Colors Mode"): what it changes in a computed style, and what a painter must do for the part that is a used value.
 *
 * Reference: CSS Color Adjust Module Level 1, Editor's Draft (pinned in tools/css/DRAFTS_COMMIT): "Forced Colors Mode", "Properties Affected by Forced Colors Mode" and "Opting Out of a
 * Forced Color Palette: the forced-color-adjust property"; CSS Color 4, "System Colors" (the system color pairings).
 *
 * ## What the library computes
 *
 * The environment says whether the user agent is in forced colors mode, and with whose palette (GMARK_CSS_Environment::forced_colors). On an element whose computed
 * `forced-color-adjust` is `auto`, the draft's "Additionally" list is **computed**:
 *
 * - `box-shadow` and `text-shadow` compute to `none`;
 * - `background-image` computes to `none`, "unless the original value contains a url() function" (then the whole value stays);
 * - `color-scheme` computes to `light dark` (so the scheme the element uses is the user's preference, which a theme of the environment sets: gmark_css_computed_used_color_scheme());
 * - `scrollbar-color` and `accent-color` compute to `auto`;
 * - `font-variant-emoji` computes to `text` where it computed to `normal` or `unicode` ("UAs should").
 *
 * `forced-color-adjust: none` leaves the element alone. `preserve-parent-color` does the same, except that `color`, where it inherits ("there is no cascaded value or the cascaded value is
 * currentColor, inherit, or another keyword that inherits"), computes to the used color of the parent's `color`: the forced one where the parent is adjusted, else its own. The user agent
 * style sheet of the HTML opt-in (css_html_ua.h) has the draft's rules for SVG (`svg|svg` is `preserve-parent-color`, `svg|foreignObject` `auto`).
 *
 * With GMARK_CSS_FORCED_COLORS_LIGHT or _DARK the system colors take the draft's emulation palette (the one a user agent acts as if the user had enabled the mode with) in place of the
 * callback and of the default palette, and the scheme preference is light or dark.
 *
 * ## What the library does not compute: the used value
 *
 * "If its computed value is a color other than a system color, its used value is instead forced to a system color." **The computed values of the color properties are not changed** (the
 * draft's own example: a `color-mix()` of two system colors computes as it would, and is observable by `computedStyleMap()`); only the used value is. That is a step of painting, so layout
 * and paint must do the following for every color the element's properties hold, and the accessors below give the answer:
 *
 * - Ask gmark_css_computed_forced_colors(): when it is false the used value of each color property is its computed value.
 * - When it is true, the used value of `color`, `background-color`, `border-*-color`, `outline-color`, `caret-color`, `column-rule-color`, `row-rule-color`, `text-decoration-color`,
 *   `text-emphasis-color`, `fill`, `stroke`, `stop-color`, `flood-color`, `lighting-color` and `-webkit-tap-highlight-color` is gmark_css_computed_forced_color()'s `rgba` unless the
 *   computed value is a system color (which the library tells where the environment has not turned it into an `rgb()`: it then forces the color it has; pass the style of the user agent's
 *   own declarations so that the forced color is the one an empty author style sheet gives). `background-color` keeps the alpha of the computed value, so a transparent background stays
 *   transparent. gmark_css_computed_used_color() is already the forced used `color`, so `currentcolor` in any property reads it.
 * - `scrollbar-color` and `accent-color` computed to `auto`, and their defaults are the user agent's (the system colors); the form controls and scrollbars are painted with the used color scheme.
 * - The draft allows ("may") a backplate under text, "similar to the way backgrounds are painted on the ::selection pseudo-element"; gmark_css_computed_forced_backplate() gives its color.
 * - The root's `forced-color-adjust` propagates to the viewport (where it affects the canvas background); it is not taken from `body`. The canvas background of an adjusted root is the forced
 *   `Canvas`.
 *
 * Browsers differ from the draft here: Chromium and Firefox both report the forced color from getComputedStyle() rather than leaving the computed value, and neither forces `fill`, `stroke`,
 * `stop-color`, `flood-color` or `lighting-color`. This library follows the draft, which is the standard; a caller that wants a browser's getComputedStyle() reads the forced color for itself.
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_FORCED_COLORS_H
#define GHOTI_IO_GMARK_CSS_CSS_FORCED_COLORS_H

#include <ghoti.io/markup/css/css_computed.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_element.h>
#include <ghoti.io/markup/css/css_registry.h>
#include <ghoti.io/markup/macros.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief The forced used value of a color property. */
typedef struct {
  bool forced;                 ///< False: the used value is the computed value (not in forced colors mode, `forced-color-adjust` is not `auto`, the property is not one it affects, or the computed value is a system color).
  double rgba[4];              ///< When `forced`: the straight sRGB color, red, green, blue and alpha, each 0 to 1.
  const char * system_color;   ///< When `forced`: the name of the system color it is (static, as in CSS Color 4), or NULL where it is the user agent's own color for the property that is not a system color of the palette.
} GMARK_CSS_Forced_Color;

/**
 * @brief Whether forced colors mode adjusts the element the style belongs to: the environment is in the mode and the computed `forced-color-adjust` is `auto`.
 *
 * @param style The style, NULL: false.
 * @return Whether the colors of the element are forced (and its "Additionally" properties were computed as the draft says).
 */
GMARK_API bool gmark_css_computed_forced_colors(const GMARK_CSS_Computed_Style * style);

/**
 * @brief The forced used value of a color property of the element (Color Adjust 1, "Properties Affected by Forced Colors Mode").
 *
 * - `color`: the user agent's `color` (`ua_style`'s computed `color`, as the system colors have it), else `CanvasText`.
 * - `background-color`: "the color opposite the color property's system color value in the system color pairings, using CanvasText as the opposite of Canvas", with the alpha of the original
 *   computed `background-color` ("so that transparent backgrounds remain transparent"); where the forced `color` is not one of the palette's, `Canvas`.
 * - Every other color property of the list in the file's description: "which should match the color that would result from an empty author style sheet": `ua_style`'s computed value of the
 *   property (`currentcolor` being the forced `color`), or the forced `color` without a `ua_style`.
 * - `scrollbar-color` and `accent-color` compute to `auto` where adjusted: not forced.
 *
 * @param style The element's style.
 * The palette is the environment's the style was computed in: a theme's, else `resolve_color`, else the default palette.
 *
 * @param ua_style NULL, or a style computed from the user agent's declarations of the element alone (an empty author style sheet), in the same environment: its `color`, and its colors of the
 *   other properties, are those of the user agent for the element (links, buttons, form controls).
 * @param property The property, as the registry of the style names it.
 * @param out Receives the answer. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL argument, a property that is not the registry's); GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_computed_forced_color(const GMARK_CSS_Computed_Style * style, const GMARK_CSS_Computed_Style * ua_style,
    GMARK_CSS_Property_Id property, GMARK_CSS_Forced_Color * out);

/**
 * @brief The color of the backplate the user agent may paint under the text of an adjusted element: the opposite, in the system color pairings, of its forced `color`.
 *
 * The draft makes a backplate optional ("It may also enforce a backplate underneath text"). A painter that draws one draws it where the element's text is, in this color, opaque, and with
 * the text in the forced `color`; `forced` is false where nothing is adjusted.
 *
 * @param style The element's style.
 * @param ua_style As for gmark_css_computed_forced_color().
 * @param out Receives the answer. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_computed_forced_backplate(const GMARK_CSS_Computed_Style * style, const GMARK_CSS_Computed_Style * ua_style,
    GMARK_CSS_Forced_Color * out);

/**
 * @brief The system color of the palette a system color is paired with (Color 4, "system color pairings"): the background of a foreground and the foreground of a background.
 *
 * `Canvas` and `CanvasText` are each other's; `LinkText`, `VisitedText`, `ActiveText`, `GrayText` and `ButtonBorder` have `Canvas`; `ButtonText` and `ButtonFace`, `FieldText` and `Field`, `MarkText` and
 * `Mark`, `HighlightText` and `Highlight`, `SelectedItemText` and `SelectedItem`, `AccentColorText` and `AccentColor` are each other's.
 *
 * @param name A system color, in any case (not NUL-terminated: `length` bytes).
 * @param length Its length.
 * @return The paired color's name (static), or NULL for a name that is no system color of the pairings (a deprecated system color is its modern color's: pass that).
 */
GMARK_API const char * gmark_css_forced_system_color_pair(const char * name, size_t length);

/**
 * @brief The sRGB value of a system color in the environment: the theme's palette in forced colors mode with a theme, else `resolve_color`, else the default palette (css_color_system_default).
 *
 * @param env The environment. @param scheme The scheme of the element (for the callback and the default palette; a theme's palette has one scheme).
 * @param name A system color, in any case. @param length Its length. @param rgba Receives red, green, blue and alpha, each 0 to 1.
 * @return Whether the environment has a value for the name.
 */
GMARK_API bool gmark_css_forced_system_color(const GMARK_CSS_Environment * env, GMARK_CSS_Color_Scheme scheme, const char * name, size_t length, double rgba[4]);

/**
 * @brief The sRGB value of a system color in the environment a style was computed in, under the element's used color scheme: what a painter draws for a system color of its own
 *   (a selection's `Highlight`, a scrollbar's `Canvas`), which no property of the style holds. As gmark_css_forced_system_color().
 *
 * @param style The element's style. @param name A system color, in any case. @param length Its length. @param rgba Receives red, green, blue and alpha, each 0 to 1.
 * @return Whether the environment has a value for the name; false for a NULL argument.
 */
GMARK_API bool gmark_css_computed_system_color(const GMARK_CSS_Computed_Style * style, const char * name, size_t length, double rgba[4]);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_FORCED_COLORS_H
