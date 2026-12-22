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
 * @file effect.h
 * @brief Keyframe effects: `KeyframeEffect` of Web Animations 1 (and `iterationComposite` of Web Animations 2) as a value, the keyframes it is made of, and the processing of the `keyframes` argument.
 *
 * Normative text: Web Animations 1, "Keyframe effects" ("Keyframes", "Computing property values", "Calculating computed keyframes", "The effect value of a keyframe effect"), "Combining effects", "The
 * KeyframeEffect interface", "Creating a new KeyframeEffect object", "Property names and IDL names", "Processing a keyframes argument", "The KeyframeEffectOptions dictionary" and "The CompositeOperation
 * and CompositeOperationOrAuto enumerations"; Web Animations 2, "Effect accumulation" and "The KeyframeEffect interfaces"; as pinned in tools/css/DRAFTS_SHA256.
 *
 * **The `keyframes` argument is data.** The type of the argument ("a partially open-ended dictionary") cannot be written in C, and reading an ECMAScript object is the binding's; what the binding
 * hands over is the *result of reading it* (GMARK_Anim_Keyframes_Argument: the array form as a list of keyframe-like objects, the object form as lists of values by property name), and the procedure
 * "process a keyframes argument" is run here, in C, over that: the keyframe-like object's properties filtered to the animatable ones and sorted by the code points of their names, the lists of the
 * object form turned into keyframes (the offsets, easings and composite modes repeated or truncated as the specification says), the loose sorting and the range of the offsets checked, each value parsed
 * by the syntax of its property (an invalid one discarded), each easing parsed (a failure is a `TypeError`), and the offsets nobody gave computed ("compute missing keyframe offsets").
 *
 * **An effect is the world's.** It belongs to the world that made it (gmark_anim_world_effect_new()) and lives as long as the world: the binding keeps one object for each pointer. The element handle an effect targets is
 * the tree's own and is not owned: the caller keeps it valid while an effect targets it (the same rule as for the elements the tracker knows), or sets the target to NULL first. An effect is
 * associated with at most one animation. Its timing is its own until an animation holds it, and the animation's from then on; the calls here that read or change the timing do the same either way.
 * Every call that changes what a style would be (the target, the keyframes, the timing, the composite operations) tells the world, so that a style computed before is computed again.
 *
 * **Not here.** The sampling of an effect into a style (the effect stack) is the sampler's (css_style.h, GMARK_CSS_Style_Animation); this file is what the sampler reads.
 */

#ifndef GHOTI_IO_GMARK_ANIMATION_EFFECT_H
#define GHOTI_IO_GMARK_ANIMATION_EFFECT_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/animation/animation.h>
#include <ghoti.io/markup/animation/timing.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/macros.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief The animations of one document (world.h). */
typedef struct GMARK_Anim_World GMARK_Anim_World;

/** @brief A keyframe effect. Opaque; owned by its world. */
typedef struct GMARK_Anim_Effect GMARK_Anim_Effect;

/** @brief `CompositeOperation`: how an effect value is combined with the underlying value ("Effect composition"). */
typedef enum {
  GMARK_ANIM_COMPOSITE_REPLACE = 0,
  GMARK_ANIM_COMPOSITE_ADD,
  GMARK_ANIM_COMPOSITE_ACCUMULATE
} GMARK_Anim_Composite;

/** @brief `CompositeOperationOrAuto`: the composite operation of one keyframe; `AUTO` uses the effect's. */
typedef enum {
  GMARK_ANIM_KF_COMPOSITE_AUTO = 0,
  GMARK_ANIM_KF_COMPOSITE_REPLACE,
  GMARK_ANIM_KF_COMPOSITE_ADD,
  GMARK_ANIM_KF_COMPOSITE_ACCUMULATE
} GMARK_Anim_Keyframe_Composite;

/** @brief `IterationCompositeOperation` (Web Animations 2, "Effect accumulation"). */
typedef enum {
  GMARK_ANIM_ITERATION_REPLACE = 0,
  GMARK_ANIM_ITERATION_ACCUMULATE
} GMARK_Anim_Iteration_Composite;

/** @brief A text the binding read: a `DOMString`, not terminated. */
typedef struct {
  const char * data;
  size_t length;
} GMARK_Anim_Text;

/**
 * @struct GMARK_Anim_Offset
 * @brief The `offset` of a keyframe: a nullable `double`, or a point of a named timeline range (Web Animations 2, "Modification to the `*Keyframe` dictionaries": `TimelineRangeOffset`, which is "interpreted as
 * defined for `@keyframes`", where a keyframe is attached to `<timeline-range-name> <percentage>`).
 *
 * With `has_range` the offset is the range and the percentage (what a binding reads from `{ rangeName, offset }`, with the `CSSNumericValue` a percentage, or from the `DOMString` that
 * gmark_anim_offset_parse() reads) and `is_null` and `value` are not meaningful; the keyframe has no offset until the timeline of its effect's animation places it.
 */
typedef struct {
  bool is_null;
  double value;
  bool has_range;                         ///< The offset is `{ rangeName, offset }`: `range_name` and `range_percent`.
  GMARK_Anim_Range_Name range_name;       ///< With `has_range`: a named range of a timeline (`GMARK_ANIM_RANGE_COVER` to `GMARK_ANIM_RANGE_EXIT_CROSSING`; not the whole timeline).
  double range_percent;                   ///< With `has_range`: the percentage of the range, 0 to 100.
} GMARK_Anim_Offset;

/** @brief One property of a keyframe-like object: the name the object had it under (an IDL attribute name such as `marginLeft` or `cssFloat`, or a custom property's name) and its value as a string. */
typedef struct {
  GMARK_Anim_Text name;
  GMARK_Anim_Text value;
} GMARK_Anim_Keyframe_Property_Input;

/**
 * @struct GMARK_Anim_Keyframe_Like
 * @brief An element of the array form: "process a keyframe-like object" with `allow lists` false, already read.
 *
 * `null_entry` is an element of the sequence that is `null` or `undefined` (the specification reads such an element as a keyframe-like object with no members: an empty keyframe with the defaults).
 * The defaults of the dictionary `BaseKeyframe` are `offset` null, `easing` `"linear"` (`easing.data` NULL) and `composite` `auto`.
 */
typedef struct {
  bool null_entry;
  GMARK_Anim_Offset offset;
  GMARK_Anim_Text easing;                 ///< `data` NULL: the default, `linear`.
  GMARK_Anim_Keyframe_Composite composite;
  const GMARK_Anim_Keyframe_Property_Input * properties;   ///< Every own enumerable property of the object, in any order (the call filters and sorts them).
  size_t property_count;
} GMARK_Anim_Keyframe_Like;

/** @brief One property of the object form: its name and its list of values (a single string is a list of one). */
typedef struct {
  GMARK_Anim_Text name;
  const GMARK_Anim_Text * values;
  size_t value_count;
} GMARK_Anim_Property_List_Input;

/**
 * @struct GMARK_Anim_Property_Indexed
 * @brief The object form: "process a keyframe-like object" with `allow lists` true, already read. The members `offset`, `easing` and `composite` are lists too (a single value is a list of one; an absent member is
 * the empty list, which is the dictionary's default).
 */
typedef struct {
  const GMARK_Anim_Offset * offsets;
  size_t offset_count;
  const GMARK_Anim_Text * easings;
  size_t easing_count;
  const GMARK_Anim_Keyframe_Composite * composites;
  size_t composite_count;
  const GMARK_Anim_Property_List_Input * properties;
  size_t property_count;
} GMARK_Anim_Property_Indexed;

/** @brief Which form the `keyframes` argument has. */
typedef enum {
  GMARK_ANIM_KEYFRAMES_NULL = 0,          ///< `null`: an empty sequence of keyframes.
  GMARK_ANIM_KEYFRAMES_ARRAY,             ///< An iterable of keyframe-like objects.
  GMARK_ANIM_KEYFRAMES_INDEXED            ///< A property-indexed keyframe object.
} GMARK_Anim_Keyframes_Kind;

/** @struct GMARK_Anim_Keyframes_Argument @brief The `keyframes` argument of `animate()`, the constructor of `KeyframeEffect` and `setKeyframes()`, as the binding read it. */
typedef struct {
  GMARK_Anim_Keyframes_Kind kind;
  const GMARK_Anim_Keyframe_Like * array;
  size_t array_count;
  const GMARK_Anim_Property_Indexed * indexed;
} GMARK_Anim_Keyframes_Argument;

/**
 * @struct GMARK_Anim_Effect_Options
 * @brief `KeyframeEffectOptions` (and, for `animate()`, the members of `KeyframeAnimationOptions` that are the model's): what the options argument said, already read.
 *
 * A number for the options is `timing.present = GMARK_ANIM_TIMING_DURATION` with that duration. A member the object did not have is absent. `timing.values.easing` is ignored: the easing is the text
 * `easing` (a text that does not parse is a `TypeError`), which the call parses.
 */
typedef struct {
  GMARK_Anim_Optional_Timing timing;
  GMARK_Anim_Text easing;
  bool has_composite;
  GMARK_Anim_Composite composite;
  bool has_iteration_composite;
  GMARK_Anim_Iteration_Composite iteration_composite;
  bool has_pseudo;                        ///< The `pseudoElement` member exists (it may be `null`: `pseudo.data` NULL).
  GMARK_Anim_Text pseudo;
  const GMARK_Anim_Timeline * timeline;   ///< `KeyframeAnimationOptions.timeline` of `animate()` (Web Animations 2): a scroll or view timeline the animation is attached to, or NULL for the document timeline. Ignored by `KeyframeEffect`.
  bool has_range_start;                   ///< `KeyframeAnimationOptions.rangeStart` exists (`animate()`; ignored without a `timeline`).
  GMARK_Anim_Range_Offset range_start;
  bool has_range_end;                     ///< `rangeEnd` exists.
  GMARK_Anim_Range_Offset range_end;
} GMARK_Anim_Effect_Options;

/** @brief A list of keyframes: the keyframes of an effect as `getKeyframes()` returns them, or what the keyframes argument made. Opaque; release with gmark_anim_keyframes_free(). */
typedef struct GMARK_Anim_Keyframes GMARK_Anim_Keyframes;

/** @struct GMARK_Anim_Keyframe_Info @brief One keyframe: the members of `ComputedKeyframe` other than the properties. Strings are valid until the list is freed. */
typedef struct {
  bool offset_null;                       ///< `offset` is `null`.
  double offset;
  double computed_offset;                 ///< `computedOffset`: never null, except that it is NaN (`null` in the page) for a keyframe attached to a named timeline range that the effect's timeline has not placed (the effect is on the document timeline, or its timeline is not measured).
  bool has_offset_range;                  ///< The offset is a `TimelineRangeOffset`: `{ rangeName, offset }` of a keyframe attached to a named timeline range (a CSS animation's `entry 20%`); `offset` is not meaningful.
  GMARK_Anim_Range_Name offset_range_name;   ///< With `has_offset_range`: the range.
  double offset_range_percent;            ///< With `has_offset_range`: the percentage of the range, 0 to 100.
  GMARK_CSS_String easing;                ///< `easing`, serialized.
  GMARK_Anim_Keyframe_Composite composite;
  size_t property_count;
} GMARK_Anim_Keyframe_Info;

/** @brief How many keyframes. NULL is 0. */
GMARK_API size_t gmark_anim_keyframes_count(const GMARK_Anim_Keyframes * keyframes);

/** @brief Keyframe `index`. @return false past the end. */
GMARK_API bool gmark_anim_keyframes_at(const GMARK_Anim_Keyframes * keyframes, size_t index, GMARK_Anim_Keyframe_Info * out);

/**
 * @brief Property `property` of keyframe `index`: the animation property name as a CSS property (`margin-left`, a custom property's name), the IDL attribute name `getKeyframes()` defines it under
 * ("animation property name to IDL attribute name": `marginLeft`, `cssFloat`, `cssOffset`) and its value, serialized as getKeyframes() shows it
 * (six significant digits of a number; the keyframe itself keeps every digit).
 * @return false past the end of either.
 */
GMARK_API bool gmark_anim_keyframes_property_at(const GMARK_Anim_Keyframes * keyframes, size_t index, size_t property, GMARK_CSS_String * name, GMARK_CSS_String * idl_name, GMARK_CSS_String * value);

/**
 * @brief The assumed font metrics behind the value of property `property` of keyframe `index` (GMARK_CSS_Assumed_Metric, css_computed.h), which its text does not show: of a computed value, in the
 * keyframes of a CSS animation or transition (`getKeyframes()` has the values computed on the target, `10px` whether the `ex` it came from was the font's or assumed) and in a copy of them (an effect
 * copied from such an effect (gmark_anim_world_effect_copy(), `new KeyframeEffect(source)`), whose sampled values keep the marks). 0 for text a script gave (it is taken as written: the values
 * sampled from it are computed, and marked, on the style), past the end of either, and when the value rests on none.
 *
 * `setKeyframes()` takes text and carries no marks in: a binding that reads `getKeyframes()` of a CSS animation and hands the values back loses them, as script does.
 */
GMARK_API uint32_t gmark_anim_keyframes_property_assumed(const GMARK_Anim_Keyframes * keyframes, size_t index, size_t property);

/** @brief Release a list; NULL is ignored. */
GMARK_API void gmark_anim_keyframes_free(GMARK_Anim_Keyframes * keyframes);

/**
 * @brief The `offset` of a keyframe that a script gave as a `DOMString`: read as a `<keyframe-selector>` (`from`, `to`, `50%`, `entry 20%`, `cover calc(10% + 5%)`: css_keyframes.h).
 *
 * @param world The world. @param text The string, not terminated. @param length Its length. @param out Receives the offset: a number (0 to 1), or a point of a range.
 * @return GMARK_ANIM_OK; GMARK_ANIM_TYPE_ERROR (not a valid selector: "the keyframe is invalid, and will throw a TypeError when processed"); GMARK_ANIM_INVALID; GMARK_ANIM_OOM.
 */
GMARK_API GMARK_Anim_Status gmark_anim_offset_parse(GMARK_Anim_World * world, const char * text, size_t length, GMARK_Anim_Offset * out);

/**
 * @brief "Process a keyframes argument" for a document (the registry of its properties says which names are animatable and what a value must parse as).
 *
 * @param world The world whose document the keyframes are for. @param argument What the binding read. @param out Receives the keyframes; release with gmark_anim_keyframes_free().
 * @return GMARK_ANIM_OK; GMARK_ANIM_TYPE_ERROR (not loosely sorted by offset, an offset outside 0 to 1, or an easing that cannot be parsed; the offsets are not NaN or infinite); GMARK_ANIM_INVALID; GMARK_ANIM_OOM.
 */
GMARK_API GMARK_Anim_Status gmark_anim_keyframes_process(GMARK_Anim_World * world, const GMARK_Anim_Keyframes_Argument * argument, GMARK_Anim_Keyframes ** out);

/* ---- the effect ----------------------------------------------------------------------------------------------------------------------------------- */

/**
 * @brief `new KeyframeEffect(target, keyframes, options)`: the target (an element and a pseudo-element selector), the keyframes and the options of "Creating a new KeyframeEffect object".
 *
 * Duration, delay and the rest of the timing are the defaults of `EffectTiming` with what `options` says over them (the updating of the timing of an effect); the composite operations are
 * `replace` unless `options` says otherwise; the keyframes are what `keyframes` processes to. Nothing is made if any step throws.
 *
 * @param target The target element (the tree's handle), or NULL for an effect with no target. @param keyframes The argument; NULL is `null`. @param options NULL for none.
 * @param out Receives the effect (owned by the world).
 * @return GMARK_ANIM_OK; GMARK_ANIM_TYPE_ERROR; GMARK_ANIM_SYNTAX_ERROR (a `pseudoElement` that is not a valid pseudo-element selector); GMARK_ANIM_INVALID; GMARK_ANIM_OOM.
 */
GMARK_API GMARK_Anim_Status gmark_anim_world_effect_new(GMARK_Anim_World * world, const void * target, const GMARK_Anim_Keyframes_Argument * keyframes, const GMARK_Anim_Effect_Options * options,
    GMARK_Anim_Effect ** out);

/** @brief `new KeyframeEffect(source)`: the target, the keyframes, the composite operations and the timing of `source`. @return GMARK_ANIM_OK; GMARK_ANIM_INVALID; GMARK_ANIM_OOM. */
GMARK_API GMARK_Anim_Status gmark_anim_world_effect_copy(GMARK_Anim_World * world, const GMARK_Anim_Effect * source, GMARK_Anim_Effect ** out);

/**
 * @brief `animation.effect`: the keyframe effect an Animation of the world holds. For an animation of CSS (a `CSSAnimation`, a `CSSTransition`) that has an effect the world makes the effect object the first time
 * it is asked for: it reads the timing, the target and the keyframes the style gave the animation (`getTiming()`, `target`, `getComputedTiming()`; `updateTiming()` on a CSS animation); what would
 * change an effect the style owns (`setKeyframes()`, `target =`, `pseudoElement =`, `composite =`) is gmark_anim_effect_set_*()'s GMARK_ANIM_NOT_SUPPORTED for it.
 * @param out Receives the effect, or NULL for an animation with no effect. @return GMARK_ANIM_OK; GMARK_ANIM_INVALID (the Animation is not one of the world's); GMARK_ANIM_OOM.
 */
GMARK_API GMARK_Anim_Status gmark_anim_world_effect_of(GMARK_Anim_World * world, GMARK_Anim_Animation * animation, GMARK_Anim_Effect ** out);

/** @brief The animation an effect is associated with, or NULL. */
GMARK_API GMARK_Anim_Animation * gmark_anim_effect_animation(const GMARK_Anim_Effect * effect);

/** @brief `target` and `pseudoElement`: the element (NULL for none) and the pseudo-element selector with two colons (`::before`; empty for none). The string is valid until the effect changes. */
GMARK_API GMARK_Anim_Status gmark_anim_effect_get_target(const GMARK_Anim_Effect * effect, const void ** element, GMARK_CSS_String * pseudo);

/** @brief `target = element`: the target element (NULL for none). The pseudo-element selector is kept. @return GMARK_ANIM_OK; GMARK_ANIM_INVALID. */
GMARK_API GMARK_Anim_Status gmark_anim_effect_set_target(GMARK_Anim_Effect * effect, const void * element);

/**
 * @brief `pseudoElement = text` ("pseudo-element parsing"): `NULL` is `null`; `:before`, `:after`, `:first-letter` and `:first-line` are the two-colon selectors.
 * @return GMARK_ANIM_OK; GMARK_ANIM_SYNTAX_ERROR (an invalid pseudo-element selector: the effect is as it was); GMARK_ANIM_INVALID; GMARK_ANIM_OOM.
 */
GMARK_API GMARK_Anim_Status gmark_anim_effect_set_pseudo(GMARK_Anim_Effect * effect, const char * text, size_t length);

/** @brief `composite`. */
GMARK_API GMARK_Anim_Composite gmark_anim_effect_get_composite(const GMARK_Anim_Effect * effect);

/** @brief `composite = value`. @return GMARK_ANIM_OK; GMARK_ANIM_INVALID. */
GMARK_API GMARK_Anim_Status gmark_anim_effect_set_composite(GMARK_Anim_Effect * effect, GMARK_Anim_Composite composite);

/** @brief `iterationComposite`. */
GMARK_API GMARK_Anim_Iteration_Composite gmark_anim_effect_get_iteration_composite(const GMARK_Anim_Effect * effect);

/** @brief `iterationComposite = value`. @return GMARK_ANIM_OK; GMARK_ANIM_INVALID. */
GMARK_API GMARK_Anim_Status gmark_anim_effect_set_iteration_composite(GMARK_Anim_Effect * effect, GMARK_Anim_Iteration_Composite composite);

/**
 * @brief `getTiming()`: the effect's timing (its easing is `timing->easing`, valid until the timing changes) and the easing serialized.
 * @param timing Receives the timing; may be NULL. @param easing Receives the serialized easing (valid until the timing changes); may be NULL.
 * @return GMARK_ANIM_OK; GMARK_ANIM_INVALID; GMARK_ANIM_OOM.
 */
GMARK_API GMARK_Anim_Status gmark_anim_effect_get_timing(const GMARK_Anim_Effect * effect, GMARK_Anim_Effect_Timing * timing, GMARK_CSS_String * easing);

/**
 * @brief `updateTiming(timing)`: the members that exist are checked, then assigned; an `easing` text that does not parse is a `TypeError`. All or nothing. The animation's finished state is updated.
 * @param easing The text of the `easing` member when `input->present` has GMARK_ANIM_TIMING_EASING; else ignored.
 * @return GMARK_ANIM_OK; GMARK_ANIM_TYPE_ERROR; GMARK_ANIM_INVALID; GMARK_ANIM_OOM.
 */
GMARK_API GMARK_Anim_Status gmark_anim_effect_update_timing(GMARK_Anim_Effect * effect, const GMARK_Anim_Optional_Timing * input, const GMARK_Anim_Text * easing, GMARK_Anim_Time now);

/** @brief `getComputedTiming()` at the animation's current time (unresolved with no animation). @return GMARK_ANIM_OK; GMARK_ANIM_INVALID. */
GMARK_API GMARK_Anim_Status gmark_anim_effect_get_computed_timing(const GMARK_Anim_Effect * effect, GMARK_Anim_Time now, GMARK_Anim_Computed_Timing * out);

/**
 * @brief `getKeyframes()`: the keyframes of the effect with their computed offsets. For an effect made by script, the keyframes as the argument made them; for an effect of a CSS transition, its two keyframes (the
 * computed values of the property at its start and at its end, easing `linear`, composite `auto`). For an effect of a CSS animation the *computed keyframes* of its `@keyframes` rule (CSS Animations 2, "Keyframes":
 * the declarations grouped by offset, timing function and composite operation, the initial and final keyframes generated, the values computed in the context of the target) are GMARK_ANIM_NOT_SUPPORTED: the sampler
 * keeps one keyframe for each offset, which is not that model.
 * @return GMARK_ANIM_OK; GMARK_ANIM_NOT_SUPPORTED; GMARK_ANIM_INVALID; GMARK_ANIM_OOM.
 */
GMARK_API GMARK_Anim_Status gmark_anim_effect_get_keyframes(GMARK_Anim_Effect * effect, GMARK_Anim_Keyframes ** out);

/**
 * @brief `setKeyframes(keyframes)`: the effect's keyframes become what the argument processes to. If it throws, they are not modified. On the effect of a CSS animation or transition (what the style owns) it is
 * GMARK_ANIM_NOT_SUPPORTED.
 * @return GMARK_ANIM_OK; GMARK_ANIM_TYPE_ERROR; GMARK_ANIM_NOT_SUPPORTED; GMARK_ANIM_INVALID; GMARK_ANIM_OOM.
 */
GMARK_API GMARK_Anim_Status gmark_anim_effect_set_keyframes(GMARK_Anim_Effect * effect, const GMARK_Anim_Keyframes_Argument * keyframes);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_ANIMATION_EFFECT_H
