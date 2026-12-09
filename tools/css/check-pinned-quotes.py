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
"""Fail when a sentence that the sources and the documentation quote from SVG 2, MathML Core or a CSS draft is not in the pinned page, or is no longer where it is quoted.

    tools/css/check-pinned-quotes.py [--control]

The presentation attributes and the computed filter functions are read by rules that rest on a few sentences: how a number becomes a length or an angle, what an attribute that does not
parse is, how the transform attributes are written, what a drop-shadow computes to. Those sentences are quoted in comments and in the manual, and a quotation that is not the text is worse than none. Each entry of QUOTES names a pinned page
(third_party/css/svg2/*.html, pinned by tools/css/SVG2_SHA256; the Bikeshed sources of third_party/css/drafts, pinned by tools/css/DRAFTS_SHA256), a sentence, and the tracked files
that quote it. The check requires the sentence (its parts, where `...` stands for text left out, in order) in the page's text, and every named file to hold it as well, after the comment
markers and the line breaks of the file are read away. A page is read as the page shows it: tags dropped, entities decoded, white space and the typographic quotation marks plain.

--control shows that the check can fail: a quotation that is not in the page, a file that no longer holds its quotation, and a missing page are each reported.

Copyright 2026 by Corey Pennycuff
"""
import hashlib
import html
import importlib.util
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))

SVG2 = "third_party/css/svg2/"
TRANSFORMS = "third_party/css/drafts/css-transforms-1.bs"
FILTERS = "third_party/css/drafts/filter-effects-1.bs"
CSS_COLOR = "third_party/css/drafts/css-color-4.bs"

HEADER = "include/ghoti.io/markup/css/css_presentation.h"
READINGS = "src/css/css_readings.h"
SOURCE = "src/css/css_presentation.c"
MANUAL = "documentation/formats/css-style.md"
TESTS = "tests/unit/test_css_style.cpp"
SHAPE = "src/css/css_shape_compute.c"
SHAPE_TESTS = "tests/unit/test_css_shape_compute.cpp"
COMPUTED = "documentation/formats/css-computed.md"
SHADOW = "third_party/css/drafts/css-shadow-1.bs"
MIXINS = "third_party/css/drafts/css-mixins-1.bs"
CASCADE5 = "third_party/css/drafts/css-cascade-5.bs"
FN_HEADER = "include/ghoti.io/markup/css/css_custom_function.h"
FN_SOURCE = "src/css/css_custom_function.c"
FN_TESTS = "tests/unit/test_cssom_function_scope.cpp"
VIEWPORT = "third_party/css/drafts/css-viewport-1.bs"
COMPUTED_H = "include/ghoti.io/markup/css/css_computed.h"
CSSOM_CORE_H = "include/ghoti.io/markup/css/css_cssom_core.h"
SIZING4 = "third_party/css/drafts/css-sizing-4.bs"
TRANSFORMS2 = "third_party/css/drafts/css-transforms-2.bs"
MOTION = "third_party/css/drafts/css-motion-1.bs"
CONTAIN2 = "third_party/css/drafts/css-contain-2.bs"
MATHML_DIR = "third_party/css/mathml-core/"
MATHML = MATHML_DIR + "spec.html"
MATHML_HINTS = "src/css/css_mathml_hints.c"

# (the pinned page, the sentence, the files that quote it)
QUOTES = [
    (SVG2 + "types.html", "Replace all instances of <length> in grammar with [<length> | <number>]", [HEADER]),
    (SVG2 + "types.html", "Replace all instances of <length> in grammar with [<length> | <number>]. Replace all instances of <length-percentage> in grammar with "
     "[<length-percentage> | <number>]. Replace all instances of <angle> in grammar with [<angle> | <number>].", [READINGS, MANUAL]),
    (SVG2 + "types.html", "The insertion of the <number> symbols allows for unitless length and angles to be used in presentation attribute while disallowing them in corresponding "
     "property values.", [READINGS, MANUAL]),
    (SVG2 + "types.html", "disallowing them in corresponding property values", [HEADER]),
    (SVG2 + "types.html", "When an attribute fails to parse according to the specified CSS Value Definition Syntax ... the attribute is assumed to have been specified as the given "
     "initial value", [HEADER, SOURCE, MANUAL]),
    (SVG2 + "types.html", "is assumed to have been specified as the given initial value", [TESTS]),
    (SVG2 + "types.html", "can override values that come from lower priority style sheet rules, such as those from the user agent style sheet", [HEADER, MANUAL]),
    (SVG2 + "styling.html", "Presentation attributes contribute to the author level of the cascade, following all other author-level style sheets", [HEADER]),
    (SVG2 + "styling.html", "an !important declaration within a presentation attribute will cause it to have an invalid value", [TESTS]),
    (TRANSFORMS, "the syntax of the transform, patternTransform, gradientTransform attributes differ from the syntax of the 'transform' CSS property", [HEADER, SOURCE, MANUAL]),
    (TRANSFORMS, "there is no support for additional <transform-function>s defined for the CSS 'transform' property", [HEADER]),
 (FILTERS, "The values in a <filter-function> are computed as specified, with these exceptions: Omitted values are included and compute to their defaults. drop-shadow() starts "
     "with the computed value of <color> followed by the computed value of the <length> values.", [SHAPE, COMPUTED]),
    (FILTERS, "serialize as per their individual grammars, in the order the grammars are written in", [SHAPE, COMPUTED]),
    (FILTERS, "drop-shadow() starts with the computed value of <color> followed by the computed value of the <length> values", [SHAPE_TESTS]),
    (FILTERS, "the missing used color is taken from the color property", [SHAPE]),
    (FILTERS, "Omitted values are included and compute to their defaults.", [SHAPE_TESTS]),
    (FILTERS, "Values of amount over 100% are allowed but UAs must clamp the values to 1", [SHAPE]),
    (FILTERS, "Negative values are not allowed", [SHAPE]),
    (CSS_COLOR, "The currentcolor keyword computes to itself", [SHAPE]),
    (CSS_COLOR, "computes to itself", [COMPUTED]),
    (CSS_COLOR, "is the corresponding sRGB color", [COMPUTED]),
    (CSS_COLOR, "The resolved value of a <color> is its used value", [COMPUTED]),
    # the tree-scoped names of `@function` and `@mixin`
    (SHADOW, "first search only the tree-scoped names associated with the same root as the tree-scoped reference. If no relevant tree-scoped name is found, and the root is a shadow root, "
     "then repeat this search in the root's host's node tree (recursively)", [FN_HEADER, FN_SOURCE, FN_TESTS]),
    (SHADOW, "associated with the root of the element hosting the stylesheet that the at-rule or property is declared in", [FN_HEADER]),
    (SHADOW, "are associated with the root of the element hosting the stylesheet that the at-rule or property is declared in", [FN_TESTS]),
    (SHADOW, "These references implicitly capture a node tree root along with their specified value ... This root reference stays with the tree-scoped reference as it is inherited", [FN_TESTS]),
    (MIXINS, "The name of a @function rule is a tree-scoped name", [FN_HEADER, FN_TESTS]),
    (MIXINS, "be the result of dereferencing ... as a tree-scoped reference", [FN_TESTS]),
    (MIXINS, "Due to tree-scoping, the same function name may appear multiple times on the stack while referring to different custom functions", [FN_TESTS]),
    (CASCADE5, "Cascade layers are scoped to their origin and context", [FN_HEADER, FN_SOURCE]),
    # calc-size(): the computed value, its used size and its interpolation
    (SIZING4, "Before used value time, calc-size() functions are not resolved or simplified", [COMPUTED_H, COMPUTED]),
    (SIZING4, "evaluating any percentages normally (if they are definite) or against 0px (if they are not)", [COMPUTED_H, COMPUTED]),
    (SIZING4, "If this substitution would produce a value larger than an UA-defined limit, return failure", [COMPUTED, "tests/unit/test_css_calc_size.cpp"]),
    (SIZING4, "Sizing values can also be combined if one of them is an <size-keyword> and the other is a <length-percentage>", ["src/css/css_calc_size.c", "tests/unit/test_css_calc_size.cpp"]),
    # motion paths, and the used value of transform-style
    (TRANSFORMS2, "flat if a grouping property is present, specified keyword otherwise", [COMPUTED_H]),
    (TRANSFORMS2, "require the user agent to create a flattened representation of the descendant elements before they can be applied", [COMPUTED_H]),
    (CONTAIN2, "an internal ruby box or a non-atomic inline-level box", ["src/css/css_grouping.c", "tests/unit/test_css_motion_3d.cpp"]),
    (MOTION, "inset(0 round X), where X is the value of 'border-radius' on the element that establishes the containing block", [COMPUTED]),
    (MATHML, "If both the height and depth attributes are present, valid and not a percentage then they are used as a presentational hint setting the element's height property to the concatenation of the strings", [MATHML_HINTS]),
    (MATHML, "an ASCII case-insensitive match to true is mapped to normal while an ASCII case-insensitive match to false is mapped to compact", [MATHML_HINTS]),
    (MATHML, "The mathvariant attribute, if present, must be an ASCII case-insensitive match of normal", [MATHML_HINTS]),
    (MATHML, "An <integer> value as defined in [[CSS-VALUES-4]], whose first character is neither U+002D HYPHEN-MINUS character (-) nor U+002B PLUS SIGN (+)", [MATHML_HINTS]),
    # zoom, and the effective zoom of the computed style
    (VIEWPORT, "the product of its computed value of 'zoom' and all flat tree ancestors' computed values of 'zoom'", [COMPUTED_H, COMPUTED]),
    (VIEWPORT, "The used value for zoom is always its effective zoom", [COMPUTED_H, COMPUTED, "src/css/css_compute_algo.c"]),
    (VIEWPORT, "is pre-multiplied (before any other steps in the used value stage) by the used value of 'zoom' for the element", [COMPUTED_H, COMPUTED]),
    (VIEWPORT, "that are non-auto and non-percentage lengths must be unscaled", [COMPUTED_H, COMPUTED, CSSOM_CORE_H]),
    (VIEWPORT, "The unscaled value of a CSS length relative to an element is the scaled value divided by the element's effective zoom", ["src/css/css_compute.c"]),
    (VIEWPORT, "A 0 value is treated as if it was 1.", ["src/css/css_compute_algo.c", "tests/unit/test_css_zoom.cpp"]),
]


def squash(s):
    """The comparison form of a text: typographic quotes plain, quotation marks of every kind and backslashes gone, white space one space."""
    s = s.translate({0x2018: "'", 0x2019: "'", 0x201c: '"', 0x201d: '"', 0x2013: '-', 0x2014: '-', 0xa0: ' '})
    s = re.sub(r"[\"'\\]", "", s)
    return re.sub(r"\s+", " ", s).strip()


def pinned_hash(path):
    """The SHA-256 a pinned page must have, from the manifest that pins it (tools/css/SVG2_SHA256, tools/css/MATHML_SHA256 or tools/css/DRAFTS_SHA256)."""
    name = os.path.basename(path)
    manifest = "SVG2_SHA256" if path.startswith(SVG2) else "MATHML_SHA256" if path.startswith(MATHML_DIR) else "DRAFTS_SHA256"
    for line in open(os.path.join(HERE, manifest), encoding="utf-8"):
        if line.startswith("#") or not line.strip():
            continue
        fields = line.split()
        if len(fields) >= 2 and fields[1] == name:
            return fields[0]
    return None


def page_text(path):
    """The text of a pinned page: an HTML page (of SVG 2 or MathML Core) with its tags dropped, or a Bikeshed source read as the CSS script gate reads it (draft_text)."""
    if path.endswith(".bs"):
        spec = importlib.util.spec_from_file_location("css_cssom_script_suite", os.path.join(ROOT, "tools", "conformance", "css_cssom_script_suite.py"))
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        # a Bikeshed link to an element's attribute, `<{pattern/patternTransform}>`, is the attribute's name on the page
        return squash(re.sub(r"<\{(?:[^{}/]*/)*([^{}]*)\}>", r"\1", mod.draft_text(os.path.join(ROOT, path))))
    raw = open(os.path.join(ROOT, path), "rb").read().decode("utf-8")
    raw = re.sub(r"<(script|style)(?=[\s>]).*?</\1>", " ", raw, flags=re.S)
    raw = re.sub(r"<!--.*?-->", " ", raw, flags=re.S)
    raw = re.sub(r"<[^<>]*>", "", raw)
    return squash(html.unescape(raw))


def file_text(path):
    """A tracked file as running text: the comment markers at the starts of lines gone (` * `, `//`, `///`), then as squash()."""
    raw = open(os.path.join(ROOT, path), "rb").read().decode("utf-8")
    raw = re.sub(r"(?m)^[ \t]*(?:/\*\*?|\*/|\*|///?)[ \t]?", "", raw)
    return squash(raw)


def contains_in_order(text, sentence):
    """Whether the parts of the sentence (split at ` ... `) are in the text, in order."""
    at = 0
    for part in sentence.split(" ... "):
        if not squash(part):
            return "(an empty part)"
        i = text.find(squash(part), at)
        if i < 0:
            return part
        at = i + len(squash(part))
    return None


def check(quotes):
    problems = []
    pages, files = {}, {}
    for page, sentence, where in quotes:
        if not where:
            problems.append("%r is quoted nowhere: name the files that quote it" % sentence[:40])
        if page not in pages:
            if not os.path.exists(os.path.join(ROOT, page)):
                pages[page] = None
            elif hashlib.sha256(open(os.path.join(ROOT, page), "rb").read()).hexdigest() != pinned_hash(page):
                problems.append("%s does not hash as pinned (tools/css/fetch.sh puts the pinned page there)" % page)
                pages[page] = None
            else:
                pages[page] = page_text(page)
        if pages[page] is None:
            problems.append("%s is not here (tools/css/fetch.sh puts it there)" % page)
            continue
        miss = contains_in_order(pages[page], sentence)
        if miss is not None:
            problems.append("not in %s: %r" % (page, miss))
        for f in where:
            if f not in files:
                files[f] = file_text(f)
            miss = contains_in_order(files[f], sentence)
            if miss is not None:
                problems.append("%s no longer quotes %s: %r" % (f, os.path.basename(page), miss))
    return problems


def control():
    ok = True
    first = QUOTES[0]
    cases = [
        ("a sentence that is not in the page", [(first[0], first[1] + " and the angles", first[2])]),
        ("a file that does not quote it", [(first[0], first[1], [SOURCE])]),
        ("a page that is not pinned", [(SVG2 + "no-such-page.html", first[1], first[2])]),
        ("a part left out that is not in the page", [(first[0], "Replace all instances of <length> in grammar ... with nothing at all", first[2])]),
        ("an empty part", [(first[0], "Replace all instances of <length> in grammar ...  ... with [<length> | <number>]", first[2])]),
        ("a sentence quoted nowhere", [(first[0], first[1], [])]),
        ("a Bikeshed source that does not hold it", [(TRANSFORMS, first[1], first[2])]),
        ("a Bikeshed source whose sentence is changed", [(TRANSFORMS, "there is no support for additional <transform-function>s defined for the HTML 'transform' property", [HEADER])]),
    ]
    for what, quotes in cases:
        if not check(quotes):
            sys.stderr.write("check-pinned-quotes: the check did not fail for %s\n" % what)
            ok = False
    return ok


def main(argv):
    if "--control" in argv:
        if not control():
            return 1
        print("pinned quotes: the check fails for a sentence that is not in the page, a file that does not quote it, a missing page, a missing or an empty part, a sentence quoted nowhere "
              "and a changed sentence of a Bikeshed source")
        return 0
    problems = check(QUOTES)
    for p in problems:
        sys.stderr.write("check-pinned-quotes: %s\n" % p)
    if problems:
        return 1
    print("pinned quotes: %d sentences are in the pinned pages and where they are quoted" % len(QUOTES))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
