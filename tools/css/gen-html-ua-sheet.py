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
"""Extract the CSS of the HTML Standard's Rendering section and write it as src/css/css_html_ua_table.c.

    tools/css/gen-html-ua-sheet.py [--source FILE] [--out FILE] [--check] [--controls] [--list]

The input is `source`, the one file of the whatwg/html repository that holds the Standard, at the commit in tools/css/HTML_COMMIT, with the SHA-256 that tools/css/HTML_SHA256 pins
(tools/css/fetch.sh puts it in third_party/css/html-standard/source). The Rendering section is the part of it from the `rendering` heading to the next level-two heading. Its CSS is
every `<pre><code class="css">` block in it, read the way the Standard's own build reads it: comments dropped, markup inside the block (the `<span>`s that name a definition, links) dropped,
entities decoded.

The Standard does not say "this is the user-agent style sheet": it says, before each block, when the rules in it are expected to apply. The sentence before a block decides its class:

  standard              no condition: the rules of the user-agent origin, in the order of the Standard.
  quirks                "In quirks mode ..." / "... when the Document is in quirks mode".
  iso-8859-8            "When the document's character encoding is ISO-8859-8".
  presentational-hints  "... as presentational hints": the author-level hint origin, not the user agent's.
  widget-state          "... when they are being rendered as a drop-down box / with native, primitive or base appearance": conditioned on a state of the control no selector says.

A block with no `@namespace` (the shadow tree of `details`, whose rules are for `:host`) belongs to no sheet of a document and is left out, and is listed as such. Every class is one
sheet: one `@namespace` rule and then the bodies of its blocks, in the Standard's order. The checks refuse an input that does not hash as pinned, a section that holds a number of
blocks the classification has not been written for, and a block with no class.

--check fails unless the committed table is what this writes. --controls shows each refusal fail on a planted defect. --list prints what was read.

Copyright 2026 by Corey Pennycuff
"""
import argparse
import hashlib
import html
import os
import re
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
SOURCE_DEFAULT = os.path.join(ROOT, "third_party", "css", "html-standard", "source")
OUT_DEFAULT = os.path.join(ROOT, "src", "css", "css_html_ua_table.c")
COMMIT_FILE = os.path.join(HERE, "HTML_COMMIT")
SHA_FILE = os.path.join(HERE, "HTML_SHA256")

NAMESPACE = '@namespace "http://www.w3.org/1999/xhtml";'
SECTION_START = '<h2 split-filename="rendering" id="rendering">'

# The classes, in the order of the enumeration in include/ghoti.io/markup/css/css_html_ua.h (a class that has no block is a defect: the table must be complete).
CLASSES = ["standard", "quirks", "iso-8859-8", "presentational-hints", "widget-state"]
ENUMS = {"standard": "GMARK_CSS_HTML_UA_STANDARD", "quirks": "GMARK_CSS_HTML_UA_QUIRKS", "iso-8859-8": "GMARK_CSS_HTML_UA_ISO_8859_8",
         "presentational-hints": "GMARK_CSS_HTML_UA_PRESENTATIONAL_HINTS", "widget-state": "GMARK_CSS_HTML_UA_WIDGET_STATE"}

# The number of blocks of the pinned section by class, and the one left out. Raising the pin is a deliberate edit of these with the sentences re-read.
EXPECTED = {"standard": 19, "quirks": 5, "iso-8859-8": 1, "presentational-hints": 6, "widget-state": 6, "shadow": 1}

LICENSE = """/*
 * SPDX-License-Identifier: LGPL-3.0-only
 *
 * Copyright (C) 2026 Corey Pennycuff
 *
 * This file is part of Ghoti.io Markup.
 *
 * Ghoti.io Markup is free software: you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * Ghoti.io Markup is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
 * or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
 * License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
"""


class Refusal(Exception):
    pass


def read_pins():
    with open(COMMIT_FILE, encoding="utf-8") as f:
        commit = f.read().strip()
    sums = {}
    with open(SHA_FILE, encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\n")
            if not line.strip() or line.startswith("#"):
                continue
            parts = line.split()
            if len(parts) != 3:
                raise Refusal("HTML_SHA256: a line is not `sha256 name path`: %r" % line)
            sums[parts[1]] = (parts[0], parts[2])
    if "source" not in sums:
        raise Refusal("HTML_SHA256 does not pin `source`")
    return commit, sums["source"][0]


def sentence_before(section, start):
    """The paragraph that says when a block applies: the text between the last heading or block and this one, from its last paragraph. Empty when the block follows a heading."""
    head = section[:start]
    cut = max((m.end() for m in re.finditer(r"</h[1-6]>|</pre>", head)), default=0)
    head = re.sub(r"<!--.*?-->", "", head[cut:], flags=re.S)
    paragraphs = [re.sub(r"<[^>]+>", "", p) for p in re.split(r"</p>|</li>|</ol>|</ul>|</div>|<div[^>]*>|</dl>", head)]
    paragraphs = [" ".join(html.unescape(p).split()) for p in paragraphs]
    paragraphs = [p for p in paragraphs if p]
    return paragraphs[-1] if paragraphs else ""


def classify(css, intro):
    if not css.lstrip().startswith(NAMESPACE):
        return "shadow"
    lower = intro.lower()
    if "presentational hint" in lower:
        return "presentational-hints"
    if "quirks mode" in lower:
        return "quirks"
    if "iso-8859-8" in lower:
        return "iso-8859-8"
    if re.search(r"being rendered (as|with)", lower):
        return "widget-state"
    return "standard"


def clean(block):
    block = re.sub(r"<!--.*?-->", "", block, flags=re.S)
    block = re.sub(r"<[^>]+>", "", block)
    block = html.unescape(block)
    lines = [l.rstrip() for l in block.split("\n")]
    return "\n".join(lines).strip("\n") + "\n"


def extract(text):
    begin = text.find(SECTION_START)
    if begin < 0 or text.find(SECTION_START, begin + 1) >= 0:
        raise Refusal("the Rendering heading is not there exactly once")
    end = text.find("<h2 ", begin + len(SECTION_START))
    if end < 0:
        raise Refusal("no heading follows the Rendering section")
    section = text[begin:end]
    blocks = []
    for m in re.finditer(r'<pre><code class="css"[^>]*>(.*?)</code></pre>', section, re.S):
        css = clean(m.group(1))
        intro = sentence_before(section, m.start())
        line = text[:begin + m.start()].count("\n") + 1
        blocks.append({"line": line, "css": css, "intro": intro, "class": classify(css, intro)})
    counts = {}
    for b in blocks:
        counts[b["class"]] = counts.get(b["class"], 0) + 1
    if counts != EXPECTED:
        raise Refusal("the section has blocks %r, and the classification was written for %r" % (counts, EXPECTED))
    border_rules(blocks)
    return blocks


def border_rules(blocks):
    """The library applies a rule of the presentational hints "only if border is not equivalent to zero" when its selector has `[border]` (src/css/css_rule_index.c): refuse a section where the
    rules the Standard marks so and the rules with that selector are not the same ones."""
    mark = "only if border is not equivalent to zero"
    for b in blocks:
        if b["class"] != "presentational-hints":
            continue
        for m in re.finditer(r"([^{}]+)\{([^{}]*)\}([ \t]*/\*[^*]*\*/)?", b["css"][len(NAMESPACE):]):
            selector = re.sub(r"/\*.*?\*/", "", m.group(1), flags=re.S)
            marked = mark in m.group(2) or mark in (m.group(3) or "")
            asks = ["[border]" in s for s in selector.split(",")]
            if any(asks) != marked or (marked and not all(asks)):
                raise Refusal("line %d: the rules marked %r are not the rules with [border]: %s" % (b["line"], mark, " ".join(selector.split())[:80]))


def sheets(blocks):
    out = {}
    for c in CLASSES:
        bodies = []
        for b in blocks:
            if b["class"] == c:
                body = b["css"]
                if not body.startswith(NAMESPACE):
                    raise Refusal("line %d: a block of class %s does not start with the namespace rule" % (b["line"], c))
                bodies.append(body[len(NAMESPACE):].strip("\n") + "\n")
        out[c] = NAMESPACE + "\n\n" + "\n".join(bodies), len(bodies)
    return out


def carray(text):
    """The bytes of the text as the initializer of a char array, 16 to a line, ending in the terminating NUL: a string literal is limited to 4,095 characters by -pedantic-errors (ISO C99)."""
    data = text.encode("utf-8") + b"\0"
    rows = []
    for i in range(0, len(data), 16):
        rows.append("  " + ", ".join("0x%02x" % c for c in data[i:i + 16]) + ",")
    rows[-1] = rows[-1].rstrip(",")
    return "\n".join(rows)


def render(commit, digest, blocks):
    made = sheets(blocks)
    entries = []
    bodies = []
    for c in CLASSES:
        text, n = made[c]
        name = c.replace("-", "_")
        bodies.append("/* %s: %d blocks, %d bytes */\nstatic const char css_html_ua_%s[] = {\n%s\n};\n" % (ENUMS[c], n, len(text.encode("utf-8")), name, carray(text)))
        entries.append("  {css_html_ua_%s, sizeof css_html_ua_%s - 1, %d}, /* %s */" % (name, name, n, ENUMS[c]))
    return LICENSE + """
/**
 * @file
 *
 * GENERATED by tools/css/gen-html-ua-sheet.py from the Rendering section of the HTML Standard (whatwg/html, `source`, SHA-256 %s). Do not edit.
 *
 * Regenerate with:  tools/css/gen-html-ua-sheet.py
 * Verify with:      make check-css-html-ua
 */

#include "css_html_ua_internal.h"

const char gmark_css_tbl_html_ua_commit[] = "%s";
const char gmark_css_tbl_html_ua_sha256[] = "%s";

%s
const css_html_ua_entry gmark_css_tbl_html_ua[GMARK_CSS_HTML_UA_KIND_COUNT] = {
%s
};
""" % (digest, commit, digest, "\n".join(bodies), "\n".join(entries))


def load(source):
    commit, digest = read_pins()
    with open(source, "rb") as f:
        raw = f.read()
    got = hashlib.sha256(raw).hexdigest()
    if got != digest:
        raise Refusal("%s hashes to %s, pinned %s (tools/css/HTML_SHA256)" % (source, got, digest))
    return commit, digest, raw.decode("utf-8")


def committed_matches(path, table):
    with open(path, encoding="utf-8") as f:
        return f.read() == table


def controls(source):
    commit, digest, text = load(source)
    blocks = extract(text)
    good = render(commit, digest, blocks)
    status = 0

    def expect(what, fn, word):
        nonlocal status
        try:
            fn()
        except Refusal as e:
            if word in str(e):
                print("control %-46s caught" % what)
                return
            print("control %-46s WRONG REASON: %s" % (what, e))
            status = 1
            return
        print("control %-46s NOT caught" % what)
        status = 1

    expect("a border rule with no mark", lambda: extract(text.replace("/* <span>only if border is not equivalent to zero</span> */", "", 1)), "are not the rules with")
    expect("a section with a block more", lambda: extract(text.replace('<h2 split-filename="obsolete"', '<pre><code class="css">@namespace "http://www.w3.org/1999/xhtml";\nb{c:d}</code></pre><h2 split-filename="obsolete"', 1)), "classification was written")
    expect("a section with a block fewer", lambda: extract(text.replace('<pre><code class="css">@namespace "http://www.w3.org/1999/xhtml";\n\nhtml, body', '<pre><code class="x">@namespace "http://www.w3.org/1999/xhtml";\n\nhtml, body', 1)), "classification was written")
    at = text.index(SECTION_START)
    expect("a quirks sentence that no longer says so", lambda: extract(text[:at] + text[at:].replace("<p>In <span>quirks mode</span>, the following rules", "<p>The following rules", 1)), "classification was written")
    expect("no Rendering heading", lambda: extract(text.replace(SECTION_START, "<h2>", 1)), "exactly once")

    def hashed():
        with tempfile.TemporaryDirectory() as d:
            copy = os.path.join(d, "source")
            with open(copy, "wb") as f:
                f.write(text.encode("utf-8")[:-1] + b"!")
            load(copy)
    expect("a source that does not hash as pinned", hashed, "hashes to")

    with tempfile.TemporaryDirectory() as d:
        table = os.path.join(d, "table.c")
        for what, content in (("a table with a changed byte", good.replace("0x61, 0x72, 0x65, 0x61", "0x61, 0x72, 0x65, 0x62", 1)),
                              ("a table with a row of bytes dropped", good.replace("  0x2c, 0x20, 0x62, 0x61, 0x73, 0x65, 0x2c, 0x20, 0x62, 0x61, 0x73, 0x65, 0x66, 0x6f, 0x6e, 0x74,\n", "", 1)),
                              ("an empty table", "")):
            if content == good:
                print("control %-46s NOT built (the planted text is not in the table)" % what)
                status = 1
                continue
            with open(table, "w", encoding="utf-8") as f:
                f.write(content)
            if committed_matches(table, good):
                print("control %-46s NOT caught" % what)
                status = 1
            else:
                print("control %-46s caught" % what)
        with open(table, "w", encoding="utf-8") as f:
            f.write(good)
        if committed_matches(table, good):
            print("control %-46s accepted" % "the table itself")
        else:
            print("control %-46s REFUSED" % "the table itself")
            status = 1
    return status


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--source", default=SOURCE_DEFAULT)
    ap.add_argument("--out", default=OUT_DEFAULT)
    ap.add_argument("--check", action="store_true", help="fail unless the committed table is what this writes")
    ap.add_argument("--controls", action="store_true", help="show each refusal fail on a planted defect")
    ap.add_argument("--list", action="store_true", help="print the blocks read, with the sentence that classed each")
    args = ap.parse_args()
    try:
        commit, digest, text = load(args.source)
        blocks = extract(text)
        table = render(commit, digest, blocks)
    except (Refusal, OSError) as e:
        sys.stderr.write("gen-html-ua-sheet: %s\n" % e)
        return 1
    status = 0
    if args.list:
        for b in blocks:
            print("%7d  %-20s %s" % (b["line"], b["class"], b["intro"][-100:]))
    if args.check:
        if not committed_matches(args.out, table):
            sys.stderr.write("gen-html-ua-sheet: %s is not what tools/css/gen-html-ua-sheet.py writes from the pinned source\n" % args.out)
            status = 1
    elif not args.list:
        with open(args.out, "w", encoding="utf-8") as f:
            f.write(table)
    if args.controls:
        try:
            status |= controls(args.source)
        except Refusal as e:
            sys.stderr.write("gen-html-ua-sheet: controls: %s\n" % e)
            status = 1
    return status


if __name__ == "__main__":
    sys.exit(main())
