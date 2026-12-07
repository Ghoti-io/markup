#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-3.0-only
#
# Copyright (C) 2026 Corey Pennycuff
#
# This file is part of Ghoti.io Markup.
#
# Ghoti.io Markup is free software: you can redistribute it and/or modify it
# under the terms of the GNU Lesser General Public License version 3 as
# published by the Free Software Foundation.
#
# Ghoti.io Markup is distributed in the hope that it will be useful, but
# WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
# or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
# License for more details.
#
# You should have received a copy of the GNU Lesser General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
"""The computed-length audit: compute lengths with the library and compare them with exact arithmetic.

    tools/css/length-audit.py --exe PATH [--seed N] [--per-class N] [--bounds FILE] [--classes a,b] [--report] [--cases FILE]

What it does. It makes a population of declarations (below), has the library compute each one (tools/css/length_audit.cpp, which only computes and
prints; `--exe` is the program the Makefile or the plant script built), and compares what came back with **the exact value**, which this file
evaluates in rational numbers (`fractions.Fraction`: no rounding anywhere). Every number a declaration holds is the double its token reads as
(Python's `float()` and the library's number parser both round a decimal correctly, so both start from the same number), each unit is its exact
ratio to the pixel (an inch is 96 px, a centimeter 9600/254 px: the table of src/css/css_units.c), the environment's sizes are the doubles the
driver is given, `larger` and `smaller` are 6/5 and 5/6 of the parent's size, an absolute-size keyword the browsers' size for a default of 9 to
16 whole pixels (KEYWORD_PX) and CSS Fonts 4's ratio of `medium` for any other default, and a
percentage is `p/100 * basis`. Nothing is rounded between the first operation and the comparison; the comparison is the only place a double is made
from the exact value (`float(Fraction)` rounds to nearest even).

The error is measured in units in the last place of the double nearest the exact value, `|computed - exact| / ulp(exact)`, two ways: against the
result (`ulp_result`) and against the **scale** of the expression (`ulp_scale`: the same expression with every term made positive and every
minus a plus). A computed length is a double, so the terms of a sum are doubles, and a result smaller than its terms by a factor of 2^k has k
fewer good bits than they had; a class whose terms cancel is held to the second, the others to the first. The chain class is held to its length:
`ulp_result / k` for a chain of k elements (every step of the chain is a double, and each rounds).

Layout snaps a length `v` to `n = round half away from zero (v * 2^20)` and then truncates `n` to a multiple of 2^14 (1/64 px). Both snaps are
computed here for the library's double and for the exact value, and the cases where they differ are counted: `snap20` (n differs) and `snap64`
(the 1/64 px result differs).

The population is made from `--seed` by the generator in this file. A class is a way a length is made; a case is one declaration of that class with
numbers from a mixture that is deliberately unkind (small integers, authors' decimals, random 53-bit mantissas over many binades, thirds and
sevenths, values on the 1/64 and 2^-20 grids, magnitudes from 1e-7 to 1e12). The classes:

    abs         one absolute length (px in cm mm Q pt pc), bare or in calc()
    abs-calc    calc() of absolute lengths and numbers: sums, products and quotients, none cancelling
    font        one font-relative length (em, rem) of a font size that is a px value, a keyword, a percentage or a calculation
    chain       an inherited font-size chain of 2 to 24 elements (px, em, %, larger, smaller, the keywords, calc of them), read as the font-size and as an em
    viewport    one viewport length (vw vh vi vb vmin vmax, small, large and dynamic forms)
    container   one container query length (cqw cqh cqi cqb cqmin cqmax), through the environment's callback
    calc-sum    calc() sums of lengths of every kind above, none cancelling
    cancel      calc() sums that cancel: a quantity written two ways (two units, em and its px, a viewport length and its px), and a remainder
    calc-prod   calc() products and quotients: a length times and over numbers, a number times a sum
    percent     calc() with a percentage, resolved with gmark_css_math_resolve() against a basis
    minmax      nested min(), max() and clamp() of the above, with and without a percentage
    tie         lengths exactly halfway between two points of the 2^-20 grid, written so that the order of operations matters

The bounds are in tools/css/length_audit_bounds.tsv. A class over its bound, with fewer cases than its minimum, with an answer that is an error,
or whose snaps differ more often than its row allows, fails the gate. `--report` prints the worst case of every class and exits 0.
"""
import argparse
import math
import os
import random
import subprocess
import sys
import tempfile
from fractions import Fraction

HERE = os.path.dirname(os.path.abspath(__file__))

ABS = {
    "px": Fraction(1), "in": Fraction(96), "cm": Fraction(9600, 254), "mm": Fraction(960, 254),
    "Q": Fraction(960, 1016), "pt": Fraction(4, 3), "pc": Fraction(16),
}
KEYWORDS = [("xx-small", 3, 5), ("x-small", 3, 4), ("small", 8, 9), ("medium", 1, 1), ("large", 6, 5), ("x-large", 3, 2), ("xx-large", 2, 1), ("xxx-large", 3, 1)]
# What Chromium and Firefox both give in standards mode (the driver computes in it) for the keywords above, in their order, at each default font size from 9 to 16.
KEYWORD_PX = {
    9: (9, 9, 9, 9, 11, 14, 18, 27), 10: (9, 9, 9, 10, 12, 15, 20, 30), 11: (9, 9, 10, 11, 13, 17, 22, 33), 12: (9, 9, 10, 12, 14, 18, 24, 36),
    13: (9, 10, 12, 13, 16, 20, 26, 39), 14: (9, 10, 12, 14, 17, 21, 28, 42), 15: (9, 10, 13, 15, 18, 23, 30, 45), 16: (9, 10, 13, 16, 18, 24, 32, 48),
}

CLASSES = ["abs", "abs-calc", "font", "chain", "viewport", "container", "calc-sum", "cancel", "calc-prod", "percent", "minmax", "tie"]

# Layout's lengths are at most 2^25 px (a 32-bit fixed point of 1/64 px); the snap of anything larger is not counted (see judge()).
SNAP_RANGE = 1 << 25

# Properties whose computed value is one length, by type, that take a negative number and a percentage.
SINKS = ["margin-left", "margin-top", "left", "word-spacing"]


def rep(x):
    """The text of a double that reads back as the same double."""
    return repr(float(x))


class Node:
    """An expression: CSS text, exact value, and scale (the value with every term positive)."""

    __slots__ = ("css", "val", "scale")

    def __init__(self, css, val, scale):
        self.css, self.val, self.scale = css, val, scale


class Gen:
    def __init__(self, rng):
        self.rng = rng

    def double(self, lo=-6, hi=9, positive=False):
        """A double from a mixture of the kinds of numbers that expose how a length is computed; decades `lo` to `hi`."""
        r = self.rng
        kind = r.randrange(10)
        if kind == 0:
            d = float(r.randint(1, 1000))
        elif kind == 1:
            d = round(r.uniform(0, 1000), r.randint(1, 3))
        elif kind == 2:
            d = r.uniform(1, 2) * 2.0 ** r.randint(int(lo * 3.32), int(hi * 3.32))
        elif kind == 3:
            d = r.choice([1 / 3, 2 / 3, 1 / 7, 1 / 9, 1 / 11, 100 / 3, 33.333333333333336, 66.66666666666667, 0.1, 0.2, 0.7, 1.1, 2.54, 25.4, 96 / 2.54])
        elif kind == 4:
            d = r.randint(1, 64 * 4096) / 64.0
        elif kind == 5:
            d = r.randint(1, 1 << 24) / float(1 << 20)
        elif kind == 6:
            d = 10.0 ** r.uniform(lo, hi)
        elif kind == 7:
            d = r.uniform(0.5, 1.5)
        elif kind == 8:
            d = float(r.randint(1, 100)) * r.choice([0.25, 0.5, 0.125, 1.5, 2.5])
        else:
            d = r.uniform(0, 100)
        if d == 0.0:
            d = 1.0
        if not positive and r.random() < 0.3:
            d = -d
        return float(d)

    def env(self):
        r = self.rng
        e = {}
        if r.random() < 0.5:
            e["vw"], e["vh"] = r.choice([(1280.0, 800.0), (375.0, 812.0), (1920.0, 1080.0), (1366.0, 768.0), (800.0, 600.0), (390.0, 844.0)])
        else:
            e["vw"] = round(r.uniform(200, 4000), r.randint(0, 3))
            e["vh"] = round(r.uniform(200, 3000), r.randint(0, 3))
        if r.random() < 0.3:
            e["svw"] = e["vw"] - r.randint(0, 20)
            e["svh"] = e["vh"] - r.randint(0, 150)
        if r.random() < 0.3:
            e["dvh"] = round(e["vh"] - r.uniform(0, 80), 2)
        e["font"] = r.choice([16.0, 16.0, 16.0, 14.0, 18.0, 12.0, round(r.uniform(8, 32), 2)])
        e["cqw"] = round(r.uniform(50, 2000), r.randint(0, 3))
        e["cqh"] = round(r.uniform(50, 1500), r.randint(0, 3))
        return e

    # ---- leaves ----------------------------------------------------------------------------------------------------------
    def abs_leaf(self, positive=False, lo=-3, hi=6):
        u = self.rng.choice(list(ABS))
        d = self.double(lo, hi, positive)
        v = Fraction(d) * ABS[u]
        return Node("%s%s" % (rep(d), u), v, abs(v))

    def viewport_leaf(self, env, positive=False):
        r = self.rng
        form = r.choice(["", "s", "l", "d"])
        unit = r.choice(["w", "h", "i", "b", "min", "max"])
        w = Fraction(env.get({"s": "svw", "d": "dvw"}.get(form, "vw"), env["vw"]))
        h = Fraction(env.get({"s": "svh", "d": "dvh"}.get(form, "vh"), env["vh"]))
        per = {"w": w, "i": w, "h": h, "b": h, "min": min(w, h), "max": max(w, h)}[unit] / 100  # horizontal-tb: the inline axis is the width
        d = self.double(-3, 4, positive)
        return Node("%s%sv%s" % (rep(d), form, unit), Fraction(d) * per, abs(Fraction(d) * per))

    def container_leaf(self, env, positive=False):
        unit = self.rng.choice(["cqw", "cqh", "cqi", "cqb", "cqmin", "cqmax"])
        w, h = Fraction(env["cqw"]), Fraction(env["cqh"])
        per = {"cqw": w, "cqi": w, "cqh": h, "cqb": h, "cqmin": min(w, h), "cqmax": max(w, h)}[unit] / 100
        d = self.double(-3, 4, positive)
        return Node("%s%s" % (rep(d), unit), Fraction(d) * per, abs(Fraction(d) * per))

    def percent_leaf(self, basis, positive=False):
        d = self.double(-3, 3, positive)
        v = Fraction(d) / 100 * Fraction(basis)
        return Node("%s%%" % rep(d), v, abs(v))

    def font_leaf(self, efont, rfont, positive=False):
        d = self.double(-3, 3, positive)
        if self.rng.random() < 0.7:
            return Node("%sem" % rep(d), Fraction(d) * efont, abs(Fraction(d) * efont))
        return Node("%srem" % rep(d), Fraction(d) * rfont, abs(Fraction(d) * rfont))

    # ---- expressions -----------------------------------------------------------------------------------------------------
    def num_expr(self):
        """A number as CSS and exactly: one number, or a product or quotient of two or three."""
        r = self.rng
        k = r.choice([1, 1, 2, 3])
        d = self.double(-2, 3)
        css, val = rep(d), Fraction(d)
        for _ in range(k - 1):
            e = self.double(-2, 3)
            if r.random() < 0.5:
                css, val = "%s / %s" % (css, rep(e)), val / Fraction(e)
            else:
                css, val = "%s * %s" % (css, rep(e)), val * Fraction(e)
        return ("(%s)" % css if k > 1 else css), val

    def total(self, leaf, n, signs=True):
        css, val, scale = "", Fraction(0), Fraction(0)
        for i in range(n):
            t = leaf()
            if i == 0:
                css, val = t.css, t.val
            elif signs and self.rng.random() < 0.4:
                css, val = css + " - " + t.css, val - t.val
            else:
                css, val = css + " + " + t.css, val + t.val
            scale += t.scale
        return Node("(%s)" % css if n > 1 else css, val, scale)

    def product(self, inner):
        r = self.rng
        ncss, nval = self.num_expr()
        form = r.randrange(4)
        if form == 0:
            return Node("(%s * %s)" % (inner.css, ncss), inner.val * nval, inner.scale * abs(nval))
        if form == 1:
            return Node("(%s * %s)" % (ncss, inner.css), nval * inner.val, abs(nval) * inner.scale)
        if form == 2:
            return Node("(%s / %s)" % (inner.css, ncss), inner.val / nval, inner.scale / abs(nval))
        d = self.double(-1, 2)
        return Node("(%s / %s * %s)" % (inner.css, rep(d), ncss), inner.val / Fraction(d) * nval, inner.scale / abs(Fraction(d)) * abs(nval))

    def fn(self, args):
        which = self.rng.choice(["min", "max", "clamp"] if len(args) == 3 else ["min", "max"])
        if which == "clamp":
            lo, v, hi = args
            val = max(lo.val, min(v.val, hi.val))
            css = "clamp(%s, %s, %s)" % (lo.css, v.css, hi.css)
        else:
            vals = [a.val for a in args]
            val = min(vals) if which == "min" else max(vals)
            css = "%s(%s)" % (which, ", ".join(a.css for a in args))
        return Node(css, val, max(a.scale for a in args))


def font_size_spec(g, parent, default):
    """A font-size value and the exact size it gives where the parent's is `parent` (a Fraction)."""
    r = g.rng
    k = r.randrange(9)
    if k == 0:
        d = round(r.uniform(4, 60), r.randint(0, 3))
        return "%spx" % rep(d), Fraction(d)
    if k == 1:
        d = g.double(-1, 1, True)
        return "%sem" % rep(d), Fraction(d) * parent
    if k == 2:
        d = g.double(0, 3, True)
        return "%s%%" % rep(d), Fraction(d) / 100 * parent
    if k == 3:
        return "larger", parent * Fraction(6, 5)
    if k == 4:
        return "smaller", parent * Fraction(5, 6)
    if k == 5:
        word, num, den = r.choice(KEYWORDS)
        row = KEYWORD_PX.get(default)  # a Fraction that is a whole number finds its int key
        if row:
            return word, Fraction(row[[w for w, _, _ in KEYWORDS].index(word)])
        return word, default * Fraction(num, den)
    if k == 6:
        a, b, c = g.double(0, 2, True), g.double(-1, 1, True), g.double(0, 2, True)
        return "calc(%s%% + %sem + %spx)" % (rep(a), rep(b), rep(c)), Fraction(a) / 100 * parent + Fraction(b) * parent + Fraction(c)
    if k == 7:
        a, b = g.double(-1, 1, True), g.double(0, 2, True)
        return "calc(%sem + %spx)" % (rep(a), rep(b)), Fraction(a) * parent + Fraction(b)
    d = g.double(0, 2, True)
    return "calc(%s%% * 2)" % rep(d), Fraction(d) / 100 * parent * 2


def snap(x):
    """Layout's snap of an exact value `x` (a Fraction): n on the 2^-20 grid (half away from zero), then n truncated to a multiple of 2^14."""
    t = x * (1 << 20)
    n = math.floor(abs(t) + Fraction(1, 2))
    n = -n if t < 0 else n
    return n, (abs(n) >> 14) * (1 if n >= 0 else -1)


def ulp_of(f):
    return math.ulp(f) if f != 0.0 else 0.0


class Case:
    __slots__ = ("id", "klass", "env", "chain", "decl", "prop", "basis", "exact", "scale", "css", "steps", "tag")

    def __init__(self, **kw):
        for k in self.__slots__:
            setattr(self, k, kw.get(k))

    def line(self):
        return "\t".join([self.id, Gen.env_text(self.env), self.chain, self.decl, self.prop, self.basis if self.basis == "-" else rep(self.basis)])


def env_text(e):
    return " ".join("%s=%s" % (k, rep(v)) for k, v in sorted(e.items()))


Gen.env_text = staticmethod(env_text)


def sink_declaration(prop, node):
    css = node.css
    if not (css.startswith(("calc(", "min(", "max(", "clamp(")) or " " not in css):
        css = "calc(%s)" % css
    return "%s: %s" % (prop, css)


TIE_FORMS = 9
EDGE_RESIDUES = (0, (1 << 14) - 1)


def tie_case(g, env, edge=None):
    """An expression whose exact value is a tie of the 2^-20 snap, written so that the order of operations matters; (node, basis, tag).

    The tie is halfway between the points m and m+1 of the 2^-20 grid and rounds (half away from zero) to m+1. Layout then truncates to a multiple of
    2^14 (1/64 px). A one-step miss of the tie changes the 1/64 result only beside a boundary: where m mod 2^14 is 2^14-1 the exact value rounds up
    to k/64 and a miss low truncates to (k-1)/64; where it is 0 a miss high does not cross, but is pinned. `edge` is None for an m drawn over the grid
    (what a population of ties meets about twice in 16384 draws), or (form, residue) for an m whose residue is forced and a form that is chosen, so
    that every form meets both residues in a known share. The tag is "edge:<form>:<residue>" or "grid:<form>"."""
    r = g.rng
    m = r.randint(0, (1 << 20) - 1)
    if edge is not None:
        m = (m & ~((1 << 14) - 1)) | edge[1]
    m += r.choice([0, 0, 1 << 20, 3 << 20, 100 << 20])
    t = Fraction(2 * m + 1, 1 << 21)  # a dyadic: a double
    T = float(t)
    if r.random() < 0.5:
        T = -T
        t = -t
    # Divisors: the small ones an author writes, and primes and odd numbers for which the double nearest 100 / D is *below* 100 / D (71, 97, 161, 167, 193, 199, 273, 289):
    # a percentage leaf folded to that double, applied to the basis, lands on the low side of the tie and a one-step miss there changes the layout's result (the other
    # divisors round their quotient up, where a miss is invisible to round-half-away).
    D = r.choice([3, 5, 7, 9, 10, 11, 12, 13, 100, 1000, 71, 97, 161, 167, 193, 199, 273, 289])
    form = r.randrange(TIE_FORMS) if edge is None else edge[0]
    tag = ("grid:%d" % form) if edge is None else ("edge:%d:%d" % (form, edge[1]))
    basis = "-"
    if form == 0:
        return Node("(%spx / %d * %d)" % (rep(T), D, D), t, abs(t)), basis, tag
    if form == 1:
        return Node("(%spx * %d / %d)" % (rep(T), D, D), t, abs(t)), basis, tag
    if form == 2:
        return Node("(%s * %dpx / %d)" % (rep(T), D, D), t, abs(t)), basis, tag
    if form == 3:
        basis = float(abs(t) * D)
        sign = "-" if t < 0 else ""
        return Node("(%s100%% / %d)" % (sign, D), t, abs(t)), basis, tag
    basis = float(abs(t) * D)
    sign = "-" if t < 0 else ""
    if form == 4:
        return Node("(%s%d%% / %d * 100 / %d)" % (sign, D, D, D), t, abs(t)), basis, tag
    # The forms that fold a percentage leaf again, or keep it in a tree: its remainder must survive a sum of leaves, a product of folded numbers, a min()/max() that
    # keeps the leaf, and a sum with a length that does not merge with it.
    if form == 5:
        return Node("(%s50%% / %d + %s50%% / %d)" % (sign, D, sign, D), t, abs(t)), basis, tag
    if form == 6:
        return Node("(%s100%% / %d * 3 / 3)" % (sign, D), t, abs(t)), basis, tag
    if form == 7:
        fn = "max" if t < 0 else "min"
        return Node("%s(%s100%% / %d, %s1000000000px)" % (fn, sign, D, sign), t, abs(t)), basis, tag
    return Node("(%s100%% / %d + 0px)" % (sign, D), t, abs(t)), basis, tag


def make_cases(klass, n, seed):
    rng = random.Random("%s/%s" % (seed, klass))
    g = Gen(rng)
    cases = []
    for i in range(n):
        env = g.env()
        efont = Fraction(env["font"])
        prop = rng.choice(SINKS)
        chain, basis, decl, steps, tag = "-", "-", "", 0, ""
        if klass == "abs":
            node = g.abs_leaf()
        elif klass == "abs-calc":
            node = g.total(lambda: g.abs_leaf(True), rng.randint(2, 6), signs=False)
            if rng.random() < 0.5:
                node = g.product(node)
        elif klass == "font":
            fs, fv = font_size_spec(g, efont, efont)
            decl = "font-size: %s" % fs
            d = g.double(-3, 3)
            if rng.random() < 0.6:
                node = Node("%sem" % rep(d), Fraction(d) * fv, abs(Fraction(d) * fv))
            else:
                rs, rv = font_size_spec(g, efont, efont)
                chain = "font-size: %s" % rs
                node = Node("%srem" % rep(d), Fraction(d) * rv, abs(Fraction(d) * rv))
        elif klass == "chain":
            k = rng.randint(2, 24)
            specs, cur = [], efont
            for _ in range(k):
                s, cur = font_size_spec(g, cur, efont)
                specs.append(s)
            chain = " @@ ".join("font-size: %s" % s for s in specs[:-1])
            decl = "font-size: %s" % specs[-1]
            steps = k
            if rng.random() < 0.5:
                prop = "font-size"
                node = Node(specs[-1], cur, cur)
            else:
                d = g.double(-2, 2)
                node = Node("%sem" % rep(d), Fraction(d) * cur, abs(Fraction(d) * cur))
        elif klass == "viewport":
            node = g.viewport_leaf(env)
        elif klass == "container":
            node = g.container_leaf(env)
        elif klass == "tie":
            # Every fourth case sits beside a 1/64 boundary: the forms in turn, the two residues alternating.
            edge = ((i // 8) % TIE_FORMS, EDGE_RESIDUES[(i // 4) % 2]) if i % 4 == 0 else None
            node, basis, tag = tie_case(g, env, edge)
        else:
            rs, rv = font_size_spec(g, efont, efont) if rng.random() < 0.5 else ("%spx" % rep(env["font"]), efont)
            fs, fv = font_size_spec(g, rv, efont) if rng.random() < 0.7 else ("%spx" % rep(env["font"]), efont)
            chain = "font-size: %s" % rs
            decl = "font-size: %s" % fs
            use_pct = klass == "percent" or (klass == "minmax" and rng.random() < 0.6)
            if use_pct:
                basis = g.double(0, 4, True)

            def leaf(positive=False):
                k = rng.randrange(6 if use_pct else 5)
                if k in (0, 4):
                    return g.abs_leaf(positive)
                if k == 1:
                    return g.font_leaf(fv, rv, positive)
                if k == 2:
                    return g.viewport_leaf(env, positive)
                if k == 3:
                    return g.container_leaf(env, positive)
                return g.percent_leaf(basis, positive)

            if klass == "calc-sum":
                node = g.total(lambda: leaf(True), rng.randint(2, 6), signs=False)
            elif klass == "cancel":
                node = cancel_case(g, env, fv, small=lambda: leaf(True))
            elif klass == "calc-prod":
                form = rng.randrange(3)
                if form == 0:
                    node = g.product(leaf())
                elif form == 1:
                    node = g.product(g.total(lambda: leaf(True), rng.randint(2, 4), signs=False))
                else:
                    node = g.product(g.product(leaf()))
            elif klass == "percent":
                form = rng.randrange(4)
                p = g.percent_leaf(basis, form == 2)
                if form == 0:
                    t = g.total(leaf, rng.randint(1, 4))
                    node = Node("(%s + %s)" % (t.css, p.css), t.val + p.val, t.scale + p.scale)
                elif form == 1:
                    q = leaf()
                    pp = g.product(p)
                    node = Node("(%s + %s)" % (pp.css, q.css), pp.val + q.val, pp.scale + q.scale)
                elif form == 2:
                    q = leaf(True)
                    node = g.product(Node("(%s + %s)" % (p.css, q.css), p.val + q.val, p.scale + q.scale))
                else:
                    q = g.abs_leaf(False)
                    node = Node("(%s + %s)" % (p.css, q.css), p.val + q.val, p.scale + q.scale)
            else:
                def arg(depth=0):
                    k = rng.randrange(4 if depth < 2 else 3)
                    if k == 0:
                        return leaf()
                    if k == 1:
                        return g.total(leaf, rng.randint(2, 3))
                    if k == 2:
                        return g.product(leaf())
                    return g.fn([arg(depth + 1) for _ in range(rng.choice([2, 3, 3]))])
                node = g.fn([arg() for _ in range(rng.choice([2, 3, 3]))])
        if klass == "chain" and prop == "font-size":
            declaration = decl
            css = specs[-1]
        else:
            declaration = (decl + "; " if decl else "") + sink_declaration(prop, node)
            css = node.css
        cases.append(Case(id="%s:%d" % (klass, i), klass=klass, env=env, chain=chain, decl=declaration, prop=prop, basis=basis, exact=node.val, scale=node.scale, css=css, steps=steps, tag=tag))
    return cases


def cancel_case(g, env, fv, small):
    """A quantity written two ways, subtracted from itself, and a remainder: the two ways round differently."""
    r = g.rng
    form = r.randrange(3)
    big = g.double(2, 10, True)
    if form == 0:
        u1, u2 = r.sample(sorted(ABS), 2)
        a = Fraction(big) * ABS[u1]
        y = float(a / ABS[u2])  # the same quantity in the other unit, as the double it can be written as
        t1 = Node("%s%s" % (rep(big), u1), a, a)
        t2 = Node("%s%s" % (rep(y), u2), Fraction(y) * ABS[u2], Fraction(y) * ABS[u2])
    elif form == 1:
        a = Fraction(big) * fv
        y = float(a)
        t1 = Node("%sem" % rep(big), a, a)
        t2 = Node("%spx" % rep(y), Fraction(y), Fraction(y))
    else:
        w = Fraction(env["vw"]) / 100
        a = Fraction(big) * w
        y = float(a)
        t1 = Node("%svw" % rep(big), a, a)
        t2 = Node("%spx" % rep(y), Fraction(y), Fraction(y))
    s = small()
    order = r.randrange(3)
    if order == 0:
        css, val = "(%s - %s + %s)" % (t1.css, t2.css, s.css), t1.val - t2.val + s.val
    elif order == 1:
        css, val = "(%s + %s - %s)" % (s.css, t1.css, t2.css), s.val + t1.val - t2.val
    else:
        css, val = "(%s - %s - %s)" % (t1.css, s.css, t2.css), t1.val - s.val - t2.val
    return Node(css, val, abs(t1.val) + abs(t2.val) + s.scale)


# ---- running the library and judging ----------------------------------------------------------------------------------


def run_driver(exe, cases):
    text = "\n".join(c.line() for c in cases) + "\n"
    done = subprocess.run([exe, "audit"], input=text, capture_output=True, text=True)
    if done.returncode != 0:
        sys.stderr.write("the driver failed (%d): %s\n" % (done.returncode, done.stderr[-2000:]))
        raise SystemExit(2)
    out = {}
    for line in done.stdout.splitlines():
        f = line.split("\t")
        out[f[0]] = f[1:]
    return out


def judge(case, answer):
    """(error in ulps of the result, error in ulps of the scale, snap20 differs, snap64 differs, error text or None).

    A calculation that simplified to one percentage is answered in percent (`pct`): the error is measured there, in units of the percentage, of the number
    and the remainder a fold left together, and the snap is of the length gmark_css_percentage_resolve() makes of it against the basis (`p / 100 * basis`, rounded once)."""
    if answer is None:
        return None, None, False, False, "no answer"
    if answer[0] == "err":
        return None, None, False, False, "err " + " ".join(answer[1:])
    if answer[0] not in ("px", "pct"):
        return None, None, False, False, "unexpected answer " + " ".join(answer)
    lib = float.fromhex(answer[1])
    if lib != lib or lib in (math.inf, -math.inf):
        return None, None, False, False, "not finite: %s" % answer[1]
    exact, scale = case.exact, case.scale
    lib_exact = Fraction(lib)
    if answer[0] == "pct":
        if case.basis == "-" or len(answer) != 4 or answer[3] == "-":
            return None, None, False, False, "a percentage with no basis"
        # The percentage is the unevaluated sum of two doubles (the number and the remainder a fold left); the length is the one layout makes of it, which the
        # library resolves (gmark_css_percentage_resolve(), `p / 100 * basis` rounded once) and the driver prints.
        lib_exact += Fraction(float.fromhex(answer[2]))
        k = Fraction(100) / Fraction(case.basis)
        length = Fraction(float.fromhex(answer[3]))
        exact_p, scale_p = exact * k, scale * k
    else:
        length = Fraction(lib)
        exact_p, scale_p = exact, scale
    err = abs(lib_exact - exact_p)
    res_ulp = ulp_of(float(exact_p))
    scale_ulp = ulp_of(float(scale_p))
    if err == 0:
        ur = us = 0.0
    else:
        ur = float(err / Fraction(res_ulp)) if res_ulp else math.inf
        us = float(err / Fraction(scale_ulp)) if scale_ulp else math.inf
    if abs(exact) > SNAP_RANGE or abs(scale) > SNAP_RANGE:
        # Past what layout can hold a double has fewer bits than the grid, and the snap of a double is its own business: not counted.
        return ur, us, False, False, None
    ln, l64 = snap(length)
    en, e64 = snap(exact)
    return ur, us, ln != en, l64 != e64, None


TIE_FORM_NAMES = ["x/D*D (px)", "x*D/D (px)", "x*Dpx/D", "100%/D (percentage leaf)", "D%/D*100/D (percentage, constant quotient)",
                  "50%/D + 50%/D (sum of leaves)", "100%/D*3/3 (folded numbers)", "min/max(100%/D, 1e9px) (kept in a tree)", "100%/D + 0px (a sum that does not merge)"]


def report_edge(edge, edge_fail, fmt):
    """The boundary ties, form by form: the cases whose m mod 2^14 is forced to 0 or 2^14-1, and how many snap to another point / another 1/64 px."""
    print("    boundary ties (m mod 2^14 forced to 0 or 2^14-1): cases / snap20 / snap64, by form and residue")
    for form in range(TIE_FORMS):
        parts = []
        tot = [0, 0, 0]
        for res in EDGE_RESIDUES:
            v = edge.get("edge:%d:%d" % (form, res), [0, 0, 0])
            tot = [a + b for a, b in zip(tot, v)]
            parts.append("m%%2^14=%-5d %4d / %3d / %3d" % (res, v[0], v[1], v[2]))
        print("      form %d %-42s %s   total %4d / %3d / %3d" % (form, TIE_FORM_NAMES[form], "   ".join(parts), tot[0], tot[1], tot[2]))
    print("      all forms: %d / %d / %d" % tuple(sum(v[i] for v in edge.values()) for i in range(3)))
    for c in edge_fail[:3]:
        print("    BOUNDARY SNAP64 %s: %s  [env %s]" % (c.tag, fmt(c), env_text(c.env)))


def load_bounds(path):
    rows = {}
    with open(path, encoding="utf-8") as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            c = line.rstrip("\n").split("\t")
            rows[c[0]] = {"measure": c[1], "bound": float(c[2]), "snap20": int(c[3]), "snap64": int(c[4]), "min_cases": int(c[5]), "reason": c[6]}
    return rows


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", required=True)
    ap.add_argument("--seed", default="length-audit-1")
    ap.add_argument("--per-class", type=int, default=2000)
    ap.add_argument("--bounds", default=os.path.join(HERE, "length_audit_bounds.tsv"))
    ap.add_argument("--classes", default=",".join(CLASSES))
    ap.add_argument("--report", action="store_true", help="print the worst case of every class and exit 0")
    ap.add_argument("--cases", help="write the cases to this file (the driver's input)")
    args = ap.parse_args(argv)
    classes = args.classes.split(",")
    bounds = None if args.report and not os.path.exists(args.bounds) else load_bounds(args.bounds)
    failures = []
    print("%-10s %6s %9s %-28s %9s %-28s %7s %7s" % ("class", "cases", "ulp_res", "(worst input)", "ulp_scale", "(worst input)", "snap20", "snap64"))
    for klass in classes:
        cases = make_cases(klass, args.per_class, args.seed)
        if args.cases:
            with open(args.cases, "a", encoding="utf-8") as f:
                f.write("\n".join(c.line() for c in cases) + "\n")
        answers = run_driver(args.exe, cases)
        worst_r = worst_s = (-1.0, None)
        worst_k = (-1.0, None)
        s20 = s64 = 0
        errors = []
        snap_cases = []
        edge = {}  # tag -> [cases, snap20, snap64] of the boundary ties
        edge_fail = []
        for c in cases:
            ur, us, d20, d64, why = judge(c, answers.get(c.id))
            if why:
                errors.append((c, why))
                continue
            s20 += d20
            s64 += d64
            if c.tag.startswith("edge:"):
                row = edge.setdefault(c.tag, [0, 0, 0])
                row[0] += 1
                row[1] += d20
                row[2] += d64
                if d64:
                    edge_fail.append(c)
            if d64 or d20:
                snap_cases.append(c)
            if ur > worst_r[0]:
                worst_r = (ur, c)
            if us > worst_s[0]:
                worst_s = (us, c)
            if c.steps:
                per_step = ur / c.steps
                if per_step > worst_k[0]:
                    worst_k = (per_step, c)
        n_ok = len(cases) - len(errors)
        fmt = lambda c: ("%s | %s" % (c.decl, ("basis " + rep(c.basis)) if c.basis != "-" else "")).strip(" |") if c else "-"
        print("%-10s %6d %9.4f %-28s %9.4f %-28s %7d %7d" % (klass, n_ok, worst_r[0], "", worst_s[0], "", s20, s64))
        print("    worst by result: %s  [env %s] [chain %s]" % (fmt(worst_r[1]), env_text(worst_r[1].env), worst_r[1].chain))
        if worst_s[1] is not worst_r[1]:
            print("    worst by scale:  %s  [env %s] [chain %s]" % (fmt(worst_s[1]), env_text(worst_s[1].env), worst_s[1].chain))
        if klass == "chain":
            print("    worst per step:  %.4f ulp/element  %s  [chain %s]" % (worst_k[0], fmt(worst_k[1]), worst_k[1].chain))
        if snap_cases:
            c = snap_cases[0]
            print("    first snap difference: %s  [env %s] [chain %s]" % (fmt(c), env_text(c.env), c.chain))
        for c, why in errors[:5]:
            print("    ERROR %s: %s  (%s)" % (c.id, why, c.decl))
        if edge:
            report_edge(edge, edge_fail, fmt)
        if bounds is None:
            continue
        if edge:
            e = bounds.get("tie-edge")
            ne, e20, e64 = (sum(v[i] for v in edge.values()) for i in range(3))
            if e is None:
                failures.append("tie-edge: no row in %s" % args.bounds)
            else:
                if ne < e["min_cases"]:
                    failures.append("tie-edge: %d boundary cases answered, the row asks for %d" % (ne, e["min_cases"]))
                if e20 > e["snap20"]:
                    failures.append("tie-edge: %d boundary cases snap to another point of the 2^-20 grid, the row allows %d" % (e20, e["snap20"]))
                if e64 > e["snap64"]:
                    failures.append("tie-edge: %d boundary cases snap to another 1/64 px, the row allows %d (forms: %s)" % (
                        e64, e["snap64"], ", ".join(sorted({"form %s" % t.split(":")[1] for t in edge if edge[t][2]}))))
        row = bounds.get(klass)
        if row is None:
            failures.append("%s: no row in %s" % (klass, args.bounds))
            continue
        measured = {"result": worst_r[0], "scale": worst_s[0], "step": worst_k[0]}[row["measure"]]
        if errors:
            failures.append("%s: %d cases the library answered with an error (%s)" % (klass, len(errors), errors[0][1]))
        if n_ok < row["min_cases"]:
            failures.append("%s: %d cases answered, the row asks for %d" % (klass, n_ok, row["min_cases"]))
        if measured > row["bound"] + 1e-9:
            failures.append("%s: worst error %.6f ulp (%s) is over its bound %.6f" % (klass, measured, row["measure"], row["bound"]))
        if s20 > row["snap20"]:
            failures.append("%s: %d cases snap to another point of the 2^-20 grid, the row allows %d" % (klass, s20, row["snap20"]))
        if s64 > row["snap64"]:
            failures.append("%s: %d cases snap to another 1/64 px, the row allows %d" % (klass, s64, row["snap64"]))
    if args.report or bounds is None:
        return 0
    if failures:
        sys.stderr.write("\nlength audit FAILED:\n  " + "\n  ".join(failures) + "\n")
        return 1
    print("length audit: every class is inside its bound")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
