#!/usr/bin/env python3
"""Generate the predefined counter styles of CSS Counter Styles 3 from the pinned draft and the pinned Ready-made Counter Styles.

Reads ``third_party/css/drafts/css-counter-styles-3.bs`` (the pin of tools/css/DRAFTS_COMMIT):

  * every ``<pre class=stylesheet>`` block of the sections "Simple Predefined Counter Styles" and "Complex Predefined Counter Styles" (the normative ``@counter-style`` rules);
  * ``third_party/css/predefined-counter-styles/index.html`` (the pin of tools/css/RMCS_COMMIT): the rules of Ready-made Counter Styles, which the draft requires a user agent
    to include ("Additional Ready-made Counter Styles"). A name the draft defines itself keeps the draft's rule; the others are added, and are case-sensitive;
  * the tables of characters of the algorithms: the longhand East Asian styles (the extended range's tables, checked against the limited Chinese table) and ``ethiopic-numeric``;
  * what the draft says in prose instead of in a rule: the descriptors of the four Chinese styles and of ``ethiopic-numeric`` (whose counter strings are made by algorithms of
    the draft), the extended range the longhand East Asian styles are given, the negative signs of the Chinese styles (from the table of characters), the legacy value aliases, the dot of ``nko-ordinal`` and the glyphs of the two disclosure
    styles (the draft gives no symbols in the rule; the characters are the ones its prose names). Each sentence is matched exactly once, so that a draft that changes them fails
    here instead of being read past.

and writes

  * ``src/css/css_counter_style_predefined.c``: the styles as constant ``GMARK_CSS_Counter_Style`` data, ``extends`` and ``fallback`` resolved (nothing is parsed at run time);
  * ``tests/css_counter_style_predefined_text.h``: the text of the draft's rules, which the unit tests read with the library's own ``@counter-style`` parser and compare to the data.

It fails (exit 1) when the names it produced are not exactly those of tools/css/counter_style_names.tsv (the names lowercased on parse), when a rule or a sentence is not what it
can read, or (``--check``) when a committed file is not what this writes. ``--controls`` makes each of those mistakes in a copy of the inputs and requires the report.

Copyright 2026 by Corey Pennycuff
"""

import argparse
import html
import os
import re
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
DRAFT_DEFAULT = os.path.join(ROOT, "third_party", "css", "drafts", "css-counter-styles-3.bs")
READY_DEFAULT = os.path.join(ROOT, "third_party", "css", "predefined-counter-styles", "index.html")
NAMES_DEFAULT = os.path.join(HERE, "counter_style_names.tsv")
SOURCE_DEFAULT = os.path.join(ROOT, "src", "css", "css_counter_style_predefined.c")
TEXT_DEFAULT = os.path.join(ROOT, "tests", "css_counter_style_predefined_text.h")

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

# The generated files hold the data of Ready-made Counter Styles, under the W3C Software and Document License: their SPDX expression names it beside ours, and they carry
# its notice, the document's copyright line and what was changed. read_ready() refuses a document that declares another license or another first year.
GENERATED_LICENSE = LICENSE.replace("SPDX-License-Identifier: LGPL-3.0-only\n", "SPDX-License-Identifier: LGPL-3.0-only AND W3C-20150513\n").replace(
    " * Copyright (C) 2026 Corey Pennycuff\n", " * Copyright (C) 2026 Corey Pennycuff\n *\n * The notice below this one covers the material from Ready-made Counter Styles; this one covers the rest.\n")
W3C_NOTICE = """/*
 * This software or document includes material copied from or derived from Ready-made Counter Styles (https://www.w3.org/TR/predefined-counter-styles/).
 * Copyright © 2014-2025 World Wide Web Consortium. https://www.w3.org/copyright/software-license-2023/
 *
 * Copyright © 2014-2025 World Wide Web Consortium. All Rights Reserved. This work is distributed under the W3C® Software and Document License [1] in the
 * hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * [1] https://www.w3.org/copyright/software-license-2023/
 *
 * What was changed, from the source of that document at the commit in tools/css/RMCS_COMMIT: its `@counter-style` rules were translated into C data,
 * with the descriptors a rule leaves out filled in and its `fallback` resolved; the rules whose names CSS Counter Styles 3 defines itself were left out;
 * where the template the document shows for a style has another prefix or suffix than its style sheet, the template's was taken.
 *
 * W3C Software and Document License, 2023 version (https://www.w3.org/copyright/software-license-2023/)
 *
 * This work is being provided by the copyright holders under the following license.
 *
 * License
 *
 * By obtaining and/or copying this work, you (the licensee) agree that you have read, understood, and will comply with the following terms and
 * conditions.
 *
 * Permission to copy, modify, and distribute this work, with or without modification, for any purpose and without fee or royalty is hereby granted,
 * provided that you include the following on ALL copies of the work or portions thereof, including modifications:
 *
 *   * The full text of this NOTICE in a location viewable to users of the redistributed or derivative work.
 *
 *   * Any pre-existing intellectual property disclaimers, notices, or terms and conditions. If none exist, the W3C software and document short notice
 *     should be included.
 *
 *   * Notice of any changes or modifications, through a copyright statement on the new code or document such as "This software or document includes
 *     material copied from or derived from [title and URI of the W3C document]. Copyright © [$year-of-document] World Wide Web Consortium.
 *     https://www.w3.org/copyright/software-license-2023/"
 *
 * Disclaimers
 *
 * THIS WORK IS PROVIDED "AS IS," AND COPYRIGHT HOLDERS MAKE NO REPRESENTATIONS OR WARRANTIES, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO,
 * WARRANTIES OF MERCHANTABILITY OR FITNESS FOR ANY PARTICULAR PURPOSE OR THAT THE USE OF THE SOFTWARE OR DOCUMENT WILL NOT INFRINGE ANY THIRD PARTY
 * PATENTS, COPYRIGHTS, TRADEMARKS OR OTHER RIGHTS.
 *
 * COPYRIGHT HOLDERS WILL NOT BE LIABLE FOR ANY DIRECT, INDIRECT, SPECIAL OR CONSEQUENTIAL DAMAGES ARISING OUT OF ANY USE OF THE SOFTWARE OR DOCUMENT.
 *
 * The name and trademarks of copyright holders may NOT be used in advertising or publicity pertaining to the work without specific, written prior
 * permission. Title to copyright in this work will at all times remain with copyright holders.
 */
"""

SYSTEMS = {"cyclic": "CYCLIC", "numeric": "NUMERIC", "alphabetic": "ALPHABETIC", "symbolic": "SYMBOLIC", "fixed": "FIXED", "additive": "ADDITIVE", "extends": "EXTENDS", "algorithmic": "ALGORITHMIC"}
CHINESE = ["simp-chinese", "simp-chinese-formal", "trad-chinese", "trad-chinese-formal"]
# name: (algorithm, family, informal)
LONGHAND = {
    "simp-chinese": ("SIMP_CHINESE", "CHINESE", True), "simp-chinese-formal": ("SIMP_CHINESE_FORMAL", "CHINESE", False),
    "trad-chinese": ("TRAD_CHINESE", "CHINESE", True), "trad-chinese-formal": ("TRAD_CHINESE_FORMAL", "CHINESE", False),
    "japanese": ("JAPANESE_INFORMAL", "JAPANESE", True), "japanese-formal": ("JAPANESE_FORMAL", "JAPANESE", False),
    "korean-hangul": ("KOREAN_HANGUL_FORMAL", "KOREAN", False), "korean-hanja": ("KOREAN_HANJA_INFORMAL", "KOREAN", True),
    "korean-hanja-formal": ("KOREAN_HANJA_FORMAL", "KOREAN", False),
}
ADDITIVE_LONGHAND = ["japanese", "japanese-formal", "korean-hangul", "korean-hanja", "korean-hanja-formal"]
LABELS = ["Digit %d" % i for i in range(10)] + ["%s Digit Marker" % x for x in ("Second", "Third", "Fourth")] + ["%s Group Marker" % x for x in ("Second", "Third", "Fourth")]
LIMITED_LABELS = ["Digit %d" % i for i in range(10)] + ["%s Digit Marker" % x for x in ("Tens", "Hundreds", "Thousands")]


class Bad(Exception):
    pass


def once(pattern, text, what):
    found = list(re.finditer(pattern, text, re.S))
    if len(found) != 1:
        raise Bad("the draft says %s %d times, not once" % (what, len(found)))
    return found[0]


# ---- a reader for the little CSS the draft's stylesheet blocks are written in --------------------------------------------------------------

TOKEN = re.compile(r"""
    (?P<comment>/\*.*?\*/) | (?P<space>\s+) | (?P<string>"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*') |
    (?P<number>[+-]?\d+(?![\w-])) | (?P<at>@[A-Za-z-]+) | (?P<ident>(?:\\[0-9A-Fa-f]{1,6}\s?|\\[^0-9A-Fa-f\n]|[A-Za-z_]|-(?=[A-Za-z_-]|\\)|[^\x00-\x7f])(?:\\[0-9A-Fa-f]{1,6}\s?|\\[^0-9A-Fa-f\n]|[A-Za-z0-9_-]|[^\x00-\x7f])*) |
    (?P<punct>[{}:;,])
""", re.X | re.S)


def unescape(s):
    return re.sub(r"\\([0-9A-Fa-f]{1,6})\s?|\\(.)", lambda m: chr(int(m.group(1), 16)) if m.group(1) else m.group(2), s, flags=re.S)


def tokens_of(css):
    at = 0
    while at < len(css):
        m = TOKEN.match(css, at)
        if not m:
            raise Bad("a stylesheet block of the draft has text that is not CSS: %r" % css[at:at + 60])
        at = m.end()
        kind = m.lastgroup
        if kind in ("comment", "space"):
            continue
        text = m.group()
        if kind == "string":
            yield ("string", unescape(text[1:-1]))
        elif kind == "ident":
            yield ("ident", unescape(text))
        else:
            yield (kind, text)


def rules_of(css):
    """[(name, {descriptor: [tokens]})] of the @counter-style rules."""
    t = list(tokens_of(css))
    i = 0
    while i < len(t):
        if t[i] != ("at", "@counter-style") or t[i + 1][0] != "ident" or t[i + 2] != ("punct", "{"):
            raise Bad("expected an @counter-style rule, got %r" % (t[i:i + 3],))
        name = t[i + 1][1]
        i += 3
        decls = {}
        while t[i] != ("punct", "}"):
            if t[i][0] != "ident" or t[i + 1] != ("punct", ":"):
                raise Bad("expected a descriptor in %s, got %r" % (name, t[i:i + 2]))
            key = t[i][1]
            i += 2
            value = []
            while t[i] not in (("punct", ";"), ("punct", "}")):
                value.append(t[i])
                i += 1
            if t[i] == ("punct", ";"):
                i += 1
            if key in decls:
                raise Bad("%s writes %s twice" % (name, key))
            decls[key] = value
        i += 1
        yield name, decls


# ---- the draft ------------------------------------------------------------------------------------------------------------------------------

def new_style(name):
    return {"name": name, "system": "symbolic", "fixed_first": 1, "extends": None, "negative": None, "prefix": None, "suffix": None, "range": None, "has_range": False, "pad": None,
            "fallback": None, "symbols": [], "additive": [], "speak_as": None, "algorithm": "NONE"}


def symbol(token):
    kind, text = token
    if kind not in ("string", "ident"):
        raise Bad("a <symbol> that is %s %r" % (kind, text))
    return (text, kind == "string")


def style_of(name, decls):
    s = new_style(name)
    for key, value in decls.items():
        if key == "system":
            s["system"] = value[0][1]
            if s["system"] == "extends":
                s["extends"] = value[1][1]
            elif s["system"] == "fixed" and len(value) > 1:
                s["fixed_first"] = int(value[1][1])
            if s["system"] not in SYSTEMS:
                raise Bad("%s has the system %r" % (name, s["system"]))
        elif key == "symbols":
            s["symbols"] = [symbol(v) for v in value]
        elif key == "additive-symbols":
            items = [v for v in value if v != ("punct", ",")]
            if len(items) % 2 or any(w[0] != "number" for w in items[::2]):
                raise Bad("%s has additive-symbols that are not pairs" % name)
            s["additive"] = [(int(w[1]), symbol(v)) for w, v in zip(items[::2], items[1::2])]
        elif key == "negative":
            s["negative"] = [symbol(v) for v in value]
        elif key in ("prefix", "suffix"):
            s[key] = symbol(value[0])
        elif key == "range":
            s["has_range"] = True
            if value != [("ident", "auto")]:
                items = [v for v in value if v != ("punct", ",")]
                s["range"] = [(items[i], items[i + 1]) for i in range(0, len(items), 2)]
        elif key == "pad":
            s["pad"] = (int(value[0][1]), symbol(value[1]))
        elif key == "fallback":
            s["fallback"] = value[0][1]
        elif key == "speak-as":
            s["speak_as"] = value[0][1]
        else:
            raise Bad("%s has the descriptor %r, which this does not read" % (name, key))
    return s


def section(text, start, end):
    a = once(start, text, "the heading %r" % start).start()
    b = once(end, text, "the heading %r" % end).start()
    return text[a:b]


def blocks_of(text):
    """The text of the <pre class=stylesheet> blocks."""
    out = []
    for m in re.finditer(r"<pre\s+class=(?:'stylesheet'|\"stylesheet\"|stylesheet)\s*>(.*?)</pre>", text, re.S):
        out.append(html.unescape(re.sub(r"</?bdo[^>]*>", "", m.group(1))))
    return out


def cell_text(cell):
    """A table cell "X U+XXXX [U+YYYY]": the characters it names, which must be the ones it prints."""
    m = re.fullmatch(r"\s*(\S+)\s+((?:U\+[0-9A-Fa-f]{4}\s*)+)", cell)
    if not m:
        raise Bad("a cell of a table of characters is not characters and code points: %r" % cell)
    text = "".join(chr(int(h, 16)) for h in re.findall(r"U\+([0-9A-Fa-f]{4})", m.group(2)))
    if text != m.group(1):
        raise Bad("a cell of a table of characters prints %r and names %r" % (m.group(1), text))
    return text


def character_table(table, labels):
    """{column name: [text per label]} of one <table> of the longhand styles."""
    head = table.split("<th scope", 1)[0]
    columns = [c for c in re.findall(r"<th>([a-z-]+)", head)]
    rows = {}
    for row in re.split(r"<tr>", table):
        m = re.search(r"<th scope=\"?row\"?>([^<\n]+)(.*)", row, re.S)
        if not m:
            continue
        label = m.group(1).strip()
        if label == "Negative Sign":
            continue  # the negative sign is the style's `negative` descriptor
        body = re.split(r"</table|<tbody", m.group(2))[0].replace("</th>", "")
        cells = body.split("<td>")[1:]
        if label in rows or len(cells) != len(columns):
            raise Bad("the row %r of a table of characters has %d cells for %d columns" % (label, len(cells), len(columns)))
        rows[label] = [cell_text(c) for c in cells]
    if sorted(rows) != sorted(labels):
        raise Bad("a table of characters has the rows %s" % sorted(rows))
    return {name: [rows[label][i] for label in labels] for i, name in enumerate(columns)}


def read_longhand(cplx):
    once(r"All of the Chinese, Japanese, and Korean styles are defined here\s*for all numbers between -10<sup>16</sup> and 10<sup>16</sup>, exclusive\.", cplx, "the extended range")
    once(r"the '@counter-style/range', which is ''calc\(-1 \* pow\(10, 16\) \+ 1\) calc\(pow\(10, 16\) - 1\)''\.", cplx, "the extended range's descriptor")
    once(r"For the Japanese informal and Korean informal styles,\s*if any of the digit markers are preceded by the digit 1,", cplx, "the ones the informal styles drop")
    once(r"For Korean informal styles,\s*if the value of the ten-thousands group is 1,\s*drop the digit", cplx, "the one of a Korean ten-thousands group")
    once(r"For the Japanese and Korean styles,\s*drop all zero digits\.", cplx, "the zeros the Japanese and Korean styles drop")
    once(r"For the Korean styles,\s*insert a space \(\" \" U\+0020\) between each group\.", cplx, "the spaces of the Korean styles")
    extended = section(cplx, r"<h4 id='extended-range-optional'>", r"<h3 id='ethiopic-numeric-counter-style'>")
    tables = re.findall(r"<table[^>]*>.*?</table>", extended, re.S)
    if len(tables) != 3:
        raise Bad("the extended range has %d tables of characters, not 3" % len(tables))
    out = {}
    for table in tables:
        out.update(character_table(table, LABELS))
    if sorted(out) != sorted(LONGHAND):
        raise Bad("the tables of characters are of %s" % sorted(out))
    limited = section(cplx, r"<h5 id='limited-chinese'>", r"<h4 id='extended-range-optional'>")
    found = [t for t in re.findall(r"<table[^>]*>.*?</table>", limited, re.S) if "Thousands Digit Marker" in t]
    if len(found) != 1:
        raise Bad("the limited range has %d tables of Chinese characters" % len(found))
    small = character_table(found[0], LIMITED_LABELS)
    for name in CHINESE:
        if small.get(name) != out[name][:13]:
            raise Bad("the two tables of %s differ" % name)
    return out


def read_ethiopic(text):
    part = section(text, r"<h3 id='ethiopic-numeric-counter-style'>", r"<h3 id='nko-numeric-counter-style'>")
    rows = re.findall(r"<tr>\s*<td>(\d0)\s*<td>(\S)\s*<td>U\+([0-9A-F]{4})\s*<td>(\d)\s*<td>(\S)\s*<td>U\+([0-9A-F]{4})", part)
    if [(int(r[0]), int(r[3])) for r in rows] != [(10 * i, i) for i in range(1, 10)]:
        raise Bad("the table of ethiopic characters does not have the tens and units 1 to 9")
    tens, units = [], []
    for r in rows:
        for printed, code, into in ((r[1], r[2], tens), (r[4], r[5], units)):
            if printed != chr(int(code, 16)):
                raise Bad("the table of ethiopic characters prints %r for U+%s" % (printed, code))
            into.append(printed)
    hundred = once(r"For each group with an odd index \(as given in the second step\),\s*except groups which originally had a value of zero,\s*append (\S) U\+([0-9A-F]{4})\.", part, "the mark of the odd groups")
    myriad = once(r"For each group with an even index \(as given in the second step\),\s*except the group with index 0,\s*append (\S) U\+([0-9A-F]{4})\.", part, "the mark of the even groups")
    marks = []
    for m in (hundred, myriad):
        if m.group(1) != chr(int(m.group(2), 16)):
            raise Bad("an ethiopic mark and its code point differ")
        marks.append(m.group(1))
    once(r"or if the group is the most significant one and has the value 1,\s*or if the group has an odd index \(as given in the previous step\) and has the value 1,", part, "the ones ethiopic removes")
    return units, tens, marks[0], marks[1]


def read_draft(path):
    with open(path, encoding="utf-8") as f:
        text = f.read()
    simple = section(text, r"<h2 id='predefined-counters'>", r"<h2 id='complex-predefined-counters'>")
    cplx = section(text, r"<h2 id='complex-predefined-counters'>", r"<h2 id='additional-predefined'>")
    stray = '(U+002D HYPHEN MINUS, surrounded by spaces)'
    once(re.escape('suffix: " - "; ' + stray), cplx, "the nko-ordinal suffix and its parenthesis")
    cplx = cplx.replace(" " + stray, "")
    styles = {}
    css = []
    for part, is_complex in ((simple, False), (cplx, True)):
        for block in blocks_of(part):
            css.append(block)
            for name, decls in rules_of(block):
                if name in styles:
                    raise Bad("the draft defines %s twice" % name)
                s = style_of(name, decls)
                if is_complex:
                    s["speak_as"] = s["speak_as"] or "numbers"
                styles[name] = s
    once(r"All of the counter styles defined in this section have a <a lt='speak-as' descriptor>spoken form</a> of ''numbers''", cplx, "that the complex styles are spoken as numbers")

    # the Chinese styles: an algorithm, and descriptors given in prose
    m = once(r"For all of these counter styles,\s*the '@counter-style/suffix' is \"(.)\" U\+([0-9A-F]{4}),\s*the '@counter-style/fallback' is ''([a-z-]+)'',\s*the '@counter-style/range' is ''(-?\d+) (-?\d+)'',\s*"
             r"and the '@counter-style/negative' value is given in the table of symbols for each style\.", cplx, "the descriptors of the Chinese styles")
    if ord(m.group(1)) != int(m.group(2), 16):
        raise Bad("the Chinese suffix and its code point differ")
    row = once(r"<th scope=row>Negative Sign\s*((?:<td>\S U\+[0-9A-F]{4}\s*){4})", cplx, "the row of Chinese negative signs").group(1)
    signs = [chr(int(h, 16)) for h in re.findall(r"U\+([0-9A-F]{4})", row)]
    head = once(r"<th colspan=4 scope=col>Codepoints\s*<tr>\s*((?:<th>[a-z-]+\s*){4})", cplx, "the heads of the table of Chinese characters").group(1)
    if re.findall(r"<th>([a-z-]+)", head) != CHINESE:
        raise Bad("the table of Chinese characters has other columns")
    for name, sign in zip(CHINESE, signs):
        s = new_style(name)
        s.update(system="algorithmic", suffix=(m.group(1), True), fallback=m.group(3), range=[(("number", m.group(4)), ("number", m.group(5)))], has_range=True,
                 negative=[(sign, True)], speak_as="numbers", algorithm=name.upper().replace("-", "_"))
        styles[name] = s
    # every longhand East Asian style has the extended range (optional in the draft; Firefox and web-platform-tests have it), so the five the limited range writes as rules are
    # algorithms too; their descriptors stay those of the rules
    extended_range = [(("number", str(-(10 ** 16 - 1))), ("number", str(10 ** 16 - 1)))]
    for name in ADDITIVE_LONGHAND:
        s = styles.get(name)
        if not s or s["system"] != "additive" or s["range"] != [(("number", "-9999"), ("number", "9999"))]:
            raise Bad("%s is not the additive rule of the limited range" % name)
        s.update(system="algorithmic", additive=[])
    for name, (algorithm, _, _) in LONGHAND.items():
        styles[name].update(range=extended_range, algorithm=algorithm)
    tables = {"longhand": read_longhand(cplx), "ethiopic": read_ethiopic(text)}
    m = once(r"For this system, the name is \"ethiopic-numeric\",\s*the '@counter-style/range' is ''(\d+) infinite'',\s*the '@counter-style/suffix' is <code>\"/ \"</code> \(U\+002F SOLIDUS followed by a U\+0020 SPACE\),\s*"
             r"and the rest of the descriptors have their initial value\.", cplx, "the descriptors of ethiopic-numeric")
    s = new_style("ethiopic-numeric")
    s.update(system="algorithmic", suffix=("/ ", True), range=[(("number", m.group(1)), ("ident", "infinite"))], has_range=True, speak_as="numbers", algorithm="ETHIOPIC_NUMERIC")
    styles["ethiopic-numeric"] = s
    once(r"append to that either a U\+0307 COMBINING DOT ABOVE \(if the final digit has the value 1\)\s*or a U\+0323 COMBINING DOT BELOW \(otherwise\)\.", cplx, "the dot of nko-ordinal")
    styles["nko-ordinal"]["algorithm"] = "NKO_ORDINAL"

    # the disclosure styles have no symbols in their rules: the characters the prose offers, for a left-to-right horizontal writing mode
    closed = once(r"U\+([0-9A-F]{4}) BLACK RIGHT-POINTING SMALL TRIANGLE \(.\) for ''ltr'' elements", simple, "the closed disclosure glyph").group(1)
    opened = once(r"while the ''disclosure-open'' style might use the character\s*U\+([0-9A-F]{4}) BLACK DOWN-POINTING SMALL TRIANGLE", simple, "the open disclosure glyph").group(1)
    rtl = once(r"U\+([0-9A-F]{4}) BLACK LEFT-POINTING SMALL TRIANGLE \(.\) for ''rtl'' elements", simple, "the right-to-left disclosure glyph").group(1)
    tables["disclosure"] = [chr(int(code, 16)) for code in (closed, rtl, opened)]
    for name, code in (("disclosure-open", opened), ("disclosure-closed", closed)):
        if styles[name]["symbols"]:
            raise Bad("%s has symbols now" % name)
        styles[name]["symbols"] = [(chr(int(code, 16)), True)]
        styles[name]["algorithm"] = name.upper().replace("-", "_")

    # the legacy value aliases: the same definition under the older name
    block = once(r"The following \[=legacy value aliases=\] are also defined:\s*<ul [^>]*>(.*?)</ul>", cplx, "the list of legacy value aliases").group(1)
    aliases = re.findall(r"<dfn>([a-z-]+)</dfn> is an alias for ''([a-z-]+)''", block)
    if len(aliases) != block.count("<dfn>"):
        raise Bad("an alias of the list is not read")
    for alias, target in aliases:
        if alias in styles or target not in styles:
            raise Bad("the alias %s of %s cannot be made" % (alias, target))
        styles[alias] = dict(styles[target], name=alias)
    return styles, css, tables


# ---- Ready-made Counter Styles --------------------------------------------------------------------------------------------------------------

def read_ready(draft_path, ready_path, styles):
    """Add to `styles` the rules of Ready-made Counter Styles whose names the draft does not define; return their names and their text."""
    with open(draft_path, encoding="utf-8") as f:
        once(r"As with the counter styles defined in \[\[#predefined-counters\]\],\s*UAs must include these in their UA stylesheet", f.read(),
             "that user agents must include the ready-made styles")
    with open(ready_path, encoding="utf-8") as f:
        text = f.read()
    once(r'\blicense:\s*"w3c-software-doc"', text, "that Ready-made Counter Styles is under the W3C Software and Document License")
    once(r'\bcopyrightStart:\s*"2014"', text, "the first year of the copyright of Ready-made Counter Styles")
    block = once(r'<style class="cs">(.*?)</style>', text, "the style element of the ready-made rules").group(1)
    added, seen, css = [], set(), []
    for name, decls in rules_of(block):
        if name in seen:
            raise Bad("Ready-made Counter Styles defines %s twice" % name)
        seen.add(name)
        if name in styles:
            continue
        if name != name.lower():
            raise Bad("the ready-made name %s is not lowercase, which the lookup's order needs" % name)
        styles[name] = style_of(name, decls)
        added.append(name)
    for m in re.finditer(r"@counter-style\s+([^\s{]+)\s*\{[^}]*\}", re.sub(r"/\*.*?\*/", "", block, flags=re.S)):
        if m.group(1) in added:
            css.append(m.group(0))
    if len(css) != len(added):
        raise Bad("the text of a ready-made rule is not found")
    # The document writes each style twice: in its own style sheet, read above, and in the template it shows for authors to copy. Where they give another prefix or suffix
    # (an escape's trailing space in the style sheet eats the space the template shows after U+06D4), the template is the rule. A template that is not CSS is left.
    for shown in re.findall(r'<p class="counterstyle[^"]*"[^>]*>(.*?)</p>', text, re.S):
        source = html.unescape(re.sub(r"<[^>]+>", "", shown)).strip()
        try:
            rules = [(name, style_of(name, decls)) for name, decls in rules_of(source)]
        except (Bad, ValueError, IndexError):
            continue
        for name, style in rules:
            if name in added and (style["prefix"], style["suffix"]) != (styles[name]["prefix"], styles[name]["suffix"]):
                styles[name] = style
                css[added.index(name)] = source
    return added, css


# ---- extends, initial values, order ---------------------------------------------------------------------------------------------------------

def resolve(styles):
    """Apply `extends` and the initial values; return the names so that a style comes after those it points at."""
    done = {}
    order = []

    def visit(name, trail):
        if name in done:
            return done[name]
        if name in trail:
            raise Bad("the predefined styles form a cycle at %s" % name)
        if name not in styles:
            raise Bad("a predefined style refers to %s, which is not one" % name)
        written = styles[name]
        s = dict(written)
        base = None
        if written["extends"]:
            base = visit(written["extends"], trail | {name})
            for key in ("negative", "prefix", "suffix", "pad", "speak_as", "fallback"):
                if s[key] is None:
                    s[key] = base[key]
            if not s["has_range"]:
                s["range"] = base["range"]
            s["fixed_first"] = base["fixed_first"]
            s["algorithm"] = base["algorithm"]
            s["resolved_system"] = base["resolved_system"]
            s["base"] = base["base"] or base["name"]
        else:
            s["resolved_system"] = s["system"]
            s["base"] = None
        s["written"] = written
        fallback = s["fallback"] or "decimal"
        s["fallback_style"] = name if fallback == name else visit(fallback, trail | {name})["name"]
        if s["base"] is None:
            need = {"cyclic": 1, "symbolic": 1, "fixed": 1, "alphabetic": 2, "numeric": 2}.get(s["system"])
            if need and len(s["symbols"]) < need:
                raise Bad("%s has too few symbols" % name)
            weights = [w for w, _ in s["additive"]]
            if s["system"] == "additive" and (not weights or weights != sorted(set(weights), reverse=True)):
                raise Bad("%s has weights that are not strictly descending" % name)
        done[name] = s
        order.append(name)
        return s

    for name in styles:
        visit(name, frozenset())
    return done, order


# ---- C ----------------------------------------------------------------------------------------------------------------------------------------

def cbytes(text):
    out = []
    for b in text.encode("utf-8"):
        if b == 0x22 or b == 0x5C:
            out.append("\\" + chr(b))
        elif 0x20 <= b < 0x7F:
            out.append(chr(b))
        else:
            out.append("\\%03o" % b)
    return '"%s"' % "".join(out)


def cstring(text):
    if text is None:
        return "{NULL, 0}"
    return "{%s, %d}" % (cbytes(text), len(text.encode("utf-8")))


def csymbol(sym):
    text, string = sym if sym is not None else (None, False)
    return "{%s, %s, false}" % (cstring(text), "true" if string else "false")


def ident(name):
    return name.replace("-", "_")


def bound(token):
    kind, text = token
    if kind == "ident" and text == "infinite":
        return True, 0
    return False, int(text)


def emit_source(styles, order, tables, ready):
    out = [GENERATED_LICENSE, "\n", W3C_NOTICE, """
/* GENERATED by tools/css/gen-counter-styles.py from the pinned CSS Counter Styles 3 draft. Do not edit.
 *
 * The predefined counter styles: the `@counter-style` rules of the draft's user agent style sheet, the styles it defines by algorithm, and the rules of Ready-made Counter
 * Styles (the pinned W3C document), which the draft requires a user agent to include. `extends` and `fallback` are resolved, and a descriptor an extending style does not
 * write holds the value of the extended one.
 */

#include <stddef.h>
#include <stdint.h>

#include "css_counter_style_internal.h"
"""]
    for name in order:
        s = styles[name]
        w = s["written"]
        c = ident(name)
        if s["symbols"]:
            out.append("\nstatic const GMARK_CSS_Counter_Symbol symbols_%s[] = {\n%s};\n" % (c, "".join("  %s,\n" % csymbol(x) for x in s["symbols"])))
        if s["additive"]:
            out.append("\nstatic const GMARK_CSS_Counter_Tuple additive_%s[] = {\n%s};\n" % (c, "".join("  {%d, %s},\n" % (weight, csymbol(x)) for weight, x in s["additive"])))
        if s["range"]:
            rows = []
            for lo, hi in s["range"]:
                li, lv = bound(lo)
                ui, uv = bound(hi)
                rows.append("  {%s, %s, %d, %d},\n" % ("true" if li else "false", "true" if ui else "false", lv, uv))
            out.append("\nstatic const GMARK_CSS_Counter_Range ranges_%s[] = {\n%s};\n" % (c, "".join(rows)))
        negative = s["negative"]
        fields = [
            ("name", cstring(name)),
            ("system", "GMARK_CSS_COUNTER_%s" % SYSTEMS[s["system"]]),
            ("fixed_first", "%d" % s["fixed_first"]),
            ("extends_name", cstring(s["extends"])),
            ("has_negative", "true" if w["negative"] is not None else "false"),
            ("negative_prefix", csymbol(negative[0] if negative else ("-", True))),
            ("negative_suffix", csymbol(negative[1] if negative and len(negative) > 1 else None)),
            ("has_prefix", "true" if w["prefix"] is not None else "false"),
            ("prefix", csymbol(s["prefix"])),
            ("has_suffix", "true" if w["suffix"] is not None else "false"),
            ("suffix", csymbol(s["suffix"] or (". ", True))),
            ("has_range", "true" if w["has_range"] else "false"),
            ("range_auto", "false" if s["range"] else "true"),
            ("ranges", "ranges_%s" % c if s["range"] else "NULL"),
            ("range_count", "%d" % len(s["range"] or [])),
            ("has_pad", "true" if w["pad"] is not None else "false"),
            ("pad_length", "%d" % (s["pad"][0] if s["pad"] else 0)),
            ("pad_symbol", csymbol(s["pad"][1] if s["pad"] else ("", False))),
            ("has_fallback", "true" if w["fallback"] is not None else "false"),
            ("fallback", cstring(s["fallback"] or "decimal")),
            ("symbols", "symbols_%s" % c if s["symbols"] else "NULL"),
            ("symbol_count", "%d" % len(s["symbols"])),
            ("additive", "additive_%s" % c if s["additive"] else "NULL"),
            ("additive_count", "%d" % len(s["additive"])),
            ("has_speak_as", "true" if w["speak_as"] is not None else "false"),
            ("speak_as", cstring(s["speak_as"] or "auto")),
            ("valid", "true"),
            ("resolved_system", "GMARK_CSS_COUNTER_%s" % SYSTEMS[s["resolved_system"]]),
            ("algorithm", "GMARK_CSS_COUNTER_ALGORITHM_%s" % s["algorithm"]),
            ("base", "&style_%s" % ident(s["base"]) if s["base"] else "NULL"),
            ("fallback_style", "&style_%s" % ident(s["fallback_style"])),
        ]
        out.append("\nstatic const GMARK_CSS_Counter_Style style_%s = {\n%s};\n" % (c, "".join("  .%s = %s,\n" % f for f in fields)))
    names = sorted(order, key=lambda n: n.encode("utf-8"))
    rows = []
    for name, (algorithm, family, informal) in LONGHAND.items():
        chars = tables["longhand"][name]
        rows.append("  {GMARK_CSS_COUNTER_ALGORITHM_%s, CSS_COUNTER_%s, %s,\n    {%s},\n    {%s},\n    {%s}},\n" % (
            algorithm, family, "true" if informal else "false", ", ".join(cbytes(c) for c in chars[:10]), ", ".join(cbytes(c) for c in chars[10:13]), ", ".join(cbytes(c) for c in chars[13:])))
    out.append("\n/* the characters of the longhand East Asian styles: the digits, the markers of the second to fourth digit of a group, the markers of the second to fourth group */\n"
               "const css_counter_longhand gmark_css_tbl_counter_longhand[CSS_COUNTER_LONGHAND_COUNT] = {\n%s};\n" % "".join(rows))
    units, tens, hundred, myriad = tables["ethiopic"]
    out.append("\n/* the characters of ethiopic-numeric: the units 1 to 9, the tens 10 to 90, the marks of the odd and of the even groups */\n")
    out.append("const char * const gmark_css_tbl_counter_ethiopic_units[9] = {%s};\n" % ", ".join(cbytes(c) for c in units))
    out.append("const char * const gmark_css_tbl_counter_ethiopic_tens[9] = {%s};\n" % ", ".join(cbytes(c) for c in tens))
    out.append("const char * const gmark_css_tbl_counter_ethiopic_marks[2] = {%s, %s};\n" % (cbytes(hundred), cbytes(myriad)))
    out.append("\n/* the disclosure triangles the draft names: closed in ltr, closed in rtl, open */\n")
    out.append("const GMARK_CSS_Counter_Symbol gmark_css_tbl_counter_disclosure[3] = {\n%s};\n" % "".join("  %s,\n" % csymbol((c, True)) for c in tables["disclosure"]))
    out.append("\n/* in the order of the names' bytes */\nconst GMARK_CSS_Counter_Style * const gmark_css_tbl_counter_styles[CSS_COUNTER_STYLE_PREDEFINED_COUNT] = {\n%s};\n"
               % "".join("  &style_%s,\n" % ident(n) for n in names))
    out.append("\n/* which of them are Ready-made Counter Styles: their names are case-sensitive, where the draft's own are lowercased on parse */\n"
               "const bool gmark_css_tbl_counter_exact_name[CSS_COUNTER_STYLE_PREDEFINED_COUNT] = {\n%s};\n" % "".join("  %s,\n" % ("true" if n in ready else "false") for n in names))
    return "".join(out), names


def emit_text(styles, css, names, ready, ready_css):
    text = "\n".join(css)
    lines = "".join("    %s\n" % cbytes(line + "\n") for line in text.split("\n"))
    prose = sorted(n for n in names if not re.search(r"@counter-style %s\s*\{" % re.escape(n), text))
    return "".join([GENERATED_LICENSE, "\n", W3C_NOTICE, """
/* GENERATED by tools/css/gen-counter-styles.py from the pinned CSS Counter Styles 3 draft and Ready-made Counter Styles. Do not edit.
 *
 * The text of the draft's `@counter-style` rules, for the tests to read with the library's own parser, and the names of the predefined styles.
 */

#ifndef GMARK_TESTS_CSS_COUNTER_STYLE_PREDEFINED_TEXT_H
#define GMARK_TESTS_CSS_COUNTER_STYLE_PREDEFINED_TEXT_H

static const char kCounterStyleDraftRules[] =
""", lines.rstrip("\n"), ";\n\n/* every predefined name */\nstatic const char * const kCounterStyleNames[] = {\n", "".join("    %s,\n" % cbytes(n) for n in names),
                    "};\n\n/* those the draft gives no rule of their own: described in prose, or an alias */\nstatic const char * const kCounterStyleProseNames[] = {\n",
                    "".join("    %s,\n" % cbytes(n) for n in prose), "};\n\n/* the rules of Ready-made Counter Styles whose names the draft does not define, and those names */\nstatic const char kCounterStyleReadyRules[] =\n",
                    "".join("    %s\n" % cbytes(line + "\n") for line in "\n".join(ready_css).split("\n")).rstrip("\n"),
                    ";\n\nstatic const char * const kCounterStyleReadyNames[] = {\n", "".join("    %s,\n" % cbytes(n) for n in sorted(ready)), "};\n\n#endif\n"])


def read_names(path):
    with open(path, encoding="utf-8") as f:
        return [line.strip() for line in f if line.strip() and not line.startswith("#")]


def generate(draft, ready_path, names_path):
    styles, css, tables = read_draft(draft)
    ready, ready_css = read_ready(draft, ready_path, styles)
    resolved, order = resolve(styles)
    source, names = emit_source(resolved, order, tables, set(ready))
    drafted = set(names) - set(ready)
    listed = read_names(names_path)
    missing = sorted(drafted - set(listed))
    extra = sorted(set(listed) - drafted)
    if missing or extra or len(listed) != len(set(listed)):
        raise Bad("counter_style_names.tsv is not the predefined names of the draft: missing %s, extra or repeated %s" % (missing, extra))
    source = source.replace('#include "css_counter_style_internal.h"\n', '#include "css_counter_style_internal.h"\n\n_Static_assert(CSS_COUNTER_STYLE_PREDEFINED_COUNT == %d, "css_counter_style_internal.h has another count");\n' % len(names))
    return source, emit_text(resolved, css, sorted(drafted, key=lambda n: n.encode("utf-8")), ready, ready_css), names


def compare(path, want):
    try:
        with open(path, encoding="utf-8") as f:
            have = f.read()
    except OSError as e:
        return ["%s: %s" % (path, e)]
    return [] if have == want else ["%s is not what the generator writes: run tools/css/gen-counter-styles.py" % os.path.relpath(path, ROOT)]


def check(args):
    try:
        source, text, _ = generate(args.draft, args.ready, args.names)
    except (Bad, OSError, IndexError, ValueError) as e:
        return [str(e)]
    return compare(args.source, source) + compare(args.text, text)


def controls(args):
    with open(args.draft, encoding="utf-8") as f:
        draft = f.read()
    with open(args.names, encoding="utf-8") as f:
        names = f.read()
    with open(args.ready, encoding="utf-8") as f:
        ready = f.read()
    with open(args.source, encoding="utf-8") as f:
        source = f.read()

    def swap(text, old, new):
        if old not in text:
            raise SystemExit("control: %r is not in the input" % old)
        return text.replace(old, new, 1)

    cases = [
        ("a symbol of a rule changes", "draft", swap(draft, "symbols: \\2022;", "symbols: \\2023;"), "is not what the generator writes"),
        ("a rule disappears", "draft", swap(draft, "@counter-style cjk-heavenly-stem {", "@counter-style cjk-heavenly-stems {"), "counter_style_names.tsv"),
        ("an alias disappears", "draft", swap(draft, "* <dfn>cjk-ideographic</dfn> is an alias for ''trad-chinese''", ""), "counter_style_names.tsv"),
        ("the Chinese range is reworded", "draft", swap(draft, "the '@counter-style/range' is ''-9999 9999'',", "the range is wide,"), "the descriptors of the Chinese styles"),
        ("a longhand character changes", "draft", swap(draft, "<td>万亿 U+4E07 U+4EBF", "<td>兆 U+5146"), "is not what the generator writes"),
        ("a table prints another character than it names", "draft", swap(draft, "<td>阡 U+9621", "<td>千 U+9621"), "names"),
        ("the two Chinese tables differ", "draft", swap(draft, "<td>贰 U+8D30", "<td>貳 U+8CB3"), "the two tables of simp-chinese-formal differ"),
        ("an ethiopic character changes", "draft", swap(draft, "<td>፺\n\t\t\t\t\t\t<td>U+137A", "<td>፻\n\t\t\t\t\t\t<td>U+137A"), "ethiopic characters"),
        ("a descriptor appears that is not read", "draft", swap(draft, "symbols: \\2022;", "symbols: \\2022; additive: 1;"), "which this does not read"),
        ("a name is missing from the list", "names", swap(names, "\nlower-roman\n", "\n"), "counter_style_names.tsv"),
        ("a name of the list is not predefined", "names", names + "lower-klingon\n", "counter_style_names.tsv"),
        ("a symbol of a ready-made rule changes", "ready", swap(ready, "symbols: '\\01E950'", "symbols: '\\01E95A'"), "is not what the generator writes"),
        ("a ready-made rule disappears", "ready", swap(ready, "@counter-style adlam {\nsystem", "@counter-style adlam2 {\nsystem"), "is not what the generator writes"),
        ("the ready-made document's license changes", "ready", swap(ready, '"w3c-software-doc"', '"cc-by"'), "Software and Document License"),
        ("a shown template's suffix changes", "ready", swap(ready, "suffix: '\u06d4 ';", "suffix: '\u06d4';"), "is not what the generator writes"),
        ("the ready-made rules are not required", "draft", swap(draft, "UAs must include these in their UA stylesheet", "UAs may include these in their UA stylesheet"), "must include the ready-made"),
        ("the generated source is edited", "source", source + "\n/* edited */\n", "is not what the generator writes"),
    ]
    bad = 0
    with tempfile.TemporaryDirectory() as d:
        for label, which, content, expect in cases:
            path = os.path.join(d, which)
            with open(path, "w", encoding="utf-8") as f:
                f.write(content)
            changed = argparse.Namespace(**vars(args))
            setattr(changed, which, path)
            found = check(changed)
            if not any(expect in problem for problem in found):
                print("control NOT seen: %s (%s)" % (label, found), file=sys.stderr)
                bad += 1
    print("gen-counter-styles: %d of %d controls seen" % (len(cases) - bad, len(cases)))
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--draft", default=DRAFT_DEFAULT)
    ap.add_argument("--ready", default=READY_DEFAULT)
    ap.add_argument("--names", default=NAMES_DEFAULT)
    ap.add_argument("--source", default=SOURCE_DEFAULT)
    ap.add_argument("--text", default=TEXT_DEFAULT)
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--controls", action="store_true")
    args = ap.parse_args()
    if args.check:
        problems = check(args)
        for p in problems:
            print(p, file=sys.stderr)
        if problems:
            return 1
        print("gen-counter-styles: the committed files are what the pinned draft makes")
    if args.controls:
        return controls(args)
    if not args.check:
        source, text, names = generate(args.draft, args.ready, args.names)
        with open(args.source, "w", encoding="utf-8") as f:
            f.write(source)
        with open(args.text, "w", encoding="utf-8") as f:
            f.write(text)
        print("gen-counter-styles: %d predefined styles" % len(names))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Bad as e:
        print(e, file=sys.stderr)
        sys.exit(1)
