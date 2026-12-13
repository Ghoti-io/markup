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
 * The scoping roots of an `@scope`, kept for each element and made from its parent's (css_scope_roots.h).
 */

#include "css_scope_roots.h"

#include <string.h>

/* ---- the arena the lists live in: freed with the memo that points into it ------------------------------ */

#define BLOCK_BYTES ((size_t)16 * 1024)

typedef struct block {
  struct block * next;
  size_t used;
  union {
    void * p;
    uint64_t u;
  } data[];
} block;

static void * take(struct GMARK_CSS_Selector_Match_Context * ctx, size_t n) {
  block * b = ctx->scope_arena;
  n = (n + sizeof b->data[0] - 1) / sizeof b->data[0] * sizeof b->data[0];
  if (!b || BLOCK_BYTES - b->used < n) {
    b = gmark_allocator_malloc(&ctx->alloc, sizeof *b + BLOCK_BYTES);
    if (!b) {
      css_match_fail(ctx, GMARK_CSS_E_OOM);
      return NULL;
    }
    b->next = ctx->scope_arena;
    b->used = 0;
    ctx->scope_arena = b;
    ctx->scope_arena_bytes += BLOCK_BYTES;
  }
  void * p = (char *)b->data + b->used;
  b->used += n;
  return p;
}

void css_scope_arena_free(struct GMARK_CSS_Selector_Match_Context * ctx) {
  block * b = ctx->scope_arena;
  while (b) {
    block * next = b->next;
    gmark_allocator_free(&ctx->alloc, b);
    b = next;
  }
  ctx->scope_arena = NULL;
  ctx->scope_arena_bytes = 0;
}

/* ---- a list -------------------------------------------------------------------------------------------- */

/* A node in front of `next`. `jump` is Myers's: it skips as many as the two jumps before it did together when those were equal, which gives a search its logarithm. */
static const css_scope_node * push(struct GMARK_CSS_Selector_Match_Context * ctx, const css_scope_node * next, El el, uint32_t depth, const css_scope_node * outer,
    uint32_t outer_ceil) {
  css_scope_node * n = take(ctx, sizeof *n);
  if (!n) {
    return NULL;
  }
  n->el = el;
  n->depth = depth;
  n->next = next;
  n->length = next ? next->length + 1 : 1;
  n->jump = next;
  if (next && next->jump && next->jump->jump && next->length - next->jump->length == next->jump->length - next->jump->jump->length) {
    n->jump = next->jump->jump;
  }
  n->outer = outer;
  n->outer_ceil = outer_ceil;
  return n;
}

/* The node of depth `depth` in the list from `n`, whose depths decrease. */
static const css_scope_node * search(const css_scope_node * n, uint32_t depth) {
  while (n && n->depth > depth) {
    n = n->jump && n->jump->depth >= depth ? n->jump : n->next;
  }
  return n && n->depth == depth ? n : NULL;
}

/* The last node from `n` of depth `ceil` or more: the furthest root. `n` itself is one. */
static const css_scope_node * furthest(const css_scope_node * n, uint32_t ceil) {
  while (n->next && n->next->depth >= ceil) {
    n = n->jump && n->jump->depth >= ceil ? n->jump : n->next;
  }
  return n;
}

/* Whether the root a node stands for is one still: in a scope inside another, one of the outer roots it was found under is. The recursion is as deep as the scopes are nested. */
static bool alive(const css_scope_state * s, const css_scope_node * n) {
  if (!s->outer) {
    return true;
  }
  for (const css_scope_node * q = n->outer; q && q->depth >= n->outer_ceil; q = q->next) {
    if (q->depth < s->outer->ceil) {
      return false;
    }
    const css_scope_node * m = search(s->outer->head, q->depth);
    if (m && alive(s->outer, m)) {
      return true;
    }
  }
  return false;
}

const css_scope_node * css_scope_next(const css_scope_state * s, const css_scope_node * from) {
  for (const css_scope_node * n = from ? from->next : s->head; n && n->depth >= s->ceil; n = n->next) {
    if (alive(s, n)) {
      return n;
    }
  }
  return NULL;
}

const css_scope_node * css_scope_at(const css_scope_state * s, uint32_t depth) {
  if (depth < s->ceil) {
    return NULL;
  }
  const css_scope_node * n = search(s->head, depth);
  return n && alive(s, n) ? n : NULL;
}

const css_scope_node * css_scope_nearest_accepting(const css_scope_env * env, const css_scope_state * s, bool (*accepts)(void * user, El root), void * user) {
  struct GMARK_CSS_Selector_Match_Context * ctx = env->ctx;
  const css_scope_node * n = s->head;
  if (!n || n->depth < s->ceil) {
    return NULL;
  }
  if (!css_match_work(ctx)) {
    return NULL;
  }
  /* the furthest first: what it refuses every root does, and it is one element's root and another's, so what the matcher keeps about the answer serves them both */
  const css_scope_node * last = furthest(n, s->ceil);
  if (!accepts(user, last->el) || ctx->status != GMARK_CSS_OK) {
    return NULL;
  }
  if (n != last && !accepts(user, n->el)) {
    /* n is refused and `last` accepted: go up past what is refused */
    while (ctx->status == GMARK_CSS_OK && n != last) {
      if (!css_match_work(ctx)) {
        return NULL;
      }
      if (n->jump && n->jump->depth > last->depth && !accepts(user, n->jump->el)) {
        n = n->jump;
        continue;
      }
      n = n->next;
      if (n == last || (ctx->status == GMARK_CSS_OK && accepts(user, n->el))) {
        break;
      }
    }
  }
  if (ctx->status != GMARK_CSS_OK) {
    return NULL;
  }
  return alive(s, n) ? n : css_scope_next(s, n);
}

/* ---- how a selector reads the root --------------------------------------------------------------------- */

/* Whether a simple selector stands for the scoping root itself. */
static bool is_root(const GMARK_CSS_Simple * s, const css_nest * nest) {
  return (s->kind == GMARK_CSS_SIMPLE_NESTING && (!nest || !nest->list)) || (s->kind == GMARK_CSS_SIMPLE_PSEUDO_CLASS && s->pseudo == GMARK_CSS_SEL_PC_SCOPE);
}

static bool reads_root(const GMARK_CSS_Simple * s) {
  if (s->kind == GMARK_CSS_SIMPLE_NESTING || (s->kind == GMARK_CSS_SIMPLE_PSEUDO_CLASS && s->pseudo == GMARK_CSS_SEL_PC_SCOPE)) {
    return true;
  }
  for (size_t k = 0; s->list && k < s->list->count; k++) {
    if (s->list->complex[k].anchor_dependent) {
      return true;
    }
  }
  return false;
}

css_scope_selector_kind css_scope_classify(const GMARK_CSS_Complex * cx, const css_nest * nest, size_t * up) {
  *up = 0;
  if (!cx->anchor_dependent) {
    return CSS_SCOPE_SEL_INDEPENDENT;
  }
  const GMARK_CSS_Compound * first = &cx->compounds[0];
  size_t roots = 0;
  for (size_t i = 0; i < first->simple_count; i++) {
    if (is_root(&first->simples[i], nest)) {
      roots++;
    }
    else if (reads_root(&first->simples[i])) {
      return CSS_SCOPE_SEL_GENERAL;
    }
  }
  if (!roots) {
    return CSS_SCOPE_SEL_GENERAL;
  }
  size_t children = 0;
  bool fixed = true;
  for (size_t c = 1; c < cx->compound_count; c++) {
    const GMARK_CSS_Compound * cmp = &cx->compounds[c];
    for (size_t i = 0; i < cmp->simple_count; i++) {
      if (reads_root(&cmp->simples[i])) {
        return CSS_SCOPE_SEL_GENERAL;
      }
    }
    if (cmp->combinator == GMARK_CSS_COMBINATOR_CHILD) {
      children++;
    }
    else if (cmp->combinator != GMARK_CSS_COMBINATOR_NEXT_SIBLING && cmp->combinator != GMARK_CSS_COMBINATOR_SUBSEQUENT_SIBLING) {
      fixed = false;
    }
  }
  if (cx->compound_count > 1 && cx->compounds[1].combinator == GMARK_CSS_COMBINATOR_DESCENDANT) {
    return roots == 1 && first->simple_count == 1 ? CSS_SCOPE_SEL_BELOW : CSS_SCOPE_SEL_GENERAL;
  }
  if (fixed && (cx->compound_count == 1 || cx->compounds[1].combinator == GMARK_CSS_COMBINATOR_CHILD)) {
    *up = children;
    return CSS_SCOPE_SEL_FIXED;
  }
  return CSS_SCOPE_SEL_GENERAL;
}

/* ---- the roots of one element from those of its parent -------------------------------------------------- */

typedef struct {
  const css_scope_env * env;
  const GMARK_CSS_Selector_List * list;
  const GMARK_CSS_Complex * cx;
  El element;
} asking;

/* One complex selector of a start or a limit against an element, with `:scope` as given. */
static bool matches_complex(const css_scope_env * env, const GMARK_CSS_Selector_List * list, const GMARK_CSS_Complex * cx, El element, El scope, const css_nest * nest) {
  struct GMARK_CSS_Selector_Match_Context * ctx = env->ctx;
  ctx->scope = scope;
  ctx->nest = nest;
  return ctx->status == GMARK_CSS_OK && css_match_chain(ctx, list, cx, cx->compound_count - 1, element) && ctx->status == GMARK_CSS_OK;
}

static bool accepts_below(void * user, El root) {
  const asking * a = user;
  return matches_complex(a->env, a->list, a->cx, a->element, root, NULL);
}

static bool matches_list(const css_scope_env * env, const GMARK_CSS_Selector_List * list, El element, El scope, const css_nest * nest) {
  env->ctx->scope = scope;
  env->ctx->nest = nest;
  return env->ctx->status == GMARK_CSS_OK && css_match_any(env->ctx, list, element) && env->ctx->status == GMARK_CSS_OK;
}

static El parent_or_host(struct GMARK_CSS_Selector_Match_Context * ctx, El e, bool * crossed) {
  if (*crossed) {
    return NULL; /* a selector of a tree matches no element of the one above it, so the climb ends at the host */
  }
  El up = ctx->iface.parent(ctx->iface.user, e);
  if (!up && CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_CONTAINING_HOST)) {
    up = ctx->iface.containing_host(ctx->iface.user, e);
    *crossed = up != NULL;
  }
  return up;
}

/* Whether `x` is a start by itself: "If no <scope-start> is specified, the scoping root is the parent element of the owner node of the stylesheet ... (If no such element exists and the containing
   node tree is a shadow tree, then the scoping root is the shadow host.)" (CSS Cascade 6, "Scoping Roots"). */
static bool implicit_start(const css_scope_env * env, El x) {
  struct GMARK_CSS_Selector_Match_Context * ctx = env->ctx;
  return env->implicit_root ? x == env->implicit_root
                            : env->shadow_scope && CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_SHADOW_SCOPE) && ctx->iface.shadow_scope(ctx->iface.user, x) == env->shadow_scope;
}

/* The nodes of a list from `head` down to `ceil`, without those `gone` marks, sharing what is after the last of them that goes. `kept` is scratch of the length of the live part. */
static const css_scope_node * without(struct GMARK_CSS_Selector_Match_Context * ctx, const css_scope_node ** kept, size_t live, const bool * gone) {
  size_t last = live;
  while (last > 0 && !gone[last - 1]) {
    last--;
  }
  if (!last) {
    return live ? kept[0] : NULL;
  }
  const css_scope_node * head = kept[last - 1]->next;
  for (size_t i = last; i-- > 0;) {
    if (!gone[i]) {
      head = push(ctx, head, kept[i]->el, kept[i]->depth, kept[i]->outer, kept[i]->outer_ceil);
      if (!head) {
        return NULL;
      }
    }
  }
  return head;
}

/* Take one root out of the list: those in front of it, which are deeper (no more than the parents the limit counted), are made again. */
static bool take_out(struct GMARK_CSS_Selector_Match_Context * ctx, css_scope_state * s, const css_scope_node * gone) {
  const size_t live = s->head->length - gone->length + 1;
  const css_scope_node ** kept = gmark_allocator_malloc(&ctx->alloc, live * sizeof *kept);
  bool * out = gmark_allocator_calloc(&ctx->alloc, live, sizeof *out);
  const bool ok = kept && out;
  if (ok) {
    const css_scope_node * n = s->head;
    for (size_t i = 0; i < live; i++, n = n->next) {
      kept[i] = n;
    }
    out[live - 1] = true;
    s->head = without(ctx, kept, live, out);
  }
  else {
    css_match_fail(ctx, GMARK_CSS_E_OOM);
  }
  gmark_allocator_free(&ctx->alloc, (void *)kept);
  gmark_allocator_free(&ctx->alloc, out);
  return ok && ctx->status == GMARK_CSS_OK;
}

/* Take from a list what a limit that reads the root in no simpler way takes: the roots it matches `x` with. */
static bool filter(const css_scope_env * env, const GMARK_CSS_Selector_List * list, const GMARK_CSS_Complex * cx, El x, css_scope_state * s) {
  struct GMARK_CSS_Selector_Match_Context * ctx = env->ctx;
  size_t live = 0;
  for (const css_scope_node * n = s->head; n && n->depth >= s->ceil; n = n->next) {
    live++;
  }
  if (!live) {
    return true;
  }
  const css_scope_node ** kept = gmark_allocator_malloc(&ctx->alloc, live * sizeof *kept);
  bool * gone = gmark_allocator_calloc(&ctx->alloc, live, sizeof *gone);
  bool ok = kept && gone;
  if (!ok) {
    css_match_fail(ctx, GMARK_CSS_E_OOM);
  }
  const css_scope_node * n = s->head;
  for (size_t i = 0; ok && i < live; i++, n = n->next) {
    kept[i] = n;
    ok = css_match_work(ctx);
    gone[i] = ok && matches_complex(env, list, cx, x, n->el, NULL);
    ok = ok && ctx->status == GMARK_CSS_OK;
  }
  if (ok) {
    s->head = without(ctx, kept, live, gone);
    ok = ctx->status == GMARK_CSS_OK;
  }
  gmark_allocator_free(&ctx->alloc, (void *)kept);
  gmark_allocator_free(&ctx->alloc, gone);
  return ok;
}

/* The limits of `sc` reached at `x`: what they take from the roots above it, and whether `x`, if it is a start (`*candidate`), stays a root. */
static bool apply_limits(const css_scope_env * env, const sheet_scope * sc, El x, El up, css_scope_state * s, bool * candidate) {
  struct GMARK_CSS_Selector_Match_Context * ctx = env->ctx;
  for (size_t i = 0; sc->end && i < sc->end->count; i++) {
    const GMARK_CSS_Complex * cx = &sc->end->complex[i];
    if (s->head && s->head->depth < s->ceil) {
      s->head = NULL;
    }
    if (cx->never || cx->raw.data || cx->has_pseudo_element) {
      continue;
    }
    if (!s->head && !*candidate) {
      return true;
    }
    size_t k = 0;
    switch (css_scope_classify(cx, NULL, &k)) {
    case CSS_SCOPE_SEL_INDEPENDENT:
      if (matches_complex(env, sc->end, cx, x, NULL, NULL)) {
        s->head = NULL;
        *candidate = false;
      }
      break;
    case CSS_SCOPE_SEL_BELOW:
      /* never the element's own root: it is not below itself */
      if (s->head && up) {
        if (cx->compound_count == 2) {
          if (matches_complex(env, sc->end, cx, x, up, NULL)) {
            s->head = NULL;
          }
        }
        else {
          asking a = {env, sc->end, cx, x};
          css_scope_state all = {s->head, NULL, s->ceil, s->depth};
          const css_scope_node * n = css_scope_nearest_accepting(env, &all, accepts_below, &a);
          if (n) {
            s->ceil = n->depth + 1;
          }
        }
      }
      break;
    case CSS_SCOPE_SEL_FIXED:
      if (!k) {
        if (*candidate && matches_complex(env, sc->end, cx, x, x, NULL)) {
          *candidate = false;
        }
      }
      else if (s->head && k <= s->depth) {
        const css_scope_node * n = search(s->head, s->depth - (uint32_t)k);
        if (n && n->depth >= s->ceil && matches_complex(env, sc->end, cx, x, n->el, NULL) && !take_out(ctx, s, n)) {
          return false;
        }
      }
      break;
    case CSS_SCOPE_SEL_GENERAL:
    default:
      if (!filter(env, sc->end, cx, x, s)) {
        return false;
      }
      if (*candidate && matches_complex(env, sc->end, cx, x, x, NULL)) {
        *candidate = false;
      }
      break;
    }
    if (ctx->status != GMARK_CSS_OK) {
      return false;
    }
  }
  return true;
}

/* In a scope inside another: the outer roots `x` is a start under, in `*q` and `*q_ceil` (NULL: none, and `x` is no root). `outer` are the outer scope's roots for `x`. */
static bool starts_under(const css_scope_env * env, const sheet_scope * sc, El x, El up, const css_scope_state * outer, const css_scope_node ** q, uint32_t * q_ceil) {
  struct GMARK_CSS_Selector_Match_Context * ctx = env->ctx;
  *q = NULL;
  *q_ceil = outer->ceil;
  const css_scope_node * first = css_scope_next(outer, NULL);
  for (size_t i = 0; first && !*q && i < sc->start->count; i++) {
    const GMARK_CSS_Complex * cx = &sc->start->complex[i];
    if (cx->never || cx->raw.data || cx->has_pseudo_element) {
      continue;
    }
    size_t k = 0;
    const css_scope_selector_kind kind = sc->start->count == 1 ? css_scope_classify(cx, sc->outer_nest, &k) : CSS_SCOPE_SEL_GENERAL;
    if (kind == CSS_SCOPE_SEL_INDEPENDENT) {
      if (matches_complex(env, sc->start, cx, x, first->el, sc->outer_nest)) {
        *q = first;
      }
    }
    else if (kind == CSS_SCOPE_SEL_BELOW && cx->compound_count == 2) {
      /* `.b` in a scope: below any of the outer roots above it */
      const css_scope_node * above = first->depth < outer->depth ? first : css_scope_next(outer, first);
      if (above && up && matches_complex(env, sc->start, cx, x, up, sc->outer_nest)) {
        *q = above;
      }
    }
    else if (kind == CSS_SCOPE_SEL_FIXED) {
      const css_scope_node * n = k <= outer->depth ? css_scope_at(outer, outer->depth - (uint32_t)k) : NULL;
      if (n && matches_complex(env, sc->start, cx, x, n->el, sc->outer_nest)) {
        *q = n;
        *q_ceil = n->depth;
      }
    }
    else {
      /* the start reads the outer root in no simpler way: it is asked under each */
      const css_scope_node * under = NULL;
      const css_scope_node ** found = NULL;
      size_t n = 0, cap = 0;
      bool ok = true;
      for (const css_scope_node * o = first; ok && o; o = css_scope_next(outer, o)) {
        ok = css_match_work(ctx);
        if (ok && matches_list(env, sc->start, x, o->el, sc->outer_nest)) {
          if (n == cap) {
            cap = cap ? cap * 2 : 8;
            const css_scope_node ** bigger = gmark_allocator_realloc(&ctx->alloc, (void *)found, cap * sizeof *found);
            if (!bigger) {
              ok = css_match_fail(ctx, GMARK_CSS_E_OOM);
              break;
            }
            found = bigger;
          }
          found[n++] = o;
        }
        ok = ok && ctx->status == GMARK_CSS_OK;
      }
      while (ok && n > 0) {
        n--;
        under = push(ctx, under, found[n]->el, found[n]->depth, found[n]->outer, found[n]->outer_ceil);
        ok = under != NULL;
      }
      gmark_allocator_free(&ctx->alloc, (void *)found);
      *q = ok ? under : NULL;
      break; /* matches_list() asked every selector of the list */
    }
    if (ctx->status != GMARK_CSS_OK) {
      return false;
    }
  }
  return ctx->status == GMARK_CSS_OK;
}

/* The roots of one level for `x`, from those of its parent (`below`, NULL at the top of the chain) and, in a scope inside another, the outer level's for `x`. */
static css_scope_state * step(const css_scope_env * env, const sheet_scope * sc, const sheet_scope * outer_sc, El x, El up, const css_scope_state * below,
    const css_scope_state * outer) {
  struct GMARK_CSS_Selector_Match_Context * ctx = env->ctx;
  css_scope_state * s = take(ctx, sizeof *s);
  if (!s || !css_match_work(ctx)) {
    return NULL;
  }
  s->head = below ? below->head : NULL;
  s->ceil = below ? below->ceil : 0;
  s->depth = below ? below->depth + 1 : 0;
  /* a start that reads the outer roots: a root lives only while one of them does */
  s->outer = sc->start && outer_sc ? outer : NULL;
  if (s->outer && !css_scope_next(s->outer, NULL)) {
    s->head = NULL;
  }
  else if (s->outer && s->outer->ceil > s->ceil) {
    s->ceil = s->outer->ceil; /* no root below the outer roots it was found under, which are no deeper than it */
  }
  bool candidate = false;
  const css_scope_node * q = NULL;
  uint32_t q_ceil = 0;
  if (!sc->start) {
    candidate = implicit_start(env, x);
  }
  else if (!outer_sc) {
    candidate = matches_list(env, sc->start, x, env->orig_scope, sc->outer_nest);
  }
  else {
    if (!starts_under(env, sc, x, up, outer, &q, &q_ceil)) {
      return NULL;
    }
    candidate = q != NULL;
  }
  if (ctx->status != GMARK_CSS_OK || !apply_limits(env, sc, x, up, s, &candidate)) {
    return NULL;
  }
  if (s->head && s->head->depth < s->ceil) {
    s->head = NULL;
  }
  if (candidate) {
    s->head = push(ctx, s->head, x, s->depth, q, q_ceil);
    if (!s->head) {
      return NULL;
    }
  }
  return ctx->status == GMARK_CSS_OK ? s : NULL;
}

static const sheet_scope * scope_around(const css_scope_env * env, const sheet_scope * sc) {
  return sc->parent ? sc->parent : (sc != env->scope0 ? env->scope0 : NULL); /* the outermost @scope of an imported sheet is inside the import's scope */
}

static const css_scope_state * kept_state(const css_scope_env * env, const sheet_scope * sc, El x) {
  css_memo_ent m;
  if (!css_memo_get(env->ctx, env->uid, MK_SCOPE, sc->serial, x, env->orig_scope, &m)) {
    return NULL;
  }
  return (const css_scope_state *)(uintptr_t)(((uint64_t)m.b << 32) | m.a);
}

bool css_scope_roots(const css_scope_env * env, const sheet_scope * sc, El element, const css_scope_state ** out) {
  struct GMARK_CSS_Selector_Match_Context * ctx = env->ctx;
  *out = NULL;
  const css_scope_state * kept = kept_state(env, sc, element);
  if (kept) {
    *out = kept;
    return true;
  }
  /* what is kept is bounded as the memo is: dropped whole, and made again as it is asked for */
  if (ctx->opt.disable_memo || ctx->used >= ctx->opt.max_memo_entries / 2 || ctx->scope_arena_bytes / 64 >= ctx->opt.max_memo_entries / 2) {
    if (!ctx->opt.disable_memo) {
      css_memo_clear(ctx);
    }
    else {
      css_scope_arena_free(ctx);
    }
  }
  /* the scopes around, outermost first */
  size_t levels = 0;
  for (const sheet_scope * s = sc; s; s = scope_around(env, s)) {
    levels++;
  }
  const sheet_scope ** level = gmark_allocator_malloc(&ctx->alloc, levels * sizeof *level);
  const css_scope_state ** at = gmark_allocator_calloc(&ctx->alloc, levels, sizeof *at);
  El * climbed = NULL;
  size_t n = 0, cap = 0;
  bool ok = level && at;
  if (!ok) {
    css_match_fail(ctx, GMARK_CSS_E_OOM);
  }
  else {
    const sheet_scope * s = sc;
    for (size_t i = levels; i-- > 0; s = scope_around(env, s)) {
      level[i] = s;
    }
  }
  /* climb to the first element whose roots are kept, or the top; a host reached from inside its shadow tree is not climbed past, and from outside it is: its answer is neither read nor kept here */
  bool crossed = false;
  size_t host_at = SIZE_MAX;
  El stop = NULL; /* the element above the highest climbed, whose roots are kept */
  for (El x = element; ok && x;) {
    if (!crossed && n && kept_state(env, sc, x)) {
      stop = x;
      break;
    }
    if (n == cap) {
      const size_t grown = cap ? cap * 2 : 32;
      El * bigger = gmark_allocator_realloc(&ctx->alloc, (void *)climbed, grown * sizeof *bigger);
      if (!bigger) {
        ok = css_match_fail(ctx, GMARK_CSS_E_OOM);
        break;
      }
      climbed = bigger;
      cap = grown;
    }
    climbed[n++] = x;
    ok = css_match_work(ctx);
    const bool was = crossed;
    x = ok ? parent_or_host(ctx, x, &crossed) : NULL;
    if (crossed && !was) {
      host_at = n;
    }
  }
  /* the levels of an element are kept together */
  for (size_t l = 0; ok && stop && l < levels; l++) {
    at[l] = kept_state(env, level[l], stop);
    ok = at[l] != NULL || css_match_fail(ctx, GMARK_CSS_E_INTERNAL);
  }
  /* then down, each element from the one above it */
  for (size_t i = n; ok && i-- > 0;) {
    El x = climbed[i];
    El up = i + 1 < n ? climbed[i + 1] : stop;
    const css_scope_state * outer = NULL;
    for (size_t l = 0; ok && l < levels; l++) {
      css_scope_state * s = step(env, level[l], l ? level[l - 1] : NULL, x, up, at[l], outer);
      ok = s != NULL;
      at[l] = s;
      outer = s;
    }
    /* never the entry that makes the memo too large: without it the roots are made again, and the answer is the same */
    if (ok && i != host_at && !ctx->opt.disable_memo && ctx->used + levels < ctx->opt.max_memo_entries / 2) {
      for (size_t l = 0; ok && l < levels; l++) {
        ok = css_memo_put(ctx, env->uid, MK_SCOPE, level[l]->serial, x, env->orig_scope, 1, (uint32_t)(uintptr_t)at[l], (uint32_t)((uint64_t)(uintptr_t)at[l] >> 32));
      }
    }
  }
  if (ok) {
    *out = at[levels - 1];
  }
  gmark_allocator_free(&ctx->alloc, (void *)climbed);
  gmark_allocator_free(&ctx->alloc, (void *)level);
  gmark_allocator_free(&ctx->alloc, (void *)at);
  return ok && *out;
}
