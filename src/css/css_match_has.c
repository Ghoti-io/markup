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
 * `:has()` (css_match.h). A relative selector `:has(C1 c1 C2 ... Cm)` anchored at E is true if some element Y in the relation of its leading combinator to E satisfies the chain.
 * The chain below a point depends on the point and the step, and **not on E**, so `g(i, X)` ("X matches Ci and the rest of the chain exists from X") is memoized per
 * (relative selector, step, element), and so is the existence over descendants (`H`) or later siblings (`L`). Evaluating every anchor of a snapshot visits each (step,
 * element) once: O(m x n). `:scope` inside `:has()` is the scope of the query or of the rule (Selectors 4: the relative selector's `:scope` is what `:scope` is outside it; the
 * browsers and web-platform-tests' has-argument-with-explicit-scope.html agree), not the anchor, so a chain that mentions it is memoized by the scope element and still shared
 * across anchors. No evaluation here recurses with the depth of the tree: the walk below a point is an iteration with a stack of its own.
 */

#include <string.h>

#include "css_match_internal.h"

typedef struct {
  El node;
  El cur;
  bool acc;
} frame;

static bool visit(struct GMARK_CSS_Selector_Match_Context * ctx) {
  ctx->ctr.has_visits++;
  return css_match_work(ctx);
}

static El first_child(struct GMARK_CSS_Selector_Match_Context * ctx, El e) {
  return ctx->iface.first_child(ctx->iface.user, e);
}

static El next_sibling(struct GMARK_CSS_Selector_Match_Context * ctx, El e) {
  return ctx->iface.next_sibling(ctx->iface.user, e);
}

static bool ex(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Selector_List * list, const GMARK_CSS_Complex * rc, size_t t, El x, const void * aux);

/// g(t, y): y matches the compound t and, if there is a compound after it, the chain exists from y.
static bool g(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Selector_List * list, const GMARK_CSS_Complex * rc, size_t t, El y, const void * aux) {
  const GMARK_CSS_Compound * cmp = &rc->compounds[t];
  css_memo_ent m;
  if (css_memo_get(ctx, list->uid, MK_G, (uint32_t)cmp->id, y, aux, &m)) {
    return m.val == 2;
  }
  if (!visit(ctx)) {
    return false;
  }
  bool ok = css_match_compound(ctx, cmp, y, cmp->simple_count);
  if (ok && t + 1 < rc->compound_count) {
    ok = ex(ctx, list, rc, t + 1, y, aux);
  }
  if (ctx->status != GMARK_CSS_OK) {
    return false;
  }
  css_memo_put(ctx, list->uid, MK_G, (uint32_t)cmp->id, y, aux, ok ? 2 : 1, 0, 0);
  return ok && ctx->status == GMARK_CSS_OK;
}

/// H(t, x): some proper descendant z of x has g(t, z). A post-order walk with a stack of its own; every node it finishes is kept.
static bool desc(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Selector_List * list, const GMARK_CSS_Complex * rc, size_t t, El x, const void * aux) {
  const uint32_t step = (uint32_t)rc->compounds[t].id;
  css_memo_ent m;
  if (css_memo_get(ctx, list->uid, MK_H, step, x, aux, &m)) {
    return m.val == 2;
  }
  size_t top = 0, cap = 16;
  frame * st = gmark_allocator_malloc(&ctx->alloc, cap * sizeof *st);
  if (!st) {
    return css_match_fail(ctx, GMARK_CSS_E_OOM);
  }
  st[0].node = x;
  st[0].cur = first_child(ctx, x);
  st[0].acc = false;
  bool result = false;
  bool ok = true;
  for (;;) {
    frame * f = &st[top];
    if (f->acc || !f->cur) {
      const bool val = f->acc;
      if (!css_memo_put(ctx, list->uid, MK_H, step, f->node, aux, val ? 2 : 1, 0, 0)) {
        ok = false;
        break;
      }
      if (top == 0) {
        result = val;
        break;
      }
      top--;
      st[top].acc = st[top].acc || val;
      continue;
    }
    El c = f->cur;
    f->cur = next_sibling(ctx, c);
    if (!visit(ctx)) {
      ok = false;
      break;
    }
    if (g(ctx, list, rc, t, c, aux)) {
      f->acc = true;
      continue;
    }
    if (ctx->status != GMARK_CSS_OK) {
      ok = false;
      break;
    }
    if (css_memo_get(ctx, list->uid, MK_H, step, c, aux, &m)) {
      f->acc = f->acc || m.val == 2;
      continue;
    }
    if (top + 1 == cap) {
      cap *= 2;
      frame * ns = gmark_allocator_realloc(&ctx->alloc, st, cap * sizeof *st);
      if (!ns) {
        css_match_fail(ctx, GMARK_CSS_E_OOM);
        ok = false;
        break;
      }
      st = ns;
    }
    top++;
    st[top].node = c;
    st[top].cur = first_child(ctx, c);
    st[top].acc = false;
  }
  gmark_allocator_free(&ctx->alloc, st);
  return ok && result && ctx->status == GMARK_CSS_OK;
}

/// L(t, x): some later sibling y of x has g(t, y).
static bool later(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Selector_List * list, const GMARK_CSS_Complex * rc, size_t t, El x, const void * aux) {
  const uint32_t step = (uint32_t)rc->compounds[t].id;
  css_memo_ent m;
  if (css_memo_get(ctx, list->uid, MK_L, step, x, aux, &m)) {
    return m.val == 2;
  }
  bool res = false;
  El stop = NULL;
  for (El y = next_sibling(ctx, x); y; y = next_sibling(ctx, y)) {
    if (!visit(ctx)) {
      return false;
    }
    if (g(ctx, list, rc, t, y, aux)) {
      res = true;
      stop = y;
      break;
    }
    if (ctx->status != GMARK_CSS_OK) {
      return false;
    }
    if (css_memo_get(ctx, list->uid, MK_L, step, y, aux, &m)) {
      res = m.val == 2;
      stop = y;
      break;
    }
  }
  for (El y = x; y && y != stop; y = next_sibling(ctx, y)) {
    if (!css_memo_put(ctx, list->uid, MK_L, step, y, aux, res ? 2 : 1, 0, 0)) {
      return false;
    }
  }
  return res;
}

/// ex(t, x): some y related to x by the combinator before the compound t has g(t, y).
static bool ex(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Selector_List * list, const GMARK_CSS_Complex * rc, size_t t, El x, const void * aux) {
  switch (rc->compounds[t].combinator) {
  case GMARK_CSS_COMBINATOR_CHILD:
    for (El y = first_child(ctx, x); y; y = next_sibling(ctx, y)) {
      if (g(ctx, list, rc, t, y, aux)) {
        return true;
      }
      if (ctx->status != GMARK_CSS_OK) {
        return false;
      }
    }
    return false;
  case GMARK_CSS_COMBINATOR_NEXT_SIBLING: {
    El y = next_sibling(ctx, x);
    return y && g(ctx, list, rc, t, y, aux);
  }
  case GMARK_CSS_COMBINATOR_DESCENDANT: return desc(ctx, list, rc, t, x, aux);
  case GMARK_CSS_COMBINATOR_SUBSEQUENT_SIBLING: return later(ctx, list, rc, t, x, aux);
  default: return false;
  }
}

/// Whether the anchor is the shadow host of the tree being styled, matched as `:host:has()` matches it (not within the argument of `:host()`): the host is then featureless, and
/// what it has is its shadow tree.
static bool host_anchor(struct GMARK_CSS_Selector_Match_Context * ctx, El anchor) {
  return ctx->tree_scope && !ctx->host_arg && CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_SHADOW_SCOPE) && CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_FLAT_CHILD)
      && ctx->iface.shadow_scope(ctx->iface.user, anchor) == ctx->tree_scope;
}

/// ex(0, host) over the shadow tree: the host's children there are its flat children, and it has no siblings there.
static bool ex_host(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Selector_List * list, const GMARK_CSS_Complex * rc, El host, const void * aux) {
  const bool child = rc->compounds[0].combinator == GMARK_CSS_COMBINATOR_CHILD;
  if (!child && rc->compounds[0].combinator != GMARK_CSS_COMBINATOR_DESCENDANT) {
    return false;
  }
  for (El y = ctx->iface.flat_child(ctx->iface.user, host, NULL); y; y = ctx->iface.flat_child(ctx->iface.user, host, y)) {
    if (g(ctx, list, rc, 0, y, aux) || (!child && ctx->status == GMARK_CSS_OK && desc(ctx, list, rc, 0, y, aux))) {
      return true;
    }
    if (ctx->status != GMARK_CSS_OK) {
      return false;
    }
  }
  return false;
}

bool css_match_has(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Simple * s, El anchor) {
  const GMARK_CSS_Selector_List * list = s->list;
  const bool outer = ctx->in_has;
  bool found = false;
  const bool host = host_anchor(ctx, anchor);
  ctx->in_has = true;
  const bool off = ctx->visited_off;
  ctx->visited_off = true;
  for (size_t i = 0; list && i < list->count && !found && ctx->status == GMARK_CSS_OK; i++) {
    const GMARK_CSS_Complex * rc = &list->complex[i];
    if (rc->never || rc->raw.data || !rc->relative) {
      continue;
    }
    // a chain that mentions `:scope` or `&` is shared across anchors only for one scope element: the memo is keyed by it
    const void * aux = rc->anchor_dependent ? (ctx->scope ? (const void *)ctx->scope : (const void *)&ctx->scope) : NULL;
    found = host ? ex_host(ctx, list, rc, anchor, aux) : ex(ctx, list, rc, 0, anchor, aux);
  }
  ctx->visited_off = off;
  ctx->in_has = outer;
  return found;
}
