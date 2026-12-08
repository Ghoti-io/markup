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
"""Record the text Chromium and Firefox generate for counter values.

    css_counter_record.py [--out FILE] [--list]

The cases are every predefined counter style over a set of values (small, around every power of ten the styles treat differently, negative, the ends of the browsers' 32-bit
counters), a set of `@counter-style` rules for each system and descriptor, `symbols()`, and the disclosure styles in each writing mode. The record is one JSON object a line in
`tools/oracle/css_counter_answers.jsonl`, the first line naming the engines; tools/css/check-counter-answers.py holds the library to it. The browsers run in the pinned image
(tools/oracle/oracle_env.py: `--network none`, the repository read-only).
"""

import argparse
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)

OUT = os.path.join(HERE, "css_counter_answers.jsonl")
DRIVER = os.path.join(HERE, "containers", "cssprop", "counter_driver.mjs")
PREDEFINED = os.path.join(ROOT, "tools", "css", "counter_style_names.tsv")
ENGINES = ("chromium", "firefox")
PER_DOCUMENT = 100

VALUES = [-2147483647, -100000000, -10000, -9999, -101, -11, -10, -2, -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 15, 16, 19, 20, 21, 26, 27, 50, 52, 53, 99, 100, 101, 110, 111, 120, 200,
          676, 702, 703, 999, 1000, 1001, 1010, 1100, 1111, 1999, 2000, 3999, 4000, 4999, 5000, 6001, 7000, 9999, 10000, 10001, 10010, 10100, 11000, 12345, 19999, 20000, 49999, 50000,
          99999, 100000, 100001, 100010, 100100, 101000, 110000, 1000000, 10000000, 100000000, 100000001, 100010000, 100100000, 101000000, 110000000, 1000000000, 2147483647]

RULES = {
    "cy": "system: cyclic; symbols: a b c",
    "fx": "system: fixed 5; symbols: a b c",
    "fxn": "system: fixed -2; symbols: a b c; negative: '(' ')'",
    "sy": "system: symbolic; symbols: '*' '+'",
    "al": "system: alphabetic; symbols: a b c",
    "nu": "system: numeric; symbols: o i t",
    "ad": "system: additive; additive-symbols: 10 X, 9 IX, 5 V, 4 IV, 1 I",
    "az": "system: additive; additive-symbols: 2 b, 0 z",
    "r": "system: cyclic; symbols: x; range: 2 4, 8 infinite; fallback: upper-roman",
    "wide": "system: alphabetic; symbols: a b c; range: infinite infinite",
    "neg": "system: extends decimal; negative: '(' ')'; pad: 5 '*'",
    "cyp": "system: cyclic; symbols: a b c; negative: '(' ')'; pad: 3 '*'",
    "cl": "system: numeric; symbols: 'e\\301' 'o'; pad: 3 'u\\308'",
    "rom": "system: extends lower-roman; range: auto",
    "eth": "system: extends ethiopic-numeric; range: infinite infinite",
    "jp": "system: extends japanese-informal",
    "zh": "system: extends simp-chinese-informal",
    "un": "system: extends nothing-of-this-name",
    "own": "system: extends upper-roman; symbols: a b",
    "self": "system: fixed; symbols: a; fallback: self",
    "p": "system: fixed 1; symbols: p; fallback: q",
    "q": "system: fixed 2; symbols: q; fallback: p",
    "empty": "system: symbolic; symbols: ''",
    "long": "system: symbolic; symbols: x",
    "pd": "system: extends decimal; pad: 100 '0'",
    "cz": "system: extends cjk-decimal; pad: 3 '*'",
    "hb": "system: extends hebrew; range: infinite infinite",
}
RULE_VALUES = [-12345, -11, -3, -2, -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 12, 13, 39, 60, 100, 121, 300, 5000, 12345]
SYMBOLS = ["symbols('*' '+')", "symbols(cyclic 'a' 'b')", "symbols(numeric '0' '1')", "symbols(alphabetic 'x' 'y')", "symbols(fixed 'u' 'v')", "symbols(symbolic 'k')"]
MODES = ["horizontal-tb", "vertical-rl", "vertical-lr", "sideways-rl", "sideways-lr"]


def predefined():
    with open(PREDEFINED, encoding="utf-8") as f:
        return [line.split("\t")[0] for line in f.read().split("\n") if line and not line.startswith("#")]


def cases():
    """(group, sheet, style, value, flow)"""
    out = [("predefined", "", name, v, "") for name in predefined() if name != "none" for v in VALUES]
    sheet = " ".join("@counter-style %s { %s }" % (n, d) for n, d in RULES.items())
    out += [("rules", sheet, name, v, "") for name in RULES for v in RULE_VALUES]
    out += [("symbols", "", name, v, "") for name in SYMBOLS for v in RULE_VALUES]
    out += [("flow", "", name, 1, "writing-mode:%s;direction:%s;text-orientation:%s" % (m, d, t))
            for name in ("disclosure-closed", "disclosure-open") for m in MODES for d in ("ltr", "rtl") for t in ("mixed", "upright", "sideways")]
    return out


def ask(engine, todo):
    import oracle_env
    docs = []
    start = 0
    while start < len(todo):
        group, sheet = todo[start][0], todo[start][1]
        end = start
        while end < len(todo) and end - start < PER_DOCUMENT and todo[end][1] == sheet and todo[end][0] == group:
            end += 1
        docs.append({"css": sheet, "items": [[c[2], c[3], c[4]] for c in todo[start:end]]})
        start = end
    data = "".join(json.dumps(d) + "\n" for d in docs).encode("utf-8")
    cmd = oracle_env.command("cssprop", ["sh", "-c", 'cd /opt/cssprop && exec node "%s" %s' % (DRIVER, engine)])
    p = oracle_env.run(cmd, input=data, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
    if p.returncode != 0:
        raise SystemExit("css_counter_record: %s exited %d:\n%s" % (engine, p.returncode, oracle_env.reference_stderr(p.stderr.decode("utf-8", "replace"))[-1500:]))
    lines = p.stdout.decode("utf-8").split("\n")
    if lines and lines[-1] == "":
        lines.pop()
    answers = [t for line in lines[1:] for t in json.loads(line)]
    if len(answers) != len(todo):
        raise SystemExit("css_counter_record: %s answered %d of %d" % (engine, len(answers), len(todo)))
    return json.loads(lines[0][1:]), answers


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--list", action="store_true", help="print the number of cases and run nothing")
    args = ap.parse_args()
    todo = cases()
    print("css_counter_record: %d cases" % len(todo))
    if args.list:
        return 0
    headers, answers = {}, {}
    for engine in ENGINES:
        headers[engine], answers[engine] = ask(engine, todo)
    with open(args.out, "w", encoding="utf-8") as f:
        f.write("#" + json.dumps({"engines": headers, "cases": len(todo), "rules": RULES}, ensure_ascii=False, sort_keys=True) + "\n")
        for i, (group, _, style, value, flow) in enumerate(todo):
            f.write(json.dumps([group, style, value, flow, answers["chromium"][i], answers["firefox"][i]], ensure_ascii=False) + "\n")
    print("css_counter_record: wrote %s" % args.out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
