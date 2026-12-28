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
 * css_intern.h.
 */

#include <string.h>

#include "css_cascade_internal.h"
#include "css_intern.h"
#include "css_value_internal.h"

/* Values nest only so far as the parser let them; one nested further than this is taken to be equal to nothing, which only costs a copy. */
#define DEPTH_MAX 64
#define SWEEP_MIN ((size_t)256)

typedef struct {
  uint64_t hash;
  void * item;
} slot;

typedef struct {
  slot * s;
  size_t cap, n, sweep_at;
} table;

struct css_intern {
  GMARK_Allocator alloc;
  table sets, arrays, cascades;
  /* The set each place of a style was last given: most styles of a document hold in most places what the one before held, which is
     then found by a comparison alone, with nothing hashed. No count is held, so a sweep of `sets` empties it. */
  GMARK_CSS_Value_Set ** last;
  size_t nlast;
};

static uint64_t mix(uint64_t h, uint64_t v) {
  h ^= v;
  h *= 0x100000001b3ull;
  return h ^ (h >> 29);
}

static uint64_t bits(double d) {
  uint64_t u;
  memcpy(&u, &d, sizeof u);
  return u;
}

static uint64_t hash_bytes(uint64_t h, const char * p, size_t n) {
  h = mix(h, n);
  for (size_t i = 0; i < n; i++) {
    h = mix(h, (unsigned char)p[i]);
  }
  return h;
}

static bool same_string(const GMARK_CSS_String * a, const GMARK_CSS_String * b) {
  return a->length == b->length && (!a->length || memcmp(a->data, b->data, a->length) == 0);
}

static bool same_span(const GMARK_CSS_Span * a, const GMARK_CSS_Span * b) {
  return a->offset == b->offset && a->end == b->end && a->line == b->line && a->column == b->column;
}

static bool same_component(const GMARK_CSS_Color_Component * a, const GMARK_CSS_Color_Component * b) {
  return a->kind == b->kind && bits(a->value) == bits(b->value) && a->math == b->math && same_string(&a->text, &b->text);
}

static bool same_components(const GMARK_CSS_Color_Component * a, const GMARK_CSS_Color_Component * b, size_t n) {
  if (!a || !b) {
    return a == b;
  }
  for (size_t i = 0; i < n; i++) {
    if (!same_component(&a[i], &b[i])) {
      return false;
    }
  }
  return true;
}

static bool same_color(const GMARK_CSS_Color * a, const GMARK_CSS_Color * b, int depth) {
  if (a == b) {
    return true;
  }
  if (!a || !b || depth > DEPTH_MAX || a->kind != b->kind || a->keyword != b->keyword || a->function != b->function || a->space != b->space || a->legacy != b->legacy ||
      a->alpha_written != b->alpha_written || a->has_missing != b->has_missing || a->has_unresolved != b->has_unresolved || a->component_count != b->component_count ||
      a->item_count != b->item_count || a->mix_has_space != b->mix_has_space || a->mix_space != b->mix_space || a->hue_method != b->hue_method || !same_span(&a->span, &b->span) ||
      !same_string(&a->name, &b->name) || !same_string(&a->mix_custom, &b->mix_custom) || !same_component(&a->alpha, &b->alpha) ||
      !same_components(a->components, b->components, a->component_count) || !same_components(a->percents, b->percents, a->item_count) || !same_color(a->origin, b->origin, depth + 1)) {
    return false;
  }
  for (size_t i = 0; i < a->item_count; i++) {
    if (!same_color(a->items[i], b->items[i], depth + 1)) {
      return false;
    }
  }
  return true;
}

static uint64_t hash_value(uint64_t h, const GMARK_CSS_Value * v, int depth) {
  h = mix(h, (uint64_t)v->kind);
  h = mix(h, (uint64_t)v->atom);
  h = mix(h, bits(v->number));
  h = mix(h, bits(v->number2));
  h = mix(h, (uint64_t)v->unit);
  h = mix(h, v->flags);
  h = mix(h, v->slot);
  h = mix(h, v->span.offset);
  h = mix(h, v->child_count);
  h = hash_bytes(h, v->text.data, v->text.length);
  for (size_t i = 0; depth < DEPTH_MAX && i < v->child_count; i++) {
    h = hash_value(h, &v->children[i], depth + 1);
  }
  return h;
}

static bool same_value(const GMARK_CSS_Value * a, const GMARK_CSS_Value * b, int depth) {
  if (depth > DEPTH_MAX || a->kind != b->kind || a->atom != b->atom || bits(a->number) != bits(b->number) || bits(a->number2) != bits(b->number2) || a->unit != b->unit ||
      a->interp != b->interp || a->separator != b->separator || a->flags != b->flags || a->slot != b->slot || a->component != b->component || !same_span(&a->span, &b->span) ||
      a->child_count != b->child_count || a->range_start != b->range_start || a->range_end != b->range_end || bits(a->range_lo) != bits(b->range_lo) ||
      bits(a->range_hi) != bits(b->range_hi) || a->math != b->math || a->range_set_count != b->range_set_count || bits(a->number_lo) != bits(b->number_lo) ||
      !same_string(&a->text, &b->text) || !same_color(a->color, b->color, 0)) {
    return false;
  }
  if (a->range_set != b->range_set && (!a->range_set || !b->range_set || memcmp(a->range_set, b->range_set, 2 * a->range_set_count * sizeof *a->range_set) != 0)) {
    return false;
  }
  for (size_t i = 0; i < a->child_count; i++) {
    if (!same_value(&a->children[i], &b->children[i], depth + 1)) {
      return false;
    }
  }
  return true;
}

void css_varray_release(css_varray * a) {
  if (!a || gcu_atomic_int_fetch_sub(&a->refs, 1) != 1) {
    return;
  }
  for (size_t i = 0; i < a->total; i++) {
    gmark_css_value_set_free(a->sets[i]);
  }
  const GMARK_Allocator alloc = a->alloc;
  gmark_allocator_free(&alloc, a);
}

static void drop_set(void * item) {
  gmark_css_value_set_free(item);
}

static void drop_array(void * item) {
  css_varray_release(item);
}

static void drop_cascaded(void * item) {
  gmark_css_cascaded_free(item);
}

static bool cascaded_unheld(void * item) {
  return css_cascaded_alone(item);
}

static bool set_unheld(void * item) {
  return gcu_atomic_int_load(&((GMARK_CSS_Value_Set *)item)->refs) == 1;
}

static bool array_unheld(void * item) {
  return gcu_atomic_int_load(&((css_varray *)item)->refs) == 1;
}

static void place(slot * s, size_t cap, uint64_t hash, void * item) {
  size_t i = (size_t)hash & (cap - 1);
  while (s[i].item) {
    i = (i + 1) & (cap - 1);
  }
  s[i].hash = hash;
  s[i].item = item;
}

/* Make room for one more entry, letting go first of those only the table holds once it has doubled since the last time. False: memory, and the table is as it was. */
static bool make_room(css_intern * t, table * x, bool (*unheld)(void *), void (*drop)(void *)) {
  const bool sweep = x->n >= x->sweep_at;
  if (!sweep && (x->n + 1) * 2 <= x->cap) {
    return true;
  }
  size_t kept = x->n;
  for (size_t i = 0; sweep && i < x->cap; i++) {
    kept -= x->s[i].item && unheld(x->s[i].item);
  }
  size_t cap = 64;
  while ((kept + 1) * 3 > cap) {
    if (cap > SIZE_MAX / (2 * sizeof *x->s)) {
      return false;
    }
    cap *= 2;
  }
  slot * s = gmark_allocator_calloc(&t->alloc, cap, sizeof *s);
  if (!s) {
    return false;
  }
  kept = 0;
  for (size_t i = 0; i < x->cap; i++) {
    void * item = x->s[i].item;
    if (!item) {
      continue;
    }
    if (sweep && unheld(item)) {
      drop(item);
      continue;
    }
    place(s, cap, x->s[i].hash, item);
    kept++;
  }
  gmark_allocator_free(&t->alloc, x->s);
  x->s = s;
  x->cap = cap;
  x->n = kept;
  if (sweep) {
    x->sweep_at = kept > SWEEP_MIN / 2 ? kept * 2 : SWEEP_MIN;
  }
  return true;
}

/* Put the table's copy of the style's cascade result in its place. */
static void share_cascaded(css_intern * t, GMARK_CSS_Cascaded ** held) {
  GMARK_CSS_Cascaded * c = *held;
  if (!c) {
    return;
  }
  const uint64_t hash = css_cascaded_hash(c);
  table * x = &t->cascades;
  for (size_t i = (size_t)hash; x->cap && x->s[i & (x->cap - 1)].item; i++) {
    GMARK_CSS_Cascaded * e = x->s[i & (x->cap - 1)].item;
    if (e == c) {
      return;
    }
    if (x->s[i & (x->cap - 1)].hash == hash && css_cascaded_same(e, c)) {
      *held = css_cascaded_retain(e);
      gmark_css_cascaded_free(c);
      return;
    }
  }
  if (!make_room(t, x, cascaded_unheld, drop_cascaded)) {
    return;
  }
  place(x->s, x->cap, hash, css_cascaded_retain(c));
  x->n++;
}

static bool same_set(const GMARK_CSS_Value_Set * a, const GMARK_CSS_Value_Set * b) {
  return a->authored == b->authored && a->html_align == b->html_align && a->count == b->count && same_value(a->root, b->root, 0);
}

/* The places of a style after its `vals` and `pinit`: the sets it holds apart from the array. */
enum { PLACE_USED_COLOR, PLACE_STATIC_DISPLAY, PLACE_HL_COLOR, PLACE_FAMILY, PLACE_SIZE_ADJUST, PLACE_LINE_HEIGHT, PLACE_APART };

/* Put the table's copy of `*held`, which is in place `at` of its style, in its place. */
static void share_set(css_intern * t, GMARK_CSS_Value_Set ** held, size_t at) {
  GMARK_CSS_Value_Set * set = *held;
  if (!set || !set->root || gcu_atomic_int_load(&set->interned)) {
    return;
  }
  GMARK_CSS_Value_Set ** last = at < t->nlast ? &t->last[at] : NULL;
  if (last && *last && same_set(*last, set)) {
    *held = gmark_css_value_set_retain(*last);
    gmark_css_value_set_free(set);
    return;
  }
  const uint64_t hash = hash_value(mix(0xcbf29ce484222325ull, set->authored + 2u * set->html_align), set->root, 0);
  table * x = &t->sets;
  for (size_t i = (size_t)hash; x->cap && x->s[i & (x->cap - 1)].item; i++) {
    GMARK_CSS_Value_Set * e = x->s[i & (x->cap - 1)].item;
    if (x->s[i & (x->cap - 1)].hash == hash && same_set(e, set)) {
      if (last) {
        *last = e;
      }
      *held = gmark_css_value_set_retain(e);
      gmark_css_value_set_free(set);
      return;
    }
  }
  const bool sweeps = x->n >= x->sweep_at;
  if (!make_room(t, x, set_unheld, drop_set)) {
    return;
  }
  if (sweeps && t->nlast) {
    memset(t->last, 0, t->nlast * sizeof *t->last);
  }
  place(x->s, x->cap, hash, gmark_css_value_set_retain(set));
  x->n++;
  gcu_atomic_int_store(&set->interned, 1);
  if (last) {
    *last = set;
  }
}

/* A place in `last` for each of `n`; without the memory for it the styles are interned all the same. */
static void remember_places(css_intern * t, size_t n) {
  if (n <= t->nlast) {
    return;
  }
  GMARK_CSS_Value_Set ** last = gmark_allocator_calloc(&t->alloc, n, sizeof *last);
  if (!last) {
    return;
  }
  if (t->nlast) {
    memcpy(last, t->last, t->nlast * sizeof *last);
  }
  gmark_allocator_free(&t->alloc, t->last);
  t->last = last;
  t->nlast = n;
}

css_intern * css_intern_new(const GMARK_Allocator * alloc) {
  css_intern * t = gmark_allocator_calloc(alloc, 1, sizeof *t);
  if (t) {
    t->alloc = *alloc;
    t->sets.sweep_at = t->arrays.sweep_at = t->cascades.sweep_at = SWEEP_MIN;
  }
  return t;
}

void css_intern_free(css_intern * t) {
  if (!t) {
    return;
  }
  for (size_t i = 0; i < t->cascades.cap; i++) {
    gmark_css_cascaded_free(t->cascades.s[i].item);
  }
  for (size_t i = 0; i < t->arrays.cap; i++) {
    css_varray_release(t->arrays.s[i].item);
  }
  for (size_t i = 0; i < t->sets.cap; i++) {
    gmark_css_value_set_free(t->sets.s[i].item);
  }
  const GMARK_Allocator a = t->alloc;
  gmark_allocator_free(&a, t->cascades.s);
  gmark_allocator_free(&a, t->arrays.s);
  gmark_allocator_free(&a, t->sets.s);
  gmark_allocator_free(&a, t->last);
  gmark_allocator_free(&a, t);
}

void css_intern_style(css_intern * t, GMARK_CSS_Computed_Style * style) {
  if (!t || !style || style->shared) {
    return;
  }
  share_cascaded(t, &style->cascaded);
  /* The places: `vals`, then `pinit`, then those apart from them. */
  const size_t apart = style->n + style->npinit;
  remember_places(t, apart + PLACE_APART);
  for (size_t i = 0; i < style->n; i++) {
    share_set(t, &style->vals[i], i);
  }
  for (size_t i = 0; i < style->npinit; i++) {
    share_set(t, &style->pinit[i], style->n + i);
  }
  share_set(t, &style->used_color, apart + PLACE_USED_COLOR);
  share_set(t, &style->static_display, apart + PLACE_STATIC_DISPLAY);
  share_set(t, &style->hl_color, apart + PLACE_HL_COLOR);
  share_set(t, &style->root.family, apart + PLACE_FAMILY);
  share_set(t, &style->root.size_adjust, apart + PLACE_SIZE_ADJUST);
  share_set(t, &style->root.line_height, apart + PLACE_LINE_HEIGHT);

  /* The array: `vals` and, after it, `pinit` (style_new()). */
  const size_t head = style->n ? style->n : 1, total = head + style->npinit;
  uint64_t hash = mix(0xcbf29ce484222325ull, total);
  for (size_t i = 0; i < total; i++) {
    hash = mix(hash, (uint64_t)(uintptr_t)style->vals[i]);
  }
  table * x = &t->arrays;
  for (size_t i = (size_t)hash; x->cap && x->s[i & (x->cap - 1)].item; i++) {
    css_varray * e = x->s[i & (x->cap - 1)].item;
    if (x->s[i & (x->cap - 1)].hash == hash && e->total == total && memcmp(e->sets, style->vals, total * sizeof *e->sets) == 0) {
      for (size_t k = 0; k < total; k++) {
        gmark_css_value_set_free(style->vals[k]);
      }
      gmark_allocator_free(&style->alloc, style->vals);
      (void)gcu_atomic_int_fetch_add(&e->refs, 1);
      style->shared = e;
      style->vals = e->sets;
      style->pinit = e->sets + head;
      return;
    }
  }
  if (!make_room(t, x, array_unheld, drop_array)) {
    return;
  }
  css_varray * a = gmark_allocator_malloc(&style->alloc, sizeof *a + total * sizeof *a->sets);
  if (!a) {
    return;
  }
  gcu_atomic_int_init(&a->refs, 2); /* the table's and the style's */
  a->alloc = style->alloc;
  a->total = total;
  memcpy(a->sets, style->vals, total * sizeof *a->sets); /* the style's counts of them are the array's */
  gmark_allocator_free(&style->alloc, style->vals);
  style->shared = a;
  style->vals = a->sets;
  style->pinit = a->sets + head;
  place(x->s, x->cap, hash, a);
  x->n++;
}
