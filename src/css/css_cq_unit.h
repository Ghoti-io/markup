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
 * Who answers a container query length (`cqw` ... `cqmax`) when the environment has no `container_size` callback, and where the search for the query container of the computation in progress
 * begins. Both are set around a computation and restored after it, per thread, because the computations that reach a unit (a style, a keyframe, the value of a `style()` query) are made from
 * several places with no argument that could carry them. Private.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_CQ_UNIT_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_CQ_UNIT_H

#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/css/css_computed.h>
#include <ghoti.io/markup/css/css_condition.h>
#include <ghoti.io/markup/css/css_selector.h>

#ifdef __cplusplus
extern "C" {
#endif

/// What a resolver says about one axis.
typedef enum {
  CSS_CQ_UNIT_NOT_MINE,     ///< The computation is not one the resolver answers for.
  CSS_CQ_UNIT_SIZE,         ///< The size of the query container.
  CSS_CQ_UNIT_NO_CONTAINER, ///< No eligible query container: the small viewport (Conditional 5).
  CSS_CQ_UNIT_FAILED        ///< It cannot be answered: `*status`, and `*name` for what is missing.
} css_cq_unit_answer;

/// Who asks for a query container: `reader` is the element the dependency report names, `element` the querying element of Conditional 5 (the container whose condition is being read, for a unit
/// in a size feature), `of_pseudo` and `pseudo` which pseudo-element of it, as GMARK_CSS_Container_Interface::box_contains is told.
typedef struct {
  GMARK_CSS_Element_Handle reader;
  GMARK_CSS_Element_Handle element;
  bool of_pseudo;
  const GMARK_CSS_Selector_List * pseudo;
} css_cq_querier;

/// The pseudo-element whose style is being made on this thread, by name: the computation below knows only that it is one. `element` NULL: none.
typedef struct {
  const void * element;
  const GMARK_CSS_Selector_List * list;
} css_cq_style_pseudo;

/// Make `pseudo` the one of this thread and return the one it replaces, which the caller puts back.
css_cq_style_pseudo css_cq_style_pseudo_set(css_cq_style_pseudo pseudo);

/// The querier for the style of `element` being made (or for a call about it): `from_element` says the search begins with the element, which only a pseudo-element's does.
css_cq_querier css_cq_querier_of(GMARK_CSS_Element_Handle element, bool from_element);

typedef struct css_cq_resolver {
  /** `from_element`: the walk begins at `element` itself (the style is a pseudo-element's that may query its originating element), not at its parent. */
  css_cq_unit_answer (*size)(void * user, const GMARK_CSS_Compute_Context * context, GMARK_CSS_Element_Handle element, bool from_element, GMARK_CSS_Container_Axis axis, double * px,
      GMARK_CSS_Status * status, const char ** name);
  void * user;
} css_cq_resolver;

/// Make `resolver` (NULL: none) the one of this thread, and return the one it replaces, which the caller puts back.
const css_cq_resolver * css_cq_resolver_set(const css_cq_resolver * resolver);

const css_cq_resolver * css_cq_resolver_get(void);

/// The computation in progress on this thread: the element, and whether its search begins with the element.
typedef struct {
  const void * element;
  bool from_element;
} css_cq_subject;

/// Make `subject` the computation of this thread and return the one it replaces, which the caller puts back.
css_cq_subject css_cq_subject_set(css_cq_subject subject);

/**
 * The size of the query container on an axis, with the cases a computation tells apart: SIZE; NO_CONTAINER (none qualifies, or the one
 * that does has no principal box); FAILED (a container qualifies and the conditions have no `content_box` callback, or the search itself failed). The search begins above `querier->element`, or at
 * it with `from_element`. `iface` is the tree the search walks: the one of the evaluation that reads the unit, which is not always the conditions object's.
 */
css_cq_unit_answer css_cq_unit_size(const GMARK_CSS_Conditions * conditions, GMARK_CSS_Condition_Call * call, const GMARK_CSS_Element_Interface * iface, const css_cq_querier * querier,
    bool from_element, GMARK_CSS_Container_Axis axis, double * px, GMARK_CSS_Status * status, const char ** name);

/**
 * Whether the style of the pseudo-element `pseudo` of `element` may query that element, its originating element: every pseudo-element but `::part()` and `::slotted()`, which stand for elements of
 * their own, and `::scroll-marker-group` and `::scroll-button()`, whose boxes are siblings of the originating element. On the root element those two boxes are children of it (CSS Overflow 5:
 * "When originating from the root element, the generated pseudo-element's box is the first child ... of the originating element"), so there they query it too. The root is the element with neither a
 * parent nor a containing shadow host, as `iface` tells it; with no `iface` (or no `element`) it cannot be told and the answer for the two is false. False for a NULL `pseudo`.
 */
bool css_pseudo_queries_originating(const GMARK_CSS_Selector_List * pseudo, const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element);

/// Forget the memo of a call and keep its dependency report.
void css_cq_call_forget_memo(GMARK_CSS_Condition_Call * call);

#ifdef __cplusplus
}
#endif

#endif
