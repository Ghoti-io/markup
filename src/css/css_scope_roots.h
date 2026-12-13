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
 * The scoping roots of an `@scope` for an element (CSS Cascade 6, "Scoping Roots" and "Scoping Limits"), kept for each element of a tree and made from its parent's. Private.
 *
 * The roots an element has are those its parent has that no limit reached by the element takes away, and the element itself if it is one. So they are a list that shares its tail with the
 * parent's: an element costs what it adds and what it takes away, not its depth. A limit that says nothing of `:scope`, or `:scope x`, takes away every root above a point, which is one mark
 * (`ceil`, the depth above which no root is left); `:scope > x` and its kind take away the one root a fixed number of parents up; only a limit that reads the root in another way is asked of
 * each root there is. In a scope inside another, a root also needs one of the outer roots it was found under to be one still.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_SCOPE_ROOTS_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_SCOPE_ROOTS_H

#include <ghoti.io/markup/macros.h>

#include "css_match_internal.h"
#include "css_sheet_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

/// One root in a list, nearest first. Immutable.
typedef struct css_scope_node {
  El el;
  uint32_t depth;                      ///< Of `el`, counted from the top of the chain: greater for a nearer root.
  uint32_t length;                     ///< The nodes from here to the end.
  const struct css_scope_node * next;  ///< The next root up.
  const struct css_scope_node * jump;  ///< A node further up, so that a search costs the logarithm of the roots.
  const struct css_scope_node * outer; ///< In a scope inside another: the roots of the outer scope this one is a root under.
  uint32_t outer_ceil;                 ///< Those of them of this depth and more.
} css_scope_node;

/// The roots of one `@scope` for one element.
typedef struct css_scope_state {
  const css_scope_node * head;          ///< The nearest; those of a depth below `ceil` are gone, and so are all after them.
  const struct css_scope_state * outer; ///< In a scope inside another, whose start needs an outer root: the outer scope's roots for the same element.
  uint32_t ceil;
  uint32_t depth;                       ///< Of the element.
} css_scope_state;

/// What the roots are looked for in: one placement of a sheet in one tree scope.
typedef struct {
  struct GMARK_CSS_Selector_Match_Context * ctx;
  size_t uid;                          ///< The placement's, for the memo.
  const sheet_scope * scope0;          ///< The `@scope` of an `@import scope()`, or NULL.
  El implicit_root;                    ///< The implicit scoping root, or NULL.
  const void * shadow_scope;           ///< With no implicit root: the tree scope whose host is it, or NULL.
  El orig_scope;                       ///< What `:scope` is outside every `@scope`.
} css_scope_env;

/// How a selector of an `@scope` reads the scoping root.
typedef enum {
  CSS_SCOPE_SEL_INDEPENDENT, ///< Not at all.
  CSS_SCOPE_SEL_BELOW,       ///< `:scope x` and more after it, `:scope` alone at the left and nowhere else: it matches under every root above one it matches under.
  CSS_SCOPE_SEL_FIXED,       ///< `:scope > x > y` (and siblings of those) with `:scope` at the left alone: only the root `*up` parents above the element can match.
  CSS_SCOPE_SEL_GENERAL      ///< Any other way: each root has its own answer.
} css_scope_selector_kind;

/// Classify a selector. `nest` is what `&` stands for in it. `*up` receives the parents of CSS_SCOPE_SEL_FIXED.
css_scope_selector_kind css_scope_classify(const GMARK_CSS_Complex * cx, const css_nest * nest, size_t * up);

/// The roots `sc` has for `element`, in `*out` (valid until the match context's memos are cleared). False when the match context failed.
bool css_scope_roots(const css_scope_env * env, const sheet_scope * sc, El element, const css_scope_state ** out);

/// The nearest root after `from` (NULL: the nearest of all), or NULL. Only roots that are roots still are given.
const css_scope_node * css_scope_next(const css_scope_state * s, const css_scope_node * from);

/// The root of depth `depth`, or NULL.
const css_scope_node * css_scope_at(const css_scope_state * s, uint32_t depth);

/**
 * The nearest root `accepts` answers true for, where it answers true for every root above one it answers true for (CSS_SCOPE_SEL_BELOW): the furthest is asked first (refused: none will do), then the
 * nearest, then a binary search, so the questions are no more than the logarithm of the roots. NULL when there is none, and when the match context failed.
 */
const css_scope_node * css_scope_nearest_accepting(const css_scope_env * env, const css_scope_state * s, bool (*accepts)(void * user, El root), void * user);

/// Free the lists of a match context.
void css_scope_arena_free(struct GMARK_CSS_Selector_Match_Context * ctx);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_SRC_CSS_CSS_SCOPE_ROOTS_H
