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
 * The units of a computation: what a relative length is in px for the property being computed (Values 4, 6.1 and 6.1.2: font-relative lengths
 * against the font-size of the element, or of its parent for `font-size` itself; viewport lengths against the environment; container lengths by
 * the environment's callback), and the resolution of a relative URL (RFC 3986, 5.2).
 */

#include <string.h>

#include "css_compute_internal.h"
#include "css_container_reads.h"
#include "css_cq_unit.h"
#include "css_exact.h"
#include "css_font_metric.h"

/* ---- the font of the element ----------------------------------------------------------------------- */

static double font_px_of(const css_state * st, const GMARK_CSS_Computed_Style * style) {
  const GMARK_CSS_Compute_Context * cc = st->cc;
  if (!style || !cc->pid[CSS_P_FONT_SIZE]) {
    return st->env->default_font_size;
  }
  const GMARK_CSS_Value * v = gmark_css_value_set_root(style->vals[cc->pid[CSS_P_FONT_SIZE] - 1]);
  if (v && v->kind == GMARK_CSS_VAL_DIMENSION && v->unit == GMARK_CSS_UNIT_PX) {
    return v->number;
  }
  return st->env->default_font_size;
}

/// The mark of the font size of a style.
static uint16_t font_size_assumed(const css_state * st, const GMARK_CSS_Computed_Style * style) {
  return css_style_assumed(style, st->cc->pid[CSS_P_FONT_SIZE]);
}

double css_st_parent_font_px_quiet(const css_state * st) {
  return font_px_of(st, st->parent);
}

void css_st_note_parent_font(css_state * st) {
  st->assumed |= font_size_assumed(st, st->parent);
}

double css_st_parent_font_px(css_state * st) {
  css_st_note_parent_font(st);
  return font_px_of(st, st->parent);
}

/// Whether the property being computed is a font-affecting property. Values 4, 6.1.1 (served 2026-10-30): "Properties that affect the font size or font metrics of an
/// element are font-affecting properties. When used in the value of any font-affecting property on the element they refer to, the font-relative lengths resolve
/// against the computed metrics of the parent element". Its note names them: "Most properties defined in [[css-fonts-4]] are font-affecting properties, as is
/// 'math-style' and 'math-depth'"; the font-size and the font-* properties (font-weight, font-style, font-width, font-size-adjust, font-palette, the font-variant-* ones,
/// font-feature-settings, font-variation-settings ...) are the ones that name the font. `math-depth` decides `font-size: math`, so an `em` in it read on the element would be a cycle.
static bool font_affecting(const css_state * st) {
  const GMARK_CSS_Compute_Context * cc = st->cc;
  if (st->current == cc->pid[CSS_P_FONT_SIZE] || st->current == cc->pid[CSS_P_MATH_DEPTH] || st->current == cc->pid[CSS_P_MATH_STYLE]) {
    return true;
  }
  const css_pmeta * m = st->current ? &cc->meta[st->current - 1] : NULL;
  return m && m->name_length > 5 && memcmp(m->name, "font-", 5) == 0;
}

double css_st_em(css_state * st) {
  if (font_affecting(st)) {
    return css_st_parent_font_px(st);
  }
  st->assumed |= font_size_assumed(st, st->style);
  return font_px_of(st, st->style);
}

void css_st_font_query(css_state * st, bool root, GMARK_CSS_Font_Query * q) {
  if (root) {
    const css_root_info * r = &st->style->root;
    memset(q, 0, sizeof *q);
    q->element = NULL;
    if (r->valid) {
      st->assumed |= (uint16_t)(r->size_assumed | r->font_assumed);
      q->family = gmark_css_value_set_root(r->family);
      q->size_adjust = gmark_css_value_set_root(r->size_adjust);
      q->size_px = r->font_px;
      q->weight = r->weight;
      q->width_percent = r->width_percent;
      q->style = r->style;
      q->has_oblique_angle = r->has_oblique_angle;
      q->oblique_degrees = r->oblique_degrees;
      q->oblique_only = r->oblique_only;
      q->writing_mode = r->writing_mode;
      q->text_orientation = r->text_orientation;
    }
    else {
      /* the root is being computed: its font is not known yet, and the initial one has the default size */
      q->size_px = st->env->default_font_size;
      q->weight = 400.0;
      q->width_percent = 100.0;
      q->writing_mode = st->style->flow.writing_mode;
      q->text_orientation = st->style->flow.text_orientation;
    }
    return;
  }
  if (font_affecting(st) && st->parent) {
    st->assumed |= css_style_font_assumed(st->parent);
    css_st_font_query_of(st->parent, css_st_parent_font_px(st), q);
    q->element = st->element;
    return;
  }
  st->assumed |= (uint16_t)(font_size_assumed(st, st->style) | css_style_font_assumed(st->style));
  css_st_font_query_of(st->style, font_px_of(st, st->style), q);
  q->element = st->element;
}

void css_st_inherited_font_query(css_state * st, GMARK_CSS_Font_Query * q) {
  if (st->parent) {
    st->assumed |= css_style_font_assumed(st->parent);
    css_st_font_query_of(st->parent, css_st_parent_font_px(st), q);
  }
  else {
    /* the root inherits the initial font: no family (the caller's default), the default size, and the initial weight, width, style and flow */
    memset(q, 0, sizeof *q);
    q->size_px = st->env->default_font_size;
    q->weight = 400.0;
    q->width_percent = 100.0;
  }
  q->element = st->element;
}

/// The line height of a style in px; false (and the failure set) only when the callback answered with what is not a length. A `normal` that the environment cannot say is assumed.
/// `size_assumed` is the mark of `font_px`, noted when the line height is made from the font size; the mark of `lh` itself is the reader's to note.
static bool line_height_px(css_state * st, const GMARK_CSS_Computed_Style * style, const GMARK_CSS_Value * lh, double font_px, uint16_t size_assumed, bool root,
    double * px) {
  if (lh && lh->kind == GMARK_CSS_VAL_NUMBER) {
    st->assumed |= size_assumed;
    *px = lh->number * font_px;
    return true;
  }
  if (lh && lh->kind == GMARK_CSS_VAL_DIMENSION && lh->unit == GMARK_CSS_UNIT_PX) {
    *px = lh->number;
    return true;
  }
  /* normal (or a value that has no length yet): the environment's metric */
  st->assumed |= size_assumed;
  if (st->env->normal_line_height) {
    GMARK_CSS_Font_Query q;
    if (root) {
      css_st_font_query(st, true, &q);
    }
    else {
      st->assumed |= css_style_font_assumed(style);
      css_st_font_query_of(style, font_px, &q);
      q.element = st->element;
    }
    double v = 0.0;
    if (st->env->normal_line_height(st->env->user, &q, &v)) {
      if (!css_callback_length_ok(v)) {
        css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, "normal_line_height", "the normal_line_height callback gave a line height that is not a finite, non-negative length");
        return false;
      }
      *px = v;
      return true;
    }
  }
  st->assumed |= root ? GMARK_CSS_ASSUMED_RLH : GMARK_CSS_ASSUMED_LH;
  *px = CSS_ASSUMED_NORMAL_LINE_EM * font_px;
  return true;
}

/// The mark of a unit whose metric was assumed.
static uint16_t css_assumed_bit(GMARK_CSS_Font_Metric metric, bool root) {
  switch (metric) {
  case GMARK_CSS_METRIC_EX: return root ? GMARK_CSS_ASSUMED_REX : GMARK_CSS_ASSUMED_EX;
  case GMARK_CSS_METRIC_CH: return root ? GMARK_CSS_ASSUMED_RCH : GMARK_CSS_ASSUMED_CH;
  case GMARK_CSS_METRIC_CAP:
  case GMARK_CSS_METRIC_ASCENT: return root ? GMARK_CSS_ASSUMED_RCAP : GMARK_CSS_ASSUMED_CAP;
  case GMARK_CSS_METRIC_IC: break;
  }
  return root ? GMARK_CSS_ASSUMED_RIC : GMARK_CSS_ASSUMED_IC;
}

static bool metric_px(css_state * st, GMARK_CSS_Unit unit, bool root, double * px) {
  GMARK_CSS_Font_Metric metric = GMARK_CSS_METRIC_EX;
  switch (unit) {
  case GMARK_CSS_UNIT_EX: case GMARK_CSS_UNIT_REX: metric = GMARK_CSS_METRIC_EX; break;
  case GMARK_CSS_UNIT_CH: case GMARK_CSS_UNIT_RCH: metric = GMARK_CSS_METRIC_CH; break;
  case GMARK_CSS_UNIT_CAP: case GMARK_CSS_UNIT_RCAP: metric = GMARK_CSS_METRIC_CAP; break;
  default: metric = GMARK_CSS_METRIC_IC; break;
  }
  GMARK_CSS_Font_Query q;
  css_st_font_query(st, root, &q);
  /* the callback gives the metric at the query's size; the unit is that metric (a length, in px) */
  bool assumed = false;
  if (!css_font_metric_value(st->env->font_metric, st->env->user, &q, metric, px, &assumed)) {
    css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, "font_metric", "the font_metric callback gave a metric that is not a finite, non-negative length");
    return false;
  }
  if (assumed) {
    st->assumed |= css_assumed_bit(metric, root);
  }
  return true;
}

/* ---- one unit in px --------------------------------------------------------------------------------- */

/// The size of the viewport on an axis: a hundred units of the viewport are that many px, so one unit is it over `den` (100), which is not a double.
static double viewport_part(const GMARK_CSS_Size * s, int axis) {
  return axis == 0 ? s->width : s->height;
}

/// The answer of this thread's resolver (a document's) for one axis of the query container of the element being computed.
static css_cq_unit_answer cq_resolve(const css_state * st, GMARK_CSS_Container_Axis axis, double * px, GMARK_CSS_Status * status, const char ** name) {
  const css_cq_resolver * r = css_cq_resolver_get();
  return r && st->element ? r->size(r->user, st->cc, st->element, st->pseudo, axis, px, status, name) : CSS_CQ_UNIT_NOT_MINE;
}

bool css_st_cq_available(css_state * st) {
  if (st->env->container_size) {
    return true;
  }
  static const GMARK_CSS_Container_Axis axes[] = {GMARK_CSS_CONTAINER_WIDTH, GMARK_CSS_CONTAINER_HEIGHT};
  for (size_t i = 0; i < 2; i++) {
    double px = 0;
    GMARK_CSS_Status status = GMARK_CSS_E_UNSUPPORTED;
    const char * name = NULL;
    const css_cq_unit_answer a = cq_resolve(st, axes[i], &px, &status, &name);
    if (a == CSS_CQ_UNIT_NOT_MINE || (a == CSS_CQ_UNIT_FAILED && status == GMARK_CSS_E_UNSUPPORTED)) {
      return false;
    }
  }
  return true;
}

bool css_unit_reads_flow(GMARK_CSS_Unit unit) {
  switch (unit) {
  case GMARK_CSS_UNIT_VI: case GMARK_CSS_UNIT_SVI: case GMARK_CSS_UNIT_LVI: case GMARK_CSS_UNIT_DVI:
  case GMARK_CSS_UNIT_VB: case GMARK_CSS_UNIT_SVB: case GMARK_CSS_UNIT_LVB: case GMARK_CSS_UNIT_DVB:
  case GMARK_CSS_UNIT_CQI: case GMARK_CSS_UNIT_CQB:
    return true;
  default:
    return false;
  }
}

/// The element's writing mode, for a unit of its inline or block axis. The properties of a style are computed with the flow first, but a custom property is computed before any of them, so it
/// is computed here if it is not there yet. A flow that is itself being computed (it reads the value that is asking) is a cycle, which compute_property() finds when it comes back.
static bool css_st_flow_ready(css_state * st) {
  static const int flow_props[] = {CSS_P_WRITING_MODE, CSS_P_DIRECTION, CSS_P_TEXT_ORIENTATION};
  for (size_t i = 0; i < sizeof flow_props / sizeof *flow_props; i++) {
    bool cycle = false;
    if (!st->cc->pid[flow_props[i]]) {
      continue;
    }
    const GMARK_CSS_Status status = css_st_ensure(st, st->cc->pid[flow_props[i]], &cycle);
    if (status != GMARK_CSS_OK) {
      if (st->status == GMARK_CSS_OK) {
        css_st_fail(st, status, NULL, NULL);
      }
      return false;
    }
  }
  return true;
}

bool css_unit_is_root_relative(GMARK_CSS_Unit unit) {
  return unit == GMARK_CSS_UNIT_REM || unit == GMARK_CSS_UNIT_REX || unit == GMARK_CSS_UNIT_RCH || unit == GMARK_CSS_UNIT_RCAP || unit == GMARK_CSS_UNIT_RIC || unit == GMARK_CSS_UNIT_RLH;
}

static _Thread_local bool tls_root_unit;

bool css_root_unit_swap(bool seen) {
  const bool was = tls_root_unit;
  tls_root_unit = seen;
  return was;
}

/// The size of one unit as a ratio of two doubles, `*num / *den` px, so that a length of `n` units is `n * num / den` rounded once (css_exact_mul_div()): a viewport or
/// container unit is a hundredth of a size, and a hundredth is not a double; `5vw` of a 1280 px viewport is 64 and was 5 * 12.8000000000000007.
bool css_st_unit_ratio(css_state * st, GMARK_CSS_Unit unit, double * num, double * den) {
  *den = 1.0;
  const GMARK_CSS_Compute_Context * cc = st->cc;
  const GMARK_CSS_Environment * env = st->env;
  const char * name = gmark_css_unit_name(unit);
  if (css_unit_is_root_relative(unit)) {
    tls_root_unit = true;
  }
  switch (unit) {
  case GMARK_CSS_UNIT_EM:
    *num = css_st_em(st);
    return true;
  case GMARK_CSS_UNIT_REM:
    *num = st->style->root.valid ? st->style->root.font_px : (st->parent ? st->parent->root.font_px : env->default_font_size);
    st->assumed |= st->style->root.valid ? st->style->root.size_assumed : (st->parent ? st->parent->root.size_assumed : 0);
    return true;
  case GMARK_CSS_UNIT_EX: case GMARK_CSS_UNIT_CH: case GMARK_CSS_UNIT_CAP: case GMARK_CSS_UNIT_IC:
    return metric_px(st, unit, false, num);
  case GMARK_CSS_UNIT_REX: case GMARK_CSS_UNIT_RCH: case GMARK_CSS_UNIT_RCAP: case GMARK_CSS_UNIT_RIC:
    return metric_px(st, unit, true, num);
  case GMARK_CSS_UNIT_LH: {
    /* the line height of the element, or of its parent in line-height itself and in font-size (CSS Values 4: "when lh or rlh units are used in the value of the line-height property or font-affecting
       properties on the element they refer to, they resolve against the computed line-height and font metrics of the parent element": the font size being computed is the one the line height would
       be a multiple of) */
    if (st->current == cc->pid[CSS_P_LINE_HEIGHT] || st->current == cc->pid[CSS_P_FONT_SIZE]) {
      if (st->parent) {
        st->assumed |= css_style_assumed(st->parent, cc->pid[CSS_P_LINE_HEIGHT]);
        return line_height_px(st, st->parent, gmark_css_value_set_root(st->parent->vals[cc->pid[CSS_P_LINE_HEIGHT] - 1]), css_st_parent_font_px_quiet(st),
            font_size_assumed(st, st->parent), false, num);
      }
      return line_height_px(st, st->style, NULL, env->default_font_size, 0, false, num);
    }
    const double f = font_px_of(st, st->style);
    const GMARK_CSS_Value * own = css_st_root(st, cc->pid[CSS_P_LINE_HEIGHT]);
    return line_height_px(st, st->style, own, f, font_size_assumed(st, st->style), false, num);
  }
  case GMARK_CSS_UNIT_RLH: {
    const css_root_info * r = st->style->root.valid ? &st->style->root : (st->parent ? &st->parent->root : &st->style->root);
    st->assumed |= r->line_height_assumed;
    return line_height_px(st, st->style, gmark_css_value_set_root(r->line_height), r->valid ? r->font_px : env->default_font_size, r->valid ? r->size_assumed : 0, true, num);
  }
  case GMARK_CSS_UNIT_VW: case GMARK_CSS_UNIT_LVW: *num = viewport_part(&env->large_viewport, 0); *den = 100.0; return true;
  case GMARK_CSS_UNIT_SVW: *num = viewport_part(&env->small_viewport, 0); *den = 100.0; return true;
  case GMARK_CSS_UNIT_DVW: *num = viewport_part(&env->dynamic_viewport, 0); *den = 100.0; return true;
  case GMARK_CSS_UNIT_VH: case GMARK_CSS_UNIT_LVH: *num = viewport_part(&env->large_viewport, 1); *den = 100.0; return true;
  case GMARK_CSS_UNIT_SVH: *num = viewport_part(&env->small_viewport, 1); *den = 100.0; return true;
  case GMARK_CSS_UNIT_DVH: *num = viewport_part(&env->dynamic_viewport, 1); *den = 100.0; return true;
  default:
    break;
  }
  /* the inline and block axes of `vi` and `vb` are the box's own (Values 4, "The Various Viewport-relative Units": "in the box's inline axis"; the summary table that names the root element's is
     informative, and the change list says the units were switched to the writing mode of the element); the flow is computed before every property that takes a length. min and max are of both axes */
  const bool logical = css_unit_reads_flow(unit);
  if (logical && !css_st_flow_ready(st)) {
    return false;
  }
  const bool vertical = st->style->flow.writing_mode != GMARK_CSS_WRITING_MODE_HORIZONTAL_TB;
  const GMARK_CSS_Size * vp = NULL;
  int kind = 0; /* 0 inline, 1 block, 2 min, 3 max */
  switch (unit) {
  case GMARK_CSS_UNIT_VI: case GMARK_CSS_UNIT_LVI: vp = &env->large_viewport; kind = 0; break;
  case GMARK_CSS_UNIT_SVI: vp = &env->small_viewport; kind = 0; break;
  case GMARK_CSS_UNIT_DVI: vp = &env->dynamic_viewport; kind = 0; break;
  case GMARK_CSS_UNIT_VB: case GMARK_CSS_UNIT_LVB: vp = &env->large_viewport; kind = 1; break;
  case GMARK_CSS_UNIT_SVB: vp = &env->small_viewport; kind = 1; break;
  case GMARK_CSS_UNIT_DVB: vp = &env->dynamic_viewport; kind = 1; break;
  case GMARK_CSS_UNIT_VMIN: case GMARK_CSS_UNIT_LVMIN: vp = &env->large_viewport; kind = 2; break;
  case GMARK_CSS_UNIT_SVMIN: vp = &env->small_viewport; kind = 2; break;
  case GMARK_CSS_UNIT_DVMIN: vp = &env->dynamic_viewport; kind = 2; break;
  case GMARK_CSS_UNIT_VMAX: case GMARK_CSS_UNIT_LVMAX: vp = &env->large_viewport; kind = 3; break;
  case GMARK_CSS_UNIT_SVMAX: vp = &env->small_viewport; kind = 3; break;
  case GMARK_CSS_UNIT_DVMAX: vp = &env->dynamic_viewport; kind = 3; break;
  default: break;
  }
  if (vp) {
    const double w = vp->width, h = vp->height;
    switch (kind) {
    case 0: *num = vertical ? h : w; break;
    case 1: *num = vertical ? w : h; break;
    case 2: *num = w < h ? w : h; break;
    default: *num = w < h ? h : w; break;
    }
    *den = 100.0;
    return true;
  }
  /* container query lengths. The axes asked for are physical: `cqi` and `cqb` are the element's own inline and block axes (both browsers; Conditional 5, "on the relevant axis (or axes) described
     by the unit"), and the query container of an axis is the nearest ancestor that accepts size queries on it, whatever that ancestor calls it */
  const GMARK_CSS_Container_Axis inline_axis = vertical ? GMARK_CSS_CONTAINER_HEIGHT : GMARK_CSS_CONTAINER_WIDTH;
  const GMARK_CSS_Container_Axis block_axis = vertical ? GMARK_CSS_CONTAINER_WIDTH : GMARK_CSS_CONTAINER_HEIGHT;
  GMARK_CSS_Container_Axis axes[2];
  size_t naxes = 1;
  bool take_min = false, take_max = false;
  switch (unit) {
  case GMARK_CSS_UNIT_CQW: axes[0] = GMARK_CSS_CONTAINER_WIDTH; break;
  case GMARK_CSS_UNIT_CQH: axes[0] = GMARK_CSS_CONTAINER_HEIGHT; break;
  case GMARK_CSS_UNIT_CQI: axes[0] = inline_axis; break;
  case GMARK_CSS_UNIT_CQB: axes[0] = block_axis; break;
  /* the smaller and the larger of `cqi` and `cqb`, which are the two physical axes whichever way the element writes */
  case GMARK_CSS_UNIT_CQMIN: axes[0] = GMARK_CSS_CONTAINER_WIDTH; axes[1] = GMARK_CSS_CONTAINER_HEIGHT; naxes = 2; take_min = true; break;
  case GMARK_CSS_UNIT_CQMAX: axes[0] = GMARK_CSS_CONTAINER_WIDTH; axes[1] = GMARK_CSS_CONTAINER_HEIGHT; naxes = 2; take_max = true; break;
  default:
    css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, name ? name : "unit", "this unit is not a length that has a pixel size");
    return false;
  }
  double v[2] = {0, 0};
  for (size_t i = 0; i < naxes; i++) {
    double size = 0;
    bool found = false;
    if (env->container_size) {
      /* the caller's answer, whoever else could give one */
      css_cq_note_unit_callback(); /* the dependency report counts the callbacks that are made, to see that the caller's reached the library's answer */
      const GMARK_CSS_Status answered = env->container_size(env->user, st->element, axes[i], &size, &found);
      if (answered != GMARK_CSS_OK) {
        css_st_fail(st, answered, "container_size", "the size of the query container could not be had");
        return false;
      }
    }
    else {
      GMARK_CSS_Status failed = GMARK_CSS_E_UNSUPPORTED;
      const char * missing = NULL;
      const css_cq_unit_answer a = cq_resolve(st, axes[i], &size, &failed, &missing);
      if (a == CSS_CQ_UNIT_NOT_MINE) {
        css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, name, "the environment has no container_size callback");
        return false;
      }
      if (a == CSS_CQ_UNIT_FAILED) {
        css_st_fail(st, failed, missing, "the size of the query container could not be had");
        return false;
      }
      found = a == CSS_CQ_UNIT_SIZE;
    }
    if (!found) {
      /* "If no eligible query container is available, then use the small viewport size for that axis" (Conditional 5, "Container Relative Lengths") */
      size = axes[i] == GMARK_CSS_CONTAINER_HEIGHT ? env->small_viewport.height : env->small_viewport.width;
    }
    else if (!css_callback_length_ok(size)) {
      css_st_fail(st, GMARK_CSS_E_UNSUPPORTED, "container_size", "the container's size is not a finite, non-negative length");
      return false;
    }
    v[i] = size;
  }
  *num = naxes == 1 ? v[0] : take_min ? (v[0] < v[1] ? v[0] : v[1]) : take_max ? (v[0] < v[1] ? v[1] : v[0]) : v[0];
  *den = 100.0;
  return true;
}

bool css_st_unit_px(css_state * st, GMARK_CSS_Unit unit, double * px) {
  double num = 0.0, den = 1.0;
  if (!css_st_unit_ratio(st, unit, &num, &den)) {
    return false;
  }
  *px = den == 1.0 ? num : css_exact_mul_div(1.0, num, den);
  return true;
}

GMARK_CSS_Status css_computed_unit_px(const GMARK_CSS_Computed_Style * style, GMARK_CSS_Unit unit, double * px, uint16_t * assumed) {
  const GMARK_CSS_Compute_Context * cc = style->cc;
  css_state st;
  memset(&st, 0, sizeof st);
  st.cc = cc;
  st.env = &cc->env;
  st.style = (GMARK_CSS_Computed_Style *)style; /* read only: no property is being computed (`current` is 0), so nothing is a font-affecting use and nothing is written */
  st.element = style->element;
  st.done = cc->all_done; /* every property of a finished style is there to be read */
  st.read_only = true;
  const bool ok = css_st_unit_px(&st, unit, px);
  *assumed |= st.assumed;
  return ok ? GMARK_CSS_OK : st.status;
}

/* ---- URLs --------------------------------------------------------------------------------------------- */

typedef struct {
  GMARK_Allocator alloc;
  char * data;
  size_t len, cap;
  bool oom;
} ubuf;

static bool ub_put(ubuf * b, const char * s, size_t n) {
  if (b->oom) {
    return false;
  }
  if (b->len + n + 1 > b->cap) {
    size_t cap = b->cap ? b->cap : 128;
    while (cap < b->len + n + 1) {
      if (cap > SIZE_MAX / 2) {
        b->oom = true;
        return false;
      }
      cap *= 2;
    }
    char * grown = gmark_allocator_realloc(&b->alloc, b->data, cap);
    if (!grown) {
      b->oom = true;
      return false;
    }
    b->data = grown;
    b->cap = cap;
  }
  if (n) {
    memcpy(b->data + b->len, s, n);
  }
  b->len += n;
  b->data[b->len] = '\0';
  return true;
}

static bool scheme_end(const char * s, size_t n, size_t * end) {
  if (n == 0 || !((s[0] >= 'a' && s[0] <= 'z') || (s[0] >= 'A' && s[0] <= 'Z'))) {
    return false;
  }
  for (size_t i = 1; i < n; i++) {
    const char c = s[i];
    if (c == ':') {
      *end = i;
      return true;
    }
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.')) {
      return false;
    }
  }
  return false;
}

/// RFC 3986, 5.2.4: the path with `.` and `..` segments removed, appended to `out` (iterative: the output is its own stack of segments).
static void remove_dots(ubuf * out, const char * p, size_t n) {
  const size_t base = out->len;
  size_t i = 0;
  while (i < n && !out->oom) {
    if (n - i >= 3 && memcmp(p + i, "../", 3) == 0) {
      i += 3;
    }
    else if (n - i >= 2 && memcmp(p + i, "./", 2) == 0) {
      i += 2;
    }
    else if (n - i >= 3 && memcmp(p + i, "/./", 3) == 0) {
      i += 2;
    }
    else if (n - i == 2 && memcmp(p + i, "/.", 2) == 0) {
      ub_put(out, "/", 1);
      i += 2;
    }
    else if ((n - i >= 4 && memcmp(p + i, "/../", 4) == 0) || (n - i == 3 && memcmp(p + i, "/..", 3) == 0)) {
      size_t cut = out->len;
      while (cut > base && out->data[cut - 1] != '/') {
        cut--;
      }
      if (cut > base) {
        cut--; /* the slash that began the last segment goes with it */
      }
      out->len = cut;
      if (out->data) {
        out->data[out->len] = '\0';
      }
      if (n - i == 3) {
        ub_put(out, "/", 1);
        i += 3;
      }
      else {
        i += 3; /* the "/.." is consumed; the "/" that follows begins the next segment */
      }
    }
    else if ((n - i == 1 && p[i] == '.') || (n - i == 2 && memcmp(p + i, "..", 2) == 0)) {
      i = n;
    }
    else {
      size_t j = i;
      if (p[j] == '/') {
        j++;
      }
      while (j < n && p[j] != '/') {
        j++;
      }
      ub_put(out, p + i, j - i);
      i = j;
    }
  }
}

int css_resolve_url(const GMARK_Allocator * alloc, const char * base, size_t base_len, const char * ref, size_t ref_len, char ** out,
    size_t * out_len) {
  size_t e;
  *out = NULL;
  if (ref_len == 0 || ref[0] == '#') {
    return 0; /* an empty or fragment-only reference is the document itself: not resolved (Values 4, 4.5) */
  }
  if (scheme_end(ref, ref_len, &e)) {
    return 0; /* already absolute */
  }
  if (!base || !scheme_end(base, base_len, &e)) {
    return 0;
  }
  const size_t scheme_len = e;
  size_t i = scheme_len + 1;
  size_t auth_start = i, auth_end = i;
  bool has_auth = false;
  if (i + 1 < base_len && base[i] == '/' && base[i + 1] == '/') {
    has_auth = true;
    auth_start = i + 2;
    auth_end = auth_start;
    while (auth_end < base_len && base[auth_end] != '/' && base[auth_end] != '?' && base[auth_end] != '#') {
      auth_end++;
    }
    i = auth_end;
  }
  const size_t path_start = i;
  size_t path_end = i;
  while (path_end < base_len && base[path_end] != '?' && base[path_end] != '#') {
    path_end++;
  }
  size_t q_end = path_end;
  if (q_end < base_len && base[q_end] == '?') {
    while (q_end < base_len && base[q_end] != '#') {
      q_end++;
    }
  }
  size_t rp_end = 0;
  while (rp_end < ref_len && ref[rp_end] != '?' && ref[rp_end] != '#') {
    rp_end++;
  }
  const char * tail = ref + rp_end;
  const size_t tail_len = ref_len - rp_end;
  ubuf b;
  memset(&b, 0, sizeof b);
  b.alloc = *alloc;
  ub_put(&b, base, scheme_len + 1);
  if (ref_len >= 2 && ref[0] == '/' && ref[1] == '/') {
    ub_put(&b, ref, ref_len);
  }
  else {
    if (has_auth) {
      ub_put(&b, "//", 2);
      ub_put(&b, base + auth_start, auth_end - auth_start);
    }
    if (rp_end == 0) {
      ub_put(&b, base + path_start, path_end - path_start);
      if (tail[0] != '?' && q_end > path_end) {
        ub_put(&b, base + path_end, q_end - path_end);
      }
    }
    else if (ref[0] == '/') {
      remove_dots(&b, ref, rp_end);
    }
    else {
      ubuf m;
      memset(&m, 0, sizeof m);
      m.alloc = *alloc;
      if (has_auth && path_end == path_start) {
        ub_put(&m, "/", 1);
      }
      else {
        size_t cut = path_end;
        while (cut > path_start && base[cut - 1] != '/') {
          cut--;
        }
        ub_put(&m, base + path_start, cut - path_start);
      }
      ub_put(&m, ref, rp_end);
      if (!m.oom) {
        remove_dots(&b, m.data, m.len);
      }
      else {
        b.oom = true;
      }
      gmark_allocator_free(&m.alloc, m.data);
    }
    ub_put(&b, tail, tail_len);
  }
  if (b.oom) {
    gmark_allocator_free(&b.alloc, b.data);
    return -1;
  }
  *out = b.data;
  *out_len = b.len;
  return 1;
}

/* ---- the color scheme ------------------------------------------------------------------------------- */

static bool word_is(const GMARK_CSS_Value * v, const char * word) {
  if ((v->kind != GMARK_CSS_VAL_KEYWORD && v->kind != GMARK_CSS_VAL_CUSTOM_IDENT) || !v->text.data || v->text.length != strlen(word)) {
    return false;
  }
  for (size_t i = 0; i < v->text.length; i++) {
    const char c = v->text.data[i];
    if ((c >= 'A' && c <= 'Z' ? (char)(c + 32) : c) != word[i]) {
      return false;
    }
  }
  return true;
}

/// The color scheme of the page: the root's used scheme, the caller's for a detached subtree, else the user agent default (light).
static GMARK_CSS_Color_Scheme page_scheme(css_state * st, bool * defaulted) {
  if (st->parent && st->parent->root.valid) {
    *defaulted = st->parent->root.scheme_defaulted;
    return st->parent->root.scheme;
  }
  *defaulted = !st->cc->options.has_root_scheme;
  const GMARK_CSS_Environment * env = st->env;
  /* the field is appended: an environment of a caller built before it has none */
  if (!st->cc->options.has_root_scheme && env && env->size >= offsetof(GMARK_CSS_Environment, page_color_schemes) + sizeof env->page_color_schemes) {
    const GMARK_CSS_Page_Color_Schemes s = env->page_color_schemes;
    if (s >= GMARK_CSS_PAGE_SCHEMES_LIGHT && s <= GMARK_CSS_PAGE_SCHEMES_DARK_LIGHT) {
      *defaulted = false;
      if (s == GMARK_CSS_PAGE_SCHEMES_LIGHT_DARK || s == GMARK_CSS_PAGE_SCHEMES_DARK_LIGHT) {
        return css_env_scheme_preference(env);
      }
      return s == GMARK_CSS_PAGE_SCHEMES_DARK ? GMARK_CSS_SCHEME_DARK : GMARK_CSS_SCHEME_LIGHT;
    }
  }
  return st->cc->options.has_root_scheme ? st->cc->options.root_scheme : GMARK_CSS_SCHEME_LIGHT;
}

GMARK_CSS_Forced_Colors css_env_forced_colors(const GMARK_CSS_Environment * env) {
  if (!env || env->size < offsetof(GMARK_CSS_Environment, forced_colors) + sizeof env->forced_colors) {
    return GMARK_CSS_FORCED_COLORS_NONE;   /* the field is appended: an environment of a caller built before it has none */
  }
  return env->forced_colors;
}

/* Color Adjust 1, "Forced Colors Mode": a user agent that emulates a theme "must match the appropriate value of the prefers-color-scheme media query and express a corresponding user
   preference for color-scheme" when its Canvas is clearly dark or light, which the two themes' are (black, white). */
GMARK_CSS_Color_Scheme css_env_scheme_preference(const GMARK_CSS_Environment * env) {
  switch (css_env_forced_colors(env)) {
  case GMARK_CSS_FORCED_COLORS_LIGHT: return GMARK_CSS_SCHEME_LIGHT;
  case GMARK_CSS_FORCED_COLORS_DARK: return GMARK_CSS_SCHEME_DARK;
  default: return env->color_scheme;
  }
}

/// The used color scheme of an element (Color Adjust 1, 2.3), given the computed `color-scheme` (NULL: the property is not in the registry), the user's preference and the page's
/// scheme (and whether the page's was the user agent default). `*defaulted` is the annotation "this color scheme was defaulted".
GMARK_CSS_Color_Scheme css_scheme_resolve(const GMARK_CSS_Value * root, GMARK_CSS_Color_Scheme preference, GMARK_CSS_Color_Scheme page, bool page_defaulted, bool * defaulted) {
  /* "If support is null, or none of the color schemes in support are supported by the UA, return the UA default color scheme" (light), "and annotate that this color scheme was
     defaulted"; "If preference is no preference, return the first supported color scheme in support"; "If preference's color scheme is in support and supported by the UA, return that
     color scheme"; "If support is flagged as sole support, return the first supported color scheme in support"; the environment has no overriding
     preference, so: "Otherwise, return the first supported color scheme in support." `normal` is no support of the element's own: "The element color scheme
     is the same as the page color scheme" (and "noting whether the color scheme was defaulted"), and a page whose root declares none has a null support, which is the UA
     default, light, whatever the preference. An element that says `normal` (or names no scheme it can use) below a root that declares one has the page's scheme: Color Adjust 1,
     "The element color scheme is the same as the page color scheme" for `normal`; the page's is the root's used scheme, which every style of a chain carries (css_root_info), or the
     one the caller gives for a subtree computed without its ancestors (GMARK_CSS_Compute_Options::root_scheme). */
  *defaulted = false;
  if (!root || word_is(root, "normal")) {
    *defaulted = page_defaulted;
    return page;
  }
  const GMARK_CSS_Value * leaves[64];
  size_t n = 0;
  if (root->kind == GMARK_CSS_VAL_LIST) {
    for (size_t i = 0; i < root->child_count && n < 64; i++) {
      const GMARK_CSS_Value * kid = &root->children[i];
      if (kid->kind == GMARK_CSS_VAL_LIST) {
        for (size_t k = 0; k < kid->child_count && n < 64; k++) {
          leaves[n++] = &kid->children[k];
        }
      }
      else {
        leaves[n++] = kid;
      }
    }
  }
  else {
    leaves[n++] = root;
  }
  bool has_light = false, has_dark = false;
  GMARK_CSS_Color_Scheme first = GMARK_CSS_SCHEME_LIGHT;
  bool have_first = false;
  for (size_t i = 0; i < n; i++) {
    const bool light = word_is(leaves[i], "light"), dark = word_is(leaves[i], "dark");
    if (!light && !dark) {
      continue;
    }
    if (!have_first) {
      first = light ? GMARK_CSS_SCHEME_LIGHT : GMARK_CSS_SCHEME_DARK;
      have_first = true;
    }
    has_light = has_light || light;
    has_dark = has_dark || dark;
  }
  if (!have_first) {
    *defaulted = page_defaulted;
    return page;
  }
  if ((preference == GMARK_CSS_SCHEME_LIGHT && has_light) || (preference == GMARK_CSS_SCHEME_DARK && has_dark)) {
    return preference;
  }
  return first;
}

static GMARK_CSS_Color_Scheme used_scheme_of(css_state * st, bool * defaulted) {
  *defaulted = false;
  if (st->force_scheme) {
    return st->force_scheme == 1 ? GMARK_CSS_SCHEME_LIGHT : GMARK_CSS_SCHEME_DARK;
  }
  const GMARK_CSS_Compute_Context * cc = st->cc;
  const GMARK_CSS_Color_Scheme preference = css_env_scheme_preference(st->env);
  const GMARK_CSS_Property_Id id = cc->pid[CSS_P_COLOR_SCHEME];
  if (!id) {
    return preference;
  }
  const GMARK_CSS_Value_Set * set = css_st_get(st, id);
  bool page_defaulted;
  const GMARK_CSS_Color_Scheme page = page_scheme(st, &page_defaulted);
  return css_scheme_resolve(set ? gmark_css_value_set_root(set) : NULL, preference, page, page_defaulted, defaulted);
}

GMARK_CSS_Color_Scheme css_st_used_scheme(css_state * st) {
  bool defaulted;
  return used_scheme_of(st, &defaulted);
}

bool css_st_scheme_defaulted(css_state * st) {
  bool defaulted;
  (void)used_scheme_of(st, &defaulted);
  return defaulted;
}
