#!/usr/bin/env python3
"""Check the inventory of MathML Core's presentational hints against the pinned source.

    tools/css/check-mathml-hints-inventory.py [--source FILE] [--inventory FILE] [--controls] [--list]

The denominator is read from the source, not written down: every paragraph, list item or table of the pinned specification that speaks of a "presentational hint".
tools/css/mathml_hints_inventory.tsv must claim each of them exactly once, by an anchor (`text:<words of the paragraph>`), and every anchor must find something. A row that is implemented
has a probe, which tests/unit/test_css_mathml_hints.cpp runs with the hints and without them. --controls shows each refusal fail on a planted defect.

Copyright 2026 by Corey Pennycuff
"""
import argparse
import html
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
SOURCE = os.path.join(ROOT, "third_party", "css", "mathml-core", "spec.html")
INVENTORY = os.path.join(HERE, "mathml_hints_inventory.tsv")
STATUSES = ("implemented", "layout", "not-applicable", "context")
SPEAKS = re.compile(r"presentational hint", re.I)


class Refusal(Exception):
    pass


def statements(text):
    """The paragraphs of the specification that speak of a presentational hint, their words joined by single spaces."""
    text = re.sub(r"<!--.*?-->", "", text, flags=re.S)
    text = re.sub(r"<pre.*?</pre>", "</p>", text, flags=re.S)
    units = []
    for part in re.split(r"(?=<(?:p|li|h[2-6]|dt|dd|table|ol|ul|dl|div|section)[ >])", text):
        words = " ".join(html.unescape(re.sub(r"<[^>]+>", " ", part)).split())
        if words and SPEAKS.search(words):
            units.append(words)
    return units


def read_inventory(lines):
    rows, probes = [], []
    for number, line in enumerate(lines, 1):
        line = line.rstrip("\n")
        if not line or line.startswith("#"):
            continue
        fields = line.split("\t")
        if fields[0] == "row" and len(fields) == 5:
            rows.append({"id": fields[1], "status": fields[2], "anchors": [a for a in fields[3].split(" || ") if a], "note": "" if fields[4] == "-" else fields[4]})
        elif fields[0] == "probe" and len(fields) == 5:
            probes.append(fields[1])
        else:
            raise Refusal("inventory line %d is neither a row nor a probe" % number)
    return rows, probes


def check(text, lines):
    units = statements(text)
    if not units:
        raise Refusal("the source has no paragraph that speaks of a presentational hint: not the pinned specification")
    rows, probes = read_inventory(lines)
    ids = [r["id"] for r in rows]
    if len(ids) != len(set(ids)):
        raise Refusal("an id is in two rows")
    claims = [[] for _ in units]
    for r in rows:
        if r["status"] not in STATUSES:
            raise Refusal("%s: no such status %r" % (r["id"], r["status"]))
        if not r["anchors"]:
            raise Refusal("%s: claims nothing" % r["id"])
        if r["status"] != "implemented" and not r["note"]:
            raise Refusal("%s: %s with no reason" % (r["id"], r["status"]))
        if r["status"] == "implemented" and r["id"] not in probes:
            raise Refusal("%s: implemented with no probe" % r["id"])
        for anchor in r["anchors"]:
            kind, _, words = anchor.partition(":")
            if kind != "text":
                raise Refusal("%s: an anchor of no kind: %r" % (r["id"], anchor))
            found = [i for i, s in enumerate(units) if words in s]
            if not found:
                raise Refusal("%s: the anchor finds nothing: %r" % (r["id"], anchor))
            for i in found:
                if r["id"] not in claims[i]:
                    claims[i].append(r["id"])
    for item, who in zip(units, claims):
        if not who:
            raise Refusal("a paragraph is claimed by no row: %s" % item[:160])
        if len(who) > 1:
            raise Refusal("a paragraph is claimed by %s: %s" % (" and ".join(who), item[:160]))
    for p in probes:
        if p not in ids:
            raise Refusal("a probe is of no row: %s" % p)
    counts = {s: sum(r["status"] == s for r in rows) for s in STATUSES}
    return units, rows, probes, counts


def controls(text, lines):
    status = 0

    def expect(what, planted, word, source=text):
        nonlocal status
        try:
            check(source, planted)
        except Refusal as e:
            ok = word in str(e)
            print("control %-44s %s" % (what, "caught" if ok else "WRONG REASON: %s" % e))
            status |= not ok
            return
        print("control %-44s NOT caught" % what)
        status = 1

    expect("a row taken out", [l for l in lines if not l.startswith("row\tscriptlevel\t") and not l.startswith("probe\tscriptlevel\t")], "claimed by no row")
    expect("a second claim", lines + ["row\tagain\timplemented\ttext:The dir attribute, if present\tx\n", "probe\tagain\tdirection\trtl\t-\n"], "claimed by")
    expect("a stale anchor", lines + ["row\tstale\timplemented\ttext:no such words here\tx\n", "probe\tstale\tdirection\trtl\t-\n"], "finds nothing")
    expect("a probe left out", [l for l in lines if not l.startswith("probe\tdir\t")] + [], "no probe")
    expect("a reason left out", lines + ["row\tlater\tlayout\ttext:The dir attribute, if present\t-\n"], "no reason")
    new = text.replace("<h3>", "<p>The <code>foo</code> attribute is a presentational hint setting the element's bar property.</p>\n<h3>", 1)
    expect("a hint the specification gains", lines, "claimed by no row", new)
    expect("not the pinned specification", lines, "not the pinned", "<html><p>nothing</p></html>")
    return status


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--source", default=SOURCE)
    ap.add_argument("--inventory", default=INVENTORY)
    ap.add_argument("--controls", action="store_true")
    ap.add_argument("--list", action="store_true")
    args = ap.parse_args()
    try:
        try:
            with open(args.source, encoding="utf-8") as f:
                text = f.read()
        except OSError as e:
            raise Refusal("cannot read %s (tools/css/fetch.sh fetches it): %s" % (args.source, e))
        with open(args.inventory, encoding="utf-8") as f:
            lines = f.readlines()
        units, rows, probes, counts = check(text, lines)
        if args.list:
            for r in rows:
                print("%-26s %-15s %s" % (r["id"], r["status"], r["note"]))
        if args.controls and controls(text, lines):
            return 1
    except Refusal as e:
        print("check-mathml-hints-inventory: %s" % e, file=sys.stderr)
        return 1
    print("check-mathml-hints-inventory: %d paragraphs in %d rows (%s), %d probes" %
          (len(units), len(rows), ", ".join("%d %s" % (counts[s], s) for s in STATUSES), len(probes)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
