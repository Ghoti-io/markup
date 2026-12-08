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
 * The font quantities behind `ex`, `ch`, `cap`, `ic` and `lh`: the caller's answer, or what is assumed when it has none (CSS Values 4,
 * "Font-relative Lengths": "In the cases where it is impossible or impractical to determine" a measure). One copy for the computed values and
 * for the media queries.
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_FONT_METRIC_H
#define GHOTI_IO_GMARK_SRC_CSS_FONT_METRIC_H

#include <ghoti.io/markup/macros.h>

#include <ghoti.io/markup/css/css_element.h>

/* The two numbers the specification does not state, in em: the ascent of a font nothing is known of, and its `normal` line height. */
#define CSS_ASSUMED_ASCENT_EM 0.8
#define CSS_ASSUMED_NORMAL_LINE_EM 1.2

/// A length a callback gave: finite and not negative (a NaN, an infinity or a negative size would flow into every length that is made from it).
static inline bool css_callback_length_ok(double v) {
  return v - v == 0.0 && v >= 0.0;
}

/// The metric of `query`'s font in px, from `ask` (may be NULL) or assumed (`*assumed`, which may be NULL, says which). False only when `ask` answered with what is not a length.
static inline bool css_font_metric_value(bool (*ask)(void *, const GMARK_CSS_Font_Query *, GMARK_CSS_Font_Metric, double *), void * user,
    const GMARK_CSS_Font_Query * query, GMARK_CSS_Font_Metric metric, double * px, bool * assumed) {
  if (assumed) {
    *assumed = false;
  }
  if (ask) {
    double v = 0.0;
    bool answered = ask(user, query, metric, &v);
    /* "In the cases where it is impossible or impractical to determine the cap-height, the font's ascent must be used." */
    if (!answered && metric == GMARK_CSS_METRIC_CAP) {
      v = 0.0;
      answered = ask(user, query, GMARK_CSS_METRIC_ASCENT, &v);
    }
    if (answered) {
      *px = v;
      return css_callback_length_ok(v);
    }
  }
  double em = 1.0;                                   /* ic: "it must be assumed to be 1em" */
  switch (metric) {
  case GMARK_CSS_METRIC_EX: em = 0.5; break;         /* "a value of 0.5em must be assumed" */
  case GMARK_CSS_METRIC_CH: /* "0.5em wide by 1em tall": the height where "0" is set upright */
    em = (query->writing_mode == GMARK_CSS_WRITING_MODE_VERTICAL_RL || query->writing_mode == GMARK_CSS_WRITING_MODE_VERTICAL_LR) &&
            query->text_orientation == GMARK_CSS_TEXT_ORIENTATION_UPRIGHT
        ? 1.0 : 0.5;
    break;
  case GMARK_CSS_METRIC_CAP:
  case GMARK_CSS_METRIC_ASCENT: em = CSS_ASSUMED_ASCENT_EM; break;
  case GMARK_CSS_METRIC_IC: break;
  }
  if (assumed) {
    *assumed = true;
  }
  *px = em * query->size_px;
  return true;
}

#endif
