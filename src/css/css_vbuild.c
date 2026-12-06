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
 * The builder of the value sets that computing makes: a set of its own, values in its arena, and a list of the sets its values point into (so
 * that a value that is not changed is shared and not copied).
 */

#include <string.h>

#include "css_compute_internal.h"

bool css_vb_begin(css_vb * vb, const GMARK_Allocator * alloc, size_t max_nodes) {
  memset(vb, 0, sizeof *vb);
  vb->alloc = *alloc;
  vb->max_nodes = max_nodes ? max_nodes : (size_t)1 << 20;
  vb->set = css_vset_new(alloc);
  if (!vb->set) {
    vb->status = GMARK_CSS_E_OOM;
    return false;
  }
  return true;
}

void css_vb_fail(css_vb * vb, GMARK_CSS_Status status) {
  if (vb->status == GMARK_CSS_OK) {
    vb->status = status;
  }
}

GMARK_CSS_Value * css_vb_values(css_vb * vb, size_t n) {
  if (vb->status != GMARK_CSS_OK || !vb->set) {
    return NULL;
  }
  if (n == 0) {
    n = 1;
  }
  if (n > vb->max_nodes || vb->nodes > vb->max_nodes - n) {
    css_vb_fail(vb, GMARK_CSS_E_LIMIT_DECLARATIONS);
    return NULL;
  }
  if (n > SIZE_MAX / sizeof(GMARK_CSS_Value)) {
    css_vb_fail(vb, GMARK_CSS_E_OOM);
    return NULL;
  }
  GMARK_CSS_Value * v = css_arena_alloc(&vb->set->arena, n * sizeof *v);
  if (!v) {
    css_vb_fail(vb, GMARK_CSS_E_OOM);
    return NULL;
  }
  memset(v, 0, n * sizeof *v);
  vb->nodes += n;
  vb->set->count += n;
  return v;
}

GMARK_CSS_Value * css_vb_value(css_vb * vb) {
  return css_vb_values(vb, 1);
}

const char * css_vb_str(css_vb * vb, const char * s, size_t n) {
  if (vb->status != GMARK_CSS_OK || !vb->set) {
    return NULL;
  }
  char * d = css_arena_strdup(&vb->set->arena, s ? s : "", s ? n : 0);
  if (!d) {
    css_vb_fail(vb, GMARK_CSS_E_OOM);
  }
  return d;
}

bool css_vb_dep(css_vb * vb, const GMARK_CSS_Value_Set * other) {
  if (vb->status != GMARK_CSS_OK || !vb->set) {
    return false;
  }
  if (!css_vset_depend(vb->set, other)) {
    css_vb_fail(vb, GMARK_CSS_E_OOM);
    return false;
  }
  return true;
}

GMARK_CSS_Value_Set * css_vb_finish(css_vb * vb, const GMARK_CSS_Value * root) {
  GMARK_CSS_Value_Set * set = vb->set;
  vb->set = NULL;
  if (vb->status != GMARK_CSS_OK) {
    gmark_css_value_set_free(set);
    return NULL;
  }
  set->root = root;
  return set;
}

void css_vb_abort(css_vb * vb) {
  gmark_css_value_set_free(vb->set);
  vb->set = NULL;
}

void css_v_keyword(css_vb * vb, GMARK_CSS_Value * v, const char * text) {
  const size_t n = strlen(text);
  v->kind = GMARK_CSS_VAL_KEYWORD;
  v->interp = GMARK_CSS_INTERP_DISCRETE;
  v->text.data = css_vb_str(vb, text, n);
  v->text.length = v->text.data ? n : 0;
}

void css_v_number(GMARK_CSS_Value * v, double number) {
  v->kind = GMARK_CSS_VAL_NUMBER;
  v->interp = GMARK_CSS_INTERP_NUMBER;
  v->number = number;
}

/// An <integer> is held in the range of a 32-bit integer. Values 4, 10.12 (served 2026-11-01): "CSS intentionally leaves numeric precision/range UA-defined, extremely large
/// values (including, notably, ±∞) will clamp to the minimum/maximum value allowed"; Chromium 156 and Firefox 158 both write 2147483647 for 4294967296 in z-index, order, the
/// grid lines, column-count, math-depth and the repeat counts, so that is the range this library defines.
void css_v_integer(GMARK_CSS_Value * v, double number) {
  v->kind = GMARK_CSS_VAL_INTEGER;
  v->interp = GMARK_CSS_INTERP_NUMBER;
  v->number = number > 2147483647.0 ? 2147483647.0 : number < -2147483648.0 ? -2147483648.0 : number;
}

void css_v_percentage(GMARK_CSS_Value * v, double number) {
  v->kind = GMARK_CSS_VAL_PERCENTAGE;
  v->interp = GMARK_CSS_INTERP_PERCENTAGE;
  v->number = number;
  v->number_lo = 0.0;
}

void css_v_percentage_dd(GMARK_CSS_Value * v, double number, double remainder) {
  css_v_percentage(v, number);
  v->number_lo = remainder;
}

void css_v_dimension(GMARK_CSS_Value * v, double number, GMARK_CSS_Unit unit) {
  v->kind = GMARK_CSS_VAL_DIMENSION;
  v->number = number;
  v->unit = unit;
  switch (gmark_css_unit_type(unit)) {
  case GMARK_CSS_UNIT_TYPE_LENGTH: v->interp = GMARK_CSS_INTERP_LENGTH; break;
  case GMARK_CSS_UNIT_TYPE_ANGLE: v->interp = GMARK_CSS_INTERP_ANGLE; break;
  case GMARK_CSS_UNIT_TYPE_TIME: v->interp = GMARK_CSS_INTERP_TIME; break;
  default: v->interp = GMARK_CSS_INTERP_DISCRETE; break;
  }
}

void css_v_list(GMARK_CSS_Value * v, const GMARK_CSS_Value * kids, size_t n, GMARK_CSS_List_Separator sep) {
  v->kind = GMARK_CSS_VAL_LIST;
  v->interp = GMARK_CSS_INTERP_LIST;
  v->separator = sep;
  v->children = kids;
  v->child_count = n;
}

void css_v_function(css_vb * vb, GMARK_CSS_Value * v, const char * name, const GMARK_CSS_Value * kids, size_t n) {
  const size_t len = strlen(name);
  v->kind = GMARK_CSS_VAL_FUNCTION;
  v->interp = GMARK_CSS_INTERP_DISCRETE;
  v->text.data = css_vb_str(vb, name, len);
  v->text.length = v->text.data ? len : 0;
  v->children = kids;
  v->child_count = n;
}
