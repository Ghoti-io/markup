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
 * @file css_transition.h
 * @brief CSS Transitions: the running and the completed transitions of an element, started by a change of its computed values and sampled into its style.
 *
 * Normative text: CSS Transitions 1 ("Starting of transitions", "Faster reversing of interrupted transitions", "Application of transitions", "Completion of transitions") and CSS
 * Transitions 2 (`transition-behavior`: "allow-discrete"), as pinned in tools/css/DRAFTS_SHA256.
 *
 * **Who keeps what.** The specification says "Implementations must maintain a set of running transitions, each of which applies to a specific element and non-shorthand property" and a set of
 * completed ones. The library keeps nothing between calls: the set is a value (GMARK_CSS_Transition_Set) that the caller owns, one for each element and each of its pseudo-elements, and the
 * caller says when time passes. A **style change event** of the specification is one call of gmark_css_transitions_update() per element, with
 *
 *  - the *before-change style*: the computed style the caller kept from the previous style change event, and
 *  - the *after-change style*: the computed style of the element now, computed **without** transitions (GMARK_CSS_Style_Options::transitions NULL) and so inheriting from the after-change
 *    style of the parent (the caller computes the tree top down once for these and once, with the sets, for the styles it shows),
 *  - the time of the event.
 *
 * The update starts, reverses, cancels and completes the element's transitions in the set. The style the caller shows is computed with the set (GMARK_CSS_Style_Options::transitions) at a time:
 * each running transition adds its *current value* to the cascade at the transition origin, above every other origin, unless a CSS Animation is applying the same property to the element.
 *
 * A property that a CSS Animation of the element is applying (in the before-change or the after-change style) does not start a transition: "transitions do not start when the computed value of a
 * property changes as a result of declarative animation". (The specification gets this by building the after-change style from the *before-change* `animation-*` values; the result is the
 * same for the properties an animation applies in both styles, and this API asks the styles which those are.)
 *
 * **Custom properties.** "When referenced by animations and transitions, custom property values interpolate by computed value, in accordance with the type that they parsed as" (CSS Properties and
 * Values API 1, "Animation Behavior"), and "For custom properties registered ... the animation type is by computed value, derived from the type used in the property's syntax definition. Where there is
 * no computed value type that corresponds to the property's specified syntax (e.g. when the syntax is the universal syntax definition) or when the custom property is not registered, the animation type
 * is discrete" (Web Animations 1, "Custom Properties"). So a custom property transitions when a `transition-property` item names it (`all` names the registered ones with a syntax other than the universal
 * one), by its registered syntax, and a pair of values that has no computed value type to interpolate (an unregistered property, a universal one, a `<custom-ident>`, lists of different lengths) transitions
 * only with `transition-behavior: allow-discrete` ("the property values are transitionable if they have an animation type that is neither not animatable nor discrete", Transitions 1 and 2). The
 * guaranteed-invalid value (the value of an unregistered custom property nothing sets) has no text of its own: a transition from or to it is discrete, and the value is written `initial`, the declaration that gives it. A transition of a custom property has `property`
 * 0 and its name in `custom_name`.
 *
 * **Events and `CSSTransition`.** The library owns no clock and no event loop, so the events are a *frame* of the set: gmark_css_transition_set_frame() compares the phase each transition was in
 * the last time it was asked with the phase it is in at the time given, and reports what Transitions 2, "Event dispatch", says to dispatch: the transition phase (`before` while
 * the time is before the start time, `active` from the start time to the end time, `after` from the end time on; `idle` until the first frame that sees the transition, and after it is
 * cancelled), the table of changes ("idle -> before: transitionrun", "before -> after: transitionstart, transitionend", "not idle and not after -> idle: transitioncancel" and the rest) and its
 * elapsed times ("interval start" is `max(min(-start delay, active duration), 0)`, "interval end" the active duration, and the time a transitioncancel gives is the active time at the moment of
 * cancellation with a fill of both). Events come in the order of their scheduled event times (Web Animations 1, "Update animations and send events": a stable sort by it, then by the composite order), and within equal times in the composite order of the transitions of one element ("sort ... in ascending order by the Unicode codepoints that make up the
 * expanded transition property name", after the transition generation; a transitioncancel "use[s] the owning element and transition generation that were set immediately prior to canceling").
 * Cancellations are queued as they happen (a style change event cancels, replaces or reverses a transition; gmark_css_transition_set_cancel_all() is the element that is no longer being rendered or
 * is no longer in the document) and are reported by the next frame, which is what the table's last row is. A transition that is cancelled before any frame saw it reports nothing ("idle -> idle"); a
 * transition that completed reports the events up to transitionend even if no frame saw it running.
 *
 * `CSSTransition` is gmark_css_transition_set_animation_at(): a snapshot of a running transition as the Web Animations interface reads it at a time (`transitionProperty`, `playState`, `startTime`,
 * `currentTime`, `pending`, and the timing of its effect, `getTiming()` and `getComputedTiming()`, with the start and the end value that `getKeyframes()` gives). It is a value, because the library keeps
 * no objects: the caller that exposes an object holds it by the transition's `id`, which is the same in the snapshot and in the events, and knows the object finished (a transitionend) or was cancelled
 * (a transitioncancel) from the events, since a transition that left the set is not described by it any more. Shorthands are not transitioned (their longhands are, one transition each).
 *
 * **The Animation of a transition.** A transition is held by an Animation (animation/animation.h) once script touches it, as a CSS animation is (animation/css_animations.h): gmark_css_transition_set_bind()
 * gives the record an Animation that holds its timing state from then on, so `pause()`, `play()`, `finish()`, `reverse()`, `cancel()`, `currentTime = ...`, `startTime = ...`, `playbackRate` and the `ready`
 * and `finished` promises act on a `CSSTransition`. What the record then reads is the Animation's current time: the sampled value, the phase the events of Transitions 2 compare, the completion at a style
 * change event, the reversing shortening factor. A transition whose Animation is idle (script called `cancel()`) has no effect and stays in the set ("calling the cancel() method on the CSSTransition object
 * representing a running transition does not cause the transition to be disassociated from its owning element"); one that the style cancels, replaces or reverses has its Animation cancelled, and one
 * that completes at a style change event keeps its Animation as it is (the effect is gone from the element and changes to the Animation no longer reach it).
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_TRANSITION_H
#define GHOTI_IO_GMARK_CSS_CSS_TRANSITION_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/animation/animation.h>
#include <ghoti.io/markup/css/css_computed.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_function.h>
#include <ghoti.io/markup/macros.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief The running and completed transitions of one element (or one pseudo-element). Opaque; one owner; not shared between threads. */
typedef struct GMARK_CSS_Transition_Set GMARK_CSS_Transition_Set;

/** @struct GMARK_CSS_Transition_Info @brief A running transition, valid until the set is updated or freed. */
typedef struct {
  GMARK_CSS_Property_Id property;           ///< The (non-shorthand) property, or 0 for a custom property.
  GMARK_CSS_String custom_name;             ///< The custom property's name (`--name`, as written), or empty for a longhand.
  GMARK_CSS_String start_value;             ///< The "start value": the computed value, serialized.
  GMARK_CSS_String end_value;               ///< The "end value".
  GMARK_CSS_String reversing_adjusted_start_value;
  double start_time_ms;                     ///< The "start time": the time of the style change event plus the matching delay.
  double end_time_ms;                       ///< The "end time": the start time plus the matching duration (times the shortening factor for a reversal).
  double reversing_shortening_factor;       ///< 1, or less after a reversal.
  GMARK_CSS_String timing_function;         ///< The matching `transition-timing-function`, serialized.
  bool allow_discrete;                      ///< `transition-behavior: allow-discrete` at the start.
  uint64_t id;                              ///< The transition's identity in its set: the same in the events and in the snapshot of gmark_css_transition_set_animation_at(); never reused by the set.
  uint64_t generation;                      ///< The "transition generation" (Transitions 2, "The current transition generation"): the number of the style change event that started it, for the set.
  GMARK_CSS_String property_name;           ///< The "expanded transition property name": the longhand's name (the physical one for a flow-relative property) or the custom property's name.
  double delay_ms;                          ///< The start delay of the effect: the start time minus the time of the style change event (negative for a negative `transition-delay`, scaled by a reversal).
} GMARK_CSS_Transition_Info;

/** @brief What one update did. */
typedef struct {
  size_t started;     ///< Transitions started (a reversal, or a retarget, counts: it cancels one and starts one).
  size_t cancelled;   ///< Running transitions cancelled (ones replaced by a new one included).
  size_t completed;   ///< Running transitions that completed (moved to the completed ones).
  size_t forgotten;   ///< Completed transitions removed from the completed ones.
} GMARK_CSS_Transition_Update;

/** @brief Make an empty set. @param allocator NULL for the default. @param out Receives it. @return GMARK_CSS_OK, GMARK_CSS_E_INVALID, GMARK_CSS_E_OOM. */
GMARK_API GMARK_CSS_Status gmark_css_transition_set_new(const GMARK_Allocator * allocator, GMARK_CSS_Transition_Set ** out);

/** @brief Release a set; NULL is ignored. */
GMARK_API void gmark_css_transition_set_free(GMARK_CSS_Transition_Set * set);

/** @brief Empty a set: every transition is cancelled and forgotten ("If an element is no longer in the document, implementations must cancel any running transitions on it and remove transitions on it from the completed transitions"). */
GMARK_API void gmark_css_transition_set_clear(GMARK_CSS_Transition_Set * set);

/** @brief A number that changes whenever the running or the completed transitions do (a cache key for a style computed with the set). NULL is 0. */
GMARK_API uint64_t gmark_css_transition_set_version(const GMARK_CSS_Transition_Set * set);

/** @brief The last transition id the set has given (0 before any). */
GMARK_API uint64_t gmark_css_transition_set_last_id(const GMARK_CSS_Transition_Set * set);

/** @brief Make the ids this set gives from now on greater than `id`, so that sets of one owner (the tracker's: an element forgotten and added again) never give one id to two transitions. */
GMARK_API void gmark_css_transition_set_start_ids_after(GMARK_CSS_Transition_Set * set, uint64_t id);

/**
 * @brief How many events the set dropped unreported. A set holds the cancellations and completions that the next frame owes, at most 4,096 of them; a caller that never takes frames (it has no use for
 * the events) loses the oldest past that, and this counts them. A caller that takes a frame between style change events loses none.
 */
GMARK_API uint64_t gmark_css_transition_set_events_lost(const GMARK_CSS_Transition_Set * set);

/** @brief How many transitions are running. NULL is 0. */
GMARK_API size_t gmark_css_transition_set_running_count(const GMARK_CSS_Transition_Set * set);

/** @brief Running transition `index` (in the order they were started). @return false past the end. */
GMARK_API bool gmark_css_transition_set_running_at(const GMARK_CSS_Transition_Set * set, size_t index, GMARK_CSS_Transition_Info * out);

/** @brief How many transitions are completed. NULL is 0. */
GMARK_API size_t gmark_css_transition_set_completed_count(const GMARK_CSS_Transition_Set * set);

/** @brief Completed transition `index`: its property (0 for a custom property, whose name is `custom_name`) and its end value (what a later change is compared with). Either out parameter may be NULL. @return false past the end. */
GMARK_API bool gmark_css_transition_set_completed_at(const GMARK_CSS_Transition_Set * set, size_t index, GMARK_CSS_Property_Id * property, GMARK_CSS_String * custom_name, GMARK_CSS_String * end_value);

/**
 * @brief Whether the current value of running transition `index` at a time is attr()-tainted (Values 5, attr() security): a custom property that began at, or goes to, a value that an `attr()`
 * made, keeps the taint, so that a `url()` made of it (an `image-set(var(--s))`) is invalid at computed-value time as it is for the value itself. The start value is tainted at or before the start
 * time, the end value from the end time, and a value made of both (an interpolation, a discrete flip) when either is.
 * @return false for a longhand, an index that is not running, or values that were not tainted.
 */
GMARK_API bool gmark_css_transition_current_tainted(const GMARK_CSS_Transition_Set * set, size_t index, double time_ms);

/**
 * @brief The font metrics assumed in making the current value of running transition `index` at a time (GMARK_CSS_Assumed_Metric, css_computed.h): those of the start value at or before the
 * start time, of the end value from the end time, and of both for a value made of both. A style computed with the set carries them on the property.
 * @return 0 for an index that is not running, or values that rest on no assumption.
 */
GMARK_API uint32_t gmark_css_transition_current_assumed(const GMARK_CSS_Transition_Set * set, size_t index, double time_ms);

/**
 * @brief The current value of a running transition at a time, serialized as the declaration `property: <text>` would say it.
 *
 * Before the start time (the delay phase) it is the start value; after it, the interpolation of the start and the end value by the output of the timing function at
 * (time - start time) / (end time - start time).
 *
 * @param context The compute context (css_computed.h). @param style A style of the element, for its `color` (a `currentcolor` among the values is the element's color).
 * @param set The set. @param index A running transition. @param time_ms The time. @param allocator NULL for the context's.
 * @param text Receives the text; release with gmark_css_serialize_buffer_free(). @param length Receives its length.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (no such transition); GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_transition_current_value(const GMARK_CSS_Compute_Context * context, const GMARK_CSS_Computed_Style * style, const GMARK_CSS_Transition_Set * set,
    size_t index, double time_ms, const GMARK_Allocator * allocator, char ** text, size_t * length);

/**
 * @brief The "Starting of transitions" of one style change event for one element.
 *
 * Running transitions whose end time is at or before `time_ms` complete first (they become completed transitions). Then, for each property: a change from the before-change to the
 * after-change value starts a transition if the values are transitionable and the after-change style has a matching `transition-property` value whose duration plus delay is greater than 0s
 * (and the element has no running transition or completed transition for it with this end value); a running transition whose end value is not the after-change value is cancelled, reversed
 * (when its reversing-adjusted start value is the after-change value) or replaced; a running or completed transition with no matching `transition-property` value is cancelled or forgotten.
 *
 * All or nothing: on a failure the set is as it was.
 *
 * @param context The compute context both styles were made in. Not NULL.
 * @param set The element's set. Not NULL.
 * @param before The before-change style, or NULL when the element was not in the document at the previous style change event (then no transition starts).
 * @param after The after-change style (computed without transitions). Not NULL.
 * @param time_ms The time of the style change event.
 * @param out Receives what was done; may be NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL argument, styles of another context); GMARK_CSS_E_UNSUPPORTED (the registry has no `transition-property`); GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_transitions_update(const GMARK_CSS_Compute_Context * context, GMARK_CSS_Transition_Set * set, const GMARK_CSS_Computed_Style * before,
    const GMARK_CSS_Computed_Style * after, double time_ms, GMARK_CSS_Transition_Update * out);

/** @brief The transition phase of Transitions 2, "Event dispatch": `idle` until a frame sees the transition, then where the time is relative to the effect (`before`, `active`, `after`). */
typedef enum {
  GMARK_CSS_TRANSITION_PHASE_IDLE = 0,
  GMARK_CSS_TRANSITION_PHASE_BEFORE,
  GMARK_CSS_TRANSITION_PHASE_ACTIVE,
  GMARK_CSS_TRANSITION_PHASE_AFTER
} GMARK_CSS_Transition_Phase;

/** @brief The four transition events (Transitions 1, "Types of TransitionEvent"). */
typedef enum {
  GMARK_CSS_TRANSITION_EVENT_RUN = 0,       ///< `transitionrun`
  GMARK_CSS_TRANSITION_EVENT_START,         ///< `transitionstart`
  GMARK_CSS_TRANSITION_EVENT_END,           ///< `transitionend`
  GMARK_CSS_TRANSITION_EVENT_CANCEL         ///< `transitioncancel`
} GMARK_CSS_Transition_Event_Type;

/** @struct GMARK_CSS_Transition_Event @brief One event to dispatch: the members of `TransitionEvent` and the transition (`animation`) it is of. Valid until the list is appended to or freed. */
typedef struct {
  GMARK_CSS_Transition_Event_Type type;
  uint64_t transition;                      ///< The transition's `id` (GMARK_CSS_Transition_Info), the `animation` member of the event.
  uint64_t generation;                      ///< Its transition generation (the order of events of one element: generation, then property name).
  GMARK_CSS_Property_Id property;           ///< The longhand, or 0 for a custom property.
  GMARK_CSS_String property_name;           ///< `propertyName`: the name of the longhand, or the custom property's name.
  double elapsed_time;                      ///< `elapsedTime`, in seconds.
  /** The *scheduled event time* (Web Animations 1, "Animation events"): "when the event would ideally have been dispatched were animations updated at an infinitely high frequency", on the clock of
   *  the transitions' times, in milliseconds. A frame is in this order, by it. Not a member of the event the page sees. */
  double scheduled_time_ms;
} GMARK_CSS_Transition_Event;

/** @brief The events of one or more frames. Opaque; release with gmark_css_transition_events_free(). */
typedef struct GMARK_CSS_Transition_Events GMARK_CSS_Transition_Events;

/** @brief Make an empty list of events. @param allocator NULL for the default. @param out Receives it. @return GMARK_CSS_OK, GMARK_CSS_E_INVALID, GMARK_CSS_E_OOM. */
GMARK_API GMARK_CSS_Status gmark_css_transition_events_new(const GMARK_Allocator * allocator, GMARK_CSS_Transition_Events ** out);

/** @brief Release a list of events; NULL is ignored. */
GMARK_API void gmark_css_transition_events_free(GMARK_CSS_Transition_Events * events);

/** @brief How many events. NULL is 0. */
GMARK_API size_t gmark_css_transition_events_count(const GMARK_CSS_Transition_Events * events);

/** @brief Event `index`, in the order to dispatch them. @return false past the end. */
GMARK_API bool gmark_css_transition_events_at(const GMARK_CSS_Transition_Events * events, size_t index, GMARK_CSS_Transition_Event * out);

/**
 * @brief The most events (and the most bytes of names) that a frame of the set can add: four events (a cancel, then run, start and end) for each running transition, which script may have
 * cancelled and played again since the last frame, and three for each cancelled or completed one that is waiting to be reported. A caller that takes the frames of many sets into one list reserves the sum first, and then no frame can fail.
 * @param set The set (NULL is 0 and 0). @param events Receives the most events; may be NULL. @param name_bytes Receives the most bytes of names; may be NULL.
 */
GMARK_API void gmark_css_transition_set_frame_bound(const GMARK_CSS_Transition_Set * set, size_t * events, size_t * name_bytes);

/** @brief Make room in a list for more events and name bytes, so that appending them cannot fail. @return GMARK_CSS_OK, GMARK_CSS_E_INVALID, GMARK_CSS_E_OOM (the list is as it was). */
GMARK_API GMARK_CSS_Status gmark_css_transition_events_reserve(GMARK_CSS_Transition_Events * events, size_t more_events, size_t more_name_bytes);

/**
 * @brief One animation frame of a set: the events that moving each transition from the phase it was last seen in to its phase at `time_ms` dispatches, then those of the transitions that were
 * cancelled or completed since the last frame. They are appended to `events` in the order Web Animations 1 gives a frame's events (by the scheduled event time of each, then in the composite order of the set: Transitions 2, "Animation composite order"), and the set's record of each transition's
 * phase moves on, so that the same time asked again reports nothing. A transition's first frame also makes it ready (its `pending` ends).
 *
 * All or nothing: on a failure the set and the list are as they were.
 *
 * @param set The set. @param time_ms The time of the frame; the transitions' times are the ones of the style change events (the same clock). @param events The list to append to. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_transition_set_frame(GMARK_CSS_Transition_Set * set, double time_ms, GMARK_CSS_Transition_Events * events);

/**
 * @brief A frame at which the transitions are not ready: "the first frame of a transition" in a browser that has not yet rendered one (or a timeline that is inactive). A transition that no frame has
 * seen is made *pending*: its phase is the one before the effect, so the frame reports `transitionrun` only (the table of Transitions 2, "Event dispatch": idle to pending or before) and
 * the next frame given to gmark_css_transition_set_frame() reports the `transitionstart` (pending or before to active or after) and, when the time has passed it, the `transitionend`. A transition that
 * an earlier ready frame has seen is not moved by this one, and a transition that left the set owes what it owed. The snapshot says `pending` until a ready frame has seen the transition.
 *
 * Which frame is the first that is ready is the host's: the text says only "as soon as" the user agent has completed the setup (Web Animations 1, "Waiting for the associated effect"), and the
 * two browsers differ on a fresh page (Firefox reports the run and the start in different frames, Chromium together) while agreeing for every frame of a page that has already rendered.
 * @param set The set. @param time_ms The time of the frame, as for gmark_css_transition_set_frame(). @param events The list to append to. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_transition_set_frame_pending(GMARK_CSS_Transition_Set * set, double time_ms, GMARK_CSS_Transition_Events * events);

/**
 * @brief Cancel every running transition and remove every completed one at a time ("implementations must also cancel any running transitions on elements that are no longer being rendered and remove
 * transitions on them from the set of completed transitions", Transitions 2, "Starting of transitions"; and for an element that is no longer in the document, Transitions 1). Each cancelled transition that a
 * frame had seen is reported by the next frame as a transitioncancel; gmark_css_transition_set_clear() is the same without the events (the set of a thing that is gone and has nothing to tell).
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM (the set is as it was).
 */
GMARK_API GMARK_CSS_Status gmark_css_transition_set_cancel_all(GMARK_CSS_Transition_Set * set, double time_ms);

/** @brief `Animation.playState` of a transition: it is `running` until it ends (a transition that has not been seen by a frame is pending, which is `running`) and `finished` from its end time; a transition that left the set is `idle`. */
typedef enum {
  GMARK_CSS_TRANSITION_PLAY_IDLE = 0,
  GMARK_CSS_TRANSITION_PLAY_RUNNING,
  GMARK_CSS_TRANSITION_PLAY_FINISHED,
  GMARK_CSS_TRANSITION_PLAY_PAUSED          ///< Only a transition that an Animation holds can be paused.
} GMARK_CSS_Transition_Play_State;

/**
 * @struct GMARK_CSS_Transition_Animation
 * @brief A `CSSTransition` as the Web Animations interface reads it at a time. Strings are valid until the set is updated, cleared, cancelled, or freed.
 *
 * `start_time_ms` is the time of the style change event (the animation's start: its effect begins `delay_ms` later; it is meaningful only when `start_time_resolved`: until then `startTime` is null), and is unresolved (`start_time_resolved` false, `pending` true) until the first
 * frame after the transition was made ("a start time ... resolved when the animation is ready"); `current_time_ms` is the time since then (0 while pending). The effect's timing is that of the
 * transition: `fill: "backwards"`, one iteration, `direction: "normal"`, `endDelay` 0, the matching `transition-timing-function` as `easing`; its computed timing is `active_duration_ms` (the duration),
 * `end_time_ms` (delay plus duration) and, when the effect is not before it or after it with no fill, `progress` (the output of the timing function at the effect's progress) and `current_iteration` 0.
 */
typedef struct {
  uint64_t id;
  uint64_t generation;
  GMARK_CSS_String transition_property;     ///< `transitionProperty`: the expanded transition property name.
  GMARK_CSS_Transition_Play_State play_state;
  GMARK_CSS_Transition_Phase phase;         ///< The phase of the effect at its local time (`before`, `active` or `after`; `idle` only for a transition whose Animation is idle).
  bool pending;
  bool start_time_resolved;
  double start_time_ms;
  double current_time_ms;
  double delay_ms;                          ///< `getTiming().delay`
  double end_delay_ms;                      ///< `getTiming().endDelay`: 0.
  double duration_ms;                       ///< `getTiming().duration`
  GMARK_CSS_String easing;                  ///< `getTiming().easing`
  double active_duration_ms;                ///< `getComputedTiming().activeDuration`
  double end_time_ms;                       ///< `getComputedTiming().endTime`
  double local_time_ms;                     ///< `getComputedTiming().localTime`: the current time (the animation has no hold).
  bool has_progress;                        ///< `getComputedTiming().progress` is not null.
  double progress;                          ///< The transformed progress, when `has_progress`.
  GMARK_CSS_String start_value;             ///< The offset 0 keyframe's value (serialized computed value).
  GMARK_CSS_String end_value;               ///< The offset 1 keyframe's value.
  bool current_time_resolved;               ///< `current_time_ms` and `local_time_ms` are a number: false for a transition whose Animation is idle (`currentTime` is null, `phase` is `idle` and `has_progress` false).
  bool adopted;                             ///< An Animation holds the transition (gmark_css_transition_set_bind()): the fields above are its, and `animation` is its state.
  GMARK_Anim_Animation_State animation;     ///< The state of the Animation when `adopted`: the playback rate, the replace state, the generations and states of `ready` and `finished`.
  /** Script replaced the effect of the Animation (gmark_css_transition_set_replace()): the timing, the phase and the progress above are those of the effect the Animation holds ("the corresponding
   *  properties of the transition's associated effect", Transitions 2), which `effect_timing` has in full; `easing` stays the transition's. */
  bool replaced;
  bool has_effect;                          ///< With `replaced`: the Animation has an associated effect (false: script set it to null, and the timing above is that of no effect).
  GMARK_Anim_Effect_Timing effect_timing;   ///< With `replaced` and `has_effect`: the effect's timing (its easing is the effect's, valid while the effect is).
  uint32_t start_assumed;                   ///< The assumed font metrics behind `start_value` (GMARK_CSS_Assumed_Metric, css_computed.h), which the text does not show: 0 when it rests on none.
  uint32_t end_assumed;                     ///< Those behind `end_value`.
} GMARK_CSS_Transition_Animation;

/**
 * @brief The `CSSTransition` of running transition `index` at a time.
 * @param context The compute context (css_computed.h): its registry reads the timing function. @param set The set. @param index A running transition. @param time_ms The time. @param out Receives it.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (no such transition); GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_transition_set_animation_at(const GMARK_CSS_Compute_Context * context, const GMARK_CSS_Transition_Set * set, size_t index, double time_ms,
    GMARK_CSS_Transition_Animation * out);

/**
 * @brief Give transition `id` an Animation to hold its timing state from now on (the first time script touches it). The Animation gets the effect of the transition (its start delay, its duration, a fill of
 * backwards, one iteration) and the state the record had (started at the time of the style change event that made it, or pending a play task until a frame is ready), and the record reads the current
 * time from it. The Animation is borrowed: the owner keeps it until gmark_css_transition_set_detach() (a transition that is cancelled by the style, or completes, lets go of it by itself).
 * @param set The set. @param id The transition's `id`. @param animation A new Animation on a document timeline (gmark_anim_animation_new()). @param time_ms The time now.
 * @return GMARK_ANIM_OK; GMARK_ANIM_INVALID (no running transition of that id, or it has an Animation); GMARK_ANIM_OOM (nothing changed).
 */
GMARK_API GMARK_Anim_Status gmark_css_transition_set_bind(GMARK_CSS_Transition_Set * set, uint64_t id, GMARK_Anim_Animation * animation, double time_ms);

/**
 * @brief The record of transition `id` lets go of its Animation (the owner is about to free it): the record holds its timing state again, as the Animation had it at `time_ms` (a transition whose Animation
 * was paused or ran at another rate runs on at the rate of 1 from there; one whose Animation was idle is over). A no-op for a transition that has none.
 */
GMARK_API void gmark_css_transition_set_detach(GMARK_CSS_Transition_Set * set, uint64_t id, double time_ms);

/**
 * @brief Make room, in every Animation that holds a transition of the set, for the notes and events a frame of the set makes, so that a caller that takes the frames of many sets reserves first and then no
 * frame can fail. @return GMARK_CSS_OK; GMARK_CSS_E_OOM (nothing changed that a frame would notice).
 */
GMARK_API GMARK_CSS_Status gmark_css_transition_set_frame_reserve(const GMARK_CSS_Transition_Set * set);

/**
 * @brief Whether running transition `index` applies a value to its property at a time: it has a current time (its Animation is not idle) and the time is before its end ("when or after the transition has
 * started and before the end time of the transition"; the delay phase has a fill of backwards, so it applies there too). @return false for an index that is not running.
 */
GMARK_API bool gmark_css_transition_set_in_effect_at(const GMARK_CSS_Transition_Set * set, size_t index, double time_ms);

/**
 * @brief Script replaced the effect of the Animation that holds running transition `id` (`transition.effect = ...`, or `setKeyframes()` on its effect): the transition applies no value of its own
 * from now on (gmark_css_transition_set_in_effect_at() is false), because the effect that replaced it is stacked in its place by the caller's sampler; it stays running for what the style does to a
 * transition (a reversal, a cancellation, a new transition of the property) and for the events. @return GMARK_ANIM_OK; GMARK_ANIM_INVALID (no such running transition, or no Animation holds it).
 */
GMARK_API GMARK_Anim_Status gmark_css_transition_set_replace(GMARK_CSS_Transition_Set * set, uint64_t id);

/**
 * @brief Whether a CSS Animation of the element is applying the property in this style (the style was computed with animations sampled, and the property was one of the values they gave).
 */
GMARK_API bool gmark_css_computed_animation_applied(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id property);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_TRANSITION_H
