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
 * What the container files share (css_container.c, css_container_style.c, css_rule_index.c). Private.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_CONTAINER_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_CONTAINER_INTERNAL_H

#include <ghoti.io/markup/css/css_condition.h>
#include <ghoti.io/markup/css/css_container.h>
#include <ghoti.io/markup/css/css_logical.h>
#include <ghoti.io/markup/macros.h>

#include "css_condition_internal.h"
#include "css_cq_unit.h"
#include "css_media_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

/// A query container being queried: its style, its kinds, and the things asked of the caller once.
struct css_cq_ctx {
  const GMARK_CSS_Conditions * c;
  GMARK_CSS_Condition_Call * call;
  const GMARK_CSS_Element_Interface * iface;
  GMARK_CSS_Element_Handle container;
  GMARK_CSS_Container_Pseudo container_pseudo;   ///< Which box of `container` it is.
  GMARK_CSS_Element_Handle subject;    ///< The element whose style is being computed: who reads what the evaluation reads (css_container_reads.c).
  const GMARK_CSS_Computed_Style * style;
  uint32_t types;                      ///< GMARK_CSS_CONTAINER_TYPE_*
  GMARK_CSS_Flow flow;
  bool inline_horizontal;
  bool size_loaded, size_ok;
  GMARK_CSS_Container_Metrics size;
  bool scroll_loaded, scroll_ok;
  GMARK_CSS_Container_Scroll_State scroll;
  uint16_t assumed;                    ///< The font metrics assumed in answering so far (GMARK_CSS_Assumed_Metric).
};
typedef struct css_cq_ctx css_cq_ctx;

/// The nearest inclusive ancestor of `start` (its parent's, with `from_element` false) that is a query container for the request; NULL if none. An ancestor may be a pseudo-element that holds
/// the elements below it (`*pseudo`): the `::details-content` between a child of a `details` and the `details`. A candidate of a size query whose box does not contain the querier's
/// (GMARK_CSS_Container_Interface::box_contains) is passed over.
GMARK_CSS_Status css_cq_resolve(const GMARK_CSS_Conditions * c, GMARK_CSS_Condition_Call * call, const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle start,
    bool from_element, const char * name, size_t name_len, uint32_t mask, const css_cq_querier * querier, GMARK_CSS_Element_Handle * out, GMARK_CSS_Container_Pseudo * pseudo);

/// The GMARK_CSS_CONTAINER_READ_* kinds a condition's MQC_* bits ask of its container.
uint32_t css_cq_read_kinds(uint32_t bits);

/// One condition (root) of a container list for an element, memoized by (container, root).
GMARK_CSS_Status css_cq_eval_root(const GMARK_CSS_Conditions * c, GMARK_CSS_Condition_Call * call, const GMARK_CSS_Element_Interface * iface,
    const struct GMARK_CSS_Media_List_Internal * list, uint32_t root, const css_cq_querier * querier, bool from_element, GMARK_CSS_Tristate * out);

/**
 * `text` with its substitution functions replaced as on the query container (css_container_style.c): `*out` (released with gmark_css_serialize_buffer_free()) is what is left. `*known` false, and
 * `*out` NULL: there is no value (the guaranteed-invalid value, or the computation could not be made).
 */
GMARK_CSS_Status css_cq_substitute(css_cq_ctx * cq, const char * text, size_t length, char ** out, size_t * out_length, bool * known);

/// Note in the dependency report that the answer read the style of the root element (a root-relative unit), when anything is listening.
GMARK_CSS_Status css_cq_note_root(css_cq_ctx * cq);

/// A style() feature against the container (css_container_style.c).
GMARK_CSS_Tristate css_cq_eval_style(css_cq_ctx * cq, const struct GMARK_CSS_Media_List_Internal * in, const mq_node * n, GMARK_CSS_Status * status, const char ** detail);

/// What the style queries keep in a call (a compute context), and its release and reset.
void css_cq_style_free(struct GMARK_CSS_Condition_Call_Internal * ci);
void css_cq_style_reset(struct GMARK_CSS_Condition_Call_Internal * ci);

#ifdef __cplusplus
}
#endif

#endif
