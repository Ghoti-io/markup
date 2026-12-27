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
 * The `@custom-media` definitions and the conditions object: creation, sealing (the winning definition of each name and the cycles), the entry points
 * that evaluate a media query list, the dependencies, and the bridge to `if()`.
 */

#include <ghoti.io/markup/css/css_condition.h>
#include <ghoti.io/markup/css/css_container.h>
#include <ghoti.io/markup/css/css_media.h>
#include <ghoti.io/markup/css/css_parse.h>

#include <stdlib.h>
#include <string.h>

#include "css_condition_internal.h"
#include "css_container_reads.h"

/* ---- definitions -------------------------------------------------------- */

GMARK_CSS_Status gmark_css_condition_defs_new(const GMARK_Allocator * allocator, GMARK_CSS_Condition_Defs ** out) {
  if (!out) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_Allocator * al = allocator ? allocator : gmark_allocator_default();
  struct GMARK_CSS_Condition_Defs * d = gmark_allocator_calloc(al, 1, sizeof *d);
  if (!d) {
    return GMARK_CSS_E_OOM;
  }
  d->alloc = *al;
  gcu_atomic_int_init(&d->refs, 1);
  *out = d;
  return GMARK_CSS_OK;
}

static void defs_release(struct GMARK_CSS_Condition_Defs * d) {
  GMARK_Allocator a = d->alloc;
  for (size_t i = 0; i < d->count; i++) {
    gmark_allocator_free(&a, d->items[i].name);
    gmark_css_media_list_free(d->items[i].list);
  }
  gmark_allocator_free(&a, d->items);
  gmark_allocator_free(&a, d->winner);
  gmark_allocator_free(&a, d->cyclic);
  gmark_allocator_free(&a, d->cycles);
  gmark_allocator_free(&a, d);
}

static void defs_unref(struct GMARK_CSS_Condition_Defs * d) {
  if (d && gcu_atomic_int_fetch_sub(&d->refs, 1) == 1) {
    defs_release(d);
  }
}

void gmark_css_condition_defs_free(GMARK_CSS_Condition_Defs * defs) {
  defs_unref(defs);
}

size_t gmark_css_condition_defs_count(const GMARK_CSS_Condition_Defs * defs) {
  return defs ? defs->count : 0;
}

static GMARK_CSS_Status defs_push(struct GMARK_CSS_Condition_Defs * d, const char * name, size_t nlen, uint8_t kind, GMARK_CSS_Media_List * list) {
  void * grown = d->items;
  if (!css_mq_grow(&d->alloc, &grown, &d->cap, d->count, 1, sizeof(css_def))) {
    return GMARK_CSS_E_OOM;
  }
  d->items = grown;
  char * copy = gmark_allocator_malloc(&d->alloc, nlen + 1);
  if (!copy) {
    return GMARK_CSS_E_OOM;
  }
  memcpy(copy, name, nlen);
  copy[nlen] = 0;
  css_def * it = &d->items[d->count];
  it->name = copy;
  it->name_length = nlen;
  it->kind = kind;
  it->list = list;
  it->order = (uint32_t)d->count;
  d->count++;
  return GMARK_CSS_OK;
}

static bool ident_is(const GMARK_CSS_String * w, const char * lit) {
  size_t n = strlen(lit);
  if (w->length != n) {
    return false;
  }
  for (size_t k = 0; k < n; k++) {
    if (css_mq_lower((unsigned char)w->data[k]) != (unsigned char)lit[k]) {
      return false;
    }
  }
  return true;
}

GMARK_CSS_Status gmark_css_condition_defs_add_custom_media(GMARK_CSS_Condition_Defs * defs, const GMARK_CSS_Component_Value * values, size_t count,
    const GMARK_CSS_Media_Options * options, bool * added) {
  if (added) {
    *added = false;
  }
  if (!defs || (count && !values)) {
    return GMARK_CSS_E_INVALID;
  }
  if (defs->sealed) {
    return GMARK_CSS_E_INVALID;
  }
  size_t i = 0;
  while (i < count && values[i].kind == GMARK_CSS_VALUE_TOKEN && values[i].type == GMARK_CSS_TOKEN_WHITESPACE) {
    i++;
  }
  if (i >= count || values[i].kind != GMARK_CSS_VALUE_TOKEN || values[i].type != GMARK_CSS_TOKEN_IDENT || values[i].value.length < 3 ||
      values[i].value.data[0] != '-' || values[i].value.data[1] != '-') {
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_Component_Value * name = &values[i++];
  while (i < count && values[i].kind == GMARK_CSS_VALUE_TOKEN && values[i].type == GMARK_CSS_TOKEN_WHITESPACE) {
    i++;
  }
  size_t end = count;
  while (end > i && values[end - 1].kind == GMARK_CSS_VALUE_TOKEN && values[end - 1].type == GMARK_CSS_TOKEN_WHITESPACE) {
    end--;
  }
  if (i >= end) {
    return GMARK_CSS_OK;
  }
  if (end - i == 1 && values[i].kind == GMARK_CSS_VALUE_TOKEN && values[i].type == GMARK_CSS_TOKEN_IDENT) {
    const GMARK_CSS_String * w = &values[i].value;
    bool is_true = ident_is(w, "true");
    bool is_false = ident_is(w, "false");
    if (is_true || is_false) {
      GMARK_CSS_Status st = defs_push(defs, name->value.data, name->value.length, is_true ? CSS_DEF_TRUE : CSS_DEF_FALSE, NULL);
      if (st == GMARK_CSS_OK && added) {
        *added = true;
      }
      return st;
    }
  }
  GMARK_CSS_Media_Options mo = options ? *options : gmark_css_media_options_default();
  if (!mo.allocator) {
    mo.allocator = &defs->alloc;
  }
  GMARK_CSS_Media_List * list = NULL;
  GMARK_CSS_Media_Result res;
  GMARK_CSS_Status st = gmark_css_media_list_parse_values(values + i, end - i, &mo, &list, &res);
  gmark_css_media_result_free(&res);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  st = defs_push(defs, name->value.data, name->value.length, CSS_DEF_LIST, list);
  if (st != GMARK_CSS_OK) {
    gmark_css_media_list_free(list);
    return st;
  }
  if (added) {
    *added = true;
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_condition_defs_add_custom_media_text(GMARK_CSS_Condition_Defs * defs, const char * text, size_t length,
    const GMARK_CSS_Media_Options * options, bool * added) {
  if (added) {
    *added = false;
  }
  if (!defs || (length && !text)) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Parse_Options po;
  memset(&po, 0, sizeof po);
  if (options) {
    po = options->parse;
  }
  if (!po.allocator) {
    po.allocator = &defs->alloc;
  }
  GMARK_CSS_Tree * tree = NULL;
  GMARK_CSS_Result pr;
  memset(&pr, 0, sizeof pr);
  GMARK_CSS_Status st = gmark_css_parse_component_values(text ? text : "", length, &po, &tree, &pr);
  gmark_css_result_free(&pr);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  st = gmark_css_condition_defs_add_custom_media(defs, tree->values, tree->value_count, options, added);
  gmark_css_tree_free(tree);
  return st;
}

/* ---- sealing -------------------------------------------------------------- */

static int name_cmp(const char * a, size_t an, const char * b, size_t bn) {
  size_t n = an < bn ? an : bn;
  int c = n ? memcmp(a, b, n) : 0;
  if (c) {
    return c;
  }
  return an < bn ? -1 : (an > bn ? 1 : 0);
}

/// Whether definition `x` sorts before `y`: by name, then by the order they were added. (The context is a parameter and not a global: two threads sealing the definitions of their own
/// conditions objects at once must not read each other's.)
static int winner_cmp(const struct GMARK_CSS_Condition_Defs * d, uint32_t x, uint32_t y) {
  const css_def * a = &d->items[x];
  const css_def * b = &d->items[y];
  int c = name_cmp(a->name, a->name_length, b->name, b->name_length);
  if (c) {
    return c;
  }
  return a->order < b->order ? -1 : (a->order > b->order ? 1 : 0);
}

/// Sort the indexes `all[0..n)` by winner_cmp(): a bottom-up merge sort through a buffer of the same size (the sort is stable and allocates once). False when the buffer cannot be had.
static bool winner_sort(const struct GMARK_CSS_Condition_Defs * d, uint32_t * all, size_t n) {
  if (n < 2) {
    return true;
  }
  uint32_t * tmp = gmark_allocator_malloc(&d->alloc, n * sizeof *tmp);
  if (!tmp) {
    return false;
  }
  uint32_t * from = all;
  uint32_t * to = tmp;
  for (size_t width = 1; width < n; width *= 2) {
    for (size_t lo = 0; lo < n; lo += 2 * width) {
      const size_t mid = lo + width < n ? lo + width : n;
      const size_t hi = lo + 2 * width < n ? lo + 2 * width : n;
      size_t i = lo, j = mid, k = lo;
      while (i < mid && j < hi) {
        to[k++] = winner_cmp(d, from[j], from[i]) < 0 ? from[j++] : from[i++];
      }
      while (i < mid) {
        to[k++] = from[i++];
      }
      while (j < hi) {
        to[k++] = from[j++];
      }
    }
    uint32_t * swap = from;
    from = to;
    to = swap;
  }
  if (from != all) {
    memcpy(all, from, n * sizeof *all);
  }
  gmark_allocator_free(&d->alloc, tmp);
  return true;
}

int css_defs_find(const struct GMARK_CSS_Condition_Defs * d, const char * name, size_t length) {
  size_t lo = 0, hi = d->winner_count;
  while (lo < hi) {
    size_t mid = (lo + hi) / 2;
    const css_def * it = &d->items[d->winner[mid]];
    int c = name_cmp(name, length, it->name, it->name_length);
    if (c == 0) {
      return (int)mid;
    }
    if (c < 0) {
      hi = mid;
    } else {
      lo = mid + 1;
    }
  }
  return -1;
}

bool css_defs_is_cyclic(const struct GMARK_CSS_Condition_Defs * d, size_t w) {
  return d->cyclic[w] != 0;
}

int css_defs_kind(const struct GMARK_CSS_Condition_Defs * d, size_t w) {
  return d->items[d->winner[w]].kind;
}

const struct GMARK_CSS_Media_List_Internal * css_defs_list(const struct GMARK_CSS_Condition_Defs * d, size_t w) {
  return &d->items[d->winner[w]].list->in;
}

/// Mark the winners that lie on a cycle of references (Tarjan's algorithm, with its own stacks).
static GMARK_CSS_Status find_cycles(struct GMARK_CSS_Condition_Defs * d) {
  size_t m = d->winner_count;
  GMARK_Allocator * a = &d->alloc;
  d->cyclic = gmark_allocator_calloc(a, m ? m : 1, 1);
  if (!d->cyclic) {
    return GMARK_CSS_E_OOM;
  }
  if (!m) {
    return GMARK_CSS_OK;
  }
  size_t * start = gmark_allocator_calloc(a, m + 1, sizeof(size_t));
  if (!start) {
    return GMARK_CSS_E_OOM;
  }
  uint32_t * edges = NULL;
  size_t ecap = 0, ecount = 0;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  for (size_t w = 0; w < m && st == GMARK_CSS_OK; w++) {
    start[w] = ecount;
    const css_def * it = &d->items[d->winner[w]];
    if (it->kind != CSS_DEF_LIST) {
      continue;
    }
    const struct GMARK_CSS_Media_List_Internal * in = &it->list->in;
    for (size_t k = 0; k < in->node_count; k++) {
      if (in->nodes[k].kind != MQN_CUSTOM) {
        continue;
      }
      int t = css_defs_find(d, in->nodes[k].text, in->nodes[k].text_length);
      if (t < 0) {
        continue;
      }
      void * grown = edges;
      if (!css_mq_grow(a, &grown, &ecap, ecount, 1, sizeof(uint32_t))) {
        st = GMARK_CSS_E_OOM;
        break;
      }
      edges = grown;
      edges[ecount++] = (uint32_t)t;
    }
  }
  start[m] = ecount;
  int32_t * index = NULL;
  int32_t * low = NULL;
  uint32_t * stk = NULL;
  uint32_t * cs = NULL;
  size_t * cpos = NULL;
  uint8_t * on = NULL;
  if (st == GMARK_CSS_OK) {
    index = gmark_allocator_malloc(a, m * sizeof(int32_t));
    low = gmark_allocator_malloc(a, m * sizeof(int32_t));
    stk = gmark_allocator_malloc(a, m * sizeof(uint32_t));
    cs = gmark_allocator_malloc(a, m * sizeof(uint32_t));
    cpos = gmark_allocator_malloc(a, m * sizeof(size_t));
    on = gmark_allocator_calloc(a, m, 1);
    if (!index || !low || !stk || !cs || !cpos || !on) {
      st = GMARK_CSS_E_OOM;
    }
  }
  if (st == GMARK_CSS_OK) {
    for (size_t i = 0; i < m; i++) {
      index[i] = -1;
    }
    int32_t counter = 0;
    size_t sp = 0, csp = 0;
    for (size_t root = 0; root < m; root++) {
      if (index[root] >= 0) {
        continue;
      }
      cs[csp] = (uint32_t)root;
      cpos[csp] = start[root];
      csp++;
      index[root] = low[root] = counter++;
      stk[sp++] = (uint32_t)root;
      on[root] = 1;
      while (csp) {
        uint32_t v = cs[csp - 1];
        size_t * p = &cpos[csp - 1];
        if (*p < start[v + 1]) {
          uint32_t w = edges[(*p)++];
          if (w == v) {
            d->cyclic[v] = 1;
          }
          if (index[w] < 0) {
            index[w] = low[w] = counter++;
            stk[sp++] = w;
            on[w] = 1;
            cs[csp] = w;
            cpos[csp] = start[w];
            csp++;
          } else if (on[w] && index[w] < low[v]) {
            low[v] = index[w];
          }
        } else {
          if (low[v] == index[v]) {
            size_t members = 0;
            size_t base = sp;
            while (base > 0 && stk[base - 1] != v) {
              base--;
            }
            base--;
            members = sp - base;
            for (size_t k = base; k < sp; k++) {
              on[stk[k]] = 0;
              if (members > 1) {
                d->cyclic[stk[k]] = 1;
              }
            }
            sp = base;
          }
          csp--;
          if (csp) {
            uint32_t parent = cs[csp - 1];
            if (low[v] < low[parent]) {
              low[parent] = low[v];
            }
          }
        }
      }
    }
  }
  gmark_allocator_free(a, start);
  gmark_allocator_free(a, edges);
  gmark_allocator_free(a, index);
  gmark_allocator_free(a, low);
  gmark_allocator_free(a, stk);
  gmark_allocator_free(a, cs);
  gmark_allocator_free(a, cpos);
  gmark_allocator_free(a, on);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  for (size_t w = 0; w < m; w++) {
    d->cycle_count += d->cyclic[w] ? 1 : 0;
  }
  if (d->cycle_count) {
    d->cycles = gmark_allocator_malloc(a, d->cycle_count * sizeof(uint32_t));
    if (!d->cycles) {
      return GMARK_CSS_E_OOM;
    }
    /* In the order of the definitions: scan the items and keep the winners that are cyclic. */
    size_t k = 0;
    for (size_t w = 0; w < m; w++) {
      if (d->cyclic[w]) {
        d->cycles[k++] = (uint32_t)w;
      }
    }
    /* order by the definition's order, not by name */
    for (size_t x = 1; x < k; x++) {
      uint32_t v = d->cycles[x];
      size_t y = x;
      while (y > 0 && d->items[d->winner[d->cycles[y - 1]]].order > d->items[d->winner[v]].order) {
        d->cycles[y] = d->cycles[y - 1];
        y--;
      }
      d->cycles[y] = v;
    }
  }
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status seal(struct GMARK_CSS_Condition_Defs * d) {
  if (d->sealed) {
    return GMARK_CSS_OK;
  }
  uint32_t * all = gmark_allocator_malloc(&d->alloc, (d->count ? d->count : 1) * sizeof(uint32_t));
  if (!all) {
    return GMARK_CSS_E_OOM;
  }
  for (size_t i = 0; i < d->count; i++) {
    all[i] = (uint32_t)i;
  }
  if (!winner_sort(d, all, d->count)) {
    gmark_allocator_free(&d->alloc, all);
    return GMARK_CSS_E_OOM;
  }
  /* The last of each name wins ("the truth value is based on the last one alone"). */
  size_t w = 0;
  for (size_t i = 0; i < d->count; i++) {
    if (i + 1 < d->count) {
      const css_def * a = &d->items[all[i]];
      const css_def * b = &d->items[all[i + 1]];
      if (name_cmp(a->name, a->name_length, b->name, b->name_length) == 0) {
        continue;
      }
    }
    all[w++] = all[i];
  }
  d->winner = all;
  d->winner_count = w;
  GMARK_CSS_Status st = find_cycles(d);
  if (st != GMARK_CSS_OK) {
    gmark_allocator_free(&d->alloc, d->winner);
    gmark_allocator_free(&d->alloc, d->cyclic);
    d->winner = NULL;
    d->cyclic = NULL;
    d->winner_count = 0;
    d->cycle_count = 0;
    return st;
  }
  d->sealed = true;
  return GMARK_CSS_OK;
}

/* ---- the conditions object ------------------------------------------------ */

GMARK_CSS_Conditions_Options gmark_css_conditions_options_default(void) {
  GMARK_CSS_Conditions_Options o;
  memset(&o, 0, sizeof o);
  o.custom_media = true;
  o.max_work = (size_t)1 << 24;
  o.max_container_requests = 4096;
  return o;
}

GMARK_CSS_Status gmark_css_conditions_new(const GMARK_CSS_Registry * registry, const GMARK_CSS_Conditions_Options * options, GMARK_CSS_Conditions ** out) {
  if (!out) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Conditions_Options o = options ? *options : gmark_css_conditions_options_default();
  if (!o.max_work) {
    o.max_work = (size_t)1 << 24;
  }
  if (!o.max_container_requests) {
    o.max_container_requests = 4096;
  }
  GMARK_CSS_Media_Environment env;
  if (o.media) {
    if (gmark_css_media_environment_check(o.media, NULL) != GMARK_CSS_OK) {
      return GMARK_CSS_E_INVALID;
    }
    /* A caller built before a field was added: its struct is shorter, the rest is zero (unsupported). */
    memset(&env, 0, sizeof env);
    size_t n = o.media->size < sizeof env ? o.media->size : sizeof env;
    memcpy(&env, o.media, n);
    env.size = sizeof env;
  } else {
    env = gmark_css_media_environment_default(NULL);
  }
  const GMARK_Allocator * al = o.allocator ? o.allocator : gmark_allocator_default();
  struct GMARK_CSS_Condition_Defs * defs = o.defs;
  if (!defs) {
    if (gmark_css_condition_defs_new(al, &defs) != GMARK_CSS_OK) {
      return GMARK_CSS_E_OOM;
    }
  } else {
    (void)gcu_atomic_int_fetch_add(&defs->refs, 1);
  }
  GMARK_CSS_Status st = seal(defs);
  if (st != GMARK_CSS_OK) {
    defs_unref(defs);
    return st;
  }
  struct GMARK_CSS_Conditions * c = gmark_allocator_calloc(al, 1, sizeof *c);
  if (!c) {
    defs_unref(defs);
    return GMARK_CSS_E_OOM;
  }
  c->alloc = *al;
  gcu_atomic_int_init(&c->refs, 1);
  c->registry = registry;
  c->env = env;
  c->custom_media = o.custom_media;
  c->max_work = o.max_work;
  if (o.policy) {
    c->policy = *o.policy;
  }
  c->iface = o.element_interface;
  c->defs = defs;
  c->max_requests = o.max_container_requests;
  if (o.container && o.container->size >= sizeof(size_t) + sizeof(void *)) {
    /* a caller built before a field was added: its struct is shorter, the rest is zero (absent) */
    const size_t n = o.container->size < sizeof c->container ? o.container->size : sizeof c->container;
    memcpy(&c->container, o.container, n);
    c->container.size = sizeof c->container;
  }
  *out = c;
  return GMARK_CSS_OK;
}

GMARK_CSS_Conditions * gmark_css_conditions_retain(const GMARK_CSS_Conditions * conditions) {
  if (conditions) {
    (void)gcu_atomic_int_fetch_add((GCU_Atomic_Int *)&conditions->refs, 1);
  }
  return (GMARK_CSS_Conditions *)conditions;
}

GMARK_CSS_Conditions * css_conditions_with_defs(const GMARK_CSS_Conditions * base, struct GMARK_CSS_Condition_Defs * defs) {
  if (seal(defs) != GMARK_CSS_OK) {
    return NULL;
  }
  struct GMARK_CSS_Conditions * c = gmark_allocator_malloc(&base->alloc, sizeof *c);
  if (!c) {
    return NULL;
  }
  memcpy(c, base, sizeof *c);
  gcu_atomic_int_init(&c->refs, 1);
  (void)gcu_atomic_int_fetch_add(&defs->refs, 1);
  c->defs = defs;
  return c;
}

void gmark_css_conditions_free(const GMARK_CSS_Conditions * conditions) {
  if (!conditions) {
    return;
  }
  struct GMARK_CSS_Conditions * c = (struct GMARK_CSS_Conditions *)conditions;
  if (gcu_atomic_int_fetch_sub(&c->refs, 1) != 1) {
    return;
  }
  GMARK_Allocator a = c->alloc;
  defs_unref(c->defs);
  gmark_allocator_free(&a, c);
}

const GMARK_CSS_Media_Environment * gmark_css_conditions_media_environment(const GMARK_CSS_Conditions * conditions) {
  return conditions ? &conditions->env : NULL;
}

GMARK_CSS_Status gmark_css_conditions_options(const GMARK_CSS_Conditions * conditions, GMARK_CSS_Conditions_Options * out) {
  if (!conditions || !out) {
    return GMARK_CSS_E_INVALID;
  }
  memset(out, 0, sizeof *out);
  out->allocator = &conditions->alloc;
  out->media = &conditions->env;
  out->defs = conditions->defs;
  out->custom_media = conditions->custom_media;
  out->policy = &conditions->policy;
  out->element_interface = conditions->iface;
  out->max_work = conditions->max_work;
  out->container = conditions->container.size ? &conditions->container : NULL;
  out->max_container_requests = conditions->max_requests;
  return GMARK_CSS_OK;
}

size_t gmark_css_conditions_cycle_count(const GMARK_CSS_Conditions * conditions) {
  return conditions ? conditions->defs->cycle_count : 0;
}

const char * gmark_css_conditions_cycle_name(const GMARK_CSS_Conditions * conditions, size_t index) {
  if (!conditions || index >= conditions->defs->cycle_count) {
    return NULL;
  }
  const struct GMARK_CSS_Condition_Defs * d = conditions->defs;
  return d->items[d->winner[d->cycles[index]]].name;
}

GMARK_CSS_Status css_conditions_prepare_call(const GMARK_CSS_Conditions * c, GMARK_CSS_Condition_Call * call) {
  struct GMARK_CSS_Condition_Call_Internal * ci = call->internal;
  if (!ci) {
    ci = gmark_allocator_calloc(&c->alloc, 1, sizeof(struct GMARK_CSS_Condition_Call_Internal));
    if (!ci) {
      return GMARK_CSS_E_OOM;
    }
    ci->alloc = c->alloc;
    call->internal = ci;
  }
  size_t need = c->defs->winner_count;
  if (ci->owner != c->defs || ci->memo_n != need) {
    gmark_allocator_free(&ci->alloc, ci->memo);
    ci->memo = gmark_allocator_calloc(&ci->alloc, need ? need : 1, 1);
    if (!ci->memo) {
      ci->memo_n = 0;
      ci->owner = NULL;
      return GMARK_CSS_E_OOM;
    }
    ci->memo_n = need;
    ci->owner = c->defs;
  }
  css_decl_memo_clear(ci); /* the declarations of one evaluation: the policy and the registry they were answered with belong to the conditions object */
  call->work = 0;
  call->detail = NULL;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_conditions_evaluate_query(const GMARK_CSS_Conditions * c, const GMARK_CSS_Media_List * list, size_t index,
    GMARK_CSS_Condition_Call * call, GMARK_CSS_Tristate * result) {
  if (!c || !list || !result || index >= list->in.root_count) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Condition_Call local;
  if (!call) {
    gmark_css_condition_call_init(&local);
    call = &local;
  }
  GMARK_CSS_Status st = css_conditions_prepare_call(c, call);
  if (st == GMARK_CSS_OK) {
    st = css_conditions_eval_query(c, call, &list->in, list->in.roots[index], result);
  }
  if (call == &local) {
    gmark_css_condition_call_free(&local);
  }
  return st;
}

GMARK_CSS_Status gmark_css_conditions_matches_list(const GMARK_CSS_Conditions * c, const GMARK_CSS_Media_List * list, GMARK_CSS_Condition_Call * call, bool * matches) {
  if (!c || !list || !matches) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Condition_Call local;
  if (!call) {
    gmark_css_condition_call_init(&local);
    call = &local;
  }
  GMARK_CSS_Status st = css_conditions_prepare_call(c, call);
  bool any = list->in.root_count == 0; /* the empty list is true */
  size_t work = 0;
  for (size_t i = 0; st == GMARK_CSS_OK && i < list->in.root_count && !any; i++) {
    GMARK_CSS_Tristate t;
    st = css_conditions_eval_query(c, call, &list->in, list->in.roots[i], &t);
    work += call->work;
    if (st == GMARK_CSS_OK && t == GMARK_CSS_TRI_TRUE) {
      any = true;
    }
  }
  if (st == GMARK_CSS_OK) {
    *matches = any;
    call->work = work;
  }
  if (call == &local) {
    gmark_css_condition_call_free(&local);
  }
  return st;
}

GMARK_CSS_Status gmark_css_conditions_matches_media(const GMARK_CSS_Conditions * c, const char * text, size_t length, GMARK_CSS_Condition_Call * call, bool * matches) {
  if (!c || !matches || (length && !text)) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Media_Options o = gmark_css_media_options_default();
  o.allocator = &c->alloc;
  GMARK_CSS_Media_List * list = NULL;
  GMARK_CSS_Status st = gmark_css_media_list_parse(text, length, &o, &list, NULL);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  st = gmark_css_conditions_matches_list(c, list, call, matches);
  gmark_css_media_list_free(list);
  return st;
}

void gmark_css_media_list_dependencies(const GMARK_CSS_Media_List * list, GMARK_CSS_Condition_Dependencies * out) {
  if (!out) {
    return;
  }
  memset(out, 0, sizeof *out);
  if (!list) {
    return;
  }
  const struct GMARK_CSS_Media_List_Internal * in = &list->in;
  out->environment = in->dependencies;
  out->features[0] = in->features_lo;
  out->features[1] = in->features_hi;
  for (size_t i = 0; i < in->node_count; i++) {
    if (in->nodes[i].kind == MQN_CUSTOM) {
      out->custom_media = true;
    } else if (in->nodes[i].kind == MQN_ENCLOSED && in->nodes[i].name) {
      out->unknown_features = true;
      out->environment |= 1u << MQD_EXTENSION;
    }
  }
}

/// The argument of `media()` (Values 5: `media( <media-feature> | <media-condition> )`, the parentheses of `( <media-feature> )` being part of the boolean grammar): a media query
/// that is valid, else the text as a feature in parentheses (`height <= 600px`, `min-color: 1`), else the invalid query, which never matches.
static GMARK_CSS_Status media_argument(const GMARK_CSS_Conditions * c, const GMARK_CSS_String * text, bool * matches) {
  GMARK_CSS_Media_Options o = gmark_css_media_options_default();
  o.allocator = &c->alloc;
  GMARK_CSS_Media_List * list = NULL;
  GMARK_CSS_Status st = gmark_css_media_list_parse(text->data, text->length, &o, &list, NULL);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (text->length && text->length < SIZE_MAX - 2 && gmark_css_media_list_query_count(list) == 1 && gmark_css_media_list_query_replaced(list, 0)) {
    char * wrapped = gmark_allocator_malloc(&c->alloc, text->length + 2);
    if (!wrapped) {
      gmark_css_media_list_free(list);
      return GMARK_CSS_E_OOM;
    }
    wrapped[0] = '(';
    memcpy(wrapped + 1, text->data, text->length);
    wrapped[text->length + 1] = ')';
    GMARK_CSS_Media_List * feature = NULL;
    st = gmark_css_media_list_parse(wrapped, text->length + 2, &o, &feature, NULL);
    gmark_allocator_free(&c->alloc, wrapped);
    if (st != GMARK_CSS_OK) {
      gmark_css_media_list_free(list);
      return st;
    }
    if (gmark_css_media_list_query_count(feature) == 1 && !gmark_css_media_list_query_replaced(feature, 0)) {
      gmark_css_media_list_free(list);
      list = feature;
    }
    else {
      gmark_css_media_list_free(feature);
    }
  }
  st = gmark_css_conditions_matches_list(c, list, NULL, matches);
  gmark_css_media_list_free(list);
  return st;
}

GMARK_CSS_Tristate gmark_css_conditions_condition(const GMARK_CSS_Conditions * c, GMARK_CSS_Condition_Kind kind, const GMARK_CSS_String * text) {
  if (!c || !text || (kind != GMARK_CSS_CONDITION_MEDIA && kind != GMARK_CSS_CONDITION_SUPPORTS && kind != GMARK_CSS_CONDITION_WHEN)) {
    return GMARK_CSS_TRI_UNKNOWN;
  }
  if (kind == GMARK_CSS_CONDITION_WHEN) {
    GMARK_CSS_Media_Options o = gmark_css_media_options_default();
    o.allocator = &c->alloc;
    GMARK_CSS_Boolean_Condition * condition = NULL;
    GMARK_CSS_Tristate t = GMARK_CSS_TRI_UNKNOWN;
    if (gmark_css_when_parse(text->data, text->length, &o, &condition, NULL) != GMARK_CSS_OK || gmark_css_conditions_evaluate_boolean(c, condition, NULL, &t) != GMARK_CSS_OK) {
      t = GMARK_CSS_TRI_UNKNOWN;
    }
    gmark_css_media_list_free(condition);
    return t;
  }
  bool m = false;
  GMARK_CSS_Status st;
  if (kind == GMARK_CSS_CONDITION_MEDIA) {
    st = media_argument(c, text, &m);
  }
  else {
    st = gmark_css_conditions_supports_text(c, text->data, text->length, &m);
  }
  if (st != GMARK_CSS_OK) {
    return GMARK_CSS_TRI_UNKNOWN;
  }
  return m ? GMARK_CSS_TRI_TRUE : GMARK_CSS_TRI_FALSE;
}

GMARK_CSS_Status gmark_css_conditions_evaluate_boolean(const GMARK_CSS_Conditions * c, const GMARK_CSS_Boolean_Condition * cond, GMARK_CSS_Condition_Call * call,
    GMARK_CSS_Tristate * result) {
  return gmark_css_conditions_evaluate_query(c, cond, 0, call, result);
}

GMARK_CSS_Status gmark_css_conditions_evaluate_supports(const GMARK_CSS_Conditions * c, const GMARK_CSS_Supports_Condition * cond, GMARK_CSS_Condition_Call * call,
    GMARK_CSS_Tristate * result) {
  return gmark_css_conditions_evaluate_query(c, cond, 0, call, result);
}

GMARK_CSS_Status gmark_css_conditions_supports_text(const GMARK_CSS_Conditions * c, const char * text, size_t length, bool * result) {
  if (!c || !result || (length && !text)) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Media_Options o = gmark_css_media_options_default();
  o.allocator = &c->alloc;
  GMARK_CSS_Supports_Condition * cond = NULL;
  GMARK_CSS_Status st = gmark_css_supports_parse(text, length, true, &o, &cond, NULL);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  GMARK_CSS_Tristate t = GMARK_CSS_TRI_UNKNOWN;
  st = gmark_css_conditions_evaluate_supports(c, cond, NULL, &t);
  gmark_css_media_list_free(cond);
  if (st == GMARK_CSS_OK) {
    *result = t == GMARK_CSS_TRI_TRUE;
  }
  return st;
}

GMARK_CSS_Status gmark_css_conditions_condition_element(const GMARK_CSS_Conditions * c, GMARK_CSS_Condition_Kind kind, const GMARK_CSS_String * text,
    GMARK_CSS_Element_Handle element, GMARK_CSS_Condition_Call * call, GMARK_CSS_Tristate * answer, const char ** detail) {
  if (!answer) {
    return GMARK_CSS_E_INVALID;
  }
  if (detail) {
    *detail = NULL;
  }
  *answer = GMARK_CSS_TRI_UNKNOWN;
  if (kind != GMARK_CSS_CONDITION_CONTAINER && kind != GMARK_CSS_CONDITION_CONTAINER_PSEUDO) {
    *answer = gmark_css_conditions_condition(c, kind, text);
    return GMARK_CSS_OK;
  }
  css_cq_note_condition_helper();
  *answer = GMARK_CSS_TRI_FALSE;
  if (!c || !text || !element) {
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Media_Options o = gmark_css_media_options_default();
  o.allocator = &c->alloc;
  GMARK_CSS_Container_Query * query = NULL;
  GMARK_CSS_Status st = gmark_css_container_parse(text->data, text->length, &o, &query, NULL);
  if (st == GMARK_CSS_E_OOM) {
    return st;
  }
  if (st != GMARK_CSS_OK) {
    return GMARK_CSS_OK;   /* not a container condition: false, as the rule is invalid */
  }
  bool matches = false;
  GMARK_CSS_Condition_Call local;
  gmark_css_condition_call_init(&local);
  GMARK_CSS_Condition_Call * use = call ? call : &local;
  st = gmark_css_conditions_evaluate_container(c, query, element, kind == GMARK_CSS_CONDITION_CONTAINER_PSEUDO, use, &matches);
  if (st == GMARK_CSS_E_UNSUPPORTED && detail) {
    *detail = use->detail;
  }
  gmark_css_media_list_free(query);
  gmark_css_condition_call_free(&local);
  if (st == GMARK_CSS_OK) {
    *answer = matches ? GMARK_CSS_TRI_TRUE : GMARK_CSS_TRI_FALSE;
  }
  return st;
}

static GMARK_CSS_Tristate hook(void * user, GMARK_CSS_Condition_Kind kind, const GMARK_CSS_String * text, GMARK_CSS_Element_Handle element) {
  GMARK_CSS_Tristate answer = GMARK_CSS_TRI_UNKNOWN;
  return gmark_css_conditions_condition_element(user, kind, text, element, NULL, &answer, NULL) == GMARK_CSS_OK ? answer : GMARK_CSS_TRI_UNKNOWN;
}

static GMARK_CSS_Status hook_status(void * user, GMARK_CSS_Condition_Kind kind, const GMARK_CSS_String * text, GMARK_CSS_Element_Handle element, GMARK_CSS_Tristate * answer,
    const char ** detail) {
  return gmark_css_conditions_condition_element(user, kind, text, element, NULL, answer, detail);
}

void gmark_css_conditions_environment_hook(const GMARK_CSS_Conditions * conditions, GMARK_CSS_Environment * env) {
  if (!env) {
    return;
  }
  env->condition = hook;
  env->condition_status = hook_status;
  env->user = (void *)conditions;
}

GMARK_CSS_Status gmark_css_conditions_active_rule_status(void * user, const GMARK_CSS_Rule * rule, bool * applies) {
  const GMARK_CSS_Conditions * c = user;
  *applies = false;
  if (!c || !rule || rule->kind != GMARK_CSS_RULE_AT) {
    return GMARK_CSS_OK;
  }
  const GMARK_CSS_String * nm = &rule->name;
  GMARK_CSS_Media_Options o = gmark_css_media_options_default();
  o.allocator = &c->alloc;
  if (ident_is(nm, "media")) {
    GMARK_CSS_Media_List * list = NULL;
    GMARK_CSS_Status st = gmark_css_media_list_parse_values(rule->prelude, rule->prelude_count, &o, &list, NULL);
    if (st == GMARK_CSS_E_OOM) {
      return st;
    }
    if (st != GMARK_CSS_OK) {
      return GMARK_CSS_OK;   /* a prelude that is not a media query list does not apply */
    }
    bool result = false;
    st = gmark_css_conditions_matches_list(c, list, NULL, &result);
    gmark_css_media_list_free(list);
    if (st == GMARK_CSS_E_OOM) {
      return st;
    }
    *applies = st == GMARK_CSS_OK && result;
    return GMARK_CSS_OK;
  }
  if (ident_is(nm, "supports") || ident_is(nm, "when") || ident_is(nm, "else")) {
    const bool is_supports = ident_is(nm, "supports");
    bool bare = ident_is(nm, "else");   /* white space is all an @else without a condition has before its block */
    for (size_t i = 0; bare && i < rule->prelude_count; i++) {
      bare = rule->prelude[i].kind == GMARK_CSS_VALUE_TOKEN && rule->prelude[i].type == GMARK_CSS_TOKEN_WHITESPACE;
    }
    if (bare) {
      *applies = true;
      return GMARK_CSS_OK;
    }
    GMARK_CSS_Media_List * cond = NULL;
    GMARK_CSS_Status st = is_supports ? gmark_css_supports_parse_values(rule->prelude, rule->prelude_count, false, &o, &cond, NULL)
                                      : gmark_css_when_parse_values(rule->prelude, rule->prelude_count, &o, &cond, NULL);
    if (st == GMARK_CSS_E_OOM) {
      return st;
    }
    if (st != GMARK_CSS_OK) {
      return GMARK_CSS_OK;
    }
    GMARK_CSS_Tristate t = GMARK_CSS_TRI_UNKNOWN;
    st = gmark_css_conditions_evaluate_query(c, cond, 0, NULL, &t);
    gmark_css_media_list_free(cond);
    if (st == GMARK_CSS_E_OOM) {
      return st;
    }
    *applies = st == GMARK_CSS_OK && t == GMARK_CSS_TRI_TRUE;
    return GMARK_CSS_OK;
  }
  if (ident_is(nm, "document") || ident_is(nm, "-moz-document")) {
    return GMARK_CSS_OK;
  }
  *applies = true;   /* @container and @starting-style depend on the element; the rest is not a condition */
  return GMARK_CSS_OK;
}

bool gmark_css_conditions_active_rule(void * user, const GMARK_CSS_Rule * rule) {
  bool applies = false;
  return gmark_css_conditions_active_rule_status(user, rule, &applies) == GMARK_CSS_OK && applies;
}
