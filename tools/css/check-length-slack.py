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
"""Hold the bounds of length_audit_bounds.tsv to what the audit measures: none too low, none too loose.

    check-length-slack.py --exe PATH [--seeds FILE] [--bounds FILE] [--margin 0.10] [--tolerance 0.25] [--measured FILE]

The gate (length-audit.py, `make check-css-length-audit`) runs one seed and fails a class over its bound. A bound far above what the class can reach hides a regression: a class that
lost a whole rounding (0.5 ulp) still passes. The bounds are therefore set by a rule, and this checks it:

    bound = the worst of the class over every seed of length_audit_seeds.txt, times (1 + margin), rounded up to 0.05   (a class measured at 0 has bound 0; the exact classes keep 0.5001)

and fails when a bound is below the worst measured (the gate would fail on some seed), or above `rule bound + tolerance` (slack: the bound is not tied to the measure any more). The
worst of one seed varies a lot (font: 1.19 to 1.53 over five), which is why the rule takes several; the default-seed gate cannot tell the two apart, and this one needs every seed
(minutes each), so it is a target of its own and not part of `make test`. `--measured FILE` reads the per-seed reports written by length-audit.py --report (one file per seed, named
audit-<seed>.txt in the directory the argument names) instead of running them.
"""
import argparse
import math
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROW = re.compile(r'^(\S+)\s+(\d+)\s+([0-9.]+)\s+([0-9.]+)\s')
STEP = re.compile(r'worst per step:\s+([0-9.]+)')


def parse(text):
    """class -> {'result': worst ulp_res, 'scale': worst ulp_scale, 'step': worst per step (chain)}"""
    out = {}
    last = None
    for line in text.splitlines():
        m = ROW.match(line)
        if m and m.group(1) != 'class':
            last = m.group(1)
            out[last] = {'result': float(m.group(3)), 'scale': float(m.group(4))}
            continue
        s = STEP.search(line)
        if s and last:
            out[last]['step'] = float(s.group(1))
    return out


def load_bounds(path):
    rows = {}
    for line in open(path, encoding='utf-8'):
        if line.startswith('#') or not line.strip():
            continue
        c = line.rstrip('\n').split('\t')
        rows[c[0]] = (c[1], float(c[2]))
    return rows


def rule_bound(worst, margin):
    if worst == 0:
        return 0.0
    return math.ceil(worst * (1 + margin) / 0.05 - 1e-9) * 0.05


def check(per_seed, bounds, margin, tolerance):
    faults = []
    for klass, (measure, bound) in sorted(bounds.items()):
        if klass == 'tie-edge':
            continue
        worst = max((s[klass][measure] for s in per_seed.values() if klass in s and measure in s[klass]), default=None)
        if worst is None:
            faults.append('%s: no seed measured it' % klass)
            continue
        if worst > bound:
            faults.append('LOW: %s measures %.4f (%s) and its bound is %.4f' % (klass, worst, measure, bound))
        want = max(rule_bound(worst, margin), 0.5001 if worst and worst <= 0.5001 else 0.0)
        if bound > want + tolerance:
            faults.append('SLACK: %s measures %.4f (%s), the rule gives %.2f and the bound is %.4f' % (klass, worst, measure, want, bound))
    return faults


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--exe')
    ap.add_argument('--seeds', default=os.path.join(HERE, 'length_audit_seeds.txt'))
    ap.add_argument('--bounds', default=os.path.join(HERE, 'length_audit_bounds.tsv'))
    ap.add_argument('--margin', type=float, default=0.10)
    ap.add_argument('--tolerance', type=float, default=0.25)
    ap.add_argument('--measured')
    ap.add_argument('--controls', action='store_true', help='show the check fail on a bound that is too low and on one that is too loose, and pass on the rule\'s own')
    ap.add_argument('--print-rule', action='store_true', help='print the bound the rule gives for every class and exit')
    a = ap.parse_args()
    if a.controls:
        data = {'a': {'font': {'result': 1.50}}, 'b': {'font': {'result': 1.20}}}
        bad = 0
        for name, bound, want in (('low', 1.40, 'LOW'), ('loose', 2.50, 'SLACK'), ('rule', rule_bound(1.50, a.margin), None)):
            got = check(data, {'font': ('result', bound)}, a.margin, a.tolerance)
            ok = (not got) if want is None else any(want in g for g in got)
            print('control %s: %s' % (name, 'caught' if ok else 'NOT as expected (%r)' % got))
            bad |= not ok
        return bad
    seeds = [l.strip() for l in open(a.seeds, encoding='utf-8') if l.strip() and not l.startswith('#')]
    per_seed = {}
    for s in seeds:
        if a.measured:
            text = open(os.path.join(a.measured, 'audit-%s.txt' % s), encoding='utf-8').read()
        else:
            if not a.exe:
                raise SystemExit('--exe or --measured is needed')
            text = subprocess.run([sys.executable, '-I', os.path.join(HERE, 'length-audit.py'), '--exe', a.exe, '--seed', s, '--report'], capture_output=True, text=True, check=True).stdout
        per_seed[s] = parse(text)
    bounds = load_bounds(a.bounds)
    if a.print_rule:
        for klass, (measure, bound) in sorted(bounds.items()):
            worst = max((p[klass][measure] for p in per_seed.values() if klass in p and measure in p[klass]), default=0.0)
            print('%-10s %-7s worst %.4f  rule %.2f  now %.4f' % (klass, measure, worst, rule_bound(worst, a.margin), bound))
        return 0
    faults = check(per_seed, bounds, a.margin, a.tolerance)
    if faults:
        print('check-length-slack: %d faults' % len(faults))
        for f in faults:
            print('  ' + f)
        return 1
    print('check-length-slack: every bound of %s is at or above the worst of %d seeds and within %.2f of the rule' % (os.path.basename(a.bounds), len(seeds), a.tolerance))
    return 0


if __name__ == '__main__':
    sys.exit(main())
