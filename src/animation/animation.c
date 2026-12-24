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
 * @file animation.c
 * @brief The Animation state machine of Web Animations 1 (see animation/animation.h). Each static function is the procedure of the section its comment names.
 */

#include <ghoti.io/markup/animation/animation.h>

#include "animation_internal.h"
#include "../css/css_readings.h"
#include <ghoti.io/markup/animation/timeline.h>

#include <float.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  GMARK_Anim_Event_Type type;
  GMARK_Anim_Time current, timeline, scheduled;
} owed_event;

struct GMARK_Anim_Animation {
  GMARK_Allocator alloc;
  GMARK_Anim_Timeline_Kind timeline;
  bool has_effect;
  GMARK_Anim_Effect * effect_obj;     ///< The keyframe effect object the animation holds (effect.h), or NULL: borrowed; the effect's `animation` is this one.
  GMARK_Anim_Effect_Timing timing;    ///< The timing as it was specified (`getTiming()`); the effect of a progress-based timeline is a normalized one (used_timing()).
  double effect_end;                  ///< The end time of the timing the animation uses (the normalized one under a progress-based timeline): "associated effect end".
  bool auto_align;                    ///< Web Animations 2, "auto align start time": the start time is the start (or the end) of the attachment range, set when the timeline updates.
  const GMARK_Anim_Timeline * progress; ///< The scroll or view timeline the animation is attached to (host-owned, borrowed), or NULL: a progress-based animation with none takes the `now` its caller gives.
  GMARK_Anim_Range_Offset range_start_offset, range_end_offset; ///< `rangeStart` and `rangeEnd`: where the attachment range starts and ends (normal by default).
  double range_start, range_end;      ///< The attachment range on a progress-based timeline, in the timeline's percent (0 and 100 unless the animation is attached to a range).
  GMARK_Anim_Time hold, start, previous_current;
  GMARK_Anim_Time idle_from;          ///< The current time the animation had when script last made it idle (`cancel()`, or a timeline it lost): the moment CSS Animations 2 and CSS Transitions 2 measure a cancellation at.
  bool cancelled;                     ///< Script cancelled the animation since the frame of the CSS animation or transition it belongs to last asked (anim_animation_take_cancelled()).
  GMARK_Anim_Time cancelled_at;       ///< The current time at the first of those cancels.
  double rate;
  bool has_pending_rate;
  double pending_rate;
  bool pending_play, pending_pause;
  GMARK_Anim_Replace_State replace;
  uint32_t ready_generation;
  GMARK_Anim_Promise_State ready;
  uint32_t finished_generation;
  GMARK_Anim_Promise_State finished;
  bool finish_microtask;
  bool play_state_override;           ///< Script has changed the play state (play, pause, or a reverse or start time that moved it to or from paused): CSS Animations 2 stops following `animation-play-state`.
  GMARK_Anim_Note * notes;
  size_t n_notes, cap_notes;
  owed_event * events;
  size_t n_events, cap_events;
};

static const GMARK_Anim_Time UNRESOLVED = {false, 0.0};
#define UNRESOLVED_TIME UNRESOLVED

/* An infinite effect end, without <math.h>. */
static bool is_infinite(double x) {
  return x > DBL_MAX;
}

static GMARK_Anim_Time at(double ms) {
  GMARK_Anim_Time t = {true, ms};
  return t;
}

/* A timeline is active when there is one and its current time is resolved. */
static bool active(const GMARK_Anim_Animation * a, GMARK_Anim_Time now) {
  return a->timeline != GMARK_ANIM_TIMELINE_NONE && now.resolved;
}

/* "The timeline's current time", or unresolved for no timeline or an inactive one. */
static GMARK_Anim_Time timeline_time(const GMARK_Anim_Animation * a, GMARK_Anim_Time now) {
  return active(a, now) ? at(now.ms) : UNRESOLVED;
}

static bool finite_timeline(const GMARK_Anim_Animation * a) {
  return a->timeline == GMARK_ANIM_TIMELINE_PROGRESS;
}

/* The timing an animation's effect is played with: "normalize specified timing" (Web Animations 2, "Animations") fills the attachment range of a progress-based timeline with the specified timing, and the
 * specified timing is used as it is under any other. */
static GMARK_Anim_Status used_timing(const GMARK_Anim_Animation * a, GMARK_Anim_Effect_Timing * out) {
  if (finite_timeline(a)) {
    return gmark_anim_timing_normalize(&a->timing, a->range_end - a->range_start, out);
  }
  *out = a->timing;
  return GMARK_ANIM_OK;
}

/* The end time of the used timing, again: after the timing, the timeline or the range changed. */
static void refresh_end(GMARK_Anim_Animation * a) {
  GMARK_Anim_Effect_Timing t;
  GMARK_Anim_Computed_Timing c;
  if (!a->has_effect) {
    a->effect_end = 0.0;
  }
  else if (used_timing(a, &t) == GMARK_ANIM_OK && gmark_anim_computed_timing(&t, UNRESOLVED_TIME, 1.0, false, &c) == GMARK_ANIM_OK) {
    a->effect_end = c.end_time;
  }
}

/* The time an animation reads its timeline at: the timeline it is attached to says (its geometry is the host's, updated once for each frame), whatever the caller passed; an animation on another kind of
 * timeline, or on a progress-based one that has no object, reads the time it was given. */
static GMARK_Anim_Time clock_now(const GMARK_Anim_Animation * a, GMARK_Anim_Time now) {
  return (a->timeline == GMARK_ANIM_TIMELINE_PROGRESS && a->progress) ? gmark_anim_timeline_time(a->progress) : now;
}

static double effective_rate(const GMARK_Anim_Animation * a) {
  return a->has_pending_rate ? a->pending_rate : a->rate;
}

/* "Calculating the current time of an animation". `use_hold` false substitutes an unresolved hold time (the "unconstrained current time"). */
static GMARK_Anim_Time current_time(const GMARK_Anim_Animation * a, GMARK_Anim_Time now, bool use_hold) {
  if (use_hold && a->hold.resolved) {
    return a->hold;
  }
  if (!active(a, now) || !a->start.resolved) {
    return UNRESOLVED;
  }
  return at((now.ms - a->start.ms) * a->rate);
}

/* "Associated effect end": the end time of the associated effect, zero with none. */
static double effect_end(const GMARK_Anim_Animation * a) {
  return a->has_effect ? a->effect_end : 0.0;
}

/* "Play states". */
static GMARK_Anim_Play_State play_state(const GMARK_Anim_Animation * a, GMARK_Anim_Time now) {
  const GMARK_Anim_Time cur = current_time(a, now, true);
  if (!cur.resolved && !a->start.resolved && !a->pending_play && !a->pending_pause) {
    return GMARK_ANIM_PLAY_IDLE;
  }
  if (a->pending_pause || (!a->start.resolved && !a->pending_play)) {
    return GMARK_ANIM_PLAY_PAUSED;
  }
  const double r = effective_rate(a);
  if (cur.resolved && ((r > 0 && cur.ms >= effect_end(a)) || (r < 0 && cur.ms <= 0))) {
    return GMARK_ANIM_PLAY_FINISHED;
  }
  return GMARK_ANIM_PLAY_RUNNING;
}

static GMARK_Anim_Status push_note(GMARK_Anim_Animation * a, GMARK_Anim_Note_Kind kind, uint32_t generation) {
  if (a->n_notes == a->cap_notes) {
    const size_t cap = a->cap_notes ? a->cap_notes * 2 : 8;
    GMARK_Anim_Note * bigger = gmark_allocator_realloc(&a->alloc, a->notes, cap * sizeof *bigger);
    if (!bigger) {
      return GMARK_ANIM_OOM;
    }
    a->notes = bigger;
    a->cap_notes = cap;
  }
  a->notes[a->n_notes].kind = kind;
  a->notes[a->n_notes].generation = generation;
  a->n_notes++;
  return GMARK_ANIM_OK;
}

static GMARK_Anim_Status push_event(GMARK_Anim_Animation * a, GMARK_Anim_Event_Type type, GMARK_Anim_Time current, GMARK_Anim_Time timeline, GMARK_Anim_Time scheduled) {
  if (a->n_events == a->cap_events) {
    const size_t cap = a->cap_events ? a->cap_events * 2 : 8;
    owed_event * bigger = gmark_allocator_realloc(&a->alloc, a->events, cap * sizeof *bigger);
    if (!bigger) {
      return GMARK_ANIM_OOM;
    }
    a->events = bigger;
    a->cap_events = cap;
  }
  a->events[a->n_events].type = type;
  a->events[a->n_events].current = current;
  a->events[a->n_events].timeline = timeline;
  a->events[a->n_events].scheduled = scheduled;
  a->n_events++;
  return GMARK_ANIM_OK;
}

/* The model keeps its notes and events in memory it has to grow. A failure to grow is reported by the call that made the note, after the state moved: the specification has no step that can
 * fail here, so the model reserves room for the largest number of notes and events one call can make (four) before it changes anything. */
static GMARK_Anim_Status reserve_room_for(GMARK_Anim_Animation * a, size_t calls) {
  const size_t need_notes = 4 * calls, need_events = 2 * calls;
  while (a->cap_notes - a->n_notes < need_notes || a->cap_events - a->n_events < need_events) {
    if (a->cap_notes - a->n_notes < need_notes) {
      const size_t cap = a->cap_notes ? a->cap_notes * 2 : 8;
      GMARK_Anim_Note * bigger = gmark_allocator_realloc(&a->alloc, a->notes, cap * sizeof *bigger);
      if (!bigger) {
        return GMARK_ANIM_OOM;
      }
      a->notes = bigger;
      a->cap_notes = cap;
    }
    if (a->cap_events - a->n_events < need_events) {
      const size_t cap = a->cap_events ? a->cap_events * 2 : 4;
      owed_event * bigger = gmark_allocator_realloc(&a->alloc, a->events, cap * sizeof *bigger);
      if (!bigger) {
        return GMARK_ANIM_OOM;
      }
      a->events = bigger;
      a->cap_events = cap;
    }
  }
  return GMARK_ANIM_OK;
}

static GMARK_Anim_Status reserve_room(GMARK_Anim_Animation * a) {
  return reserve_room_for(a, 1);
}

/* "Resolve a Promise" on the current ready promise: a settled promise does not change. */
static void resolve_ready(GMARK_Anim_Animation * a) {
  if (a->ready == GMARK_ANIM_PROMISE_PENDING) {
    a->ready = GMARK_ANIM_PROMISE_RESOLVED;
    (void)push_note(a, GMARK_ANIM_NOTE_READY_RESOLVE, a->ready_generation);
  }
}

/* "Let the current ready promise be a new promise" and the new resolved promise of "reset an animation's pending tasks". */
static void new_ready_promise(GMARK_Anim_Animation * a, GMARK_Anim_Promise_State state) {
  a->ready_generation++;
  a->ready = state;
}

/* "Apply any pending playback rate". */
static void apply_pending_rate(GMARK_Anim_Animation * a) {
  if (a->has_pending_rate) {
    a->rate = a->pending_rate;
    a->has_pending_rate = false;
  }
}

/* The scheduled event time of the finish event: "animation time to origin-relative time" of the associated effect end. The document timeline's origin-relative time is its own time. */
static GMARK_Anim_Time finish_scheduled_time(const GMARK_Anim_Animation * a, GMARK_Anim_Time now) {
  const double end = effect_end(a);
  if (a->timeline != GMARK_ANIM_TIMELINE_DOCUMENT || !now.resolved) {
    /* no timeline, an inactive one, or one that has no procedure to convert its times to origin-relative ones */
    return UNRESOLVED;
  }
  if (is_infinite(end) || !a->start.resolved || a->rate == 0.0) {
    /* "If timeline time is unresolved, return time": the animation time itself */
    return at(end);
  }
  return at(end * (1.0 / a->rate) + a->start.ms);
}

/* "Finish notification steps". */
static void finish_notification_steps(GMARK_Anim_Animation * a, GMARK_Anim_Time now) {
  if (play_state(a, now) != GMARK_ANIM_PLAY_FINISHED) {
    return;
  }
  if (a->finished == GMARK_ANIM_PROMISE_PENDING) {
    a->finished = GMARK_ANIM_PROMISE_RESOLVED;
    (void)push_note(a, GMARK_ANIM_NOTE_FINISHED_RESOLVE, a->finished_generation);
  }
  /* an animation with no timeline has no document for timing: the event is a task of its own, which has no scheduled time */
  const GMARK_Anim_Time sched = finish_scheduled_time(a, now);
  (void)push_event(a, GMARK_ANIM_EVENT_FINISH, current_time(a, now, true), timeline_time(a, now), sched);
}

/* "Update an animation's finished state". */
static void update_finished(GMARK_Anim_Animation * a, GMARK_Anim_Time now, bool did_seek, bool sync_notify) {
  const GMARK_Anim_Time unconstrained = current_time(a, now, did_seek);
  if (unconstrained.resolved && a->start.resolved && !a->pending_play && !a->pending_pause) {
    const double end = effect_end(a);
    if (a->rate > 0 && unconstrained.ms >= end) {
      if (did_seek) {
        a->hold = unconstrained;
      } else if (a->previous_current.resolved) {
        a->hold = at(a->previous_current.ms > end ? a->previous_current.ms : end);
      } else {
        a->hold = at(end);
      }
    } else if (a->rate < 0 && unconstrained.ms <= 0) {
      if (did_seek) {
        a->hold = unconstrained;
      } else if (a->previous_current.resolved) {
        a->hold = at(a->previous_current.ms < 0 ? a->previous_current.ms : 0.0);
      } else {
        a->hold = at(0.0);
      }
    } else if (a->rate != 0 && active(a, now)) {
      if (did_seek && a->hold.resolved) {
        a->start = at(now.ms - a->hold.ms / a->rate);
      }
      a->hold = UNRESOLVED;
    }
  }
  a->previous_current = current_time(a, now, true);
  const bool finished_now = play_state(a, now) == GMARK_ANIM_PLAY_FINISHED;
  if (finished_now && a->finished == GMARK_ANIM_PROMISE_PENDING) {
    if (sync_notify) {
      a->finish_microtask = false;
      finish_notification_steps(a, now);
    } else {
      a->finish_microtask = true;
    }
  }
  if (!finished_now && a->finished == GMARK_ANIM_PROMISE_RESOLVED) {
    a->finished_generation++;
    a->finished = GMARK_ANIM_PROMISE_PENDING;
  }
}

/* "Silently set the current time". */
static GMARK_Anim_Status silently_set_current_time(GMARK_Anim_Animation * a, GMARK_Anim_Time seek, GMARK_Anim_Time now) {
  if (!seek.resolved) {
    return current_time(a, now, true).resolved ? GMARK_ANIM_TYPE_ERROR : GMARK_ANIM_OK;
  }
  a->auto_align = false;   /* "Set auto align start time to false" */
  if (a->hold.resolved || !a->start.resolved || !active(a, now) || a->rate == 0.0) {
    a->hold = seek;
  } else {
    a->start = at(now.ms - seek.ms / a->rate);
  }
  if (!active(a, now)) {
    a->start = UNRESOLVED;
  }
  a->previous_current = UNRESOLVED;
  return GMARK_ANIM_OK;
}

/* "Set the current time". */
static GMARK_Anim_Status do_set_current_time(GMARK_Anim_Animation * a, GMARK_Anim_Time seek, GMARK_Anim_Time now) {
  GMARK_Anim_Status st = silently_set_current_time(a, seek, now);
  if (st != GMARK_ANIM_OK) {
    return st;
  }
  if (a->pending_pause) {
    a->hold = seek;
    apply_pending_rate(a);
    a->start = UNRESOLVED;
    a->pending_pause = false;
    resolve_ready(a);
  }
  update_finished(a, now, true, false);
  return GMARK_ANIM_OK;
}

/* "Play an animation". */
static GMARK_Anim_Status do_play(GMARK_Anim_Animation * a, GMARK_Anim_Time now, bool auto_rewind) {
  const bool aborted_pause = a->pending_pause;
  bool has_pending_ready_promise = false;
  GMARK_Anim_Time seek = UNRESOLVED;
  const GMARK_Anim_Time cur = current_time(a, now, true);
  const double r = effective_rate(a);
  const double end = effect_end(a);
  /* Web Animations 2, "Playing an animation": "Let enable seek be true if the auto-rewind flag is true and has finite timeline is false": an animation on a progress-based timeline is not seeked, its start
   * time is aligned with its attachment range when the timeline updates (auto_align()) */
  const bool has_finite = finite_timeline(a);
  const bool enable_seek = auto_rewind && !has_finite;
  if (enable_seek) {
    if (r >= 0 && (!cur.resolved || cur.ms < 0 || cur.ms >= end)) {
      seek = at(0.0);
    } else if (r < 0 && (!cur.resolved || cur.ms <= 0 || cur.ms > end)) {
      if (is_infinite(end)) {
        return GMARK_ANIM_INVALID_STATE;
      }
      seek = at(end);
    }
  }
  if (!has_finite && !seek.resolved && !a->start.resolved && !cur.resolved) {
    seek = at(0.0);
  }
  if (reserve_room(a) != GMARK_ANIM_OK) {
    return GMARK_ANIM_OOM;
  }
  if (seek.resolved) {
    a->hold = seek;
  }
  /* the animation that has no current time is played in the same way with the flag false, which is how `animation-play-state: running` plays the CSS animation that a style change event makes (CSS Animations 2,
   * "The animation-play-state property"): the same reading (css_readings.h), because the procedure written for the flag aborts for an animation that has nothing to hold */
  const bool aligns = has_finite && (auto_rewind || (GMARK_CSS_READING_PLAY_ON_FINITE_ALWAYS_SCHEDULES && !cur.resolved));
  if (aligns) {
    /* "Set the flag auto align start time to true. Set the animation's hold time to previous current time." */
    a->auto_align = true;
    a->hold = cur;
  }
  if (a->hold.resolved) {
    a->start = UNRESOLVED;
  }
  if (a->pending_play || a->pending_pause) {
    a->pending_play = false;
    a->pending_pause = false;
    has_pending_ready_promise = true;
  }
  if (!a->hold.resolved && !seek.resolved && !aborted_pause && !a->has_pending_rate && !(GMARK_CSS_READING_PLAY_ON_FINITE_ALWAYS_SCHEDULES && aligns)) {
    return GMARK_ANIM_OK;
  }
  if (!has_pending_ready_promise) {
    new_ready_promise(a, GMARK_ANIM_PROMISE_PENDING);
  }
  a->pending_play = true;
  update_finished(a, now, false, false);
  return GMARK_ANIM_OK;
}

/* "Pause an animation". */
static GMARK_Anim_Status do_pause(GMARK_Anim_Animation * a, GMARK_Anim_Time now) {
  if (a->pending_pause || play_state(a, now) == GMARK_ANIM_PLAY_PAUSED) {
    return GMARK_ANIM_OK;
  }
  GMARK_Anim_Time seek = UNRESOLVED;
  /* Web Animations 2, "Pausing an animation": the seek is only for an animation that has no finite timeline; one that has, and has no current time, aligns its start time with the attachment range */
  const bool has_finite = finite_timeline(a);
  const bool no_time = !current_time(a, now, true).resolved;
  if (no_time && !has_finite) {
    if (a->rate >= 0) {
      seek = at(0.0);
    } else if (is_infinite(effect_end(a))) {
      return GMARK_ANIM_INVALID_STATE;
    } else {
      seek = at(effect_end(a));
    }
  }
  if (reserve_room(a) != GMARK_ANIM_OK) {
    return GMARK_ANIM_OOM;
  }
  if (seek.resolved) {
    a->hold = seek;
  }
  if (has_finite && no_time) {
    a->auto_align = true;
  }
  bool has_pending_ready_promise = false;
  if (a->pending_play) {
    a->pending_play = false;
    has_pending_ready_promise = true;
  }
  if (!has_pending_ready_promise) {
    new_ready_promise(a, GMARK_ANIM_PROMISE_PENDING);
  }
  a->pending_pause = true;
  update_finished(a, now, false, false);
  return GMARK_ANIM_OK;
}

/* "Reset an animation's pending tasks". */
static void reset_pending_tasks(GMARK_Anim_Animation * a) {
  if (!a->pending_play && !a->pending_pause) {
    return;
  }
  a->pending_play = false;
  a->pending_pause = false;
  apply_pending_rate(a);
  if (a->ready == GMARK_ANIM_PROMISE_PENDING) {
    a->ready = GMARK_ANIM_PROMISE_REJECTED;
    (void)push_note(a, GMARK_ANIM_NOTE_READY_REJECT, a->ready_generation);
  }
  new_ready_promise(a, GMARK_ANIM_PROMISE_RESOLVED);
}

/* "Cancel an animation". */
static void do_cancel(GMARK_Anim_Animation * a, GMARK_Anim_Time now) {
  if (play_state(a, now) != GMARK_ANIM_PLAY_IDLE) {
    a->idle_from = current_time(a, now, true);
    reset_pending_tasks(a);
    if (!a->cancelled) {
      a->cancelled = true;
      a->cancelled_at = a->idle_from;
    }
    if (a->finished == GMARK_ANIM_PROMISE_PENDING) {
      a->finished = GMARK_ANIM_PROMISE_REJECTED;
      (void)push_note(a, GMARK_ANIM_NOTE_FINISHED_REJECT, a->finished_generation);
    }
    a->finished_generation++;
    a->finished = GMARK_ANIM_PROMISE_PENDING;
    const GMARK_Anim_Time tt = timeline_time(a, now);
    /* with a document timeline the event waits in the queue of the document, scheduled at the timeline time; a progress-based timeline has no conversion to an origin-relative time */
    const GMARK_Anim_Time sched = a->timeline == GMARK_ANIM_TIMELINE_DOCUMENT ? tt : UNRESOLVED;
    (void)push_event(a, GMARK_ANIM_EVENT_CANCEL, UNRESOLVED, tt, sched);
  }
  a->hold = UNRESOLVED;
  a->start = UNRESOLVED;
  a->auto_align = false;
}

/* "Finish an animation". */
static GMARK_Anim_Status do_finish(GMARK_Anim_Animation * a, GMARK_Anim_Time now) {
  const double r = effective_rate(a);
  if (r == 0.0 || (r > 0 && is_infinite(effect_end(a)))) {
    return GMARK_ANIM_INVALID_STATE;
  }
  if (reserve_room(a) != GMARK_ANIM_OK) {
    return GMARK_ANIM_OOM;
  }
  const bool was_idle = play_state(a, now) == GMARK_ANIM_PLAY_IDLE;
  apply_pending_rate(a);
  const double limit = a->rate > 0 ? effect_end(a) : 0.0;
  (void)silently_set_current_time(a, at(limit), now);
  if (!a->start.resolved && active(a, now)) {
    a->start = at(now.ms - limit / a->rate);
  }
  if (a->pending_pause && a->start.resolved) {
    /* "Let the hold time be unresolved, except in the case when the animation was previously idle" */
    if (!was_idle) {
      a->hold = UNRESOLVED;
    }
    a->pending_pause = false;
    resolve_ready(a);
  }
  if (a->pending_play && a->start.resolved) {
    a->pending_play = false;
    resolve_ready(a);
  }
  update_finished(a, now, true, true);
  return GMARK_ANIM_OK;
}

/* "Set the playback rate". */
static void do_set_playback_rate(GMARK_Anim_Animation * a, double rate, GMARK_Anim_Time now) {
  a->has_pending_rate = false;
  const GMARK_Anim_Time previous_time = current_time(a, now, true);
  const double previous_rate = effective_rate(a);
  a->rate = rate;
  if (a->timeline == GMARK_ANIM_TIMELINE_DOCUMENT && previous_time.resolved) {
    (void)do_set_current_time(a, previous_time, now);
  } else if (a->timeline != GMARK_ANIM_TIMELINE_NONE && a->timeline != GMARK_ANIM_TIMELINE_DOCUMENT && a->start.resolved && !is_infinite(effect_end(a)) &&
             ((previous_rate < 0 && rate >= 0) || (previous_rate >= 0 && rate < 0))) {
    a->start = at(effect_end(a) - a->start.ms);
  }
  update_finished(a, now, true, false);
}

/* "Seamlessly update the playback rate". */
static GMARK_Anim_Status do_update_playback_rate(GMARK_Anim_Animation * a, double rate, GMARK_Anim_Time now) {
  const GMARK_Anim_Play_State previous = play_state(a, now);
  a->has_pending_rate = true;
  a->pending_rate = rate;
  if (a->pending_play || a->pending_pause) {
    return GMARK_ANIM_OK;
  }
  if (previous == GMARK_ANIM_PLAY_IDLE || previous == GMARK_ANIM_PLAY_PAUSED || !current_time(a, now, true).resolved) {
    apply_pending_rate(a);
    return GMARK_ANIM_OK;
  }
  if (previous == GMARK_ANIM_PLAY_FINISHED) {
    const GMARK_Anim_Time unconstrained = current_time(a, now, false);
    /* "timeline time - (unconstrained current time / pending playback rate)": unresolved when either is */
    a->start = (active(a, now) && unconstrained.resolved) ? (a->pending_rate == 0.0 ? at(now.ms) : at(now.ms - unconstrained.ms / a->pending_rate)) : UNRESOLVED;
    apply_pending_rate(a);
    update_finished(a, now, false, false);
    return GMARK_ANIM_OK;
  }
  return do_play(a, now, false);
}

/* The public entry points reserve room for the notes and events of one call before they change anything. */
#define ENTER(a) \
  do { \
    if (!(a)) { \
      return GMARK_ANIM_INVALID; \
    } \
    if (reserve_room(a) != GMARK_ANIM_OK) { \
      return GMARK_ANIM_OOM; \
    } \
  } while (0)

GMARK_Anim_Status gmark_anim_animation_css_pause(GMARK_Anim_Animation * a, GMARK_Anim_Time now) {
  ENTER(a);
  now = clock_now(a, now);
  return do_pause(a, now);
}

GMARK_Anim_Status gmark_anim_animation_reserve(GMARK_Anim_Animation * a) {
  ENTER(a);
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_animation_reserve_calls(GMARK_Anim_Animation * a, size_t calls) {
  if (!a || calls == 0 || calls > 1024) {
    return GMARK_ANIM_INVALID;
  }
  return reserve_room_for(a, calls) == GMARK_ANIM_OK ? GMARK_ANIM_OK : GMARK_ANIM_OOM;
}

GMARK_Anim_Status gmark_anim_animation_new(const GMARK_Allocator * allocator, GMARK_Anim_Timeline_Kind timeline, GMARK_Anim_Animation ** out) {
  if (!out || (timeline != GMARK_ANIM_TIMELINE_NONE && timeline != GMARK_ANIM_TIMELINE_DOCUMENT && timeline != GMARK_ANIM_TIMELINE_PROGRESS)) {
    return GMARK_ANIM_INVALID;
  }
  *out = NULL;
  GMARK_Allocator al = allocator ? *allocator : *gmark_allocator_default();
  GMARK_Anim_Animation * a = gmark_allocator_calloc(&al, 1, sizeof *a);
  if (!a) {
    return GMARK_ANIM_OOM;
  }
  a->alloc = al;
  a->timeline = timeline;
  a->rate = 1.0;
  a->range_start = 0.0;
  a->range_end = 100.0;
  a->range_start_offset.normal = true;
  a->range_end_offset.normal = true;
  a->hold = UNRESOLVED;
  a->start = UNRESOLVED;
  a->previous_current = UNRESOLVED;
  a->idle_from = UNRESOLVED;
  a->cancelled_at = UNRESOLVED;
  a->replace = GMARK_ANIM_REPLACE_ACTIVE;
  a->ready_generation = 1;
  a->ready = GMARK_ANIM_PROMISE_RESOLVED;
  a->finished_generation = 1;
  a->finished = GMARK_ANIM_PROMISE_PENDING;
  *out = a;
  return GMARK_ANIM_OK;
}

void gmark_anim_animation_free(GMARK_Anim_Animation * animation) {
  if (!animation) {
    return;
  }
  GMARK_Allocator al = animation->alloc;
  gmark_allocator_free(&al, animation->notes);
  gmark_allocator_free(&al, animation->events);
  gmark_allocator_free(&al, animation);
}

/* Schedule a pending play task, as "play an animation" does where it has no ready promise of its own to keep: the task that is waiting stays, and a new ready promise is made for one that is not. */
static void schedule_play_task(GMARK_Anim_Animation * a) {
  if (!a->pending_play && !a->pending_pause) {
    new_ready_promise(a, GMARK_ANIM_PROMISE_PENDING);
  }
  a->pending_pause = false;
  a->pending_play = true;
}

/* Web Animations 2, "Setting the timeline of an animation". `old_now` is the current time of the timeline the animation is leaving, `new_now` that of the one it gets. */
GMARK_Anim_Status gmark_anim_animation_set_timeline_at(GMARK_Anim_Animation * a, GMARK_Anim_Timeline_Kind kind, bool same_object, GMARK_Anim_Time old_now, GMARK_Anim_Time new_now) {
  ENTER(a);
  if (kind != GMARK_ANIM_TIMELINE_NONE && kind != GMARK_ANIM_TIMELINE_DOCUMENT && kind != GMARK_ANIM_TIMELINE_PROGRESS) {
    return GMARK_ANIM_INVALID;
  }
  if (same_object && kind == a->timeline) {
    return GMARK_ANIM_OK;
  }
  const GMARK_Anim_Play_State previous_state = play_state(a, old_now);
  const GMARK_Anim_Time previous_time = current_time(a, old_now, true);
  /* "Set previous progress": unresolved, zero for an end time of zero, else the current time over the end time */
  GMARK_Anim_Time previous_progress = UNRESOLVED;
  if (previous_time.resolved) {
    previous_progress = at(effect_end(a) == 0.0 ? 0.0 : previous_time.ms / effect_end(a));
  }
  const bool from_finite = finite_timeline(a);
  if (kind == GMARK_ANIM_TIMELINE_NONE && previous_state != GMARK_ANIM_PLAY_IDLE && a->start.resolved) {
    /* an animation that loses its timeline while it plays has no current time any more: it is idle, from the time it had */
    a->idle_from = previous_time;
  }
  a->timeline = kind;
  refresh_end(a);   /* the end time of the effect is in the unit of the timeline it is on now */
  const bool to_finite = finite_timeline(a);
  if (to_finite) {
    apply_pending_rate(a);
    a->auto_align = true;
    a->start = UNRESOLVED;
    a->hold = UNRESOLVED;
    if (previous_state == GMARK_ANIM_PLAY_FINISHED || previous_state == GMARK_ANIM_PLAY_RUNNING) {
      schedule_play_task(a);
    }
    if (previous_state == GMARK_ANIM_PLAY_PAUSED && previous_progress.resolved) {
      a->hold = at(previous_progress.ms * effect_end(a));
    }
  }
  else if (from_finite && previous_progress.resolved) {
    (void)do_set_current_time(a, at(previous_progress.ms * effect_end(a)), new_now);
  }
  if (a->start.resolved) {
    a->hold = UNRESOLVED;
  }
  update_finished(a, new_now, false, false);
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_animation_set_timeline(GMARK_Anim_Animation * a, GMARK_Anim_Timeline_Kind kind, GMARK_Anim_Time now) {
  if (!a) {
    return GMARK_ANIM_INVALID;
  }
  return gmark_anim_animation_set_timeline_at(a, kind, true, now, now);
}

GMARK_Anim_Status gmark_anim_animation_set_attachment_range(GMARK_Anim_Animation * a, double start, double end, GMARK_Anim_Time now) {
  ENTER(a);
  now = clock_now(a, now);
  if (!(start == start) || !(end == end) || start > DBL_MAX || end > DBL_MAX || start < -DBL_MAX || end < -DBL_MAX || end < start) {
    return GMARK_ANIM_INVALID;
  }
  a->range_start = start;
  a->range_end = end;
  refresh_end(a);
  update_finished(a, now, false, false);
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_animation_auto_align(GMARK_Anim_Animation * a, GMARK_Anim_Time now) {
  ENTER(a);
  now = clock_now(a, now);
  /* "Calculating an auto-aligned start time" (Web Animations 2, "Auto-aligning the start time"): every abort is a no-op */
  if (!a->auto_align || !active(a, now)) {
    return GMARK_ANIM_OK;
  }
  const GMARK_Anim_Play_State state = play_state(a, now);
  if (state == GMARK_ANIM_PLAY_IDLE || (state == GMARK_ANIM_PLAY_PAUSED && a->hold.resolved)) {
    return GMARK_ANIM_OK;
  }
  a->start = at(effective_rate(a) >= 0 ? a->range_start : a->range_end);
  apply_pending_rate(a);
  a->hold = UNRESOLVED;
  update_finished(a, now, false, false);
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_animation_set_auto_align(GMARK_Anim_Animation * a, bool auto_align) {
  if (!a) {
    return GMARK_ANIM_INVALID;
  }
  a->auto_align = auto_align;
  return GMARK_ANIM_OK;
}

GMARK_Anim_Time gmark_anim_animation_clock(const GMARK_Anim_Animation * a, GMARK_Anim_Time document_now) {
  if (!a || a->timeline == GMARK_ANIM_TIMELINE_NONE) {
    return UNRESOLVED;
  }
  if (a->timeline == GMARK_ANIM_TIMELINE_PROGRESS) {
    return a->progress ? gmark_anim_timeline_time(a->progress) : UNRESOLVED;
  }
  return document_now;
}

/* The attachment range an animation's offsets give on its timeline, in the timeline's percent; the whole timeline for a timeline that is inactive (the range is read again when it is not). */
static void range_from_offsets(GMARK_Anim_Animation * a) {
  double s, e;
  if (a->progress && gmark_anim_timeline_attachment_range(a->progress, &a->range_start_offset, &a->range_end_offset, &s, &e)) {
    a->range_start = s;
    a->range_end = e;
  }
}

GMARK_Anim_Status gmark_anim_animation_attach_timeline(GMARK_Anim_Animation * a, const GMARK_Anim_Timeline * timeline, const GMARK_Anim_Range_Offset * start, const GMARK_Anim_Range_Offset * end,
    GMARK_Anim_Time document_now) {
  ENTER(a);
  if (!timeline || (timeline->kind != GMARK_ANIM_TIMELINE_SCROLL && timeline->kind != GMARK_ANIM_TIMELINE_VIEW)) {
    return GMARK_ANIM_INVALID;
  }
  const GMARK_Anim_Time old_now = gmark_anim_animation_clock(a, document_now);
  const bool same = a->timeline == GMARK_ANIM_TIMELINE_PROGRESS && a->progress == timeline;
  const GMARK_Anim_Range_Offset normal = {true, GMARK_ANIM_RANGE_ENTIRE, 0.0, 0.0};
  a->range_start_offset = start ? *start : normal;
  a->range_end_offset = end ? *end : normal;
  a->progress = timeline;
  range_from_offsets(a);
  if (same) {
    refresh_end(a);
    update_finished(a, gmark_anim_timeline_time(timeline), false, false);
    return GMARK_ANIM_OK;
  }
  return gmark_anim_animation_set_timeline_at(a, GMARK_ANIM_TIMELINE_PROGRESS, false, old_now, gmark_anim_timeline_time(timeline));
}

GMARK_Anim_Status gmark_anim_animation_detach_timeline(GMARK_Anim_Animation * a, GMARK_Anim_Timeline_Kind kind, GMARK_Anim_Time document_now) {
  ENTER(a);
  if (kind != GMARK_ANIM_TIMELINE_NONE && kind != GMARK_ANIM_TIMELINE_DOCUMENT) {
    return GMARK_ANIM_INVALID;
  }
  const GMARK_Anim_Time old_now = gmark_anim_animation_clock(a, document_now);
  const bool was = a->timeline == GMARK_ANIM_TIMELINE_PROGRESS;
  GMARK_Anim_Status st = gmark_anim_animation_set_timeline_at(a, kind, false, old_now, kind == GMARK_ANIM_TIMELINE_DOCUMENT ? document_now : UNRESOLVED);
  if (st == GMARK_ANIM_OK && was) {
    a->progress = NULL;
    a->range_start = 0.0;
    a->range_end = 100.0;
  }
  return st;
}

GMARK_Anim_Status gmark_anim_animation_timeline_updated(GMARK_Anim_Animation * a) {
  ENTER(a);
  if (a->timeline != GMARK_ANIM_TIMELINE_PROGRESS || !a->progress) {
    return GMARK_ANIM_OK;
  }
  const GMARK_Anim_Time now = gmark_anim_timeline_time(a->progress);
  range_from_offsets(a);
  refresh_end(a);
  /* the order of "Frame Calculation Details": the timelines update, then the start time of each attached animation is aligned */
  if (a->auto_align && now.resolved) {
    const GMARK_Anim_Play_State state = play_state(a, now);
    if (state != GMARK_ANIM_PLAY_IDLE && !(state == GMARK_ANIM_PLAY_PAUSED && a->hold.resolved)) {
      a->start = at(effective_rate(a) >= 0 ? a->range_start : a->range_end);
      apply_pending_rate(a);
      a->hold = UNRESOLVED;
    }
  }
  update_finished(a, now, false, false);
  return GMARK_ANIM_OK;
}

const GMARK_Anim_Timeline * gmark_anim_animation_progress_timeline(const GMARK_Anim_Animation * a) {
  return (a && a->timeline == GMARK_ANIM_TIMELINE_PROGRESS) ? a->progress : NULL;
}

bool gmark_anim_animation_range_offsets(const GMARK_Anim_Animation * a, GMARK_Anim_Range_Offset * start, GMARK_Anim_Range_Offset * end) {
  if (!a || a->timeline != GMARK_ANIM_TIMELINE_PROGRESS || !a->progress) {
    return false;
  }
  if (start) {
    *start = a->range_start_offset;
  }
  if (end) {
    *end = a->range_end_offset;
  }
  return true;
}

GMARK_Anim_Status gmark_anim_animation_set_range_offsets(GMARK_Anim_Animation * a, const GMARK_Anim_Range_Offset * start, const GMARK_Anim_Range_Offset * end) {
  ENTER(a);
  if (start) {
    a->range_start_offset = *start;
  }
  if (end) {
    a->range_end_offset = *end;
  }
  if (a->timeline == GMARK_ANIM_TIMELINE_PROGRESS && a->progress) {
    return gmark_anim_animation_timeline_updated(a);
  }
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_animation_used_timing(const GMARK_Anim_Animation * a, GMARK_Anim_Effect_Timing * out) {
  if (!a || !out || !a->has_effect) {
    return GMARK_ANIM_INVALID;
  }
  return used_timing(a, out);
}

GMARK_Anim_Status gmark_anim_animation_validate_time(const GMARK_Anim_Animation * a, bool is_percent) {
  if (!a) {
    return GMARK_ANIM_INVALID;
  }
  /* "Validating a CSSNumberish time": a progress-based timeline takes percentages, any other timeline takes durations */
  return is_percent == finite_timeline(a) ? GMARK_ANIM_OK : GMARK_ANIM_TYPE_ERROR;
}

bool gmark_anim_animation_idle_from(const GMARK_Anim_Animation * a, GMARK_Anim_Time * out) {
  if (!a || !out || !a->idle_from.resolved) {
    return false;
  }
  *out = a->idle_from;
  return true;
}

bool anim_animation_take_cancelled(GMARK_Anim_Animation * a, GMARK_Anim_Time * at) {
  if (!a->cancelled) {
    return false;
  }
  a->cancelled = false;
  *at = a->cancelled_at;
  return true;
}

GMARK_Anim_Status gmark_anim_animation_set_effect(GMARK_Anim_Animation * a, const GMARK_Anim_Effect_Timing * timing, GMARK_Anim_Time now) {
  ENTER(a);
  now = clock_now(a, now);
  if (timing) {
    GMARK_Anim_Status st = gmark_anim_timing_validate(timing);
    if (st != GMARK_ANIM_OK) {
      return st;
    }
    GMARK_Anim_Computed_Timing c;
    st = gmark_anim_computed_timing(timing, UNRESOLVED, 1.0, false, &c);
    if (st != GMARK_ANIM_OK) {
      return st;
    }
    a->timing = *timing;
    a->has_effect = true;
    refresh_end(a);
  } else {
    a->has_effect = false;
    a->effect_end = 0.0;
  }
  update_finished(a, now, false, false);
  return GMARK_ANIM_OK;
}

GMARK_Anim_Effect * gmark_anim_animation_effect(const GMARK_Anim_Animation * a) {
  return a ? a->effect_obj : NULL;
}

GMARK_Anim_Status gmark_anim_animation_get_timing(const GMARK_Anim_Animation * a, GMARK_Anim_Effect_Timing * out) {
  if (!a || !out || !a->has_effect) {
    return GMARK_ANIM_INVALID;
  }
  *out = a->timing;
  return GMARK_ANIM_OK;
}

void anim_effect_put(GMARK_Anim_Animation * a, GMARK_Anim_Effect * effect) {
  a->effect_obj = effect;
}

GMARK_Anim_Status gmark_anim_animation_update_effect_timing(GMARK_Anim_Animation * a, const GMARK_Anim_Optional_Timing * input, GMARK_Anim_Time now) {
  ENTER(a);
  now = clock_now(a, now);
  if (!input || !a->has_effect) {
    return GMARK_ANIM_INVALID;
  }
  GMARK_Anim_Effect_Timing next = a->timing;
  GMARK_Anim_Status st = gmark_anim_timing_update(&next, input);
  if (st != GMARK_ANIM_OK) {
    return st;
  }
  GMARK_Anim_Computed_Timing c;
  st = gmark_anim_computed_timing(&next, UNRESOLVED, 1.0, false, &c);
  if (st != GMARK_ANIM_OK) {
    return st;
  }
  a->timing = next;
  refresh_end(a);
  update_finished(a, now, false, false);
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_animation_state(const GMARK_Anim_Animation * a, GMARK_Anim_Time now, GMARK_Anim_Animation_State * out) {
  if (!a || !out) {
    return GMARK_ANIM_INVALID;
  }
  memset(out, 0, sizeof *out);
  now = clock_now(a, now);
  out->current_time = current_time(a, now, true);
  out->start_time = a->start;
  out->hold_time = a->hold;
  out->play_state = play_state(a, now);
  out->replace_state = a->replace;
  out->pending = a->pending_play || a->pending_pause;
  out->pending_play = a->pending_play;
  out->pending_pause = a->pending_pause;
  out->playback_rate = a->rate;
  out->has_pending_rate = a->has_pending_rate;
  out->pending_rate = a->pending_rate;
  out->effective_rate = effective_rate(a);
  out->effect_end = effect_end(a);
  out->has_effect = a->has_effect;
  out->timeline = a->timeline;
  out->ready_generation = a->ready_generation;
  out->ready = a->ready;
  out->finished_generation = a->finished_generation;
  out->finished = a->finished;
  out->play_state_override = a->play_state_override;
  out->auto_align = a->auto_align;
  out->range_start = a->range_start;
  out->range_end = a->range_end;
  /* Web Animations 2, "Calculating the overall progress of an animation" */
  if (a->has_effect && out->current_time.resolved) {
    const double end = effect_end(a), cur = out->current_time.ms;
    out->has_overall_progress = true;
    if (end == 0.0) {
      out->overall_progress = cur < 0.0 ? 0.0 : 1.0;
    } else if (is_infinite(end)) {
      out->overall_progress = 0.0;
    } else {
      const double p = cur / end;
      out->overall_progress = p < 0.0 ? 0.0 : (p > 1.0 ? 1.0 : p);
    }
  }
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_animation_set_current_time(GMARK_Anim_Animation * a, GMARK_Anim_Time seek, GMARK_Anim_Time now) {
  ENTER(a);
  now = clock_now(a, now);
  return do_set_current_time(a, seek, now);
}

GMARK_Anim_Status gmark_anim_animation_set_start_time(GMARK_Anim_Animation * a, GMARK_Anim_Time start, GMARK_Anim_Time now) {
  ENTER(a);
  now = clock_now(a, now);
  const bool was_paused = play_state(a, now) == GMARK_ANIM_PLAY_PAUSED;
  /* "Set the start time" */
  if (!active(a, now) && start.resolved) {
    a->hold = UNRESOLVED;
  }
  a->auto_align = false;   /* "Set auto align start time to false" */
  const GMARK_Anim_Time previous = current_time(a, now, true);
  apply_pending_rate(a);
  a->start = start;
  if (start.resolved) {
    if (a->rate != 0.0) {
      a->hold = UNRESOLVED;
    }
  } else {
    a->hold = previous;
  }
  if (a->pending_play || a->pending_pause) {
    a->pending_play = false;
    a->pending_pause = false;
    resolve_ready(a);
  }
  update_finished(a, now, true, false);
  if (was_paused != (play_state(a, now) == GMARK_ANIM_PLAY_PAUSED)) {
    a->play_state_override = true;
  }
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_animation_play(GMARK_Anim_Animation * a, GMARK_Anim_Time now) {
  ENTER(a);
  now = clock_now(a, now);
  const GMARK_Anim_Status st = do_play(a, now, true);
  a->play_state_override = a->play_state_override || st == GMARK_ANIM_OK;
  return st;
}

GMARK_Anim_Status gmark_anim_animation_play_from(GMARK_Anim_Animation * a, GMARK_Anim_Time now) {
  ENTER(a);
  now = clock_now(a, now);
  return do_play(a, now, false);
}

GMARK_Anim_Status gmark_anim_animation_restore(GMARK_Anim_Animation * a, const GMARK_Anim_Restore * state, GMARK_Anim_Time now) {
  ENTER(a);
  now = clock_now(a, now);
  if (!state || (state->pending_play && state->pending_pause)) {
    return GMARK_ANIM_INVALID;
  }
  a->hold = state->hold_time;
  a->start = state->start_time;
  a->previous_current = UNRESOLVED;
  if (state->pending_play || state->pending_pause) {
    a->pending_play = state->pending_play;
    a->pending_pause = state->pending_pause;
    new_ready_promise(a, GMARK_ANIM_PROMISE_PENDING);
  }
  update_finished(a, now, false, false);
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_animation_pause(GMARK_Anim_Animation * a, GMARK_Anim_Time now) {
  ENTER(a);
  now = clock_now(a, now);
  const GMARK_Anim_Status st = do_pause(a, now);
  a->play_state_override = a->play_state_override || st == GMARK_ANIM_OK;
  return st;
}

GMARK_Anim_Status gmark_anim_animation_finish(GMARK_Anim_Animation * a, GMARK_Anim_Time now) {
  ENTER(a);
  now = clock_now(a, now);
  return do_finish(a, now);
}

GMARK_Anim_Status gmark_anim_animation_cancel(GMARK_Anim_Animation * a, GMARK_Anim_Time now) {
  ENTER(a);
  now = clock_now(a, now);
  do_cancel(a, now);
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_animation_reverse(GMARK_Anim_Animation * a, GMARK_Anim_Time now) {
  ENTER(a);
  now = clock_now(a, now);
  /* "Reverse an animation" */
  if (!active(a, now)) {
    return GMARK_ANIM_INVALID_STATE;
  }
  const bool original_has = a->has_pending_rate;
  const double original = a->pending_rate;
  const double inverse = -effective_rate(a);
  a->has_pending_rate = true;
  a->pending_rate = inverse;
  const bool was_paused = play_state(a, now) == GMARK_ANIM_PLAY_PAUSED;
  GMARK_Anim_Status st = do_play(a, now, true);
  if (st != GMARK_ANIM_OK) {
    a->has_pending_rate = original_has;
    a->pending_rate = original;
  }
  else if (was_paused != (play_state(a, now) == GMARK_ANIM_PLAY_PAUSED)) {
    a->play_state_override = true;
  }
  return st;
}

GMARK_Anim_Status gmark_anim_animation_set_playback_rate(GMARK_Anim_Animation * a, double rate, GMARK_Anim_Time now) {
  ENTER(a);
  now = clock_now(a, now);
  if (!(rate == rate) || rate > DBL_MAX || rate < -DBL_MAX) {
    return GMARK_ANIM_TYPE_ERROR;
  }
  do_set_playback_rate(a, rate, now);
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_animation_update_playback_rate(GMARK_Anim_Animation * a, double rate, GMARK_Anim_Time now) {
  ENTER(a);
  now = clock_now(a, now);
  if (!(rate == rate) || rate > DBL_MAX || rate < -DBL_MAX) {
    return GMARK_ANIM_TYPE_ERROR;
  }
  return do_update_playback_rate(a, rate, now);
}

GMARK_Anim_Status gmark_anim_animation_persist(GMARK_Anim_Animation * a) {
  if (!a) {
    return GMARK_ANIM_INVALID;
  }
  a->replace = GMARK_ANIM_REPLACE_PERSISTED;
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_animation_remove_replaced(GMARK_Anim_Animation * a, GMARK_Anim_Time now, bool * removed) {
  ENTER(a);
  now = clock_now(a, now);
  if (removed) {
    *removed = false;
  }
  if (play_state(a, now) != GMARK_ANIM_PLAY_FINISHED || a->replace == GMARK_ANIM_REPLACE_REMOVED || a->timeline != GMARK_ANIM_TIMELINE_DOCUMENT || !a->has_effect) {
    return GMARK_ANIM_OK;
  }
  /* "in effect": the active time of the effect is resolved */
  GMARK_Anim_Computed_Timing c;
  GMARK_Anim_Effect_Timing used;
  GMARK_Anim_Status st = used_timing(a, &used);
  if (st == GMARK_ANIM_OK) {
    st = gmark_anim_computed_timing(&used, current_time(a, now, true), a->rate, false, &c);
  }
  if (st != GMARK_ANIM_OK || !c.in_effect || a->replace != GMARK_ANIM_REPLACE_ACTIVE) {
    return st;
  }
  a->replace = GMARK_ANIM_REPLACE_REMOVED;
  const GMARK_Anim_Time tt = timeline_time(a, now);
  (void)push_event(a, GMARK_ANIM_EVENT_REMOVE, current_time(a, now, true), tt, tt);
  if (removed) {
    *removed = true;
  }
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_animation_run_pending(GMARK_Anim_Animation * a, GMARK_Anim_Time now) {
  ENTER(a);
  now = clock_now(a, now);
  if ((!a->pending_play && !a->pending_pause) || !active(a, now)) {
    return GMARK_ANIM_OK;
  }
  if (!a->hold.resolved && !a->start.resolved) {
    /* Web Animations 2, "Waiting for the associated effect": ready needs "the animation's hold time or start time is resolved": an animation on a progress-based timeline that has neither waits for the
     * timeline's update to align its start time (auto_align()) */
    return GMARK_ANIM_OK;
  }
  const double ready = now.ms;
  if (a->pending_pause) {
    /* the pending pause task */
    a->pending_pause = false;
    if (a->start.resolved && !a->hold.resolved) {
      a->hold = at((ready - a->start.ms) * a->rate);
    }
    apply_pending_rate(a);
    a->start = UNRESOLVED;
    resolve_ready(a);
    update_finished(a, now, false, false);
    return GMARK_ANIM_OK;
  }
  /* the pending play task */
  a->pending_play = false;
  if (a->hold.resolved) {
    apply_pending_rate(a);
    a->start = a->rate == 0.0 ? at(ready) : at(ready - a->hold.ms / a->rate);
    if (a->rate != 0.0) {
      a->hold = UNRESOLVED;
    }
  } else if (a->start.resolved && a->has_pending_rate) {
    const double match = (ready - a->start.ms) * a->rate;
    apply_pending_rate(a);
    if (a->rate == 0.0) {
      a->hold = at(match);
    }
    a->start = a->rate == 0.0 ? at(ready) : at(ready - match / a->rate);
  }
  resolve_ready(a);
  update_finished(a, now, false, false);
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_animation_checkpoint(GMARK_Anim_Animation * a, GMARK_Anim_Time now) {
  ENTER(a);
  now = clock_now(a, now);
  if (a->finish_microtask) {
    a->finish_microtask = false;
    finish_notification_steps(a, now);
  }
  return GMARK_ANIM_OK;
}

GMARK_Anim_Status gmark_anim_animation_update_finished(GMARK_Anim_Animation * a, GMARK_Anim_Time now) {
  ENTER(a);
  now = clock_now(a, now);
  update_finished(a, now, false, false);
  return GMARK_ANIM_OK;
}

size_t gmark_anim_animation_note_count(const GMARK_Anim_Animation * a) {
  return a ? a->n_notes : 0;
}

bool gmark_anim_animation_note_at(const GMARK_Anim_Animation * a, size_t index, GMARK_Anim_Note * out) {
  if (!a || !out || index >= a->n_notes) {
    return false;
  }
  *out = a->notes[index];
  return true;
}

void gmark_anim_animation_notes_clear(GMARK_Anim_Animation * a) {
  if (a) {
    a->n_notes = 0;
  }
}

size_t gmark_anim_animation_event_count(const GMARK_Anim_Animation * a) {
  return a ? a->n_events : 0;
}

GMARK_Anim_Status gmark_anim_animation_take_events(GMARK_Anim_Animation * a, uint64_t id, GMARK_Anim_Events * events) {
  if (!a || !events) {
    return GMARK_ANIM_INVALID;
  }
  GMARK_Anim_Status st = gmark_anim_events_reserve(events, a->n_events, 0);
  if (st != GMARK_ANIM_OK) {
    return st;
  }
  for (size_t i = 0; i < a->n_events; i++) {
    GMARK_Anim_Event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = a->events[i].type;
    ev.animation = id;
    ev.current_time = a->events[i].current;
    ev.timeline_time = a->events[i].timeline;
    ev.scheduled_time = a->events[i].scheduled;
    /* the room was reserved, so an append cannot fail: the list gets all of the events or none */
    (void)gmark_anim_events_append(events, &ev);
  }
  a->n_events = 0;
  return GMARK_ANIM_OK;
}
