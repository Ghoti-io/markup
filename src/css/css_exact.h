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
 * Arithmetic on lengths that rounds once.
 *
 * A computed length is a double, and a length is made by a few operations on doubles: a unit's ratio (`1cm` is 9600/254 px), a font-relative or
 * viewport length (`5vw` is 5 times a hundredth of the viewport), a percentage of a basis (`p / 100 * basis`), a sum, a product, a quotient. Done as
 * written in double arithmetic each of these rounds more than once (`value * 9600 / 254` rounds the product and then the quotient; `5 * (1280 / 100)`
 * rounds the hundredth of the viewport, which is not a double, and then the product), and the second rounding is an error of its own, which a layout
 * that snaps lengths to a grid sees as a length on the wrong side of a grid line. These functions compute the operation to about 104 bits (a
 * double-double: an unevaluated sum of two doubles, Dekker's and Knuth's error-free transformations, T. J. Dekker, Numerische Mathematik 18, 1971,
 * and D. E. Knuth, The Art of Computer Programming vol. 2, 4.2.2) and round to a double once. The result is the double nearest the exact value of
 * the operation, except where the exact value is within 2^-100 (relative) of a point halfway between two doubles; the error is then not more than
 * 0.5 ulp and 2^-100 relative.
 *
 * Every intermediate is stored through a `volatile` object, so that an x87 register's extra precision, or a contraction of a multiplication and an
 * addition into a fused one, cannot change what an error-free transformation computes. The operands are limited to the range in which the
 * transformations are exact (magnitudes between 1e-100 and 1e100, or zero); outside it, and for an infinity or a NaN, the functions do the
 * operation in plain double arithmetic, which is what a value that large or that small is entitled to.
 *
 * No function of the C library's <math.h> is used (tools/css/check-no-libm.sh).
 */

#ifndef GHOTI_IO_GMARK_SRC_CSS_CSS_EXACT_H
#define GHOTI_IO_GMARK_SRC_CSS_CSS_EXACT_H

#include <ghoti.io/markup/macros.h>

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/// An unevaluated sum `hi + lo` of two doubles with |lo| <= ulp(hi) / 2: about 104 bits.
typedef struct {
  double hi, lo;
} css_dd;

/// Whether `x` is a number the error-free transformations are exact for: zero, or a finite magnitude from 1e-100 to 1e100.
static inline bool css_dd_safe(double x) {
  const double a = x < 0.0 ? -x : x;
  return a == 0.0 || (a >= 1e-100 && a <= 1e100);
}

/// a + b = s + e exactly, for any two doubles.
static inline void css_two_sum(double a, double b, double * s, double * e) {
  volatile double sum = a + b;
  volatile double bb = sum - a;
  volatile double t = sum - bb;
  volatile double u = a - t;
  volatile double v = b - bb;
  *s = sum;
  *e = u + v;
}

/// a + b = s + e exactly, when |a| >= |b|.
static inline void css_quick_two_sum(double a, double b, double * s, double * e) {
  volatile double sum = a + b;
  volatile double t = sum - a;
  *s = sum;
  *e = b - t;
}

/// Veltkamp's split of a double into two halves of 26 bits: a = h + l exactly.
static inline void css_split(double a, double * h, double * l) {
  volatile double c = 134217729.0 * a; /* 2^27 + 1 */
  volatile double t = c - a;
  volatile double hi = c - t;
  *h = hi;
  *l = a - hi;
}

/// a * b = p + e exactly (Dekker), for operands in the safe range.
static inline void css_two_prod(double a, double b, double * p, double * e) {
  volatile double prod = a * b;
  double ah, al, bh, bl;
  css_split(a, &ah, &al);
  css_split(b, &bh, &bl);
  volatile double t1 = ah * bh;
  volatile double t2 = t1 - prod;
  volatile double t3 = ah * bl;
  volatile double t4 = t2 + t3;
  volatile double t5 = al * bh;
  volatile double t6 = t4 + t5;
  volatile double t7 = al * bl;
  *p = prod;
  *e = t6 + t7;
}

static inline css_dd css_dd_from(double a) {
  css_dd r = {a, 0.0};
  return r;
}

/// The double nearest to the value: `hi`, which is already `hi + lo` rounded.
static inline double css_dd_value(css_dd a) {
  return a.hi;
}

static inline css_dd css_dd_add_d(css_dd a, double b) {
  double s, e;
  css_two_sum(a.hi, b, &s, &e);
  volatile double e2 = e + a.lo;
  css_dd r;
  css_quick_two_sum(s, e2, &r.hi, &r.lo);
  return r;
}

static inline css_dd css_dd_add(css_dd a, css_dd b) {
  double s1, s2, t1, t2;
  css_two_sum(a.hi, b.hi, &s1, &s2);
  css_two_sum(a.lo, b.lo, &t1, &t2);
  volatile double u = s2 + t1;
  double h, l;
  css_quick_two_sum(s1, u, &h, &l);
  volatile double v = l + t2;
  css_dd r;
  css_quick_two_sum(h, v, &r.hi, &r.lo);
  return r;
}

static inline css_dd css_dd_neg(css_dd a) {
  css_dd r = {-a.hi, -a.lo};
  return r;
}

static inline css_dd css_dd_mul_d(css_dd a, double b) {
  double p, e;
  css_two_prod(a.hi, b, &p, &e);
  volatile double c = a.lo * b;
  volatile double e2 = e + c;
  css_dd r;
  css_quick_two_sum(p, e2, &r.hi, &r.lo);
  return r;
}

static inline css_dd css_dd_mul(css_dd a, css_dd b) {
  double p, e;
  css_two_prod(a.hi, b.hi, &p, &e);
  volatile double c1 = a.hi * b.lo;
  volatile double c2 = a.lo * b.hi;
  volatile double c = c1 + c2;
  volatile double e2 = e + c;
  css_dd r;
  css_quick_two_sum(p, e2, &r.hi, &r.lo);
  return r;
}

/// a / b to about 104 bits (the long division of Bailey's QD library, three quotient digits).
static inline css_dd css_dd_div(css_dd a, css_dd b) {
  const double q1 = a.hi / b.hi;
  css_dd r = css_dd_add(a, css_dd_neg(css_dd_mul_d(b, q1)));
  const double q2 = r.hi / b.hi;
  r = css_dd_add(r, css_dd_neg(css_dd_mul_d(b, q2)));
  const double q3 = r.hi / b.hi;
  css_dd q;
  css_quick_two_sum(q1, q2, &q.hi, &q.lo);
  return css_dd_add_d(q, q3);
}

/// Whether three operands of a product or a quotient are in the range the transformations are exact for.
static inline bool css_exact_ok3(double a, double b, double c) {
  return css_dd_safe(a) && css_dd_safe(b) && css_dd_safe(c) && c != 0.0;
}

/// The double nearest to a * num / den (an operation rounded once); plain `a * num / den` outside the safe range.
static inline double css_exact_mul_div(double a, double num, double den) {
  if (!css_exact_ok3(a, num, den)) {
    return a * num / den;
  }
  if (a == 0.0 || num == 0.0) {
    return a * num / den;
  }
  return css_dd_value(css_dd_div(css_dd_mul_d(css_dd_from(a), num), css_dd_from(den)));
}

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GMARK_SRC_CSS_CSS_EXACT_H
