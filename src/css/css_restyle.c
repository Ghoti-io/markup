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
 * gmark_css_rule_index_restyles() (css_sheet.h): which elements an edit restyles, told from the selectors.
 *
 * When the index is frozen every name a selector tests (a class, an id, an attribute, a state bit) and every thing about an element's place (`:first-child`, `:empty`, a sibling
 * combinator, `:has()`) is kept with the *way* from the element it is tested on to the elements the selector is about. A way is a list of steps over a set of elements, begun
 * with the element the edit is about: the next so many siblings, all siblings, or the anchors of a `:has()` (ancestors and earlier siblings). The set left after the last step
 * is the answer. A descendant or child combinator ends a way: everything past it is below the set, and so below what is answered. A step keeps of the elements it reaches
 * those that pass the compound's plain type, id and class selectors.
 *
 * Where nothing is known the answer is every element; more elements than needed only cost time.
 */

#include <stdlib.h>
#include <string.h>

#include "css_cascade_internal.h"
#include "css_match_internal.h"
#include "css_restyle.h"
#include "css_selector_internal.h"

#define ALL_SIBLINGS UINT32_MAX
#define MAX_STEPS 8u
#define MAX_WORK 200000u ///< Features walked, over which the index answers every element (`&` in `&` multiplies).

enum { ST_REACH, ST_AROUND, ST_ANCHORS };
#define UP 1u   ///< ST_ANCHORS: a descendant or child combinator: ancestors.
#define BACK 2u ///< ST_ANCHORS: a sibling combinator: earlier siblings.

typedef struct {
  uint8_t op, flags;
  uint32_t reach;
  const GMARK_CSS_Compound * tests; ///< The elements the step keeps are those that pass its type, id and classes; NULL: all.
} step;

typedef struct {
  uint32_t n;
  bool overflow; ///< Too long to keep: every element.
  step s[MAX_STEPS];
} way;

enum { K_CLASS, K_ID, K_ATTR, K_STATE, K_EMPTY, K_LANG, K_DIR, K_HEADING, K_CUSTOM, K_POSITION, K_SIBLING, K_HAS };

typedef struct {
  uint8_t kind;
  uint32_t length;
  const char * name; ///< K_CLASS, K_ID, K_ATTR: lower case. K_STATE: none, `bit` is in `length`.
  uint32_t reach;    ///< K_SIBLING: how far after a changed place an element can be.
  const GMARK_CSS_Compound * tests; ///< The element the way begins with passes these (the type alone for a name's entry: its classes may have changed).
  way w;
} feature;

struct css_restyle {
  GMARK_Allocator alloc;
  css_arena arena;
  feature * f;
  size_t n, cap;
  uint64_t states;  ///< The state bits some selector tests.
  bool always;      ///< Every answer is every element.
  bool attr_any, sibling_functions;
  const char ** attr_names;
  size_t nattr, capattr;
};

/* ---- what a sheet's values read ------------------------------------------------------------------------------- */

static bool grow(const GMARK_Allocator * a, void ** p, size_t * cap, size_t need, size_t elem) {
  if (need <= *cap) {
    return true;
  }
  size_t n = *cap ? *cap * 2 : 16;
  while (n < need) {
    n *= 2;
  }
  if (n > SIZE_MAX / elem) {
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

static bool is_name(const GMARK_CSS_String * s, const char * literal) {
  return css_sel_ieq(s->data, s->length, literal, strlen(literal));
}

typedef struct {
  const GMARK_CSS_Component_Value * v;
  size_t n;
} span_of_values;

typedef struct {
  struct GMARK_CSS_Sheet * sheet;
  span_of_values * stack;
  size_t n, cap;
  bool oom;
} scan;

static void push_values(scan * s, const GMARK_CSS_Component_Value * v, size_t n) {
  void * p = s->stack;
  if (!n || s->oom) {
    return;
  }
  if (!grow(&s->sheet->alloc, &p, &s->cap, s->n + 1, sizeof *s->stack)) {
    s->oom = true;
    return;
  }
  s->stack = p;
  s->stack[s->n++] = (span_of_values){v, n};
}

static void note_attr(scan * s, const GMARK_CSS_Component_Value * f) {
  size_t i = 0;
  while (i < f->child_count && f->children[i].type == GMARK_CSS_TOKEN_WHITESPACE) {
    i++;
  }
  struct GMARK_CSS_Sheet * sheet = s->sheet;
  if (i == f->child_count || f->children[i].type != GMARK_CSS_TOKEN_IDENT || (i + 1 < f->child_count && f->children[i + 1].type == GMARK_CSS_TOKEN_DELIM && f->children[i + 1].delim == '|')) {
    sheet->attr_any = true;
    return;
  }
  const GMARK_CSS_String * name = &f->children[i].value;
  for (size_t k = 0; k < sheet->nattr_names; k++) {
    if (css_sel_ieq(sheet->attr_names[k], strlen(sheet->attr_names[k]), name->data, name->length)) {
      return;
    }
  }
  if (sheet->nattr_names >= 64) {
    sheet->attr_any = true;
    return;
  }
  void * p = (void *)sheet->attr_names;
  char * copy = css_arena_strdup(&sheet->arena, name->data, name->length);
  if (!copy || !grow(&sheet->alloc, &p, &sheet->capattr_names, sheet->nattr_names + 1, sizeof *sheet->attr_names)) {
    s->oom = true;
    return;
  }
  sheet->attr_names = p;
  sheet->attr_names[sheet->nattr_names++] = copy;
}

static void scan_values(scan * s, const GMARK_CSS_Component_Value * v, size_t n) {
  push_values(s, v, n);
  while (s->n && !s->oom) {
    const span_of_values top = s->stack[--s->n];
    for (size_t i = 0; i < top.n; i++) {
      const GMARK_CSS_Component_Value * c = &top.v[i];
      if (c->type == GMARK_CSS_TOKEN_FUNCTION) {
        if (is_name(&c->value, "attr")) {
          note_attr(s, c);
        }
        else if (is_name(&c->value, "sibling-index") || is_name(&c->value, "sibling-count")) {
          s->sheet->sibling_functions = true;
        }
      }
      push_values(s, c->children, c->child_count);
    }
  }
}

static void scan_declarations(scan * s, const GMARK_CSS_Declaration * d, size_t n) {
  for (size_t i = 0; i < n; i++) {
    scan_values(s, d[i].value, d[i].value_count);
  }
}

static void scan_rule(scan * s, const GMARK_CSS_Rule * r, unsigned depth) {
  if (depth > 256) {
    s->sheet->attr_any = s->sheet->sibling_functions = true;
    return;
  }
  scan_values(s, r->prelude, r->prelude_count);
  scan_declarations(s, r->declarations, r->declaration_count);
  for (size_t i = 0; i < r->rule_count; i++) {
    scan_rule(s, &r->rules[i], depth + 1);
  }
  for (size_t i = 0; i < r->content_count; i++) {
    const GMARK_CSS_Block_Item * item = &r->contents[i];
    if (item->kind == GMARK_CSS_ITEM_RULE) {
      scan_rule(s, item->rule, depth + 1);
    }
    else {
      scan_declarations(s, item->declarations, item->declaration_count);
    }
  }
}

bool css_restyle_scan_rule(struct GMARK_CSS_Sheet * sheet, const GMARK_CSS_Rule * rule) {
  scan s = {sheet, NULL, 0, 0, false};
  scan_rule(&s, rule, 0);
  gmark_allocator_free(&sheet->alloc, s.stack);
  return !s.oom;
}

/* ---- building the map ------------------------------------------------------------------------------------------ */

typedef struct {
  struct css_restyle * r;
  size_t work;
  bool oom;
} build;

/// What a selector list is walked under.
typedef struct {
  const way * cont;    ///< The way from the element the list is about.
  const way * anchors; ///< Not NULL: inside a `:has()` argument, the way from any element in it.
  const css_nest * nest;
  bool direct;         ///< The complex is a `:has()` argument itself: its compounds are below or after the anchor.
  unsigned depth;
} under;

static void add(build * b, uint8_t kind, const char * name, size_t length, uint32_t reach, const GMARK_CSS_Compound * tests, const way * w) {
  struct css_restyle * r = b->r;
  if (w->overflow) {
    r->always = true;
    return;
  }
  void * p = r->f;
  if (!grow(&r->alloc, &p, &r->cap, r->n + 1, sizeof *r->f)) {
    b->oom = true;
    return;
  }
  r->f = p;
  feature * f = &r->f[r->n];
  memset(f, 0, sizeof *f);
  f->kind = kind;
  f->reach = reach;
  f->tests = tests;
  f->w = *w;
  if (name) {
    char * copy = css_arena_alloc(&r->arena, length + 1);
    if (!copy) {
      b->oom = true;
      return;
    }
    for (size_t i = 0; i < length; i++) {
      copy[i] = (char)css_sel_lower((unsigned char)name[i]);
    }
    copy[length] = '\0';
    f->name = copy;
  }
  f->length = (uint32_t)length;
  r->n++;
}

static void way_push(way * w, step s) {
  if (w->n == MAX_STEPS) {
    w->overflow = true;
    return;
  }
  w->s[w->n++] = s;
}

/// The way `first`, then `then`.
static way way_before(step first, const way * then) {
  way w;
  memset(&w, 0, sizeof w);
  way_push(&w, first);
  for (uint32_t i = 0; i < then->n; i++) {
    way_push(&w, then->s[i]);
  }
  w.overflow = w.overflow || then->overflow;
  return w;
}

static bool sibling_combinator(GMARK_CSS_Combinator c) {
  return c == GMARK_CSS_COMBINATOR_NEXT_SIBLING || c == GMARK_CSS_COMBINATOR_SUBSEQUENT_SIBLING;
}

/// From compound `i` of a complex selector to its subject, and on with `cont`.
static way way_from(const GMARK_CSS_Complex * cx, size_t i, const way * cont) {
  uint32_t reach = 0;
  size_t j = i + 1;
  for (; j < cx->compound_count && sibling_combinator(cx->compounds[j].combinator); j++) {
    reach = cx->compounds[j].combinator == GMARK_CSS_COMBINATOR_NEXT_SIBLING && reach != ALL_SIBLINGS ? reach + 1 : ALL_SIBLINGS;
  }
  way w;
  memset(&w, 0, sizeof w);
  const bool down = j < cx->compound_count;
  if (reach) {
    way_push(&w, (step){ST_REACH, 0, reach, down ? NULL : &cx->compounds[cx->compound_count - 1]});
  }
  if (!down) {
    for (uint32_t k = 0; k < cont->n; k++) {
      way_push(&w, cont->s[k]);
    }
    w.overflow = w.overflow || cont->overflow;
  }
  return w;
}

static void walk_complex(build * b, const GMARK_CSS_Complex * cx, under u);

static void walk_list(build * b, const GMARK_CSS_Selector_List * list, under u) {
  u.depth++;
  u.direct = false;
  for (size_t i = 0; list && i < list->count; i++) {
    walk_complex(b, &list->complex[i], u);
  }
}

static void add_both(build * b, uint8_t kind, const char * name, size_t length, const GMARK_CSS_Compound * tests, const way * one, const way * two) {
  add(b, kind, name, length, 0, tests, one);
  if (two) {
    add(b, kind, name, length, 0, tests, two);
  }
}

static bool positional(uint16_t row) {
  switch (row) {
  case GMARK_CSS_SEL_PC_FIRST_CHILD:
  case GMARK_CSS_SEL_PC_LAST_CHILD:
  case GMARK_CSS_SEL_PC_ONLY_CHILD:
  case GMARK_CSS_SEL_PC_FIRST_OF_TYPE:
  case GMARK_CSS_SEL_PC_LAST_OF_TYPE:
  case GMARK_CSS_SEL_PC_ONLY_OF_TYPE:
  case GMARK_CSS_SEL_PC_NTH_CHILD_FN:
  case GMARK_CSS_SEL_PC_NTH_LAST_CHILD_FN:
  case GMARK_CSS_SEL_PC_NTH_OF_TYPE_FN:
  case GMARK_CSS_SEL_PC_NTH_LAST_OF_TYPE_FN: return true;
  default: return false;
  }
}

/// The features of compound `c`: `one` (and `two`, inside a `:has()`) is the way from an element it is tested on.
static void walk_simple(build * b, const GMARK_CSS_Compound * c, const GMARK_CSS_Simple * s, const way * one, const way * two, under u) {
  if (++b->work > MAX_WORK || u.depth > 128) {
    b->r->always = true;
    return;
  }
  switch (s->kind) {
  case GMARK_CSS_SIMPLE_ID: add_both(b, K_ID, s->name.data, s->name.length, c, one, two); return;
  case GMARK_CSS_SIMPLE_CLASS: add_both(b, K_CLASS, s->name.data, s->name.length, c, one, two); return;
  case GMARK_CSS_SIMPLE_ATTRIBUTE: add_both(b, K_ATTR, s->name.data, s->name.length, c, one, two); return;
  case GMARK_CSS_SIMPLE_NESTING:
  case GMARK_CSS_SIMPLE_PSEUDO_CLASS: break;
  default: return; /* a type never changes; a pseudo-element is its element's */
  }
  /* what the lists inside are walked under */
  under in = u;
  in.cont = u.anchors ? u.cont : one;
  if (s->kind == GMARK_CSS_SIMPLE_NESTING) {
    if (u.nest && u.nest->list) {
      in.nest = u.nest->parent;
      walk_list(b, u.nest->list, in);
    }
    return;
  }
  const sel_row * row = css_sel_row_of(s);
  const uint16_t pc = row->alias_row;
  if (positional(pc)) {
    add_both(b, K_POSITION, NULL, 0, c, one, two);
    if (s->has_of) {
      /* what `of S` tests of an element moves the numbers of all its siblings */
      const step around = {ST_AROUND, 0, 0, c};
      const way of_one = way_before(around, one);
      if (u.anchors) {
        in.anchors = &of_one;
      }
      else {
        in.cont = &of_one;
      }
      walk_list(b, s->list, in);
    }
    return;
  }
  switch (pc) {
  case GMARK_CSS_SEL_PC_HAS_FN:
    for (size_t i = 0; s->list && i < s->list->count; i++) {
      const GMARK_CSS_Complex * arg = &s->list->complex[i];
      step anchor = {ST_ANCHORS, 0, 0, c};
      for (size_t k = 0; k < arg->compound_count; k++) {
        anchor.flags |= sibling_combinator(arg->compounds[k].combinator) ? BACK : UP;
      }
      const way has = way_before(anchor, one);
      add(b, K_HAS, NULL, 0, 0, NULL, &has);
      under inner = u;
      inner.cont = &has;
      inner.anchors = &has;
      inner.direct = true;
      inner.depth++;
      walk_complex(b, arg, inner); /* a `:has()` is in no `:has()` argument, so `two` is NULL here */
    }
    return;
  case GMARK_CSS_SEL_PC_IS_FN:
  case GMARK_CSS_SEL_PC_WHERE_FN:
  case GMARK_CSS_SEL_PC_NOT_FN:
  case GMARK_CSS_SEL_PC_CURRENT_FN: walk_list(b, s->list, in); return;
  case GMARK_CSS_SEL_PC_EMPTY: add_both(b, K_EMPTY, NULL, 0, c, one, two); return;
  case GMARK_CSS_SEL_PC_LANG_FN: add_both(b, K_LANG, NULL, 0, NULL, one, two); return;
  case GMARK_CSS_SEL_PC_DIR_FN: add_both(b, K_DIR, NULL, 0, NULL, one, two); return;
  case GMARK_CSS_SEL_PC_HEADING:
  case GMARK_CSS_SEL_PC_HEADING_FN: add_both(b, K_HEADING, NULL, 0, NULL, one, two); return;
  case GMARK_CSS_SEL_PC_STATE_FN: add_both(b, K_CUSTOM, NULL, 0, NULL, one, two); return;
  case GMARK_CSS_SEL_PC_ROOT:
  case GMARK_CSS_SEL_PC_SCOPE:
  case GMARK_CSS_SEL_PC_HOST:
  case GMARK_CSS_SEL_PC_HOST_FN:
  case GMARK_CSS_SEL_PC_HOST_CONTEXT_FN: return; /* the root stays the root; a shadow tree answers every element anyway */
  default: break;
  }
  for (unsigned bit = 0; bit < 64; bit++) {
    if (row->state >> bit & 1u) {
      b->r->states |= (uint64_t)1 << bit;
      add(b, K_STATE, NULL, bit, 0, NULL, one);
      if (two) {
        add(b, K_STATE, NULL, bit, 0, NULL, two);
      }
    }
  }
  if (!row->state && row->status == SELS_IMPLEMENTED && pc != GMARK_CSS_SEL_PC_NTH_COL_FN && pc != GMARK_CSS_SEL_PC_NTH_LAST_COL_FN) {
    b->r->always = true; /* a pseudo-class nothing here knows */
  }
}

static void walk_complex(build * b, const GMARK_CSS_Complex * cx, under u) {
  uint32_t run = 0; /* how far after its first sibling compound an element of this one is */
  for (size_t i = 0; i < cx->compound_count && !b->oom && !b->r->always; i++) {
    const GMARK_CSS_Compound * c = &cx->compounds[i];
    const bool has_argument = u.anchors && u.direct;
    way one = u.anchors ? *u.anchors : way_from(cx, i, u.cont);
    if (u.anchors && !u.direct) {
      /* a list inside the argument: its compounds may be anywhere about the anchor */
      for (uint32_t k = 0; k < one.n; k++) {
        if (one.s[k].op == ST_ANCHORS) {
          one.s[k].flags = UP | BACK;
        }
      }
    }
    way below;
    const way * two = NULL;
    if (u.anchors && !u.direct && i + 1 < cx->compound_count) {
      /* a list inside a `:has()` argument may reach above the anchor */
      const way none = {0, false, {{0, 0, 0, NULL}}};
      below = way_from(cx, i, &none);
      if (below.n) {
        below.s[0] = (step){ST_REACH, 0, ALL_SIBLINGS, NULL}; /* the anchor itself may be a later sibling */
      }
      two = &below;
    }
    if (i && sibling_combinator(c->combinator)) {
      run = c->combinator == GMARK_CSS_COMBINATOR_NEXT_SIBLING && run != ALL_SIBLINGS ? run + 1 : ALL_SIBLINGS;
      if (!has_argument) {
        const way here = way_from(cx, i, u.cont);
        add(b, K_SIBLING, NULL, 0, run, c, &here);
        if (u.anchors) {
          add(b, K_SIBLING, NULL, 0, run, c, u.anchors);
        }
      }
    }
    else {
      run = 0;
    }
    for (size_t k = 0; k < c->simple_count; k++) {
      walk_simple(b, c, &c->simples[k], &one, two, u);
    }
  }
}

static void walk_scopes(build * b, const sheet_scope * scope) {
  const way none = {0, false, {{0, 0, 0, NULL}}};
  for (; scope; scope = scope->parent) {
    under u = {&none, NULL, scope->outer_nest, false, 0};
    walk_list(b, scope->start, u);
    u.nest = NULL;
    walk_list(b, scope->end, u);
  }
}

/* -- order and lookup -- */

static int compare_key(const feature * f, uint8_t kind, const char * name, size_t length) {
  if (f->kind != kind) {
    return f->kind < kind ? -1 : 1;
  }
  if (f->length != length) {
    return f->length < length ? -1 : 1;
  }
  return f->name && name ? memcmp(f->name, name, length) : 0;
}

static int compare_tests(const GMARK_CSS_Compound * a, const GMARK_CSS_Compound * b) {
  return a == b ? 0 : (uintptr_t)a < (uintptr_t)b ? -1 : 1;
}

static int compare_way(const way * a, const way * b) {
  if (a->n != b->n) {
    return a->n < b->n ? -1 : 1;
  }
  for (uint32_t i = 0; i < a->n; i++) {
    const step *x = &a->s[i], *y = &b->s[i];
    if (x->op != y->op || x->flags != y->flags || x->reach != y->reach) {
      return x->op != y->op ? (x->op < y->op ? -1 : 1) : x->flags != y->flags ? (x->flags < y->flags ? -1 : 1) : x->reach < y->reach ? -1 : 1;
    }
    const int t = compare_tests(x->tests, y->tests);
    if (t) {
      return t;
    }
  }
  return 0;
}

static int compare_features(const void * pa, const void * pb) {
  const feature *a = pa, *b = pb;
  int c = compare_key(a, b->kind, b->name, b->length);
  if (!c && a->reach != b->reach) {
    c = a->reach < b->reach ? -1 : 1;
  }
  if (!c) {
    c = compare_tests(a->tests, b->tests);
  }
  return c ? c : compare_way(&a->w, &b->w);
}

/// The plain selectors of a compound are its type, ids and classes.
static bool plain(const GMARK_CSS_Simple * s) {
  return s->kind == GMARK_CSS_SIMPLE_ID || s->kind == GMARK_CSS_SIMPLE_CLASS || (s->kind == GMARK_CSS_SIMPLE_TYPE && s->name.length);
}

static bool type_tested(const GMARK_CSS_Compound * c) {
  for (size_t i = 0; c && i < c->simple_count && i < c->first_pseudo_element; i++) {
    if (c->simples[i].kind == GMARK_CSS_SIMPLE_TYPE && c->simples[i].name.length) {
      return true;
    }
  }
  return false;
}

static bool name_kind(uint8_t kind) {
  return kind == K_CLASS || kind == K_ID || kind == K_ATTR;
}

struct css_restyle * css_restyle_build(const GMARK_CSS_Rule_Index * index) {
  const GMARK_Allocator * a = css_rule_index_allocator(index);
  struct css_restyle * r = gmark_allocator_calloc(a, 1, sizeof *r);
  if (!r) {
    return NULL;
  }
  r->alloc = *a;
  css_arena_init(&r->arena, a);
  build b = {r, 0, false};
  r->always = css_rule_index_reaches_shadow(index);
  const way none = {0, false, {{0, 0, 0, NULL}}};
  for (size_t i = 0; i < css_rule_index_entry_count(index) && !b.oom && !r->always; i++) {
    const sheet_scope * imported = NULL;
    const sheet_record * rec = css_rule_index_entry(index, i, &imported);
    const under u = {&none, NULL, rec->nest, false, 0};
    walk_complex(&b, &rec->list->complex[rec->cx], u);
    walk_scopes(&b, rec->scope);
    walk_scopes(&b, imported);
  }
  for (size_t i = 0; i < css_rule_index_placement_count(index) && !b.oom; i++) {
    const GMARK_CSS_Sheet * s = css_rule_index_placement_sheet(index, i);
    r->attr_any = r->attr_any || s->attr_any;
    r->sibling_functions = r->sibling_functions || s->sibling_functions;
    for (size_t k = 0; k < s->nattr_names && !b.oom; k++) {
      void * p = (void *)r->attr_names;
      if (!grow(&r->alloc, &p, &r->capattr, r->nattr + 1, sizeof *r->attr_names)) {
        b.oom = true;
        break;
      }
      r->attr_names = p;
      r->attr_names[r->nattr++] = s->attr_names[k];
    }
  }
  if (b.oom) {
    css_restyle_free(r);
    return NULL;
  }
  if (r->n) {
    /* A name's own element is tested for its type alone, so entries that differ in nothing else are one. */
    for (size_t i = 0; i < r->n; i++) {
      if (name_kind(r->f[i].kind) && !type_tested(r->f[i].tests)) {
        r->f[i].tests = NULL;
      }
    }
    qsort(r->f, r->n, sizeof *r->f, compare_features);
    size_t m = 1;
    for (size_t i = 1; i < r->n; i++) {
      if (compare_features(&r->f[m - 1], &r->f[i])) {
        r->f[m++] = r->f[i];
      }
    }
    r->n = m;
  }
  return r;
}

void css_restyle_free(struct css_restyle * r) {
  if (!r) {
    return;
  }
  const GMARK_Allocator a = r->alloc;
  css_arena_free(&r->arena);
  gmark_allocator_free(&a, r->f);
  gmark_allocator_free(&a, (void *)r->attr_names);
  gmark_allocator_free(&a, r);
}

/* ---- answering an edit ----------------------------------------------------------------------------------------- */

typedef GMARK_CSS_Element_Handle El;

typedef struct {
  El * v;
  size_t n, cap;
} set;

typedef struct {
  const struct css_restyle * r;
  const GMARK_CSS_Element_Interface * i;
  set answer, one, two;
  bool all, oom;
} ask;

static void push(ask * a, set * s, El e) {
  void * p = (void *)s->v;
  if (!e || a->oom) {
    return;
  }
  if (!grow(&a->r->alloc, &p, &s->cap, s->n + 1, sizeof *s->v)) {
    a->oom = true;
    return;
  }
  s->v = p;
  s->v[s->n++] = e;
}

static int compare_handles(const void * a, const void * b) {
  const uintptr_t x = (uintptr_t)*(const El *)a, y = (uintptr_t)*(const El *)b;
  return x < y ? -1 : x > y ? 1 : 0;
}

static void unique(set * s) {
  if (s->n > 1) {
    qsort((void *)s->v, s->n, sizeof *s->v, compare_handles);
    size_t m = 1;
    for (size_t i = 1; i < s->n; i++) {
      if (s->v[i] != s->v[m - 1]) {
        s->v[m++] = s->v[i];
      }
    }
    s->n = m;
  }
}

static El parent_of(const ask * a, El e) {
  return a->i->parent(a->i->user, e);
}

static El previous_of(const ask * a, El e) {
  return a->i->previous_sibling(a->i->user, e);
}

static El next_of(const ask * a, El e) {
  return a->i->next_sibling(a->i->user, e);
}

static El first_child_of(const ask * a, El e) {
  return a->i->first_child(a->i->user, e);
}

static bool local_is(const ask * a, El e, const char * name) {
  GMARK_CSS_String s = {NULL, 0};
  return a->i->local_name(a->i->user, e, &s) && s.data && is_name(&s, name);
}

static bool local_one_of(const ask * a, El e, const char * const * names, size_t n) {
  GMARK_CSS_String s = {NULL, 0};
  if (!a->i->local_name(a->i->user, e, &s) || !s.data) {
    return false;
  }
  for (size_t k = 0; k < n; k++) {
    if (is_name(&s, names[k])) {
      return true;
    }
  }
  return false;
}

/// The value of an attribute of no namespace, valid until the next callback.
static bool value_of(const ask * a, El e, const char * name, size_t length, GMARK_CSS_String * out) {
  const GMARK_CSS_String n = {name, length};
  out->data = NULL;
  out->length = 0;
  return a->i->attribute(a->i->user, e, NULL, &n, out) && out->data;
}

/// Whether an element passes the type, id and class selectors of a compound, ignoring case (which keeps more, not fewer).
static bool passes(const ask * a, El e, const GMARK_CSS_Compound * c, bool type_only) {
  for (size_t k = 0; c && k < c->simple_count && k < c->first_pseudo_element; k++) {
    const GMARK_CSS_Simple * s = &c->simples[k];
    if (!plain(s) || (type_only && s->kind != GMARK_CSS_SIMPLE_TYPE)) {
      continue;
    }
    GMARK_CSS_String v = {NULL, 0};
    bool found = false;
    if (s->kind == GMARK_CSS_SIMPLE_CLASS) {
      const size_t n = a->i->class_count(a->i->user, e);
      for (size_t i = 0; i < n && !found; i++) {
        found = a->i->class_at(a->i->user, e, i, &v) && css_sel_ieq(v.data, v.length, s->name.data, s->name.length);
      }
    }
    else {
      const bool got = s->kind == GMARK_CSS_SIMPLE_ID ? a->i->id(a->i->user, e, &v) : a->i->local_name(a->i->user, e, &v);
      found = got && v.data && css_sel_ieq(v.data, v.length, s->name.data, s->name.length);
    }
    if (!found) {
      return false;
    }
  }
  return true;
}

static void keep(ask * a, set * to, El e, const GMARK_CSS_Compound * tests) {
  if (passes(a, e, tests, false)) {
    push(a, to, e);
  }
}

/// The anchors a `:has()` may have for something at the place after `previous` under `parent`.
static void anchors(ask * a, set * to, El parent, El previous, const step * s) {
  for (;;) {
    if (s->flags & BACK) {
      for (El e = previous; e; e = previous_of(a, e)) {
        keep(a, to, e, s->tests);
      }
    }
    if (!(s->flags & UP) || !parent) {
      return;
    }
    keep(a, to, parent, s->tests);
    previous = previous_of(a, parent);
    parent = parent_of(a, parent);
  }
}

static void follow(ask * a, const way * w, uint32_t from, set * in) {
  set * to = in == &a->one ? &a->two : &a->one;
  for (uint32_t k = from; k < w->n && in->n && !a->oom; k++) {
    const step * s = &w->s[k];
    to->n = 0;
    for (size_t i = 0; i < in->n; i++) {
      const El e = in->v[i];
      if (s->op == ST_REACH) {
        uint32_t left = s->reach;
        for (El x = next_of(a, e); x && left; x = next_of(a, x), left -= left != ALL_SIBLINGS) {
          keep(a, to, x, s->tests);
        }
      }
      else if (s->op == ST_AROUND) {
        const El p = parent_of(a, e);
        for (El x = p ? first_child_of(a, p) : e; x; x = p ? next_of(a, x) : NULL) {
          keep(a, to, x, s->tests);
        }
      }
      else {
        anchors(a, to, parent_of(a, e), previous_of(a, e), s);
      }
      if (to->n > 4096) {
        unique(to);
      }
    }
    unique(to);
    set * t = in;
    in = to;
    to = t;
  }
  for (size_t i = 0; i < in->n; i++) {
    push(a, &a->answer, in->v[i]);
  }
  if (a->answer.n > 8192) {
    unique(&a->answer);
  }
}

/// Follow the way of a feature from element `e`.
static void from(ask * a, const feature * f, El e) {
  if (!passes(a, e, f->tests, name_kind(f->kind))) {
    return;
  }
  a->one.n = 0;
  push(a, &a->one, e);
  follow(a, &f->w, 0, &a->one);
}

/// The entries of a key: from `*begin`, `count` of them.
static size_t find(const struct css_restyle * r, uint8_t kind, const char * name, size_t length, size_t * begin) {
  size_t lo = 0, hi = r->n;
  while (lo < hi) {
    const size_t mid = lo + (hi - lo) / 2;
    if (compare_key(&r->f[mid], kind, name, length) < 0) {
      lo = mid + 1;
    }
    else {
      hi = mid;
    }
  }
  *begin = lo;
  while (lo < r->n && !compare_key(&r->f[lo], kind, name, length)) {
    lo++;
  }
  return lo - *begin;
}

static void apply(ask * a, uint8_t kind, const char * name, size_t length, El e) {
  size_t at = 0;
  const size_t n = find(a->r, kind, name, length, &at);
  for (size_t i = 0; i < n; i++) {
    from(a, &a->r->f[at + i], e);
  }
}

static bool tested(const ask * a, uint8_t kind) {
  size_t at = 0;
  return find(a->r, kind, NULL, 0, &at) != 0;
}

static void apply_states(ask * a, uint64_t bits, El e) {
  for (unsigned bit = 0; bit < 64; bit++) {
    if ((bits & a->r->states) >> bit & 1u) {
      apply(a, K_STATE, NULL, bit, e);
    }
  }
}

static void content_changed(ask * a, El parent);

/// The `:has()` entries, for something at the place after `previous` under `parent`.
static void apply_has(ask * a, El parent, El previous) {
  size_t at = 0;
  const size_t n = find(a->r, K_HAS, NULL, 0, &at);
  for (size_t i = 0; i < n; i++) {
    const way * w = &a->r->f[at + i].w;
    a->one.n = 0;
    anchors(a, &a->one, parent, previous, &w->s[0]);
    unique(&a->one);
    follow(a, w, 1, &a->one);
  }
}

/* The states that are decided by more than the element and its ancestors: a radio button's group, a form's default button, the validity of a form. */
#define FAR_STATES (GMARK_CSS_STATE_INDETERMINATE | GMARK_CSS_STATE_DEFAULT | GMARK_CSS_STATE_VALID | GMARK_CSS_STATE_INVALID | GMARK_CSS_STATE_USER_VALID | GMARK_CSS_STATE_USER_INVALID)

static const char * const CONTROLS[] = {"input", "select", "option", "optgroup", "textarea", "button", "fieldset", "form", "output", "legend", "datalist"};

/// The states HTML decides from an attribute of this name.
static uint64_t attribute_states(const char * n) {
  const uint64_t disabled = GMARK_CSS_STATE_DISABLED | GMARK_CSS_STATE_ENABLED | GMARK_CSS_STATE_READ_ONLY | GMARK_CSS_STATE_READ_WRITE;
  const uint64_t checked = GMARK_CSS_STATE_CHECKED | GMARK_CSS_STATE_UNCHECKED | GMARK_CSS_STATE_DEFAULT | GMARK_CSS_STATE_INDETERMINATE;
  const uint64_t range = GMARK_CSS_STATE_IN_RANGE | GMARK_CSS_STATE_OUT_OF_RANGE;
  const uint64_t value = GMARK_CSS_STATE_PLACEHOLDER_SHOWN | GMARK_CSS_STATE_BLANK | GMARK_CSS_STATE_INDETERMINATE | range;
  const struct {
    const char * name;
    uint64_t states;
  } table[] = {
      {"href", GMARK_CSS_STATE_LINK | GMARK_CSS_STATE_VISITED | GMARK_CSS_STATE_LOCAL_LINK},
      {"xlink:href", GMARK_CSS_STATE_LINK | GMARK_CSS_STATE_VISITED | GMARK_CSS_STATE_LOCAL_LINK},
      {"checked", checked},
      {"selected", checked},
      {"disabled", disabled},
      {"required", GMARK_CSS_STATE_REQUIRED | GMARK_CSS_STATE_OPTIONAL},
      {"readonly", GMARK_CSS_STATE_READ_ONLY | GMARK_CSS_STATE_READ_WRITE},
      {"contenteditable", GMARK_CSS_STATE_READ_ONLY | GMARK_CSS_STATE_READ_WRITE},
      {"placeholder", GMARK_CSS_STATE_PLACEHOLDER_SHOWN},
      {"value", value},
      {"type", disabled | checked | value | GMARK_CSS_STATE_REQUIRED | GMARK_CSS_STATE_OPTIONAL},
      {"open", GMARK_CSS_STATE_OPEN | GMARK_CSS_STATE_MODAL | GMARK_CSS_STATE_POPOVER_OPEN},
      {"popover", GMARK_CSS_STATE_POPOVER_OPEN},
      {"min", range},
      {"max", range},
      {"step", range},
      {"is", GMARK_CSS_STATE_DEFINED},
  };
  for (size_t i = 0; i < sizeof table / sizeof table[0]; i++) {
    if (!strcmp(n, table[i].name)) {
      return table[i].states;
    }
  }
  return 0;
}

/// Whether a `style` attribute of `e` may read what `word` begins (an escape could spell it).
static bool style_may_read(const ask * a, El e, const char * word) {
  GMARK_CSS_String v;
  if (!value_of(a, e, "style", 5, &v)) {
    return false;
  }
  const size_t n = strlen(word);
  for (size_t i = 0; i < v.length; i++) {
    if (v.data[i] == '\\' || (i + n <= v.length && css_sel_ieq(v.data + i, n, word, n))) {
      return true;
    }
  }
  return false;
}

static bool space(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

/// Apply the entries of each class in `text` that is not, when `has` says so, among the element's classes now.
static void changed_classes(ask * a, const GMARK_CSS_Edit * edit) {
  const El e = edit->element;
  const char * old = edit->old_value.data;
  const size_t length = old ? edit->old_value.length : 0;
  const size_t count = a->i->class_count(a->i->user, e);
  char * copy = gmark_allocator_malloc(&a->r->alloc, length + 1);
  if (!copy) {
    a->oom = true;
    return;
  }
  for (size_t i = 0; i < length; i++) {
    copy[i] = (char)css_sel_lower((unsigned char)old[i]);
  }
  /* the classes taken off */
  for (size_t i = 0; i < length;) {
    while (i < length && space(copy[i])) {
      i++;
    }
    size_t j = i;
    while (j < length && !space(copy[j])) {
      j++;
    }
    if (j > i) {
      bool there = false;
      GMARK_CSS_String v;
      for (size_t k = 0; k < count && !there; k++) {
        there = a->i->class_at(a->i->user, e, k, &v) && css_sel_ieq(v.data, v.length, copy + i, j - i);
      }
      if (!there) {
        apply(a, K_CLASS, copy + i, j - i, e);
      }
    }
    i = j;
  }
  /* and those put on */
  for (size_t k = 0; k < count && !a->oom; k++) {
    GMARK_CSS_String v;
    if (!a->i->class_at(a->i->user, e, k, &v)) {
      continue;
    }
    bool there = false;
    for (size_t i = 0; i < length && !there;) {
      while (i < length && space(copy[i])) {
        i++;
      }
      size_t j = i;
      while (j < length && !space(copy[j])) {
        j++;
      }
      there = j > i && css_sel_ieq(copy + i, j - i, v.data, v.length);
      i = j;
    }
    if (!there) {
      char * low = gmark_allocator_malloc(&a->r->alloc, v.length + 1);
      if (!low) {
        a->oom = true;
        break;
      }
      const size_t n = v.length;
      for (size_t i = 0; i < n; i++) {
        low[i] = (char)css_sel_lower((unsigned char)v.data[i]);
      }
      apply(a, K_CLASS, low, n, e);
      gmark_allocator_free(&a->r->alloc, low);
    }
  }
  gmark_allocator_free(&a->r->alloc, copy);
}

static void apply_id(ask * a, const char * text, size_t length, El e) {
  char * low = gmark_allocator_malloc(&a->r->alloc, length + 1);
  if (!low) {
    a->oom = true;
    return;
  }
  for (size_t i = 0; i < length; i++) {
    low[i] = (char)css_sel_lower((unsigned char)text[i]);
  }
  apply(a, K_ID, low, length, e);
  gmark_allocator_free(&a->r->alloc, low);
}

static void edit_attribute(ask * a, const GMARK_CSS_Edit * edit) {
  const struct css_restyle * r = a->r;
  const El e = edit->element;
  char name[96];
  if (!edit->name.data || edit->name.length >= sizeof name) {
    a->all = true;
    return;
  }
  for (size_t i = 0; i < edit->name.length; i++) {
    name[i] = (char)css_sel_lower((unsigned char)edit->name.data[i]);
  }
  name[edit->name.length] = '\0';
  /* these say which sheets there are, what a URL means, and the language of the document */
  static const char * const SHEETS[] = {"style", "link", "base", "meta"};
  if (local_one_of(a, e, SHEETS, sizeof SHEETS / sizeof SHEETS[0])) {
    a->all = true;
    return;
  }
  const bool is_class = !strcmp(name, "class"), is_id = !strcmp(name, "id");
  /* Every other attribute may be a presentational hint, a presentation attribute or `style` itself: the element is restyled. */
  bool self = !is_class && !is_id && strncmp(name, "data-", 5) && strncmp(name, "aria-", 5);
  self = self || r->attr_any || style_may_read(a, e, "attr(");
  for (size_t i = 0; i < r->nattr && !self; i++) {
    self = css_sel_ieq(r->attr_names[i], strlen(r->attr_names[i]), name, edit->name.length);
  }
  if (self) {
    push(a, &a->answer, e);
  }
  if ((r->states & FAR_STATES) && !is_class && !is_id && local_one_of(a, e, CONTROLS, sizeof CONTROLS / sizeof CONTROLS[0])) {
    a->all = true;
    return;
  }
  apply(a, K_ATTR, name, edit->name.length, e);
  if (is_class) {
    changed_classes(a, edit);
  }
  else if (is_id) {
    GMARK_CSS_String v = {NULL, 0};
    if (edit->old_value.data) {
      apply_id(a, edit->old_value.data, edit->old_value.length, e);
    }
    if (a->i->id(a->i->user, e, &v) && v.data) {
      apply_id(a, v.data, v.length, e);
    }
  }
  else if (!strcmp(name, "lang") || !strcmp(name, "xml:lang")) {
    apply(a, K_LANG, NULL, 0, e);
  }
  else if (!strcmp(name, "dir")) {
    apply(a, K_DIR, NULL, 0, e);
    content_changed(a, parent_of(a, e)); /* an `auto` above passes over what has a `dir` of its own */
  }
  else if (!strcmp(name, "headingoffset") || !strcmp(name, "headingreset")) {
    apply(a, K_HEADING, NULL, 0, e);
  }
  apply_states(a, attribute_states(name), e);
}

/// What the content of an element decides above it: a direction found in the text, a textarea's placeholder.
static void content_changed(ask * a, El parent) {
  bool direction = tested(a, K_DIR);
  for (El e = parent; e && !a->oom; e = parent_of(a, e)) {
    if (direction) {
      GMARK_CSS_String v;
      const bool has = value_of(a, e, "dir", 3, &v);
      if (has && (is_name(&v, "ltr") || is_name(&v, "rtl"))) {
        direction = false;
      }
      else if ((has && is_name(&v, "auto")) || local_is(a, e, "bdi")) {
        push(a, &a->answer, e);
        apply(a, K_DIR, NULL, 0, e);
      }
    }
    if (local_is(a, e, "textarea")) {
      apply_states(a, GMARK_CSS_STATE_PLACEHOLDER_SHOWN | GMARK_CSS_STATE_BLANK, e);
    }
  }
}

static void edit_children(ask * a, const GMARK_CSS_Edit * edit) {
  const struct css_restyle * r = a->r;
  const El p = edit->element;
  static const char * const STYLE[] = {"style"};
  if (local_one_of(a, p, STYLE, 1) || (tested(a, K_LANG) && local_is(a, p, "head")) || (r->states & FAR_STATES)) {
    a->all = true;
    return;
  }
  /* The root's children decide which element is the body, whose attributes colour every link; a `maction` shows one child by its number. */
  if (!parent_of(a, p) || local_is(a, p, "maction")) {
    push(a, &a->answer, p);
  }
  const El first = edit->previous ? next_of(a, edit->previous) : first_child_of(a, p);
  size_t put_in = 0;
  for (El e = first; e && e != edit->next; e = next_of(a, e)) {
    push(a, &a->answer, e);
    put_in++;
  }
  /* who now stands elsewhere among its siblings */
  size_t at = 0;
  const size_t places = find(r, K_POSITION, NULL, 0, &at);
  for (El e = first_child_of(a, p); e && (places || r->sibling_functions) && !a->oom; e = next_of(a, e)) {
    for (size_t i = 0; i < places; i++) {
      from(a, &r->f[at + i], e);
    }
    if (r->sibling_functions || style_may_read(a, e, "sibling-")) {
      push(a, &a->answer, e);
    }
  }
  if (!places && !r->sibling_functions) {
    for (El e = first_child_of(a, p); e; e = next_of(a, e)) {
      if (style_may_read(a, e, "sibling-")) {
        push(a, &a->answer, e);
      }
    }
  }
  /* and whose earlier siblings are others */
  const size_t combined = find(r, K_SIBLING, NULL, 0, &at);
  size_t t = 0;
  for (El e = first; e && combined && !a->oom; e = next_of(a, e), t++) {
    for (size_t i = 0; i < combined; i++) {
      const feature * f = &r->f[at + i];
      if (f->reach == ALL_SIBLINGS || t < put_in + f->reach) {
        from(a, f, e);
      }
    }
  }
  apply(a, K_EMPTY, NULL, 0, p);
  apply_has(a, p, edit->previous);
  if (local_is(a, p, "fieldset")) {
    push(a, &a->answer, p); /* which legend is the first decides what a disabled fieldset disables */
  }
  content_changed(a, p);
}

static void edit_text(ask * a, El p) {
  static const char * const STYLE[] = {"style"};
  static const char * const VALUES[] = {"textarea", "option"};
  if (local_one_of(a, p, STYLE, 1)) {
    a->all = true;
    return;
  }
  for (El e = p; e && (a->r->states & FAR_STATES); e = parent_of(a, e)) {
    if (local_one_of(a, e, VALUES, 2)) {
      a->all = true;
      return;
    }
  }
  apply(a, K_EMPTY, NULL, 0, p);
  content_changed(a, p);
}

GMARK_CSS_Status gmark_css_rule_index_restyles(const GMARK_CSS_Rule_Index * index, const GMARK_CSS_Element_Interface * iface, const GMARK_CSS_Edit * edit,
    void (*report)(void * user, GMARK_CSS_Element_Handle element), void * user, bool * all) {
  if (all) {
    *all = true;
  }
  if (!index || !iface || !edit || !report || !all || !css_rule_index_restyle(index)) {
    return GMARK_CSS_E_INVALID;
  }
  if (!iface->parent || !iface->previous_sibling || !iface->next_sibling || !iface->first_child || !iface->local_name || !iface->class_count || !iface->class_at || !iface->id ||
      !iface->attribute) {
    return GMARK_CSS_E_UNSUPPORTED;
  }
  ask a;
  memset(&a, 0, sizeof a);
  a.r = css_rule_index_restyle(index);
  a.i = iface;
  a.all = a.r->always || edit->kind == GMARK_CSS_EDIT_SHEETS || !edit->element;
  /* a shadow tree inherits through its host, which no sheet of the index has to say */
  for (El e = a.all ? NULL : edit->element; e && !a.all; e = parent_of(&a, e)) {
    a.all = (gmark_css_element_has(iface, GMARK_CSS_ELEMENT_CB_SHADOW_SCOPE) && iface->shadow_scope(iface->user, e)) ||
        (gmark_css_element_has(iface, GMARK_CSS_ELEMENT_CB_CONTAINING_HOST) && iface->containing_host(iface->user, e));
  }
  if (!a.all) {
    switch (edit->kind) {
    case GMARK_CSS_EDIT_ATTRIBUTE: edit_attribute(&a, edit); break;
    case GMARK_CSS_EDIT_CHILDREN: edit_children(&a, edit); break;
    case GMARK_CSS_EDIT_TEXT: edit_text(&a, edit->element); break;
    case GMARK_CSS_EDIT_STATE:
      apply_states(&a, edit->state, edit->element);
      if (!edit->state) {
        apply(&a, K_CUSTOM, NULL, 0, edit->element);
      }
      break;
    default: a.all = true; break;
    }
  }
  if (!a.all && !a.oom) {
    unique(&a.answer);
    for (size_t i = 0; i < a.answer.n; i++) {
      bool below = false;
      for (El e = parent_of(&a, a.answer.v[i]); e && !below; e = parent_of(&a, e)) {
        below = bsearch(&e, (const void *)a.answer.v, a.answer.n, sizeof *a.answer.v, compare_handles) != NULL;
      }
      if (!below) {
        report(user, a.answer.v[i]);
      }
    }
  }
  gmark_allocator_free(&a.r->alloc, (void *)a.answer.v);
  gmark_allocator_free(&a.r->alloc, (void *)a.one.v);
  gmark_allocator_free(&a.r->alloc, (void *)a.two.v);
  if (a.oom) {
    return GMARK_CSS_E_OOM;
  }
  *all = a.all;
  return GMARK_CSS_OK;
}
