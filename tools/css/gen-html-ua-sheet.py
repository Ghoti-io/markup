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

  details-shadow        the block with no `@namespace` whose rules are for `:host`: the styles of the shadow tree of `details`, which belong to that tree and to no sheet of a document. It is a
                        kind of its own, as written, with no namespace rule.

Every other class is one sheet: one `@namespace` rule and then the bodies of its blocks, in the Standard's order. Two things the Standard says about `details` in prose are written from it too,
because no block holds them: the `style` attribute of the second slot of its shadow tree (the `::details-content` pseudo-element), which becomes two rules of the standard sheet after the block of
`details` and `summary` (the declarations of the closed state that the open state also has apply always; the others only without `open`), and the cascade of the default summary (the declarations
of the standard sheet's rules for a bare `summary`, then those of the `:host` rules, closed and open), written as two declaration lists. A sentence that no longer reads as it did is refused. The checks refuse an input that does not hash as pinned, a section that holds a number of
blocks the classification has not been written for, and a block with no class.

One more sheet is not the Standard's: the rules that the pinned CSS drafts state for a user agent's style sheet (GMARK_CSS_HTML_UA_CSS_MODULES). modules_ua_inventory.tsv claims every
line of the drafts that speaks of such a sheet, each with a disposition; the `sheet` rows' code blocks make the text. A line with no row, a row with no line, a block that is gone and a
selector that changed are refused. The sheet ends with MathML Core's appendix "User Agent Stylesheet", the files of user-agent-stylesheet/ it includes put in its place
and its selectors written in the MathML namespace that its default namespace rule names (the sheet has prefixes for three namespaces, so it cannot have that default). Every file the page
includes is classified by its directory or as one of MATHML_NOT_IN_SHEET; an include that is not pinned or not classified, a pin nothing includes, and a rule the prefixing was not written
for are refused. After the appendix come the rules of a MathML link (MATHML_LINK), which no text states.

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
DRAFTS_DEFAULT = os.path.join(ROOT, "third_party", "css", "drafts")
INVENTORY_DEFAULT = os.path.join(HERE, "modules_ua_inventory.tsv")
DRAFT_PINS = ("DRAFTS_SHA256", "HOUDINI_SHA256")
COMMIT_FILE = os.path.join(HERE, "HTML_COMMIT")
SHA_FILE = os.path.join(HERE, "HTML_SHA256")
MATHML_DEFAULT = os.path.join(ROOT, "third_party", "css", "mathml-core", "spec.html")
MATHML_SHA_FILE = os.path.join(HERE, "MATHML_SHA256")

NAMESPACE = '@namespace "http://www.w3.org/1999/xhtml";'
SECTION_START = '<h2 split-filename="rendering" id="rendering">'

# The classes, in the order of the enumeration in include/ghoti.io/markup/css/css_html_ua.h (a class that has no block is a defect: the table must be complete).
CLASSES = ["standard", "quirks", "iso-8859-8", "presentational-hints", "widget-state", "details-shadow"]
ENUMS = {"standard": "GMARK_CSS_HTML_UA_STANDARD", "quirks": "GMARK_CSS_HTML_UA_QUIRKS", "iso-8859-8": "GMARK_CSS_HTML_UA_ISO_8859_8",
         "presentational-hints": "GMARK_CSS_HTML_UA_PRESENTATIONAL_HINTS", "widget-state": "GMARK_CSS_HTML_UA_WIDGET_STATE", "details-shadow": "GMARK_CSS_HTML_UA_DETAILS_SHADOW"}

# The number of blocks of the pinned section by class. Raising the pin is a deliberate edit of these with the sentences re-read.
EXPECTED = {"standard": 19, "quirks": 5, "iso-8859-8": 1, "presentational-hints": 6, "widget-state": 6, "details-shadow": 1}

# ---- the rules the CSS drafts state for a user agent's sheet ----------------------------------------------------------------------------------------------------------------------

MODULES_ENUM = "GMARK_CSS_HTML_UA_CSS_MODULES"
MODULES_NAMESPACES = '@namespace html "http://www.w3.org/1999/xhtml";\n@namespace svg "http://www.w3.org/2000/svg";\n@namespace math "http://www.w3.org/1998/Math/MathML";\n'
DISPOSITIONS = ("sheet", "sheet-table", "sheet-print", "informative", "not-a-rule", "unstated", "open-issue", "in-html-sheet", "predefined-data", "not-implemented", "unvetted")

# A line of a draft that speaks of a user agent's style sheet: the denominator of the inventory.
UA_SHEET_LINE = re.compile(
    r"(?i)(\b(UA|user[- ]agent|browser)(['\u2019]s)?[- ]+(default[- ]+)?(style[- ]?sheet|style rule|style[- ]sheet additions))"
    r"|\b(UA|user[- ]agent)-level[- ]+style[- ]?sheet"
    r"|\bdefault[- ]+(UA[- ]+|user[- ]agent[- ]+)?(style[- ]?sheet|style rules?\b)"
    r"|\bdefault-style\b"
    r"|\b(UA|user[- ]agent)[- ](origin|level)\b[^.]*\brule"
    r"|default UA styl|UA default styl|rule in the <a>UA origin|default styles for custom elements|all stylesheets applied to an|default style sheet\.")

# The selectors a block is written with and the selectors it means: the drafts write the rules for one language without a namespace.
REWRITES = {
    "css-ui-4.bs": (("button, meter, progress, select", "html|button, html|meter, html|progress, html|select"),),
    "css-writing-modes-4.bs": (('@namespace svg "http://www.w3.org/2000/svg";\n', ""),),
    "css-color-adjust-1.bs": (('@namespace "http://www.w3.org/2000/svg";\n', ""),),
    # the last selector list of the draft ends in a comma, which would make it no rule
    "css-ruby-1.bs": (
        ("ruby { display: ruby; }", "html|ruby { display: ruby; }"),
        ("rp   { display: none; }", "html|rp   { display: none; }"),
        ("rbc  { display: ruby-base-container; }", "html|rbc  { display: ruby-base-container; }"),
        ("rtc  { display: ruby-text-container; }", "html|rtc  { display: ruby-text-container; text-indent: 0; }"),
        ("rb   { display: ruby-base; white-space: nowrap; }", "html|rb   { display: ruby-base; white-space: nowrap; }"),
        # The indent of what holds a ruby reaches no annotation (csswg-drafts issue 14144, resolved after the draft), and one departure: `text-justify: ruby`, which
        # turns justification off at spaces, is not there (both spread a Latin annotation at its spaces)
        ("rt   { display: ruby-text; }", "html|rt   { display: ruby-text; text-indent: 0; }"),
        ("\ttext-justify: ruby;             /* See [[CSS-TEXT-4]] */\n", ""),
        ("ruby, rb, rt, rbc, rtc { unicode-bidi: isolate; }", "html|ruby, html|rb, html|rt, html|rbc, html|rtc { unicode-bidi: isolate; }"),
        ("rtc, rt {\n", "html|rtc, html|rt {\n"),
        ("rtc, :not(rtc) > rt {\n", "html|rtc, :not(html|rtc) > html|rt {\n"),
        ("rtc:lang(zh-TW), :not(rtc) > rt:lang(zh-TW),\n", "html|rtc:lang(zh-TW), :not(html|rtc) > html|rt:lang(zh-TW),\n"),
        ("rtc:lang(zh-Hanb), :not(rtc) > rt:lang(zh-Hanb), {", "html|rtc:lang(zh-Hanb), :not(html|rtc) > html|rt:lang(zh-Hanb) {"),
    ),
    # Of Appendix B's typical styling only the emphasis positions by language: the text's value has no `auto`, so these are what puts the marks of Chinese under
    "css-text-decor-4.bs": (
        ("""/* typical styling of HTML */
blink {
  text-decoration-line: blink;
}
s, strike, del {
  text-decoration: line-through;
}
u, ins, :link, :visited {
  text-decoration: underline;
}
abbr[title], acronym[title] {
  text-decoration: dotted underline;
}

/* disable inheritance of text-emphasis marks to ruby text:
  emphasis marks should only apply to base text */
rt { text-emphasis: none; }

""", ""),
        ("""
/* set language-appropriate default underline position */
:root:lang(ja), [lang|=ja],
:root:lang(mn), [lang|=mn],
:root:lang(ko), [lang|=ko] { text-underline-position: right; }
:root:lang(zh), [lang|=zh] { text-underline-position: left;  }
/* auto is chosen (implied) above instead of under
   due to content-compatibility concerns */
""", ""),
    ),
    "css-text-4.bs": (
        ("option { text-align: match-parent; }", "html|option { text-align: match-parent; }"),
        # `white-space` computes to what the author says in both browsers, `break-spaces` has its effect, and only what is laid out keeps the spaces
        ("textarea { white-space-collapse: preserve !important; }", ""),
        ("pre, code, kbd, samp, tt, listing, xmp, plaintext { text-spacing: none; }",
         "html|pre, html|code, html|kbd, html|samp, html|tt, html|listing, html|xmp, html|plaintext { text-spacing: none; }"),
        ("pre { hanging-punctuation: none; }", "html|pre { hanging-punctuation: none; }"),
    ),
    "css-transforms-1.bs": (("*:not(svg), *:not(foreignObject) > svg", "svg|*:not(svg|svg), svg|*:not(svg|foreignObject) > svg|svg"),),
}


# The one rule of a block that is in the sheet, and only while printing (the disposition `sheet-print`): the rule as the draft writes it and as the sheet has it.
PRINT_RULES = {
    "css-tables-3.bs": ("thead, tfoot { break-inside: avoid }", "@media print {\n  html|thead, html|tfoot { break-inside: avoid }\n}\n"),
}


def print_rule(name, css):
    """The rule of PRINT_RULES out of the block that holds it once."""
    if name not in PRINT_RULES:
        raise Refusal("%s: no rule for print is named (PRINT_RULES)" % name)
    written, meant = PRINT_RULES[name]
    if css.split("\n").count(written) != 1:
        raise Refusal("%s: the rule %r is not in the block once as it was read" % (name, written))
    return meant


def draft_pins():
    pins = {}
    for name in DRAFT_PINS:
        with open(os.path.join(HERE, name), encoding="utf-8") as f:
            for line in f:
                if not line.strip() or line.startswith("#"):
                    continue
                digest, kept, _ = line.split()
                pins[kept] = digest
    return pins


def load_drafts(directory):
    """name -> text of every pinned draft, each hashing as pinned."""
    out = {}
    for name, digest in sorted(draft_pins().items()):
        if not name.endswith(".bs"):
            continue
        with open(os.path.join(directory, name), "rb") as f:
            raw = f.read()
        got = hashlib.sha256(raw).hexdigest()
        if got != digest:
            raise Refusal("%s hashes to %s, pinned %s (tools/css/DRAFTS_SHA256)" % (name, got, digest))
        out[name] = raw.decode("utf-8")
    return out


def read_inventory(path):
    rows = []
    with open(path, encoding="utf-8") as f:
        for number, line in enumerate(f, 1):
            line = line.rstrip("\n")
            if not line or line.startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) != 4 or parts[2] not in DISPOSITIONS:
                raise Refusal("inventory line %d: not `draft anchor disposition note` with a disposition of %s" % (number, ", ".join(DISPOSITIONS)))
            rows.append({"draft": parts[0], "anchor": parts[1], "disposition": parts[2], "note": parts[3]})
    return rows


def block_after(name, text, at):
    """The CSS of the first code block after offset `at`."""
    m = re.compile(r"<pre\b[^>]*>(.*?)</pre>|^[ \t]*```css\n(.*?)^[ \t]*```", re.S | re.M).search(text, at)
    if not m or text.count("\n", at, m.start()) > 12:
        raise Refusal("%s: no code block follows the sentence of a rule" % name)
    css = re.sub(r"<!--.*?-->", "", m.group(1) or m.group(2), flags=re.S)
    css = html.unescape(re.sub(r"</?(code|span|a)\b[^>]*>", "", css))
    lines = [l.rstrip() for l in css.split("\n")]
    while lines and not lines[0]:
        lines.pop(0)
    while lines and not lines[-1]:
        lines.pop()
    indent = min(len(l) - len(l.lstrip()) for l in lines if l)
    out = []
    for l in lines:
        l = l[indent:]
        if l or (out and out[-1]):
            out.append(l)
    css = "\n".join(out) + "\n"
    if "{" not in css:
        raise Refusal("%s: the block after the sentence of a rule has no rule" % name)
    return css


# The page-margin boxes of css-page-3, in the order of its Table 2 ("Default values for Page-Margin Boxes").
MARGIN_BOXES = ("top-left-corner", "top-left", "top-center", "top-right", "top-right-corner", "left-top", "left-middle", "left-bottom", "right-top", "right-middle", "right-bottom",
                "bottom-left-corner", "bottom-left", "bottom-center", "bottom-right", "bottom-right-corner")


def table_after(name, text, at):
    """The rules of the table that follows offset `at`: css-page-3's Table 2, whose rows give each page-margin box the value of each property its head names. "user agents must behave as
    though the values in the following table were established by rules in the UA default style sheet", so they are written as one `@page` rule with a margin rule for each box."""
    m = re.compile(r"<table\b[^>]*>(.*?)</table>", re.S).search(text, at)
    if not m or text.count("\n", at, m.start()) > 12:
        raise Refusal("%s: no table follows the sentence of a rule" % name)
    body = m.group(1)
    cell = lambda s: " ".join(html.unescape(re.sub(r"<[^>]+>", "", s)).split())
    head = re.search(r"<thead>(.*?)<tbody>", body, re.S)
    if not head:
        raise Refusal("%s: the table after the sentence of a rule has no head" % name)
    columns = [cell(c) for c in re.split(r"<th\b[^>]*>", head.group(1))[1:]]
    if len(columns) < 2 or columns[0] != "Page-margin box" or not all(re.fullmatch(r"'[a-z-]+'", c) for c in columns[1:]):
        raise Refusal("%s: the head of the margin table is not a box and properties: %r" % (name, columns))
    rows = []
    for tr in re.split(r"<tr\b[^>]*>", body[head.end():])[1:]:
        cells = [cell(c) for c in re.split(r"<td\b[^>]*>", tr)[1:]]
        if len(cells) != len(columns) or not all(re.fullmatch(r"[a-z-]+", c) for c in cells):
            raise Refusal("%s: a row of the margin table is not a box and a keyword for each property: %r" % (name, cells))
        rows.append(cells)
    if tuple(r[0] for r in rows) != MARGIN_BOXES:
        raise Refusal("%s: the rows of the margin table are not the sixteen page-margin boxes in order" % name)
    out = ["@page {"]
    for r in rows:
        out.append("  @%s { %s }" % (r[0], " ".join("%s: %s;" % (p.strip("'"), v) for p, v in zip(columns[1:], r[1:]))))
    out.append("}")
    return "\n".join(out) + "\n"


class MathML:
    """The pinned MathML Core: the text of spec.html and of each file of user-agent-stylesheet/ that it includes, by its path in the repository."""

    def __init__(self, spec, includes):
        self.spec = spec
        self.includes = includes


def mathml_manifest():
    """[(hash, name, path)] of tools/css/MATHML_SHA256, spec.html first."""
    rows = []
    with open(MATHML_SHA_FILE, encoding="utf-8") as f:
        for line in f:
            if line.strip() and not line.startswith("#"):
                rows.append(tuple(line.split()))
    if not rows or rows[0][2] != "spec.html" or any(len(r) != 3 for r in rows):
        raise Refusal("tools/css/MATHML_SHA256 is not spec.html and then the files it includes, three columns each")
    return rows


def load_mathml(path):
    """The pinned MathML Core, every file hashing as pinned (tools/css/MATHML_SHA256): `path` is spec.html and the files it includes are beside it."""
    here = os.path.dirname(path)
    texts = {}
    for pinned, name, repo_path in mathml_manifest():
        copy = path if repo_path == "spec.html" else os.path.join(here, name)
        if not os.path.isfile(copy):
            raise Refusal("%s is not there: the pinned MathML Core is spec.html and the style sheets it includes. Fetch them:  tools/css/fetch.sh" % copy)
        with open(copy, "rb") as f:
            raw = f.read()
        got = hashlib.sha256(raw).hexdigest()
        if got != pinned:
            raise Refusal("%s hashes to %s, pinned %s (tools/css/MATHML_SHA256)" % (copy, got, pinned))
        texts[repo_path] = raw.decode("utf-8")
    spec = texts.pop("spec.html")
    return MathML(spec, texts)


# MathML Core's style sheet is its appendix "User Agent Stylesheet": one `<pre class="css">` with a default namespace rule and the files of user-agent-stylesheet/ included in it in
# order. The page includes other files too, each for what its directory holds; an include of user-agent-stylesheet/ that the appendix does not include is classified here, by its
# path, and anything else is refused.
MATHML_APPENDIX = '<section class="appendix normative" id="user-agent-stylesheet">'
MATHML_NAMESPACE = "@namespace url(http://www.w3.org/1998/Math/MathML);"
MATHML_SHEET_DIR = "user-agent-stylesheet/"
MATHML_OTHER_INCLUDES = {
    "examples/": "an example of markup",
    "webidl/": "an IDL fragment",
    "tables/": "a table of data that layout and text rendering read (the operator dictionary, the italic mappings of text-transform: math-auto), no style rule",
}
MATHML_NOT_IN_SHEET = {
    "user-agent-stylesheet/ms-legacy.css": "the section on <ms>: rules \"one can add\" to legacy documents for the lquote and rquote attributes, which are no longer supported; an author's, not the user agent's",
}


def mathml_prefix(selector):
    """The selector list with the namespace that the appendix's default namespace rule gives it written out: `math|` before each type and universal selector at the top level and `math|*`
    before a compound that has neither. Inside a functional pseudo-class nothing changes (Selectors 4: the default namespace does not affect the subject of a selector inside :not())."""
    out = []
    depth = 0
    quote = None
    at_start = True
    for ch in selector:
        if ch in "|\\":
            raise Refusal("MathML Core: a selector of the appendix has a namespace or an escape, which the prefixing was not written for: %r" % selector)
        if quote:
            out.append(ch)
            if ch == quote:
                quote = None
            continue
        if depth == 0 and ch in " \t\n>+~,":
            out.append(ch)
            at_start = True
            continue
        if at_start and depth == 0:
            out.append("math|" if (ch.isalpha() or ch in "*_-") else "math|*")
            at_start = False
        if ch in "\"'":
            quote = ch
        elif ch in "([":
            depth += 1
        elif ch in ")]":
            depth -= 1
            if depth < 0:
                raise Refusal("MathML Core: a selector of the appendix does not balance: %r" % selector)
        out.append(ch)
    if depth or quote:
        raise Refusal("MathML Core: a selector of the appendix does not balance: %r" % selector)
    return "".join(out)


# MathML Core's `a` with an `href` is a hyperlink, and neither its appendix nor the Standard, whose sheet is for HTML elements, says what a user agent's sheet gives it. These are
# the Standard's colors of a link and its pointer, without its underline, as Firefox 162 draws one; Chromium 159 has no MathML links.
MATHML_LINK = """/* the links of MathML Core: the colors and the cursor of the Standard's links */
math|a:link {
  color: LinkText;
}
math|a:visited {
  color: VisitedText;
}
math|a:link:active, math|a:visited:active {
  color: ActiveText;
}
math|a:link, math|a:visited {
  cursor: pointer;
}
"""


def mathml_rules(m):
    """The appendix "User Agent Stylesheet" of MathML Core with its includes in place and its selectors in the MathML namespace (the modules sheet has prefixes for three namespaces and so no
    default one)."""
    spec = m.spec
    if spec.count(MATHML_APPENDIX) != 1:
        raise Refusal("MathML Core: the appendix \"User Agent Stylesheet\" is not there exactly once")
    at = spec.index(MATHML_APPENDIX)
    section_end = spec.find("</section>", at)
    pre = re.search(r'<pre class="css">(.*?)</pre>', spec[at:section_end], re.S)
    if not pre:
        raise Refusal("MathML Core: the appendix \"User Agent Stylesheet\" holds no <pre class=\"css\">")
    appendix = pre.group(1)
    in_appendix = re.findall(r'<span data-include-replace="true" data-include="([^"]+)"></span>', appendix)
    if not in_appendix or len(set(in_appendix)) != len(in_appendix):
        raise Refusal("MathML Core: the appendix includes no file, or one twice")
    for path in re.findall(r'data-include="([^"]+)"', spec):
        if path.startswith(MATHML_SHEET_DIR):
            if path not in m.includes:
                raise Refusal("MathML Core includes %s, which tools/css/MATHML_SHA256 does not pin" % path)
            if path not in in_appendix and path not in MATHML_NOT_IN_SHEET:
                raise Refusal("MathML Core includes %s outside its appendix and it is not classified (MATHML_NOT_IN_SHEET)" % path)
            if path in in_appendix and path in MATHML_NOT_IN_SHEET:
                raise Refusal("MathML Core's appendix includes %s, which is classified as not of the sheet" % path)
        elif not any(path.startswith(d) for d in MATHML_OTHER_INCLUDES):
            raise Refusal("MathML Core includes %s, in a directory that is not classified (MATHML_OTHER_INCLUDES)" % path)
    included = set(re.findall(r'data-include="([^"]+)"', spec))
    for path in m.includes:
        if path not in included:
            raise Refusal("tools/css/MATHML_SHA256 pins %s, which MathML Core does not include" % path)

    def include(match):
        text = m.includes[match.group(1)]
        return text if text.endswith("\n") else text + "\n"
    css = re.sub(r'<span data-include-replace="true" data-include="([^"]+)"></span>', include, appendix)
    if re.search(r"<[a-zA-Z/!]", css):
        raise Refusal("MathML Core: the appendix holds markup that is not an include")
    css = html.unescape(css).strip("\n") + "\n"
    if not css.startswith(MATHML_NAMESPACE + "\n") or css.count("@") != 1:
        raise Refusal("MathML Core: the appendix is not its default namespace rule and then style rules")
    css = css[len(MATHML_NAMESPACE) + 1:].lstrip("\n")
    out = []
    i = 0
    while i < len(css):
        if css.startswith("/*", i):
            j = css.index("*/", i) + 2
            out.append(css[i:j])
            i = j
        elif css[i].isspace():
            out.append(css[i])
            i += 1
        else:
            j = css.find("{", i)
            k = css.find("}", j)
            if j < 0 or k < 0 or "{" in css[j + 1:k] or "/*" in css[i:j]:
                raise Refusal("MathML Core: the appendix has a rule that is not a selector and a block: %r" % css[i:i + 60])
            out.append(mathml_prefix(css[i:j].rstrip()) + " " + css[j:k + 1])
            i = k + 1
    return ("/* mathml-core: the appendix User Agent Stylesheet, its includes in place, its selectors in the MathML namespace that its default namespace rule names */\n" + "".join(out).strip("\n") + "\n\n" + MATHML_LINK)


# The parts of a footnote (css-gcpm-3, which is not among the pinned drafts). "By default, the content of this pseudo-element is the value of the footnote counter, styled as a
# superscripted number", with the rule here as its example; of the marker "the default style should include list-style-position: inside", and its two examples put a period
# and a space after the number, one of them in a `::after` that no selector grammar allows there.
GCPM_FOOTNOTES = """/* css-gcpm-3: the call and the marker of a footnote */
::footnote-call {
  content: counter(footnote);
  vertical-align: baseline;
  font-size: 100%;
  line-height: inherit;
  font-variant-position: super;
}
::footnote-marker {
  content: counter(footnote) ". ";
  list-style-position: inside;
}
"""


# A scroll marker (css-overflow-5): "These pseudo-elements are fully styleable pseudo-elements and have a default style like the HTML <a> element." The draft gives no rule, so
# it is the Rendering section's for a link that has not been visited, written out: of a `::scroll-marker` and of a column's, which that selector alone does not match.
OVERFLOW_SCROLL_MARKERS = """/* css-overflow-5: a scroll marker's default style is a link's */
::scroll-marker, ::column::scroll-marker {
  color: LinkText;
  text-decoration: underline;
  cursor: pointer;
}
"""


# A scroll button (css-overflow-5): "They are styled like buttons", and an issue of the draft says the user-agent sheet needs to style them identically to the
# `button` element. The declarations are the ones the Rendering section's "Form controls" rules give `button`.
OVERFLOW_SCROLL_BUTTONS = """/* css-overflow-5: a scroll button is styled like a button */
::scroll-button(*) {
  letter-spacing: initial;
  word-spacing: initial;
  line-height: initial;
  text-transform: initial;
  text-indent: initial;
  text-shadow: initial;
  appearance: auto;
  text-align: center;
  display: inline-block;
  box-sizing: border-box;
  align-content: center;
}
"""


# SVG 2, 6.8, "User agent style sheet": "must be applied in all SVG user agents". The section is not among the pinned drafts, so the rule is written out; its other rules are
# CSS Transforms' and the writing modes' (above) or are about what layout does not draw.
SVG2_OVERFLOW = """/* svg2: the user agent style sheet's overflow */
svg|svg:not(:root), svg|image, svg|marker, svg|pattern, svg|symbol {
  overflow: hidden;
}
"""


def modules_sheet(drafts, rows, mathml=None):
    """(the text of the sheet, the number of its blocks, the number of found lines)."""
    claimed = [0] * len(rows)
    found = 0
    for name, text in sorted(drafts.items()):
        for number, line in enumerate(text.split("\n"), 1):
            if not UA_SHEET_LINE.search(line):
                continue
            found += 1
            squeezed = " ".join(line.split())
            by = [i for i, r in enumerate(rows) if r["draft"] == name and r["anchor"] in squeezed]
            if len(by) != 1:
                raise Refusal("%s line %d speaks of a user-agent style sheet and %d rows of the inventory claim it, not one: %s" % (name, number, len(by), squeezed[:90]))
            claimed[by[0]] += 1
    for r, n in zip(rows, claimed):
        if not n:
            raise Refusal("a row of the inventory claims no line: %s %r" % (r["draft"], r["anchor"]))
    bodies = []
    for r, n in zip(rows, claimed):
        if r["disposition"] not in ("sheet", "sheet-table", "sheet-print"):
            continue
        if n != 1:
            raise Refusal("the anchor of a rule is not one line: %s %r" % (r["draft"], r["anchor"]))
        text = drafts[r["draft"]]
        lines = text.split("\n")
        index = next(i for i, l in enumerate(lines) if r["anchor"] in " ".join(l.split()))
        after = len("\n".join(lines[:index + 1]))
        css = table_after(r["draft"], text, after) if r["disposition"] == "sheet-table" else block_after(r["draft"], text, after)
        if r["disposition"] == "sheet-print":
            css = print_rule(r["draft"], css)
        for written, meant in REWRITES.get(r["draft"], ()):
            if css.count(written) != 1:
                raise Refusal("%s: the selector %r is not in the block as it was read" % (r["draft"], written))
            css = css.replace(written, meant).lstrip("\n")
        bodies.append("/* %s: %s */\n%s" % (r["draft"][:-3], r["note"], css))
    bodies.append(GCPM_FOOTNOTES)
    bodies.append(OVERFLOW_SCROLL_MARKERS)
    bodies.append(OVERFLOW_SCROLL_BUTTONS)
    bodies.append(SVG2_OVERFLOW)
    if mathml is not None:
        bodies.append(mathml_rules(mathml))
    return MODULES_NAMESPACES + "\n" + "\n".join(bodies), len(bodies), found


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
        if css.lstrip().startswith(":host"):
            return "details-shadow"
        raise Refusal("a block with no namespace rule is not the shadow tree's: %r" % css[:60])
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


def plain(text):
    """The words of the Rendering section: comments and markup dropped, entities decoded, white space collapsed."""
    begin = text.find(SECTION_START)
    end = text.find("<h2 ", begin + len(SECTION_START))
    words = re.sub(r"<!--.*?-->", "", text[begin:end], flags=re.S)
    words = re.sub(r"<[^>]+>", "", words)
    return " ".join(html.unescape(words).split())


def declarations(body):
    """The declarations of a rule body, one `name: value` each, comments dropped."""
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
    return [" ".join(d.split()) for d in body.split(";") if d.strip()]


def rules_of(css):
    """(selectors, declarations) of each innermost rule of a block."""
    css = re.sub(r"/\*.*?\*/", "", css, flags=re.S)
    if css.lstrip().startswith(NAMESPACE):
        css = css.lstrip()[len(NAMESPACE):]
    return [([" ".join(x.split()) for x in m.group(1).split(",")], declarations(m.group(2))) for m in re.finditer(r"([^{}]+)\{([^{}]*)\}", css)]


def details_content_rules(text):
    """The rules the style attribute the Standard gives the `::details-content` slot in prose amounts to."""
    words = plain(text)
    closed = re.search(r'This element is expected to have its style attribute set to "([^"]*)" when the details element does not have an open attribute\.', words)
    opened = re.search(r'When it does have the open attribute, the style attribute is expected to be set to "([^"]*)"\.', words)
    if not closed or not opened:
        raise Refusal("the prose about the style attribute of the details content slot is not as it was read")
    closed, opened = declarations(closed.group(1)), declarations(opened.group(1))
    if not set(opened) <= set(closed):
        raise Refusal("the open style of the details content slot has a declaration the closed one lacks")
    only = [d for d in closed if d not in opened]
    if not opened or not only:
        raise Refusal("the two styles of the details content slot do not differ as they did")
    return ("/* the style attribute of the second slot of the shadow tree, which the Standard states in prose */\n"
            "details::details-content { %s; }\n"
            "details:not([open])::details-content { %s; }\n" % ("; ".join(opened), "; ".join(only)))


def default_summary(blocks):
    """The cascade of the default summary (a `summary` with no attributes in the shadow tree of `details`), closed and open, as declaration lists."""
    ua = [d for b in blocks if b["class"] == "standard" for selectors, ds in rules_of(b["css"]) if "summary" in selectors for d in ds]
    host, opened = [], []
    for b in blocks:
        if b["class"] != "details-shadow":
            continue
        for selectors, ds in rules_of(b["css"]):
            if selectors == [":host summary"]:
                host += ds
            elif selectors == [":host([open]) summary"]:
                opened += ds
            else:
                raise Refusal("line %d: a rule of the shadow tree of details is not one of the two read: %r" % (b["line"], selectors))
    if not ua or not host or not opened:
        raise Refusal("the declarations of the default summary are not where they were read")
    closed = ua + host
    return "; ".join(closed), "; ".join(closed + opened)


# The user-agent rules the Standard states in prose that no selector can say: the library applies them as declarations of its own (src/css/css_html_ua.c), so the sentences they were written from
# are checked here. The elements with default margins are read from the sentence that lists them.
MARGIN_LIST = "The elements with default margins are the following elements: "
CONDITIONAL_SENTENCES = (
    "User agents are expected to have a rule in their user agent style sheet that matches th elements that have a parent node whose computed value for the 'text-align' property is its initial value, "
    "whose declaration block consists of just a single declaration that sets the 'text-align' property to the value 'center'.",
    "A node is substantial if it is a text node that is not inter-element whitespace, or if it is an element node.",
    "A node is blank if it is an element that contains no substantial nodes.",
    "In quirks mode, any element with default margins that is the child of a body, td, or th element and has no substantial previous siblings is expected to have a user-agent level style sheet "
    "rule that sets its 'margin-block-start' property to zero.",
    "In quirks mode, any element with default margins that is the child of a body, td, or th element, has no substantial previous siblings, and is blank, is expected to have a user-agent level "
    "style sheet rule that sets its 'margin-block-end' property to zero also.",
    "In quirks mode, any element with default margins that is the child of a td or th element, has no substantial following siblings, and is blank, is expected to have a user-agent level style "
    "sheet rule that sets its 'margin-block-start' property to zero.",
    "In quirks mode, any p element that is the child of a td or th element and has no substantial following siblings, is expected to have a user-agent level style sheet rule that sets its "
    "'margin-block-end' property to zero.",
)
TEXT_STATE_SENTENCE = ("When an input element's dir attribute is in the auto state and its type attribute is in the Text state, then the user agent is expected to act as if it had a "
                       "user-agent-level style sheet rule setting the 'unicode-bidi' property to 'plaintext'.")


def default_margin_elements(text):
    words = plain(text)
    for sentence in CONDITIONAL_SENTENCES:
        if words.count(sentence) != 1:
            raise Refusal("a sentence the conditional rules were written from is not there as it was read: %s" % sentence[:90])
    listed = re.search(re.escape(MARGIN_LIST) + r"([a-z0-9, ]+)\.", words)
    if not listed:
        raise Refusal("the list of the elements with default margins is not as it was read")
    return [n.strip() for n in listed.group(1).split(",")]


def input_text_state_rule(text):
    """The rule for an `input` in the Text state with `dir=auto`, which is every `type` that is no keyword of another state (a missing or unknown value is the Text state)."""
    if plain(text).count(TEXT_STATE_SENTENCE) != 1:
        raise Refusal("the sentence about the unicode-bidi of an input in the Text state is not there as it was read")
    table = re.search(r'<table id="attr-input-type-keywords">.*?</table>', text, flags=re.S)
    keywords = re.findall(r'data-x="attr-input-type-[a-z-]+-keyword">([a-z-]+)</code>', table.group(0)) if table else []
    if len(keywords) != len(set(keywords)) or "text" not in keywords or len(keywords) < 20:
        raise Refusal("the table of the input type keywords is not as it was read")
    others = ", ".join("[type=%s i]" % k for k in keywords if k != "text")
    return ("/* the prose rule for input elements whose type attribute is in the Text state */\n"
            "input[dir=auto i]:not(%s) {\n  unicode-bidi: plaintext;\n}\n" % others)


BLACK_BORDERS = re.compile(r"table\[rules=none i\][^{}]*\{\s*border-color: black;\s*\}\n*")


def without_black_borders(css):
    """The sheet without the rule that makes the borders of a table with `rules` or `frame`, and of its cells, black: both browsers draw them in the text's color."""
    css, count = BLACK_BORDERS.subn("", css)
    if count != 1:
        raise Refusal("the rule of black borders is there %d times and not once" % count)
    return css


SUB_SUP = ("sub, sup { line-height: normal; font-size: smaller; }", "sub, sup { font-size: smaller; }")


def without_sub_sup_line_height(css):
    """The sheet without the `line-height: normal` of `sub` and `sup`: in both browsers they inherit the line height of the text around them."""
    written, meant = SUB_SUP
    if css.split("\n").count(written) != 1:
        raise Refusal("the rule of sub and sup is not there once as it was read: %r" % written)
    return css.replace(written, meant)


def sheets(blocks, content_rules, text_state_rule):
    out = {}
    for c in CLASSES:
        bodies = []
        placed = 0
        bidi = 0
        for b in blocks:
            if b["class"] == c:
                body = b["css"]
                if c == "details-shadow":
                    bodies.append(body)
                    continue
                if not body.startswith(NAMESPACE):
                    raise Refusal("line %d: a block of class %s does not start with the namespace rule" % (b["line"], c))
                body = body[len(NAMESPACE):].strip("\n") + "\n"
                if c == "standard" and "details > summary:first-of-type" in body:
                    body += content_rules
                    placed += 1
                if c == "standard" and "input[dir=auto i]:is(" in body:
                    body += text_state_rule
                    bidi += 1
                bodies.append(body)
        if c == "standard" and placed != 1:
            raise Refusal("the block of details and summary is not there exactly once, so the rules of ::details-content have no place")
        if c == "standard" and bidi != 1:
            raise Refusal("the block of bidirectional text is not there exactly once, so the rule of the Text state has no place")
        if c == "details-shadow":
            out[c] = "\n".join(bodies), len(bodies)
        else:
            out[c] = NAMESPACE + "\n\n" + "\n".join(bodies), len(bodies)
    out["standard"] = without_sub_sup_line_height(without_black_borders(out["standard"][0])), out["standard"][1]
    return out


def carray(text):
    """The bytes of the text as the initializer of a char array, 16 to a line, ending in the terminating NUL: a string literal is limited to 4,095 characters by -pedantic-errors (ISO C99)."""
    data = text.encode("utf-8") + b"\0"
    rows = []
    for i in range(0, len(data), 16):
        rows.append("  " + ", ".join("0x%02x" % c for c in data[i:i + 16]) + ",")
    rows[-1] = rows[-1].rstrip(",")
    return "\n".join(rows)


def render(commit, digest, blocks, text, modules=None):
    if modules is None:
        modules = modules_sheet(load_drafts(DRAFTS_DEFAULT), read_inventory(INVENTORY_DEFAULT), load_mathml(MATHML_DEFAULT))
    made = sheets(blocks, details_content_rules(text), input_text_state_rule(text))
    margins = default_margin_elements(text)
    summaries = default_summary(blocks)
    entries = []
    bodies = []
    for c in CLASSES:
        text, n = made[c]
        name = c.replace("-", "_")
        bodies.append("/* %s: %d blocks, %d bytes */\nstatic const char css_html_ua_%s[] = {\n%s\n};\n" % (ENUMS[c], n, len(text.encode("utf-8")), name, carray(text)))
        entries.append("  {css_html_ua_%s, sizeof css_html_ua_%s - 1, %d}, /* %s */" % (name, name, n, ENUMS[c]))
    body, n, _ = modules
    bodies.append("/* %s: %d blocks of the CSS drafts, %d bytes */\nstatic const char css_html_ua_css_modules[] = {\n%s\n};\n" % (MODULES_ENUM, n, len(body.encode("utf-8")), carray(body)))
    entries.append("  {css_html_ua_css_modules, sizeof css_html_ua_css_modules - 1, %d}, /* %s */" % (n, MODULES_ENUM))
    for name, value in zip(("closed", "open"), summaries):
        bodies.append("/* the cascade of the default summary of details, %s */\nstatic const char css_html_ua_default_summary_%s_text[] = {\n%s\n};\n" % (name, name, carray(value)))
    return LICENSE + """
/**
 * @file
 *
 * GENERATED by tools/css/gen-html-ua-sheet.py from the Rendering section of the HTML Standard (whatwg/html, `source`, SHA-256 %s) and,
 * for GMARK_CSS_HTML_UA_CSS_MODULES, from the pinned CSS drafts that tools/css/modules_ua_inventory.tsv names and the pinned MathML Core. Do not edit.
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

const css_html_ua_summary gmark_css_tbl_html_default_summary[2] = {
  {css_html_ua_default_summary_closed_text, sizeof css_html_ua_default_summary_closed_text - 1},
  {css_html_ua_default_summary_open_text, sizeof css_html_ua_default_summary_open_text - 1}
};

/* the elements with default margins of the margin collapsing quirks */
const char * const gmark_css_tbl_html_default_margin_elements[] = {
%s,
  NULL
};
""" % (digest, commit, digest, "\n".join(bodies), "\n".join(entries), ",\n".join('  "%s"' % n for n in margins))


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
    good = render(commit, digest, blocks, text)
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
    expect("a prose style of the content slot that changed", lambda: render(commit, digest, blocks, text.replace("display: block; content-visibility: hidden;</code>", "display: block;</code>", 1)), "do not differ")
    expect("a prose sentence about the content slot gone", lambda: render(commit, digest, blocks, text.replace("When it does have the <code data-x=\"attr-details-open\">open</code> attribute, the", "The", 1)), "not as it was read")
    expect("a shadow rule that is not one of the two", lambda: render(commit, digest, extract(text.replace(":host([open]) summary {", ":host([open]) p {", 1)), text), "not one of the two")
    expect("a margin quirk sentence that changed", lambda: render(commit, digest, blocks, text.replace("'margin-block-end'</span> property to zero also", "'margin-block-end'</span> property to nothing also", 1)), "conditional rules were written from")
    expect("a th centering sentence that changed", lambda: render(commit, digest, blocks, text.replace("matches <code>th</code> elements that have a parent", "matches <code>td</code> elements that have a parent", 1)), "conditional rules were written from")
    expect("a Text state sentence that changed", lambda: render(commit, digest, blocks, text.replace("property to 'plaintext'.</p>", "property to 'isolate'.</p>", 1)), "Text state is not there")
    expect("a table of input keywords gone", lambda: render(commit, digest, blocks, text.replace('<table id="attr-input-type-keywords">', "<table>", 1)), "input type keywords")
    expect("a rule of sub and sup that changed", lambda: render(commit, digest, extract(text.replace("sub, sup { line-height: normal;", "sub, sup { line-height: 1;", 1)), text), "sub and sup")
    expect("a rule of black borders that changed", lambda: render(commit, digest, extract(text.replace("border-color: black;", "border-color: gray;", 1)), text), "black borders")
    expect("no Rendering heading", lambda: extract(text.replace(SECTION_START, "<h2>", 1)), "exactly once")

    def hashed():
        with tempfile.TemporaryDirectory() as d:
            copy = os.path.join(d, "source")
            with open(copy, "wb") as f:
                f.write(text.encode("utf-8")[:-1] + b"!")
            load(copy)
    expect("a source that does not hash as pinned", hashed, "hashes to")

    drafts = load_drafts(DRAFTS_DEFAULT)
    rows = read_inventory(INVENTORY_DEFAULT)
    mathml = load_mathml(MATHML_DEFAULT)

    def appendix(old, new, includes=None):
        if old not in mathml.spec:
            raise Refusal("control not built: %r is not in MathML Core" % old)
        return mathml_rules(MathML(mathml.spec.replace(old, new, 1), dict(mathml.includes, **(includes or {}))))

    def include(path, old, new):
        if old not in mathml.includes[path]:
            raise Refusal("control not built: %r is not in %s" % (old, path))
        return mathml_rules(MathML(mathml.spec, dict(mathml.includes, **{path: mathml.includes[path].replace(old, new, 1)})))
    ms_legacy = '<pre class="css" data-include="user-agent-stylesheet/ms-legacy.css"></pre>'
    first = '<span data-include-replace="true" data-include="user-agent-stylesheet/universal.css"></span>'
    expect("a MathML appendix that is gone", lambda: appendix(MATHML_APPENDIX, '<section class="appendix" id="user-agent-stylesheet">'), "not there exactly once")
    expect("a MathML appendix with no default namespace", lambda: appendix(MATHML_NAMESPACE + "\n", ""), "default namespace rule")
    expect("a MathML appendix that includes a file unpinned", lambda: appendix(first, first + first.replace("universal.css", "mglyph.css")), "does not pin")
    expect("a MathML appendix that includes a file twice", lambda: appendix(first, first + first), "one twice")
    mfrac = first.replace("universal.css", "mfrac.css")
    expect("a MathML appendix that lost an include", lambda: appendix(mfrac, ""), "outside its appendix")
    expect("a MathML pin that nothing includes", lambda: appendix(first, ""), "does not include")
    expect("a MathML include the appendix lists as an author's", lambda: appendix(first, first + first.replace("universal.css", "ms-legacy.css")), "classified as not of the sheet")
    expect("a MathML pin no include names", lambda: appendix(ms_legacy, "<pre class=\"css\"></pre>"), "does not include")
    expect("a MathML include in a directory not classified", lambda: appendix(ms_legacy, ms_legacy.replace("user-agent-stylesheet/ms-legacy.css", "styles/ms-legacy.css") + ms_legacy), "directory that is not classified")
    expect("a MathML appendix with markup left in it", lambda: appendix(first, first + "<b>x</b>"), "markup")
    expect("a MathML include with a namespace already", lambda: include("user-agent-stylesheet/mi.css", "mi {", "math|mi {"), "namespace or an escape")
    expect("a MathML include with an at-rule", lambda: include("user-agent-stylesheet/mi.css", "mi {", "@media print { mi {} }\nmi {"), "default namespace rule and then style rules")
    expect("a MathML include with a nested block", lambda: include("user-agent-stylesheet/mi.css", "mi {", "mi { & b { color: red } }\nmi {"), "not a selector and a block")
    expect("a MathML selector that does not balance", lambda: include("user-agent-stylesheet/semantics.css", ":not(:first-child)", ":not(:first-child"), "does not balance")

    def mathml_hashed(name):
        with tempfile.TemporaryDirectory() as d:
            for _, kept, path in mathml_manifest():
                with open(os.path.join(d, kept), "wb") as f:
                    f.write((mathml.spec if path == "spec.html" else mathml.includes[path]).encode("utf-8") + (b"!" if kept == name else b""))
            load_mathml(os.path.join(d, "spec.html"))
    expect("a MathML Core that does not hash as pinned", lambda: mathml_hashed("spec.html"), "hashes to")
    expect("a MathML include that does not hash as pinned", lambda: mathml_hashed("mfrac.css"), "hashes to")

    def with_draft(name, old, new):
        if old not in drafts[name]:
            raise Refusal("control not built: %r is not in %s" % (old, name))
        modules_sheet(dict(drafts, **{name: drafts[name].replace(old, new, 1)}), rows)
    expect("a draft that speaks of a sheet once more", lambda: with_draft("css-lists-3.bs", "UAs must add", "UAs add to the UA stylesheet.\nUAs must add"), "claim it, not one")
    expect("a draft whose rule sentence changed", lambda: with_draft("css-lists-3.bs", "to their default style sheet:", "to their default style sheet."), "claim")
    expect("a draft rule that lost its block", lambda: with_draft("css-ui-4.bs", '<pre><code class="lang-css">\n\tbutton, meter', '<p><code class="lang-css">\n\tbutton, meter'), "block")
    expect("a draft selector that changed", lambda: with_draft("css-ui-4.bs", "button, meter, progress, select {", "button, meter, progress {"), "is not in the block")
    expect("a margin table with a box fewer", lambda: with_draft("css-page-3.bs", '<td><a href="#left-middle-box-def">left-middle</a>\n\t\t\t\t<td>center\n\t\t\t\t<td>middle\n\t\t\t<tr>\n', ""), "sixteen page-margin boxes")
    expect("a margin table whose head changed", lambda: with_draft("css-page-3.bs", "<th>'vertical-align'", "<th>vertical alignment"), "head of the margin table")
    expect("a margin table with a cell that is no keyword", lambda: with_draft("css-page-3.bs", '<td><a href="#top-center-box-def">top-center</a>\n\t\t\t\t<td>center', '<td><a href="#top-center-box-def">top-center</a>\n\t\t\t\t<td>center (see below)'), "a keyword for each property")
    expect("a margin table that no longer follows its sentence", lambda: with_draft("css-page-3.bs", '<table id="margin-values" class="data">', '<div id="margin-values">'), "no table follows")
    expect("a rule for print that the draft changed", lambda: with_draft("css-tables-3.bs", "thead, tfoot { break-inside: avoid }", "thead { break-inside: avoid }"), "is not in the block once")
    expect("a rule for print that is not named", lambda: modules_sheet(drafts, [dict(r, disposition="sheet-print") if r["draft"] == "css-lists-3.bs" and r["disposition"] == "sheet" else r for r in rows]), "no rule for print")
    expect("an inventory row with nothing to claim", lambda: modules_sheet(drafts, rows + [{"draft": "css-lists-3.bs", "anchor": "no such words", "disposition": "not-a-rule", "note": ""}]), "claims no line")
    expect("an inventory with a rule left out", lambda: modules_sheet(drafts, [r for r in rows if r["draft"] != "css-inline-3.bs"]), "claim it, not one")

    def draft_hashed():
        with tempfile.TemporaryDirectory() as d:
            for name, body in drafts.items():
                with open(os.path.join(d, name), "w", encoding="utf-8") as f:
                    f.write(body if name != "css-lists-3.bs" else body + "!")
            load_drafts(d)
    expect("a draft that does not hash as pinned", draft_hashed, "hashes to")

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
        modules = modules_sheet(load_drafts(DRAFTS_DEFAULT), read_inventory(INVENTORY_DEFAULT), load_mathml(MATHML_DEFAULT))
        table = render(commit, digest, blocks, text, modules)
    except (Refusal, OSError) as e:
        sys.stderr.write("gen-html-ua-sheet: %s\n" % e)
        return 1
    status = 0
    if args.list:
        for b in blocks:
            print("%7d  %-20s %s" % (b["line"], b["class"], b["intro"][-100:]))
    if args.list:
        rows = read_inventory(INVENTORY_DEFAULT)
        counts = {d: sum(1 for r in rows if r["disposition"] == d) for d in DISPOSITIONS}
        print("CSS drafts: %d lines speak of a user-agent style sheet, claimed by %d rows (%s)" % (modules[2], len(rows), ", ".join("%d %s" % (counts[d], d) for d in DISPOSITIONS)))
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
