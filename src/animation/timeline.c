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
 * Scroll and view progress timelines over host-supplied geometry (Scroll-driven Animations 1). Each function names the section it follows.
 */

#include <ghoti.io/markup/animation/timeline.h>

#include <stdint.h>

static const GMARK_Anim_Time UNRESOLVED = {false, 0.0};

/* A number that is neither an infinity nor a NaN: geometry the host measured is finite, and a value that is not is no geometry at all. */
static bool finite(double x) {
  return x == x && x > -1.7976931348623157e308 && x < 1.7976931348623157e308;
}

static bool scroll_active(const GMARK_Anim_Scroll_Geometry * g) {
  return g && g->scrollable && finite(g->scroll_offset) && finite(g->scrollable_size) && finite(g->container_size);
}

/* The distance the scroll container can scroll along the axis: "scrollable overflow size - scroll container size". */
static double scroll_range(const GMARK_Anim_Scroll_Geometry * g) {
  return g->scrollable_size - g->container_size;
}

/* "Calculating Progress for a Scroll Progress Timeline". */
GMARK_Anim_Time gmark_anim_scroll_timeline_time(const GMARK_Anim_Scroll_Geometry * g) {
  if (!scroll_active(g)) {
    return UNRESOLVED;
  }
  const double range = scroll_range(g);
  if (!(range > 0.0)) {
    /* "If the 0% position and 100% position coincide (i.e. the denominator ... is zero), the timeline is inactive"; a container whose content is smaller than it has no scrollable overflow */
    return UNRESOLVED;
  }
  GMARK_Anim_Time t = {true, g->scroll_offset / range * 100.0};
  return t;
}

/* The scroll offset at which `b`, scrolled past, has left `w` px of scrolling that did not carry it along: the inverse of `v - offset(v)`, where offset(v), the box's sticky offset, is
 * clamp(v - start_from, 0, S) - clamp(end_to - v, 0, E). That function is flat over each stretch, where `latest` picks the last offset of it and else the first. */
static double sticky_preimage(const GMARK_Anim_Sticky_Box * b, double w, bool latest) {
  const double ahead = b->start_to - b->start_from;
  double behind = b->end_to - b->end_from, end_to = b->end_to;
  if (ahead > 0.0 && behind > 0.0 && end_to > b->start_from) {
    /* the two hold the box over one stretch only by the rounding of the host's sums: the end side gives way ("the start edge wins") */
    end_to = b->start_from;
    behind = end_to - (b->end_from < end_to ? b->end_from : end_to);
  }
  if (behind > 0.0 && (latest ? w < end_to : w <= end_to)) {
    return w - behind;
  }
  if (ahead > 0.0 && (latest ? w >= b->start_from : w > b->start_from)) {
    return w + ahead;
  }
  return w;
}

/* The offset at which the subject, `u` px of scrolling carried past it unstuck, is: a box inside another sticks by what the outer one did not already take up, so the inverses apply from the innermost out. */
static double sticky_offset_of(const GMARK_Anim_Sticky_Box * boxes, size_t count, double u, bool latest) {
  for (size_t i = count; i > 0; i--) {
    u = sticky_preimage(&boxes[i - 1], u, latest);
  }
  return u;
}

bool gmark_anim_view_geometry_set_sticky(GMARK_Anim_View_Geometry * g, const GMARK_Anim_Sticky_Box * boxes, size_t count) {
  if (!g || (count && !boxes)) {
    return false;
  }
  const double s = g->subject_start, z = g->subject_size, c = g->scroller.container_size, a = g->inset_start, b = g->inset_end;
  if (count && !(finite(s) && finite(z) && finite(c) && finite(a) && finite(b))) {
    return false;
  }
  for (size_t i = 0; i < count; i++) {
    const GMARK_Anim_Sticky_Box * x = &boxes[i];
    if (!(finite(x->start_from) && finite(x->start_to) && finite(x->end_from) && finite(x->end_to) && x->start_to >= x->start_from && x->end_to >= x->end_from)) {
      return false;
    }
  }
  GMARK_Anim_Sticky_Shift out = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
  if (count) {
    const double start_meets_end = s - c + b, end_meets_start = s + z - a, starts = s - a, ends = s + z - c + b;
    out.start_meets_end = sticky_offset_of(boxes, count, start_meets_end, true) - start_meets_end;
    out.end_meets_start = sticky_offset_of(boxes, count, end_meets_start, false) - end_meets_start;
    out.starts_first = sticky_offset_of(boxes, count, starts, false) - starts;
    out.starts_last = sticky_offset_of(boxes, count, starts, true) - starts;
    out.ends_first = sticky_offset_of(boxes, count, ends, false) - ends;
    out.ends_last = sticky_offset_of(boxes, count, ends, true) - ends;
  }
  g->sticky = out;
  return true;
}

static bool view_active(const GMARK_Anim_View_Geometry * g) {
  return g && g->has_subject && scroll_active(&g->scroller) && finite(g->subject_start) && finite(g->subject_size) && finite(g->inset_start) && finite(g->inset_end) &&
         finite(g->sticky.start_meets_end) && finite(g->sticky.end_meets_start) && finite(g->sticky.starts_first) && finite(g->sticky.starts_last) && finite(g->sticky.ends_first) && finite(g->sticky.ends_last) &&
         scroll_range(&g->scroller) > 0.0;
}

/* "View Progress Timeline Ranges". The distances are the offsets of the scrollport's start edge. The box is at `s - p` in the scrollport, the visibility range is `[a, c - b]` of it (c the scroller's size, a and b the
 * insets): a start edge coincides with the end of the range at `s - p = c - b`, with its start at `s - p = a`, and the end border edge at `s + z - p` the same way. */
bool gmark_anim_view_range(const GMARK_Anim_View_Geometry * g, GMARK_Anim_Range_Name name, double * out_start, double * out_end) {
  if (!view_active(g)) {
    return false;
  }
  const double s = g->subject_start, z = g->subject_size, c = g->scroller.container_size, a = g->inset_start, b = g->inset_end;
  const GMARK_Anim_Sticky_Shift * k = &g->sticky;
  const double cover_start = s - c + b + k->start_meets_end;   /* the latest position at which the start border edge meets the end edge of the range */
  const double cover_end = s + z - a + k->end_meets_start;     /* the earliest position at which the end border edge meets its start edge */
  /* the start edges coincide, and the end edges: a sticky box does over a stretch, whose first and last offsets the ranges take as they say */
  const double start_first = s - a + k->starts_first, start_last = s - a + k->starts_last;
  const double end_first = s + z - c + b + k->ends_first, end_last = s + z - c + b + k->ends_last;
  const double contain_start = start_first < end_first ? start_first : end_first;   /* "the earliest position at which either" */
  const double contain_end = start_last > end_last ? start_last : end_last;         /* "the latest position at which either" */
  double lo, hi;
  switch (name) {
  case GMARK_ANIM_RANGE_ENTIRE:
  case GMARK_ANIM_RANGE_COVER: lo = cover_start; hi = cover_end; break;
  case GMARK_ANIM_RANGE_CONTAIN: lo = contain_start; hi = contain_end; break;
  case GMARK_ANIM_RANGE_ENTRY: lo = cover_start; hi = contain_start; break;
  case GMARK_ANIM_RANGE_EXIT: lo = contain_end; hi = cover_end; break;
  case GMARK_ANIM_RANGE_ENTRY_CROSSING: lo = cover_start; hi = end_first; break;
  case GMARK_ANIM_RANGE_EXIT_CROSSING: lo = start_last; hi = cover_end; break;
  default: return false;
  }
  if (out_start) {
    *out_start = lo;
  }
  if (out_end) {
    *out_end = hi;
  }
  return true;
}

/* "Calculating Progress for a View Progress Timeline". */
GMARK_Anim_Time gmark_anim_view_timeline_time(const GMARK_Anim_View_Geometry * g) {
  double lo, hi;
  if (!gmark_anim_view_range(g, GMARK_ANIM_RANGE_COVER, &lo, &hi) || !(hi != lo)) {
    return UNRESOLVED;
  }
  GMARK_Anim_Time t = {true, (g->scroller.scroll_offset - lo) / (hi - lo) * 100.0};
  return t;
}

GMARK_Anim_Time gmark_anim_timeline_time(const GMARK_Anim_Timeline * tl) {
  if (!tl) {
    return UNRESOLVED;
  }
  return tl->kind == GMARK_ANIM_TIMELINE_VIEW ? gmark_anim_view_timeline_time(&tl->geometry) : gmark_anim_scroll_timeline_time(&tl->geometry.scroller);
}

bool gmark_anim_timeline_range(const GMARK_Anim_Timeline * tl, GMARK_Anim_Range_Name name, double * out_start, double * out_end) {
  if (!tl) {
    return false;
  }
  if (tl->kind == GMARK_ANIM_TIMELINE_VIEW) {
    return gmark_anim_view_range(&tl->geometry, name, out_start, out_end);
  }
  if (name != GMARK_ANIM_RANGE_ENTIRE || !scroll_active(&tl->geometry.scroller) || !(scroll_range(&tl->geometry.scroller) > 0.0)) {
    return false;
  }
  if (out_start) {
    *out_start = 0.0;
  }
  if (out_end) {
    *out_end = scroll_range(&tl->geometry.scroller);
  }
  return true;
}

bool gmark_anim_timeline_range_percent(const GMARK_Anim_Timeline * tl, const GMARK_Anim_Range_Offset * offset, bool is_end, double * out) {
  double t0, t1;
  if (!out || !gmark_anim_timeline_range(tl, GMARK_ANIM_RANGE_ENTIRE, &t0, &t1) || !(t1 != t0)) {
    return false;
  }
  double pct;
  if (!offset || offset->normal) {
    pct = is_end ? 100.0 : 0.0;
  }
  else {
    double lo = t0, hi = t1;
    if (offset->name != GMARK_ANIM_RANGE_ENTIRE && !gmark_anim_timeline_range(tl, offset->name, &lo, &hi)) {
      pct = is_end ? 100.0 : 0.0;   /* a range the timeline does not have */
      *out = pct;
      return true;
    }
    /* the position is `percent` of the named range from its start, and `length` px further; the timeline's own percentage of it */
    const double position = lo + (hi - lo) * offset->percent / 100.0 + offset->length;
    pct = (position - t0) / (t1 - t0) * 100.0;
  }
  *out = pct;
  return true;
}

bool gmark_anim_timeline_attachment_range(const GMARK_Anim_Timeline * tl, const GMARK_Anim_Range_Offset * start, const GMARK_Anim_Range_Offset * end, double * out_start, double * out_end) {
  double s, e;
  if (!gmark_anim_timeline_range_percent(tl, start, false, &s) || !gmark_anim_timeline_range_percent(tl, end, true, &e)) {
    return false;
  }
  if (e < s) {
    e = s;
  }
  if (out_start) {
    *out_start = s;
  }
  if (out_end) {
    *out_end = e;
  }
  return true;
}

bool gmark_anim_timeline_place_keyframe(const GMARK_Anim_Timeline * tl, double attach_start, double attach_end, GMARK_Anim_Range_Name name, double percent, double * offset) {
  if (!tl || !offset || !(attach_end > attach_start)) {
    return false;
  }
  double a, b, p;
  const GMARK_Anim_Range_Offset o = {false, name, percent, 0.0};
  if (!gmark_anim_timeline_range(tl, o.name, &a, &b) || !gmark_anim_timeline_range_percent(tl, &o, false, &p)) {
    return false;
  }
  const double v = (p - attach_start) / (attach_end - attach_start);
  if (!(v - v == 0.0)) {
    return false;
  }
  *offset = v;
  return true;
}

/* "Named Timeline Scoping and Lookup": the target timeline. */
const void * gmark_anim_timeline_lookup(const GMARK_Anim_Scope_Host * h, const void * element, const char * name, size_t length) {
  if (!h || !h->parent || !h->defines || !h->scopes || !h->last_defined_below || !element || !name) {
    return NULL;
  }
  const void * e = element;
  /* the specification's recursion on the parent is a loop: an element that defines the name is the answer; one that scopes it, or the document element, ends the lookup among its descendants; any
   * other asks its parent. The depth of a flat tree is the host's; a tree that is its own ancestor is a defect of the host, not looped on forever. */
  for (size_t guard = 0; e && guard < ((size_t)1 << 24); guard++) {
    if (h->defines(h->host, e, name, length)) {
      return e;
    }
    const void * parent = h->parent(h->host, e);
    if (!parent || h->scopes(h->host, e, name, length)) {
      return h->last_defined_below(h->host, e, name, length);
    }
    e = parent;
  }
  return NULL;
}
