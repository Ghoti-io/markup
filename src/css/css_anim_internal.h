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
 * The animation layer's private interfaces: the combination of two computed values by their type (css_anim_interp.c) and the sampler that puts the value of an effect stack into the
 * cascade of one element (css_anim_sample.c).
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_ANIM_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_ANIM_INTERNAL_H

#include <ghoti.io/markup/macros.h>

#include <ghoti.io/markup/css.h>
#include <stdbool.h>


#ifdef __cplusplus
extern "C" {
#endif

/// How two values are combined (Web Animations 1, "Combining effects": interpolation, and the addition and accumulation of the composite operations).
typedef enum {
  CSS_BLEND_LERP = 0,      ///< Interpolation by `p`.
  CSS_BLEND_ADD,           ///< "value addition": a + b.
  CSS_BLEND_ACCUMULATE     ///< "value accumulation": the same as addition for every type this layer combines.
} css_blend_op;

/// Whether the animation type of the two values lets them be combined (the same shape, the same units or units that convert, equal keywords and strings). False: the type is
/// discrete for this pair. The property-specific rules are applied by the caller before (css_interp_prepare()).
bool css_interp_compatible(const GMARK_CSS_Value * a, const GMARK_CSS_Value * b);

/// The value text of the combination of two computed values of a property, as the declaration `property: <text>` would say it. Interpolation is a pure function of the two values
/// and `p`; a pair whose type is discrete gives `a` below 0.5 and `b` from 0.5 on (for addition and accumulation, `b`, which is "replace"). `*discrete` (may be NULL) says that.
/// `*text` is released with gmark_css_serialize_buffer_free() and options whose allocator is `alloc`. GMARK_CSS_OK, GMARK_CSS_E_OOM, or a limit.
/// `current_color` (may be NULL) is the element's computed `color`: a `currentcolor` among the values of a color is the element's color when the two are combined, as both browsers do
/// ("the animation of a color is of its used value": Color 4, "Resolving currentcolor"), so a keyframe of `currentcolor` follows the element's `color`.
GMARK_CSS_Status css_interp_text(const GMARK_Allocator * alloc, css_blend_op op, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b, double p, const GMARK_CSS_Value * current_color, char ** text,
    size_t * length, bool * discrete);

/// The combination of two computed values of a sizing property where one is a `calc-size()`, or (`allow_keywords`, the element's `interpolate-size: allow-keywords`, on a `sizing_property`)
/// one is a size keyword and the other a `<length-percentage>` (CSS Sizing 4, 7.3 and 7.4; css_calc_size.c). `*handled` false: the pair is not such a pair and nothing was written;
/// css_interp_text() combines it. Otherwise as css_interp_text(): the text of a `calc-size()` whose calculation the computed layer simplifies, or the discrete end (`*discrete`).
GMARK_CSS_Status css_interp_calc_size(const GMARK_Allocator * alloc, css_blend_op op, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b, double p, bool sizing_property, bool allow_keywords,
    char ** text, size_t * length, bool * discrete, bool * handled);

/// css_interp_text() for a property whose computed value is a pair (`border-top-left-radius`: "pair of computed <length-percentage> values"): a value written with one member is that pair of it
/// twice, so `20px` and `10px 30px` are combined member by member. Any other two values are css_interp_text()'s.
GMARK_CSS_Status css_interp_pair(const GMARK_Allocator * alloc, css_blend_op op, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b, double p, const GMARK_CSS_Value * current_color, char ** text,
    size_t * length, bool * discrete);

/// The combination of two values of a property whose animation type is "repeatable list" (css_anim_list.c; CSS Values 4 and CSS Gaps 1, "Interpolation of list values"): the comma-separated lists repeated to the
/// length of their least common multiple and combined item by item, the integer repeaters expanded, the values of an auto repeater combined as a list of their own. `*discrete` says that the pair
/// is not of a shape that is combined (an auto repeater in one list only, other leading or trailing values) and the result is the end that a discrete value gives. The text is released like css_interp_text()'s.
GMARK_CSS_Status css_interp_repeatable(const GMARK_Allocator * alloc, css_blend_op op, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b, double p, const GMARK_CSS_Value * current_color,
    char ** text, size_t * length, bool * discrete);

GMARK_CSS_Status css_interp_tracks(const GMARK_Allocator * alloc, css_blend_op op, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b, double p, const GMARK_CSS_Value * current_color,
    char ** text, size_t * length, bool * discrete);

/// The value a discrete animation type gives: the first below the half and the second from it on; the second for an addition or an accumulation, which replace.
GMARK_CSS_Status css_interp_discrete(const GMARK_Allocator * alloc, css_blend_op op, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b, double p, char ** text, size_t * length, bool * discrete);

/// The combination of two `font-palette` values (css_anim_interp.c; Fonts 4, "Animation type: by computed value"): the `palette-mix()` of the two palettes at the progress (clamped to [0, 1]), the palette
/// itself where the two are one, and the end value for addition and accumulation. `*text` is released like css_interp_text()'s.
GMARK_CSS_Status css_interp_palette(const GMARK_Allocator * alloc, css_blend_op op, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b, double p, char ** text, size_t * length, bool * discrete);

/// The combination of two `<transform-list>` values (css_anim_transform.c; CSS Transforms 1 and 2, "Interpolation of Transforms", "Interpolation of Matrices" and "Addition and accumulation of transform lists").
/// `*handled` is false (and nothing else is written) when either value is not a list of transform functions or `none`, or both are `none`: the generic combination applies. When it is true,
/// `*text` is the result (released like css_interp_text()'s) and `*discrete` says that the pair could not be combined (a matrix that is not invertible, or one that needs the used size of the box)
/// and the result is the end that a discrete value gives.
GMARK_CSS_Status css_interp_transform(const GMARK_Allocator * alloc, css_blend_op op, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b, double p, char ** text, size_t * length, bool * discrete,
    bool * handled);

/// `translate`, `rotate` or `scale`.
typedef enum { CSS_INDIVIDUAL_TRANSLATE, CSS_INDIVIDUAL_ROTATE, CSS_INDIVIDUAL_SCALE } css_individual;

/// The combination of two computed values of an individual transform property (css_anim_transform.c; CSS Transforms 2): `none` is the identity of the property, and both `none` stay `none`.
/// `*text` is released like css_interp_text()'s.
GMARK_CSS_Status css_interp_individual(const GMARK_Allocator * alloc, css_individual which, css_blend_op op, const GMARK_CSS_Value * a, const GMARK_CSS_Value * b, double p, char ** text,
    size_t * length, bool * discrete);

/// The properties that effects with keyframes would have animated, had their time been given: the style reports them (a resolved value says "no timeline" for them).
typedef struct {
  GMARK_CSS_Property_Id * ids;   ///< Longhands.
  size_t nids;
  char ** names;                 ///< Custom properties, NUL-terminated.
  size_t * name_lengths;
  size_t nnames;
  /* the record of the properties an animation applied (a style's `anim_applied`) also keeps, for each, the value the effects were composited over: in an after-change style, which has no
     transitions, the value of the property "in the absence of animations", which the before-change style of the next style change event is made over (css_transitions_update_with()) */
  GMARK_CSS_Value_Set ** id_under;   ///< By longhand (parallel to `ids`): the typed value (retained), or NULL. NULL for a record of untimed properties.
  char ** name_under;                ///< By custom property (parallel to `names`): the value text, NUL-terminated, or NULL.
  size_t * name_under_lengths;
  uint16_t * id_under_assumed;       ///< Parallel to `id_under`: the assumed font metrics (GMARK_CSS_Assumed_Metric) behind each value.
  uint16_t * name_under_assumed;     ///< Parallel to `name_under`.
} css_anim_untimed;

void css_anim_untimed_free(const GMARK_Allocator * alloc, css_anim_untimed * untimed);

/// The value an animation of the element composited its effects over for a property (a longhand by `id`, or `id` 0 and a custom property by `name`) in a style, serialized as the declaration
/// `property: <text>` would say it (released with gmark_css_serialize_buffer_free() and options whose allocator is `alloc`): `*text` NULL with GMARK_CSS_OK when no animation applied the property.
/// `*assumed` receives the assumed font metrics behind that value.
GMARK_CSS_Status css_computed_anim_underlying(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Property_Id id, const char * name, size_t name_length, const GMARK_Allocator * alloc, char ** text,
    size_t * length, uint16_t * assumed);

/// The before-change style of CSS Transitions 1 for a property of a running transition whose effect script replaced: "the computed values of all properties on the element as of the previous style change
/// event, except with any styles derived from declarative animations ... updated to the current time". The caller makes the element's style with its animations at the time of the event and with
/// `underlying` (the value of the property in the previous event's style without its animations) as the property's underlying value; `*out` is that style (one owner), or NULL for none.
typedef GMARK_CSS_Status (*css_before_change_fn)(void * user, GMARK_CSS_Property_Id id, const char * name, size_t name_length, const char * underlying, size_t underlying_length,
    uint16_t underlying_assumed, GMARK_CSS_Computed_Style ** out);

/// gmark_css_transitions_update() with the before-change style of a replaced transition's property made by `before_change` (NULL: the value of the property in `before`, which has no
/// animation of the current time).
GMARK_CSS_Status css_transitions_update_with(const GMARK_CSS_Compute_Context * context, GMARK_CSS_Transition_Set * set, const GMARK_CSS_Computed_Style * before,
    const GMARK_CSS_Computed_Style * after, double time_ms, css_before_change_fn before_change, void * user, GMARK_CSS_Transition_Update * out);

/**
 * Sample the animations of one element. `base` is the block of the cascade's winners. If an effect applies, `*animated` is a new block (the caller's) that is `base` with the
 * animated values declared after it; else NULL. `untimed` (may be NULL) collects the properties of the effects whose time the caller did not give. `failure` (may be NULL) receives the
 * result of the compute that failed, so that the style's result can say what it lacked.
 * GMARK_CSS_OK, or the status of a compute, the allocator or a callback.
 */
/// What the sampler needs of the cascade to give `revert` in a keyframe its meaning (Cascade 5: "Rolls back the cascade to the user level"). A keyframe is declared in the animation origin;
/// the winners of the other origins are not in the block the sampler is given (`base` holds the author's), so the cascade is asked again with the declaration `name: revert` added in the
/// animation origin.
typedef struct {
  /// Cascade again with `name: revert` declared in the animation origin; `*out` is the block of the winners (the caller frees it with gmark_css_block_free()): a longhand that `name` sets and
  /// no declaration of the user or user-agent origin gives is absent from it. GMARK_CSS_OK, or the status of the cascade.
  GMARK_CSS_Status (*roll_back)(void * user, const char * name, size_t name_length, GMARK_CSS_Declaration_Block ** out);
  void * user;
} css_anim_rollback;

/// Sample the animations of an element over `base`, the winners of its cascade. `rollback` may be NULL: a `revert` in a keyframe is then read as the underlying value, as `revert-layer` is.
GMARK_CSS_Status css_anim_sample(const GMARK_CSS_Compute_Context * cc, const GMARK_CSS_Style_Options * options, GMARK_CSS_Element_Handle element,
    const GMARK_CSS_Computed_Style * parent, const GMARK_CSS_Declaration_Block * base, const css_anim_rollback * rollback, GMARK_CSS_Declaration_Block ** animated,
    css_anim_untimed * untimed, css_anim_untimed * applied, GMARK_CSS_Compute_Result * failure);

/// The combination of two computed values of a longhand given as value text (as `property: a` would say them), by `p`, as the sampler combines the ends of a keyframe interval: a pair whose
/// animation type is discrete gives `a` below 0.5 and `b` from 0.5 on, and `*discrete` says so. `color_style` (may be NULL) supplies the `color` a `currentcolor` stands for. The text is
/// released with gmark_css_serialize_buffer_free() and options whose allocator is `alloc` (NULL: the context's). GMARK_CSS_OK, GMARK_CSS_E_OOM, GMARK_CSS_E_INVALID (a text that is not a value
/// of the property), or a limit.
GMARK_CSS_Status css_blend_values_text(const GMARK_CSS_Compute_Context * cc, const GMARK_CSS_Computed_Style * color_style, GMARK_CSS_Property_Id id, const char * a, size_t an, const char * b,
    size_t bn, double p, const GMARK_Allocator * alloc, char ** text, size_t * length, bool * discrete);

/// css_blend_values_text() for a property that may be a custom one: `id` is a longhand, or 0 and `name` is the custom property's name (a registered one's values are typed values of its syntax and
/// are combined as that type says; an unregistered or universal one's are texts, which are discrete: `*discrete` is set and `a` is given below 0.5, `b` from 0.5 on).
GMARK_CSS_Status css_blend_key_text(const GMARK_CSS_Compute_Context * cc, const GMARK_CSS_Computed_Style * color_style, GMARK_CSS_Property_Id id, const char * name, size_t name_length,
    const char * a, size_t an, const char * b, size_t bn, double p, const GMARK_Allocator * alloc, char ** text, size_t * length, bool * discrete);

/// The property's animation type is `discrete` or `not animatable` in the registry: its values are not interpolated.
bool css_property_is_discrete(const GMARK_CSS_Registry * registry, GMARK_CSS_Property_Id id, bool * animatable);

/// The easing function of a serialized `transition-timing-function` item (never NULL on GMARK_CSS_OK); release with gmark_css_easing_free().
GMARK_CSS_Status css_easing_from_text(const GMARK_CSS_Registry * registry, const GMARK_Allocator * alloc, const char * text, size_t length, GMARK_CSS_Easing ** out);

/// The bytes of scratch css_transition_events_sort_by_time() needs to sort `n` events.
size_t css_transition_events_sort_bytes(size_t n);

/// Stable sort of a list of events by their scheduled event time (Web Animations 1, "Update animations and send events": "Perform a stable sort of the animation events ... Sort the events by
/// their scheduled event time"), the order they were appended in deciding between equal times. `from[i]` receives the index the event now at `i` had. It cannot fail: `scratch` is
/// css_transition_events_sort_bytes(n) bytes, suitably aligned for a pointer, and `from` has room for `n` indexes.
void css_transition_events_sort_by_time(GMARK_CSS_Transition_Events * events, size_t * from, void * scratch);

/// Sample the running transitions of an element over `base`, the winners of its cascade after the animations (`animated_block` may be that block, or NULL for `base`): each transition that
/// is undergoing at `time_ms` and whose property no animation applied (`applied`) has its current value declared in a copy of the block in `*transitioned` (the caller's); NULL if none.
GMARK_CSS_Status css_transition_sample(const GMARK_CSS_Compute_Context * cc, const GMARK_CSS_Style_Options * options, GMARK_CSS_Element_Handle element, const GMARK_CSS_Computed_Style * parent,
    const GMARK_CSS_Declaration_Block * base, const css_anim_untimed * applied, GMARK_CSS_Declaration_Block ** transitioned, GMARK_CSS_Compute_Result * failure);

#ifdef __cplusplus
}
#endif

#endif
