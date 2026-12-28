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
 * @file css_element.h
 * @brief The caller's tree and the caller's environment: what computing a style needs to know that the library cannot read.
 *
 * ## The element interface
 *
 * A @ref GMARK_CSS_Element_Interface is a table of callbacks over the caller's own tree (a Markup tree through an adapter, an SVG
 * document, a browser's DOM). The library never owns, copies or walks a tree except through it. An element is an opaque
 * @ref GMARK_CSS_Element_Handle; NULL is "no element". The table's first field is its own size, so a caller built against an older
 * header passes a smaller table and one built against a newer header a larger one: a callback outside the size the caller gave is
 * the same as a NULL one.
 *
 * A callback that a computation needs and the table does not have is never worked around: the call returns GMARK_CSS_E_UNSUPPORTED
 * and the result names the callback (gmark_css_element_callback_name()).
 *
 * `flat_child` is the same flat tree walked downward: its children are exactly the elements whose inheritance parent is the element. It is optional and nothing else the library does
 * asks for it. A table without it has no flat walk: the library does not make one from `first_child` and the shadow callbacks, so a caller that needs it supplies it.
 *
 * `inheritance_parent` is a callback of its own, apart from `parent`. Inheritance does not follow the tree parent where the tree is
 * not the whole story: an SVG `<use>` clone inherits from the `<use>` element, and the elements of a shadow tree inherit through the
 * flat tree. When the table has no `inheritance_parent`, the inheritance parent is the parent.
 *
 * ## The environment
 *
 * A @ref GMARK_CSS_Environment is everything else that a computed value depends on and the document does not say: the viewport sizes
 * (small, large and dynamic), the size that `medium` is, the device pixel ratio, the color scheme, the language, the base URL, and
 * callbacks for the quantities that only a font, a layout or a color engine knows (the font-relative lengths `ex ch cap ic` and
 * their root forms, the `normal` line height, container query lengths, and colors that need conversion). **Nothing reads the
 * process, the clock or the network.** A style is a function of the declarations, the parent's style and this struct.
 *
 * The callbacks are optional. The font callbacks have substitutes: what CSS Values 4 says to assume (and, where it states no number, the
 * figures GMARK_CSS_Environment::font_metric and ::normal_line_height give) is used when one is absent or declines. A computation that needs
 * any other callback the environment lacks fails with GMARK_CSS_E_UNSUPPORTED naming what was needed (`cqw`, `sibling-index`); it never
 * returns part of a style. The color callback is not an error either: a color the library cannot compute without conversion stays what it
 * was written, flagged @ref GMARK_CSS_VFLAG_COLOR_UNRESOLVED, because this library does not convert colors (that is the `color` library's).
 *
 * Callbacks are called on the caller's thread, from inside the computation, and must not call back into the same computation.
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_ELEMENT_H
#define GHOTI_IO_GMARK_CSS_CSS_ELEMENT_H

#include <ghoti.io/markup/css/css_color.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_value.h>
#include <ghoti.io/markup/macros.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief An element of the caller's tree. Opaque to the library; NULL is none. */
typedef const void * GMARK_CSS_Element_Handle;

/** @brief A parsed selector list (css_selector.h); the `pseudo_state` callback is given the pseudo-element asked for as one. */
typedef struct GMARK_CSS_Selector_List GMARK_CSS_Selector_List;

/** @brief The direction of text, for the `direction` callback and for the logical mappings. */
typedef enum {
  GMARK_CSS_DIRECTION_LTR = 0, ///< Left to right.
  GMARK_CSS_DIRECTION_RTL      ///< Right to left.
} GMARK_CSS_Direction;

/** @name Element state flags
 *  Bits of the value the `state` callback returns: the dynamic and input pseudo-classes (Selectors 4 and 5 and the specifications that add to them) that the caller
 *  owns. Bits 0 to 25 are the first table and do not change; bits 26 to 62 are the later ones; bit 63 is not assigned.
 *  @{ */
#define GMARK_CSS_STATE_HOVER 0x1u
#define GMARK_CSS_STATE_ACTIVE 0x2u
#define GMARK_CSS_STATE_FOCUS 0x4u
#define GMARK_CSS_STATE_FOCUS_VISIBLE 0x8u
#define GMARK_CSS_STATE_FOCUS_WITHIN 0x10u
#define GMARK_CSS_STATE_TARGET 0x20u
#define GMARK_CSS_STATE_LINK 0x40u
#define GMARK_CSS_STATE_VISITED 0x80u
#define GMARK_CSS_STATE_CHECKED 0x100u
#define GMARK_CSS_STATE_INDETERMINATE 0x200u
#define GMARK_CSS_STATE_DISABLED 0x400u
#define GMARK_CSS_STATE_ENABLED 0x800u
#define GMARK_CSS_STATE_REQUIRED 0x1000u
#define GMARK_CSS_STATE_OPTIONAL 0x2000u
#define GMARK_CSS_STATE_READ_ONLY 0x4000u
#define GMARK_CSS_STATE_READ_WRITE 0x8000u
#define GMARK_CSS_STATE_PLACEHOLDER_SHOWN 0x10000u
#define GMARK_CSS_STATE_DEFAULT 0x20000u
#define GMARK_CSS_STATE_VALID 0x40000u
#define GMARK_CSS_STATE_INVALID 0x80000u
#define GMARK_CSS_STATE_IN_RANGE 0x100000u
#define GMARK_CSS_STATE_OUT_OF_RANGE 0x200000u
#define GMARK_CSS_STATE_FULLSCREEN 0x400000u
#define GMARK_CSS_STATE_MODAL 0x800000u
#define GMARK_CSS_STATE_OPEN 0x1000000u
#define GMARK_CSS_STATE_DEFINED 0x2000000u
#define GMARK_CSS_STATE_TARGET_WITHIN 0x4000000ull
#define GMARK_CSS_STATE_USER_VALID 0x8000000ull
#define GMARK_CSS_STATE_USER_INVALID 0x10000000ull
#define GMARK_CSS_STATE_AUTOFILL 0x20000000ull
#define GMARK_CSS_STATE_POPOVER_OPEN 0x40000000ull
#define GMARK_CSS_STATE_PLAYING 0x80000000ull
#define GMARK_CSS_STATE_PAUSED 0x100000000ull
#define GMARK_CSS_STATE_SEEKING 0x200000000ull
#define GMARK_CSS_STATE_BUFFERING 0x400000000ull
#define GMARK_CSS_STATE_STALLED 0x800000000ull
#define GMARK_CSS_STATE_MUTED 0x1000000000ull
#define GMARK_CSS_STATE_VOLUME_LOCKED 0x2000000000ull
#define GMARK_CSS_STATE_LOCAL_LINK 0x4000000000ull
#define GMARK_CSS_STATE_CURRENT 0x8000000000ull
#define GMARK_CSS_STATE_PAST 0x10000000000ull
#define GMARK_CSS_STATE_FUTURE 0x20000000000ull
#define GMARK_CSS_STATE_PICTURE_IN_PICTURE 0x40000000000ull
#define GMARK_CSS_STATE_UNCHECKED 0x80000000000ull
#define GMARK_CSS_STATE_BLANK 0x100000000000ull
#define GMARK_CSS_STATE_INTEREST_SOURCE 0x200000000000ull
#define GMARK_CSS_STATE_INTEREST_TARGET 0x400000000000ull
#define GMARK_CSS_STATE_ACTIVE_VIEW_TRANSITION 0x800000000000ull
#define GMARK_CSS_STATE_ANIMATED_IMAGE 0x1000000000000ull
#define GMARK_CSS_STATE_SNAPPED 0x2000000000000ull
#define GMARK_CSS_STATE_SNAPPED_X 0x4000000000000ull
#define GMARK_CSS_STATE_SNAPPED_Y 0x8000000000000ull
#define GMARK_CSS_STATE_SNAPPED_BLOCK 0x10000000000000ull
#define GMARK_CSS_STATE_SNAPPED_INLINE 0x20000000000000ull
#define GMARK_CSS_STATE_TARGET_BEFORE 0x40000000000000ull
#define GMARK_CSS_STATE_TARGET_AFTER 0x80000000000000ull
#define GMARK_CSS_STATE_TARGET_CURRENT 0x100000000000000ull
#define GMARK_CSS_STATE_NAVIGATION_SOURCE 0x200000000000000ull
#define GMARK_CSS_STATE_XR_OVERLAY 0x400000000000000ull
#define GMARK_CSS_STATE_HIGH_VALUE 0x800000000000000ull
#define GMARK_CSS_STATE_LOW_VALUE 0x1000000000000000ull
#define GMARK_CSS_STATE_OPTIMAL_VALUE 0x2000000000000000ull
#define GMARK_CSS_STATE_HAS_SLOTTED 0x4000000000000000ull
/** @} */

/** @brief The callbacks of the element interface, by number (for the errors that name one). */
typedef enum {
  GMARK_CSS_ELEMENT_CB_PARENT = 0,
  GMARK_CSS_ELEMENT_CB_INHERITANCE_PARENT,
  GMARK_CSS_ELEMENT_CB_LOCAL_NAME,
  GMARK_CSS_ELEMENT_CB_NAMESPACE_URI,
  GMARK_CSS_ELEMENT_CB_ID,
  GMARK_CSS_ELEMENT_CB_CLASS_COUNT,
  GMARK_CSS_ELEMENT_CB_CLASS_AT,
  GMARK_CSS_ELEMENT_CB_ATTRIBUTE,
  GMARK_CSS_ELEMENT_CB_PREVIOUS_SIBLING,
  GMARK_CSS_ELEMENT_CB_NEXT_SIBLING,
  GMARK_CSS_ELEMENT_CB_SIBLING_INDEX,
  GMARK_CSS_ELEMENT_CB_SIBLING_COUNT,
  GMARK_CSS_ELEMENT_CB_COMPARE_ORDER,
  GMARK_CSS_ELEMENT_CB_STATE,
  GMARK_CSS_ELEMENT_CB_LANG,
  GMARK_CSS_ELEMENT_CB_DIRECTION,
  GMARK_CSS_ELEMENT_CB_FIRST_CHILD,      ///< The first child element (selectors: `:has()` walks the descendants).
  GMARK_CSS_ELEMENT_CB_LAST_CHILD,       ///< The last child element.
  GMARK_CSS_ELEMENT_CB_CHILD_CONTENT,    ///< What an element's children hold besides elements (`:empty`).
  GMARK_CSS_ELEMENT_CB_TREE_SCOPE,       ///< The tree scope (document or shadow root) an element is in.
  GMARK_CSS_ELEMENT_CB_CONTAINING_HOST,  ///< The host of the shadow tree an element is in.
  GMARK_CSS_ELEMENT_CB_SHADOW_SCOPE,     ///< The scope of the shadow tree a host element carries.
  GMARK_CSS_ELEMENT_CB_ASSIGNED_SLOT,    ///< The slot an element is assigned to.
  GMARK_CSS_ELEMENT_CB_HAS_PART,         ///< Whether an element is a part of a host with a name (`::part()`).
  GMARK_CSS_ELEMENT_CB_CUSTOM_STATE,     ///< Whether an element has a custom state (`:state()`).
  GMARK_CSS_ELEMENT_CB_COLUMN_CELL,      ///< Whether a cell is in a column (reserved: the `||` combinator never matches here).
  GMARK_CSS_ELEMENT_CB_TOP_LAYER,        ///< Whether an element is in the top layer (`overlay`).
  GMARK_CSS_ELEMENT_CB_SUBSTANTIAL_SIBLINGS, ///< Whether an element has substantial siblings (the margin collapsing quirks of css_html_ua.h).
  GMARK_CSS_ELEMENT_CB_FLAT_CHILD, ///< `flat_child`
  GMARK_CSS_ELEMENT_CB_BACKING_STATE, ///< `backing_state`: the state of the element that backs a pseudo-element the tree does not hold (`::details-content:open`).
  GMARK_CSS_ELEMENT_CB_PSEUDO_STATE, ///< `pseudo_state`: the state of a pseudo-element that is no element (`::file-selector-button:hover`).
  GMARK_CSS_ELEMENT_CB_COUNT ///< The number of callbacks; not one.
} GMARK_CSS_Element_Callback;

/**
 * @brief An element-backed pseudo-element (CSS Pseudo-Elements 4, "Element-backed Pseudo-Elements") whose element the caller's tree does not hold, as the `backing_state` callback names it.
 *
 * Such a pseudo-element "can define itself as representing a real element (possibly one not accessible in the current tree). If it does so, all pseudo-classes and pseudo-elements not otherwise
 * disallowed ... match as they would on that real element." So a pseudo-class after it is a question about that element, which the library asks through the originating element and this name.
 */
typedef enum {
  GMARK_CSS_BACKED_NONE = 0,            ///< None; never passed to a callback.
  /** `::details-content`: the second slot of the user-agent shadow tree of an HTML `details` element (HTML, "The details and summary elements": "expected to match the '::details-content'
   *  pseudo-element"). It is a `slot` element, so it is defined; it is never focusable, open, checked, a link or a form control, and the HTML Standard makes it read-only; its flattened
   *  slotted nodes are the children of the `details` other than its first `summary` child, text included. It is hovered, active, has focus within or a target within as the element of the
   *  layout box that is the content's parent. */
  GMARK_CSS_BACKED_DETAILS_CONTENT = 1
} GMARK_CSS_Backed_Pseudo;

/**
 * @struct GMARK_CSS_Element_Interface
 * @brief The table of callbacks over the caller's tree. Zero it, then set `size` and what the tree can answer.
 *
 * Every string a callback returns must stay valid until the next call of a callback of the same table on the same thread, which is
 * long enough for the library to copy or compare it.
 */
typedef struct {
  /** `sizeof` this struct as the caller's header has it. Required, and first so that the struct can grow. */
  size_t size;
  /** Passed to every callback. */
  void * user;
  /** The tree parent, or NULL for the root. */
  GMARK_CSS_Element_Handle (*parent)(void * user, GMARK_CSS_Element_Handle element);
  /** The element that `element` inherits from, or NULL for the root of inheritance. When the table has none, the parent. */
  GMARK_CSS_Element_Handle (*inheritance_parent)(void * user, GMARK_CSS_Element_Handle element);
  /** The local name (`div`, `rect`). Returns false if the element has none. */
  bool (*local_name)(void * user, GMARK_CSS_Element_Handle element, GMARK_CSS_String * out);
  /** The namespace URI, or false for none. */
  bool (*namespace_uri)(void * user, GMARK_CSS_Element_Handle element, GMARK_CSS_String * out);
  /** The id attribute; false if none. */
  bool (*id)(void * user, GMARK_CSS_Element_Handle element, GMARK_CSS_String * out);
  /** How many classes the element has. */
  size_t (*class_count)(void * user, GMARK_CSS_Element_Handle element);
  /** The `index`th class, `index` below the count; false if there is none. */
  bool (*class_at)(void * user, GMARK_CSS_Element_Handle element, size_t index, GMARK_CSS_String * out);
  /** The value of an attribute. `ns` is NULL for no namespace. false if the element has no such attribute. */
  bool (*attribute)(void * user, GMARK_CSS_Element_Handle element, const GMARK_CSS_String * ns, const GMARK_CSS_String * name,
      GMARK_CSS_String * out);
  /** The previous sibling element, or NULL. */
  GMARK_CSS_Element_Handle (*previous_sibling)(void * user, GMARK_CSS_Element_Handle element);
  /** The next sibling element, or NULL. */
  GMARK_CSS_Element_Handle (*next_sibling)(void * user, GMARK_CSS_Element_Handle element);
  /** The element's position among its siblings, counting from 1 (`sibling-index()`). */
  size_t (*sibling_index)(void * user, GMARK_CSS_Element_Handle element);
  /** How many sibling elements it has, itself included (`sibling-count()`). */
  size_t (*sibling_count)(void * user, GMARK_CSS_Element_Handle element);
  /** Document order: negative if `a` precedes `b`, positive if it follows, 0 if they are the same element. */
  int (*compare_order)(void * user, GMARK_CSS_Element_Handle a, GMARK_CSS_Element_Handle b);
  /** The element's dynamic state: GMARK_CSS_STATE_* bits. */
  uint64_t (*state)(void * user, GMARK_CSS_Element_Handle element);
  /** The language of the element (the `lang` of it or its ancestors, resolved by the caller); false if unknown. */
  bool (*lang)(void * user, GMARK_CSS_Element_Handle element, GMARK_CSS_String * out);
  /** The directionality of the element (`:dir()`), resolved by the caller. */
  GMARK_CSS_Direction (*direction)(void * user, GMARK_CSS_Element_Handle element);
  /* ---- appended for selectors (css_match.h); a table built before them is smaller, and these are the same as NULL ---- */
  /** The first child element, or NULL. With `next_sibling` it is how `:has()` reaches the descendants and the later siblings. */
  GMARK_CSS_Element_Handle (*first_child)(void * user, GMARK_CSS_Element_Handle element);
  /** The last child element, or NULL. */
  GMARK_CSS_Element_Handle (*last_child)(void * user, GMARK_CSS_Element_Handle element);
  /** What the children of `element` hold: a bit set of GMARK_CSS_CHILD_* (`:empty`, which "ignores comments and processing instructions" and is not true of
   *  an element with a child element or with text). */
  uint32_t (*child_content)(void * user, GMARK_CSS_Element_Handle element);
  /** An opaque handle for the tree scope (the document, or a shadow root) `element` is in. Two elements are in one scope exactly when the handles are equal. */
  const void * (*tree_scope)(void * user, GMARK_CSS_Element_Handle element);
  /** The host of the shadow tree `element` is in, or NULL when it is in the document (or in no shadow tree). */
  GMARK_CSS_Element_Handle (*containing_host)(void * user, GMARK_CSS_Element_Handle element);
  /** The scope handle of the shadow tree `element` carries (it is a shadow host), or NULL. */
  const void * (*shadow_scope)(void * user, GMARK_CSS_Element_Handle element);
  /** The slot, in a shadow tree, that `element` is assigned to, or NULL. */
  GMARK_CSS_Element_Handle (*assigned_slot)(void * user, GMARK_CSS_Element_Handle element);
  /** Whether `element` is a part named `name` as seen from `host` (`::part()`): the caller resolves `part` and `exportparts` forwarding. */
  bool (*has_part)(void * user, GMARK_CSS_Element_Handle element, GMARK_CSS_Element_Handle host, const GMARK_CSS_String * name);
  /** Whether `element` has the custom state `name` (`:state()`). */
  bool (*custom_state)(void * user, GMARK_CSS_Element_Handle element, const GMARK_CSS_String * name);
  /** Reserved for a table-aware consumer (the `||` combinator and `:nth-col()`): whether `cell` is in the column `column`. The matcher in this library never
   *  calls it; those selectors never match here. */
  bool (*column_cell)(void * user, GMARK_CSS_Element_Handle column, GMARK_CSS_Element_Handle cell);
  /** Whether `element` is in the top layer (a modal dialog, a popover, a fullscreen element), which is what `overlay: auto` computes to: Positioned Layout 4 says
   *  the computed value of `overlay` is `none` unless the element is in the top layer. An element it answers true for gets the user-agent `!important` `overlay: auto` that
   *  Positioned Layout 4 adds with the element (gmark_css_style_compute() and the CSSOM computed style make it), and with it the computed `position`, `display` and `float` of an element
   *  rendered in the top layer (documentation/formats/css-computed.md, "The top layer"); answer false once removal is requested, so that the transition of
   *  `overlay`, if any, is what holds the element there, and tell the document (gmark_cssom_document_tree_changed()) when an answer changes. When the table has none, no element is. */
  bool (*top_layer)(void * user, GMARK_CSS_Element_Handle element);
  /** Which sides of `element` have a *substantial* sibling node (HTML, "Margin collapsing quirks": an element, or a text node that is not ASCII white space alone; a CDATA section counts as
   *  text, comments and processing instructions do not): a bit set of GMARK_CSS_SUBSTANTIAL_*. The siblings are the nodes under the same parent in the tree. Asked only for the quirks-mode
   *  user-agent rules of css_html_ua.h. */
  uint32_t (*substantial_siblings)(void * user, GMARK_CSS_Element_Handle element);
  /* ---- appended for the walk of the flat tree ---- */
  /**
   * The children of `element` in the flat tree, one at a time: the first when `previous` is NULL, else the one after `previous` (which a call for `element` returned); NULL at the end.
   * Elements only (text and comments are the caller's). A shadow host's are the children of its shadow root, a slot's the nodes assigned to it, else its own children (the fallback).
   *
   * There is one flat tree: these are **exactly** the elements whose `inheritance_parent` (without one, `parent`) is `element`. So an element that is in no flat tree (a child of a shadow
   * host that no slot takes, the fallback of a slot that has assigned nodes) has an inheritance parent that does not name its tree parent.
   */
  GMARK_CSS_Element_Handle (*flat_child)(void * user, GMARK_CSS_Element_Handle element, GMARK_CSS_Element_Handle previous);
  /* ---- appended for the pseudo-classes of element-backed pseudo-elements ---- */
  /**
   * The dynamic state (GMARK_CSS_STATE_* bits, as `state` gives them for an element) of the element that backs the pseudo-element `pseudo` of `element`: for GMARK_CSS_BACKED_DETAILS_CONTENT,
   * `element` is the `details` and the answer is its content slot's. A pseudo-class that follows that pseudo-element in a selector (`details::details-content:hover`,
   * `::details-content:is(:defined, :focus-within)`) asks this, not `state`; the structural pseudo-classes, `:has()`, `:scope` and the `:host` ones are invalid there. `:lang()` and `:dir()` there
   * are the originating element's (the slot's parent is the shadow root of the `details`, whose language and directionality it takes), `:heading` and `:state()` never match it. The answer is
   * the caller's: the library adds nothing to it (a `slot` is `:defined`, `:read-only` and, with slotted nodes, `:has-slotted` only if the bits say so). Absent: a selector that needs it is
   * GMARK_CSS_E_UNSUPPORTED naming `backing_state`, never the originating element's state. A change of the answer is a change of the originating element's state.
   */
  uint64_t (*backing_state)(void * user, GMARK_CSS_Element_Handle element, GMARK_CSS_Backed_Pseudo pseudo);
  /* ---- appended for the pseudo-classes of pseudo-elements ---- */
  /**
   * The dynamic state (GMARK_CSS_STATE_* bits) of a pseudo-element of `element` that is not an element of the tree: the first `links` pseudo-elements of `pseudo`, which is the pseudo-element
   * the style or the match was asked for (the list given to gmark_css_rules_collect(), gmark_css_selector_match() or GMARK_CSS_Style_Options::pseudo, or the one the library read from the text
   * a caller gave), a list of one compound of pseudo-elements; `links` is at least 1 and at most their number. Selectors 4, "Pseudo-classing Pseudo-elements": a pseudo-element followed by
   * pseudo-classes "is represented only when it is in the corresponding state", and the user action pseudo-classes (`:hover`, `:active`, `:focus`, `:focus-visible`, `:focus-within`) may
   * follow any pseudo-element; other specifications add `:disabled` and `:enabled` to `::scroll-button()` and `:current` to `::search-text`. So `::file-selector-button:hover` asks this with
   * `links` 1, and `::before::marker:hover` with 2; the state of the originating element is not the answer (a focused `input` does not make its `::file-selector-button` `:focus`, as
   * Chromium 156 and Firefox 158 answer). Not asked after `::part()` (the part is an element) or of `::details-content` (`backing_state`); asked of a pseudo-element that follows
   * `::details-content`. Hovering a pseudo-element hovers its originating element, which `state` says; the library adds nothing. Absent: a selector that needs it is GMARK_CSS_E_UNSUPPORTED
   * naming `pseudo_state`, never the originating element's state. A change of the answer is a change of the originating element's state.
   */
  uint64_t (*pseudo_state)(void * user, GMARK_CSS_Element_Handle element, const GMARK_CSS_Selector_List * pseudo, size_t links);
  /* ---- appended for `:link-to()` ---- */
  /** The base URL of the element's document (HTML, "document base URL"), against which `:link-to()` resolves an `href`, and a relative URL of its argument where the style sheet has
   *  no base of its own. false, or no callback: there is none, and only absolute URLs can match. The string is valid until the next call. */
  bool (*document_base_url)(void * user, GMARK_CSS_Element_Handle element, GMARK_CSS_String * out);
} GMARK_CSS_Element_Interface;

/** @name Which sides have a substantial sibling (the value `substantial_siblings` returns)
 *  @{ */
#define GMARK_CSS_SUBSTANTIAL_BEFORE 0x1u ///< Some previous sibling node is an element or text that is not white space.
#define GMARK_CSS_SUBSTANTIAL_AFTER 0x2u  ///< Some following sibling node is.
/** @} */

/** @name What an element's children hold (the value `child_content` returns)
 *  @{ */
#define GMARK_CSS_CHILD_TEXT 0x1u          ///< At least one text node (of any content, empty ones excepted: the caller does not report a node with no data).
#define GMARK_CSS_CHILD_TEXT_NONSPACE 0x2u ///< At least one text node with a character that is not white space (a CDATA section counts as text).
#define GMARK_CSS_CHILD_ELEMENT 0x4u       ///< At least one child element.
/** @} */

/** @brief What a call that uses the table reports. Plain data; filled whatever happens. */
typedef struct {
  GMARK_CSS_Status status;   ///< What the call returned.
  const char * message;      ///< A static description; never NULL after a call.
  const char * callback;     ///< For GMARK_CSS_E_UNSUPPORTED: the name of the callback that was needed and absent (static); else NULL.
} GMARK_CSS_Element_Result;

/** @brief The name of a callback ("parent", "inheritance_parent", ...); "unknown" for a number that is not one. Static. */
GMARK_API const char * gmark_css_element_callback_name(GMARK_CSS_Element_Callback callback);

/** @brief Whether the table has a callback: it is there, its `size` reaches the field and the field is not NULL. NULL has none. */
GMARK_API bool gmark_css_element_has(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Callback callback);

/**
 * @brief Check the table: it is there, its `size` holds at least `size` and `user`, and the callbacks named are present.
 *
 * `inheritance_parent` is satisfied by a `parent`.
 *
 * @param iface The table.
 * @param required The callbacks a computation will use; NULL with a count of 0.
 * @param count Their number.
 * @param result NULL, or filled.
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID (no table, a size too small, a number that is not a callback); GMARK_CSS_E_UNSUPPORTED (a
 *   required callback is absent; the result names the first).
 */
GMARK_API GMARK_CSS_Status gmark_css_element_check(const GMARK_CSS_Element_Interface * iface,
    const GMARK_CSS_Element_Callback * required, size_t count, GMARK_CSS_Element_Result * result);

/** @name Calling the table
 *  Each is the callback guarded: GMARK_CSS_E_UNSUPPORTED naming it when it is absent, GMARK_CSS_E_INVALID for a NULL output, GMARK_CSS_OK
 *  otherwise. The output is written only on GMARK_CSS_OK. A string output is false-valued (`*found` false, `out->data` NULL) when the
 *  element has no such thing. `result` may be NULL.
 *  @{ */
GMARK_API GMARK_CSS_Status gmark_css_element_get_parent(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    GMARK_CSS_Element_Handle * out, GMARK_CSS_Element_Result * result);
/** The inheritance parent: the `inheritance_parent` callback, else `parent`; E_UNSUPPORTED naming "parent" when the table has neither. */
GMARK_API GMARK_CSS_Status gmark_css_element_get_inheritance_parent(const GMARK_CSS_Element_Interface * iface,
    GMARK_CSS_Element_Handle element, GMARK_CSS_Element_Handle * out, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_get_local_name(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    GMARK_CSS_String * out, bool * found, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_get_namespace_uri(const GMARK_CSS_Element_Interface * iface,
    GMARK_CSS_Element_Handle element, GMARK_CSS_String * out, bool * found, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_get_id(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    GMARK_CSS_String * out, bool * found, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_get_class_count(const GMARK_CSS_Element_Interface * iface,
    GMARK_CSS_Element_Handle element, size_t * out, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_get_class_at(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    size_t index, GMARK_CSS_String * out, bool * found, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_get_attribute(const GMARK_CSS_Element_Interface * iface,
    GMARK_CSS_Element_Handle element, const GMARK_CSS_String * ns, const GMARK_CSS_String * name, GMARK_CSS_String * out,
    bool * found, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_get_previous_sibling(const GMARK_CSS_Element_Interface * iface,
    GMARK_CSS_Element_Handle element, GMARK_CSS_Element_Handle * out, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_get_next_sibling(const GMARK_CSS_Element_Interface * iface,
    GMARK_CSS_Element_Handle element, GMARK_CSS_Element_Handle * out, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_get_sibling_index(const GMARK_CSS_Element_Interface * iface,
    GMARK_CSS_Element_Handle element, size_t * out, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_get_sibling_count(const GMARK_CSS_Element_Interface * iface,
    GMARK_CSS_Element_Handle element, size_t * out, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_compare_order(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle a,
    GMARK_CSS_Element_Handle b, int * out, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_get_state(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    uint64_t * out, GMARK_CSS_Element_Result * result);
/** @brief `backing_state`: the state bits of the element that backs `pseudo` of `element`. GMARK_CSS_E_INVALID for GMARK_CSS_BACKED_NONE or a value that is not one; GMARK_CSS_E_UNSUPPORTED naming the
 *  callback when the table has none. */
GMARK_API GMARK_CSS_Status gmark_css_element_get_backing_state(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, GMARK_CSS_Backed_Pseudo pseudo,
    uint64_t * out, GMARK_CSS_Element_Result * result);
/** @brief `pseudo_state`: the state bits of the first `links` pseudo-elements of `pseudo` of `element`. GMARK_CSS_E_INVALID when `pseudo` is not a list of one compound of pseudo-elements, or
 *  `links` is 0 or more than their number; GMARK_CSS_E_UNSUPPORTED naming the callback when the table has none. */
GMARK_API GMARK_CSS_Status gmark_css_element_get_pseudo_state(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element, const GMARK_CSS_Selector_List * pseudo,
    size_t links, uint64_t * out, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_get_lang(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    GMARK_CSS_String * out, bool * found, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_get_direction(const GMARK_CSS_Element_Interface * iface,
    GMARK_CSS_Element_Handle element, GMARK_CSS_Direction * out, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_get_first_child(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    GMARK_CSS_Element_Handle * out, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_get_last_child(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    GMARK_CSS_Element_Handle * out, GMARK_CSS_Element_Result * result);
/** @brief Whether the element is in the top layer; GMARK_CSS_E_UNSUPPORTED when the table has no `top_layer`. */
GMARK_API GMARK_CSS_Status gmark_css_element_get_top_layer(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    bool * out, GMARK_CSS_Element_Result * result);
/** @brief `substantial_siblings`: a bit set of GMARK_CSS_SUBSTANTIAL_*. GMARK_CSS_E_UNSUPPORTED naming the callback when the table has none. */
GMARK_API GMARK_CSS_Status gmark_css_element_get_substantial_siblings(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    uint32_t * out, GMARK_CSS_Element_Result * result);
/** @brief `flat_child`: the first flat-tree child (`previous` NULL) or the next one, NULL at the end. GMARK_CSS_E_UNSUPPORTED naming the callback when the table has none. */
GMARK_API GMARK_CSS_Status gmark_css_element_get_flat_child(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    GMARK_CSS_Element_Handle previous, GMARK_CSS_Element_Handle * out, GMARK_CSS_Element_Result * result);

GMARK_API GMARK_CSS_Status gmark_css_element_get_child_content(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    uint32_t * out, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_get_tree_scope(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    const void ** out, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_get_containing_host(const GMARK_CSS_Element_Interface * iface,
    GMARK_CSS_Element_Handle element, GMARK_CSS_Element_Handle * out, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_get_shadow_scope(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    const void ** out, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_get_assigned_slot(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    GMARK_CSS_Element_Handle * out, GMARK_CSS_Element_Result * result);
/** Whether `element` is a part named `name` of `host`; `*out` is false when it is not. */
GMARK_API GMARK_CSS_Status gmark_css_element_get_has_part(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    GMARK_CSS_Element_Handle host, const GMARK_CSS_String * name, bool * out, GMARK_CSS_Element_Result * result);
GMARK_API GMARK_CSS_Status gmark_css_element_get_custom_state(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element,
    const GMARK_CSS_String * name, bool * out, GMARK_CSS_Element_Result * result);
/** @} */

/* ---- the walk of the flat tree -------------------------------------------------------------------- */

/** @brief The bounds of gmark_css_element_walk_flat_tree(). A zeroed struct is the defaults. */
typedef struct {
  size_t max_depth;    ///< Most elements on a chain from the root of the walk down, the root included. 0: 100,000 (as `max_element_depth` of a computed style); at most 2^24. One more is GMARK_CSS_E_LIMIT_ELEMENTS.
  size_t max_elements; ///< Most elements visited. 0: 67,108,864 (2^26, as `max_work` of a match). One more is GMARK_CSS_E_LIMIT_WORK.
} GMARK_CSS_Flat_Walk_Options;

/** @brief Called by gmark_css_element_walk_flat_tree() for each element. Return false to stop. */
typedef bool (*GMARK_CSS_Flat_Walk_Fn)(void * user, GMARK_CSS_Element_Handle element);

/**
 * @brief Visit `root` and its descendants in the flat tree, each before its children, in the order `flat_child` gives them.
 *
 * Needs `flat_child`, and `inheritance_parent` or `parent`, by which the walk goes back up. It allocates nothing, does not recurse, and asks a constant number of questions of each element.
 * Each child it is given is checked to inherit from the element it was given for; the visitor must not change the tree.
 *
 * @param iface The table.
 * @param root The first element. Not NULL.
 * @param options NULL for the defaults.
 * @param visitor Called for each. Not NULL.
 * @param user Passed to it.
 * @param result NULL, or filled.
 * @return GMARK_CSS_OK (also when the visitor stopped it); GMARK_CSS_E_INVALID (a NULL argument, or a child that does not inherit from the element: the result names `flat_child`);
 *   GMARK_CSS_E_UNSUPPORTED (a callback is absent; nothing was visited); GMARK_CSS_E_LIMIT_ELEMENTS; GMARK_CSS_E_LIMIT_WORK. On a limit the elements within it were visited.
 */
GMARK_API GMARK_CSS_Status gmark_css_element_walk_flat_tree(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle root,
    const GMARK_CSS_Flat_Walk_Options * options, GMARK_CSS_Flat_Walk_Fn visitor, void * user, GMARK_CSS_Element_Result * result);

/* ---- the environment ------------------------------------------------------------------------------ */

/** @brief The color scheme the user prefers (for `light-dark()` and for system colors). */
typedef enum {
  GMARK_CSS_SCHEME_LIGHT = 0, ///< `light`
  GMARK_CSS_SCHEME_DARK       ///< `dark`
} GMARK_CSS_Color_Scheme;

/** @brief The color schemes a page says it supports outside its style sheets: HTML's `<meta name="color-scheme">`, which the root's `color-scheme: normal` takes (CSS Color
 *  Adjust 1, "page's supported color schemes"). gmark_css_markup_page_color_schemes() reads it from a document. */
typedef enum {
  GMARK_CSS_PAGE_SCHEMES_NONE = 0,   ///< None said, or `normal`.
  GMARK_CSS_PAGE_SCHEMES_LIGHT,      ///< `light`
  GMARK_CSS_PAGE_SCHEMES_DARK,       ///< `dark`
  GMARK_CSS_PAGE_SCHEMES_LIGHT_DARK, ///< Both, `light` first.
  GMARK_CSS_PAGE_SCHEMES_DARK_LIGHT  ///< Both, `dark` first.
} GMARK_CSS_Page_Color_Schemes;

/** @brief A size in CSS pixels. */
typedef struct {
  double width;  ///< Horizontal extent, positive and finite.
  double height; ///< Vertical extent, positive and finite.
} GMARK_CSS_Size;

/** @brief A font-relative quantity that only a font knows. */
typedef enum {
  GMARK_CSS_METRIC_EX = 0, ///< The x-height (`ex`, `rex`).
  GMARK_CSS_METRIC_CH,     ///< The advance of "0" (`ch`, `rch`).
  GMARK_CSS_METRIC_CAP,    ///< The cap height (`cap`, `rcap`).
  GMARK_CSS_METRIC_IC,     ///< The advance of U+6C34 (`ic`, `ric`).
  /** The ascent: asked for `cap` and `rcap` only when the font has no cap height (the callback declined GMARK_CSS_METRIC_CAP). An answer is not marked as assumed (GMARK_CSS_ASSUMED_CAP):
   *  CSS Values 4 defines `cap` as it for such a font ("In the cases where it is impossible or impractical to determine the cap-height, the font's ascent must be used"), so it is the font's
   *  own value and not an approximation the library chose. Only the 0.8em used when this is declined too is marked. */
  GMARK_CSS_METRIC_ASCENT
} GMARK_CSS_Font_Metric;

/** @brief The values of `writing-mode`. */
typedef enum {
  GMARK_CSS_WRITING_MODE_HORIZONTAL_TB = 0,
  GMARK_CSS_WRITING_MODE_VERTICAL_RL,
  GMARK_CSS_WRITING_MODE_VERTICAL_LR,
  GMARK_CSS_WRITING_MODE_SIDEWAYS_RL,
  GMARK_CSS_WRITING_MODE_SIDEWAYS_LR
} GMARK_CSS_Writing_Mode;

/** @brief The values of `text-orientation`. */
typedef enum {
  GMARK_CSS_TEXT_ORIENTATION_MIXED = 0,
  GMARK_CSS_TEXT_ORIENTATION_UPRIGHT,
  GMARK_CSS_TEXT_ORIENTATION_SIDEWAYS
} GMARK_CSS_Text_Orientation;

/** @brief The keyword of a computed `font-style` (CSS Fonts 4: `normal | italic | left | right | oblique <angle>?`). */
typedef enum {
  GMARK_CSS_FONT_STYLE_NORMAL = 0, ///< `normal`
  GMARK_CSS_FONT_STYLE_ITALIC,     ///< `italic`
  GMARK_CSS_FONT_STYLE_OBLIQUE,    ///< `oblique`, with an angle or without
  GMARK_CSS_FONT_STYLE_LEFT,       ///< `left`
  GMARK_CSS_FONT_STYLE_RIGHT       ///< `right`
} GMARK_CSS_Font_Style;

/**
 * @struct GMARK_CSS_Font_Query
 * @brief The font a metric is asked of: the computed values of the font properties of the element (or of the root, for the `r` units).
 */
typedef struct {
  GMARK_CSS_Element_Handle element; ///< The element the style is for (NULL for the root's query when the caller gave none).
  const GMARK_CSS_Value * family;   ///< The computed `font-family` (a value of css_value.h), or NULL when it has none.
  double size_px;                   ///< The computed `font-size`.
  double weight;                    ///< The computed `font-weight`.
  double width_percent;             ///< The computed `font-width`, a percentage (100 is normal).
  GMARK_CSS_Font_Style style;       ///< The keyword of the computed `font-style`.
  bool has_oblique_angle;           ///< The computed value of `oblique` has an angle; without one the angle is the caller's to choose (CSS Fonts 4 says 14deg).
  double oblique_degrees;           ///< That angle, else 0.
  GMARK_CSS_Writing_Mode writing_mode;         ///< The computed `writing-mode`. In `vertical-rl` and `vertical-lr` the next field says how glyphs stand; in the sideways modes every glyph is rotated.
  GMARK_CSS_Text_Orientation text_orientation; ///< The computed `text-orientation`, whatever the writing mode. In a vertical mode `upright` sets "0" (`ch`) and U+6C34 (`ic`) upright, `mixed` sets U+6C34 upright and "0" rotated, `sideways` rotates both; an upright glyph's advance is the vertical one.
  /** The computed `font-size-adjust` (a value of css_value.h: `none`, a list of the metric and its number or `from-font`, or `from-font` alone for the x-height), or NULL for the initial value, `none`. `size_px` is the computed
   *  `font-size`, which the property leaves alone: a metric is asked for at the size the font is used at, so the callback applies the property (CSS Fonts 5). */
  const GMARK_CSS_Value * size_adjust;
  bool oblique_only;                ///< The computed `font-synthesis-style` is `oblique-only`: where `style` is `italic`, an oblique face is not to stand for an italic one (CSS Fonts 4).
} GMARK_CSS_Font_Query;

/**
 * @struct GMARK_CSS_Math_Constants
 * @brief The two constants of a font's OpenType MATH table that `font-size: math` reads (MathML Core, "The math-depth property" and "Layout constants (MathConstants)").
 *
 * The answer of GMARK_CSS_Environment::math_constants. The library zeroes it before the call.
 */
typedef struct {
  /** The font has an OpenType MATH table. False: every level of `math-depth` scales the font size by 0.71 and the fields below are not read. */
  bool has_math_table;
  /** `MATH.MathConstants.scriptPercentScaleDown`, the percentage as the table holds it (80 for 80%); 0 when it is null or not available, which MathML Core makes 0.71. */
  int32_t script_percent_scale_down;
  /** `MATH.MathConstants.scriptScriptPercentScaleDown`, as the table holds it; 0 when it is null or not available, which MathML Core makes 0.5041. */
  int32_t script_script_percent_scale_down;
} GMARK_CSS_Math_Constants;

/**
 * @brief The physical axis a container query length is asked for.
 *
 * `cqi` and `cqb` are the inline and block axes **of the element whose style reads the unit** (of the query container itself for a unit in a feature value of an `@container` condition, whose
 * relative units are computed on that container), so the library turns them into one of these by that writing mode before it asks: `cqi` is the width in a horizontal writing mode and the height in a vertical
 * or sideways one, `cqb` the other. `cqmin` and `cqmax` ask both. The query container of each axis is the nearest ancestor that accepts size queries on that physical axis, which for an
 * `inline-size` container is its own inline axis.
 */
typedef enum {
  GMARK_CSS_CONTAINER_WIDTH = 0, ///< `cqw`, and `cqi` or `cqb` of an element whose writing mode makes it the width.
  GMARK_CSS_CONTAINER_HEIGHT     ///< `cqh`, and `cqi` or `cqb` of an element whose writing mode makes it the height.
} GMARK_CSS_Container_Axis;

/** @brief The kind of test of an `if()` condition that only the caller can answer. */
typedef enum {
  GMARK_CSS_CONDITION_MEDIA = 0, ///< `media( <media-feature> | <media-condition> )`
  GMARK_CSS_CONDITION_SUPPORTS,  ///< `supports( [ <ident> : <declaration-value> ] | <supports-condition> )`
  /** The prelude of an `@container` rule in the body of a custom function, asked for the element the function is called on: the query container is chosen among that
   *  element's ancestors, not the element (Mixins 1: "all values which would normally refer to the element being styled instead refer to calling context's root element"). */
  GMARK_CSS_CONDITION_CONTAINER,
  /** As GMARK_CSS_CONDITION_CONTAINER for a pseudo-element: `element` is its originating element, which is a candidate container. */
  GMARK_CSS_CONDITION_CONTAINER_PSEUDO,
  GMARK_CSS_CONDITION_WHEN       ///< The `<boolean-condition>` of an `@when` or `@else` in a function body: `media()` and `supports()` as leaves.
} GMARK_CSS_Condition_Kind;

/** @brief The answer to a condition in three-valued logic (CSS Values 5, Appendix B). */
typedef enum {
  GMARK_CSS_TRI_FALSE = 0,
  GMARK_CSS_TRI_TRUE,
  GMARK_CSS_TRI_UNKNOWN ///< Not known: the condition is `<general-enclosed>`. Unknown at the top of an `if()` condition is false.
} GMARK_CSS_Tristate;

/**
 * @struct GMARK_CSS_Random_Key
 * @brief What names a random base value (CSS Values 5, 9.4, "random cache name"): two random functions with the same key get the same base value.
 */
typedef struct {
  GMARK_CSS_String name;            ///< The `<dashed-ident>` of the key (`--foo`); absent (`data` NULL) when there is none.
  GMARK_CSS_String ident;           ///< The `<random-ua-ident>` the library made (`ua-width-1`, `ua-margin-top-property`); absent when the key has none.
  bool element_scoped;              ///< The key includes the element (`element-scoped`, and `auto`).
  GMARK_CSS_Element_Handle element; ///< The element, when `element_scoped`.
} GMARK_CSS_Random_Key;

/**
 * @brief The system fonts of `font` (CSS Fonts 4, `<system-font-family-name>`).
 */
typedef enum {
  GMARK_CSS_SYSTEM_FONT_CAPTION = 0,   ///< `caption`: the font of captioned controls (buttons, drop-downs).
  GMARK_CSS_SYSTEM_FONT_ICON,          ///< `icon`: the font that labels icons.
  GMARK_CSS_SYSTEM_FONT_MENU,          ///< `menu`: the font of menus.
  GMARK_CSS_SYSTEM_FONT_MESSAGE_BOX,   ///< `message-box`: the font of dialog boxes.
  GMARK_CSS_SYSTEM_FONT_SMALL_CAPTION, ///< `small-caption`: the font that labels small controls.
  GMARK_CSS_SYSTEM_FONT_STATUS_BAR,    ///< `status-bar`: the font of window status bars.
  GMARK_CSS_SYSTEM_FONT_COUNT          ///< The number of system fonts; not one.
} GMARK_CSS_System_Font;

/** @brief The `font-style` of a system font. */
typedef enum {
  GMARK_CSS_SYSTEM_FONT_UPRIGHT = 0, ///< `normal`.
  GMARK_CSS_SYSTEM_FONT_ITALIC,      ///< `italic`.
  GMARK_CSS_SYSTEM_FONT_OBLIQUE      ///< `oblique`, at `oblique_degrees`.
} GMARK_CSS_System_Font_Style;

/**
 * @brief What one of the platform's system fonts is: the answer of GMARK_CSS_Environment::system_font.
 *
 * The library zeroes it before the call. **A field left zero is a property the platform has no preference for, and takes its initial value** (CSS Fonts 4: "if, for a system font, any of the
 * individual properties are not part of the operating system's available user preferences, those properties should be set to their initial values"). The sub-properties of `font` that no field
 * names (`font-kerning`, `font-size-adjust`, every `font-variant-*` and so on) are reset by `font` and are always their initial values (CSS Fonts 4, "Reset Implicitly").
 */
typedef struct {
  GMARK_CSS_String family;             ///< `font-family`, as CSS text (`"Segoe UI", system-ui`); `data` NULL: the initial family (`default_font_family`). Valid until the callback is called again.
  double size_px;                      ///< `font-size` in CSS pixels, positive; 0: `medium` (`default_font_size`).
  double weight;                       ///< `font-weight`, 1 to 1000; 0: `normal`.
  double width_percent;                ///< `font-width` (`font-stretch`) as a percentage, positive; 0: `normal`.
  double line_height_px;               ///< `line-height` in CSS pixels, positive; 0: `normal`.
  GMARK_CSS_System_Font_Style style;   ///< `font-style`.
  double oblique_degrees;              ///< The angle of GMARK_CSS_SYSTEM_FONT_OBLIQUE, -90 to 90; ignored for the other styles.
} GMARK_CSS_System_Font_Description;

/**
 * @brief Forced colors mode (CSS Color Adjust 1, "Forced Colors Mode"): whether the user agent enforces a color palette on the page, and which.
 *
 * In forced colors mode the colors of an element whose `forced-color-adjust` is `auto` are adjusted (css_forced_colors.h): the computed values of the properties the draft lists
 * (`box-shadow`, `text-shadow`, `background-image`, `color-scheme`, `scrollbar-color`, `accent-color`, `font-variant-emoji`) change, and the used values of the color properties are
 * forced to system colors, which gmark_css_computed_forced_color() answers.
 */
typedef enum {
  GMARK_CSS_FORCED_COLORS_NONE = 0, ///< Not in forced colors mode.
  /** In forced colors mode, with the system colors the caller gives (`resolve_color`, or the library's default palette when `system_color_palette` is set): the platform's own palette. The
   *  scheme preference (`color_scheme`) is the caller's: it should be the one the draft derives from the lightness of the palette's `Canvas` (below 33% dark, above 67% light). */
  GMARK_CSS_FORCED_COLORS_PALETTE,
  /** In forced colors mode as the draft's emulation of the `light` theme (`ForcedColorsModeAutomationTheme`): the palette is the draft's, every system color it lists answers with it in place
   *  of `resolve_color` and of the default palette, and the scheme preference is `light`. */
  GMARK_CSS_FORCED_COLORS_LIGHT,
  /** As GMARK_CSS_FORCED_COLORS_LIGHT, for the `dark` theme: the scheme preference is `dark`. */
  GMARK_CSS_FORCED_COLORS_DARK
} GMARK_CSS_Forced_Colors;

/**
 * @struct GMARK_CSS_Environment
 * @brief What a style depends on that no document says. Initialize it with gmark_css_environment_default(), then set what differs.
 *
 * Lengths are CSS pixels, **unscaled**: none is multiplied by an element's effective zoom (css_computed.h, gmark_css_computed_effective_zoom()), so a viewport, a query container's size
 * ("Container queries use CSS pixels (i.e. not multiplied by effective zoom)", the pinned css-viewport/zoom/container-queries.html) and a font metric at the query's size are given as
 * a layout has them before it applies zoom. The struct is copied by the computation context, so it may change or go away afterwards, but `user` and the
 * strings must outlive the context.
 */
typedef struct {
  size_t size;                       ///< `sizeof` this struct as the caller's header has it; set by gmark_css_environment_default().
  GMARK_CSS_Size small_viewport;     ///< `svw`, `svh`: the viewport with the dynamic toolbars shown. Default 1280 by 800.
  GMARK_CSS_Size large_viewport;     ///< `vw`, `vh`, `lvw`, `lvh`: the viewport with them hidden. Default 1280 by 800.
  GMARK_CSS_Size dynamic_viewport;   ///< `dvw`, `dvh`: the viewport as it is now. Default 1280 by 800.
  /** What `medium` is, in px. Default 16. At a whole number of pixels from 9 to 16 the absolute-size keywords are the sizes browsers give (`x-small` is 10px and `large` 18px at 16), which
   *  differ between standards and quirks mode below 16; at any other size they are `medium` times the factors of CSS Fonts 4. */
  double default_font_size;
  double device_pixel_ratio;         ///< Device pixels per CSS pixel (a border width is snapped to whole ones, of the element's device pixels: this times its effective zoom, gmark_css_computed_effective_zoom()). Default 1.
  GMARK_CSS_Color_Scheme color_scheme; ///< The user's preference: it chooses a side of `light-dark()` where the element's `color-scheme` supports it (`normal`, the page declaring none, is light). Default light.
  const char * language;             ///< The language of the document (BCP 47), or NULL for none.
  const char * base_url;             ///< The URL that a relative `url()` is resolved against, or NULL for none (then a relative URL stays one).
  const char * default_font_family;  ///< The initial value of `font-family`, as CSS text; NULL for `serif`. (The standard leaves it to the user agent.)
  void * user;                       ///< Passed to every callback below.
  /** The size of the query container for an axis. GMARK_CSS_OK with `*found` true and the size in `*px`, or with `*found` false (as it comes in) when the element has no such container, and
   *  the small viewport is then used. Any other status is a search that failed: the computation fails with it, naming `container_size`; no size is assumed. It answers every `cq*` unit when it is
   *  given; a callback that asks the library's containers returns what gmark_css_container_environment_size() returns (css_condition.h). NULL: a CSSOM document
   *  answers for the styles it computes, from its conditions object's `content_box` (css_cssom_computed.h, "Container query lengths"); every other computation is GMARK_CSS_E_UNSUPPORTED
   *  naming the unit. */
  GMARK_CSS_Status (*container_size)(void * user, GMARK_CSS_Element_Handle element, GMARK_CSS_Container_Axis axis, double * px, bool * found);
  /** A metric of a font, in px at the query's size. Returns false if the font has none, or the caller cannot tell. NULL, or false: what CSS Values 4 says to assume is used (`ex` 0.5em;
   *  `ch` 0.5em, or 1em where the query says "0" is set upright, a `writing_mode` of `vertical-rl` or `vertical-lr` with `text_orientation` `upright`; `ic` 1em; `cap` the ascent, asked as GMARK_CSS_METRIC_ASCENT, and 0.8em, the library's figure, when that has none either). Every
   *  value made from an assumption is marked, and every value made from that one: gmark_css_computed_assumed() (css_computed.h) says which units it rests on. An answer that
   *  is not a finite, non-negative length is GMARK_CSS_E_UNSUPPORTED naming the callback. */
  bool (*font_metric)(void * user, const GMARK_CSS_Font_Query * query, GMARK_CSS_Font_Metric metric, double * px);
  /** The used `line-height` of `normal`, in px, for `lh` and `rlh`. Returns false if the caller cannot tell. NULL, or false: 1.2 times the font size is assumed (the library's figure; the
   *  specification states none), and the values made from it are marked as those of `font_metric` are (GMARK_CSS_ASSUMED_LH, GMARK_CSS_ASSUMED_RLH). An answer that is not a finite, non-negative length is GMARK_CSS_E_UNSUPPORTED naming the callback. */
  bool (*normal_line_height)(void * user, const GMARK_CSS_Font_Query * query, double * px);
  /** Resolve a color that needs conversion, or the system color, to sRGB: red, green and blue 0 to 255, alpha 0 to 1. Called for system colors,
   *  `device-cmyk()` and a `color()` in a custom color space, and for such a color inside a `color-mix()`, a relative color or `contrast-color()`, which the library
   *  then computes with the answer; never for a color the library computes itself. Returns false
   *  if the color cannot be resolved. NULL: such a color stays as written, flagged GMARK_CSS_VFLAG_COLOR_UNRESOLVED. */
  bool (*resolve_color)(void * user, const GMARK_CSS_Color * color, GMARK_CSS_Color_Scheme scheme, double rgba[4]);
  /** Resolve a relative URL against `base_url` as the caller's URL parser does (the library's own resolution is RFC 3986's). Return a new string
   *  in `out` valid until the next call; false to keep the URL as it was. NULL: the library's own. */
  bool (*resolve_url)(void * user, const char * base, size_t base_length, const char * url, size_t url_length, GMARK_CSS_String * out);
  /** The value of an environment variable, as CSS text (CSS Environment Variables 1, `env( <custom-ident> <integer>* , fallback )`): `name` and the `indices`
   *  of the call. Returns false for a name or index the environment does not have, and the call takes its fallback. The text is valid until the next call.
   *  NULL: every name is unknown. Appended after the fields above. */
  bool (*env_variable)(void * user, const GMARK_CSS_String * name, const uint32_t * indices, size_t index_count, GMARK_CSS_String * out);
  /** The test of an `if()` condition that needs a media query or a `@supports` evaluator (CSS Values 5, 8.3): `text` is the argument of `media(` or `supports(`
   *  with the substitution done. NULL: an `if()` that has one is GMARK_CSS_E_UNSUPPORTED naming `condition`. */
  GMARK_CSS_Tristate (*condition)(void * user, GMARK_CSS_Condition_Kind kind, const GMARK_CSS_String * text, GMARK_CSS_Element_Handle element);
  /** The seed of the random base values: with no `random_base` callback, a base value is a function of this seed and of the key (and, for an
   *  element-scoped key, of the element's handle), so a run is reproducible when the handles are. Default 0. */
  uint64_t random_seed;
  /** The random base value (0 up to but not including 1) of a key, when the caller wants to decide it (reproducibly across runs, say). Returns false for no
   *  opinion: the seed decides. */
  bool (*random_base)(void * user, const GMARK_CSS_Random_Key * key, double * base);
  /** As `condition`, for a caller that can say why it cannot answer: used by the conditional group rules of a custom function's body (`@media`, `@supports`, `@container`, `@when`, `@else`; the container kinds
   *  are asked for the element the function is called on) in preference to `condition`. Returns GMARK_CSS_OK with `*answer`, or a status: GMARK_CSS_E_UNSUPPORTED (with `*detail`, a static
   *  name of the callback the answer needs, `container.size`) fails the computation naming it, as a missing callback does everywhere else; GMARK_CSS_E_OOM and the limits fail it; any other
   *  status is an answer of unknown. Appended after the fields above. */
  GMARK_CSS_Status (*condition_status)(void * user, GMARK_CSS_Condition_Kind kind, const GMARK_CSS_String * text, GMARK_CSS_Element_Handle element, GMARK_CSS_Tristate * answer,
      const char ** detail);
  /** Whether a system color that `resolve_color` did not resolve (there is none, or it returned false) is the color of the library's default palette (CSS Color 4: "the computed and
   *  used value is the corresponding color in its color space"; the palette is documented at css_color_system_default() in the sources: the values Chromium and Firefox answer alike, and
   *  Firefox's for the seven they answer differently), in `rgb()`, in every place a color is computed (a system color alone, in a mix or a relative color, the initial `color`). `false`
   *  (the default): the color stays as written, `CanvasText` for the initial `color`, and flagged GMARK_CSS_VFLAG_COLOR_UNRESOLVED, which is what a caller that resolves system colors itself
   *  (in the scheme and the forced-colors mode it knows) reads. The palette is the element's color scheme's: light, or dark where `color-scheme` resolves to dark. Appended after the fields above. */
  bool system_color_palette;
  /** The platform's system fonts, for `font: caption | icon | menu | message-box | small-caption | status-bar`. Fill `out` (zeroed by the library) and return true. The library has no font
   *  source of its own: NULL, or a callback that returns false, gives the user agent's default font, which CSS Fonts 4 permits ("or substitute a user agent default font"): every longhand
   *  of `font` takes its initial value, so the family is `default_font_family`, the size is `default_font_size`, and the weight, style, width and line height are `normal`. An answer out of
   *  the ranges of GMARK_CSS_System_Font_Description, or a family that is not a `font-family` value, fails the computation with GMARK_CSS_E_INVALID naming `system_font`. It is called
   *  once for each element and declaration that computes a system font. A CSSOM document keeps the styles it computed: call gmark_cssom_document_environment_changed() when the answer
   *  changes. Appended after the fields above. */
  bool (*system_font)(void * user, GMARK_CSS_System_Font font, GMARK_CSS_System_Font_Description * out);
  /** The constants of the OpenType MATH table of the first available font of `query`, for `font-size: math` (MathML Core: "If the inherited first available font has an OpenType
   *  MATH table"). The query is the font the element inherits: its parent's (at the root the initial font: no `family`, which is the caller's default, and `default_font_size`). Fill `out` (zeroed by the
   *  library) and return true. It is asked only where the scale depends on the font: between the inherited and the computed `math-depth`, one of them is 1, or the inherited one is 0
   *  or less and the computed one 2 or more. NULL, or false: the font is taken to have no MATH table, so each level scales by 0.71 (which is also what a table without either constant
   *  gives), and the computed `font-size` is marked GMARK_CSS_ASSUMED_MATH (css_computed.h), as the values made from it are. A negative constant is GMARK_CSS_E_UNSUPPORTED naming
   *  the callback. A CSSOM document keeps the styles it computed: call gmark_cssom_document_environment_changed() when the answer changes. Appended after the fields above. */
  bool (*math_constants)(void * user, const GMARK_CSS_Font_Query * query, GMARK_CSS_Math_Constants * out);
  /** Whether the user agent is in forced colors mode, and with whose palette (GMARK_CSS_Forced_Colors). Default GMARK_CSS_FORCED_COLORS_NONE. Changes the computed values of an element whose `forced-color-adjust` is
   *  `auto` (css_forced_colors.h lists them), the system colors of a theme, and the scheme preference of a theme (`color_scheme` is then ignored). Appended after the fields above. */
  GMARK_CSS_Forced_Colors forced_colors;
  /** What the page supports when the root's `color-scheme` is `normal` and no GMARK_CSS_Compute_Options::root_scheme is given. Default GMARK_CSS_PAGE_SCHEMES_NONE (light). Appended
   *  after the fields above. */
  GMARK_CSS_Page_Color_Schemes page_color_schemes;
} GMARK_CSS_Environment;

/** The size of GMARK_CSS_Environment through its `resolve_url` field, which is the one a caller who sets that field has. */
#define GMARK_CSS_ENVIRONMENT_SIZE (sizeof(GMARK_CSS_Environment))

/** @brief The defaults, spelled out (a 1280 by 800 viewport, 16px `medium`, a device pixel ratio of 1, light, no callbacks). */
GMARK_API GMARK_CSS_Environment gmark_css_environment_default(void);

/**
 * @brief Check an environment: sizes positive and finite, a default font size positive and finite, a device pixel ratio positive and finite.
 *
 * @param env The environment. Not NULL.
 * @param detail NULL, or receives a static sentence naming the field that is wrong.
 * @return GMARK_CSS_OK, or GMARK_CSS_E_INVALID.
 */
GMARK_API GMARK_CSS_Status gmark_css_environment_check(const GMARK_CSS_Environment * env, const char ** detail);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_ELEMENT_H
