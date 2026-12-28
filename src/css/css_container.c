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
 * Container queries (css_container.h): the container info of a computed style, the query container of an element (a walk up the flat-tree ancestors, memoized
 * in the caller's call context so that a tree of n elements costs O(n) steps for each distinct request), and the evaluation of the size, scroll-state and
 * anchored features against the container. The style features are css_container_style.c.
 */

#include <ghoti.io/markup/css/css_condition.h>
#include <ghoti.io/markup/css/css_container.h>
#include <ghoti.io/markup/css/css_logical.h>
#include <ghoti.io/markup/css/css_serialize.h>
#include <ghoti.io/markup/css/css_value.h>

#include <string.h>

#include "css_cascade_internal.h"
#include "css_compute_internal.h"
#include "css_container_internal.h"
#include "css_container_reads.h"
#include "css_cq_unit.h"
#include "css_element_internal.h"
#include "css_readings.h"
#include "css_registry_internal.h"

/* ---- the info of a computed style ----------------------------------------------------------------------------- */

static bool kw_is(const GMARK_CSS_String * s, const char * lit) {
  const size_t n = strlen(lit);
  if (s->length != n) {
    return false;
  }
  for (size_t i = 0; i < n; i++) {
    unsigned char a = (unsigned char)s->data[i];
    if (a >= 'A' && a <= 'Z') {
      a = (unsigned char)(a + 32);
    }
    if (a != (unsigned char)lit[i]) {
      return false;
    }
  }
  return true;
}

GMARK_CSS_Status gmark_css_container_info(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Container_Info * info) {
  if (!style || !info) {
    return GMARK_CSS_E_INVALID;
  }
  memset(info, 0, sizeof *info);
  info->style = style;
  /* By id, not by name: this is asked of every element's style, more than once. */
  static GCU_Atomic_Int type_id, name_id;
  const GMARK_CSS_Value_Set * set = NULL;
  const GMARK_CSS_Property_Id type = css_registry_find_builtin(style->cc->registry, "container-type", 14, &type_id);
  GMARK_CSS_Status st = type ? gmark_css_computed_get(style, type, &set, NULL) : GMARK_CSS_E_INVALID;
  if (st != GMARK_CSS_OK) {
    return st == GMARK_CSS_E_INVALID ? GMARK_CSS_E_UNSUPPORTED : st;
  }
  const GMARK_CSS_Value * root = gmark_css_value_set_root(set);
  if (root) {
    const GMARK_CSS_Value * items = root->kind == GMARK_CSS_VAL_LIST ? root->children : root;
    const size_t n = root->kind == GMARK_CSS_VAL_LIST ? root->child_count : 1;
    for (size_t i = 0; i < n; i++) {
      if (items[i].kind != GMARK_CSS_VAL_KEYWORD) {
        continue;
      }
      if (kw_is(&items[i].text, "size")) {
        info->types |= GMARK_CSS_CONTAINER_TYPE_SIZE;
      }
      else if (kw_is(&items[i].text, "inline-size")) {
        info->types |= GMARK_CSS_CONTAINER_TYPE_INLINE_SIZE;
      }
      else if (kw_is(&items[i].text, "scroll-state")) {
        info->types |= GMARK_CSS_CONTAINER_TYPE_SCROLL_STATE;
      }
      else if (kw_is(&items[i].text, "anchored")) {
        info->types |= GMARK_CSS_CONTAINER_TYPE_ANCHORED;
      }
    }
  }
  set = NULL;
  const GMARK_CSS_Property_Id names = css_registry_find_builtin(style->cc->registry, "container-name", 14, &name_id);
  st = names ? gmark_css_computed_get(style, names, &set, NULL) : GMARK_CSS_E_INVALID;
  if (st != GMARK_CSS_OK) {
    return st == GMARK_CSS_E_INVALID ? GMARK_CSS_E_UNSUPPORTED : st;
  }
  root = gmark_css_value_set_root(set);
  if (root) {
    if (root->kind == GMARK_CSS_VAL_LIST) {
      info->name_count = root->child_count;
    }
    else if (root->kind == GMARK_CSS_VAL_CUSTOM_IDENT) {
      info->name_count = 1;
    }
  }
  return GMARK_CSS_OK;
}

bool gmark_css_container_info_name(const GMARK_CSS_Container_Info * info, size_t index, GMARK_CSS_String * name) {
  if (!info || !info->style || index >= info->name_count) {
    return false;
  }
  const GMARK_CSS_Value_Set * set = NULL;
  if (gmark_css_computed_get_by_name(info->style, "container-name", 14, &set, NULL) != GMARK_CSS_OK) {
    return false;
  }
  const GMARK_CSS_Value * root = gmark_css_value_set_root(set);
  if (!root) {
    return false;
  }
  const GMARK_CSS_Value * v = root->kind == GMARK_CSS_VAL_LIST ? &root->children[index] : root;
  if (name) {
    *name = v->text;
  }
  return true;
}

/* ---- the parsed list ---------------------------------------------------------------------------------------------- */

size_t gmark_css_container_query_count(const GMARK_CSS_Container_Query * q) {
  return q ? q->in.root_count : 0;
}

const char * gmark_css_container_query_name(const GMARK_CSS_Container_Query * q, size_t index, size_t * length) {
  if (!q || index >= q->in.root_count) {
    return NULL;
  }
  const mq_node * n = &q->in.nodes[q->in.roots[index]];
  if (length) {
    *length = n->text_length;
  }
  return n->text;
}

uint32_t gmark_css_container_query_kinds(const GMARK_CSS_Container_Query * q, size_t index) {
  if (!q || index >= q->in.root_count) {
    return 0;
  }
  return q->in.nodes[q->in.roots[index]].bits & (MQC_SIZE | MQC_STYLE | MQC_SCROLL | MQC_ANCHORED | MQC_UNKNOWN);   /* the axis bits are the evaluator's, not part of the contract */
}

/* ---- the call's tables -------------------------------------------------------------------------------------------- */

static size_t phash(const void * a, uint32_t b) {
  uint64_t h = (uint64_t)(uintptr_t)a * 0x9e3779b97f4a7c15ull ^ ((uint64_t)b + 1) * 0xc2b2ae3d27d4eb4full;
  h ^= h >> 31;
  h *= 0xff51afd7ed558ccdull;
  h ^= h >> 29;
  return (size_t)h;
}

static void free_request_names(struct GMARK_CSS_Condition_Call_Internal * ci) {
  for (size_t i = 0; i < ci->nreq; i++) {
    gmark_allocator_free(&ci->alloc, ci->reqs[i].name);
    ci->reqs[i].name = NULL;
  }
}

void css_cq_call_free(struct GMARK_CSS_Condition_Call_Internal * ci) {
  if (!ci) {
    return;
  }
  free_request_names(ci);
  gmark_allocator_free(&ci->alloc, ci->reqs);
  gmark_allocator_free(&ci->alloc, ci->cache);
  gmark_allocator_free(&ci->alloc, ci->results);
  gmark_allocator_free(&ci->alloc, (void *)ci->path);
  css_cq_reads_free(ci);
  css_cq_style_free(ci);
  ci->reqs = NULL;
  ci->cache = NULL;
  ci->results = NULL;
  ci->path = NULL;
  ci->nreq = ci->capreq = ci->cache_used = ci->cache_cap = ci->results_used = ci->results_cap = ci->path_cap = 0;
}

static void forget_memo(GMARK_CSS_Condition_Call * call);

void gmark_css_condition_call_reset(GMARK_CSS_Condition_Call * call) {
  if (!call || !call->internal) {
    return;
  }
  forget_memo(call);
  css_cq_reads_clear(call->internal);
}

void css_cq_call_forget_memo(GMARK_CSS_Condition_Call * call) {
  if (call && call->internal) {
    forget_memo(call);
    call->internal->nside = 0; /* the side reads belong to the answers that were just forgotten */
  }
}

static void forget_memo(GMARK_CSS_Condition_Call * call) {
  if (!call || !call->internal) {
    return;
  }
  struct GMARK_CSS_Condition_Call_Internal * ci = call->internal;
  if (ci->cache) {
    memset(ci->cache, 0, ci->cache_cap * sizeof *ci->cache);
  }
  ci->cache_used = 0;
  if (ci->results) {
    memset(ci->results, 0, ci->results_cap * sizeof *ci->results);
  }
  ci->results_used = 0;
  free_request_names(ci);
  ci->nreq = 0;
  if (ci->memo) {
    memset(ci->memo, 0, ci->memo_n);
  }
  css_cq_style_reset(ci);
}

static GMARK_CSS_Status cache_grow(struct GMARK_CSS_Condition_Call_Internal * ci) {
  const size_t ncap = ci->cache_cap ? ci->cache_cap * 2 : 256;
  cq_cache_entry * n = gmark_allocator_calloc(&ci->alloc, ncap, sizeof *n);
  if (!n) {
    return GMARK_CSS_E_OOM;
  }
  for (size_t i = 0; i < ci->cache_cap; i++) {
    const cq_cache_entry * e = &ci->cache[i];
    if (e->request) {
      size_t j = phash(e->element, e->request) & (ncap - 1);
      while (n[j].request) {
        j = (j + 1) & (ncap - 1);
      }
      n[j] = *e;
    }
  }
  gmark_allocator_free(&ci->alloc, ci->cache);
  ci->cache = n;
  ci->cache_cap = ncap;
  return GMARK_CSS_OK;
}

static const cq_cache_entry * cache_get(const struct GMARK_CSS_Condition_Call_Internal * ci, const void * element, uint32_t request) {
  if (!ci->cache_cap) {
    return NULL;
  }
  for (size_t j = phash(element, request) & (ci->cache_cap - 1);; j = (j + 1) & (ci->cache_cap - 1)) {
    const cq_cache_entry * e = &ci->cache[j];
    if (!e->request) {
      return NULL;
    }
    if (e->element == element && e->request == request) {
      return e;
    }
  }
}

static GMARK_CSS_Status cache_put(struct GMARK_CSS_Condition_Call_Internal * ci, const void * element, uint32_t request, const void * container, uint8_t pseudo) {
  if ((ci->cache_used + 1) * 2 > ci->cache_cap) {
    const GMARK_CSS_Status st = cache_grow(ci);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  size_t j = phash(element, request) & (ci->cache_cap - 1);
  while (ci->cache[j].request) {
    if (ci->cache[j].element == element && ci->cache[j].request == request) {
      ci->cache[j].container = container;
      ci->cache[j].pseudo = pseudo;
      return GMARK_CSS_OK;
    }
    j = (j + 1) & (ci->cache_cap - 1);
  }
  ci->cache[j] = (cq_cache_entry){element, request, container, pseudo};
  ci->cache_used++;
  return GMARK_CSS_OK;
}

static size_t rhash(const void * container, uint8_t pseudo, size_t serial, uint32_t root, uint32_t tree) {
  return phash(container, (uint32_t)((uint64_t)serial * 0x9e3779b1u) ^ (uint32_t)((uint64_t)serial >> 32) ^ (root * 0x85ebca6bu) ^ ((uint32_t)pseudo * 0xc2b2ae35u) ^ (tree * 0x27d4eb2fu));
}

static GMARK_CSS_Status results_grow(struct GMARK_CSS_Condition_Call_Internal * ci) {
  const size_t ncap = ci->results_cap ? ci->results_cap * 2 : 256;
  cq_result_entry * n = gmark_allocator_calloc(&ci->alloc, ncap, sizeof *n);
  if (!n) {
    return GMARK_CSS_E_OOM;
  }
  for (size_t i = 0; i < ci->results_cap; i++) {
    const cq_result_entry * e = &ci->results[i];
    if (e->serial) {
      size_t j = rhash(e->container, e->pseudo, e->serial, e->root, e->tree) & (ncap - 1);
      while (n[j].serial) {
        j = (j + 1) & (ncap - 1);
      }
      n[j] = *e;
    }
  }
  gmark_allocator_free(&ci->alloc, ci->results);
  ci->results = n;
  ci->results_cap = ncap;
  return GMARK_CSS_OK;
}

static const cq_result_entry * results_get(const struct GMARK_CSS_Condition_Call_Internal * ci, const void * container, uint8_t pseudo, size_t serial, uint32_t root, uint32_t tree) {
  if (!ci->results_cap) {
    return NULL;
  }
  for (size_t j = rhash(container, pseudo, serial, root, tree) & (ci->results_cap - 1);; j = (j + 1) & (ci->results_cap - 1)) {
    const cq_result_entry * e = &ci->results[j];
    if (!e->serial) {
      return NULL;
    }
    if (e->container == container && e->pseudo == pseudo && e->serial == serial && e->root == root && e->tree == tree) {
      return e;
    }
  }
}

static GMARK_CSS_Status results_put(struct GMARK_CSS_Condition_Call_Internal * ci, const void * container, uint8_t pseudo, size_t serial, uint32_t root, uint32_t tree, uint8_t result,
    uint32_t side_start, uint32_t side_n, uint16_t assumed) {
  if ((ci->results_used + 1) * 2 > ci->results_cap) {
    const GMARK_CSS_Status st = results_grow(ci);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  size_t j = rhash(container, pseudo, serial, root, tree) & (ci->results_cap - 1);
  while (ci->results[j].serial) {
    j = (j + 1) & (ci->results_cap - 1);
  }
  ci->results[j] = (cq_result_entry){container, pseudo, serial, root, tree, result, side_start, side_n, assumed};
  ci->results_used++;
  return GMARK_CSS_OK;
}

/// The id (plus one) of a request, made if it is new.
static GMARK_CSS_Status request_id(const GMARK_CSS_Conditions * c, GMARK_CSS_Condition_Call * call, const char * name, size_t name_len, uint32_t mask, uint32_t * out) {
  struct GMARK_CSS_Condition_Call_Internal * ci = call->internal;
  for (size_t i = 0; i < ci->nreq; i++) {
    const cq_request * r = &ci->reqs[i];
    if (r->mask == mask && r->name_len == name_len && (name_len == 0 || memcmp(r->name, name, name_len) == 0)) {
      *out = (uint32_t)i + 1;
      return GMARK_CSS_OK;
    }
  }
  if (ci->nreq >= c->max_requests) {
    return GMARK_CSS_E_LIMIT_CONTAINER;
  }
  if (ci->nreq == ci->capreq) {
    const size_t nc = ci->capreq ? ci->capreq * 2 : 16;
    cq_request * n = gmark_allocator_realloc(&ci->alloc, ci->reqs, nc * sizeof *n);
    if (!n) {
      return GMARK_CSS_E_OOM;
    }
    ci->reqs = n;
    ci->capreq = nc;
  }
  char * own = NULL;
  if (name_len) {
    own = gmark_allocator_malloc(&ci->alloc, name_len);
    if (!own) {
      return GMARK_CSS_E_OOM;
    }
    memcpy(own, name, name_len);
  }
  ci->reqs[ci->nreq++] = (cq_request){own, name_len, mask};
  call->container_requests = ci->nreq;
  *out = (uint32_t)ci->nreq;
  return GMARK_CSS_OK;
}

/* ---- the query container ---------------------------------------------------------------------------------------- */

static const GMARK_CSS_Computed_Style * style_of(const GMARK_CSS_Conditions * c, GMARK_CSS_Element_Handle e, GMARK_CSS_Container_Pseudo pseudo) {
  return c->container.computed_style ? c->container.computed_style(c->container.user, e, pseudo)
                                     : c->fallback_style ? c->fallback_style(c->fallback_user, e, pseudo) : NULL;
}

/// Whether an element, or a pseudo-element of it, is a query container for a request. A style that cannot be read is not a container.
static GMARK_CSS_Status qualifies(const GMARK_CSS_Conditions * c, GMARK_CSS_Element_Handle e, GMARK_CSS_Container_Pseudo pseudo, const cq_request * r, bool * out) {
  *out = false;
  const GMARK_CSS_Computed_Style * style = style_of(c, e, pseudo);
  if (!style) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Container_Info info;
  const GMARK_CSS_Status st = gmark_css_container_info(style, &info);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (r->mask & MQC_UNKNOWN) {
    return GMARK_CSS_OK;
  }
  if ((r->mask & MQC_SIZE) && !(info.types & (GMARK_CSS_CONTAINER_TYPE_SIZE | GMARK_CSS_CONTAINER_TYPE_INLINE_SIZE))) {
    return GMARK_CSS_OK;
  }
  if ((r->mask & MQC_SIZE) && !(info.types & GMARK_CSS_CONTAINER_TYPE_SIZE)) {
    /* an inline-size container supports the inline axis only, and the container is selected for the whole condition */
    const GMARK_CSS_Flow flow = gmark_css_computed_flow(style);
    const bool inline_horizontal = gmark_css_flow_axis(&flow, true) == GMARK_CSS_AXIS_HORIZONTAL;
    if ((r->mask & (MQC_AX_B | MQC_AX_BOTH)) || ((r->mask & MQC_AX_W) && !inline_horizontal) || ((r->mask & MQC_AX_H) && inline_horizontal)) {
      return GMARK_CSS_OK;
    }
  }
  if ((r->mask & MQC_SCROLL) && !(info.types & GMARK_CSS_CONTAINER_TYPE_SCROLL_STATE)) {
    return GMARK_CSS_OK;
  }
  if ((r->mask & MQC_ANCHORED) && !(info.types & GMARK_CSS_CONTAINER_TYPE_ANCHORED)) {
    return GMARK_CSS_OK;
  }
  if (r->name) {
    bool found = false;
    for (size_t i = 0; i < info.name_count && !found; i++) {
      GMARK_CSS_String nm;
      if (gmark_css_container_info_name(&info, i, &nm) && nm.length == r->name_len && memcmp(nm.data, r->name, r->name_len) == 0) {
        found = true;
      }
    }
    if (!found) {
      return GMARK_CSS_OK;
    }
  }
  *out = true;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status parent_of(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle e, GMARK_CSS_Element_Handle * out) {
  return gmark_css_element_get_inheritance_parent(iface, e, out, NULL);
}

/// Whether the `::details-content` of `parent` holds `e` and is a query container for the request.
static GMARK_CSS_Status slot_qualifies(const GMARK_CSS_Conditions * c, GMARK_CSS_Condition_Call * call, const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle e,
    GMARK_CSS_Element_Handle parent, const cq_request * r, bool * out) {
  *out = false;
  if ((!c->container.computed_style && !c->fallback_style) || !parent) {
    return GMARK_CSS_OK;
  }
  bool content = false;
  const char * callback = NULL;
  GMARK_CSS_Status st = css_element_in_details_content(iface, e, parent, &content, &callback);
  if (st != GMARK_CSS_OK) {
    call->detail = callback;
    return st;
  }
  return content ? qualifies(c, parent, GMARK_CSS_CONTAINER_DETAILS_CONTENT, r, out) : GMARK_CSS_OK;
}

/// The nearest inclusive ancestor of `start` that is a query container for the request by its styles (NULL: none), the pseudo-elements that hold elements among the ancestors. Memoized: every
/// element on the way is given the answer, which is why what depends on who asks (css_cq_resolve()) is not part of it.
static GMARK_CSS_Status resolve_by_style(const GMARK_CSS_Conditions * c, GMARK_CSS_Condition_Call * call, const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle start,
    bool from_element, const char * name, size_t name_len, uint32_t mask, GMARK_CSS_Element_Handle * out, GMARK_CSS_Container_Pseudo * pseudo) {
  struct GMARK_CSS_Condition_Call_Internal * ci = call->internal;
  *out = NULL;
  *pseudo = GMARK_CSS_CONTAINER_NO_PSEUDO;
  uint32_t req = 0;
  GMARK_CSS_Status st = request_id(c, call, name_len ? name : NULL, name_len, mask, &req);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!iface) {
    call->detail = "element_interface";
    return GMARK_CSS_E_UNSUPPORTED;
  }
  if ((mask & MQC_STYLE) && !c->container.computed_style) {
    call->detail = "container.computed_style";
    return GMARK_CSS_E_UNSUPPORTED;
  }
  const cq_request * r = &ci->reqs[req - 1];
  GMARK_CSS_Element_Handle e = start;
  const void * result = NULL;
  uint8_t result_pseudo = GMARK_CSS_CONTAINER_NO_PSEUDO;
  if (!from_element) {
    st = parent_of(iface, start, &e);
    if (st != GMARK_CSS_OK) {
      call->detail = "parent";
      return st;
    }
    /* the slot between the element and its parent is the first ancestor; it is not memoized for the element itself, whose entry means "from the element inclusive" */
    bool q = false;
    st = slot_qualifies(c, call, iface, start, e, r, &q);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    if (q) {
      *out = e;
      *pseudo = GMARK_CSS_CONTAINER_DETAILS_CONTENT;
      return GMARK_CSS_OK;
    }
  }
  size_t np = 0;
  while (e) {
    const cq_cache_entry * hit = cache_get(ci, e, req);
    if (hit) {
      call->container_hits++;
      result = hit->container;
      result_pseudo = hit->pseudo;
      break;
    }
    call->container_steps++;
    bool q = false;
    st = qualifies(c, e, GMARK_CSS_CONTAINER_NO_PSEUDO, r, &q);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    if (q) {
      result = e;
      st = cache_put(ci, e, req, e, GMARK_CSS_CONTAINER_NO_PSEUDO);
      if (st != GMARK_CSS_OK) {
        return st;
      }
      break;
    }
    if (np == ci->path_cap) {
      const size_t nc = ci->path_cap ? ci->path_cap * 2 : 64;
      const void ** n = gmark_allocator_realloc(&ci->alloc, (void *)ci->path, nc * sizeof *n);
      if (!n) {
        return GMARK_CSS_E_OOM;
      }
      ci->path = n;
      ci->path_cap = nc;
    }
    ci->path[np++] = e;
    GMARK_CSS_Element_Handle up = NULL;
    st = parent_of(iface, e, &up);
    if (st != GMARK_CSS_OK) {
      call->detail = "parent";
      return st;
    }
    st = slot_qualifies(c, call, iface, e, up, r, &q);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    if (q) {
      result = up;
      result_pseudo = GMARK_CSS_CONTAINER_DETAILS_CONTENT;
      break;
    }
    e = up;
  }
  for (size_t i = 0; i < np; i++) {
    st = cache_put(ci, ci->path[i], req, result, result_pseudo);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  *out = result;
  *pseudo = (GMARK_CSS_Container_Pseudo)result_pseudo;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status css_cq_resolve(const GMARK_CSS_Conditions * c, GMARK_CSS_Condition_Call * call, const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle start,
    bool from_element, const char * name, size_t name_len, uint32_t mask, const css_cq_querier * querier, GMARK_CSS_Element_Handle * out, GMARK_CSS_Container_Pseudo * pseudo) {
  for (;;) {
    GMARK_CSS_Status st = resolve_by_style(c, call, iface, start, from_element, name, name_len, mask, out, pseudo);
    if (st != GMARK_CSS_OK || !*out || !(mask & MQC_SIZE) || !c->container.box_contains) {
      return st;
    }
    /* "An ancestor element that generates a box is not an eligible container for container size queries if that box is not an ancestor box of any boxes generated by the querying element." */
    st = css_cq_note(call, querier->reader, *out, (uint8_t)*pseudo, GMARK_CSS_CONTAINER_READ_BOX_TREE);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    if (c->container.box_contains(c->container.user, *out, *pseudo, querier->element, querier->of_pseudo, querier->pseudo)) {
      return GMARK_CSS_OK;
    }
    /* above the one refused: for the pseudo-element of an element that begins at the element */
    start = *out;
    from_element = *pseudo != GMARK_CSS_CONTAINER_NO_PSEUDO;
  }
}

/* ---- the root element --------------------------------------------------------------------------------------------- */

/// The "request" the cache keeps the root of an element under: no request of a condition has this number (they count from 1 and are bounded by `max_container_requests`).
#define CQ_ROOT_REQUEST UINT32_MAX

GMARK_CSS_Status css_cq_note_root(css_cq_ctx * cq) {
  if (!css_cq_reads_wanted(cq->call) || !cq->iface) {
    return GMARK_CSS_OK;
  }
  struct GMARK_CSS_Condition_Call_Internal * ci = cq->call->internal;
  GMARK_CSS_Element_Handle e = cq->container;
  GMARK_CSS_Element_Handle root = NULL;
  size_t np = 0;
  while (!root) {
    const cq_cache_entry * hit = cache_get(ci, e, CQ_ROOT_REQUEST);
    if (hit) {
      root = hit->container;
      break;
    }
    GMARK_CSS_Element_Handle up = NULL;
    const GMARK_CSS_Status st = parent_of(cq->iface, e, &up);
    if (st != GMARK_CSS_OK) {
      cq->call->detail = "parent";
      return st;
    }
    if (np == ci->path_cap) {
      const size_t nc = ci->path_cap ? ci->path_cap * 2 : 64;
      const void ** n = gmark_allocator_realloc(&ci->alloc, (void *)ci->path, nc * sizeof *n);
      if (!n) {
        css_cq_note_failed(cq->call);
        return GMARK_CSS_E_OOM;
      }
      ci->path = n;
      ci->path_cap = nc;
    }
    ci->path[np++] = e;
    if (!up) {
      root = e;
    }
    e = up;
  }
  for (size_t i = 0; i < np; i++) {
    const GMARK_CSS_Status st = cache_put(ci, ci->path[i], CQ_ROOT_REQUEST, root, GMARK_CSS_CONTAINER_NO_PSEUDO);
    if (st != GMARK_CSS_OK) {
      css_cq_note_failed(cq->call);
      return st;
    }
  }
  return css_cq_note(cq->call, cq->subject, root, GMARK_CSS_CONTAINER_NO_PSEUDO, GMARK_CSS_CONTAINER_READ_STYLE);
}

/* ---- the evaluation context --------------------------------------------------------------------------------------- */

static void cq_init(css_cq_ctx * cq, const GMARK_CSS_Conditions * c, GMARK_CSS_Condition_Call * call, GMARK_CSS_Element_Handle container, GMARK_CSS_Container_Pseudo container_pseudo,
    const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle subject, const css_cq_rule_tree * rule) {
  memset(cq, 0, sizeof *cq);
  cq->rule = rule;
  cq->subject = subject;
  cq->c = c;
  cq->call = call;
  cq->iface = iface;
  cq->container = container;
  cq->container_pseudo = container_pseudo;
  cq->style = style_of(c, container, container_pseudo);
  GMARK_CSS_Container_Info info;
  memset(&info, 0, sizeof info);
  if (cq->style && gmark_css_container_info(cq->style, &info) == GMARK_CSS_OK) {
    cq->types = info.types;
  }
  if (cq->style) {
    cq->flow = gmark_css_computed_flow(cq->style);
  }
  cq->inline_horizontal = gmark_css_flow_axis(&cq->flow, true) == GMARK_CSS_AXIS_HORIZONTAL;
}

/// A `cq*` unit in a feature value is relative to the container's own query container (its ancestors). With `from_element` the walk begins at `element` itself (the ancestors of a pseudo-element
/// of it); else above it.
static css_cq_unit_answer cq_size_cb(void * user, GMARK_CSS_Container_Axis axis, double * px, GMARK_CSS_Status * status, const char ** name) {
  css_cq_ctx * cq = user;
  /* the container's own query container is a container the element reads too (and is kept with the answer of the condition); the one querying it is the container */
  const bool of_pseudo = cq->container_pseudo != GMARK_CSS_CONTAINER_NO_PSEUDO;
  const css_cq_querier querier = {cq->subject, cq->container, of_pseudo, NULL};
  return css_cq_unit_size(cq->c, cq->call, cq->iface, &querier, of_pseudo, axis, px, status, name);
}

/// A feature value was read along the container's inline or block axis (`cqi`, `cqb`): its writing mode is part of the answer.
static void reads_flow_cb(void * user) {
  css_cq_ctx * cq = user;
  if (cq->style) {
    cq->assumed |= css_style_assumed(cq->style, cq->style->cc->pid[CSS_P_WRITING_MODE]);
  }
  (void)css_cq_note(cq->call, cq->subject, cq->container, (uint8_t)cq->container_pseudo, GMARK_CSS_CONTAINER_READ_STYLE);
}

/// Whether the size of a relative unit is a matter of the element's own computed style: its font and line height, or (`vi`, `vb`) its writing mode.
static bool unit_reads_own_style(GMARK_CSS_Unit unit) {
  switch (unit) {
  case GMARK_CSS_UNIT_EM: case GMARK_CSS_UNIT_EX: case GMARK_CSS_UNIT_CH: case GMARK_CSS_UNIT_CAP: case GMARK_CSS_UNIT_IC: case GMARK_CSS_UNIT_LH:
  case GMARK_CSS_UNIT_VI: case GMARK_CSS_UNIT_SVI: case GMARK_CSS_UNIT_LVI: case GMARK_CSS_UNIT_DVI:
  case GMARK_CSS_UNIT_VB: case GMARK_CSS_UNIT_SVB: case GMARK_CSS_UNIT_LVB: case GMARK_CSS_UNIT_DVB:
    return true;
  default:
    return false;
  }
}

/// A relative unit in a feature value, other than a container query length: as a declaration on the query container reads it.
static bool unit_px_cb(void * user, GMARK_CSS_Unit unit, double * px, GMARK_CSS_Status * status) {
  css_cq_ctx * cq = user;
  if (unit_reads_own_style(unit)) {
    (void)css_cq_note(cq->call, cq->subject, cq->container, (uint8_t)cq->container_pseudo, GMARK_CSS_CONTAINER_READ_STYLE);
  }
  if (css_unit_is_root_relative(unit)) {
    *status = css_cq_note_root(cq);
    if (*status != GMARK_CSS_OK) {
      return false;
    }
  }
  *status = cq->style ? css_computed_unit_px(cq->style, unit, px, &cq->assumed) : GMARK_CSS_E_UNSUPPORTED;
  return *status == GMARK_CSS_OK;
}

/// Whether `e` is in the tree of the rule: the document's when `scope` is NULL, else the shadow tree whose handle it is.
static GMARK_CSS_Status in_rule_tree(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle e, const void * scope, GMARK_CSS_Element_Handle * host, bool * in) {
  *host = NULL;
  GMARK_CSS_Status st = gmark_css_element_get_containing_host(iface, e, host, NULL);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!*host) {
    *in = scope == NULL;
    return GMARK_CSS_OK;
  }
  const void * own = NULL;
  st = gmark_css_element_get_tree_scope(iface, e, &own, NULL);
  *in = st == GMARK_CSS_OK && scope != NULL && own == scope;
  return st;
}

GMARK_CSS_Status css_cq_tree_contexts(const css_cq_ctx * cq, uint32_t * decl, uint32_t * element) {
  *decl = cq->rule ? cq->rule->context : 0;
  *element = *decl;
  if (cq->container_pseudo == GMARK_CSS_CONTAINER_DETAILS_CONTENT) {
    *element = CSS_TREE_CONTEXT_USER_AGENT_SHADOW;
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Element_Interface * iface = cq->iface;
  if (!cq->rule || !iface || !gmark_css_element_has(iface, GMARK_CSS_ELEMENT_CB_CONTAINING_HOST) || !gmark_css_element_has(iface, GMARK_CSS_ELEMENT_CB_TREE_SCOPE)) {
    return GMARK_CSS_OK;
  }
  /* the container's tree is below the rule's when the rule's tree holds a host above it; it is the rule's own, or one above it or beside it, otherwise */
  GMARK_CSS_Element_Handle e = cq->container;
  bool in = false;
  GMARK_CSS_Element_Handle host = NULL;
  GMARK_CSS_Status st = in_rule_tree(iface, e, cq->rule->scope, &host, &in);
  for (size_t guard = 0; st == GMARK_CSS_OK && !in && host && guard < ((size_t)1 << 24); guard++) {
    e = host;
    st = in_rule_tree(iface, e, cq->rule->scope, &host, &in);
    if (st == GMARK_CSS_OK && in) {
      *element = CSS_TREE_CONTEXT_USER_AGENT_SHADOW;
    }
  }
  return st;
}

/// A tree-counting function in a feature value: the container element's siblings (Conditional 5, "Tree counting functions ... are evaluated against the container element"), a reference of the
/// rule's tree (css_cq_tree_contexts(); one that fails to match is GMARK_CSS_READING_TREE_COUNT_ACROSS_SHADOW, as in a declaration: css_st_sibling_in()).
static bool tree_count_cb(void * user, bool index, double * value, GMARK_CSS_Status * status, const char ** detail) {
  css_cq_ctx * cq = user;
  uint32_t decl = 0, element = 0;
  *status = css_cq_tree_contexts(cq, &decl, &element);
  if (*status != GMARK_CSS_OK) {
    *detail = "tree_scope";
    return false;
  }
  if (decl < element) {
    *value = GMARK_CSS_READING_TREE_COUNT_ACROSS_SHADOW;
    return true;
  }
  const GMARK_CSS_Element_Callback cb = index ? GMARK_CSS_ELEMENT_CB_SIBLING_INDEX : GMARK_CSS_ELEMENT_CB_SIBLING_COUNT;
  if (!cq->iface || !gmark_css_element_has(cq->iface, cb)) {
    *status = GMARK_CSS_E_UNSUPPORTED;
    *detail = index ? "sibling_index" : "sibling_count";
    return false;
  }
  size_t n = 0;
  *status = index ? gmark_css_element_get_sibling_index(cq->iface, cq->container, &n, NULL) : gmark_css_element_get_sibling_count(cq->iface, cq->container, &n, NULL);
  if (*status != GMARK_CSS_OK) {
    *detail = index ? "sibling_index" : "sibling_count";
    return false;
  }
  *value = (double)n;
  return true;
}

/**
 * The feature `n` with the values that were left to the query container typed against it (MQV_DEFERRED): `*node` and `values` are the ones to evaluate. `*known` false: a substitution failed or
 * did not leave a value of the feature, and "the result of the container query is unknown" (Conditional 5). `values` is released by the caller whatever the status.
 */
static GMARK_CSS_Status substituted_feature(css_cq_ctx * cq, const struct GMARK_CSS_Media_List_Internal * in, const mq_node * n, mq_node * node, struct GMARK_CSS_Media_List_Internal * values,
    bool * known) {
  *known = true;
  *node = *n;
  uint32_t * const slot[2] = {&node->v1, &node->v2};
  GMARK_CSS_Status st = GMARK_CSS_OK;
  for (size_t i = 0; i < 2 && st == GMARK_CSS_OK && *known; i++) {
    if (*slot[i] == MQ_NONE) {
      continue;
    }
    const mq_value * v = &in->values[*slot[i]];
    if (v->kind != MQV_DEFERRED) {
      st = css_mq_copy_value(&cq->c->alloc, v, values, slot[i]);
      continue;
    }
    GMARK_CSS_Serialize_Options so = gmark_css_serialize_options_default();
    so.allocator = &cq->c->alloc;
    char * text = NULL;
    size_t length = 0;
    st = css_cq_substitute(cq, v->text, v->text_length, &text, &length, known);
    if (st == GMARK_CSS_OK && *known) {
      st = css_mq_read_value(&cq->c->alloc, n->feature, text, length, values, slot[i], known);
    }
    gmark_css_serialize_buffer_free(&so, text);
  }
  return st;
}

static bool has_deferred(const struct GMARK_CSS_Media_List_Internal * in, const mq_node * n) {
  return (n->v1 != MQ_NONE && in->values[n->v1].kind == MQV_DEFERRED) || (n->v2 != MQ_NONE && in->values[n->v2].kind == MQV_DEFERRED);
}

GMARK_CSS_Tristate css_cq_eval_size(css_cq_ctx * cq, const struct GMARK_CSS_Media_List_Internal * in, const mq_node * n, GMARK_CSS_Status * status, const char ** detail) {
  const int row = n->feature;
  const bool logical = (n->flags & MQF_LOGICAL) != 0;
  /* the axes the feature asks about: a physical axis (width, height), or the container's inline or block axis; aspect-ratio and orientation need both */
  const bool both = row == CSS_MQF_ASPECT_RATIO || row == CSS_MQF_ORIENTATION;
  bool horizontal = row == CSS_MQF_WIDTH;
  if (logical) {
    horizontal = (row == CSS_MQF_WIDTH) == cq->inline_horizontal; /* WIDTH is inline-size, HEIGHT block-size */
  }
  bool contained = (cq->types & GMARK_CSS_CONTAINER_TYPE_SIZE) != 0;
  if (!contained && !both && (cq->types & GMARK_CSS_CONTAINER_TYPE_INLINE_SIZE)) {
    contained = horizontal == cq->inline_horizontal; /* only the inline axis is contained */
  }
  if (!contained) {
    return GMARK_CSS_TRI_UNKNOWN; /* "the query container does not support container size queries on the relevant axes": unknown */
  }
  if (!cq->c->container.content_box) {
    *status = GMARK_CSS_E_UNSUPPORTED;
    *detail = "container.size";
    return GMARK_CSS_TRI_UNKNOWN;
  }
  if (!cq->size_loaded) {
    cq->size_loaded = true;
    cq->size_ok = cq->c->container.content_box(cq->c->container.user, cq->container, cq->container_pseudo, &cq->size);
  }
  if (!cq->size_ok) {
    return GMARK_CSS_TRI_UNKNOWN; /* no principal box */
  }
  mq_container_view view;
  memset(&view, 0, sizeof view);
  view.cq_size = cq_size_cb;
  view.reads_flow = reads_flow_cb;
  view.unit_px = unit_px_cb;
  view.tree_count = tree_count_cb;
  view.cq_user = cq;
  view.width = cq->size.width;
  view.height = cq->size.height;
  view.inline_horizontal = cq->inline_horizontal;
  if (logical && cq->style) {
    cq->assumed |= css_style_assumed(cq->style, cq->style->cc->pid[CSS_P_WRITING_MODE]);
  }
  if (logical || has_deferred(in, n)) {
    /* the answer depends on the container's computed style: its writing mode, or the custom properties a value reads (an out of memory is kept by the report, and fails the computation) */
    (void)css_cq_note(cq->call, cq->subject, cq->container, (uint8_t)cq->container_pseudo, GMARK_CSS_CONTAINER_READ_STYLE);
  }
  if (!has_deferred(in, n)) {
    return css_mq_eval_feature_view(&cq->c->env, &view, in, n, status, detail);
  }
  struct GMARK_CSS_Media_List_Internal values;
  memset(&values, 0, sizeof values);
  mq_node node;
  bool known = false;
  GMARK_CSS_Tristate result = GMARK_CSS_TRI_UNKNOWN;
  const GMARK_CSS_Status st = substituted_feature(cq, in, n, &node, &values, &known);
  if (st != GMARK_CSS_OK) {
    *status = st;
    *detail = "a size feature";
  }
  else if (known) {
    result = css_mq_eval_feature_view(&cq->c->env, &view, &values, &node, status, detail);
  }
  css_mq_values_free(&cq->c->alloc, &values);
  return result;
}

/* ---- scroll-state and anchored ------------------------------------------------------------------------------------ */

/// The physical edges a scroll-state keyword names, by the container's flow. Returns false for `none`.
static bool keyword_edges(const GMARK_CSS_Flow * flow, const char * kw, uint32_t * edges, bool * axis) {
  *axis = false;
  if (strcmp(kw, "none") == 0) {
    return false;
  }
  if (strcmp(kw, "top") == 0) {
    *edges = GMARK_CSS_EDGE_TOP;
  }
  else if (strcmp(kw, "right") == 0) {
    *edges = GMARK_CSS_EDGE_RIGHT;
  }
  else if (strcmp(kw, "bottom") == 0) {
    *edges = GMARK_CSS_EDGE_BOTTOM;
  }
  else if (strcmp(kw, "left") == 0) {
    *edges = GMARK_CSS_EDGE_LEFT;
  }
  else if (strcmp(kw, "block-start") == 0) {
    *edges = 1u << gmark_css_flow_block_side(flow, false);
  }
  else if (strcmp(kw, "block-end") == 0) {
    *edges = 1u << gmark_css_flow_block_side(flow, true);
  }
  else if (strcmp(kw, "inline-start") == 0) {
    *edges = 1u << gmark_css_flow_inline_side(flow, false);
  }
  else if (strcmp(kw, "inline-end") == 0) {
    *edges = 1u << gmark_css_flow_inline_side(flow, true);
  }
  else if (strcmp(kw, "x") == 0) {
    *edges = GMARK_CSS_EDGE_LEFT | GMARK_CSS_EDGE_RIGHT;
    *axis = true;
  }
  else if (strcmp(kw, "y") == 0) {
    *edges = GMARK_CSS_EDGE_TOP | GMARK_CSS_EDGE_BOTTOM;
    *axis = true;
  }
  else if (strcmp(kw, "block") == 0) {
    *edges = (1u << gmark_css_flow_block_side(flow, false)) | (1u << gmark_css_flow_block_side(flow, true));
    *axis = true;
  }
  else if (strcmp(kw, "inline") == 0) {
    *edges = (1u << gmark_css_flow_inline_side(flow, false)) | (1u << gmark_css_flow_inline_side(flow, true));
    *axis = true;
  }
  else {
    *edges = 0;
  }
  return true;
}

static GMARK_CSS_Tristate eval_scroll(css_cq_ctx * cq, const mq_node * n, GMARK_CSS_Status * status, const char ** detail) {
  if (!cq->c->container.scroll_state) {
    *status = GMARK_CSS_E_UNSUPPORTED;
    *detail = "container.scroll_state";
    return GMARK_CSS_TRI_UNKNOWN;
  }
  if (!cq->scroll_loaded) {
    cq->scroll_loaded = true;
    memset(&cq->scroll, 0, sizeof cq->scroll);
    cq->scroll_ok = cq->c->container.scroll_state(cq->c->container.user, cq->container, cq->container_pseudo, &cq->scroll);
  }
  if (!cq->scroll_ok) {
    return GMARK_CSS_TRI_UNKNOWN;
  }
  const GMARK_CSS_Container_Scroll_State * st = &cq->scroll;
  const int feature = n->feature;
  const bool boolean = n->form == MQFORM_BOOLEAN;
  const char * kw = boolean ? "none" : css_cq_scroll_keywords[feature][n->sub_kw];
  if (feature == 1) {
    /* snapped: none is "not a snap target"; x and y the axes; block and inline by the container's own flow (the scroll container's is not known here) */
    uint32_t want = 0;
    if (strcmp(kw, "x") == 0) {
      want = GMARK_CSS_SNAP_AXIS_X;
    }
    else if (strcmp(kw, "y") == 0) {
      want = GMARK_CSS_SNAP_AXIS_Y;
    }
    else if (strcmp(kw, "both") == 0) {
      want = GMARK_CSS_SNAP_AXIS_X | GMARK_CSS_SNAP_AXIS_Y;
    }
    else if (strcmp(kw, "block") == 0 || strcmp(kw, "inline") == 0) {
      want = gmark_css_flow_axis(&cq->flow, strcmp(kw, "inline") == 0) == GMARK_CSS_AXIS_HORIZONTAL ? GMARK_CSS_SNAP_AXIS_X : GMARK_CSS_SNAP_AXIS_Y;
    }
    if (boolean) {
      return st->snap_target ? GMARK_CSS_TRI_TRUE : GMARK_CSS_TRI_FALSE;
    }
    if (strcmp(kw, "none") == 0) {
      return st->snap_target ? GMARK_CSS_TRI_FALSE : GMARK_CSS_TRI_TRUE;
    }
    return st->snap_target && (st->snapped & want) == want ? GMARK_CSS_TRI_TRUE : GMARK_CSS_TRI_FALSE;
  }
  const bool capable = feature == 0 ? st->sticky : st->scroll_container;
  const uint32_t mask = feature == 0 ? st->stuck : (feature == 2 ? st->scrollable : st->scrolled);
  if (boolean) {
    return capable && mask ? GMARK_CSS_TRI_TRUE : GMARK_CSS_TRI_FALSE; /* "true for any value but none" */
  }
  uint32_t edges = 0;
  bool axis = false;
  if (!keyword_edges(&cq->flow, kw, &edges, &axis)) {
    return capable && mask == 0 ? GMARK_CSS_TRI_TRUE : GMARK_CSS_TRI_FALSE; /* "None of the values match if the container is not [sticky / a scroll container]" */
  }
  (void)axis;
  return capable && (mask & edges) ? GMARK_CSS_TRI_TRUE : GMARK_CSS_TRI_FALSE;
}

static GMARK_CSS_Tristate eval_anchored(css_cq_ctx * cq, const mq_node * n, GMARK_CSS_Status * status, const char ** detail) {
  if (!cq->c->container.anchored_fallback) {
    *status = GMARK_CSS_E_UNSUPPORTED;
    *detail = "container.anchored_fallback";
    return GMARK_CSS_TRI_UNKNOWN;
  }
  const bool boolean = n->form == MQFORM_BOOLEAN;
  GMARK_CSS_String v = {boolean ? "none" : n->value, boolean ? 4 : n->value_length};
  bool matches = false;
  if (!cq->c->container.anchored_fallback(cq->c->container.user, cq->container, cq->container_pseudo, &v, &matches)) {
    return GMARK_CSS_TRI_UNKNOWN;
  }
  return (boolean ? !matches : matches) ? GMARK_CSS_TRI_TRUE : GMARK_CSS_TRI_FALSE;
}

GMARK_CSS_Tristate css_cq_eval_sub(css_cq_ctx * cq, const struct GMARK_CSS_Media_List_Internal * in, const mq_node * n, GMARK_CSS_Status * status, const char ** detail) {
  switch (n->type_id) {
  case MQ_SUB_SCROLL: return eval_scroll(cq, n, status, detail);
  case MQ_SUB_ANCHORED: return eval_anchored(cq, n, status, detail);
  case MQ_SUB_STYLE: return css_cq_eval_style(cq, in, n, status, detail);
  default: return GMARK_CSS_TRI_UNKNOWN;
  }
}

/* ---- a root against an element -------------------------------------------------------------------------------------- */

uint32_t css_cq_read_kinds(uint32_t bits) {
  uint32_t k = 0;
  if (bits & MQC_SIZE) {
    k |= GMARK_CSS_CONTAINER_READ_SIZE;
  }
  if (bits & MQC_SCROLL) {
    k |= GMARK_CSS_CONTAINER_READ_SCROLL_STATE;
  }
  if (bits & MQC_STYLE) {
    k |= GMARK_CSS_CONTAINER_READ_STYLE;
  }
  if (bits & MQC_ANCHORED) {
    k |= GMARK_CSS_CONTAINER_READ_ANCHORED;
  }
  return k;
}

/// A container condition (one root of a list) for an element: the three-valued answer.
GMARK_CSS_Status css_cq_eval_root(const GMARK_CSS_Conditions * c, GMARK_CSS_Condition_Call * call, const GMARK_CSS_Element_Interface * iface,
    const struct GMARK_CSS_Media_List_Internal * list, uint32_t root, const css_cq_querier * querier, bool from_element, const css_cq_rule_tree * rule, GMARK_CSS_Tristate * out) {
  GMARK_CSS_Element_Handle element = querier->element;
  const uint32_t tree = rule ? rule->context : CSS_CQ_NO_RULE_TREE;
  const mq_node * q = &list->nodes[root];
  *out = GMARK_CSS_TRI_FALSE;
  if ((q->flags & MQF_REPLACED) || (q->bits & MQC_UNKNOWN)) {
    return GMARK_CSS_OK; /* an invalid rule; a feature that is unknown or unsupported selects no container */
  }
  GMARK_CSS_Element_Handle container = NULL;
  GMARK_CSS_Container_Pseudo cpseudo = GMARK_CSS_CONTAINER_NO_PSEUDO;
  GMARK_CSS_Status st = css_cq_resolve(c, call, iface, element, from_element, q->text, q->text_length, q->bits, querier, &container, &cpseudo);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!container) {
    *out = GMARK_CSS_TRI_UNKNOWN; /* "If no ancestor is an eligible query container, then the container query is unknown for that element." */
    return GMARK_CSS_OK;
  }
  /* the read is of the container, whether the condition holds or not, and whether this element's answer is computed or comes from the memo: so it is noted here, before the memo is asked */
  const uint32_t kinds = css_cq_read_kinds(q->bits);
  if (kinds) {
    st = css_cq_note(call, element, container, (uint8_t)cpseudo, kinds);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  struct GMARK_CSS_Condition_Call_Internal * ci = call->internal;
  const cq_result_entry * hit = results_get(ci, container, (uint8_t)cpseudo, list->serial, root, tree);
  if (hit) {
    const uint8_t memo = hit->result;
    const uint16_t assumed = hit->assumed;
    if (assumed) {
      st = css_cq_note_assumed(call, element, container, (uint8_t)cpseudo, kinds, assumed);
      if (st != GMARK_CSS_OK) {
        return st;
      }
    }
    st = css_cq_side_replay(call, element, hit->side_start, hit->side_n);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    *out = (GMARK_CSS_Tristate)memo;
    return GMARK_CSS_OK;
  }
  css_cq_ctx cq;
  cq_init(&cq, c, call, container, cpseudo, iface, element, rule);
  GMARK_CSS_Tristate t = GMARK_CSS_TRI_UNKNOWN;
  call->container_evaluations++;
  css_cq_side_mark mark;
  css_cq_side_begin(call, &mark);
  st = css_conditions_eval_query_cq(c, call, list, root, &cq, &t);
  uint32_t side_start = 0, side_n = 0;
  css_cq_side_end(call, &mark, &side_start, &side_n);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (cq.assumed) {
    st = css_cq_note_assumed(call, element, container, (uint8_t)cpseudo, kinds, cq.assumed);
    if (st != GMARK_CSS_OK) {
      return st;
    }
  }
  st = results_put(ci, container, (uint8_t)cpseudo, list->serial, root, tree, (uint8_t)t, side_start, side_n, cq.assumed);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  *out = t;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_conditions_evaluate_container(const GMARK_CSS_Conditions * c, const GMARK_CSS_Container_Query * query, GMARK_CSS_Element_Handle element,
    bool from_element, GMARK_CSS_Condition_Call * call, bool * matches) {
  if (!c || !query || !element || !matches) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Condition_Call local;
  if (!call) {
    gmark_css_condition_call_init(&local);
    call = &local;
  }
  GMARK_CSS_Status st = css_conditions_prepare_call(c, call);
  bool any = false;
  const css_cq_querier querier = css_cq_querier_of(element, from_element);
  for (size_t i = 0; st == GMARK_CSS_OK && i < query->in.root_count && !any; i++) {
    GMARK_CSS_Tristate t = GMARK_CSS_TRI_FALSE;
    st = css_cq_eval_root(c, call, c->iface, &query->in, query->in.roots[i], &querier, from_element, NULL, &t);
    any = t == GMARK_CSS_TRI_TRUE;
  }
  if (st == GMARK_CSS_OK) {
    *matches = any;
  }
  if (call == &local) {
    gmark_css_condition_call_free(&local);
  }
  return st;
}

css_cq_unit_answer css_cq_unit_size(const GMARK_CSS_Conditions * c, GMARK_CSS_Condition_Call * call, const GMARK_CSS_Element_Interface * iface, const css_cq_querier * querier,
    bool from_element, GMARK_CSS_Container_Axis axis, double * px, GMARK_CSS_Status * status, const char ** name) {
  GMARK_CSS_Condition_Call local;
  if (!call) {
    gmark_css_condition_call_init(&local);
    call = &local;
  }
  css_cq_unit_answer answer = CSS_CQ_UNIT_NO_CONTAINER;
  *status = css_conditions_prepare_call(c, call);
  *name = "container.size";
  if (*status != GMARK_CSS_OK) {
    answer = CSS_CQ_UNIT_FAILED;
  }
  else {
    /* the nearest ancestor that accepts container size queries on the (physical) axis: a `size` container for any, an `inline-size` one for the axis that is its inline axis */
    GMARK_CSS_Element_Handle cur = querier->element;
    GMARK_CSS_Element_Handle subject = querier->reader;
    bool from = from_element;
    for (size_t guard = 0; guard < ((size_t)1 << 24); guard++) {
      GMARK_CSS_Element_Handle a = NULL;
      GMARK_CSS_Container_Pseudo ap = GMARK_CSS_CONTAINER_NO_PSEUDO;
      const GMARK_CSS_Status found = css_cq_resolve(c, call, iface, cur, from, NULL, 0, MQC_SIZE, querier, &a, &ap);
      if (found != GMARK_CSS_OK) {
        *status = found;
        *name = call->detail ? call->detail : "container.size";
        answer = CSS_CQ_UNIT_FAILED;
        break;
      }
      if (!a) {
        break;
      }
      css_cq_ctx cq;
      cq_init(&cq, c, call, a, ap, iface, subject, NULL);
      const bool horizontal = axis == GMARK_CSS_CONTAINER_WIDTH;
      const bool contained = (cq.types & GMARK_CSS_CONTAINER_TYPE_SIZE) || horizontal == cq.inline_horizontal;
      if (contained) {
        /* the length is this container's size if it has a box, and the element reads it either way: a box that appears changes the answer (an out of memory here is kept in the report, which
           says it is incomplete, and fails the computation) */
        (void)css_cq_note(call, subject, a, (uint8_t)ap, GMARK_CSS_CONTAINER_READ_UNIT);
        GMARK_CSS_Container_Metrics m;
        if (!c->container.content_box) {
          *status = GMARK_CSS_E_UNSUPPORTED;
          answer = CSS_CQ_UNIT_FAILED;
          break;
        }
        if (c->container.content_box(c->container.user, a, ap, &m)) {
          *px = horizontal ? m.width : m.height;
          answer = CSS_CQ_UNIT_SIZE;
          break;
        }
      }
      /* an inline-size container does not accept the other axis, and a container with no principal box accepts none (a `@container` condition on it is unknown): look further up, which for a
         pseudo-element begins at its element */
      cur = a;
      from = ap != GMARK_CSS_CONTAINER_NO_PSEUDO;
    }
  }
  if (call == &local) {
    gmark_css_condition_call_free(&local);
  }
  return answer;
}

/* ---- who answers a unit, and where its search begins -------------------------------------------------------------- */

static _Thread_local const css_cq_resolver * tls_resolver;
static _Thread_local css_cq_subject tls_subject;
static _Thread_local css_cq_style_pseudo tls_pseudo;

css_cq_style_pseudo css_cq_style_pseudo_set(css_cq_style_pseudo pseudo) {
  const css_cq_style_pseudo was = tls_pseudo;
  tls_pseudo = pseudo;
  return was;
}

css_cq_querier css_cq_querier_of(GMARK_CSS_Element_Handle element, bool from_element) {
  const GMARK_CSS_Selector_List * list = tls_pseudo.element == element ? tls_pseudo.list : NULL;
  return (css_cq_querier){element, element, from_element || list, list};
}

const css_cq_resolver * css_cq_resolver_set(const css_cq_resolver * resolver) {
  const css_cq_resolver * was = tls_resolver;
  tls_resolver = resolver;
  return was;
}

const css_cq_resolver * css_cq_resolver_get(void) {
  return tls_resolver;
}

css_cq_subject css_cq_subject_set(css_cq_subject subject) {
  const css_cq_subject was = tls_subject;
  tls_subject = subject;
  return was;
}

GMARK_CSS_Status gmark_css_container_environment_size(const GMARK_CSS_Conditions * c, GMARK_CSS_Condition_Call * call, GMARK_CSS_Element_Handle element, GMARK_CSS_Container_Axis axis,
    double * px, bool * found) {
  css_cq_note_unit_helper();
  if (!c || !element || !px || !found) {
    return GMARK_CSS_E_INVALID;
  }
  if (!c->iface) {
    return GMARK_CSS_E_UNSUPPORTED;
  }
  /* the callback is not told that the style is a pseudo-element's: the computation in progress is */
  const bool from_element = tls_subject.element == element && tls_subject.from_element;
  const css_cq_querier querier = css_cq_querier_of(element, from_element);
  GMARK_CSS_Status status = GMARK_CSS_OK;
  const char * name = NULL;
  double size = 0.0;
  const css_cq_unit_answer answer = css_cq_unit_size(c, call, c->iface, &querier, from_element, axis, &size, &status, &name);
  if (answer == CSS_CQ_UNIT_FAILED) {
    return status;
  }
  *found = answer == CSS_CQ_UNIT_SIZE;
  if (*found) {
    *px = size;
  }
  return GMARK_CSS_OK;
}
