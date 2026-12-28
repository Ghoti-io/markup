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

#include "css_link_to.h"
#include "css_match_internal.h"
#include "css_cascade_internal.h"
#include "css_cq_unit.h"
#include "css_container_internal.h"
#include "css_container_reads.h"
#include "css_html_hints_internal.h"
#include "css_html_ua_internal.h"
#include "css_scope_roots.h"
#include "css_pseudo_apply.h"
#include "css_registry_internal.h"
#include "css_restyle.h"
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

/// The `::nth-fragment()` of a compound that is not a rule's subject.
typedef struct {
  int64_t a, b;
  bool more;   ///< Pseudo-classes come after it: which boxes they hold for is not of the number alone.
} fragment_rule;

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
  GMARK_CSS_Locations * locations;    ///< The `@location` rules `:link-to()` names (owned); NULL: the match context's.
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
  fragment_rule * fragments; ///< of every rule in a bucket (gmark_css_rule_index_fragments_alike())
  size_t nfragments, capfragments;
  struct css_restyle * restyle; ///< gmark_css_rule_index_restyles(), made when frozen.
};

/* ---- what css_restyle.c reads ---------------------------------------------------------------------------------- */

const GMARK_Allocator * css_rule_index_allocator(const GMARK_CSS_Rule_Index * x) {
  return &x->alloc;
}

const struct css_restyle * css_rule_index_restyle(const GMARK_CSS_Rule_Index * x) {
  return x->frozen ? x->restyle : NULL;
}

bool css_rule_index_reaches_shadow(const GMARK_CSS_Rule_Index * x) {
  return x->has_shadow || x->has_part;
}

size_t css_rule_index_entry_count(const GMARK_CSS_Rule_Index * x) {
  return x->nall;
}

const sheet_record * css_rule_index_entry(const GMARK_CSS_Rule_Index * x, size_t i, const sheet_scope ** import_scope) {
  const placed * p = x->pls[x->all[i].pl];
  *import_scope = p->scope0;
  return &p->sheet->recs[x->all[i].rec];
}

size_t css_rule_index_placement_count(const GMARK_CSS_Rule_Index * x) {
  return x->npl;
}

const GMARK_CSS_Sheet * css_rule_index_placement_sheet(const GMARK_CSS_Rule_Index * x, size_t i) {
  return x->pls[i]->sheet;
}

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

void css_rule_index_set_locations(GMARK_CSS_Rule_Index * x, GMARK_CSS_Locations * locations) {
  gmark_css_locations_free(x->locations);
  x->locations = locations;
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
  gmark_css_locations_free(x->locations);
  gmark_allocator_free(&a, x->pls);
  gmark_allocator_free(&a, x->groups);
  gmark_allocator_free(&a, x->gslots);
  gmark_allocator_free(&a, x->fragments);
  css_restyle_free(x->restyle);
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
  for (size_t i = 0; cx->fragment_ancestor && i + 1 < cx->compound_count; i++) {
    const GMARK_CSS_Compound * cp = &cx->compounds[i];
    if (cp->first_pseudo_element < cp->simple_count) {
      const GMARK_CSS_Simple * pe = &cp->simples[cp->first_pseudo_element];
      void * grown = x->fragments;
      if (!vgrow(a, &grown, &x->capfragments, x->nfragments + 1, sizeof *x->fragments)) {
        return GMARK_CSS_E_OOM;
      }
      x->fragments = grown;
      x->fragments[x->nfragments++] = (fragment_rule){pe->anb_a, pe->anb_b, cp->first_pseudo_element + 1 < cp->simple_count};
    }
  }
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
  x->restyle = css_restyle_build(x);
  if (!x->restyle) {
    return ires(res, GMARK_CSS_E_OOM, NULL, NULL);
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

bool gmark_css_rule_index_fragments_alike(const GMARK_CSS_Rule_Index * x, uint64_t one, uint64_t other) {
  bool alike = true;
  for (size_t i = 0; x && alike && one != other && i < x->nfragments; i++) {
    const fragment_rule * f = &x->fragments[i];
    const bool in_one = one && css_anb_has(f->a, f->b, one), in_other = other && css_anb_has(f->a, f->b, other);
    alike = in_one == in_other && !(f->more && in_one);
  }
  return alike;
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
  bool in_fragment;   ///< The selector has `::nth-fragment()` before its subject: only what applies to `::first-letter` is taken from it.
} hit;

typedef struct {
  const GMARK_CSS_Rule_Index * x;
  struct GMARK_CSS_Selector_Match_Context * ctx;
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
  bool probe;                           ///< Only whether a rule that declares something matches is asked: the walk stops at the first and keeps none.
  bool found;                           ///< (probe) One does.
  const GMARK_CSS_Property_Id * only;   ///< (probe) With `n_only`, a rule counts only if it declares one of these.
  size_t n_only;
  bool outer_origins;                   ///< The document's rules are tested for an element of a shadow tree: only those of the user-agent and user origins and the presentational hints take part.
} walk;

static El parent_of(struct GMARK_CSS_Selector_Match_Context * ctx, El e) {
  return ctx->iface.parent(ctx->iface.user, e);
}

/// The shadow host above the top of the shadow tree `e` is in, or NULL.
static El host_of(struct GMARK_CSS_Selector_Match_Context * ctx, El e) {
  return CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_CONTAINING_HOST) ? ctx->iface.containing_host(ctx->iface.user, e) : NULL;
}

/// What the roots of a rule are asked about it with.
typedef struct {
  walk * w;
  const sheet_record * r;
  const GMARK_CSS_Complex * cx;
  El slot, host;
  bool implied; ///< The implied `:where(:scope) ` is in front of the selector.
} scoped_rule;

/// The rule's selector against the element with `root` for the scoping root.
static bool rule_matches_under(void * user, El root) {
  const scoped_rule * q = user;
  struct GMARK_CSS_Selector_Match_Context * ctx = q->w->ctx;
  ctx->scope = root;
  ctx->nest = q->r->nest;
  ctx->implied_cx = q->implied ? q->cx : NULL;
  const bool m = ctx->status == GMARK_CSS_OK && css_match_complex_full(ctx, q->r->list, q->cx, q->w->element, q->w->request, q->slot, q->host);
  ctx->implied_cx = NULL;
  return m && ctx->status == GMARK_CSS_OK;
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
  const css_scope_env env = {ctx, pl->uid, pl->scope0, pl->implicit_root, pl->g->shadow ? pl->g->scope : NULL, w->orig_scope};
  const css_scope_state * roots = NULL;
  if (!css_scope_roots(&env, sc, w->element, &roots)) {
    return false;
  }
  const css_scope_node * root = css_scope_next(roots, NULL);
  if (!root) {
    return false;
  }
  scoped_rule q = {w, r, cx, slot, host, implied};
  size_t up = 0;
  css_scope_selector_kind kind = css_scope_classify(cx, r->nest, &up);
  if (implied) {
    kind = CSS_SCOPE_SEL_BELOW; /* `:where(:scope) x` */
  }
  if (kind == CSS_SCOPE_SEL_FIXED) {
    /* one root can be it */
    root = up <= roots->depth ? css_scope_at(roots, roots->depth - (uint32_t)up) : NULL;
    if (!root || !rule_matches_under(&q, root->el)) {
      return false;
    }
  }
  else if (kind == CSS_SCOPE_SEL_INDEPENDENT) {
    /* the root matters only for which elements are in the scope */
    if (!rule_matches_under(&q, w->orig_scope)) {
      return false;
    }
  }
  else if (kind == CSS_SCOPE_SEL_BELOW && cx->compound_count == (implied ? 1u : 2u)) {
    /* `x`: any root above the element serves as the root to match with, and the parent is one; the nearest above it is the one */
    if (root->depth == roots->depth) {
      root = css_scope_next(roots, root);
    }
    El parent = parent_of(ctx, w->element);
    if (!parent) {
      parent = host_of(ctx, w->element);
    }
    if (!root || !parent || !rule_matches_under(&q, parent)) {
      return false;
    }
  }
  else if (kind == CSS_SCOPE_SEL_BELOW) {
    root = css_scope_nearest_accepting(&env, roots, rule_matches_under, &q);
    if (!root) {
      return false;
    }
  }
  else {
    /* each root has its own answer: nearest first */
    while (root && !rule_matches_under(&q, root->el)) {
      if (ctx->status != GMARK_CSS_OK || !css_match_work(ctx)) {
        return false;
      }
      root = css_scope_next(roots, root);
    }
    if (!root) {
      return false;
    }
  }
  if (ctx->status != GMARK_CSS_OK) {
    return false;
  }
  *dist = roots->depth - root->depth;
  return true;
}

/// Whether the declarations of `r` count for a probe: any, or one of the properties it asks for.
static bool probe_counts(const walk * w, const placed * pl, const sheet_record * r) {
  if (!w->n_only) {
    return true;
  }
  const sheet_run * run = &pl->sheet->runs[r->run];
  for (size_t j = 0; j < run->ndecl; j++) {
    const sheet_decl * d = &run->decls[j];
    for (size_t k = 0; !d->custom && k < w->n_only; k++) {
      if (d->pv.property == w->only[k]) {
        return true;
      }
    }
  }
  return false;
}

static bool add_hit(walk * w, const placed * pl, uint32_t ei, const sheet_record * r, uint32_t dist, bool scoped) {
  if (w->probe) {
    if (!probe_counts(w, pl, r)) {
      return true;
    }
    w->found = true;   /* (a rule with an empty block has no record) */
    return false;
  }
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
  h->in_fragment = r->list->complex[r->cx].fragment_ancestor;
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

/// Whether the walk has more to look at: nothing failed, and an answer that needs one rule has none yet.
static bool walk_on(const walk * w) {
  return w->status == GMARK_CSS_OK && !w->found;
}

/// Test the records of a list (indexes into `all`), those that apply to what is asked (the element, or the pseudo-element). False when the walk is at its end (walk_on()).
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
    /* `:link-to()` reads the sheet's base URL and the index's names; both are the caller's again afterwards */
    const struct GMARK_CSS_Locations * locations = ctx->locations;
    ctx->locations = w->x->locations ? w->x->locations : locations;
    ctx->sheet_base = pl->sheet->base_url;
    bool m = record_matches(w, pl, r, slot, host, &dist, &scoped);
    ctx->locations = locations;
    ctx->sheet_base = NULL;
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

/// The rules that match, into `set`; or, with `declared`, only whether one of them that declares something does (`set` is not used).
static GMARK_CSS_Status rules_collect(const GMARK_CSS_Rule_Index * x, GMARK_CSS_Selector_Match_Context * ctx, GMARK_CSS_Element_Handle element,
    const GMARK_CSS_Selector_List * pseudo, GMARK_CSS_Candidates * set, bool * declared, const GMARK_CSS_Property_Id * only, size_t n_only,
    const GMARK_CSS_Rules_Collect_Options * options, GMARK_CSS_Rule_Index_Result * res) {
  ires_init(res);
  if (!x || !ctx || !element || (!set && !declared)) {
    return ires(res, GMARK_CSS_E_INVALID, NULL, "a NULL argument");
  }
  if (!x->frozen) {
    return ires(res, GMARK_CSS_E_INVALID, NULL, "the index is not frozen");
  }
  if (!declared && gmark_css_candidates_sealed(set)) {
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
  w.probe = declared != NULL;
  w.only = only;
  w.n_only = n_only;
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
  if (walk_on(&w) && g0) {
    (void)test_group(&w, g0);
    /* `:host::part(x)` of the shadow tree's own sheet styles the parts of the host the element is in */
    if (walk_on(&w) && g0->shadow && g0->part.n && CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_CONTAINING_HOST)) {
      El own = ctx->iface.containing_host(ctx->iface.user, element);
      if (own) {
        (void)test_list(&w, &g0->part, NULL, own, g0->scope);
      }
    }
  }
  /* An element of a shadow tree: the user-agent and user sheets and the presentational hints belong to no tree (only author style sheets are scoped to one), and the
     ones registered for the document reach it. */
  if (walk_on(&w) && CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_CONTAINING_HOST) && ctx->iface.containing_host(ctx->iface.user, element)) {
    group * outer = find_group_scope(x, NULL);
    if (outer && outer != g0) {
      w.outer_origins = true;
      (void)test_group(&w, outer);
      w.outer_origins = false;
    }
  }
  /* the shadow tree the element is the host of: its `:host` rules */
  if (walk_on(&w) && x->has_shadow && CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_SHADOW_SCOPE)) {
    const void * ss = ctx->iface.shadow_scope(ctx->iface.user, element);
    group * gs = ss ? find_group_scope(x, ss) : NULL;
    if (gs) {
      (void)test_list(&w, &gs->host, NULL, NULL, gs->scope);
    }
  }
  /* the slots the element is assigned to, and the slots those are assigned to: the `::slotted()` rules of the shadow tree of each (the flat tree's chain) */
  if (walk_on(&w) && x->has_shadow && CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_ASSIGNED_SLOT)) {
    for (El slot = css_match_is_shadow_slot(ctx, element) ? NULL : ctx->iface.assigned_slot(ctx->iface.user, element); slot && walk_on(&w); slot = ctx->iface.assigned_slot(ctx->iface.user, slot)) {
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
  if (walk_on(&w) && x->has_part && CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_CONTAINING_HOST)) {
    for (El h = ctx->iface.containing_host(ctx->iface.user, element); h && walk_on(&w); h = ctx->iface.containing_host(ctx->iface.user, h)) {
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
      gmark_css_condition_call_free(&local_call);
    if (res && res->status != GMARK_CSS_OK) {
      return st; /* a container query already said what it needed */
    }
    return ires(res, st, ctx->missing ? ctx->missing : (ctx->unsupported ? ctx->unsupported : NULL),
        st == GMARK_CSS_E_UNSUPPORTED ? "a callback the sheets need is absent from the element interface" : NULL);
  }
  if (declared) {
    *declared = w.found;
    gmark_css_condition_call_free(&local_call);
    return GMARK_CSS_OK;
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
  set->pseudo = asked;
  set->marker_inside = marker_inside;
  const bool of_box = css_fragment_requested(pseudo) != 0;
  for (size_t i = 0; i < w.nhits && st == GMARK_CSS_OK; i++) {
    if (i > 0 && w.hits[i].number == w.hits[i - 1].number && w.hits[i].run == w.hits[i - 1].run) {
      continue; // the same rule by another of its complex selectors: the most specific was first
    }
    /* the selector that gives the declarations of the properties that do not apply to `::first-letter`: the most specific with no `::nth-fragment()` before its subject, if there is one */
    size_t whole = i;
    while (whole < w.nhits && w.hits[whole].number == w.hits[i].number && w.hits[whole].run == w.hits[i].run && w.hits[whole].in_fragment) {
      whole++;
    }
    if (whole == w.nhits || w.hits[whole].number != w.hits[i].number || w.hits[whole].run != w.hits[i].run) {
      whole = w.nhits;
    }
    const entry * e = &x->all[w.hits[i].ei];
    const placed * pl = x->pls[e->pl];
    const sheet_record * r = &pl->sheet->recs[e->rec];
    const sheet_run * run = &pl->sheet->runs[r->run];
    for (size_t j = 0; j < run->ndecl && st == GMARK_CSS_OK; j++) {
      const sheet_decl * d = &run->decls[j];
      size_t by = i;
      if ((asked || whole != i) && !d->custom) {
        GMARK_CSS_Property_Info pi;
        if (gmark_css_registry_property_info(x->registry, d->pv.property, &pi)) {
          if (asked && !css_pseudo_applies(asked, &pi, marker_inside)) {
            continue;
          }
          if (whole != i && !css_pseudo_applies(GMARK_CSS_SEL_PE_FIRST_LETTER, &pi, false)) {
            by = whole;
          }
        }
      }
      if (by == w.nhits) {
        continue;
      }
      GMARK_CSS_Cascade_Entry k;
      memset(&k, 0, sizeof k);
      k.origin = pl->origin;
      k.important = d->important;
      k.layer = r->layer < pl->lmap_n ? pl->lmap[r->layer] : 0;
      k.context = pl->g->context;
      k.scoped = w.hits[by].scoped;
      k.scope_distance = w.hits[by].dist;
      k.specificity = w.hits[by].spec;
      k.fragment = of_box;
      k.sheet = pl->number;
      k.rule = r->run;
      k.declaration = (uint32_t)j;
      k.rule_id = run->rule_id;
      k.declaration_id = d->id;
      k.span = d->span;
      k.presentational_hint = pl->hint;
      k.base_url = pl->sheet->base_url;
      GMARK_CSS_Cascade_Result cr;
      memset(&cr, 0, sizeof cr);
      st = d->custom ? gmark_css_candidates_add_custom(set, &k, d->name, d->name_len, &d->pv, &cr) : css_candidates_add_cached(set, &k, &d->pv, (GCU_Atomic_Ptr *)&d->longhands, &pl->sheet->alloc, &cr);
      if (st != GMARK_CSS_OK) {
        ires(res, st, cr.name, cr.detail);
      }
      added++;
    }
  }
  gmark_allocator_free(&ctx->alloc, w.hits);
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

/// rules_collect() in a frame of the dependency report, with the fragment boxes given set.
static GMARK_CSS_Status collect_in_frame(const GMARK_CSS_Rule_Index * x, GMARK_CSS_Selector_Match_Context * ctx, GMARK_CSS_Element_Handle element,
    const GMARK_CSS_Selector_List * pseudo, GMARK_CSS_Candidates * set, bool * declared, const GMARK_CSS_Property_Id * only, size_t n_only,
    const GMARK_CSS_Rules_Collect_Options * options, GMARK_CSS_Rule_Index_Result * res) {
  /* the container reads of the conditions of the rules are the element's (and the pseudo-element's) in the call's dependency report; inside gmark_css_style_compute() that frame is already open */
  css_cq_frame frame;
  css_cq_frame_begin(&frame, options ? options->call : NULL, element, pseudo);
  if (ctx && !ctx->collecting++) {
    css_memo_trim(ctx);   /* between elements: nothing holds a pointer into the memo */
  }
  const bool placed_here = ctx && options && options->fragment_count;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  if (placed_here) {
    st = gmark_css_selector_match_set_fragments(ctx, options->fragments, options->fragment_count);
    if (st != GMARK_CSS_OK) {
      ires_init(res);
      ires(res, st, "fragments", "the fragment boxes given could not be set");
    }
  }
  if (st == GMARK_CSS_OK) {
    st = rules_collect(x, ctx, element, pseudo, set, declared, only, n_only, options, res);
  }
  if (placed_here) {
    (void)gmark_css_selector_match_set_fragments(ctx, NULL, 0);
  }
  if (ctx) {
    ctx->collecting--;
  }
  if (!css_cq_frame_end(&frame) && st == GMARK_CSS_OK) {
    st = ires(res, GMARK_CSS_E_OOM, "container reads", "a container read could not be kept in the dependency report");
  }
  return st;
}

GMARK_CSS_Status gmark_css_rules_collect(const GMARK_CSS_Rule_Index * x, GMARK_CSS_Selector_Match_Context * ctx, GMARK_CSS_Element_Handle element,
    const GMARK_CSS_Selector_List * pseudo, GMARK_CSS_Candidates * set, const GMARK_CSS_Rules_Collect_Options * options, GMARK_CSS_Rule_Index_Result * res) {
  return collect_in_frame(x, ctx, element, pseudo, set, NULL, NULL, 0, options, res);
}

GMARK_CSS_Status css_rules_declare(const GMARK_CSS_Rule_Index * x, GMARK_CSS_Selector_Match_Context * ctx, GMARK_CSS_Element_Handle element, const GMARK_CSS_Selector_List * pseudo,
    const GMARK_CSS_Rules_Collect_Options * options, const GMARK_CSS_Property_Id * only, size_t n_only, bool * declared, GMARK_CSS_Rule_Index_Result * res) {
  return collect_in_frame(x, ctx, element, pseudo, NULL, declared, only, n_only, options, res);
}
