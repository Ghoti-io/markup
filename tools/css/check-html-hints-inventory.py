#!/usr/bin/env python3
"""Check the inventories of the HTML Standard's Rendering section against the pinned source.

    tools/css/check-html-hints-inventory.py [--source FILE] [--inventory FILE] [--prose FILE] [--controls] [--list]

The denominator is read from the source, not written down: every style rule of the CSS blocks that apply "as presentational hints", and every paragraph, list item or table of the section
that speaks of an attribute, a presentational hint, an attribute that "maps to" a property, or "align descendants". tools/css/html_hints_inventory.tsv must claim each of them exactly once,
by an anchor (`css:<the rule's first selector>` or `text:<words of the paragraph>`), and every anchor must find something. tools/css/html_prose_inventory.tsv does the same for every other
paragraph that says what is "expected": the requirements that are not about attributes, among them the user-agent rules the section states in prose alone. --controls shows each refusal fail
on a planted defect.

Copyright 2026 by Corey Pennycuff
"""
import argparse
import html
import importlib.util
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
INVENTORY = os.path.join(HERE, "html_hints_inventory.tsv")
PROSE = os.path.join(HERE, "html_prose_inventory.tsv")
STATUSES = ("implemented", "layout", "not-applicable", "context")
SPEAKS = re.compile(r"attribute|presentational hint|maps? to|align descendants", re.I)
REQUIRES = re.compile(r"\bexpected\b")

_spec = importlib.util.spec_from_file_location("gen_html_ua_sheet", os.path.join(HERE, "gen-html-ua-sheet.py"))
gen = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(gen)


def statements(text, prose=False):
    """The paragraphs and the hint rules of the pinned section; with `prose`, the paragraphs of requirements that do not speak of attributes, and no rules."""
    begin = text.find(gen.SECTION_START)
    end = text.find("<h2 ", begin + len(gen.SECTION_START))
    section = re.sub(r"<!--.*?-->", "", text[begin:end], flags=re.S)
    section = re.sub(r"<pre.*?</pre>", "</p>", section, flags=re.S)
    units = []
    for part in re.split(r"(?=<(?:p|li|h[2-6]|dt|dd|table|ol|ul|dl|div)[ >])", section):
        words = " ".join(html.unescape(re.sub(r"<[^>]+>", " ", part)).split())
        if words and (REQUIRES.search(words) and not SPEAKS.search(words) if prose else SPEAKS.search(words)):
            units.append(words)
    rules = []
    for block in [] if prose else gen.extract(text):
        if block["class"] != "presentational-hints":
            continue
        css = re.sub(r"/\*.*?\*/", "", block["css"][len(gen.NAMESPACE):], flags=re.S)
        for m in re.finditer(r"([^{}]+)\{[^{}]*\}", css):
            rules.append(" ".join(m.group(1).split()).split(",")[0])
    return units, rules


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
            raise gen.Refusal("inventory line %d is neither a row nor a probe" % number)
    return rows, probes


def check(text, lines, prose=False):
    units, rules = statements(text, prose)
    rows, probes = read_inventory(lines)
    ids = [r["id"] for r in rows]
    if len(ids) != len(set(ids)):
        raise gen.Refusal("an id is in two rows")
    unit_claims = [[] for _ in units]
    rule_claims = [[] for _ in rules]
    for r in rows:
        if r["status"] not in STATUSES:
            raise gen.Refusal("%s: no such status %r" % (r["id"], r["status"]))
        if not r["anchors"]:
            raise gen.Refusal("%s: claims nothing" % r["id"])
        if r["status"] in ("not-applicable", "context") and not r["note"]:
            raise gen.Refusal("%s: %s with no reason" % (r["id"], r["status"]))
        if r["status"] == "implemented" and r["id"] not in probes and not r["note"]:
            raise gen.Refusal("%s: implemented with no probe and no word of why" % r["id"])
        for anchor in r["anchors"]:
            kind, _, words = anchor.partition(":")
            if kind == "css":
                found = [i for i, s in enumerate(rules) if s == words]
                claims = rule_claims
            elif kind == "text":
                found = [i for i, s in enumerate(units) if words in s]
                claims = unit_claims
            else:
                raise gen.Refusal("%s: an anchor of no kind: %r" % (r["id"], anchor))
            if not found:
                raise gen.Refusal("%s: the anchor finds nothing: %r" % (r["id"], anchor))
            for i in found:
                if r["id"] not in claims[i]:
                    claims[i].append(r["id"])
    for name, items, claims in (("paragraph", units, unit_claims), ("rule", rules, rule_claims)):
        for item, who in zip(items, claims):
            if not who:
                raise gen.Refusal("a %s is claimed by no row: %s" % (name, item[:160]))
            if len(who) > 1:
                raise gen.Refusal("a %s is claimed by %s: %s" % (name, " and ".join(who), item[:160]))
    for p in probes:
        if p not in ids:
            raise gen.Refusal("a probe is of no row: %s" % p)
    counts = {s: sum(r["status"] == s for r in rows) for s in STATUSES}
    return units, rules, rows, probes, counts


def controls(text, lines, prose_lines):
    status = 0

    def expect(what, planted, word, source=text, prose=False):
        nonlocal status
        try:
            check(source, planted, prose)
        except gen.Refusal as e:
            ok = word in str(e)
            print("control %-44s %s" % (what, "caught" if ok else "WRONG REASON: %s" % e))
            status |= not ok
            return
        print("control %-44s NOT caught" % what)
        status = 1

    row = next(i for i, l in enumerate(lines) if l.startswith("row\thr-width\t"))
    without = [l for i, l in enumerate(lines) if i != row and not l.startswith("probe\thr-width\t")]
    expect("a row taken out", without, "claimed by no row")
    expect("a second claim", lines + ["row\tagain\timplemented\tcss:pre[wrap]\tx\n"], "claimed by")
    expect("a stale anchor", lines + ["row\tstale\timplemented\ttext:no such words here\tx\n"], "finds nothing")
    expect("a reason left out", [l.rsplit("\t", 1)[0] + "\t-\n" if l.startswith("row\tframeset\t") else l for l in lines], "no reason")
    new = text.replace('<h4>Margin collapsing quirks</h4>', '<h4>Margin collapsing quirks</h4>\n  <p>User agents are expected to do something new.</p>', 1)
    expect("a requirement the section gains", prose_lines, "claimed by no row", new, True)
    expect("a prose row taken out", [l for l in prose_lines if not l.startswith("row\tth-center\t")], "claimed by no row", prose=True)
    return status


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--source", default=gen.SOURCE_DEFAULT)
    ap.add_argument("--inventory", default=INVENTORY)
    ap.add_argument("--prose", default=PROSE)
    ap.add_argument("--controls", action="store_true")
    ap.add_argument("--list", action="store_true")
    args = ap.parse_args()
    try:
        _, _, text = gen.load(args.source)
        with open(args.inventory, encoding="utf-8") as f:
            lines = f.readlines()
        units, rules, rows, probes, counts = check(text, lines)
        with open(args.prose, encoding="utf-8") as f:
            prose_lines = f.readlines()
        prose_units, _, prose_rows, _, prose_counts = check(text, prose_lines, True)
        if args.list:
            for r in rows + prose_rows:
                print("%-26s %-15s %s" % (r["id"], r["status"], r["note"]))
        if args.controls and controls(text, lines, prose_lines):
            return 1
    except gen.Refusal as e:
        print("check-html-hints-inventory: %s" % e, file=sys.stderr)
        return 1
    print("check-html-hints-inventory: %d paragraphs and %d rules in %d rows (%s), %d probes" %
          (len(units), len(rules), len(rows), ", ".join("%d %s" % (counts[s], s) for s in STATUSES), len(probes)))
    print("check-html-hints-inventory: %d other requirements in %d rows (%s)" % (len(prose_units), len(prose_rows), ", ".join("%d %s" % (prose_counts[s], s) for s in STATUSES)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
