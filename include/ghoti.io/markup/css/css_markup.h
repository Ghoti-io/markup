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
 * @file css_markup.h
 * @brief An element interface over a Markup tree (HTML or XML), so that selectors match the tree the parsers build.
 *
 * Reference: the HTML Standard (what HTML adds to matching: the case rules, `:link`, the form states, `:dir()`, `:lang()`, `:defined`, `:open`) and the DOM Standard, as served
 * 2026-10-28.
 *
 * The adapter reads a GMARK_Tree_Document through the library's own accessors and answers the callbacks of css_element.h with the elements of the tree as handles
 * (`const GMARK_Tree_Node *`). The document's **mode** gives the options of the matcher (an HTML document, and quirks mode). Shadow roots (gmark_tree_element_attach_shadow()) give the shadow callbacks:
 * `tree_scope` is the containing shadow root (the handle a CSSOM shadow scope is made with) or the document, `parent` stops at a shadow root, `inheritance_parent` and `flat_child` follow the flat
 * tree, and `has_part` resolves `part` and `exportparts`. `:has-slotted` matches a slot of a shadow tree whose flattened assigned nodes are not empty, and `:has-slotted(compound)` one whose flattened assigned elements include a match. A `template`'s content is not in the tree of
 * its element and is not reached.
 *
 * ## States
 *
 * The states that the HTML Standard defines from the markup alone are derived: `:link` and `:any-link` (`a` and `area` with `href`, and the `a` of SVG and of MathML with one), `:checked` and `:default` (a checked
 * checkbox or radio button, a selected option), `:disabled` and `:enabled` (including a descendant of a disabled `fieldset`), `:required` and `:optional`, `:read-only` and
 * `:read-write`, `:placeholder-shown`, `:indeterminate` (a `progress` without a value), `:open` (`details` and `dialog` with `open`) and `:defined` (an element whose name is
 * not a valid custom element name, as no custom element is upgraded in a static tree). The content slot of a `details`, which `::details-content` stands for and the tree does not hold
 * (`backing_state`), is `:defined` and `:read-only`, and `:has-slotted` when the `details` has a child element or text node other than its first `summary`. A pseudo-element that is no element (`::file-selector-button`, `::before`) has no state of its own but what the
 * `pseudo_state` option says (`::file-selector-button:hover` is the button's hover, not the `input`'s). The dynamic states (hover, focus, active, target, ...) are never set, `:visited` only as the history of the options says, and neither are
 * the states that need a constraint validation or a layout (`:valid`, `:invalid`, `:in-range`, ...). A caller's `state` callback in the options adds bits to what is derived.
 * `:dir()` is the element's `dir` attribute, inherited, and for `auto` the first strong character of its text by the Unicode bidirectional class; `:lang()` is the nearest `lang`
 * (or `xml:lang`) attribute.
 *
 * `:link-to()` compares a link's `href`, resolved against the document base URL (GMARK_CSS_Markup_Options::document_url and the first `base` element), with its argument; without
 * either, only an absolute `href` is an address.
 */

#ifndef GHOTI_IO_GMARK_CSS_CSS_MARKUP_H
#define GHOTI_IO_GMARK_CSS_CSS_MARKUP_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/css/css_core.h>
#include <ghoti.io/markup/css/css_element.h>
#include <ghoti.io/markup/css/css_match.h>
#include <ghoti.io/markup/css/css_sheet.h>
#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/tree/tree_document.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief The adapter (the struct is private). Single threaded, like a match context. */
typedef struct GMARK_CSS_Markup_Adapter GMARK_CSS_Markup_Adapter;

/** @brief Which language the document is. */
typedef enum {
  GMARK_CSS_MARKUP_AUTO = 0, ///< An HTML document if its document element is an HTML element and the document was not made by the XML parser (an XHTML document read as XML is an XML document: names are exact).
  GMARK_CSS_MARKUP_HTML,     ///< An HTML document: type selectors and attribute names are compared ignoring case for HTML elements.
  GMARK_CSS_MARKUP_XML       ///< An XML document: names are compared exactly.
} GMARK_CSS_Markup_Kind;

/** @brief What an adapter may be told. A zeroed struct is the default. */
typedef struct {
  const GMARK_Allocator * allocator; ///< NULL for the default.
  GMARK_CSS_Markup_Kind kind;        ///< See above.
  /** More state bits for an element (GMARK_CSS_STATE_*), OR-ed with the derived ones; NULL for none. Called with the node. */
  uint64_t (*state)(void * user, const GMARK_Tree_Node * element);
  void * user;                       ///< Passed to `state`, `backing_state` and `pseudo_state`.
  /** More state bits for the element that backs a pseudo-element of `element` (the content slot of a `details` for GMARK_CSS_BACKED_DETAILS_CONTENT: hovered, active, focus within, target within),
   *  OR-ed with the derived ones; NULL for none. Called with the `details` node. */
  uint64_t (*backing_state)(void * user, const GMARK_Tree_Node * element, GMARK_CSS_Backed_Pseudo pseudo);
  /** The state bits of a pseudo-element of `element` that is no element (the element interface's `pseudo_state`: `::file-selector-button:hover`, `::scroll-button(up):disabled`); NULL for
   *  none. Nothing is derived: a static tree has no pseudo-element hovered, focused, disabled or current. Called with the originating node. */
  uint64_t (*pseudo_state)(void * user, const GMARK_Tree_Node * element, const GMARK_CSS_Selector_List * pseudo, size_t links);
  /**
   * The history: whether the hyperlink `link` (an element that would match `:link`) has been visited. NULL for none: `:visited` then matches nothing and every link matches `:link`.
   * With it, a `:visited` rule is restricted as browsers restrict it (GMARK_CSS_VISITED_RESTRICTED): it gives colors alone, only to the style an element is drawn with
   * (gmark_css_computed_painted()), and no computed style or selector a program asks with says what was visited. Selectors 4 requires that the history be kept from the page; a
   * caller may also answer true only for a visit that the page's origin could have observed, as Selectors 4, "Example Privacy-Preserving :visited Restrictions", does. When an answer changes, report a state change of the element, as for `:hover`. Called with the node. */
  bool (*visited)(void * user, const GMARK_Tree_Node * link);
  /** The document's address (HTML, "the document's URL"), absolute, UTF-8, or NULL for none. With the first `base` element that has an `href` it makes the document base URL,
   *  which `:link-to()` resolves a link against. Borrowed: it outlives the adapter. */
  const char * document_url;
} GMARK_CSS_Markup_Options;

/**
 * @brief Make an adapter over a document.
 *
 * @param document The document. Not NULL; it must outlive the adapter and not change while a call that reads it is running (the adapter keeps what it has found about the classes, ancestors, directionality, forms and radio groups of the elements it was asked about, and drops it when the document's generation moves).
 * @param options NULL for the defaults.
 * @param out Receives the adapter. Not NULL.
 * The adapter remembers what it has found above a node. Where there is no memory to remember more, it finds the answer again each time: the answers are the same, the work
 * may then grow with the depth, and nothing reports it, the callbacks having no way to.
 *
 * @return GMARK_CSS_OK; GMARK_CSS_E_INVALID; GMARK_CSS_E_OOM.
 */
GMARK_API GMARK_CSS_Status gmark_css_markup_adapter_new(const GMARK_Tree_Document * document, const GMARK_CSS_Markup_Options * options,
    GMARK_CSS_Markup_Adapter ** out);

/** @brief Free an adapter; NULL is ignored. */
GMARK_API void gmark_css_markup_adapter_free(GMARK_CSS_Markup_Adapter * adapter);

/** @brief What the document's `<meta name="color-scheme">` says the page supports (HTML: the first one in tree order whose `content` is a `color-scheme` value), for
 *  GMARK_CSS_Environment::page_color_schemes. It walks the document: ask again after a change of the tree. NULL gives GMARK_CSS_PAGE_SCHEMES_NONE. */
GMARK_API GMARK_CSS_Page_Color_Schemes gmark_css_markup_page_color_schemes(const GMARK_CSS_Markup_Adapter * adapter);

/** @brief Whether the `meta` that gmark_css_markup_page_color_schemes() reads says `only`, which forbids the user agent to override the page's scheme
 *  (CSS Color Adjust 1, "color-scheme"): a user agent that prints light whatever the page names asks this. False for NULL and where no `meta` is read. */
GMARK_API bool gmark_css_markup_page_color_schemes_only(const GMARK_CSS_Markup_Adapter * adapter);

/** @brief The element interface (valid for the life of the adapter). */
GMARK_API const GMARK_CSS_Element_Interface * gmark_css_markup_interface(const GMARK_CSS_Markup_Adapter * adapter);

/** @brief The options of a match context for this document: `html_document` and `quirks` from the document and its mode, and visited states never matching: GMARK_CSS_VISITED_NEVER, or with a history (GMARK_CSS_Markup_Options::visited) GMARK_CSS_VISITED_RESTRICTED, under which they give colors to what is drawn. */
GMARK_API GMARK_CSS_Selector_Match_Options gmark_css_markup_match_options(const GMARK_CSS_Markup_Adapter * adapter);


/**
 * @brief The options of a rule index (css_sheet.h) for the documents this adapter reads: `html_document` and `quirks` as gmark_css_markup_match_options() sets them.
 *
 * gmark_css_rules_collect() refuses a match context whose two options are not the index's, so an index made for an adapter's documents takes these. Everything else is the
 * default. NULL gives the default options.
 */
GMARK_API GMARK_CSS_Rule_Index_Options gmark_css_markup_rule_index_options(const GMARK_CSS_Markup_Adapter * adapter);
/** @brief A node as the handle of the element interface. */
GMARK_API GMARK_CSS_Element_Handle gmark_css_markup_handle(const GMARK_Tree_Node * element);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_CSS_CSS_MARKUP_H
