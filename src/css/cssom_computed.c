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
 * `getComputedStyle()` (css_cssom_computed.h): the computed declaration, the document's session, the style cache.
 *
 * **The declaration is a block of resolved values.** A computed declaration is an ordinary `GMARK_CSSOM_Decl` whose block is made again, whole, whenever a read finds the pair
 * (generation, tree version) moved: `length`, `item`, `getPropertyValue`, `getPropertyPriority` and the typed value are the code every owner uses, over a block that
 * cssom_resolved.c made. Nothing is added to the read path but the validation at its start.
 *
 * **The chain.** The style of an element is computed from the style of its inheritance parent. A read walks up from the element until it meets a cached style (or the root),
 * then computes down, caching each, so that n reads over a chain of depth d cost d computes the first time and none after (`computed_computes`). Where the cache cannot be relied on to hold
 * every ancestor (a style has been dropped, or the chain is longer than the bound), the chain of the element read last is kept beside it (css_cmps::spine), so that reading the elements of a
 * deep tree in tree order still costs one compute each. The cache is dropped whole when
 * the pair moves, so no entry ever answers for a state it was not made in; it is bounded (`max_cached_styles`), the entry cached first going first, so that what it holds is
 * a function of the sequence of reads and never of a clock, and the answer never depends on it.
 */

#include <float.h>
#include <stdio.h>
#include <string.h>

#include <ghoti.io/markup/css/css_container.h>
#include <ghoti.io/markup/animation/css_animations.h>
#include "css_position_try_internal.h"
#include "css_condition_internal.h"
#include "css_cq_unit.h"
#include "css_anim_internal.h"
#include "css_compute_internal.h"
#include "css_intern.h"
#include "css_match_internal.h"
#include "css_readings.h"
#include "css_internal.h"
#include "cssom_computed_internal.h"
#include "cssom_doc_internal.h"
#include "css_element_internal.h"
#include "css_fndef.h"
#include "css_html_hints_internal.h"
#include "css_html_ua_internal.h"

#define DEFAULT_MAX_CACHED_STYLES 65536u
#define MAX_CHAIN 100000u

/* ---- the session ---------------------------------------------------------------------------------------------------------------------------------- */

css_cmps * css_cmps_get(css_core * core) {
  if (!core->cs) {
    core->cs = gmark_allocator_calloc(&core->alloc, 1, sizeof(css_cmps));
  }
  return core->cs;
}

static size_t max_cached(const css_core * core) {
  return core->config.max_cached_styles ? core->config.max_cached_styles : DEFAULT_MAX_CACHED_STYLES;
}

static size_t hash_element(const void * p) {
  uint64_t x = (uint64_t)(uintptr_t)p;
  x ^= x >> 33;
  x *= 0xff51afd7ed558ccdULL;
  x ^= x >> 33;
  return (size_t)x;
}

static css_rec * rec_find(const css_cmps * cs, const void * element) {
  if (!cs->nbuckets) {
    return NULL;
  }
  for (css_rec * r = cs->buckets[hash_element(element) & (cs->nbuckets - 1)]; r; r = r->hnext) {
    if (r->element == element) {
      return r;
    }
  }
  return NULL;
}

static void rec_grow(css_core * core, css_cmps * cs) {
  const size_t cap = cs->nbuckets ? cs->nbuckets * 2 : 64;
  css_rec ** fresh = gmark_allocator_calloc(&core->alloc, cap, sizeof *fresh);
  if (!fresh) {
    return;   /* the chains just stay longer */
  }
  for (size_t i = 0; i < cs->nbuckets; i++) {
    css_rec * r = cs->buckets[i];
    while (r) {
      css_rec * next = r->hnext;
      const size_t at = hash_element(r->element) & (cap - 1);
      r->hnext = fresh[at];
      fresh[at] = r;
      r = next;
    }
  }
  gmark_allocator_free(&core->alloc, cs->buckets);
  cs->buckets = fresh;
  cs->nbuckets = cap;
}

/// The record of an element, made if there is none; NULL on memory.
static css_rec * rec_get(css_core * core, css_cmps * cs, const void * element) {
  css_rec * r = rec_find(cs, element);
  if (r) {
    return r;
  }
  if (cs->nrecs >= cs->nbuckets * 2) {
    rec_grow(core, cs);
  }
  if (!cs->nbuckets) {
    return NULL;
  }
  r = gmark_allocator_calloc(&core->alloc, 1, sizeof *r);
  if (!r) {
    return NULL;
  }
  r->element = element;
  const size_t at = hash_element(element) & (cs->nbuckets - 1);
  r->hnext = cs->buckets[at];
  cs->buckets[at] = r;
  cs->nrecs++;
  return r;
}

static void rec_unlink_free(css_core * core, css_cmps * cs, css_rec * r) {
  css_rec ** pp = &cs->buckets[hash_element(r->element) & (cs->nbuckets - 1)];
  while (*pp && *pp != r) {
    pp = &(*pp)->hnext;
  }
  if (*pp) {
    *pp = r->hnext;
  }
  cs->nrecs--;
  gmark_allocator_free(&core->alloc, r);
}

/// The value version of one element or pseudo-element: the hash (css_style_version_hash()) of the style it was last seen with, and the version that stands for that value.
typedef struct css_ver {
  struct css_ver * next;
  char * key;                                   ///< The pseudo-element as css_pseudo_target() names it, "" for the element (NULL for the element).
  size_t key_length;
  uint64_t version;
  uint64_t epoch;                               ///< css_cmps::epoch when the hash was last compared: while it is the same nothing a style is made from has moved, and the version stands unasked.
  unsigned char hash[GMARK_CSS_COMPUTED_HASH_LENGTH];
} css_ver;

static void ver_free(css_core * core, css_ver * v) {
  gmark_allocator_free(&core->alloc, v->key);
  gmark_allocator_free(&core->alloc, v);
}

/// Where the version of the pseudo-element `key` (of the element: a length of 0) is linked in the record, or would be.
static css_ver ** ver_link(css_rec * r, const char * key, size_t key_length) {
  css_ver ** at = &r->vers;
  while (*at && !((*at)->key_length == key_length && (key_length == 0 || memcmp((*at)->key, key, key_length) == 0))) {
    at = &(*at)->next;
  }
  return at;
}

static void vers_free_all(css_core * core, css_rec * r) {
  while (r->vers) {
    css_ver * v = r->vers;
    r->vers = v->next;
    ver_free(core, v);
  }
}

static void choice_free(css_core * core, css_choice * c) {
  if (c) {
    gmark_allocator_free(&core->alloc, c->key);
    gmark_allocator_free(&core->alloc, c->entry);
    gmark_allocator_free(&core->alloc, c->base);
    gmark_allocator_free(&core->alloc, c);
  }
}

static void choices_free_all(css_core * core, css_rec * r) {
  while (r->choices) {
    css_choice * c = r->choices;
    r->choices = c->next;
    choice_free(core, c);
  }
}

/// Drop every recorded position option.
static void choices_forget(css_core * core, css_cmps * cs) {
  for (size_t i = 0; i < cs->nbuckets; i++) {
    css_rec * r = cs->buckets[i];
    while (r) {
      css_rec * next = r->hnext;
      if (r->choices) {
        choices_free_all(core, r);
        if (!r->style && !r->decls && !r->vers && !r->spine_at) {
          css_rec ** pp = &cs->buckets[i];
          while (*pp != r) {
            pp = &(*pp)->hnext;
          }
          *pp = r->hnext;
          cs->nrecs--;
          gmark_allocator_free(&core->alloc, r);
        }
      }
      r = next;
    }
  }
}

static void rec_maybe_free(css_core * core, css_cmps * cs, css_rec * r) {
  if (!r->style && !r->decls && !r->vers && !r->spine_at && !r->choices) {
    rec_unlink_free(core, cs, r);
  }
}

static void fifo_remove(css_cmps * cs, css_rec * r) {
  if (!r->in_fifo) {
    return;
  }
  if (r->fprev) {
    r->fprev->fnext = r->fnext;
  }
  else {
    cs->fifo_head = r->fnext;
  }
  if (r->fnext) {
    r->fnext->fprev = r->fprev;
  }
  else {
    cs->fifo_tail = r->fprev;
  }
  r->fprev = r->fnext = NULL;
  r->in_fifo = false;
}

static void highlights_free(css_core * core, css_rec * r) {
  while (r->highlights) {
    css_hl * h = r->highlights;
    r->highlights = h->next;
    gmark_css_computed_free(h->style);
    gmark_allocator_free(&core->alloc, h->name);
    gmark_allocator_free(&core->alloc, h);
  }
}

static void rec_drop_style(css_core * core, css_cmps * cs, css_rec * r) {
  if (!r->spine_at) {
    highlights_free(core, r);
  }
  if (r->style) {
    gmark_css_computed_free(r->style);
    r->style = NULL;
    gmark_css_computed_free(r->content);
    r->content = NULL;
    cs->nstyles--;
  }
  fifo_remove(cs, r);
}

/// Keep the chain's first `keep` elements and drop the rest.
static void spine_truncate(css_core * core, css_cmps * cs, size_t keep) {
  while (cs->nspine > keep) {
    css_held * h = &cs->spine[--cs->nspine];
    gmark_css_computed_free(h->style);
    gmark_css_computed_free(h->content);
    css_rec * r = rec_find(cs, h->element);
    if (r && r->spine_at == cs->nspine + 1) {
      r->spine_at = 0;
      if (!r->style) {
        highlights_free(core, r);
      }
      rec_maybe_free(core, cs, r);
    }
  }
}

/// What the record knows of the element's ancestors, emptied when it is of an earlier state.
static void rec_current(const css_cmps * cs, css_rec * r) {
  if (r->epoch != cs->epoch) {
    r->epoch = cs->epoch;
    r->connected = false;
    r->hidden = 0;
    r->pseudo_asked = 0;
    r->pseudo_declared = 0;
  }
}

/// Cache a style for an element (one count taken); the oldest entries go past the bound. False when there was no memory for the record: the elements below could then not find it as a container.
/// `connected` says that the top of the element's chain is the document element.
static bool cache_put(css_core * core, css_cmps * cs, const void * element, GMARK_CSS_Computed_Style * style, bool connected) {
  css_rec * r = rec_get(core, cs, element);
  if (!r) {
    return false;
  }
  rec_drop_style(core, cs, r);
  rec_current(cs, r);
  r->connected = connected;
  r->style = gmark_css_computed_retain(style);
  cs->nstyles++;
  r->in_fifo = true;
  r->fprev = cs->fifo_tail;
  r->fnext = NULL;
  if (cs->fifo_tail) {
    cs->fifo_tail->fnext = r;
  }
  else {
    cs->fifo_head = r;
  }
  cs->fifo_tail = r;
  while (cs->nstyles > max_cached(core) && cs->fifo_head) {
    css_rec * old = cs->fifo_head;
    rec_drop_style(core, cs, old);
    core->counters.computed_cache_evictions++;
    cs->lossy = true;
    if (old != r) {
      rec_maybe_free(core, cs, old);
    }
    else {
      break;   /* a bound of one: the entry just made stays only until the next */
    }
  }
  return true;
}

static void cache_clear(css_core * core, css_cmps * cs) {
  while (cs->fifo_head) {
    css_rec * r = cs->fifo_head;
    rec_drop_style(core, cs, r);
    rec_maybe_free(core, cs, r);
  }
  cs->lossy = false;
  cs->epoch++;
  if (core->computing > 1) {
    cs->spine_stale = true;
  }
  else {
    spine_truncate(core, cs, 0);
    cs->spine_stale = false;
  }
}

size_t css_computed_cached_styles(const css_core * core) {
  return core->cs ? core->cs->nstyles : 0;
}

/* ---- the registry of computed declarations -------------------------------------------------------------------------------------------------------- */

static void chain_link(css_core * core, css_cmps * cs, GMARK_CSSOM_Decl * d, css_rec * rec) {
  css_comp * c = d->comp;
  c->rec = rec;
  c->rec_prev = NULL;
  c->rec_next = rec->decls;
  if (rec->decls) {
    rec->decls->comp->rec_prev = d;
  }
  rec->decls = d;
  c->all_prev = NULL;
  c->all_next = cs->all_head;
  if (cs->all_head) {
    cs->all_head->comp->all_prev = d;
  }
  cs->all_head = d;
  (void)core;
}

static void all_unlink(css_cmps * cs, GMARK_CSSOM_Decl * d) {
  css_comp * c = d->comp;
  if (c->all_prev) {
    c->all_prev->comp->all_next = c->all_next;
  }
  else if (cs->all_head == d) {
    cs->all_head = c->all_next;
  }
  if (c->all_next) {
    c->all_next->comp->all_prev = c->all_prev;
  }
  c->all_prev = c->all_next = NULL;
}

static void rec_unchain(css_core * core, css_cmps * cs, GMARK_CSSOM_Decl * d) {
  css_comp * c = d->comp;
  css_rec * rec = c->rec;
  if (!rec) {
    return;
  }
  if (c->rec_prev) {
    c->rec_prev->comp->rec_next = c->rec_next;
  }
  else {
    rec->decls = c->rec_next;
  }
  if (c->rec_next) {
    c->rec_next->comp->rec_prev = c->rec_prev;
  }
  c->rec_prev = c->rec_next = NULL;
  c->rec = NULL;
  rec_maybe_free(core, cs, rec);
}

/// Freeze a declaration: it keeps the declarations it has and reads nothing more.
static void comp_detach(css_core * core, css_cmps * cs, GMARK_CSSOM_Decl * d) {
  css_comp * c = d->comp;
  c->detached = true;
  rec_unchain(core, cs, d);
}

void css_computed_forget(GMARK_CSSOM_Decl * d) {
  css_comp * c = d->comp;
  if (!c) {
    return;
  }
  css_core * core = d->obj.core;
  css_cmps * cs = core->cs;
  if (cs) {
    rec_unchain(core, cs, d);
    all_unlink(cs, d);
  }
  gmark_css_selector_list_free(c->pseudo);
  gmark_allocator_free(&core->alloc, c->origins);
  gmark_allocator_free(&core->alloc, c->refused);
  gmark_allocator_free(&core->alloc, c->untimed_custom);
  gmark_allocator_free(&core->alloc, c);
  d->comp = NULL;
}

static void release_now(css_core * core, css_cmps * cs, const void * element) {
  cs->epoch++;   /* what was found about the elements below it is not said of another element made at its address */
  cs->releases++;
  spine_truncate(core, cs, 0);
  css_rec * r = rec_find(cs, element);
  if (!r) {
    return;
  }
  vers_free_all(core, r);
  choices_free_all(core, r);
  cs->lossy = cs->lossy || r->style != NULL;
  rec_drop_style(core, cs, r);
  while (r->decls) {
    GMARK_CSSOM_Decl * d = r->decls;
    css_comp * c = d->comp;
    c->detached = true;
    /* unchain without freeing the record while it is walked */
    r->decls = c->rec_next;
    if (c->rec_next) {
      c->rec_next->comp->rec_prev = NULL;
    }
    c->rec_prev = c->rec_next = NULL;
    c->rec = NULL;
  }
  rec_maybe_free(core, cs, r);
}

void css_computed_element_released(css_core * core, const void * element) {
  css_cmps * cs = core->cs;
  if (!cs) {
    return;
  }
  if (core->computing == 0) {
    release_now(core, cs, element);
    return;
  }
  /* a callback of a read: the read holds its place in the records and the cache, and a style it makes after this call would be cached for the old element. It goes when the
     outermost read ends */
  if (cs->nreleased == cs->released_cap) {
    const size_t grown = cs->released_cap ? cs->released_cap * 2 : 8;
    const void ** bigger = gmark_allocator_realloc(&core->alloc, (void *)cs->released, grown * sizeof *bigger);
    if (!bigger) {
      cs->released_lost = true;
      return;
    }
    cs->released = bigger;
    cs->released_cap = grown;
  }
  cs->released[cs->nreleased++] = element;
}

/// The outermost read ended: the releases made during it take effect.
static void flush_released(css_core * core, css_cmps * cs) {
  if (cs->released_lost) {
    /* an element could not be written down: which records to drop is not known, so all of them go (every declaration is frozen, as at the release of the document) */
    cs->released_lost = false;
    cs->nreleased = 0;
    choices_forget(core, cs);   /* one of them may be of the element that could not be written down, and another made at its address */
    css_computed_teardown(core);
    return;
  }
  for (size_t i = 0; i < cs->nreleased; i++) {
    release_now(core, cs, cs->released[i]);
  }
  cs->nreleased = 0;
}

/// Drop what was made for the styles of the context in use: the match context and the memos of the container queries. The dependency report of `call` is not one of them: it is the caller's
/// until it is turned off or started again (gmark_cssom_document_track_container_reads()), whatever happens to the context.
static void session_drop_memos(css_cmps * cs) {
  gmark_css_selector_match_context_free(cs->match);
  cs->match = NULL;
  if (cs->call_init) {
    css_cq_call_forget_memo(&cs->call);
    css_cq_call_forget_memo(&cs->unit_call);
  }
  cs->pair_valid = false;
}

/// Let go of the context the document made, which borrows `functions`. One that was handed out (gmark_cssom_document_container_interface()) is kept until the document goes, with its functions:
/// a conditions object may hold it. The room for that was reserved when it was handed out, so this cannot fail.
static void session_drop_own(css_cmps * cs, GMARK_CSS_Function_Set * functions) {
  if (cs->own && cs->own_exported && cs->nretired < cs->retired_cap) {
    cs->retired[cs->nretired].ctx = cs->own;
    cs->retired[cs->nretired].fns = css_function_set_hold(functions);
    cs->nretired++;
  }
  else {
    gmark_css_compute_context_free(cs->own);
  }
  cs->own = NULL;
  cs->own_exported = false;
  cs->ctx = NULL;
}

/// Let go of the context of gmark_cssom_document_root_style_at_viewport(): what it was made of (the registrations, the functions, the choice of context) is replaced.
static void session_drop_other(css_cmps * cs) {
  gmark_css_compute_context_free(cs->other);
  cs->other = NULL;
}

void css_computed_teardown(css_core * core) {
  css_cmps * cs = core->cs;
  if (!cs) {
    return;
  }
  cs->nreleased = 0;
  cs->released_lost = false;
  cache_clear(core, cs);
  spine_truncate(core, cs, 0);
  gmark_allocator_free(&core->alloc, cs->spine);
  cs->spine = NULL;
  cs->spine_cap = 0;
  for (size_t i = 0; i < cs->nbuckets; i++) {
    css_rec * r = cs->buckets[i];
    while (r) {
      css_rec * next = r->hnext;
      if (r->vers) {
        vers_free_all(core, r);
        rec_maybe_free(core, cs, r);
      }
      r = next;
    }
  }
  while (cs->all_head) {
    GMARK_CSSOM_Decl * d = cs->all_head;
    all_unlink(cs, d);
    comp_detach(core, cs, d);
  }
  cs->dv_valid = false;
  session_drop_memos(cs);
  gmark_css_selector_list_free(cs->details_content);
  cs->details_content = NULL;
  session_drop_other(cs);
  session_drop_own(cs, core->fns);
}

void css_computed_teardown_soon(css_core * core) {
  if (core->computing > 0) {
    /* a callback of the caller's tree or layout released the handle in the middle of a read: the read goes on with the contexts and the cache it holds */
    core->computed_teardown_pending = true;
    return;
  }
  css_computed_teardown(core);
}

void css_computed_free(css_core * core) {
  css_cmps * cs = core->cs;
  if (!cs) {
    return;
  }
  css_computed_teardown(core);
  css_intern_free(cs->intern);
  choices_forget(core, cs);
  css_resolved_forget_longhands(core, cs);
  if (cs->call_init) {
    gmark_css_condition_call_free(&cs->call);
    gmark_css_condition_call_free(&cs->unit_call);
  }
  for (size_t i = 0; i < cs->nretired; i++) {
    gmark_css_compute_context_free(cs->retired[i].ctx);
    gmark_css_function_set_free(cs->retired[i].fns);
  }
  gmark_allocator_free(&core->alloc, cs->retired);
  gmark_allocator_free(&core->alloc, (void *)cs->released);
  gmark_allocator_free(&core->alloc, cs->buckets);
  gmark_allocator_free(&core->alloc, cs);
  core->cs = NULL;
}

GMARK_CSS_Status gmark_cssom_document_set_compute_context(GMARK_CSSOM_Document * document, const GMARK_CSS_Compute_Context * context) {
  if (!document) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  if (core->computing > 0 || core->in_callback || core->in_finalizer) {
    return GMARK_CSS_E_REENTRANT;   /* the read that is running holds the contexts this would free */
  }
  core->config.compute_context = context;
  css_cmps * cs = core->cs;
  if (!cs) {
    return GMARK_CSS_OK;
  }
  /* every cached style belongs to the context that made it; the values a declaration holds are counted values and outlive it */
  cache_clear(core, cs);
  for (GMARK_CSSOM_Decl * d = cs->all_head; d; d = d->comp->all_next) {
    d->comp->valid = false;
  }
  session_drop_memos(cs);
  session_drop_other(cs);
  session_drop_own(cs, core->fns);
  cs->cepoch++;
  return GMARK_CSS_OK;
}

static bool same_size(const GMARK_CSS_Size * a, const GMARK_CSS_Size * b) {
  return a->width == b->width && a->height == b->height;
}

static bool is_viewport(const GMARK_CSS_Size * size) {
  return size->width > 0.0 && size->width <= DBL_MAX && size->height > 0.0 && size->height <= DBL_MAX;
}

/// Whether the three viewports of `env` are `size`.
static bool viewports_are(const GMARK_CSS_Environment * env, const GMARK_CSS_Size * size) {
  return same_size(&env->small_viewport, size) && same_size(&env->large_viewport, size) && same_size(&env->dynamic_viewport, size);
}

GMARK_CSS_Status gmark_cssom_document_set_viewport(GMARK_CSSOM_Document * document, const GMARK_CSS_Size * viewport) {
  if (!document || (viewport && !is_viewport(viewport))) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  if (core->computing > 0 || core->in_callback || core->in_finalizer) {
    return GMARK_CSS_E_REENTRANT;
  }
  if (core->config.compute_context) {
    return !viewport || viewports_are(&core->config.compute_context->env, viewport) ? GMARK_CSS_OK : GMARK_CSS_E_UNSUPPORTED;
  }
  if (viewport ? core->has_viewport && same_size(&core->viewport, viewport) : !core->has_viewport) {
    return GMARK_CSS_OK;
  }
  core->has_viewport = viewport != NULL;
  if (viewport) {
    core->viewport = *viewport;
  }
  css_cmps * cs = core->cs;
  if (!cs || !cs->own || (viewport && viewports_are(&cs->own->env, viewport))) {
    return GMARK_CSS_OK;   /* nothing was computed, or it was in this very viewport */
  }
  cache_clear(core, cs);
  for (GMARK_CSSOM_Decl * d = cs->all_head; d; d = d->comp->all_next) {
    d->comp->valid = false;
  }
  session_drop_memos(cs);
  session_drop_own(cs, core->fns);
  cs->cepoch++;
  return GMARK_CSS_OK;
}

void css_computed_properties_changed(css_core * core, GMARK_CSS_At_Property_Set * props, GMARK_CSS_Function_Set * fns) {
  GMARK_CSS_At_Property_Set * old = core->props == props ? NULL : core->props;
  GMARK_CSS_Function_Set * old_fns = core->fns == fns ? NULL : core->fns;
  GMARK_CSS_Function_Set * const borrowed = core->fns;   /* what a context of the document's own was made with */
  core->props = props;
  core->fns = fns;
  css_cmps * cs = core->cs;
  if (!cs || core->config.compute_context) {
    /* no context of the document's own has been made, or the caller's is in use and keeps its own registrations: nothing was computed with the old set */
    gmark_css_at_property_set_free(old);
    gmark_css_function_set_free(old_fns);
    return;
  }
  /* every cached style belongs to the context that made it, and a computed declaration read before holds values computed with the old registrations */
  cache_clear(core, cs);
  for (GMARK_CSSOM_Decl * d = cs->all_head; d; d = d->comp->all_next) {
    d->comp->valid = false;
  }
  session_drop_memos(cs);
  if (cs->own) {
    core->counters.property_context_rebuilds++;
  }
  session_drop_other(cs);
  session_drop_own(cs, borrowed);
  gmark_css_at_property_set_free(old);
  gmark_css_function_set_free(old_fns);
  cs->cepoch++;
}

/* ---- the failure note ------------------------------------------------------------------------------------------------------------------------------ */

void css_computed_note_failure(css_core * core, GMARK_CSS_Status status, const char * callback, size_t callback_length, GMARK_CSS_Property_Id property) {
  css_cmps * cs = core->cs;
  if (!cs) {
    return;
  }
  cs->failure.status = status;
  cs->failure.property = property;
  size_t n = callback ? callback_length : 0;
  if (n >= sizeof cs->failure.callback) {
    n = sizeof cs->failure.callback - 1;
  }
  if (n) {
    memcpy(cs->failure.callback, callback, n);
  }
  cs->failure.callback[n] = '\0';
}

GMARK_CSS_Status gmark_cssom_computed_failure(const GMARK_CSSOM_Document * document, GMARK_CSSOM_Computed_Failure * out) {
  if (!document || !out) {
    return GMARK_CSS_E_INVALID;
  }
  memset(out, 0, sizeof *out);
  const css_core * core = css_document_core_const(document);
  if (core->cs) {
    *out = core->cs->failure;
  }
  return GMARK_CSS_OK;
}

/* ---- computing ---------------------------------------------------------------------------------------------------------------------------------------- */

/// The document's conditions object as the document evaluates with it: its own element interface where the object was made without one, as the cascade walks the tree for a `@container` rule.
/// Read, never retained or released. core->conditions is not NULL.
static void document_conditions_view(const css_core * core, GMARK_CSS_Conditions * view) {
  memcpy(view, core->conditions, sizeof *view);
  if (!view->iface) {
    view->iface = core->config.element_interface;
  }
}

static GMARK_CSS_Tristate environment_condition(void * user, GMARK_CSS_Condition_Kind kind, const GMARK_CSS_String * text, GMARK_CSS_Element_Handle element) {
  (void)element;
  const css_core * core = user;
  return gmark_css_conditions_condition(core->conditions, kind, text);
}

/// The same for the conditional rules of a function body, which can ask for the element the function is called on (the container kinds), with the document's call context (the memo of one
/// snapshot of the tree), and which fail naming the callback they need.
static GMARK_CSS_Status environment_condition_status(void * user, GMARK_CSS_Condition_Kind kind, const GMARK_CSS_String * text, GMARK_CSS_Element_Handle element, GMARK_CSS_Tristate * answer,
    const char ** detail) {
  css_core * core = user;
  if (!core->conditions) {
    return gmark_css_conditions_condition_element(NULL, kind, text, element, NULL, answer, detail);
  }
  GMARK_CSS_Conditions view;
  document_conditions_view(core, &view);
  return gmark_css_conditions_condition_element(&view, kind, text, element, core->cs ? &core->cs->call : NULL, answer, detail);
}

/// A context of the document's own: the registry, the registrations and functions of its rules, the element interface, and its environment, with `viewport` for its three viewports unless NULL.
static GMARK_CSS_Status document_context(css_core * core, const GMARK_CSS_Size * viewport, GMARK_CSS_Compute_Context ** out) {
  GMARK_CSS_Compute_Options co = gmark_css_compute_options_default();
  co.allocator = &core->alloc;
  co.elements = core->config.element_interface;
  co.html_document = core->has_match && core->match.html_document;
  /* the registrations of the document's `@property` rules (cssom_index.c keeps them current with the index; a read makes the index current before it asks for the context) */
  co.property_rules = core->props;
  co.function_rules = core->fns;
  /* the environment of a context the document makes answers `if(media())` and `if(supports())` with the conditions object the document evaluates with, as it is now
     (the document, not the object, is the `user`, so that an environment change that replaces the object is followed) */
  GMARK_CSS_Environment env = gmark_css_environment_default();
  if (core->has_env) {
    env = core->env;   /* the consumer's: its callbacks are its own; the document answers the conditions only where it left none */
  }
  if (!env.condition && !env.user) {
    env.user = core;
    env.condition = environment_condition;
    env.condition_status = environment_condition_status;
  }
  if (viewport) {
    env.small_viewport = env.large_viewport = env.dynamic_viewport = *viewport;
  }
  GMARK_CSS_Compute_Result res;
  memset(&res, 0, sizeof res);
  return gmark_css_compute_context_new(core->registry, &env, &co, out, &res);
}

/// The context in use: the caller's, or one the document makes from the registry, the default environment and the element interface.
static GMARK_CSS_Status ensure_context(css_core * core, css_cmps * cs) {
  if (cs->elsewhere) {
    return GMARK_CSS_E_REENTRANT;   /* a callback of gmark_cssom_document_root_style_at_viewport() reads the document: `ctx` is not its context now, and what was made with it would be cached */
  }
  if (cs->ctx) {
    return GMARK_CSS_OK;
  }
  if (core->config.compute_context) {
    cs->ctx = core->config.compute_context;
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Status st = document_context(core, core->has_viewport ? &core->viewport : NULL, &cs->own);
  if (st == GMARK_CSS_OK) {
    cs->ctx = cs->own;
    cs->links_current = false;
  }
  return st;
}
/* The entries of the match context's memo kept from one element to the next: what an answer costs to find again against a table that grew with every element of the document. */
#define MATCH_MEMO_KEPT ((size_t)32768)

/* What a style of the document holds that others hold too is kept once. */
static void share_style(css_core * core, css_cmps * cs, GMARK_CSS_Computed_Style * style) {
  if (!cs->intern) {
    cs->intern = css_intern_new(&core->alloc);
  }
  css_intern_style(cs->intern, style);
}

/// The match context and the condition call of the tree as it is now.
static GMARK_CSS_Status ensure_match(css_core * core, css_cmps * cs) {
  if (!cs->call_init) {
    gmark_css_condition_call_init(&cs->call);
    gmark_css_condition_call_init(&cs->unit_call);
    cs->call_init = true;
  }
  if (cs->match) {
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Element_Interface * iface = core->config.element_interface;
  if (!iface) {
    css_computed_note_failure(core, GMARK_CSS_E_UNSUPPORTED, "element_interface", 17, 0);
    return GMARK_CSS_E_UNSUPPORTED;
  }
  GMARK_CSS_Selector_Match_Options mo = core->has_match ? core->match : gmark_css_selector_match_options_default();
  mo.allocator = &core->alloc;
  if (!core->has_match) {
    mo.quirks = core->config.quirks;
  }
  const GMARK_CSS_Status st = gmark_css_selector_match_context_new(iface, &mo, &cs->match);
  if (st == GMARK_CSS_OK) {
    cs->match->trim_above = MATCH_MEMO_KEPT;
  }
  return st;
}

/// The version of the animation timeline the caller keeps (GMARK_CSSOM_Layout_Interface::timeline_version), 0 when it keeps none. A caller that gives the time of animations and no version cannot
/// have a style kept across reads while the document has `@keyframes` to sample: the time could be anything, so `*cacheable` is cleared.
static uint64_t timeline_version(const css_core * core, bool * cacheable) {
  /* what script animations would give is a part of the same key */
  const uint64_t script = 0xD1B54A32D192ED03ull * core->script_version;
  if (!core->has_layout) {
    return script;
  }
  uint64_t v = script;
  if (core->layout.timeline_version) {
    v += core->layout.timeline_version(core->layout.user);
  }
  else if ((core->layout.animation_time || core->layout.animation_progress) && (css_core_has_keyframes(core) || core->script.effects)) {
    *cacheable = false;
  }
  /* the version of the transitions is a part of the same key; a layout that gives transitions and no version keeps no style across reads */
  if (core->layout.transition_version) {
    v += 0x9E3779B97F4A7C15ull * (core->layout.transition_version(core->layout.user) + 1);
  }
  else if (core->layout.transitions) {
    *cacheable = false;
  }
  return v;
}

/// The cache and the match context are for one state of the document and the tree: a read in another drops both.
static void sync_pair(css_core * core, css_cmps * cs, bool cacheable, uint64_t tree, uint64_t time) {
  const bool same = cs->pair_valid && cacheable && cs->pgen == core->generation && cs->ptree == tree && cs->pepoch == core->tree_epoch && cs->pcepoch == cs->cepoch && cs->ptime == time && cs->pbox == core->container_epoch;
  if (same) {
    return;
  }
  cache_clear(core, cs);
  cs->links_current = false;
  if (core->computing > 1) {
    /* a read from a callback of a read: the outer one's style options point at the match context, so it is emptied and kept */
    gmark_css_selector_match_reset(cs->match);
  }
  else {
    gmark_css_selector_match_context_free(cs->match);
    cs->match = NULL;
  }
  if (cs->call_init) {
    /* the memo alone: the dependency report is the caller's to start again (gmark_cssom_document_track_container_reads()) */
    css_cq_call_forget_memo(&cs->call);
    css_cq_call_forget_memo(&cs->unit_call);
  }
  cs->pgen = core->generation;
  cs->pbox = core->container_epoch;
  cs->ptree = tree;
  cs->pepoch = core->tree_epoch;
  cs->pcepoch = cs->cepoch;
  cs->ptime = time;
  cs->pair_valid = cacheable;
}

/// The time of an animation of the caller's layout, for the sampler of a style (css_style.h).
static GMARK_CSS_Status animation_time(void * user, GMARK_CSS_Element_Handle element, const GMARK_CSS_Selector_List * pseudo, const GMARK_CSS_Anim_Effect * effect, double * time_ms, bool * known) {
  css_core * core = user;
  *known = false;
  if (!core->has_layout || !core->layout.animation_time) {
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Status st = core->layout.animation_time(core->layout.user, element, pseudo, effect, time_ms, known);
  if (st != GMARK_CSS_OK) {
    *known = false;
    if (core->cs) {
      core->cs->anim_failed = true;
    }
  }
  return st;
}

static bool css_tracker_progress(struct GMARK_CSSOM_Transition_Tracker * tracker, const void * element, const GMARK_CSS_Selector_List * pseudo, const GMARK_CSS_Anim_Effect * effect, GMARK_CSS_Anim_Progress * out);

/// The progress of an animation on a scroll or view timeline, for the sampler of a style (css_style.h): the Animation the tracker holds for the effect says (its time is the one the last frame left it at: "stale timelines"
/// of Scroll-driven Animations 1), and an effect the tracker holds nothing for is read from the caller's layout as it is now.
static GMARK_CSS_Status animation_progress(void * user, GMARK_CSS_Element_Handle element, const GMARK_CSS_Selector_List * pseudo, const GMARK_CSS_Anim_Effect * effect, GMARK_CSS_Anim_Progress * out) {
  css_core * core = user;
  memset(out, 0, sizeof *out);
  if (core->tracker && css_tracker_progress(core->tracker, element, pseudo, effect, out)) {
    return GMARK_CSS_OK;
  }
  if (!core->has_layout || !core->layout.animation_progress) {
    return GMARK_CSS_OK;
  }
  GMARK_Anim_Timeline tl;
  memset(&tl, 0, sizeof tl);
  bool known = false;
  const GMARK_CSS_Status st = core->layout.animation_progress(core->layout.user, element, pseudo, effect, &tl, &known);
  if (st != GMARK_CSS_OK) {
    if (core->cs) {
      core->cs->anim_failed = true;
    }
    return st;
  }
  if (!known || (tl.kind != GMARK_ANIM_TIMELINE_SCROLL && tl.kind != GMARK_ANIM_TIMELINE_VIEW)) {
    return GMARK_CSS_OK;
  }
  /* what an animation made for the effect would read at its first frame: it runs over its attachment range and is at the timeline's time less the start of the range */
  const GMARK_Anim_Range_Offset a = {effect->range_start.normal, (GMARK_Anim_Range_Name)effect->range_start.name, effect->range_start.percent, effect->range_start.px};
  const GMARK_Anim_Range_Offset b = {effect->range_end.normal, (GMARK_Anim_Range_Name)effect->range_end.name, effect->range_end.percent, effect->range_end.px};
  const GMARK_Anim_Time t = gmark_anim_timeline_time(&tl);
  double rs, re;
  out->has_timeline = true;
  out->timeline = tl;
  if (t.resolved && gmark_anim_timeline_attachment_range(&tl, &a, &b, &rs, &re)) {
    out->known = true;
    out->range_length = re - rs;
    out->time = t.ms - rs;
  }
  return GMARK_CSS_OK;
}

static void pseudo_key(const GMARK_CSS_Selector_List * pseudo, const GMARK_CSS_Flow * flow, char * buf, size_t cap, const char ** key, size_t * length);

/// The key an effect's target, a pseudo-element being sampled and the owner of an animation are compared by (css_pseudo_target()): the pseudo-element as it serializes, without its colons ("before",
/// "scroll-button(up)", "view-transition-group(x)"), so that pseudo-elements of one name and different arguments are not one target. `*key` is the allocator's.
static GMARK_CSS_Status effect_key(const GMARK_CSS_Selector_List * l, const GMARK_Allocator * allocator, char ** key, size_t * key_length) {
  *key = NULL;
  *key_length = 0;
  char * text = NULL;
  size_t n = 0;
  const GMARK_CSS_Status st = gmark_css_selector_serialize_buffer(l, allocator, &text, &n);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  size_t skip = 0;
  while (skip < n && skip < 2 && text[skip] == ':') {
    skip++;
  }
  char * copy = gmark_allocator_malloc(allocator, n - skip + 1);
  if (copy) {
    memcpy(copy, text + skip, n - skip);
    copy[n - skip] = '\0';
  }
  gmark_css_selector_buffer_free(allocator, text);
  if (!copy) {
    return GMARK_CSS_E_OOM;
  }
  *key = copy;
  *key_length = n - skip;
  return GMARK_CSS_OK;
}

/// The keyframe effects of script animations of the element or pseudo-element, for the sampler of a style (css_style.h).
static GMARK_CSS_Status script_effects(void * user, GMARK_CSS_Element_Handle element, const GMARK_CSS_Selector_List * pseudo, const GMARK_CSS_Script_Effect ** effects, size_t * count) {
  css_core * core = user;
  *effects = NULL;
  *count = 0;
  if (!core->script.effects) {
    return GMARK_CSS_OK;
  }
  if (!pseudo) {
    return core->script.effects(core->script.user, element, "", 0, effects, count);
  }
  char * key = NULL;
  size_t kl = 0;
  GMARK_CSS_Status st = effect_key(pseudo, &core->alloc, &key, &kl);
  if (st == GMARK_CSS_OK) {
    st = core->script.effects(core->script.user, element, key, kl, effects, count);
  }
  gmark_allocator_free(&core->alloc, key);
  return st;
}

/// The `@keyframes` an animation name is looked up in, for the tree scope of the declaration that names it (css_style.h, GMARK_CSS_Style_Animation::keyframes_in).
static const GMARK_CSS_Atrule_Set * keyframes_in(void * user, uint32_t context) {
  return css_core_keyframes_for(user, context);
}

/// The underlying value of the property a before-change style is made for (css_core::before_change), for the sampler of that style (css_style.h).
static GMARK_CSS_Status before_change_underlying(void * user, GMARK_CSS_Element_Handle element, const GMARK_CSS_Selector_List * pseudo, GMARK_CSS_Property_Id property, const char * name,
    size_t name_length, const char ** text, size_t * length, uint32_t * assumed) {
  const css_core * core = user;
  const struct css_before_change_request * r = core->before_change;
  *text = NULL;
  *length = 0;
  if (r && r->element == element && r->pseudo == (pseudo != NULL) && r->id == property &&
      (property || (r->name_length == name_length && memcmp(r->name, name, name_length) == 0))) {
    *text = r->text;
    *length = r->length;
    *assumed = r->assumed;
  }
  return GMARK_CSS_OK;
}

/// The context of the tree scope the element is in: the scope registered for the handle its tree says (the document's, 0, for an element that is in no shadow tree).
static uint32_t element_tree_context(const css_core * core, const void * element) {
  const GMARK_CSS_Element_Interface * iface = core->config.element_interface;
  GMARK_CSS_Element_Handle host = NULL;
  const void * handle = NULL;
  if (!iface || gmark_css_element_get_containing_host(iface, (GMARK_CSS_Element_Handle)element, &host, NULL) != GMARK_CSS_OK || !host ||
      gmark_css_element_get_tree_scope(iface, (GMARK_CSS_Element_Handle)element, &handle, NULL) != GMARK_CSS_OK || !handle) {
    return 0;
  }
  for (size_t i = 0; i < core->nscopes; i++) {
    if (!core->scopes[i]->is_document && core->scopes[i]->handle == handle) {
      return core->scopes[i]->context;
    }
  }
  return 0;
}

/// The `LinkText`, `VisitedText` and `ActiveText` the `body` of the document asks for (the HTML presentational hints), in the context the document made; a caller's context is not written.
static GMARK_CSS_Status refresh_link_colors(css_core * core, css_cmps * cs, const void * element) {
  if (cs->links_current || !cs->own || cs->ctx != cs->own) {
    return GMARK_CSS_OK;
  }
  memset(&cs->own->link_colors, 0, sizeof cs->own->link_colors);
  if (core->html_hints && core->config.element_interface) {
    const char * callback = NULL;
    const GMARK_CSS_Status st = css_html_hints_link_colors(core->config.element_interface, element, &core->alloc, &cs->own->link_colors, &callback);
    if (st != GMARK_CSS_OK) {
      css_computed_note_failure(core, st, callback ? callback : "link", callback ? strlen(callback) : 4, 0);
      return st;
    }
  }
  cs->links_current = true;
  return GMARK_CSS_OK;
}

/// Where `element` is in the chain of the computation in progress, or `pass->n`. A search for a container goes up the ancestors, so it begins where the last one ended.
static size_t pass_find(css_pass * pass, const void * element) {
  for (size_t i = 0; i < pass->n; i++) {
    const size_t at = pass->cursor + i < pass->n ? pass->cursor + i : pass->cursor + i - pass->n;
    if (pass->element[at] == element) {
      pass->cursor = at;
      return at;
    }
  }
  return pass->n;
}

/// The style of an element, or of its `::details-content`, that the computation in progress reads a query container from: the chain's, else the cache's.
static const GMARK_CSS_Computed_Style * held_style(const css_cmps * cs, const void * element, GMARK_CSS_Container_Pseudo pseudo) {
  if (pseudo != GMARK_CSS_CONTAINER_NO_PSEUDO && pseudo != GMARK_CSS_CONTAINER_DETAILS_CONTENT) {
    return NULL;
  }
  const bool content = pseudo == GMARK_CSS_CONTAINER_DETAILS_CONTENT;
  const css_rec * r = rec_find(cs, element);
  if (cs->pass) {
    const size_t i = pass_find(cs->pass, element);
    if (i < cs->pass->n && cs->pass->style[i]) {
      /* the cache's `::details-content` is this chain's only where its element's style is */
      return !content ? cs->pass->style[i] : cs->pass->content[i] ? cs->pass->content[i] : r && r->style == cs->pass->style[i] ? r->content : NULL;
    }
  }
  if (r && r->spine_at) {
    const css_held * h = &cs->spine[r->spine_at - 1];
    if (h->style) {
      return !content ? h->style : h->content ? h->content : r->style == h->style ? r->content : NULL;
    }
  }
  return !r ? NULL : content ? r->content : r->style;
}

static const GMARK_CSS_Computed_Style * unit_container_style(void * user, GMARK_CSS_Element_Handle element, GMARK_CSS_Container_Pseudo pseudo) {
  const css_core * core = user;
  return core->cs && element ? held_style(core->cs, element, pseudo) : NULL;
}

/// Whether a computation in `context` is one of the document's.
static bool own_context(const css_core * core, const GMARK_CSS_Compute_Context * context) {
  const css_cmps * cs = core->cs;
  if (!cs) {
    return false;
  }
  if (context == cs->ctx || context == cs->own || context == core->config.compute_context) {
    return true;
  }
  for (size_t i = 0; i < cs->nretired; i++) {
    if (context == cs->retired[i].ctx) {
      return true;
    }
  }
  return false;
}

/**
 * The size of the query container of an element on an axis, for a `cq*` unit of a style the document computes in an environment with no `container_size` callback. The container is found with the
 * conditions object the document evaluates with, as an `@container` rule finds it; its box is that object's `content_box`, the one source of a container's size the caller has given.
 */
static css_cq_unit_answer document_unit_size(void * user, const GMARK_CSS_Compute_Context * context, GMARK_CSS_Element_Handle element, bool from_element, GMARK_CSS_Container_Axis axis,
    double * px, GMARK_CSS_Status * status, const char ** name) {
  css_core * core = user;
  if (!own_context(core, context) || !core->conditions || !core->cs->call_init) {
    return CSS_CQ_UNIT_NOT_MINE;
  }
  GMARK_CSS_Conditions view;
  document_conditions_view(core, &view);
  GMARK_CSS_Condition_Call * call = &core->cs->call;
  if (!view.container.computed_style) {
    view.fallback_style = unit_container_style;
    view.fallback_user = core;
    call = &core->cs->unit_call;
  }
  const css_cq_querier querier = css_cq_querier_of(element, from_element);
  return css_cq_unit_size(&view, call, view.iface, &querier, from_element, axis, px, status, name);
}

const css_cq_resolver * css_computed_cq_begin(css_core * core) {
  core->cs->resolver.size = document_unit_size;
  core->cs->resolver.user = core;
  return css_cq_resolver_set(&core->cs->resolver);
}

/// compute_one_hl() with `parent` already the style the element inherits from, and `first_line` what it inherits from where it is on a first formatted line, or NULL.
/// What a caller of compute_from() gives for "no position option, whatever is recorded".
static const GMARK_CSS_Position_Option NO_POSITION_OPTION;

/// One entry of `position-try-fallbacks` of a base style made into the option the style computation takes.
typedef struct {
  GMARK_CSS_Position_Option option;
  css_position_entry entry;
  const GMARK_CSS_Atrule * rule;
  bool none;                       ///< The entry has no effect: a name with no `@position-try` rule.
} css_resolved_option;

static GMARK_CSS_Status compute_from(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, const GMARK_CSS_Computed_Style * parent,
    const GMARK_CSS_Selector_List * pseudo, bool highlight, const GMARK_CSS_Computed_Style * highlight_parent, const GMARK_CSS_Computed_Style * first_line,
    const GMARK_CSS_Position_Option * option, GMARK_CSS_Computed_Style ** out);

static void option_release(css_core * core, css_resolved_option * r) {
  if (r->entry.position_area) {
    GMARK_CSS_Serialize_Options so;
    memset(&so, 0, sizeof so);
    so.allocator = &core->alloc;
    gmark_css_serialize_buffer_free(&so, r->entry.position_area);
  }
  gmark_css_atrule_free(r->rule);
  memset(r, 0, sizeof *r);
}

/// The `at`th entry of `base`'s `position-try-fallbacks`: GMARK_CSS_E_INVALID when there are not that many. Release with option_release(), whatever the status.
static GMARK_CSS_Status option_resolve(css_core * core, css_cmps * cs, const GMARK_CSS_Computed_Style * base, size_t at, const GMARK_CSS_Flow * containing, css_resolved_option * r) {
  memset(r, 0, sizeof *r);
  GMARK_CSS_Status st = css_position_entry_read(base, at, &core->alloc, &r->entry);
  if (st == GMARK_CSS_OK && r->entry.name.length) {
    const GMARK_CSS_Property_Id fallbacks = gmark_css_registry_find_property(gmark_css_compute_context_registry(cs->ctx), "position-try-fallbacks", 22);
    const GMARK_CSS_Atrule_Set * set = NULL;
    st = css_index_resources(core, gmark_css_computed_declaration_context(base, fallbacks), &set, NULL);
    if (st == GMARK_CSS_OK) {
      r->rule = gmark_css_atrule_retain(gmark_css_atrule_set_position_try_in(set, r->entry.name.data, r->entry.name.length, &r->option.rule_context));
      r->none = !r->rule;   /* "Otherwise, this value has no effect." */
    }
  }
  r->option.rule = r->rule;
  r->option.tactics = r->entry.tactic_count ? r->entry.tactics : NULL;
  r->option.tactic_count = r->entry.tactic_count;
  r->option.position_area = r->entry.position_area;
  r->option.position_area_length = r->entry.position_area_length;
  if (containing) {
    r->option.containing_flow = *containing;
  }
  return st;
}

/// Whether the style's own `display` makes a box (an element with `display: none` or `contents` has none to choose an option for).
static bool makes_box(css_cmps * cs, const GMARK_CSS_Computed_Style * style) {
  const GMARK_CSS_Property_Id display = gmark_css_registry_find_property(gmark_css_compute_context_registry(cs->ctx), "display", 7);
  const GMARK_CSS_Value * v = gmark_css_computed_root(style, display);
  return v && !css_val_is_keyword(v, "none") && !css_val_is_keyword(v, "contents");
}

/// Text made of pieces, for comparing what a style said with what it says.
typedef struct {
  char * data;
  size_t n, cap;
  bool oom;
} css_said;

static void said_add(css_core * core, css_said * s, const char * text, size_t length) {
  if (s->oom) {
    return;
  }
  if (s->n + length + 1 > s->cap) {
    const size_t cap = (s->n + length + 1) * 2;
    char * bigger = gmark_allocator_realloc(&core->alloc, s->data, cap);
    if (!bigger) {
      s->oom = true;
      return;
    }
    s->data = bigger;
    s->cap = cap;
  }
  if (length) {
    memcpy(s->data + s->n, text, length);
  }
  s->n += length;
  s->data[s->n] = '\0';
}

/// The entry of `position-try-fallbacks` as one line of text.
static void said_entry(css_core * core, css_said * s, const css_position_entry * e) {
  said_add(core, s, e->name.data, e->name.length);
  for (size_t t = 0; t < e->tactic_count; t++) {
    const char digit[2] = {' ', (char)('0' + e->tactics[t])};
    said_add(core, s, digit, 2);
  }
  said_add(core, s, "|", 1);
  said_add(core, s, e->position_area, e->position_area_length);
}

/// What the base style says of everything whose change is a "fallback-sensitive change" of it (Anchor Positioning 1, "Maintaining and Clearing Fallback Choices"): 'position', the longhands of
/// 'position-try', the accepted '@position-try' properties and the '@position-try' rules it names. The containing block is the caller's to watch.
static GMARK_CSS_Status said_base(css_core * core, css_cmps * cs, const GMARK_CSS_Computed_Style * base, css_said * s) {
  static const char * const names[] = {"position", "position-try-fallbacks", "position-try-order", "position-anchor", "position-area", "top", "right", "bottom", "left", "margin-top",
    "margin-right", "margin-bottom", "margin-left", "width", "height", "min-width", "min-height", "max-width", "max-height", "align-self", "justify-self"};
  const GMARK_CSS_Registry * registry = gmark_css_compute_context_registry(cs->ctx);
  GMARK_CSS_Serialize_Options so;
  memset(&so, 0, sizeof so);
  so.allocator = &core->alloc;
  so.numbers = GMARK_CSS_NUMBERS_EXACT;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  for (size_t i = 0; st == GMARK_CSS_OK && i < sizeof names / sizeof *names; i++) {
    const GMARK_CSS_Property_Id id = gmark_css_registry_find_property(registry, names[i], strlen(names[i]));
    const GMARK_CSS_Value * root = id ? gmark_css_computed_root(base, id) : NULL;
    if (root) {
      char * text = NULL;
      size_t length = 0;
      st = gmark_css_serialize_value_buffer(root, &so, &text, &length);
      if (st == GMARK_CSS_OK) {
        said_add(core, s, text, length);
      }
      gmark_css_serialize_buffer_free(&so, text);
    }
    said_add(core, s, ";", 1);
  }
  const size_t count = gmark_css_computed_position_option_count(base);
  for (size_t i = 0; st == GMARK_CSS_OK && i < count; i++) {
    css_resolved_option r;
    st = option_resolve(core, cs, base, i, NULL, &r);
    if (st == GMARK_CSS_OK && r.rule) {
      char * text = NULL;
      size_t length = 0;
      st = gmark_css_atrule_serialize_buffer(r.rule, &core->alloc, &text, &length);
      if (st == GMARK_CSS_OK) {
        said_add(core, s, text, length);
      }
      gmark_css_atrule_buffer_free(&core->alloc, text);
    }
    said_add(core, s, ";", 1);
    option_release(core, &r);
  }
  return st == GMARK_CSS_OK && s->oom ? GMARK_CSS_E_OOM : st;
}

/// Where the link to the choice recorded under `key` is in the record; the link holds NULL when there is none.
static css_choice ** choice_link(css_rec * r, const char * key, size_t key_length) {
  css_choice ** at = &r->choices;
  while (*at && !((*at)->key_length == key_length && (!key_length || memcmp((*at)->key, key, key_length) == 0))) {
    at = &(*at)->next;
  }
  return at;
}

/// The position option recorded for the element or pseudo-element, or NULL.
static GMARK_CSS_Status choice_find(css_core * core, css_cmps * cs, const void * element, const GMARK_CSS_Selector_List * pseudo, const css_choice ** out) {
  *out = NULL;
  css_rec * r = rec_find(cs, element);
  if (!r || !r->choices) {
    return GMARK_CSS_OK;
  }
  char * key = NULL;
  size_t key_length = 0;
  if (pseudo) {
    const GMARK_CSS_Status st = effect_key(pseudo, &core->alloc, &key, &key_length);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  *out = *choice_link(r, key, key_length);
  gmark_allocator_free(&core->alloc, key);
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status parent_of(css_core * core, const void * element, const void ** parent);
static GMARK_CSS_Status is_html_element(css_core * core, const void * element, const char * name, bool * yes);
static GMARK_CSS_Status compute_one(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, const GMARK_CSS_Computed_Style * parent,
    const GMARK_CSS_Selector_List * pseudo, GMARK_CSS_Computed_Style ** out);

/// A chain this unit allocated, and the one it stands in for.
typedef struct {
  css_pass pass;
  css_pass * outer;
  const void ** elements;
  bool installed;
} css_chain;

static void chain_free(css_core * core, css_chain * c) {
  for (size_t i = 0; i < c->pass.n; i++) {
    gmark_css_computed_free(c->pass.style ? c->pass.style[i] : NULL);
    gmark_css_computed_free(c->pass.content ? c->pass.content[i] : NULL);
  }
  gmark_allocator_free(&core->alloc, (void *)c->elements);
  gmark_allocator_free(&core->alloc, c->pass.style);
  gmark_allocator_free(&core->alloc, c->pass.content);
  memset(c, 0, sizeof *c);
}

static void chain_release(css_core * core, css_cmps * cs, css_chain * c) {
  if (c->installed) {
    cs->pass = c->outer;
  }
  chain_free(core, c);
}

/// The element and its ancestors to the root, with room for their styles. `c` is zeroed.
static GMARK_CSS_Status chain_walk(css_core * core, const void * element, css_chain * c) {
  size_t n = 0, cap = 0;
  for (const void * e = element; e;) {
    if (n == cap) {
      const size_t grown = cap ? cap * 2 : 16;
      const void ** bigger = gmark_allocator_realloc(&core->alloc, (void *)c->elements, grown * sizeof *bigger);
      if (!bigger) {
        return GMARK_CSS_E_OOM;
      }
      c->elements = bigger;
      cap = grown;
    }
    if (n >= MAX_CHAIN) {
      return GMARK_CSS_E_LIMIT_ELEMENTS;
    }
    c->elements[n++] = e;
    const void * up = NULL;
    const GMARK_CSS_Status st = parent_of(core, e, &up);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    e = up;
  }
  c->pass.element = c->elements;
  c->pass.style = gmark_allocator_calloc(&core->alloc, n ? n : 1, sizeof *c->pass.style);
  c->pass.content = gmark_allocator_calloc(&core->alloc, n ? n : 1, sizeof *c->pass.content);
  if (!c->pass.style || !c->pass.content) {
    return GMARK_CSS_E_OOM;
  }
  c->pass.n = n;
  return GMARK_CSS_OK;
}

/// The style of the document's body element, for a `table` in quirks mode (GMARK_CSS_Style_Options::body_style): `*out` has one count of the caller's, or is NULL where the rule is not in force,
/// `element` is no HTML `table` or there is no body element. The body is nearly always an ancestor, whose style is at hand; for a table that is not in it the styles from the root to the body
/// are made for this computation alone, in the mode of it (with or without transitions).
static GMARK_CSS_Status body_style_for(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, GMARK_CSS_Computed_Style ** out) {
  *out = NULL;
  const GMARK_CSS_Element_Interface * iface = core->config.element_interface;
  bool table = false;
  if (!iface || !index || !(css_rule_index_html_ua_kinds(index) & (1u << GMARK_CSS_HTML_UA_QUIRKS))) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Status st = is_html_element(core, element, "table", &table);
  if (st != GMARK_CSS_OK || !table) {
    return st;
  }
  const char * callback = NULL;
  GMARK_CSS_Element_Handle body = NULL;
  st = css_html_document_body(iface, element, &core->alloc, &body, &callback);
  if (st != GMARK_CSS_OK) {
    css_computed_note_failure(core, st, callback ? callback : "body", callback ? strlen(callback) : 4, 0);
    return st;
  }
  if (!body) {
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Computed_Style * held = held_style(cs, body, GMARK_CSS_CONTAINER_NO_PSEUDO);
  if (held) {
    *out = gmark_css_computed_retain((GMARK_CSS_Computed_Style *)(uintptr_t)held);
    return GMARK_CSS_OK;
  }
  css_chain c;
  memset(&c, 0, sizeof c);
  st = chain_walk(core, body, &c);
  for (size_t i = 0; i < c.pass.n; i++) {
    if (c.elements[i] == element) {   /* (an inheritance parent of the caller's that puts the body inside the table) */
      chain_free(core, &c);
      return st;
    }
  }
  /* what is asked of the style being made (its starting style, the keyframes it names, the value under its animations) is not asked of these */
  const bool starting = core->starting_apply;
  GMARK_CSS_Keyframes_Probe * const probe = core->kf_probe;
  const struct css_before_change_request * const before = core->before_change;
  core->starting_apply = false;
  core->kf_probe = NULL;
  core->before_change = NULL;
  if (st == GMARK_CSS_OK) {
    c.outer = cs->pass;
    c.installed = true;
    cs->pass = &c.pass;
  }
  for (size_t i = c.pass.n; st == GMARK_CSS_OK && i-- > 0;) {
    st = compute_one(core, cs, index, c.elements[i], i + 1 < c.pass.n ? c.pass.style[i + 1] : NULL, NULL, &c.pass.style[i]);
  }
  if (st == GMARK_CSS_OK) {
    *out = gmark_css_computed_retain(c.pass.style[0]);
  }
  chain_release(core, cs, &c);
  core->starting_apply = starting;
  core->kf_probe = probe;
  core->before_change = before;
  return st;
}

/// The style with the recorded option applied over the base style made from the same: the base itself where the option is one no more (the box is not absolutely positioned, or the entry at its
/// place says something else).
static GMARK_CSS_Status compute_chosen(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, const GMARK_CSS_Computed_Style * parent,
    const GMARK_CSS_Selector_List * pseudo, const GMARK_CSS_Computed_Style * first_line, const css_choice * choice, GMARK_CSS_Computed_Style ** out) {
  GMARK_CSS_Computed_Style * base = NULL;
  GMARK_CSS_Status st = compute_from(core, cs, index, element, parent, pseudo, false, NULL, first_line, &NO_POSITION_OPTION, &base);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  const GMARK_CSS_Property_Id position = gmark_css_registry_find_property(gmark_css_compute_context_registry(cs->ctx), "position", 8);
  const GMARK_CSS_Value * at = gmark_css_computed_root(base, position);
  bool applies = at && (css_val_is_keyword(at, "absolute") || css_val_is_keyword(at, "fixed")) && choice->index < gmark_css_computed_position_option_count(base);
  css_resolved_option r;
  memset(&r, 0, sizeof r);
  if (applies) {
    st = option_resolve(core, cs, base, choice->index, &choice->containing, &r);
    css_said said = {NULL, 0, 0, false};
    if (st == GMARK_CSS_OK) {
      said_entry(core, &said, &r.entry);
      st = said.oom ? GMARK_CSS_E_OOM : GMARK_CSS_OK;
    }
    applies = st == GMARK_CSS_OK && !r.none && said.n == choice->entry_length && memcmp(said.data, choice->entry, said.n) == 0;
    gmark_allocator_free(&core->alloc, said.data);
  }
  if (st == GMARK_CSS_OK && applies) {
    st = compute_from(core, cs, index, element, parent, pseudo, false, NULL, first_line, &r.option, out);
    gmark_css_computed_free(base);
  }
  else if (st == GMARK_CSS_OK) {
    *out = base;
  }
  else {
    gmark_css_computed_free(base);
  }
  option_release(core, &r);
  return st;
}

/// compute_from() with `boxes` taken from the core. A fragment box (`request` is `::nth-fragment(n)`) is styled as its element is, from the same parent and with everything that is the element's
/// (css_style.h, GMARK_CSS_Style_Options::fragment_element), so `pseudo` is NULL for it as for the element.
static GMARK_CSS_Status compute_from_in(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, const GMARK_CSS_Computed_Style * parent,
    const GMARK_CSS_Selector_List * request, bool highlight, const GMARK_CSS_Computed_Style * highlight_parent, const GMARK_CSS_Computed_Style * first_line,
    const GMARK_CSS_Position_Option * option, const struct css_in_fragments * boxes, GMARK_CSS_Computed_Style ** out) {
  const GMARK_CSS_Selector_List * const box = css_fragment_requested(request) ? request : NULL;
  const GMARK_CSS_Selector_List * const pseudo = box ? NULL : request;
  if (option == &NO_POSITION_OPTION) {
    option = NULL;
  }
  else if (!option && !highlight) {
    const css_choice * chosen = NULL;
    const GMARK_CSS_Status found = choice_find(core, cs, element, pseudo, &chosen);
    if (found != GMARK_CSS_OK) {
      return found;
    }
    if (chosen) {
      core->in_fragments = *boxes;
      return compute_chosen(core, cs, index, element, parent, request, first_line, chosen, out);
    }
  }
  GMARK_CSS_Style_Options so = gmark_css_style_options_default();
  so.position_option = option;
  so.quirks = core->config.quirks;
  so.highlight = highlight;
  so.highlight_parent = highlight_parent;
  so.first_line_parent = first_line;
  so.rules = index;
  so.match = cs->match;
  so.container_call = &cs->call;
  so.starting_style = core->starting_apply;
  so.tree_context = element_tree_context(core, element);
  so.pseudo = box;
  so.fragments = boxes->places;
  so.fragment_count = boxes->count;
  so.fragment_element = boxes->of_element;
  const GMARK_CSS_Status ls = refresh_link_colors(core, cs, element);
  if (ls != GMARK_CSS_OK) {
    return ls;
  }
  GMARK_CSS_Flow origin_flow;
  if (pseudo) {
    so.pseudo = pseudo;
    so.sources = 0;   /* the element's own style attribute and presentation attributes are not the pseudo-element's */
    /* `parent` is the originating element's style: its writing mode says which button of a scroll container `::scroll-button(up)` and `::scroll-button(block-start)` are */
    origin_flow = gmark_css_computed_flow(parent);
    so.pseudo_flow = &origin_flow;
  }
  /* the animations of the sheets' `@keyframes`, sampled at the times the caller's layout gives */
  GMARK_CSS_Style_Animation anim;
  if ((css_core_has_keyframes(core) || core->script.effects) && !core->no_animations) {
    memset(&anim, 0, sizeof anim);
    anim.size = sizeof anim;
    anim.keyframes = css_core_keyframes_any(core);   /* says there are some: the tree scope of the animation's name chooses the set (keyframes_in) */
    anim.keyframes_in = keyframes_in;
    anim.user = core;
    anim.current_time = animation_time;
    anim.progress = core->has_layout && core->layout.animation_progress ? animation_progress : NULL;
    anim.script_effects = core->script.effects ? script_effects : NULL;
    anim.probe = core->kf_probe;
    anim.underlying = core->before_change && core->before_change->element == element && core->before_change->pseudo == (pseudo != NULL) ? before_change_underlying : NULL;
    so.animation = &anim;
  }
  /* the running transitions of the element the caller's layout keeps, at its time (the after-change styles are made without them) */
  GMARK_CSS_Style_Transitions tr;
  memset(&tr, 0, sizeof tr);
  if (!core->no_transitions && core->has_layout && core->layout.transitions) {
    tr.size = sizeof tr;
    const GMARK_CSS_Status ts = core->layout.transitions(core->layout.user, element, pseudo, &tr.set, &tr.time_ms);
    if (ts != GMARK_CSS_OK) {
      css_computed_note_failure(core, ts, "transitions", 11, 0);
      return ts;
    }
    if (tr.set) {
      so.transitions = &tr;
    }
  }
  if (core->html_hints && !pseudo) {
    so.sources |= GMARK_CSS_STYLE_HTML_PRESENTATIONAL_HINTS;
    so.html_hints = &core->html_hint_config.options;
  }
  if (core->mathml_hints && !pseudo) {
    so.sources |= GMARK_CSS_STYLE_MATHML_PRESENTATIONAL_HINTS;
  }
  if (!pseudo) {
    so.sources |= core->mathml_extensions;
  }
  if (!pseudo) {
    /* the element's own declaration object keeps the numbers the page gave; the attribute has six digits of them (css_inline_cascade_text()) */
    const GMARK_CSS_Status is = css_inline_cascade_text(core, element, &so.style_attribute_text, &so.style_attribute_text_length, &so.style_attribute_block);
    if (is != GMARK_CSS_OK) {
      css_computed_note_failure(core, is, "style", 5, 0);
      return is;
    }
  }
  GMARK_CSS_Computed_Style * body = NULL;
  if (!pseudo) {
    const GMARK_CSS_Status bs = body_style_for(core, cs, index, element, &body);
    if (bs != GMARK_CSS_OK) {
      return bs;
    }
    so.body_style = body;
  }
  cs->anim_failed = false;
  GMARK_CSS_Compute_Result res;
  memset(&res, 0, sizeof res);
  core->counters.computed_computes++;
  const css_cq_resolver * const was = css_computed_cq_begin(core);
  const GMARK_CSS_Status st = gmark_css_style_compute(cs->ctx, element, parent, NULL, 0, &so, out, &res);
  css_cq_resolver_set(was);
  gmark_css_computed_free(body);
  if (st == GMARK_CSS_OK) {
    share_style(core, cs, *out);
  }
  if (st != GMARK_CSS_OK) {
    if (cs->anim_failed) {
      css_computed_note_failure(core, st, "animation_time", 14, 0);
    }
    else {
      css_computed_note_failure(core, st, res.name, css_name_length(res.name, sizeof res.name), res.property);
    }
  }
  return st;
}

static GMARK_CSS_Status compute_from(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, const GMARK_CSS_Computed_Style * parent,
    const GMARK_CSS_Selector_List * pseudo, bool highlight, const GMARK_CSS_Computed_Style * highlight_parent, const GMARK_CSS_Computed_Style * first_line,
    const GMARK_CSS_Position_Option * option, GMARK_CSS_Computed_Style ** out) {
  const struct css_in_fragments boxes = core->in_fragments;
  memset(&core->in_fragments, 0, sizeof core->in_fragments);
  const GMARK_CSS_Status st = compute_from_in(core, cs, index, element, parent, pseudo, highlight, highlight_parent, first_line, option, &boxes, out);
  core->in_fragments = boxes;
  return st;
}

static GMARK_CSS_Status inheritance_style(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, const GMARK_CSS_Computed_Style * parent,
    GMARK_CSS_Computed_Style ** out);

/// The style of an element (`pseudo` NULL) or pseudo-element. `parent` is the style of the element's inheritance parent, or, for a pseudo-element, of its originating element. An element in the
/// content of a `details` inherits from the `::details-content` pseudo-element of it (inheritance_style()).
static GMARK_CSS_Status compute_one_hl(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, const GMARK_CSS_Computed_Style * parent,
    const GMARK_CSS_Selector_List * pseudo, bool highlight, const GMARK_CSS_Computed_Style * highlight_parent, GMARK_CSS_Computed_Style ** out) {
  if (pseudo || !parent) {
    return compute_from(core, cs, index, element, parent, pseudo, highlight, highlight_parent, NULL, NULL, out);
  }
  GMARK_CSS_Computed_Style * from = NULL;
  GMARK_CSS_Status st = inheritance_style(core, cs, index, element, parent, &from);
  if (st == GMARK_CSS_OK) {
    st = compute_from(core, cs, index, element, from, pseudo, highlight, highlight_parent, NULL, NULL, out);
  }
  gmark_css_computed_free(from);
  return st;
}

static GMARK_CSS_Status compute_one(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, const GMARK_CSS_Computed_Style * parent,
    const GMARK_CSS_Selector_List * pseudo, GMARK_CSS_Computed_Style ** out) {
  return compute_one_hl(core, cs, index, element, parent, pseudo, false, NULL, out);
}

/// Whether the pseudo-element is a highlight pseudo-element (CSS Pseudo-Elements 4, "Highlight Pseudo-elements"): `::selection`, `::target-text`, `::search-text`, `::spelling-error`,
/// `::grammar-error` or `::highlight()`. The list is one pseudo-element, or a chain of them (parse_pseudo()) whose last is the highlight (`::details-content::selection`).
static const char * const HIGHLIGHT_NAMES[] = {"selection", "target-text", "search-text", "spelling-error", "grammar-error", "highlight"};

/// The row of HIGHLIGHT_NAMES of the last pseudo-element of the list, or the number of rows.
static size_t highlight_kind(const GMARK_CSS_Selector_List * pseudo) {
  const size_t rows = sizeof HIGHLIGHT_NAMES / sizeof *HIGHLIGHT_NAMES;
  if (!pseudo || pseudo->count != 1 || pseudo->complex[0].compound_count != 1 || pseudo->complex[0].compounds[0].simple_count < 1) {
    return rows;
  }
  const GMARK_CSS_Compound * c = &pseudo->complex[0].compounds[0];
  const GMARK_CSS_Simple * s = &c->simples[c->simple_count - 1];
  if (s->kind != GMARK_CSS_SIMPLE_PSEUDO_ELEMENT) {
    return rows;
  }
  for (size_t i = 0; i < rows; i++) {
    if (s->name.length == strlen(HIGHLIGHT_NAMES[i]) && memcmp(s->name.data, HIGHLIGHT_NAMES[i], s->name.length) == 0) {
      return i;
    }
  }
  return rows;
}

static bool is_highlight_pseudo(const GMARK_CSS_Selector_List * pseudo) {
  return highlight_kind(pseudo) < sizeof HIGHLIGHT_NAMES / sizeof *HIGHLIGHT_NAMES;
}

/// The argument of a highlight pseudo-element (`::highlight(name)`), empty for the others.
static GMARK_CSS_String highlight_argument(const GMARK_CSS_Selector_List * pseudo) {
  const GMARK_CSS_Compound * c = &pseudo->complex[0].compounds[0];
  const GMARK_CSS_Simple * s = &c->simples[c->simple_count - 1];
  GMARK_CSS_String none = {NULL, 0};
  return s->string_count ? s->strings[0] : none;
}

static GMARK_CSS_Status parse_pseudo(css_core * core, const char * text, size_t length, bool chains, GMARK_CSS_Selector_List ** list, bool * null_obj);
static GMARK_CSS_Status style_of(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, GMARK_CSS_Computed_Style ** out);
static GMARK_CSS_Status in_details_content(css_core * core, const void * element, const void * parent, bool * yes);
static GMARK_CSS_Status details_content_selector(css_core * core, css_cmps * cs, const GMARK_CSS_Selector_List ** out);
static GMARK_CSS_Status pseudo_style_of(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, const GMARK_CSS_Computed_Style * of_element,
    const GMARK_CSS_Selector_List * pseudo, GMARK_CSS_Computed_Style ** out);
static GMARK_CSS_Status compute_one_hl(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, const GMARK_CSS_Computed_Style * parent,
    const GMARK_CSS_Selector_List * pseudo, bool highlight, const GMARK_CSS_Computed_Style * highlight_parent, GMARK_CSS_Computed_Style ** out);

/// What pseudo_key()'s buffer holds: the names of PSEUDO_CHAIN_MAX pseudo-elements and what joins them.
#define PSEUDO_KEY_BYTES 128

/// The longest chain of pseudo-elements that is asked for (`::picker(select)::before::marker` is three).
#define PSEUDO_CHAIN_MAX 4

/// The number of pseudo-elements of a list parse_pseudo() made, or of one a caller gave: 0 for no list and for one that is not a chain.
static size_t chain_links(const GMARK_CSS_Selector_List * pseudo) {
  if (!pseudo || pseudo->count != 1 || pseudo->complex[0].compound_count != 1) {
    return 0;
  }
  return pseudo->complex[0].compounds[0].simple_count;
}

/// A chain without its last pseudo-element (`::before` of `::before::marker`): its text, as it serializes, and its own list. The list is parsed, not cut out of the chain's: a list is one
/// parse, and the matcher remembers what it matched by it. `*text` (the allocator's, gmark_css_selector_buffer_free()) holds the whole chain; the first `*length` bytes of it are the prefix.
static GMARK_CSS_Status chain_prefix(css_core * core, const GMARK_CSS_Selector_List * pseudo, char ** text, size_t * length, GMARK_CSS_Selector_List ** list) {
  *text = NULL;
  *length = 0;
  *list = NULL;
  size_t n = 0;
  GMARK_CSS_Status st = gmark_css_selector_serialize_buffer(pseudo, &core->alloc, text, &n);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  size_t end = n;
  while (end >= 2 && !((*text)[end - 2] == ':' && (*text)[end - 1] == ':')) {
    end--;
  }
  bool none = true;
  if (end > 2) {
    *length = end - 2;
    st = parse_pseudo(core, *text, *length, true, list, &none);
  }
  if (st == GMARK_CSS_OK && (none || !*list)) {
    st = GMARK_CSS_E_INTERNAL;   /* the beginning of a chain is a chain */
  }
  return st;
}

/// The highlight `pseudo` (one pseudo-element) of the `::details-content` of `details`: `::details-content` followed by it, inheriting from `above`, the highlight of the `details`.
static GMARK_CSS_Status slot_highlight(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * details, const GMARK_CSS_Selector_List * pseudo,
    const GMARK_CSS_Computed_Style * above, GMARK_CSS_Computed_Style ** out) {
  *out = NULL;
  char * name = NULL;
  size_t name_length = 0;
  GMARK_CSS_Status st = gmark_css_selector_serialize_buffer(pseudo, &core->alloc, &name, &name_length);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  static const char slot[] = "::details-content";
  char * text = gmark_allocator_malloc(&core->alloc, sizeof slot - 1 + name_length + 1);
  GMARK_CSS_Selector_List * chain = NULL;
  const GMARK_CSS_Selector_List * content = NULL;
  GMARK_CSS_Computed_Style * es = NULL;
  GMARK_CSS_Computed_Style * originating = NULL;
  bool none = false;
  if (!text) {
    st = GMARK_CSS_E_OOM;
  }
  else {
    memcpy(text, slot, sizeof slot - 1);
    memcpy(text + sizeof slot - 1, name, name_length);
    text[sizeof slot - 1 + name_length] = '\0';
    st = parse_pseudo(core, text, sizeof slot - 1 + name_length, true, &chain, &none);
    if (st == GMARK_CSS_OK && (none || !chain)) {
      st = GMARK_CSS_E_INTERNAL;
    }
  }
  if (st == GMARK_CSS_OK) {
    st = details_content_selector(core, cs, &content);
  }
  if (st == GMARK_CSS_OK) {
    st = style_of(core, cs, index, details, &es);
  }
  if (st == GMARK_CSS_OK) {
    st = pseudo_style_of(core, cs, index, details, es, content, &originating);
  }
  if (st == GMARK_CSS_OK) {
    st = compute_one_hl(core, cs, index, details, originating, chain, true, above, out);
  }
  gmark_css_computed_free(originating);
  gmark_css_computed_free(es);
  gmark_css_selector_list_free(chain);
  gmark_allocator_free(&core->alloc, text);
  gmark_css_selector_buffer_free(&core->alloc, name);
  return st;
}

/// The kept style of one highlight pseudo-element of an element, or NULL.
static const GMARK_CSS_Computed_Style * highlight_find(const css_rec * r, size_t kind, GMARK_CSS_String name) {
  for (const css_hl * h = r ? r->highlights : NULL; h; h = h->next) {
    if (h->kind == kind && h->length == name.length && (!name.length || memcmp(h->name, name.data, name.length) == 0)) {
      return h->style;
    }
  }
  return NULL;
}

/// Keep it, where the element's record holds a style that will take it along. Without memory it is not kept.
static void highlight_keep(css_core * core, css_cmps * cs, const void * element, size_t kind, GMARK_CSS_String name, const GMARK_CSS_Computed_Style * style) {
  css_rec * r = rec_find(cs, element);
  if (!r || (!r->style && !r->spine_at) || highlight_find(r, kind, name)) {
    return;
  }
  css_hl * h = gmark_allocator_calloc(&core->alloc, 1, sizeof *h);
  if (!h) {
    return;
  }
  if (name.length) {
    h->name = css_core_dup(core, name.data, name.length);
    if (!h->name) {
      gmark_allocator_free(&core->alloc, h);
      return;
    }
  }
  h->kind = kind;
  h->length = name.length;
  h->style = gmark_css_computed_retain((GMARK_CSS_Computed_Style *)(uintptr_t)style);
  h->next = r->highlights;
  r->highlights = h;
}

/// The parents a caller gives for one computation (gmark_cssom_document_computed_style_with_parents()).
typedef struct {
  const GMARK_CSS_Computed_Style * parent;       ///< What the style is made from, or NULL for what the document would take.
  const GMARK_CSS_Computed_Style * first_line;   ///< What it inherits from on a first formatted line, or NULL.
  const GMARK_CSS_Position_Option * option;      ///< The position option applied (gmark_cssom_document_position_option_style()), NO_POSITION_OPTION, or NULL for the recorded one.
  bool undeclared;                               ///< Without animations and transitions: the computed base style.
  const GMARK_CSS_Declaration_Block * block;     ///< The declarations to compute instead of the element's cascade (gmark_cssom_document_block_style()), or NULL.
  const GMARK_CSS_Fragment_Place * places;       ///< The fragment boxes the styled part lives in (gmark_cssom_document_computed_style_in_fragments()), or NULL.
  size_t place_count;
  uint64_t state;                                ///< More state bits the pseudo-element asked for is in (gmark_cssom_document_computed_style_in_state()), or 0.
} css_given_parents;

static GMARK_CSS_Status style_with_parents(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, const GMARK_CSS_Computed_Style * of_element,
    const GMARK_CSS_Selector_List * list, const css_given_parents * given, GMARK_CSS_Computed_Style ** out);

/// The style of a pseudo-element of an element. A pseudo-element of a pseudo-element (`::before::marker`) is made from the style of the one it is on, which is its originating element
/// and its inheritance parent (css_style.h), and that one in the same way from the element's. A highlight pseudo-element inherits from the same pseudo-element of the parent element (css_style.h, GMARK_CSS_Style_Options::highlight), which
/// inherits from its parent's: the styles are made from the nearest element above whose highlight is kept (else the root) down, each from the one above, and each is kept with the element's
/// style (css_rec::highlights), so that the highlight of every element of a tree costs one cascade each.
static GMARK_CSS_Status pseudo_style_of(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, const GMARK_CSS_Computed_Style * of_element,
    const GMARK_CSS_Selector_List * pseudo, GMARK_CSS_Computed_Style ** out) {
  if (chain_links(pseudo) > 1) {
    char * text = NULL;
    size_t length = 0;
    GMARK_CSS_Selector_List * prefix = NULL;
    GMARK_CSS_Computed_Style * originating = NULL;
    GMARK_CSS_Status st = chain_prefix(core, pseudo, &text, &length, &prefix);
    if (st == GMARK_CSS_OK) {
      /* what is asked of the style being made (its starting style, the keyframes it names, the value under its animations) is not asked of the one it inherits from */
      const bool starting = core->starting_apply;
      GMARK_CSS_Keyframes_Probe * const probe = core->kf_probe;
      const struct css_before_change_request * const before = core->before_change;
      core->starting_apply = false;
      core->kf_probe = NULL;
      core->before_change = NULL;
      st = pseudo_style_of(core, cs, index, element, of_element, prefix, &originating);
      core->starting_apply = starting;
      core->kf_probe = probe;
      core->before_change = before;
    }
    if (st == GMARK_CSS_OK && is_highlight_pseudo(pseudo)) {
      /* a highlight at the end of a chain (`::details-content::selection`, the only chain the selector grammar ends with one): CSS Pseudo-Elements 4, "Highlight Inheritance": it
         inherits from the same highlight "of its originating element's parent element", and the element that backs `::details-content` (the content slot of the shadow tree) has
         the `details` for its parent; its other properties are those of the chain's beginning, as for any pseudo-element */
      GMARK_CSS_Selector_List * last = NULL;
      GMARK_CSS_Computed_Style * above = NULL;
      bool none = false;
      st = parse_pseudo(core, text + length, strlen(text + length), false, &last, &none);
      if (st == GMARK_CSS_OK && (none || !last)) {
        st = GMARK_CSS_E_INTERNAL;
      }
      if (st == GMARK_CSS_OK) {
        st = pseudo_style_of(core, cs, index, element, of_element, last, &above);
      }
      if (st == GMARK_CSS_OK) {
        st = compute_one_hl(core, cs, index, element, originating, pseudo, true, above, out);
      }
      gmark_css_computed_free(above);
      gmark_css_selector_list_free(last);
    }
    else if (st == GMARK_CSS_OK) {
      st = compute_one(core, cs, index, element, originating, pseudo, out);
    }
    gmark_css_computed_free(originating);
    gmark_css_selector_list_free(prefix);
    gmark_css_selector_buffer_free(&core->alloc, text);
    return st;
  }
  if (css_fragment_requested(pseudo)) {
    const css_given_parents none = {NULL, NULL, NULL, false, NULL, NULL, 0, 0};
    return style_with_parents(core, cs, index, element, of_element, pseudo, &none, out);
  }
  if (!is_highlight_pseudo(pseudo)) {
    return compute_one(core, cs, index, element, of_element, pseudo, out);
  }
  const void ** chain = NULL;
  size_t n = 0, cap = 0;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  const void * e = element;
  /* only a plain read's styles are kept or taken: the ones of a starting style, a probe or a computation without animations are made for that alone */
  const bool plain = !cs->pass && !core->starting_apply && !core->kf_probe && !core->before_change && !core->no_animations && !core->no_transitions;
  const size_t kind = highlight_kind(pseudo);
  const GMARK_CSS_String argument = highlight_argument(pseudo);
  GMARK_CSS_Computed_Style * above = NULL;   /* the highlight of the element above the one to compute */
  while (e) {
    const css_rec * kept_at = plain ? rec_find(cs, e) : NULL;
    const GMARK_CSS_Computed_Style * kept = highlight_find(kept_at, kind, argument);
    if (kept) {
      above = gmark_css_computed_retain((GMARK_CSS_Computed_Style *)(uintptr_t)kept);
      break;
    }
    if (n == cap) {
      const size_t grown = cap ? cap * 2 : 16;
      const void ** bigger = gmark_allocator_realloc(&core->alloc, (void *)chain, grown * sizeof *chain);
      if (!bigger) {
        st = GMARK_CSS_E_OOM;
        break;
      }
      chain = bigger;
      cap = grown;
    }
    if (n >= MAX_CHAIN) {
      st = GMARK_CSS_E_LIMIT_ELEMENTS;
      break;
    }
    chain[n++] = e;
    st = parent_of(core, e, &e);
    if (st != GMARK_CSS_OK) {
      break;
    }
  }
  /* `e` is the element whose kept highlight the walk stopped at, and NULL when it reached the root */
  const void * const from_kept = above ? e : NULL;
  if (from_kept && !n) {
    *out = above;   /* the element's own */
    gmark_allocator_free(&core->alloc, (void *)chain);
    return GMARK_CSS_OK;
  }
  for (size_t i = n; st == GMARK_CSS_OK && i-- > 0;) {
    GMARK_CSS_Computed_Style * made = NULL;
    const void * const parent = i + 1 < n ? chain[i + 1] : from_kept;
    if (parent) {
      /* content of a `details` is in the content slot, whose highlight is between the details' and its own (the slot is its parent in the flat tree) */
      bool content = false;
      st = in_details_content(core, chain[i], parent, &content);
      if (st == GMARK_CSS_OK && content) {
        st = slot_highlight(core, cs, index, parent, pseudo, above, &made);
        gmark_css_computed_free(above);
        above = st == GMARK_CSS_OK ? made : NULL;
        made = NULL;
      }
      if (st != GMARK_CSS_OK) {
        break;
      }
    }
    if (i == 0) {
      st = compute_one_hl(core, cs, index, element, of_element, pseudo, true, above, &made);
    }
    else {
      GMARK_CSS_Computed_Style * es = NULL;
      st = style_of(core, cs, index, chain[i], &es);
      if (st == GMARK_CSS_OK) {
        st = compute_one_hl(core, cs, index, chain[i], es, pseudo, true, above, &made);
        gmark_css_computed_free(es);
      }
    }
    gmark_css_computed_free(above);
    above = st == GMARK_CSS_OK ? made : NULL;
    if (st == GMARK_CSS_OK && plain) {
      highlight_keep(core, cs, chain[i], kind, argument, above);
    }
  }
  gmark_allocator_free(&core->alloc, (void *)chain);
  if (st != GMARK_CSS_OK) {
    gmark_css_computed_free(above);
    return st;
  }
  *out = above;
  return GMARK_CSS_OK;
}

/// The inheritance parent of an element through the caller's interface: NULL at the root.
static GMARK_CSS_Status parent_of(css_core * core, const void * element, const void ** parent) {
  GMARK_CSS_Element_Result er;
  memset(&er, 0, sizeof er);
  const GMARK_CSS_Status st = gmark_css_element_get_inheritance_parent(core->config.element_interface, element, parent, &er);
  if (st != GMARK_CSS_OK) {
    css_computed_note_failure(core, st, "parent", 6, 0);
  }
  return st;
}

/* ---- the shadow tree of `details` ------------------------------------------------------------------------------------------------------------------------
 *
 * The HTML Standard, "The details and summary elements": a `details` has an internal shadow tree whose first slot takes its first `summary` child and whose second slot takes every other child
 * and matches `::details-content`. A caller's tree has no such shadow tree (a Markup tree has none at all), so the one thing of it that the cascade shows is done here: a child of an HTML
 * `details` that the first slot does not take inherits from the `::details-content` pseudo-element of the `details`, as both pinned browsers have it. A caller who models the tree itself
 * (an inheritance parent that is not the `details`, an assigned slot, a shadow tree on the host) is left to it. */

/// Whether the element is the HTML element `name` (css_element.c), the failure noted.
static GMARK_CSS_Status is_html_element(css_core * core, const void * element, const char * name, bool * yes) {
  const char * callback = NULL;
  const GMARK_CSS_Status st = css_element_is_html(core->config.element_interface, (GMARK_CSS_Element_Handle)element, name, yes, &callback);
  if (st != GMARK_CSS_OK) {
    css_computed_note_failure(core, st, callback, strlen(callback), 0);
  }
  return st;
}

/// Whether `element`, whose inheritance parent is `parent`, is in the content of a `details` (css_element.c), the failure noted.
static GMARK_CSS_Status in_details_content(css_core * core, const void * element, const void * parent, bool * yes) {
  const char * callback = NULL;
  const GMARK_CSS_Status st = css_element_in_details_content(core->config.element_interface, (GMARK_CSS_Element_Handle)element, (GMARK_CSS_Element_Handle)parent, yes, &callback);
  if (st != GMARK_CSS_OK) {
    css_computed_note_failure(core, st, callback, strlen(callback), 0);
  }
  return st;
}

/// The `::details-content` selector of the session, parsed once.
static GMARK_CSS_Status details_content_selector(css_core * core, css_cmps * cs, const GMARK_CSS_Selector_List ** out) {
  if (!cs->details_content) {
    bool none = false;
    const GMARK_CSS_Status st = parse_pseudo(core, "::details-content", 17, false, &cs->details_content, &none);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    if (none) {
      return GMARK_CSS_E_INTERNAL;
    }
  }
  *out = cs->details_content;
  return GMARK_CSS_OK;
}

/// The style `element` inherits from, where `parent` is the style of its inheritance parent: `parent` (one more count), or for an element in the content of a `details` the style of the
/// `::details-content` of it, made without what belongs to the element being computed. When `parent` is the cached style of the `details`, the slot's style is kept with it
/// (`css_rec::content`): the other children take it, and the container queries of the content read it.
static GMARK_CSS_Status inheritance_style(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, const GMARK_CSS_Computed_Style * parent,
    GMARK_CSS_Computed_Style ** out) {
  *out = NULL;
  const void * up = NULL;
  GMARK_CSS_Status st = parent_of(core, element, &up);
  bool content = false;
  if (st == GMARK_CSS_OK && up) {
    st = in_details_content(core, element, up, &content);
  }
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!content) {
    *out = gmark_css_computed_retain((GMARK_CSS_Computed_Style *)(uintptr_t)parent);
    return GMARK_CSS_OK;
  }
  const css_rec * cached = rec_find(cs, up);
  /* where the chain in progress, or the one the cache keeps, holds the slot of the `details` */
  GMARK_CSS_Computed_Style ** held = NULL;
  const size_t at = cs->pass ? pass_find(cs->pass, up) : 0;
  if (cs->pass && at < cs->pass->n && cs->pass->style[at] == parent) {
    held = &cs->pass->content[at];
  }
  else if (cached && cached->spine_at && cs->spine[cached->spine_at - 1].style == parent && !core->no_animations && !core->no_transitions) {
    held = &cs->spine[cached->spine_at - 1].content;
  }
  if (held && *held) {
    *out = gmark_css_computed_retain(*held);
    return GMARK_CSS_OK;
  }
  const bool keep = cached && cached->style == parent && !core->no_animations && !core->no_transitions;
  if (keep && cached->content) {
    *out = gmark_css_computed_retain(cached->content);
    if (held) {
      *held = gmark_css_computed_retain(*out);
    }
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Selector_List * pseudo = NULL;
  st = details_content_selector(core, cs, &pseudo);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  const bool starting = core->starting_apply;
  GMARK_CSS_Keyframes_Probe * const probe = core->kf_probe;
  const struct css_before_change_request * const before = core->before_change;
  core->starting_apply = false;
  core->kf_probe = NULL;
  core->before_change = NULL;
  st = compute_from(core, cs, index, up, parent, pseudo, false, NULL, NULL, NULL, out);
  core->starting_apply = starting;
  core->kf_probe = probe;
  core->before_change = before;
  if (st == GMARK_CSS_OK && keep) {
    css_rec * r = rec_find(cs, up);
    if (r && r->style == parent && !r->content) {
      r->content = gmark_css_computed_retain(*out);
    }
  }
  if (st == GMARK_CSS_OK && held && !*held) {
    *held = gmark_css_computed_retain(*out);
  }
  return st;
}

/* how an after-change style is made (after_change_style_from()) */
#define AC_STARTING 1u      ///< The element's `@starting-style` rules apply.
#define AC_TRANSITIONS 2u   ///< With the running transitions.
#define AC_IN_PASS 4u       ///< One computation of a flush: the pass goes on.
#define AC_ANCESTOR 8u      ///< The style is made for what inherits from it: whether the element is rendered is not asked.

/* ---- the chain of a computation ---------------------------------------------------------------------------------------------------------------------- */

/// Hold every style from the root to `element` for the computations that follow, making and caching the ones the cache does not have, until chain_release(). `c` is zeroed.
static GMARK_CSS_Status chain_hold(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, css_chain * c) {
  GMARK_CSS_Status st = chain_walk(core, element, c);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  c->outer = cs->pass;
  c->installed = true;
  cs->pass = &c->pass;
  /* what the cache has is taken first: making a missing one may drop others */
  for (size_t i = 0; i < c->pass.n; i++) {
    const css_rec * r = rec_find(cs, c->elements[i]);
    if (r && r->style) {
      c->pass.style[i] = gmark_css_computed_retain(r->style);
      c->pass.content[i] = r->content ? gmark_css_computed_retain(r->content) : NULL;
    }
  }
  for (size_t i = c->pass.n; st == GMARK_CSS_OK && i-- > 0;) {
    const GMARK_CSS_Computed_Style * above = i + 1 < c->pass.n ? c->pass.style[i + 1] : NULL;
    if (!c->pass.style[i]) {
      st = compute_one(core, cs, index, c->elements[i], above, NULL, &c->pass.style[i]);
      if (st == GMARK_CSS_OK && !cache_put(core, cs, c->elements[i], c->pass.style[i], core->match.root_given && c->elements[c->pass.n - 1] == core->match.root)) {
        st = GMARK_CSS_E_OOM;
      }
    }
    else if (above && !c->pass.content[i + 1]) {
      /* the `::details-content` between the two, if there is one, is made with the child, which was not made again */
      GMARK_CSS_Computed_Style * from = NULL;
      st = inheritance_style(core, cs, index, c->elements[i], above, &from);
      gmark_css_computed_free(from);
    }
  }
  return st;
}

/// Whether the chain the cache keeps may be read and moved: not by a read made from a callback of another, nor over the chain of a computation in progress (chain_hold()).
static bool spine_usable(const css_core * core, const css_cmps * cs) {
  return core->computing <= 1 && !cs->pass;
}

/// Make the kept chain hold `element` and every ancestor of it, with their styles, the element's at `*at`. What it shares with the chain of the element read before is left as it is,
/// and styles the cache still has are taken; the rest are made, from the top down, and cached.
static GMARK_CSS_Status spine_seek(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, size_t * at) {
  if (cs->spine_stale) {
    spine_truncate(core, cs, 0);
    cs->spine_stale = false;
  }
  const css_rec * r = rec_find(cs, element);
  if (r && r->spine_at && cs->spine[r->spine_at - 1].style) {
    *at = r->spine_at - 1;
    return GMARK_CSS_OK;
  }
  const void ** below = NULL;   /* the elements not in the chain, the one asked about first */
  size_t n = 0, cap = 0, keep = 0;
  const void * top = NULL;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  for (const void * e = element; e;) {
    r = rec_find(cs, e);
    if (r && r->spine_at) {
      keep = r->spine_at;
      top = cs->spine[0].element;
      break;
    }
    if (n == cap) {
      const size_t grown = cap ? cap * 2 : 16;
      const void ** bigger = gmark_allocator_realloc(&core->alloc, (void *)below, grown * sizeof *below);
      if (!bigger) {
        st = GMARK_CSS_E_OOM;
        break;
      }
      below = bigger;
      cap = grown;
    }
    below[n++] = e;
    top = e;
    const void * up = NULL;
    st = parent_of(core, e, &up);
    if (st != GMARK_CSS_OK) {
      break;
    }
    e = up;
    if (n >= MAX_CHAIN) {
      st = e ? GMARK_CSS_E_LIMIT_ELEMENTS : GMARK_CSS_OK;
      break;
    }
  }
  if (st == GMARK_CSS_OK && keep + n > MAX_CHAIN) {
    st = GMARK_CSS_E_LIMIT_ELEMENTS;
  }
  if (st == GMARK_CSS_OK) {
    spine_truncate(core, cs, keep);
    if (keep + n > cs->spine_cap) {
      size_t grown = cs->spine_cap ? cs->spine_cap : 16;
      while (grown < keep + n) {
        grown *= 2;
      }
      css_held * bigger = gmark_allocator_realloc(&core->alloc, cs->spine, grown * sizeof *bigger);
      if (bigger) {
        cs->spine = bigger;
        cs->spine_cap = grown;
      }
      else {
        st = GMARK_CSS_E_OOM;
      }
    }
  }
  const bool connected = core->match.root_given && top == core->match.root;
  for (size_t i = n; st == GMARK_CSS_OK && i-- > 0;) {
    css_rec * rec = rec_get(core, cs, below[i]);
    if (!rec) {
      st = GMARK_CSS_E_OOM;
      break;
    }
    const size_t k = cs->nspine++;
    cs->spine[k] = (css_held){below[i], NULL, NULL};
    rec->spine_at = k + 1;
    rec_current(cs, rec);
    rec->connected = connected;
    GMARK_CSS_Computed_Style * above = k ? cs->spine[k - 1].style : NULL;
    if (rec->style) {
      cs->spine[k].style = gmark_css_computed_retain(rec->style);
      cs->spine[k].content = rec->content ? gmark_css_computed_retain(rec->content) : NULL;
      if (above && !cs->spine[k - 1].content) {
        /* the `::details-content` between the two, if there is one, is made with the child, which was not made again */
        GMARK_CSS_Computed_Style * from = NULL;
        st = inheritance_style(core, cs, index, below[i], above, &from);
        gmark_css_computed_free(from);
      }
    }
    else {
      GMARK_CSS_Computed_Style * made = NULL;
      st = compute_one(core, cs, index, below[i], above, NULL, &made);
      if (st == GMARK_CSS_OK) {
        cs->spine[k].style = made;
        if (!cache_put(core, cs, below[i], made, connected)) {
          st = GMARK_CSS_E_OOM;
        }
      }
    }
    if (st != GMARK_CSS_OK) {
      spine_truncate(core, cs, k);
    }
  }
  gmark_allocator_free(&core->alloc, (void *)below);
  if (st == GMARK_CSS_OK) {
    *at = keep + n - 1;
  }
  return st;
}

/// Before the computations that read an element's ancestors from the cache: nothing to do where style_of() left the kept chain at the element, and otherwise, where the cache has dropped a
/// style, the chain held until chain_release(). `c` is zeroed.
static GMARK_CSS_Status hold_ancestors(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, css_chain * c) {
  return cs->lossy && !spine_usable(core, cs) ? chain_hold(core, cs, index, element, c) : GMARK_CSS_OK;
}

/// The style of an element: from the cache, or computed down the chain from the nearest cached ancestor. `*out` has one count of the caller's. Where the cache cannot be relied on to hold
/// the ancestors, the kept chain is left holding `element` and all of them (spine_seek()).
static GMARK_CSS_Status style_of(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, GMARK_CSS_Computed_Style ** out) {
  css_rec * hit = rec_find(cs, element);
  if (cs->lossy && spine_usable(core, cs)) {
    if (hit && hit->style) {
      core->counters.computed_cache_hits++;
    }
    size_t at = 0;
    const GMARK_CSS_Status st = spine_seek(core, cs, index, element, &at);
    if (st == GMARK_CSS_OK) {
      *out = gmark_css_computed_retain(cs->spine[at].style);
    }
    return st;
  }
  if (hit && hit->style) {
    core->counters.computed_cache_hits++;
    *out = gmark_css_computed_retain(hit->style);
    return GMARK_CSS_OK;
  }
  const void ** chain = NULL;
  size_t n = 0, cap = 0;
  GMARK_CSS_Computed_Style * base = NULL;
  bool connected = false;
  const void * top = element;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  for (const void * e = element; e;) {
    css_rec * r = rec_find(cs, e);
    if (e != element && r && r->style) {
      core->counters.computed_cache_hits++;
      base = gmark_css_computed_retain(r->style);
      rec_current(cs, r);
      connected = r->connected;
      break;
    }
    if (n == cap) {
      const size_t grown = cap ? cap * 2 : 16;
      const void ** bigger = gmark_allocator_realloc(&core->alloc, (void *)chain, grown * sizeof *chain);
      if (!bigger) {
        st = GMARK_CSS_E_OOM;
        break;
      }
      chain = bigger;
      cap = grown;
    }
    if (n >= MAX_CHAIN) {
      st = GMARK_CSS_E_LIMIT_ELEMENTS;
      break;
    }
    chain[n++] = e;
    top = e;
    const void * up = NULL;
    st = parent_of(core, e, &up);
    if (st != GMARK_CSS_OK) {
      break;
    }
    e = up;
  }
  if (!base) {
    connected = core->match.root_given && top == core->match.root;
  }
  if (st == GMARK_CSS_OK && (cs->lossy || cs->nstyles + n > max_cached(core))) {
    /* the cache has lost an ancestor, or would lose one on the way down, and a query container above may be it: the whole chain is kept */
    gmark_allocator_free(&core->alloc, (void *)chain);
    gmark_css_computed_free(base);
    if (spine_usable(core, cs)) {
      size_t at = 0;
      st = spine_seek(core, cs, index, element, &at);
      if (st == GMARK_CSS_OK) {
        *out = gmark_css_computed_retain(cs->spine[at].style);
      }
      return st;
    }
    css_chain held;
    memset(&held, 0, sizeof held);
    st = chain_hold(core, cs, index, element, &held);
    if (st == GMARK_CSS_OK) {
      *out = gmark_css_computed_retain(held.pass.style[0]);
    }
    chain_release(core, cs, &held);
    return st;
  }
  GMARK_CSS_Computed_Style * current = base;   /* the style of the element above the one to compute */
  for (size_t i = n; st == GMARK_CSS_OK && i-- > 0;) {
    GMARK_CSS_Computed_Style * made = NULL;
    st = compute_one(core, cs, index, chain[i], current, NULL, &made);
    if (st != GMARK_CSS_OK) {
      break;
    }
    if (!cache_put(core, cs, chain[i], made, connected)) {
      gmark_css_computed_free(made);
      st = GMARK_CSS_E_OOM;
      break;
    }
    gmark_css_computed_free(current);
    current = made;
  }
  gmark_allocator_free(&core->alloc, (void *)chain);
  if (st != GMARK_CSS_OK) {
    gmark_css_computed_free(current);
    return st;
  }
  *out = current;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_computed_parent_style(const css_resolve_in * in, GMARK_CSS_Computed_Style ** out) {
  *out = NULL;
  if (in->pseudo) {
    *out = gmark_css_computed_retain((GMARK_CSS_Computed_Style *)(uintptr_t)in->element_style);
    return GMARK_CSS_OK;
  }
  const void * up = NULL;
  GMARK_CSS_Status st = parent_of(in->core, in->element, &up);
  if (st != GMARK_CSS_OK || !up) {
    return st;
  }
  GMARK_CSS_Computed_Style * above = NULL;
  st = style_of(in->core, in->cs, in->index, up, &above);
  if (st == GMARK_CSS_OK) {
    st = inheritance_style(in->core, in->cs, in->index, in->element, above, out);
  }
  gmark_css_computed_free(above);
  return st;
}

/// Whether the computed `display` of a style is `none`.
static bool display_none(const GMARK_CSS_Computed_Style * s, GMARK_CSS_Property_Id display) {
  const GMARK_CSS_Value * v = gmark_css_computed_root(s, display);
  return v && v->kind == GMARK_CSS_VAL_KEYWORD && v->text.length == 4 && memcmp(v->text.data, "none", 4) == 0;
}

/// Whether what is above `element` leaves it no box: an ancestor with `display: none`, or the slot of a `details` between one and the next. One answer for each element, kept with its
/// record, so that asking it of every element of a tree visits each once.
static GMARK_CSS_Status hidden_by_ancestors(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, GMARK_CSS_Property_Id display, bool * yes) {
  *yes = false;
  const void ** chain = NULL;   /* the elements whose answer is not known, `element` first; the one past the last is `above` */
  size_t n = 0, cap = 0;
  const void * above = NULL;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  for (const void * e = element; e && n < MAX_CHAIN;) {
    css_rec * r = rec_find(cs, e);
    if (r && r->epoch == cs->epoch && r->hidden) {
      *yes = r->hidden == 2;
      above = e;
      break;
    }
    if (n == cap) {
      const size_t grown = cap ? cap * 2 : 16;
      const void ** bigger = gmark_allocator_realloc(&core->alloc, (void *)chain, grown * sizeof *chain);
      if (!bigger) {
        st = GMARK_CSS_E_OOM;
        break;
      }
      chain = bigger;
      cap = grown;
    }
    chain[n++] = e;
    st = parent_of(core, e, &e);
    if (st != GMARK_CSS_OK) {
      break;
    }
  }
  /* from the top down: an element is hidden if the one above it is, or has `display: none`, or the slot between them has */
  for (size_t i = n; st == GMARK_CSS_OK && i-- > 0;) {
    const void * up = i + 1 < n ? chain[i + 1] : above;
    if (up && !*yes) {
      GMARK_CSS_Computed_Style * s = NULL;
      st = style_of(core, cs, index, up, &s);
      if (st == GMARK_CSS_OK) {
        *yes = display_none(s, display);
        if (!*yes) {
          GMARK_CSS_Computed_Style * from = NULL;
          st = inheritance_style(core, cs, index, chain[i], s, &from);
          *yes = st == GMARK_CSS_OK && from != s && display_none(from, display);
          gmark_css_computed_free(from);
        }
      }
      gmark_css_computed_free(s);
    }
    css_rec * r = st == GMARK_CSS_OK && !cs->pass ? rec_find(cs, chain[i]) : NULL;
    if (r) {
      rec_current(cs, r);
      r->hidden = *yes ? 2 : 1;
    }
  }
  gmark_allocator_free(&core->alloc, (void *)chain);
  return st;
}

GMARK_CSS_Status css_computed_in_display_none(const css_resolve_in * in, bool * yes) {
  *yes = false;
  const GMARK_CSS_Property_Id display = gmark_css_registry_find_property(in->core->registry, "display", 7);
  if (!display) {
    return GMARK_CSS_OK;
  }
  if (in->pseudo) {
    /* the originating element is above the pseudo-element */
    GMARK_CSS_Computed_Style * s = NULL;
    const GMARK_CSS_Status st = style_of(in->core, in->cs, in->index, in->element, &s);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    *yes = display_none(s, display);
    gmark_css_computed_free(s);
    if (*yes) {
      return GMARK_CSS_OK;
    }
  }
  return hidden_by_ancestors(in->core, in->cs, in->index, in->element, display, yes);
}

/* ---- the first steps ---------------------------------------------------------------------------------------------------------------------------------- */

/// "elt is connected, part of the flat tree, and its shadow-including root has a browsing context ... being rendered".
static GMARK_CSS_Status is_rendered(css_core * core, const css_comp * c, const void * chain_top, bool * ok) {
  *ok = true;
  /* what the cache knows of the chain holds while the tree is as it was when the cache was filled */
  const css_cmps * cs = core->cs;
  bool hook = false;
  const bool known = cs && cs->pair_valid && cs->pgen == core->generation && cs->pepoch == core->tree_epoch && cs->ptree == css_core_tree_version(core, &hook);
  if (core->config.element_state) {
    const uint32_t flags = core->config.element_state(core->config.element_state_user, c->element);
    if ((flags & GMARK_CSSOM_ELEMENT_STATE_ALL) != GMARK_CSSOM_ELEMENT_STATE_ALL) {
      *ok = false;
      return GMARK_CSS_OK;
    }
  }
  else if (core->has_match && core->match.root_given) {
    /* no hook: the document element is the one the caller named, and an element is connected when the top of its chain is it (a loose element is its own top) */
    const void * top = chain_top ? chain_top : c->element;   /* a caller that holds the chain knows its top */
    for (size_t steps = 0; !chain_top && steps < MAX_CHAIN; steps++) {
      const css_rec * r = known ? rec_find(cs, top) : NULL;
      if (r && r->epoch == cs->epoch && r->connected) {
        top = core->match.root;
        break;
      }
      const void * up = NULL;
      const GMARK_CSS_Status st = parent_of(core, top, &up);
      if (st != GMARK_CSS_OK) {
        return st;
      }
      if (!up) {
        break;
      }
      top = up;
    }
    if (top != core->match.root) {
      *ok = false;
      return GMARK_CSS_OK;
    }
  }
  if (core->has_layout && core->layout.is_rendered) {
    bool r = true;
    const GMARK_CSS_Status st = core->layout.is_rendered(core->layout.user, c->element, c->pseudo, &r);
    if (st != GMARK_CSS_OK) {
      css_computed_note_failure(core, st, "is_rendered", 11, 0);
      return st;
    }
    *ok = r;
  }
  return GMARK_CSS_OK;
}

/* ---- the refresh -------------------------------------------------------------------------------------------------------------------------------------- */

static GMARK_CSS_Status refresh_read(GMARK_CSSOM_Decl * d) {
  css_comp * c = d->comp;
  css_core * core = d->obj.core;
  if (!c || c->detached || !css_document_alive(core)) {
    return GMARK_CSS_OK;
  }
  css_cmps * cs = core->cs;
  bool hook = false;
  const uint64_t tree = css_core_tree_version(core, &hook);
  bool cacheable = hook || core->tree_epoch > 0 || core->config.computed_trust_tree_changed;
  const uint64_t time = timeline_version(core, &cacheable);
  if (c->valid && cacheable && c->gen == core->generation && c->tree == tree && c->epoch == core->tree_epoch && c->cepoch == cs->cepoch && c->time == time && c->box == core->container_epoch &&
      c->report == cs->report_epoch) {
    return GMARK_CSS_OK;
  }
  core->counters.computed_refreshes++;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  GMARK_CSS_Declaration_Block * block = NULL;
  GMARK_CSS_Computed_Style * style = NULL;
  uint8_t * origins = NULL;
  size_t norigins = 0;
  char * untimed_custom = NULL;
  css_refused * refused = NULL;
  size_t nrefused = 0;
  bool empty = c->null_obj;
  core->in_callback++;   /* a mutation attempted from a callback of the caller's tree or layout is refused */
  if (!empty) {
    bool ok = true;
    st = is_rendered(core, c, NULL, &ok);
    empty = st == GMARK_CSS_OK && !ok;
  }
  core->in_callback--;
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (empty) {
    GMARK_CSS_Declaration_Options o = gmark_css_declaration_options_default();
    o.allocator = &core->alloc;
    o.max_declarations = core->config.max_declarations;
    o.max_output_bytes = core->config.max_output_bytes;
    st = gmark_css_block_new(core->registry, &o, &block);
  }
  else {
    const GMARK_CSS_Rule_Index * index = NULL;
    /* the index first: building it can replace the context the document made (the registrations of its `@property` rules changed) */
    st = css_index_current(core, &index);
    if (st == GMARK_CSS_OK) {
      st = ensure_context(core, cs);
    }
    if (st == GMARK_CSS_OK) {
      core->in_callback++;
      sync_pair(core, cs, cacheable, tree, time);
      st = ensure_match(core, cs);
      GMARK_CSS_Computed_Style * of_element = NULL;
      css_chain held;
      memset(&held, 0, sizeof held);
      if (st == GMARK_CSS_OK) {
        st = style_of(core, cs, index, c->element, &of_element);
      }
      if (st == GMARK_CSS_OK) {
        st = hold_ancestors(core, cs, index, c->element, &held);   /* the pseudo-element and the resolved values are computed under it */
      }
      if (st == GMARK_CSS_OK && c->pseudo) {
        st = pseudo_style_of(core, cs, index, c->element, of_element, c->pseudo, &style);
      }
      else {
        style = of_element;
      }
      if (st == GMARK_CSS_OK) {
        css_resolve_in in = {core, cs, c->element, c->pseudo, index, c->pseudo ? of_element : NULL};
        st = css_resolved_build(&in, style, &block, &origins, &norigins, &untimed_custom, &refused, &nrefused);
      }
      if (c->pseudo) {
        gmark_css_computed_free(of_element);
      }
      chain_release(core, cs, &held);
      core->in_callback--;
    }
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_computed_free(style);
    gmark_css_block_free(block);
    gmark_allocator_free(&core->alloc, origins);
    gmark_allocator_free(&core->alloc, untimed_custom);
    gmark_allocator_free(&core->alloc, refused);
    return st;
  }
  gmark_allocator_free(&core->alloc, c->refused);
  c->refused = refused;
  c->nrefused = nrefused;
  gmark_allocator_free(&core->alloc, c->untimed_custom);
  c->untimed_custom = untimed_custom;
  gmark_css_computed_free(style);
  gmark_css_block_free(d->block);
  d->block = block;
  gmark_allocator_free(&core->alloc, c->origins);
  c->origins = origins;
  c->norigins = norigins;
  c->valid = true;
  c->empty = empty;
  c->gen = core->generation;
  c->tree = tree;
  c->epoch = core->tree_epoch;
  c->cepoch = cs->cepoch;
  c->time = time;
  c->box = core->container_epoch;
  c->report = cs->report_epoch;
  d->version++;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_computed_refresh(GMARK_CSSOM_Decl * d) {
  css_core * core = d->obj.core;   /* the declaration holds the core, so the core outlives the read whatever the callbacks do to the handle */
  core->computing++;
  const GMARK_CSS_Status st = refresh_read(d);
  if (--core->computing == 0) {
    if (core->computed_teardown_pending) {
      core->computed_teardown_pending = false;
      css_computed_teardown(core);
    }
    if (core->cs && (core->cs->nreleased || core->cs->released_lost)) {
      flush_released(core, core->cs);
    }
  }
  return st;
}

/// The computed style (not the resolved declarations: those are what getComputedStyle() reads) of the element and pseudo-element of a computed declaration, for `computedStyleMap()`: made as the refresh
/// makes it, and given to the caller (one count). NULL, with GMARK_CSS_OK, for an element that has no style (disconnected, not rendered, a pseudo-element the style does not have).
static GMARK_CSS_Status style_for_read(GMARK_CSSOM_Decl * d, GMARK_CSS_Computed_Style ** out) {
  css_comp * c = d->comp;
  css_core * core = d->obj.core;
  *out = NULL;
  if (!c || c->detached || c->empty || c->null_obj || !css_document_alive(core)) {
    return GMARK_CSS_OK;
  }
  css_cmps * cs = core->cs;
  bool hook = false;
  const uint64_t tree = css_core_tree_version(core, &hook);
  bool cacheable = hook || core->tree_epoch > 0 || core->config.computed_trust_tree_changed;
  const uint64_t time = timeline_version(core, &cacheable);
  const GMARK_CSS_Rule_Index * index = NULL;
  GMARK_CSS_Status st = css_index_current(core, &index);
  if (st == GMARK_CSS_OK) {
    st = ensure_context(core, cs);
  }
  if (st != GMARK_CSS_OK) {
    return st;
  }
  core->in_callback++;
  sync_pair(core, cs, cacheable, tree, time);
  st = ensure_match(core, cs);
  GMARK_CSS_Computed_Style * of_element = NULL;
  GMARK_CSS_Computed_Style * style = NULL;
  if (st == GMARK_CSS_OK) {
    st = style_of(core, cs, index, c->element, &of_element);
  }
  if (st == GMARK_CSS_OK && c->pseudo) {
    css_chain held;
    memset(&held, 0, sizeof held);
    st = hold_ancestors(core, cs, index, c->element, &held);
    if (st == GMARK_CSS_OK) {
      st = pseudo_style_of(core, cs, index, c->element, of_element, c->pseudo, &style);
    }
    chain_release(core, cs, &held);
    gmark_css_computed_free(of_element);
  }
  else {
    style = of_element;
  }
  core->in_callback--;
  if (st != GMARK_CSS_OK) {
    gmark_css_computed_free(style);
    return st;
  }
  *out = style;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_computed_style_for(GMARK_CSSOM_Decl * d, GMARK_CSS_Computed_Style ** out) {
  *out = NULL;
  GMARK_CSS_Status st = css_computed_refresh(d);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  css_core * core = d->obj.core;
  core->computing++;
  st = style_for_read(d, out);
  if (--core->computing == 0) {
    if (core->computed_teardown_pending) {
      core->computed_teardown_pending = false;
      css_computed_teardown(core);
    }
    if (core->cs && (core->cs->nreleased || core->cs->released_lost)) {
      flush_released(core, core->cs);
    }
  }
  return st;
}

/* ---- the entry points ----------------------------------------------------------------------------------------------------------------------------------- */

/// "If pseudoElt is provided, is not the empty string, and starts with a colon, then: Parse pseudoElt as a <pseudo-element-selector>, and let type be the result. If type is failure,
/// or is a ::slotted() or ::part() pseudo-element, let obj be null."
static GMARK_CSS_Status parse_pseudo(css_core * core, const char * text, size_t length, bool chains, GMARK_CSS_Selector_List ** list, bool * null_obj) {
  *list = NULL;
  *null_obj = false;
  if (!text || length == 0 || text[0] != ':') {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Selector_Options so = gmark_css_selector_options_default();
  so.allocator = &core->alloc;
  GMARK_CSS_Selector_List * l = NULL;
  GMARK_CSS_Selector_Result res;
  memset(&res, 0, sizeof res);
  GMARK_CSS_Status st = gmark_css_selector_parse(text, length, &so, &l, &res);
  gmark_css_selector_result_free(&res);
  if (st == GMARK_CSS_E_OOM) {
    return st;
  }
  if (st != GMARK_CSS_OK || !l) {
    *null_obj = true;   /* failure, or a limit of the parse: not a pseudo-element selector */
    return GMARK_CSS_OK;
  }
  /* a <pseudo-element-selector> is one pseudo-element and nothing else; where `chains` is asked for, one or more, as the selector grammar lets them follow one another */
  /* ... and the whole string: white space after a complete selector is not part of it ("::before " is the empty declaration in both browsers; "::highlight( name " is not trailing, the
     unclosed function takes it) */
  bool good = l->count == 1 && l->complex[0].compound_count == 1 && !l->complex[0].relative && l->complex[0].span.end == length;
  const size_t links = good ? l->complex[0].compounds[0].simple_count : 0;
  good = good && links >= 1 && links <= (chains ? PSEUDO_CHAIN_MAX : 1u);
  for (size_t i = 0; good && i < links; i++) {
    const GMARK_CSS_Simple * s = &l->complex[0].compounds[0].simples[i];
    good = s->kind == GMARK_CSS_SIMPLE_PSEUDO_ELEMENT && !(s->name.length == 7 && memcmp(s->name.data, "slotted", 7) == 0) &&
        !(s->name.length == 4 && memcmp(s->name.data, "part", 4) == 0);
  }
  if (!good) {
    gmark_css_selector_list_free(l);
    *null_obj = true;
    return GMARK_CSS_OK;
  }
  *list = l;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_pseudo_target(css_core * core, const GMARK_Allocator * allocator, const char * text, size_t length, char ** key, size_t * key_length, bool * valid) {
  *key = NULL;
  *key_length = 0;
  *valid = false;
  /* "If value is not null and is an invalid <pseudo-element-selector>": one pseudo-element and the whole text (the single-colon forms of Selectors 2 are the two-colon ones) */
  if (!text || length == 0 || text[0] != ':') {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Selector_Options so = gmark_css_selector_options_default();
  so.allocator = &core->alloc;
  GMARK_CSS_Selector_List * l = NULL;
  GMARK_CSS_Selector_Result res;
  memset(&res, 0, sizeof res);
  GMARK_CSS_Status st = gmark_css_selector_parse(text, length, &so, &l, &res);
  gmark_css_selector_result_free(&res);
  if (st == GMARK_CSS_E_OOM) {
    return st;
  }
  if (st != GMARK_CSS_OK || !l) {
    return GMARK_CSS_OK;
  }
  const bool good = l->count == 1 && l->complex[0].compound_count == 1 && l->complex[0].compounds[0].simple_count == 1 && !l->complex[0].relative && l->complex[0].span.end == length &&
      l->complex[0].compounds[0].simples[0].kind == GMARK_CSS_SIMPLE_PSEUDO_ELEMENT;
  if (good) {
    st = effect_key(l, allocator, key, key_length);
    *valid = st == GMARK_CSS_OK;
  }
  gmark_css_selector_list_free(l);
  return st == GMARK_CSS_E_OOM ? st : GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_computed_style(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, GMARK_CSSOM_Decl ** out) {
  if (!document || !element || !out || (!pseudo && pseudo_length)) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  if (!core->config.element_interface) {
    return GMARK_CSS_E_UNSUPPORTED;
  }
  css_cmps * cs = css_cmps_get(core);
  if (!cs) {
    return GMARK_CSS_E_OOM;
  }
  GMARK_CSS_Selector_List * list = NULL;
  bool null_obj = false;
  /* CSSOM's pseudoElt is one <pseudo-element-selector>: a chain is the empty declaration here */
  GMARK_CSS_Status st = parse_pseudo(core, pseudo, pseudo_length, false, &list, &null_obj);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  css_rec * rec = rec_get(core, cs, element);
  css_comp * c = gmark_allocator_calloc(&core->alloc, 1, sizeof *c);
  GMARK_CSSOM_Decl * d = NULL;
  if (!rec || !c) {
    st = GMARK_CSS_E_OOM;
  }
  else {
    st = css_decl_create(core, GMARK_CSSOM_DECL_COMPUTED, 0, 1, 0, &d);
  }
  if (st != GMARK_CSS_OK) {
    gmark_allocator_free(&core->alloc, c);
    gmark_css_selector_list_free(list);
    if (rec) {
      rec_maybe_free(core, cs, rec);
    }
    return st;
  }
  c->element = element;
  c->pseudo = list;
  c->null_obj = null_obj;
  d->comp = c;
  chain_link(core, cs, d, rec);
  *out = d;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status after_change_style_from(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, unsigned how,
    GMARK_CSS_Keyframes_Probe * probe, css_pass * held, size_t compute, GMARK_CSS_Computed_Style ** out);

/// The after-change style of an element or pseudo-element, or its starting style (`starting`: the rules under `@starting-style` take part in the cascade of that one style, and only of it: it
/// "inherits from the parent's after-change style just like [the] after-change style does").
static GMARK_CSS_Status after_change_style(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, bool starting, bool transitions,
    GMARK_CSS_Keyframes_Probe * probe, GMARK_CSS_Computed_Style ** out) {
  return after_change_style_from(document, element, pseudo, pseudo_length, (starting ? AC_STARTING : 0u) | (transitions ? AC_TRANSITIONS : 0u), probe, NULL, 0, out);
}

/// after_change_style() with the chain held by the caller (`held`, of `element` and its ancestors; NULL: one is made here). The styles of the pass are made into it, and its container queries and
/// units read them. Of a held chain the styles of the first `compute` elements are made, from the last of them down to the element's, and those above are taken as they are: they are the styles the
/// whole chain would make again, which the caller knows because nothing they are made from has changed since (the tracker's flush says when). 0: none is made, and `pseudo` alone is.
static GMARK_CSS_Status after_change_style_from(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, unsigned how,
    GMARK_CSS_Keyframes_Probe * probe, css_pass * held, size_t compute, GMARK_CSS_Computed_Style ** out) {
  const bool starting = (how & AC_STARTING) != 0, transitions = (how & AC_TRANSITIONS) != 0;
  if (!document || !element || !out || (!pseudo && pseudo_length)) {
    return GMARK_CSS_E_INVALID;
  }
  *out = NULL;
  css_core * core = css_document_core(document);
  if (!core->config.element_interface) {
    return GMARK_CSS_E_UNSUPPORTED;
  }
  css_cmps * cs = css_cmps_get(core);
  if (!cs) {
    return GMARK_CSS_E_OOM;
  }
  GMARK_CSS_Selector_List * list = NULL;
  bool null_obj = false;
  GMARK_CSS_Status st = parse_pseudo(core, pseudo, pseudo_length, true, &list, &null_obj);
  if (st != GMARK_CSS_OK || null_obj) {
    return st;
  }
  /* an element that is not rendered (not in the document, say) has no after-change style, as it has no computed style to read: "being rendered" is the one test of getComputedStyle() */
  if (!(how & AC_ANCESTOR)) {
    css_comp probe;
    memset(&probe, 0, sizeof probe);
    probe.element = element;
    probe.pseudo = list;
    bool rendered = true;
    core->in_callback++;
    st = is_rendered(core, &probe, held && held->n ? held->element[held->n - 1] : NULL, &rendered);
    core->in_callback--;
    if (st != GMARK_CSS_OK || !rendered) {
      gmark_css_selector_list_free(list);
      return st;
    }
  }
  core->computing++;
  bool hook = false;
  const uint64_t tree = css_core_tree_version(core, &hook);
  bool cacheable = hook || core->tree_epoch > 0 || core->config.computed_trust_tree_changed;
  const uint64_t time = timeline_version(core, &cacheable);
  const GMARK_CSS_Rule_Index * index = NULL;
  st = css_index_current(core, &index);
  if (st == GMARK_CSS_OK) {
    st = ensure_context(core, cs);
  }
  css_chain own;
  memset(&own, 0, sizeof own);
  GMARK_CSS_Computed_Style * current = NULL;
  if (st == GMARK_CSS_OK) {
    core->in_callback++;
    core->no_transitions = !transitions;
    /* nothing a read made, no style and no answer of a query, is this pass's; and `false` leaves the pair invalid, so that what the pass learns (the answers of the container queries it asked, one
       that could not be answered with its status, the match context) is not a read's either: the next read starts from nothing, as it does after the tree changes */
    /* (the computations of one flush are one pass: the first starts from nothing and the rest go on from it, unless a read came between) */
    if (!(how & AC_IN_PASS) || cs->pair_valid) {
      sync_pair(core, cs, false, tree, time);
    }
    st = ensure_match(core, cs);
    if (st == GMARK_CSS_OK && !held) {
      st = chain_walk(core, element, &own);
      held = &own.pass;
      compute = own.pass.n;
    }
    css_pass * const outer = cs->pass;
    if (st == GMARK_CSS_OK) {
      cs->pass = held;
    }
    for (size_t i = st != GMARK_CSS_OK ? 0 : compute; st == GMARK_CSS_OK && i-- > 0;) {
      gmark_css_computed_free(held->style[i]);
      gmark_css_computed_free(held->content[i]);
      held->style[i] = held->content[i] = NULL;
      core->starting_apply = starting && i == 0 && !list;
      core->kf_probe = i == 0 && !list ? probe : NULL;
      st = compute_one(core, cs, index, held->element[i], i + 1 < held->n ? held->style[i + 1] : NULL, NULL, &held->style[i]);
      core->kf_probe = NULL;
      core->starting_apply = false;
    }
    if (st == GMARK_CSS_OK) {
      current = held->style[0] ? gmark_css_computed_retain(held->style[0]) : NULL;
    }
    if (st == GMARK_CSS_OK && list) {
      GMARK_CSS_Computed_Style * of_pseudo = NULL;
      core->starting_apply = starting;
      core->kf_probe = probe;
      st = pseudo_style_of(core, cs, index, element, current, list, &of_pseudo);
      core->kf_probe = NULL;
      core->starting_apply = false;
      gmark_css_computed_free(current);
      current = st == GMARK_CSS_OK ? of_pseudo : NULL;
    }
    core->no_transitions = false;
    cs->pass = outer;
    core->in_callback--;
  }
  chain_free(core, &own);
  gmark_css_selector_list_free(list);
  if (--core->computing == 0 && core->computed_teardown_pending) {
    core->computed_teardown_pending = false;
    css_computed_teardown(core);
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_computed_free(current);
    return st;
  }
  *out = current;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_document_after_change_all(GMARK_CSSOM_Document * document, const void * element, bool (*test)(void * user, const GMARK_CSS_Computed_Style * style), void * user,
    bool * all) {
  *all = false;
  css_core * core = css_document_core(document);
  if (!core->config.element_interface) {
    return GMARK_CSS_E_UNSUPPORTED;
  }
  css_chain chain;
  memset(&chain, 0, sizeof chain);
  core->in_callback++;
  GMARK_CSS_Status st = chain_walk(core, element, &chain);
  core->in_callback--;
  GMARK_CSS_Computed_Style * style = NULL;
  if (st == GMARK_CSS_OK) {
    /* one pass makes the style of the element and of each above it */
    st = after_change_style_from(document, element, NULL, 0, 0u, NULL, &chain.pass, chain.pass.n, &style);
  }
  if (st == GMARK_CSS_OK) {
    *all = style != NULL;
    for (size_t i = 0; *all && i < chain.pass.n; i++) {
      *all = chain.pass.style[i] && test(user, chain.pass.style[i]);
    }
  }
  gmark_css_computed_free(style);
  chain_free(core, &chain);
  return st;
}

GMARK_CSS_Status gmark_cssom_document_after_change_style(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length,
    GMARK_CSS_Computed_Style ** out) {
  return after_change_style(document, element, pseudo, pseudo_length, false, false, NULL, out);
}

GMARK_CSS_Status css_document_declared_style(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, GMARK_CSS_Computed_Style ** out) {
  if (!document) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  core->no_animations = true;
  const GMARK_CSS_Status st = after_change_style(document, element, pseudo, pseudo_length, false, false, NULL, out);
  core->no_animations = false;
  return st;
}

GMARK_CSS_Status css_document_effect_style(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, GMARK_CSS_Computed_Style ** out) {
  return after_change_style(document, element, pseudo, pseudo_length, false, true, NULL, out);
}

GMARK_CSS_Status css_document_keyframes_probe(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, GMARK_CSS_Keyframes_Probe * probe) {
  GMARK_CSS_Computed_Style * style = NULL;
  const GMARK_CSS_Status st = after_change_style(document, element, pseudo, pseudo_length, false, false, probe, &style);
  gmark_css_computed_free(style);
  return st;
}

GMARK_CSS_Status gmark_cssom_document_starting_style(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length,
    GMARK_CSS_Computed_Style ** out) {
  return after_change_style(document, element, pseudo, pseudo_length, true, false, NULL, out);
}

/* ---- the cached style as a read, and its versions ------------------------------------------------------------------------------------------------- */

/// The end of a read that was begun with `core->computing++`.
static void read_end(css_core * core) {
  if (--core->computing == 0) {
    if (core->computed_teardown_pending) {
      core->computed_teardown_pending = false;
      css_computed_teardown(core);
    }
    if (core->cs && (core->cs->nreleased || core->cs->released_lost)) {
      flush_released(core, core->cs);
    }
  }
}

/// The style `block` gives a box inside the one of `parent`, its container-relative units read as the element's.
static GMARK_CSS_Status style_of_block(css_core * core, css_cmps * cs, const void * element, const GMARK_CSS_Computed_Style * parent, const GMARK_CSS_Declaration_Block * block,
    GMARK_CSS_Computed_Style ** out) {
  GMARK_CSS_Compute_Result res;
  memset(&res, 0, sizeof res);
  core->counters.computed_computes++;
  const css_cq_resolver * const was = css_computed_cq_begin(core);
  const GMARK_CSS_Status st = gmark_css_compute_style(cs->ctx, block, parent, (GMARK_CSS_Element_Handle)element, parent->quirks, out, &res);
  css_cq_resolver_set(was);
  if (st == GMARK_CSS_OK) {
    share_style(core, cs, *out);
  }
  else {
    css_computed_note_failure(core, st, res.name, css_name_length(res.name, sizeof res.name), res.property);
  }
  return st;
}

/// The style of the element (`list` NULL) or pseudo-element made with the parents a caller gave. `of_element` is the element's own style. Neither the result nor anything on the way to it that
/// a read would not have made is cached. `*out` has one count of the caller's.
static GMARK_CSS_Status style_with_parents(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, const GMARK_CSS_Computed_Style * of_element,
    const GMARK_CSS_Selector_List * list, const css_given_parents * given, GMARK_CSS_Computed_Style ** out) {
  if (given->block) {
    return style_of_block(core, cs, element, given->parent ? given->parent : of_element, given->block, out);
  }
  GMARK_CSS_Computed_Style * natural = NULL;   /* what the document would make the style from */
  GMARK_CSS_Status st = GMARK_CSS_OK;
  const bool box = css_fragment_requested(list) != 0;   /* a fragment box is a box in the place of the element's: it inherits from what the element does */
  if (!list || box) {
    const css_resolve_in in = {core, cs, element, NULL, index, NULL};
    st = css_computed_parent_style(&in, &natural);
    if (st == GMARK_CSS_OK && !natural && (given->parent || given->first_line)) {
      st = GMARK_CSS_E_INVALID;   /* the root element is no box inside another */
    }
  }
  else if (chain_links(list) > 1) {
    char * text = NULL;
    size_t length = 0;
    GMARK_CSS_Selector_List * prefix = NULL;
    st = chain_prefix(core, list, &text, &length, &prefix);
    if (st == GMARK_CSS_OK) {
      st = pseudo_style_of(core, cs, index, element, of_element, prefix, &natural);
    }
    gmark_css_selector_list_free(prefix);
    gmark_css_selector_buffer_free(&core->alloc, text);
  }
  else {
    natural = gmark_css_computed_retain((GMARK_CSS_Computed_Style *)(uintptr_t)of_element);
  }
  if (st == GMARK_CSS_OK) {
    const bool animations = core->no_animations, transitions = core->no_transitions;
    core->no_animations = animations || given->undeclared;
    core->no_transitions = transitions || given->undeclared;
    core->in_fragments = (struct css_in_fragments){given->places, given->place_count, box ? of_element : NULL};
    if (cs->match) {
      cs->match->pseudo_forced = given->state;
    }
    st = compute_from(core, cs, index, element, given->parent ? given->parent : natural, list, false, NULL, given->first_line, given->option, out);
    memset(&core->in_fragments, 0, sizeof core->in_fragments);
    if (cs->match) {
      cs->match->pseudo_forced = 0;
    }
    core->no_animations = animations;
    core->no_transitions = transitions;
  }
  gmark_css_computed_free(natural);
  return st;
}

/// Whether anything gives the pseudo-element a value of its own (gmark_cssom_document_pseudo_element_declared()): what compute_from_in() makes its style of, beside the style it inherits from. The
/// element's `style` attribute and the hints are the element's alone; a recorded position option applies only to a box a declaration positions; and the animations of `@keyframes` need an
/// `animation-name`. What is left is the rules, the effects of script animations and the running transitions.
static GMARK_CSS_Status pseudo_declared(css_core * core, css_cmps * cs, const GMARK_CSS_Rule_Index * index, const void * element, const GMARK_CSS_Computed_Style * of_element,
    const GMARK_CSS_Selector_List * list, bool content, bool * out) {
  *out = true;
  if (css_fragment_requested(list)) {
    return GMARK_CSS_OK;   /* a fragment box is styled as its element is */
  }
  core->counters.computed_pseudo_probes++;
  const GMARK_CSS_Flow flow = gmark_css_computed_flow(of_element);
  GMARK_CSS_Rules_Collect_Options ro;
  memset(&ro, 0, sizeof ro);
  ro.call = &cs->call;
  ro.flow = &flow;
  GMARK_CSS_Rule_Index_Result rr;
  bool found = false;
  const css_cq_resolver * const was = css_computed_cq_begin(core);
  /* What can give `content` a value: itself, `all`, and an animation, which `content` takes a `@keyframes` value from. */
  GMARK_CSS_Property_Id only[4];
  size_t n_only = 0;
  if (content) {
    static const char * const NAMES[] = {"content", "all", "animation-name", "animation"};
    for (size_t i = 0; i < sizeof NAMES / sizeof *NAMES; i++) {
      only[n_only++] = gmark_css_registry_find_property(core->registry, NAMES[i], strlen(NAMES[i]));
    }
  }
  GMARK_CSS_Status st = css_rules_declare(index, cs->match, element, list, &ro, only, n_only, &found, &rr);
  css_cq_resolver_set(was);
  if (st != GMARK_CSS_OK) {
    css_computed_note_failure(core, st, rr.name, css_name_length(rr.name, sizeof rr.name), 0);
    return st;
  }
  if (!found && core->script.effects) {
    const GMARK_CSS_Script_Effect * effects = NULL;
    size_t count = 0;
    st = script_effects(core, element, list, &effects, &count);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    found = effects && count;
  }
  if (!found && core->has_layout && core->layout.transitions) {
    const GMARK_CSS_Transition_Set * set = NULL;
    double time_ms = 0;
    st = core->layout.transitions(core->layout.user, element, list, &set, &time_ms);
    if (st != GMARK_CSS_OK) {
      css_computed_note_failure(core, st, "transitions", 11, 0);
      return st;
    }
    found = set != NULL;
  }
  *out = found;
  return GMARK_CSS_OK;
}

/// Asks read_cached_style() whether anything declares for the pseudo-element (pseudo_declared()).
typedef struct {
  uint8_t bit;         ///< The bit of css_rec::pseudo_asked the answer is kept in, 0 where it is not kept.
  bool declared;       ///< Receives the answer.
  bool content;        ///< Only what can give `content` a value counts (and then `bit` is 0).
} css_declared_ask;

/// Asks read_cached_style() for less than a style: the version alone, where the one the element or pseudo-element has stands, or a css_declared_ask.
typedef struct {
  css_declared_ask * declared;   ///< The question is this one, and no style is made; NULL for the version.
  const char * key;    ///< The pseudo-element as css_ver::key names it.
  size_t key_length;
  uint64_t epoch;      ///< Receives css_cmps::epoch as the read began.
  uint64_t version;    ///< Receives the version, and the read makes no style; 0 when the style has to be made and compared.
} css_ver_ask;

/// The style a read of getComputedStyle() shows for an element (or its pseudo-element `list`), from the cache or made down the chain from the nearest cached ancestor: one count for the caller, NULL (with
/// GMARK_CSS_OK) for an element that is not rendered. With `given`, the style made with those parents instead (style_with_parents()). `ask` (may be NULL) is a read of the version, or the
/// question whether anything declares for `list`, which makes no style of it (`*out` is NULL). The caller has begun
/// the read (`core->computing`).
static GMARK_CSS_Status read_cached_style(css_core * core, css_cmps * cs, const void * element, const GMARK_CSS_Selector_List * list, const css_given_parents * given, css_ver_ask * ask,
    GMARK_CSS_Computed_Style ** out) {
  *out = NULL;
  {
    css_comp probe;
    memset(&probe, 0, sizeof probe);
    probe.element = element;
    probe.pseudo = (GMARK_CSS_Selector_List *)(uintptr_t)list;
    bool rendered = true;
    core->in_callback++;
    const GMARK_CSS_Status st = is_rendered(core, &probe, NULL, &rendered);
    core->in_callback--;
    if (st != GMARK_CSS_OK) {
      return st;
    }
    if (!rendered) {
      return GMARK_CSS_OK;   /* no style */
    }
  }
  bool hook = false;
  const uint64_t tree = css_core_tree_version(core, &hook);
  bool cacheable = hook || core->tree_epoch > 0 || core->config.computed_trust_tree_changed;
  const uint64_t time = timeline_version(core, &cacheable);
  const GMARK_CSS_Rule_Index * index = NULL;
  GMARK_CSS_Status st = css_index_current(core, &index);
  if (st == GMARK_CSS_OK) {
    st = ensure_context(core, cs);
  }
  if (st != GMARK_CSS_OK) {
    return st;
  }
  core->in_callback++;
  sync_pair(core, cs, cacheable, tree, time);
  if (ask) {
    ask->epoch = cs->epoch;
  }
  if (ask && ask->declared) {
    const css_rec * r = rec_find(cs, element);
    if (r && r->epoch == cs->epoch && (r->pseudo_asked & ask->declared->bit)) {
      ask->declared->declared = (r->pseudo_declared & ask->declared->bit) != 0;
      core->in_callback--;
      return GMARK_CSS_OK;
    }
  }
  else if (ask) {
    css_rec * r = rec_find(cs, element);
    const css_ver * v = r ? *ver_link(r, ask->key, ask->key_length) : NULL;
    if (v && v->epoch == cs->epoch) {
      ask->version = v->version;
      core->in_callback--;
      return GMARK_CSS_OK;
    }
  }
  st = ensure_match(core, cs);
  GMARK_CSS_Computed_Style * of_element = NULL;
  GMARK_CSS_Computed_Style * style = NULL;
  if (st == GMARK_CSS_OK) {
    st = style_of(core, cs, index, element, &of_element);
  }
  if (st == GMARK_CSS_OK && (list || given)) {
    css_chain held;
    memset(&held, 0, sizeof held);
    st = hold_ancestors(core, cs, index, element, &held);
    if (st == GMARK_CSS_OK && ask && ask->declared) {
      css_declared_ask * const d = ask->declared;
      st = pseudo_declared(core, cs, index, element, of_element, list, d->content, &d->declared);
      /* a callback of the walk may have moved the state, and the answer is of before; an element whose record the cache has dropped is asked about again */
      css_rec * r = st == GMARK_CSS_OK && d->bit && ask->epoch == cs->epoch ? rec_find(cs, element) : NULL;
      if (r) {
        rec_current(cs, r);
        r->pseudo_asked |= d->bit;
        r->pseudo_declared |= d->declared ? d->bit : 0;
      }
    }
    else if (st == GMARK_CSS_OK) {
      st = given ? style_with_parents(core, cs, index, element, of_element, list, given, &style) : pseudo_style_of(core, cs, index, element, of_element, list, &style);
    }
    chain_release(core, cs, &held);
    gmark_css_computed_free(of_element);
  }
  else {
    style = of_element;
  }
  core->in_callback--;
  if (st != GMARK_CSS_OK) {
    gmark_css_computed_free(style);
    return st;
  }
  *out = style;
  return GMARK_CSS_OK;
}

/// The arguments of both entry points, checked and the pseudo-element parsed. `*list` is the caller's to free; `*none` says the answer is "no style" whatever the element is.
static GMARK_CSS_Status computed_args(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, bool chains, const void * out, css_core ** core,
    css_cmps ** cs, GMARK_CSS_Selector_List ** list, bool * none) {
  if (!document || !element || !out || (!pseudo && pseudo_length)) {
    return GMARK_CSS_E_INVALID;
  }
  *core = css_document_core(document);
  if (!(*core)->config.element_interface) {
    return GMARK_CSS_E_UNSUPPORTED;
  }
  *cs = css_cmps_get(*core);
  if (!*cs) {
    return GMARK_CSS_E_OOM;
  }
  return parse_pseudo(*core, pseudo, pseudo_length, chains, list, none);
}

GMARK_CSS_Status gmark_cssom_document_computed_style(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, GMARK_CSS_Computed_Style ** out) {
  css_core * core = NULL;
  css_cmps * cs = NULL;
  GMARK_CSS_Selector_List * list = NULL;
  bool none = false;
  GMARK_CSS_Status st = computed_args(document, element, pseudo, pseudo_length, true, out, &core, &cs, &list, &none);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_CSS_Computed_Style * style = NULL;
  if (!none) {
    core->computing++;
    st = read_cached_style(core, cs, element, list, NULL, NULL, &style);
    read_end(core);
  }
  gmark_css_selector_list_free(list);
  if (st == GMARK_CSS_OK) {
    *out = style;
  }
  return st;
}

GMARK_CSS_Status gmark_cssom_document_root_style_at_viewport(GMARK_CSSOM_Document * document, const void * root, const GMARK_CSS_Size * viewport, GMARK_CSS_Computed_Style ** out,
    const GMARK_CSS_Compute_Context ** context) {
  css_core * core = NULL;
  css_cmps * cs = NULL;
  GMARK_CSS_Selector_List * list = NULL;
  bool none = false;
  if (!viewport || !context || !is_viewport(viewport)) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Status st = computed_args(document, root, NULL, 0, false, out, &core, &cs, &list, &none);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  const void * above = NULL;
  st = parent_of(core, root, &above);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (above) {
    return GMARK_CSS_E_INVALID;
  }
  core->computing++;
  /* the read brings the index, the matcher and the registrations up to the tree as it is, and says whether the element has a style at all */
  GMARK_CSS_Computed_Style * style = NULL;
  st = read_cached_style(core, cs, root, NULL, NULL, NULL, &style);
  if (core->config.compute_context) {
    /* a caller's context is computed in as it is: it cannot be asked for another viewport */
    if (st == GMARK_CSS_OK && !viewports_are(&core->config.compute_context->env, viewport)) {
      st = GMARK_CSS_E_UNSUPPORTED;
    }
    *context = core->config.compute_context;
  }
  else if (st == GMARK_CSS_OK && style) {
    /* not the document's own context even where the size is the same: that one goes with gmark_cssom_document_set_viewport() */
    gmark_css_computed_free(style);
    style = NULL;
    if (cs->other && !viewports_are(&cs->other->env, viewport)) {
      session_drop_other(cs);
    }
    const GMARK_CSS_Rule_Index * index = NULL;
    st = css_index_current(core, &index);
    if (st == GMARK_CSS_OK && !cs->other) {
      st = document_context(core, viewport, &cs->other);
    }
    if (st == GMARK_CSS_OK) {
      const GMARK_CSS_Compute_Context * const own = cs->ctx;
      cs->ctx = cs->other;
      cs->elsewhere = true;
      core->in_callback++;
      st = compute_from(core, cs, index, root, NULL, NULL, false, NULL, NULL, &NO_POSITION_OPTION, &style);
      core->in_callback--;
      cs->elsewhere = false;
      cs->ctx = own;
    }
    *context = cs->other;
  }
  else {
    *context = NULL;
  }
  read_end(core);
  if (st != GMARK_CSS_OK) {
    gmark_css_computed_free(style);
    *context = NULL;
    return st;
  }
  *out = style;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_document_computed_style_with_parents(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length,
    const GMARK_CSS_Computed_Style * parent, const GMARK_CSS_Computed_Style * first_line_parent, GMARK_CSS_Computed_Style ** out) {
  return gmark_cssom_document_computed_style_in_fragments(document, element, pseudo, pseudo_length, NULL, 0, parent, first_line_parent, out);
}

GMARK_CSS_Status gmark_cssom_document_computed_style_in_fragments(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length,
    const GMARK_CSS_Fragment_Place * places, size_t place_count, const GMARK_CSS_Computed_Style * parent, const GMARK_CSS_Computed_Style * first_line_parent, GMARK_CSS_Computed_Style ** out) {
  if (!places && place_count) {
    return GMARK_CSS_E_INVALID;
  }
  if (!parent && !first_line_parent && !place_count) {
    return gmark_cssom_document_computed_style(document, element, pseudo, pseudo_length, out);
  }
  css_core * core = NULL;
  css_cmps * cs = NULL;
  GMARK_CSS_Selector_List * list = NULL;
  bool none = false;
  GMARK_CSS_Status st = computed_args(document, element, pseudo, pseudo_length, true, out, &core, &cs, &list, &none);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (is_highlight_pseudo(list)) {
    st = GMARK_CSS_E_INVALID;   /* a highlight inherits down a chain of its own */
  }
  GMARK_CSS_Computed_Style * style = NULL;
  if (st == GMARK_CSS_OK && !none) {
    const css_given_parents given = {parent, first_line_parent, NULL, false, NULL, places, place_count, 0};
    core->computing++;
    st = read_cached_style(core, cs, element, list, &given, NULL, &style);
    read_end(core);
  }
  gmark_css_selector_list_free(list);
  if (st == GMARK_CSS_OK) {
    *out = style;
  }
  return st;
}

GMARK_CSS_Status gmark_cssom_document_computed_style_in_state(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, uint64_t state,
    GMARK_CSS_Computed_Style ** out) {
  if (!pseudo || !pseudo_length) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = NULL;
  css_cmps * cs = NULL;
  GMARK_CSS_Selector_List * list = NULL;
  bool none = false;
  GMARK_CSS_Status st = computed_args(document, element, pseudo, pseudo_length, true, out, &core, &cs, &list, &none);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (is_highlight_pseudo(list)) {
    st = GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Computed_Style * style = NULL;
  if (st == GMARK_CSS_OK && !none) {
    const css_given_parents given = {NULL, NULL, NULL, false, NULL, NULL, 0, state};
    core->computing++;
    st = read_cached_style(core, cs, element, list, &given, NULL, &style);
    read_end(core);
  }
  gmark_css_selector_list_free(list);
  if (st == GMARK_CSS_OK) {
    *out = style;
  }
  return st;
}

GMARK_CSS_Status gmark_cssom_document_block_style(GMARK_CSSOM_Document * document, const void * element, const GMARK_CSS_Declaration_Block * block, const GMARK_CSS_Computed_Style * parent,
    GMARK_CSS_Computed_Style ** out) {
  if (!block) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = NULL;
  css_cmps * cs = NULL;
  GMARK_CSS_Selector_List * list = NULL;
  bool none = false;
  GMARK_CSS_Status st = computed_args(document, element, NULL, 0, false, out, &core, &cs, &list, &none);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  const css_given_parents given = {parent, NULL, NULL, false, block, NULL, 0, 0};
  GMARK_CSS_Computed_Style * style = NULL;
  core->computing++;
  st = read_cached_style(core, cs, element, NULL, &given, NULL, &style);
  read_end(core);
  if (st == GMARK_CSS_OK) {
    *out = style;
  }
  return st;
}

/// The style of the element or pseudo-element (`list`) with the position option `option`, made from the cached styles above it and not kept.
static GMARK_CSS_Status style_with_option(css_core * core, css_cmps * cs, const void * element, const GMARK_CSS_Selector_List * list, const GMARK_CSS_Position_Option * option, bool undeclared,
    GMARK_CSS_Computed_Style ** out) {
  const css_given_parents given = {NULL, NULL, option, undeclared, NULL, NULL, 0, 0};
  core->computing++;
  const GMARK_CSS_Status st = read_cached_style(core, cs, element, list, &given, NULL, out);
  read_end(core);
  return st;
}

GMARK_CSS_Status gmark_cssom_document_position_option_style(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, size_t index,
    const GMARK_CSS_Flow * containing_flow, GMARK_CSS_Computed_Style ** out) {
  css_core * core = NULL;
  css_cmps * cs = NULL;
  GMARK_CSS_Selector_List * list = NULL;
  bool none = false;
  GMARK_CSS_Status st = computed_args(document, element, pseudo, pseudo_length, true, out, &core, &cs, &list, &none);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (is_highlight_pseudo(list)) {
    st = GMARK_CSS_E_INVALID;
  }
  /* the base style: its `position-try-fallbacks` says what the option is, and the tree its names are of */
  GMARK_CSS_Computed_Style * base = NULL;
  GMARK_CSS_Computed_Style * style = NULL;
  if (st == GMARK_CSS_OK && !none) {
    st = style_with_option(core, cs, element, list, &NO_POSITION_OPTION, false, &base);
  }
  if (st == GMARK_CSS_OK && base && index == GMARK_CSS_POSITION_OPTION_NONE) {
    style = base;
    base = NULL;
  }
  else if (st == GMARK_CSS_OK && base) {
    css_resolved_option r;
    st = option_resolve(core, cs, base, index, containing_flow, &r);
    if (st == GMARK_CSS_OK && !r.none) {
      st = style_with_option(core, cs, element, list, &r.option, false, &style);
    }
    option_release(core, &r);
  }
  gmark_css_computed_free(base);
  gmark_css_selector_list_free(list);
  if (st == GMARK_CSS_OK) {
    *out = style;
  }
  return st;
}

GMARK_CSS_Status gmark_cssom_document_set_position_option(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, size_t index,
    const GMARK_CSS_Flow * containing_flow) {
  css_core * core = NULL;
  css_cmps * cs = NULL;
  GMARK_CSS_Selector_List * list = NULL;
  bool none = false;
  GMARK_CSS_Status st = computed_args(document, element, pseudo, pseudo_length, true, element, &core, &cs, &list, &none);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (is_highlight_pseudo(list) || core->computing > 0) {
    st = GMARK_CSS_E_INVALID;   /* a callback of a read: the read's styles are made of what was recorded when it began */
  }
  char * key = NULL;
  size_t key_length = 0;
  if (st == GMARK_CSS_OK && !none && list) {
    st = effect_key(list, &core->alloc, &key, &key_length);
  }
  css_choice * made = NULL;
  /* a callback of the reads below may release the element: nothing is then recorded for its address */
  const uint64_t releases = st == GMARK_CSS_OK ? cs->releases : 0;
  if (st == GMARK_CSS_OK && !none && index != GMARK_CSS_POSITION_OPTION_NONE) {
    GMARK_CSS_Computed_Style * base = NULL;
    st = style_with_option(core, cs, element, list, &NO_POSITION_OPTION, true, &base);
    if (st == GMARK_CSS_OK && base && makes_box(cs, base)) {
      made = gmark_allocator_calloc(&core->alloc, 1, sizeof *made);
      st = made ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
      css_resolved_option r;
      memset(&r, 0, sizeof r);
      if (st == GMARK_CSS_OK) {
        st = option_resolve(core, cs, base, index, containing_flow, &r);
      }
      css_said entry = {NULL, 0, 0, false}, said = {NULL, 0, 0, false};
      if (st == GMARK_CSS_OK) {
        said_entry(core, &entry, &r.entry);
        st = entry.oom ? GMARK_CSS_E_OOM : said_base(core, cs, base, &said);
      }
      if (made) {
        made->index = index;
        made->containing = r.option.containing_flow;
        made->entry = entry.data;
        made->entry_length = entry.n;
        made->base = said.data;
        made->base_length = said.n;
      }
      option_release(core, &r);
    }
    gmark_css_computed_free(base);
  }
  if (st == GMARK_CSS_OK && !none && cs->releases == releases) {
    /* an element with no box (`made` NULL) has no option */
    css_rec * r = made ? rec_get(core, cs, element) : rec_find(cs, element);
    if (made && !r) {
      st = GMARK_CSS_E_OOM;
    }
    else if (r) {
      css_choice ** at = choice_link(r, key, key_length);
      css_choice * old = *at;
      const bool moved = !old != !made || (old && (old->index != made->index || old->entry_length != made->entry_length || memcmp(old->entry, made->entry, made->entry_length) != 0 ||
          old->containing.writing_mode != made->containing.writing_mode || old->containing.direction != made->containing.direction ||
          old->containing.text_orientation != made->containing.text_orientation));
      if (made) {
        made->key = key;
        made->key_length = key_length;
        made->next = old ? old->next : NULL;
        key = NULL;
        *at = made;
        made = NULL;
      }
      else if (old) {
        *at = old->next;
      }
      choice_free(core, old);
      rec_maybe_free(core, cs, r);
      if (moved) {
        gmark_cssom_document_containers_changed(document);   /* a fact of the layout that kept styles were made from */
      }
    }
  }
  choice_free(core, made);
  gmark_allocator_free(&core->alloc, key);
  gmark_css_selector_list_free(list);
  return st;
}

GMARK_CSS_Status gmark_cssom_document_position_option(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, size_t * index, bool * changed) {
  css_core * core = NULL;
  css_cmps * cs = NULL;
  GMARK_CSS_Selector_List * list = NULL;
  bool none = false;
  GMARK_CSS_Status st = computed_args(document, element, pseudo, pseudo_length, true, index, &core, &cs, &list, &none);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  const css_choice * chosen = NULL;
  if (!none) {
    st = choice_find(core, cs, element, list, &chosen);
  }
  size_t recorded = chosen ? chosen->index : GMARK_CSS_POSITION_OPTION_NONE;
  bool moved = false;
  if (st == GMARK_CSS_OK && chosen && changed) {
    GMARK_CSS_Computed_Style * base = NULL;
    st = style_with_option(core, cs, element, list, &NO_POSITION_OPTION, true, &base);
    moved = !base || !makes_box(cs, base);   /* it "no longer generates a box" */
    if (st == GMARK_CSS_OK && !moved) {
      /* the callbacks of the read may have released the element, and its record with it */
      const css_choice * now = NULL;
      st = choice_find(core, cs, element, list, &now);
      css_said said = {NULL, 0, 0, false};
      if (st == GMARK_CSS_OK && now) {
        st = said_base(core, cs, base, &said);
        moved = st == GMARK_CSS_OK && (said.n != now->base_length || memcmp(said.data, now->base, said.n) != 0);
      }
      gmark_allocator_free(&core->alloc, said.data);
    }
    gmark_css_computed_free(base);
  }
  gmark_css_selector_list_free(list);
  if (st == GMARK_CSS_OK) {
    *index = recorded;
    if (changed) {
      *changed = moved;
    }
  }
  return st;
}

/// The declaration block of the default summary of `details` (css_html_ua_table.c), made with the document's allocator.
static GMARK_CSS_Status default_summary_block(css_core * core, bool open, GMARK_CSS_Declaration_Block ** out) {
  const css_html_ua_summary * text = &gmark_css_tbl_html_default_summary[open ? 1 : 0];
  GMARK_CSS_Declaration_Options o = gmark_css_declaration_options_default();
  o.allocator = &core->alloc;
  GMARK_CSS_Declaration_Block * block = NULL;
  GMARK_CSS_Status st = gmark_css_block_new(core->registry, &o, &block);
  for (size_t at = 0; st == GMARK_CSS_OK && at < text->length;) {
    size_t end = at;
    while (end < text->length && text->text[end] != ';') {
      end++;
    }
    size_t colon = at;
    while (colon < end && text->text[colon] != ':') {
      colon++;
    }
    size_t name = at, value = colon + 1;
    while (name < colon && text->text[name] == ' ') {
      name++;
    }
    while (value < end && text->text[value] == ' ') {
      value++;
    }
    if (colon == end) {
      st = GMARK_CSS_E_INTERNAL;
    }
    else {
      GMARK_CSS_Property_Outcome outcome = GMARK_CSS_PROP_RESULT_UNKNOWN;
      st = gmark_css_block_add_text(block, text->text + name, colon - name, text->text + value, end - value, false, NULL, &outcome, NULL);
      if (st == GMARK_CSS_OK && outcome != GMARK_CSS_PROP_RESULT_VALID) {
        st = GMARK_CSS_E_UNSUPPORTED;   /* a registry that does not take the Standard's declarations */
      }
    }
    at = end + 1;
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_block_free(block);
    return st;
  }
  *out = block;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_document_html_default_summary_style(GMARK_CSSOM_Document * document, const void * details, const char * pseudo, size_t pseudo_length,
    GMARK_CSS_Computed_Style ** out) {
  return gmark_cssom_document_html_default_summary_style_with_parents(document, details, pseudo, pseudo_length, NULL, NULL, out);
}

GMARK_CSS_Status gmark_cssom_document_html_default_summary_style_with_parents(GMARK_CSSOM_Document * document, const void * details, const char * pseudo, size_t pseudo_length,
    const GMARK_CSS_Computed_Style * parent, const GMARK_CSS_Computed_Style * first_line_parent, GMARK_CSS_Computed_Style ** out) {
  css_core * core = NULL;
  css_cmps * cs = NULL;
  GMARK_CSS_Selector_List * list = NULL;
  bool none = false;
  GMARK_CSS_Status st = computed_args(document, details, pseudo, pseudo_length, false, out, &core, &cs, &list, &none);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  /* the one pseudo-element the default summary has is its marker */
  bool marker = false;
  if (list) {
    const GMARK_CSS_Simple * s = &list->complex[0].compounds[0].simples[0];
    marker = s->name.length == 6 && memcmp(s->name.data, "marker", 6) == 0;
    none = !marker;
  }
  gmark_css_selector_list_free(list);
  const GMARK_CSS_Element_Interface * iface = core->config.element_interface;
  bool is_details = false, open = false;
  if (!gmark_css_element_has(iface, GMARK_CSS_ELEMENT_CB_LOCAL_NAME) || !gmark_css_element_has(iface, GMARK_CSS_ELEMENT_CB_NAMESPACE_URI) ||
      !gmark_css_element_has(iface, GMARK_CSS_ELEMENT_CB_ATTRIBUTE)) {
    return GMARK_CSS_E_UNSUPPORTED;
  }
  core->computing++;
  core->in_callback++;
  st = is_html_element(core, details, "details", &is_details);
  if (st == GMARK_CSS_OK && !is_details) {
    st = GMARK_CSS_E_INVALID;
  }
  if (st == GMARK_CSS_OK) {
    const GMARK_CSS_String name = {"open", 4};
    GMARK_CSS_String value = {NULL, 0};
    st = gmark_css_element_get_attribute(iface, (GMARK_CSS_Element_Handle)details, NULL, &name, &value, &open, NULL);
  }
  core->in_callback--;
  if (st == GMARK_CSS_OK && ((parent && parent->cc != cs->ctx) || (first_line_parent && first_line_parent->cc != cs->ctx))) {
    st = GMARK_CSS_E_INVALID;   /* a style of another compute context */
  }
  GMARK_CSS_Computed_Style * host = NULL;
  GMARK_CSS_Computed_Style * summary = NULL;
  GMARK_CSS_Computed_Style * style = NULL;
  if (st == GMARK_CSS_OK && !none) {
    st = read_cached_style(core, cs, details, NULL, NULL, NULL, &host);
  }
  if (st == GMARK_CSS_OK && host) {
    /* `parent` stands for what the box inherits from in the caller's layout: the `details` for the summary, the summary for its marker; on a first formatted line, the inherited
       properties are `first_line_parent`'s (css_computed_first_line_parent(), as gmark_cssom_document_computed_style_with_parents() has it) */
    GMARK_CSS_Computed_Style * from = NULL;
    GMARK_CSS_Declaration_Block * block = NULL;
    st = default_summary_block(core, open, &block);
    GMARK_CSS_Compute_Result res;
    memset(&res, 0, sizeof res);
    const GMARK_CSS_Computed_Style * above = !marker && parent ? parent : host;
    if (st == GMARK_CSS_OK && !marker && first_line_parent) {
      st = css_computed_first_line_parent(above, first_line_parent, &from);
      above = from;
    }
    if (st == GMARK_CSS_OK) {
      core->in_callback++;
      core->counters.computed_computes++;
      st = gmark_css_compute_style(cs->ctx, block, above, NULL, host->quirks, &summary, &res);
      if (st == GMARK_CSS_OK && marker) {
        const GMARK_CSS_Computed_Style * of_marker = parent ? parent : summary;
        if (first_line_parent) {
          st = css_computed_first_line_parent(of_marker, first_line_parent, &from);
          of_marker = from;
        }
        if (st == GMARK_CSS_OK) {
          st = gmark_css_compute_style(cs->ctx, NULL, of_marker, NULL, host->quirks, &style, &res);
        }
      }
      core->in_callback--;
      if (st != GMARK_CSS_OK) {
        css_computed_note_failure(core, st, res.name, css_name_length(res.name, sizeof res.name), res.property);
      }
    }
    gmark_css_computed_free(from);
    gmark_css_block_free(block);
  }
  gmark_css_computed_free(host);
  if (st == GMARK_CSS_OK && !marker) {
    style = summary;
    summary = NULL;
  }
  gmark_css_computed_free(summary);
  read_end(core);
  if (st == GMARK_CSS_OK) {
    share_style(core, cs, style);
    *out = style;
  }
  else {
    gmark_css_computed_free(style);
  }
  return st;
}

GMARK_CSS_Status gmark_cssom_document_computed_style_document_version(GMARK_CSSOM_Document * document, uint64_t * out) {
  if (!document || !out) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  if (!core->config.element_interface) {
    return GMARK_CSS_E_UNSUPPORTED;
  }
  css_cmps * cs = css_cmps_get(core);
  if (!cs) {
    return GMARK_CSS_E_OOM;
  }
  core->computing++;
  bool hook = false;
  const uint64_t tree = css_core_tree_version(core, &hook);
  bool cacheable = hook || core->tree_epoch > 0 || core->config.computed_trust_tree_changed;
  const uint64_t time = timeline_version(core, &cacheable);
  /* the index first: building it can replace the context the document made, and that moves the pair */
  const GMARK_CSS_Rule_Index * index = NULL;
  GMARK_CSS_Status st = css_index_current(core, &index);
  if (st == GMARK_CSS_OK) {
    st = ensure_context(core, cs);
  }
  if (st == GMARK_CSS_OK) {
    /* the test sync_pair() makes, kept apart from it: a read of the after-change style drops the cache without the tree or the document having moved, and that is not a change of anything a style is made from */
    const bool same = cs->dv_valid && cacheable && cs->dv_gen == core->generation && cs->dv_tree == tree && cs->dv_epoch == core->tree_epoch && cs->dv_cepoch == cs->cepoch && cs->dv_time == time && cs->dv_box == core->container_epoch;
    if (!same) {
      cs->dv_version = ++cs->vseq;
      cs->dv_gen = core->generation;
      cs->dv_tree = tree;
      cs->dv_epoch = core->tree_epoch;
      cs->dv_cepoch = cs->cepoch;
      cs->dv_time = time;
      cs->dv_box = core->container_epoch;
      cs->dv_valid = cacheable;
    }
    *out = cs->dv_version;
  }
  read_end(core);
  return st;
}

/// The bit of css_rec::pseudo_asked of the pseudo-elements a layout asks every element about, or 0.
static uint8_t declared_bit(const GMARK_CSS_Selector_List * list) {
  static const struct {
    const char * name;
    uint8_t length;
  } KEPT[] = {{"before", 6}, {"after", 5}, {"first-line", 10}, {"first-letter", 12}};
  const GMARK_CSS_Compound * c = &list->complex[0].compounds[0];
  for (size_t i = 0; c->simple_count == 1 && i < sizeof KEPT / sizeof *KEPT; i++) {
    if (c->simples[0].name.length == KEPT[i].length && memcmp(c->simples[0].name.data, KEPT[i].name, KEPT[i].length) == 0) {
      return (uint8_t)(1u << i);
    }
  }
  return 0;
}

static GMARK_CSS_Status ask_declared(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, bool content, bool * out) {
  css_core * core = NULL;
  css_cmps * cs = NULL;
  GMARK_CSS_Selector_List * list = NULL;
  bool none = false;
  if (!pseudo || !pseudo_length || pseudo[0] != ':') {
    return GMARK_CSS_E_INVALID;   /* the element: what declares for it is not asked here */
  }
  GMARK_CSS_Status st = computed_args(document, element, pseudo, pseudo_length, true, out, &core, &cs, &list, &none);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  css_declared_ask declared = {list && !content ? declared_bit(list) : 0, false, content};
  if (list && !none) {
    css_ver_ask ask = {&declared, NULL, 0, 0, 0};
    GMARK_CSS_Computed_Style * style = NULL;
    core->computing++;
    st = read_cached_style(core, cs, element, list, NULL, &ask, &style);
    read_end(core);
  }
  gmark_css_selector_list_free(list);
  if (st == GMARK_CSS_OK) {
    *out = declared.declared;
  }
  return st;
}

GMARK_CSS_Status gmark_cssom_document_pseudo_element_declared(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, bool * out) {
  return ask_declared(document, element, pseudo, pseudo_length, false, out);
}

GMARK_CSS_Status gmark_cssom_document_pseudo_element_content_declared(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, bool * out) {
  return ask_declared(document, element, pseudo, pseudo_length, true, out);
}

GMARK_CSS_Status gmark_cssom_document_computed_style_version(GMARK_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, uint64_t * out) {
  css_core * core = NULL;
  css_cmps * cs = NULL;
  GMARK_CSS_Selector_List * list = NULL;
  bool none = false;
  GMARK_CSS_Status st = computed_args(document, element, pseudo, pseudo_length, true, out, &core, &cs, &list, &none);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  uint64_t result = 0;
  char * key = NULL;
  size_t key_length = 0;
  GMARK_CSS_Computed_Style * style = NULL;
  core->computing++;
  if (list) {
    st = effect_key(list, &core->alloc, &key, &key_length);
  }
  css_ver_ask ask = {NULL, key, key_length, 0, 0};
  if (st == GMARK_CSS_OK && !none) {
    st = read_cached_style(core, cs, element, list, NULL, &ask, &style);
  }
  unsigned char hash[GMARK_CSS_COMPUTED_HASH_LENGTH];
  if (st == GMARK_CSS_OK && style) {
    size_t customs = 0, values = 0;
    core->counters.computed_version_hashes++;
    st = css_style_version_hash(style, hash, &customs, &values);
    core->counters.computed_version_digests += customs;
    core->counters.computed_version_values += values;
    if (st == GMARK_CSS_OK && gmark_css_computed_painted(style) != style) {
      /* what is drawn changes with what was visited, which the style that is read does not */
      unsigned char drawn[GMARK_CSS_COMPUTED_HASH_LENGTH];
      st = css_style_version_hash(gmark_css_computed_painted(style), drawn, &customs, &values);
      for (size_t i = 0; st == GMARK_CSS_OK && i < sizeof hash; i++) {
        hash[i] = (unsigned char)(hash[i] ^ drawn[(i + 1) % sizeof drawn]);
      }
    }
  }
  if (st == GMARK_CSS_OK && ask.version) {
    result = ask.version;
  }
  else if (st == GMARK_CSS_OK) {
    css_rec * r = style ? rec_get(core, cs, element) : rec_find(cs, element);
    css_ver ** pv = r ? ver_link(r, key, key_length) : NULL;
    if (style && !r) {
      st = GMARK_CSS_E_OOM;
    }
    else if (!style) {
      /* no style: no version (0), and nothing is kept; the style that comes back is a new one */
      if (pv && *pv) {
        css_ver * gone = *pv;
        *pv = gone->next;
        ver_free(core, gone);
        rec_maybe_free(core, cs, r);
      }
    }
    else if (*pv) {
      if (memcmp((*pv)->hash, hash, sizeof hash) != 0) {
        memcpy((*pv)->hash, hash, sizeof hash);
        (*pv)->version = ++cs->vseq;
      }
      (*pv)->epoch = ask.epoch;   /* not css_cmps::epoch as it is now: a callback of the read may have moved it, and the style is of before */
      result = (*pv)->version;
    }
    else {
      css_ver * v = gmark_allocator_calloc(&core->alloc, 1, sizeof *v);
      if (!v) {
        st = GMARK_CSS_E_OOM;
        rec_maybe_free(core, cs, r);
      }
      else {
        v->key = key_length ? key : NULL;
        key = key_length ? NULL : key;
        v->key_length = key_length;
        memcpy(v->hash, hash, sizeof hash);
        v->version = ++cs->vseq;
        v->epoch = ask.epoch;
        v->next = NULL;
        *pv = v;
        result = v->version;
      }
    }
  }
  if (st == GMARK_CSS_OK) {
    *out = result;
  }
  gmark_allocator_free(&core->alloc, key);
  gmark_css_computed_free(style);
  read_end(core);
  gmark_css_selector_list_free(list);
  return st;
}

/// Which style of an element or pseudo-element an event of the tracker asks for (tracker_style()).
typedef enum {
  TRACKER_NOW,      ///< The after-change style.
  TRACKER_STARTING, ///< With `@starting-style`.
  TRACKER_DECLARED, ///< Without the animations.
} tracker_style_kind;

static GMARK_CSS_Status tracker_style(GMARK_CSSOM_Transition_Tracker * t, const void * element, const char * pseudo, size_t pseudo_length, tracker_style_kind kind,
    GMARK_CSS_Computed_Style ** out);
struct flush_pass;
static size_t pass_node_find(const struct flush_pass * p, const void * element);

/* ---- the transition tracker ----------------------------------------------------------------------------------------------------------------------- */

typedef struct {
  const void * element;
  char * key;                        ///< The pseudo-element's canonical name, "" for the element.
  size_t key_length;
  GMARK_CSS_Transition_Set * set;
  GMARK_Anim_Css_Set * anims;        ///< The CSS animations of the element or pseudo-element (animation/css_animations.h).
  GMARK_CSS_Computed_Style * before; ///< The after-change style of the previous style change event, or NULL before the first.
  char * display;                    ///< `TransitionEvent.pseudoElement`: the pseudo-element's name with its two colons as first flushed, "" for the element.
  size_t display_length;
  uint64_t element_seq;              ///< The order the tracker first saw the entry's element in (the entries of one element share it).
  size_t next;                       ///< The element's next entry, its index + 1; 0 for the last.
} tracker_entry;

/// What one flush knows of an element it has brought up to date.
typedef struct {
  const void * element;
  size_t parent;                     ///< The node above, its index + 1; 0 at the root.
  size_t depth;                      ///< 0 at the root.
  GMARK_CSS_Computed_Style * style;  ///< The after-change style, or NULL: not rendered.
  GMARK_CSS_Computed_Style * content;///< Its `::details-content`, where something under it asked for that.
  GMARK_CSS_Flow flow;               ///< Of the style (the originating element's, for a pseudo-element's key).
  bool hidden;                       ///< Not rendered, and nothing below it is.
  bool stale;                        ///< The element's event changed what styles are made from: the style is made again before something is made from it.
  signed char slot_hidden;           ///< Whether its `::details-content` is not rendered; -1 before it is asked.
} flush_node;

/// The state of one flush: the elements it has brought up to date, and the chain it is in.
typedef struct flush_pass {
  flush_node * nodes;
  size_t n, cap;
  size_t * slots;                    ///< By element: the node's index + 1.
  size_t nslots;
  /* the chain the pass is in, the deepest element first, at the end of arrays of `size` (so that a chain above any of its elements is a tail of them): `depth` of them are used */
  const void ** element;
  GMARK_CSS_Computed_Style ** style; ///< Borrowed from the nodes.
  GMARK_CSS_Computed_Style ** content;
  size_t * node;
  size_t size, depth;
} flush_pass;

struct GMARK_CSSOM_Transition_Tracker {
  GMARK_CSSOM_Document * document;
  GMARK_Allocator alloc;
  tracker_entry * entries;
  size_t count, cap;
  tracker_entry * retired;           ///< Entries of elements that were forgotten with transitions cancelled, kept until their transitioncancel events are reported.
  size_t nretired, capretired;
  uint64_t seq;
  uint64_t id_high;                  ///< The greatest transition id any of the tracker's sets gave: a set made later starts after it, so an id is never given twice for one tracker.
  double time_ms;
  bool frame_pending;                ///< The next frame is one at which the transitions are not ready (gmark_cssom_transition_tracker_set_frame_pending()).
  uint64_t version;
  size_t * slots;                    ///< By element: its first entry's index + 1 (open addressing; a slot of a forgotten element points at a dead entry).
  size_t nslots, used;               ///< `used` slots are not empty.
  size_t dead;                       ///< Entries of `entries` that were forgotten and are still there (their element is NULL), so that forgetting one moves no other.
  flush_pass * pass;                 ///< The flush in progress, or NULL.
};

/* ---- the entries by element -------------------------------------------------------------------------------------------------------------------- */

/// The slot of `element`: the one that leads to its entries, else the empty one where that would go.
static size_t entry_slot(const GMARK_CSSOM_Transition_Tracker * t, const void * element) {
  GMARK_CSSOM_Counters * const counters = &css_document_core(t->document)->counters;
  size_t at = hash_element(element) & (t->nslots - 1);
  counters->transition_entry_steps++;
  while (t->slots[at] && t->entries[t->slots[at] - 1].element != element) {
    at = (at + 1) & (t->nslots - 1);
    counters->transition_entry_steps++;
  }
  return at;
}

/// The index + 1 of the first entry of `element`; 0 when it has none. The rest follow by `next`.
static size_t entry_first(const GMARK_CSSOM_Transition_Tracker * t, const void * element) {
  return t->nslots ? t->slots[entry_slot(t, element)] : 0;
}

/// Put entry `i` into the index, after the other entries of its element.
static void entry_link(GMARK_CSSOM_Transition_Tracker * t, size_t i) {
  t->entries[i].next = 0;
  const size_t at = entry_slot(t, t->entries[i].element);
  if (!t->slots[at]) {
    t->slots[at] = i + 1;
    t->used++;
    return;
  }
  size_t j = t->slots[at] - 1;
  while (t->entries[j].next) {
    j = t->entries[j].next - 1;
  }
  t->entries[j].next = i + 1;
}

static void entry_reindex(GMARK_CSSOM_Transition_Tracker * t) {
  if (!t->nslots) {
    return;
  }
  memset(t->slots, 0, t->nslots * sizeof *t->slots);
  t->used = 0;
  for (size_t i = 0; i < t->count; i++) {
    if (t->entries[i].element) {
      entry_link(t, i);
    }
  }
}

/// Take the dead entries out, keeping the order of the rest: what every walk over `entries` does first. It costs the entries, at most once between a forgetting and a walk.
static void entry_compact(GMARK_CSSOM_Transition_Tracker * t) {
  if (!t->dead) {
    return;
  }
  size_t j = 0;
  for (size_t i = 0; i < t->count; i++) {
    if (t->entries[i].element) {
      t->entries[j++] = t->entries[i];
    }
  }
  t->count = j;
  t->dead = 0;
  entry_reindex(t);
}

/// Room in the index for one more element.
static bool entry_index_reserve(GMARK_CSSOM_Transition_Tracker * t) {
  if ((t->used + 1) * 2 <= t->nslots) {
    return true;
  }
  size_t n = 16;
  while (n < (t->count - t->dead + 1) * 4) {
    n *= 2;
  }
  size_t * slots = gmark_allocator_calloc(&t->alloc, n, sizeof *slots);
  if (!slots) {
    return false;
  }
  gmark_allocator_free(&t->alloc, t->slots);
  t->slots = slots;
  t->nslots = n;
  entry_reindex(t);
  return true;
}

GMARK_CSS_Status gmark_cssom_transition_tracker_new(GMARK_CSSOM_Document * document, const GMARK_Allocator * allocator, GMARK_CSSOM_Transition_Tracker ** out) {
  if (!document || !out) {
    return GMARK_CSS_E_INVALID;
  }
  *out = NULL;
  GMARK_Allocator a = allocator ? *allocator : *gmark_allocator_default();
  GMARK_CSSOM_Transition_Tracker * t = gmark_allocator_calloc(&a, 1, sizeof *t);
  if (!t) {
    return GMARK_CSS_E_OOM;
  }
  t->document = document;
  t->alloc = a;
  css_document_core(document)->tracker = t;   /* the sampler of the document's styles reads the animations the tracker holds */
  *out = t;
  return GMARK_CSS_OK;
}

static void entry_release(GMARK_CSSOM_Transition_Tracker * t, tracker_entry * e) {
  gmark_css_transition_set_free(e->set);
  gmark_anim_css_set_free(e->anims);
  gmark_css_computed_free(e->before);
  gmark_allocator_free(&t->alloc, e->key);
  gmark_allocator_free(&t->alloc, e->display);
  memset(e, 0, sizeof *e);
}

void gmark_cssom_transition_tracker_free(GMARK_CSSOM_Transition_Tracker * tracker) {
  if (!tracker) {
    return;
  }
  {
    css_core * core = css_document_core(tracker->document);
    if (core->tracker == tracker) {
      core->tracker = NULL;
    }
  }
  for (size_t i = 0; i < tracker->count; i++) {
    entry_release(tracker, &tracker->entries[i]);
  }
  for (size_t i = 0; i < tracker->nretired; i++) {
    entry_release(tracker, &tracker->retired[i]);
  }
  GMARK_Allocator a = tracker->alloc;
  gmark_allocator_free(&a, tracker->retired);
  gmark_allocator_free(&a, tracker->entries);
  gmark_allocator_free(&a, tracker->slots);
  gmark_allocator_free(&a, tracker);
}

void gmark_cssom_transition_tracker_set_time(GMARK_CSSOM_Transition_Tracker * tracker, double time_ms) {
  if (tracker && time_ms == time_ms && tracker->time_ms != time_ms) {   /* a time that is not a number is not a time */
    tracker->time_ms = time_ms;
    tracker->version++;
  }
}

void css_tracker_touch(GMARK_CSSOM_Transition_Tracker * tracker) {
  if (tracker) {
    tracker->version++;
  }
}

void gmark_cssom_transition_tracker_set_frame_pending(GMARK_CSSOM_Transition_Tracker * tracker, bool pending) {
  if (tracker) {
    tracker->frame_pending = pending;
  }
}

uint64_t gmark_cssom_transition_tracker_version(const GMARK_CSSOM_Transition_Tracker * tracker) {
  return tracker ? tracker->version : 0;
}

static tracker_entry * entry_find(GMARK_CSSOM_Transition_Tracker * t, const void * element, const char * key, size_t key_length) {
  for (size_t i = entry_first(t, element); i; i = t->entries[i - 1].next) {
    tracker_entry * e = &t->entries[i - 1];
    css_document_core(t->document)->counters.transition_entry_steps++;
    if (e->key_length == key_length && (key_length == 0 || memcmp(e->key, key, key_length) == 0)) {
      return e;
    }
  }
  return NULL;
}

/// The `pseudoElement` of an event: the pseudo-element's name "beginning with two colons"; the legacy single-colon spelling gets its second.
static char * display_name(const GMARK_Allocator * a, const char * pseudo, size_t length, size_t * out_length) {
  const size_t extra = length == 0 ? 0 : (pseudo[0] == ':' ? (length > 1 && pseudo[1] == ':' ? 0 : 1) : 2);
  char * d = gmark_allocator_malloc((GMARK_Allocator *)a, length + extra + 1);
  if (d) {
    for (size_t i = 0; i < extra; i++) {
      d[i] = ':';
    }
    if (length) {
      memcpy(d + extra, pseudo, length);
    }
    d[length + extra] = '\0';
    *out_length = length + extra;
  }
  return d;
}

static GMARK_CSS_Status entry_get(GMARK_CSSOM_Transition_Tracker * t, const void * element, const char * key, size_t key_length, const char * pseudo, size_t pseudo_length, tracker_entry ** out) {
  tracker_entry * e = entry_find(t, element, key, key_length);
  if (e) {
    *out = e;
    return GMARK_CSS_OK;
  }
  if (t->count == t->cap && t->dead >= t->cap / 4) {
    entry_compact(t);
  }
  if (!entry_index_reserve(t)) {
    return GMARK_CSS_E_OOM;
  }
  if (t->count == t->cap) {
    const size_t cap = t->cap ? t->cap * 2 : 8;
    tracker_entry * bigger = gmark_allocator_realloc(&t->alloc, t->entries, cap * sizeof *bigger);
    if (!bigger) {
      return GMARK_CSS_E_OOM;
    }
    t->entries = bigger;
    t->cap = cap;
  }
  tracker_entry fresh;
  memset(&fresh, 0, sizeof fresh);
  fresh.element = element;
  fresh.key = gmark_allocator_malloc(&t->alloc, key_length + 1);
  if (!fresh.key) {
    return GMARK_CSS_E_OOM;
  }
  if (key_length) {
    memcpy(fresh.key, key, key_length);
  }
  fresh.key[key_length] = '\0';
  fresh.key_length = key_length;
  const size_t first = entry_first(t, element);
  fresh.element_seq = first ? t->entries[first - 1].element_seq : 0;
  if (!fresh.element_seq) {
    fresh.element_seq = ++t->seq;
  }
  fresh.display = display_name(&t->alloc, pseudo, pseudo_length, &fresh.display_length);
  GMARK_CSS_Status st = fresh.display ? gmark_css_transition_set_new(&t->alloc, &fresh.set) : GMARK_CSS_E_OOM;
  if (st == GMARK_CSS_OK) {
    st = gmark_anim_css_set_new(&t->alloc, &fresh.anims);
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_transition_set_free(fresh.set);
    gmark_allocator_free(&t->alloc, fresh.key);
    gmark_allocator_free(&t->alloc, fresh.display);
    return st;
  }
  t->entries[t->count] = fresh;
  entry_link(t, t->count);
  *out = &t->entries[t->count++];
  return GMARK_CSS_OK;
}

static void note_ids(GMARK_CSSOM_Transition_Tracker * t, const tracker_entry * e) {
  uint64_t last = gmark_css_transition_set_last_id(e->set);
  const uint64_t anim_last = gmark_anim_css_set_last_id(e->anims);
  if (anim_last > last) {
    last = anim_last;
  }
  if (last > t->id_high) {
    t->id_high = last;
  }
}

/// Move an entry whose transitions were cancelled to the retired ones when the next frame owes events for them, else release it.
static GMARK_CSS_Status retire_or_release(GMARK_CSSOM_Transition_Tracker * t, tracker_entry * e) {
  size_t ne, nb, na, nab;
  gmark_css_transition_set_frame_bound(e->set, &ne, &nb);
  gmark_anim_css_set_frame_bound(e->anims, &na, &nab);
  if (!ne && !na) {
    entry_release(t, e);
    return GMARK_CSS_OK;
  }
  if (t->nretired == t->capretired) {
    const size_t cap = t->capretired ? t->capretired * 2 : 4;
    tracker_entry * bigger = gmark_allocator_realloc(&t->alloc, t->retired, cap * sizeof *bigger);
    if (!bigger) {
      return GMARK_CSS_E_OOM;
    }
    t->retired = bigger;
    t->capretired = cap;
  }
  gmark_css_computed_free(e->before);
  e->before = NULL;
  t->retired[t->nretired++] = *e;
  memset(e, 0, sizeof *e);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_transition_tracker_forget(GMARK_CSSOM_Transition_Tracker * tracker, const void * element, size_t * gone) {
  if (gone) {
    *gone = 0;
  }
  if (!tracker || !element) {
    return GMARK_CSS_E_INVALID;
  }
  /* "If an element is no longer in the document, implementations must cancel any running transitions on it": the cancellations are the element's events, which the next frame reports. */
  size_t room = 0;
  for (size_t i = entry_first(tracker, element); i; i = tracker->entries[i - 1].next) {
    room += tracker->entries[i - 1].element == element;
  }
  if (tracker->nretired + room > tracker->capretired) {
    size_t cap = tracker->capretired ? tracker->capretired : 4;
    while (cap < tracker->nretired + room) {
      cap *= 2;
    }
    tracker_entry * bigger = gmark_allocator_realloc(&tracker->alloc, tracker->retired, cap * sizeof *bigger);
    if (!bigger) {
      return GMARK_CSS_E_OOM;
    }
    tracker->retired = bigger;
    tracker->capretired = cap;
  }
  /* each entry is forgotten whole (cancelled, then moved or released, which cannot fail now that the room is reserved), so a failure of a later one leaves the earlier ones forgotten and the tracker consistent */
  size_t n = 0;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  const size_t at = room ? entry_slot(tracker, element) : 0;
  for (size_t i = room ? tracker->slots[at] : 0; i && st == GMARK_CSS_OK;) {
    tracker_entry * e = &tracker->entries[i - 1];
    const size_t next = e->next;
    st = gmark_css_transition_set_cancel_all(e->set, tracker->time_ms);
    if (st == GMARK_CSS_OK) {
      st = gmark_anim_css_set_cancel_all(e->anims, tracker->time_ms);
    }
    if (st != GMARK_CSS_OK) {
      break;
    }
    note_ids(tracker, e);
    (void)retire_or_release(tracker, e);   /* the room is reserved; the entry is left zeroed, which is dead */
    if (next) {
      tracker->slots[at] = next;   /* the element's entries that are left, should the next one fail */
    }
    tracker->dead++;
    n++;
    i = next;
  }
  if (tracker->dead * 2 > tracker->count) {
    entry_compact(tracker);
  }
  if (n) {
    tracker->version++;
  }
  if (gone) {
    *gone = n;
  }
  return st;
}

/// The flow that says which button of a scroll container `::scroll-button(up)` is: the one of the originating element as of the last style change event the tracker saw for it (the initial flow
/// before there was one, and no pseudo-element has a set before there is one).
static GMARK_CSS_Flow origin_flow(GMARK_CSSOM_Transition_Tracker * t, const void * element) {
  const tracker_entry * e = entry_find(t, element, "", 0);
  if (e && e->before) {
    return gmark_css_computed_flow(e->before);
  }
  const GMARK_CSS_Flow initial = {GMARK_CSS_WRITING_MODE_HORIZONTAL_TB, GMARK_CSS_DIRECTION_LTR, GMARK_CSS_TEXT_ORIENTATION_MIXED};
  return initial;
}

/// The name that keys a pseudo-element: the canonical name of its one pseudo-element selector, for a chain the names joined by `::` ("before::marker"), and for `::scroll-button()` the button, so that `(up)` and `(block-start)` of one scroll container
/// are the one pseudo-element they are: "Four distinct ::scroll-button() pseudo-elements can exist on a scroll container, each associated with a flow-relative direction" (CSS Overflow 5).
/// `buf` holds the key of a button.
static void pseudo_key(const GMARK_CSS_Selector_List * pseudo, const GMARK_CSS_Flow * flow, char * buf, size_t cap, const char ** key, size_t * length) {
  *key = "";
  *length = 0;
  if (!pseudo) {
    return;
  }
  /* a list that is no pseudo-element the tracker can hold keys nothing: "" is the element's own key, which it must not find */
  *key = "?";
  *length = 1;
  const size_t links = chain_links(pseudo);
  if (links > 1) {
    size_t n = 0;
    for (size_t i = 0; i < links; i++) {
      const GMARK_CSS_Simple * s = &pseudo->complex[0].compounds[0].simples[i];
      if (s->kind != GMARK_CSS_SIMPLE_PSEUDO_ELEMENT || !s->name.data || n + (i ? 2 : 0) + s->name.length >= cap) {
        return;
      }
      if (i) {
        buf[n++] = ':';
        buf[n++] = ':';
      }
      memcpy(buf + n, s->name.data, s->name.length);
      n += s->name.length;
    }
    buf[n] = '\0';
    *key = buf;
    *length = n;
    return;
  }
  if (links == 1) {
    const GMARK_CSS_Simple * s = &pseudo->complex[0].compounds[0].simples[0];
    *key = s->name.data ? s->name.data : "";
    *length = s->name.data ? s->name.length : 0;
    if (s->pseudo == GMARK_CSS_SEL_PE_SCROLL_BUTTON_FN && flow) {
      const int slot = css_scroll_button_slot(s, flow);
      if (slot >= 0) {
        /* the slot is a button of the four, 0..3: written by hand because src/css reaches no C library for a number */
        static const char prefix[] = "scroll-button(";
        const size_t n = sizeof prefix - 1 + 2;
        if (slot <= 3 && n < cap) {
          memcpy(buf, prefix, sizeof prefix - 1);
          buf[sizeof prefix - 1] = (char)('0' + slot);
          buf[sizeof prefix] = ')';
          buf[n] = '\0';
          *key = buf;
          *length = n;
        }
      }
    }
  }
}

GMARK_CSS_Status gmark_cssom_transition_tracker_lookup(GMARK_CSSOM_Transition_Tracker * tracker, const void * element, const GMARK_CSS_Selector_List * pseudo,
    const GMARK_CSS_Transition_Set ** set, double * time_ms) {
  if (!tracker || !set || !time_ms) {
    return GMARK_CSS_E_INVALID;
  }
  const char * key;
  size_t kl;
  char buf[PSEUDO_KEY_BYTES];
  const GMARK_CSS_Flow flow = pseudo ? origin_flow(tracker, element) : (GMARK_CSS_Flow){GMARK_CSS_WRITING_MODE_HORIZONTAL_TB, GMARK_CSS_DIRECTION_LTR, GMARK_CSS_TEXT_ORIENTATION_MIXED};
  pseudo_key(pseudo, &flow, buf, sizeof buf, &key, &kl);
  tracker_entry * e = entry_find(tracker, element, key, kl);
  *set = e && gmark_css_transition_set_running_count(e->set) ? e->set : NULL;
  *time_ms = tracker->time_ms;
  return GMARK_CSS_OK;
}

/// Whether a style says its element is not being rendered (Transitions 2): `display: none` (the element has no box, and neither has anything below it), and `display: contents` only under the
/// reading that says it is not (css_readings.h, GMARK_CSS_READING_DISPLAY_CONTENTS_RENDERED).
static bool style_is_not_rendered(css_core * core, const GMARK_CSS_Computed_Style * style) {
  const GMARK_CSS_Property_Id display = gmark_css_registry_find_property(core->registry, "display", 7);
  const GMARK_CSS_Value * root = display ? gmark_css_computed_root(style, display) : NULL;
  if (!root || root->kind != GMARK_CSS_VAL_KEYWORD) {
    return false;
  }
  if (root->text.length == 4 && memcmp(root->text.data, "none", 4) == 0) {
    return true;
  }
  return !GMARK_CSS_READING_DISPLAY_CONTENTS_RENDERED && root->text.length == 8 && memcmp(root->text.data, "contents", 8) == 0;
}

/// Whether `element`, whose inheritance parent is `parent`, is in the content of a `details` whose `::details-content` is not being rendered: neither is the element then.
static GMARK_CSS_Status under_unrendered_slot(GMARK_CSSOM_Transition_Tracker * tracker, css_core * core, const void * element, const void * parent, bool * yes) {
  *yes = false;
  bool content = false;
  core->in_callback++;
  GMARK_CSS_Status st = in_details_content(core, element, parent, &content);
  core->in_callback--;
  if (st != GMARK_CSS_OK || !content) {
    return st;
  }
  const size_t found = tracker->pass ? pass_node_find(tracker->pass, parent) : 0;
  if (found && tracker->pass->nodes[found - 1].slot_hidden >= 0) {
    *yes = tracker->pass->nodes[found - 1].slot_hidden != 0;
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Computed_Style * slot = NULL;
  st = tracker_style(tracker, parent, "::details-content", 17, TRACKER_NOW, &slot);
  *yes = st == GMARK_CSS_OK && slot && style_is_not_rendered(core, slot);
  if (st == GMARK_CSS_OK && found) {
    tracker->pass->nodes[found - 1].slot_hidden = *yes;
  }
  gmark_css_computed_free(slot);
  return st;
}

static bool ascii_ieq(const char * a, const char * lower, size_t n) {
  for (size_t i = 0; i < n; i++) {
    const char c = a[i] >= 'A' && a[i] <= 'Z' ? (char)(a[i] + 32) : a[i];
    if (c != lower[i]) {
      return false;
    }
  }
  return true;
}

/// Whether `display` computes to a list item (`list-item`, alone or among the keywords of the two-value form).
static bool display_is_list_item(css_core * core, const GMARK_CSS_Computed_Style * style) {
  return css_computed_is_list_item(style, gmark_css_registry_find_property(core->registry, "display", 7));
}

static GMARK_CSS_Status pseudo_not_generated(GMARK_CSSOM_Transition_Tracker * tracker, css_core * core, const void * element, const GMARK_CSS_Computed_Style * after, const char * pseudo,
    size_t pseudo_length, bool * not_generated);
static bool style_is_not_rendered(css_core * core, const GMARK_CSS_Computed_Style * style);

static bool content_not_generated(css_core * core, const GMARK_CSS_Computed_Style * after);

/// pseudo_not_generated() of a chain: nothing is on a pseudo-element that is not itself generated and rendered, a `::marker` is on one that is a list item, and a `::before` or `::after` at
/// the end of one (`::details-content::before`) is generated as one on an element is, by its own `content` (`after`, the chain's after-change style).
static GMARK_CSS_Status chain_not_generated(GMARK_CSSOM_Transition_Tracker * tracker, css_core * core, const void * element, const GMARK_CSS_Selector_List * chain,
    const GMARK_CSS_Computed_Style * after, bool * not_generated) {
  char * text = NULL;
  size_t length = 0;
  GMARK_CSS_Selector_List * prefix = NULL;
  GMARK_CSS_Computed_Style * originating = NULL;
  GMARK_CSS_Status st = chain_prefix(core, chain, &text, &length, &prefix);
  if (st == GMARK_CSS_OK) {
    st = tracker_style(tracker, element, text, length, TRACKER_NOW, &originating);
  }
  if (st == GMARK_CSS_OK) {
    *not_generated = !originating || style_is_not_rendered(core, originating);
    if (!*not_generated) {
      st = pseudo_not_generated(tracker, core, element, originating, text, length, not_generated);
    }
  }
  if (st == GMARK_CSS_OK && !*not_generated) {
    const GMARK_CSS_Simple * last = &chain->complex[0].compounds[0].simples[chain_links(chain) - 1];
    if (last->name.length == 6 && memcmp(last->name.data, "marker", 6) == 0) {
      *not_generated = !display_is_list_item(core, originating);
    }
    else if ((last->name.length == 6 && memcmp(last->name.data, "before", 6) == 0) || (last->name.length == 5 && memcmp(last->name.data, "after", 5) == 0)) {
      *not_generated = content_not_generated(core, after);
    }
  }
  gmark_css_computed_free(originating);
  gmark_css_selector_list_free(prefix);
  gmark_css_selector_buffer_free(&core->alloc, text);
  return st;
}

/// Whether a pseudo-element is not generated, so that it is not being rendered and its running transitions are cancelled ("implementations must also cancel any running transitions on elements that are
/// no longer being rendered", Transitions 2). `::before` and `::after` are generated only if `content` computes to something other than `normal` or `none` (CSS Pseudo-Elements 4: "the element is
/// generated only if the content property computes to a value other than normal or none"), and `::marker` only for a list item ("the marker pseudo-element ... is generated by list items": the pinned
/// `non-rendered-element-004.tentative.html`, which changes the parent's `display` from `list-item` to `block`). `after` is the pseudo-element's after-change style.
static GMARK_CSS_Status pseudo_not_generated(GMARK_CSSOM_Transition_Tracker * tracker, css_core * core, const void * element, const GMARK_CSS_Computed_Style * after, const char * pseudo,
    size_t pseudo_length, bool * not_generated) {
  *not_generated = false;
  GMARK_CSS_Selector_List * list = NULL;
  bool null_obj = false;
  GMARK_CSS_Status ps = parse_pseudo(core, pseudo, pseudo_length, true, &list, &null_obj);
  if (ps != GMARK_CSS_OK) {
    return ps;
  }
  if (chain_links(list) > 1) {
    ps = chain_not_generated(tracker, core, element, list, after, not_generated);
    gmark_css_selector_list_free(list);
    return ps;
  }
  gmark_css_selector_list_free(list);
  size_t at = 0;
  while (at < pseudo_length && pseudo[at] == ':') {
    at++;
  }
  const size_t n = pseudo_length - at;
  const bool before = n == 6 && ascii_ieq(pseudo + at, "before", 6);
  const bool trailing = n == 5 && ascii_ieq(pseudo + at, "after", 5);
  const bool marker = n == 6 && ascii_ieq(pseudo + at, "marker", 6);
  if (marker) {
    GMARK_CSS_Computed_Style * owner = NULL;
    const GMARK_CSS_Status st = tracker_style(tracker, element, NULL, 0, TRACKER_NOW, &owner);
    if (st == GMARK_CSS_OK) {
      *not_generated = owner && !display_is_list_item(core, owner);
    }
    gmark_css_computed_free(owner);
    return st;
  }
  if (before || trailing) {
    *not_generated = content_not_generated(core, after);
  }
  return GMARK_CSS_OK;
}

/// Whether a `::before` or `::after` whose style is `after` is not generated: its `content` computes to `none` or `normal`.
static bool content_not_generated(css_core * core, const GMARK_CSS_Computed_Style * after) {
  const GMARK_CSS_Property_Id content = gmark_css_registry_find_property(core->registry, "content", 7);
  const GMARK_CSS_Value * root = after && content ? gmark_css_computed_root(after, content) : NULL;
  return root && root->kind == GMARK_CSS_VAL_KEYWORD &&
      ((root->text.length == 4 && memcmp(root->text.data, "none", 4) == 0) || (root->text.length == 6 && memcmp(root->text.data, "normal", 6) == 0));
}

/// Whether the entry has a running transition of `display`.
static bool entry_transitions_display(GMARK_CSSOM_Transition_Tracker * t, css_core * core, const void * element, const char * key, size_t key_length) {
  const tracker_entry * e = entry_find(t, element, key, key_length);
  const GMARK_CSS_Property_Id display = gmark_css_registry_find_property(core->registry, "display", 7);
  GMARK_CSS_Transition_Info info;
  for (size_t i = 0; e && display && gmark_css_transition_set_running_at(e->set, i, &info); i++) {
    if (info.property == display) {
      return true;
    }
  }
  return false;
}

/// An element (key NULL) or one pseudo-element, with the pseudo-elements on it, that is not being rendered: its running transitions are cancelled, its completed ones removed, and it has no before-change style for the next event.
static GMARK_CSS_Status tracker_unrender(GMARK_CSSOM_Transition_Tracker * t, const void * element, const char * key, size_t key_length) {
  for (size_t i = entry_first(t, element); i; i = t->entries[i - 1].next) {
    tracker_entry * e = &t->entries[i - 1];
    const bool itself = key && e->key_length == key_length && (key_length == 0 || memcmp(e->key, key, key_length) == 0);
    const bool on_it = key && key_length && e->key_length > key_length + 2 && memcmp(e->key, key, key_length) == 0 && memcmp(e->key + key_length, "::", 2) == 0;
    if (key && !itself && !on_it) {
      continue;
    }
    const uint64_t was = gmark_css_transition_set_version(e->set), was_anims = gmark_anim_css_set_version(e->anims);
    /* the arrays of the animations' update first (a failure to make them changes nothing), then the transitions, then the animations */
    GMARK_CSS_Status st = gmark_anim_css_set_reserve(e->anims, NULL);
    if (st == GMARK_CSS_OK) {
      st = gmark_css_transition_set_cancel_all(e->set, t->time_ms);
    }
    if (st == GMARK_CSS_OK) {
      /* "terminate running animations with this owning element" when its display is none */
      st = gmark_anim_css_set_cancel_all(e->anims, t->time_ms);
    }
    if (st != GMARK_CSS_OK) {
      return st;
    }
    if (gmark_css_transition_set_version(e->set) != was || gmark_anim_css_set_version(e->anims) != was_anims) {
      t->version++;
    }
    gmark_css_computed_free(e->before);
    e->before = NULL;
  }
  return GMARK_CSS_OK;
}

/// One style change event of one element or pseudo-element: update its set against the style of the previous event, and keep this one.
/// The element (or pseudo-element) a style change event is for, for the before-change style of a property whose transition script replaced the effect of.
typedef struct {
  GMARK_CSSOM_Transition_Tracker * t;
  const void * element;
  const char * pseudo;   ///< "" for the element.
  size_t pseudo_length;
} tracker_bc;

/// The before-change style of the event for one property (css_before_change_fn): the style of the element as it is shown at the time of the event (its animations, the effects script gave its
/// transitions, the running transitions) with `underlying` as the property's value under its animations, which is the previous event's.
static GMARK_CSS_Status tracker_before_change(void * user, GMARK_CSS_Property_Id id, const char * name, size_t name_length, const char * underlying, size_t underlying_length,
    uint16_t underlying_assumed, GMARK_CSS_Computed_Style ** out) {
  const tracker_bc * bc = user;
  css_core * core = css_document_core(bc->t->document);
  const struct css_before_change_request r = {bc->element, bc->pseudo_length != 0, id, name, name_length, underlying, underlying_length, underlying_assumed};
  const struct css_before_change_request * was = core->before_change;
  core->before_change = &r;
  const GMARK_CSS_Status st = css_document_effect_style(bc->t->document, bc->element, bc->pseudo_length ? bc->pseudo : NULL, bc->pseudo_length, out);
  core->before_change = was;
  return st;
}

/// The host's measure of the timeline of an effect of one entry, for the set of that entry: the question is `animation_progress` of the layout interface, asked about the entry's element and pseudo-element.
typedef struct {
  GMARK_CSSOM_Transition_Tracker * t;
  const void * element;
  const char * pseudo;                 ///< The pseudo-element's name with its colons, or NULL for the element.
  size_t pseudo_length;
} tracker_measure;

static GMARK_CSS_Status tracker_measure_fn(void * user, const GMARK_CSS_Anim_Effect * effect, GMARK_Anim_Timeline * timeline, bool * known) {
  const tracker_measure * m = user;
  css_core * core = css_document_core(m->t->document);
  *known = false;
  if (!core->has_layout || !core->layout.animation_progress) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Selector_List * list = NULL;
  bool null_obj = false;
  GMARK_CSS_Status st = parse_pseudo(core, m->pseudo, m->pseudo_length, true, &list, &null_obj);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!null_obj) {
    st = core->layout.animation_progress(core->layout.user, m->element, list, effect, timeline, known);
  }
  gmark_css_selector_list_free(list);
  return st;
}

static GMARK_CSS_Status tracker_step(GMARK_CSSOM_Transition_Tracker * t, const void * element, const char * key, size_t key_length, const char * pseudo, size_t pseudo_length,
    GMARK_CSS_Computed_Style * after) {
  tracker_entry * e = NULL;
  GMARK_CSS_Status st = entry_get(t, element, key, key_length, pseudo, pseudo_length, &e);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  const uint64_t was = gmark_css_transition_set_version(e->set);
  /* the ids of the sets of one tracker are one numbering: whatever another element's set gave since this one was made is behind it (an Animation is found by its id) */
  gmark_css_transition_set_start_ids_after(e->set, t->id_high);
  gmark_anim_css_set_start_ids_after(e->anims, t->id_high);
  /* a style made in another context (the registrations of the document changed between the two events) is not comparable: it is as if the element had no before-change style */
  const GMARK_CSS_Computed_Style * before = e->before && e->before->cc == after->cc ? e->before : NULL;
  GMARK_CSS_Computed_Style * starting = NULL;
  if (!before) {
    /* Transitions 2, "@starting-style": "If an element does not have a before-change style for a given style change event, the starting style is used instead of the before-change style to
       compare with the after-change style". Only a document with an `@starting-style` rule has one that can differ from the after-change style, so only it pays for the second style. */
    css_core * core = css_document_core(t->document);
    const GMARK_CSS_Rule_Index * index = NULL;
    st = css_index_current(core, &index);
    if (st == GMARK_CSS_OK && gmark_css_rule_index_has_starting_style(index)) {
      st = tracker_style(t, element, pseudo, pseudo_length, TRACKER_STARTING, &starting);
      before = starting;
    }
    if (st != GMARK_CSS_OK) {
      gmark_css_computed_free(starting);
      return st;
    }
  }
  /* what the animations' update of this event needs, made before the transitions' update changes anything: a failure to make it leaves the element as it was (the update of the transitions is whole or
     not at all, and so is this event up to the allocations the animations' own update makes for the animations it starts) */
  GMARK_CSS_Anim_List * list = NULL;
  css_core * core = css_document_core(t->document);
  if (st == GMARK_CSS_OK && css_core_has_keyframes(core)) {
    st = gmark_css_anim_list_from_style(after, &t->alloc, &list);
    if (st == GMARK_CSS_E_UNSUPPORTED) {
      st = GMARK_CSS_OK;   /* a registry with no `animation-name`: no animations */
      list = NULL;
    }
  }
  if (st == GMARK_CSS_OK) {
    st = gmark_anim_css_set_reserve(e->anims, list);
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_anim_list_free(list);
    gmark_css_computed_free(starting);
    return st;
  }
  tracker_bc bc = {t, element, pseudo, pseudo_length};
  st = css_transitions_update_with(after->cc, e->set, before, after, t->time_ms, tracker_before_change, &bc, NULL);
  gmark_css_computed_free(starting);
  if (st != GMARK_CSS_OK) {
    gmark_css_anim_list_free(list);
    return st;
  }
  note_ids(t, e);   /* the ids the update gave are taken, whether or not what follows it in this event succeeds */
  if (gmark_css_transition_set_version(e->set) != was) {
    t->version++;
  }
  /* the CSS animations of the element, from the `animation-*` properties of the after-change style: made, updated and cancelled by the same event (CSS Animations 2, "Animations"), from the list and
     with the arrays made above. A failure here (an allocation of the update for an animation it starts) leaves the transitions updated and `before` unchanged: a retry runs the same update again, which a
     transition already running to the same end value takes as no change. */
  {
    const uint64_t was_anims = gmark_anim_css_set_version(e->anims);
    /* an animation on a scroll or view timeline asks the caller's layout for the timeline (`animation_progress`) when it is made or changes its timeline */
    tracker_measure mc = {t, element, pseudo_length ? e->display : NULL, pseudo_length ? e->display_length : 0};
    gmark_anim_css_set_host(e->anims, tracker_measure_fn, &mc);
    st = gmark_anim_css_set_update(e->anims, list, css_core_keyframes_for(core, gmark_css_computed_animation_context(after)), t->time_ms, NULL);
    gmark_anim_css_set_host(e->anims, NULL, NULL);
    gmark_css_anim_list_free(list);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    if (gmark_anim_css_set_version(e->anims) != was_anims) {
      t->version++;
    }
  }
  note_ids(t, e);
  gmark_css_computed_free(e->before);
  e->before = gmark_css_computed_retain(after);
  return GMARK_CSS_OK;
}

bool gmark_cssom_transition_tracker_pseudo_possible(GMARK_CSSOM_Transition_Tracker * tracker, const void * element, const char * pseudo, size_t pseudo_length) {
  if (!tracker || !element || !pseudo || !pseudo_length) {
    return true;
  }
  size_t at = 0;
  while (at < pseudo_length && pseudo[at] == ':') {
    at++;
  }
  const size_t n = pseudo_length - at;
  /* a chain on `::before` or `::after` is possible only where that one is */
  const bool before = (n == 6 && ascii_ieq(pseudo + at, "before", 6)) || (n > 8 && ascii_ieq(pseudo + at, "before::", 8));
  const bool trailing = (n == 5 && ascii_ieq(pseudo + at, "after", 5)) || (n > 7 && ascii_ieq(pseudo + at, "after::", 7));
  const bool marker = n == 6 && ascii_ieq(pseudo + at, "marker", 6);
  if (!before && !trailing && !marker) {
    return true;   /* another pseudo-element: not the ones this answers for */
  }
  css_core * core = css_document_core(tracker->document);
  const GMARK_CSS_Rule_Index * index = NULL;
  if (css_index_current(core, &index) != GMARK_CSS_OK || !index || gmark_css_rule_index_has_pseudo_element_rules(index)) {
    return true;
  }
  for (size_t i = entry_first(tracker, element); i; i = tracker->entries[i - 1].next) {
    if (tracker->entries[i - 1].key_length) {
      return true;   /* it has been flushed before (a rule that is gone since): its running transitions and its before-change style are to be ended or kept */
    }
  }
  if (!marker) {
    return false;
  }
  /* `::marker` of a list item is generated whatever the rules say: its before-change style is what a rule inserted later transitions from */
  GMARK_CSS_Computed_Style * owner = NULL;
  const GMARK_CSS_Status st = tracker_style(tracker, element, NULL, 0, TRACKER_NOW, &owner);
  const bool item = st != GMARK_CSS_OK || (owner && display_is_list_item(core, owner));
  gmark_css_computed_free(owner);
  return item;
}

/// Room in the pass's chain for `depth` elements.
static bool pass_chain_reserve(GMARK_CSSOM_Transition_Tracker * t, flush_pass * p, size_t depth) {
  if (depth <= p->size) {
    return true;
  }
  size_t size = p->size ? p->size * 2 : 16;
  while (size < depth) {
    size *= 2;
  }
  const void ** element = gmark_allocator_calloc(&t->alloc, size, sizeof *element);
  GMARK_CSS_Computed_Style ** style = gmark_allocator_calloc(&t->alloc, size, sizeof *style);
  GMARK_CSS_Computed_Style ** content = gmark_allocator_calloc(&t->alloc, size, sizeof *content);
  size_t * node = gmark_allocator_calloc(&t->alloc, size, sizeof *node);
  if (!element || !style || !content || !node) {
    gmark_allocator_free(&t->alloc, (void *)element);
    gmark_allocator_free(&t->alloc, style);
    gmark_allocator_free(&t->alloc, content);
    gmark_allocator_free(&t->alloc, node);
    return false;
  }
  if (p->depth) {
    const size_t from = p->size - p->depth, to = size - p->depth;
    memcpy((void *)(element + to), p->element + from, p->depth * sizeof *element);
    memcpy(style + to, p->style + from, p->depth * sizeof *style);
    memcpy(content + to, p->content + from, p->depth * sizeof *content);
    memcpy(node + to, p->node + from, p->depth * sizeof *node);
  }
  gmark_allocator_free(&t->alloc, (void *)p->element);
  gmark_allocator_free(&t->alloc, p->style);
  gmark_allocator_free(&t->alloc, p->content);
  gmark_allocator_free(&t->alloc, p->node);
  p->element = element;
  p->style = style;
  p->content = content;
  p->node = node;
  p->size = size;
  return true;
}

/// The index + 1 of the pass's node of `element`; 0 when the pass has not met it.
static size_t pass_node_find(const flush_pass * p, const void * element) {
  if (!p->nslots) {
    return 0;
  }
  for (size_t at = hash_element(element) & (p->nslots - 1); p->slots[at]; at = (at + 1) & (p->nslots - 1)) {
    if (p->nodes[p->slots[at] - 1].element == element) {
      return p->slots[at];
    }
  }
  return 0;
}

static void pass_node_slot(flush_pass * p, size_t i) {
  size_t at = hash_element(p->nodes[i].element) & (p->nslots - 1);
  while (p->slots[at]) {
    at = (at + 1) & (p->nslots - 1);
  }
  p->slots[at] = i + 1;
}

/// A new node for `element` below the node `parent` (index + 1; 0: it is a root).
static GMARK_CSS_Status pass_node_add(GMARK_CSSOM_Transition_Tracker * t, flush_pass * p, const void * element, size_t parent, size_t * index) {
  if (p->n == p->cap) {
    const size_t cap = p->cap ? p->cap * 2 : 16;
    flush_node * nodes = gmark_allocator_realloc(&t->alloc, p->nodes, cap * sizeof *nodes);
    if (!nodes) {
      return GMARK_CSS_E_OOM;
    }
    p->nodes = nodes;
    p->cap = cap;
  }
  if ((p->n + 1) * 2 > p->nslots) {
    const size_t n = p->nslots ? p->nslots * 2 : 32;
    size_t * slots = gmark_allocator_calloc(&t->alloc, n, sizeof *slots);
    if (!slots) {
      return GMARK_CSS_E_OOM;
    }
    gmark_allocator_free(&t->alloc, p->slots);
    p->slots = slots;
    p->nslots = n;
    for (size_t i = 0; i < p->n; i++) {
      pass_node_slot(p, i);
    }
  }
  flush_node * node = &p->nodes[p->n];
  memset(node, 0, sizeof *node);
  node->element = element;
  node->parent = parent;
  node->depth = parent ? p->nodes[parent - 1].depth + 1 : 0;
  node->slot_hidden = -1;
  node->flow = (GMARK_CSS_Flow){GMARK_CSS_WRITING_MODE_HORIZONTAL_TB, GMARK_CSS_DIRECTION_LTR, GMARK_CSS_TEXT_ORIENTATION_MIXED};
  pass_node_slot(p, p->n);
  *index = p->n++;
  return GMARK_CSS_OK;
}

/// Make the pass's chain the one that ends at node `index`. What it shares with the chain it was stays.
static GMARK_CSS_Status pass_chain_to(GMARK_CSSOM_Transition_Tracker * t, flush_pass * p, size_t index) {
  const size_t depth = p->nodes[index].depth;
  if (!pass_chain_reserve(t, p, depth + 1)) {
    return GMARK_CSS_E_OOM;
  }
  for (size_t i = index, k = depth;; i = p->nodes[i].parent - 1, k--) {
    const size_t at = p->size - 1 - k;
    if (k < p->depth && p->node[at] == i) {
      break;
    }
    p->element[at] = p->nodes[i].element;
    p->style[at] = p->nodes[i].style;
    p->content[at] = p->nodes[i].content;
    p->node[at] = i;
    if (!p->nodes[i].parent) {
      break;
    }
  }
  p->depth = depth + 1;
  return GMARK_CSS_OK;
}

/// The chain of the pass from its element at `depth` up, as a computation reads one.
static css_pass pass_from(const flush_pass * p, size_t depth) {
  const size_t at = p->size - 1 - depth;
  const css_pass sub = {p->element + at, p->style + at, p->content + at, depth + 1, 0};
  return sub;
}

/// A computation makes the `::details-content` of an element of the chain where something under it asks: the element's node takes it.
static void pass_keep_content(flush_pass * p, size_t depth) {
  for (size_t k = depth ? depth - 1 : 0; k <= depth; k++) {
    const size_t at = p->size - 1 - k;
    if (p->content[at] && !p->nodes[p->node[at]].content) {
      p->nodes[p->node[at]].content = p->content[at];
    }
  }
}

/// Make the style of the chain's element at `depth`, from its parent's.
static GMARK_CSS_Status pass_compute(GMARK_CSSOM_Transition_Tracker * t, flush_pass * p, size_t depth, unsigned how) {
  const size_t at = p->size - 1 - depth, index = p->node[at];
  gmark_css_computed_free(p->nodes[index].style);
  gmark_css_computed_free(p->nodes[index].content);
  p->nodes[index].style = p->nodes[index].content = NULL;
  p->style[at] = p->content[at] = NULL;
  css_pass sub = pass_from(p, depth);
  GMARK_CSS_Computed_Style * made = NULL;
  const GMARK_CSS_Status st = after_change_style_from(t->document, p->nodes[index].element, NULL, 0, how | AC_IN_PASS, NULL, &sub, 1, &made);
  gmark_css_computed_free(made);
  p->nodes[index].style = p->style[at];
  p->nodes[index].content = p->content[at];
  pass_keep_content(p, depth);
  return st;
}

/// Make the style of the chain's element at `depth` again where its own event has changed what it is made from (an animation it began is in its style and inherited from it). Only the element's:
/// those above are as they were, and it is made once, as it has no more events in the pass.
static GMARK_CSS_Status pass_refresh(GMARK_CSSOM_Transition_Tracker * t, flush_pass * p, size_t depth) {
  const size_t index = p->node[p->size - 1 - depth];
  if (!p->nodes[index].stale) {
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Status st = pass_compute(t, p, depth, AC_ANCESTOR);
  p->nodes[index].stale = false;
  css_core * core = css_document_core(t->document);
  if (core->cs && core->cs->call_init) {
    css_cq_call_forget_memo(&core->cs->call);   /* what a container query found may be of the style that was */
    css_cq_call_forget_memo(&core->cs->unit_call);
  }
  return st;
}

/// The after-change (TRACKER_NOW), starting or declared style of an element or pseudo-element, for the events of the tracker: from the chain the flush in progress holds, where the element is in it.
static GMARK_CSS_Status tracker_style(GMARK_CSSOM_Transition_Tracker * t, const void * element, const char * pseudo, size_t pseudo_length, tracker_style_kind kind,
    GMARK_CSS_Computed_Style ** out) {
  flush_pass * const p = t->pass;
  css_core * core = css_document_core(t->document);
  const size_t found = p ? pass_node_find(p, element) : 0;
  if (found) {
    const size_t depth = p->nodes[found - 1].depth;
    bool held = depth < p->depth && p->node[p->size - 1 - depth] == found - 1 && p->nodes[found - 1].style;
    /* the declared style is made from parents without animations. Theirs as they are serve, save where the parent is rendered only by an animation of a `display` it declares `none` or not, which
       an `inherit` of the element would take */
    if (held && kind == TRACKER_DECLARED && depth) {
      const GMARK_CSS_Computed_Style * parent = p->style[p->size - depth];
      held = parent && !style_is_not_rendered(core, parent);
    }
    if (held) {
      *out = NULL;
      GMARK_CSS_Status st = pass_refresh(t, p, depth);
      if (st != GMARK_CSS_OK) {
        return st;
      }
      if (kind == TRACKER_NOW && !pseudo_length) {
        *out = p->nodes[found - 1].style ? gmark_css_computed_retain(p->nodes[found - 1].style) : NULL;
        return GMARK_CSS_OK;
      }
      css_pass sub = pass_from(p, depth);
      const unsigned how = AC_IN_PASS | (kind == TRACKER_STARTING ? AC_STARTING : 0u);
      if (pseudo_length) {
        /* the element's style is made: the pseudo-element's alone is */
        core->no_animations = kind == TRACKER_DECLARED;
        st = after_change_style_from(t->document, element, pseudo, pseudo_length, how, NULL, &sub, 0, out);
        core->no_animations = false;
        pass_keep_content(p, depth);
        return st;
      }
      /* another style of the element from the same parents, leaving the pass's */
      GMARK_CSS_Computed_Style * const style = sub.style[0];
      GMARK_CSS_Computed_Style * const content = sub.content[0];
      sub.style[0] = sub.content[0] = NULL;
      core->no_animations = kind == TRACKER_DECLARED;
      st = after_change_style_from(t->document, element, NULL, 0, how, NULL, &sub, 1, out);
      core->no_animations = false;
      gmark_css_computed_free(sub.style[0]);
      gmark_css_computed_free(sub.content[0]);
      sub.style[0] = style;
      sub.content[0] = content;
      pass_keep_content(p, depth);
      return st;
    }
  }
  switch (kind) {
    case TRACKER_STARTING:
      return gmark_cssom_document_starting_style(t->document, element, pseudo_length ? pseudo : NULL, pseudo_length, out);
    case TRACKER_DECLARED:
      return css_document_declared_style(t->document, element, pseudo_length ? pseudo : NULL, pseudo_length, out);
    default:
      return gmark_cssom_document_after_change_style(t->document, element, pseudo_length ? pseudo : NULL, pseudo_length, out);
  }
}

/// The style change event of one element of the pass, its parent's done: node `index`, at which the pass's chain ends.
static GMARK_CSS_Status flush_node_event(GMARK_CSSOM_Transition_Tracker * t, css_core * core, size_t index) {
  flush_pass * const p = t->pass;
  const void * const element = p->nodes[index].element;
  const size_t depth = p->nodes[index].depth, parent = p->nodes[index].parent;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  bool hidden = false;   /* an element with `display: none` has no box, and neither has anything below it */
  if (parent) {
    st = pass_refresh(t, p, depth - 1);
    hidden = p->nodes[parent - 1].hidden;
  }
  const uint64_t version = t->version;
  if (st == GMARK_CSS_OK && !hidden && parent) {
    st = under_unrendered_slot(t, core, element, p->nodes[parent - 1].element, &hidden);
  }
  GMARK_CSS_Computed_Style * after = NULL;
  if (st == GMARK_CSS_OK && !hidden) {
    st = pass_compute(t, p, depth, 0u);
    after = st == GMARK_CSS_OK && p->nodes[index].style ? gmark_css_computed_retain(p->nodes[index].style) : NULL;
  }
  if (st == GMARK_CSS_OK && after) {
    p->nodes[index].flow = gmark_css_computed_flow(after);
    st = tracker_step(t, element, "", 0, "", 0, after);
    /* an after-change style with `display: none` is not rendered unless a transition of `display` (`allow-discrete`, Transitions 2) is holding the element: "Transitions and animations should not
       occur on display:none elements" (the pinned `display-none-no-animations.html`), but the element that fades out and then goes away is being rendered while it does */
    bool unrendered = st == GMARK_CSS_OK && style_is_not_rendered(core, after) && !entry_transitions_display(t, core, element, "", 0);
    if (unrendered) {
      /* the `display: none` may be the value of an animation of `display` at the moment (CSS Display 4: `display` animates from or to `none` and the element is rendered for the animation, which the page
         display-none-to-display-block-dont-cancel holds): only a `none` of the cascade is "not being rendered" */
      GMARK_CSS_Computed_Style * declared = NULL;
      st = tracker_style(t, element, NULL, 0, TRACKER_DECLARED, &declared);
      unrendered = st == GMARK_CSS_OK && (!declared || style_is_not_rendered(core, declared));
      gmark_css_computed_free(declared);
    }
    if (st == GMARK_CSS_OK && unrendered) {
      hidden = true;
      st = tracker_unrender(t, element, NULL, 0);
    }
  }
  else if (st == GMARK_CSS_OK) {
    /* an element that is not rendered: "Transitions and animations should not occur on display:none elements" (the pinned `display-none-no-animations.html`), and "implementations must also
       cancel any running transitions on elements that are no longer being rendered and remove transitions on them from the set of completed transitions" (Transitions 2); with no
       before-change style, since it has none when it is rendered again */
    hidden = true;
    st = tracker_unrender(t, element, NULL, 0);
  }
  gmark_css_computed_free(after);
  p->nodes[index].hidden = hidden;
  /* (an element the event gave an animation has a time for it from now on, and the version says so) */
  p->nodes[index].stale = p->nodes[index].style && t->version != version;
  return st;
}

/// Bring `element` and what is above it up to date, as far as the pass has not, and then the pseudo-element.
static GMARK_CSS_Status flush_target(GMARK_CSSOM_Transition_Tracker * tracker, css_core * core, const void * element, const char * pseudo, size_t pseudo_length) {
  flush_pass * const p = tracker->pass;
  /* up to the first element the pass has met: what is above it is done */
  const void ** path = NULL;
  size_t n = 0, cap = 0, above = 0;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  core->in_callback++;
  for (const void * e = element; e && st == GMARK_CSS_OK;) {
    above = pass_node_find(p, e);
    if (above) {
      break;
    }
    if (n == cap) {
      const size_t grown = cap ? cap * 2 : 16;
      const void ** bigger = gmark_allocator_realloc(&tracker->alloc, (void *)path, grown * sizeof *path);
      if (!bigger) {
        st = GMARK_CSS_E_OOM;
        break;
      }
      path = bigger;
      cap = grown;
    }
    if (n >= MAX_CHAIN) {
      st = GMARK_CSS_E_LIMIT_ELEMENTS;
      break;
    }
    path[n++] = e;
    const void * up = NULL;
    st = parent_of(core, e, &up);
    e = up;
  }
  core->in_callback--;
  if (st == GMARK_CSS_OK && above && p->nodes[above - 1].depth + n >= MAX_CHAIN) {
    st = GMARK_CSS_E_LIMIT_ELEMENTS;
  }
  if (st == GMARK_CSS_OK && above) {
    st = pass_chain_to(tracker, p, above - 1);
  }
  else {
    p->depth = 0;
  }
  while (st == GMARK_CSS_OK && n > 0) {
    size_t index = 0;
    st = pass_node_add(tracker, p, path[--n], above, &index);
    if (st == GMARK_CSS_OK) {
      st = pass_chain_to(tracker, p, index);
    }
    if (st == GMARK_CSS_OK) {
      above = index + 1;
      st = flush_node_event(tracker, core, index);
    }
  }
  gmark_allocator_free(&tracker->alloc, (void *)path);
  /* the originating element's flow and whether it has a box, for the pseudo-element */
  GMARK_CSS_Flow element_flow = {GMARK_CSS_WRITING_MODE_HORIZONTAL_TB, GMARK_CSS_DIRECTION_LTR, GMARK_CSS_TEXT_ORIENTATION_MIXED};
  bool hidden = false;
  if (st == GMARK_CSS_OK) {
    element_flow = p->nodes[above - 1].flow;
    hidden = p->nodes[above - 1].hidden;
  }
  if (st == GMARK_CSS_OK && pseudo && pseudo_length && gmark_cssom_transition_tracker_pseudo_possible(tracker, element, pseudo, pseudo_length)) {
    GMARK_CSS_Computed_Style * after = NULL;
    st = hidden ? GMARK_CSS_OK : tracker_style(tracker, element, pseudo, pseudo_length, TRACKER_NOW, &after);
    bool none = st == GMARK_CSS_OK && after && style_is_not_rendered(core, after);
    if (st == GMARK_CSS_OK && after && !none) {
      st = pseudo_not_generated(tracker, core, element, after, pseudo, pseudo_length, &none);
    }
    if (st == GMARK_CSS_OK && after) {
      GMARK_CSS_Selector_List * list = NULL;
      bool null_obj = false;
      st = parse_pseudo(core, pseudo, pseudo_length, true, &list, &null_obj);
      if (st == GMARK_CSS_OK && list) {
        const char * key;
        size_t kl;
        char buf[PSEUDO_KEY_BYTES];
        pseudo_key(list, &element_flow, buf, sizeof buf, &key, &kl);
        st = tracker_step(tracker, element, key, kl, pseudo, pseudo_length, after);
        if (st == GMARK_CSS_OK && none && !entry_transitions_display(tracker, core, element, key, kl)) {
          st = tracker_unrender(tracker, element, key, kl);
        }
      }
      gmark_css_selector_list_free(list);
    }
    else if (st == GMARK_CSS_OK) {
      /* a pseudo-element that is not generated is not being rendered */
      GMARK_CSS_Selector_List * list = NULL;
      bool null_obj = false;
      st = parse_pseudo(core, pseudo, pseudo_length, true, &list, &null_obj);
      if (st == GMARK_CSS_OK && list) {
        const char * key;
        size_t kl;
        char buf[PSEUDO_KEY_BYTES];
        pseudo_key(list, &element_flow, buf, sizeof buf, &key, &kl);
        st = tracker_unrender(tracker, element, key, kl);
      }
      gmark_css_selector_list_free(list);
    }
    gmark_css_computed_free(after);
  }
  return st;
}

GMARK_CSS_Status gmark_cssom_transition_tracker_flush_many(GMARK_CSSOM_Transition_Tracker * tracker, const GMARK_CSSOM_Flush_Target * targets, size_t count) {
  if (!tracker || (!targets && count)) {
    return GMARK_CSS_E_INVALID;
  }
  for (size_t i = 0; i < count; i++) {
    if (!targets[i].element || (!targets[i].pseudo && targets[i].pseudo_length)) {
      return GMARK_CSS_E_INVALID;
    }
  }
  css_core * core = css_document_core(tracker->document);
  if (!core->config.element_interface) {
    return GMARK_CSS_E_UNSUPPORTED;
  }
  if (!count) {
    return GMARK_CSS_OK;
  }
  css_cmps * cs = css_cmps_get(core);
  if (!cs) {
    return GMARK_CSS_E_OOM;
  }
  flush_pass pass;
  memset(&pass, 0, sizeof pass);
  flush_pass * const outer = tracker->pass;
  tracker->pass = &pass;
  /* nothing a read made is this pass's: it starts from nothing, and what it learns of the tree and the rules serves all of it */
  bool hook = false;
  const uint64_t tree = css_core_tree_version(core, &hook);
  bool cacheable = hook;
  const uint64_t time = timeline_version(core, &cacheable);
  core->computing++;
  core->in_callback++;
  sync_pair(core, cs, false, tree, time);
  core->in_callback--;
  read_end(core);
  GMARK_CSS_Status st = GMARK_CSS_OK;
  for (size_t i = 0; st == GMARK_CSS_OK && i < count; i++) {
    st = flush_target(tracker, core, targets[i].element, targets[i].pseudo, targets[i].pseudo_length);
  }
  tracker->pass = outer;
  for (size_t i = 0; i < pass.n; i++) {
    gmark_css_computed_free(pass.nodes[i].style);
    gmark_css_computed_free(pass.nodes[i].content);
  }
  gmark_allocator_free(&tracker->alloc, pass.nodes);
  gmark_allocator_free(&tracker->alloc, pass.slots);
  gmark_allocator_free(&tracker->alloc, (void *)pass.element);
  gmark_allocator_free(&tracker->alloc, pass.style);
  gmark_allocator_free(&tracker->alloc, pass.content);
  gmark_allocator_free(&tracker->alloc, pass.node);
  return st;
}

GMARK_CSS_Status gmark_cssom_transition_tracker_flush(GMARK_CSSOM_Transition_Tracker * tracker, const void * element, const char * pseudo, size_t pseudo_length) {
  const GMARK_CSSOM_Flush_Target target = {element, pseudo, pseudo_length};
  return gmark_cssom_transition_tracker_flush_many(tracker, &target, 1);
}

/* ---- the events of the tracker ------------------------------------------------------------------------------------------------------------------- */

struct GMARK_CSSOM_Transition_Events {
  GMARK_Allocator alloc;
  GMARK_CSS_Transition_Events * list;
  const void ** element;      ///< For each event.
  size_t * owner;             ///< For each event: the entry's index among the owners (below).
  size_t n, cap;
  char ** names;              ///< The `pseudoElement` of each owner (owned).
  size_t * name_lengths;
  size_t nowners;
};

void gmark_cssom_transition_events_free(GMARK_CSSOM_Transition_Events * events) {
  if (!events) {
    return;
  }
  for (size_t i = 0; i < events->nowners; i++) {
    gmark_allocator_free(&events->alloc, events->names[i]);
  }
  GMARK_Allocator a = events->alloc;
  gmark_css_transition_events_free(events->list);
  gmark_allocator_free(&a, events->element);
  gmark_allocator_free(&a, events->owner);
  gmark_allocator_free(&a, events->names);
  gmark_allocator_free(&a, events->name_lengths);
  gmark_allocator_free(&a, events);
}

size_t gmark_cssom_transition_events_count(const GMARK_CSSOM_Transition_Events * events) {
  return events ? events->n : 0;
}

bool gmark_cssom_transition_events_at(const GMARK_CSSOM_Transition_Events * events, size_t index, GMARK_CSSOM_Transition_Event * out) {
  if (!events || !out || index >= events->n || !gmark_css_transition_events_at(events->list, index, &out->event)) {
    return false;
  }
  out->element = events->element[index];
  out->pseudo_element = (GMARK_CSS_String){events->names[events->owner[index]], events->name_lengths[events->owner[index]]};
  return true;
}

/// The place of a pseudo-element among those of one element (Transitions 2, "Animation composite order"): the element, `::marker`, `::before`, any other by the codepoints of its name, `::after`.
static int pseudo_rank(const tracker_entry * e) {
  if (e->display_length == 0) {
    return 0;
  }
  /* a chain stands with the pseudo-element it starts from, after it (the shorter name sorts first, entry_after()) */
  size_t first = 0;
  while (first < e->display_length && e->display[first] == ':') {
    first++;
  }
  while (first < e->display_length && e->display[first] != ':') {
    first++;
  }
  static const char * const fixed[] = {"::marker", "::before", "::after"};
  static const int rank[] = {1, 2, 4};
  for (size_t k = 0; k < 3; k++) {
    const size_t n = strlen(fixed[k]);
    if (first == n) {
      size_t i = 0;
      while (i < n && (e->display[i] | 0x20) == (fixed[k][i] | 0x20)) {
        i++;
      }
      if (i == n) {
        return rank[k];
      }
    }
  }
  return 3;
}

static bool entry_after(const tracker_entry * a, const tracker_entry * b) {
  if (a->element_seq != b->element_seq) {
    return a->element_seq > b->element_seq;
  }
  const int ra = pseudo_rank(a), rb = pseudo_rank(b);
  if (ra != rb) {
    return ra > rb;
  }
  const size_t m = a->display_length < b->display_length ? a->display_length : b->display_length;
  const int c = m ? memcmp(a->display, b->display, m) : 0;
  return c ? c > 0 : a->display_length > b->display_length;
}

GMARK_CSS_Status gmark_cssom_transition_tracker_events(GMARK_CSSOM_Transition_Tracker * tracker, GMARK_CSSOM_Transition_Events ** out) {
  if (!tracker || !out) {
    return GMARK_CSS_E_INVALID;
  }
  *out = NULL;
  /* the entries that have something to report, in the composite order of their owners: by element (the order the tracker first saw it in: a flush brings an element's ancestors in before it), then
     the pseudo-element's place; the order of the elements is not the tree order of the document, which the library does not see, and a caller that needs it sorts the events by element */
  entry_compact(tracker);
  const size_t total = tracker->count + tracker->nretired;
  const tracker_entry ** order = gmark_allocator_calloc(&tracker->alloc, total ? total : 1, sizeof *order);
  if (!order) {
    return GMARK_CSS_E_OOM;
  }
  size_t m = 0, need_events = 0, need_names = 0;
  for (size_t i = 0; i < total; i++) {
    const tracker_entry * e = i < tracker->count ? &tracker->entries[i] : &tracker->retired[i - tracker->count];
    size_t ne, nb;
    gmark_css_transition_set_frame_bound(e->set, &ne, &nb);
    if (ne) {
      size_t j = m++;
      while (j > 0 && entry_after(order[j - 1], e)) {
        order[j] = order[j - 1];
        j--;
      }
      order[j] = e;
      need_events += ne;
      need_names += nb;
    }
  }
  GMARK_CSSOM_Transition_Events * ev = gmark_allocator_calloc(&tracker->alloc, 1, sizeof *ev);
  GMARK_CSS_Status st = ev ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
  if (ev) {
    ev->alloc = tracker->alloc;
    st = gmark_css_transition_events_new(&tracker->alloc, &ev->list);
  }
  if (st == GMARK_CSS_OK) {
    st = gmark_css_transition_events_reserve(ev->list, need_events, need_names);
  }
  if (st == GMARK_CSS_OK) {
    ev->element = gmark_allocator_calloc(&tracker->alloc, need_events ? need_events : 1, sizeof *ev->element);
    ev->owner = gmark_allocator_calloc(&tracker->alloc, need_events ? need_events : 1, sizeof *ev->owner);
    ev->names = gmark_allocator_calloc(&tracker->alloc, m ? m : 1, sizeof *ev->names);
    ev->name_lengths = gmark_allocator_calloc(&tracker->alloc, m ? m : 1, sizeof *ev->name_lengths);
    if (!ev->element || !ev->owner || !ev->names || !ev->name_lengths) {
      st = GMARK_CSS_E_OOM;
    }
  }
  /* what the sort by scheduled event time needs, so that nothing can fail once the sets have moved on */
  size_t * from = NULL;
  void * scratch = NULL;
  const void ** element2 = NULL;
  size_t * owner2 = NULL;
  if (st == GMARK_CSS_OK) {
    from = gmark_allocator_calloc(&tracker->alloc, need_events ? need_events : 1, sizeof *from);
    scratch = gmark_allocator_malloc(&tracker->alloc, css_transition_events_sort_bytes(need_events) + 1);
    element2 = gmark_allocator_calloc(&tracker->alloc, need_events ? need_events : 1, sizeof *element2);
    owner2 = gmark_allocator_calloc(&tracker->alloc, need_events ? need_events : 1, sizeof *owner2);
    if (!from || !scratch || !element2 || !owner2) {
      st = GMARK_CSS_E_OOM;
    }
  }
  for (size_t i = 0; i < m && st == GMARK_CSS_OK; i++) {
    ev->names[i] = gmark_allocator_malloc(&tracker->alloc, order[i]->display_length + 1);
    if (!ev->names[i]) {
      st = GMARK_CSS_E_OOM;
      break;
    }
    if (order[i]->display_length) {
      memcpy(ev->names[i], order[i]->display, order[i]->display_length);
    }
    ev->names[i][order[i]->display_length] = '\0';
    ev->name_lengths[i] = order[i]->display_length;
    ev->nowners = i + 1;
  }
  /* the Animations that hold transitions get the room for the notes and events a frame makes in them, so that no frame below can fail */
  for (size_t i = 0; i < m && st == GMARK_CSS_OK; i++) {
    st = gmark_css_transition_set_frame_reserve(order[i]->set);
  }
  /* everything is reserved: no frame below can fail, so the sets move on together or not at all */
  for (size_t i = 0; i < m && st == GMARK_CSS_OK; i++) {
    const size_t before = gmark_css_transition_events_count(ev->list);
    tracker_entry * e = (tracker_entry *)order[i];
    st = tracker->frame_pending ? gmark_css_transition_set_frame_pending(e->set, tracker->time_ms, ev->list) : gmark_css_transition_set_frame(e->set, tracker->time_ms, ev->list);
    for (size_t k = before; st == GMARK_CSS_OK && k < gmark_css_transition_events_count(ev->list); k++) {
      ev->element[k] = e->element;
      ev->owner[k] = i;
    }
  }
  gmark_allocator_free(&tracker->alloc, (void *)order);
  if (st == GMARK_CSS_OK) {
    /* "Perform a stable sort of the animation events ... Sort the events by their scheduled event time ... Within events with equal scheduled event times, sort by their composite order": the
       list is in composite order (the order of the owners, then of each set), and a stable sort by the time keeps it between equal ones */
    css_transition_events_sort_by_time(ev->list, from, scratch);
    const size_t made = gmark_css_transition_events_count(ev->list);
    for (size_t k = 0; k < made; k++) {
      element2[k] = ev->element[from[k]];
      owner2[k] = ev->owner[from[k]];
    }
    memcpy(ev->element, element2, made * sizeof *element2);
    memcpy(ev->owner, owner2, made * sizeof *owner2);
  }
  gmark_allocator_free(&tracker->alloc, from);
  gmark_allocator_free(&tracker->alloc, scratch);
  gmark_allocator_free(&tracker->alloc, (void *)element2);
  gmark_allocator_free(&tracker->alloc, owner2);
  if (st != GMARK_CSS_OK) {
    gmark_cssom_transition_events_free(ev);
    return st;
  }
  ev->n = gmark_css_transition_events_count(ev->list);
  ev->cap = need_events;
  /* a retired entry has told everything its transitions owed; one whose CSS animations still owe stays until they have told (css_tracker_animation_events()) */
  size_t kept = 0;
  for (size_t i = 0; i < tracker->nretired; i++) {
    size_t na, nab;
    gmark_anim_css_set_frame_bound(tracker->retired[i].anims, &na, &nab);
    if (na) {
      tracker->retired[kept++] = tracker->retired[i];
    }
    else {
      entry_release(tracker, &tracker->retired[i]);
    }
  }
  tracker->nretired = kept;
  *out = ev;
  return GMARK_CSS_OK;
}

/* ---- the animations of the tracker --------------------------------------------------------------------------------------------------------------- */

size_t css_tracker_entry_count(GMARK_CSSOM_Transition_Tracker * tracker) {
  if (!tracker) {
    return 0;
  }
  entry_compact(tracker);
  return tracker->count;
}

bool css_tracker_entry_at(const GMARK_CSSOM_Transition_Tracker * tracker, size_t index, css_tracker_entry_view * out) {
  if (!tracker || !out || index >= tracker->count || !tracker->entries[index].element) {
    return false;
  }
  const tracker_entry * e = &tracker->entries[index];
  out->element = e->element;
  out->pseudo = e->display;
  out->pseudo_length = e->display_length;
  out->pseudo_rank = pseudo_rank(e);
  out->element_seq = e->element_seq;
  out->transitions = e->set;
  out->animations = e->anims;
  return true;
}

size_t css_tracker_element_first(const GMARK_CSSOM_Transition_Tracker * tracker, const void * element) {
  return tracker ? entry_first(tracker, element) : 0;
}

size_t css_tracker_element_next(const GMARK_CSSOM_Transition_Tracker * tracker, size_t at) {
  return tracker && at && at <= tracker->count ? tracker->entries[at - 1].next : 0;
}

double css_tracker_time(const GMARK_CSSOM_Transition_Tracker * tracker) {
  return tracker ? tracker->time_ms : 0.0;
}

GMARK_CSS_Status css_tracker_context(GMARK_CSSOM_Transition_Tracker * tracker, const GMARK_CSS_Compute_Context ** ctx) {
  if (!tracker || !ctx) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = css_document_core(tracker->document);
  css_cmps * cs = css_cmps_get(core);
  if (!cs) {
    return GMARK_CSS_E_OOM;
  }
  const GMARK_CSS_Status st = ensure_context(core, cs);
  *ctx = st == GMARK_CSS_OK ? cs->ctx : NULL;
  return st;
}

GMARK_Anim_Status css_tracker_update_animation_timing(GMARK_CSSOM_Transition_Tracker * tracker, const GMARK_CSS_Registry * registry, uint64_t id, const GMARK_Anim_Optional_Timing * input, const char * easing,
    size_t easing_length) {
  if (!tracker) {
    return GMARK_ANIM_INVALID;
  }
  entry_compact(tracker);
  for (size_t i = 0; i < tracker->count; i++) {
    tracker_entry * e = &tracker->entries[i];
    for (size_t k = 0; k < gmark_anim_css_set_count(e->anims); k++) {
      GMARK_Anim_Css_Info info;
      if (gmark_anim_css_set_info(e->anims, k, tracker->time_ms, &info) == GMARK_CSS_OK && info.id == id) {
        return gmark_anim_css_set_update_timing(e->anims, registry, id, input, easing, easing_length);
      }
    }
  }
  return GMARK_ANIM_INVALID;
}

GMARK_CSS_Status css_tracker_bind_animation(GMARK_CSSOM_Transition_Tracker * tracker, uint64_t id, GMARK_Anim_Animation * animation, const void ** element, const char ** pseudo, size_t * pseudo_length) {
  if (!tracker) {
    return GMARK_CSS_E_INVALID;
  }
  entry_compact(tracker);
  for (size_t i = 0; i < tracker->count; i++) {
    tracker_entry * e = &tracker->entries[i];
    for (size_t k = 0; k < gmark_anim_css_set_count(e->anims); k++) {
      GMARK_Anim_Css_Info info;
      if (gmark_anim_css_set_info(e->anims, k, tracker->time_ms, &info) == GMARK_CSS_OK && info.id == id) {
        const GMARK_Anim_Status st = animation ? gmark_anim_css_set_bind(e->anims, id, animation, tracker->time_ms) : GMARK_ANIM_OK;
        if (st != GMARK_ANIM_OK) {
          return st == GMARK_ANIM_OOM ? GMARK_CSS_E_OOM : GMARK_CSS_E_INVALID;
        }
        *element = e->element;
        *pseudo = e->display;
        *pseudo_length = e->display_length;
        return GMARK_CSS_OK;
      }
    }
  }
  return GMARK_CSS_E_INVALID;
}

GMARK_CSS_Status css_tracker_bind_transition(GMARK_CSSOM_Transition_Tracker * tracker, uint64_t id, GMARK_Anim_Animation * animation, const void ** element, const char ** pseudo, size_t * pseudo_length) {
  if (!tracker) {
    return GMARK_CSS_E_INVALID;
  }
  entry_compact(tracker);
  for (size_t i = 0; i < tracker->count; i++) {
    tracker_entry * e = &tracker->entries[i];
    GMARK_CSS_Transition_Info info;
    for (size_t k = 0; gmark_css_transition_set_running_at(e->set, k, &info); k++) {
      if (info.id == id) {
        const GMARK_Anim_Status st = animation ? gmark_css_transition_set_bind(e->set, id, animation, tracker->time_ms) : GMARK_ANIM_OK;
        if (st != GMARK_ANIM_OK) {
          return st == GMARK_ANIM_OOM ? GMARK_CSS_E_OOM : GMARK_CSS_E_INVALID;
        }
        *element = e->element;
        *pseudo = e->display;
        *pseudo_length = e->display_length;
        return GMARK_CSS_OK;
      }
    }
  }
  return GMARK_CSS_E_INVALID;
}

GMARK_CSS_Status css_tracker_replace(GMARK_CSSOM_Transition_Tracker * tracker, bool transition, uint64_t id, bool has_effect) {
  if (!tracker) {
    return GMARK_CSS_E_INVALID;
  }
  entry_compact(tracker);
  for (size_t i = 0; i < tracker->count; i++) {
    tracker_entry * e = &tracker->entries[i];
    const GMARK_Anim_Status st = transition ? gmark_css_transition_set_replace(e->set, id) : gmark_anim_css_set_replace(e->anims, id, has_effect);
    if (st == GMARK_ANIM_OK) {
      css_tracker_touch(tracker);
      return GMARK_CSS_OK;
    }
  }
  return GMARK_CSS_E_INVALID;
}

void css_tracker_detach_transition(GMARK_CSSOM_Transition_Tracker * tracker, uint64_t id) {
  if (tracker) {
    entry_compact(tracker);
  }
  for (size_t i = 0; tracker && i < tracker->count; i++) {
    gmark_css_transition_set_detach(tracker->entries[i].set, id, tracker->time_ms);
  }
}

void css_tracker_detach_animation(GMARK_CSSOM_Transition_Tracker * tracker, uint64_t id) {
  if (tracker) {
    entry_compact(tracker);
  }
  for (size_t i = 0; tracker && i < tracker->count; i++) {
    gmark_anim_css_set_detach(tracker->entries[i].anims, id);
  }
}

/// What the tracker reads of an effect's animation for the sampler of a style: the Animation of its record, when the animation is on a progress-based timeline.
static bool css_tracker_progress(GMARK_CSSOM_Transition_Tracker * tracker, const void * element, const GMARK_CSS_Selector_List * pseudo, const GMARK_CSS_Anim_Effect * effect, GMARK_CSS_Anim_Progress * out) {
  const char * key;
  size_t kl;
  char buf[PSEUDO_KEY_BYTES];
  const GMARK_CSS_Flow flow = pseudo ? origin_flow(tracker, element) : (GMARK_CSS_Flow){GMARK_CSS_WRITING_MODE_HORIZONTAL_TB, GMARK_CSS_DIRECTION_LTR, GMARK_CSS_TEXT_ORIENTATION_MIXED};
  pseudo_key(pseudo, &flow, buf, sizeof buf, &key, &kl);
  const tracker_entry * e = entry_find(tracker, element, key, kl);
  return e && gmark_anim_css_set_progress(e->anims, &effect->name, effect->index, out);
}

/// Measure the timelines of every animation of the tracker that is on a progress-based one (the half of the frame that can fail): the measures wait in the sets for the frame, or for gmark_cssom_transition_tracker_update_timelines().
static GMARK_CSS_Status tracker_measure_all(GMARK_CSSOM_Transition_Tracker * t) {
  entry_compact(t);
  for (size_t i = 0; i < t->count; i++) {
    tracker_entry * e = &t->entries[i];
    if (!gmark_anim_css_set_progress_count(e->anims)) {
      continue;
    }
    tracker_measure mc = {t, e->element, e->display_length ? e->display : NULL, e->display_length};
    gmark_anim_css_set_host(e->anims, tracker_measure_fn, &mc);
    const GMARK_CSS_Status st = gmark_anim_css_set_measure(e->anims);
    gmark_anim_css_set_host(e->anims, NULL, NULL);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_transition_tracker_update_timelines(GMARK_CSSOM_Transition_Tracker * tracker) {
  if (!tracker) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_CSS_Status st = tracker_measure_all(tracker);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  size_t applied = 0;
  entry_compact(tracker);   /* a measure may have forgotten */
  for (size_t i = 0; i < tracker->count; i++) {
    applied += gmark_anim_css_set_apply_timelines(tracker->entries[i].anims);
  }
  if (applied) {
    tracker->version++;
  }
  return GMARK_CSS_OK;
}

GMARK_Anim_Animation * css_tracker_peek_animation(GMARK_CSSOM_Transition_Tracker * tracker, uint64_t id) {
  if (tracker) {
    entry_compact(tracker);
  }
  for (size_t i = 0; tracker && i < tracker->count; i++) {
    GMARK_Anim_Animation * a = gmark_anim_css_set_peek(tracker->entries[i].anims, id);
    if (a) {
      return a;
    }
  }
  return NULL;
}

bool css_tracker_adopt_animation(GMARK_CSSOM_Transition_Tracker * tracker, uint64_t id) {
  if (tracker) {
    entry_compact(tracker);
  }
  for (size_t i = 0; tracker && i < tracker->count; i++) {
    if (gmark_anim_css_set_adopt(tracker->entries[i].anims, id)) {
      return true;
    }
  }
  return false;
}

GMARK_CSS_Status css_tracker_animation_events(GMARK_CSSOM_Transition_Tracker * tracker, GMARK_Anim_Events ** out) {
  if (!tracker || !out) {
    return GMARK_CSS_E_INVALID;
  }
  *out = NULL;
  /* "Frame Calculation Details": the timelines are measured first (they can fail, and the frame must not), and the frame of each set applies what was measured before it runs the pending tasks */
  {
    const GMARK_CSS_Status ms = tracker_measure_all(tracker);
    if (ms != GMARK_CSS_OK) {
      return ms;
    }
  }
  /* the entries that have something to report, in the order of the transitions' events: by element (the order the tracker first saw it in), then the pseudo-element's place */
  entry_compact(tracker);
  const size_t total = tracker->count + tracker->nretired;
  const tracker_entry ** order = gmark_allocator_calloc(&tracker->alloc, total ? total : 1, sizeof *order);
  if (!order) {
    return GMARK_CSS_E_OOM;
  }
  size_t m = 0, need_events = 0, need_names = 0, widest = 0, widest_names = 0;
  for (size_t i = 0; i < total; i++) {
    const tracker_entry * e = i < tracker->count ? &tracker->entries[i] : &tracker->retired[i - tracker->count];
    size_t ne, nb;
    gmark_anim_css_set_frame_bound(e->anims, &ne, &nb);
    if (ne) {
      size_t j = m++;
      while (j > 0 && entry_after(order[j - 1], e)) {
        order[j] = order[j - 1];
        j--;
      }
      order[j] = e;
      need_events += ne;
      need_names += nb + ne * e->display_length;
      widest = ne > widest ? ne : widest;
      widest_names = nb > widest_names ? nb : widest_names;
    }
  }
  GMARK_Anim_Events * ev = NULL;
  GMARK_Anim_Events * tmp = NULL;
  GMARK_CSS_Status st = gmark_anim_events_new(&tracker->alloc, &ev) == GMARK_ANIM_OK ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
  if (st == GMARK_CSS_OK) {
    st = gmark_anim_events_new(&tracker->alloc, &tmp) == GMARK_ANIM_OK ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
  }
  if (st == GMARK_CSS_OK) {
    st = gmark_anim_events_reserve(ev, need_events, need_names) == GMARK_ANIM_OK && gmark_anim_events_reserve(tmp, widest, widest_names) == GMARK_ANIM_OK ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
  }
  /* everything is reserved: no frame below can fail, so the sets move on together or not at all */
  for (size_t i = 0; i < m && st == GMARK_CSS_OK; i++) {
    tracker_entry * e = (tracker_entry *)order[i];
    gmark_anim_events_clear(tmp);
    st = gmark_anim_css_set_frame(e->anims, tracker->time_ms, tmp);
    for (size_t k = 0; st == GMARK_CSS_OK && k < gmark_anim_events_count(tmp); k++) {
      GMARK_Anim_Event event;
      (void)gmark_anim_events_at(tmp, k, &event);
      event.element = e->element;
      event.pseudo_element = (GMARK_CSS_String){e->display, e->display_length};
      (void)gmark_anim_events_append(ev, &event);
    }
  }
  gmark_allocator_free(&tracker->alloc, (void *)order);
  gmark_anim_events_free(tmp);
  if (st != GMARK_CSS_OK) {
    gmark_anim_events_free(ev);
    return st;
  }
  /* a retired entry whose transitions have told everything, and whose animations now have, is released */
  size_t kept = 0;
  for (size_t i = 0; i < tracker->nretired; i++) {
    size_t ne, nb;
    gmark_css_transition_set_frame_bound(tracker->retired[i].set, &ne, &nb);
    if (ne) {
      tracker->retired[kept++] = tracker->retired[i];
    }
    else {
      entry_release(tracker, &tracker->retired[i]);
    }
  }
  tracker->nretired = kept;
  if (m) {
    tracker->version++;
  }
  *out = ev;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_transition_tracker_animation_time(GMARK_CSSOM_Transition_Tracker * tracker, const void * element, const GMARK_CSS_Selector_List * pseudo,
    const GMARK_CSS_Anim_Effect * effect, double * time_ms, bool * known) {
  if (!tracker || !effect || !time_ms || !known) {
    return GMARK_CSS_E_INVALID;
  }
  *known = false;
  const char * key;
  size_t kl;
  char buf[PSEUDO_KEY_BYTES];
  const GMARK_CSS_Flow flow = pseudo ? origin_flow(tracker, element) : (GMARK_CSS_Flow){GMARK_CSS_WRITING_MODE_HORIZONTAL_TB, GMARK_CSS_DIRECTION_LTR, GMARK_CSS_TEXT_ORIENTATION_MIXED};
  pseudo_key(pseudo, &flow, buf, sizeof buf, &key, &kl);
  const tracker_entry * e = entry_find(tracker, element, key, kl);
  double ms = 0;
  if (e && gmark_anim_css_set_current_time(e->anims, &effect->name, effect->index, tracker->time_ms, &ms)) {
    *time_ms = ms;
    *known = true;
  }
  return GMARK_CSS_OK;
}

static GMARK_CSSOM_Decl * require_computed(GMARK_CSSOM_Decl * decl) {
  return decl && decl->owner_kind == GMARK_CSSOM_DECL_COMPUTED && decl->comp ? decl : NULL;
}

/// Whether the shorthand maps to the longhand, through the shorthands among its longhands.
static bool shorthand_holds(const GMARK_CSS_Registry * reg, GMARK_CSS_Property_Id shorthand, GMARK_CSS_Property_Id longhand) {
  GMARK_CSS_Property_Id stack[128];
  size_t top = 0;
  stack[top++] = shorthand;
  while (top) {
    const GMARK_CSS_Property_Id sh = stack[--top];
    for (size_t i = 0;; i++) {
      const GMARK_CSS_Property_Id lh = gmark_css_registry_longhand(reg, sh, i);
      if (!lh) {
        break;
      }
      if (lh == longhand) {
        return true;
      }
      GMARK_CSS_Property_Info li;
      if (gmark_css_registry_property_info(reg, lh, &li) && (li.flags & GMARK_CSS_PROP_SHORTHAND) && top < sizeof stack / sizeof *stack) {
        stack[top++] = lh;
      }
    }
  }
  return false;
}

GMARK_CSS_Status css_computed_refusal(GMARK_CSSOM_Decl * decl, GMARK_CSS_Property_Id id) {
  if (decl->owner_kind != GMARK_CSSOM_DECL_COMPUTED || !decl->comp || !decl->comp->nrefused || !id) {
    return GMARK_CSS_OK;
  }
  css_core * core = decl->obj.core;
  const css_comp * c = decl->comp;
  const GMARK_CSS_Property_Id target = gmark_css_registry_resolve_alias(core->registry, id);
  for (size_t i = 0; i < c->nrefused; i++) {
    if (c->refused[i].id == target || shorthand_holds(core->registry, target, c->refused[i].id)) {
      css_computed_note_failure(core, c->refused[i].status, c->refused[i].callback, strlen(c->refused[i].callback), c->refused[i].id);
      return c->refused[i].status;
    }
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_computed_is_empty(GMARK_CSSOM_Decl * decl, bool * empty) {
  if (!require_computed(decl) || !empty) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_CSS_Status st = css_computed_refresh(decl);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  *empty = decl->comp->empty || gmark_css_block_count(decl->block) == 0;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_computed_origin(GMARK_CSSOM_Decl * decl, const char * name, size_t length, GMARK_CSSOM_Origin * origin, bool * found) {
  if (!require_computed(decl) || !origin || !found || (!name && length)) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Status st = css_computed_refresh(decl);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  css_core * core = decl->obj.core;
  *origin = GMARK_CSSOM_ORIGIN_COMPUTED;
  *found = false;
  GMARK_CSS_Declaration_Item probe;
  const css_comp * c = decl->comp;
  const GMARK_CSS_Property_Id id = gmark_css_registry_find_property(core->registry, name, length);
  if (!id) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Property_Info info;
  if (!gmark_css_registry_property_info(core->registry, id, &info)) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Property_Id target = info.flags & GMARK_CSS_PROP_ALIAS ? info.alias_of : id;
  if (!(info.flags & GMARK_CSS_PROP_CUSTOM)) {
    st = css_computed_refusal(decl, target);   /* a value that was not made has no origin */
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  if (info.flags & GMARK_CSS_PROP_CUSTOM) {
    *found = gmark_css_block_find(decl->block, 0, name, length, &probe);
    for (const char * u = c->untimed_custom; *found && u && *u; u += strlen(u) + 1) {
      if (strlen(u) == length && memcmp(u, name, length) == 0) {
        *origin = GMARK_CSSOM_ORIGIN_ABSENT_TIMELINE;
      }
    }
    return GMARK_CSS_OK;
  }
  if (!gmark_css_registry_property_info(core->registry, target, &info)) {
    return GMARK_CSS_OK;
  }
  if (!(info.flags & GMARK_CSS_PROP_SHORTHAND)) {
    *found = gmark_css_block_find(decl->block, target, NULL, 0, &probe);
    if (*found && target < c->norigins) {
      *origin = (GMARK_CSSOM_Origin)c->origins[target];
    }
    return GMARK_CSS_OK;
  }
  /* a shorthand: the strongest of its longhands (nested shorthands are walked through an explicit stack) */
  bool any = false;
  GMARK_CSS_Property_Id stack[128];
  size_t top = 0;
  stack[top++] = target;
  while (top) {
    const GMARK_CSS_Property_Id sh = stack[--top];
    for (size_t i = 0;; i++) {
      const GMARK_CSS_Property_Id lh = gmark_css_registry_longhand(core->registry, sh, i);
      if (!lh) {
        break;
      }
      GMARK_CSS_Property_Info li;
      if (!gmark_css_registry_property_info(core->registry, lh, &li)) {
        continue;
      }
      if (li.flags & GMARK_CSS_PROP_SHORTHAND) {
        if (top < sizeof stack / sizeof *stack) {
          stack[top++] = lh;
        }
        continue;
      }
      if (!gmark_css_block_find(decl->block, lh, NULL, 0, &probe)) {
        continue;
      }
      any = true;
      if (lh < c->norigins) {
        const GMARK_CSSOM_Origin o = (GMARK_CSSOM_Origin)c->origins[lh];
        if (o == GMARK_CSSOM_ORIGIN_USED || ((o == GMARK_CSSOM_ORIGIN_ABSENT_LAYOUT || o == GMARK_CSSOM_ORIGIN_ABSENT_TIMELINE) && *origin == GMARK_CSSOM_ORIGIN_COMPUTED)) {
          *origin = o;
        }
      }
    }
  }
  *found = any;
  return GMARK_CSS_OK;
}

/* ---- the container interface --------------------------------------------------------------------------------------------------------------------------- */

static const GMARK_CSS_Computed_Style * container_computed_style(void * user, GMARK_CSS_Element_Handle element, GMARK_CSS_Container_Pseudo pseudo) {
  return unit_container_style(css_document_core((GMARK_CSSOM_Document *)user), element, pseudo);
}

GMARK_CSS_Status gmark_cssom_document_track_container_reads(GMARK_CSSOM_Document * document, bool track) {
  if (!document) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  if (core->computing) {
    return GMARK_CSS_E_REENTRANT;
  }
  css_cmps * cs = css_cmps_get(core);
  if (!cs) {
    return GMARK_CSS_E_OOM;
  }
  if (!cs->call_init) {
    gmark_css_condition_call_init(&cs->call);
    gmark_css_condition_call_init(&cs->unit_call);
    cs->call_init = true;
  }
  /* off first, so that on is an empty report */
  GMARK_CSS_Status st = gmark_css_condition_call_track_reads(core->conditions, &cs->call, false);
  if (st == GMARK_CSS_OK && track) {
    st = gmark_css_condition_call_track_reads(core->conditions, &cs->call, true);
    /* a style that is kept was computed unseen: every one is made again */
    cache_clear(core, cs);
    cs->pair_valid = false;
    cs->report_epoch++;
  }
  /* one line for an element, whichever of its pseudo-elements read: the pseudo-element a read of the document computes is not an identity the caller has */
  if (st == GMARK_CSS_OK && track) {
    cs->call.internal->merge_pseudo = true;
  }
  return st;
}

GMARK_CSS_Status gmark_cssom_document_container_reads(const GMARK_CSSOM_Document * document, const GMARK_CSS_Condition_Call ** out) {
  if (!document || !out) {
    return GMARK_CSS_E_INVALID;
  }
  const css_core * core = css_document_core_const(document);
  if (!core->cs || !core->cs->call_init || !core->cs->call.internal || !core->cs->call.internal->track) {
    return GMARK_CSS_E_INVALID;
  }
  *out = &core->cs->call;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_document_container_interface(GMARK_CSSOM_Document * document, GMARK_CSS_Container_Interface * out) {
  if (!document || !out) {
    return GMARK_CSS_E_INVALID;
  }
  memset(out, 0, sizeof *out);
  out->size = sizeof *out;
  out->user = document;
  out->computed_style = container_computed_style;
  css_core * core = css_document_core(document);
  css_cmps * cs = css_cmps_get(core);
  /* the context the document computes in: the caller's, else the one it makes (a style query computes the queried value in the context that made the container's style) */
  if (cs) {
    const GMARK_CSS_Rule_Index * index = NULL;
    GMARK_CSS_Status st = css_index_current(core, &index);   /* the registrations of the `@property` rules are current with it */
    if (st == GMARK_CSS_OK) {
      st = ensure_context(core, cs);
    }
    if (st == GMARK_CSS_OK && cs->own && cs->ctx == cs->own && !cs->own_exported) {
      /* the context is handed out: a later replacement keeps it, and the room for that is reserved now so that it cannot fail then */
      if (cs->nretired == cs->retired_cap) {
        const size_t grown = cs->retired_cap ? cs->retired_cap * 2 : 4;
        css_retired * bigger = gmark_allocator_realloc(&core->alloc, cs->retired, grown * sizeof *bigger);
        if (!bigger) {
          st = GMARK_CSS_E_OOM;
        }
        else {
          cs->retired = bigger;
          cs->retired_cap = grown;
        }
      }
      cs->own_exported = st == GMARK_CSS_OK;
    }
    if (st != GMARK_CSS_OK) {
      memset(out, 0, sizeof *out);
      return st;
    }
    out->compute_context = cs->ctx;
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_document_property_rules(GMARK_CSSOM_Document * document, const GMARK_CSS_At_Property_Set ** set, bool * applied) {
  if (!document || !set) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  const GMARK_CSS_Rule_Index * index = NULL;
  const GMARK_CSS_Status st = css_index_current(core, &index);   /* the set is current with the index */
  if (st != GMARK_CSS_OK) {
    return st;
  }
  *set = core->props;
  if (applied) {
    *applied = core->config.compute_context == NULL;
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_document_function_rules(GMARK_CSSOM_Document * document, const GMARK_CSS_Function_Set ** set, bool * applied) {
  if (!document || !set) {
    return GMARK_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  const GMARK_CSS_Rule_Index * index = NULL;
  const GMARK_CSS_Status st = css_index_current(core, &index);   /* the set is current with the index */
  if (st != GMARK_CSS_OK) {
    return st;
  }
  *set = core->fns;
  if (applied) {
    *applied = core->config.compute_context == NULL;
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_document_counter_style(GMARK_CSSOM_Document * document, const char * name, size_t length, uint32_t context, const GMARK_CSS_Counter_Style ** out,
    uint64_t * version) {
  if (!document || !name || !out) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_CSS_Atrule_Set * set = NULL;
  const GMARK_CSS_Status st = css_index_counter_styles(css_document_core(document), context, &set, version);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  *out = set ? gmark_css_atrule_set_counter_style(set, name, length) : gmark_css_counter_style_predefined(name, length);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_cssom_document_resource_rules(GMARK_CSSOM_Document * document, uint32_t context, const GMARK_CSS_Atrule_Set ** set, uint64_t * version) {
  if (!document || !set) {
    return GMARK_CSS_E_INVALID;
  }
  return css_index_resources(css_document_core(document), context, set, version);
}
