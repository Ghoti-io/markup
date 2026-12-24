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
 * The CSS Animations of one element (animation/css_animations.h): the records that the style change events make, update and cancel, their snapshot as `CSSAnimation`, and the events of CSS
 * Animations 2, "Event dispatch". The arithmetic of time is the timing model of timing.h; nothing here reads a clock.
 *
 * The animations of a set are kept in the composite order of CSS Animations 2 ("sort A and B based on their position in the computed value of the 'animation-name' property"): every style change
 * event makes the array again, in the order of the list.
 */

#include <ghoti.io/markup/animation/css_animations.h>

#include <ghoti.io/markup/animation/animation.h>

#include <float.h>
#include <string.h>

#include "animation_internal.h"

/// The most cancelled animations a set holds for the next frame to report.
#define MAX_OWED 4096
/// The most animations of one element.
#define MAX_ANIMS 4096

/// What `animation-timeline` of an effect said, as far as it decides which timeline the animation is on (a change of it is a change of timeline).
typedef struct {
  GMARK_CSS_Anim_Timeline_Kind kind;
  char * name;                        ///< A NAMED timeline's `<dashed-ident>` (owned).
  size_t lname;
  GMARK_CSS_Anim_Scroller scroller;
  GMARK_CSS_Anim_Axis axis;
  GMARK_CSS_Anim_Inset inset_start, inset_end;
} tspec_t;

typedef struct {
  uint64_t id;
  char * name;
  size_t lname;
  size_t order;                       ///< Its place in the `animation-name` list.
  GMARK_CSS_Anim_Composite composite; ///< `animation-composition` of its place in the list, which `effect.composite` shows.
  GMARK_Anim_Effect_Timing timing;    ///< `timing.easing` is `easing`.
  GMARK_CSS_Easing * easing;          ///< Owned.
  char * etext;                       ///< The easing, serialized (owned).
  size_t letext;
  unsigned locked;                    ///< The timing members `updateTiming()` took over (GMARK_ANIM_TIMING_*).
  bool css_paused;                    ///< `animation-play-state` as the last style change event said.
  double event_time;                  ///< The time of the style change event that last played or paused it.
  bool start_valid;
  double start_time;
  bool hold_valid;
  double hold_time;
  uint8_t pending;                    ///< 0: none, 1: a play task, 2: a pause task.
  GMARK_Anim_Phase phase;             ///< The phase the last frame left it in (idle until a frame sees it).
  double iteration;                   ///< The current iteration of the last frame, when its phase was active.
  GMARK_Anim_Animation * m;           ///< Borrowed: the Animation that holds its timing state once script has touched it (gmark_anim_css_set_bind()); NULL before. The owner of the set owns it.
  double active_both;                 ///< The active time with a fill of both at the last frame that saw a current time (what an animationcancel reports when the animation is cancelled by script and no moment of the cancellation is known).
  uint32_t css_task_gen;              ///< The ready generation of the Animation when the style change event made that task: a task of a later generation is script's.
  bool replaced;                      ///< Script replaced the effect of the Animation (gmark_anim_css_set_replace()): the timing is the Animation's, and the style's timing properties and `@keyframes` are not reflected.
  bool has_effect;                    ///< When `replaced`: the Animation has an effect (it does not when script set it to null: CSS Animations 2, "A CSS Animation that does not have an associated effect ...").
  bool css_task;                      ///< The pending task is one a style change event made, which is ready at the time of that event (an adopted animation's own tasks are ready at the frame).
  bool progress;                      ///< The animation is on a progress-based timeline or has none (`animation-timeline` other than `auto`): an Animation (`m`) holds its timing state from the start, and `ts`, `tl`, `rs` and `re` are its timeline.
  bool m_owned;                       ///< The set made `m` and owns it, until the world asks for it (gmark_anim_css_set_adopt()).
  tspec_t ts;                         ///< What `animation-timeline` says.
  GMARK_Anim_Timeline * tl;           ///< Owned: the timeline as it was measured at the last update (NULL for no timeline). `m` is attached to this object, whose address is the identity of `animation.timeline`.
  GMARK_Anim_Range_Offset rs, re;     ///< `animation-range-start` and `-end` as `m` has them.
} ca_t;

/// The timing of the effect of an animation: the record's, or, once script replaced the effect, the Animation's (script may change it: `updateTiming()` of the new effect goes to the Animation).
static GMARK_Anim_Effect_Timing ca_timing(const ca_t * c) {
  GMARK_Anim_Effect_Timing t = c->timing;
  if (c->replaced && c->m && c->has_effect && gmark_anim_animation_get_timing(c->m, &t) == GMARK_ANIM_OK) {
    t.easing = c->easing;
  }
  return t;
}

/// The timing the animation plays with, as the phases and the events read it: the timing of `ca_timing()` under the document timeline, and under a progress-based timeline the one "normalize specified timing"
/// makes of it for the attachment range (Web Animations 2), in the timeline's percent.
static GMARK_Anim_Effect_Timing ca_used(const ca_t * c) {
  GMARK_Anim_Effect_Timing t = ca_timing(c);
  GMARK_Anim_Effect_Timing used;
  if (c->progress && c->m && gmark_anim_animation_used_timing(c->m, &used) == GMARK_ANIM_OK) {
    used.easing = t.easing;
    return used;
  }
  return t;
}

/// A cancelled animation and what its `animationcancel` owes.
typedef struct {
  char * name;
  size_t lname;
  uint64_t id;
  double elapsed_ms;                  ///< "The active time of the animation at the moment it was cancelled calculated using a fill mode of both".
  double at;                          ///< The moment of the cancellation: its scheduled event time.
} gone_t;

struct GMARK_Anim_Css_Set {
  GMARK_Allocator alloc;
  double now;                         ///< The time of the last style change event, frame or binding: what a change made with no time of its own (updateTiming()) is made at.
  ca_t * a;
  size_t n;
  gone_t * gone;
  size_t ngone, capgone;
  uint64_t version;
  uint64_t next_id;
  uint64_t lost;
  void *rplan, *rtaken, *rnext;       ///< The scratch arrays of the next update, made ahead of it (gmark_anim_css_set_reserve()), for `rne` effects and `rn` animations.
  size_t rne, rn;
  GMARK_Anim_Css_Measure measure;     ///< Where the timelines are measured (gmark_anim_css_set_host()), or NULL.
  void * measure_user;
  struct {
    uint64_t id;
    GMARK_Anim_Timeline tl;
  } * meas;                           ///< What gmark_anim_css_set_measure() measured, for the frame (or gmark_anim_css_set_apply_timelines()) to apply.
  size_t nmeas, capmeas;
};

enum { PENDING_NONE = 0, PENDING_PLAY = 1, PENDING_PAUSE = 2 };

static void reserved_free(GMARK_Anim_Css_Set * s);

/* ---- the owned parts ---------------------------------------------------------------------------------------------------------------------------- */

static char * dupn(const GMARK_Allocator * a, const char * s, size_t n) {
  char * d = gmark_allocator_malloc((GMARK_Allocator *)a, n + 1);
  if (d) {
    if (n) {
      memcpy(d, s, n);
    }
    d[n] = '\0';
  }
  return d;
}

static GMARK_CSS_Easing * easing_clone(const GMARK_Allocator * a, const GMARK_CSS_Easing * src) {
  GMARK_CSS_Easing * e = gmark_allocator_malloc((GMARK_Allocator *)a, sizeof *e);
  if (!e) {
    return NULL;
  }
  *e = *src;
  e->allocator_ = *a;
  e->points = NULL;
  if (src->point_count) {
    e->points = gmark_allocator_malloc((GMARK_Allocator *)a, src->point_count * sizeof *e->points);
    if (!e->points) {
      gmark_allocator_free((GMARK_Allocator *)a, e);
      return NULL;
    }
    memcpy(e->points, src->points, src->point_count * sizeof *e->points);
  }
  return e;
}

/// Whether two easings of one serialization have the same numbers too: the serialization does not have every digit.
static bool easing_same_numbers(const GMARK_CSS_Easing * a, const GMARK_CSS_Easing * b) {
  if (!a || !b || a->kind != b->kind) {
    return true;
  }
  if (a->kind == GMARK_CSS_EASING_CUBIC_BEZIER) {
    return a->x1 == b->x1 && a->y1 == b->y1 && a->x2 == b->x2 && a->y2 == b->y2;
  }
  bool same = a->point_count == b->point_count;
  for (size_t i = 0; same && i < a->point_count; i++) {
    same = a->points[i].input == b->points[i].input && a->points[i].output == b->points[i].output;
  }
  return same;
}

/// The serialization of an easing (`linear` for none), owned.
static char * easing_text(const GMARK_Allocator * a, const GMARK_CSS_Easing * e, size_t * length) {
  if (!e) {
    *length = 6;
    return dupn(a, "linear", 6);
  }
  char * text = NULL;
  size_t n = 0;
  if (gmark_css_easing_serialize_buffer(e, a, &text, &n) != GMARK_CSS_OK) {
    return NULL;
  }
  char * mine = dupn(a, text, n);
  gmark_allocator_free((GMARK_Allocator *)a, text);
  *length = n;
  return mine;
}

static void ca_release(const GMARK_Allocator * a, ca_t * c) {
  if (c->m && c->m_owned) {
    gmark_anim_animation_free(c->m);   /* before the timeline it is attached to */
  }
  gmark_allocator_free((GMARK_Allocator *)a, c->tl);
  gmark_allocator_free((GMARK_Allocator *)a, c->ts.name);
  gmark_allocator_free((GMARK_Allocator *)a, c->name);
  gmark_css_easing_free(c->easing);
  gmark_allocator_free((GMARK_Allocator *)a, c->etext);
  memset(c, 0, sizeof *c);
}

static void gone_free(const GMARK_Allocator * a, gone_t * g) {
  gmark_allocator_free((GMARK_Allocator *)a, g->name);
  memset(g, 0, sizeof *g);
}

GMARK_CSS_Status gmark_anim_css_set_new(const GMARK_Allocator * allocator, GMARK_Anim_Css_Set ** out) {
  if (!out) {
    return GMARK_CSS_E_INVALID;
  }
  *out = NULL;
  GMARK_Allocator a = allocator ? *allocator : *gmark_allocator_default();
  GMARK_Anim_Css_Set * s = gmark_allocator_calloc(&a, 1, sizeof *s);
  if (!s) {
    return GMARK_CSS_E_OOM;
  }
  s->alloc = a;
  *out = s;
  return GMARK_CSS_OK;
}

void gmark_anim_css_set_clear(GMARK_Anim_Css_Set * s) {
  if (!s) {
    return;
  }
  for (size_t i = 0; i < s->n; i++) {
    ca_release(&s->alloc, &s->a[i]);
  }
  for (size_t i = 0; i < s->ngone; i++) {
    gone_free(&s->alloc, &s->gone[i]);
  }
  if (s->n || s->ngone) {
    s->version++;
  }
  s->n = 0;
  s->ngone = 0;
}

void gmark_anim_css_set_free(GMARK_Anim_Css_Set * s) {
  if (!s) {
    return;
  }
  gmark_anim_css_set_clear(s);
  reserved_free(s);
  GMARK_Allocator a = s->alloc;
  gmark_allocator_free(&a, s->meas);
  gmark_allocator_free(&a, s->a);
  gmark_allocator_free(&a, s->gone);
  gmark_allocator_free(&a, s);
}

uint64_t gmark_anim_css_set_version(const GMARK_Anim_Css_Set * s) {
  return s ? s->version : 0;
}

uint64_t gmark_anim_css_set_last_id(const GMARK_Anim_Css_Set * s) {
  return s ? s->next_id : 0;
}

void gmark_anim_css_set_start_ids_after(GMARK_Anim_Css_Set * s, uint64_t id) {
  if (s && s->next_id < id) {
    s->next_id = id;
  }
}

size_t gmark_anim_css_set_count(const GMARK_Anim_Css_Set * s) {
  return s ? s->n : 0;
}

uint64_t gmark_anim_css_set_events_lost(const GMARK_Anim_Css_Set * s) {
  return s ? s->lost : 0;
}

/* ---- the clock of one animation ----------------------------------------------------------------------------------------------------------------- */

/// "The current time of an animation": the held time, or the time since the start time, or unresolved.
static GMARK_Anim_Time current_of(const ca_t * c, double now) {
  if (c->hold_valid) {
    return (GMARK_Anim_Time){true, c->hold_time};
  }
  if (c->start_valid) {
    return (GMARK_Anim_Time){true, now - c->start_time};
  }
  return (GMARK_Anim_Time){false, 0.0};
}

/// The current time of an animation at a time: the Animation's when script has touched it, else the record's own.
static GMARK_Anim_Time cur_of(const ca_t * c, double now) {
  if (c->m) {
    GMARK_Anim_Animation_State ms;
    (void)gmark_anim_animation_state(c->m, (GMARK_Anim_Time){true, now}, &ms);
    return ms.current_time;
  }
  return current_of(c, now);
}

/// The playback rate that decides the direction of the phases.
static double rate_of(const ca_t * c) {
  if (c->m) {
    GMARK_Anim_Animation_State ms;
    (void)gmark_anim_animation_state(c->m, (GMARK_Anim_Time){true, 0.0}, &ms);
    return ms.playback_rate;
  }
  return 1.0;
}

static double infinity(void) {
  volatile double zero = 0.0;
  return 1.0 / zero;
}

/* ---- the style change event --------------------------------------------------------------------------------------------------------------------- */

static GMARK_Anim_Fill fill_of(GMARK_CSS_Anim_Fill f) {
  switch (f) {
    case GMARK_CSS_ANIM_FILL_FORWARDS:
      return GMARK_ANIM_FILL_FORWARDS;
    case GMARK_CSS_ANIM_FILL_BACKWARDS:
      return GMARK_ANIM_FILL_BACKWARDS;
    case GMARK_CSS_ANIM_FILL_BOTH:
      return GMARK_ANIM_FILL_BOTH;
    default:
      return GMARK_ANIM_FILL_NONE;
  }
}

static GMARK_Anim_Direction direction_of(GMARK_CSS_Anim_Direction d) {
  switch (d) {
    case GMARK_CSS_ANIM_DIRECTION_REVERSE:
      return GMARK_ANIM_DIRECTION_REVERSE;
    case GMARK_CSS_ANIM_DIRECTION_ALTERNATE:
      return GMARK_ANIM_DIRECTION_ALTERNATE;
    case GMARK_CSS_ANIM_DIRECTION_ALTERNATE_REVERSE:
      return GMARK_ANIM_DIRECTION_ALTERNATE_REVERSE;
    default:
      return GMARK_ANIM_DIRECTION_NORMAL;
  }
}

/// The timing the `animation-*` properties give an effect, over the members that `updateTiming()` has not taken over (`base` is what the animation had).
static GMARK_Anim_Effect_Timing timing_from(const GMARK_CSS_Anim_Effect * e, const GMARK_Anim_Effect_Timing * base, unsigned locked) {
  GMARK_Anim_Effect_Timing t = *base;
  if (!(locked & GMARK_ANIM_TIMING_DELAY)) {
    t.delay = e->delay_start_ms;
  }
  if (!(locked & GMARK_ANIM_TIMING_END_DELAY)) {
    t.end_delay = e->delay_end_ms;
  }
  if (!(locked & GMARK_ANIM_TIMING_FILL)) {
    t.fill = fill_of(e->fill);
  }
  if (!(locked & GMARK_ANIM_TIMING_ITERATIONS)) {
    t.iterations = e->infinite ? infinity() : e->iteration_count;
  }
  if (!(locked & GMARK_ANIM_TIMING_DURATION)) {
    t.duration_auto = e->duration_auto;
    t.duration = e->duration_auto ? 0.0 : e->duration_ms;
  }
  if (!(locked & GMARK_ANIM_TIMING_DIRECTION)) {
    t.direction = direction_of(e->direction);
  }
  return t;
}

static bool name_is(const char * a, size_t al, const GMARK_CSS_String * b) {
  return al == b->length && (al == 0 || memcmp(a, b->data, al) == 0);
}

static bool timing_equal(const GMARK_Anim_Effect_Timing * a, const GMARK_Anim_Effect_Timing * b) {
  return a->delay == b->delay && a->end_delay == b->end_delay && a->fill == b->fill && a->iteration_start == b->iteration_start && a->iterations == b->iterations &&
      a->duration_auto == b->duration_auto && a->duration == b->duration && a->direction == b->direction;
}

/// Room for `more` cancelled animations, so that moving them cannot fail: the room is made first and the oldest are dropped (and counted) after, so that a failure changes nothing.
static GMARK_CSS_Status gone_reserve(GMARK_Anim_Css_Set * s, size_t more) {
  const size_t want = s->ngone + more > MAX_OWED ? MAX_OWED : s->ngone + more;
  if (want > s->capgone) {
    size_t cap = s->capgone ? s->capgone : 4;
    while (cap < want) {
      cap *= 2;
    }
    gone_t * bigger = gmark_allocator_realloc(&s->alloc, s->gone, cap * sizeof *bigger);
    if (!bigger) {
      return GMARK_CSS_E_OOM;
    }
    s->gone = bigger;
    s->capgone = cap;
  }
  while (s->ngone + more > MAX_OWED && s->ngone > 0) {
    gone_free(&s->alloc, &s->gone[0]);
    memmove(&s->gone[0], &s->gone[1], (s->ngone - 1) * sizeof *s->gone);
    s->ngone--;
    s->lost++;
  }
  return GMARK_CSS_OK;
}

/// "The active time of the animation at the moment it was cancelled calculated using a fill mode of both", in ms, for an animation whose current time is `cur`.
static double active_time_both_at(const ca_t * c, GMARK_Anim_Time cur) {
  GMARK_Anim_Effect_Timing t = ca_used(c);
  t.fill = GMARK_ANIM_FILL_BOTH;
  GMARK_Anim_Computed_Timing ct;
  if (gmark_anim_computed_timing(&t, cur, rate_of(c), false, &ct) != GMARK_ANIM_OK || !ct.in_effect) {
    return 0.0;
  }
  return ct.active_time;
}

/// The same at the time `now` of the timeline; for an Animation script made idle, at the current time it had then (it has none now).
static double active_time_both(const ca_t * c, double now) {
  GMARK_Anim_Time cur = cur_of(c, now);
  GMARK_Anim_Time idle_from;
  if (!cur.resolved && c->m && gmark_anim_animation_idle_from(c->m, &idle_from)) {
    cur = idle_from;
  }
  return active_time_both_at(c, cur);
}

/// Whether an animation that is cancelled owes an `animationcancel`: "not idle and not after -> idle".
static bool owes_cancel(const ca_t * c) {
  return c->phase != GMARK_ANIM_PHASE_IDLE && c->phase != GMARK_ANIM_PHASE_AFTER;
}

/// A planned animation: the record it will be, the index of the animation it updates (or none), and which of its owned parts are new (a failure frees those, a success the old ones).
typedef struct {
  ca_t c;
  size_t from;
  bool fresh_easing, fresh_name, changed;
  int machine_op;                     ///< An adopted animation: 1 pause, 2 play again (animation-play-state changed).
  bool timing_changed;
  int tl_op;                          ///< What the commit does to an Animation that already is: TL_*.
  GMARK_Anim_Timeline * fresh_tl;     ///< A timeline measured for this animation (it is `c.tl`): freed by a failure, kept by a success.
  char * fresh_tname;                 ///< The same for the name of a NAMED timeline (`c.ts.name`).
  GMARK_Anim_Animation * fresh_m;     ///< An Animation made for this animation (it is `c.m`): freed by a failure.
} plan_t;

enum { TL_NONE_OP = 0, TL_ATTACH, TL_NO_TIMELINE, TL_DOCUMENT, TL_RANGE };

static void plan_discard(const GMARK_Allocator * a, plan_t * p, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (p[i].fresh_m) {
      gmark_anim_animation_free(p[i].fresh_m);   /* before the timeline it is attached to */
    }
    gmark_allocator_free((GMARK_Allocator *)a, p[i].fresh_tl);
    gmark_allocator_free((GMARK_Allocator *)a, p[i].fresh_tname);
    if (p[i].fresh_easing) {
      gmark_css_easing_free(p[i].c.easing);
      gmark_allocator_free((GMARK_Allocator *)a, p[i].c.etext);
    }
    if (p[i].fresh_name) {
      gmark_allocator_free((GMARK_Allocator *)a, p[i].c.name);
    }
  }
}

/// Give a planned animation the easing of an effect, if it differs from the one it has (or it has none): a clone and its text, both new.
static GMARK_CSS_Status plan_easing(const GMARK_Allocator * a, plan_t * p, const GMARK_CSS_Easing * easing, bool have) {
  size_t len = 0;
  char * text = easing_text(a, easing, &len);
  if (!text) {
    return GMARK_CSS_E_OOM;
  }
  if (have && len == p->c.letext && memcmp(text, p->c.etext, len) == 0 && easing_same_numbers(easing, p->c.easing)) {
    gmark_allocator_free((GMARK_Allocator *)a, text);
    return GMARK_CSS_OK;
  }
  GMARK_CSS_Easing * clone = easing ? easing_clone(a, easing) : NULL;
  if (easing && !clone) {
    gmark_allocator_free((GMARK_Allocator *)a, text);
    return GMARK_CSS_E_OOM;
  }
  p->c.easing = clone;
  p->c.etext = text;
  p->c.letext = len;
  p->fresh_easing = true;
  p->changed = true;
  return GMARK_CSS_OK;
}

/* ---- the animations on a progress-based timeline ------------------------------------------------------------------------------------------------- */

static GMARK_Anim_Range_Offset range_of(const GMARK_CSS_Anim_Range * r) {
  /* the enums of the named ranges of the style and of the model are in one order */
  return (GMARK_Anim_Range_Offset){r->normal, (GMARK_Anim_Range_Name)r->name, r->percent, r->px};
}

static bool range_equal(const GMARK_Anim_Range_Offset * a, const GMARK_Anim_Range_Offset * b) {
  return a->normal == b->normal && a->name == b->name && a->percent == b->percent && a->length == b->length;
}

static bool inset_equal(const GMARK_CSS_Anim_Inset * a, const GMARK_CSS_Anim_Inset * b) {
  return a->is_auto == b->is_auto && (a->is_auto || (a->percent == b->percent && a->px == b->px));
}

/// Whether the timeline an effect asks for is the one the animation has: a scroll timeline of the same scroller and axis, a view timeline of the same axis and insets, the same name, none.
static bool tspec_matches(const tspec_t * t, const GMARK_CSS_Anim_Effect * e) {
  if (t->kind != e->timeline_kind) {
    return false;
  }
  switch (e->timeline_kind) {
    case GMARK_CSS_ANIM_TIMELINE_NAMED:
      return t->lname == e->timeline_name.length && (t->lname == 0 || memcmp(t->name, e->timeline_name.data, t->lname) == 0);
    case GMARK_CSS_ANIM_TIMELINE_SCROLL:
      return t->scroller == e->scroller && t->axis == e->axis;
    case GMARK_CSS_ANIM_TIMELINE_VIEW:
      return t->axis == e->axis && inset_equal(&t->inset_start, &e->inset_start) && inset_equal(&t->inset_end, &e->inset_end);
    default:
      return true;
  }
}

/// The timeline of an effect that has none that can be read: one that cannot scroll, which has no current time ("inactive").
static void inactive_timeline(const GMARK_CSS_Anim_Effect * e, GMARK_Anim_Timeline * out) {
  memset(out, 0, sizeof *out);
  out->kind = e->timeline_kind == GMARK_CSS_ANIM_TIMELINE_VIEW ? GMARK_ANIM_TIMELINE_VIEW : GMARK_ANIM_TIMELINE_SCROLL;
  out->axis = (GMARK_Anim_Axis)e->axis;
}

/// The timeline an effect is on, measured by the host: `out` is a timeline that cannot scroll when the host has none for it.
static GMARK_CSS_Status measure_effect(const GMARK_Anim_Css_Set * s, const GMARK_CSS_Anim_Effect * e, GMARK_Anim_Timeline * out) {
  inactive_timeline(e, out);
  if (!s->measure) {
    return GMARK_CSS_OK;
  }
  GMARK_Anim_Timeline m;
  memset(&m, 0, sizeof m);
  bool known = false;
  const GMARK_CSS_Status st = s->measure(s->measure_user, e, &m, &known);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (known && (m.kind == GMARK_ANIM_TIMELINE_SCROLL || m.kind == GMARK_ANIM_TIMELINE_VIEW)) {
    *out = m;
  }
  return GMARK_CSS_OK;
}

static GMARK_CSS_Status anim_status(GMARK_Anim_Status st) {
  return st == GMARK_ANIM_OK ? GMARK_CSS_OK : (st == GMARK_ANIM_OOM ? GMARK_CSS_E_OOM : GMARK_CSS_E_INVALID);
}

/// Make the Animation of an animation that is on a progress-based timeline or has none: the effect's timing, and then either what a new animation does ("play an animation" with auto-rewind false, or "pause an
/// animation" for `animation-play-state: paused`: the start time waits for the first frame to align it with the range) or, for one that had its state in the record, that state restored and the timeline set.
static GMARK_CSS_Status make_progress_animation(const GMARK_Allocator * al, const ca_t * c, bool paused, bool from_state, double time_ms, GMARK_Anim_Animation ** out) {
  *out = NULL;
  const GMARK_Anim_Time at = {true, time_ms};
  GMARK_Anim_Animation * m = NULL;
  GMARK_Anim_Status st = gmark_anim_animation_new(al, from_state ? GMARK_ANIM_TIMELINE_DOCUMENT : GMARK_ANIM_TIMELINE_NONE, &m);
  if (st != GMARK_ANIM_OK) {
    return anim_status(st);
  }
  st = gmark_anim_animation_reserve_calls(m, 6);
  if (st == GMARK_ANIM_OK) {
    st = gmark_anim_animation_set_effect(m, &c->timing, at);
  }
  if (st == GMARK_ANIM_OK && from_state) {
    GMARK_Anim_Restore r;
    memset(&r, 0, sizeof r);
    r.hold_time = (GMARK_Anim_Time){c->hold_valid, c->hold_valid ? c->hold_time : 0.0};
    r.start_time = (GMARK_Anim_Time){c->start_valid, c->start_valid ? c->start_time : 0.0};
    r.pending_play = c->pending == PENDING_PLAY;
    r.pending_pause = c->pending == PENDING_PAUSE;
    st = gmark_anim_animation_restore(m, &r, at);
  }
  if (st == GMARK_ANIM_OK && c->tl) {
    st = gmark_anim_animation_attach_timeline(m, c->tl, &c->rs, &c->re, at);
  }
  else if (st == GMARK_ANIM_OK && from_state) {
    st = gmark_anim_animation_detach_timeline(m, GMARK_ANIM_TIMELINE_NONE, at);
  }
  if (st == GMARK_ANIM_OK && !from_state) {
    st = paused ? gmark_anim_animation_css_pause(m, at) : gmark_anim_animation_play_from(m, at);
    if (st == GMARK_ANIM_INVALID_STATE) {
      st = GMARK_ANIM_OK;   /* the play or the pause that the state of an animation that has nothing yet refuses is not one an animation of the style makes */
    }
  }
  if (st != GMARK_ANIM_OK) {
    gmark_anim_animation_free(m);
    return anim_status(st);
  }
  *out = m;
  return GMARK_CSS_OK;
}

/// Plan the timeline of an animation: the planned record `p` for effect `e`, made from `old` (NULL for an animation that is new). `want` is whether the effect is on a progress-based timeline or has none.
static GMARK_CSS_Status plan_progress(const GMARK_Anim_Css_Set * s, const GMARK_Allocator * al, plan_t * p, const ca_t * old, const GMARK_CSS_Anim_Effect * e, bool want, double time_ms) {
  if (!want) {
    if (old && old->progress) {
      /* back to the document timeline: the Animation stays and holds the animation's state; the timeline the record had is freed with the old record */
      p->tl_op = TL_DOCUMENT;
      p->c.progress = false;
      p->c.tl = NULL;
      memset(&p->c.ts, 0, sizeof p->c.ts);
    }
    return GMARK_CSS_OK;
  }
  const GMARK_Anim_Range_Offset rs = range_of(&e->range_start), re = range_of(&e->range_end);
  p->c.progress = true;
  if (old && old->progress && old->m && tspec_matches(&old->ts, e)) {
    /* the same timeline: a change of `animation-range` changes the range, and the measure of the timeline is read again at the frame */
    if (!range_equal(&old->rs, &rs) || !range_equal(&old->re, &re)) {
      p->tl_op = TL_RANGE;
      p->c.rs = rs;
      p->c.re = re;
    }
    return GMARK_CSS_OK;
  }
  /* a timeline that is new to the animation: measured now, and the name it has */
  GMARK_Anim_Timeline mt;
  const bool timed = e->timeline_kind != GMARK_CSS_ANIM_TIMELINE_NONE;
  GMARK_CSS_Status st = timed ? measure_effect(s, e, &mt) : GMARK_CSS_OK;
  if (st != GMARK_CSS_OK) {
    return st;
  }
  p->c.ts = (tspec_t){e->timeline_kind, NULL, 0, e->scroller, e->axis, e->inset_start, e->inset_end};
  if (e->timeline_kind == GMARK_CSS_ANIM_TIMELINE_NAMED) {
    p->fresh_tname = dupn(al, e->timeline_name.data, e->timeline_name.length);
    if (!p->fresh_tname) {
      return GMARK_CSS_E_OOM;
    }
    p->c.ts.name = p->fresh_tname;
    p->c.ts.lname = e->timeline_name.length;
  }
  p->c.tl = NULL;
  if (timed) {
    p->fresh_tl = gmark_allocator_malloc((GMARK_Allocator *)al, sizeof *p->fresh_tl);
    if (!p->fresh_tl) {
      return GMARK_CSS_E_OOM;
    }
    *p->fresh_tl = mt;
    p->c.tl = p->fresh_tl;
  }
  p->c.rs = rs;
  p->c.re = re;
  if (old && old->m) {
    /* an Animation exists (script has one, or it was on another timeline): "set the timeline of an animation", at the commit */
    p->tl_op = timed ? TL_ATTACH : TL_NO_TIMELINE;
    return GMARK_CSS_OK;
  }
  /* the Animation is made now, on its own, so that a failure to make it changes nothing */
  const bool fresh_state = !old || old->progress;   /* an animation that lost its Animation (a failed detach) starts again */
  st = make_progress_animation(al, &p->c, e->paused, !fresh_state, time_ms, &p->fresh_m);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  p->c.m = p->fresh_m;
  p->c.m_owned = true;
  if (fresh_state) {
    GMARK_Anim_Animation_State ms;
    (void)gmark_anim_animation_state(p->c.m, (GMARK_Anim_Time){true, time_ms}, &ms);
    p->c.css_task = ms.pending;
    p->c.css_task_gen = ms.ready_generation;
    p->c.pending = PENDING_NONE;
    p->c.hold_valid = p->c.start_valid = false;
  }
  return GMARK_CSS_OK;
}

static void reserved_free(GMARK_Anim_Css_Set * s) {
  GMARK_Allocator a = s->alloc;
  gmark_allocator_free(&a, s->rplan);
  gmark_allocator_free(&a, s->rtaken);
  gmark_allocator_free(&a, s->rnext);
  s->rplan = s->rtaken = s->rnext = NULL;
}

GMARK_CSS_Status gmark_anim_css_set_reserve(GMARK_Anim_Css_Set * s, const GMARK_CSS_Anim_List * list) {
  if (!s) {
    return GMARK_CSS_E_INVALID;
  }
  const size_t ne = gmark_css_anim_list_count(list);
  if (s->rplan && s->rne == ne && s->rn == s->n) {
    return GMARK_CSS_OK;
  }
  reserved_free(s);
  GMARK_Allocator * al = &s->alloc;
  s->rplan = gmark_allocator_calloc(al, ne ? ne : 1, sizeof(plan_t));
  s->rtaken = gmark_allocator_calloc(al, s->n ? s->n : 1, sizeof(bool));
  s->rnext = gmark_allocator_calloc(al, ne ? ne : 1, sizeof(ca_t));
  if (!s->rplan || !s->rtaken || !s->rnext) {
    reserved_free(s);
    return GMARK_CSS_E_OOM;
  }
  s->rne = ne;
  s->rn = s->n;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_anim_css_set_update(GMARK_Anim_Css_Set * s, const GMARK_CSS_Anim_List * list, const GMARK_CSS_Atrule_Set * keyframes, double time_ms, GMARK_Anim_Css_Update * out) {
  if (!s || time_ms != time_ms) {
    return GMARK_CSS_E_INVALID;
  }
  if (out) {
    memset(out, 0, sizeof *out);
  }
  const GMARK_Allocator * al = &s->alloc;
  const size_t ne = gmark_css_anim_list_count(list);
  plan_t * plan = NULL;
  bool * taken = NULL;
  ca_t * next = NULL;
  if (s->rplan && s->rne == ne && s->rn == s->n) {
    /* the arrays gmark_anim_css_set_reserve() made for this update: it has not to allocate them */
    plan = s->rplan;
    taken = s->rtaken;
    next = s->rnext;
    s->rplan = s->rtaken = s->rnext = NULL;
  }
  else {
    plan = gmark_allocator_calloc((GMARK_Allocator *)al, ne ? ne : 1, sizeof *plan);
    taken = gmark_allocator_calloc((GMARK_Allocator *)al, s->n ? s->n : 1, sizeof *taken);
    next = gmark_allocator_calloc((GMARK_Allocator *)al, ne ? ne : 1, sizeof *next);
  }
  GMARK_CSS_Status st = plan && taken && next ? GMARK_CSS_OK : GMARK_CSS_E_OOM;
  size_t np = 0, started = 0, updated = 0, cancelled = 0, owed = 0;
  for (size_t i = 0; i < ne && st == GMARK_CSS_OK && np < MAX_ANIMS; i++) {
    GMARK_CSS_Anim_Effect e;
    memset(&e, 0, sizeof e);
    if (!gmark_css_anim_list_at(list, i, &e)) {
      continue;
    }
    const bool want = !e.timeline_auto;   /* on a progress-based timeline, or on none */
    if (!keyframes || !gmark_css_atrule_set_keyframes(keyframes, e.name.data, e.name.length)) {
      continue;   /* "If there is no @keyframes at-rule with <keyframes-name> matching name ... no animation is generated, and any existing animation matching name is canceled" */
    }
    /* the n-th effect of a name is the n-th animation of it */
    size_t occurrence = 0;
    for (size_t k = 0; k < np; k++) {
      if (name_is(plan[k].c.name, plan[k].c.lname, &e.name)) {
        occurrence++;
      }
    }
    size_t found = (size_t)-1, seen = 0;
    for (size_t k = 0; k < s->n; k++) {
      if (name_is(s->a[k].name, s->a[k].lname, &e.name)) {
        if (seen == occurrence) {
          found = k;
          break;
        }
        seen++;
      }
    }
    plan_t * p = &plan[np];
    p->from = found;
    if (found != (size_t)-1) {
      const ca_t * old = &s->a[found];
      taken[found] = true;
      p->c = *old;
      p->c.timing = timing_from(&e, &old->timing, old->locked);
      p->c.composite = e.composite;
      if (!(old->locked & GMARK_ANIM_TIMING_EASING)) {
        st = plan_easing(al, p, e.easing, true);
      }
      p->c.timing.easing = p->c.easing;
      p->timing_changed = !timing_equal(&p->c.timing, &old->timing);
      p->changed = p->changed || p->timing_changed || p->c.order != e.index;
      p->c.order = e.index;
      if (e.paused != old->css_paused && old->m) {
        /* an animation script has touched: the Animation does what the property says (applied at the commit), unless script has played or paused it since ("After a successful call to
           play() or pause() on a CSSAnimation, any subsequent change to the animation-play-state will no longer cause the CSSAnimation to be played or paused") */
        GMARK_Anim_Animation_State ms;
        (void)gmark_anim_animation_state(old->m, (GMARK_Anim_Time){true, time_ms}, &ms);
        p->changed = true;
        p->c.css_paused = e.paused;
        p->c.event_time = time_ms;
        p->machine_op = ms.play_state_override ? 0 : (e.paused ? 1 : 2);
      }
      else if (e.paused != old->css_paused) {
        /* "the resolved value of animation-play-state ... is newly paused: pause an animation; newly running: play an animation (auto-rewind false)" */
        p->changed = true;
        p->c.css_paused = e.paused;
        p->c.event_time = time_ms;
        const GMARK_Anim_Time cur = current_of(old, time_ms);
        if (e.paused) {
          if (cur.resolved) {
            p->c.hold_valid = true;
            p->c.hold_time = cur.ms;
          }
          p->c.pending = PENDING_PAUSE;
        }
        else if (old->pending == PENDING_PAUSE && old->start_valid) {
          p->c.hold_valid = false;   /* the pause had not happened yet: nothing was paused */
          p->c.pending = PENDING_NONE;
        }
        else {
          p->c.pending = PENDING_PLAY;
          p->c.start_valid = false;
        }
        p->c.css_task = p->c.pending != PENDING_NONE;
      }
      if (st == GMARK_CSS_OK) {
        st = plan_progress(s, al, p, old, &e, want, time_ms);
      }
    }
    else {
      p->c.id = 0;   /* made at the commit: an id is given only to what stays */
      p->c.name = dupn(al, e.name.data, e.name.length);
      p->fresh_name = true;
      if (!p->c.name) {
        st = GMARK_CSS_E_OOM;
        np++;
        break;
      }
      p->c.lname = e.name.length;
      p->c.order = e.index;
      p->c.timing = timing_from(&e, &(GMARK_Anim_Effect_Timing){0}, 0);
      p->c.composite = e.composite;
      p->c.timing.iteration_start = 0;
      p->c.css_paused = e.paused;
      p->c.event_time = time_ms;
      p->c.hold_valid = true;
      p->c.hold_time = 0.0;
      p->c.pending = e.paused ? PENDING_PAUSE : PENDING_PLAY;
      p->c.css_task = true;
      p->c.phase = GMARK_ANIM_PHASE_IDLE;
      st = plan_easing(al, p, e.easing, false);
      p->c.timing.easing = p->c.easing;
      p->changed = true;
      if (st == GMARK_CSS_OK && want) {
        st = plan_progress(s, al, p, NULL, &e, true, time_ms);
      }
    }
    np++;
  }
  for (size_t k = 0; k < s->n && st == GMARK_CSS_OK; k++) {
    if (s->a[k].m && gmark_anim_animation_reserve_calls(s->a[k].m, 4) != GMARK_ANIM_OK) {
      st = GMARK_CSS_E_OOM;   /* the Animations' notes and events are made after this point, which cannot fail (a new effect, a new timeline, a new range and the play state: four calls) */
    }
    if (st == GMARK_CSS_OK && !taken[k]) {
      cancelled++;
      owed += owes_cancel(&s->a[k]) ? 1 : 0;
    }
  }
  if (st == GMARK_CSS_OK) {
    st = gone_reserve(s, owed);
  }
  if (st != GMARK_CSS_OK) {
    plan_discard(al, plan, np);
    gmark_allocator_free((GMARK_Allocator *)al, plan);
    gmark_allocator_free((GMARK_Allocator *)al, taken);
    gmark_allocator_free((GMARK_Allocator *)al, next);
    return st;
  }
  /* nothing below can fail */
  s->now = time_ms;
  for (size_t i = 0; i < np; i++) {
    /* what the style change event does to an Animation script has touched (a status other than OK leaves it as it was: the model refuses what the specification refuses) */
    if (plan[i].from != (size_t)-1 && plan[i].c.m) {
      const GMARK_Anim_Time at = {true, time_ms};
      if (plan[i].timing_changed) {
        (void)gmark_anim_animation_set_effect(plan[i].c.m, &plan[i].c.timing, at);
      }
      /* the timeline of the animation: "set the timeline of an animation" for a new one, the range for the same one */
      if (plan[i].tl_op == TL_ATTACH) {
        (void)gmark_anim_animation_attach_timeline(plan[i].c.m, plan[i].c.tl, &plan[i].c.rs, &plan[i].c.re, at);
      }
      else if (plan[i].tl_op == TL_NO_TIMELINE) {
        (void)gmark_anim_animation_detach_timeline(plan[i].c.m, GMARK_ANIM_TIMELINE_NONE, at);
      }
      else if (plan[i].tl_op == TL_DOCUMENT) {
        (void)gmark_anim_animation_detach_timeline(plan[i].c.m, GMARK_ANIM_TIMELINE_DOCUMENT, at);
      }
      else if (plan[i].tl_op == TL_RANGE) {
        (void)gmark_anim_animation_set_range_offsets(plan[i].c.m, &plan[i].c.rs, &plan[i].c.re);
      }
      if (plan[i].machine_op == 1) {
        (void)gmark_anim_animation_css_pause(plan[i].c.m, at);
      }
      else if (plan[i].machine_op == 2) {
        (void)gmark_anim_animation_play_from(plan[i].c.m, at);
      }
      if (plan[i].machine_op) {
        /* a task a style change made is ready at the time of that event: only if the call made one */
        GMARK_Anim_Animation_State ms;
        (void)gmark_anim_animation_state(plan[i].c.m, at, &ms);
        plan[i].c.css_task = ms.pending;
        plan[i].c.css_task_gen = ms.ready_generation;
      }
    }
  }
  for (size_t k = 0; k < s->n; k++) {
    ca_t * old = &s->a[k];
    if (taken[k]) {
      /* what the planned animation replaced is freed: the old easing when a new one was made (the name is shared), and the timeline when another took its place (the Animation has left it by now) */
      for (size_t i = 0; i < np; i++) {
        if (plan[i].from == k) {
          if (plan[i].fresh_easing) {
            gmark_css_easing_free(old->easing);
            gmark_allocator_free((GMARK_Allocator *)al, old->etext);
          }
          if (old->tl && plan[i].c.tl != old->tl) {
            gmark_allocator_free((GMARK_Allocator *)al, old->tl);
          }
          if (old->ts.name && plan[i].c.ts.name != old->ts.name) {
            gmark_allocator_free((GMARK_Allocator *)al, old->ts.name);
          }
        }
      }
      continue;
    }
    const double elapsed = owes_cancel(old) ? active_time_both(old, time_ms) : 0.0;   /* before the Animation is cancelled: its current time is the one to read */
    if (old->m) {
      /* "terminate": the Animation is cancelled (its promises settle, its cancel event is owed) and the record lets go of it */
      (void)gmark_anim_animation_cancel(old->m, (GMARK_Anim_Time){true, time_ms});
      if (old->m_owned) {
        gmark_anim_animation_free(old->m);   /* nobody asked for it: no promise or listener is waiting for what the cancel owes (the animationcancel is the record's) */
      }
      old->m = NULL;
    }
    if (owes_cancel(old)) {
      gone_t * g = &s->gone[s->ngone++];
      g->name = old->name;
      g->lname = old->lname;
      g->id = old->id;
      g->elapsed_ms = elapsed;
      g->at = time_ms;
      old->name = NULL;
    }
    ca_release(al, old);
  }
  for (size_t i = 0; i < np; i++) {
    next[i] = plan[i].c;
    if (plan[i].from == (size_t)-1) {
      next[i].id = ++s->next_id;
      started++;
    }
    else if (plan[i].changed) {
      updated++;
    }
  }
  gmark_allocator_free((GMARK_Allocator *)al, s->a);
  s->a = next;
  s->n = np;
  gmark_allocator_free((GMARK_Allocator *)al, plan);
  gmark_allocator_free((GMARK_Allocator *)al, taken);
  if (started || updated || cancelled) {
    s->version++;
  }
  if (out) {
    out->started = started;
    out->updated = updated;
    out->cancelled = cancelled;
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_anim_css_set_cancel_all(GMARK_Anim_Css_Set * s, double time_ms) {
  if (!s || time_ms != time_ms) {
    return GMARK_CSS_E_INVALID;
  }
  return gmark_anim_css_set_update(s, NULL, NULL, time_ms, NULL);
}

/* ---- the snapshot ------------------------------------------------------------------------------------------------------------------------------- */

static GMARK_Anim_Play_State play_state_of(const ca_t * c, GMARK_Anim_Time current, double end_time) {
  if (!current.resolved && c->pending == PENDING_NONE) {
    return GMARK_ANIM_PLAY_IDLE;
  }
  if (c->pending == PENDING_PAUSE || (!c->start_valid && c->pending != PENDING_PLAY)) {
    return GMARK_ANIM_PLAY_PAUSED;
  }
  if (current.resolved && current.ms >= end_time) {
    return GMARK_ANIM_PLAY_FINISHED;
  }
  return GMARK_ANIM_PLAY_RUNNING;
}

GMARK_CSS_Status gmark_anim_css_set_info(const GMARK_Anim_Css_Set * s, size_t index, double time_ms, GMARK_Anim_Css_Info * out) {
  if (!s || !out || index >= s->n || time_ms != time_ms) {
    return GMARK_CSS_E_INVALID;
  }
  const ca_t * c = &s->a[index];
  memset(out, 0, sizeof *out);
  out->id = c->id;
  out->animation_name = (GMARK_CSS_String){c->name, c->lname};
  out->order = c->order;
  const GMARK_Anim_Effect_Timing ctm = ca_timing(c);
  out->timing = ctm;
  out->composite = c->composite;
  out->easing = (GMARK_CSS_String){c->etext, c->letext};
  out->pending = c->pending != PENDING_NONE;
  /* the start time of an animation with a pending pause is the one it had until it is ready */
  out->start_time = (GMARK_Anim_Time){c->start_valid && c->pending != PENDING_PLAY, c->start_valid && c->pending != PENDING_PLAY ? c->start_time : 0.0};
  out->current_time = current_of(c, time_ms);
  if (c->m) {
    out->adopted = true;
    (void)gmark_anim_animation_state(c->m, (GMARK_Anim_Time){true, time_ms}, &out->animation);
    out->pending = out->animation.pending;
    out->start_time = out->animation.start_time;
    out->current_time = out->animation.current_time;
  }
  out->timeline_kind = GMARK_ANIM_TIMELINE_DOCUMENT;
  if (c->m) {
    out->timeline_kind = out->animation.timeline;
    out->timeline = gmark_anim_animation_progress_timeline(c->m);
    (void)gmark_anim_animation_range_offsets(c->m, &out->range_start, &out->range_end);
  }
  const GMARK_Anim_Effect_Timing used = ca_used(c);
  if (gmark_anim_computed_timing(&used, out->current_time, rate_of(c), false, &out->computed) != GMARK_ANIM_OK) {
    return GMARK_CSS_E_INVALID;
  }
  out->play_state = c->m ? out->animation.play_state : play_state_of(c, out->current_time, out->computed.end_time);
  /* "An animation effect is current if ... in the before phase and ... a playback rate > 0", "in play" (active, not finished), or "in effect" */
  out->relevant = gmark_anim_effect_is_relevant(&out->computed, out->play_state, rate_of(c));
  return GMARK_CSS_OK;
}

bool gmark_anim_css_set_current_time(const GMARK_Anim_Css_Set * s, const GMARK_CSS_String * name, size_t order, double time_ms, double * ms) {
  if (!s || !name || !ms || time_ms != time_ms) {
    return false;
  }
  for (size_t i = 0; i < s->n; i++) {
    if (s->a[i].order == order && name_is(s->a[i].name, s->a[i].lname, name)) {
      const GMARK_Anim_Time t = cur_of(&s->a[i], time_ms);
      if (t.resolved) {
        *ms = t.ms;
      }
      return t.resolved;
    }
  }
  return false;
}

GMARK_Anim_Status gmark_anim_css_set_update_timing(GMARK_Anim_Css_Set * s, const GMARK_CSS_Registry * registry, uint64_t id, const GMARK_Anim_Optional_Timing * input, const char * easing_text_in,
    size_t easing_length) {
  if (!s || !input || !registry) {
    return GMARK_ANIM_INVALID;
  }
  ca_t * c = NULL;
  for (size_t i = 0; i < s->n; i++) {
    if (s->a[i].id == id) {
      c = &s->a[i];
    }
  }
  if (!c) {
    return GMARK_ANIM_INVALID;
  }
  GMARK_CSS_Easing * parsed = NULL;
  char * text = NULL;
  size_t len = 0;
  GMARK_Anim_Optional_Timing in = *input;
  if (input->present & GMARK_ANIM_TIMING_EASING) {
    GMARK_Anim_Status st = gmark_anim_easing_parse(registry, easing_text_in, easing_length, &s->alloc, &parsed);
    if (st != GMARK_ANIM_OK) {
      return st;
    }
    text = easing_text(&s->alloc, parsed, &len);
    if (!text) {
      gmark_css_easing_free(parsed);
      return GMARK_ANIM_OOM;
    }
    in.values.easing = parsed;
  }
  GMARK_Anim_Effect_Timing next = c->timing;
  const GMARK_Anim_Status st = gmark_anim_timing_update(&next, &in);
  if (st != GMARK_ANIM_OK) {
    gmark_css_easing_free(parsed);
    gmark_allocator_free(&s->alloc, text);
    return st;
  }
  if (input->present & GMARK_ANIM_TIMING_EASING) {
    gmark_css_easing_free(c->easing);
    gmark_allocator_free(&s->alloc, c->etext);
    c->easing = parsed;
    c->etext = text;
    c->letext = len;
  }
  c->timing = next;
  c->timing.easing = c->easing;
  c->locked |= input->present;
  if (c->m) {
    /* the Animation's effect has the new timing, and the finished state is looked at again ("Updating the timing of an AnimationEffect") */
    (void)gmark_anim_animation_set_effect(c->m, &c->timing, (GMARK_Anim_Time){true, s->now});
  }
  s->version++;
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_css_set_replace(GMARK_Anim_Css_Set * s, uint64_t id, bool has_effect) {
  if (!s) {
    return GMARK_ANIM_INVALID;
  }
  for (size_t i = 0; i < s->n; i++) {
    ca_t * c = &s->a[i];
    if (c->id != id) {
      continue;
    }
    if (!c->m) {
      return GMARK_ANIM_INVALID;   /* only an Animation script holds has an effect it can replace */
    }
    /* "After successfully setting the effect of a CSSAnimation to null or some AnimationEffect other than the original KeyframeEffect, all subsequent changes to animation properties other than
       animation-name, animation-play-state, or animation-timeline will not be reflected in that animation": every member of the timing is script's */
    c->replaced = true;
    c->has_effect = has_effect;
    c->locked = ~0u;
    if (!has_effect) {
      /* "A CSS Animation that does not have an associated effect is considered to be in the idle phase if its current time is unresolved, in the before phase if it is less than zero, and in the after
         phase otherwise": the timing of an effect with nothing in it (an active duration of zero) has those phases */
      GMARK_Anim_Effect_Timing zero = gmark_anim_timing_default();
      zero.duration_auto = false;
      zero.duration = 0.0;
      zero.easing = c->easing;
      c->timing = zero;
    }
    else {
      c->timing = ca_timing(c);
    }
    s->version++;
    return GMARK_ANIM_OK;
  }
  return GMARK_ANIM_INVALID;
}

GMARK_Anim_Status gmark_anim_css_set_bind(GMARK_Anim_Css_Set * s, uint64_t id, GMARK_Anim_Animation * animation, double time_ms) {
  if (!s || !animation || time_ms != time_ms) {
    return GMARK_ANIM_INVALID;
  }
  ca_t * c = NULL;
  for (size_t i = 0; i < s->n; i++) {
    if (s->a[i].id == id) {
      c = &s->a[i];
    }
  }
  if (!c || c->m) {
    return GMARK_ANIM_INVALID;
  }
  const GMARK_Anim_Time at = {true, time_ms};
  GMARK_Anim_Status st = gmark_anim_animation_set_effect(animation, &c->timing, at);
  if (st != GMARK_ANIM_OK) {
    return st;
  }
  GMARK_Anim_Restore r;
  memset(&r, 0, sizeof r);
  r.hold_time = (GMARK_Anim_Time){c->hold_valid, c->hold_valid ? c->hold_time : 0.0};
  r.start_time = (GMARK_Anim_Time){c->start_valid, c->start_valid ? c->start_time : 0.0};
  r.pending_play = c->pending == PENDING_PLAY;
  r.pending_pause = c->pending == PENDING_PAUSE;
  st = gmark_anim_animation_restore(animation, &r, at);
  if (st != GMARK_ANIM_OK) {
    return st;
  }
  c->m = animation;
  c->css_task = c->pending != PENDING_NONE;
  GMARK_Anim_Animation_State bs;
  (void)gmark_anim_animation_state(animation, at, &bs);
  c->css_task_gen = bs.ready_generation;
  c->pending = PENDING_NONE;
  s->now = time_ms;
  s->version++;
  return GMARK_ANIM_OK;
}

void gmark_anim_css_set_detach(GMARK_Anim_Css_Set * s, uint64_t id) {
  for (size_t i = 0; s && i < s->n; i++) {
    ca_t * c = &s->a[i];
    if (c->id == id && c->m && c->progress) {
      if (!c->m_owned) {
        /* the owner is about to free the Animation: the animation cannot do without one, so it gets another, made as a new animation's */
        GMARK_Anim_Animation * again = NULL;
        c->m = NULL;
        if (make_progress_animation(&s->alloc, c, c->css_paused, false, s->now, &again) == GMARK_CSS_OK) {
          c->m = again;
          c->m_owned = true;
          GMARK_Anim_Animation_State ms;
          (void)gmark_anim_animation_state(again, (GMARK_Anim_Time){true, s->now}, &ms);
          c->css_task = ms.pending;
          c->css_task_gen = ms.ready_generation;
        }
        s->version++;
      }
      continue;
    }
    if (c->id == id && c->m) {
      /* the record holds its timing state again: what the Animation had at the last time the set saw */
      GMARK_Anim_Animation_State ms;
      (void)gmark_anim_animation_state(c->m, (GMARK_Anim_Time){true, s->now}, &ms);
      c->hold_valid = ms.hold_time.resolved;
      c->hold_time = ms.hold_time.resolved ? ms.hold_time.ms : 0.0;
      c->start_valid = ms.start_time.resolved;
      c->start_time = ms.start_time.resolved ? ms.start_time.ms : 0.0;
      c->pending = ms.pending_play ? PENDING_PLAY : ms.pending_pause ? PENDING_PAUSE : PENDING_NONE;
      c->m = NULL;
      s->version++;
    }
  }
}

/* ---- the timelines the host measures ------------------------------------------------------------------------------------------------------------ */

void gmark_anim_css_set_host(GMARK_Anim_Css_Set * s, GMARK_Anim_Css_Measure measure, void * user) {
  if (s) {
    s->measure = measure;
    s->measure_user = user;
  }
}

size_t gmark_anim_css_set_progress_count(const GMARK_Anim_Css_Set * s) {
  size_t n = 0;
  for (size_t i = 0; s && i < s->n; i++) {
    n += s->a[i].progress && s->a[i].m;
  }
  return n;
}

/// The effect of a record, as far as the host needs it to find and measure its timeline.
static void effect_of(const ca_t * c, GMARK_CSS_Anim_Effect * e) {
  memset(e, 0, sizeof *e);
  e->index = c->order;
  e->name = (GMARK_CSS_String){c->name, c->lname};
  e->duration_auto = c->timing.duration_auto;
  e->duration_ms = c->timing.duration;
  e->delay_start_ms = c->timing.delay;
  e->delay_end_ms = c->timing.end_delay;
  e->infinite = c->timing.iterations > DBL_MAX;
  e->iteration_count = e->infinite ? 0.0 : c->timing.iterations;
  e->easing = c->easing;
  e->composite = c->composite;
  e->paused = c->css_paused;
  e->timeline_auto = false;
  e->timeline_kind = c->ts.kind;
  e->timeline_name = (GMARK_CSS_String){c->ts.name, c->ts.lname};
  e->scroller = c->ts.scroller;
  e->axis = c->ts.axis;
  e->inset_start = c->ts.inset_start;
  e->inset_end = c->ts.inset_end;
  e->range_start = (GMARK_CSS_Anim_Range){c->rs.normal, (GMARK_CSS_Anim_Range_Name)c->rs.name, c->rs.percent, c->rs.length};
  e->range_end = (GMARK_CSS_Anim_Range){c->re.normal, (GMARK_CSS_Anim_Range_Name)c->re.name, c->re.percent, c->re.length};
}

GMARK_CSS_Status gmark_anim_css_set_measure(GMARK_Anim_Css_Set * s) {
  if (!s) {
    return GMARK_CSS_E_INVALID;
  }
  s->nmeas = 0;
  size_t want = 0;
  for (size_t i = 0; i < s->n; i++) {
    want += s->a[i].progress && s->a[i].m && s->a[i].tl;
  }
  if (!want) {
    return GMARK_CSS_OK;
  }
  if (want > s->capmeas) {
    void * bigger = gmark_allocator_realloc(&s->alloc, s->meas, want * sizeof *s->meas);
    if (!bigger) {
      return GMARK_CSS_E_OOM;
    }
    s->meas = bigger;
    s->capmeas = want;
  }
  size_t n = 0;
  for (size_t i = 0; i < s->n; i++) {
    const ca_t * c = &s->a[i];
    if (!c->progress || !c->m || !c->tl) {
      continue;
    }
    if (gmark_anim_animation_reserve_calls(c->m, 3) != GMARK_ANIM_OK) {
      return GMARK_CSS_E_OOM;   /* the update of the timeline makes notes and events, which cannot fail where it is applied */
    }
    GMARK_CSS_Anim_Effect e;
    effect_of(c, &e);
    const GMARK_CSS_Status st = measure_effect(s, &e, &s->meas[n].tl);
    if (st != GMARK_CSS_OK) {
      return st;
    }
    s->meas[n++].id = c->id;
  }
  s->nmeas = n;
  return GMARK_CSS_OK;
}

size_t gmark_anim_css_set_apply_timelines(GMARK_Anim_Css_Set * s) {
  if (!s || !s->nmeas) {
    return 0;
  }
  size_t applied = 0;
  for (size_t j = 0; j < s->nmeas; j++) {
    for (size_t k = 0; k < s->n; k++) {
      ca_t * c = &s->a[k];
      if (c->id == s->meas[j].id && c->progress && c->m && c->tl) {
        *c->tl = s->meas[j].tl;
        (void)gmark_anim_animation_timeline_updated(c->m);
        applied++;
        break;
      }
    }
  }
  s->nmeas = 0;
  s->version++;
  return applied;
}

bool gmark_anim_css_set_progress(const GMARK_Anim_Css_Set * s, const GMARK_CSS_String * name, size_t order, GMARK_CSS_Anim_Progress * out) {
  if (!s || !name || !out) {
    return false;
  }
  for (size_t i = 0; i < s->n; i++) {
    const ca_t * c = &s->a[i];
    if (c->order != order || !name_is(c->name, c->lname, name)) {
      continue;
    }
    if (!c->progress) {
      return false;
    }
    memset(out, 0, sizeof *out);
    if (!c->m || !c->tl) {
      return true;   /* no current time: not sampled */
    }
    GMARK_Anim_Animation_State ms;
    if (gmark_anim_animation_state(c->m, (GMARK_Anim_Time){true, 0.0}, &ms) != GMARK_ANIM_OK) {
      return true;
    }
    out->has_timeline = true;
    out->timeline = *c->tl;
    out->known = ms.current_time.resolved;
    out->range_length = ms.range_end - ms.range_start;
    out->time = ms.current_time.resolved ? ms.current_time.ms : 0.0;
    return true;
  }
  return false;
}

GMARK_Anim_Animation * gmark_anim_css_set_peek(const GMARK_Anim_Css_Set * s, uint64_t id) {
  for (size_t i = 0; s && i < s->n; i++) {
    if (s->a[i].id == id) {
      return s->a[i].m_owned ? s->a[i].m : NULL;
    }
  }
  return NULL;
}

bool gmark_anim_css_set_adopt(GMARK_Anim_Css_Set * s, uint64_t id) {
  for (size_t i = 0; s && i < s->n; i++) {
    if (s->a[i].id == id) {
      if (!s->a[i].m_owned || !s->a[i].m) {
        return false;
      }
      s->a[i].m_owned = false;
      return true;
    }
  }
  return false;
}

/* ---- the frame ---------------------------------------------------------------------------------------------------------------------------------- */

void gmark_anim_css_set_frame_bound(const GMARK_Anim_Css_Set * s, size_t * events, size_t * name_bytes) {
  size_t ne = 0, nb = 0;
  if (s) {
    ne = 3 * s->n + s->ngone;   /* a cancel that script played again after, a start and an end */
    for (size_t i = 0; i < s->n; i++) {
      nb += 3 * s->a[i].lname;
    }
    for (size_t i = 0; i < s->ngone; i++) {
      nb += s->gone[i].lname;
    }
  }
  if (events) {
    *events = ne;
  }
  if (name_bytes) {
    *name_bytes = nb;
  }
}

static GMARK_Anim_Time sched(const ca_t * c, double animation_time, double frame) {
  if (c->progress) {
    /* "animation time to origin-relative time": a progress-based timeline has no procedure that converts its times to origin-relative ones, so the event has no scheduled time (the frame dispatches it) */
    return (GMARK_Anim_Time){false, 0.0};
  }
  if (animation_time < 0.0) {
    return (GMARK_Anim_Time){true, frame};   /* a phase change that goes backwards has no ideal time: the frame's */
  }
  GMARK_Anim_Time start = {c->start_valid, c->start_time};
  double rate = 1.0;
  if (c->m) {
    GMARK_Anim_Animation_State ms;
    (void)gmark_anim_animation_state(c->m, (GMARK_Anim_Time){true, 0.0}, &ms);
    start = ms.start_time;
    rate = ms.playback_rate;
  }
  if (!start.resolved || rate == 0.0 || animation_time >= infinity()) {
    return (GMARK_Anim_Time){false, 0.0};
  }
  /* "animation time to timeline time": time x (1 / playback rate) + start time */
  return (GMARK_Anim_Time){true, animation_time * (1.0 / rate) + start.ms};
}

static void emit(GMARK_Anim_Events * events, const ca_t * c, GMARK_Anim_Event_Type type, double elapsed_ms, GMARK_Anim_Time scheduled) {
  GMARK_Anim_Event ev;
  memset(&ev, 0, sizeof ev);
  ev.type = type;
  ev.animation = c->id;
  ev.name = (GMARK_CSS_String){c->name, c->lname};
  ev.elapsed_time = elapsed_ms / 1000.0;
  ev.scheduled_time = scheduled;
  (void)gmark_anim_events_append(events, &ev);   /* the room is reserved */
}

GMARK_CSS_Status gmark_anim_css_set_frame(GMARK_Anim_Css_Set * s, double time_ms, GMARK_Anim_Events * events) {
  if (!s || !events || time_ms != time_ms) {
    return GMARK_CSS_E_INVALID;
  }
  size_t ne, nb;
  gmark_anim_css_set_frame_bound(s, &ne, &nb);
  const GMARK_Anim_Status rs = gmark_anim_events_reserve(events, ne, nb);
  if (rs != GMARK_ANIM_OK) {
    return rs == GMARK_ANIM_OOM ? GMARK_CSS_E_OOM : GMARK_CSS_E_INVALID;
  }
  for (size_t i = 0; i < s->n; i++) {
    if (s->a[i].m && gmark_anim_animation_reserve_calls(s->a[i].m, 3) != GMARK_ANIM_OK) {
      return GMARK_CSS_E_OOM;   /* the Animations' notes and events are made below (the timeline's update, a pending task, then the finished state), which cannot fail */
    }
  }
  /* nothing below can fail, so the set only moves on with a frame that is reported whole */
  s->now = time_ms;
  /* "Frame Calculation Details": the stale timelines update their current time and ranges, and the start time of each animation attached to one is aligned, before any pending task runs */
  (void)gmark_anim_css_set_apply_timelines(s);
  for (size_t i = 0; i < s->ngone; i++) {
    gone_t * g = &s->gone[i];
    GMARK_Anim_Event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = GMARK_ANIM_EVENT_ANIMATIONCANCEL;
    ev.animation = g->id;
    ev.name = (GMARK_CSS_String){g->name, g->lname};
    ev.elapsed_time = g->elapsed_ms / 1000.0;
    ev.scheduled_time = (GMARK_Anim_Time){true, g->at};
    (void)gmark_anim_events_append(events, &ev);
    gone_free(&s->alloc, g);
  }
  s->ngone = 0;
  for (size_t i = 0; i < s->n; i++) {
    ca_t * c = &s->a[i];
    if (c->m) {
      /* an Animation script has touched: its tasks run now (a task a style change event made is ready at the time of that event, as for the records that hold their own state) and it is
         asked whether it has finished */
      GMARK_Anim_Animation_State ms;
      (void)gmark_anim_animation_state(c->m, (GMARK_Anim_Time){true, time_ms}, &ms);
      if (ms.pending) {
        (void)gmark_anim_animation_run_pending(c->m, (GMARK_Anim_Time){true, c->css_task && ms.ready_generation == c->css_task_gen ? c->event_time : time_ms});
      }
      c->css_task = false;
      (void)gmark_anim_animation_update_finished(c->m, (GMARK_Anim_Time){true, time_ms});
    }
    else if (c->pending == PENDING_PLAY) {
      /* ready: "the start time is set to the ready time less the time held, over the playback rate", the time of the style change event here */
      c->start_valid = true;
      c->start_time = c->event_time - (c->hold_valid ? c->hold_time : 0.0);
      c->hold_valid = false;
      c->pending = PENDING_NONE;
    }
    else if (c->pending == PENDING_PAUSE) {
      c->start_valid = false;
      if (!c->hold_valid) {
        c->hold_valid = true;
        c->hold_time = 0.0;
      }
      c->pending = PENDING_NONE;
    }
    GMARK_Anim_Computed_Timing ct;
    const GMARK_Anim_Time cur = cur_of(c, time_ms);
    const GMARK_Anim_Effect_Timing ctm = ca_used(c);
    (void)gmark_anim_computed_timing(&ctm, cur, rate_of(c), false, &ct);
    const GMARK_Anim_Phase to = ct.phase, seen = c->phase;
    const double delay = ctm.delay;
    /* The text compares the phase of the frame before with the phase now, so that a `cancel()` and a `play()` between two frames would leave no trace. Both browsers (and the tests of the pinned
       event-dispatch.tentative.html) report the cancel and then the animation starting again from idle, and so does this. */
    GMARK_Anim_Time cancelled_at;
    const bool cancelled = c->m && anim_animation_take_cancelled(c->m, &cancelled_at);
    if ((cancelled || to == GMARK_ANIM_PHASE_IDLE) && owes_cancel(c)) {
      /* "before or active -> idle: animationcancel", the elapsed time being "the active time of the animation at the moment it was canceled calculated using a fill mode of both": the current
         time the Animation had when script cancelled it, else the last the frames saw */
      GMARK_Anim_Time idle_from;
      const double at_cancel = c->m && gmark_anim_animation_idle_from(c->m, &idle_from) ? active_time_both_at(c, cancelled ? cancelled_at : idle_from) : c->active_both;
      emit(events, c, GMARK_ANIM_EVENT_ANIMATIONCANCEL, at_cancel, (GMARK_Anim_Time){true, time_ms});
    }
    if (cur.resolved) {
      c->active_both = active_time_both(c, time_ms);
    }
    /* "interval start" and "interval end" of CSS Animations 2, "Event dispatch" */
    double istart = -delay < ct.active_duration ? -delay : ct.active_duration;
    istart = istart > 0 ? istart : 0.0;
    double iend = ct.end_time - delay < ct.active_duration ? ct.end_time - delay : ct.active_duration;
    iend = iend > 0 ? iend : 0.0;
    /* a start that follows a cancel of the same frame is not earlier than it, whatever time script gave the animation: the events are the frame's (-1) */
    const double at_start = cancelled ? -1.0 : delay > 0 ? delay : 0.0;
    const double at_end = cancelled ? -1.0 : ct.end_time;
    switch (cancelled || to == GMARK_ANIM_PHASE_IDLE ? GMARK_ANIM_PHASE_IDLE : seen) {
      case GMARK_ANIM_PHASE_IDLE:
      case GMARK_ANIM_PHASE_BEFORE:
        if (to == GMARK_ANIM_PHASE_ACTIVE || to == GMARK_ANIM_PHASE_AFTER) {
          emit(events, c, GMARK_ANIM_EVENT_ANIMATIONSTART, istart, sched(c, at_start, time_ms));
        }
        if (to == GMARK_ANIM_PHASE_AFTER) {
          emit(events, c, GMARK_ANIM_EVENT_ANIMATIONEND, iend, sched(c, at_end, time_ms));
        }
        break;
      case GMARK_ANIM_PHASE_ACTIVE:
        if (to == GMARK_ANIM_PHASE_BEFORE) {
          emit(events, c, GMARK_ANIM_EVENT_ANIMATIONEND, istart, sched(c, -1.0, time_ms));
        }
        else if (to == GMARK_ANIM_PHASE_AFTER) {
          emit(events, c, GMARK_ANIM_EVENT_ANIMATIONEND, iend, sched(c, at_end, time_ms));
        }
        else if (to == GMARK_ANIM_PHASE_ACTIVE && ct.has_current_iteration && ct.current_iteration != c->iteration) {
          /* "If previous current iteration is greater than current iteration, let iteration boundary be current iteration + 1, otherwise let it be current iteration" */
          const double boundary = c->iteration > ct.current_iteration ? ct.current_iteration + 1.0 : ct.current_iteration;
          const double elapsed = (boundary - ctm.iteration_start) * ct.timing.duration;
          emit(events, c, GMARK_ANIM_EVENT_ANIMATIONITERATION, elapsed, sched(c, delay + elapsed, time_ms));
        }
        break;
      case GMARK_ANIM_PHASE_AFTER:
        if (to == GMARK_ANIM_PHASE_ACTIVE || to == GMARK_ANIM_PHASE_BEFORE) {
          emit(events, c, GMARK_ANIM_EVENT_ANIMATIONSTART, iend, sched(c, -1.0, time_ms));
        }
        if (to == GMARK_ANIM_PHASE_BEFORE) {
          emit(events, c, GMARK_ANIM_EVENT_ANIMATIONEND, istart, sched(c, -1.0, time_ms));
        }
        break;
    }
    c->phase = to;
    c->iteration = ct.has_current_iteration ? ct.current_iteration : 0.0;
  }
  s->version++;
  return GMARK_CSS_OK;
}
