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
 * CSS gamut mapping of a color to an RGB destination (CSS Color Module Level 4, section 14.3, "CSS Gamut Mapping to an RGB Destination"): the binary search with local
 * MINDE, one of the three algorithms the draft allows ("Implementations may choose any of the three algorithms ... and must use their chosen algorithm wherever CSS mandates
 * that gamut mapping be performed"). It holds the lightness and the hue of the color in OkLCh and reduces its chroma until the color is in gamut or is within one just noticeable
 * difference (0.02, in OkLab) of its clipped self. The pseudocode of the draft is followed step by step.
 */

#include <ghoti.io/math/math.h>

#include "css_color_space.h"

/// The channels of a color with `none` read as zero ("a missing component behaves as a zero value", Color 4, 4.4), the flags cleared.
static void flatten(css_cs * c) {
  for (int i = 0; i < 3; i++) {
    if (c->none[i]) {
      c->c[i] = 0.0;
      c->none[i] = false;
    }
  }
  if (c->none[3]) {
    c->alpha = 0.0;
    c->none[3] = false;
  }
}

/// The gamut of an RGB space is each channel from 0 to 1; "For HSL and HWB, it returns true if the color is inside the gamut of sRGB", which the caller has converted to.
static bool in_gamut(const css_cs * c) {
  for (int i = 0; i < 3; i++) {
    if (!(c->c[i] >= 0.0 && c->c[i] <= 1.0)) {
      return false;
    }
  }
  return true;
}

/// "clip(color): converts color to destination, clamps each component to the bounds of the reference range for that component and returns the result" (`c` is already in it).
static css_cs clip(const css_cs * c) {
  css_cs r = *c;
  for (int i = 0; i < 3; i++) {
    r.c[i] = !(c->c[i] >= 0.0) ? 0.0 : c->c[i] > 1.0 ? 1.0 : c->c[i];
  }
  return r;
}

/// ΔEOK: "simply the Euclidean distance in Oklab color space" (Color 4, 20.2).
static double delta_ok(const css_cs * a, const css_cs * b) {
  css_cs x, y;
  css_cs_convert(a, GMARK_CSS_SPACE_OKLAB, &x);
  css_cs_convert(b, GMARK_CSS_SPACE_OKLAB, &y);
  flatten(&x);
  flatten(&y);
  const double dl = x.c[0] - y.c[0], da = x.c[1] - y.c[1], db = x.c[2] - y.c[2];
  return gmath_sqrt(dl * dl + da * da + db * db);
}

/// `oklab(l 0 0 / alpha)` in the gamut space, clipped (the conversion of white or black can leave a channel a rounding error outside 0 to 1).
static css_cs gray_of(double l, double alpha, GMARK_CSS_Color_Space gamut) {
  css_cs g;
  g.space = GMARK_CSS_SPACE_OKLAB;
  g.c[0] = l;
  g.c[1] = g.c[2] = 0.0;
  g.alpha = alpha;
  g.none[0] = g.none[1] = g.none[2] = g.none[3] = false;
  css_cs r;
  css_cs_convert(&g, gamut, &r);
  flatten(&r);
  return clip(&r);
}

void css_cs_gamut_map(const css_cs * in, GMARK_CSS_Color_Space gamut, css_cs * out) {
  gamut = css_cs_gamut_space(gamut);
  css_cs origin = *in;
  flatten(&origin);
  /* "if |destination| has no gamut limits ... convert |origin| to |destination| and return it" */
  if (!css_cs_has_gamut(gamut)) {
    css_cs_convert(&origin, gamut, out);
    flatten(out);
    return;
  }
  /* "if inGamut(|origin_OkLCh|) is true, convert |origin_OkLCh| to |destination|": the color converted from where it was given, which is the same color with one rounding fewer.
     This is asked first, which the draft asks after the lightness: a color in gamut with a lightness of 1 or 0 is white or black, the same color, and only this way is white exactly white. */
  css_cs direct;
  css_cs_convert(&origin, gamut, &direct);
  flatten(&direct);
  if (in_gamut(&direct)) {
    *out = direct;
    return;
  }
  css_cs oklch;
  css_cs_convert(&origin, GMARK_CSS_SPACE_OKLCH, &oklch);
  flatten(&oklch);
  /* "if the Lightness of |origin_OkLCh| is greater than or equal to 100% ... oklab(1 0 0 / origin.alpha)", and 0% likewise */
  if (oklch.c[0] >= 1.0) {
    *out = gray_of(1.0, origin.alpha, gamut);
    return;
  }
  if (!(oklch.c[0] > 0.0)) {
    *out = gray_of(0.0, origin.alpha, gamut);
    return;
  }
  const double jnd = 0.02, epsilon = 0.0001;
  css_cs current = oklch, current_rgb;
  css_cs_convert(&current, gamut, &current_rgb);
  flatten(&current_rgb);
  css_cs clipped = clip(&current_rgb);
  double e = delta_ok(&clipped, &current);
  if (e < jnd) {
    *out = clipped;
    return;
  }
  double min = 0.0, max = oklch.c[1];
  bool min_in_gamut = true;
  while (max - min > epsilon) {
    const double chroma = (min + max) / 2.0;
    current.c[1] = chroma;
    css_cs_convert(&current, gamut, &current_rgb);
    flatten(&current_rgb);
    if (min_in_gamut && in_gamut(&current_rgb)) {
      min = chroma;
      continue;
    }
    clipped = clip(&current_rgb);
    e = delta_ok(&clipped, &current);
    if (e < jnd) {
      if (jnd - e < epsilon) {
        *out = clipped;
        return;
      }
      min_in_gamut = false;
      min = chroma;
    }
    else {
      max = chroma;
    }
  }
  *out = clipped;
}
