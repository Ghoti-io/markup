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
 * The container-query dependency report, as the rest of src/css/ uses it (css_container_reads.c). Private.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_CONTAINER_READS_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_CONTAINER_READS_H

#include <ghoti.io/markup/macros.h>
#include <ghoti.io/markup/css/css_condition.h>

#include "css_condition_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

/// What a computation's frame saves of the call it is opened on.
typedef struct {
  struct GMARK_CSS_Condition_Call_Internal * ci;   ///< NULL: no frame is open (the call does not track, or the frame of this computation is already open).
  struct GMARK_CSS_Condition_Call_Internal * prev_active;
  bool saved_active;
  const void * saved_element;
  const void * saved_pseudo;
  size_t saved_unit_cb, saved_unit_helper, saved_cond_cb, saved_cond_helper;
  bool failed_before;
} css_cq_frame;

/// Open the frame of the computation of (`element`, `pseudo`) on `call`; a call that does not track gets none (and costs nothing).
void css_cq_frame_begin(css_cq_frame * f, GMARK_CSS_Condition_Call * call, const void * element, const void * pseudo);

/// Close it. False: a read could not be kept (memory) during the frame, and the computation must fail with GMARK_CSS_E_OOM.
bool css_cq_frame_end(css_cq_frame * f);

/// Note that the element read `container` (NULL: any; `container_pseudo` says which box of it) in the way `kinds` says (GMARK_CSS_CONTAINER_READ_*): in the report of the call whose frame is open, and of `call` when it tracks.
/// `element` is the reader when no frame is open. OOM is also kept in the report (it is incomplete); the status is for the callers that can return one.
GMARK_CSS_Status css_cq_note(GMARK_CSS_Condition_Call * call, const void * element, const void * container, uint8_t container_pseudo, uint32_t kinds);

/// css_cq_note() with the font metrics (GMARK_CSS_Assumed_Metric) that the answer about the container rested on.
GMARK_CSS_Status css_cq_note_assumed(GMARK_CSS_Condition_Call * call, const void * element, const void * container, uint8_t container_pseudo, uint32_t kinds, uint16_t assumed);

/** A step that makes a container length (an out of memory the `bool` callback cannot return) did not finish: the report of the open computation, and of `call`, is incomplete and the computation fails. */
void css_cq_note_failed(GMARK_CSS_Condition_Call * call);

/// Whether anything is listening: a frame is open on this thread, or `call` tracks.
bool css_cq_reads_wanted(const GMARK_CSS_Condition_Call * call);

/// The bracket of one evaluation of a container condition: the reads it makes besides its container are kept with its answer.
typedef struct {
  bool saved;
  size_t start;
} css_cq_side_mark;
void css_cq_side_begin(GMARK_CSS_Condition_Call * call, css_cq_side_mark * mark);
void css_cq_side_end(GMARK_CSS_Condition_Call * call, const css_cq_side_mark * mark, uint32_t * start, uint32_t * n);

/// Note again, for `element`, the reads that an answer came with.
GMARK_CSS_Status css_cq_side_replay(GMARK_CSS_Condition_Call * call, const void * element, uint32_t start, uint32_t n);

/// A callback of the caller was asked for a container length (a `cq*` unit) or a container condition (`if()`, a function body), and the library's own answer to each
/// (gmark_css_container_environment_size(), gmark_css_conditions_condition_element()) was asked for. A computation that made more of the first than the second has a callback the library cannot see.
void css_cq_note_unit_callback(void);
void css_cq_note_condition_callback(void);
void css_cq_note_unit_helper(void);
void css_cq_note_condition_helper(void);

void css_cq_reads_clear(struct GMARK_CSS_Condition_Call_Internal * ci);
void css_cq_reads_free(struct GMARK_CSS_Condition_Call_Internal * ci);

#ifdef __cplusplus
}
#endif

#endif
