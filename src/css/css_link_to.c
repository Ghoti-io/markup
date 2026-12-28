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
 * `:link-to()` and `@location` (CSS Navigation Matching, as of the pinned draft). The address a link points to is its `href` resolved against the document's base URL (the
 * element interface's `document_base_url`), both read by the URL Standard; a relative `url()` or `url-pattern()` is resolved against the base URL of the style sheet the
 * rule is in, or the document's where the sheet has none. What the URL Standard or URL Pattern refuses matches nothing.
 */

#include <ghoti.io/markup/css/css_location.h>
#include <ghoti.io/url/url.h>
#include <stdlib.h>
#include <string.h>

#include "css_link_to.h"
#include "css_match_internal.h"
#include "css_selector_tables.h"

/* What hostile input may cost: an address or a pattern longer than this, or a match of more steps, is GMARK_CSS_E_LIMIT_MATCH_WORK. */
#define LINK_MAX_INPUT ((size_t)1 << 16)
#define LINK_MAX_STEPS ((size_t)1 << 20)
#define LINK_BUCKETS 64u

/* The fields of a location, in the order of GURL_Component from GURL_PROTOCOL, less the two no descriptor names, and then the pattern and the two bases. */
enum { L_PROTOCOL, L_HOSTNAME, L_PORT, L_PATHNAME, L_SEARCH, L_HASH, L_INIT_COUNT, L_PATTERN = L_INIT_COUNT, L_BASE, L_SHEET_BASE, L_FIELDS };

typedef struct {
  char * name;
  char * field[L_FIELDS]; /* NULL: not given. L_BASE: "stylesheet", "document" or a URL */
  size_t order;
} location;

struct GMARK_CSS_Locations {
  GMARK_Allocator alloc;
  location * v;
  size_t count, cap;
};

/* A compiled pattern or a parsed URL, found by what it was made from. */
typedef struct entry {
  struct entry * next;
  char * key;
  size_t key_length;
  GURL_Pattern * pattern; /* NULL: the standard refuses it */
} entry;

struct css_link_cache {
  entry * bucket[LINK_BUCKETS];
  bool base_read;
  GURL_Url * base;       /* the document's base URL, or NULL */
  El element;            /* the link `url` is the address of */
  GURL_Url * url;        /* NULL: it does not parse */
};

GMARK_CSS_Status gmark_css_locations_new(const GMARK_Allocator * allocator, GMARK_CSS_Locations ** out) {
  if (!out) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_Allocator a = allocator ? *allocator : *gmark_allocator_default();
  *out = gmark_allocator_calloc(&a, 1, sizeof **out);
  if (!*out) {
    return GMARK_CSS_E_OOM;
  }
  (*out)->alloc = a;
  return GMARK_CSS_OK;
}

static void location_free(const GMARK_Allocator * a, location * l) {
  gmark_allocator_free(a, l->name);
  for (size_t i = 0; i < L_FIELDS; i++) {
    gmark_allocator_free(a, l->field[i]);
  }
}

void gmark_css_locations_free(GMARK_CSS_Locations * s) {
  if (!s) {
    return;
  }
  const GMARK_Allocator a = s->alloc;
  for (size_t i = 0; i < s->count; i++) {
    location_free(&a, &s->v[i]);
  }
  gmark_allocator_free(&a, s->v);
  gmark_allocator_free(&a, s);
}

static char * copy_text(const GMARK_Allocator * a, const char * text, size_t length) {
  char * c = gmark_allocator_malloc(a, length + 1);
  if (c) {
    if (length) {
      memcpy(c, text, length);
    }
    c[length] = '\0';
  }
  return c;
}

/* A value with the white space around it taken off: the one component value it is, or NULL. */
static const GMARK_CSS_Component_Value * only_value(const GMARK_CSS_Component_Value * v, size_t n) {
  while (n && v->kind == GMARK_CSS_VALUE_TOKEN && v->type == GMARK_CSS_TOKEN_WHITESPACE) {
    v++;
    n--;
  }
  while (n && v[n - 1].kind == GMARK_CSS_VALUE_TOKEN && v[n - 1].type == GMARK_CSS_TOKEN_WHITESPACE) {
    n--;
  }
  return n == 1 ? v : NULL;
}

static bool is_token(const GMARK_CSS_Component_Value * v, GMARK_CSS_Token_Type type) {
  return v && v->kind == GMARK_CSS_VALUE_TOKEN && v->type == type;
}

/* The string that is the one argument of the function `name`, or NULL. */
static const GMARK_CSS_String * function_string(const GMARK_CSS_Component_Value * v, const char * name) {
  if (!v || v->kind != GMARK_CSS_VALUE_FUNCTION || !css_sel_ieq(v->value.data, v->value.length, name, strlen(name))) {
    return NULL;
  }
  const GMARK_CSS_Component_Value * arg = only_value(v->children, v->child_count);
  return is_token(arg, GMARK_CSS_TOKEN_STRING) ? &arg->value : NULL;
}

/* One descriptor into `l`. An invalid one is ignored. False: no memory. */
static bool descriptor(const GMARK_Allocator * a, location * l, const GMARK_CSS_Declaration * d) {
  static const char * const names[] = {"protocol", "hostname", "port", "pathname", "search", "hash", "pattern", "base-url"};
  size_t which = 0;
  while (which < sizeof names / sizeof *names && !css_sel_ieq(d->name.data, d->name.length, names[which], strlen(names[which]))) {
    which++;
  }
  const GMARK_CSS_Component_Value * v = only_value(d->value, d->value_count);
  if (which == sizeof names / sizeof *names || !v || d->important) {
    return true;
  }
  const GMARK_CSS_String * text = NULL;
  if (which == L_PATTERN) {
    text = function_string(v, "url-pattern");
  }
  else if (which < L_INIT_COUNT) {
    text = is_token(v, GMARK_CSS_TOKEN_STRING) ? &v->value : NULL;
  }
  else if (is_token(v, GMARK_CSS_TOKEN_IDENT)) {
    if (css_sel_ieq(v->value.data, v->value.length, "document", 8) || css_sel_ieq(v->value.data, v->value.length, "stylesheet", 10)) {
      text = &v->value;
    }
  }
  else {
    text = is_token(v, GMARK_CSS_TOKEN_URL) ? &v->value : function_string(v, "url");
  }
  if (!text) {
    return true;
  }
  char * c = copy_text(a, text->data, text->length);
  if (!c) {
    return false;
  }
  if (which == L_BASE && is_token(v, GMARK_CSS_TOKEN_IDENT)) {
    for (char * p = c; *p; p++) {
      *p = (char)css_sel_lower((unsigned char)*p);
    }
  }
  gmark_allocator_free(a, l->field[which]);
  l->field[which] = c;
  return true;
}

GMARK_CSS_Status gmark_css_locations_add_rules(GMARK_CSS_Locations * s, const GMARK_CSS_Rule * const * rules, size_t count, const char * base_url) {
  if (!s || (!rules && count)) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_Allocator * a = &s->alloc;
  for (size_t i = 0; i < count; i++) {
    const GMARK_CSS_Rule * r = rules[i];
    if (!r || r->kind != GMARK_CSS_RULE_AT || !r->has_block || !css_sel_ieq(r->name.data, r->name.length, "location", 8)) {
      continue;
    }
    const GMARK_CSS_Component_Value * name = only_value(r->prelude, r->prelude_count);
    if (!is_token(name, GMARK_CSS_TOKEN_IDENT) || name->value.length < 2 || memcmp(name->value.data, "--", 2) != 0) {
      continue;
    }
    location l;
    memset(&l, 0, sizeof l);
    l.order = s->count;
    bool ok = (l.name = copy_text(a, name->value.data, name->value.length)) != NULL;
    if (ok && base_url) {
      ok = (l.field[L_SHEET_BASE] = copy_text(a, base_url, strlen(base_url))) != NULL;
    }
    for (size_t k = 0; ok && k < r->content_count; k++) {
      for (size_t j = 0; ok && r->contents[k].kind == GMARK_CSS_ITEM_DECLARATIONS && j < r->contents[k].declaration_count; j++) {
        ok = descriptor(a, &l, &r->contents[k].declarations[j]);
      }
    }
    bool init = false;
    for (size_t k = 0; k < L_INIT_COUNT; k++) {
      init = init || l.field[k];
    }
    if (ok && l.field[L_PATTERN] && init) {
      location_free(a, &l);   /* "If a rule has both a valid <pattern-descriptor> and a valid <init-descriptor> then it is ignored" */
      continue;
    }
    if (ok && s->count == s->cap) {
      const size_t cap = s->cap ? s->cap * 2 : 8;
      location * v = gmark_allocator_realloc(a, s->v, cap * sizeof *v);
      if (v) {
        s->v = v;
        s->cap = cap;
      }
      ok = v != NULL;
    }
    if (!ok) {
      location_free(a, &l);
      return GMARK_CSS_E_OOM;
    }
    /* kept sorted by name, then by order */
    size_t lo = 0, hi = s->count;
    while (lo < hi) {
      const size_t mid = lo + (hi - lo) / 2;
      if (strcmp(s->v[mid].name, l.name) <= 0) {
        lo = mid + 1;
      }
      else {
        hi = mid;
      }
    }
    memmove(s->v + lo + 1, s->v + lo, (s->count - lo) * sizeof *s->v);
    s->v[lo] = l;
    s->count++;
  }
  return GMARK_CSS_OK;
}

/* The last rule of the name, or NULL. */
static const location * find_location(const GMARK_CSS_Locations * s, const GMARK_CSS_String * name) {
  size_t lo = 0, hi = s ? s->count : 0;
  while (lo < hi) {
    const size_t mid = lo + (hi - lo) / 2;
    const size_t n = strlen(s->v[mid].name);
    const size_t common = n < name->length ? n : name->length;
    const int c = memcmp(s->v[mid].name, name->data, common);
    if (c < 0 || (c == 0 && n <= name->length)) {
      lo = mid + 1;
    }
    else {
      hi = mid;
    }
  }
  if (!lo || strlen(s->v[lo - 1].name) != name->length || memcmp(s->v[lo - 1].name, name->data, name->length) != 0) {
    return NULL;
  }
  return &s->v[lo - 1];
}

void gmark_css_selector_match_set_locations(GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Locations * locations) {
  if (ctx) {
    ctx->locations = locations;
  }
}

void css_link_cache_free(struct GMARK_CSS_Selector_Match_Context * ctx) {
  struct css_link_cache * c = ctx->links;
  if (!c) {
    return;
  }
  for (size_t i = 0; i < LINK_BUCKETS; i++) {
    for (entry * e = c->bucket[i]; e;) {
      entry * next = e->next;
      gurl_pattern_free(e->pattern);
      gmark_allocator_free(&ctx->alloc, e->key);
      gmark_allocator_free(&ctx->alloc, e);
      e = next;
    }
  }
  gurl_url_free(c->base);
  gurl_url_free(c->url);
  gmark_allocator_free(&ctx->alloc, c);
  ctx->links = NULL;
}

static GURL_Limits limits(void) {
  GURL_Limits l;
  gurl_limits_default(&l);
  l.max_input_length = LINK_MAX_INPUT;
  l.max_match_steps = LINK_MAX_STEPS;
  return l;
}

/* False: the match call has failed (memory or a limit), which is in the context. Anything else a URL function says is an answer: no match. */
static bool answered(struct GMARK_CSS_Selector_Match_Context * ctx, GURL_Result r) {
  if (r == GURL_ERR_OOM || r == GURL_ERR_LIMIT) {
    if (ctx->status == GMARK_CSS_OK) {
      ctx->status = r == GURL_ERR_OOM ? GMARK_CSS_E_OOM : GMARK_CSS_E_LIMIT_MATCH_WORK;
    }
    return false;
  }
  return true;
}

/* Parse `text` against `base` (NULL: none). *out is NULL when it does not parse. */
static bool parse_url(struct GMARK_CSS_Selector_Match_Context * ctx, const char * text, size_t length, const GURL_Url * base, GURL_Url ** out) {
  const GURL_Limits l = limits();
  *out = NULL;
  return answered(ctx, gurl_url_parse_with_allocator(text, length, base, &l, &ctx->alloc, out));
}

static struct css_link_cache * cache_of(struct GMARK_CSS_Selector_Match_Context * ctx) {
  if (!ctx->links && !(ctx->links = gmark_allocator_calloc(&ctx->alloc, 1, sizeof *ctx->links))) {
    ctx->status = GMARK_CSS_E_OOM;
  }
  return ctx->links;
}

static const GURL_Url * document_base(struct GMARK_CSS_Selector_Match_Context * ctx, El e) {
  struct css_link_cache * c = ctx->links;
  if (!c->base_read) {
    GMARK_CSS_String s = {NULL, 0};
    if (ctx->iface.document_base_url && ctx->iface.document_base_url(ctx->iface.user, e, &s) && s.data && !parse_url(ctx, s.data, s.length, NULL, &c->base)) {
      return NULL;
    }
    c->base_read = true;
  }
  return c->base;
}

/* The base of a relative URL in a rule of a sheet with the base URL `sheet` (NULL: none, so the document's). *owned is what the caller frees. */
static bool style_base(struct GMARK_CSS_Selector_Match_Context * ctx, El e, const char * sheet, GURL_Url ** owned, const GURL_Url ** out) {
  *owned = NULL;
  *out = document_base(ctx, e);
  if (ctx->status != GMARK_CSS_OK || !sheet) {
    return ctx->status == GMARK_CSS_OK;
  }
  if (!parse_url(ctx, sheet, strlen(sheet), *out, owned)) {
    return false;
  }
  *out = *owned;
  return true;
}

/* The address the link `e` points to, or NULL. */
static const GURL_Url * link_url(struct GMARK_CSS_Selector_Match_Context * ctx, El e) {
  struct css_link_cache * c = ctx->links;
  if (c->element == e) {
    return c->url;
  }
  static const GMARK_CSS_String href = {"href", 4}, xlink = {"http://www.w3.org/1999/xlink", 28};
  GMARK_CSS_String v = {NULL, 0};
  if (!ctx->iface.attribute(ctx->iface.user, e, NULL, &href, &v) && !ctx->iface.attribute(ctx->iface.user, e, &xlink, &href, &v)) {
    return NULL;
  }
  const GURL_Url * base = document_base(ctx, e);
  GURL_Url * url = NULL;
  if (ctx->status != GMARK_CSS_OK || !parse_url(ctx, v.data ? v.data : "", v.data ? v.length : 0, base, &url)) {
    return NULL;
  }
  gurl_url_free(c->url);
  c->url = url;
  c->element = e;
  return url;
}

/* The compiled pattern of `field` (as a location has them) with the base `base`, kept under what made it. NULL: it matches nothing (ctx->status says whether that is an answer). */
static const GURL_Pattern * pattern_of(struct GMARK_CSS_Selector_Match_Context * ctx, const char * const field[L_PATTERN + 1], const GURL_Url * base) {
  const char * href = base ? gurl_url_href(base) : NULL;
  size_t length = 0;
  for (size_t i = 0; i <= L_PATTERN; i++) {
    length += (field[i] ? strlen(field[i]) + 1 : 0) + 1;
  }
  length += href ? strlen(href) : 0;
  char * key = gmark_allocator_malloc(&ctx->alloc, length + 1);
  if (!key) {
    ctx->status = GMARK_CSS_E_OOM;
    return NULL;
  }
  char * p = key;
  for (size_t i = 0; i <= L_PATTERN; i++) {
    if (field[i]) {
      *p++ = '=';
      memcpy(p, field[i], strlen(field[i]));
      p += strlen(field[i]);
    }
    *p++ = '\0';
  }
  if (href) {
    memcpy(p, href, strlen(href));
    p += strlen(href);
  }
  const size_t n = (size_t)(p - key);
  uint64_t h = 0xcbf29ce484222325ull;
  for (size_t i = 0; i < n; i++) {
    h = (h ^ (unsigned char)key[i]) * 0x100000001b3ull;
  }
  entry ** bucket = &ctx->links->bucket[h % LINK_BUCKETS];
  for (entry * e = *bucket; e; e = e->next) {
    if (e->key_length == n && memcmp(e->key, key, n) == 0) {
      gmark_allocator_free(&ctx->alloc, key);
      return e->pattern;
    }
  }
  entry * made = gmark_allocator_calloc(&ctx->alloc, 1, sizeof *made);
  if (!made) {
    gmark_allocator_free(&ctx->alloc, key);
    ctx->status = GMARK_CSS_E_OOM;
    return NULL;
  }
  const GURL_Limits l = limits();
  const GURL_String base_string = {href, href ? strlen(href) : 0};
  GURL_Result r;
  if (field[L_PATTERN]) {
    r = gurl_pattern_create(field[L_PATTERN], strlen(field[L_PATTERN]), base_string, NULL, &l, &ctx->alloc, &made->pattern);
  }
  else {
    static const GURL_Component component[L_INIT_COUNT] = {GURL_PROTOCOL, GURL_HOSTNAME, GURL_PORT, GURL_PATHNAME, GURL_SEARCH, GURL_HASH};
    GURL_Init init;
    memset(&init, 0, sizeof init);
    for (size_t i = 0; i < L_INIT_COUNT; i++) {
      if (field[i]) {
        init.component[component[i]] = (GURL_String){field[i], strlen(field[i])};
      }
    }
    init.base_url = base_string;
    r = gurl_pattern_create_init(&init, NULL, &l, &ctx->alloc, &made->pattern);
  }
  if (!answered(ctx, r)) {
    gmark_allocator_free(&ctx->alloc, made);
    gmark_allocator_free(&ctx->alloc, key);
    return NULL;
  }
  made->key = key;
  made->key_length = n;
  made->next = *bucket;
  *bucket = made;
  return made->pattern;
}

static bool matches_pattern(struct GMARK_CSS_Selector_Match_Context * ctx, const GURL_Pattern * pattern, const GURL_Url * url) {
  bool matched = false;
  return pattern && answered(ctx, gurl_pattern_match_url(pattern, url, &matched, NULL)) && matched;
}

bool css_match_link_to(struct GMARK_CSS_Selector_Match_Context * ctx, const GMARK_CSS_Simple * s, El e) {
  if (!CSS_HAVE(ctx, GMARK_CSS_ELEMENT_CB_ATTRIBUTE)) {
    return css_match_missing(ctx, GMARK_CSS_ELEMENT_CB_ATTRIBUTE);
  }
  if (s->string_count != 1 || !css_match_work(ctx) || !cache_of(ctx)) {
    return false;
  }
  const GURL_Url * url = link_url(ctx, e);
  if (!url || ctx->status != GMARK_CSS_OK) {
    return false;
  }
  const GMARK_CSS_String * arg = &s->strings[0];
  GURL_Url * owned = NULL;
  const GURL_Url * base = NULL;
  bool matched = false;
  if (s->link_to == GMARK_CSS_LINK_TO_URL) {
    GURL_Url * wanted = NULL;
    if (style_base(ctx, e, ctx->sheet_base, &owned, &base) && parse_url(ctx, arg->data, arg->length, base, &wanted)) {
      matched = wanted && gurl_url_equals(url, wanted, false);
    }
    gurl_url_free(wanted);
  }
  else if (s->link_to == GMARK_CSS_LINK_TO_PATTERN) {
    /* a NUL in the string would end it early */
    if (!memchr(arg->data, '\0', arg->length) && style_base(ctx, e, ctx->sheet_base, &owned, &base)) {
      const char * field[L_PATTERN + 1] = {NULL, NULL, NULL, NULL, NULL, NULL, arg->data};
      matched = matches_pattern(ctx, pattern_of(ctx, field, base), url);
    }
  }
  else {
    const location * l = find_location(ctx->locations, arg);
    if (l) {
      const char * spec = l->field[L_BASE];
      const bool document = spec && strcmp(spec, "document") == 0;
      const bool sheet = !spec || strcmp(spec, "stylesheet") == 0;
      bool ok = style_base(ctx, e, document ? NULL : l->field[L_SHEET_BASE], &owned, &base);
      if (ok && !document && !sheet) {
        /* a URL as the base: relative to the sheet's */
        GURL_Url * given = NULL;
        ok = parse_url(ctx, spec, strlen(spec), base, &given);
        gurl_url_free(owned);
        owned = given;
        base = given;
        ok = ok && given;
      }
      if (ok) {
        matched = matches_pattern(ctx, pattern_of(ctx, (const char * const *)l->field, base), url);
      }
    }
  }
  gurl_url_free(owned);
  return matched && ctx->status == GMARK_CSS_OK;
}
