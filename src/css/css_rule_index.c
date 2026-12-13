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
 * The rule index (css_sheet.h): the sheets of a document merged into one order of appearance and one layer order for each tree scope, and the records of each scope in buckets
 * by the id, a class or the local name of the subject, so that an element tests the records of the keys it has, and the rules with no key.
 *
 * Reading is const and takes the caches of the caller's match context, so any number of threads may collect from one frozen index, each with a context of its own.
 */

#include <stdlib.h>
#include <string.h>

#include <ghoti.io/cutil/atomic.h>

#include "css_cq_unit.h"
#include "css_container_internal.h"
#include "css_container_reads.h"
#include "css_html_hints_internal.h"
#include "css_html_ua_internal.h"
#include "css_pseudo_apply.h"
#include "css_registry_internal.h"
#include "css_sheet_internal.h"

#include <ghoti.io/markup/css/css_html_ua.h>

#define DEF_MAX_RECORDS ((size_t)16777216)
#define MAX_PLACE_DEPTH ((size_t)70)

typedef struct {
  char * key;
  size_t len;
  uint32_t * v;
  size_t n, cap;
} bucket;

typedef struct {
  bucket * b;
  size_t nb, capb;
  int32_t * slots;
  size_t nslots;
} bmap;

typedef struct {
  uint32_t * v;
  size_t n, cap;
} u32vec;

typedef struct {
  const void * scope;       ///< The scope handle; NULL: the document.
  uint32_t context;
  bool shadow;
  const void * parent_scope;
  GMARK_CSS_Layer_Registry * layers;
  bool own_layers;
  bmap ids, classes, tags;
  u32vec other, host, slotted, part;
} group;

typedef struct {
  GMARK_CSS_Sheet * sheet;
  GMARK_CSS_Origin origin;
  uint32_t number;
  group * g;
  uint32_t * lmap;
  size_t lmap_n;
  GMARK_CSS_Element_Handle implicit_root;
  bool owned;                 ///< The index holds an owner of the sheet (the sheets it imports are owned by it).
  uint8_t * tv;               ///< By condition node (id): the truth of the node's chain for the index's conditions, TV_* bits. NULL: the sheet has no node.
  const sheet_scope * scope0; ///< The `@scope` an `@import ... scope()` wraps the sheet in (NULL: none): a record with no scope of its own is in it.
  size_t live;                ///< Records of the sheet whose chain is not false.
  bool hint;                  ///< The HTML Standard's rules that apply as presentational hints (gmark_css_rule_index_add_html_presentational_hints()).
  size_t uid;                 ///< Process-unique: what a match context remembers for a placement is not taken for another's, made where a freed one was.
} placed;

/// Serials of placements. Zero is a valid initial value of an atomic.
static GCU_Atomic_Size placement_counter;

/// Bits of a placement's per-node truth.
#define TV_OK 0x1u        ///< The node and every node it is inside hold (a container node holds here: the element decides later).
#define TV_ELEM 0x2u      ///< The chain has a container node.
#define TV_TAKEN 0x4u     ///< `@when` / `@else`: this rule or an earlier rule of its chain is true (what the next `@else` asks).
#define TV_STARTING 0x8u  ///< The chain has `@starting-style`.

typedef struct {
  uint32_t pl, rec;
} entry;

struct req_slot {
  const char * name;
  size_t len;
  uint32_t mask;
};

struct GMARK_CSS_Rule_Index {
  GCU_Atomic_Int refs;               ///< Owners: 1 when made; gmark_css_rule_index_retain() adds one, gmark_css_rule_index_free() releases one.
  const GMARK_CSS_Registry * registry;
  GMARK_Allocator alloc;
  GMARK_CSS_Rule_Index_Options opt;
  placed ** pls;
  size_t npl, cappl;
  group ** groups;
  size_t ng, capg;
  int32_t * gslots; ///< By scope handle, built when frozen.
  size_t ngslots;
  entry * all;
  size_t nall;
  size_t total;
  uint64_t seed;
  const GMARK_CSS_Conditions * cond;  ///< The evaluator (retained); NULL: none.
  GMARK_CSS_Condition_Call call;      ///< The memo of the evaluations as sheets are added (the custom media are evaluated once).
  sheet_scope ** scopes;              ///< Scopes made for imports that are themselves in a scope (owned).
  size_t nscopes, capscopes;
  struct req_slot * reqs;             ///< The distinct container requests of the index, for the limit.
  size_t nreqs, capreqs;
  bool frozen, failed, has_shadow;
  bool has_starting; ///< some sheet has an `@starting-style` rule (gmark_css_rule_index_has_starting_style())
  bool has_part; ///< some sheet, a document's too, has a rule ending in `::part()`: it reaches into shadow trees whether or not one has a sheet of its own
  unsigned html_ua; ///< the kinds of the HTML Standard's sheets held in the user-agent origin, bits `1u << kind` (css_rule_index_html_ua_kinds())
  bool has_pseudo_subject; ///< some rule has a pseudo-element in the compound that is its subject (gmark_css_rule_index_has_pseudo_element_rules())
};

GMARK_CSS_Rule_Index_Options gmark_css_rule_index_options_default(void) {
  GMARK_CSS_Rule_Index_Options o;
  memset(&o, 0, sizeof o);
  o.max_records = DEF_MAX_RECORDS;
  return o;
}

/* ---- small containers ------------------------------------------------------------------------------------- */

static bool vgrow(const GMARK_Allocator * a, void ** p, size_t * cap, size_t need, size_t elem) {
  if (need <= *cap) {
    return true;
  }
  size_t n = *cap ? *cap * 2 : 8;
  while (n < need) {
    n *= 2;
  }
  if (n > ((size_t)-1) / elem) {
    return false;
  }
  void * q = gmark_allocator_realloc(a, *p, n * elem);
  if (!q) {
    return false;
  }
  *p = q;
  *cap = n;
  return true;
}

static bool vpush(const GMARK_Allocator * a, u32vec * v, uint32_t x) {
  void * grown = v->v;
  if (!vgrow(a, &grown, &v->cap, v->n + 1, sizeof *v->v)) {
    return false;
  }
  v->v = grown;
  v->v[v->n++] = x;
  return true;
}

static uint64_t mix(uint64_t x) {
  x ^= x >> 33;
  x *= 0xff51afd7ed558ccdull;
  x ^= x >> 33;
  x *= 0xc4ceb9fe1a85ec53ull;
  x ^= x >> 33;
  return x;
}

static uint64_t khash(uint64_t seed, const char * k, size_t n) {
  uint64_t h = 0xcbf29ce484222325ull ^ mix(seed);
  for (size_t i = 0; i < n; i++) {
    h ^= (unsigned char)k[i];
    h *= 0x100000001b3ull;
  }
  return mix(h ^ seed);
}

static bucket * bmap_find(const bmap * m, uint64_t seed, const char * k, size_t n) {
  if (!m->nslots) {
    return NULL;
  }
  size_t i = (size_t)(khash(seed, k, n) & (m->nslots - 1));
  for (;;) {
    const int32_t s = m->slots[i];
    if (s < 0) {
      return NULL;
    }
    bucket * b = &m->b[s];
    if (b->len == n && memcmp(b->key, k, n) == 0) {
      return b;
    }
    i = (i + 1) & (m->nslots - 1);
  }
}

static bucket * bmap_get(const GMARK_Allocator * a, bmap * m, uint64_t seed, const char * k, size_t n) {
  bucket * f = bmap_find(m, seed, k, n);
  if (f) {
    return f;
  }
  if ((m->nb + 1) * 2 > m->nslots) {
    const size_t ns = m->nslots ? m->nslots * 2 : 16;
    int32_t * sl = gmark_allocator_malloc(a, ns * sizeof *sl);
    if (!sl) {
      return NULL;
    }
    memset(sl, 0xff, ns * sizeof *sl);
    for (size_t j = 0; j < m->nb; j++) {
      size_t i = (size_t)(khash(seed, m->b[j].key, m->b[j].len) & (ns - 1));
      while (sl[i] >= 0) {
        i = (i + 1) & (ns - 1);
      }
      sl[i] = (int32_t)j;
    }
    gmark_allocator_free(a, m->slots);
    m->slots = sl;
    m->nslots = ns;
  }
  void * grown = m->b;
  if (!vgrow(a, &grown, &m->capb, m->nb + 1, sizeof *m->b)) {
    return NULL;
  }
  m->b = grown;
  char * kc = gmark_allocator_malloc(a, n + 1);
  if (!kc) {
    return NULL;
  }
  memcpy(kc, k, n);
  kc[n] = '\0';
  bucket * b = &m->b[m->nb];
  memset(b, 0, sizeof *b);
  b->key = kc;
  b->len = n;
  size_t i = (size_t)(khash(seed, k, n) & (m->nslots - 1));
  while (m->slots[i] >= 0) {
    i = (i + 1) & (m->nslots - 1);
  }
  m->slots[i] = (int32_t)m->nb;
  m->nb++;
  return b;
}

static void bmap_free(const GMARK_Allocator * a, bmap * m) {
  for (size_t i = 0; i < m->nb; i++) {
    gmark_allocator_free(a, m->b[i].key);
    gmark_allocator_free(a, m->b[i].v);
  }
  gmark_allocator_free(a, m->b);
  gmark_allocator_free(a, m->slots);
  memset(m, 0, sizeof *m);
}

/* ---- the index ----------------------------------------------------------------------------------------------- */

static void group_free(const GMARK_Allocator * a, group * g) {
  if (!g) {
    return;
  }
  bmap_free(a, &g->ids);
  bmap_free(a, &g->classes);
  bmap_free(a, &g->tags);
  gmark_allocator_free(a, g->other.v);
  gmark_allocator_free(a, g->host.v);
  gmark_allocator_free(a, g->slotted.v);
  gmark_allocator_free(a, g->part.v);
  if (g->own_layers) {
    gmark_css_layer_registry_free(g->layers);
  }
  gmark_allocator_free(a, g);
}

GMARK_CSS_Status gmark_css_rule_index_new(const GMARK_CSS_Registry * registry, const GMARK_CSS_Rule_Index_Options * options, GMARK_CSS_Rule_Index ** out) {
  if (!registry || !out) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Rule_Index_Options o = options ? *options : gmark_css_rule_index_options_default();
  const GMARK_Allocator alloc = o.allocator ? *o.allocator : *css_registry_allocator(registry);
  GMARK_CSS_Rule_Index * x = gmark_allocator_calloc(&alloc, 1, sizeof *x);
  if (!x) {
    return GMARK_CSS_E_OOM;
  }
  gcu_atomic_int_init(&x->refs, 1);
  x->registry = registry;
  x->alloc = alloc;
  x->opt = o;
  x->opt.allocator = NULL;
  x->cond = o.conditions ? gmark_css_conditions_retain(o.conditions) : NULL;
  x->opt.conditions = x->cond;
  if (!x->opt.max_records) {
    x->opt.max_records = DEF_MAX_RECORDS;
  }
  x->seed = mix((uint64_t)(uintptr_t)x ^ ((uint64_t)(uintptr_t)&o << 1));
  *out = x;
  return GMARK_CSS_OK;
}

GMARK_CSS_Rule_Index * gmark_css_rule_index_retain(GMARK_CSS_Rule_Index * x) {
  if (x) {
    (void)gcu_atomic_int_fetch_add(&x->refs, 1);
  }
  return x;
}

void gmark_css_rule_index_free(GMARK_CSS_Rule_Index * x) {
  if (!x) {
    return;
  }
  if (gcu_atomic_int_fetch_sub(&x->refs, 1) != 1) {
    return;
  }
  const GMARK_Allocator a = x->alloc;
  for (size_t i = 0; i < x->npl; i++) {
    placed * p = x->pls[i];
    if (!p) {
      continue;
    }
    if (p->owned) {
      gmark_css_sheet_free(p->sheet);
    }
    gmark_allocator_free(&a, p->lmap);
    gmark_allocator_free(&a, p->tv);
    gmark_allocator_free(&a, p);
  }
  for (size_t i = 0; i < x->ng; i++) {
    group_free(&a, x->groups[i]);
  }
  for (size_t i = 0; i < x->nscopes; i++) {
    gmark_allocator_free(&a, x->scopes[i]);
  }
  gmark_allocator_free(&a, x->scopes);
  gmark_allocator_free(&a, x->reqs);
  gmark_css_condition_call_free(&x->call);
  gmark_css_conditions_free(x->cond);
  gmark_allocator_free(&a, x->pls);
  gmark_allocator_free(&a, x->groups);
  gmark_allocator_free(&a, x->gslots);
  gmark_allocator_free(&a, x->all);
  gmark_allocator_free(&a, x);
}

static GMARK_CSS_Status ires(GMARK_CSS_Rule_Index_Result * r, GMARK_CSS_Status st, const char * name, const char * detail) {
  if (r) {
    r->status = st;
    r->message = gmark_css_status_string(st);
    if (name) {
      css_copy_name(r->name, sizeof r->name, name);
    }
    r->detail = detail;
  }
  return st;
}

static void ires_init(GMARK_CSS_Rule_Index_Result * r) {
  if (r) {
    memset(r, 0, sizeof *r);
    r->message = gmark_css_status_string(GMARK_CSS_OK);
  }
}

static group * find_group_scope(const GMARK_CSS_Rule_Index * x, const void * scope) {
  if (x->gslots) {
    size_t i = (size_t)(mix((uint64_t)(uintptr_t)scope ^ x->seed) & (x->ngslots - 1));
    for (;;) {
      const int32_t s = x->gslots[i];
      if (s < 0) {
        return NULL;
      }
      if (x->groups[s]->scope == scope) {
        return x->groups[s];
      }
      i = (i + 1) & (x->ngslots - 1);
    }
  }
  for (size_t i = 0; i < x->ng; i++) {
    if (x->groups[i]->scope == scope) {
      return x->groups[i];
    }
  }
  return NULL;
}

/// The result of a failed evaluation: the status with the callback or unit that was needed.
static GMARK_CSS_Status eval_failure(GMARK_CSS_Rule_Index_Result * res, GMARK_CSS_Status st, const GMARK_CSS_Condition_Call * call) {
  return ires(res, st, call->detail ? call->detail : "condition", st == GMARK_CSS_E_UNSUPPORTED ? "a condition needs something the conditions object lacks" : NULL);
}

static uint64_t req_hash(const char * name, size_t len, uint32_t mask) {
  uint64_t h = 0xcbf29ce484222325ull ^ mask;
  for (size_t i = 0; i < len; i++) {
    h ^= (unsigned char)name[i];
    h *= 0x100000001b3ull;
  }
  return mix(h);
}

/// Count a container request, once for each distinct (name, kinds); more than the conditions object allows is GMARK_CSS_E_LIMIT_CONTAINER.
static GMARK_CSS_Status note_request(GMARK_CSS_Rule_Index * x, const char * name, size_t len, uint32_t mask, GMARK_CSS_Rule_Index_Result * res) {
  if (!x->cond) {
    return GMARK_CSS_OK;
  }
  const size_t limit = x->cond->max_requests;
  if (x->capreqs == 0) {
    x->capreqs = 64;
    x->reqs = gmark_allocator_calloc(&x->alloc, x->capreqs, sizeof *x->reqs);
    if (!x->reqs) {
      x->capreqs = 0;
      return ires(res, GMARK_CSS_E_OOM, NULL, NULL);
    }
  }
  size_t i = (size_t)(req_hash(name, len, mask) & (x->capreqs - 1));
  while (x->reqs[i].len || x->reqs[i].mask || x->reqs[i].name) {
    if (x->reqs[i].mask == mask && x->reqs[i].len == len && (len == 0 || memcmp(x->reqs[i].name, name, len) == 0)) {
      return GMARK_CSS_OK;
    }
    i = (i + 1) & (x->capreqs - 1);
  }
  if (x->nreqs >= limit) {
    return ires(res, GMARK_CSS_E_LIMIT_CONTAINER, "max_container_requests", "the index has more distinct container requests than the conditions object allows");
  }
  if ((x->nreqs + 1) * 2 > x->capreqs) {
    const size_t nc = x->capreqs * 2;
    struct req_slot * n = gmark_allocator_calloc(&x->alloc, nc, sizeof *n);
    if (!n) {
      return ires(res, GMARK_CSS_E_OOM, NULL, NULL);
    }
    for (size_t k = 0; k < x->capreqs; k++) {
      const struct req_slot * e = &x->reqs[k];
      if (e->len || e->mask || e->name) {
        size_t m = (size_t)(req_hash(e->name, e->len, e->mask) & (nc - 1));
        while (n[m].len || n[m].mask || n[m].name) {
          m = (m + 1) & (nc - 1);
        }
        n[m] = *e;
      }
    }
    gmark_allocator_free(&x->alloc, x->reqs);
    x->reqs = n;
    x->capreqs = nc;
    i = (size_t)(req_hash(name, len, mask) & (nc - 1));
    while (x->reqs[i].len || x->reqs[i].mask || x->reqs[i].name) {
      i = (i + 1) & (nc - 1);
    }
  }
  x->reqs[i] = (struct req_slot){name ? name : "", len, mask ? mask : 0x80u};
  x->nreqs++;
  return GMARK_CSS_OK;
}

/// Evaluate every condition node of a sheet, once and in order (a node is met after the node it is inside and after the rule before it in its chain), into the placement's `tv`.
static GMARK_CSS_Status evaluate_nodes(GMARK_CSS_Rule_Index * x, placed * p, GMARK_CSS_Rule_Index_Result * res) {
  const GMARK_CSS_Sheet * sheet = p->sheet;
  if (sheet->nconds == 0) {
    return GMARK_CSS_OK;
  }
  if (!x->cond) {
    return ires(res, GMARK_CSS_E_UNSUPPORTED, "conditions", "a sheet holds conditional rules and the index was made without a conditions object to evaluate them");
  }
  p->tv = gmark_allocator_calloc(&x->alloc, sheet->nconds + 1, 1);
  if (!p->tv) {
    return ires(res, GMARK_CSS_E_OOM, NULL, NULL);
  }
  if (css_conditions_prepare_call(x->cond, &x->call) != GMARK_CSS_OK) {
    return ires(res, GMARK_CSS_E_OOM, NULL, NULL);
  }
  for (uint32_t id = 1; id <= sheet->nconds; id++) {
    const sheet_cond * c = &sheet->conds[id - 1];
    if (c->kind == SCK_STARTING_STYLE) {
      x->has_starting = true;
    }
    const uint8_t pt = c->parent ? p->tv[c->parent] : (uint8_t)TV_OK;
    bool own = false;
    GMARK_CSS_Tristate t = GMARK_CSS_TRI_UNKNOWN;
    GMARK_CSS_Status st = GMARK_CSS_OK;
    bool needs = pt & TV_OK; /* a node inside a false node is false whatever it says: it is not evaluated (and cannot fail) */
    switch ((sheet_cond_kind)c->kind) {
    case SCK_MEDIA:
      if (needs) {
        st = gmark_css_conditions_matches_list(x->cond, c->list, &x->call, &own);
      }
      break;
    case SCK_SUPPORTS:
      if (needs) {
        st = gmark_css_conditions_evaluate_supports(x->cond, c->list, &x->call, &t);
        own = t == GMARK_CSS_TRI_TRUE;
      }
      break;
    case SCK_WHEN:
      if (!c->list) {
        own = true; /* a bare @else */
      }
      else if (needs) {
        st = gmark_css_conditions_evaluate_boolean(x->cond, c->list, &x->call, &t);
        own = t == GMARK_CSS_TRI_TRUE;
      }
      break;
    case SCK_IMPORT:
      if (needs) {
        own = true;
        if (c->list2) {
          st = gmark_css_conditions_evaluate_supports(x->cond, c->list2, &x->call, &t);
          own = t == GMARK_CSS_TRI_TRUE;
        }
        if (st == GMARK_CSS_OK && own && c->list) {
          st = gmark_css_conditions_matches_list(x->cond, c->list, &x->call, &own);
        }
      }
      break;
    case SCK_CONTAINER:
      own = true;
      for (size_t k = 0; c->list && k < c->list->in.root_count; k++) {
        const mq_node * q = &c->list->in.nodes[c->list->in.roots[k]];
        if (!(q->flags & MQF_REPLACED) && !(q->bits & MQC_UNKNOWN)) {
          st = note_request(x, q->text, q->text_length, q->bits, res);
          if (st != GMARK_CSS_OK) {
            return st;
          }
        }
      }
      break;
    case SCK_STARTING_STYLE:
      own = true;
      break;
    case SCK_NEVER:
      own = false;
      break;
    }
    if (st != GMARK_CSS_OK) {
      return eval_failure(res, st, &x->call);
    }
    uint8_t v = 0;
    bool taken = own && c->kind != SCK_CONTAINER;   /* whether an @container holds is a matter of the element: chain_containers_hold() */
    if (c->prev) {
      const bool earlier = (p->tv[c->prev] & TV_TAKEN) != 0;
      taken = own || earlier;
      own = own && !earlier; /* "If one of them is true, the conditions of all following conditional group rules in the chain evaluate to false" */
    }
    if (own && (pt & TV_OK)) {
      v |= TV_OK;
    }
    if (taken) {
      v |= TV_TAKEN;
    }
    if (c->flags & SCF_ELEMENT) {
      v |= TV_ELEM;
    }
    if (c->flags & SCF_STARTING) {
      v |= TV_STARTING;
    }
    p->tv[id] = v;
  }
  return GMARK_CSS_OK;
}

/// The scope of an import that is itself placed in a scope: the import's own `@scope`, with the placement's as its parent.
static GMARK_CSS_Status chain_scope(GMARK_CSS_Rule_Index * x, const sheet_scope * outer, const sheet_scope * inner, const sheet_scope ** out, GMARK_CSS_Rule_Index_Result * res) {
  if (!inner || !outer) {
    *out = inner ? inner : outer;
    return GMARK_CSS_OK;
  }
  void * grown = x->scopes;
  if (!vgrow(&x->alloc, &grown, &x->capscopes, x->nscopes + 1, sizeof *x->scopes)) {
    return ires(res, GMARK_CSS_E_OOM, NULL, NULL);
  }
  x->scopes = grown;
  sheet_scope * c = gmark_allocator_malloc(&x->alloc, sizeof *c);
  if (!c) {
    return ires(res, GMARK_CSS_E_OOM, NULL, NULL);
  }
  *c = *inner;
  c->parent = outer;
  c->depth = outer->depth + 1;
  x->scopes[x->nscopes++] = c;
  *out = c;
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status place(GMARK_CSS_Rule_Index * x, GMARK_CSS_Sheet * sheet, group * g, GMARK_CSS_Origin origin, uint32_t base, GMARK_CSS_Element_Handle implicit_root,
    const sheet_scope * scope0, size_t depth, GMARK_CSS_Rule_Index_Result * res) {
  if (depth > MAX_PLACE_DEPTH) {
    return ires(res, GMARK_CSS_E_LIMIT_RULE_NESTING, "imports", "imports are nested deeper than the index reads");
  }
  placed * p = gmark_allocator_calloc(&x->alloc, 1, sizeof *p);
  if (!p) {
    return ires(res, GMARK_CSS_E_OOM, NULL, NULL);
  }
  p->uid = gcu_atomic_size_fetch_add(&placement_counter, 1) + 1;
  p->sheet = sheet;
  p->origin = origin;
  p->g = g;
  p->implicit_root = implicit_root;
  p->scope0 = scope0;
  GMARK_CSS_Status st = evaluate_nodes(x, p, res);
  if (st == GMARK_CSS_OK) {
    for (size_t k = 0; k < sheet->nrecs; k++) {
      p->live += !sheet->recs[k].cond || (p->tv[sheet->recs[k].cond] & TV_OK);
    }
    if (p->live > x->opt.max_records || x->total > x->opt.max_records - p->live) {
      st = ires(res, GMARK_CSS_E_LIMIT_SHEET_SIZE, "max_records", "the index would hold more records than max_records");
    }
  }
  if (st == GMARK_CSS_OK) {
    p->lmap_n = gmark_css_sheet_layer_count(sheet) + 1;
    p->lmap = gmark_allocator_calloc(&x->alloc, p->lmap_n, sizeof *p->lmap);
    if (!p->lmap) {
      st = ires(res, GMARK_CSS_E_OOM, NULL, NULL);
    }
  }
  if (st != GMARK_CSS_OK) {
    gmark_allocator_free(&x->alloc, p->tv);
    gmark_allocator_free(&x->alloc, p->lmap);
    gmark_allocator_free(&x->alloc, p);
    return st;
  }
  p->lmap[0] = base;
  x->total += p->live;
  for (size_t i = 0; i < sheet->nevents && st == GMARK_CSS_OK; i++) {
    const sheet_event * ev = &sheet->events[i];
    if (ev->cond && !(p->tv[ev->cond] & TV_OK)) {
      continue; /* "Layers that are defined inside of a conditional group rule do not contribute to the layer order unless the condition is true or unless the conditional group
                   rule can evaluate differently for different elements": a container node counts as true here, a false media or import condition does not */
    }
    if (ev->kind == 0) {
      /* declare the layer with the layers it is in, outermost first (the declaration of one already declared finds it) */
      size_t nc = 0;
      for (uint32_t no = ev->node; no && st == GMARK_CSS_OK; nc++) {
        GMARK_CSS_Layer_Info info;
        if (!gmark_css_layer_info(sheet->layers, sheet_layer_id(sheet, no), &info)) {
          st = GMARK_CSS_E_INTERNAL;
          break;
        }
        no = sheet_layer_no(sheet, info.parent);
      }
      uint32_t * chain = st == GMARK_CSS_OK && nc ? gmark_allocator_malloc(&x->alloc, nc * sizeof *chain) : NULL;
      if (st == GMARK_CSS_OK && nc && !chain) {
        st = ires(res, GMARK_CSS_E_OOM, NULL, NULL);
      }
      size_t at = 0;
      for (uint32_t no = ev->node; chain && no && at < nc; at++) {
        GMARK_CSS_Layer_Info info;
        (void)gmark_css_layer_info(sheet->layers, sheet_layer_id(sheet, no), &info);
        chain[at] = no;
        no = sheet_layer_no(sheet, info.parent);
      }
      for (size_t k = at; chain && k > 0 && st == GMARK_CSS_OK; k--) {
        const uint32_t no = chain[k - 1];
        GMARK_CSS_Layer_Info info;
        if (!gmark_css_layer_info(sheet->layers, sheet_layer_id(sheet, no), &info) || sheet_layer_no(sheet, info.parent) >= p->lmap_n) {
          st = GMARK_CSS_E_INTERNAL;
          break;
        }
        if (info.anonymous && (no != ev->node || p->lmap[no])) {
          continue; /* an anonymous layer is made where its own block is, once, and never on the way to another layer */
        }
        GMARK_CSS_Layer_Id id = 0;
        GMARK_CSS_Layer_Result lr;
        memset(&lr, 0, sizeof lr);
        const GMARK_CSS_Layer_Id parent = p->lmap[sheet_layer_no(sheet, info.parent)];
        st = info.anonymous ? gmark_css_layer_declare_anonymous(g->layers, origin, parent, &id, &lr) :
                              gmark_css_layer_declare_segment(g->layers, origin, parent, info.segment, info.segment_length, &id, &lr);
        if (st != GMARK_CSS_OK) {
          ires(res, st, lr.name, lr.detail);
          break;
        }
        p->lmap[no] = id;
      }
      gmark_allocator_free(&x->alloc, chain);
    }
    else {
      GMARK_CSS_Sheet * child = sheet->imports[ev->import];
      const uint32_t cbase = ev->node ? p->lmap[ev->node] : p->lmap[0];
      const sheet_scope * cs = NULL;
      st = chain_scope(x, p->scope0, sheet->import_scope[ev->import], &cs, res);
      if (st == GMARK_CSS_OK) {
        st = place(x, child, g, origin, cbase, implicit_root, cs, depth + 1, res);
      }
    }
  }
  if (st != GMARK_CSS_OK) {
    if (res && res->status == GMARK_CSS_OK) {
      ires(res, st, NULL, NULL);
    }
    gmark_allocator_free(&x->alloc, p->tv);
    gmark_allocator_free(&x->alloc, p->lmap);
    gmark_allocator_free(&x->alloc, p);
    return st;
  }
  void * grown = x->pls;
  if (!vgrow(&x->alloc, &grown, &x->cappl, x->npl + 1, sizeof *x->pls)) {
    gmark_allocator_free(&x->alloc, p->tv);
    gmark_allocator_free(&x->alloc, p->lmap);
    gmark_allocator_free(&x->alloc, p);
    return ires(res, GMARK_CSS_E_OOM, NULL, NULL);
  }
  x->pls = grown;
  p->number = (uint32_t)x->npl;
  x->pls[x->npl++] = p;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_rule_index_add_sheet(GMARK_CSS_Rule_Index * x, GMARK_CSS_Sheet * sheet, const GMARK_CSS_Sheet_Registration * reg,
    GMARK_CSS_Rule_Index_Result * res) {
  ires_init(res);
  if (!x || !sheet || !reg) {
    return ires(res, GMARK_CSS_E_INVALID, NULL, "a NULL argument");
  }
  if (x->frozen || x->failed) {
    return ires(res, GMARK_CSS_E_INVALID, NULL, x->frozen ? "the index is frozen" : "an earlier add failed: the index is not usable");
  }
  if (sheet->registry != x->registry) {
    return ires(res, GMARK_CSS_E_INVALID, NULL, "the sheet was compiled with another registry");
  }
  if (reg->origin != GMARK_CSS_ORIGIN_USER_AGENT && reg->origin != GMARK_CSS_ORIGIN_USER && reg->origin != GMARK_CSS_ORIGIN_AUTHOR) {
    return ires(res, GMARK_CSS_E_INVALID, "origin", "a sheet is of the user-agent, user or author origin");
  }
  if (reg->shadow != (reg->tree_scope != NULL) || (!reg->shadow && reg->context != 0) || (reg->shadow && reg->context == 0)) {
    return ires(res, GMARK_CSS_E_INVALID, "context", "the document is context 0 with no scope handle; a shadow tree has a handle and a context above 0");
  }
  group * g = find_group_scope(x, reg->tree_scope);
  if (!g) {
    for (size_t i = 0; i < x->ng; i++) {
      if (x->groups[i]->context == reg->context) {
        return ires(res, GMARK_CSS_E_INVALID, "context", "two scopes have one context number");
      }
    }
    g = gmark_allocator_calloc(&x->alloc, 1, sizeof *g);
    if (!g) {
      return ires(res, GMARK_CSS_E_OOM, NULL, NULL);
    }
    g->scope = reg->tree_scope;
    g->context = reg->context;
    g->shadow = reg->shadow;
    g->parent_scope = reg->parent_scope;
    if (reg->layers) {
      g->layers = reg->layers;
    }
    else {
      GMARK_CSS_Layer_Options lo = gmark_css_layer_options_default();
      lo.allocator = &x->alloc;
      if (gmark_css_layer_registry_new(&lo, &g->layers) != GMARK_CSS_OK) {
        gmark_allocator_free(&x->alloc, g);
        return ires(res, GMARK_CSS_E_OOM, NULL, NULL);
      }
      g->own_layers = true;
    }
    void * grown = x->groups;
    if (!vgrow(&x->alloc, &grown, &x->capg, x->ng + 1, sizeof *x->groups)) {
      group_free(&x->alloc, g);
      return ires(res, GMARK_CSS_E_OOM, NULL, NULL);
    }
    x->groups = grown;
    x->groups[x->ng++] = g;
    x->has_shadow = x->has_shadow || reg->shadow;
  }
  else if (g->context != reg->context || g->shadow != reg->shadow || g->parent_scope != reg->parent_scope ||
      (reg->layers && reg->layers != g->layers) || (!reg->layers && !g->own_layers)) {
    return ires(res, GMARK_CSS_E_INVALID, "context", "a scope is registered again with another context, parent or layer registry");
  }
  if (gmark_css_layer_is_frozen(g->layers)) {
    return ires(res, GMARK_CSS_E_INVALID, "layers", "the layer registry of the context is frozen");
  }
  GMARK_CSS_Status st = place(x, sheet, g, reg->origin, 0, reg->implicit_root, NULL, 0, res);
  if (st != GMARK_CSS_OK) {
    x->failed = true;
    return st;
  }
  // the index owns the sheet it was given (the sheets it imports are owned by it); the top sheet's placement is the last one made
  gmark_css_sheet_retain(sheet);
  x->pls[x->npl - 1]->owned = true;
  if (reg->origin == GMARK_CSS_ORIGIN_USER_AGENT && sheet->html_ua) {
    x->html_ua |= 1u << (sheet->html_ua - 1u);
  }
  return GMARK_CSS_OK;
}

unsigned css_rule_index_html_ua_kinds(const GMARK_CSS_Rule_Index * index) {
  return index ? index->html_ua : 0;
}

GMARK_CSS_Status css_rule_index_add_hint_sheet(GMARK_CSS_Rule_Index * x, GMARK_CSS_Sheet * sheet, GMARK_CSS_Rule_Index_Result * res) {
  const size_t first = x->npl;
  GMARK_CSS_Sheet_Registration reg;
  memset(&reg, 0, sizeof reg);
  reg.origin = GMARK_CSS_ORIGIN_AUTHOR;
  const GMARK_CSS_Status st = gmark_css_rule_index_add_sheet(x, sheet, &reg, res);
  for (size_t i = first; st == GMARK_CSS_OK && i < x->npl; i++) {
    x->pls[i]->hint = true;
  }
  return st;
}

GMARK_CSS_Status gmark_css_rule_index_add_html_presentational_hints(GMARK_CSS_Rule_Index * x, const GMARK_Allocator * allocator, GMARK_CSS_Rule_Index_Result * res) {
  ires_init(res);
  if (!x) {
    return ires(res, GMARK_CSS_E_INVALID, NULL, "a NULL argument");
  }
  GMARK_CSS_Sheet * sheet = NULL;
  GMARK_CSS_Status st = gmark_css_html_ua_sheet_new(x->registry, GMARK_CSS_HTML_UA_PRESENTATIONAL_HINTS, allocator, &sheet, NULL);
  if (st != GMARK_CSS_OK) {
    return ires(res, st, NULL, "the presentational hint rules could not be compiled");
  }
  st = css_rule_index_add_hint_sheet(x, sheet, res);
  gmark_css_sheet_free(sheet); /* the index retained it */
  return st;
}

/* ---- freezing ------------------------------------------------------------------------------------------------- */

static void lower_copy(char * dst, const char * s, size_t n) {
  for (size_t i = 0; i < n; i++) {
    dst[i] = (char)css_sel_lower((unsigned char)s[i]);
  }
}

/// Put a record in the bucket of its subject.
static GMARK_CSS_Status bucket_record(GMARK_CSS_Rule_Index * x, group * g, uint32_t ei, const sheet_record * r) {
  const GMARK_CSS_Complex * cx = &r->list->complex[r->cx];
  const GMARK_CSS_Compound * last = &cx->compounds[cx->compound_count - 1];
  const GMARK_Allocator * a = &x->alloc;
  if (last->first_pseudo_element < last->simple_count || (r->flags & (REC_SLOTTED | REC_PART))) {
    x->has_pseudo_subject = true;   // a slotted or part subject reaches an element through a pseudo-element of its own kind
  }
  if (r->flags & REC_SLOTTED) {
    return vpush(a, &g->slotted, ei) ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
  }
  if (r->flags & REC_PART) {
    x->has_part = true;
    return vpush(a, &g->part, ei) ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
  }
  if (r->flags & REC_HOST) {
    return vpush(a, &g->host, ei) ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
  }
  if (g->shadow && css_compound_names_host(last) && !vpush(a, &g->host, ei)) { // the host may be the subject without a :host beside the rest (`:is(:host)`, a nested `&`): tried there, and as usual below
    return GMARK_CSS_E_OOM;
  }
  const GMARK_CSS_Simple *id = NULL, *cls = NULL, *type = NULL;
  for (size_t i = 0; i < last->first_pseudo_element; i++) {
    const GMARK_CSS_Simple * s = &last->simples[i];
    if (s->kind == GMARK_CSS_SIMPLE_ID && !id) {
      id = s;
    }
    else if (s->kind == GMARK_CSS_SIMPLE_CLASS && !cls) {
      cls = s;
    }
    else if (s->kind == GMARK_CSS_SIMPLE_TYPE && !type) {
      type = s;
    }
  }
  bmap * m = NULL;
  const GMARK_CSS_Simple * key = NULL;
  bool fold = false;
  if (id) {
    m = &g->ids;
    key = id;
    fold = x->opt.quirks;
  }
  else if (cls) {
    m = &g->classes;
    key = cls;
    fold = x->opt.quirks;
  }
  else if (type && type->name.length) {
    m = &g->tags;
    key = type;
    fold = x->opt.html_document;
  }
  if (!m) {
    return vpush(a, &g->other, ei) ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
  }
  char stack[128];
  char * k = stack;
  if (key->name.length > sizeof stack) {
    k = gmark_allocator_malloc(a, key->name.length);
    if (!k) {
      return GMARK_CSS_E_OOM;
    }
  }
  if (fold) {
    lower_copy(k, key->name.data, key->name.length);
  }
  else {
    memcpy(k, key->name.data, key->name.length);
  }
  bucket * b = bmap_get(a, m, x->seed, k, key->name.length);
  bool ok = false;
  if (b) {
    void * grown = b->v;
    ok = vgrow(a, &grown, &b->cap, b->n + 1, sizeof *b->v);
    b->v = grown;
  }
  if (ok) {
    b->v[b->n++] = ei;
  }
  if (k != stack) {
    gmark_allocator_free(a, k);
  }
  return ok ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
}

GMARK_CSS_Status gmark_css_rule_index_freeze(GMARK_CSS_Rule_Index * x, GMARK_CSS_Rule_Index_Result * res) {
  ires_init(res);
  if (!x) {
    return ires(res, GMARK_CSS_E_INVALID, NULL, "a NULL argument");
  }
  if (x->frozen) {
    return GMARK_CSS_OK;
  }
  if (x->failed) {
    return ires(res, GMARK_CSS_E_INVALID, NULL, "an earlier add failed: the index is not usable");
  }
  for (size_t i = 0; i < x->ng; i++) {
    const group * g = x->groups[i];
    if (!g->shadow) {
      continue;
    }
    const group * parent = find_group_scope(x, g->parent_scope);
    if (parent && g->context <= parent->context) {
      return ires(res, GMARK_CSS_E_INVALID, "context order", "a shadow tree's context must be greater than the context of the scope that holds its host");
    }
  }
  size_t ngs = 16;
  while (ngs < x->ng * 2) {
    ngs *= 2;
  }
  x->gslots = gmark_allocator_malloc(&x->alloc, ngs * sizeof *x->gslots);
  if (!x->gslots) {
    return ires(res, GMARK_CSS_E_OOM, NULL, NULL);
  }
  memset(x->gslots, 0xff, ngs * sizeof *x->gslots);
  x->ngslots = ngs;
  for (size_t j = 0; j < x->ng; j++) {
    size_t i = (size_t)(mix((uint64_t)(uintptr_t)x->groups[j]->scope ^ x->seed) & (ngs - 1));
    while (x->gslots[i] >= 0) {
      i = (i + 1) & (ngs - 1);
    }
    x->gslots[i] = (int32_t)j;
  }
  x->all = gmark_allocator_malloc(&x->alloc, (x->total ? x->total : 1) * sizeof *x->all);
  if (!x->all) {
    return ires(res, GMARK_CSS_E_OOM, NULL, NULL);
  }
  for (size_t pi = 0; pi < x->npl; pi++) {
    const placed * p = x->pls[pi];
    for (size_t ri = 0; ri < p->sheet->nrecs; ri++) {
      const uint32_t rc = p->sheet->recs[ri].cond;
      if (rc && !(p->tv[rc] & TV_OK)) {
        continue; /* the record's chain is false for the conditions the index was built for: it is not in the index */
      }
      const uint32_t ei = (uint32_t)x->nall;
      x->all[x->nall++] = (entry){(uint32_t)pi, (uint32_t)ri};
      const GMARK_CSS_Status st = bucket_record(x, p->g, ei, &p->sheet->recs[ri]);
      if (st != GMARK_CSS_OK) {
        return ires(res, st, NULL, NULL);
      }
    }
  }
  for (size_t i = 0; i < x->ng; i++) {
    const GMARK_CSS_Status st = gmark_css_layer_freeze(x->groups[i]->layers);
    if (st != GMARK_CSS_OK) {
      return ires(res, st, NULL, NULL);
    }
  }
  x->frozen = true;
  return GMARK_CSS_OK;
}

const GMARK_CSS_Layer_Registry * gmark_css_rule_index_layers(const GMARK_CSS_Rule_Index * x, uint32_t context) {
  if (!x) {
    return NULL;
  }
  for (size_t i = 0; i < x->ng; i++) {
    if (x->groups[i]->context == context) {
      return x->groups[i]->layers;
    }
  }
  return NULL;
}

bool gmark_css_rule_index_tree_context(const GMARK_CSS_Rule_Index * x, const void * tree_scope, uint32_t * context) {
  if (!x || !context) {
    return false;
  }
  if (!tree_scope) {
    *context = 0;
    return true;
  }
  const group * g = find_group_scope(x, tree_scope);
  if (!g) {
    return false;
  }
  *context = g->context;
  return true;
}

size_t gmark_css_rule_index_record_count(const GMARK_CSS_Rule_Index * x) {
  return x ? x->total : 0;
}

bool gmark_css_rule_index_has_starting_style(const GMARK_CSS_Rule_Index * x) {
  return x && x->has_starting;
}

bool gmark_css_rule_index_has_pseudo_element_rules(const GMARK_CSS_Rule_Index * x) {
  return x && x->has_pseudo_subject;
}

size_t gmark_css_rule_index_sheet_count(const GMARK_CSS_Rule_Index * x) {
  return x ? x->npl : 0;
}

uint32_t gmark_css_rule_index_media_assumed(const GMARK_CSS_Rule_Index * x) {
  return x ? x->call.media_assumed : 0;
}

/* ---- collecting ------------------------------------------------------------------------------------------------- */

typedef struct {
  uint32_t number, run;
  GMARK_CSS_Specificity spec;
  uint32_t ei;
  uint32_t dist;
  bool scoped;
} hit;

/// Whether an element is a scoping root of a scope for the subject being collected: the answers of valid_root(), kept for the one subject, so that the nested scopes of a sheet cost
/// the depth of the tree and not its power.
typedef struct {
  const placed * pl; ///< the placement (the same sheet placed twice has its own implicit root and tree scope)
  const sheet_scope * sc;
  const void * root;
  uint8_t val; ///< 0 empty, 1 no, 2 yes
} rootmemo;

typedef struct {
  const GMARK_CSS_Rule_Index * x;
  struct GMARK_CSS_Selector_Match_Context * ctx;
  rootmemo * rm;
  size_t rm_cap, rm_used;
  El element;
  const GMARK_CSS_Complex * request;
  hit * hits;
  size_t nhits, caphits;
  El orig_scope;
  const void * orig_ts;
  const css_nest * orig_nest;
  GMARK_CSS_Status status;
  bool starting_style;                  ///< Records under `@starting-style` take part.
  bool from_element;                    ///< The query container search begins with the element (a pseudo-element of it), not its parent.
  const GMARK_CSS_Selector_List * pseudo; ///< The pseudo-element asked for, or NULL.
  GMARK_CSS_Condition_Call * call;      ///< The container cache.
  GMARK_CSS_Rule_Index_Result * res;
  bool outer_origins;                   ///< The document's rules are tested for an element of a shadow tree: only those of the user-agent and user origins and the presentational hints take part.
} walk;

static El parent_of(struct GMARK_CSS_Selector_Match_Context * ctx, El e) {
  return ctx->iface.parent(ctx->iface.user, e);
}

/// The shadow host above the top of the shadow tree `e` is in, or NULL.
static El host_of(struct GMARK_CSS_Selector_Match_Context * ctx, El e) {
  return CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_CONTAINING_HOST) ? ctx->iface.containing_host(ctx->iface.user, e) : NULL;
}

/// Whether `r` is the root of an `@scope` that names none: "If no <scope-start> is specified, the scoping root is the parent element of the owner node of the stylesheet ... (If no such
/// element exists and the containing node tree is a shadow tree, then the scoping root is the shadow host.)" (CSS Cascade 6, "Scoping Roots"): a sheet of a shadow tree with no element
/// above its owner (a `<style>` that is a child of the shadow root, a constructed sheet the shadow root adopts) is scoped to the host.
static bool implicit_starts(struct GMARK_CSS_Selector_Match_Context * ctx, const placed * pl, El r) {
  return pl->implicit_root ? r == pl->implicit_root
                           : pl->g->shadow && CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_SHADOW_SCOPE) && ctx->iface.shadow_scope(ctx->iface.user, r) == pl->g->scope;
}

static size_t rm_hash(const placed * pl, const sheet_scope * sc, const void * r) {
  uint64_t h = (uint64_t)(uintptr_t)sc * 0x9e3779b97f4a7c15ull ^ (uint64_t)(uintptr_t)r * 0xc2b2ae3d27d4eb4full ^ (uint64_t)(uintptr_t)pl * 0xff51afd7ed558ccdull;
  h ^= h >> 29;
  return (size_t)h;
}

static uint8_t rm_get(const walk * w, const placed * pl, const sheet_scope * sc, const void * r) {
  if (!w->rm_cap) {
    return 0;
  }
  for (size_t i = rm_hash(pl, sc, r) & (w->rm_cap - 1);; i = (i + 1) & (w->rm_cap - 1)) {
    const rootmemo * e = &w->rm[i];
    if (!e->val) {
      return 0;
    }
    if (e->pl == pl && e->sc == sc && e->root == r) {
      return e->val;
    }
  }
}

static void rm_put(walk * w, const placed * pl, const sheet_scope * sc, const void * r, uint8_t val) {
  if ((w->rm_used + 1) * 2 > w->rm_cap) {
    const size_t ncap = w->rm_cap ? w->rm_cap * 2 : 64;
    rootmemo * n = gmark_allocator_calloc(&w->ctx->alloc, ncap, sizeof *n);
    if (!n) {
      css_match_fail(w->ctx, GMARK_CSS_E_OOM);
      return;
    }
    for (size_t k = 0; k < w->rm_cap; k++) {
      if (w->rm[k].val) {
        size_t i = rm_hash(w->rm[k].pl, w->rm[k].sc, w->rm[k].root) & (ncap - 1);
        while (n[i].val) {
          i = (i + 1) & (ncap - 1);
        }
        n[i] = w->rm[k];
      }
    }
    gmark_allocator_free(&w->ctx->alloc, w->rm);
    w->rm = n;
    w->rm_cap = ncap;
  }
  size_t i = rm_hash(pl, sc, r) & (w->rm_cap - 1);
  while (w->rm[i].val) {
    i = (i + 1) & (w->rm_cap - 1);
  }
  w->rm[i] = (rootmemo){pl, sc, r, val};
  w->rm_used++;
}

static bool valid_root_compute(walk * w, const placed * pl, const sheet_scope * sc, El r, El x);

/// Whether `r` is a scoping root of `sc` for the element `x` (`r` is an inclusive ancestor of `x`): it matches the start, and nothing on the way from `x` up to `r` is a scoping
/// limit. The start of an `@scope` inside another is read with `:scope` (and so `&`) an outer root that `r` is inside, any that makes it match (an iteration up the ancestors, and
/// a recursion only as deep as the nesting of the scopes, which is bounded).
static bool valid_root(walk * w, const placed * pl, const sheet_scope * sc, El r, El x) {
  const uint8_t known = rm_get(w, pl, sc, r);
  if (known) {
    return known == 2;
  }
  const bool v = valid_root_compute(w, pl, sc, r, x);
  if (w->ctx->status == GMARK_CSS_OK) {
    rm_put(w, pl, sc, r, v ? 2 : 1);
  }
  return v;
}

static bool valid_root_compute(walk * w, const placed * pl, const sheet_scope * sc, El r, El x) {
  struct GMARK_CSS_Selector_Match_Context * ctx = w->ctx;
  bool started = false;
  const sheet_scope * outer_sc = sc->parent ? sc->parent : (sc != pl->scope0 ? pl->scope0 : NULL); /* the outermost @scope of an imported sheet is inside the import's scope */
  if (!sc->start) {
    started = implicit_starts(ctx, pl, r);
  }
  else if (!outer_sc) {
    ctx->scope = w->orig_scope;
    ctx->nest = sc->outer_nest;
    started = css_match_any(ctx, sc->start, r) && ctx->status == GMARK_CSS_OK;
  }
  else {
    for (El outer = r; outer && !started; outer = ctx->iface.parent(ctx->iface.user, outer)) {
      if (!css_match_work(ctx)) {
        return false;
      }
      if (!valid_root(w, pl, outer_sc, outer, x)) { // the subject is what the outer limit is about, not the inner root
        if (ctx->status != GMARK_CSS_OK) {
          return false;
        }
        continue;
      }
      ctx->scope = outer;
      ctx->nest = sc->outer_nest;
      started = css_match_any(ctx, sc->start, r);
      if (ctx->status != GMARK_CSS_OK) {
        return false;
      }
    }
  }
  if (!started) {
    return false;
  }
  if (sc->end) {
    ctx->scope = r;
    ctx->nest = NULL;
    for (El y = x; y; y = y == r ? NULL : ctx->iface.parent(ctx->iface.user, y)) { // up to and including the root: a limit that matches the root (`to (:scope)`) leaves nothing in scope
      if (!css_match_work(ctx)) {
        return false;
      }
      if (css_match_any(ctx, sc->end, y)) {
        return false;
      }
      if (ctx->status != GMARK_CSS_OK) {
        return false;
      }
    }
  }
  return true;
}

/// Whether the selector is `:scope x` or `:scope > x` (or with `&`, which stands for the scoping root in a scope), as every relative selector of an `@scope` is written: what the leftmost
/// compound asks is that the root be an ancestor, or the parent, and `x` does not mention it.
static bool follows_the_root(const GMARK_CSS_Complex * cx, const css_nest * nest) {
  if (cx->compound_count != 2 || cx->compounds[0].simple_count != 1) {
    return false;
  }
  const GMARK_CSS_Simple * first = &cx->compounds[0].simples[0];
  const bool root = (first->kind == GMARK_CSS_SIMPLE_NESTING && (!nest || !nest->list)) ||
      (first->kind == GMARK_CSS_SIMPLE_PSEUDO_CLASS && first->pseudo == GMARK_CSS_SEL_PC_SCOPE);
  const GMARK_CSS_Combinator c = cx->compounds[1].combinator;
  if (!root || (c != GMARK_CSS_COMBINATOR_DESCENDANT && c != GMARK_CSS_COMBINATOR_CHILD)) {
    return false;
  }
  for (size_t i = 0; i < cx->compounds[1].simple_count; i++) {
    const GMARK_CSS_Simple * s = &cx->compounds[1].simples[i];
    if (s->kind == GMARK_CSS_SIMPLE_NESTING || (s->kind == GMARK_CSS_SIMPLE_PSEUDO_CLASS && s->pseudo == GMARK_CSS_SEL_PC_SCOPE)) {
      return false;
    }
    for (size_t k = 0; s->list && k < s->list->count; k++) {
      if (s->list->complex[k].anchor_dependent) {
        return false;
      }
    }
  }
  return true;
}

/// How the limits of an `@scope` bear on finding the nearest root of an element once for the elements of a tree.
typedef enum {
  SCOPE_PER_ROOT,   ///< Not at all: the answer depends on which root is asked about, or the scope is inside another.
  SCOPE_LIMIT_ALL,  ///< The limits (if any) do not mention `:scope`: an element matching one has no root at or above it.
  SCOPE_LIMIT_BELOW ///< Every limit is `:scope x`, which a relative one like `to (x)` is: an element matching `x` has no root above it, and may itself be one.
} scope_sharing;

/// Whether where the roots of an `@scope` are for an element says nothing about the one rule or root asked about, so that the answer for an element is the answer for it from any
/// element below (scope_root_steps()).
static scope_sharing roots_are_shared(const placed * pl, const sheet_scope * sc) {
  if (sc->parent || (pl->scope0 && sc != pl->scope0)) {
    return SCOPE_PER_ROOT; /* inside another @scope, or inside the import's scope */
  }
  size_t all = 0, below = 0;
  for (size_t i = 0; sc->end && i < sc->end->count; i++) {
    const GMARK_CSS_Complex * cx = &sc->end->complex[i];
    if (!cx->anchor_dependent) {
      all++;
    }
    else if (follows_the_root(cx, NULL) && cx->compounds[1].combinator == GMARK_CSS_COMBINATOR_DESCENDANT) {
      below++;
    }
    else {
      return SCOPE_PER_ROOT;
    }
  }
  return !below ? SCOPE_LIMIT_ALL : !all ? SCOPE_LIMIT_BELOW : SCOPE_PER_ROOT;
}

/// Whether the element matches a limit of a scope whose roots are shared. A limit that is `:scope x` is read with the parent for the root, which is an ancestor as any root above is.
static bool limit_matches(walk * w, const sheet_scope * sc, scope_sharing how, El x) {
  struct GMARK_CSS_Selector_Match_Context * ctx = w->ctx;
  if (!sc->end) {
    return false;
  }
  El scope = NULL;
  if (how == SCOPE_LIMIT_BELOW) {
    scope = parent_of(ctx, x);
    if (!scope) {
      scope = host_of(ctx, x);
    }
    if (!scope) {
      return false; /* below no root */
    }
  }
  ctx->scope = scope;
  ctx->nest = NULL;
  return css_match_any(ctx, sc->end, x);
}

/// The nearest scoping root of `sc` for `from` (in `*root`) and the number of steps up to it, and false when there is none. The answer is that of the parent, one step further, unless the
/// element itself is a limit or a root, so it is kept for each element on the way (in the match context, over elements): the elements of a tree cost one step each, not one climb each.
/// Called where roots_are_shared().
static bool scope_root_steps(walk * w, const placed * pl, const sheet_scope * sc, scope_sharing how, El from, bool crossed, El * root, size_t * steps) {
  struct GMARK_CSS_Selector_Match_Context * ctx = w->ctx;
  El * climbed = NULL;
  size_t n = 0, cap = 0, above = 0, host_at = SIZE_MAX;
  bool found = false, kept = false, ok = true;
  El at = NULL;
  if (crossed) {
    host_at = 0;
  }
  for (El x = from; x;) {
    css_memo_ent m;
    /* a host reached from inside its shadow tree is not climbed past, and from outside it is: its answer is neither read nor kept here */
    if (!crossed && css_memo_get(ctx, pl->uid, MK_SCOPE, sc->serial, x, w->orig_scope, &m)) {
      found = m.val == 2;
      above = m.a;
      if (found) {
        css_memo_ent where;
        if (!css_memo_get(ctx, pl->uid, MK_SCOPE_AT, sc->serial, x, w->orig_scope, &where)) {
          ok = css_match_fail(ctx, GMARK_CSS_E_INTERNAL); /* kept before the steps */
          break;
        }
        at = (El)(uintptr_t)(((uint64_t)where.b << 32) | where.a);
      }
      kept = true;
      break;
    }
    if (n == cap) {
      const size_t grown = cap ? cap * 2 : 32;
      El * bigger = gmark_allocator_realloc(&ctx->alloc, (void *)climbed, grown * sizeof *bigger);
      if (!bigger) {
        css_match_fail(ctx, GMARK_CSS_E_OOM);
        ok = false;
        break;
      }
      climbed = bigger;
      cap = grown;
    }
    climbed[n++] = x;
    if (!css_match_work(ctx)) {
      ok = false;
      break;
    }
    if (how == SCOPE_LIMIT_ALL && limit_matches(w, sc, how, x)) {
      break;
    }
    ctx->scope = w->orig_scope;
    ctx->nest = sc->outer_nest;
    bool starts = false;
    if (sc->start) {
      starts = ctx->status == GMARK_CSS_OK && css_match_any(ctx, sc->start, x);
    }
    else {
      starts = implicit_starts(ctx, pl, x);
    }
    if (ctx->status != GMARK_CSS_OK) {
      ok = false;
      break;
    }
    if (starts) {
      found = true;
      at = x;
      break;
    }
    if (how == SCOPE_LIMIT_BELOW && limit_matches(w, sc, how, x)) {
      break;
    }
    El up = crossed ? NULL : parent_of(ctx, x);
    if (!up && !crossed) {
      up = host_of(ctx, x);
      crossed = up != NULL;
      host_at = crossed ? n : SIZE_MAX;
    }
    x = up;
  }
  ok = ok && ctx->status == GMARK_CSS_OK;
  /* the steps from the highest element climbed to its root, then one more for each below */
  const size_t from_top = kept ? above + 1 : 0;
  for (size_t i = n; ok && i-- > 0;) {
    /* never the entry that makes the memo too large: without it the climb is made again, and the answer is the same */
    if (i != host_at && ctx->used < ctx->opt.max_memo_entries / 2) {
      ok = (!found || css_memo_put(ctx, pl->uid, MK_SCOPE_AT, sc->serial, climbed[i], w->orig_scope, 1, (uint32_t)(uintptr_t)at, (uint32_t)((uint64_t)(uintptr_t)at >> 32))) &&
          css_memo_put(ctx, pl->uid, MK_SCOPE, sc->serial, climbed[i], w->orig_scope, found ? 2 : 1, (uint32_t)(from_top + (n - 1 - i)), 0);
    }
  }
  gmark_allocator_free(&ctx->alloc, (void *)climbed);
  *root = at;
  *steps = n ? from_top + (n - 1) : above;
  return ok && found;
}

/// Match a record against the element, in or out of an `@scope`. `slot` and `host` are for `::slotted()` and `::part()`.
static bool record_matches(walk * w, const placed * pl, const sheet_record * r, El slot, El host, uint32_t * dist, bool * scoped) {
  struct GMARK_CSS_Selector_Match_Context * ctx = w->ctx;
  const GMARK_CSS_Complex * cx = &r->list->complex[r->cx];
  *scoped = false;
  *dist = 0;
  if (r->list->callbacks & ~ctx->avail) {
    for (int cb = 0; cb < (int)GMARK_CSS_ELEMENT_CB_COUNT; cb++) {
      if ((r->list->callbacks & ~ctx->avail) >> cb & 1u) {
        css_match_missing(ctx, (GMARK_CSS_Element_Callback)cb);
        return false;
      }
    }
  }
  const sheet_scope * sc = r->scope ? r->scope : pl->scope0;
  if (!sc) {
    ctx->scope = w->orig_scope;
    ctx->nest = r->nest;
    return css_match_complex_full(ctx, r->list, cx, w->element, w->request, slot, host);
  }
  /* A rule of a sheet imported with `scope()` that has no scope of its own is in the import's: its selector has the implied `:where(:scope) ` in front of it unless it names
     the scope (`&`, `:scope`), so the root is a strict ancestor of the element and every compound is below it. */
  const bool implied = !r->scope && !cx->anchor_dependent;
  *scoped = true;
  if (!CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_PARENT)) {
    css_match_missing(ctx, GMARK_CSS_ELEMENT_CB_PARENT);
    return false;
  }
  /* Where the root the rule is matched with changes nothing but which elements are in the scope, it is matched once and the roots are found once for the elements of a tree. */
  const bool independent = !cx->anchor_dependent; /* neither `:scope` nor `&`: a rule of an import's scope, say */
  const bool follows = cx->anchor_dependent && follows_the_root(cx, r->nest);
  const scope_sharing how = roots_are_shared(pl, sc);
  if (how != SCOPE_PER_ROOT && (independent || follows)) {
    El up = parent_of(ctx, w->element);
    bool hosted = false; /* `up` is the host of the shadow tree, above its top: a root, and nothing beyond it is */
    if (!up) {
      up = host_of(ctx, w->element);
      hosted = up != NULL;
    }
    if ((follows || implied) && !up) {
      return false; /* the root is above the element */
    }
    /* any ancestor serves as the root to match with: the parent is one */
    ctx->scope = follows ? up : w->orig_scope;
    ctx->nest = r->nest;
    ctx->implied_cx = implied ? cx : NULL;
    const bool m = css_match_complex_full(ctx, r->list, cx, w->element, w->request, slot, host);
    ctx->implied_cx = NULL;
    if (!m || ctx->status != GMARK_CSS_OK) {
      return false;
    }
    size_t steps = 0;
    El root = NULL;
    if (!follows && !implied) {
      if (!scope_root_steps(w, pl, sc, how, w->element, false, &root, &steps)) {
        return false;
      }
    }
    else {
      /* a root above the element: a limit that matches the element leaves none for it */
      if (limit_matches(w, sc, how, w->element) || ctx->status != GMARK_CSS_OK || !scope_root_steps(w, pl, sc, how, up, hosted, &root, &steps) ||
          (follows && cx->compounds[1].combinator == GMARK_CSS_COMBINATOR_CHILD && steps != 0)) {
        return false;
      }
      steps++;
    }
    *dist = (uint32_t)steps;
    return true;
  }
  if (how != SCOPE_PER_ROOT) {
    /* the selector reads the root: it is tried with each root there is, nearest first, and not with each ancestor */
    El above_tree = host_of(ctx, w->element);
    El from = w->element;
    bool hosted = false;
    size_t below = 0; /* the steps from the element to `from` */
    while (from) {
      size_t steps = 0;
      El root = NULL;
      if (!css_match_work(ctx) || !scope_root_steps(w, pl, sc, how, from, hosted, &root, &steps)) {
        return false;
      }
      ctx->scope = root;
      ctx->nest = r->nest;
      const bool m = css_match_complex_full(ctx, r->list, cx, w->element, w->request, slot, host);
      if (ctx->status != GMARK_CSS_OK) {
        return false;
      }
      if (m) {
        *dist = (uint32_t)(below + steps);
        return true;
      }
      /* a root that is itself a limit ends the search: it lies between the element and every root above it */
      if (root == above_tree || (how == SCOPE_LIMIT_BELOW && limit_matches(w, sc, how, root)) || ctx->status != GMARK_CSS_OK) {
        return false;
      }
      from = parent_of(ctx, root);
      if (!from) {
        from = above_tree;
        hosted = from != NULL;
      }
      below += steps + 1;
    }
    return false;
  }
  size_t h = 0;
  bool crossed = false;
  El root = w->element;
  for (; root; h++) {
    /* the next candidate is the parent in the tree, and, at the top of a shadow tree, the host: "If no such element exists and the containing node tree is a shadow tree, then the scoping root
       is the shadow host" and `@scope (:host)` is a scope whose root is that element (CSS Cascade 6, "Scoping Roots"), which is one step above the top of the tree the rule's own is in; a
       selector of a tree matches no element of the one above it, so the climb ends there */
    El up = crossed ? NULL : parent_of(ctx, root);
    if (!up && !crossed) {
      up = host_of(ctx, root);
      crossed = up != NULL;
    }
    const El candidate = root;
    root = up;
    if (!css_match_work(ctx)) {
      return false;
    }
    if (implied && candidate == w->element) {
      continue;
    }
    if (!valid_root(w, pl, sc, candidate, w->element)) {
      if (ctx->status != GMARK_CSS_OK) {
        return false;
      }
      continue;
    }
    ctx->scope = candidate;
    ctx->nest = r->nest;
    ctx->implied_cx = implied ? cx : NULL;
    const bool m = css_match_complex_full(ctx, r->list, cx, w->element, w->request, slot, host);
    ctx->implied_cx = NULL;
    if (m) {
      *dist = (uint32_t)h;
      return true;
    }
    if (ctx->status != GMARK_CSS_OK) {
      return false;
    }
  }
  return false;
}

static bool add_hit(walk * w, const placed * pl, uint32_t ei, const sheet_record * r, uint32_t dist, bool scoped) {
  if (w->nhits == w->caphits) {
    void * grown = w->hits;
    if (!vgrow(&w->ctx->alloc, &grown, &w->caphits, w->nhits + 1, sizeof *w->hits)) {
      w->status = GMARK_CSS_E_OOM;
      return false;
    }
    w->hits = grown;
  }
  hit * h = &w->hits[w->nhits++];
  h->number = pl->number;
  h->run = r->run;
  h->spec = r->spec;
  h->ei = ei;
  h->dist = dist;
  h->scoped = scoped;
  return true;
}

/// Whether some condition of an `@container` node is true for the container it selects for the element. False also when the evaluation fails, with `w->status` set. The tree of the sheet
/// is the tree of the condition's tree-counting functions.
static bool container_node_true(walk * w, const placed * pl, const sheet_cond * c) {
  bool any = false;
  const css_cq_rule_tree tree = {pl->g->scope, pl->g->context};
  for (size_t k = 0; c->list && k < c->list->in.root_count && !any; k++) {
    GMARK_CSS_Tristate t = GMARK_CSS_TRI_FALSE;
    const css_cq_querier querier = {w->element, w->element, w->pseudo != NULL, w->pseudo};
    const GMARK_CSS_Status st = css_cq_eval_root(w->x->cond, w->call, &w->ctx->iface, &c->list->in, c->list->in.roots[k], &querier, w->from_element, &tree, &t);
    if (st != GMARK_CSS_OK) {
      w->status = st;
      ires(w->res, st, w->call->detail ? w->call->detail : "condition", st == GMARK_CSS_E_UNSUPPORTED ? "a container query needs something the container interface lacks" : NULL);
      return false;
    }
    any = t == GMARK_CSS_TRI_TRUE;
  }
  return any;
}

/// Whether the element-dependent nodes of a record's chain hold for the element: every `@container` among them, and for an `@else` of a chain one begins, that it does not.
static bool chain_containers_hold(walk * w, const placed * pl, uint32_t node) {
  const sheet_cond * conds = pl->sheet->conds;
  for (; node; node = conds[node - 1].parent) {
    const sheet_cond * c = &conds[node - 1];
    if (c->kind == SCK_CONTAINER && !container_node_true(w, pl, c)) {
      return false;
    }
    if (c->unless) {
      /* "If one of them is true, the conditions of all following conditional group rules in the chain evaluate to false": unknown is not true */
      if (container_node_true(w, pl, &conds[c->unless - 1]) || w->status != GMARK_CSS_OK) {
        return false;
      }
    }
  }
  return true;
}

/// Whether the selector has the attribute selector `[border]`: in the Standard's presentational hint rules exactly the rules marked "only if border is not equivalent to zero" do
/// (tools/css/gen-html-ua-sheet.py refuses a section where that is not so).
static bool asks_table_border(const GMARK_CSS_Complex * cx) {
  for (size_t i = 0; i < cx->compound_count; i++) {
    const GMARK_CSS_Compound * cp = &cx->compounds[i];
    for (size_t j = 0; j < cp->simple_count; j++) {
      const GMARK_CSS_Simple * s = &cp->simples[j];
      if (s->kind == GMARK_CSS_SIMPLE_ATTRIBUTE && s->op == GMARK_CSS_ATTR_EXISTS && s->name.length == 6 && !memcmp(s->name.data, "border", 6)) {
        return true;
      }
    }
  }
  return false;
}

/// Test the records of a list (indexes into `all`), those that apply to what is asked (the element, or the pseudo-element).
static bool test_list(walk * w, const u32vec * v, El slot, El host, const void * tree_scope) {
  struct GMARK_CSS_Selector_Match_Context * ctx = w->ctx;
  ctx->tree_scope = tree_scope;
  for (size_t i = 0; i < v->n; i++) {
    const entry * e = &w->x->all[v->v[i]];
    const placed * pl = w->x->pls[e->pl];
    const sheet_record * r = &pl->sheet->recs[e->rec];
    if (((r->flags & REC_PSEUDO) != 0) != (w->request != NULL)) {
      continue;
    }
    if (w->outer_origins && pl->origin == GMARK_CSS_ORIGIN_AUTHOR && !pl->hint) {
      continue; /* the document's own sheets stop at the shadow root */
    }
    const uint8_t tv = r->cond ? pl->tv[r->cond] : 0;
    if ((tv & TV_STARTING) && !w->starting_style) {
      continue; /* the starting style's rules take part only when asked for */
    }
    ctx->ctr.rules_considered++;
    uint32_t dist;
    bool scoped;
    bool m = record_matches(w, pl, r, slot, host, &dist, &scoped);
    if (ctx->status != GMARK_CSS_OK) {
      w->status = ctx->status;
      return false;
    }
    if (m && (tv & TV_ELEM)) {
      m = chain_containers_hold(w, pl, r->cond); /* after the selector: the cheap test first, then the memoized conditions */
      if (w->status != GMARK_CSS_OK) {
        return false;
      }
    }
    if (m && pl->hint && asks_table_border(&r->list->complex[r->cx])) {
      /* "only if border is not equivalent to zero": the selector says the attribute is there, and the Standard's prose what it has to be */
      const char * callback = NULL;
      const GMARK_CSS_Status st = css_html_hints_table_has_border(&ctx->iface, w->element, &m, &callback);
      if (st != GMARK_CSS_OK) {
        w->status = st;
        ires(w->res, st, callback, "a callback the presentational hints need is absent from the element interface");
        return false;
      }
    }
    if (m && !add_hit(w, pl, v->v[i], r, dist, scoped)) {
      return false;
    }
  }
  return true;
}

static bool test_bucket(walk * w, const bmap * m, const char * key, size_t n, bool fold, const void * tree_scope) {
  char stack[128];
  char * k = stack;
  if (n > sizeof stack) {
    k = gmark_allocator_malloc(&w->ctx->alloc, n);
    if (!k) {
      w->status = GMARK_CSS_E_OOM;
      return false;
    }
  }
  if (fold) {
    lower_copy(k, key, n);
  }
  else {
    memcpy(k, key, n);
  }
  const bucket * b = bmap_find(m, w->x->seed, k, n);
  if (k != stack) {
    gmark_allocator_free(&w->ctx->alloc, k);
  }
  if (!b) {
    return true;
  }
  const u32vec v = {b->v, b->n, b->cap};
  return test_list(w, &v, NULL, NULL, tree_scope);
}

/// The group an element's own rules are in: the document's, or the shadow tree's it is in.
static group * group_of(const GMARK_CSS_Rule_Index * x, struct GMARK_CSS_Selector_Match_Context * ctx, El e, bool * missing) {
  *missing = false;
  if (!CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_CONTAINING_HOST) || !ctx->iface.containing_host(ctx->iface.user, e)) {
    return find_group_scope(x, NULL);
  }
  if (!CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_TREE_SCOPE)) {
    *missing = true;
    return NULL;
  }
  return find_group_scope(x, ctx->iface.tree_scope(ctx->iface.user, e));
}

static bool test_group(walk * w, const group * g) {
  struct GMARK_CSS_Selector_Match_Context * ctx = w->ctx;
  GMARK_CSS_String s;
  if (g->ids.nb) {
    if (!CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_ID)) {
      css_match_missing(ctx, GMARK_CSS_ELEMENT_CB_ID);
      w->status = ctx->status;
      return false;
    }
    if (ctx->iface.id(ctx->iface.user, w->element, &s) && s.data && s.length && !test_bucket(w, &g->ids, s.data, s.length, w->x->opt.quirks, g->scope)) {
      return false;
    }
  }
  if (g->classes.nb) {
    if (!CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_CLASS_COUNT) || !CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_CLASS_AT)) {
      css_match_missing(ctx, CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_CLASS_COUNT) ? GMARK_CSS_ELEMENT_CB_CLASS_AT : GMARK_CSS_ELEMENT_CB_CLASS_COUNT);
      w->status = ctx->status;
      return false;
    }
    const size_t nc = ctx->iface.class_count(ctx->iface.user, w->element);
    for (size_t i = 0; i < nc; i++) {
      if (ctx->iface.class_at(ctx->iface.user, w->element, i, &s) && s.data && s.length && !test_bucket(w, &g->classes, s.data, s.length, w->x->opt.quirks, g->scope)) {
        return false;
      }
    }
  }
  if (g->tags.nb) {
    if (!CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_LOCAL_NAME)) {
      css_match_missing(ctx, GMARK_CSS_ELEMENT_CB_LOCAL_NAME);
      w->status = ctx->status;
      return false;
    }
    if (ctx->iface.local_name(ctx->iface.user, w->element, &s) && s.data && s.length && !test_bucket(w, &g->tags, s.data, s.length, w->x->opt.html_document, g->scope)) {
      return false;
    }
  }
  return test_list(w, &g->other, NULL, NULL, g->scope);
}

static int hit_cmp(const void * pa, const void * pb) {
  const hit * a = pa;
  const hit * b = pb;
  if (a->number != b->number) {
    return a->number < b->number ? -1 : 1;
  }
  if (a->run != b->run) {
    return a->run < b->run ? -1 : 1;
  }
  const int c = gmark_css_specificity_compare(a->spec, b->spec);
  if (c) {
    return -c; // the most specific first
  }
  if (a->scoped != b->scoped) {
    return a->scoped ? -1 : 1;
  }
  if (a->dist != b->dist) {
    return a->dist < b->dist ? -1 : 1;
  }
  return a->ei < b->ei ? -1 : a->ei > b->ei;
}

static GMARK_CSS_Status rules_collect(const GMARK_CSS_Rule_Index * x, GMARK_CSS_Selector_Match_Context * ctx, GMARK_CSS_Element_Handle element,
    const GMARK_CSS_Selector_List * pseudo, GMARK_CSS_Candidates * set, const GMARK_CSS_Rules_Collect_Options * options, GMARK_CSS_Rule_Index_Result * res) {
  ires_init(res);
  if (!x || !ctx || !element || !set) {
    return ires(res, GMARK_CSS_E_INVALID, NULL, "a NULL argument");
  }
  if (!x->frozen) {
    return ires(res, GMARK_CSS_E_INVALID, NULL, "the index is not frozen");
  }
  if (gmark_css_candidates_sealed(set)) {
    return ires(res, GMARK_CSS_E_INVALID, NULL, "the candidate set is sealed");
  }
  if (ctx->opt.html_document != x->opt.html_document || ctx->opt.quirks != x->opt.quirks) {
    // the buckets are keyed with the index's folding; a context that folds otherwise would look in the wrong bucket and find no rule, silently
    return ires(res, GMARK_CSS_E_INVALID, "options", "html_document and quirks of the match context are not those of the index");
  }
  walk w;
  memset(&w, 0, sizeof w);
  w.x = x;
  w.ctx = ctx;
  w.element = element;
  if (pseudo) {
    if (pseudo->count != 1 || pseudo->complex[0].compound_count != 1 || pseudo->complex[0].compounds[0].first_pseudo_element != 0 ||
        pseudo->complex[0].compounds[0].simple_count == 0) {
      return ires(res, GMARK_CSS_E_INVALID, NULL, "the pseudo-element asked for is not a list of one complex selector made of pseudo-elements");
    }
    w.request = &pseudo->complex[0];
    w.from_element = css_pseudo_queries_originating(pseudo, &ctx->iface, element);
    w.pseudo = pseudo;
  }
  ctx->request_flow = pseudo && options ? options->flow : NULL;   /* a pointer of the caller's: no other call of the context sees it */
  ctx->request_list = pseudo;
  w.starting_style = options && options->starting_style;
  const bool marker_inside = options && options->marker_inside;
  w.res = res;
  GMARK_CSS_Condition_Call local_call;
  gmark_css_condition_call_init(&local_call);
  w.call = options && options->call ? options->call : &local_call;
  if (x->cond) {
    const GMARK_CSS_Status ps = css_conditions_prepare_call(x->cond, w.call);
    if (ps != GMARK_CSS_OK) {
      gmark_css_condition_call_free(&local_call);
      return ires(res, ps, NULL, NULL);
    }
  }
  w.orig_scope = ctx->scope;
  w.orig_ts = ctx->tree_scope;
  w.orig_nest = ctx->nest;
  ctx->status = GMARK_CSS_OK;
  ctx->missing = NULL;
  ctx->unsupported = NULL;
  ctx->ctr.work = 0;
  const size_t considered = ctx->ctr.rules_considered;
  bool missing = false;
  group * g0 = group_of(x, ctx, element, &missing);
  if (missing) {
    css_match_missing(ctx, GMARK_CSS_ELEMENT_CB_TREE_SCOPE);
    w.status = ctx->status;
  }
  if (w.status == GMARK_CSS_OK && g0) {
    (void)test_group(&w, g0);
    /* `:host::part(x)` of the shadow tree's own sheet styles the parts of the host the element is in */
    if (w.status == GMARK_CSS_OK && g0->shadow && g0->part.n && CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_CONTAINING_HOST)) {
      El own = ctx->iface.containing_host(ctx->iface.user, element);
      if (own) {
        (void)test_list(&w, &g0->part, NULL, own, g0->scope);
      }
    }
  }
  /* An element of a shadow tree: the user-agent and user sheets and the presentational hints belong to no tree (only author style sheets are scoped to one), and the
     ones registered for the document reach it. */
  if (w.status == GMARK_CSS_OK && CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_CONTAINING_HOST) && ctx->iface.containing_host(ctx->iface.user, element)) {
    group * outer = find_group_scope(x, NULL);
    if (outer && outer != g0) {
      w.outer_origins = true;
      (void)test_group(&w, outer);
      w.outer_origins = false;
    }
  }
  /* the shadow tree the element is the host of: its `:host` rules */
  if (w.status == GMARK_CSS_OK && x->has_shadow && CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_SHADOW_SCOPE)) {
    const void * ss = ctx->iface.shadow_scope(ctx->iface.user, element);
    group * gs = ss ? find_group_scope(x, ss) : NULL;
    if (gs) {
      (void)test_list(&w, &gs->host, NULL, NULL, gs->scope);
    }
  }
  /* the slots the element is assigned to, and the slots those are assigned to: the `::slotted()` rules of the shadow tree of each (the flat tree's chain) */
  if (w.status == GMARK_CSS_OK && x->has_shadow && CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_ASSIGNED_SLOT)) {
    for (El slot = css_match_is_shadow_slot(ctx, element) ? NULL : ctx->iface.assigned_slot(ctx->iface.user, element); slot && w.status == GMARK_CSS_OK; slot = ctx->iface.assigned_slot(ctx->iface.user, slot)) {
      bool m2 = false;
      group * gl = group_of(x, ctx, slot, &m2);
      if (gl && gl->shadow) {
        (void)test_list(&w, &gl->slotted, slot, NULL, gl->scope);
      }
      if (!css_match_work(ctx)) {
        w.status = ctx->status;
      }
    }
  }
  /* the hosts above the element: the `::part()` rules of the scope each host is in */
  if (w.status == GMARK_CSS_OK && x->has_part && CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_CONTAINING_HOST)) {
    for (El h = ctx->iface.containing_host(ctx->iface.user, element); h && w.status == GMARK_CSS_OK; h = ctx->iface.containing_host(ctx->iface.user, h)) {
      bool m2 = false;
      group * gh = group_of(x, ctx, h, &m2);
      if (gh && gh->part.n) {
        (void)test_list(&w, &gh->part, NULL, h, gh->scope);
      }
      if (!css_match_work(ctx)) {
        w.status = ctx->status;
      }
    }
  }
  ctx->scope = w.orig_scope;
  ctx->tree_scope = w.orig_ts;
  ctx->nest = w.orig_nest;
  GMARK_CSS_Status st = w.status;
  if (res) {
    res->work = ctx->ctr.rules_considered - considered;
  }
  if (st != GMARK_CSS_OK) {
    gmark_allocator_free(&ctx->alloc, w.hits);
    gmark_allocator_free(&ctx->alloc, w.rm);
    gmark_css_condition_call_free(&local_call);
    if (res && res->status != GMARK_CSS_OK) {
      return st; /* a container query already said what it needed */
    }
    return ires(res, st, ctx->missing ? ctx->missing : (ctx->unsupported ? ctx->unsupported : NULL),
        st == GMARK_CSS_E_UNSUPPORTED ? "a callback the sheets need is absent from the element interface" : NULL);
  }
  if (w.nhits > 1) {
    qsort(w.hits, w.nhits, sizeof *w.hits, hit_cmp);
  }
  /* the layer registry of each context that contributed, before the first candidate of any (giving a context its registry again is harmless) */
  const group * last = NULL;
  for (size_t i = 0; i < w.nhits && st == GMARK_CSS_OK; i++) {
    const group * g = x->pls[x->all[w.hits[i].ei].pl]->g;
    if (g != last) {
      st = gmark_css_candidates_use_layers(set, g->context, g->layers);
      last = g;
    }
  }
  size_t added = 0;
  /* the pseudo-element asked for, when only some properties apply to it (css_pseudo_apply.c) */
  unsigned asked = 0;
  if (w.request) {
    const GMARK_CSS_Compound * pc = &w.request->compounds[0];
    asked = css_pe_effective(&pc->simples[pc->simple_count - 1]);
  }
  for (size_t i = 0; i < w.nhits && st == GMARK_CSS_OK; i++) {
    if (i > 0 && w.hits[i].number == w.hits[i - 1].number && w.hits[i].run == w.hits[i - 1].run) {
      continue; // the same rule by another of its complex selectors: the most specific was first
    }
    const entry * e = &x->all[w.hits[i].ei];
    const placed * pl = x->pls[e->pl];
    const sheet_record * r = &pl->sheet->recs[e->rec];
    const sheet_run * run = &pl->sheet->runs[r->run];
    for (size_t j = 0; j < run->ndecl && st == GMARK_CSS_OK; j++) {
      const sheet_decl * d = &run->decls[j];
      if (asked && !d->custom) {
        GMARK_CSS_Property_Info pi;
        if (gmark_css_registry_property_info(x->registry, d->pv.property, &pi) && !css_pseudo_applies(asked, &pi, marker_inside)) {
          continue;
        }
      }
      GMARK_CSS_Cascade_Entry k;
      memset(&k, 0, sizeof k);
      k.origin = pl->origin;
      k.important = d->important;
      k.layer = r->layer < pl->lmap_n ? pl->lmap[r->layer] : 0;
      k.context = pl->g->context;
      k.scoped = w.hits[i].scoped;
      k.scope_distance = w.hits[i].dist;
      k.specificity = w.hits[i].spec;
      k.sheet = pl->number;
      k.rule = r->run;
      k.declaration = (uint32_t)j;
      k.rule_id = run->rule_id;
      k.declaration_id = d->id;
      k.span = d->span;
      k.presentational_hint = pl->hint;
      GMARK_CSS_Cascade_Result cr;
      memset(&cr, 0, sizeof cr);
      st = d->custom ? gmark_css_candidates_add_custom(set, &k, d->name, d->name_len, &d->pv, &cr) : gmark_css_candidates_add(set, &k, &d->pv, &cr);
      if (st != GMARK_CSS_OK) {
        ires(res, st, cr.name, cr.detail);
      }
      added++;
    }
  }
  gmark_allocator_free(&ctx->alloc, w.hits);
  gmark_allocator_free(&ctx->alloc, w.rm);
  gmark_css_condition_call_free(&local_call);
  (void)added;
  if (st != GMARK_CSS_OK && res && res->status == GMARK_CSS_OK) {
    ires(res, st, NULL, NULL);
  }
  return st;
}

static bool is_document_element(const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element) {
  if (!iface || !element) {
    return false;
  }
  GMARK_CSS_Element_Handle above = NULL;
  if (gmark_css_element_get_parent(iface, element, &above, NULL) != GMARK_CSS_OK || above) {
    return false;
  }
  /* an interface with no `containing_host` has no shadow trees */
  return gmark_css_element_get_containing_host(iface, element, &above, NULL) != GMARK_CSS_OK || !above;
}

bool css_pseudo_queries_originating(const GMARK_CSS_Selector_List * pseudo, const GMARK_CSS_Element_Interface * iface, GMARK_CSS_Element_Handle element) {
  if (!pseudo || pseudo->count != 1 || !pseudo->complex[0].compound_count || !pseudo->complex[0].compounds[0].simple_count) {
    return false;
  }
  const unsigned first = pseudo->complex[0].compounds[0].simples[0].pseudo;
  if (first == GMARK_CSS_SEL_PE_SLOTTED_FN || first == GMARK_CSS_SEL_PE_PART_FN) {
    return false;
  }
  const bool beside = first == GMARK_CSS_SEL_PE_SCROLL_MARKER_GROUP || first == GMARK_CSS_SEL_PE_SCROLL_BUTTON_FN;
  return !beside || is_document_element(iface, element);
}

GMARK_CSS_Status gmark_css_rules_collect(const GMARK_CSS_Rule_Index * x, GMARK_CSS_Selector_Match_Context * ctx, GMARK_CSS_Element_Handle element,
    const GMARK_CSS_Selector_List * pseudo, GMARK_CSS_Candidates * set, const GMARK_CSS_Rules_Collect_Options * options, GMARK_CSS_Rule_Index_Result * res) {
  /* the container reads of the conditions of the rules are the element's (and the pseudo-element's) in the call's dependency report; inside gmark_css_style_compute() that frame is already open */
  css_cq_frame frame;
  css_cq_frame_begin(&frame, options ? options->call : NULL, element, pseudo);
  GMARK_CSS_Status st = rules_collect(x, ctx, element, pseudo, set, options, res);
  if (!css_cq_frame_end(&frame) && st == GMARK_CSS_OK) {
    st = ires(res, GMARK_CSS_E_OOM, "container reads", "a container read could not be kept in the dependency report");
  }
  return st;
}
