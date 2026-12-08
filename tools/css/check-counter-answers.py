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
"""Hold the counter text of the library to the recorded answers of Chromium and Firefox.

    check-counter-answers.py <css_counter_suite runner> [--controls] [--report]

tools/oracle/css_counter_answers.jsonl is what tools/oracle/css_counter_record.py recorded. Each answer of each engine must be the library's, or be named by a line of
tools/oracle/css_counter_divergences.txt:  engine <TAB> group <TAB> styles <TAB> values <TAB> reason, with `styles` a comma separated list or `*`, and `values` a comma separated list of
numbers and `low..high` ranges, or `*`. A line that explains no disagreement is an error, and so is a disagreement no line explains. --report prints those, grouped.

A line that explains a disagreement would also explain a changed one, so the file pins the whole of the library's answers too: `# answers sha256:HEX`. A change of any answer fails until
the pin is renewed, which --report prints, after the change has been read.
"""

import argparse
import hashlib
import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
ANSWERS = os.path.join(ROOT, "tools", "oracle", "css_counter_answers.jsonl")
DIVERGENCES = os.path.join(ROOT, "tools", "oracle", "css_counter_divergences.txt")
ENGINES = ("chromium", "firefox")
MODES = ["horizontal-tb", "vertical-rl", "vertical-lr", "sideways-rl", "sideways-lr"]
DIRECTIONS = ["ltr", "rtl"]
ORIENTATIONS = ["mixed", "upright", "sideways"]
FLOOR = 5900


def load_answers(path):
    with open(path, encoding="utf-8") as f:
        lines = f.read().split("\n")
    header = json.loads(lines[0][1:])
    rows = [json.loads(x) for x in lines[1:] if x]
    if len(rows) != header["cases"] or len(rows) < FLOOR:
        raise SystemExit("check-counter-answers: %d answers; the record says %d and the floor is %d" % (len(rows), header["cases"], FLOOR))
    return header, rows


def escape(s):
    return s.replace("\\", "\\\\").replace("\t", "\\t").replace("\n", "\\n")


def unescape(s):
    out, i = [], 0
    while i < len(s):
        if s[i] == "\\":
            out.append({"t": "\t", "n": "\n"}.get(s[i + 1], s[i + 1]))
            i += 2
        else:
            out.append(s[i])
            i += 1
    return "".join(out)


def ours(runner, header, rows):
    sheet = " ".join("@counter-style %s { %s }" % (n, d) for n, d in sorted(header["rules"].items()))
    questions = []
    for i, (group, style, value, flow, _, _) in enumerate(rows):
        decls = dict(d.split(":") for d in flow.split(";") if d)
        questions.append("\t".join([str(i), str(value), escape(style), escape(sheet if group == "rules" else ""), str(MODES.index(decls.get("writing-mode", MODES[0]))),
                                    str(DIRECTIONS.index(decls.get("direction", "ltr"))), str(ORIENTATIONS.index(decls.get("text-orientation", "mixed")))]))
    p = subprocess.run([runner, "--answer"], input=("\n".join(questions) + "\n").encode("utf-8"), stdout=subprocess.PIPE, check=True)
    out = {}
    for line in p.stdout.decode("utf-8").split("\n"):
        if line:
            i, text = line.split("\t", 1)
            out[int(i)] = unescape(text)
    if len(out) != len(rows):
        raise SystemExit("check-counter-answers: the library answered %d of %d" % (len(out), len(rows)))
    return out


def digest(mine):
    return "sha256:" + hashlib.sha256("".join("%d\t%s\n" % (i, escape(mine[i])) for i in sorted(mine)).encode("utf-8")).hexdigest()


def pinned(path):
    with open(path, encoding="utf-8") as f:
        found = [line.split(" ", 2)[2] for line in f.read().split("\n") if line.startswith("# answers ")]
    if len(found) != 1:
        raise SystemExit("%s: one `# answers sha256:` line" % path)
    return found[0]


def load_divergences(path):
    out = []
    with open(path, encoding="utf-8") as f:
        for n, line in enumerate(f.read().split("\n"), 1):
            if not line or line.startswith("#"):
                continue
            cols = line.split("\t")
            if len(cols) != 5 or cols[0] not in ENGINES or not cols[4]:
                raise SystemExit("%s:%d: engine, group, styles, values, reason" % (path, n))
            ranges = None
            if cols[3] != "*":
                ranges = []
                for part in cols[3].split(","):
                    low, _, high = part.partition("..")
                    ranges.append((int(low), int(high or low)))
            out.append({"line": n, "engine": cols[0], "group": cols[1], "styles": None if cols[2] == "*" else set(cols[2].split(",")), "ranges": ranges, "used": 0})
    return out


def score(header, rows, mine, divergences):
    unexplained = []
    agree = {e: 0 for e in ENGINES}
    for d in divergences:
        d["used"] = 0
    for i, (group, style, value, flow, chromium, firefox) in enumerate(rows):
        for engine, theirs in zip(ENGINES, (chromium, firefox)):
            if theirs == mine[i]:
                agree[engine] += 1
                continue
            for d in divergences:
                if (d["engine"] == engine and d["group"] == group and (d["styles"] is None or style in d["styles"])
                        and (d["ranges"] is None or any(low <= value <= high for low, high in d["ranges"]))):
                    d["used"] += 1
                    break
            else:
                unexplained.append((engine, group, style, value, flow, theirs, mine[i]))
    return agree, unexplained


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("runner")
    ap.add_argument("--controls", action="store_true")
    ap.add_argument("--report", action="store_true")
    args = ap.parse_args()
    header, rows = load_answers(ANSWERS)
    mine = ours(args.runner, header, rows)
    divergences = load_divergences(DIVERGENCES)
    agree, unexplained = score(header, rows, mine, divergences)
    stale = [d for d in divergences if not d["used"]]
    pin = pinned(DIVERGENCES)
    if args.report:
        print("answers %s" % digest(mine))
        groups = {}
        for u in unexplained:
            groups.setdefault(u[:3], []).append(u[3:])
        for key, found in sorted(groups.items()):
            print("%s %s %s: %d, e.g. %s" % (key + (len(found), " | ".join("%s%s theirs=%r ours=%r" % (v, " " + f if f else "", t, o) for v, f, t, o in found[:3]))))
    if args.controls:
        wrong = dict(mine)
        if digest(mine) != pin:
            raise SystemExit("check-counter-answers: the answers are not the pinned ones")
        first = next(i for i, r in enumerate(rows) if r[4] == mine[i] == r[5])
        wrong[first] += "x"
        if len(score(header, rows, wrong, divergences)[1]) != len(unexplained) + 2:
            raise SystemExit("control a-changed-answer: NOT CAUGHT")
        if digest(wrong) == pin:
            raise SystemExit("control a-changed-answer-pin: NOT CAUGHT")
        planted = divergences + [{"line": 0, "engine": "firefox", "group": "predefined", "styles": {"planted"}, "ranges": None, "used": 0}]
        score(header, rows, mine, planted)
        if planted[-1]["used"]:
            raise SystemExit("control a-stale-divergence: NOT CAUGHT")
        print("control counter answers (a changed answer, a line that explains nothing): caught")
        return 0
    for d in stale:
        print("STALE DIVERGENCE: %s:%d" % (DIVERGENCES, d["line"]), file=sys.stderr)
    for u in unexplained[:40]:
        print("UNEXPLAINED: %s %s %s %s %s theirs=%r ours=%r" % u, file=sys.stderr)
    print("check-counter-answers: %d answers; chromium agrees on %d, firefox on %d; %d disagreements unexplained, %d lines stale (chromium %s, firefox %s)" % (
        len(rows), agree["chromium"], agree["firefox"], len(unexplained), len(stale), header["engines"]["chromium"]["version"], header["engines"]["firefox"]["version"]))
    if digest(mine) != pin:
        print("ANSWERS CHANGED: the library's answers are not the pinned ones (%s, pinned %s): read the change, then renew the pin" % (digest(mine), pin), file=sys.stderr)
        return 1
    return 1 if unexplained or stale else 0


if __name__ == "__main__":
    sys.exit(main())
