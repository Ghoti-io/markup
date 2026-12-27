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
 * What the conditions files share (css_conditions.c, css_media_eval.c). Private.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_CONDITION_INTERNAL_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_CONDITION_INTERNAL_H

#include <ghoti.io/cutil/atomic.h>
#include <ghoti.io/markup/css/css_condition.h>
#include <ghoti.io/markup/macros.h>

#include "css_media_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CSS_DEF_LIST 0
#define CSS_DEF_TRUE 1
#define CSS_DEF_FALSE 2

typedef struct {
  char * name;
  size_t name_length;
  uint8_t kind; ///< CSS_DEF_*.
  GMARK_CSS_Media_List * list;
  uint32_t order; ///< The order of addition.
} css_def;

struct GMARK_CSS_Condition_Defs {
  GCU_Atomic_Int refs;
  GMARK_Allocator alloc;
  bool sealed;
  css_def * items;
  size_t count, cap;
  /* After sealing: the winners, sorted by name. */
  uint32_t * winner;   ///< Indexes into items.
  size_t winner_count;
  uint8_t * cyclic;    ///< Per winner.
  size_t cycle_count;
  uint32_t * cycles;   ///< The winners on a cycle, in the order of the definitions.
};

struct GMARK_CSS_Conditions {
  GCU_Atomic_Int refs;
  GMARK_Allocator alloc;
  const GMARK_CSS_Registry * registry;
  GMARK_CSS_Media_Environment env;
  bool custom_media;
  size_t max_work;
  GMARK_CSS_Support_Policy policy;
  const GMARK_CSS_Element_Interface * iface;
  struct GMARK_CSS_Condition_Defs * defs; ///< Sealed; never NULL (an empty one stands for none).
  GMARK_CSS_Container_Interface container; ///< A copy of the caller's; `size` 0 when the caller gave none.
  /** Where the styles of containers are read from when `container.computed_style` is NULL: set only in the copy a document makes to find the container of a `cq*` unit. */
  const GMARK_CSS_Computed_Style * (*fallback_style)(void * user, GMARK_CSS_Element_Handle element, GMARK_CSS_Container_Pseudo pseudo);
  void * fallback_user;
  size_t max_requests;
};

typedef struct {
  const struct GMARK_CSS_Media_List_Internal * in;
  uint32_t node;
  uint32_t idx;
  int32_t def; ///< >= 0: a custom media definition (node is MQ_NONE and idx is the query of its list).
  uint8_t acc;
} eframe;

/// A request for a query container: a name (NULL: any) and the kinds of feature asked (MQC_*).
typedef struct {
  char * name;      ///< Owned by the call (a copy: the query the name was read from may be freed while the call lives on).
  size_t name_len;
  uint32_t mask;
} cq_request;

/// The query container of an element for a request (NULL: none), the memo of a walk up the ancestors.
typedef struct {
  const void * element;
  uint32_t request;     ///< Index into the request table, plus one (0: the slot is empty).
  const void * container;
  uint8_t pseudo;       ///< GMARK_CSS_Container_Pseudo of `container`.
} cq_cache_entry;

/// The answer of a container condition for a container: (container, root node) to a three-valued result.
typedef struct {
  const void * container;
  uint8_t pseudo;       ///< GMARK_CSS_Container_Pseudo of `container`.
  size_t serial;        ///< The serial of the list the root is of (0: the slot is empty); never an address, which a freed list leaves for the next one.
  uint32_t root;        ///< The node of the root query in that list.
  uint32_t tree;        ///< The tree context of the rule the condition is of (css_cq_rule_tree), or CSS_CQ_NO_RULE_TREE: one list can be a rule of sheets in two trees, and a tree-counting function answers by it.
  uint8_t result;
  uint32_t side_start;  ///< The reads of other containers that evaluating the condition made (the call's `side` pool): what a later element that is answered from this entry reads too.
  uint32_t side_n;
  uint16_t assumed;     ///< The font metrics assumed in answering (GMARK_CSS_Assumed_Metric): what a later element that is answered from this entry rests on too.
} cq_result_entry;

/// One read of a container by an element: the report of css_container_reads.c (GMARK_CSS_Container_Read).
typedef struct {
  const void * element;
  const void * pseudo;     ///< The caller's identity of the pseudo-element (never dereferenced), or NULL.
  const void * container;  ///< NULL with GMARK_CSS_CONTAINER_READ_UNNAMED.
  uint8_t container_pseudo; ///< GMARK_CSS_Container_Pseudo of `container`.
  uint32_t kinds;
  uint16_t assumed;        ///< GMARK_CSS_Assumed_Metric of the answers about this container.
} cq_read;

/// A read made while a condition was evaluated, kept with its memoized answer.
typedef struct {
  const void * container;
  uint8_t pseudo;
  uint32_t kinds;
  uint16_t assumed;
} cq_side;

/// The answer of a supports declaration for the evaluation in progress, by its text: a declaration that a condition repeats is parsed once.
typedef struct {
  uint64_t hash;
  char * key;       ///< name, a NUL, value (the call's own copy); NULL: the slot is empty.
  size_t key_len;
  uint8_t result;   ///< 1 supported, 0 not.
} cq_decl_entry;

struct GMARK_CSS_Condition_Call_Internal {
  GMARK_Allocator alloc;
  cq_decl_entry * decls;
  size_t decls_cap, decls_used;
  const void * owner; ///< The defs the memo is for.
  uint8_t * memo;     ///< Per winning definition: 0 not yet, 1 true, 2 false.
  size_t memo_n;
  eframe * stack;
  size_t cap;
  cq_request * reqs;  ///< The distinct requests of the call.
  size_t nreq, capreq;
  cq_cache_entry * cache;  ///< Open addressing by (element, request).
  size_t cache_used, cache_cap;
  cq_result_entry * results;
  size_t results_used, results_cap;
  const void ** path;  ///< Scratch of a walk up the ancestors.
  size_t path_cap;
  /* the container-query dependency report (css_container_reads.c); all of it empty and unallocated unless the caller asked */
  bool track;              ///< The caller asked for the report.
  bool merge_pseudo;       ///< A read of a pseudo-element's style is a line of its element (a document's report).
  bool reads_failed;       ///< A read could not be kept (memory): the report is incomplete until the call is reset.
  cq_read * reads;
  size_t nreads, capreads;
  size_t * rindex;         ///< Open addressing over `reads` (index plus one; 0 is empty).
  size_t rindex_cap;
  cq_side * side;
  size_t nside, capside;
  bool collecting;         ///< An evaluation is in progress, and the reads it makes go to `side` as well.
  bool subj_active;        ///< A style computation is in progress for (subj_element, subj_pseudo): the reads are its.
  const void * subj_element;
  const void * subj_pseudo;
  size_t unit_cb, unit_helper, cond_cb, cond_helper; ///< Callbacks the computation made for a container length or a container condition, and how many of them reached the library's own answer.
};

/// The winner index of a name, or -1.
int css_defs_find(const struct GMARK_CSS_Condition_Defs * d, const char * name, size_t length);
bool css_defs_is_cyclic(const struct GMARK_CSS_Condition_Defs * d, size_t winner);
int css_defs_kind(const struct GMARK_CSS_Condition_Defs * d, size_t winner);
const struct GMARK_CSS_Media_List_Internal * css_defs_list(const struct GMARK_CSS_Condition_Defs * d, size_t winner);

GMARK_CSS_Tristate css_tri_not(GMARK_CSS_Tristate a);
GMARK_CSS_Tristate css_tri_and(GMARK_CSS_Tristate a, GMARK_CSS_Tristate b);
GMARK_CSS_Tristate css_tri_or(GMARK_CSS_Tristate a, GMARK_CSS_Tristate b);

/// One supports leaf (a declaration, selector(), font-tech() ...) against the conditions.
bool css_decl_memo_get(const struct GMARK_CSS_Condition_Call_Internal * ci, const char * name, size_t nl, const char * value, size_t vl, bool * result);
GMARK_CSS_Status css_decl_memo_put(struct GMARK_CSS_Condition_Call_Internal * ci, const char * name, size_t nl, const char * value, size_t vl, bool result);
void css_decl_memo_clear(struct GMARK_CSS_Condition_Call_Internal * ci);
void css_decl_memo_free(struct GMARK_CSS_Condition_Call_Internal * ci);
GMARK_CSS_Tristate css_supports_eval_leaf(const GMARK_CSS_Conditions * c, const mq_node * n, GMARK_CSS_Status * status, const char ** detail);

/// One media feature node against an environment. A failure is in *status (and *detail), the answer is then meaningless.
GMARK_CSS_Tristate css_mq_eval_feature(const GMARK_CSS_Media_Environment * e, const struct GMARK_CSS_Media_List_Internal * in, const mq_node * n, GMARK_CSS_Status * status,
    const char ** detail, uint32_t * assumed);

/// A conditions object as `base` but with the `@custom-media` definitions `defs`, which it seals and retains; NULL for want of memory.
GMARK_CSS_Conditions * css_conditions_with_defs(const GMARK_CSS_Conditions * base, struct GMARK_CSS_Condition_Defs * defs);

/// Evaluate the query node `qnode` of `list`; the call's memo must have been prepared with css_conditions_prepare_call().
GMARK_CSS_Status css_conditions_eval_query(const GMARK_CSS_Conditions * c, GMARK_CSS_Condition_Call * call, const struct GMARK_CSS_Media_List_Internal * list, uint32_t qnode,
    GMARK_CSS_Tristate * out);

struct css_cq_ctx;

/// Evaluate the query node `qnode` of `list` with a query container (`cq` NULL: a media query or a supports condition).
GMARK_CSS_Status css_conditions_eval_query_cq(const GMARK_CSS_Conditions * c, GMARK_CSS_Condition_Call * call, const struct GMARK_CSS_Media_List_Internal * list,
    uint32_t qnode, struct css_cq_ctx * cq, GMARK_CSS_Tristate * out);

/// A size feature node against a query container; a style, scroll-state or anchored feature node. Failures are in *status and *detail.
GMARK_CSS_Tristate css_cq_eval_size(struct css_cq_ctx * cq, const struct GMARK_CSS_Media_List_Internal * in, const mq_node * n, GMARK_CSS_Status * status, const char ** detail);
GMARK_CSS_Tristate css_cq_eval_sub(struct css_cq_ctx * cq, const struct GMARK_CSS_Media_List_Internal * in, const mq_node * n, GMARK_CSS_Status * status, const char ** detail);

/// Release what a call holds for containers (css_container.c).
void css_cq_call_free(struct GMARK_CSS_Condition_Call_Internal * ci);

/// Make the call ready for `c` (allocate its internal block, size the memo to the definitions).
GMARK_CSS_Status css_conditions_prepare_call(const GMARK_CSS_Conditions * c, GMARK_CSS_Condition_Call * call);

#ifdef __cplusplus
}
#endif

#endif
