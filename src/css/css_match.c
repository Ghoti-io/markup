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
 * The matcher (css_match.h): a compound selector against an element, a complex selector right to left with every step memoized, the pseudo-classes, and the context and its
 * options. `:nth-*` is css_match_nth.c, `:has()` css_match_has.c, `:lang()` css_match_lang.c, the memo css_match_memo.c and the ancestor filter css_match_bloom.c.
 */

#include <string.h>

#include "css_link_to.h"
#include "css_match_internal.h"
#include "css_scope_roots.h"

#define DEFAULT_MAX_MEMO ((size_t)1 << 21)
#define DEFAULT_MAX_WORK ((size_t)1 << 26)
#define XHTML_NS "http://www.w3.org/1999/xhtml"

/* ---- the context -------------------------------------------------------------------------------------------- */

GMARK_CSS_Selector_Match_Options gmark_css_selector_match_options_default(void) {
  GMARK_CSS_Selector_Match_Options o;
  memset(&o, 0, sizeof o);
  o.max_memo_entries = DEFAULT_MAX_MEMO;
  o.max_work = DEFAULT_MAX_WORK;
  return o;
}

GMARK_CSS_Status gmark_css_selector_match_context_new(const GMARK_CSS_Element_Interface * iface, const GMARK_CSS_Selector_Match_Options * options,
    GMARK_CSS_Selector_Match_Context ** out) {
  if (!iface || !out || iface->size < offsetof(GMARK_CSS_Element_Interface, user) + sizeof iface->user) {
    return GMARK_CSS_E_INVALID;
  }
  GMARK_CSS_Selector_Match_Options o = options ? *options : gmark_css_selector_match_options_default();
  if (!o.max_memo_entries) {
    o.max_memo_entries = DEFAULT_MAX_MEMO;
  }
  if (!o.max_work) {
    o.max_work = DEFAULT_MAX_WORK;
  }
  const GMARK_Allocator * ap = o.allocator ? o.allocator : gmark_allocator_default();
  GMARK_Allocator a = *ap;
  struct GMARK_CSS_Selector_Match_Context * ctx = gmark_allocator_calloc(&a, 1, sizeof *ctx);
  if (!ctx) {
    return GMARK_CSS_E_OOM;
  }
  ctx->alloc = a;
  o.allocator = NULL;
  ctx->opt = o;
  const size_t n = iface->size < sizeof ctx->iface ? iface->size : sizeof ctx->iface;
  memcpy(&ctx->iface, iface, n);
  ctx->iface.size = n;
  for (int cb = 0; cb < (int)GMARK_CSS_ELEMENT_CB_COUNT; cb++) {
    if (gmark_css_element_has(&ctx->iface, (GMARK_CSS_Element_Callback)cb)) {
      ctx->avail |= 1ull << cb;
    }
  }
  ctx->scope = o.scope;
  ctx->tree_scope = o.tree_scope;
  *out = ctx;
  return GMARK_CSS_OK;
}

void gmark_css_selector_match_context_free(GMARK_CSS_Selector_Match_Context * ctx) {
  if (!ctx) {
    return;
  }
  GMARK_Allocator a = ctx->alloc;
  css_scope_arena_free(ctx);
  css_link_cache_free(ctx);
  gmark_allocator_free(&a, ctx->tab);
  gmark_allocator_free(&a, ctx->bloom);
  gmark_allocator_free(&a, ctx->path);
  gmark_allocator_free(&a, ctx->pathv);
  gmark_allocator_free(&a, ctx->fragments);
  gmark_allocator_free(&a, ctx);
}

void gmark_css_selector_match_reset(GMARK_CSS_Selector_Match_Context * ctx) {
  if (!ctx) {
    return;
  }
  css_memo_clear(ctx);
  css_bloom_clear(ctx);
  css_link_cache_free(ctx);
}

void gmark_css_selector_match_set_scope(GMARK_CSS_Selector_Match_Context * ctx, GMARK_CSS_Element_Handle scope, const void * tree_scope) {
  if (!ctx) {
    return;
  }
  ctx->scope = scope;
  ctx->tree_scope = tree_scope;
  css_memo_clear(ctx);
}

GMARK_CSS_Status gmark_css_selector_match_set_fragments(GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Fragment_Place * places, size_t count) {
  if (!ctx || (!places && count)) {
    return GMARK_CSS_E_INVALID;
  }
  bool same = count == ctx->fragment_kept;
  for (size_t i = 0; i < count; i++) {
    if (!places[i].element || !places[i].index) {
      return GMARK_CSS_E_INVALID;
    }
    same = same && places[i].element == ctx->fragments[i].element && places[i].index == ctx->fragments[i].index;
  }
  if (same || !count) {
    ctx->fragment_count = count;   /* with none, no answer is asked for, and the last ones named are likely to be named again */
    return GMARK_CSS_OK;
  }
  if (count > ctx->fragment_cap) {
    if (count > SIZE_MAX / sizeof *places) {
      return GMARK_CSS_E_OOM;
    }
    GMARK_CSS_Fragment_Place * bigger = gmark_allocator_realloc(&ctx->alloc, ctx->fragments, count * sizeof *places);
    if (!bigger) {
      return GMARK_CSS_E_OOM;
    }
    ctx->fragments = bigger;
    ctx->fragment_cap = count;
  }
  memmove(ctx->fragments, places, count * sizeof *places);
  ctx->fragment_count = ctx->fragment_kept = count;
  ctx->fragment_run++;
  return GMARK_CSS_OK;
}

GMARK_CSS_Selector_Match_Counters gmark_css_selector_match_counters(const GMARK_CSS_Selector_Match_Context * ctx) {
  GMARK_CSS_Selector_Match_Counters c;
  memset(&c, 0, sizeof c);
  if (ctx) {
    c = ctx->ctr;
    c.memo_entries = ctx->used;
  }
  return c;
}

void gmark_css_selector_match_counters_reset(GMARK_CSS_Selector_Match_Context * ctx) {
  if (ctx) {
    const size_t entries = ctx->used;
    memset(&ctx->ctr, 0, sizeof ctx->ctr);
    ctx->ctr.memo_entries = entries;
  }
}

/* ---- failing, counting -------------------------------------------------------------------------------------- */

bool css_match_fail(struct GMARK_CSS_Selector_Match_Context * ctx, GMARK_CSS_Status st) {
  if (ctx->status == GMARK_CSS_OK) {
    ctx->status = st;
  }
  return false;
}

bool css_match_missing(struct GMARK_CSS_Selector_Match_Context * ctx, GMARK_CSS_Element_Callback cb) {
  if (ctx->status == GMARK_CSS_OK) {
    ctx->status = GMARK_CSS_E_UNSUPPORTED;
    ctx->missing = gmark_css_element_callback_name(cb);
  }
  return false;
}

bool css_match_work(struct GMARK_CSS_Selector_Match_Context * ctx) {
  if (++ctx->ctr.work > ctx->opt.max_work) {
    return css_match_fail(ctx, GMARK_CSS_E_LIMIT_MATCH_WORK);
  }
  return ctx->status == GMARK_CSS_OK;
}

#define HAVE(ctx, cb) (((ctx)->avail >> (cb)) & 1u)

/* ---- reading the element -------------------------------------------------------------------------------------- */

static El e_parent(struct GMARK_CSS_Selector_Match_Context * ctx, El e) {
  return ctx->iface.parent(ctx->iface.user, e);
}

static bool e_ns(struct GMARK_CSS_Selector_Match_Context * ctx, El e, GMARK_CSS_String * ns) {
  ns->data = NULL;
  ns->length = 0;
  if (!HAVE(ctx, GMARK_CSS_ELEMENT_CB_NAMESPACE_URI)) {
    return false;
  }
  if (!ctx->iface.namespace_uri(ctx->iface.user, e, ns) || !ns->data || ns->length == 0) {
    ns->data = NULL;
    ns->length = 0;
    return false;
  }
  return true;
}

bool css_match_is_html(struct GMARK_CSS_Selector_Match_Context * ctx, El element) {
  if (!ctx->opt.html_document) {
    return false;
  }
  if (!HAVE(ctx, GMARK_CSS_ELEMENT_CB_NAMESPACE_URI)) {
    return true;
  }
  GMARK_CSS_String ns;
  if (!e_ns(ctx, element, &ns)) {
    return true; // "An element whose namespace the interface does not give is taken as HTML" (GMARK_CSS_Selector_Match_Options::html_document)
  }
  return ns.length == sizeof XHTML_NS - 1 && memcmp(ns.data, XHTML_NS, ns.length) == 0;
}

bool css_match_is_shadow_slot(struct GMARK_CSS_Selector_Match_Context * ctx, El element) {
  if (!HAVE(ctx, GMARK_CSS_ELEMENT_CB_LOCAL_NAME) || !HAVE(ctx, GMARK_CSS_ELEMENT_CB_CONTAINING_HOST) || !ctx->iface.containing_host(ctx->iface.user, element)) {
    return false;
  }
  GMARK_CSS_String ln = {NULL, 0}, ns;
  if (!ctx->iface.local_name(ctx->iface.user, element, &ln) || ln.length != 4 || memcmp(ln.data, "slot", 4) != 0) {
    return false;
  }
  return !e_ns(ctx, element, &ns) || (ns.length == sizeof XHTML_NS - 1 && memcmp(ns.data, XHTML_NS, ns.length) == 0);
}

static bool s_eq(const char * a, size_t an, const char * b, size_t bn, bool ci) {
  if (an != bn) {
    return false;
  }
  if (!ci) {
    return an == 0 || memcmp(a, b, an) == 0;
  }
  return css_sel_ieq(a, an, b, bn);
}

static bool is_root(struct GMARK_CSS_Selector_Match_Context * ctx, El e) {
  if (ctx->opt.root_given) {
    return e == ctx->opt.root;
  }
  if (e_parent(ctx, e)) {
    return false;
  }
  return !(HAVE(ctx, GMARK_CSS_ELEMENT_CB_CONTAINING_HOST) && ctx->iface.containing_host(ctx->iface.user, e));
}

static bool is_scope(struct GMARK_CSS_Selector_Match_Context * ctx, El e) {
  return ctx->scope ? e == ctx->scope : is_root(ctx, e);
}

El css_flat_parent(struct GMARK_CSS_Selector_Match_Context * ctx, El e) {
  if (HAVE(ctx, GMARK_CSS_ELEMENT_CB_ASSIGNED_SLOT)) {
    El slot = ctx->iface.assigned_slot(ctx->iface.user, e);
    if (slot) {
      return slot;
    }
  }
  El p = e_parent(ctx, e);
  if (p) {
    return p;
  }
  return HAVE(ctx, GMARK_CSS_ELEMENT_CB_CONTAINING_HOST) ? ctx->iface.containing_host(ctx->iface.user, e) : NULL;
}

/* ---- simple selectors ------------------------------------------------------------------------------------------ */

static bool ns_ok(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Simple * s, El e) {
  const GMARK_CSS_String * want = NULL;
  bool none = false;
  switch (s->ns_kind) {
  case GMARK_CSS_NS_ANY: return true;
  case GMARK_CSS_NS_NONE: none = true; break;
  case GMARK_CSS_NS_NAMED: want = &s->ns_uri; break;
  case GMARK_CSS_NS_UNSPECIFIED:
    if (!s->ns_from_default) {
      return true;
    }
    want = &s->ns_uri;
    break;
  }
  if (!HAVE(ctx, GMARK_CSS_ELEMENT_CB_NAMESPACE_URI)) {
    return css_match_missing(ctx, GMARK_CSS_ELEMENT_CB_NAMESPACE_URI);
  }
  GMARK_CSS_String ns;
  const bool has = e_ns(ctx, e, &ns);
  if (none) {
    return !has;
  }
  return has && ns.length == want->length && memcmp(ns.data, want->data, ns.length) == 0;
}

static bool match_type(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Simple * s, El e) {
  if (!ns_ok(ctx, s, e)) {
    return false;
  }
  if (s->kind == GMARK_CSS_SIMPLE_UNIVERSAL) {
    return true;
  }
  GMARK_CSS_String ln;
  if (!ctx->iface.local_name(ctx->iface.user, e, &ln) || !ln.data) {
    return false;
  }
  return s_eq(s->name.data, s->name.length, ln.data, ln.length, css_match_is_html(ctx, e));
}

static bool match_id(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Simple * s, El e) {
  GMARK_CSS_String id;
  if (!ctx->iface.id(ctx->iface.user, e, &id) || !id.data) {
    return false;
  }
  return s_eq(s->name.data, s->name.length, id.data, id.length, ctx->opt.quirks);
}

static bool match_class(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Simple * s, El e) {
  const size_t n = ctx->iface.class_count(ctx->iface.user, e);
  for (size_t i = 0; i < n; i++) {
    GMARK_CSS_String c;
    if (ctx->iface.class_at(ctx->iface.user, e, i, &c) && c.data && s_eq(s->name.data, s->name.length, c.data, c.length, ctx->opt.quirks)) {
      return true;
    }
    if (!css_match_work(ctx)) {
      return false;
    }
  }
  return false;
}

static bool ws(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r';
}

static bool in_ci_list(const char * name, size_t n) {
  for (size_t i = 0; i < sizeof html_ci_attributes / sizeof html_ci_attributes[0]; i++) {
    if (strlen(html_ci_attributes[i]) == n && memcmp(html_ci_attributes[i], name, n) == 0) {
      return true;
    }
  }
  return false;
}

/// Matching with `name`, already folded to lower case when the element is an HTML element and the selector has no namespace.
static bool match_attribute_named(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Simple * s, El e, GMARK_CSS_String name, bool html) {
  const bool unnamespaced = s->ns_kind != GMARK_CSS_NS_NAMED; // `*|name` is compared as the name of an attribute without a namespace is
  GMARK_CSS_String nsstr;
  const GMARK_CSS_String * ns = NULL;
  if (s->ns_kind == GMARK_CSS_NS_ANY) {
    ns = gmark_css_namespace_any();
  }
  else if (s->ns_kind == GMARK_CSS_NS_NAMED) {
    nsstr = s->ns_uri;
    ns = &nsstr;
  }
  GMARK_CSS_String v;
  if (!ctx->iface.attribute(ctx->iface.user, e, ns, &name, &v) || !v.data) {
    return false;
  }
  if (s->op == GMARK_CSS_ATTR_EXISTS) {
    return true;
  }
  bool ci;
  switch (s->attr_case) {
  case GMARK_CSS_ATTR_CASE_INSENSITIVE: ci = true; break;
  case GMARK_CSS_ATTR_CASE_SENSITIVE: ci = false; break;
  default: ci = html && unnamespaced && in_ci_list(name.data, name.length); break;
  }
  const char * w = s->value.data;
  const size_t wn = s->value.length;
  switch (s->op) {
  case GMARK_CSS_ATTR_EQUALS: return s_eq(v.data, v.length, w, wn, ci);
  case GMARK_CSS_ATTR_INCLUDES: {
    if (wn == 0) {
      return false;
    }
    for (size_t i = 0; i < wn; i++) {
      if (ws(w[i])) {
        return false;
      }
    }
    size_t i = 0;
    while (i < v.length) {
      while (i < v.length && ws(v.data[i])) {
        i++;
      }
      size_t j = i;
      while (j < v.length && !ws(v.data[j])) {
        j++;
      }
      if (j > i && s_eq(v.data + i, j - i, w, wn, ci)) {
        return true;
      }
      i = j;
    }
    return false;
  }
  case GMARK_CSS_ATTR_DASH:
    if (s_eq(v.data, v.length, w, wn, ci)) {
      return true;
    }
    return v.length > wn && v.data[wn] == '-' && s_eq(v.data, wn, w, wn, ci);
  case GMARK_CSS_ATTR_PREFIX: return wn > 0 && v.length >= wn && s_eq(v.data, wn, w, wn, ci);
  case GMARK_CSS_ATTR_SUFFIX: return wn > 0 && v.length >= wn && s_eq(v.data + v.length - wn, wn, w, wn, ci);
  case GMARK_CSS_ATTR_SUBSTRING:
    if (wn == 0 || v.length < wn) {
      return false;
    }
    for (size_t i = 0; i + wn <= v.length; i++) {
      if (s_eq(v.data + i, wn, w, wn, ci)) {
        return true;
      }
      if ((i & 1023u) == 1023u && !css_match_work(ctx)) {
        return false;
      }
    }
    return false;
  default: return false;
  }
}

static bool match_attribute(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Simple * s, El e) {
  const bool html = css_match_is_html(ctx, e);
  GMARK_CSS_String name = s->name;
  if (!html || s->ns_kind == GMARK_CSS_NS_NAMED) {
    return match_attribute_named(ctx, s, e, name, html);
  }
  char small[128];
  char * heap = NULL, * lower = small;
  if (name.length >= sizeof small) { // a name of any length is folded: the buffer is as long as the name
    heap = gmark_allocator_malloc(&ctx->alloc, name.length + 1);
    if (!heap) {
      return css_match_fail(ctx, GMARK_CSS_E_OOM);
    }
    lower = heap;
  }
  for (size_t i = 0; i < name.length; i++) {
    lower[i] = (char)css_sel_lower((unsigned char)name.data[i]);
  }
  lower[name.length] = '\0';
  name.data = lower;
  const bool r = match_attribute_named(ctx, s, e, name, html);
  gmark_allocator_free(&ctx->alloc, heap);
  return r;
}

static bool match_nesting(struct GMARK_CSS_Selector_Match_Context * ctx, El e) {
  const css_nest * n = ctx->nest;
  if (!n || !n->list) {
    return is_scope(ctx, e);
  }
  ctx->nest = n->parent;
  const bool r = css_match_any(ctx, n->list, e);
  ctx->nest = n;
  return r;
}

/* ---- pseudo-classes ----------------------------------------------------------------------------------------- */

/// The state bits a match of `e` sees: a visited link is an unvisited one unless every `:visited` matches (GMARK_CSS_VISITED_AS_STATE) or it is the link whose colours are being cascaded.
static uint64_t seen_state(const struct GMARK_CSS_Selector_Match_Context * ctx, El e, uint64_t st) {
  if (ctx->opt.visited != GMARK_CSS_VISITED_AS_STATE && !(e && e == ctx->visited_link && !ctx->visited_off)) {
    if (st & GMARK_CSS_STATE_VISITED) {
      st |= GMARK_CSS_STATE_LINK;
    }
    st &= ~(uint64_t)GMARK_CSS_STATE_VISITED;
  }
  return st;
}

static uint64_t state_of(struct GMARK_CSS_Selector_Match_Context * ctx, El e) {
  return seen_state(ctx, e, ctx->iface.state(ctx->iface.user, e));
}

El css_match_visited_link(struct GMARK_CSS_Selector_Match_Context * ctx, El element) {
  if (ctx->opt.visited != GMARK_CSS_VISITED_RESTRICTED || !CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_STATE)) {
    return NULL;
  }
  for (El e = element; e; e = css_flat_parent(ctx, e)) {
    const uint64_t st = ctx->iface.state(ctx->iface.user, e);
    if (st & (GMARK_CSS_STATE_LINK | GMARK_CSS_STATE_VISITED)) {
      return (st & GMARK_CSS_STATE_VISITED) ? e : NULL;
    }
  }
  return NULL;
}

void css_match_see_visited(struct GMARK_CSS_Selector_Match_Context * ctx, El link) {
  ctx->visited_link = link;
  css_memo_clear(ctx);
}

/**
 * `:has-slotted()` (csswg-drafts pull request 10586): a slot of a shadow tree one of whose flattened slotted elements matches the compound selectors of the argument. The slot's own
 * fallback is not slotted to it, as for `:has-slotted`; a slot among the slotted counts by what is flattened into it, its fallback included. Walked without a stack: the way back from
 * a nested slot is the slot it is assigned to, or else its parent.
 */
static bool some_slotted_matches(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Selector_List * list, El slot) {
  if (!HAVE(ctx, GMARK_CSS_ELEMENT_CB_FLAT_CHILD)) {
    return css_match_missing(ctx, GMARK_CSS_ELEMENT_CB_FLAT_CHILD);
  }
  if (!HAVE(ctx, GMARK_CSS_ELEMENT_CB_ASSIGNED_SLOT)) {
    return css_match_missing(ctx, GMARK_CSS_ELEMENT_CB_ASSIGNED_SLOT);
  }
  if (!css_match_is_shadow_slot(ctx, slot)) {
    return false;
  }
  El at = slot, previous = NULL;
  for (;;) {
    El child = ctx->iface.flat_child(ctx->iface.user, at, previous);
    if (!css_match_work(ctx)) {
      return false;
    }
    if (!child) {
      if (at == slot) {
        return false;
      }
      previous = at;
      El up = ctx->iface.assigned_slot(ctx->iface.user, at);
      at = up ? up : e_parent(ctx, at);
      if (!at) {
        return false;
      }
      continue;
    }
    previous = child;
    if (at == slot && ctx->iface.assigned_slot(ctx->iface.user, child) != slot) {
      continue;
    }
    if (css_match_is_shadow_slot(ctx, child)) {
      at = child;
      previous = NULL;
      continue;
    }
    if (css_match_any(ctx, list, child)) {
      return true;
    }
    if (ctx->status != GMARK_CSS_OK) {
      return false;
    }
  }
}

/// The level of an HTML heading element (1 to 6), or 0.
static int heading_level(struct GMARK_CSS_Selector_Match_Context * ctx, El e) {
  GMARK_CSS_String ln;
  if (!ctx->iface.local_name(ctx->iface.user, e, &ln) || !ln.data || ln.length != 2 || css_sel_lower((unsigned char)ln.data[0]) != 'h' ||
      ln.data[1] < '1' || ln.data[1] > '6') {
    return 0;
  }
  GMARK_CSS_String ns;
  if (HAVE(ctx, GMARK_CSS_ELEMENT_CB_NAMESPACE_URI)) {
    if (!e_ns(ctx, e, &ns) || ns.length != sizeof XHTML_NS - 1 || memcmp(ns.data, XHTML_NS, ns.length) != 0) {
      return 0;
    }
  }
  return ln.data[1] - '0';
}

/**
 * A pseudo-class after an element-backed pseudo-element whose element the tree does not hold (`::details-content`, the content slot of a `details`), `e` being the originating element. CSS
 * Pseudo-Elements 4: such a pseudo-element "can define itself as representing a real element ... all pseudo-classes and pseudo-elements not otherwise disallowed ... match as they would on that
 * real element"; the structural ones, `:has()`, `:scope` and the `:host` ones "never match" (the parser refuses them, as the pinned CSS-supports-details-content-pseudo-parsing.html does). So the
 * states are the slot's, asked of the caller; `:lang()` and `:dir()` are the host's, which the slot, a child of the shadow root, takes (HTML, "The lang and xml:lang attributes", "The dir
 * attribute"); `:heading` and `:state()` never match a `slot`. `:is()`, `:where()` and `:not()` match their arguments as the same element.
 */
static bool eval_backed_pseudo_class(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Simple * s, El e, bool * handled) {
  *handled = true;
  switch (s->pseudo) {
  case GMARK_CSS_SEL_PC_IS_FN:
  case GMARK_CSS_SEL_PC_WHERE_FN:
  case GMARK_CSS_SEL_PC_NOT_FN:
  case GMARK_CSS_SEL_PC_DIR_FN:
  case GMARK_CSS_SEL_PC_LANG_FN:
    *handled = false;
    return false;
  default: break;
  }
  const sel_row * r = css_sel_row_of(s);
  if (!r->state) {
    return false; /* :heading, :heading(), :state(), and (refused by the parser) the structural and shadow pseudo-classes */
  }
  if (!HAVE(ctx, GMARK_CSS_ELEMENT_CB_BACKING_STATE)) {
    return css_match_missing(ctx, GMARK_CSS_ELEMENT_CB_BACKING_STATE);
  }
  const uint64_t st = seen_state(ctx, e, ctx->iface.backing_state(ctx->iface.user, e, (GMARK_CSS_Backed_Pseudo)ctx->backed));
  return (st & r->state) != 0;
}

/**
 * A pseudo-class after a pseudo-element that is no element (`::file-selector-button:hover`, `::before::marker:focus`, `::scroll-button(up):disabled`), `e` being the originating element.
 * Selectors 4: the pseudo-element "is represented only when it is in the corresponding state", so the state is the pseudo-element's, asked of the caller (`pseudo_state`), and not the
 * originating element's. Only state pseudo-classes and the logical combinations, which match their arguments as the same pseudo-element, are valid there.
 */
static bool eval_pseudo_element_class(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Simple * s, El e, bool * handled) {
  *handled = true;
  switch (s->pseudo) {
  case GMARK_CSS_SEL_PC_IS_FN:
  case GMARK_CSS_SEL_PC_WHERE_FN:
  case GMARK_CSS_SEL_PC_NOT_FN:
    *handled = false;
    return false;
  default: break;
  }
  const sel_row * r = css_sel_row_of(s);
  if (!r->state) {
    return false; /* refused by the parser */
  }
  uint64_t told = ctx->pseudo_forced;
  if (HAVE(ctx, GMARK_CSS_ELEMENT_CB_PSEUDO_STATE)) {
    told |= ctx->iface.pseudo_state(ctx->iface.user, e, ctx->request_list, ctx->pseudo_links);
  }
  else if (!told) {
    return css_match_missing(ctx, GMARK_CSS_ELEMENT_CB_PSEUDO_STATE);
  }
  const uint64_t st = seen_state(ctx, e, told);
  return (st & r->state) != 0;
}

/// Whether the element or an element above it in the flat tree matches the list (`:host-context()`). The answer is kept for every element asked on the way, so hosts in the shadow trees of hosts
/// cost their number and not its square.
static bool some_flat_ancestor_matches(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Selector_List * list, El e) {
  bool found = false;
  El x = e;
  for (; x; x = css_flat_parent(ctx, x)) {
    css_memo_ent m;
    if (css_memo_get(ctx, list->uid, MK_CONTEXT, 0, x, ctx->scope, &m)) {
      found = m.val == 2;
      break;
    }
    found = css_match_any(ctx, list, x);
    if (found || ctx->status != GMARK_CSS_OK || !css_match_work(ctx)) {
      break;
    }
  }
  const El stop = x;
  for (El y = e; y && ctx->status == GMARK_CSS_OK && ctx->used < ctx->opt.max_memo_entries / 2; y = css_flat_parent(ctx, y)) {
    if (!css_memo_put(ctx, list->uid, MK_CONTEXT, 0, y, ctx->scope, found ? 2 : 1, 0, 0) || y == stop) {
      break;
    }
  }
  return found;
}

static bool eval_pseudo_class(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Simple * s, El e) {
  const sel_row * r = css_sel_row_of(s);
  if (r->status == SELS_PARSE_ONLY && (s->pseudo == GMARK_CSS_SEL_PC_CURRENT_FN || s->pseudo == GMARK_CSS_SEL_PC_ACTIVE_VIEW_TRANSITION_TYPE_FN)) {
    if (ctx->status == GMARK_CSS_OK) {
      ctx->status = GMARK_CSS_E_UNSUPPORTED;
      ctx->unsupported = r->name;
    }
    return false;
  }
  if (s->pseudo == GMARK_CSS_SEL_PC_LINK_TO_FN) {
    /* neither a slot nor a pseudo-element of no element is a link */
    return !ctx->backed && !ctx->pseudo_links && (state_of(ctx, e) & (GMARK_CSS_STATE_LINK | GMARK_CSS_STATE_VISITED)) && css_match_link_to(ctx, s, e);
  }
  if (ctx->backed || ctx->pseudo_links) {
    bool handled = false;
    const bool m = ctx->backed ? eval_backed_pseudo_class(ctx, s, e, &handled) : eval_pseudo_element_class(ctx, s, e, &handled);
    if (handled) {
      return m;
    }
  }
  switch (s->pseudo) {
  case GMARK_CSS_SEL_PC_IS_FN:
  case GMARK_CSS_SEL_PC_WHERE_FN: return css_match_any(ctx, s->list, e);
  case GMARK_CSS_SEL_PC_NOT_FN: {
    /* On the featureless host a compound that has a simple selector the host may not match matches nothing, and the negation of it matches nothing either (`:not(:host.c)` and
       `:not(.c:host)` are not true of the host: css-selectors/featureless-006.html, both browsers), where `:not(:host(.c))` and `:not(:not(:host))` are the answers of their parts. */
    const bool saved = ctx->featureless_hit;
    const bool saved_memo = ctx->opt.disable_memo;
    ctx->featureless_hit = false;
    ctx->opt.disable_memo = saved_memo || ctx->tree_scope != NULL; // a memoized answer would not carry the flag, and the flag decides: inside a shadow tree the argument is matched afresh
    const bool m = css_match_any(ctx, s->list, e);
    ctx->opt.disable_memo = saved_memo;
    const bool hit = ctx->featureless_hit;
    ctx->featureless_hit = saved;   // the flag is this :not()'s own: a poisoned compound under it makes it false, and what it answers is all the :not() above it sees
    return ctx->status == GMARK_CSS_OK && !m && !hit;
  }
  case GMARK_CSS_SEL_PC_HAS_FN: return css_match_has(ctx, s, e);
  case GMARK_CSS_SEL_PC_ROOT: return is_root(ctx, e);
  case GMARK_CSS_SEL_PC_SCOPE: return is_scope(ctx, e);
  case GMARK_CSS_SEL_PC_EMPTY: return (ctx->iface.child_content(ctx->iface.user, e) & (GMARK_CSS_CHILD_TEXT | GMARK_CSS_CHILD_ELEMENT)) == 0;
  case GMARK_CSS_SEL_PC_FIRST_CHILD: return ctx->iface.previous_sibling(ctx->iface.user, e) == NULL;
  case GMARK_CSS_SEL_PC_LAST_CHILD: return ctx->iface.next_sibling(ctx->iface.user, e) == NULL;
  case GMARK_CSS_SEL_PC_ONLY_CHILD:
    return ctx->iface.previous_sibling(ctx->iface.user, e) == NULL && ctx->iface.next_sibling(ctx->iface.user, e) == NULL;
  case GMARK_CSS_SEL_PC_NTH_CHILD_FN:
  case GMARK_CSS_SEL_PC_NTH_LAST_CHILD_FN:
  case GMARK_CSS_SEL_PC_NTH_OF_TYPE_FN:
  case GMARK_CSS_SEL_PC_NTH_LAST_OF_TYPE_FN: return css_match_nth(ctx, s, e);
  case GMARK_CSS_SEL_PC_FIRST_OF_TYPE:
  case GMARK_CSS_SEL_PC_LAST_OF_TYPE:
  case GMARK_CSS_SEL_PC_ONLY_OF_TYPE: return css_match_of_type(ctx, s->pseudo, e);
  case GMARK_CSS_SEL_PC_NTH_COL_FN:
  case GMARK_CSS_SEL_PC_NTH_LAST_COL_FN: return false;
  case GMARK_CSS_SEL_PC_DIR_FN: {
    const GMARK_CSS_String w = s->strings[0];
    const bool ltr = w.length == 3 && memcmp(w.data, "ltr", 3) == 0, rtl = w.length == 3 && memcmp(w.data, "rtl", 3) == 0;
    if (!ltr && !rtl) {
      return false; // valid, and matches nothing
    }
    return (ctx->iface.direction(ctx->iface.user, e) == GMARK_CSS_DIRECTION_RTL) == rtl;
  }
  case GMARK_CSS_SEL_PC_LANG_FN: return css_match_lang(ctx, s, e);
  case GMARK_CSS_SEL_PC_HEADING: return heading_level(ctx, e) != 0;
  case GMARK_CSS_SEL_PC_HEADING_FN: {
    const int level = heading_level(ctx, e);
    for (size_t i = 0; level && i < s->level_count; i++) {
      if (s->levels[i] == level) {
        return true;
      }
    }
    return false;
  }
  case GMARK_CSS_SEL_PC_HOST: return ctx->tree_scope && !ctx->host_arg && ctx->iface.shadow_scope(ctx->iface.user, e) == ctx->tree_scope; // in the argument of `:host()` or `:host-context()` it is a selector the argument does not take: it matches nothing (css-shadow/host-in-host-context-selector.html)
  case GMARK_CSS_SEL_PC_HOST_FN: {
    if (!ctx->tree_scope || ctx->iface.shadow_scope(ctx->iface.user, e) != ctx->tree_scope) {
      return false;
    }
    const bool saved = ctx->host_arg;
    ctx->host_arg = true;
    const bool r = css_match_any(ctx, s->list, e);
    ctx->host_arg = saved;
    return r;
  }
  case GMARK_CSS_SEL_PC_HOST_CONTEXT_FN: {
    if (!ctx->tree_scope || ctx->iface.shadow_scope(ctx->iface.user, e) != ctx->tree_scope) {
      return false;
    }
    const bool saved = ctx->host_arg;
    ctx->host_arg = true;
    /* the argument is matched against each element as the tree it is in sees it, whichever tree's sheet asks: what is kept about it serves them all */
    const void * const asking = ctx->tree_scope;
    ctx->tree_scope = NULL;
    const bool found = some_flat_ancestor_matches(ctx, s->list, e);
    ctx->tree_scope = asking;
    ctx->host_arg = saved;
    return found;
  }
  case GMARK_CSS_SEL_PC_HAS_SLOTTED_FN: return some_slotted_matches(ctx, s->list, e);
  case GMARK_CSS_SEL_PC_STATE_FN: return ctx->iface.custom_state(ctx->iface.user, e, &s->strings[0]);
  default: break;
  }
  if (r->state) {
    return (state_of(ctx, e) & r->state) != 0;
  }
  return false;
}

static bool eval_simple(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Simple * s, El e) {
  switch (s->kind) {
  case GMARK_CSS_SIMPLE_TYPE:
  case GMARK_CSS_SIMPLE_UNIVERSAL: return match_type(ctx, s, e);
  case GMARK_CSS_SIMPLE_ID: return match_id(ctx, s, e);
  case GMARK_CSS_SIMPLE_CLASS: return match_class(ctx, s, e);
  case GMARK_CSS_SIMPLE_ATTRIBUTE: return match_attribute(ctx, s, e);
  case GMARK_CSS_SIMPLE_NESTING: return match_nesting(ctx, e);
  case GMARK_CSS_SIMPLE_PSEUDO_CLASS: return eval_pseudo_class(ctx, s, e);
  case GMARK_CSS_SIMPLE_PSEUDO_ELEMENT: return true;
  }
  return false;
}

/// The quirk of the Quirks Mode Standard, 4.1: a compound selector of nothing but `:hover` and `:active` matches only what `:any-link` matches.
static bool hover_active_quirk_applies(const GMARK_CSS_Compound * cmp, size_t limit) {
  bool any = false;
  for (size_t i = 0; i < limit; i++) {
    const GMARK_CSS_Simple * s = &cmp->simples[i];
    if (s->kind == GMARK_CSS_SIMPLE_UNIVERSAL && s->ns_kind != GMARK_CSS_NS_NAMED) {
      continue;
    }
    if (s->kind != GMARK_CSS_SIMPLE_PSEUDO_CLASS || (s->pseudo != GMARK_CSS_SEL_PC_HOVER && s->pseudo != GMARK_CSS_SEL_PC_ACTIVE)) {
      return false;
    }
    any = true;
  }
  return any;
}

/// Whether the element is the host of the shadow tree the selectors are being matched in, seen from inside it: "featureless", matched by `:host`, `:host()` and `:host-context()` alone
/// (CSS Shadow 1): not by a type, a class, an id, an attribute or another pseudo-class, so `:host.c` and `:host:hover` match nothing. The argument of `:host()` and of
/// `:host-context()` is matched against the host as the tree it is in sees it, which `host_arg` marks.
static bool is_featureless_host(struct GMARK_CSS_Selector_Match_Context * ctx, El element) {
  return ctx->tree_scope && !ctx->host_arg && HAVE(ctx, GMARK_CSS_ELEMENT_CB_SHADOW_SCOPE) && ctx->iface.shadow_scope(ctx->iface.user, element) == ctx->tree_scope;
}

/// Whether a simple selector may be on a compound that the featureless host matches: besides the host's own pseudo-classes, `:scope` "can match the featureless shadow host when that host is the
/// scoping root element" (CSS Cascade 6, the changes of the Level 6 draft that follow), which `scoped` says it is.
static bool host_allows(const GMARK_CSS_Simple * s, bool scoped) {
  return s->kind == GMARK_CSS_SIMPLE_NESTING || (scoped && s->kind == GMARK_CSS_SIMPLE_PSEUDO_CLASS && s->pseudo == GMARK_CSS_SEL_PC_SCOPE) ||
      (s->kind == GMARK_CSS_SIMPLE_PSEUDO_CLASS && (s->pseudo == GMARK_CSS_SEL_PC_HOST || s->pseudo == GMARK_CSS_SEL_PC_HOST_FN || s->pseudo == GMARK_CSS_SEL_PC_HOST_CONTEXT_FN ||
          s->pseudo == GMARK_CSS_SEL_PC_IS_FN || s->pseudo == GMARK_CSS_SEL_PC_WHERE_FN || s->pseudo == GMARK_CSS_SEL_PC_NOT_FN));
}

/// Whether the first `limit` simple selectors name the host, with which `:has()` may be on the featureless host (`:host:has(x)`, css-shadow/host-has-internal-001.html); alone it may not.
static bool names_host(const GMARK_CSS_Compound * cmp, size_t limit) {
  for (size_t i = 0; i < limit; i++) {
    const GMARK_CSS_Simple * s = &cmp->simples[i];
    if (s->kind == GMARK_CSS_SIMPLE_PSEUDO_CLASS && (s->pseudo == GMARK_CSS_SEL_PC_HOST || s->pseudo == GMARK_CSS_SEL_PC_HOST_FN || s->pseudo == GMARK_CSS_SEL_PC_HOST_CONTEXT_FN)) {
      return true;
    }
  }
  return false;
}

bool css_match_compound(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Compound * cmp, El element, size_t limit) {
  ctx->ctr.compounds_tested++;
  if (!css_match_work(ctx)) {
    return false;
  }
  if (ctx->opt.quirks && HAVE(ctx, GMARK_CSS_ELEMENT_CB_STATE) && hover_active_quirk_applies(cmp, limit)) {
    if ((state_of(ctx, element) & (GMARK_CSS_STATE_LINK | GMARK_CSS_STATE_VISITED)) == 0) {
      return false;
    }
  }
  const bool featureless = is_featureless_host(ctx, element);
  if (cmp->implied_ns_uri.data) {
    /* the implied universal selector of a default namespace: no featureless element is matched by a universal selector, and another element is matched when it is in the namespace */
    if (featureless) {
      ctx->featureless_hit = true;
      return false;
    }
    if (!HAVE(ctx, GMARK_CSS_ELEMENT_CB_NAMESPACE_URI)) {
      return css_match_missing(ctx, GMARK_CSS_ELEMENT_CB_NAMESPACE_URI);
    }
    GMARK_CSS_String ns;
    if (!e_ns(ctx, element, &ns) || ns.length != cmp->implied_ns_uri.length || memcmp(ns.data, cmp->implied_ns_uri.data, ns.length) != 0) {
      return false;
    }
  }
  if (featureless) {
    const bool scoped = ctx->scope == element;
    if (limit == 0) {
      /* the implied universal selector of a compound that has only a pseudo-element (`::part(a)`, `::before`): "no featureless element is matched by a universal selector" */
      ctx->featureless_hit = true;
      return false;
    }
    for (size_t i = 0; i < limit; i++) {
      const GMARK_CSS_Simple * s = &cmp->simples[i];
      if (!host_allows(s, scoped) && !(s->kind == GMARK_CSS_SIMPLE_PSEUDO_CLASS && s->pseudo == GMARK_CSS_SEL_PC_HAS_FN && names_host(cmp, limit))) {
        ctx->featureless_hit = true; // whatever the order of the simple selectors: the compound matches nothing, and the :not() around it says so
        return false;
      }
    }
  }
  for (size_t i = 0; i < limit; i++) {
    const GMARK_CSS_Simple * s = &cmp->simples[i];
    if (s->never) {
      return false;
    }
    if (!eval_simple(ctx, s, element)) {
      return false;
    }
  }
  return ctx->status == GMARK_CSS_OK;
}

/* ---- complex selectors -------------------------------------------------------------------------------------- */

/// Whether a selector has a `:has()` that makes it invalid inside another one ("The ':has()' pseudo-class cannot be nested"): not one in the forgiving list of an `:is()` or `:where()`,
/// where the entry it is in is dropped alone (css_match_any() drops it).
static bool has_a_has(const GMARK_CSS_Complex * cx) {
  for (size_t c = 0; c < cx->compound_count; c++) {
    for (size_t i = 0; i < cx->compounds[c].simple_count; i++) {
      const GMARK_CSS_Simple * s = &cx->compounds[c].simples[i];
      if (s->kind != GMARK_CSS_SIMPLE_PSEUDO_CLASS || s->pseudo == GMARK_CSS_SEL_PC_IS_FN || s->pseudo == GMARK_CSS_SEL_PC_WHERE_FN) {
        continue;
      }
      if (s->pseudo == GMARK_CSS_SEL_PC_HAS_FN) {
        return true;
      }
      for (size_t k = 0; s->list && k < s->list->count; k++) {
        if (has_a_has(&s->list->complex[k])) {
          return true;
        }
      }
    }
  }
  return false;
}

bool css_match_any(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Selector_List * list, El element) {
  if (!list) {
    return false;
  }
  for (size_t i = 0; i < list->count; i++) {
    const GMARK_CSS_Complex * cx = &list->complex[i];
    if (cx->never || cx->raw.data || cx->has_pseudo_element || cx->fragment_ancestor) {
      continue; // a pseudo-element in the list a `&` stands for represents nothing (CSS Nesting 1); no other list that is matched this way holds one
    }
    if (ctx->in_has && (cx->dependencies & GMARK_CSS_DEP_HAS) && has_a_has(cx)) {
      continue; // the list of a `&` is read as that of an `:is()`: an entry that is not valid where the `&` is represents nothing
    }
    if (css_match_chain(ctx, list, cx, cx->compound_count - 1, element)) {
      return true;
    }
    if (ctx->status != GMARK_CSS_OK) {
      return false;
    }
  }
  return false;
}

static bool list_names_host(const GMARK_CSS_Selector_List * l, unsigned depth);

/// Whether a compound has `:host`, `:host()` or `:host-context()` among its simple selectors, or `&`, which may stand for a selector that has (the matching of `&` decides), or a
/// `:is()`, `:where()` or `:not()` one of whose selectors does (looked through to a fixed depth; deeper is taken as yes, which only offers the host to a compound that then fails).
static bool compound_names_host_depth(const GMARK_CSS_Compound * cmp, unsigned depth) {
  for (size_t i = 0; i < cmp->simple_count; i++) {
    const GMARK_CSS_Simple * s = &cmp->simples[i];
    if (s->kind == GMARK_CSS_SIMPLE_NESTING) {
      return true;
    }
    if (s->kind == GMARK_CSS_SIMPLE_PSEUDO_CLASS) {
      if (s->pseudo == GMARK_CSS_SEL_PC_HOST || s->pseudo == GMARK_CSS_SEL_PC_HOST_FN || s->pseudo == GMARK_CSS_SEL_PC_HOST_CONTEXT_FN || s->pseudo == GMARK_CSS_SEL_PC_SCOPE) {
        return true;   /* `:scope` may be the host, when the host is the scoping root */
      }
      if ((s->pseudo == GMARK_CSS_SEL_PC_IS_FN || s->pseudo == GMARK_CSS_SEL_PC_WHERE_FN || s->pseudo == GMARK_CSS_SEL_PC_NOT_FN) && list_names_host(s->list, depth + 1)) {
        return true;
      }
    }
  }
  return false;
}

static bool list_names_host(const GMARK_CSS_Selector_List * l, unsigned depth) {
  if (depth > 6) {
    return true;
  }
  for (size_t i = 0; l && i < l->count; i++) {
    const GMARK_CSS_Complex * cx = &l->complex[i];
    if (cx->compound_count && compound_names_host_depth(&cx->compounds[cx->compound_count - 1], depth)) {
      return true;
    }
  }
  return false;
}

bool css_compound_names_host(const GMARK_CSS_Compound * cmp) {
  return compound_names_host_depth(cmp, 0);
}

/// The parent of an element for the combinators of a selector read in a shadow tree: the tree parent, and above the top of the shadow tree the host, which only a compound that
/// names `:host` may be matched against ("the shadow host is the parent of the top-level elements of its shadow tree" for `:host > *` and `:host p`, and no other compound of an
/// outer tree is reachable from inside one).
static El parent_for(struct GMARK_CSS_Selector_Match_Context * ctx, El e, const GMARK_CSS_Compound * target) {
  El p = e_parent(ctx, e);
  if (is_featureless_host(ctx, e)) {
    return NULL; // the host is the top of the tree its shadow selectors see: `div :host` does not reach the host's own ancestors, whether it has a parent or is itself the top of a shadow tree
  }
  if (p || !ctx->tree_scope || !HAVE(ctx, GMARK_CSS_ELEMENT_CB_CONTAINING_HOST) || !css_compound_names_host(target)) {
    return p;
  }
  return ctx->iface.containing_host(ctx->iface.user, e);
}

static const void * memo_aux_for(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Complex * cx) {
  if (!cx->anchor_dependent && ctx->implied_cx != cx) {
    return NULL;
  }
  return ctx->scope ? (const void *)ctx->scope : (const void *)&ctx->scope;
}

static bool exists_above(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Selector_List * list, const GMARK_CSS_Complex * cx, size_t j, El el,
    bool siblings, const void * aux);

/// The answers of a chain, kept: those of a selector with a `::nth-fragment()` before its subject are for the places they were made for, and one of another set of places is no answer (it is
/// written over, so that a tree of many fragment boxes does not fill the memo).
static bool chain_get(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Selector_List * list, const GMARK_CSS_Complex * cx, uint16_t kind, uint32_t step, El e,
    const void * aux, bool * answer) {
  css_memo_ent m;
  if (!css_memo_get(ctx, list->uid, kind, step, e, aux, &m) || (cx->fragment_ancestor && (((uint64_t)m.b << 32) | m.a) != ctx->fragment_run)) {
    return false;
  }
  *answer = m.val == 2;
  return true;
}

static bool chain_put(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Selector_List * list, const GMARK_CSS_Complex * cx, uint16_t kind, uint32_t step, El e,
    const void * aux, bool answer) {
  const uint64_t run = cx->fragment_ancestor ? ctx->fragment_run : 0;
  return css_memo_put(ctx, list->uid, kind, step, e, aux, answer ? 2 : 1, (uint32_t)run, (uint32_t)(run >> 32));
}

/// Whether the part being matched lives in a fragment box of `e` that the `::nth-fragment()` of a compound that is not the subject says, and the pseudo-classes after it hold for that box.
static bool in_fragment_of(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Compound * cmp, El e) {
  const GMARK_CSS_Simple * pe = &cmp->simples[cmp->first_pseudo_element];
  bool in = false;
  for (size_t i = 0; i < ctx->fragment_count && !in && ctx->status == GMARK_CSS_OK; i++) {
    const GMARK_CSS_Fragment_Place * p = &ctx->fragments[i];
    if (p->element != e || !css_anb_has(pe->anb_a, pe->anb_b, p->index)) {
      continue;
    }
    in = true;
    if (cmp->first_pseudo_element + 1 < cmp->simple_count) {
      /* `::nth-fragment(1):hover b`: the state is the box's, asked for as that of the pseudo-element a request names is */
      css_fragment_request box;
      css_fragment_request_init(&box, p->index);
      const GMARK_CSS_Selector_List * const saved_list = ctx->request_list;
      const size_t saved_links = ctx->pseudo_links;
      const uint8_t saved_backed = ctx->backed;
      const bool saved_memo = ctx->opt.disable_memo;
      ctx->request_list = &box.list;
      ctx->pseudo_links = 1;
      ctx->backed = 0;
      ctx->opt.disable_memo = true;
      for (size_t k = cmp->first_pseudo_element + 1; k < cmp->simple_count && in; k++) {
        in = !cmp->simples[k].never && eval_simple(ctx, &cmp->simples[k], e);
      }
      ctx->request_list = saved_list;
      ctx->pseudo_links = saved_links;
      ctx->backed = saved_backed;
      ctx->opt.disable_memo = saved_memo;
    }
  }
  return in && ctx->status == GMARK_CSS_OK;
}

bool css_match_chain(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Selector_List * list, const GMARK_CSS_Complex * cx, size_t index, El element) {
  const GMARK_CSS_Compound * cmp = &cx->compounds[index];
  const size_t limit = cmp->first_pseudo_element;
  if (cx->compound_count == 1) {
    // a selector of one compound has nothing to the left to share: the answer is as cheap to find again as to look up, and keeping it would cost an entry for each
    // (selector, element) pair, which a list of ten thousand class selectors over a few hundred elements turns into the memo limit
    return css_match_compound(ctx, cmp, element, limit) && ctx->status == GMARK_CSS_OK;
  }
  const void * aux = memo_aux_for(ctx, cx);
  bool known;
  if (chain_get(ctx, list, cx, MK_M, (uint32_t)cmp->id, element, aux, &known)) {
    return known;
  }
  bool ok = css_match_compound(ctx, cmp, element, limit);
  if (ok && index < cx->compound_count - 1 && limit < cmp->simple_count) {
    ok = in_fragment_of(ctx, cmp, element);
  }
  if (ok && index > 0) {
    switch (cmp->combinator) {
    case GMARK_CSS_COMBINATOR_CHILD: {
      El p = parent_for(ctx, element, &cx->compounds[index - 1]);
      if (p && ctx->implied_cx == cx && p == ctx->scope) {
        p = NULL; /* the implied `:where(:scope) ` puts every compound of the selector below the scoping root */
      }
      ok = p && css_match_chain(ctx, list, cx, index - 1, p);
      break;
    }
    case GMARK_CSS_COMBINATOR_DESCENDANT: ok = exists_above(ctx, list, cx, index - 1, element, false, aux); break;
    case GMARK_CSS_COMBINATOR_NEXT_SIBLING:
    case GMARK_CSS_COMBINATOR_SUBSEQUENT_SIBLING: {
      const bool off = ctx->visited_off;
      ctx->visited_off = true;
      if (cmp->combinator == GMARK_CSS_COMBINATOR_NEXT_SIBLING) {
        El q = ctx->iface.previous_sibling(ctx->iface.user, element);
        ok = q && css_match_chain(ctx, list, cx, index - 1, q);
      }
      else {
        ok = exists_above(ctx, list, cx, index - 1, element, true, aux);
      }
      ctx->visited_off = off;
      break;
    }
    default: ok = false; break;
    }
  }
  if (ctx->status != GMARK_CSS_OK) {
    return false;
  }
  chain_put(ctx, list, cx, MK_M, (uint32_t)cmp->id, element, aux, ok);
  return ok && ctx->status == GMARK_CSS_OK;
}

static El step_up(struct GMARK_CSS_Selector_Match_Context * ctx, El e, bool siblings, const GMARK_CSS_Compound * target) {
  return siblings ? ctx->iface.previous_sibling(ctx->iface.user, e) : parent_for(ctx, e, target);
}

/// Some proper ancestor (or, with `siblings`, earlier sibling) of `el` matches the compound `j` and the chain to its left. Iterative, and the answer is kept for every element climbed
/// past, so that the next element of the same parent or run is answered from the memo.
static bool exists_above(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Selector_List * list, const GMARK_CSS_Complex * cx, size_t j, El el,
    bool siblings, const void * aux) {
  const uint16_t kind = siblings ? MK_S : MK_D;
  const uint32_t step = (uint32_t)cx->compounds[j].id;
  bool known;
  if (chain_get(ctx, list, cx, kind, step, el, aux, &known)) {
    return known;
  }
  bool result = false;
  El stop = NULL; // the element whose own answer is not known: the first climbed past that matched
  for (El x = el;;) {
    El p = step_up(ctx, x, siblings, &cx->compounds[j]);
    if (!p || (!siblings && ctx->implied_cx == cx && p == ctx->scope)) {
      result = false;
      break;
    }
    if (!css_match_work(ctx)) {
      return false;
    }
    if (css_match_chain(ctx, list, cx, j, p)) {
      result = true;
      stop = p;
      break;
    }
    if (ctx->status != GMARK_CSS_OK) {
      return false;
    }
    if (chain_get(ctx, list, cx, kind, step, p, aux, &known)) {
      result = known;
      stop = p; // its answer is kept, and what is above it is not this climb's to say
      break;
    }
    x = p;
  }
  // the second climb: every element from `el` up to the stop gets the answer
  for (El x = el; x && x != stop;) {
    if (!chain_put(ctx, list, cx, kind, step, x, aux, result)) {
      return false;
    }
    x = step_up(ctx, x, siblings, &cx->compounds[j]);
  }
  return result;
}

/* ---- a complex selector with pseudo-elements and the shadow selectors ------------------------------------------------- */

/// `::scroll-button()`: "Four distinct ::scroll-button() pseudo-elements can exist on a scroll container, each associated with a flow-relative direction, based on their originating
/// element's writing mode: in order, block-start, inline-start, inline-end, and block-end", and the argument "selects the ::scroll-button() corresponding to the given physical direction"
/// (`up`, `down`, `left`, `right`) or "the indicated" flow-relative one; `*` "selects all four". The slot (0 to 3, in that order) of the button an argument names in `flow`, or -1 for `*`.
/// The argument is as the parser keeps it: the row's own spelling, in lower case.
int css_scroll_button_slot(const GMARK_CSS_Simple * s, const GMARK_CSS_Flow * flow) {
  if (s->anb_a == 1 || s->string_count != 1) {
    return -1;
  }
  const GMARK_CSS_String * w = &s->strings[0];
  struct {
    const char * name;
    int slot;     /* the flow-relative direction it is, or -1 for a physical one */
    GMARK_CSS_Side side;
  } const names[] = {
      {"block-start", 0, GMARK_CSS_SIDE_TOP}, {"inline-start", 1, GMARK_CSS_SIDE_TOP}, {"inline-end", 2, GMARK_CSS_SIDE_TOP}, {"block-end", 3, GMARK_CSS_SIDE_TOP},
      {"up", -1, GMARK_CSS_SIDE_TOP}, {"right", -1, GMARK_CSS_SIDE_RIGHT}, {"down", -1, GMARK_CSS_SIDE_BOTTOM}, {"left", -1, GMARK_CSS_SIDE_LEFT},
  };
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    if (w->length != strlen(names[i].name) || memcmp(w->data, names[i].name, w->length) != 0) {
      continue;
    }
    if (names[i].slot >= 0) {
      return names[i].slot;
    }
    const GMARK_CSS_Side sides[4] = {gmark_css_flow_block_side(flow, false), gmark_css_flow_inline_side(flow, false), gmark_css_flow_inline_side(flow, true),
        gmark_css_flow_block_side(flow, true)};
    for (int k = 0; k < 4; k++) {
      if (sides[k] == names[i].side) {
        return k;
      }
    }
  }
  return -1;
}

unsigned css_pe_effective(const GMARK_CSS_Simple * s) {
  /* Compatibility Standard, "Pseudo-element aliases": "::-webkit-input-placeholder" is a legacy selector alias of "::placeholder", and getComputedStyle() "resolves to the same
     pseudo-element as ::placeholder". It is written as it was (both pinned browsers keep it), and it is the pseudo-element ::placeholder for what it matches and applies to. */
  if (s->pseudo == GMARK_CSS_SEL_PE_WEBKIT_ANY && s->name.length == 25 && memcmp(s->name.data, "-webkit-input-placeholder", 25) == 0) {
    return GMARK_CSS_SEL_PE_PLACEHOLDER;
  }
  return s->pseudo;
}

void css_fragment_request_init(css_fragment_request * r, uint64_t index) {
  memset(r, 0, sizeof *r);
  r->simple.id = 1;
  r->simple.kind = GMARK_CSS_SIMPLE_PSEUDO_ELEMENT;
  r->simple.pseudo = GMARK_CSS_SEL_PE_NTH_FRAGMENT_FN;
  r->simple.name.data = "nth-fragment";
  r->simple.name.length = 12;
  r->simple.functional = true;
  r->simple.anb_b = index > INT64_MAX ? INT64_MAX : (int64_t)index;
  r->compound.id = 2;
  r->compound.simples = &r->simple;
  r->compound.simple_count = 1;
  r->complex.id = 3;
  r->complex.compounds = &r->compound;
  r->complex.compound_count = 1;
  r->complex.has_pseudo_element = true;
  r->list.id = 4;
  r->list.complex = &r->complex;
  r->list.count = 1;
}

uint64_t css_fragment_requested(const GMARK_CSS_Selector_List * pseudo) {
  if (!pseudo || pseudo->count != 1 || pseudo->complex[0].compound_count != 1 || pseudo->complex[0].compounds[0].simple_count != 1) {
    return 0;
  }
  const GMARK_CSS_Simple * s = &pseudo->complex[0].compounds[0].simples[0];
  return s->kind == GMARK_CSS_SIMPLE_PSEUDO_ELEMENT && s->pseudo == GMARK_CSS_SEL_PE_NTH_FRAGMENT_FN && s->anb_a == 0 && s->anb_b > 0 ? (uint64_t)s->anb_b : 0;
}

static bool same_pe(const struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Simple * a, const GMARK_CSS_Simple * b) {
  if (css_pe_effective(a) == GMARK_CSS_SEL_PE_PLACEHOLDER && css_pe_effective(b) == GMARK_CSS_SEL_PE_PLACEHOLDER && (a->pseudo != b->pseudo || a->name.length != b->name.length)) {
    return a->string_count == b->string_count;   /* the alias and the name it stands for: the same pseudo-element */
  }
  if (a->pseudo == GMARK_CSS_SEL_PE_SCROLL_BUTTON_FN && b->pseudo == a->pseudo) {
    static const GMARK_CSS_Flow initial = {GMARK_CSS_WRITING_MODE_HORIZONTAL_TB, GMARK_CSS_DIRECTION_LTR, GMARK_CSS_TEXT_ORIENTATION_MIXED};
    const GMARK_CSS_Flow * flow = ctx->request_flow ? ctx->request_flow : &initial;
    const int sa = css_scroll_button_slot(a, flow), sb = css_scroll_button_slot(b, flow);
    if (a->anb_a == 1) {
      return true;   /* `*`: all four buttons (and the request that says `*`) */
    }
    return b->anb_a != 1 && sa >= 0 && sa == sb;
  }
  if (a->pseudo == GMARK_CSS_SEL_PE_NTH_FRAGMENT_FN && b->pseudo == a->pseudo && b->anb_a == 0 && b->anb_b > 0) {
    /* Overflow 5: the argument "has the same meaning [as that of :nth-child()] except that the number is relative to fragment boxes generated by the element"; the request is one box */
    return css_anb_has(a->anb_a, a->anb_b, (uint64_t)b->anb_b);
  }
  if (sel_rows[a->pseudo].arg == SELARG_PT_NAME && a->pseudo == b->pseudo && a->string_count && b->string_count) {
    /* css-view-transitions-2: a named view transition pseudo-element selector "only matches a corresponding pseudo-element if its <pt-name-selector> matches that pseudo-element's view
       transition name, i.e. if it is either `*` or a matching <custom-ident>", and one with classes only where the captured element has all of them. The request is the pseudo-element,
       with the name and the classes it has. */
    if (a->anb_a != 1 && (b->anb_a == 1 || a->strings[0].length != b->strings[0].length || memcmp(a->strings[0].data, b->strings[0].data, a->strings[0].length))) {
      return false;
    }
    for (size_t i = 1; i < a->string_count; i++) {
      bool has = false;
      for (size_t k = 1; k < b->string_count && !has; k++) {
        has = a->strings[i].length == b->strings[k].length && !memcmp(a->strings[i].data, b->strings[k].data, a->strings[i].length);
      }
      if (!has) {
        return false;
      }
    }
    return true;
  }
  if (a->pseudo != b->pseudo || a->anb_a != b->anb_a || a->anb_b != b->anb_b || a->string_count != b->string_count) {
    return false;
  }
  if ((sel_rows[a->pseudo].flags & SELF_WEBKIT) && (a->name.length != b->name.length || (a->name.length && memcmp(a->name.data, b->name.data, a->name.length)))) {
    return false;   /* two ::-webkit- pseudo-elements are the same when their names are */
  }
  for (size_t i = 0; i < a->string_count; i++) {
    if (a->strings[i].length != b->strings[i].length || (a->strings[i].length && memcmp(a->strings[i].data, b->strings[i].data, a->strings[i].length))) {
      return false;
    }
  }
  return true;
}

bool css_match_complex_full(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Selector_List * list, const GMARK_CSS_Complex * cx, El element,
    const GMARK_CSS_Complex * request, El slot, El host) {
  if (cx->never || cx->raw.data || cx->relative || (cx->fragment_ancestor && !ctx->fragment_count)) {
    return false;
  }
  const size_t n = cx->compound_count;
  const GMARK_CSS_Compound * last = &cx->compounds[n - 1];
  const size_t k = last->first_pseudo_element;
  if (ctx->bloom_live && element == ctx->bloom_for && !ctx->opt.disable_bloom && !css_bloom_may_match(ctx, cx)) {
    return false;
  }
  if (k == last->simple_count) {
    return request == NULL && css_match_chain(ctx, list, cx, n - 1, element);
  }
  const GMARK_CSS_Simple * first = &last->simples[k];
  size_t after = k;
  El origin = element;
  if (first->pseudo == GMARK_CSS_SEL_PE_SLOTTED_FN) {
    if (!HAVE(ctx, GMARK_CSS_ELEMENT_CB_ASSIGNED_SLOT)) {
      return css_match_missing(ctx, GMARK_CSS_ELEMENT_CB_ASSIGNED_SLOT);
    }
    // "the elements assigned, after flattening, to a slot": a `slot` of a shadow tree that is assigned to another slot is replaced by what is assigned to it
    El s = slot ? slot : (css_match_is_shadow_slot(ctx, element) ? NULL : ctx->iface.assigned_slot(ctx->iface.user, element));
    if (!s || !css_match_any(ctx, first->list, element) || ctx->status != GMARK_CSS_OK) {
      return false;
    }
    origin = s;
    after = k + 1;
  }
  else if (first->pseudo == GMARK_CSS_SEL_PE_PART_FN) {
    if (!HAVE(ctx, GMARK_CSS_ELEMENT_CB_HAS_PART)) {
      return css_match_missing(ctx, GMARK_CSS_ELEMENT_CB_HAS_PART);
    }
    if (!HAVE(ctx, GMARK_CSS_ELEMENT_CB_CONTAINING_HOST)) {
      return css_match_missing(ctx, GMARK_CSS_ELEMENT_CB_CONTAINING_HOST);
    }
    bool found = false;
    for (El h = host ? host : ctx->iface.containing_host(ctx->iface.user, element); h && !found;
        h = host ? NULL : ctx->iface.containing_host(ctx->iface.user, h)) {
      bool all = true;
      for (size_t i = 0; i < first->string_count && all; i++) {
        all = ctx->iface.has_part(ctx->iface.user, element, h, &first->strings[i]);
      }
      if (all && css_match_chain(ctx, list, cx, n - 1, h)) {
        found = true;
      }
      if (ctx->status != GMARK_CSS_OK || !css_match_work(ctx)) {
        return false;
      }
    }
    if (!found) {
      return false;
    }
    origin = element; // the pseudo-classes that follow are the part's
    after = k + 1;
  }
  else {
    if (!css_match_chain(ctx, list, cx, n - 1, element)) {
      return false;
    }
    after = k;
  }
  if (first->pseudo == GMARK_CSS_SEL_PE_SLOTTED_FN && !css_match_chain(ctx, list, cx, n - 1, origin)) {
    return false;
  }
  /* the pseudo-elements are those asked for, or the selector is not about what was asked; this is settled first, since what the pseudo-classes after them are about is the request */
  size_t chain = 0;
  for (size_t i = after; i < last->simple_count; i++) {
    chain += last->simples[i].kind == GMARK_CSS_SIMPLE_PSEUDO_ELEMENT;
  }
  if (!request) {
    if (chain) {
      return false;
    }
  }
  else {
    const GMARK_CSS_Compound * rc = &request->compounds[0];
    if (chain != rc->simple_count) {
      return false;
    }
    size_t ri = 0;
    for (size_t i = after; i < last->simple_count; i++) {
      const GMARK_CSS_Simple * s = &last->simples[i];
      if (s->kind == GMARK_CSS_SIMPLE_PSEUDO_ELEMENT && !same_pe(ctx, s, &rc->simples[ri++])) {
        return false;
      }
    }
  }
  /* the pseudo-classes that follow the pseudo-element are tests of the element up to the first pseudo-element asked for (those after `::part()` are the part's); after a `::details-content`,
     of the slot that backs it (eval_backed_pseudo_class()); after any other, of the pseudo-element (eval_pseudo_element_class()). The memo is not used there: an answer about the slot or the
     pseudo-element is not an answer about the element. */
  const uint8_t saved_backed = ctx->backed;
  const size_t saved_links = ctx->pseudo_links;
  const bool saved_memo = ctx->opt.disable_memo;
  size_t links = 0;
  bool ok = true;
  for (size_t i = k; i < last->simple_count && ok; i++) {
    const GMARK_CSS_Simple * s = &last->simples[i];
    if (s->kind == GMARK_CSS_SIMPLE_PSEUDO_ELEMENT) {
      if (i >= after) {
        links++;
        const bool content = css_pe_effective(s) == GMARK_CSS_SEL_PE_DETAILS_CONTENT;
        ctx->backed = content ? (uint8_t)GMARK_CSS_BACKED_DETAILS_CONTENT : 0;
        ctx->pseudo_links = content ? 0 : links;
        ctx->opt.disable_memo = true;
      }
      continue;
    }
    ok = !s->never && eval_simple(ctx, s, element) && ctx->status == GMARK_CSS_OK;
  }
  ctx->backed = saved_backed;
  ctx->pseudo_links = saved_links;
  ctx->opt.disable_memo = saved_memo;
  return ok;
}

/* ---- the public match ------------------------------------------------------------------------------------------- */

static void begin_call(struct GMARK_CSS_Selector_Match_Context * ctx) {
  ctx->status = GMARK_CSS_OK;
  ctx->missing = NULL;
  ctx->unsupported = NULL;
  ctx->ctr.work = 0;
}

static GMARK_CSS_Status finish_call(struct GMARK_CSS_Selector_Match_Context * ctx, GMARK_CSS_Selector_Match_Result * result, bool matched, size_t index,
    GMARK_CSS_Specificity spec) {
  const GMARK_CSS_Status st = ctx->status;
  if (result) {
    memset(result, 0, sizeof *result);
    result->status = st;
    result->message = gmark_css_status_string(st);
    result->callback = st == GMARK_CSS_E_UNSUPPORTED ? ctx->missing : NULL;
    result->selector = st == GMARK_CSS_E_UNSUPPORTED ? ctx->unsupported : NULL;
    result->matched = st == GMARK_CSS_OK && matched;
    result->complex_index = index;
    result->specificity = spec;
    result->span = ctx->fail_span;
  }
  return st;
}

/// The callbacks a list asks for that the table lacks; fails the call naming the first.
static bool callbacks_present(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Selector_List * list) {
  const uint64_t missing = list->callbacks & ~ctx->avail;
  if (!missing) {
    return true;
  }
  for (int cb = 0; cb < (int)GMARK_CSS_ELEMENT_CB_COUNT; cb++) {
    if (missing >> cb & 1u) {
      return css_match_missing(ctx, (GMARK_CSS_Element_Callback)cb);
    }
  }
  return false;
}

GMARK_CSS_Status gmark_css_selector_match(const GMARK_CSS_Selector_List * list, GMARK_CSS_Selector_Match_Context * ctx, GMARK_CSS_Element_Handle element,
    const GMARK_CSS_Selector_List * pseudo, GMARK_CSS_Selector_Match_Result * result) {
  return gmark_css_selector_match_in_flow(list, ctx, element, pseudo, NULL, result);
}

GMARK_CSS_Status gmark_css_selector_match_in_flow(const GMARK_CSS_Selector_List * list, GMARK_CSS_Selector_Match_Context * ctx, GMARK_CSS_Element_Handle element,
    const GMARK_CSS_Selector_List * pseudo, const GMARK_CSS_Flow * flow, GMARK_CSS_Selector_Match_Result * result) {
  if (!list || !ctx || !element) {
    return GMARK_CSS_E_INVALID;
  }
  ctx->request_flow = flow;
  const GMARK_CSS_Complex * request = NULL;
  if (pseudo) {
    if (pseudo->count != 1 || pseudo->complex[0].compound_count != 1 || pseudo->complex[0].compounds[0].first_pseudo_element != 0 ||
        pseudo->complex[0].compounds[0].simple_count == 0) {
      return GMARK_CSS_E_INVALID;
    }
    request = &pseudo->complex[0];
  }
  ctx->request_list = pseudo;
  begin_call(ctx);
  if (!callbacks_present(ctx, list)) {
    return finish_call(ctx, result, false, 0, gmark_css_specificity_make(0, 0, 0));
  }
  bool found = false;
  size_t best = 0;
  GMARK_CSS_Specificity bs = gmark_css_specificity_make(0, 0, 0);
  for (size_t i = 0; i < list->count && ctx->status == GMARK_CSS_OK; i++) {
    const GMARK_CSS_Complex * cx = &list->complex[i];
    if (css_match_complex_full(ctx, list, cx, element, request, NULL, NULL)) {
      if (!found || gmark_css_specificity_compare(cx->specificity, bs) > 0) {
        best = i;
        bs = cx->specificity;
      }
      found = true;
    }
  }
  return finish_call(ctx, result, found, best, bs);
}

/* ---- walking ---------------------------------------------------------------------------------------------------- */

GMARK_CSS_Status gmark_css_selector_match_walk(GMARK_CSS_Selector_Match_Context * ctx, GMARK_CSS_Element_Handle root, GMARK_CSS_Walk_Fn visitor, void * user,
    GMARK_CSS_Selector_Match_Result * result) {
  if (!ctx || !root || !visitor) {
    return GMARK_CSS_E_INVALID;
  }
  begin_call(ctx);
  const GMARK_CSS_Specificity zero = gmark_css_specificity_make(0, 0, 0);
  if (!HAVE(ctx, GMARK_CSS_ELEMENT_CB_FIRST_CHILD)) {
    css_match_missing(ctx, GMARK_CSS_ELEMENT_CB_FIRST_CHILD);
    return finish_call(ctx, result, false, 0, zero);
  }
  if (!HAVE(ctx, GMARK_CSS_ELEMENT_CB_NEXT_SIBLING)) {
    css_match_missing(ctx, GMARK_CSS_ELEMENT_CB_NEXT_SIBLING);
    return finish_call(ctx, result, false, 0, zero);
  }
  if (!HAVE(ctx, GMARK_CSS_ELEMENT_CB_PARENT)) {
    css_match_missing(ctx, GMARK_CSS_ELEMENT_CB_PARENT);
    return finish_call(ctx, result, false, 0, zero);
  }
  css_bloom_clear(ctx);
  size_t pushed = 0;
  if (!ctx->opt.disable_bloom) {
    for (El a = e_parent(ctx, root); a && ctx->status == GMARK_CSS_OK; a = e_parent(ctx, a)) {
      if (!css_match_work(ctx) || !css_bloom_push(ctx, a)) {
        break;
      }
      pushed++;
    }
  }
  El e = root;
  while (ctx->status == GMARK_CSS_OK) {
    ctx->bloom_for = e;
    ctx->bloom_live = !ctx->opt.disable_bloom;
    if (!visitor(user, e) || ctx->status != GMARK_CSS_OK) {
      break;
    }
    ctx->bloom_live = false;
    El c = ctx->iface.first_child(ctx->iface.user, e);
    if (c) {
      if (!ctx->opt.disable_bloom && !css_bloom_push(ctx, e)) {
        break;
      }
      e = c;
      continue;
    }
    bool done = false;
    for (;;) {
      if (!css_match_work(ctx)) {
        done = true;
        break;
      }
      if (e == root) {
        done = true;
        break;
      }
      El nx = ctx->iface.next_sibling(ctx->iface.user, e);
      if (nx) {
        e = nx;
        break;
      }
      El p = e_parent(ctx, e);
      if (!p) {
        done = true;
        break;
      }
      if (!ctx->opt.disable_bloom && !css_bloom_pop(ctx, p)) {
        done = true;
        break;
      }
      e = p;
    }
    if (done) {
      break;
    }
  }
  (void)pushed;
  css_bloom_clear(ctx);
  return finish_call(ctx, result, false, 0, zero);
}
