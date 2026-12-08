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
 * The container-query dependency report (css_condition.h, "What an element read of its containers"): which containers a style computation read, for which element and
 * pseudo-element, by kind of read.
 *
 * The report lives in the private block of the caller's @ref GMARK_CSS_Condition_Call and nowhere in a public struct, so that a caller built before it has the same structs;
 * until the caller asks (gmark_css_condition_call_track_reads()) nothing is allocated and nothing is recorded.
 *
 * A read is recorded where the container is *read*, not where its answer is used: the evaluation of a container condition notes the container it selected before it
 * looks at the memo of its answer, so that an element answered from the memo, and a condition that was false, are in the report all the same. What an evaluation read besides
 * the container it selected (a `cq*` unit in a feature value reads the container's own query container; a `style()` that uses a CSS-wide keyword reads the container's parent)
 * is kept with the memoized answer (the `side` pool) and noted again for each element that is answered from it.
 *
 * Whose read it is comes from a frame: gmark_css_style_compute() and gmark_css_rules_collect() open one for the element and the pseudo-element they work on, and the reads of the
 * callbacks that run inside it (the environment's `container_size`, its `condition`) are noted against it, through a thread-local that names the call whose frame is open, because
 * those callbacks are the caller's and may hold no call of their own. A callback that did not reach the library's answer (a `container_size` that does not call
 * gmark_css_container_environment_size()) is counted, and the element is then reported as reading a container the library cannot name (GMARK_CSS_CONTAINER_READ_UNNAMED): never silence.
 */

#include <ghoti.io/markup/css/css_condition.h>
#include <ghoti.io/markup/css/css_container.h>

#include <string.h>

#include "css_container_internal.h"
#include "css_container_reads.h"

/// The internal block of the call whose frame is open on this thread (NULL: none).
static _Thread_local struct GMARK_CSS_Condition_Call_Internal * tls_active;

static size_t read_hash(const cq_read * r) {
  uint64_t h = (uint64_t)(uintptr_t)r->element * 0x9e3779b97f4a7c15ull ^ (uint64_t)(uintptr_t)r->pseudo * 0xc2b2ae3d27d4eb4full ^ (uint64_t)(uintptr_t)r->container * 0xff51afd7ed558ccdull ^ (uint64_t)r->container_pseudo * 0x85ebca6bull;
  h ^= h >> 31;
  h *= 0xff51afd7ed558ccdull;
  h ^= h >> 29;
  return (size_t)h;
}

static bool read_same(const cq_read * a, const cq_read * b) {
  return a->element == b->element && a->pseudo == b->pseudo && a->container == b->container && a->container_pseudo == b->container_pseudo;
}

static GMARK_CSS_Status index_grow(struct GMARK_CSS_Condition_Call_Internal * ci) {
  const size_t ncap = ci->rindex_cap ? ci->rindex_cap * 2 : 64;
  size_t * n = gmark_allocator_calloc(&ci->alloc, ncap, sizeof *n);
  if (!n) {
    return GMARK_CSS_E_OOM;
  }
  for (size_t i = 0; i < ci->nreads; i++) {
    size_t j = read_hash(&ci->reads[i]) & (ncap - 1);
    while (n[j]) {
      j = (j + 1) & (ncap - 1);
    }
    n[j] = i + 1;
  }
  gmark_allocator_free(&ci->alloc, ci->rindex);
  ci->rindex = n;
  ci->rindex_cap = ncap;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status record(struct GMARK_CSS_Condition_Call_Internal * ci, const cq_read * r) {
  if ((ci->nreads + 1) * 2 > ci->rindex_cap) {
    const GMARK_CSS_Status st = index_grow(ci);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  size_t j = read_hash(r) & (ci->rindex_cap - 1);
  while (ci->rindex[j]) {
    cq_read * e = &ci->reads[ci->rindex[j] - 1];
    if (read_same(e, r)) {
      e->kinds |= r->kinds;
      e->assumed |= r->assumed;
      return GMARK_CSS_OK;
    }
    j = (j + 1) & (ci->rindex_cap - 1);
  }
  if (ci->nreads == ci->capreads) {
    const size_t nc = ci->capreads ? ci->capreads * 2 : 32;
    cq_read * g = gmark_allocator_realloc(&ci->alloc, ci->reads, nc * sizeof *g);
    if (!g) {
      return GMARK_CSS_E_OOM;
    }
    ci->reads = g;
    ci->capreads = nc;
  }
  ci->reads[ci->nreads] = *r;
  ci->rindex[j] = ++ci->nreads;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status side_push(struct GMARK_CSS_Condition_Call_Internal * ci, const void * container, uint8_t container_pseudo, uint32_t kinds, uint16_t assumed) {
  if (ci->nside == ci->capside) {
    const size_t nc = ci->capside ? ci->capside * 2 : 16;
    cq_side * g = gmark_allocator_realloc(&ci->alloc, ci->side, nc * sizeof *g);
    if (!g) {
      return GMARK_CSS_E_OOM;
    }
    ci->side = g;
    ci->capside = nc;
  }
  ci->side[ci->nside++] = (cq_side){container, container_pseudo, kinds, assumed};
  return GMARK_CSS_OK;
}

/// Note one read in one call's report, for the call's subject (or `fallback` and no pseudo-element outside a frame).
static GMARK_CSS_Status note_in(struct GMARK_CSS_Condition_Call_Internal * ci, const void * fallback, const void * container, uint8_t container_pseudo, uint32_t kinds, uint16_t assumed) {
  if (!ci->track) {
    return GMARK_CSS_OK;
  }
  cq_read r;
  r.element = ci->subj_active ? ci->subj_element : fallback;
  r.pseudo = ci->subj_active && !ci->merge_pseudo ? ci->subj_pseudo : NULL;
  r.container = container;
  r.container_pseudo = container_pseudo;
  r.kinds = kinds;
  r.assumed = assumed;
  GMARK_CSS_Status st = record(ci, &r);
  if (st != GMARK_CSS_OK) {
    ci->reads_failed = true;
  }
  return st;
}

GMARK_CSS_Status css_cq_note(GMARK_CSS_Condition_Call * call, const void * element, const void * container, uint8_t container_pseudo, uint32_t kinds) {
  return css_cq_note_assumed(call, element, container, container_pseudo, kinds, 0);
}

GMARK_CSS_Status css_cq_note_assumed(GMARK_CSS_Condition_Call * call, const void * element, const void * container, uint8_t container_pseudo, uint32_t kinds, uint16_t assumed) {
  struct GMARK_CSS_Condition_Call_Internal * ci = call ? call->internal : NULL;
  struct GMARK_CSS_Condition_Call_Internal * active = tls_active;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  if (ci && ci->collecting) {
    /* an evaluation of this call is in progress: what it reads besides its container is part of its answer, and goes with the answer into the memo */
    st = side_push(ci, container, container_pseudo, kinds, assumed);
    if (st != GMARK_CSS_OK && ci->track) {
      ci->reads_failed = true;
    }
  }
  if (active) {
    const GMARK_CSS_Status s2 = note_in(active, element, container, container_pseudo, kinds, assumed);
    st = st != GMARK_CSS_OK ? st : s2;
  }
  if (ci && ci != active) {
    const GMARK_CSS_Status s3 = note_in(ci, element, container, container_pseudo, kinds, assumed);
    st = st != GMARK_CSS_OK ? st : s3;
  }
  return st;
}

bool css_cq_reads_wanted(const GMARK_CSS_Condition_Call * call) {
  return tls_active || (call && call->internal && call->internal->track);
}

void css_cq_side_begin(GMARK_CSS_Condition_Call * call, css_cq_side_mark * mark) {
  struct GMARK_CSS_Condition_Call_Internal * ci = call->internal;
  mark->saved = ci->collecting;
  mark->start = ci->nside;
  ci->collecting = css_cq_reads_wanted(call);
}

void css_cq_side_end(GMARK_CSS_Condition_Call * call, const css_cq_side_mark * mark, uint32_t * start, uint32_t * n) {
  struct GMARK_CSS_Condition_Call_Internal * ci = call->internal;
  ci->collecting = mark->saved;
  *start = (uint32_t)mark->start;
  *n = (uint32_t)(ci->nside - mark->start);
}

GMARK_CSS_Status css_cq_side_replay(GMARK_CSS_Condition_Call * call, const void * element, uint32_t start, uint32_t n) {
  struct GMARK_CSS_Condition_Call_Internal * ci = call->internal;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  /* the pool may grow while an inner evaluation is noted again inside an outer one: copy each entry out before using it */
  for (uint32_t i = 0; i < n; i++) {
    const cq_side s = ci->side[start + i];
    const GMARK_CSS_Status s2 = css_cq_note_assumed(call, element, s.container, s.pseudo, s.kinds, s.assumed);
    st = st != GMARK_CSS_OK ? st : s2;
  }
  return st;
}

/* ---- the frame ------------------------------------------------------------------------------------------------ */

void css_cq_frame_begin(css_cq_frame * f, GMARK_CSS_Condition_Call * call, const void * element, const void * pseudo) {
  memset(f, 0, sizeof *f);
  struct GMARK_CSS_Condition_Call_Internal * ci = call ? call->internal : NULL;
  if (!ci || !ci->track) {
    return;
  }
  if (tls_active == ci && ci->subj_active && ci->subj_element == element && ci->subj_pseudo == pseudo) {
    return; /* the frame of the computation that is collecting the rules is already this one */
  }
  f->ci = ci;
  f->prev_active = tls_active;
  f->saved_active = ci->subj_active;
  f->saved_element = ci->subj_element;
  f->saved_pseudo = ci->subj_pseudo;
  f->saved_unit_cb = ci->unit_cb;
  f->saved_unit_helper = ci->unit_helper;
  f->saved_cond_cb = ci->cond_cb;
  f->saved_cond_helper = ci->cond_helper;
  f->failed_before = ci->reads_failed;
  tls_active = ci;
  ci->subj_active = true;
  ci->subj_element = element;
  ci->subj_pseudo = pseudo;
  ci->unit_cb = ci->unit_helper = ci->cond_cb = ci->cond_helper = 0;
}

bool css_cq_frame_end(css_cq_frame * f) {
  struct GMARK_CSS_Condition_Call_Internal * ci = f->ci;
  if (!ci) {
    return true;
  }
  /* a callback of the caller that answered a container length or a container condition without the library's answer read some container we cannot name */
  if (ci->unit_cb > ci->unit_helper) {
    (void)note_in(ci, NULL, NULL, GMARK_CSS_CONTAINER_NO_PSEUDO, GMARK_CSS_CONTAINER_READ_UNIT | GMARK_CSS_CONTAINER_READ_UNNAMED, 0);
  }
  if (ci->cond_cb > ci->cond_helper) {
    (void)note_in(ci, NULL, NULL, GMARK_CSS_CONTAINER_NO_PSEUDO, GMARK_CSS_CONTAINER_READ_ALL | GMARK_CSS_CONTAINER_READ_UNNAMED, 0);
  }
  const bool ok = f->failed_before || !ci->reads_failed;
  tls_active = f->prev_active;
  ci->subj_active = f->saved_active;
  ci->subj_element = f->saved_element;
  ci->subj_pseudo = f->saved_pseudo;
  ci->unit_cb = f->saved_unit_cb;
  ci->unit_helper = f->saved_unit_helper;
  ci->cond_cb = f->saved_cond_cb;
  ci->cond_helper = f->saved_cond_helper;
  f->ci = NULL;
  return ok;
}

void css_cq_note_failed(GMARK_CSS_Condition_Call * call) {
  if (tls_active) {
    tls_active->reads_failed = true;
  }
  if (call && call->internal && call->internal->track) {
    call->internal->reads_failed = true;
  }
}

void css_cq_note_unit_callback(void) {
  if (tls_active) {
    tls_active->unit_cb++;
  }
}

void css_cq_note_condition_callback(void) {
  if (tls_active) {
    tls_active->cond_cb++;
  }
}

void css_cq_note_unit_helper(void) {
  if (tls_active) {
    tls_active->unit_helper++;
  }
}

void css_cq_note_condition_helper(void) {
  if (tls_active) {
    tls_active->cond_helper++;
  }
}

/* ---- the public report ---------------------------------------------------------------------------------------- */

void css_cq_reads_clear(struct GMARK_CSS_Condition_Call_Internal * ci) {
  if (ci->rindex) {
    memset(ci->rindex, 0, ci->rindex_cap * sizeof *ci->rindex);
  }
  ci->nreads = 0;
  ci->nside = 0;
  ci->reads_failed = false;
}

void css_cq_reads_free(struct GMARK_CSS_Condition_Call_Internal * ci) {
  gmark_allocator_free(&ci->alloc, ci->reads);
  gmark_allocator_free(&ci->alloc, ci->rindex);
  gmark_allocator_free(&ci->alloc, ci->side);
  ci->reads = NULL;
  ci->rindex = NULL;
  ci->side = NULL;
  ci->nreads = ci->capreads = ci->rindex_cap = ci->nside = ci->capside = 0;
  ci->reads_failed = false;
}

GMARK_CSS_Status gmark_css_condition_call_track_reads(const GMARK_CSS_Conditions * conditions, GMARK_CSS_Condition_Call * call, bool track) {
  if (!conditions || !call) {
    return GMARK_CSS_E_INVALID;
  }
  if (track) {
    const GMARK_CSS_Status st = css_conditions_prepare_call(conditions, call);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    call->internal->track = true;
    return GMARK_CSS_OK;
  }
  if (call->internal) {
    call->internal->track = false;
    css_cq_reads_free(call->internal);
  }
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status reads_status(const GMARK_CSS_Condition_Call * call) {
  if (!call || !call->internal || !call->internal->track) {
    return GMARK_CSS_E_INVALID;
  }
  return call->internal->reads_failed ? GMARK_CSS_E_OOM : GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_condition_call_read_count(const GMARK_CSS_Condition_Call * call, size_t * count) {
  if (!count) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_CSS_Status st = reads_status(call);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  *count = call->internal->nreads;
  return GMARK_CSS_OK;
}

static void fill(const cq_read * r, GMARK_CSS_Container_Read * out) {
  GMARK_CSS_Container_Read full;
  memset(&full, 0, sizeof full);
  full.size = sizeof full;
  full.element = r->element;
  full.pseudo = r->pseudo;
  full.container = r->container;
  full.container_pseudo = (GMARK_CSS_Container_Pseudo)r->container_pseudo;
  full.kinds = r->kinds;
  full.assumed = r->assumed;
  /* a caller built before a field was added has a shorter struct: it gets the fields it knows */
  const size_t had = out->size;
  const size_t n = had < sizeof full ? had : sizeof full;
  memcpy(out, &full, n);
  out->size = had;
}

GMARK_CSS_Status gmark_css_condition_call_read(const GMARK_CSS_Condition_Call * call, size_t index, GMARK_CSS_Container_Read * out) {
  if (!out || out->size < sizeof(size_t)) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_CSS_Status st = reads_status(call);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (index >= call->internal->nreads) {
    return GMARK_CSS_E_INVALID;
  }
  fill(&call->internal->reads[index], out);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_condition_call_visit_readers(const GMARK_CSS_Condition_Call * call, GMARK_CSS_Element_Handle container, GMARK_CSS_Container_Pseudo container_pseudo,
    uint32_t kinds, bool (*visit)(void * user, const GMARK_CSS_Container_Read * read), void * user) {
  if (!visit) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_CSS_Status st = reads_status(call);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  const struct GMARK_CSS_Condition_Call_Internal * ci = call->internal;
  for (size_t i = 0; i < ci->nreads; i++) {
    const cq_read * r = &ci->reads[i];
    const bool unnamed = (r->kinds & GMARK_CSS_CONTAINER_READ_UNNAMED) != 0;
    if (!(r->kinds & kinds & GMARK_CSS_CONTAINER_READ_ALL)) {
      continue;
    }
    if (!unnamed && (r->container != container || r->container_pseudo != (uint8_t)container_pseudo)) {
      continue;
    }
    GMARK_CSS_Container_Read out;
    out.size = sizeof out;
    fill(r, &out);
    if (!visit(user, &out)) {
      break;
    }
  }
  return GMARK_CSS_OK;
}
