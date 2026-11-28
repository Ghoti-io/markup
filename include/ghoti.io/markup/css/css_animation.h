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
 * @file css_animation.h
 * @brief The animation effects of an element: the `animation-*` longhands of its computed style, read as one list of effects.
 *
 * Normative text: CSS Animations 1 (`animation-name` is "the coordinating list base property" of the `animation-*` properties: each item of the list defines one animation effect; "If
 * multiple animations are attempting to modify the same property, then the animation closest to the end of the list of names wins"), CSS Animations 2 (`animation-delay-start`,
 * `animation-delay-end`, `animation-composition`), and Web Animations 1 (the timing model that gives each field its meaning), as pinned in tools/css/DRAFTS_SHA256.
 *
 * The other longhands are lists that **coordinate** with the names (CSS Values 4, "Linked Properties"): a list shorter than the list of names is repeated to its length, a longer one is
 * truncated. An effect whose name is `none` is not an effect (it keeps its place in the list, so that the lists keep coordinating, and is not in the result).
 *
 * The list is made from the computed values of a style, so it is a pure function of the style. It does not sample anything: the timing model and the keyframes are the sampler's
 * (css_style.h, GMARK_CSS_Style_Options::animation).
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_ANIMATION_H
#define GHOTI_IO_GMARK_CSS_CSS_ANIMATION_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/animation/timeline.h>
#include <ghoti.io/markup/css/css_computed.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_function.h>
#include <ghoti.io/markup/macros.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief `animation-direction` (the playback direction of Web Animations 1). */
typedef enum {
  GMARK_CSS_ANIM_DIRECTION_NORMAL = 0,
  GMARK_CSS_ANIM_DIRECTION_REVERSE,
  GMARK_CSS_ANIM_DIRECTION_ALTERNATE,
  GMARK_CSS_ANIM_DIRECTION_ALTERNATE_REVERSE
} GMARK_CSS_Anim_Direction;

/** @brief `animation-fill-mode` (the fill mode of Web Animations 1). */
typedef enum {
  GMARK_CSS_ANIM_FILL_NONE = 0,
  GMARK_CSS_ANIM_FILL_FORWARDS,
  GMARK_CSS_ANIM_FILL_BACKWARDS,
  GMARK_CSS_ANIM_FILL_BOTH
} GMARK_CSS_Anim_Fill;

/** @brief `animation-composition` (the composite operation of Web Animations 1). */
typedef enum {
  GMARK_CSS_ANIM_COMPOSITE_REPLACE = 0,
  GMARK_CSS_ANIM_COMPOSITE_ADD,
  GMARK_CSS_ANIM_COMPOSITE_ACCUMULATE
} GMARK_CSS_Anim_Composite;

/**
 * @struct GMARK_CSS_Anim_Effect
 * @brief One animation of an element: the values of its place in each `animation-*` list. Strings and the easing belong to the list.
 */
/** @brief The kind of `animation-timeline` an effect has (Scroll-driven Animations 1, Web Animations 2). */
typedef enum {
  GMARK_CSS_ANIM_TIMELINE_AUTO = 0,   ///< `auto`: the document timeline.
  GMARK_CSS_ANIM_TIMELINE_NONE,       ///< `none`: no timeline: the animation has no current time and applies nothing.
  GMARK_CSS_ANIM_TIMELINE_NAMED,      ///< A `<dashed-ident>`: the timeline of that name (`scroll-timeline-name`, `view-timeline-name`), looked up by the host.
  GMARK_CSS_ANIM_TIMELINE_SCROLL,     ///< `scroll( <scroller> || <axis> )`: an anonymous scroll progress timeline.
  GMARK_CSS_ANIM_TIMELINE_VIEW        ///< `view( <axis> || <'view-timeline-inset'> )`: an anonymous view progress timeline of the effect's own element.
} GMARK_CSS_Anim_Timeline_Kind;

/** @brief `<scroller>` of `scroll()`. */
typedef enum {
  GMARK_CSS_ANIM_SCROLLER_NEAREST = 0,
  GMARK_CSS_ANIM_SCROLLER_ROOT,
  GMARK_CSS_ANIM_SCROLLER_SELF
} GMARK_CSS_Anim_Scroller;

/** @brief `<axis>` of `scroll()`, `view()`, `scroll-timeline-axis` and `view-timeline-axis`. */
typedef enum {
  GMARK_CSS_ANIM_AXIS_BLOCK = 0,
  GMARK_CSS_ANIM_AXIS_INLINE,
  GMARK_CSS_ANIM_AXIS_X,
  GMARK_CSS_ANIM_AXIS_Y
} GMARK_CSS_Anim_Axis;

/** @brief One inset of `view()` or `view-timeline-inset`: `auto` (the `scroll-padding` of the container, the host's), or a `<length-percentage>`: `percent` of the scrollport and `px` further. */
typedef struct {
  bool is_auto;
  double percent;
  double px;
} GMARK_CSS_Anim_Inset;

/** @brief `<timeline-range-name>` of `animation-range-start` and `-end`; `NONE` is no name: the whole timeline. */
typedef enum {
  GMARK_CSS_ANIM_RANGE_NONE = 0,
  GMARK_CSS_ANIM_RANGE_COVER,
  GMARK_CSS_ANIM_RANGE_CONTAIN,
  GMARK_CSS_ANIM_RANGE_ENTRY,
  GMARK_CSS_ANIM_RANGE_EXIT,
  GMARK_CSS_ANIM_RANGE_ENTRY_CROSSING,
  GMARK_CSS_ANIM_RANGE_EXIT_CROSSING
} GMARK_CSS_Anim_Range_Name;

/** @brief A value of `animation-range-start` or `animation-range-end`: `normal`, or a position: `percent` of the named range (of the whole timeline for no name) and `px` further. An omitted `<length-percentage>` is 0% for a start and 100% for an end. */
typedef struct {
  bool normal;
  GMARK_CSS_Anim_Range_Name name;
  double percent;
  double px;
} GMARK_CSS_Anim_Range;

typedef struct {
  size_t index;                       ///< Its place in the `animation-name` list (an effect with the name `none` is not here, so the indexes may skip).
  GMARK_CSS_String name;              ///< The name of the `@keyframes` rule (an identifier or a string, decoded).
  bool name_is_string;
  bool duration_auto;                 ///< `animation-duration: auto`. For the document timeline "auto" is 0s; `duration_ms` is 0.
  double duration_ms;                 ///< The iteration duration in milliseconds (0 for `auto`).
  const GMARK_CSS_Easing * easing;    ///< `animation-timing-function` of the effect (never NULL for an effect of a list).
  double delay_start_ms;              ///< `animation-delay-start` in milliseconds (the start delay).
  double delay_end_ms;                ///< `animation-delay-end` in milliseconds (the end delay).
  bool infinite;                      ///< `animation-iteration-count: infinite`.
  double iteration_count;             ///< The count when it is not `infinite` (0 or more); 0 when infinite.
  GMARK_CSS_Anim_Direction direction;
  GMARK_CSS_Anim_Fill fill;
  GMARK_CSS_Anim_Composite composite;
  bool paused;                        ///< `animation-play-state: paused`.
  bool timeline_auto;                 ///< `animation-timeline: auto`, the document timeline. Any other timeline (a scroll or view timeline, a name, `none`) is not sampled by gmark_css_anim_timing(): its timing is in the unit of its timeline (the tracker's).
  GMARK_CSS_Anim_Timeline_Kind timeline_kind; ///< `animation-timeline` of the effect's place in the list.
  GMARK_CSS_String timeline_name;     ///< The `<dashed-ident>` of a NAMED timeline (owned by the list), else empty.
  GMARK_CSS_Anim_Scroller scroller;   ///< `<scroller>` of a SCROLL timeline.
  GMARK_CSS_Anim_Axis axis;           ///< `<axis>` of a SCROLL or VIEW timeline.
  GMARK_CSS_Anim_Inset inset_start;   ///< The start inset of a VIEW timeline.
  GMARK_CSS_Anim_Inset inset_end;     ///< Its end inset (the start inset when one was written).
  GMARK_CSS_Anim_Range range_start;   ///< `animation-range-start` of the effect's place in the list.
  GMARK_CSS_Anim_Range range_end;     ///< `animation-range-end`.
} GMARK_CSS_Anim_Effect;

/**
 * @struct GMARK_CSS_Anim_Progress
 * @brief The progress of one effect on a progress-based timeline, as the sampler of a style is told it (GMARK_CSS_Style_Animation::progress).
 *
 * Every number is in the percent of the timeline (animation/timeline.h): `range_length` is the length of the effect's attachment range (`animation-range`), `time` the current time of its animation (the
 * timeline's current time less the start of the range for an animation that runs; the time it holds for one that is paused or was seeked).
 */
typedef struct {
  bool known;                  ///< Out: the animation has a current time here (the timeline is active). False: the effect is not sampled, and the properties its `@keyframes` set are the underlying value.
  double range_length;         ///< Out: the length of the attachment range, in percent of the timeline.
  double time;                 ///< Out: the current time of the animation, in percent.
  bool has_timeline;           ///< Out: `timeline` is the timeline the animation is on (a scroll or view timeline with its geometry).
  GMARK_Anim_Timeline timeline;   ///< Out: the measured timeline. Where the effect's keyframes are attached to named ranges, these are the ranges the keyframes are placed in.
} GMARK_CSS_Anim_Progress;

/** @brief The effects of one element (the struct is private). */
typedef struct GMARK_CSS_Anim_List GMARK_CSS_Anim_List;

/**
 * @brief Read the animation effects from the computed values of a style.
 *
 * @param style The style. Not NULL.
 * @param allocator NULL for the style's.
 * @param out Receives the list (possibly with no effects); release it with gmark_css_anim_list_free(). Written only on success. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM; GMARK_CSS_E_UNSUPPORTED (the registry of the style has no `animation-name`, or a value is not the shape the grammar gives).
 */
GMARK_API GMARK_CSS_Status gmark_css_anim_list_from_style(const GMARK_CSS_Computed_Style * style, const GMARK_Allocator * allocator, GMARK_CSS_Anim_List ** out);

/** @brief How many effects. NULL is 0. */
GMARK_API size_t gmark_css_anim_list_count(const GMARK_CSS_Anim_List * list);

/** @brief Effect `index` in list order (the last has the highest composite order). @return false past the end. */
GMARK_API bool gmark_css_anim_list_at(const GMARK_CSS_Anim_List * list, size_t index, GMARK_CSS_Anim_Effect * out);

/** @brief Release a list and what it holds; NULL is ignored. */
GMARK_API void gmark_css_anim_list_free(GMARK_CSS_Anim_List * list);

/* ---- the timing model ----------------------------------------------------------------------------------------------------------------------------- */

/** @brief The phase of an effect at a time (Web Animations 1, "Animation effect phases and states"). */
typedef enum {
  GMARK_CSS_ANIM_PHASE_BEFORE = 1,
  GMARK_CSS_ANIM_PHASE_ACTIVE,
  GMARK_CSS_ANIM_PHASE_AFTER
} GMARK_CSS_Anim_Phase;

/**
 * @struct GMARK_CSS_Anim_Timing
 * @brief What the timing model says of an effect at a local time.
 */
typedef struct {
  GMARK_CSS_Anim_Phase phase;
  bool in_effect;               ///< The active time is resolved: the effect applies a result (in its active phase, or outside it with a fill mode that reaches).
  double active_time_ms;        ///< "Calculating the active time". 0 when not `in_effect`.
  double overall_progress;      ///< "Calculating the overall progress". Meaningless when not `in_effect` or `overall_infinite`.
  bool overall_infinite;        ///< The overall progress is infinity (an `infinite` count whose duration is zero, after its start).
  double simple_progress;       ///< "Calculating the simple iteration progress", 0 to 1.
  double iteration_index;       ///< "Calculating the current iteration index". Meaningless when `iteration_infinite`.
  bool iteration_infinite;      ///< The index is infinity (the after phase of an `infinite` count).
  bool forwards;                ///< The current direction is forwards.
  double progress;              ///< The directed progress, 0 to 1: what the keyframes are indexed by (the animation timing function is applied between keyframes, not here).
  bool before_flag;             ///< The before flag of the easing functions (Web Animations 1, "Calculating the transformed progress").
} GMARK_CSS_Anim_Timing;

/**
 * @brief The timing model of Web Animations 1 for the effect of a CSS animation (a playback rate of 1, an iteration start of 0) at the local time of its animation.
 *
 * @param effect The effect. Not NULL.
 * @param local_time_ms The animation's current time, which is the effect's local time, in milliseconds.
 * @param out Receives the result. Not NULL.
 */
GMARK_API void gmark_css_anim_timing(const GMARK_CSS_Anim_Effect * effect, double local_time_ms, GMARK_CSS_Anim_Timing * out);

/**
 * @brief The output progress value of an easing function (CSS Easing Functions 1 and 2).
 *
 * @param easing The easing function. Not NULL.
 * @param input The input progress value (it may be outside 0 to 1: a cubic Bezier extends along its tangent, `linear()` along its end segments).
 * @param before_flag The before flag (it matters for the step functions and for `linear()`).
 * @return The output progress value.
 */
GMARK_API double gmark_css_easing_output(const GMARK_CSS_Easing * easing, double input, bool before_flag);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_ANIMATION_H
