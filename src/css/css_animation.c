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
 * The animation effects of an element (css_animation.h): the `animation-*` longhands of a computed style, coordinated with `animation-name`.
 */

#include <string.h>

#include <ghoti.io/markup/css/css_animation.h>

#include "css_compute_internal.h"

struct GMARK_CSS_Anim_List {
  GMARK_Allocator alloc;
  GMARK_CSS_Anim_Effect * effects;
  size_t count;
  char ** names;               ///< The copy of each effect's name (owned).
  char ** tnames;              ///< The copy of each effect's timeline name (owned; NULL for an effect that has none).
  GMARK_CSS_Easing ** easings; ///< Each effect's easing function (owned).
};

void gmark_css_anim_list_free(GMARK_CSS_Anim_List * list) {
  if (!list) {
    return;
  }
  const GMARK_Allocator a = list->alloc;
  for (size_t i = 0; i < list->count; i++) {
    if (list->names) {
      gmark_allocator_free(&a, list->names[i]);
    }
    if (list->easings) {
      gmark_css_easing_free(list->easings[i]);
    }
  }
  for (size_t i = 0; list->tnames && i < list->count; i++) {
    gmark_allocator_free(&a, list->tnames[i]);
  }
  gmark_allocator_free(&a, list->names);
  gmark_allocator_free(&a, list->tnames);
  gmark_allocator_free(&a, list->easings);
  gmark_allocator_free(&a, list->effects);
  gmark_allocator_free(&a, list);
}

size_t gmark_css_anim_list_count(const GMARK_CSS_Anim_List * list) {
  return list ? list->count : 0;
}

bool gmark_css_anim_list_at(const GMARK_CSS_Anim_List * list, size_t index, GMARK_CSS_Anim_Effect * out) {
  if (!list || !out || index >= list->count) {
    return false;
  }
  *out = list->effects[index];
  return true;
}

/// The items of a comma list value, or the value alone as the one item.
static void items_of(const GMARK_CSS_Value * root, const GMARK_CSS_Value ** items, size_t * n) {
  if (root->kind == GMARK_CSS_VAL_LIST && root->separator == GMARK_CSS_SEP_COMMA) {
    *items = root->children;
    *n = root->child_count;
  }
  else {
    *items = root;
    *n = 1;
  }
}

static bool is_keyword(const GMARK_CSS_Value * v, const char * word) {
  const size_t n = strlen(word);
  return v->kind == GMARK_CSS_VAL_KEYWORD && v->text.length == n && memcmp(v->text.data, word, n) == 0;
}

/// A <time> in milliseconds.
static bool time_ms(const GMARK_CSS_Value * v, double * ms) {
  double s = 0;
  if (v->kind == GMARK_CSS_VAL_DIMENSION && gmark_css_unit_to_canonical(v->unit, v->number, &s) && gmark_css_unit_type(v->unit) == GMARK_CSS_UNIT_TYPE_TIME) {
    *ms = s * 1000.0;
    return true;
  }
  return false;
}

/// One of the keywords of a table, as its index; -1 for none.
static int keyword_index(const GMARK_CSS_Value * v, const char * const * words, size_t count) {
  for (size_t i = 0; i < count; i++) {
    if (is_keyword(v, words[i])) {
      return (int)i;
    }
  }
  return -1;
}

typedef struct {
  const GMARK_CSS_Value * items;
  size_t n;
} coord;

static const GMARK_CSS_Value * pick(const coord * c, size_t i) {
  return &c->items[i % c->n];
}

static bool read_coord(const GMARK_CSS_Computed_Style * style, const char * name, coord * c) {
  const GMARK_CSS_Registry * r = style->cc->registry;
  const GMARK_CSS_Property_Id id = gmark_css_registry_find_property(r, name, strlen(name));
  if (!id) {
    return false;
  }
  const GMARK_CSS_Value * root = gmark_css_computed_root(style, id);
  if (!root) {
    return false;
  }
  items_of(root, &c->items, &c->n);
  return c->n > 0;
}

/// A <length-percentage> as `percent` of its percentage basis and `px` (computed lengths are px; a `calc()` of the two is read at the two bases 0 and 100: it is linear in them).
static bool length_percentage(const GMARK_CSS_Value * v, double * percent, double * px) {
  *percent = 0;
  *px = 0;
  double canonical = 0;
  switch (v->kind) {
  case GMARK_CSS_VAL_PERCENTAGE: *percent = v->number; return true;
  case GMARK_CSS_VAL_ZERO: return true;
  case GMARK_CSS_VAL_DIMENSION:
    if (gmark_css_unit_type(v->unit) == GMARK_CSS_UNIT_TYPE_LENGTH && gmark_css_unit_to_canonical(v->unit, v->number, &canonical)) {
      *px = canonical;
      return true;
    }
    return false;
  case GMARK_CSS_VAL_FUNCTION:
    if (v->math) {
      GMARK_CSS_Math_Env env;
      memset(&env, 0, sizeof env);
      env.has_percent_basis = true;
      double at0 = 0, at100 = 0;
      bool r0 = false, r100 = false;
      env.percent_basis = 0;
      if (gmark_css_math_resolve(v->math, &env, NULL, &at0, &r0) != GMARK_CSS_OK || !r0) {
        return false;
      }
      env.percent_basis = 100;
      if (gmark_css_math_resolve(v->math, &env, NULL, &at100, &r100) != GMARK_CSS_OK || !r100) {
        return false;
      }
      *px = at0;
      *percent = at100 - at0;
      return true;
    }
    return false;
  default: return false;
  }
}

/// The leaves of a value (a keyword, a number with a unit, a function), in order, however its lists nest.
static void flatten(const GMARK_CSS_Value * v, const GMARK_CSS_Value ** out, size_t * n, size_t cap) {
  if (v->kind == GMARK_CSS_VAL_LIST) {
    for (size_t i = 0; i < v->child_count; i++) {
      flatten(&v->children[i], out, n, cap);
    }
  }
  else if (*n < cap) {
    out[(*n)++] = v;
  }
}

/// `animation-timeline` of one effect: `auto`, `none`, a name, `scroll()` or `view()`. A value that is none of these (the computed value of a property that was invalid is the initial) is `auto`.
static void read_timeline(const GMARK_CSS_Value * v, GMARK_CSS_Anim_Effect * e) {
  e->timeline_kind = GMARK_CSS_ANIM_TIMELINE_AUTO;
  if (is_keyword(v, "none")) {
    e->timeline_kind = GMARK_CSS_ANIM_TIMELINE_NONE;
  }
  else if (v->kind == GMARK_CSS_VAL_DASHED_IDENT) {
    e->timeline_kind = GMARK_CSS_ANIM_TIMELINE_NAMED;
  }
  else if (v->kind == GMARK_CSS_VAL_FUNCTION && ((v->text.length == 6 && memcmp(v->text.data, "scroll", 6) == 0) || (v->text.length == 4 && memcmp(v->text.data, "view", 4) == 0))) {
    const bool scroll = v->text.length == 6;
    e->timeline_kind = scroll ? GMARK_CSS_ANIM_TIMELINE_SCROLL : GMARK_CSS_ANIM_TIMELINE_VIEW;
    const GMARK_CSS_Value * leaf[8];
    size_t n = 0;
    for (size_t i = 0; i < v->child_count; i++) {
      flatten(&v->children[i], leaf, &n, 8);
    }
    size_t ninset = 0;
    GMARK_CSS_Anim_Inset ins[2] = {{true, 0, 0}, {true, 0, 0}};
    for (size_t i = 0; i < n; i++) {
      static const char * const axes[] = {"block", "inline", "x", "y"};
      static const char * const scrollers[] = {"nearest", "root", "self"};
      int k;
      if ((k = keyword_index(leaf[i], axes, 4)) >= 0) {
        e->axis = (GMARK_CSS_Anim_Axis)k;
      }
      else if (scroll && (k = keyword_index(leaf[i], scrollers, 3)) >= 0) {
        e->scroller = (GMARK_CSS_Anim_Scroller)k;
      }
      else if (!scroll && ninset < 2) {
        GMARK_CSS_Anim_Inset in = {true, 0, 0};
        if (!is_keyword(leaf[i], "auto")) {
          in.is_auto = false;
          if (!length_percentage(leaf[i], &in.percent, &in.px)) {
            in.is_auto = true;
          }
        }
        ins[ninset++] = in;
      }
    }
    if (!scroll) {
      e->inset_start = ins[0];
      e->inset_end = ninset == 2 ? ins[1] : ins[0];
    }
  }
}

/// A value of `animation-range-start` (`is_end` false) or `animation-range-end`: `normal`, a `<length-percentage>`, or a range name with an optional one.
static void read_range(const GMARK_CSS_Value * v, bool is_end, GMARK_CSS_Anim_Range * r) {
  static const char * const names[] = {"cover", "contain", "entry", "exit", "entry-crossing", "exit-crossing"};
  memset(r, 0, sizeof *r);
  r->normal = true;
  if (is_keyword(v, "normal")) {
    return;
  }
  const GMARK_CSS_Value * leaf[3];
  size_t n = 0;
  flatten(v, leaf, &n, 3);
  if (n == 0) {
    return;
  }
  size_t at = 0;
  GMARK_CSS_Anim_Range_Name name = GMARK_CSS_ANIM_RANGE_NONE;
  const int k = leaf[0]->kind == GMARK_CSS_VAL_KEYWORD ? keyword_index(leaf[0], names, 6) : -1;
  if (k >= 0) {
    name = (GMARK_CSS_Anim_Range_Name)(k + 1);
    at = 1;
  }
  double pct = name == GMARK_CSS_ANIM_RANGE_NONE ? 0 : (is_end ? 100 : 0), px = 0;
  if (at < n) {
    double p, l;
    if (!length_percentage(leaf[at], &p, &l)) {
      return;
    }
    pct = p;
    px = l;
  }
  else if (name == GMARK_CSS_ANIM_RANGE_NONE) {
    return;
  }
  r->normal = false;
  r->name = name;
  r->percent = pct;
  r->px = px;
}

GMARK_CSS_Status gmark_css_anim_list_from_style(const GMARK_CSS_Computed_Style * style, const GMARK_Allocator * allocator, GMARK_CSS_Anim_List ** out) {
  if (!style || !out) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_Allocator * al = allocator ? allocator : &style->alloc;
  coord name, duration, timing, delay_start, delay_end, count, direction, play_state, fill, composition, timeline, range_start, range_end;
  if (!read_coord(style, "animation-name", &name) || !read_coord(style, "animation-duration", &duration) || !read_coord(style, "animation-timing-function", &timing) ||
      !read_coord(style, "animation-delay-start", &delay_start) || !read_coord(style, "animation-delay-end", &delay_end) ||
      !read_coord(style, "animation-iteration-count", &count) || !read_coord(style, "animation-direction", &direction) ||
      !read_coord(style, "animation-play-state", &play_state) || !read_coord(style, "animation-fill-mode", &fill) ||
      !read_coord(style, "animation-composition", &composition) || !read_coord(style, "animation-timeline", &timeline) || !read_coord(style, "animation-range-start", &range_start) ||
      !read_coord(style, "animation-range-end", &range_end)) {
    return GMARK_CSS_E_UNSUPPORTED;
  }
  static const char * const DIRECTIONS[] = {"normal", "reverse", "alternate", "alternate-reverse"};
  static const char * const FILLS[] = {"none", "forwards", "backwards", "both"};
  static const char * const COMPOSITES[] = {"replace", "add", "accumulate"};
  GMARK_CSS_Anim_List * list = gmark_allocator_calloc(al, 1, sizeof *list);
  if (!list) {
    return GMARK_CSS_E_OOM;
  }
  list->alloc = *al;
  size_t effects = 0;
  for (size_t i = 0; i < name.n; i++) {
    if (!is_keyword(&name.items[i], "none")) {
      effects++;
    }
  }
  if (effects) {
    list->effects = gmark_allocator_calloc(al, effects, sizeof *list->effects);
    list->names = gmark_allocator_calloc(al, effects, sizeof *list->names);
    list->easings = gmark_allocator_calloc(al, effects, sizeof *list->easings);
    list->tnames = gmark_allocator_calloc(al, effects, sizeof *list->tnames);
    if (!list->effects || !list->names || !list->easings || !list->tnames) {
      gmark_css_anim_list_free(list);
      return GMARK_CSS_E_OOM;
    }
  }
  /* `count` is raised as each slot is filled, so that a failure frees exactly what was made */
  GMARK_CSS_Status st = GMARK_CSS_OK;
  for (size_t i = 0; i < name.n && st == GMARK_CSS_OK; i++) {
    const GMARK_CSS_Value * nv = &name.items[i];
    if (is_keyword(nv, "none")) {
      continue;
    }
    GMARK_CSS_Anim_Effect * e = &list->effects[list->count];
    e->index = i;
    char * copy = gmark_allocator_malloc(al, nv->text.length + 1);
    if (!copy) {
      st = GMARK_CSS_E_OOM;
      break;
    }
    memcpy(copy, nv->text.data, nv->text.length);
    copy[nv->text.length] = '\0';
    list->names[list->count] = copy;
    list->count++;
    e->name.data = copy;
    e->name.length = nv->text.length;
    e->name_is_string = nv->kind == GMARK_CSS_VAL_STRING;
    const GMARK_CSS_Value * v = pick(&duration, i);
    if (is_keyword(v, "auto")) {
      e->duration_auto = true;
    }
    else if (!time_ms(v, &e->duration_ms)) {
      st = GMARK_CSS_E_UNSUPPORTED;
      break;
    }
    if (!time_ms(pick(&delay_start, i), &e->delay_start_ms) || !time_ms(pick(&delay_end, i), &e->delay_end_ms)) {
      st = GMARK_CSS_E_UNSUPPORTED;
      break;
    }
    v = pick(&count, i);
    if (is_keyword(v, "infinite")) {
      e->infinite = true;
    }
    else if (v->kind == GMARK_CSS_VAL_NUMBER || v->kind == GMARK_CSS_VAL_INTEGER || v->kind == GMARK_CSS_VAL_ZERO) {
      e->iteration_count = v->number;
    }
    else {
      st = GMARK_CSS_E_UNSUPPORTED;
      break;
    }
    const int d = keyword_index(pick(&direction, i), DIRECTIONS, 4);
    const int f = keyword_index(pick(&fill, i), FILLS, 4);
    const int c = keyword_index(pick(&composition, i), COMPOSITES, 3);
    if (d < 0 || f < 0 || c < 0) {
      st = GMARK_CSS_E_UNSUPPORTED;
      break;
    }
    e->direction = (GMARK_CSS_Anim_Direction)d;
    e->fill = (GMARK_CSS_Anim_Fill)f;
    e->composite = (GMARK_CSS_Anim_Composite)c;
    e->paused = is_keyword(pick(&play_state, i), "paused");
    e->timeline_auto = is_keyword(pick(&timeline, i), "auto");
    read_timeline(pick(&timeline, i), e);
    e->timeline_auto = e->timeline_kind == GMARK_CSS_ANIM_TIMELINE_AUTO;
    if (e->timeline_kind == GMARK_CSS_ANIM_TIMELINE_NAMED) {
      const GMARK_CSS_Value * tv = pick(&timeline, i);
      char * tcopy = gmark_allocator_malloc(al, tv->text.length + 1);
      if (!tcopy) {
        st = GMARK_CSS_E_OOM;
        break;
      }
      memcpy(tcopy, tv->text.data, tv->text.length);
      tcopy[tv->text.length] = '\0';
      list->tnames[list->count - 1] = tcopy;
      e->timeline_name.data = tcopy;
      e->timeline_name.length = tv->text.length;
    }
    read_range(pick(&range_start, i), false, &e->range_start);
    read_range(pick(&range_end, i), true, &e->range_end);
    bool valid = false;
    GMARK_CSS_Easing * ease = NULL;
    st = gmark_css_easing_from_value(pick(&timing, i), al, &valid, &ease);
    if (st != GMARK_CSS_OK) {
      break;
    }
    if (!valid) {
      st = GMARK_CSS_E_UNSUPPORTED;
      break;
    }
    list->easings[list->count - 1] = ease;
    e->easing = ease;
  }
  if (st != GMARK_CSS_OK) {
    gmark_css_anim_list_free(list);
    return st;
  }
  *out = list;
  return GMARK_CSS_OK;
}
