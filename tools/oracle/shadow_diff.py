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
"""Shadow trees in this library against Chromium and Firefox, over generated documents with declarative shadow roots and slots.

    shadow_diff.py RUNNER [--count N] [--seed N] [--corpus DIR] [--answers FILE] [--record FILE] [--show N]

RUNNER is shadow_ours.c built. Each document is put to it and to both pinned browsers (containers/cssprop/shadow_driver.mjs), and the four
parts of the dumps are compared line by line: the parsed tree (`shadowrootmode` accepted, refused and at its edges), each slot's assigned and
flattened nodes, the flat tree, and computed values under rules with `:host`, `::slotted()`, `::part()`, `exportparts`, `:has-slotted` and
`:has()`. A difference from either browser fails the run; in the computed values, where the browsers are far apart on selectors one of them does not have,
a value is excused by a line of tools/oracle/shadow_divergences.txt that names that browser and a selector. A line that excuses nothing fails the run too. --record writes the browsers' answers to a file, and --answers
reads them from one instead of running a browser (the controls, which change this library only). Exit 0 agreed, 3 a finding, 2 no run.
"""

import argparse
import json
import os
import random
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
DRIVER = os.path.join(HERE, "containers", "cssprop", "shadow_driver.mjs")
LIST = os.path.join(HERE, "shadow_divergences.txt")
CORPUS = os.path.join(HERE, "..", "..", "third_party", "html", "wpt", "shadow-dom", "declarative")
ENGINES = ("chromium", "firefox")
PARTS = ("tree", "slots", "flat", "computed")

# Elements a shadow root may be asked of, and ones it may not.
HOSTS = ["div", "div", "div", "span", "section", "x-a", "x-b", "p", "h2"]
NON_HOSTS = ["ul", "a", "table", "button", "annotation-xml", "font-face"]
MODES = ["open", "open", "open", "open", "open", "open", "OPEN", "Open", "closed", "", "foo", " open"]
PROPERTIES = ["z-index", "tab-size", "--v"]  # both engines have all three; tab-size is inherited, z-index is not


class Generator:
    def __init__(self, seed):
        self.r = random.Random(seed)
        self.ids = 0
        self.rules = 100  # past every initial value (tab-size is 8), so that a computed number names one rule or none

    def chance(self, p):
        return self.r.random() < p

    def pick(self, items):
        return self.r.choice(items)

    def ident(self):
        self.ids += 1
        return "n%d" % self.ids

    def attributes(self, slot=True):
        out = ['id=%s' % self.ident()]
        if self.chance(0.3):
            out.append('class="%s"' % self.pick(["c1", "c2", "c1 c2"]))
        if self.chance(0.1):
            out.append("data-a")
        if slot and self.chance(0.3):
            out.append('slot="%s"' % self.pick(["", "a", "b", "c"]))
        if self.chance(0.25):
            out.append('part="%s"' % self.pick(["p1", "p2", "p1 p2"]))
        if self.chance(0.2):
            out.append('exportparts="%s"' % self.pick(["p1", "p2", "p1:p2", "p2 : p1, p1", "p1:q,q", ",p1,", "p1:"]))
        return " ".join(out)

    def selector(self, inner):
        simple = self.pick(["div", "span", "section", "i", "b", ".c1", ".c2", "[data-a]", "*", "slot", "x-a", "p"])
        part = self.pick(["p1", "p2", "q", "p1 p2"])
        if not inner:
            return self.pick([simple, simple, "%s::part(%s)" % (simple, part), "%s::part(%s)" % (simple, part), "::part(%s)" % part,
                              "%s %s" % (simple, self.pick(["div", "i", "b", "span"])), "::slotted(%s)" % simple, ":host", ":has-slotted",
                              "%s:has(%s)" % (simple, self.pick(["b", "i", ".c1"]))])
        return self.pick([
            simple, ":host", ":host", ":host(%s)" % self.pick([".c1", "div", "[data-a]", "x-a", ":has(b)"]), ":host-context(%s)" % self.pick([".c1", "body", "section"]),
            ":host %s" % simple, ":host > %s" % simple, "::slotted(%s)" % simple, "::slotted(%s)" % simple, "slot::slotted(%s)" % simple,
            ":host::part(%s)" % part, "%s::part(%s)" % (simple, part), ":has-slotted", "slot:not(:has-slotted)", ":host:has(%s)" % simple,
            ":host:has(> %s) %s" % (simple, simple), ":has(> %s):host %s" % (simple, simple), "slot > %s" % simple, "%s + %s" % (simple, simple), ":not(:host)",
        ])

    def sheet(self, inner):
        out = []
        for _ in range(self.r.randint(1, 6)):
            self.rules += 1
            name = self.pick(PROPERTIES)
            out.append("%s{%s:%d%s}" % (self.selector(inner), name, self.rules, "!important" if self.chance(0.15) else ""))
        return "<style>%s</style>" % "".join(out)

    def template(self, host, depth):
        mode = self.pick(MODES)
        if mode == "closed" and not host.startswith("x-"):
            mode = "open"
        flags = "".join(" shadowroot%s" % f for f in ("delegatesfocus", "clonable", "serializable") if self.chance(0.1))
        attr = " shadowrootmode=\"%s\"" % mode if self.chance(0.95) else ""
        body = self.sheet(True) if self.chance(0.75) else ""
        body += "".join(self.node(depth + 1, True) for _ in range(self.r.randint(0, 3)))
        return "<template%s%s>%s%s" % (attr, flags, body, "</template>" if self.chance(0.97) else "")

    def forwarding(self):
        """A part handed up two trees: a host whose shadow tree holds a host that exports the parts of its own, styled from each tree."""
        def rules(selectors):
            out = []
            for selector in selectors:
                self.rules += 1
                name = self.pick(PROPERTIES)
                out.append("%s{%s:%d%s}" % (selector, name, self.rules, "!important" if self.chance(0.15) else ""))
            return "<style>%s</style>" % "".join(out)

        inner = rules([":host::part(p1)", ":host::part(e)"]) + '<i id=%s part="%s"></i>' % (self.ident(), self.pick(["p1", "p1 p2", "p2"]))
        middle = rules([self.pick([":host::part(e)", ":host::part(p2)"]), self.pick(["x-b::part(e)", "x-b::part(p1)", "::part(e)"])])
        middle += '<x-b id=%s exportparts="%s"><template shadowrootmode=open>%s</template></x-b>' % (self.ident(), self.pick(["p1:e", "p1 : e, p2", "p2", "p1:e,p1:p2"]), inner)
        return '<x-a id=%s exportparts="%s"><template shadowrootmode=open>%s</template></x-a>' % (self.ident(), self.pick(["e", "p2:e", ""]), middle)

    def node(self, depth, shadow):
        if depth < 2 and self.chance(0.06):
            return self.forwarding()
        roll = self.r.random()
        if roll < 0.1:
            return self.pick("uvwxyz")
        if shadow and roll < 0.4:
            name = ' name="%s"' % self.pick(["", "a", "b", "a"]) if self.chance(0.5) else ""
            inner = "".join(self.node(depth + 1, shadow) for _ in range(self.r.randint(0, 2))) if depth < 4 and self.chance(0.5) else ""
            return "<slot %s%s>%s</slot>" % (self.attributes(), name, inner)
        if roll > 0.97:
            return self.pick(["<!--c-->", "<template id=%s>%s</template>" % (self.ident(), self.node(depth + 1, False) if depth < 4 else ""),
                              "<svg><template shadowrootmode=open><i></i></template></svg>"])
        host = self.pick(NON_HOSTS) if self.chance(0.08) else self.pick(HOSTS)
        if depth >= 4:
            host = self.pick(["i", "b"])
        elif self.chance(0.2):
            host = self.pick(["i", "b"])
        kids = [self.node(depth + 1, shadow) for _ in range(self.r.randint(0, 3))] if depth < 4 else []
        if host not in ("i", "b") and self.chance(0.55 if depth < 2 else 0.3):
            kids.insert(self.r.randint(0, len(kids)) if self.chance(0.3) else 0, self.template(host, depth))
            if self.chance(0.06):
                kids.append(self.template(host, depth))
        return "<%s %s>%s</%s>" % (host, self.attributes(), "".join(kids), host)

    def document(self):
        self.ids = 0
        self.rules = 100  # past every initial value (tab-size is 8), so that a computed number names one rule or none
        head = self.sheet(False) if self.chance(0.8) else ""
        body = "".join(self.node(0, False) for _ in range(self.r.randint(1, 3)))
        lead = ""
        if self.chance(0.04):
            lead = self.template("body", 0)
        return "<!DOCTYPE html><head>%s</head><body>%s%s" % (head, lead, body)


def corpus(directory):
    """The documents of web-platform-tests' declarative shadow DOM pages, as markup: their scripts and links are removed, so both sides read what is left."""
    if not os.path.isdir(directory):
        raise SystemExit("shadow_diff: %s is not here (tools/html/fetch.sh)" % directory)
    out = []
    for folder, _, files in sorted(os.walk(directory)):
        for name in sorted(files):
            if name.endswith((".html", ".htm")):
                with open(os.path.join(folder, name), encoding="utf-8") as f:
                    text = re.sub(r"(?is)<script\b.*?</script\s*>|<link\b[^>]*>|<(?:iframe|img)\b[^>]*>", "", f.read())
                if "shadowrootmode" in text:
                    out.append(text)
    print("shadow_diff: %d pages of %s hold a shadowrootmode outside their scripts" % (len(out), os.path.relpath(directory, os.path.dirname(os.path.dirname(HERE)))))
    return out


def split(lines):
    parts = {p: [] for p in PARTS}
    part = "tree"
    for line in lines:
        if line.startswith("--- "):
            part = line[4:]
        else:
            parts[part].append(line)
    return parts


def ours(runner, docs):
    data = b"".join(b"%d\n%s" % (len(d.encode()), d.encode()) for d in docs)
    p = subprocess.run([runner], input=data, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
    out, cur = [], []
    for line in p.stdout.decode("utf-8", "replace").split("\n"):
        if line == "===":
            out.append(split(cur))
            cur = []
        else:
            cur.append(line)
    if p.returncode != 0 or len(out) != len(docs):
        print("shadow_diff: This library failed on document %d: %s\n%s" % (len(out), p.stderr.decode("utf-8", "replace").strip(), docs[min(len(out), len(docs) - 1)]), file=sys.stderr)
        raise SystemExit(3)
    return out


def browser(engine, docs):
    import oracle_env
    command = oracle_env.command("cssprop", ["sh", "-c", 'cd /opt/cssprop && exec node "%s" %s' % (DRIVER, engine)])
    data = "".join(json.dumps(d) + "\n" for d in docs).encode()
    p = oracle_env.run(command, input=data, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
    lines = p.stdout.decode("utf-8", "replace").split("\n")
    rows = [split(json.loads(x)) for x in lines[1:] if x]
    if p.returncode != 0 or len(rows) != len(docs):
        raise SystemExit("shadow_diff: %s answered %d of %d documents:\n%s" % (engine, len(rows), len(docs), p.stderr.decode("utf-8", "replace")[-1500:]))
    header = json.loads(lines[0][1:])
    print("shadow_diff: %s %s (%s)" % (engine, header["browser"], header["image"]))
    return rows


def entries():
    out = []
    with open(LIST, encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\n")
            if line and not line.startswith("#"):
                name, engine, count, pattern, why = line.split("\t")
                out.append({"name": name, "engine": engine, "count": int(count), "pattern": re.compile(pattern), "used": 0})
    return out


def rules(doc):
    """What gave each rule number: the selector, led by `doc: ` or `shadow: ` for the sheet it is in, and followed by ` !` for an important one."""
    out = {}
    for m in re.finditer(r"<style>(.*?)</style>", doc, re.S):
        where = "doc" if m.start() < doc.find("<body>") else "shadow"
        for selector, value, important in re.findall(r"([^{}]+)\{[-a-z]+:(\d+)(!important)?\}", m.group(1)):
            out[value] = "%s: %s%s" % (where, selector, " !" if important else "")
    return out


def values(lines):
    out = {}
    for line in lines:
        element, *pairs = line.split(" ")
        for pair in pairs:
            name, sep, value = pair.partition("=")
            if sep:
                out[element, name] = value
    return out


def computed(doc, us, theirs, listed):
    """The values of one document on which a browser differs from this library and no entry says why. A value is the number of the rule that won, so an entry
    names the selectors: the one that gave this library's value, or the one that gave the browser's."""
    named = rules(doc)
    mine = values(us)
    out = []
    for engine in ENGINES:
        other = values(theirs[engine])
        for key in sorted(set(mine) | set(other)):
            a, b = mine.get(key), other.get(key)
            if a == b:
                continue
            hit = next((e for e in listed if e["engine"] == engine and (e["pattern"].search(named.get(a, "")) or e["pattern"].search(named.get(b, "")))), None)
            if hit:
                hit["used"] += 1
            else:
                out.append((engine, "%s %s: ours %s (%s), theirs %s (%s)" % (key[0], key[1], a, named.get(a, "-"), b, named.get(b, "-"))))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("runner")
    ap.add_argument("--count", type=int, default=int(os.environ.get("SHADOW_ORACLE_COUNT", "1500")))
    ap.add_argument("--seed", type=int, default=int(os.environ.get("SHADOW_ORACLE_SEED", "1")))
    ap.add_argument("--corpus", default=CORPUS)
    ap.add_argument("--answers")
    ap.add_argument("--record")
    ap.add_argument("--show", type=int, default=12)
    args = ap.parse_args()
    g = Generator(args.seed)
    docs = [g.document() for _ in range(args.count)] + corpus(args.corpus)
    mine = ours(args.runner, docs)
    if args.answers:
        with open(args.answers, encoding="utf-8") as f:
            theirs = json.load(f)
        if theirs["docs"] != docs:
            raise SystemExit("shadow_diff: the recorded answers are of other documents")
    else:
        theirs = {"docs": docs, **{e: browser(e, docs) for e in ENGINES}}
        if args.record:
            with open(args.record, "w", encoding="utf-8") as f:
                json.dump(theirs, f)
    listed = entries()
    findings, split_count = [], 0
    compared = {p: 0 for p in PARTS}
    for i, doc in enumerate(docs):
        for part in PARTS:
            us, c, f = mine[i][part], theirs["chromium"][i][part], theirs["firefox"][i][part]
            compared[part] += len(us)
            split_count += c != f
            if us == c == f:
                continue
            if part == "computed":
                differ = computed(doc, us, {e: theirs[e][i][part] for e in ENGINES}, listed)
            else:
                differ = sorted({("ours", x) for x in us if x not in c or x not in f} | {("chromium", x) for x in c if x not in us} | {("firefox", x) for x in f if x not in us}) or [("order", "")]
            if differ:
                findings.append((i, part, differ))
    explained = sum(e["used"] for e in listed)
    print("shadow_diff: %d documents (seed %d); lines compared: %s; parts on which the browsers differ: %d; values explained by the list: %d (%s); documents unexplained: %d"
          % (len(docs), args.seed, ", ".join("%s %d" % (p, compared[p]) for p in PARTS), split_count, explained, ", ".join("%s %d" % (e["name"], e["used"]) for e in listed), len(findings)))
    failed = False
    if findings:
        failed = True
        print("shadow_diff: Differences with no entry", file=sys.stderr)
        kinds = {}
        for i, part, differ in findings:
            kinds.setdefault(part, []).append((i, differ))
        for part, rows in sorted(kinds.items()):
            print("== %s: %d documents" % (part, len(rows)), file=sys.stderr)
            for i, differ in sorted(rows, key=lambda r: len(docs[r[0]]))[:args.show]:
                print("-- document %d: %s\n   %s" % (i, docs[i], "\n   ".join("%s: %s" % d for d in differ[:8])), file=sys.stderr)
    stale = [e["name"] for e in listed if not e["used"]]
    moved = ["%s (%d, listed %d)" % (e["name"], e["used"], e["count"]) for e in listed
             if e["used"] and e["used"] != e["count"] and (args.count, args.seed) == (1500, 1)]
    if moved:
        failed = True
        print("shadow_diff: Listed divergences whose count has changed: %s" % ", ".join(moved), file=sys.stderr)
    if stale:
        failed = True
        print("shadow_diff: Listed divergences that are gone: %s" % ", ".join(stale), file=sys.stderr)
    return 3 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
