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
 * The animations of a document (animation/world.h): `getAnimations()` over the tracker's transitions and CSS animations in the composite order, and the frame that returns the events they owe.
 */

#include <ghoti.io/markup/animation/world.h>

#include <string.h>

#include "world_internal.h"

struct GMARK_Anim_List {
  GMARK_Allocator alloc;
  GMARK_Anim_Info * items;
  size_t n;
};

/* ---- the list ----------------------------------------------------------------------------------------------------------------------------------- */

size_t gmark_anim_list_count(const GMARK_Anim_List * list) {
  return list ? list->n : 0;
}

bool gmark_anim_list_at(const GMARK_Anim_List * list, size_t index, GMARK_Anim_Info * out) {
  if (!list || !out || index >= list->n) {
    return false;
  }
  *out = list->items[index];
  return true;
}

void gmark_anim_list_free(GMARK_Anim_List * list) {
  if (!list) {
    return;
  }
  GMARK_Allocator a = list->alloc;
  gmark_allocator_free(&a, list->items);
  gmark_allocator_free(&a, list);
}

GMARK_Anim_Status gmark_anim_world_new(GMARK_CSSOM_Document * document, GMARK_CSSOM_Transition_Tracker * tracker, const GMARK_Allocator * allocator, GMARK_Anim_World ** out) {
  if (!document || !tracker || !out) {
    return GMARK_ANIM_INVALID;
  }
  *out = NULL;
  GMARK_Allocator a = allocator ? *allocator : *gmark_allocator_default();
  GMARK_Anim_World * w = gmark_allocator_calloc(&a, 1, sizeof *w);
  if (!w) {
    return GMARK_ANIM_OOM;
  }
  w->alloc = a;
  w->doc = document;
  w->tracker = tracker;
  anim_script_register(w);
  *out = w;
  return GMARK_ANIM_OK;
}

void gmark_anim_world_free(GMARK_Anim_World * world) {
  if (!world) {
    return;
  }
  gmark_cssom_transition_events_free(world->stash);
  gmark_anim_events_free(world->stash_animations);
  anim_script_unregister(world);
  GMARK_Allocator a = world->alloc;
  for (size_t i = 0; i < world->ncontrols; i++) {
    if (world->controls[i].kind == GMARK_ANIM_KIND_CSS_TRANSITION) {
      css_tracker_detach_transition(world->tracker, world->controls[i].id);
    }
    else if (world->controls[i].kind == GMARK_ANIM_KIND_CSS_ANIMATION) {
      css_tracker_detach_animation(world->tracker, world->controls[i].id);
    }
    gmark_anim_animation_free(world->controls[i].animation);
    gmark_allocator_free(&a, world->controls[i].pseudo);
    gmark_allocator_free(&a, world->controls[i].key);
  }
  gmark_allocator_free(&a, world->controls);
  anim_script_free(world);
  gmark_allocator_free(&a, world);
}

double gmark_anim_world_time(const GMARK_Anim_World * world) {
  return world ? css_tracker_time(world->tracker) : 0.0;
}

/* ---- getAnimations() ---------------------------------------------------------------------------------------------------------------------------- */

/// One animation with what its place in the composite order needs.
typedef struct {
  GMARK_Anim_Info info;
  uint64_t generation;      ///< A transition's generation.
  size_t order;             ///< An animation's place in `animation-name`.
  uint64_t seq;             ///< The order the tracker first saw the element in.
  int pseudo_rank;
} rec_t;

typedef struct {
  const GMARK_CSS_Element_Interface * iface;
} sort_ctx;

/// Whether `a` sorts after `b` in the composite order.
static bool rec_after(const sort_ctx * c, const rec_t * a, const rec_t * b) {
  if (a->info.kind != b->info.kind) {
    return a->info.kind > b->info.kind;   /* "CSS Animations with an owning element have a later composite order than CSS Transitions", and an animation of no class a later one than both */
  }
  if (a->info.kind == GMARK_ANIM_KIND_SCRIPT) {
    return a->info.id > b->info.id;       /* "sort by the position of their associated animations in the global animation list" */
  }
  if (a->info.element != b->info.element) {
    int cmp = 0;
    GMARK_CSS_Element_Result er;
    memset(&er, 0, sizeof er);
    if (c->iface && gmark_css_element_compare_order(c->iface, a->info.element, b->info.element, &cmp, &er) == GMARK_CSS_OK && cmp != 0) {
      return cmp > 0;   /* "by tree order of their corresponding owning elements" */
    }
    return a->seq > b->seq;
  }
  if (a->pseudo_rank != b->pseudo_rank) {
    return a->pseudo_rank > b->pseudo_rank;
  }
  if (a->info.pseudo_element.length != b->info.pseudo_element.length || (a->info.pseudo_element.length && memcmp(a->info.pseudo_element.data, b->info.pseudo_element.data, a->info.pseudo_element.length))) {
    const size_t m = a->info.pseudo_element.length < b->info.pseudo_element.length ? a->info.pseudo_element.length : b->info.pseudo_element.length;
    const int cmp = m ? memcmp(a->info.pseudo_element.data, b->info.pseudo_element.data, m) : 0;
    return cmp ? cmp > 0 : a->info.pseudo_element.length > b->info.pseudo_element.length;
  }
  if (a->info.kind == GMARK_ANIM_KIND_CSS_ANIMATION) {
    return a->order > b->order;
  }
  if (a->generation != b->generation) {
    return a->generation > b->generation;   /* "sort ... in ascending order by the transition generation" */
  }
  const size_t m = a->info.name.length < b->info.name.length ? a->info.name.length : b->info.name.length;
  const int cmp = m ? memcmp(a->info.name.data, b->info.name.data, m) : 0;
  if (cmp) {
    return cmp > 0;
  }
  return a->info.name.length != b->info.name.length ? a->info.name.length > b->info.name.length : a->info.id > b->info.id;
}

/// A stable merge sort of the records (the temporary array is the caller's).
static void rec_sort(const sort_ctx * c, rec_t * a, rec_t * tmp, size_t n) {
  for (size_t width = 1; width < n; width *= 2) {
    for (size_t lo = 0; lo < n; lo += 2 * width) {
      const size_t mid = lo + width < n ? lo + width : n;
      const size_t hi = lo + 2 * width < n ? lo + 2 * width : n;
      size_t i = lo, j = mid, k = lo;
      while (i < mid && j < hi) {
        tmp[k++] = rec_after(c, &a[i], &a[j]) ? a[j++] : a[i++];
      }
      while (i < mid) {
        tmp[k++] = a[i++];
      }
      while (j < hi) {
        tmp[k++] = a[j++];
      }
    }
    memcpy(a, tmp, n * sizeof *a);
  }
}

/* Whether elements are inside one root: each answer is kept for the elements it passed, so the targets of a subtree cost the elements above them once each and not their depth each. Without room an
   answer is not kept. */
typedef struct {
  const void * element;
  bool inside;
} inside_at;

typedef struct {
  const GMARK_CSS_Element_Interface * iface;
  const GMARK_Allocator * alloc;
  const void * root;
  inside_at * at;           ///< Open addressing over the element.
  size_t cap, used;
} inside_set;

static size_t inside_slot(const inside_at * at, size_t cap, const void * element) {
  uint64_t h = (uint64_t)(uintptr_t)element;
  h ^= h >> 33;
  h *= 0xff51afd7ed558ccdULL;
  h ^= h >> 33;
  size_t i = (size_t)h & (cap - 1);
  while (at[i].element && at[i].element != element) {
    i = (i + 1) & (cap - 1);
  }
  return i;
}

static void inside_keep(inside_set * s, const void * element, bool is) {
  if ((s->used + 1) * 2 > s->cap) {
    const size_t cap = s->cap ? s->cap * 2 : 64;
    inside_at * fresh = cap <= SIZE_MAX / sizeof *fresh ? gmark_allocator_calloc(s->alloc, cap, sizeof *fresh) : NULL;
    if (!fresh) {
      return;
    }
    for (size_t i = 0; i < s->cap; i++) {
      if (s->at[i].element) {
        fresh[inside_slot(fresh, cap, s->at[i].element)] = s->at[i];
      }
    }
    gmark_allocator_free(s->alloc, s->at);
    s->at = fresh;
    s->cap = cap;
  }
  const size_t i = inside_slot(s->at, s->cap, element);
  s->used += !s->at[i].element;
  s->at[i] = (inside_at){element, is};
}

static const void * parent_element(const GMARK_CSS_Element_Interface * iface, const void * e) {
  const void * up = NULL;
  GMARK_CSS_Element_Result er;
  memset(&er, 0, sizeof er);
  return gmark_css_element_get_parent(iface, e, &up, &er) == GMARK_CSS_OK ? up : NULL;
}

/// Whether `element` is the set's root or inside it, by the parents the element interface gives.
static bool inside(inside_set * s, const void * element) {
  const void * e = element;
  bool is = false;
  for (size_t guard = 0; e && guard < 1000000; guard++, e = parent_element(s->iface, e)) {
    if (e == s->root) {
      is = true;
      break;
    }
    if (s->cap) {
      const inside_at * known = &s->at[inside_slot(s->at, s->cap, e)];
      if (known->element) {
        is = known->inside;
        break;
      }
    }
  }
  const void * const stop = e;
  for (const void * y = element; y && y != stop; y = parent_element(s->iface, y)) {
    inside_keep(s, y, is);
  }
  return is;
}

/// The name of a pseudo-element as an event has it: with two colons.
static size_t normalize_pseudo(const char * pseudo, size_t length, char * buf, size_t cap) {
  size_t extra = length == 0 ? 0 : (pseudo[0] == ':' ? (length > 1 && pseudo[1] == ':' ? 0 : 1) : 2);
  if (length + extra > cap) {
    return (size_t)-1;
  }
  for (size_t i = 0; i < extra; i++) {
    buf[i] = ':';
  }
  if (length) {
    memcpy(buf + extra, pseudo, length);
  }
  return length + extra;
}

static GMARK_Anim_Status collect(GMARK_Anim_World * world, const void * element, const char * pseudo, size_t pseudo_length, bool subtree, bool relevant_only, GMARK_Anim_List ** out) {
  if (!world || !out || (!pseudo && pseudo_length)) {
    return GMARK_ANIM_INVALID;
  }
  *out = NULL;
  css_core * core = css_document_core(world->doc);
  const GMARK_CSS_Element_Interface * iface = core->config.element_interface;
  char want[96];
  const size_t want_length = element ? normalize_pseudo(pseudo ? pseudo : "", pseudo_length, want, sizeof want) : 0;
  if (want_length == (size_t)-1) {
    return GMARK_ANIM_INVALID;
  }
  const double now = css_tracker_time(world->tracker);
  const GMARK_CSS_Compute_Context * ctx = NULL;
  GMARK_CSS_Status cs = css_tracker_context(world->tracker, &ctx);
  if (cs != GMARK_CSS_OK) {
    return cs == GMARK_CSS_E_OOM ? GMARK_ANIM_OOM : GMARK_ANIM_INVALID;
  }
  inside_set within = {iface, &world->alloc, element, NULL, 0, 0};
  const size_t entries = css_tracker_entry_count(world->tracker);
  size_t cap = 0, n = 0;
  rec_t * recs = NULL;
  GMARK_Anim_Status result = GMARK_ANIM_OK;
  /* the animations of one element alone are those of its own entries */
  const bool alone = element && !subtree;
  for (size_t at = alone ? css_tracker_element_first(world->tracker, element) : entries ? 1 : 0; at && at <= entries && result == GMARK_ANIM_OK;
       at = alone ? css_tracker_element_next(world->tracker, at) : at + 1) {
    const size_t ei = at - 1;
    css_tracker_entry_view v;
    if (!css_tracker_entry_at(world->tracker, ei, &v)) {
      continue;
    }
    if (element) {
      const bool same_target = v.element == element && v.pseudo_length == want_length && (want_length == 0 || memcmp(v.pseudo, want, want_length) == 0);
      const bool below = subtree && want_length == 0 && iface && v.element != element && inside(&within, v.element);
      const bool own_pseudo = subtree && want_length == 0 && v.element == element;
      if (!same_target && !below && !own_pseudo) {
        continue;
      }
    }
    const size_t nt = gmark_css_transition_set_running_count(v.transitions);
    const size_t na = gmark_anim_css_set_count(v.animations);
    if (n + nt + na > cap) {
      size_t grown = cap ? cap * 2 : 16;
      while (grown < n + nt + na) {
        grown *= 2;
      }
      rec_t * bigger = gmark_allocator_realloc(&world->alloc, recs, grown * sizeof *bigger);
      if (!bigger) {
        result = GMARK_ANIM_OOM;
        break;
      }
      recs = bigger;
      cap = grown;
    }
    for (size_t j = 0; j < nt && result == GMARK_ANIM_OK; j++) {
      GMARK_CSS_Transition_Animation ta;
      if (gmark_css_transition_set_animation_at(ctx, v.transitions, j, now, &ta) != GMARK_CSS_OK) {
        result = GMARK_ANIM_OOM;
        break;
      }
      rec_t * r = &recs[n];
      memset(r, 0, sizeof *r);
      GMARK_Anim_Effect_Timing t = gmark_anim_timing_default();
      t.delay = ta.delay_ms;
      t.fill = GMARK_ANIM_FILL_BACKWARDS;   /* "the transition effect has fill backwards and one iteration" */
      t.duration_auto = false;
      t.duration = ta.duration_ms;
      GMARK_CSS_Easing * easing = NULL;
      if (ta.replaced) {
        /* the effect script gave the transition: its timing whole (none for no effect: a transition with no effect is not relevant), with the effect's own easing */
        t = ta.has_effect ? ta.effect_timing : t;
        if (!ta.has_effect) {
          t.delay = 0.0;
          t.duration = 0.0;
          t.fill = GMARK_ANIM_FILL_NONE;
        }
      }
      else {
        const GMARK_CSS_Registry * registry = gmark_css_compute_context_registry(ctx);
        const GMARK_Anim_Status es = gmark_anim_easing_parse(registry, ta.easing.data, ta.easing.length, &world->alloc, &easing);
        if (es != GMARK_ANIM_OK) {
          result = es == GMARK_ANIM_OOM ? GMARK_ANIM_OOM : GMARK_ANIM_INVALID;
          break;
        }
        t.easing = easing;
      }
      const GMARK_Anim_Time current = {ta.current_time_resolved, ta.current_time_resolved ? ta.current_time_ms : 0.0};
      (void)gmark_anim_computed_timing(&t, current, ta.adopted ? ta.animation.playback_rate : 1.0, false, &r->info.computed);
      t.easing = NULL;
      gmark_css_easing_free(easing);
      r->info.kind = GMARK_ANIM_KIND_CSS_TRANSITION;
      r->info.timeline_kind = GMARK_ANIM_TIMELINE_DOCUMENT;
      r->info.id = ta.id;
      r->info.element = v.element;
      r->info.pseudo_element = (GMARK_CSS_String){v.pseudo, v.pseudo_length};
      r->info.name = ta.transition_property;
      r->info.pending = ta.pending;
      r->info.start_time = (GMARK_Anim_Time){ta.start_time_resolved, ta.start_time_resolved ? ta.start_time_ms : 0.0};
      r->info.current_time = current;
      r->info.timing = t;
      r->info.easing = ta.easing;
      r->info.start_value = ta.start_value;
      r->info.end_value = ta.end_value;
      r->info.start_assumed = ta.start_assumed;
      r->info.end_assumed = ta.end_assumed;
      r->info.play_state = ta.adopted ? ta.animation.play_state : (ta.pending || ta.current_time_ms < r->info.computed.end_time ? GMARK_ANIM_PLAY_RUNNING : GMARK_ANIM_PLAY_FINISHED);
      r->generation = ta.generation;
      r->seq = v.element_seq;
      r->pseudo_rank = v.pseudo_rank;
      /* "An animation effect is current if ... in the before phase (a playback rate above 0), or in the after phase (a rate below 0), or in play", or in effect */
      const bool relevant = gmark_anim_effect_is_relevant(&r->info.computed, r->info.play_state, ta.adopted ? ta.animation.playback_rate : 1.0);
      if (relevant || !relevant_only) {
        n++;
      }
    }
    for (size_t j = 0; j < na && result == GMARK_ANIM_OK; j++) {
      GMARK_Anim_Css_Info ai;
      if (gmark_anim_css_set_info(v.animations, j, now, &ai) != GMARK_CSS_OK) {
        result = GMARK_ANIM_INVALID;
        break;
      }
      if (relevant_only && !ai.relevant) {
        continue;
      }
      rec_t * r = &recs[n];
      memset(r, 0, sizeof *r);
      r->info.kind = GMARK_ANIM_KIND_CSS_ANIMATION;
      r->info.id = ai.id;
      r->info.element = v.element;
      r->info.pseudo_element = (GMARK_CSS_String){v.pseudo, v.pseudo_length};
      r->info.name = ai.animation_name;
      r->info.play_state = ai.play_state;
      r->info.pending = ai.pending;
      r->info.start_time = ai.start_time;
      r->info.current_time = ai.current_time;
      r->info.timing = ai.timing;
      r->info.composite = (GMARK_Anim_Composite)ai.composite;
      r->info.timing.easing = NULL;
      r->info.easing = ai.easing;
      r->info.computed = ai.computed;
      r->info.timeline_kind = ai.timeline_kind;
      r->info.timeline = ai.timeline;
      r->info.range_start = ai.range_start;
      r->info.range_end = ai.range_end;
      r->order = ai.order;
      r->info.order = ai.order;
      r->seq = v.element_seq;
      r->pseudo_rank = v.pseudo_rank;
      n++;
    }
  }
  /* the animations script made: those whose effect has a target in the place asked */
  for (size_t ci = 0; ci < world->ncontrols && result == GMARK_ANIM_OK; ci++) {
    GMARK_Anim_Info info;
    bool relevant = false;
    if (!anim_script_info(world, ci, &info, &relevant) || !info.element) {
      continue;
    }
    if (relevant_only && !relevant) {
      continue;
    }
    if (element) {
      const bool same_target = info.element == element && info.pseudo_element.length == want_length && (want_length == 0 || memcmp(info.pseudo_element.data, want, want_length) == 0);
      const bool below = subtree && want_length == 0 && iface && info.element != element && inside(&within, info.element);
      const bool own_pseudo = subtree && want_length == 0 && info.element == element;
      if (!same_target && !below && !own_pseudo) {
        continue;
      }
    }
    if (n + 1 > cap) {
      size_t grown = cap ? cap * 2 : 16;
      rec_t * bigger = gmark_allocator_realloc(&world->alloc, recs, grown * sizeof *bigger);
      if (!bigger) {
        result = GMARK_ANIM_OOM;
        break;
      }
      recs = bigger;
      cap = grown;
    }
    rec_t * r = &recs[n++];
    memset(r, 0, sizeof *r);
    r->info = info;
  }
  gmark_allocator_free(&world->alloc, within.at);
  rec_t * tmp = result == GMARK_ANIM_OK && n > 1 ? gmark_allocator_malloc(&world->alloc, n * sizeof *tmp) : NULL;
  if (result == GMARK_ANIM_OK && n > 1 && !tmp) {
    result = GMARK_ANIM_OOM;
  }
  GMARK_Anim_List * list = NULL;
  GMARK_Anim_Info * items = NULL;
  if (result == GMARK_ANIM_OK) {
    list = gmark_allocator_calloc(&world->alloc, 1, sizeof *list);
    items = gmark_allocator_malloc(&world->alloc, (n ? n : 1) * sizeof *items);
    if (!list || !items) {
      result = GMARK_ANIM_OOM;
    }
  }
  if (result == GMARK_ANIM_OK) {
    const sort_ctx c = {iface};
    if (n > 1) {
      rec_sort(&c, recs, tmp, n);
    }
    for (size_t i = 0; i < n; i++) {
      items[i] = recs[i].info;
    }
    list->alloc = world->alloc;
    list->items = items;
    list->n = n;
    *out = list;
  }
  else {
    gmark_allocator_free(&world->alloc, list);
    gmark_allocator_free(&world->alloc, items);
  }
  gmark_allocator_free(&world->alloc, tmp);
  gmark_allocator_free(&world->alloc, recs);
  return result;
}

GMARK_Anim_Status gmark_anim_world_get_animations(GMARK_Anim_World * world, const void * element, const char * pseudo, size_t pseudo_length, bool subtree, GMARK_Anim_List ** out) {
  return collect(world, element, pseudo, pseudo_length, subtree, true, out);
}

GMARK_Anim_Status anim_world_composite_list(GMARK_Anim_World * world, GMARK_Anim_List ** out) {
  return collect(world, NULL, NULL, 0, false, false, out);
}

GMARK_Anim_Status gmark_anim_world_find(GMARK_Anim_World * world, GMARK_Anim_Kind kind, uint64_t id, bool * found, GMARK_Anim_Info * out) {
  if (!world || !found || !out) {
    return GMARK_ANIM_INVALID;
  }
  *found = false;
  GMARK_Anim_List * list = NULL;
  const GMARK_Anim_Status st = collect(world, NULL, NULL, 0, false, false, &list);
  if (st != GMARK_ANIM_OK) {
    return st;
  }
  for (size_t i = 0; i < gmark_anim_list_count(list) && !*found; i++) {
    GMARK_Anim_Info a;
    if (gmark_anim_list_at(list, i, &a) && a.kind == kind && a.id == id) {
      *out = a;
      *found = true;
    }
  }
  gmark_anim_list_free(list);
  return GMARK_ANIM_OK;
}

/* ---- the frame ---------------------------------------------------------------------------------------------------------------------------------- */

static GMARK_Anim_Event_Type map_type(GMARK_CSS_Transition_Event_Type t) {
  switch (t) {
    case GMARK_CSS_TRANSITION_EVENT_RUN:
      return GMARK_ANIM_EVENT_TRANSITIONRUN;
    case GMARK_CSS_TRANSITION_EVENT_START:
      return GMARK_ANIM_EVENT_TRANSITIONSTART;
    case GMARK_CSS_TRANSITION_EVENT_END:
      return GMARK_ANIM_EVENT_TRANSITIONEND;
    default:
      return GMARK_ANIM_EVENT_TRANSITIONCANCEL;
  }
}

/// What a control is the animation of, for the events it owes: the owning element of a CSS animation or transition, the effect's target of a script animation.
static void control_target(const control_t * c, const void ** element, const char ** pseudo, size_t * length) {
  if (c->kind == GMARK_ANIM_KIND_SCRIPT) {
    GMARK_CSS_String p = {"", 0};
    GMARK_Anim_Effect * e = gmark_anim_animation_effect(c->animation);
    *element = NULL;
    if (e) {
      (void)gmark_anim_effect_get_target(e, element, &p);
    }
    *pseudo = p.data;
    *length = p.length;
    return;
  }
  *element = c->element;
  *pseudo = c->pseudo;
  *length = c->pseudo_length;
}

GMARK_Anim_Status gmark_anim_world_update(GMARK_Anim_World * world, GMARK_Anim_Events ** out) {
  if (!world || !out) {
    return GMARK_ANIM_INVALID;
  }
  *out = NULL;
  /* the animations script made: "as soon as the animation is ready" is this frame (their pending play and pause tasks run), they are asked whether they finished, and the replaced ones are removed. The room
     for what these make is reserved first, so that a failure leaves them as they were. */
  {
    GMARK_Anim_Status rs = GMARK_ANIM_OK;
    for (size_t i = 0; i < world->ncontrols && rs == GMARK_ANIM_OK; i++) {
      if (world->controls[i].kind == GMARK_ANIM_KIND_SCRIPT) {
        rs = gmark_anim_animation_reserve_calls(world->controls[i].animation, 4);
      }
    }
    if (rs != GMARK_ANIM_OK) {
      return rs;
    }
    anim_script_collect(world);   /* what the binding released and nothing can see any more */
    const GMARK_Anim_Time now = anim_world_now(world);
    bool any = false;
    for (size_t i = 0; i < world->ncontrols; i++) {
      if (world->controls[i].kind == GMARK_ANIM_KIND_SCRIPT) {
        /* "Frame Calculation Details": the timelines update, then the start time of each animation attached to one is aligned, before the pending tasks run */
        (void)gmark_anim_animation_timeline_updated(world->controls[i].animation);
        (void)gmark_anim_animation_run_pending(world->controls[i].animation, now);
        (void)gmark_anim_animation_update_finished(world->controls[i].animation, now);
        any = true;
      }
    }
    if (any) {
      bool removed = false;
      rs = anim_script_remove_replaced(world, &removed);
      if (rs != GMARK_ANIM_OK) {
        return rs;
      }
      anim_world_touch(world);
    }
  }
  /* the transitions' frame moves their sets on, so it is made once: if the animations' cannot be made, its events wait in the world for the next call */
  if (!world->stash) {
    const GMARK_CSS_Status ts = gmark_cssom_transition_tracker_events(world->tracker, &world->stash);
    if (ts != GMARK_CSS_OK) {
      return ts == GMARK_CSS_E_OOM ? GMARK_ANIM_OOM : GMARK_ANIM_INVALID;
    }
  }
  if (!world->stash_animations) {
    const GMARK_CSS_Status as = css_tracker_animation_events(world->tracker, &world->stash_animations);
    if (as != GMARK_CSS_OK) {
      return as == GMARK_CSS_E_OOM ? GMARK_ANIM_OOM : GMARK_ANIM_INVALID;
    }
  }
  GMARK_Anim_Events * ae = world->stash_animations;
  GMARK_Anim_Events * all = NULL;
  GMARK_Anim_Status st = gmark_anim_events_new(&world->alloc, &all);
  const size_t nt = gmark_cssom_transition_events_count(world->stash), na = gmark_anim_events_count(ae);
  size_t np = 0;
  GMARK_Anim_Events * playback = NULL;
  if (st == GMARK_ANIM_OK) {
    size_t bytes = 0;
    for (size_t i = 0; i < nt; i++) {
      GMARK_CSSOM_Transition_Event e;
      if (gmark_cssom_transition_events_at(world->stash, i, &e)) {
        bytes += e.pseudo_element.length + e.event.property_name.length;
      }
    }
    for (size_t i = 0; i < na; i++) {
      GMARK_Anim_Event e;
      if (gmark_anim_events_at(ae, i, &e)) {
        bytes += e.pseudo_element.length + e.name.length;
      }
    }
    /* the playback events of the animations script has touched (finish, cancel): reserved with the rest, so that nothing below can fail */
    for (size_t i = 0; i < world->ncontrols; i++) {
      const size_t k = gmark_anim_animation_event_count(world->controls[i].animation);
      const void * el;
      const char * ps;
      size_t pl;
      control_target(&world->controls[i], &el, &ps, &pl);
      np += k;
      bytes += k * pl;
    }
    st = gmark_anim_events_reserve(all, nt + na + np, bytes);
    if (st == GMARK_ANIM_OK && np) {
      st = gmark_anim_events_new(&world->alloc, &playback);
      if (st == GMARK_ANIM_OK) {
        st = gmark_anim_events_reserve(playback, np, 0);
      }
    }
  }
  if (st != GMARK_ANIM_OK) {
    gmark_anim_events_free(all);
    gmark_anim_events_free(playback);
    return st;   /* both lists stay in the world: the next call reports them */
  }
  /* the transitions come first: "CSS Animations ... have a later composite order than CSS Transitions" */
  for (size_t i = 0; i < nt; i++) {
    GMARK_CSSOM_Transition_Event e;
    (void)gmark_cssom_transition_events_at(world->stash, i, &e);
    GMARK_Anim_Event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = map_type(e.event.type);
    ev.animation = e.event.transition;
    ev.element = e.element;
    ev.pseudo_element = e.pseudo_element;
    ev.name = e.event.property_name;
    ev.elapsed_time = e.event.elapsed_time;
    ev.scheduled_time = (GMARK_Anim_Time){true, e.event.scheduled_time_ms};
    (void)gmark_anim_events_append(all, &ev);
  }
  for (size_t i = 0; i < na; i++) {
    GMARK_Anim_Event ev;
    (void)gmark_anim_events_at(ae, i, &ev);
    (void)gmark_anim_events_append(all, &ev);
  }
  for (size_t i = 0; i < world->ncontrols; i++) {
    gmark_anim_events_clear(playback);
    (void)gmark_anim_animation_take_events(world->controls[i].animation, world->controls[i].id, playback);   /* the room is reserved */
    const void * el;
    const char * ps;
    size_t pl;
    control_target(&world->controls[i], &el, &ps, &pl);
    for (size_t k = 0; k < gmark_anim_events_count(playback); k++) {
      GMARK_Anim_Event ev;
      (void)gmark_anim_events_at(playback, k, &ev);
      ev.element = el;
      ev.pseudo_element = (GMARK_CSS_String){ps, pl};
      (void)gmark_anim_events_append(all, &ev);
    }
  }
  gmark_anim_events_free(playback);
  gmark_anim_events_sort(all);
  if (world->ncontrols) {
    css_tracker_touch(world->tracker);   /* the frame ran the tasks of the Animations and asked them whether they finished */
  }
  gmark_anim_events_free(world->stash_animations);
  world->stash_animations = NULL;
  gmark_cssom_transition_events_free(world->stash);
  world->stash = NULL;
  *out = all;
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_world_control(GMARK_Anim_World * world, GMARK_Anim_Kind kind, uint64_t id, GMARK_Anim_Animation ** out) {
  if (!world || !out) {
    return GMARK_ANIM_INVALID;
  }
  *out = NULL;
  if (kind != GMARK_ANIM_KIND_CSS_ANIMATION && kind != GMARK_ANIM_KIND_CSS_TRANSITION && kind != GMARK_ANIM_KIND_SCRIPT) {
    return GMARK_ANIM_INVALID;
  }
  for (size_t i = 0; i < world->ncontrols; i++) {
    if (world->controls[i].id == id && world->controls[i].kind == kind) {
      GMARK_Anim_Animation * a = world->controls[i].animation;
      if (kind != GMARK_ANIM_KIND_SCRIPT && !gmark_anim_animation_effect(a)) {
        /* a call that made the control and not its effect (out of memory) is finished by this one: an Animation the binding is given has the effect of the style (or none, once script set it so) */
        GMARK_Anim_Effect * view = NULL;
        const GMARK_Anim_Status st = gmark_anim_world_effect_of(world, a, &view);
        if (st != GMARK_ANIM_OK) {
          return st;
        }
      }
      *out = a;
      world->controls[i].released = false;   /* the binding holds the Animation again (a new wrapper): it is not released any more */
      return GMARK_ANIM_OK;
    }
  }
  if (kind == GMARK_ANIM_KIND_SCRIPT) {
    return GMARK_ANIM_INVALID;   /* a script animation is made by script, not found in the tracker */
  }
  if (world->ncontrols == world->capcontrols) {
    const size_t cap = world->capcontrols ? world->capcontrols * 2 : 8;
    control_t * bigger = gmark_allocator_realloc(&world->alloc, world->controls, cap * sizeof *bigger);
    if (!bigger) {
      return GMARK_ANIM_OOM;
    }
    world->controls = bigger;
    world->capcontrols = cap;
  }
  /* what the animation is the animation of is looked at and copied first, and the record is changed last, so that a failure leaves it as it was */
  const void * element = NULL;
  const char * pseudo = NULL;
  size_t plen = 0;
  const bool transition = kind == GMARK_ANIM_KIND_CSS_TRANSITION;
  /* an animation on a progress-based timeline (or with none) has an Animation from the start, which the tracker's record owns until a binding asks for it: it is that one, and not a new one, that the binding is given */
  GMARK_Anim_Animation * a = transition ? NULL : css_tracker_peek_animation(world->tracker, id);
  const bool from_set = a != NULL;
  GMARK_Anim_Status st = GMARK_ANIM_OK;
  if (!a) {
    st = gmark_anim_animation_new(&world->alloc, GMARK_ANIM_TIMELINE_DOCUMENT, &a);
  }
  if (st != GMARK_ANIM_OK) {
    return st;
  }
  const GMARK_CSS_Status fs = transition ? css_tracker_bind_transition(world->tracker, id, NULL, &element, &pseudo, &plen) : css_tracker_bind_animation(world->tracker, id, NULL, &element, &pseudo, &plen);
  if (fs != GMARK_CSS_OK) {
    if (!from_set) {
      gmark_anim_animation_free(a);
    }
    return GMARK_ANIM_INVALID;
  }
  char * copy = gmark_allocator_malloc(&world->alloc, plen + 1);
  if (!copy) {
    if (!from_set) {
      gmark_anim_animation_free(a);
    }
    return GMARK_ANIM_OOM;
  }
  if (plen) {
    memcpy(copy, pseudo, plen);
  }
  copy[plen] = '\0';
  /* the key the effects of the owning pseudo-element are compared by: the same as an effect's target has (a pseudo-element of one name and other arguments is another target) */
  char * key = NULL;
  size_t key_length = 0;
  bool valid = false;
  const GMARK_CSS_Status ks = plen ? css_pseudo_target(css_document_core(world->doc), &world->alloc, copy, plen, &key, &key_length, &valid) : GMARK_CSS_OK;
  if (ks == GMARK_CSS_OK && !key) {
    key = gmark_allocator_malloc(&world->alloc, 1);   /* the element ("", or a name the parser does not read as a pseudo-element: no effect target is it) */
    if (key) {
      key[0] = '\0';
    }
    key_length = 0;
  }
  if (ks != GMARK_CSS_OK || !key) {
    gmark_allocator_free(&world->alloc, key);
    gmark_allocator_free(&world->alloc, copy);
    if (!from_set) {
      gmark_anim_animation_free(a);
    }
    return GMARK_ANIM_OOM;
  }
  const GMARK_CSS_Status bs = transition ? css_tracker_bind_transition(world->tracker, id, a, &element, &pseudo, &plen) : css_tracker_bind_animation(world->tracker, id, from_set ? NULL : a, &element, &pseudo, &plen);
  if (bs != GMARK_CSS_OK || (from_set && !css_tracker_adopt_animation(world->tracker, id))) {
    gmark_allocator_free(&world->alloc, key);
    gmark_allocator_free(&world->alloc, copy);
    if (!from_set) {
      gmark_anim_animation_free(a);
    }
    return bs == GMARK_CSS_E_OOM ? GMARK_ANIM_OOM : GMARK_ANIM_INVALID;
  }
  control_t * c = &world->controls[world->ncontrols++];
  memset(c, 0, sizeof *c);
  c->animation = a;
  c->kind = kind;
  c->id = id;
  c->element = element;
  c->pseudo = copy;
  c->pseudo_length = plen;
  c->key = key;
  c->key_length = key_length;
  /* the effect of the style is made now, so that an Animation script holds has an effect to replace: `animation.effect = null` on a CSS animation that nothing has read the effect of must find one.
     The record of the tracker holds the Animation from the bind on and cannot be told to let go of it, so a failure here keeps the control: the call fails, and the next call for the animation makes the
     effect (the loop above) before it gives the Animation out. */
  GMARK_Anim_Effect * view = NULL;
  st = gmark_anim_world_effect_of(world, a, &view);
  if (st != GMARK_ANIM_OK) {
    return st;
  }
  *out = a;
  return GMARK_ANIM_OK;
}

size_t gmark_anim_world_control_count(const GMARK_Anim_World * world) {
  return world ? world->ncontrols : 0;
}

bool gmark_anim_world_control_at(const GMARK_Anim_World * world, size_t index, GMARK_Anim_Kind * kind, uint64_t * id, GMARK_Anim_Animation ** animation) {
  if (!world || index >= world->ncontrols || !id || !animation) {
    return false;
  }
  *id = world->controls[index].id;
  *animation = world->controls[index].animation;
  if (kind) {
    *kind = world->controls[index].kind;
  }
  return true;
}

GMARK_Anim_Status gmark_anim_world_touch(GMARK_Anim_World * world) {
  if (!world) {
    return GMARK_ANIM_INVALID;
  }
  css_tracker_touch(world->tracker);
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_world_checkpoint(GMARK_Anim_World * world) {
  if (!world) {
    return GMARK_ANIM_INVALID;
  }
  const GMARK_Anim_Time now = {true, css_tracker_time(world->tracker)};
  GMARK_Anim_Status result = GMARK_ANIM_OK;
  for (size_t i = 0; i < world->ncontrols; i++) {
    const GMARK_Anim_Status st = gmark_anim_animation_checkpoint(world->controls[i].animation, now);
    result = result == GMARK_ANIM_OK ? st : result;
  }
  if (world->ncontrols) {
    css_tracker_touch(world->tracker);
  }
  return result;
}
