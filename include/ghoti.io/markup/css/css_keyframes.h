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
 * @file css_keyframes.h
 * @brief `@keyframes`, typed: the name, the blocks as written, and the normalized list.
 *
 * Normative text: CSS Animations 1 (3 Keyframes: "the keyframes are sorted by offset; ... If multiple keyframes share an offset, ... they are cascaded in the order they appear";
 * "!important ... ignored"; the animation properties are ignored), as served 2026-10-29.
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_KEYFRAMES_H
#define GHOTI_IO_GMARK_CSS_CSS_KEYFRAMES_H

#include <ghoti.io/markup/css/css_atrule.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/macros.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief One property of a keyframe. The strings and the value set belong to the rule, which must outlive the keyframes. */
typedef struct {
  GMARK_CSS_Property_Id property;
  GMARK_CSS_String name;
  GMARK_CSS_String text;                 ///< The value as canonical text, with every digit of its numbers (`cssText` shows six): it is what the keyframe is computed from.
  const GMARK_CSS_Value_Set * set;       ///< The typed value (NULL for a custom property).
  GMARK_CSS_Property_Id shorthand;       ///< Nonzero for a longhand pending on a shorthand (a keyframe edited through the object model): `text` and `set` are the shorthand's value.
  /** The assumed font metrics behind `text` (GMARK_CSS_Assumed_Metric, css_computed.h): nonzero only for a value that is itself a computed value made from one (a keyframe of a script effect copied
   *  from the computed keyframes of a CSS animation or transition), which the value sampled from it then carries. 0 for text as written. */
  uint32_t assumed;
} GMARK_CSS_Keyframe_Property;

/**
 * @brief One keyframe of the normalized list: an offset (0 to 1) and its properties, the later of a property winning.
 *
 * In `blocks` (not in the normalized list) a keyframe may instead be attached to a point of a named timeline range (Scroll-driven Animations 1, "Named Timeline Range Keyframe Selectors":
 * `entry 20%`, `cover 100%`): `has_range` is set and `offset` is not meaningful; the offset it has depends on the timeline the animation is on, so the sampler places it.
 */
typedef struct {
  double offset;
  const GMARK_CSS_Keyframe_Property * properties;
  size_t property_count;
  bool has_range;                        ///< The selector is `<timeline-range-name> <percentage>`.
  int range_name;                        ///< Its range: a GMARK_CSS_Anim_Range_Name other than `NONE` (css_animation.h).
  double range_percent;                  ///< The percentage after the name, 0 to 100.
} GMARK_CSS_Keyframe;

/** @brief What a `@keyframes` rule wrote. */
typedef struct GMARK_CSS_Keyframes {
  GMARK_CSS_String name;                 ///< The name (an identifier or a string, decoded).
  bool name_is_string;
  size_t block_count;                    ///< The blocks as written (a block with several selectors counts once).
  const GMARK_CSS_Keyframe * frames;     ///< The normalized list, offsets ascending, one per offset.
  size_t frame_count;
  /** The blocks one by one, in the order they are written, a block with several selectors once for each selector with an offset (CSS Animations 2, "Processing Keyframes": the keyframe blocks
   *  are grouped by offset, `animation-timing-function` and `animation-composition`, and the group's place is that of its earliest block). The declarations of a block are in `properties` with
   *  its `animation-timing-function` and `animation-composition`, if it has them. Nothing is merged: that is the caller's, which knows the element's defaults for the two. */
  const GMARK_CSS_Keyframe * blocks;
  size_t entry_count;   ///< The entries of `blocks`, those attached to a named timeline range included (they are not in `frames`).
  const GMARK_CSS_Atrule * rule;
  void * priv_;
} GMARK_CSS_Keyframes;

/** @struct GMARK_CSS_Keyframe_Selector @brief One `<keyframe-selector>` read from text: a point of the animation, or a point of a named timeline range. */
typedef struct {
  bool has_range;                        ///< `<timeline-range-name> <percentage>`: `range_name` and `range_percent`, and no offset.
  double offset;                         ///< Without `has_range`: 0 to 1 (`from` is 0, `to` is 1, `50%` is 0.5).
  int range_name;                        ///< With `has_range`: a GMARK_CSS_Anim_Range_Name other than `NONE` (css_animation.h).
  double range_percent;                  ///< With `has_range`: the percentage after the name, 0 to 100.
} GMARK_CSS_Keyframe_Selector;

/**
 * @brief Read one `<keyframe-selector>` (CSS Animations 2, Scroll-driven Animations 1): `from`, `to`, `<percentage [0,100]>` or `<timeline-range-name> <percentage>`, where a percentage may be a math function
 * that is one (`calc(10% + 5%)`: Values 4 clamps its value to 0 to 100). White space around it is ignored.
 *
 * What a script's `offset` that is a string is read as ("Modification to the *Keyframe dictionaries" of Web Animations 2). A calculation that needs the element it is applied to (`sibling-index()`) is not valid here.
 *
 * @param text The selector, not terminated. @param length Its length. @param allocator NULL for the default.
 * @param valid Receives whether it is a selector; written on success. @param out Receives it when it is. Not NULL.
 * @return GMARK_CSS_OK (valid or not); GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM; a limit of the math functions.
 */
GMARK_API GMARK_CSS_Status gmark_css_keyframe_selector_parse(const char * text, size_t length, const GMARK_Allocator * allocator, bool * valid, GMARK_CSS_Keyframe_Selector * out);

/** @brief Read a `@keyframes` rule. @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM. */
GMARK_API GMARK_CSS_Status gmark_css_keyframes_from_atrule(const GMARK_CSS_Atrule * rule, GMARK_CSS_Keyframes ** out);

/** @brief Release keyframes; NULL is ignored. Keyframes found in a set belong to it. */
GMARK_API void gmark_css_keyframes_free(GMARK_CSS_Keyframes * keyframes);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_KEYFRAMES_H
