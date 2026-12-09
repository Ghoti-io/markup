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
"""Record what Chromium and Firefox answer for the vendor-prefixed names and values of tools/conformance/css_compat_cases.tsv.

    css_compat_record.py [--cases FILE] [--out FILE] [--check]

A case is a property and a value (or `S` and the text of a style sheet or a rule). For each, one document of the CSSOM driver (tools/oracle/containers/cssprop/cssom_driver.mjs)
asks both engines to set the declaration on a style rule (or to read the text as a sheet) and to write the rule back: a rule with no declaration is a value or a name the engine
dropped. The record is tools/conformance/css_compat_answers.jsonl, one JSON object a line (`property`, `value`, `chromium`, `firefox`), the first line naming the engines. tools/css/
check-compat.py holds the library to it: where the Compatibility Standard does not define a name and both browsers accept it, the library's refusal is a listed decision
(tools/conformance/CSS_COMPAT_LEDGER). This needs the pinned image and a container engine.
"""
import argparse
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)

CASES = os.path.join(ROOT, "tools", "conformance", "css_compat_cases.tsv")
OUT = os.path.join(ROOT, "tools", "conformance", "css_compat_answers.jsonl")


def load_cases(path):
    cases = []
    for n, line in enumerate(open(path, encoding="utf-8"), 1):
        line = line.rstrip("\n")
        if not line or line.startswith("#"):
            continue
        cols = line.split("\t")
        if len(cols) != 2:
            raise SystemExit("%s:%d: two tab-separated columns are expected" % (path, n))
        cases.append((cols[0], cols[1]))
    if len(set(cases)) != len(cases):
        raise SystemExit("css_compat_record: a case is listed twice")
    return cases


def ops(prop, value):
    if prop == "S":
        return [["S", value], ["V", "0", "cssText"]]
    return [["S", "a{}"], ["P", "0", prop, value, ""], ["V", "0", "cssText"]]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cases", default=CASES)
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    cases = load_cases(a.cases)
    print("css_compat_record: %d cases" % len(cases))
    if a.check:
        return 0
    import css_cssom_diff as d
    docs = [{"g": "probe", "ops": ops(p, v)} for p, v in cases]
    answers, headers = {}, {}
    for e in d.ENGINES:
        header, rs = d.run_browsers(e, docs)
        headers[e] = header
        answers[e] = [r["r"][-1] for r in rs]
    with open(a.out, "w", encoding="utf-8") as f:
        f.write("#" + json.dumps({"cases": len(cases), "engines": headers}, ensure_ascii=False, sort_keys=True) + "\n")
        for i, (p, v) in enumerate(cases):
            f.write(json.dumps({"property": p, "value": v, "chromium": answers["chromium"][i], "firefox": answers["firefox"][i]}, ensure_ascii=False, sort_keys=True) + "\n")
    print("css_compat_record: wrote %s" % a.out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
