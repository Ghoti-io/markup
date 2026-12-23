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
 * @brief The CSSOM object model: the document, the objects and their lifetime, the outcome of a mutation (CSS Object Model).
 *
 * "CSSOM" for a C library with no script engine means the **data model and the algorithms** of the CSSOM specification as a native, reference counted, mutable
 * object graph. A script engine, Web IDL, wrapper objects, events and promises are the host binding's, and the API is shaped for one: object identity is stable,
 * every object has a user-data slot with a finalizer, the specification's exceptions are status codes, and nothing a call returns is a pointer that a later
 * mutation can invalidate.
 *
 * ## The document and its objects
 *
 * A @ref GMARK_CSSOM_Document is the unit of ownership. It holds the registry (not owned: it outlives the document), the limits, the counters (the
 * **generation**, which every mutation of any object the document owns increments, and the ids) and the caller's element and attribute interface. Declarations
 * (css_cssom_decl.h) are **objects**: created by the document, reference counted with a plain, non-atomic count (`retain` and `release`; the types are private),
 * valid for as long as anyone holds them, **including after the document handle has been released**. Everything crossing from an object to the engine side is
 * immutable and atomically counted (a typed value, a snapshot); the objects themselves are **single-writer**: all calls on objects of one document are serialized
 * by the caller, as a DOM's are, and no object has a lock. The registry, element interface and callbacks the document points at must outlive the last object.
 *
 * ## Lifetime and keep-alive
 *
 * Every object has an **internal** count (owning edges: a rule's block, a document's sheet) and an **external** count (`retain` and `release` by callers). The
 * external retain of a child adds one external hold on its parent, up the chain, released when the child's external count returns to zero: a held rule keeps its
 * sheet alive. An object is freed when both counts are zero. There is no strong cycle: a child's parent pointer is weak, and a detached subtree keeps no hold on
 * its former parent.
 *
 * gmark_cssom_object_set_user() stores the binding's wrapper. Replacing the pair runs the old finalizer first; clearing it runs it; the finalizer also runs once
 * when the object is freed, called with `(pointer, kind)`. A finalizer must not call any `gmark_cssom_*` function on the dying object. It may release and
 * `set_user` other objects and free its own memory; a mutation attempted from it, or from an observer, is refused with GMARK_CSS_E_REENTRANT. The objects of a graph that dies together are freed parent first, so the finalizer of a rule must not call into the sheet or the rule that held it: they may be gone. Counts are
 * non-atomic: `retain`, `release`, `set_user` and every finalizer run on the document's writer thread, and a binding whose collector finalizes elsewhere
 * queues the release to the writer. Every error is a GMARK_CSS_Status; nothing is communicated through a global, `errno` or a longjmp.
 *
 * ## Mutations, outcomes and exceptions
 *
 * A mutator returns GMARK_CSS_OK or the status of a failure and fills a @ref GMARK_CSSOM_Outcome. Where the specification **ignores** an operation (a value that
 * does not parse, a property that is not supported, a priority that is not `important`) the call returns GMARK_CSS_OK and the outcome says which ignore it was, so
 * that an editor can show it and a binding can discard it. Where the specification **throws**, the status is the exception's: GMARK_CSS_E_SYNTAX,
 * _HIERARCHY, _INDEX_SIZE, _INVALID_STATE, _NOT_ALLOWED, _NO_MODIFICATION, _NOT_FOUND and _SECURITY, whose DOMException names gmark_cssom_exception_name()
 * gives. GMARK_CSS_E_INVALID is a misuse of the API (a NULL or unusable argument) and is never a content error. Every mutator has the **strong guarantee**: on any
 * failure, GMARK_CSS_E_OOM and every limit included, the object, its versions and the document's counters are as they were.
 *
 * A mutation that leaves the affected declaration byte-identical changes no version and fires no notification (outcome UNCHANGED). Whether an element's `style`
 * attribute was written is a separate fact, `attribute_written` of the outcome.
 *
 * ## Determinism
 *
 * Every operation is a function of the sequence of calls, the registry and the callbacks' answers: no clock, no locale, no hardware, no address-derived value
 * (ids, order, dumps), no global state, and no allocation outside the supplied allocator. Nothing recurses on the C stack.
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_CSSOM_CORE_H
#define GHOTI_IO_GMARK_CSS_CSS_CSSOM_CORE_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/animation/timeline.h>
#include <ghoti.io/markup/css/css_animation.h>
#include <ghoti.io/markup/css/css_condition.h>
#include <ghoti.io/markup/css/css_computed.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_element.h>
#include <ghoti.io/markup/css/css_match.h>
#include <ghoti.io/markup/css/css_registry.h>
#include <ghoti.io/markup/css/css_selector.h>
#include <ghoti.io/markup/css/css_transition.h>
#include <ghoti.io/markup/css/css_value.h>
#include <ghoti.io/markup/macros.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief A document: the unit of ownership of the CSSOM objects (the struct is private). */
typedef struct GMARK_CSSOM_Document GMARK_CSSOM_Document;

/** @brief What an object is. The kind a finalizer is called with. */
typedef enum {
  GMARK_CSSOM_OBJECT_NONE = 0,
  GMARK_CSSOM_OBJECT_SHEET,             ///< A style sheet (css_cssom_sheet.h).
  GMARK_CSSOM_OBJECT_RULE,              ///< A rule (css_cssom_rule.h).
  GMARK_CSSOM_OBJECT_DECLARATION,       ///< A declaration block (css_cssom_decl.h).
  GMARK_CSSOM_OBJECT_MEDIA_LIST,        ///< A media list (css_cssom_media.h).
  GMARK_CSSOM_OBJECT_MEDIA_QUERY_LIST,  ///< A media query list (css_cssom_document.h).
  GMARK_CSSOM_OBJECT_SCOPE              ///< A tree scope (css_cssom_document.h).
} GMARK_CSSOM_Object_Kind;

/** @brief What a mutator did, besides its status. */
typedef enum {
  GMARK_CSSOM_UNCHANGED = 0,               ///< Nothing is different: the declaration was byte-identical, or there was nothing to remove.
  GMARK_CSSOM_CHANGED,                     ///< The object changed: its version moved, and one notification went out.
  GMARK_CSSOM_IGNORED_UNKNOWN_PROPERTY,    ///< The property is not one this registry knows (decided before the value is looked at).
  GMARK_CSSOM_IGNORED_INVALID_VALUE,       ///< The value is not valid for the property, or holds `!important`.
  GMARK_CSSOM_IGNORED_BAD_PRIORITY,        ///< The priority is neither empty nor `important` (ASCII case-insensitive).
  GMARK_CSSOM_IGNORED_INVALID_SELECTOR,    ///< A selector, key or media text that did not parse (css_cssom_rule.h).
  GMARK_CSSOM_IGNORED_NOT_ALLOWED_HERE     ///< The text is valid but not allowed where it was given (css_cssom_rule.h).
} GMARK_CSSOM_Outcome_Kind;

/**
 * @struct GMARK_CSSOM_Outcome
 * @brief What a mutator did. Every mutator takes a pointer to one, or NULL; it is written whatever the status.
 */
typedef struct {
  GMARK_CSSOM_Outcome_Kind kind;       ///< What happened.
  bool attribute_written;              ///< An element-owned declaration wrote the element's `style` attribute (changed or not): what a binding needs to queue the attribute's mutation record.
  GMARK_CSS_Status observer_status;    ///< GMARK_CSS_OK, or the first status an observer callback failed with; the mutation is never undone and delivery to the others continues.
  GMARK_CSS_Property_Id property;      ///< For an ignored or unsupported property, the property if the registry has it; else 0.
  const char * detail;                 ///< A static sentence saying why, or NULL.
  uint64_t generation;                 ///< The document's generation after the call.
} GMARK_CSSOM_Outcome;

/** @brief The kind of a notification (css_cssom_core.h names them; the registry of observers is css_cssom_document.h's). */
typedef enum {
  GMARK_CSSOM_EVENT_SHEET_ADDED = 1,
  GMARK_CSSOM_EVENT_SHEET_REMOVED,
  GMARK_CSSOM_EVENT_SHEET_DISABLED_CHANGED,
  GMARK_CSSOM_EVENT_SHEET_MEDIA_CHANGED,
  GMARK_CSSOM_EVENT_RULE_INSERTED,
  GMARK_CSSOM_EVENT_RULE_REMOVED,
  GMARK_CSSOM_EVENT_RULE_REPLACED,       ///< A selector, condition or descriptor text changed.
  GMARK_CSSOM_EVENT_DECLARATIONS_CHANGED,
  GMARK_CSSOM_EVENT_INLINE_STYLE_CHANGED,
  GMARK_CSSOM_EVENT_ADOPTED_CHANGED,
  GMARK_CSSOM_EVENT_IMPORT_COMPLETED,
  GMARK_CSSOM_EVENT_CONDITIONS_CHANGED
} GMARK_CSSOM_Event_Kind;

/** @brief A rule and a sheet (the structs are private; css_cssom_rule.h and css_cssom_sheet.h). */
typedef struct GMARK_CSSOM_Rule GMARK_CSSOM_Rule;
typedef struct GMARK_CSSOM_Sheet GMARK_CSSOM_Sheet;

/** @brief What the import callback says when it gives no sheet. */
typedef enum {
  GMARK_CSSOM_IMPORT_LOADED = 0,    ///< (A sheet is given.)
  GMARK_CSSOM_IMPORT_PENDING,       ///< The sheet will come: gmark_cssom_import_rule_complete() gives it, or NULL if it fails. The import contributes nothing until then.
  GMARK_CSSOM_IMPORT_FAILED         ///< There will be none. The import contributes nothing.
} GMARK_CSSOM_Import_Outcome;

/**
 * @struct GMARK_CSSOM_Import_Request
 * @brief What the import callback is asked: valid for the call only.
 */
typedef struct {
  size_t size;                   ///< `sizeof` this struct.
  GMARK_CSSOM_Rule * rule;       ///< The `@import` rule. Borrowed; it is **not in the sheet yet** when the call is for an `insertRule`, and must not be mutated.
  GMARK_CSSOM_Sheet * sheet;     ///< The sheet the rule is for (borrowed).
  const char * href;             ///< The `href` of the rule as CSSOM gives it (not parsed or joined to any base), NUL-terminated.
  size_t href_length;
  const char * base_url;         ///< The sheet's base URL (opaque), or NULL.
  const char * media;            ///< The rule's media query list as CSSOM serializes it ("" for none).
  const char * supports;         ///< The `supports()` condition text, or NULL for none.
  const char * layer;            ///< The layer name (the empty string for an anonymous layer), or NULL for no `layer`.
  size_t depth;                  ///< How many import callbacks are running above this one (a callback that makes the imported sheet makes its own requests inside this call).
} GMARK_CSSOM_Import_Request;

/**
 * @brief The import callback: make the sheet an `@import` asks for, or say it is pending or failed.
 *
 * On a sheet (`*sheet` not NULL) the callback has made a new one (a parse of the fetched text, with the options it wants) and **gives it to the rule**: the document attaches it
 * (single-owner: gmark_cssom_import_rule_complete()) and releases the callback's reference. A sheet that is refused (it has an owner, or would make a cycle) is released and recorded as a
 * diagnostic of the sheet. With `*sheet` NULL, `*outcome` is PENDING or FAILED. While the callback runs a mutation is GMARK_CSS_E_REENTRANT, but it may make sheets, and a sheet it makes
 * is asked for its own imports (the nesting is bounded: a request deeper than 64 is a failed import). A status other than GMARK_CSS_OK fails the call that made the request (a sheet being
 * made is dropped; an `insertRule` changes nothing), and a sheet the callback gave is released.
 */
typedef GMARK_CSS_Status (*GMARK_CSSOM_Import_Fn)(void * user, const GMARK_CSSOM_Import_Request * request, GMARK_CSSOM_Sheet ** sheet, GMARK_CSSOM_Import_Outcome * outcome);

/** @brief Bits of what an element's state says (GMARK_CSSOM_Config::element_state): the three facts the first steps of `getComputedStyle()` ask. */
#define GMARK_CSSOM_ELEMENT_CONNECTED 0x1u             ///< The element is connected.
#define GMARK_CSSOM_ELEMENT_IN_FLAT_TREE 0x2u          ///< It is part of the flat tree.
#define GMARK_CSSOM_ELEMENT_IN_RENDERED_CONTEXT 0x4u   ///< Its shadow-including root has a browsing context that has no container, or whose container is being rendered.
#define GMARK_CSSOM_ELEMENT_STATE_ALL 0x7u             ///< All three: what an absent `element_state` means.

/**
 * @struct GMARK_CSSOM_Layout_Interface
 * @brief What the consumer's layout answers for the resolved values that are used values (css_cssom_computed.h). Size-prefixed and copied; every callback is optional.
 *
 * A resolved value that CSSOM defines as the used value (a `width`, a `margin-top`, an inset, a `line-height`, a transform) is a fact about a laid out box, which this
 * library does not have. Without `used_value` such a property's resolved value is its computed value and gmark_cssom_computed_origin() says so.
 */
typedef struct {
  size_t size;      ///< `sizeof` this struct as the caller's header has it. Required.
  void * user;      ///< Passed to every callback.
  /** Whether the element (or its pseudo-element, a selector list as gmark_css_style_options says, or NULL; every callback of this interface may be given the list of a chain such as
   *  `::before::marker`, css_cssom_computed.h) is being rendered: the third fact of `getComputedStyle()`'s fifth step.
   *  Optional: without it the element counts as rendered. A failing status fails the read. */
  GMARK_CSS_Status (*is_rendered)(void * user, const void * element, const GMARK_CSS_Selector_List * pseudo, bool * rendered);
  /** The used value of a property for the element: set `*applies` false for "does not apply, use computed" (the property does not apply to the box, the element is not positioned,
   *  an inset is over-constrained, the box is not a grid container ...: the resolved value is then the computed value), else give the value in `*out`, a set the library takes (a typed
   *  value, serialized like any specified value; release with gmark_css_value_set_free() if the library does not take it, which it always does on GMARK_CSS_OK). Its lengths are
   *  **unscaled** (CSS Viewport 1: the values of `getComputedStyle()` "that are non-auto and non-percentage lengths must be unscaled"): a layout that works in zoomed lengths divides them by
   *  the element's effective zoom (gmark_css_computed_effective_zoom()) first; the library does not, since only the layout knows which numbers of a used value are lengths. Any status
   *  but GMARK_CSS_OK refuses **that property**: a read of its value (or of a shorthand that holds it, or of its origin) fails with the status, and gmark_cssom_computed_failure()
   *  names the callback and the property, never a guess; every other property of the declaration reads as it would. The refusal is kept as a value is, for as long as the declaration
   *  is current, so a layout that would answer differently moves `timeline_version` (or the tree's version). GMARK_CSS_E_OOM is not a refusal: it fails the whole read, which the next
   *  read makes again. Optional. */
  GMARK_CSS_Status (*used_value)(void * user, const void * element, const GMARK_CSS_Selector_List * pseudo, GMARK_CSS_Property_Id property, bool * applies,
      GMARK_CSS_Value_Set ** out);
  /** The current time of an animation of the element (or of its pseudo-element, a selector list, else NULL): Web Animations 1's local time of the effect, in milliseconds. `effect`
   *  (css_animation.h) says which of the element's `animation-name` list it is. With `*known` false (the default) the animation has no time here, is not sampled, and the properties its
   *  `@keyframes` set are the underlying value, which gmark_cssom_computed_origin() says (GMARK_CSSOM_ORIGIN_ABSENT_TIMELINE). A paused animation's time is the one it holds. The library
   *  reads no clock; this is the caller's fact, the way a laid out box is. Any status but GMARK_CSS_OK fails the read, and gmark_cssom_computed_failure() names `animation_time`. Optional. */
  GMARK_CSS_Status (*animation_time)(void * user, const void * element, const GMARK_CSS_Selector_List * pseudo, const GMARK_CSS_Anim_Effect * effect, double * time_ms, bool * known);
  /** A number the caller advances whenever a time `animation_time` would give, or an answer of `used_value` or `animation_progress`, could have changed (every frame, a seek, a pause,
   *  a new layout): the version of the timeline. A style computed at one
   *  version is kept for that version alone, as one computed for one version of the tree is; so a read after the clock moved without the number moving gives the old answer. Without it, a
   *  document that has `@keyframes` rules and an `animation_time` keeps no style across reads. Optional. */
  uint64_t (*timeline_version)(void * user);
  /** The running transitions of the element (or of its pseudo-element, a selector list, else NULL) and the time to take their current values at (css_transition.h; CSS Transitions 1,
   *  "Application of transitions"): the set is the caller's, borrowed for the read, and NULL (the default) means none. The current value of each running transition is declared at the
   *  transition origin of the element's style, so `getComputedStyle()` shows a transition part way through. The caller makes the sets with gmark_css_transitions_update(), whose
   *  after-change styles gmark_cssom_document_after_change_style() gives. Any status but GMARK_CSS_OK fails the read. Optional. */
  GMARK_CSS_Status (*transitions)(void * user, const void * element, const GMARK_CSS_Selector_List * pseudo, const GMARK_CSS_Transition_Set ** set, double * time_ms);
  /** A number the caller advances whenever what `transitions` would answer could have changed (a set was updated, the time moved): the version of the transitions, kept in the key of
   *  the styles computed for a read as `timeline_version` is. Without it, a document with `transitions` keeps no style across reads. Optional. */
  uint64_t (*transition_version)(void * user);
  /** The timeline of an animation whose `animation-timeline` is not `auto` (Scroll-driven Animations 1), measured: `effect->timeline_kind` says which timeline (a name, `scroll()`, `view()`; the caller finds the
   *  scroll container and the subject, which is layout) and the caller gives, in `*timeline` (animation/timeline.h: GMARK_Anim_Timeline), its kind and axis and the geometry it measures along the axis (the scroll
   *  offset, the sizes, the subject's border box, the resolved insets, and for a sticky subject, or one inside a sticky box of the same scroller, what gmark_anim_view_geometry_set_sticky() computes from those boxes). The library does the rest: the current time and the named ranges of the timeline, the attachment range of the effect
   *  (`effect->range_start` and `effect->range_end`), the animation's time in it, and the keyframes that are attached to named ranges. With `*known` false (the default: no timeline was found, or the callback is
   *  NULL) the timeline is inactive: the animation has no current time, is not sampled, and the properties its `@keyframes` set are the underlying value (GMARK_CSSOM_ORIGIN_ABSENT_TIMELINE). A timeline that exists and
   *  cannot scroll (or a view timeline with no subject) is a measurement with `scrollable` false (or `has_subject` false): it is inactive too, and an animation on it is still a `CSSAnimation`. `animation-timeline: none`
   *  is never asked: the animation has no timeline and holds its current time at zero.
   *
   *  A document with a transition tracker (css_cssom_computed.h) makes a `CSSAnimation` of every such effect and asks this callback when the effect is made and at every frame (the "stale timelines" of Scroll-driven
   *  Animations 1, "Frame Calculation Details": a timeline is read again when the frame updates them and not before, so a read of a style between a scroll and the next frame sees the timeline as it was, as
   *  `getComputedStyle()` does in the pinned text); an effect the tracker has no animation for is read through it directly. The version `timeline_version` gives covers this callback's answers. Any status but
   *  GMARK_CSS_OK fails the read, and gmark_cssom_computed_failure() names `animation_time` (the one of the two). Optional. */
  GMARK_CSS_Status (*animation_progress)(void * user, const void * element, const GMARK_CSS_Selector_List * pseudo, const GMARK_CSS_Anim_Effect * effect, GMARK_Anim_Timeline * timeline, bool * known);
} GMARK_CSSOM_Layout_Interface;

/** @brief The finalizer of a user-data pair: called with the pointer and the kind of the object that held it. It must not call any `gmark_cssom_*` function on that object. */
typedef void (*GMARK_CSSOM_Finalizer)(void * pointer, GMARK_CSSOM_Object_Kind kind);

/**
 * @struct GMARK_CSSOM_Config
 * @brief What a document is made with. Start from gmark_cssom_config_default(); a field left at 0 selects its default, and 0 never means unlimited.
 */
typedef struct {
  size_t size;                          ///< `sizeof` this struct as the caller's header has it. Required, and first so that the struct can grow.
  const GMARK_CSS_Registry * registry;  ///< The registry. Required; it outlives every object of the document. Shared documents may share it: it is read-only.
  const GMARK_Allocator * allocator;    ///< Every allocation of the objects and of the buffers they return; copied. NULL for the registry's.
  uint64_t first_generation;            ///< The generation counter starts here (default 0). A test sets it near 2^64 to reach GMARK_CSS_E_LIMIT_CSSOM.
  uint64_t first_id;                    ///< The id counters (sheets, rules, sources) start here (default 1).
  /** The caller's tree is an input of the document: a counter the caller advances on any change the element interface or the attribute binding could show.
   *  NULL: the caller calls gmark_cssom_document_tree_changed() instead, or neither, and no cache is kept across calls. */
  uint64_t (*tree_version)(void * user);
  void * tree_version_user;             ///< Passed to `tree_version`.
  bool quirks;                          ///< The document is in quirks mode: an element-owned declaration reads a unitless number as a length where the properties allow it (Quirks Mode 3.4); and, when `match_options` is NULL, the rule index's `quirks`. The rule index's `quirks` is also the mode of the presentational hints and of the absolute `font-size` keywords (css_style.h, GMARK_CSS_Style_Options::quirks).
  bool inline_trust_notifications;      ///< The caller calls gmark_cssom_inline_style_attribute_changed() when a `style` attribute changes, and the library does not compare the attribute with what it parsed.
  size_t max_live_objects;              ///< Most live objects (declarations, sheets, rules...). Default 16,777,216. One more is GMARK_CSS_E_LIMIT_CSSOM.
  size_t max_live_bytes;                ///< Most bytes the objects hold (their structs and the strings they keep), and the open batch's queue with them (its array and the copies in its events). Default 1 GiB. One more is GMARK_CSS_E_LIMIT_CSSOM; a batch that has filled the budget refuses the next mutation with nothing changed.
  size_t max_inline_styles;             ///< Most element-owned declarations alive at once. Default 1,048,576. One more is GMARK_CSS_E_LIMIT_CSSOM.
  size_t max_declarations;              ///< Most declarations in one block. Default 1,048,576, at most 2^28. One more is GMARK_CSS_E_LIMIT_DECLARATIONS.
  size_t max_input_bytes;               ///< Longest text a `cssText` set, a value or an attribute may be. Default 64 MiB. One more is GMARK_CSS_E_LIMIT_INPUT.
  size_t max_output_bytes;              ///< Most bytes one serialization writes. Default 64 MiB. One more is GMARK_CSS_E_LIMIT_OUTPUT.
  size_t max_work;                      ///< Most declarations or rules one call walks (a `cssText` set, the reload of an attribute, the parse of a sheet). Default 2^24. One more is GMARK_CSS_E_LIMIT_WORK.
  size_t max_rules;                     ///< Most rules in a sheet, at every depth. Default 1,048,576 (the parse counts every rule it makes, those it drops included). One more is GMARK_CSS_E_LIMIT_RULES.
  size_t max_rule_nesting;              ///< Deepest nesting of rules in a sheet (a rule in a rule is 2). Default 64, at most 4,096. One more is GMARK_CSS_E_LIMIT_RULE_NESTING.
  size_t max_diagnostics;               ///< Most diagnostics of a sheet's parse that are kept (the rest are counted). Default 1,024.
  size_t max_cached_text_bytes;         ///< Most bytes of rule `cssText` kept for leaf rules (a rule with no rules inside it). Default 64 MiB. Past it the entries added first are dropped; it is never an error.
  /* the document (css_cssom_document.h) */
  const GMARK_CSS_Conditions * conditions;   ///< The evaluator of media and supports conditions (retained). NULL: the document makes one of the registry's defaults.
  const GMARK_CSS_Element_Interface * element_interface;   ///< The caller's tree, for what `getComputedStyle()` computes (not owned; it outlives the document). NULL: none.
  const GMARK_CSS_Selector_Match_Options * match_options;  ///< How selectors are matched (copied). Its `html_document` and `quirks` are the ones the rule index is built with. NULL: neither (`quirks` above is then the index's).
  GMARK_CSSOM_Import_Fn import;         ///< Asked for the sheet of each `@import` (see GMARK_CSSOM_Import_Fn). NULL: the caller gives the sheets with gmark_cssom_import_rule_complete().
  void * import_user;                   ///< Passed to `import`.
  size_t max_scopes;                    ///< Most tree scopes registered with the document, its own included. Default 65,536. One more is GMARK_CSS_E_LIMIT_CSSOM.
  size_t max_adopted;                   ///< Most sheets one scope adopts, a sheet listed twice counted twice. Default 1,048,576. One more is GMARK_CSS_E_LIMIT_CSSOM.
  size_t max_media_query_lists;         ///< Most `MediaQueryList` objects alive at once. Default 1,048,576. One more is GMARK_CSS_E_LIMIT_CSSOM.
  size_t max_observers;                 ///< Most observers registered at once (gmark_cssom_document_observe()). Default 1,024. One more is GMARK_CSS_E_LIMIT_CSSOM.
  size_t max_queued_events;             ///< Most events a batch holds (gmark_cssom_document_begin_batch()). Default 1,048,576. A mutation that would queue one more is GMARK_CSS_E_LIMIT_CSSOM and changes nothing.
  /* getComputedStyle() and resolved values (css_cssom_computed.h) */
  /** The facts of the first steps of `getComputedStyle()` for an element: GMARK_CSSOM_ELEMENT_* bits. NULL: all three are true. */
  uint32_t (*element_state)(void * user, const void * element);
  void * element_state_user;            ///< Passed to `element_state`.
  const GMARK_CSSOM_Layout_Interface * layout;   ///< The consumer's layout (copied); NULL: none, and a resolved value that is a used value is the computed value.
  /** The context the computed styles are made with (css_computed.h): the environment (viewport, fonts, colors) and the limits. Borrowed: it outlives the document and every computed
   *  declaration; gmark_cssom_document_set_compute_context() replaces it. NULL: the document makes one from the registry, the default environment and `element_interface`. */
  const GMARK_CSS_Compute_Context * compute_context;
  size_t max_cached_styles;             ///< Most computed styles the document's style cache holds. Default 65,536. The oldest entry goes first; the answer never depends on the cache.
  bool computed_trust_tree_changed;     ///< The caller calls gmark_cssom_document_tree_changed() on every change of its tree (it has no `tree_version`), and styles are cached from the first read; without this and without a
                                        ///< hook, nothing is cached across reads until the first call of gmark_cssom_document_tree_changed().
  /** The environment of the compute context the document makes for itself (copied at gmark_cssom_document_new(); what it points to, such as its `user`, must outlive the document): a
   *  consumer's viewport, fonts, palette. The context is made with it **and with the registrations of the `@property` rules of the document's sheets** (gmark_cssom_document_property_rules()),
   *  which a context the caller makes cannot have, since the rules change with the sheets. Its `condition` callback is the caller's; when it is NULL (and so is `user`) the document answers
   *  `if(media())` and `if(supports())` from the conditions object it evaluates with. NULL: gmark_css_environment_default() with that answer. Ignored when `compute_context` is given. */
  const GMARK_CSS_Environment * environment;
  /* mixins (css_sheet.h): the limits of the expansion of `@apply` when a sheet of the document is compiled */
  size_t max_mixin_depth;               ///< Deepest chain of mixins applied inside one another in one sheet. Default 16, at most 256 (a larger value is 256). One more is GMARK_CSS_E_LIMIT_RULE_NESTING.
  size_t max_mixin_expansions;          ///< Most `@apply` rules expanded in one sheet, those inside a mixin's body included. Default 65,536. One more is GMARK_CSS_E_LIMIT_WORK.
} GMARK_CSSOM_Config;

/** @brief The defaults, spelled out: `size` set, the registry and allocator NULL, the counters at 0 and 1, the limits as documented. */
GMARK_API GMARK_CSSOM_Config gmark_cssom_config_default(void);

/**
 * @struct GMARK_CSSOM_Counters
 * @brief The costs the document has counted, for the tests of cost and for a caller that watches them.
 */
typedef struct {
  uint64_t inline_reads;      ///< Validations of an element-owned declaration (one per API call that reads or edits it).
  uint64_t inline_compares;   ///< Of those, the ones that compared the attribute with what the declaration last parsed or wrote (length, then bytes).
  uint64_t inline_reparses;   ///< Of those, the ones that found it different and parsed it again.
  uint64_t inline_writes;     ///< Writes of the `style` attribute through the binding.
  size_t live_objects;        ///< Objects alive (any count above zero).
  size_t live_bytes;          ///< The bytes the live objects account.
  size_t inline_styles;       ///< Element-owned declarations alive.
  size_t tree_bytes;          ///< The bytes of the syntax trees the rules hold (and the copies of the text they were read from): the part of `live_bytes` that deleting rules does not free until the last rule of a tree goes.
  uint64_t unjudgeable_preserved; ///< Declarations a parse kept as written because the library cannot judge the property (GMARK_CSS_E_UNSUPPORTED): a property with no grammar here, or a shorthand it cannot split.
  size_t cached_text_bytes;   ///< The bytes of `cssText` kept for leaf rules (also in `live_bytes`).
  uint64_t cache_fills;       ///< Texts put in that cache.
  uint64_t cache_hits;        ///< Reads answered from it.
  uint64_t rule_inserts;      ///< Rules made by `insertRule` and `appendRule` that were linked (with the rules inside them), the work counter of the insertion cost tests.
  uint64_t snapshot_compiles;       ///< Snapshots compiled (gmark_cssom_sheet_snapshot() that did not find a current one).
  uint64_t snapshot_hits;           ///< Snapshots answered from the sheet's cache.
  uint64_t snapshot_rules_reused;   ///< Top-level rules of those compiles that were read from their own syntax tree (not changed since they were read).
  uint64_t snapshot_rules_reparsed; ///< ... and those read from the parse of their own `cssText` (changed, or with a changed rule inside, or whose syntax is not what the object model writes).
  uint64_t snapshot_rules_checked;  ///< Rules whose syntax was compared once with the syntax of their serialization to decide which of the two to read.
  uint64_t index_builds;            ///< Rule indexes built (gmark_cssom_document_index() that did not find a current one).
  uint64_t index_hits;              ///< Asks answered with the index that was current.
  uint64_t index_sheets_added;      ///< Sheets (snapshots, imports included) put into an index, over all builds.
  uint64_t index_records_rebuilt;   ///< Records of the indexes built, over all builds: the work of a rebuild.
  uint64_t index_key_sheets;        ///< Listed sheets (owner and adopted, those of other documents left out) looked at to decide whether the cached index is current, over all asks.
  uint64_t import_requests;         ///< Times the import callback was called.
  uint64_t import_refused;          ///< Sheets the callback gave that were refused (owned, a cycle), and requests refused for their nesting.
  uint64_t mql_evaluations;         ///< Media query lists evaluated by an environment change or a `matches` that found its answer stale.
  uint64_t mql_notifications;       ///< Listener calls made because an answer changed.
  uint64_t events_delivered;        ///< Events handed to the observers (an event with no observer is not built, and is not counted).
  uint64_t event_calls;             ///< Calls of observer functions.
  uint64_t events_degraded;         ///< Events whose affected-set summary could not be made (an allocation failed after the mutation was complete): delivered with `summary_complete` false.
  uint64_t events_lost;             ///< Events that could not be queued in a batch although room was reserved. Always 0; a test asserts it.
  size_t live_scopes;               ///< Tree scopes registered with the document, its own included.
  uint64_t computed_computes;       ///< Styles computed for `getComputedStyle()` (gmark_css_style_compute() calls): the chain of depth d costs d for the first read and none for the next.
  uint64_t computed_cache_hits;     ///< Styles answered from the style cache.
  uint64_t computed_cache_evictions;///< Styles the cache dropped to stay within `max_cached_styles`.
  uint64_t computed_refreshes;      ///< Computed declarations whose declarations were made again (a first read, or a read after the document or the tree moved).
  uint64_t computed_layout_calls;   ///< Calls of the layout interface's `used_value`.
  size_t cached_styles;             ///< Styles in the cache now.
  uint64_t property_collects;       ///< Index builds that read the `@property` rules of the sheets (those of a document with no rule that can hold one read none and count none).
  uint64_t property_context_rebuilds; ///< Compute contexts the document made and dropped because the registrations of its `@property` rules changed (a sheet with a rule inserted, removed, disabled, or its rules edited). A document with no `@property` rule counts none.
  size_t property_registrations;    ///< Custom properties the `@property` rules of the sheets register now (as of the last index build).
  size_t property_diagnostics;      ///< Rules and descriptors of those sheets that were ignored or replaced, as css_at_property.h reports them (as of the last index build).
  size_t property_unapplied;        ///< Of `property_registrations`, the ones not applied because GMARK_CSSOM_Config::compute_context (or gmark_cssom_document_set_compute_context()) supplies the context: the caller's keeps its own registrations.
  uint64_t computed_version_digests;///< Custom property values and nodes of their maps digested by gmark_cssom_document_computed_style_version(): each once, however many styles inherit it.
  uint64_t computed_version_hashes; ///< Styles gmark_cssom_document_computed_style_version() hashed: one for each element and pseudo-element asked about in each state of the document, however often it is asked.
  uint64_t computed_version_values; ///< Values of properties gmark_cssom_document_computed_style_version() digested: each value object once, however many styles share it.
  uint64_t computed_pseudo_probes;  ///< Walks of the rules gmark_cssom_document_pseudo_element_declared() made: for `::before`, `::after`, `::first-line` and `::first-letter` one for each element in each state of the document.
  uint64_t svg_reference_steps;     ///< Elements gmark_cssom_document_svg_shape() walked to find what a url() refers to: to the top of a tree, and through a tree to list its ids.
  uint64_t transition_entry_steps;  ///< Entries and index slots a transition tracker looked at to find what it holds of an element: a few for each question, however many elements it holds.
} GMARK_CSSOM_Counters;

/**
 * @brief Make a document.
 *
 * @param config The config. Not NULL; `size` and `registry` are required.
 * @param out Receives the document; written only on success. Not NULL. Release it with gmark_cssom_document_release().
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL argument, a missing registry, a `size` that is too small); GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_new(const GMARK_CSSOM_Config * config, GMARK_CSSOM_Document ** out);

/**
 * @brief End the caller's handle on a document.
 *
 * Observers are dropped and the document's own references are released, but **objects that anyone still holds stay valid and readable**: the document's core
 * (its allocator, registry pointer, limits and counters) is alive until the last of them is released. A mutation through such an object acts on a graph that no
 * document evaluates, and a call that needs the document (gmark_cssom_inline_style()) is GMARK_CSS_E_INVALID. NULL is ignored.
 */
GMARK_API void gmark_cssom_document_release(GMARK_CSSOM_Document * document);

/** @brief The document's generation: it increases by one with every mutation of any object the document owns that changed something. @return 0 for NULL. */
GMARK_API uint64_t gmark_cssom_document_generation(const GMARK_CSSOM_Document * document);

/**
 * @brief Replace the compute context (a resize that changes the environment of the computed values, a new color scheme).
 *
 * The style cache and the styles that computed declarations hold are dropped (they belong to the context they were made with, which the caller may free after this call), and every
 * computed declaration reads its values again on its next call. NULL: back to the context the document makes itself. GMARK_CSS_E_REENTRANT from a callback of the
 * caller's tree or layout, or of an observer, that runs while a computed declaration is being read: the read holds the context. A callback may release the document handle; the read
 * finishes on what it holds, and the document's computed state goes when it ends.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_set_compute_context(GMARK_CSSOM_Document * document, const GMARK_CSS_Compute_Context * context);

/**
 * @brief Compute the document's styles for another viewport: the one size the units of the small, the large and the dynamic viewport are then relative to.
 *
 * **Two layouts of one document must not run at the same time**, in pages of different sizes or one of them on a screen: the viewport is a state of the document, and each layout sets its
 * own before it reads a style. They may take turns.
 *
 * It is for a caller that lays the document out in pages, whose viewport is known only once the page rules are read: "Viewport-percentage lengths are relative to the size of the initial
 * containing block" (CSS Values 4), which for a paged document is the page area of its first page (CSS Paged Media 3), and there all three viewports are one. The rest of the environment
 * (GMARK_CSSOM_Config::environment) and the registrations of the document's `@property` and `@function` rules stay. Media queries are not touched: their viewport is that of the conditions
 * object (gmark_cssom_document_set_conditions()).
 *
 * A change drops the styles the document kept and moves gmark_cssom_document_computed_style_document_version(), and the context of gmark_cssom_document_container_interface() is another one
 * (make the conditions object again); setting the viewport that is set does nothing.
 *
 * @param document The document.
 * @param viewport The size, in CSS pixels, copied; NULL: back to the viewports of the environment.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID for no document or a size that is not positive and finite; GMARK_CSS_E_REENTRANT as gmark_cssom_document_set_compute_context();
 *   GMARK_CSS_E_UNSUPPORTED when the document computes in a context the caller supplied whose viewports are not all this size (its environment is the caller's to replace).
 */
GMARK_API GMARK_CSS_Status gmark_cssom_document_set_viewport(GMARK_CSSOM_Document * document, const GMARK_CSS_Size * viewport);

/** @brief The caller's notice that its tree changed (a class, an attribute, a move): the caches the document keeps for elements are stale. For a caller with no `tree_version` hook. */
GMARK_API void gmark_cssom_document_tree_changed(GMARK_CSSOM_Document * document);

/**
 * @brief The caller's notice that a fact about a query container changed: its box (after a layout or a resize), its scroll state or its anchored fallback, whichever the callbacks of the container
 *   interface or GMARK_CSS_Environment::container_size would now answer differently.
 *
 * The document cannot see those facts change. A computed style that read one (an `@container` condition, a `cq*` unit) is kept until the document is told: call this after any such change, or the
 * next read can show the old answer. It drops the cached styles and computed declarations as a change of the tree does and moves gmark_cssom_document_computed_style_document_version(). Unlike
 * gmark_cssom_document_tree_changed() it says nothing about the tree, so it does not make a document that has no tree hook start caching. NULL is ignored.
 */
GMARK_API void gmark_cssom_document_containers_changed(GMARK_CSSOM_Document * document);

/**
 * @brief The caller's notice that what the callbacks of the compute context's environment (css_element.h, GMARK_CSS_Environment) answer has changed: the platform's system fonts, its system
 *   colors, its font metrics, an environment variable.
 *
 * The document cannot see those answers change, and keeps the styles it computed with them. This drops the cached styles and computed declarations and moves
 * gmark_cssom_document_computed_style_document_version(), as gmark_cssom_document_containers_changed() does, and like it says nothing about the tree. A change of the environment's own
 * fields (the viewport, the default font) is a new compute context: gmark_cssom_document_set_compute_context(). NULL is ignored.
 */
GMARK_API void gmark_cssom_document_environment_changed(GMARK_CSSOM_Document * document);

/**
 * @brief The caller's notice that an element handle is about to be freed or reused.
 *
 * Drops that element's inline-style entry: an element-owned declaration that is still held becomes **detached** from the element (it keeps what it last held and
 * calls the binding no more), and a new handle at the same address gets a declaration of its own.
 *
 * It may be called from a callback of a computed-style read (the tree, element-state and layout callbacks run inside one). The read finishes on what it holds, and the
 * element's cached styles and computed declarations are dropped when the outermost read ends. If that needs memory the call could not get, every computed declaration of the
 * document is frozen at that point, as if the handle had been released.
 */
GMARK_API void gmark_cssom_document_element_released(GMARK_CSSOM_Document * document, const void * element);

/** @brief The counters. @return GMARK_CSS_OK or GMARK_CSS_E_INVALID. */
GMARK_API GMARK_CSS_Status gmark_cssom_document_counters(const GMARK_CSSOM_Document * document, GMARK_CSSOM_Counters * out);

/** @brief The allocator the document's buffers come from (for gmark_cssom_buffer_free()). Valid for the life of the document. NULL for NULL. */
GMARK_API const GMARK_Allocator * gmark_cssom_document_allocator(const GMARK_CSSOM_Document * document);

/** @brief Release a buffer a call returned (a property value, a `cssText`, a name): the allocator is the document's. NULL is ignored. */
GMARK_API void gmark_cssom_buffer_free(const GMARK_Allocator * allocator, char * buffer);

/**
 * @brief Store the binding's wrapper in an object, with the function that releases it.
 *
 * Replacing the pair runs the old finalizer first (with the old pointer); `set_user(object, NULL, NULL)` clears it and runs it; the finalizer also runs once when the
 * object is freed. A finalizer may release and `set_user` other objects and free its own memory; it must not call a `gmark_cssom_*` function on the dying object, and a
 * mutation attempted from it is refused with GMARK_CSS_E_REENTRANT. Writer thread only.
 *
 * @param object Any CSSOM object (declaration, sheet, rule, media list, media query list). Not NULL.
 * @param pointer What to store.
 * @param finalizer Called with `pointer`, or NULL.
 * @return GMARK_CSS_OK or GMARK_CSS_E_INVALID.
 */
GMARK_API GMARK_CSS_Status gmark_cssom_object_set_user(void * object, void * pointer, GMARK_CSSOM_Finalizer finalizer);

/** @brief The pointer stored by gmark_cssom_object_set_user(); NULL if none or if the object is NULL. */
GMARK_API void * gmark_cssom_object_user(const void * object);

/** @brief What an object is; GMARK_CSSOM_OBJECT_NONE for NULL. */
GMARK_API GMARK_CSSOM_Object_Kind gmark_cssom_object_kind(const void * object);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_CSSOM_CORE_H
