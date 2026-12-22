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
 * Position options (css_position_try_internal.h). A try tactic is a symmetry of the square of the four physical sides; every value it touches says where it is in relation to a direction,
 * and is rewritten to say the same in relation to the direction the property has moved to (Anchor Positioning 1, "execute a try-tactic"). The values are the computed ones, which for these
 * properties differ from the specified ones only in what a flip commutes with (lengths made absolute, `var()` and `env()` replaced), and they are given back to the cascade as
 * declarations: computing a computed value gives it back, and a rewritten one, parsed from its text, is computed like any other.
 */

#include <stdio.h>
#include <string.h>

#include "css_cascade_internal.h"
#include "css_compute_internal.h"
#include "css_internal.h"
#include "css_position_try_internal.h"
#include "css_shorthand_internal.h"

/* ---- sides and flows ------------------------------------------------------------------------------------------- */

static const char * const SIDE_NAMES[4] = {"top", "right", "bottom", "left"};

static GMARK_CSS_Axis side_axis(unsigned side) {
  return side == GMARK_CSS_SIDE_TOP || side == GMARK_CSS_SIDE_BOTTOM ? GMARK_CSS_AXIS_VERTICAL : GMARK_CSS_AXIS_HORIZONTAL;
}

static unsigned opposite(unsigned side) {
  return (side + 2u) & 3u;
}

/// The side that is at the start of an axis in a flow.
static unsigned start_side(const GMARK_CSS_Flow * flow, GMARK_CSS_Axis axis) {
  return (unsigned)(gmark_css_flow_axis(flow, false) == axis ? gmark_css_flow_block_side(flow, false) : gmark_css_flow_inline_side(flow, false));
}

static GMARK_CSS_Axis other_axis(GMARK_CSS_Axis axis) {
  return axis == GMARK_CSS_AXIS_HORIZONTAL ? GMARK_CSS_AXIS_VERTICAL : GMARK_CSS_AXIS_HORIZONTAL;
}

GMARK_CSS_Status css_try_compose(css_try * out, const GMARK_CSS_Try_Tactic * tactics, size_t count, const GMARK_CSS_Flow * containing) {
  memset(out, 0, sizeof *out);
  out->containing = *containing;
  for (unsigned s = 0; s < 4; s++) {
    out->sides[s] = (uint8_t)s;
  }
  const unsigned bs = (unsigned)gmark_css_flow_block_side(containing, false), is = (unsigned)gmark_css_flow_inline_side(containing, false);
  for (size_t i = 0; i < count; i++) {
    uint8_t step[4] = {0, 1, 2, 3};
    switch (tactics[i]) {
    case GMARK_CSS_TRY_FLIP_BLOCK:
      step[bs] = (uint8_t)opposite(bs);
      step[opposite(bs)] = (uint8_t)bs;
      break;
    case GMARK_CSS_TRY_FLIP_INLINE:
      step[is] = (uint8_t)opposite(is);
      step[opposite(is)] = (uint8_t)is;
      break;
    case GMARK_CSS_TRY_FLIP_START:
      step[bs] = (uint8_t)is;
      step[is] = (uint8_t)bs;
      step[opposite(bs)] = (uint8_t)opposite(is);
      step[opposite(is)] = (uint8_t)opposite(bs);
      break;
    case GMARK_CSS_TRY_FLIP_X:
      step[GMARK_CSS_SIDE_LEFT] = GMARK_CSS_SIDE_RIGHT;
      step[GMARK_CSS_SIDE_RIGHT] = GMARK_CSS_SIDE_LEFT;
      break;
    case GMARK_CSS_TRY_FLIP_Y:
      step[GMARK_CSS_SIDE_TOP] = GMARK_CSS_SIDE_BOTTOM;
      step[GMARK_CSS_SIDE_BOTTOM] = GMARK_CSS_SIDE_TOP;
      break;
    default:
      return GMARK_CSS_E_INVALID;
    }
    for (unsigned s = 0; s < 4; s++) {
      out->sides[s] = step[out->sides[s]];
    }
  }
  out->swap = side_axis(out->sides[GMARK_CSS_SIDE_TOP]) == GMARK_CSS_AXIS_HORIZONTAL;
  return GMARK_CSS_OK;
}

/* ---- the accepted properties ------------------------------------------------------------------------------------ */

/// The physical accepted `@position-try` properties that a tactic moves or changes (`position-anchor` stays as it is).
static const char * const FLIPPED[] = {"top", "right", "bottom", "left", "margin-top", "margin-right", "margin-bottom", "margin-left", "width", "height", "min-width", "min-height",
  "max-width", "max-height", "align-self", "justify-self", "position-area"};
enum { F_INSET = 0, F_MARGIN = 4, F_SIZE = 8, F_ALIGN = 14, F_JUSTIFY = 15, F_AREA = 16, F_COUNT = 17 };

bool css_try_env_name(const css_try * t, const GMARK_CSS_Registry * registry, GMARK_CSS_Property_Id property, const GMARK_CSS_String * name, char * out, size_t cap) {
  GMARK_CSS_Property_Info info;
  if (!property || !gmark_css_registry_property_info(registry, property, &info) || name->length >= cap) {
    return false;
  }
  const char * group = info.logical_group;
  const bool accepted = (group && (strcmp(group, "inset") == 0 || strcmp(group, "margin") == 0 || strcmp(group, "size") == 0 || strcmp(group, "min-size") == 0 ||
                                   strcmp(group, "max-size") == 0)) ||
      (info.name_length == 10 && memcmp(info.name, "align-self", 10) == 0) || (info.name_length == 12 && memcmp(info.name, "justify-self", 12) == 0) ||
      (info.name_length == 13 && memcmp(info.name, "position-area", 13) == 0) || (info.name_length == 15 && memcmp(info.name, "position-anchor", 15) == 0);
  if (!accepted) {
    return false;
  }
  static const char * const families[] = {"safe-area-", "safe-printable-", "keyboard-inset-", "titlebar-area-", "viewport-segment-"};
  bool known = false;
  for (size_t k = 0; k < sizeof families / sizeof *families; k++) {
    const size_t n = strlen(families[k]);
    known = known || (name->length > n && memcmp(name->data, families[k], n) == 0);
  }
  if (!known) {
    return false;
  }
  size_t at = name->length;
  while (at && name->data[at - 1] != '-') {
    at--;
  }
  const char * last = name->data + at;
  const size_t n = name->length - at;
  const char * to = NULL;
  for (unsigned s = 0; s < 4; s++) {
    if (strlen(SIDE_NAMES[s]) == n && memcmp(last, SIDE_NAMES[s], n) == 0 && t->sides[s] != s) {
      to = SIDE_NAMES[t->sides[s]];
    }
  }
  if (t->swap) {
    if (n == 1 && (last[0] == 'x' || last[0] == 'y')) {
      to = last[0] == 'x' ? "y" : "x";
    }
    else if (n == 5 && memcmp(last, "width", 5) == 0) {
      to = "height";
    }
    else if (n == 6 && memcmp(last, "height", 6) == 0) {
      to = "width";
    }
  }
  if (!to || at + strlen(to) >= cap) {
    return false;
  }
  memcpy(out, name->data, at);
  memcpy(out + at, to, strlen(to) + 1);
  return true;
}

/* ---- rewriting a value's text ----------------------------------------------------------------------------------- */

typedef struct {
  char * d;
  size_t n, cap;
  const GMARK_Allocator * alloc;
  bool oom;
} try_buf;

static void try_put(try_buf * b, const char * s, size_t n) {
  if (b->oom) {
    return;
  }
  if (b->n + n + 1 > b->cap) {
    size_t cap = b->cap ? b->cap : 64;
    while (cap < b->n + n + 1) {
      cap *= 2;
    }
    char * d = gmark_allocator_realloc(b->alloc, b->d, cap);
    if (!d) {
      b->oom = true;
      return;
    }
    b->d = d;
    b->cap = cap;
  }
  memcpy(b->d + b->n, s, n);
  b->n += n;
  b->d[b->n] = '\0';
}

static void try_puts(try_buf * b, const char * s) {
  try_put(b, s, strlen(s));
}

static bool word_is(const char * w, size_t n, const char * s) {
  return strlen(s) == n && memcmp(w, s, n) == 0;
}

/// How a value of a property moves: the axis it was said for and the one it is said for now, the flow of the containing block and of the box.
typedef struct {
  const css_try * t;
  GMARK_CSS_Flow self;
  GMARK_CSS_Axis from, to;
} move;

/// Whether what is at the start of the axis `from` in `flow` is at the end of the axis `to` after the tactic: the "opposing" directions.
static bool turns(const move * m, const GMARK_CSS_Flow * flow) {
  return m->t->sides[start_side(flow, m->from)] != start_side(flow, m->to);
}

/// The word of an `anchor()` side (before the first comma).
static void put_anchor_side(try_buf * b, const move * m, const char * w, size_t n) {
  for (unsigned s = 0; s < 4; s++) {
    if (word_is(w, n, SIDE_NAMES[s])) {
      try_puts(b, SIDE_NAMES[m->t->sides[s]]);
      return;
    }
  }
  if (word_is(w, n, "start") || word_is(w, n, "end")) {
    try_puts(b, word_is(w, n, "start") != turns(m, &m->t->containing) ? "start" : "end");
    return;
  }
  if (word_is(w, n, "self-start") || word_is(w, n, "self-end")) {
    try_puts(b, word_is(w, n, "self-start") != turns(m, &m->self) ? "self-start" : "self-end");
    return;
  }
  if (n > 1 && w[n - 1] == '%' && turns(m, &m->t->containing)) {
    /* a percentage of the way from the start of the axis: the same place from the other start */
    double v = 0;
    bool digits = true;
    size_t i = w[0] == '-' || w[0] == '+' ? 1 : 0;
    double scale = 0;
    for (; i + 1 < n; i++) {
      if (w[i] == '.' && scale == 0) {
        scale = 1;
      }
      else if (w[i] >= '0' && w[i] <= '9') {
        v = v * 10 + (w[i] - '0');
        scale *= 10;
      }
      else {
        digits = false;
      }
    }
    if (digits) {
      v = scale > 0 ? v / scale : v;
      v = w[0] == '-' ? -v : v;
      char number[340];
      try_put(b, number, css_exact_number(100.0 - v, number));
      try_puts(b, "%");
    }
    else {
      try_puts(b, "calc(100% - ");
      try_put(b, w, n);
      try_puts(b, ")");
    }
    return;
  }
  try_put(b, w, n);
}

/// The keyword of an `anchor-size()`.
static void put_anchor_size(try_buf * b, const move * m, const char * w, size_t n) {
  static const char * const pairs[][2] = {{"width", "height"}, {"block", "inline"}, {"self-block", "self-inline"}};
  for (size_t k = 0; m->t->swap && k < 3; k++) {
    for (size_t i = 0; i < 2; i++) {
      if (word_is(w, n, pairs[k][i])) {
        try_puts(b, pairs[k][1 - i]);
        return;
      }
    }
  }
  try_put(b, w, n);
}

typedef struct {
  uint8_t kind;   ///< 1 `anchor()`, 2 `anchor-size()`, 0 any other.
  bool past_comma;
  bool wrapped;   ///< A math function that is the side of an `anchor()`, written inside `calc(100% - ...)`: its `)` closes that too.
} paren;

/// The anchor functions of a value (at any depth, fallbacks included) rewritten for the move.
static GMARK_CSS_Status rewrite_anchors(try_buf * b, const move * m, const char * s, size_t n) {
  paren * st = NULL;
  size_t depth = 0, cap = 0;
  size_t i = 0;
  while (i < n && !b->oom) {
    const char c = s[i];
    if (c == ' ' || c == ',') {
      if (c == ',' && depth) {
        st[depth - 1].past_comma = true;
      }
      try_put(b, &c, 1);
      i++;
      continue;
    }
    if (c == ')') {
      try_puts(b, ")");
      if (depth) {
        if (st[--depth].wrapped) {
          try_puts(b, ")");
        }
      }
      i++;
      continue;
    }
    size_t j = i;
    while (j < n && s[j] != ' ' && s[j] != ',' && s[j] != '(' && s[j] != ')') {
      j += s[j] == '\\' && j + 1 < n ? 2 : 1;
    }
    if (j < n && s[j] == '(') {
      if (depth == cap) {
        const size_t more = cap ? cap * 2 : 16;
        paren * grown = gmark_allocator_realloc(b->alloc, st, more * sizeof *st);
        if (!grown) {
          b->oom = true;
          break;
        }
        st = grown;
        cap = more;
      }
      paren p = {0, false, false};
      p.kind = word_is(s + i, j - i, "anchor") ? 1 : word_is(s + i, j - i, "anchor-size") ? 2 : 0;
      if (p.kind == 0 && depth && st[depth - 1].kind == 1 && !st[depth - 1].past_comma && turns(m, &m->t->containing)) {
        p.wrapped = true;
        try_puts(b, "calc(100% - ");
      }
      st[depth++] = p;
      try_put(b, s + i, j - i + 1);
      i = j + 1;
      continue;
    }
    const uint8_t kind = depth && !st[depth - 1].past_comma ? st[depth - 1].kind : 0;
    if (kind == 1) {
      put_anchor_side(b, m, s + i, j - i);
    }
    else if (kind == 2) {
      put_anchor_size(b, m, s + i, j - i);
    }
    else {
      try_put(b, s + i, j - i);
    }
    i = j;
  }
  gmark_allocator_free(b->alloc, st);
  return b->oom ? GMARK_CSS_E_OOM : GMARK_CSS_OK;
}

/// `align-self` and `justify-self`: the `<self-position>` keywords (and `left`, `right`) say the same relation to the new direction. `justify` when the value is now of `justify-self`.
static void rewrite_alignment(try_buf * b, const move * m, bool justify, const char * s, size_t n) {
  size_t i = 0;
  while (i < n) {
    if (s[i] == ' ') {
      try_puts(b, " ");
      i++;
      continue;
    }
    size_t j = i;
    while (j < n && s[j] != ' ') {
      j++;
    }
    const char * w = s + i;
    const size_t len = j - i;
    const bool turned = turns(m, &m->t->containing);
    if (word_is(w, len, "start") || word_is(w, len, "end")) {
      try_puts(b, word_is(w, len, "start") != turned ? "start" : "end");
    }
    else if (word_is(w, len, "flex-start") || word_is(w, len, "flex-end")) {
      try_puts(b, word_is(w, len, "flex-start") != turned ? "flex-start" : "flex-end");
    }
    else if (word_is(w, len, "self-start") || word_is(w, len, "self-end")) {
      try_puts(b, word_is(w, len, "self-start") != turns(m, &m->self) ? "self-start" : "self-end");
    }
    else if (word_is(w, len, "left") || word_is(w, len, "right")) {
      const unsigned side = word_is(w, len, "left") ? GMARK_CSS_SIDE_LEFT : GMARK_CSS_SIDE_RIGHT;
      /* in an axis that is not horizontal the two behave as `start` */
      const unsigned said = m->from == GMARK_CSS_AXIS_HORIZONTAL ? side : start_side(&m->t->containing, m->from);
      const unsigned now = m->t->sides[said];
      if (justify && side_axis(now) == GMARK_CSS_AXIS_HORIZONTAL) {
        try_puts(b, SIDE_NAMES[now]);
      }
      else {
        try_puts(b, now == start_side(&m->t->containing, m->to) ? "start" : "end");
      }
    }
    else {
      try_put(b, w, len);
    }
    i = j;
  }
}

/* ---- position-area --------------------------------------------------------------------------------------------- */

typedef enum { AREA_PHYSICAL, AREA_XY, AREA_LOGICAL, AREA_START, AREA_AMBIGUOUS } area_family;
enum { TRACK_CENTER = 0, TRACK_ALL = 1, TRACK_SIDE = 2 };

typedef struct {
  area_family family;
  bool self;         ///< A `self-` keyword: the box's own flow, not the containing block's.
  bool span;
  int axis;          ///< GMARK_CSS_Axis, or -1 while the word does not say.
  int track;         ///< TRACK_*.
  unsigned side;     ///< TRACK_SIDE: the physical side, once the axis is known.
  bool at_end;       ///< AREA_START and AREA_LOGICAL and AREA_XY: the end of the axis, not its start.
  int logical_block; ///< AREA_LOGICAL: 1 a block keyword, 0 an inline one.
} area_word;

static bool area_parse(const char * w, size_t n, area_word * out) {
  memset(out, 0, sizeof *out);
  out->axis = -1;
  if (word_is(w, n, "span-all")) {
    out->family = AREA_AMBIGUOUS;
    out->track = TRACK_ALL;
    return true;
  }
  if (word_is(w, n, "center")) {
    out->family = AREA_AMBIGUOUS;
    out->track = TRACK_CENTER;
    return true;
  }
  if (n > 5 && memcmp(w, "span-", 5) == 0) {
    out->span = true;
    w += 5;
    n -= 5;
  }
  if (n > 5 && memcmp(w, "self-", 5) == 0) {
    out->self = true;
    w += 5;
    n -= 5;
  }
  out->track = TRACK_SIDE;
  if (word_is(w, n, "left") || word_is(w, n, "right") || word_is(w, n, "top") || word_is(w, n, "bottom")) {
    out->family = AREA_PHYSICAL;
    for (unsigned s = 0; s < 4; s++) {
      if (word_is(w, n, SIDE_NAMES[s])) {
        out->side = s;
        out->axis = (int)side_axis(s);
      }
    }
    return true;
  }
  const bool end = n >= 3 && memcmp(w + n - 3, "end", 3) == 0;
  const size_t stem = end ? n - 3 : (n >= 5 && memcmp(w + n - 5, "start", 5) == 0 ? n - 5 : n);
  if (stem == n) {
    return false;
  }
  out->at_end = end;
  if (stem == 0) {
    out->family = AREA_START;
  }
  else if (word_is(w, stem, "x-") || word_is(w, stem, "y-")) {
    out->family = AREA_XY;
    out->axis = w[0] == 'x' ? GMARK_CSS_AXIS_HORIZONTAL : GMARK_CSS_AXIS_VERTICAL;
  }
  else if (word_is(w, stem, "block-") || word_is(w, stem, "inline-")) {
    out->family = AREA_LOGICAL;
    out->logical_block = w[0] == 'b';
  }
  else {
    return false;
  }
  return true;
}

static void area_write(try_buf * b, const move * m, const area_word * a) {
  if (a->track == TRACK_ALL) {
    try_puts(b, "span-all");
    return;
  }
  if (a->track == TRACK_CENTER) {
    try_puts(b, "center");
    return;
  }
  const GMARK_CSS_Flow * flow = a->self ? &m->self : &m->t->containing;
  const bool at_end = a->side != start_side(flow, (GMARK_CSS_Axis)a->axis);
  if (a->span) {
    try_puts(b, "span-");
  }
  if (a->self) {
    try_puts(b, "self-");
  }
  if (a->family == AREA_PHYSICAL) {
    try_puts(b, SIDE_NAMES[a->side]);
    return;
  }
  if (a->family == AREA_XY) {
    try_puts(b, a->axis == GMARK_CSS_AXIS_HORIZONTAL ? "x-" : "y-");
  }
  else if (a->family == AREA_LOGICAL) {
    try_puts(b, gmark_css_flow_axis(flow, false) == (GMARK_CSS_Axis)a->axis ? "block-" : "inline-");
  }
  try_puts(b, at_end ? "end" : "start");
}

/// A `<position-area>`: the tracks of the grid it selects, moved by the tactic and written again with keywords of the same family.
static void rewrite_area(try_buf * b, const move * m, const char * s, size_t n) {
  area_word word[2];
  size_t count = 0, i = 0;
  while (i < n) {
    if (s[i] == ' ') {
      i++;
      continue;
    }
    size_t j = i;
    while (j < n && s[j] != ' ') {
      j++;
    }
    if (count == 2 || !area_parse(s + i, j - i, &word[count])) {
      try_put(b, s, n); /* `none` and what is not an area stays */
      return;
    }
    count++;
    i = j;
  }
  if (!count) {
    return;
  }
  const bool self = word[0].self || (count == 2 && word[1].self);
  const GMARK_CSS_Flow * flow = self ? &m->self : &m->t->containing;
  for (size_t k = 0; k < count; k++) {
    if (word[k].family == AREA_LOGICAL) {
      const GMARK_CSS_Flow * f = word[k].self ? &m->self : &m->t->containing;
      word[k].axis = (int)gmark_css_flow_axis(f, !word[k].logical_block);
    }
  }
  if (count == 1) {
    word[1] = word[0];
    if (word[0].axis >= 0) {
      memset(&word[1], 0, sizeof word[1]);
      word[1].family = AREA_AMBIGUOUS;
      word[1].track = TRACK_ALL;
      word[1].axis = -1;
    }
    count = 2;
  }
  /* a word that does not say its axis takes the one the other leaves, and two that do not are block, then inline */
  if (word[0].axis < 0 && word[1].axis < 0) {
    word[0].axis = (int)gmark_css_flow_axis(flow, false);
  }
  for (size_t k = 0; k < 2; k++) {
    if (word[k].axis < 0) {
      word[k].axis = (int)other_axis((GMARK_CSS_Axis)word[1 - k].axis);
    }
  }
  for (size_t k = 0; k < 2; k++) {
    area_word * a = &word[k];
    const GMARK_CSS_Flow * f = a->self ? &m->self : &m->t->containing;
    const GMARK_CSS_Axis from = (GMARK_CSS_Axis)a->axis;
    if (a->track == TRACK_SIDE && a->family != AREA_PHYSICAL) {
      const unsigned first = start_side(f, from);
      a->side = a->at_end ? opposite(first) : first;
    }
    if (a->track == TRACK_SIDE) {
      a->side = m->t->sides[a->side];
    }
    a->axis = (int)(m->t->swap ? other_axis(from) : from);
  }
  /* the order of the grammar: horizontal first of two physical ones, block first of the rest */
  const bool physical = word[0].family == AREA_PHYSICAL || word[0].family == AREA_XY || word[1].family == AREA_PHYSICAL || word[1].family == AREA_XY;
  const GMARK_CSS_Axis first = physical ? GMARK_CSS_AXIS_HORIZONTAL : gmark_css_flow_axis(flow, false);
  const size_t a0 = word[0].axis == (int)first ? 0 : 1;
  /* the two words as the grammar orders them; computing the value writes it as the one keyword where one says it */
  area_write(b, m, &word[a0]);
  try_puts(b, " ");
  area_write(b, m, &word[1 - a0]);
}

/* ---- applying --------------------------------------------------------------------------------------------------- */

/// Whether a declaration of `property` or of a logical property that is the same slot in `flow` is important in the cascade.
static bool slot_is_important(const GMARK_CSS_Registry * registry, const GMARK_CSS_Cascaded * cascaded, GMARK_CSS_Property_Id property, const GMARK_CSS_Flow * flow) {
  GMARK_CSS_Cascade_Entry e;
  size_t count = 0;
  if (gmark_css_logical_sharers(registry, property, flow, 0, &count, NULL) != GMARK_CSS_OK) {
    return gmark_css_cascaded_find(cascaded, property, NULL, 0, &e) && e.important;
  }
  for (size_t k = 0; k < count; k++) {
    GMARK_CSS_Property_Id member = 0;
    if (gmark_css_logical_sharers(registry, property, flow, k, NULL, &member) == GMARK_CSS_OK && member && gmark_css_cascaded_find(cascaded, member, NULL, 0, &e) && e.important) {
      return true;
    }
  }
  return false;
}

GMARK_CSS_Status css_try_apply(const GMARK_CSS_Compute_Context * cc, const css_try * t, const GMARK_CSS_Cascaded * cascaded, GMARK_CSS_Declaration_Block * block) {
  const GMARK_CSS_Computed_Style * source = t->source;
  const GMARK_CSS_Registry * registry = cc->registry;
  const GMARK_CSS_Flow self = gmark_css_computed_flow(source);
  GMARK_CSS_Property_Id id[F_COUNT];
  for (size_t k = 0; k < F_COUNT; k++) {
    id[k] = gmark_css_registry_find_property(registry, FLIPPED[k], strlen(FLIPPED[k]));
  }
  GMARK_CSS_Serialize_Options so;
  memset(&so, 0, sizeof so);
  so.allocator = &cc->alloc;
  so.numbers = GMARK_CSS_NUMBERS_EXACT;
  GMARK_CSS_Status status = GMARK_CSS_OK;
  for (size_t q = 0; status == GMARK_CSS_OK && q < F_COUNT; q++) {
    /* the property the value of `FLIPPED[q]` moves to */
    size_t p = q;
    move m = {t, self, GMARK_CSS_AXIS_HORIZONTAL, GMARK_CSS_AXIS_HORIZONTAL};
    if (q < F_SIZE) {
      const unsigned side = (unsigned)(q % 4);
      p = q - side + t->sides[side];
      m.from = side_axis(side);
      m.to = side_axis(t->sides[side]);
    }
    else if (q < F_ALIGN) {
      p = t->swap ? q ^ 1u : q;
      m.from = (q & 1u) ? GMARK_CSS_AXIS_VERTICAL : GMARK_CSS_AXIS_HORIZONTAL;
      m.to = t->swap ? other_axis(m.from) : m.from;
    }
    else if (q < F_AREA) {
      p = t->swap ? (q == F_ALIGN ? F_JUSTIFY : F_ALIGN) : q;
      m.from = gmark_css_flow_axis(&t->containing, q == F_JUSTIFY);
      m.to = t->swap ? other_axis(m.from) : m.from;
    }
    if (!id[p] || !id[q] || slot_is_important(registry, cascaded, id[p], &self)) {
      continue;
    }
    const GMARK_CSS_Value_Set * set = NULL;
    const GMARK_CSS_Value * root = gmark_css_computed_root(source, id[q]);
    if (!root || gmark_css_computed_value(source, id[q], &set) != GMARK_CSS_OK) {
      continue;
    }
    char * text = NULL;
    size_t length = 0;
    status = gmark_css_serialize_value_buffer(root, &so, &text, &length);
    if (status != GMARK_CSS_OK) {
      break;
    }
    try_buf b = {NULL, 0, 0, &cc->alloc, false};
    if (q == F_AREA) {
      rewrite_area(&b, &m, text, length);
    }
    else if (q >= F_ALIGN) {
      rewrite_alignment(&b, &m, p == F_JUSTIFY, text, length);
    }
    else {
      status = rewrite_anchors(&b, &m, text, length);
    }
    if (status == GMARK_CSS_OK && b.oom) {
      status = GMARK_CSS_E_OOM;
    }
    GMARK_CSS_Property_Value parsed;
    memset(&parsed, 0, sizeof parsed);
    bool own = false;
    if (status == GMARK_CSS_OK && (b.n != length || memcmp(b.d, text, length) != 0)) {
      status = gmark_css_parse_property_text(registry, FLIPPED[p], strlen(FLIPPED[p]), b.d, b.n, NULL, &parsed);
      own = status == GMARK_CSS_OK;
      if (own && parsed.outcome != GMARK_CSS_PROP_RESULT_VALID) {
        status = GMARK_CSS_E_INTERNAL;
      }
      set = own ? parsed.set : NULL;
    }
    if (status == GMARK_CSS_OK) {
      status = css_block_push(block, id[p], NULL, 0, false, GMARK_CSS_PROP_RESULT_VALID, (GMARK_CSS_Wide_Keyword)0, set, 0, block->next_declaration,
          gmark_css_computed_declaration_context(source, id[q]));
    }
    if (status == GMARK_CSS_OK) {
      css_block_mark_last_assumed(block, css_style_assumed(source, id[q]));
    }
    if (own) {
      gmark_css_property_value_free(&parsed);
    }
    gmark_allocator_free(&cc->alloc, b.d);
    gmark_css_serialize_buffer_free(&so, text);
  }
  return status;
}

/* ---- the entries of position-try-fallbacks ---------------------------------------------------------------------- */

/// The computed value of `position-try-fallbacks`, or NULL where it has none or is `none`; `*count` its entries.
static const GMARK_CSS_Value * fallbacks(const GMARK_CSS_Computed_Style * style, size_t * count) {
  *count = 0;
  if (!style) {
    return NULL;
  }
  const GMARK_CSS_Property_Id id = gmark_css_registry_find_property(style->cc->registry, "position-try-fallbacks", 22);
  const GMARK_CSS_Value * root = id ? gmark_css_computed_root(style, id) : NULL;
  if (!root || css_val_is_keyword(root, "none")) {
    return NULL;
  }
  *count = root->kind == GMARK_CSS_VAL_LIST && root->separator == GMARK_CSS_SEP_COMMA ? root->child_count : 1;
  return root;
}

size_t gmark_css_computed_position_option_count(const GMARK_CSS_Computed_Style * style) {
  size_t count = 0;
  (void)fallbacks(style, &count);
  return count;
}

/// The leaves of an entry: the name, the tactics.
static void entry_leaves(const GMARK_CSS_Value * v, css_position_entry * out, size_t depth) {
  if (v->kind == GMARK_CSS_VAL_LIST) {
    for (size_t i = 0; depth < 4 && i < v->child_count; i++) {
      entry_leaves(&v->children[i], out, depth + 1);
    }
    return;
  }
  if (v->kind == GMARK_CSS_VAL_DASHED_IDENT) {
    out->name = v->text;
    return;
  }
  static const char * const tactic[] = {"flip-block", "flip-inline", "flip-start", "flip-x", "flip-y"};
  for (size_t t = 0; t < sizeof tactic / sizeof *tactic; t++) {
    if (css_val_is_keyword(v, tactic[t]) && out->tactic_count < sizeof out->tactics / sizeof *out->tactics) {
      out->tactics[out->tactic_count++] = (GMARK_CSS_Try_Tactic)t;
    }
  }
}

GMARK_CSS_Status css_position_entry_read(const GMARK_CSS_Computed_Style * style, size_t index, const GMARK_Allocator * alloc, css_position_entry * out) {
  memset(out, 0, sizeof *out);
  size_t count = 0;
  const GMARK_CSS_Value * root = fallbacks(style, &count);
  if (index >= count) {
    return GMARK_CSS_E_INVALID;
  }
  const GMARK_CSS_Value * entry = root->kind == GMARK_CSS_VAL_LIST && root->separator == GMARK_CSS_SEP_COMMA ? &root->children[index] : root;
  entry_leaves(entry, out, 0);
  if (!out->name.length && !out->tactic_count) {
    GMARK_CSS_Serialize_Options so;
    memset(&so, 0, sizeof so);
    so.allocator = alloc;
    so.numbers = GMARK_CSS_NUMBERS_EXACT;
    return gmark_css_serialize_value_buffer(entry, &so, &out->position_area, &out->position_area_length);
  }
  return GMARK_CSS_OK;
}
