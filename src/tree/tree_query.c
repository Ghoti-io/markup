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
 * The Markup queries (tree_query.h): the adapter and a match context made for the call, the walk of css_match.h for the descendants, the selector parsed as the DOM parses
 * one.
 */

#include <string.h>

#include <ghoti.io/markup/css/css_match.h>
#include <ghoti.io/markup/css/css_markup.h>
#include <ghoti.io/markup/tree/tree_query.h>

#define MAX_SELECTOR_BYTES ((size_t)1 << 20)

GMARK_Tree_Query_Options gmark_tree_query_options_default(void) {
  GMARK_Tree_Query_Options o;
  memset(&o, 0, sizeof o);
  o.selector = gmark_css_selector_options_default();
  return o;
}

void gmark_tree_query_result_free(GMARK_Tree_Query_Result * result) {
  if (!result) {
    return;
  }
  gmark_css_selector_result_free(&result->selector);
  memset(result, 0, sizeof *result);
}

typedef struct {
  GMARK_CSS_Markup_Adapter * adapter;
  GMARK_CSS_Selector_Match_Context * ctx;
  GMARK_CSS_Selector_List * owned;
  GMARK_Tree_Query_Result * result;
} Q;

static GMARK_Tree_Status map(GMARK_CSS_Status st) {
  switch (st) {
  case GMARK_CSS_OK: return GMARK_TREE_OK;
  case GMARK_CSS_E_OOM: return GMARK_TREE_E_OOM;
  case GMARK_CSS_E_INVALID:
  case GMARK_CSS_E_UNSUPPORTED:
  case GMARK_CSS_E_INTERNAL: return GMARK_TREE_E_INVALID;
  default: return GMARK_TREE_E_LIMIT;
  }
}

static GMARK_Tree_Status done(GMARK_Tree_Query_Result * r, GMARK_Tree_Status st, GMARK_CSS_Status css, const char * unsupported) {
  if (r) {
    r->status = st;
    r->message = gmark_tree_status_string(st);
    r->css_status = css;
    r->unsupported = unsupported;
  }
  return st;
}

/* A query takes its scope as const and hands back the nodes it found as the
 * caller's own, which is the scope's tree, the way strchr() does. The node is
 * an incomplete type here, and -Wstrict-aliasing=1 warns on a cast between
 * pointers to one that differ only in const, so the qualifier is dropped
 * through a void pointer. */
static GMARK_Tree_Node * mutable_node(const GMARK_Tree_Node * n) {
  const void * p = n;
  return (GMARK_Tree_Node *)p;
}

static bool is_scope_kind(const GMARK_Tree_Node * n) {
  const GMARK_Tree_Kind k = gmark_tree_node_kind(n);
  return k == GMARK_TREE_KIND_DOCUMENT || k == GMARK_TREE_KIND_FRAGMENT || k == GMARK_TREE_KIND_ELEMENT;
}

static void q_free(Q * q) {
  gmark_css_selector_match_context_free(q->ctx);
  gmark_css_markup_adapter_free(q->adapter);
  gmark_css_selector_list_free(q->owned);
}

/// Make the adapter and the context, and parse the selector if it is text. `scope_el` is the element `:scope` is, or NULL for the root.
static GMARK_Tree_Status q_open(Q * q, const GMARK_Tree_Node * node, const char * text, size_t length, const GMARK_CSS_Selector_List * list,
    const GMARK_Tree_Query_Options * options, const GMARK_Tree_Node * scope_el, GMARK_Tree_Query_Result * result) {
  memset(q, 0, sizeof *q);
  q->result = result;
  if (result) {
    memset(result, 0, sizeof *result);
    result->message = gmark_tree_status_string(GMARK_TREE_OK);
  }
  GMARK_Tree_Query_Options o = options ? *options : gmark_tree_query_options_default();
  if (!node || !is_scope_kind(node) || (!list && (!text && length)) || (!list && !text && !length && 0)) {
    return done(result, GMARK_TREE_E_INVALID, GMARK_CSS_E_INVALID, NULL);
  }
  if (!list) {
    if (length > MAX_SELECTOR_BYTES) {
      return done(result, GMARK_TREE_E_LIMIT, GMARK_CSS_E_LIMIT_INPUT, NULL);
    }
    GMARK_CSS_Selector_Options so = o.selector;
    if (!so.max_components && !so.max_list && !so.max_compounds && !so.max_depth && !so.max_diagnostics) {
      so = gmark_css_selector_options_default();
    }
    so.mode = GMARK_CSS_SELECTOR_COMPLEX_LIST;
    so.namespaces = NULL;
    if (!so.allocator) {
      so.allocator = o.allocator;
    }
    GMARK_CSS_Selector_Result sr;
    memset(&sr, 0, sizeof sr);
    GMARK_CSS_Status st = gmark_css_selector_parse(text ? text : "", length, &so, &q->owned, &sr);
    if (st != GMARK_CSS_OK) {
      if (result) {
        result->selector = sr;
      }
      else {
        gmark_css_selector_result_free(&sr);
      }
      return done(result, map(st), st, NULL);
    }
    if (!q->owned) {
      if (result) {
        result->selector = sr;
      }
      else {
        gmark_css_selector_result_free(&sr);
      }
      return done(result, GMARK_TREE_E_SELECTOR, GMARK_CSS_OK, NULL);
    }
    gmark_css_selector_result_free(&sr);
    list = q->owned;
  }
  q->owned = q->owned; /* the list the call uses is `list` */
  GMARK_CSS_Markup_Options mo;
  memset(&mo, 0, sizeof mo);
  mo.allocator = o.allocator;
  mo.kind = o.kind;
  mo.state = o.state;
  mo.user = o.user;
  const GMARK_Tree_Document * doc = gmark_tree_node_document(node);
  GMARK_CSS_Status st = gmark_css_markup_adapter_new(doc, &mo, &q->adapter);
  if (st != GMARK_CSS_OK) {
    q_free(q);
    return done(result, map(st), st, NULL);
  }
  GMARK_CSS_Selector_Match_Options mopt = gmark_css_markup_match_options(q->adapter);
  mopt.allocator = o.allocator;
  mopt.scope = scope_el;
  if (o.max_memo_entries) {
    mopt.max_memo_entries = o.max_memo_entries;
  }
  if (o.max_work) {
    mopt.max_work = o.max_work;
  }
  st = gmark_css_selector_match_context_new(gmark_css_markup_interface(q->adapter), &mopt, &q->ctx);
  if (st != GMARK_CSS_OK) {
    q_free(q);
    return done(result, map(st), st, NULL);
  }
  return GMARK_TREE_OK;
}

static GMARK_Tree_Status q_finish(Q * q, GMARK_CSS_Status st, const GMARK_CSS_Selector_Match_Result * mr) {
  const char * unsupported = NULL;
  if (st == GMARK_CSS_E_UNSUPPORTED && mr) {
    unsupported = mr->callback ? mr->callback : mr->selector;
  }
  const GMARK_Tree_Status ms = done(q->result, map(st), st, unsupported);
  q_free(q);
  return ms;
}

/// Visit the descendant elements of the node in document order; the node itself is skipped.
typedef struct {
  const GMARK_CSS_Selector_List * list;
  GMARK_CSS_Selector_Match_Context * ctx;
  const GMARK_Tree_Node * skip;
  GMARK_Tree_Query_Fn fn;
  void * user;
  GMARK_CSS_Status status;
  GMARK_CSS_Selector_Match_Result last;
  bool stopped; ///< the callback asked to stop: no root after the one it stopped in is walked
} Each;

static bool visit(void * user, GMARK_CSS_Element_Handle h) {
  Each * e = user;
  if (h == e->skip) {
    return true;
  }
  GMARK_CSS_Selector_Match_Result r;
  const GMARK_CSS_Status st = gmark_css_selector_match(e->list, e->ctx, h, NULL, &r);
  if (st != GMARK_CSS_OK) {
    e->status = st;
    e->last = r;
    return false;
  }
  if (r.matched && !e->fn(e->user, h)) {
    e->stopped = true;
    return false;
  }
  return true;
}

static GMARK_Tree_Status each_impl(const GMARK_Tree_Node * scope, const char * text, size_t length, const GMARK_CSS_Selector_List * list,
    const GMARK_Tree_Query_Options * options, GMARK_Tree_Query_Fn fn, void * user, GMARK_Tree_Query_Result * result) {
  Q q;
  const bool element = scope && gmark_tree_node_kind(scope) == GMARK_TREE_KIND_ELEMENT;
  GMARK_Tree_Status ms = q_open(&q, scope, text, length, list, options, element ? scope : NULL, result);
  if (ms != GMARK_TREE_OK) {
    return ms;
  }
  Each e;
  memset(&e, 0, sizeof e);
  e.list = list ? list : q.owned;
  e.ctx = q.ctx;
  e.skip = element ? scope : NULL;
  e.fn = fn;
  e.user = user;
  GMARK_CSS_Selector_Match_Result mr;
  memset(&mr, 0, sizeof mr);
  GMARK_CSS_Status st = GMARK_CSS_OK;
  if (element) {
    st = gmark_css_selector_match_walk(q.ctx, scope, visit, &e, &mr);
  }
  else {
    for (const GMARK_Tree_Node * c = gmark_tree_node_first_child(scope); c && st == GMARK_CSS_OK && e.status == GMARK_CSS_OK && !e.stopped; c = gmark_tree_node_next_sibling(c)) {
      if (gmark_tree_node_kind(c) == GMARK_TREE_KIND_ELEMENT) {
        st = gmark_css_selector_match_walk(q.ctx, c, visit, &e, &mr);
      }
    }
  }
  if (st == GMARK_CSS_OK && e.status != GMARK_CSS_OK) {
    st = e.status;
    mr = e.last;
  }
  return q_finish(&q, st, &mr);
}

/* ---- the first match ----------------------------------------------------------------------------------------------- */

typedef struct {
  const GMARK_Tree_Node * found;
} First;

static bool first_fn(void * user, const GMARK_Tree_Node * el) {
  ((First *)user)->found = el;
  return false;
}

static GMARK_Tree_Status first_impl(const GMARK_Tree_Node * scope, const char * text, size_t length, const GMARK_CSS_Selector_List * list,
    const GMARK_Tree_Query_Options * options, GMARK_Tree_Node ** out, GMARK_Tree_Query_Result * result) {
  if (!out) {
    return done(result, GMARK_TREE_E_INVALID, GMARK_CSS_E_INVALID, NULL);
  }
  First f = {NULL};
  const GMARK_Tree_Status ms = each_impl(scope, text, length, list, options, first_fn, &f, result);
  if (ms == GMARK_TREE_OK) {
    *out = mutable_node(f.found);
  }
  return ms;
}

GMARK_Tree_Status gmark_tree_query_selector(const GMARK_Tree_Node * scope, const char * selector, size_t length, const GMARK_Tree_Query_Options * options,
    GMARK_Tree_Node ** out, GMARK_Tree_Query_Result * result) {
  return first_impl(scope, selector, length, NULL, options, out, result);
}

GMARK_Tree_Status gmark_tree_query_selector_compiled(const GMARK_Tree_Node * scope, const GMARK_CSS_Selector_List * list,
    const GMARK_Tree_Query_Options * options, GMARK_Tree_Node ** out, GMARK_Tree_Query_Result * result) {
  if (!list) {
    return done(result, GMARK_TREE_E_INVALID, GMARK_CSS_E_INVALID, NULL);
  }
  return first_impl(scope, NULL, 0, list, options, out, result);
}

GMARK_Tree_Status gmark_tree_query_selector_each(const GMARK_Tree_Node * scope, const char * selector, size_t length,
    const GMARK_Tree_Query_Options * options, GMARK_Tree_Query_Fn fn, void * user, GMARK_Tree_Query_Result * result) {
  if (!fn) {
    return done(result, GMARK_TREE_E_INVALID, GMARK_CSS_E_INVALID, NULL);
  }
  return each_impl(scope, selector, length, NULL, options, fn, user, result);
}

GMARK_Tree_Status gmark_tree_query_selector_each_compiled(const GMARK_Tree_Node * scope, const GMARK_CSS_Selector_List * list,
    const GMARK_Tree_Query_Options * options, GMARK_Tree_Query_Fn fn, void * user, GMARK_Tree_Query_Result * result) {
  if (!fn || !list) {
    return done(result, GMARK_TREE_E_INVALID, GMARK_CSS_E_INVALID, NULL);
  }
  return each_impl(scope, NULL, 0, list, options, fn, user, result);
}

/* ---- all matches ---------------------------------------------------------------------------------------------------- */

typedef struct {
  GMARK_Allocator alloc;
  GMARK_Tree_Node ** items;
  size_t n;
  size_t cap;
  bool oom;
} Array;

static bool all_fn(void * user, const GMARK_Tree_Node * el) {
  Array * a = user;
  if (a->n == a->cap) {
    const size_t nc = a->cap ? a->cap * 2 : 16;
    GMARK_Tree_Node ** ni = gmark_allocator_realloc(&a->alloc, a->items, nc * sizeof *ni);
    if (!ni) {
      a->oom = true;
      return false;
    }
    a->items = ni;
    a->cap = nc;
  }
  a->items[a->n++] = mutable_node(el);
  return true;
}

static GMARK_Tree_Status all_impl(const GMARK_Tree_Node * scope, const char * text, size_t length, const GMARK_CSS_Selector_List * list,
    const GMARK_Tree_Query_Options * options, GMARK_Tree_Node *** out, size_t * count, GMARK_Tree_Query_Result * result) {
  if (!out || !count) {
    return done(result, GMARK_TREE_E_INVALID, GMARK_CSS_E_INVALID, NULL);
  }
  Array a;
  memset(&a, 0, sizeof a);
  a.alloc = *(options && options->allocator ? options->allocator : gmark_allocator_default());
  const GMARK_Tree_Status ms = each_impl(scope, text, length, list, options, all_fn, &a, result);
  if (ms != GMARK_TREE_OK || a.oom) {
    gmark_allocator_free(&a.alloc, a.items);
    return ms != GMARK_TREE_OK ? ms : done(result, GMARK_TREE_E_OOM, GMARK_CSS_E_OOM, NULL);
  }
  *out = a.items;
  *count = a.n;
  return GMARK_TREE_OK;
}

GMARK_Tree_Status gmark_tree_query_selector_all(const GMARK_Tree_Node * scope, const char * selector, size_t length,
    const GMARK_Tree_Query_Options * options, GMARK_Tree_Node *** out, size_t * count, GMARK_Tree_Query_Result * result) {
  return all_impl(scope, selector, length, NULL, options, out, count, result);
}

GMARK_Tree_Status gmark_tree_query_selector_all_compiled(const GMARK_Tree_Node * scope, const GMARK_CSS_Selector_List * list,
    const GMARK_Tree_Query_Options * options, GMARK_Tree_Node *** out, size_t * count, GMARK_Tree_Query_Result * result) {
  if (!list) {
    return done(result, GMARK_TREE_E_INVALID, GMARK_CSS_E_INVALID, NULL);
  }
  return all_impl(scope, NULL, 0, list, options, out, count, result);
}

void gmark_tree_query_free(const GMARK_Tree_Query_Options * options, GMARK_Tree_Node ** nodes) {
  gmark_allocator_free(options ? options->allocator : NULL, nodes);
}

/* ---- matches and closest ------------------------------------------------------------------------------------------------ */

static GMARK_Tree_Status closest_impl(const GMARK_Tree_Node * element, const char * text, size_t length, const GMARK_CSS_Selector_List * list,
    const GMARK_Tree_Query_Options * options, bool inclusive_only_self, bool * matched, GMARK_Tree_Node ** out, GMARK_Tree_Query_Result * result) {
  Q q;
  if (!element || gmark_tree_node_kind(element) != GMARK_TREE_KIND_ELEMENT) {
    return done(result, GMARK_TREE_E_INVALID, GMARK_CSS_E_INVALID, NULL);
  }
  GMARK_Tree_Status ms = q_open(&q, element, text, length, list, options, element, result);
  if (ms != GMARK_TREE_OK) {
    return ms;
  }
  const GMARK_CSS_Selector_List * l = list ? list : q.owned;
  GMARK_CSS_Status st = GMARK_CSS_OK;
  GMARK_CSS_Selector_Match_Result mr;
  memset(&mr, 0, sizeof mr);
  const GMARK_Tree_Node * found = NULL;
  for (const GMARK_Tree_Node * p = element; p && gmark_tree_node_kind(p) == GMARK_TREE_KIND_ELEMENT; p = gmark_tree_node_parent(p)) {
    st = gmark_css_selector_match(l, q.ctx, p, NULL, &mr);
    if (st != GMARK_CSS_OK || mr.matched) {
      if (st == GMARK_CSS_OK) {
        found = p;
      }
      break;
    }
    if (inclusive_only_self) {
      break;
    }
  }
  if (st == GMARK_CSS_OK) {
    if (matched) {
      *matched = found != NULL;
    }
    if (out) {
      *out = mutable_node(found);
    }
  }
  return q_finish(&q, st, &mr);
}

GMARK_Tree_Status gmark_tree_matches(const GMARK_Tree_Node * element, const char * selector, size_t length, const GMARK_Tree_Query_Options * options,
    bool * out, GMARK_Tree_Query_Result * result) {
  if (!out) {
    return done(result, GMARK_TREE_E_INVALID, GMARK_CSS_E_INVALID, NULL);
  }
  return closest_impl(element, selector, length, NULL, options, true, out, NULL, result);
}

GMARK_Tree_Status gmark_tree_matches_compiled(const GMARK_Tree_Node * element, const GMARK_CSS_Selector_List * list,
    const GMARK_Tree_Query_Options * options, bool * out, GMARK_Tree_Query_Result * result) {
  if (!out || !list) {
    return done(result, GMARK_TREE_E_INVALID, GMARK_CSS_E_INVALID, NULL);
  }
  return closest_impl(element, NULL, 0, list, options, true, out, NULL, result);
}

GMARK_Tree_Status gmark_tree_closest(const GMARK_Tree_Node * element, const char * selector, size_t length, const GMARK_Tree_Query_Options * options,
    GMARK_Tree_Node ** out, GMARK_Tree_Query_Result * result) {
  if (!out) {
    return done(result, GMARK_TREE_E_INVALID, GMARK_CSS_E_INVALID, NULL);
  }
  return closest_impl(element, selector, length, NULL, options, false, NULL, out, result);
}

GMARK_Tree_Status gmark_tree_closest_compiled(const GMARK_Tree_Node * element, const GMARK_CSS_Selector_List * list,
    const GMARK_Tree_Query_Options * options, GMARK_Tree_Node ** out, GMARK_Tree_Query_Result * result) {
  if (!out || !list) {
    return done(result, GMARK_TREE_E_INVALID, GMARK_CSS_E_INVALID, NULL);
  }
  return closest_impl(element, NULL, 0, list, options, false, NULL, out, result);
}
