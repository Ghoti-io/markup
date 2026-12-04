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
 * Logical properties (css_logical.h): the abstract-to-physical table of Writing Modes 4, 6.4, and the reading of the name of a member of a
 * logical group.
 */

#include <ghoti.io/markup/css/css_logical.h>

#include <string.h>

#include "css_compute_internal.h"

/* ---- the flow --------------------------------------------------------------------------------- */

static bool vertical_mode(GMARK_CSS_Writing_Mode m) {
  return m != GMARK_CSS_WRITING_MODE_HORIZONTAL_TB;
}

GMARK_CSS_Direction gmark_css_flow_used_direction(const GMARK_CSS_Flow * flow) {
  if (!flow) {
    return GMARK_CSS_DIRECTION_LTR;
  }
  if ((flow->writing_mode == GMARK_CSS_WRITING_MODE_VERTICAL_RL || flow->writing_mode == GMARK_CSS_WRITING_MODE_VERTICAL_LR) &&
      flow->text_orientation == GMARK_CSS_TEXT_ORIENTATION_UPRIGHT) {
    return GMARK_CSS_DIRECTION_LTR;
  }
  return flow->direction == GMARK_CSS_DIRECTION_RTL ? GMARK_CSS_DIRECTION_RTL : GMARK_CSS_DIRECTION_LTR;
}

GMARK_CSS_Side gmark_css_flow_block_side(const GMARK_CSS_Flow * flow, bool block_end) {
  GMARK_CSS_Writing_Mode m = flow ? flow->writing_mode : GMARK_CSS_WRITING_MODE_HORIZONTAL_TB;
  GMARK_CSS_Side start;
  switch (m) {
  case GMARK_CSS_WRITING_MODE_VERTICAL_RL:
  case GMARK_CSS_WRITING_MODE_SIDEWAYS_RL: start = GMARK_CSS_SIDE_RIGHT; break;
  case GMARK_CSS_WRITING_MODE_VERTICAL_LR:
  case GMARK_CSS_WRITING_MODE_SIDEWAYS_LR: start = GMARK_CSS_SIDE_LEFT; break;
  default: start = GMARK_CSS_SIDE_TOP; break;
  }
  if (!block_end) {
    return start;
  }
  return (GMARK_CSS_Side)(((int)start + 2) % 4);
}

GMARK_CSS_Side gmark_css_flow_inline_side(const GMARK_CSS_Flow * flow, bool inline_end) {
  GMARK_CSS_Writing_Mode m = flow ? flow->writing_mode : GMARK_CSS_WRITING_MODE_HORIZONTAL_TB;
  const bool rtl = gmark_css_flow_used_direction(flow) == GMARK_CSS_DIRECTION_RTL;
  GMARK_CSS_Side start;
  if (!vertical_mode(m)) {
    start = rtl ? GMARK_CSS_SIDE_RIGHT : GMARK_CSS_SIDE_LEFT;
  }
  else if (m == GMARK_CSS_WRITING_MODE_SIDEWAYS_LR) {
    start = rtl ? GMARK_CSS_SIDE_TOP : GMARK_CSS_SIDE_BOTTOM;
  }
  else {
    start = rtl ? GMARK_CSS_SIDE_BOTTOM : GMARK_CSS_SIDE_TOP;
  }
  if (!inline_end) {
    return start;
  }
  return (GMARK_CSS_Side)(((int)start + 2) % 4);
}

GMARK_CSS_Axis gmark_css_flow_axis(const GMARK_CSS_Flow * flow, bool inline_axis) {
  const bool vertical_block = !flow || !vertical_mode(flow->writing_mode);
  /* horizontal-tb: the block axis is vertical and the inline axis horizontal; the vertical modes swap them */
  if (inline_axis) {
    return vertical_block ? GMARK_CSS_AXIS_HORIZONTAL : GMARK_CSS_AXIS_VERTICAL;
  }
  return vertical_block ? GMARK_CSS_AXIS_VERTICAL : GMARK_CSS_AXIS_HORIZONTAL;
}

/* Writing Modes 4 (pinned), "Supporting SVG1.1 'writing-mode' values in CSS syntax": "UAs that wish to support these values in the context of CSS must compute them as follows": lr, lr-tb, rl
   and rl-tb to horizontal-tb, tb and tb-rl to vertical-rl (rl is not a direction, and tb-lr is "replaced by vertical-lr" and is not a value); and text-orientation: "UAs may accept sideways-right as
   a value that computes to sideways if needed for backward compatibility reasons". Both pinned browsers accept all seven and compute them so. */
const char * css_flow_legacy_keyword(const char * property, const GMARK_CSS_String * word) {
  static const struct {
    const char * property;
    const char * legacy;
    const char * current;
  } table[] = {
    {"writing-mode", "lr", "horizontal-tb"}, {"writing-mode", "lr-tb", "horizontal-tb"}, {"writing-mode", "rl", "horizontal-tb"}, {"writing-mode", "rl-tb", "horizontal-tb"},
    {"writing-mode", "tb", "vertical-rl"}, {"writing-mode", "tb-rl", "vertical-rl"}, {"text-orientation", "sideways-right", "sideways"},
  };
  for (size_t i = 0; i < sizeof table / sizeof *table; i++) {
    if (strcmp(property, table[i].property) == 0 && css_ascii_ieq(word, table[i].legacy)) {
      return table[i].current;
    }
  }
  return NULL;
}

const char * gmark_css_writing_mode_name(GMARK_CSS_Writing_Mode mode) {
  switch (mode) {
  case GMARK_CSS_WRITING_MODE_HORIZONTAL_TB: return "horizontal-tb";
  case GMARK_CSS_WRITING_MODE_VERTICAL_RL: return "vertical-rl";
  case GMARK_CSS_WRITING_MODE_VERTICAL_LR: return "vertical-lr";
  case GMARK_CSS_WRITING_MODE_SIDEWAYS_RL: return "sideways-rl";
  case GMARK_CSS_WRITING_MODE_SIDEWAYS_LR: return "sideways-lr";
  default: return NULL;
  }
}

/* ---- the name of a member ------------------------------------------------------------------------- */

static const char * const side_groups[] = {"margin", "padding", "inset", "border-color", "border-style", "border-width", "border-clip",
  "scroll-margin", "scroll-padding", "overflow-clip-margin"};
static const char * const corner_groups[] = {"border-radius", "corner-shape"};
static const char * const axis_groups[] = {"size", "min-size", "max-size", "contain-intrinsic-size", "overflow", "overscroll-behavior",
  "background-position", "background-repeat"};

static GMARK_CSS_Logical_Kind kind_of_group(const char * group) {
  for (size_t i = 0; i < sizeof side_groups / sizeof *side_groups; i++) {
    if (strcmp(group, side_groups[i]) == 0) {
      return GMARK_CSS_LOGICAL_SIDES;
    }
  }
  for (size_t i = 0; i < sizeof corner_groups / sizeof *corner_groups; i++) {
    if (strcmp(group, corner_groups[i]) == 0) {
      return GMARK_CSS_LOGICAL_CORNERS;
    }
  }
  for (size_t i = 0; i < sizeof axis_groups / sizeof *axis_groups; i++) {
    if (strcmp(group, axis_groups[i]) == 0) {
      return GMARK_CSS_LOGICAL_AXES;
    }
  }
  return GMARK_CSS_LOGICAL_NONE;
}

/// The words of a name (hyphen separated), at most 8.
static size_t words_of(const char * name, size_t n, const char * w[8], size_t wl[8]) {
  size_t k = 0, start = 0;
  for (size_t i = 0; i <= n; i++) {
    if (i == n || name[i] == '-') {
      if (i > start) {
        if (k == 8) {
          return 9;
        }
        w[k] = name + start;
        wl[k] = i - start;
        k++;
      }
      start = i + 1;
    }
  }
  return k;
}

static bool word_is(const char * w, size_t l, const char * lit) {
  return strlen(lit) == l && memcmp(w, lit, l) == 0;
}

static int side_word(const char * w, size_t l) {
  if (word_is(w, l, "top")) {
    return GMARK_CSS_SIDE_TOP;
  }
  if (word_is(w, l, "right")) {
    return GMARK_CSS_SIDE_RIGHT;
  }
  if (word_is(w, l, "bottom")) {
    return GMARK_CSS_SIDE_BOTTOM;
  }
  if (word_is(w, l, "left")) {
    return GMARK_CSS_SIDE_LEFT;
  }
  return -1;
}

bool css_logical_describe(const char * group, const char * name, size_t length, css_lmember * out) {
  memset(out, 0, sizeof *out);
  out->kind = (uint8_t)kind_of_group(group);
  if (out->kind == GMARK_CSS_LOGICAL_NONE) {
    return false;
  }
  const char * w[8];
  size_t wl[8];
  const size_t k = words_of(name, length, w, wl);
  if (k > 8) {
    return false;
  }
  switch (out->kind) {
  case GMARK_CSS_LOGICAL_SIDES:
    for (size_t i = 0; i < k; i++) {
      if (i + 1 < k && (word_is(w[i], wl[i], "block") || word_is(w[i], wl[i], "inline")) &&
          (word_is(w[i + 1], wl[i + 1], "start") || word_is(w[i + 1], wl[i + 1], "end"))) {
        out->logical = 1;
        out->desc = (uint8_t)((word_is(w[i], wl[i], "inline") ? 2 : 0) + (word_is(w[i + 1], wl[i + 1], "end") ? 1 : 0));
        return true;
      }
      const int s = side_word(w[i], wl[i]);
      if (s >= 0) {
        out->slot = (uint8_t)s;
        return true;
      }
    }
    return false;
  case GMARK_CSS_LOGICAL_CORNERS:
    for (size_t i = 0; i + 1 < k; i++) {
      const bool a_logical = word_is(w[i], wl[i], "start") || word_is(w[i], wl[i], "end");
      const bool b_logical = word_is(w[i + 1], wl[i + 1], "start") || word_is(w[i + 1], wl[i + 1], "end");
      if (a_logical && b_logical) {
        out->logical = 1;
        out->desc = (uint8_t)((word_is(w[i], wl[i], "end") ? 2 : 0) + (word_is(w[i + 1], wl[i + 1], "end") ? 1 : 0));
        return true;
      }
      const bool a_vert = word_is(w[i], wl[i], "top") || word_is(w[i], wl[i], "bottom");
      const bool b_horiz = word_is(w[i + 1], wl[i + 1], "left") || word_is(w[i + 1], wl[i + 1], "right");
      if (a_vert && b_horiz) {
        const bool bottom = word_is(w[i], wl[i], "bottom");
        const bool right = word_is(w[i + 1], wl[i + 1], "right");
        out->slot = (uint8_t)(bottom ? (right ? GMARK_CSS_CORNER_BOTTOM_RIGHT : GMARK_CSS_CORNER_BOTTOM_LEFT)
                                     : (right ? GMARK_CSS_CORNER_TOP_RIGHT : GMARK_CSS_CORNER_TOP_LEFT));
        return true;
      }
    }
    return false;
  case GMARK_CSS_LOGICAL_AXES: {
    const char * last = w[k - 1];
    const size_t ll = wl[k - 1];
    if (word_is(last, ll, "x") || word_is(last, ll, "width")) {
      out->slot = GMARK_CSS_AXIS_HORIZONTAL;
      return true;
    }
    if (word_is(last, ll, "y") || word_is(last, ll, "height")) {
      out->slot = GMARK_CSS_AXIS_VERTICAL;
      return true;
    }
    const char * axis = last;
    size_t al = ll;
    if (word_is(last, ll, "size") && k >= 2) {
      axis = w[k - 2];
      al = wl[k - 2];
    }
    if (word_is(axis, al, "block") || word_is(axis, al, "inline")) {
      out->logical = 1;
      out->desc = word_is(axis, al, "inline") ? 1 : 0;
      return true;
    }
    return false;
  }
  default:
    return false;
  }
}

size_t css_logical_slot_of(const css_lmember * m, const GMARK_CSS_Flow * flow) {
  if (!m->logical) {
    return m->slot;
  }
  switch ((GMARK_CSS_Logical_Kind)m->kind) {
  case GMARK_CSS_LOGICAL_SIDES:
    return m->desc < 2 ? (size_t)gmark_css_flow_block_side(flow, m->desc == 1) : (size_t)gmark_css_flow_inline_side(flow, m->desc == 3);
  case GMARK_CSS_LOGICAL_CORNERS: {
    const GMARK_CSS_Side b = gmark_css_flow_block_side(flow, (m->desc & 2) != 0);
    const GMARK_CSS_Side i = gmark_css_flow_inline_side(flow, (m->desc & 1) != 0);
    const GMARK_CSS_Side vertical = (b == GMARK_CSS_SIDE_TOP || b == GMARK_CSS_SIDE_BOTTOM) ? b : i;
    const GMARK_CSS_Side horizontal = (b == GMARK_CSS_SIDE_LEFT || b == GMARK_CSS_SIDE_RIGHT) ? b : i;
    if (vertical == GMARK_CSS_SIDE_TOP) {
      return horizontal == GMARK_CSS_SIDE_LEFT ? GMARK_CSS_CORNER_TOP_LEFT : GMARK_CSS_CORNER_TOP_RIGHT;
    }
    return horizontal == GMARK_CSS_SIDE_LEFT ? GMARK_CSS_CORNER_BOTTOM_LEFT : GMARK_CSS_CORNER_BOTTOM_RIGHT;
  }
  case GMARK_CSS_LOGICAL_AXES:
    return (size_t)gmark_css_flow_axis(flow, m->desc == 1);
  default:
    return 0;
  }
}

/* ---- the registry -------------------------------------------------------------------------------- */

static GMARK_CSS_Status member_of(const GMARK_CSS_Registry * registry, GMARK_CSS_Property_Id property, css_lmember * lm,
    const char ** group_out, GMARK_CSS_Property_Id * resolved) {
  const GMARK_CSS_Property_Id id = gmark_css_registry_resolve_alias(registry, property);
  GMARK_CSS_Property_Info info;
  if (!id || !gmark_css_registry_property_info(registry, id, &info)) {
    return GMARK_CSS_E_INVALID;
  }
  if (resolved) {
    *resolved = id;
  }
  memset(lm, 0, sizeof *lm);
  if (!info.logical_group) {
    return GMARK_CSS_OK;
  }
  if (group_out) {
    *group_out = info.logical_group;
  }
  if (!css_logical_describe(info.logical_group, info.name, info.name_length, lm)) {
    lm->kind = GMARK_CSS_LOGICAL_NONE;
    return GMARK_CSS_E_UNSUPPORTED;
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_logical_member(const GMARK_CSS_Registry * registry, GMARK_CSS_Property_Id property,
    GMARK_CSS_Logical_Member * out) {
  if (!out) {
    return GMARK_CSS_E_INVALID;
  }
  memset(out, 0, sizeof *out);
  if (!registry) {
    return GMARK_CSS_E_INVALID;
  }
  css_lmember lm;
  const char * group = NULL;
  const GMARK_CSS_Status st = member_of(registry, property, &lm, &group, NULL);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!group) {
    return GMARK_CSS_OK;
  }
  out->kind = (GMARK_CSS_Logical_Kind)lm.kind;
  out->group = group;
  out->logical = lm.logical != 0;
  out->slot = lm.logical ? 0 : lm.slot;
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_logical_slot(const GMARK_CSS_Registry * registry, GMARK_CSS_Property_Id property, const GMARK_CSS_Flow * flow,
    GMARK_CSS_Logical_Kind * kind, size_t * slot) {
  if (!registry || !flow || !slot) {
    return GMARK_CSS_E_INVALID;
  }
  css_lmember lm;
  const char * group = NULL;
  GMARK_CSS_Status st = member_of(registry, property, &lm, &group, NULL);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!group || lm.kind == GMARK_CSS_LOGICAL_NONE) {
    return GMARK_CSS_E_INVALID;
  }
  if (kind) {
    *kind = (GMARK_CSS_Logical_Kind)lm.kind;
  }
  *slot = css_logical_slot_of(&lm, flow);
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_logical_sharers(const GMARK_CSS_Registry * registry, GMARK_CSS_Property_Id property,
    const GMARK_CSS_Flow * flow, size_t index, size_t * count, GMARK_CSS_Property_Id * member) {
  if (!registry || !flow) {
    return GMARK_CSS_E_INVALID;
  }
  if (member) {
    *member = GMARK_CSS_PROPERTY_NONE;
  }
  css_lmember lm;
  const char * group = NULL;
  GMARK_CSS_Status st = member_of(registry, property, &lm, &group, NULL);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!group || lm.kind == GMARK_CSS_LOGICAL_NONE) {
    return GMARK_CSS_E_INVALID;
  }
  const size_t want = css_logical_slot_of(&lm, flow);
  const size_t n = gmark_css_registry_logical_group_size(group, strlen(group));
  size_t found = 0;
  for (size_t i = 0; i < n; i++) {
    const GMARK_CSS_Property_Id m = gmark_css_registry_logical_group_member(registry, group, strlen(group), i);
    GMARK_CSS_Property_Info mi;
    css_lmember ml;
    if (!m || !gmark_css_registry_property_info(registry, m, &mi) || !css_logical_describe(group, mi.name, mi.name_length, &ml)) {
      continue;
    }
    if (css_logical_slot_of(&ml, flow) == want) {
      if (found == index && member) {
        *member = m;
      }
      found++;
    }
  }
  if (count) {
    *count = found;
  }
  return GMARK_CSS_OK;
}

GMARK_CSS_Status gmark_css_logical_map(const GMARK_CSS_Registry * registry, GMARK_CSS_Property_Id property, const GMARK_CSS_Flow * flow,
    GMARK_CSS_Property_Id * physical) {
  if (!registry || !flow || !physical) {
    return GMARK_CSS_E_INVALID;
  }
  css_lmember lm;
  const char * group = NULL;
  GMARK_CSS_Property_Id id = 0;
  GMARK_CSS_Status st = member_of(registry, property, &lm, &group, &id);
  if (st != GMARK_CSS_OK) {
    return st;
  }
  if (!group || lm.kind == GMARK_CSS_LOGICAL_NONE) {
    return GMARK_CSS_E_INVALID;
  }
  if (!lm.logical) {
    *physical = id;
    return GMARK_CSS_OK;
  }
  const size_t want = css_logical_slot_of(&lm, flow);
  const size_t n = gmark_css_registry_logical_group_size(group, strlen(group));
  for (size_t i = 0; i < n; i++) {
    const GMARK_CSS_Property_Id m = gmark_css_registry_logical_group_member(registry, group, strlen(group), i);
    GMARK_CSS_Property_Info mi;
    css_lmember ml;
    if (!m || !gmark_css_registry_property_info(registry, m, &mi) || !css_logical_describe(group, mi.name, mi.name_length, &ml)) {
      continue;
    }
    if (!ml.logical && ml.slot == want) {
      *physical = m;
      return GMARK_CSS_OK;
    }
  }
  return GMARK_CSS_E_UNSUPPORTED;
}
