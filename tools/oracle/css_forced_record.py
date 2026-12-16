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
"""The forced colors record: what Chromium answers for the computed style of elements in forced colors mode, against what this library computes.

    css_forced_record.py --record     ask Chromium (needs the pinned image and a container engine) and rewrite the `chromium` column of css_forced_cases.tsv
    css_forced_record.py --check      ask Chromium and fail if the column is not what it answers

css_forced_cases.tsv has one row for each (element, property): the declarations of its parent and of the element, the property, the value this library computes in forced colors
mode with the light emulation palette of Color Adjust 1 (`ours`), the value Chromium reports with `forced-colors: active` emulated (`chromium`, whose palette is that emulation palette),
and `=` where the two agree or `!` where they differ and the draft is the reason (the notes of the row). tests/unit/test_css_forced_colors_oracle.cpp holds `ours` to the library and
`=` rows to Chromium's column; this tool holds the column to Chromium. Firefox is not asked: its forced colors palette is the platform's, and it applies none of the "Additionally" list.
"""

import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import oracle_env  # noqa: E402

CASES = os.path.join(HERE, "css_forced_cases.tsv")
DRIVER = os.path.join(HERE, "containers", "cssprop", "style_driver.mjs")


def rows():
    out = []
    for line in open(CASES, encoding="utf-8"):
        if line.startswith("#") or not line.strip("\n"):
            continue
        f = line.rstrip("\n").split("\t")
        if len(f) != 7:
            sys.exit("%s: a row has %d fields, not 7: %r" % (CASES, len(f), line))
        out.append(f)
    return out


def ask(table):
    ids = []
    html = ["<!doctype html><title>t</title>"]
    for n, (rid, parent, decls, prop, ours, chromium, rel) in enumerate(table):
        if rid not in ids:
            ids.append(rid)
            html.append('<div style="%s"><div id="%s" style="%s">x</div></div>' % (parent.replace('"', "&quot;"), rid, decls.replace('"', "&quot;")))
    queries = [[i, sorted({r[3] for r in table if r[0] == i})] for i in ids]
    doc = {"mode": "h", "text": "\n".join(html), "queries": queries}
    cmd = oracle_env.command("cssprop", ["sh", "-c", 'cd /opt/cssprop && exec node "%s" chromium light-forced' % DRIVER])
    p = oracle_env.run(cmd, input=(json.dumps(doc) + "\n").encode(), stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
    lines = p.stdout.decode().strip().splitlines()
    if p.returncode or len(lines) < 2:
        sys.exit("Chromium did not answer: %d %s" % (p.returncode, p.stderr.decode()[-800:]))
    return {(r[0], r[1]): r[2] for r in json.loads(lines[-1])}


def main():
    mode = sys.argv[1] if len(sys.argv) == 2 else ""
    if mode not in ("--record", "--check"):
        sys.exit(__doc__)
    table = rows()
    got = ask(table)
    bad = 0
    out = []
    for line in open(CASES, encoding="utf-8"):
        if line.startswith("#") or not line.strip("\n"):
            out.append(line)
            continue
        f = line.rstrip("\n").split("\t")
        answer = got[(f[0], f[3])]
        if answer != f[5]:
            bad += 1
            print("%s %s: Chromium says %r, the record %r" % (f[0], f[3], answer, f[5]))
            f[5] = answer
        out.append("\t".join(f) + "\n")
    if mode == "--record":
        open(CASES, "w", encoding="utf-8").write("".join(out))
        print("recorded %d rows, %d changed" % (len(table), bad))
        return
    if bad:
        sys.exit(1)
    print("css_forced_record: Chromium answers as the %d rows record" % len(table))


main()
