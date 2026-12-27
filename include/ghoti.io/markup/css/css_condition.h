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
 * @file css_condition.h
 * @brief The conditions object: one evaluator of the conditions of CSS (media queries now; `@supports`, `@container` and `@when` as they land), and the
 *   `@custom-media` definitions.
 *
 * ## The conditions object
 *
 * A @ref GMARK_CSS_Conditions holds a copy of the media environment, the `@custom-media` definitions (sealed) and the limits. It is **immutable after
 * creation and reference counted with atomics, and holds no cache and no lock**, so any number of threads evaluate with one. All memo lives in the
 * caller's @ref GMARK_CSS_Condition_Call (or, with none, in the call). A change of environment (a resize, a scheme switch) is a **new**
 * conditions object, which is cheap, and is what a rule index is rebuilt against.
 *
 * ## Custom media (Media Queries 5, 10)
 *
 * `@custom-media --name <media-query-list> | true | false` defines a name; `(--name)` in a boolean position uses it (also `not (--name)`). A custom media
 * is true if its list evaluates to true and false otherwise; "the last one alone" of several definitions of a name counts; a cycle makes **every name
 * on it undefined** (an undefined name is `<general-enclosed>`: unknown). The cycles are found when the conditions object is made, in one pass
 * over the definitions, so a definition that a short circuit would never reach is undefined all the same. Each definition is evaluated at most once for
 * a call context, so a chain of n definitions costs O(n). With the option `custom_media` off (the behavior of every shipping browser) `(--name)` is
 * `<general-enclosed>` whatever is defined.
 *
 * A CSSOM document (css_cssom_document.h) gathers the `@custom-media` rules of its sheets itself, and the `@media` rules of its cascade ask those
 * in place of the definitions of its conditions object.
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_CONDITION_H
#define GHOTI_IO_GMARK_CSS_CSS_CONDITION_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/css/css_container.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_element.h>
#include <ghoti.io/markup/css/css_media.h>
#include <ghoti.io/markup/css/css_property.h>
#include <ghoti.io/markup/css/css_registry.h>
#include <ghoti.io/markup/css/css_selector.h>
#include <ghoti.io/markup/macros.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- custom media definitions ------------------------------------------ */

/** @brief The `@custom-media` definitions of the style sheets given to it. Mutable until the first conditions object is made from it; not shared while mutable. */
typedef struct GMARK_CSS_Condition_Defs GMARK_CSS_Condition_Defs;

/** @brief A new, empty set of definitions. `allocator` NULL for the default. */
GMARK_API GMARK_CSS_Status gmark_css_condition_defs_new(const GMARK_Allocator * allocator, GMARK_CSS_Condition_Defs ** out);

/** @brief Free the definitions (and let go of the lists they hold). Conditions objects made from them keep their own reference. NULL is ignored. */
GMARK_API void gmark_css_condition_defs_free(GMARK_CSS_Condition_Defs * defs);

/** @brief The number of definitions added (a name defined twice counts twice). */
GMARK_API size_t gmark_css_condition_defs_count(const GMARK_CSS_Condition_Defs * defs);

/**
 * @brief Add the definition of an `@custom-media` rule from its prelude: `<extension-name> [ <media-query-list> | true | false ]`.
 *
 * A prelude that does not match (no `--` name, nothing after it) is not a definition: the call returns GMARK_CSS_OK with `*added` false.
 * A later definition of a name replaces an earlier one.
 *
 * @param defs The definitions. Not NULL.
 * @param values The prelude's component values.
 * @param count Their number.
 * @param options For the parse of the list (NULL for the defaults).
 * @param added NULL, or receives whether a definition was added.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (the definitions are sealed); GMARK_CSS_E_OOM; the limits of the parse.
 */
GMARK_API GMARK_CSS_Status gmark_css_condition_defs_add_custom_media(GMARK_CSS_Condition_Defs * defs, const GMARK_CSS_Component_Value * values, size_t count,
    const GMARK_CSS_Media_Options * options, bool * added);

/** @brief gmark_css_condition_defs_add_custom_media() from text: `--narrow (max-width: 30em)`. */
GMARK_API GMARK_CSS_Status gmark_css_condition_defs_add_custom_media_text(GMARK_CSS_Condition_Defs * defs, const char * text, size_t length,
    const GMARK_CSS_Media_Options * options, bool * added);

/* ---- @supports ------------------------------------------------------------ */

/** @name Font technologies and formats
 *  Bits of GMARK_CSS_Support_Policy::font_tech (the idents of `<font-tech>`) and ::font_format (the idents of `<font-format>`).
 *  @{ */
#define GMARK_CSS_FONT_TECH_FEATURES_OPENTYPE 0x1u
#define GMARK_CSS_FONT_TECH_FEATURES_AAT 0x2u
#define GMARK_CSS_FONT_TECH_FEATURES_GRAPHITE 0x4u
#define GMARK_CSS_FONT_TECH_COLOR_COLRV0 0x8u
#define GMARK_CSS_FONT_TECH_COLOR_COLRV1 0x10u
#define GMARK_CSS_FONT_TECH_COLOR_SVG 0x20u
#define GMARK_CSS_FONT_TECH_COLOR_SBIX 0x40u
#define GMARK_CSS_FONT_TECH_COLOR_CBDT 0x80u
#define GMARK_CSS_FONT_TECH_VARIATIONS 0x100u
#define GMARK_CSS_FONT_TECH_PALETTES 0x200u
#define GMARK_CSS_FONT_TECH_INCREMENTAL 0x400u
#define GMARK_CSS_FONT_FORMAT_COLLECTION 0x1u
#define GMARK_CSS_FONT_FORMAT_EMBEDDED_OPENTYPE 0x2u
#define GMARK_CSS_FONT_FORMAT_OPENTYPE 0x4u
#define GMARK_CSS_FONT_FORMAT_SVG 0x8u
#define GMARK_CSS_FONT_FORMAT_TRUETYPE 0x10u
#define GMARK_CSS_FONT_FORMAT_WOFF 0x20u
#define GMARK_CSS_FONT_FORMAT_WOFF2 0x40u
/** @} */

/**
 * @struct GMARK_CSS_Support_Policy
 * @brief What a consumer supports that the library cannot know: the answers of `@supports`. A zeroed struct is the default: every property of the registry,
 *   no font technology, no font format, no named feature, no environment variable, every at-rule this library implements.
 */
typedef struct {
  void * user;                                                          ///< Passed to the callbacks.
  /** Narrow the properties: a renderer that does not implement `backdrop-filter` says so. NULL: every property of the registry is supported. */
  bool (*property_supported)(void * user, GMARK_CSS_Property_Id property);
  uint32_t font_tech;                                                   ///< GMARK_CSS_FONT_TECH_* the consumer can render: `font-tech()`. Zero: none (what a renderer can render is its to say; the library has no fonts to ask).
  uint32_t font_format;                                                 ///< GMARK_CSS_FONT_FORMAT_* it can load: `font-format()`. Zero: none, likewise.
  /** `named-feature(ident)`. NULL: none is supported. */
  bool (*named_feature)(void * user, const GMARK_CSS_String * name);
  /** `env(ident)`. NULL: none is supported. */
  bool (*env_variable)(void * user, const GMARK_CSS_String * name);
  /** Narrow `at-rule(@name)` (`name` without the `@`, lower case). NULL: every at-rule this library implements. */
  bool (*at_rule_supported)(void * user, const GMARK_CSS_String * name);
} GMARK_CSS_Support_Policy;

/* ---- the conditions object ---------------------------------------------- */

/** @brief The evaluator: see the file's description. */
typedef struct GMARK_CSS_Conditions GMARK_CSS_Conditions;

/** @brief What a conditions object is made of. Initialize it with gmark_css_conditions_options_default(). */
typedef struct {
  const GMARK_Allocator * allocator;            ///< NULL for the default.
  const GMARK_CSS_Media_Environment * media;    ///< The media environment (copied); NULL: gmark_css_media_environment_default(NULL).
  GMARK_CSS_Condition_Defs * defs;              ///< The `@custom-media` definitions; NULL for none. It is sealed by the call and retained.
  bool custom_media;                            ///< `(--name)` uses the definitions (the served draft). Default true; false is the browsers' behavior.
  const GMARK_CSS_Support_Policy * policy;      ///< What `@supports` is answered from (copied); NULL: the default policy.
  const GMARK_CSS_Element_Interface * element_interface; ///< The element interface `selector()` is checked against (borrowed: it must outlive the object); NULL: a selector() is checked for syntax only. It is also the tree gmark_css_conditions_evaluate_container(), gmark_css_conditions_condition_element() (its container kinds) and gmark_css_container_environment_size() walk to find a query container: without one they are GMARK_CSS_E_UNSUPPORTED. A rule index and a CSSOM document walk the tree they were given and do not need it for that, `cq*` units in the values of size features included.
  size_t max_work;                              ///< Most units of work of one evaluation. Default 2^24; one more is GMARK_CSS_E_LIMIT_WORK.
  const GMARK_CSS_Container_Interface * container; ///< What the caller knows about its containers (copied; css_container.h); NULL: no container is a size or scroll-state container, and a style query asks nothing of one.
  size_t max_container_requests;                ///< Most distinct (name, kinds) requests a call context resolves, and an index accepts. Default 4,096; one more is GMARK_CSS_E_LIMIT_CONTAINER.
} GMARK_CSS_Conditions_Options;

/** @brief The defaults, spelled out. */
GMARK_API GMARK_CSS_Conditions_Options gmark_css_conditions_options_default(void);

/**
 * @brief Make a conditions object.
 *
 * @param registry The property registry (for `@supports`); may be NULL until the supports half needs it. Not retained: it must outlive the object.
 * @param options NULL for the defaults.
 * @param out Receives the object (one owner). Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (an environment that does not pass gmark_css_media_environment_check()); GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_conditions_new(const GMARK_CSS_Registry * registry, const GMARK_CSS_Conditions_Options * options, GMARK_CSS_Conditions ** out);

/** @brief Another owner. Returns `conditions`; NULL is ignored. */
GMARK_API GMARK_CSS_Conditions * gmark_css_conditions_retain(const GMARK_CSS_Conditions * conditions);

/** @brief One owner fewer; the last frees the object. NULL is ignored. */
GMARK_API void gmark_css_conditions_free(const GMARK_CSS_Conditions * conditions);

/** @brief The media environment the object evaluates against (a copy; valid for the object's life). */
GMARK_API const GMARK_CSS_Media_Environment * gmark_css_conditions_media_environment(const GMARK_CSS_Conditions * conditions);

/**
 * @brief The options an object was made with, as it uses them: to make another like it with one thing changed (another media environment, another container interface).
 *
 * Every default is spelled out: `max_work` and `max_container_requests` are never 0, `allocator`, `media`, `defs` and `policy` are never NULL (a zeroed policy and an empty set of definitions are
 * what NULL gives gmark_css_conditions_new()), and `container` is NULL when the object has no container interface. The pointers `allocator`, `media`, `defs`, `policy` and `container` are the
 * object's own copies, borrowed and valid for its life; gmark_css_conditions_new() copies or retains what they point to, so a new object does not depend on this one. `element_interface` and the
 * `user` pointers and callbacks inside `policy` and `container` are the caller's, as they were given. A container interface of an older build is reported with the size of this one, the callbacks
 * it did not have NULL.
 *
 * @param conditions The object. Not NULL.
 * @param out Receives the options. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID.
 */
GMARK_API GMARK_CSS_Status gmark_css_conditions_options(const GMARK_CSS_Conditions * conditions, GMARK_CSS_Conditions_Options * out);

/** @brief The number of custom media names that a cycle makes undefined. */
GMARK_API size_t gmark_css_conditions_cycle_count(const GMARK_CSS_Conditions * conditions);

/** @brief The `index`th name on a cycle (as written, `--a`), in the order of the definitions; NULL past the end. Valid for the object's life. */
GMARK_API const char * gmark_css_conditions_cycle_name(const GMARK_CSS_Conditions * conditions, size_t index);

/**
 * @struct GMARK_CSS_Condition_Call
 * @brief The caller's context of a run of evaluations: the memo of the custom media, and the counters. Zero it (or use gmark_css_condition_call_init()) before
 *   the first use, release it with gmark_css_condition_call_free(). One call is used by one thread at a time; any number of calls may use one conditions object.
 *
 * Keeping one across the evaluations of a sheet (as the rule index does) evaluates each custom media once for the whole run.
 */
typedef struct {
  size_t work;               ///< Units of work done by the last evaluation (the limit counts these).
  size_t node_visits;        ///< Condition nodes visited, over all evaluations of the call.
  size_t defs_evaluated;     ///< Custom media definitions evaluated, over all evaluations of the call.
  size_t memo_hits;          ///< Uses of a custom media answered from the memo.
  size_t container_steps;    ///< Ancestors visited looking for a query container, over all resolutions of the call.
  size_t container_hits;     ///< Resolutions answered from the container cache.
  size_t container_requests; ///< Distinct (name, kinds) requests the call has resolved.
  size_t container_evaluations; ///< Container conditions evaluated against a container (not answered from the memo).
  size_t declarations_parsed; ///< Supports declarations parsed with the property parser, over all evaluations of the call.
  size_t declaration_hits;   ///< Supports declarations answered from the memo of the evaluation (a declaration that a condition repeats is parsed once).
  const char * detail;       ///< After GMARK_CSS_E_UNSUPPORTED: a static sentence naming what is missing (the unit, the callback).
  GMARK_CSS_Span where;      ///< After a failure: the span of the node it was reached at.
  struct GMARK_CSS_Condition_Call_Internal * internal; ///< Private.
  /** The font metrics a media feature's value was answered from without the media environment's callbacks, over all evaluations of the call (GMARK_CSS_Assumed_Metric, css_computed.h): a
   *  `(min-width: 40ex)` with no `font_metric`, or one that declined, adds GMARK_CSS_ASSUMED_EX; an `lh` with no `normal_line_height`, GMARK_CSS_ASSUMED_LH. A memoized custom media added its bits
   *  when it was evaluated. A caller that must not decide on a guess reads it after matchMedia() or an evaluation; 0 when none was assumed. gmark_css_condition_call_reset() keeps it, as it keeps the counters; set it to 0 to start again. Container conditions report theirs per element
   *  (GMARK_CSS_Container_Read::assumed). */
  uint32_t media_assumed;
} GMARK_CSS_Condition_Call;

/** @brief Zero a call. */
GMARK_API void gmark_css_condition_call_init(GMARK_CSS_Condition_Call * call);

/** @brief Release a call's memo and reset it. Safe on NULL and on a zeroed call. */
GMARK_API void gmark_css_condition_call_free(GMARK_CSS_Condition_Call * call);

/** @brief Forget the container cache and the memo of the call, keeping its buffers and the counters: do this when the tree, a computed style or a size has changed. The container-query dependency report below is forgotten with them. Safe on NULL. */
GMARK_API void gmark_css_condition_call_reset(GMARK_CSS_Condition_Call * call);

/* ---- what an element read of its containers --------------------------------------------------------------- */

/**
 * @name The kinds of read
 * The bits of GMARK_CSS_Container_Read::kinds, kept apart because each has its own trigger: **a size change** of a container makes stale the elements that read its SIZE and its UNIT; a **scroll
 * change** (its scroll-state: stuck, snapped, scrollable, scrolled) those that read its SCROLL_STATE; a **change of its computed style** those that read its STYLE; a change of the position-try
 * fallback applied to an anchored container those that read it ANCHORED.
 * @{
 */
#define GMARK_CSS_CONTAINER_READ_SIZE 0x1u         ///< A size feature of an `@container` condition (`width`, `inline-size`, `aspect-ratio` ...), or of a `container()` condition of a function body.
#define GMARK_CSS_CONTAINER_READ_SCROLL_STATE 0x2u ///< A `scroll-state()` feature.
/** The container's computed style: a `style()` feature (with a CSS-wide keyword also its inheritance parent's), and a size feature whose answer depends on that style: one with a substitution
 *  function in a value (an `attr()` reads the container's attributes, so a change of one is a change of this kind; an `inherit()` reads the container's parent's style, a line of its own), a logical one (`inline-size`, `block-size`: the writing mode), or a value in a unit of the container's own font, line height or writing mode (`em`, `lh`, `vi`, `cqi`, ...).
 *  **A root-relative unit** in a condition (`rem`, `rex`, `rch`, `rcap`, `ric`, `rlh`, in a size feature or in what a `style()` computes) reads the root element's style: a line of its own whose
 *  `container` is the root element, whether or not that element is a query container, with this kind. */
#define GMARK_CSS_CONTAINER_READ_STYLE 0x4u
#define GMARK_CSS_CONTAINER_READ_UNIT 0x8u         ///< A `cq*` unit that resolved to a length for the element (also one in a size feature's value, which reads the container's own query container).
#define GMARK_CSS_CONTAINER_READ_ANCHORED 0x10u    ///< An `anchored()` feature.
/** The element asked the container interface's `box_contains` (css_container.h) whether this candidate's box contains its boxes, whatever the answer: a change of the box tree that changes that
 *  answer makes it stale. A candidate that was refused has this kind alone. */
#define GMARK_CSS_CONTAINER_READ_BOX_TREE 0x40u
#define GMARK_CSS_CONTAINER_READ_ALL 0x5fu         ///< Every kind above.
/** With the kinds that were asked for: the read is of a container the library could not name, so `container` is NULL, and the element is stale after a change of *any* container of these kinds. It
 *  stands for a callback of the caller (the environment's `container_size`, `condition`) that answered a container question without the library's answer (gmark_css_container_environment_size(),
 *  gmark_css_conditions_condition_element()), which is the one place the library cannot see what was read. */
#define GMARK_CSS_CONTAINER_READ_UNNAMED 0x20u
/** @} */

/**
 * @struct GMARK_CSS_Container_Read
 * @brief One line of the report: an element (or a pseudo-element of it) read a container, in the ways `kinds` says. Size-prefixed: set `size` to `sizeof` before the call.
 */
typedef struct {
  size_t size;                               ///< `sizeof` this struct as the caller's header has it; the call fills the fields that size covers.
  GMARK_CSS_Element_Handle element;          ///< The element whose style was computed (for a pseudo-element, the element it belongs to).
  const GMARK_CSS_Selector_List * pseudo;    ///< NULL for the element's own style, else the pointer the caller gave as GMARK_CSS_Style_Options::pseudo for that style: an identity to compare (the library keeps it
                                             ///< and never reads it again, so it is valid to compare, not to dereference, once the caller has freed the list).
  GMARK_CSS_Element_Handle container;        ///< The element of the query container it read; NULL with GMARK_CSS_CONTAINER_READ_UNNAMED.
  GMARK_CSS_Container_Pseudo container_pseudo; ///< Which box of `container` is the container (css_container.h): the element, or its `::details-content`.
  uint32_t kinds;                            ///< GMARK_CSS_CONTAINER_READ_* of what it read of that container (one line for each element, pseudo-element and container, its kinds joined).
  /** GMARK_CSS_Assumed_Metric bits (css_computed.h): the font metrics that nothing measured behind the answers of the `@container` conditions this element asked of this container, whether they
   *  held or not: a `width > 40ex` with no `font_metric`, an `lh` of `normal`, a `style()` or a `var()` that read a marked value. 0: none. Joined over the line, as `kinds` is. */
  uint32_t assumed;
} GMARK_CSS_Container_Read;

/**
 * @brief Ask a call to keep the container-query dependency report (or stop keeping it).
 *
 * After a layout engine has laid out a query container's box, the style of the elements inside depends on it: "when a size changes, make a new call (or reset)" would leave only the
 * recomputation of *every* element. The report says which elements need recomputing instead. With tracking on, every style computation that is given this call as its
 * GMARK_CSS_Style_Options::container_call (and every gmark_css_rules_collect() given it as GMARK_CSS_Rules_Collect_Options::call) records, for the element and pseudo-element it computes, **which
 * container it read, and how** (GMARK_CSS_CONTAINER_READ_*). Nothing is allocated, and nothing is recorded, until this is called, and no struct of this header changes: a caller that does not ask pays nothing.
 *
 * **What is a read.** The report may over-report and never under-reports.
 * - A container condition reads the container it selects (its nearest eligible ancestor, or for a pseudo-element its originating element too) **whether it matched or not**: a failed
 *   `@container (min-width: 400px)` depends on the size exactly as a true one. It is recorded where the container is read, so an element answered from the call's memo is in the report too.
 *   A condition that selects no container (no ancestor qualifies, an unknown feature) reads none: a container appearing or disappearing is a change of `container-type` or `container-name`, which
 *   is ordinary style invalidation and not this report. A rule whose selector did not match the element is not evaluated for it, and reads nothing.
 * - A `cq*` unit is a read of the element where it **resolves to a length**: in a standard property, or in a custom property registered with a `<length>` syntax. An unregistered custom
 *   property keeps its tokens, so the elements that substitute it are the ones that read; an element that inherits an already computed length reads nothing (it is recomputed when its
 *   parent's style changes, which is the caller's tree-order pass). A unit that falls back to the small viewport because no container qualifies reads none.
 * - A pseudo-element is reported on the element it belongs to, once for each pseudo-element, keyed by `pseudo`; `::slotted()` and `::part()` find their containers up the flat tree
 *   (the element interface's `inheritance_parent`), as the resolution of the container does.
 * - A container that is a pseudo-element is named by `container` and `container_pseudo`: a read of the `::details-content` of a `details` and one of the `details` are two lines, and a
 *   change of one makes the readers of that one stale. The contents of a `details` inherit from its `::details-content`, so when its style changes the caller's tree-order pass recomputes
 *   them whatever they read, and the slot's own reads (a line with `element` the `details` and `pseudo` the selector it was computed with) say when to make it again.
 *
 * **The order is the caller's.** An element inside a container whose own style depends on a second container is reached because the caller recomputes in tree order: compute an element
 * when it is in the report for a container that changed, or when its inheritance parent's computed style changed. The library keeps no such order, and the report has none: it is a **set**, and
 * its lines come out in the order they were first made, which depends on the order of the computations; the same snapshot of the tree gives the same set whatever the order and the thread.
 *
 * **Reset.** gmark_css_condition_call_reset() forgets the report with the memo. A caller that recomputes only the reported elements after a reset therefore reads the report after
 * the recomputation and replaces, in its own map, the lines of exactly the elements it recomputed (the report then holds nothing else).
 *
 * **The callbacks.** The environment's `container_size` and `condition` callbacks are the caller's. A callback that answers through gmark_css_container_environment_size() and
 * gmark_css_conditions_condition_element() is attributed to the element being computed by the thread's open computation, with no call needed: pass `NULL` for `call` there if the callback has none.
 * A callback that does not is detected by counting and the element is reported with GMARK_CSS_CONTAINER_READ_UNNAMED.
 *
 * **Memory.** A read that cannot be kept (GMARK_CSS_E_OOM) fails the style computation it was made in, and leaves the report incomplete: the accessors below return GMARK_CSS_E_OOM until the call is reset.
 *
 * @param conditions The conditions object the call is used with. Not NULL.
 * @param call The call. Not NULL. Turning tracking off frees the report.
 * @param track Whether to keep the report.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_condition_call_track_reads(const GMARK_CSS_Conditions * conditions, GMARK_CSS_Condition_Call * call, bool track);

/** @brief How many lines the report has. GMARK_CSS_E_INVALID: the call does not track; GMARK_CSS_E_OOM: the report is incomplete (see gmark_css_condition_call_track_reads()). */
GMARK_API GMARK_CSS_Status gmark_css_condition_call_read_count(const GMARK_CSS_Condition_Call * call, size_t * count);

/** @brief The `index`th line of the report, in the order the lines were first made; GMARK_CSS_E_INVALID past the end or for a call that does not track; GMARK_CSS_E_OOM for an incomplete report. `out->size` must be set. */
GMARK_API GMARK_CSS_Status gmark_css_condition_call_read(const GMARK_CSS_Condition_Call * call, size_t index, GMARK_CSS_Container_Read * out);

/**
 * @brief The lines of the elements that must be recomputed after a change of the container `container` (or, with `container_pseudo`, of that pseudo-element of it): those that read it in a way
 *   `kinds` names (GMARK_CSS_CONTAINER_READ_*), and, always, those with
 *   GMARK_CSS_CONTAINER_READ_UNNAMED in one of those kinds, which read some container nobody can name.
 *
 * Calls `visit` for each such line until it returns false. Same errors as gmark_css_condition_call_read().
 */
GMARK_API GMARK_CSS_Status gmark_css_condition_call_visit_readers(const GMARK_CSS_Condition_Call * call, GMARK_CSS_Element_Handle container, GMARK_CSS_Container_Pseudo container_pseudo,
    uint32_t kinds, bool (*visit)(void * user, const GMARK_CSS_Container_Read * read), void * user);

/**
 * @brief Whether a media query list is true: some query of it is true; unknown is false (Media Queries 4, 3.1). The empty list is true.
 *
 * @param conditions The evaluator. Not NULL.
 * @param list The list. Not NULL.
 * @param call NULL, or the caller's context.
 * @param matches Receives the answer; written only on success. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_UNSUPPORTED (a unit that needs a font metric the environment lacks; `call->detail` names it);
 *   GMARK_CSS_E_LIMIT_WORK; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_conditions_matches_list(const GMARK_CSS_Conditions * conditions, const GMARK_CSS_Media_List * list,
    GMARK_CSS_Condition_Call * call, bool * matches);

/** @brief The three-valued answer for query `index` of the list (before unknown becomes false): see gmark_css_conditions_matches_list(). */
GMARK_API GMARK_CSS_Status gmark_css_conditions_evaluate_query(const GMARK_CSS_Conditions * conditions, const GMARK_CSS_Media_List * list, size_t index,
    GMARK_CSS_Condition_Call * call, GMARK_CSS_Tristate * result);

/**
 * @brief `matchMedia(text).matches`: parse a media query list from text and evaluate it.
 *
 * @param text UTF-8. NULL only with a `length` of 0.
 * @param length Its length.
 * @param call NULL, or the caller's context.
 * @param matches Receives the answer. Not NULL.
 * @return As gmark_css_conditions_matches_list(), and the limits of the parse.
 */
GMARK_API GMARK_CSS_Status gmark_css_conditions_matches_media(const GMARK_CSS_Conditions * conditions, const char * text, size_t length,
    GMARK_CSS_Condition_Call * call, bool * matches);

/** @brief A parsed `<supports-condition>`: the same immutable AST and evaluator as a media query list (one condition). Free it with gmark_css_media_list_free(). */
typedef GMARK_CSS_Media_List GMARK_CSS_Supports_Condition;

/**
 * @brief Parse a `<supports-condition>`: `not`, `and`, `or`, parentheses, `(<declaration>)`, `selector()`, `font-tech()`, `font-format()`, `at-rule()`, `named-feature()`,
 *   `env()` and `<general-enclosed>` (unknown, false).
 *
 * @param bare_declaration Also accept a declaration without parentheses (`display: grid`), which is what `CSS.supports(text)` and the `supports()` of `@import` allow.
 * @return As gmark_css_media_list_parse_values(): an invalid condition is OK, replaced (the rule never applies), with a diagnostic.
 */
GMARK_API GMARK_CSS_Status gmark_css_supports_parse_values(const GMARK_CSS_Component_Value * values, size_t count, bool bare_declaration, const GMARK_CSS_Media_Options * options,
    GMARK_CSS_Supports_Condition ** out, GMARK_CSS_Media_Result * result);

/** @brief gmark_css_supports_parse_values() from text. */
GMARK_API GMARK_CSS_Status gmark_css_supports_parse(const char * text, size_t length, bool bare_declaration, const GMARK_CSS_Media_Options * options,
    GMARK_CSS_Supports_Condition ** out, GMARK_CSS_Media_Result * result);

/** @brief The three-valued answer of a parsed supports condition. @return As gmark_css_conditions_matches_list(); GMARK_CSS_E_UNSUPPORTED naming `registry` when a declaration is asked and there is none. */
GMARK_API GMARK_CSS_Status gmark_css_conditions_evaluate_supports(const GMARK_CSS_Conditions * conditions, const GMARK_CSS_Supports_Condition * condition,
    GMARK_CSS_Condition_Call * call, GMARK_CSS_Tristate * result);

/**
 * @brief A parsed `<boolean-condition>` of `@when` and `@else` (Conditional 5, 3 and 4): a boolean algebra with `media( <media-feature> )` and `supports( ... )` as leaves
 *   (and the supports functions `font-tech()`, `selector()` ... directly, as the draft's own examples write them). The same immutable AST as a media query list (one condition).
 *   Free it with gmark_css_media_list_free().
 */
typedef GMARK_CSS_Media_List GMARK_CSS_Boolean_Condition;

/**
 * @brief Parse a `<boolean-condition>`. An invalid condition is OK, replaced (the rule never applies), with a diagnostic; `<general-enclosed>` is unknown. A `media()` whose
 *   feature is known and written wrongly is false; one whose feature is unknown is unknown.
 */
GMARK_API GMARK_CSS_Status gmark_css_when_parse_values(const GMARK_CSS_Component_Value * values, size_t count, const GMARK_CSS_Media_Options * options,
    GMARK_CSS_Boolean_Condition ** out, GMARK_CSS_Media_Result * result);

/** @brief gmark_css_when_parse_values() from text. */
GMARK_API GMARK_CSS_Status gmark_css_when_parse(const char * text, size_t length, const GMARK_CSS_Media_Options * options, GMARK_CSS_Boolean_Condition ** out,
    GMARK_CSS_Media_Result * result);

/**
 * @brief The three-valued answer of a parsed boolean condition. @return As gmark_css_conditions_matches_list().
 */
GMARK_API GMARK_CSS_Status gmark_css_conditions_evaluate_boolean(const GMARK_CSS_Conditions * conditions, const GMARK_CSS_Boolean_Condition * condition,
    GMARK_CSS_Condition_Call * call, GMARK_CSS_Tristate * result);

/**
 * @brief Whether a container query list is true for an element: some condition of it is true for the container it selects. Unknown, and no container, are false.
 *
 * @param conditions The evaluator, made with an element interface (its `inheritance_parent`) and a container interface (css_container.h). Not NULL.
 * @param query The list. Not NULL.
 * @param element The element the rule's style applies to. Not NULL.
 * @param from_element Begin with the element itself, not its inheritance parent: the style is a pseudo-element's (`::before`), whose originating element is a candidate container.
 * @param call NULL, or the caller's context; the cache that makes a walk over a whole tree linear.
 * @param matches Receives the answer; written only on success. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_UNSUPPORTED (a callback the query needs is absent: `call->detail` names it, `container.size`); GMARK_CSS_E_LIMIT_WORK; GMARK_CSS_E_LIMIT_CONTAINER; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_conditions_evaluate_container(const GMARK_CSS_Conditions * conditions, const GMARK_CSS_Container_Query * query,
    GMARK_CSS_Element_Handle element, bool from_element, GMARK_CSS_Condition_Call * call, bool * matches);

/**
 * @brief The size of the query container of an element on an axis, for a container query length (the axis is physical: GMARK_CSS_Container_Axis): the shape of GMARK_CSS_Environment::container_size, with the
 *   conditions and the call context as `user`. A caller's `container_size` callback calls it, so that a `cqw` in a declaration and a `width` in a `@container` query are one fact.
 *
 * "The query container for each axis is the nearest ancestor container that accepts container size queries on that axis." Called from a `container_size` callback while the style of a
 * pseudo-element that may query its originating element is being computed, for that element, the search begins with the element itself. A container `content_box` returns false for
 * has no principal box and accepts no size queries, so the search goes on above it.
 *
 * @param conditions The evaluator, made with an element interface and a container interface. Not NULL.
 * @param call NULL, or the caller's context; after a failure its `detail` names what failed.
 * @param element The element whose style reads the unit. Not NULL.
 * @param axis The axis.
 * @param px Receives the size; written only when `*found` is true. Not NULL.
 * @param found Receives whether there is a query container for the axis; written only on GMARK_CSS_OK. False: the unit falls back to the small viewport. Not NULL.
 * @return GMARK_CSS_OK, with or without a container. Otherwise the search failed and says nothing about whether there is one: GMARK_CSS_E_INVALID (a NULL argument);
 *   GMARK_CSS_E_UNSUPPORTED (no element interface; a container qualifies and the conditions have no `content_box`); GMARK_CSS_E_LIMIT_WORK; GMARK_CSS_E_LIMIT_CONTAINER;
 *   GMARK_CSS_E_OOM; or the status a callback of the element interface or of the containers failed with.
 */
GMARK_API GMARK_CSS_Status gmark_css_container_environment_size(const GMARK_CSS_Conditions * conditions, GMARK_CSS_Condition_Call * call, GMARK_CSS_Element_Handle element,
    GMARK_CSS_Container_Axis axis, double * px, bool * found);

/**
 * @brief A filter for the tree walkers that stay filters (gmark_css_cascade_collect_layers(), gmark_css_at_property_collect()): `@media`, `@supports`, `@when` and `@else` are
 *   evaluated (the walkers say which rules of a conditional rule chain are asked about: any of these, and `@container`, may begin one, and no `@else` is asked about after a rule of its chain
 *   other than an `@container` has been accepted); `@container` and `@starting-style` are true, because the condition depends on the element (Cascade 5, 6.4.3). Pass the conditions object as the filter's `user`. An
 *   evaluation that fails is false.
 */
GMARK_API bool gmark_css_conditions_active_rule(void * conditions, const GMARK_CSS_Rule * rule);

/**
 * @brief gmark_css_conditions_active_rule() that does not hide a failure: `*applies` is the answer, and the status is GMARK_CSS_E_OOM when memory ran out evaluating (a rule that cannot be
 *   read, or whose condition cannot be judged, is GMARK_CSS_OK with `*applies` false). For a reader that has to fail rather than leave a rule out.
 */
GMARK_API GMARK_CSS_Status gmark_css_conditions_active_rule_status(void * conditions, const GMARK_CSS_Rule * rule, bool * applies);

/**
 * @brief `CSS.supports(property, value)`: whether the registry knows the property and the value is valid for it (by the parser the cascade uses, quirks off), and the policy
 *   does not narrow the property out. A custom property is supported with any value that is a `<declaration-value>` (the empty one included); the name `--` alone is none.
 */
GMARK_API GMARK_CSS_Status gmark_css_conditions_supports(const GMARK_CSS_Conditions * conditions, const char * property, const char * value, bool * result);

/** @brief `CSS.supports(conditionText)`: a bare declaration or a supports condition. Unknown is false. */
GMARK_API GMARK_CSS_Status gmark_css_conditions_supports_text(const GMARK_CSS_Conditions * conditions, const char * text, size_t length, bool * result);

/** @brief What a condition depends on, as data (the invalidation summary: what a style resolver recomputes when the environment changes). */
typedef struct {
  uint32_t environment;  ///< Bit `1 << k` for each environment aspect: 0 viewport, 1 device, 2 resolution, 3 color, 4 display, 5 input, 6 scheme, 7 preference, 8 environment, 9 extension.
  uint64_t features[2];  ///< Bit i of the pair: media feature row i is mentioned (rows 0 to 127).
  bool custom_media;     ///< Mentions a `(--name)`.
  bool unknown_features; ///< Mentions a feature the table does not list.
  uint32_t container;    ///< Of a container query list (an `@container` rule): the GMARK_CSS_CONTAINER_ASKS_* kinds of question it asks its query container, with `environment` 0 (a container's size is not the environment's). 0 for any other list.
} GMARK_CSS_Condition_Dependencies;

/** @brief The dependencies of a media query list. */
GMARK_API void gmark_css_media_list_dependencies(const GMARK_CSS_Media_List * list, GMARK_CSS_Condition_Dependencies * out);

/**
 * @brief Answer the test of an `if()` condition (the shape of GMARK_CSS_Environment::condition, for a caller whose callback has a `user` of its own):
 *   parse `text` as a media query (or, with the supports half, a supports condition) and evaluate it. Unknown, an error and a text that is not a condition
 *   are GMARK_CSS_TRI_UNKNOWN or false as the draft says (Values 5, 8.3: unknown at the top is false).
 */
GMARK_API GMARK_CSS_Tristate gmark_css_conditions_condition(const GMARK_CSS_Conditions * conditions, GMARK_CSS_Condition_Kind kind, const GMARK_CSS_String * text);

/**
 * @brief gmark_css_conditions_condition() that knows the element, so that it can answer the container kinds (GMARK_CSS_CONDITION_CONTAINER and _PSEUDO: the prelude of an `@container`
 *   rule of a custom function's body, asked for the element the function is called on), and says why when it cannot: the shape of GMARK_CSS_Environment::condition_status with the
 *   conditions object (and, with it, the call context) as the caller's `user`.
 *
 * @param call NULL, or the caller's context (the cache of container resolution).
 * @param answer Receives the answer; unknown for a text that is not a condition. Not NULL.
 * @param detail Receives, with GMARK_CSS_E_UNSUPPORTED, the name of the callback the query needed (`container.size`); NULL if not wanted.
 * @return GMARK_CSS_OK; GMARK_CSS_E_UNSUPPORTED; GMARK_CSS_E_OOM and the limits of container resolution.
 */
GMARK_API GMARK_CSS_Status gmark_css_conditions_condition_element(const GMARK_CSS_Conditions * conditions, GMARK_CSS_Condition_Kind kind, const GMARK_CSS_String * text,
    GMARK_CSS_Element_Handle element, GMARK_CSS_Condition_Call * call, GMARK_CSS_Tristate * answer, const char ** detail);

/**
 * @brief Make an environment of the computed-value layer answer `if(media(...))` through this evaluator: fills `condition` and `user`.
 *
 * The text of the callback is parsed as a media query list on each call and the parse is not cached; the text is bounded by its length. `user` is the
 * conditions object, which must outlive the environment's use. Unknown is false. `supports(...)` is answered by the supports half where it is present and
 * is GMARK_CSS_TRI_UNKNOWN until then.
 */
GMARK_API void gmark_css_conditions_environment_hook(const GMARK_CSS_Conditions * conditions, GMARK_CSS_Environment * env);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_CONDITION_H
