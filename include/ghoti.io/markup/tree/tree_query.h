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
 * @file tree_query.h
 * @brief `querySelector()`, `querySelectorAll()`, `matches()` and `closest()` on a Markup tree.
 *
 * Reference: the DOM Standard (ParentNode.querySelector, Element.matches and Element.closest), Selectors 4, and the HTML Standard for the case rules, as served 2026-10-28.
 *
 * The selector is parsed as an unforgiving list of complex selectors (css_selector.h), with no namespace prefix declared: a syntax error is
 * GMARK_TREE_E_SELECTOR, with the diagnostic in the result. `:scope` is the element the call is on (the root element for a document or a fragment), the results are
 * the descendants of the scope and not the scope itself, `closest()` is inclusive of the element, pseudo-elements never match, and `:visited` never matches while `:link` matches
 * any link (the privacy preserving reading). The document's mode decides the case rules and the quirks (css_markup.h). A query over n elements with a selector of m nodes is
 * O(m x n) by the cost model of css_match.h. Each function also takes a compiled selector list (`_compiled`), so that a selector is parsed once and used many times.
 *
 * The tree must not change during a call.
 */

#ifndef GHOTI_IO_GMARK_TREE_TREE_QUERY_H
#define GHOTI_IO_GMARK_TREE_TREE_QUERY_H

#include <ghoti.io/markup/allocator.h>
#include <ghoti.io/markup/css/css_markup.h>
#include <ghoti.io/markup/css/css_selector.h>
#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/tree/tree_core.h>
#include <ghoti.io/markup/tree/tree_document.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief What a query may be told. A zeroed struct is the default. */
typedef struct {
  const GMARK_Allocator * allocator;  ///< NULL for the default.
  GMARK_CSS_Markup_Kind kind;         ///< The language of the document (GMARK_CSS_MARKUP_AUTO: from the document element).
  size_t max_memo_entries;            ///< The matcher's limit (css_match.h); 0 is its default.
  size_t max_work;                    ///< The matcher's limit for a call; 0 is its default.
  /** More state bits for an element (GMARK_CSS_STATE_*), OR-ed with the ones the markup decides (css_markup.h); NULL for none. */
  uint64_t (*state)(void * user, const GMARK_Tree_Node * element);
  void * user;                        ///< Passed to \`state\`.
  GMARK_CSS_Selector_Options selector; ///< The limits of parsing a selector given as text (`mode` and `namespaces` are ignored); gmark_tree_query_options_default() has the defaults.
} GMARK_Tree_Query_Options;

/** @brief The defaults, spelled out. */
GMARK_API GMARK_Tree_Query_Options gmark_tree_query_options_default(void);

/** @brief What a query reports. Zero it before the first use; free it with gmark_tree_query_result_free(). */
typedef struct {
  GMARK_Tree_Status status;          ///< What the call returned.
  const char * message;                ///< A static description; never NULL after a call.
  GMARK_CSS_Status css_status;         ///< The status of the selector layer behind it (a limit, GMARK_CSS_E_UNSUPPORTED naming a selector in `selector`...).
  GMARK_CSS_Selector_Result selector;  ///< GMARK_TREE_E_SELECTOR: the diagnostics of the selector's syntax error.
  const char * unsupported;            ///< GMARK_CSS_E_UNSUPPORTED: the callback or the selector that cannot be answered (static), else NULL.
} GMARK_Tree_Query_Result;

/** @brief Release what a result holds and reset it. Safe on NULL and on a zeroed result. */
GMARK_API void gmark_tree_query_result_free(GMARK_Tree_Query_Result * result);

/**
 * @brief The first descendant element of `scope` that a selector matches, in document order.
 *
 * @param scope A document, a fragment or an element. Not NULL.
 * @param selector The selector text, UTF-8.
 * @param length Its length.
 * @param options NULL for the defaults.
 * @param out Receives the element, or NULL when there is none. Not NULL.
 * @param result NULL, or filled.
 * @return GMARK_TREE_OK; GMARK_TREE_E_INVALID; GMARK_TREE_E_SELECTOR (a syntax error: no result); GMARK_TREE_E_LIMIT (a limit of the parse or the matcher); GMARK_TREE_E_OOM.
 */
GMARK_API GMARK_Tree_Status gmark_tree_query_selector(const GMARK_Tree_Node * scope, const char * selector, size_t length,
    const GMARK_Tree_Query_Options * options, GMARK_Tree_Node ** out, GMARK_Tree_Query_Result * result);

/** @brief gmark_tree_query_selector() with a compiled selector. */
GMARK_API GMARK_Tree_Status gmark_tree_query_selector_compiled(const GMARK_Tree_Node * scope, const GMARK_CSS_Selector_List * list,
    const GMARK_Tree_Query_Options * options, GMARK_Tree_Node ** out, GMARK_Tree_Query_Result * result);

/**
 * @brief Every descendant element of `scope` that a selector matches, in document order, each once.
 *
 * @param out Receives a new array (NULL for none), freed with gmark_tree_query_free(). Not NULL.
 * @param count Receives its length. Not NULL.
 * @return As gmark_tree_query_selector().
 */
GMARK_API GMARK_Tree_Status gmark_tree_query_selector_all(const GMARK_Tree_Node * scope, const char * selector, size_t length,
    const GMARK_Tree_Query_Options * options, GMARK_Tree_Node *** out, size_t * count, GMARK_Tree_Query_Result * result);

/** @brief gmark_tree_query_selector_all() with a compiled selector. */
GMARK_API GMARK_Tree_Status gmark_tree_query_selector_all_compiled(const GMARK_Tree_Node * scope, const GMARK_CSS_Selector_List * list,
    const GMARK_Tree_Query_Options * options, GMARK_Tree_Node *** out, size_t * count, GMARK_Tree_Query_Result * result);

/** @brief Release an array of gmark_tree_query_selector_all(); NULL is ignored. `options` is the one the query had (its allocator), or NULL. */
GMARK_API void gmark_tree_query_free(const GMARK_Tree_Query_Options * options, GMARK_Tree_Node ** nodes);

/** @brief Called for each match, in document order. Return false to stop. */
typedef bool (*GMARK_Tree_Query_Fn)(void * user, const GMARK_Tree_Node * element);

/** @brief The matches one by one, with no array: gmark_tree_query_selector_all() as an iteration. */
GMARK_API GMARK_Tree_Status gmark_tree_query_selector_each(const GMARK_Tree_Node * scope, const char * selector, size_t length,
    const GMARK_Tree_Query_Options * options, GMARK_Tree_Query_Fn fn, void * user, GMARK_Tree_Query_Result * result);

/** @brief gmark_tree_query_selector_each() with a compiled selector. */
GMARK_API GMARK_Tree_Status gmark_tree_query_selector_each_compiled(const GMARK_Tree_Node * scope, const GMARK_CSS_Selector_List * list,
    const GMARK_Tree_Query_Options * options, GMARK_Tree_Query_Fn fn, void * user, GMARK_Tree_Query_Result * result);

/**
 * @brief Whether an element is matched by a selector, with `:scope` the element itself.
 *
 * @param element An element. Not NULL.
 * @param out Receives the answer. Not NULL.
 * @return As gmark_tree_query_selector().
 */
GMARK_API GMARK_Tree_Status gmark_tree_matches(const GMARK_Tree_Node * element, const char * selector, size_t length,
    const GMARK_Tree_Query_Options * options, bool * out, GMARK_Tree_Query_Result * result);

/** @brief gmark_tree_matches() with a compiled selector. */
GMARK_API GMARK_Tree_Status gmark_tree_matches_compiled(const GMARK_Tree_Node * element, const GMARK_CSS_Selector_List * list,
    const GMARK_Tree_Query_Options * options, bool * out, GMARK_Tree_Query_Result * result);

/**
 * @brief The element itself or the nearest ancestor element that a selector matches, with `:scope` the element the call is on.
 *
 * @param out Receives the element, or NULL when there is none. Not NULL.
 * @return As gmark_tree_query_selector().
 */
GMARK_API GMARK_Tree_Status gmark_tree_closest(const GMARK_Tree_Node * element, const char * selector, size_t length,
    const GMARK_Tree_Query_Options * options, GMARK_Tree_Node ** out, GMARK_Tree_Query_Result * result);

/** @brief gmark_tree_closest() with a compiled selector. */
GMARK_API GMARK_Tree_Status gmark_tree_closest_compiled(const GMARK_Tree_Node * element, const GMARK_CSS_Selector_List * list,
    const GMARK_Tree_Query_Options * options, GMARK_Tree_Node ** out, GMARK_Tree_Query_Result * result);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_TREE_TREE_QUERY_H
