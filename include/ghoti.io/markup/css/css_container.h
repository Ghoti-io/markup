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
 * @file css_container.h
 * @brief Container queries (`@container`): the condition, the interface the caller supplies, and the query container of an element.
 *
 * Normative text: CSS Conditional 5 sections 5 and 6 (container queries, the size, style and scroll-state features), CSS Anchor Positioning 2 (the `anchored()` query),
 * CSS Values 4 (`cq*` units), as served 2026-10-28.
 *
 * ## What the library does and what it asks
 *
 * The library lays nothing out. A container query is a function of the **query container** of an element, and everything about the container that is not a computed style
 * is the caller's: its content box, its scroll state, the fallback applied to it. The caller gives them in a @ref GMARK_CSS_Container_Interface in the options of the
 * conditions object (css_condition.h); every callback is optional, and a query that needs one the caller did not give is GMARK_CSS_E_UNSUPPORTED naming it (`container.size`),
 * never a guess. A document without layout (a caller that supplies only `computed_style`) has no size containers: a size query is then false, because the
 * `container-type` of nothing is `size` (a style query still resolves, as any element is a style container).
 *
 * ## The query container (Conditional 5, 5.4)
 *
 * "For each element, the query container to be queried is selected from among the element's ancestor query containers that are established as a valid query container for all the
 * container features in the `<container-query>`. If the `<container-query>` contains unknown or unsupported container features, no query container will be selected for that
 * `<container-condition>`. The `<container-name>` filters the set of query containers considered to just those with a matching query container name." The ancestors are the
 * **flat tree** ancestors (the element interface's `inheritance_parent`) of the element; for a pseudo-element other than `::slotted()` and `::part()` they begin with the element
 * the pseudo-element belongs to. An element is a query container for size features if its computed `container-type` is `size` or `inline-size`, for scroll-state features if it
 * has `scroll-state`, for style features always ("by default, all elements are query containers for the purpose of container style queries"), and for a query of several kinds
 * if it is a container for each. **Container names are not tree-scoped** ("Container names are not tree-scoped names", Conditional 5, 5.2): a name matches by its identifier.
 * Where no ancestor qualifies the condition is unknown, so false at the top. Each `<container-condition>` of a comma-separated list selects its own container and the list is
 * true if any is.
 *
 * ## A pseudo-element as a query container
 *
 * A container is an element, or a pseudo-element of one that **holds elements of the document**, which is a flat-tree ancestor of them: today `::details-content`, the content slot of an
 * HTML `details`, which both browsers let be a container. A query container is therefore named by an element **and** a @ref GMARK_CSS_Container_Pseudo, in the callbacks below and in the
 * dependency report of css_condition.h. The library finds the slot itself, between a child of a `details` that its first slot does not take (every child but the first `summary`) and the
 * `details`: the element interface must give `local_name`, `namespace_uri` and, to tell the first `summary`, `previous_sibling`. A caller who models the shadow tree of `details` itself (an
 * `inheritance_parent` that is not the tree parent, an assigned slot, a shadow tree on the `details`) is left to it. The order from such a child up is the slot, then the `details`, then its
 * ancestors. A `::details-content` queries from the `details` up, and so does anything else of the `details` (the first `summary`, `::before`), never its own slot.
 *
 * Resolution is memoized in the caller's @ref GMARK_CSS_Condition_Call (css_condition.h), so that a deep chain of containers is not a quadratic walk: the container of an element
 * for a request (a name and the kinds of feature asked) is its parent's answer when the parent does not qualify, one entry for each (element, request).
 * **A call is the memo of one snapshot of the tree**: when the tree, a computed style or a size changes, make a new call (or gmark_css_condition_call_reset()).
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_CONTAINER_H
#define GHOTI_IO_GMARK_CSS_CSS_CONTAINER_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/css/css_computed.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_element.h>
#include <ghoti.io/markup/css/css_media.h>
#include <ghoti.io/markup/css/css_selector.h>
#include <ghoti.io/markup/macros.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief A parsed `<container-query-list>`: the same immutable AST as a media query list, one root for each `<container-condition>`. Free it with gmark_css_media_list_free(). */
typedef GMARK_CSS_Media_List GMARK_CSS_Container_Query;

/**
 * @brief Parse the prelude of an `@container` rule: `<container-condition>#`.
 *
 * `[ <container-name>? <container-query>? ]!` for each entry; a name only is valid and is true for a container of that name. The keywords `none`, `and`, `or`, `not` and the
 * CSS-wide keywords are not container names. **A condition that does not match the grammar makes the whole rule invalid**: the result is a list of one query that is `not all`
 * (it parses, serializes as `not all`, never matches), `result->replaced` is 1 and the result holds a diagnostic. An unknown or invalid feature (`(asdf)`, `(width == 1px)`,
 * `foo(width)`) is `<general-enclosed>`: unknown, and it selects no container. Size features are `width`, `height`, `inline-size`, `block-size`, `aspect-ratio` and `orientation`
 * in the plain, boolean and range forms, with `min-` and `max-` on the range ones.
 *
 * @return GMARK_CSS_OK (also when the rule is invalid); GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM; the limits of the parse.
 */
GMARK_API GMARK_CSS_Status gmark_css_container_parse_values(const GMARK_CSS_Component_Value * values, size_t count, const GMARK_CSS_Media_Options * options,
    GMARK_CSS_Container_Query ** out, GMARK_CSS_Media_Result * result);

/** @brief gmark_css_container_parse_values() from text. */
GMARK_API GMARK_CSS_Status gmark_css_container_parse(const char * text, size_t length, const GMARK_CSS_Media_Options * options, GMARK_CSS_Container_Query ** out,
    GMARK_CSS_Media_Result * result);

/** @brief How many `<container-condition>`s the list has (0 for an invalid rule's `not all` is 1: see gmark_css_media_list_query_replaced()). */
GMARK_API size_t gmark_css_container_query_count(const GMARK_CSS_Container_Query * query);

/** @brief The container name of the `index`th condition (NULL: none), and its length through `length`. Valid for the life of the list. */
GMARK_API const char * gmark_css_container_query_name(const GMARK_CSS_Container_Query * query, size_t index, size_t * length);

/** @name What a condition asks of its container
 *  The bits gmark_css_container_query_kinds() returns.
 *  @{ */
#define GMARK_CSS_CONTAINER_ASKS_SIZE 0x1u        ///< A size feature.
#define GMARK_CSS_CONTAINER_ASKS_STYLE 0x2u       ///< `style()`.
#define GMARK_CSS_CONTAINER_ASKS_SCROLL_STATE 0x4u ///< `scroll-state()`.
#define GMARK_CSS_CONTAINER_ASKS_ANCHORED 0x8u    ///< `anchored()`.
#define GMARK_CSS_CONTAINER_ASKS_UNKNOWN 0x10u    ///< An unknown or unsupported feature: no container is selected.
/** @} */

/** @brief The kinds of feature the `index`th condition asks of its container (GMARK_CSS_CONTAINER_ASKS_*; 0 for a name alone). */
GMARK_API uint32_t gmark_css_container_query_kinds(const GMARK_CSS_Container_Query * query, size_t index);

/* ---- the interface ---------------------------------------------------------------------------------------- */

/** @brief Which box of an element a query container is: the element's own, or a pseudo-element that holds some of its content. */
typedef enum {
  GMARK_CSS_CONTAINER_NO_PSEUDO = 0,     ///< The element itself.
  GMARK_CSS_CONTAINER_DETAILS_CONTENT,   ///< The `::details-content` of the element, an HTML `details`.
} GMARK_CSS_Container_Pseudo;

/** @brief The content box of a query container, in CSS pixels. */
typedef struct {
  double width;  ///< The width of the content box (not the border box).
  double height; ///< Its height.
} GMARK_CSS_Container_Metrics;

/** @name Physical edges and axes
 *  The bits of GMARK_CSS_Container_Scroll_State. The library maps the logical keywords of a query to these by the container's writing mode and direction.
 *  @{ */
#define GMARK_CSS_EDGE_TOP 0x1u
#define GMARK_CSS_EDGE_RIGHT 0x2u
#define GMARK_CSS_EDGE_BOTTOM 0x4u
#define GMARK_CSS_EDGE_LEFT 0x8u
#define GMARK_CSS_SNAP_AXIS_X 0x1u
#define GMARK_CSS_SNAP_AXIS_Y 0x2u
/** @} */

/** @brief The scroll state of a query container (Conditional 5, 6.3), at the last snapshot of post-layout state. */
typedef struct {
  bool sticky;            ///< The container is sticky positioned (`stuck: none` matches only a container that is).
  bool scroll_container;  ///< The container is a scroll container (`scrollable` and `scrolled` match only one that is).
  bool snap_target;       ///< The container is a snap target of its scroll container.
  uint32_t stuck;         ///< GMARK_CSS_EDGE_*: the edges it is stuck to.
  uint32_t snapped;       ///< GMARK_CSS_SNAP_AXIS_*: the axes it is snapped in.
  uint32_t scrollable;    ///< GMARK_CSS_EDGE_*: the edges past which it has scrollable overflow.
  uint32_t scrolled;      ///< GMARK_CSS_EDGE_*: the direction of its most recent relative scroll (none, or one edge).
} GMARK_CSS_Container_Scroll_State;

/**
 * @struct GMARK_CSS_Container_Interface
 * @brief What the caller knows about its containers. Size-prefixed; every callback is optional.
 *
 * Ancestors are computed before their descendants (inheritance requires it), so `computed_style` never forces a cycle: it returns the **already computed style** of an
 * element, or NULL for one that has none yet (which is then not a container). The library never asks about the element being styled. Every callback is told the container as an element and a
 * @ref GMARK_CSS_Container_Pseudo; for a pseudo-element it asks about the pseudo-element's own style and box. A caller that has no style for a pseudo-element answers NULL, and it is then
 * no container.
 *
 * ## The box tree (`box_contains`)
 *
 * CSS Conditional 5: "An ancestor element that generates a box is not an eligible container for container size queries if that box is not an ancestor box of any boxes generated by the
 * querying element." The library walks the element tree and does not have the boxes, so a caller that has a box tree answers. With the callback NULL every ancestor that is a query container
 * by its styles is eligible.
 *
 * - **When it is asked.** For each container that would otherwise be selected by a search for **size** queries: an `@container` condition that has a size feature (alone or with others), and every
 *   `cq*` unit, the ones in the values of size features included (there the querying element is the container whose condition is being read). Not for a condition of only `style()`,
 *   `scroll-state()` or `anchored()` features or of a name alone. A container it refuses is passed over and the search goes on above it; with none left the condition is unknown and a unit is the
 *   small viewport's.
 * - **The arguments.** `container` and `container_pseudo` are the candidate. `element` is the querying element; `of_pseudo` says the style is a pseudo-element's of it, and `pseudo` which one
 *   (borrowed for the call; NULL when `of_pseudo` is false, and where the library cannot name it: a caller's own gmark_css_conditions_evaluate_container() with `from_element`, and a `::details-content`
 *   that is itself a container). The candidate may be `element` itself, for a pseudo-element.
 * - **The answer.** True: the candidate's box is an ancestor box of some box the querying element (or the pseudo-element) generates. **Answer true when it generates none** (`display: none`, or
 *   not laid out yet): the library cannot tell that case from the others, and Chromium 156 and Firefox 158 answer container queries for such elements from their ancestors. Those two also keep
 *   the ancestors of a modal `dialog`, of an open popover and of `::backdrop` as their containers, although the top layer takes those boxes out of them; the library makes no exception of its
 *   own, so a caller that renders as they do answers true there, and one that follows the draft answers false.
 * - **Consistency.** It is asked again for the same pair, as often as a search reaches it, and must answer the same while the styles that were computed with the answer are kept. When the box
 *   tree changes an answer, say so as for any other change of a container: gmark_css_condition_call_reset() on a caller's own call, gmark_cssom_document_containers_changed() on a document.
 *   The dependency report names who asked (GMARK_CSS_CONTAINER_READ_BOX_TREE).
 */
typedef struct {
  size_t size;  ///< `sizeof` this struct as the caller's header has it.
  void * user;  ///< Passed to the callbacks.
  /** The computed style of an element or of its pseudo-element, from which `container-type`, `container-name`, `writing-mode`, `direction` and the custom properties are read, and against which the relative units of a size feature are resolved (its font and line height, its root's, the callbacks and viewports of the context that made it). NULL: nothing is a container. */
  const GMARK_CSS_Computed_Style * (*computed_style)(void * user, GMARK_CSS_Element_Handle element, GMARK_CSS_Container_Pseudo pseudo);
  /** The compute context the caller's styles were computed with. A style query computes the queried value in it, as a declaration of the container (a child of the container's style, so `em` is the
   *  container's font size and `var()` reads its custom properties), and compares it with the container's own computed value; a style belongs to the context that made it, so only the caller can say which.
   *  NULL: a style query that needs a computation (anything but the presence of a custom property) is GMARK_CSS_E_UNSUPPORTED naming `container.compute_context`. */
  const GMARK_CSS_Compute_Context * compute_context;
  /** The content box of a container. Returns false if it has no principal box (the size features are then unknown). NULL: a size query is GMARK_CSS_E_UNSUPPORTED naming `container.size`. */
  bool (*content_box)(void * user, GMARK_CSS_Element_Handle container, GMARK_CSS_Container_Pseudo pseudo, GMARK_CSS_Container_Metrics * out);
  /** The scroll state of a container. NULL: a scroll-state query is GMARK_CSS_E_UNSUPPORTED naming `container.scroll_state`. */
  bool (*scroll_state)(void * user, GMARK_CSS_Element_Handle container, GMARK_CSS_Container_Pseudo pseudo, GMARK_CSS_Container_Scroll_State * out);
  /** Whether the `position-try-fallbacks` option applied to an anchored container matches the value of an `anchored(fallback: value)` query (`value` is the query's
   *  text, normalized; `none` asks for no fallback applied). The position-area comparison, which depends on writing modes, is the caller's. NULL: GMARK_CSS_E_UNSUPPORTED naming `container.anchored_fallback`. */
  bool (*anchored_fallback)(void * user, GMARK_CSS_Element_Handle container, GMARK_CSS_Container_Pseudo pseudo, const GMARK_CSS_String * value, bool * matches);
  /** Whether the box of a candidate size query container is an ancestor box of the querying element's boxes ("The box tree" above). NULL: it is taken to be. */
  bool (*box_contains)(void * user, GMARK_CSS_Element_Handle container, GMARK_CSS_Container_Pseudo container_pseudo, GMARK_CSS_Element_Handle element, bool of_pseudo,
      const GMARK_CSS_Selector_List * pseudo);
} GMARK_CSS_Container_Interface;

/** @name The kinds of container a computed style makes
 *  The bits of GMARK_CSS_Container_Info::types.
 *  @{ */
#define GMARK_CSS_CONTAINER_TYPE_SIZE 0x1u
#define GMARK_CSS_CONTAINER_TYPE_INLINE_SIZE 0x2u
#define GMARK_CSS_CONTAINER_TYPE_SCROLL_STATE 0x4u
#define GMARK_CSS_CONTAINER_TYPE_ANCHORED 0x8u
/** @} */

/** @brief What a computed style says about the element as a container. */
typedef struct {
  uint32_t types;                          ///< GMARK_CSS_CONTAINER_TYPE_* of the computed `container-type` (0 for `normal`).
  size_t name_count;                       ///< The names of the computed `container-name` (0 for `none`).
  const GMARK_CSS_Computed_Style * style;  ///< The style (for gmark_css_container_info_name()).
} GMARK_CSS_Container_Info;

/**
 * @brief Read `container-type` and `container-name` from a computed style.
 *
 * @param style The style. Not NULL.
 * @param info Receives the answer. Not NULL.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (a NULL argument); GMARK_CSS_E_UNSUPPORTED (a registry without the two properties).
 */
GMARK_API GMARK_CSS_Status gmark_css_container_info(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Container_Info * info);

/** @brief The `index`th name of an info (valid for the life of the style); false past the end. */
GMARK_API bool gmark_css_container_info_name(const GMARK_CSS_Container_Info * info, size_t index, GMARK_CSS_String * name);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_CONTAINER_H
