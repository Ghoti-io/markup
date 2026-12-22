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
"""The calculation tree stays in a computed length that cannot be one number yet.

    check-length-tree.py --exe PROBE_DRIVER [--list FILE] [--report]

A calculation that holds a percentage of a layout-time size (a containing block's width, a reference box), or a size only layout knows (`anchor-size()`,
`calc-size()`), has no single number at computed-value time, so the computed value must keep the calculation tree (GMARK_CSS_Value.math), and layout
resolves it with gmark_css_math_resolve() once it has the size. A property that turns such a calculation into a number, a keyword or nothing, or into a
tree that resolves to another number, gives layout a wrong length without an error.

The driver (tools/css/length_audit.cpp, `tree`) computes, for every property of the registry that has a grammar, a set of probes: `calc()` sums of
px, em and rem, `min()`, `max()`, `clamp()`, a product, a nested calculation, `anchor-size()` and `calc-size()`, and a length mixed with em; each as
written, through `var()`, and (for an inherited property) through `inherit`; and for properties whose grammar takes a function, the same inside that
function (`translate(@, @)`, `inset(@)`, `repeat(2, @)` ...). The probes that carry a percentage are asked to resolve, against a basis, to the number the
declaration means; the others to the number of px they are. The verdict of each property and probe is `ok`, `rejected` (the property does not take that
probe: it is outside its population), `collapsed`, `wrong` or `err`; the gate fails on the last three.

**Registered custom properties.** A custom property registered with the syntax `<length>` or `<length-percentage>`, by the caller (`CSS.registerProperty()`) or by an
`@property` rule, directly and inherited, is given each probe as `--x: <probe>`; the computed value of `--x` is read as text and declared as `margin-left` where the probe is
judged as for a property of the registry (the rows named `--x(<syntax>, registered|@property[, inherited])`). A computed value that has lost the percentage or the size of the
declaration is `collapsed`. Three kinds of row are not `ok`, each named below with its reason, and each fails the gate when it stops being what it is named (a stale entry):
`<length>` does not take a percentage, and no registered syntax takes `anchor-size()` or `calc-size()` (REGISTERED_REJECTED); and a number of more than six digits is
written with six, because "registered custom properties substitute as their computed value" and the computed value is serialized as CSSOM writes a number (REGISTERED_ROUNDED:
the probes `fold-percent` and `fold-length`, whose control on `margin-left` itself is exact).

An exemption is a property whose computed value is not a calculation by its specification. It is made only where the registry's own prose says so: the
percentage of the property is resolved at computed-value time against the element's own font size (`percentages`), and the computed value is a length
(`computed_value`). The gate reads that prose from the registry (the driver's `info`) and fails an exemption the prose does not support, and one that
nothing collapses under (a stale entry).

A **narrowing** is a property of a `--list` that cannot hold a layout-time calculation by its own grammar and computed-value prose, and is left out of
the population with that prose as the reason (NARROW below). The gate reads the prose from the registry, fails a narrowing the prose does not support
and one that the probes show to be wrong (the property takes a length probe after all). Names that are aliases are probed as their targets.

`--list FILE` replaces the population with the properties of FILE (one name per line, `#` comments): for the generated list of the properties layout
reads. Every property of the list must take at least one probe, or it was not looked at, which fails the gate. Without a list the population is the
registry's, and the number of properties and of the properties taking each probe may not fall below the floors below (measured; raise them when the
registry or the probes grow, never lower them to pass).
"""
import argparse
import re
import subprocess
import sys

# property -> (a pattern the registry's `percentages` prose must match, a pattern its `computed_value` prose must match)
EXEMPT = {
    "font-size": (r"parent element.s font size", r"absolute length"),
    "line-height": (r"relative to 1em", r"computed <length>"),
}

# property -> (a pattern that the registry's percentages, computed-value and grammar prose must match, the reason). A percentage or length that the property's
# grammar reaches is not a size layout resolves, so no calculation of one can wait for layout.
NARROW = {
    "opacity": (r"clamped to the range", "a <number> or a <percentage> that is a number (the percentage is not of a size); computed to a clamped number"),
    "scale": (r"list of 3 <number>s", "a percentage is the number it stands for; computed to a list of numbers"),
    "zoom": (r"percentage> converted to the equivalent <number>", "a percentage is converted to the equivalent number at computed-value time"),
    "font-width": (r"a percentage, see below", "the percentage is of the normal width of the face, a font property; no layout size"),
    "text-fit": (r"computed <percentage>", "a scale of the text, not a size layout resolves"),
    "font-palette": (r"palette", "palette names and palette-mix() percentages mix colors; no length"),
    "copy-into": (r"content-level", "custom identifiers and content levels; no length or percentage"),
    "list-style-type": (r"counter-style", "a counter style name or a string; no length or percentage"),
    "float": (r"as specified", "the pin gives float's computed value as specified, so a <snap-block()> length is left as written (2em stays 2em) for layout to resolve with the font it has; there is no calculation to lose"),
}

# Registered custom properties (rows `--x(<syntax>, route)`), by probe: the verdict the specification gives.
PERCENT_PROBES = {"sum-px", "sum-em", "sum-rem", "min", "max", "clamp", "product", "nested", "fold-percent"}
SYMBOL_PROBES = {"anchor-size", "calc-size"}
# syntax -> the probes it rejects: `<length>` has no percentage; no registered syntax has a function that waits for a layout size (the box is not the custom property's)
REGISTERED_REJECTED = {"<length>": PERCENT_PROBES | SYMBOL_PROBES, "<length-percentage>": SYMBOL_PROBES}
# The probes whose answer is rounded by the specification: Properties and Values API 1 ("Substitution via var()"): registered custom properties substitute as their computed value,
# the tokens of its serialization, and a <number> is written with six significant digits; `fold-length` is a third of a px (0.333333px), `fold-percent` an eleventh of 100%.
REGISTERED_ROUNDED = {"fold-percent", "fold-length"}
# ok rows of the registered routes (4 routes: registered and @property, directly and inherited, a syntax each) and of the control: measured; raise, never lower
FLOOR_REGISTERED_OK = 30
FLOOR_CONTROL_OK = 2

# The properties that take at least one probe, and for each probe (as written, not through var() and inherit) how many properties take it. calc-size was 10 until column-width
# took Multicol 2's grammar (`auto | <length [0,inf]>`), which has none of Sizing 4's <box-size> and so no calc-size().
FLOOR_PROPERTIES = 288
FLOOR_PROBES = {
    "sum-px": 200, "sum-em": 200, "sum-rem": 200, "min": 200, "max": 200, "clamp": 200, "product": 200, "nested": 200,
    "anchor-size": 34, "calc-size": 9, "length": 74,
}
FLOOR_FORMS = 108  # (probe, function form) pairs taken by some property


def run(exe, *args):
    done = subprocess.run([exe] + list(args), capture_output=True, text=True, errors="replace")
    if done.returncode != 0:
        sys.stderr.write("%s %s failed:\n%s" % (exe, " ".join(args), done.stderr[-2000:]))
        raise SystemExit(2)
    return done.stdout


def check_registered(rows):
    """The failures of the rows of the registered custom properties (see the docstring), and nothing else."""
    failures = []
    ok = control_ok = 0
    for r in rows:
        prop, probe, verdict = r[0], r[1], r[2]
        detail = r[3] if len(r) > 3 else ""
        if prop.endswith("(control)"):
            if verdict == "ok":
                control_ok += 1
            else:
                failures.append("%s: %s %s %s" % (prop, probe, verdict, detail))
            continue
        syntax = prop[len("--x("):].split(",")[0]
        rejected = verdict == "rejected"
        if probe in REGISTERED_ROUNDED:
            if rejected and probe in REGISTERED_REJECTED.get(syntax, ()):
                continue
            if verdict != "wrong":
                failures.append("%s: %s is %s, the specification rounds it to the digits that are shown (REGISTERED_ROUNDED is stale?) %s" % (prop, probe, verdict, detail))
            continue
        if probe in REGISTERED_REJECTED.get(syntax, ()):
            if not rejected:
                failures.append("%s: %s is expected to be rejected by its syntax and is %s %s (REGISTERED_REJECTED is stale?)" % (prop, probe, verdict, detail))
            continue
        if verdict == "ok":
            ok += 1
        else:
            failures.append("%s: %s %s %s" % (prop, probe, verdict, detail))
    if ok < FLOOR_REGISTERED_OK:
        failures.append("registered custom properties: %d ok rows, the floor is %d" % (ok, FLOOR_REGISTERED_OK))
    if control_ok < FLOOR_CONTROL_OK:
        failures.append("registered custom properties: %d ok control rows, the floor is %d" % (control_ok, FLOOR_CONTROL_OK))
    return failures


def read_list(path):
    with open(path, encoding="utf-8") as f:
        return [l.strip() for l in f if l.strip() and not l.startswith("#")]


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", required=True)
    ap.add_argument("--list")
    ap.add_argument("--report", action="store_true", help="print the properties that collapse and exit 0")
    args = ap.parse_args(argv)
    listed = read_list(args.list) if args.list else []
    canon = {}  # a name of the list -> the property it is, and the registry's words for it
    prose = {}
    if listed:
        for line in run(args.exe, "info", *listed).splitlines():
            name, pct, comp, target, grammar = line.split("\t")
            canon[name] = target
            prose[name] = " | ".join((pct, comp, grammar))
    probe_args = ["tree"]
    tmp = None
    if args.list:
        failures_early = []
        for name, (pattern, _why) in NARROW.items():
            if name in listed and not re.search(pattern, prose.get(name, "")):
                failures_early.append("%s is narrowed out but the registry does not say why: %r" % (name, prose.get(name)))
        import tempfile
        tmp = tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False)
        tmp.write("\n".join(sorted({canon[n] for n in listed if n not in NARROW and canon.get(n) not in NARROW and canon.get(n, "-") != "-"})) + "\n")
        tmp.close()
        probe_args += ["--list", tmp.name]
    all_rows = [line.split("\t") for line in run(args.exe, *probe_args).splitlines() if line]
    rows = [r for r in all_rows if not (r[0].startswith("--x(") or r[0].endswith("(control)"))]
    custom_rows = [r for r in all_rows if r[0].startswith("--x(") or r[0].endswith("(control)")]
    failures = failures_early if args.list else []
    failures += check_registered(custom_rows)
    bad = {}  # property -> [(probe, verdict, detail)]
    taken = {}  # property -> probes it takes
    per_probe = {}
    forms = set()
    for r in rows:
        prop, probe, verdict = r[0], r[1], r[2]
        detail = r[3] if len(r) > 3 else ""
        if verdict == "rejected":
            continue
        taken.setdefault(prop, set()).add(probe)
        if "[" in probe:
            forms.add(probe)
        elif "+" not in probe:
            per_probe.setdefault(probe, set()).add(prop)
        if verdict != "ok":
            bad.setdefault(prop, []).append((probe, verdict, detail))
    info = {}
    for line in run(args.exe, "info", *sorted(EXEMPT)).splitlines():
        name, pct, comp = line.split("\t")[:3]
        info[name] = (pct, comp)
    for prop, (pct_re, comp_re) in EXEMPT.items():
        if prop not in taken and args.list:
            continue
        pct, comp = info.get(prop, ("-", "-"))
        if not re.search(pct_re, pct) or not re.search(comp_re, comp):
            failures.append("%s is exempt but the registry does not say why: percentages %r, computed value %r" % (prop, pct, comp))
        if prop in taken and prop not in bad:
            failures.append("%s is exempt but nothing collapses under it: remove the exemption" % prop)
    for prop, items in sorted(bad.items()):
        if prop in EXEMPT:
            kinds = {v for _, v, _ in items}
            if kinds != {"collapsed"}:
                failures.append("%s: an exempt property may collapse, not %s" % (prop, ", ".join(sorted(kinds - {"collapsed"}))))
            continue
        for probe, verdict, detail in items:
            failures.append("%s: %s %s %s" % (prop, probe, verdict, detail))
    if args.list:
        for prop in listed:
            if prop in NARROW or canon.get(prop) in NARROW:
                if canon.get(prop) in taken:
                    failures.append("%s is narrowed out but takes a probe: remove the narrowing" % prop)
            elif canon.get(prop) not in taken:
                failures.append("%s is in the list but takes no probe: it was not looked at" % prop)
    else:
        if len(taken) < FLOOR_PROPERTIES:
            failures.append("%d properties take a probe, the floor is %d" % (len(taken), FLOOR_PROPERTIES))
        for probe, floor in FLOOR_PROBES.items():
            n = len(per_probe.get(probe, ()))
            if n < floor:
                failures.append("probe %s is taken by %d properties, the floor is %d" % (probe, n, floor))
        if len(forms) < FLOOR_FORMS:
            failures.append("%d probe forms are taken by a property, the floor is %d" % (len(forms), FLOOR_FORMS))
    if tmp:
        import os
        os.unlink(tmp.name)
    collapsed = sorted(p for p in bad if p in EXEMPT)
    if args.list:
        for n, (_p, why) in sorted(NARROW.items()):
            if n in listed or any(canon.get(l) == n for l in listed):
                print("  narrowed out: %s (%s)" % (n, why))
    print("length tree: %d rows of registered custom properties checked" % len(custom_rows))
    print("length tree: %d properties probed, %d probes taken, exempt by the registry: %s" % (len(taken), sum(len(v) for v in taken.values()), ", ".join(collapsed) or "none"))
    if args.report:
        for prop, items in sorted(bad.items()):
            print("  %s: %s" % (prop, "; ".join("%s %s" % (p, v) for p, v, _ in items[:4])))
        return 0
    if failures:
        sys.stderr.write("\nlength tree FAILED:\n  " + "\n  ".join(failures) + "\n")
        return 1
    print("length tree: every length keeps its calculation")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
