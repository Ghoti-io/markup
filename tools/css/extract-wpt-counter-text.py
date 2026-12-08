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

"""Read the counter style reference tests of web-platform-tests' css/css-counter-styles as data.

usage: extract-wpt-counter-text.py <wpt checkout> <vectors out> <unread out>

A reference test says that two pages look the same. Three shapes of them state counter text, and are read:

  * list items (`<ol start>`, `<li value>`) in a `list-style-type`, against literal lines of the reference (`<div>` or `<bdi>`): the marker, prefix and suffix included;
  * `counter()` in `::before`/`::after` of elements with `counter-reset`, against literal `<div>`s: the representation;
  * list items against list items of the reference in other styles (`symbols()` against an `@counter-style`, `calc()` against numbers): the two markers must be equal.

Every other page is a line of <unread out> with the reason. The pages are data: nothing of them is run.

A vector is one line of tab separated fields, `\\`, tab and newline escaped:  M|R page value style sheet expected...  (M a marker, R a representation; `expected` are the answers of
the test's references, any of which passes), or  P page value style sheet value2 style2 sheet2 tail tail2  for a pair.
"""

import os
import re
import sys
from html.parser import HTMLParser

DIR = "css/css-counter-styles"
VOID = {"meta", "link", "br", "img", "input", "hr"}


class Unread(Exception):
    pass


class Node:
    def __init__(self, tag, attrs, parent):
        self.tag, self.attrs, self.parent = tag, dict(attrs), parent
        self.children = []  # Node or str

    def text(self):
        return "".join(c if isinstance(c, str) else c.text() for c in self.children)

    def walk(self):
        yield self
        for c in self.children:
            if isinstance(c, Node):
                yield from c.walk()


class Page(HTMLParser):
    """Just enough of a tree for these pages: lists, divs, spans and bdi, with the end tags HTML lets a list leave out."""

    def __init__(self, source):
        super().__init__(convert_charrefs=True)
        self.root = Node("#root", [], None)
        self.at = self.root
        self.sheets, self.matches, self.mismatch, self.script = [], [], False, False
        self.in_raw = None
        self.feed(source)
        self.close()

    def handle_starttag(self, tag, attrs):
        a = dict(attrs)
        if tag == "link":
            rel = (a.get("rel") or "").lower()
            if rel == "match":
                self.matches.append(a.get("href"))
            elif rel == "mismatch":
                self.mismatch = True
            return
        if tag in VOID:
            return
        if tag in ("style", "script"):
            self.in_raw = tag
            if tag == "script":
                self.script = True
            return
        if tag == "li":
            n = self.at
            while n.parent and n.tag not in ("ol", "ul"):
                if n.tag == "li":
                    self.at = n.parent
                    break
                n = n.parent
        node = Node(tag, attrs, self.at)
        self.at.children.append(node)
        self.at = node

    def handle_endtag(self, tag):
        if tag == self.in_raw:
            self.in_raw = None
            return
        n = self.at
        while n.parent and n.tag != tag:
            n = n.parent
        if n.parent:
            self.at = n.parent

    def handle_data(self, data):
        if self.in_raw == "style":
            self.sheets.append(data)
        elif self.in_raw is None:
            self.at.children.append(data)
        else:
            # a reference writes a long line of one character as a script: read it as data
            m = re.fullmatch(r"\s*document\.write\(Array\((\d+)\)\.join\('&#x([0-9a-fA-F]+);'\)\);\s*", data)
            if m:
                self.at.children.append(chr(int(m.group(2), 16)) * (int(m.group(1)) - 1))


def rules_of(sheet):
    """The (prelude, body) of the top level rules."""
    sheet = re.sub(r"/\*.*?\*/", " ", sheet, flags=re.S)
    out, depth, start, prelude = [], 0, 0, ""
    for i, ch in enumerate(sheet):
        if ch == "{":
            if depth == 0:
                prelude, start = sheet[start:i].strip(), i + 1
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                out.append((prelude, sheet[start:i]))
                start = i + 1
    return out


def declarations(body):
    out = {}
    for m in re.finditer(r"([-a-zA-Z]+)\s*:\s*((?:'[^']*'|\"[^\"]*\"|\([^()]*(?:\([^()]*\)[^()]*)*\)|[^;'\"()])+)", body):
        out[m.group(1).lower()] = m.group(2).strip()
    return out


def style_of_declarations(decls):
    if "list-style-type" in decls:
        return decls["list-style-type"]
    if "list-style" in decls:
        words = [w for w in re.findall(r"symbols\([^()]*\)|[^\s]+", decls["list-style"]) if w not in ("inside", "outside")]
        if len(words) != 1:
            raise Unread("a list-style shorthand of more than a type")
        return words[0]
    return None


def matches(node, selector):
    """Type, class and descendant selectors only."""
    parts = selector.split()
    if not parts or not all(re.fullmatch(r"[a-z]*(\.[-a-zA-Z0-9_]+)*", p) for p in parts):
        raise Unread("a selector that is not a type, a class or a descendant: " + selector)

    def one(n, p):
        tag, *classes = p.split(".")
        have = (n.attrs.get("class") or "").split()
        return (not tag or n.tag == tag) and all(c in have for c in classes)

    if not one(node, parts[-1]):
        return None
    n = node.parent
    for p in reversed(parts[:-1]):
        while n and not one(n, p):
            n = n.parent
        if not n:
            return None
        n = n.parent
    return (sum(p.count(".") for p in parts), sum(not p.startswith(".") for p in parts))


class Doc:
    def __init__(self, path):
        with open(path, encoding="utf-8") as f:
            self.page = Page(f.read())
        self.counter_styles, self.list_rules, self.pseudo = [], [], []
        self.other_counters = False
        for sheet in self.page.sheets:
            for prelude, body in rules_of(sheet):
                if prelude.lower().startswith("@counter-style"):
                    self.counter_styles.append("%s {%s}" % (prelude, body))
                    continue
                if prelude.startswith("@"):
                    raise Unread("an at-rule other than @counter-style")
                decls = declarations(body)
                for selector in (s.strip() for s in prelude.split(",")):
                    pm = re.fullmatch(r"(.*?)::?(before|after|marker)", selector)
                    if pm:
                        content = decls.get("content")
                        if content is not None:
                            c = re.fullmatch(r"counter\(\s*([-\w]+)\s*(?:,\s*(.+?)\s*)?\)", content)
                            if c and pm.group(2) != "marker":
                                self.pseudo.append((pm.group(1).strip(), c.group(1), c.group(2) or "decimal", pm.group(2)))
                            else:
                                self.other_counters = True
                        continue
                    if "list-style-type" in decls or "list-style" in decls:
                        self.list_rules.append((selector, style_of_declarations(decls)))
        self.sheet = " ".join(self.counter_styles)

    def own_style(self, node):
        attr = style_of_declarations(declarations(node.attrs.get("style") or ""))
        if attr:
            return attr
        best = None
        for index, (selector, value) in enumerate(self.list_rules):
            s = matches(node, selector)
            if s is not None and (best is None or (s, index) >= best[0]):
                best = ((s, index), value)
        return best[1] if best else None

    def style_of(self, node):
        while node:
            s = self.own_style(node)
            if s:
                return s
            node = node.parent
        return "decimal"

    def items(self):
        """(value, style, text) of every list item, in order."""
        out = []
        for ol in self.page.root.walk():
            if ol.tag != "ol":
                continue
            if "reversed" in ol.attrs:
                raise Unread("a reversed list")
            if "type" in ol.attrs or any(isinstance(c, Node) and "type" in c.attrs for c in ol.children):
                raise Unread("a presentational type attribute: the cascade's, not counter text's")
            value = int(ol.attrs.get("start") or 1)
            for li in ol.children:
                if not isinstance(li, Node) or li.tag != "li":
                    continue
                if any(isinstance(c, Node) and c.tag in ("ol", "ul") for c in li.children):
                    raise Unread("nested lists")
                value = int(li.attrs.get("value") or value)
                out.append((value, self.style_of(li), li.text().strip()))
                value += 1
        return out

    def counters(self):
        """(value, style, before, after) of every element that shows a counter(): `before` and `after` are the element's own text on each side of it."""
        out = []
        for node in self.page.root.walk():
            if node.tag == "#root":
                continue
            for selector, name, style, pseudo in self.pseudo:
                if matches(node, selector) is not None:
                    decls = declarations(node.attrs.get("style") or "")
                    m = re.fullmatch(r"%s\s+(-?\d+)" % re.escape(name), decls.get("counter-reset", ""))
                    if not m:
                        raise Unread("a counter() whose value is not the element's counter-reset")
                    own = node.text().strip()
                    out.append((int(m.group(1)), style, own if pseudo == "after" else "", own if pseudo == "before" else ""))
        return out

    def literal_lines(self):
        """The literal lines of a reference: the `<bdi>`s, else the `<span>`s, else the `<div>`s that hold no element."""
        for tag in ("bdi", "span"):
            found = [n.text() for n in self.page.root.walk() if n.tag == tag]
            if found:
                return found
        out = []
        for n in self.page.root.walk():
            if n.tag == "div" and all(isinstance(c, str) for c in n.children):
                out.append(n.text())
        return out


def escape(s):
    return s.replace("\\", "\\\\").replace("\t", "\\t").replace("\n", "\\n").replace("\r", "")


def visible(s):
    """What a line shows: a no-break space is how a reference keeps the space of a suffix."""
    return s.replace("\u00a0", " ")


def read(path, rel):
    test = Doc(path)
    if test.page.mismatch:
        raise Unread("a mismatch reference: it says only what the answer is not")
    if not test.page.matches:
        raise Unread("no reference")
    if test.page.script:
        raise Unread("a script test")
    if test.other_counters:
        raise Unread("content that is not one counter()")
    refs = [Doc(os.path.normpath(os.path.join(os.path.dirname(path), h))) for h in test.page.matches]
    out = []
    shown = test.counters()
    if shown:
        answers = []
        for ref in refs:
            lines = ref.literal_lines()
            if len(lines) != len(shown):
                raise Unread("the reference has %d lines for %d counters" % (len(lines), len(shown)))
            answers.append(lines)
        for i, (value, style, before, after) in enumerate(shown):
            lines = [visible(a[i]).strip() for a in answers]
            if not all(l.startswith(before) and l.endswith(after) for l in lines):
                raise Unread("the reference's line does not hold the element's own text")
            out.append(["R", rel, str(value), style, test.sheet] + [l[len(before) : len(l) - len(after)] for l in lines])
        return out
    items = test.items()
    if not items:
        raise Unread("no list item and no counter()")
    ref_items = [r.items() for r in refs]
    if all(ref_items):
        ref, theirs = refs[0], ref_items[0]
        if len(refs) != 1 or len(theirs) != len(items):
            raise Unread("the reference's list has other items")
        for (v, s, tail), (v2, s2, tail2) in zip(items, theirs):
            out.append(["P", rel, str(v), s, test.sheet, str(v2), s2, ref.sheet, tail, tail2])
        return out
    answers = []
    for ref in refs:
        lines = ref.literal_lines()
        if len(lines) != len(items):
            raise Unread("the reference has %d lines for %d list items" % (len(lines), len(items)))
        answers.append(lines)
    columns = any(n.tag in ("bdi", "span") for n in refs[0].page.root.walk())  # the line holds the marker alone
    for i, (value, style, tail) in enumerate(items):
        # a page of the two column kind writes the expected text in the item itself; the other kind's item text follows the marker on the line
        expected = [visible(a[i]) if columns else visible(a[i])[: len(visible(a[i])) - len(tail)] if visible(a[i]).endswith(tail) else visible(a[i]) for a in answers]
        out.append(["M", rel, str(value), style, test.sheet] + expected)
    return out


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    wpt, vectors_path, unread_path = sys.argv[1:]
    base = os.path.join(wpt, DIR)
    pages = []
    for top, dirs, files in os.walk(base):
        dirs.sort()
        for f in sorted(files):
            if f.endswith((".html", ".xht")) and not re.search(r"(-ref|-notref)\.[a-z]+$", f) and "/support" not in top:
                pages.append(os.path.join(top, f))
    vectors, unread = [], []
    for path in sorted(pages):
        rel = os.path.relpath(path, base)
        try:
            vectors.extend(read(path, rel))
        except Unread as e:
            unread.append((rel, str(e)))
    with open(vectors_path, "w", encoding="utf-8") as f:
        for v in vectors:
            f.write("\t".join(escape(x) for x in v) + "\n")
    with open(unread_path, "w", encoding="utf-8") as f:
        for rel, why in unread:
            f.write("%s\t%s\n" % (rel, why))
    print("extract-wpt-counter-text: %d vectors of %d pages; %d pages unread" % (len(vectors), len({v[1] for v in vectors}), len(unread)))


if __name__ == "__main__":
    main()
