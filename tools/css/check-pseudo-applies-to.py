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
"""Sweep the pinned data for every property whose "Applies to" names a pseudo-element, and require a decision for each.

    check-pseudo-applies-to.py [--controls]

The sources are the `appliesTo` of every property of the pinned webref data (third_party/css/webref/ed/css) and every `Applies to:` line of the pinned drafts (third_party/css/drafts) that
says `::` or "pseudo-element". For each property found, tools/conformance/CSS_PSEUDO_APPLIES_TO has a line: property, what the pinned text says (it must be a substring of what is read),
what src/css/css_pseudo_apply.c does, and the test or the gate that shows it (a file and a text the file contains). A property found with no line fails, and so does a line for a property the
pinned text no longer says it of, a quote that is not in the pinned text, or evidence that is not in its file; the sweep is the only way a property that a newly pinned draft restricts to
or from pseudo-elements reaches the table.

--controls shows it fail: a line removed, a quote changed, evidence changed.
"""
import glob
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
THIRD = os.path.join(ROOT, 'third_party', 'css')
LEDGER = os.path.join(ROOT, 'tools', 'conformance', 'CSS_PSEUDO_APPLIES_TO')
NAMES = re.compile(r'::|pseudo-element', re.I)


def plain(s):
    s = re.sub(r'<[^>]+>', '', s)
    s = re.sub(r"\[=([^=\]]*)=\]|''|\[\[!?[^\]]*\]\]", lambda m: m.group(1) or '', s)
    return re.sub(r'\s+', ' ', s).strip()


def found():
    """property -> the set of "Applies to" texts naming a pseudo-element, from the webref data and the drafts."""
    out = {}
    base = os.path.join(THIRD, 'webref', 'ed', 'css')
    files = sorted(glob.glob(os.path.join(base, '*.json')))
    if not files:
        raise SystemExit('check-pseudo-applies-to: the pinned webref data is not fetched (tools/css/fetch.sh)')
    for f in files:
        for p in json.load(open(f, encoding='utf-8')).get('properties', []):
            a = p.get('appliesTo') or ''
            if NAMES.search(a):
                out.setdefault(p['name'], set()).add(plain(a))
    drafts = sorted(glob.glob(os.path.join(THIRD, 'drafts', '*.bs')))
    if not drafts:
        raise SystemExit('check-pseudo-applies-to: the pinned drafts are not fetched (tools/css/fetch.sh)')
    for f in drafts:
        name = None
        for line in open(f, encoding='utf-8'):
            m = re.match(r'\s*Name:\s*(.*\S)', line)
            if m:
                name = m.group(1)
            m = re.match(r'\s*Applies to:\s*(.*\S)', line)
            if m and NAMES.search(m.group(1)) and name:
                for n in re.split(r'\s*,\s*|\s+', name):
                    if n and not n.startswith('@') and re.match(r'^[a-z-]+$|^--\*$', n):
                        out.setdefault(n, set()).add(plain(m.group(1)))
    return out


def load():
    rows = {}
    for n, line in enumerate(open(LEDGER, encoding='utf-8'), 1):
        if line.startswith('#') or not line.strip():
            continue
        f = line.rstrip('\n').split('\t')
        if len(f) != 5:
            raise SystemExit('CSS_PSEUDO_APPLIES_TO:%d: five columns (property, quote, what is done, evidence file, evidence text) are expected' % n)
        if f[0] in rows:
            raise SystemExit('CSS_PSEUDO_APPLIES_TO:%d: %s is listed twice' % (n, f[0]))
        rows[f[0]] = f[1:]
    return rows


def check(seen, rows):
    out = []
    for prop, texts in sorted(seen.items()):
        if prop not in rows:
            out.append('UNLISTED: %s says %s and CSS_PSEUDO_APPLIES_TO has no line for it' % (prop, ' / '.join(sorted(texts))))
    for prop, (quote, done, efile, etext) in sorted(rows.items()):
        texts = seen.get(prop)
        if not texts:
            out.append('STALE: %s is listed and no pinned text says an "Applies to" that names a pseudo-element for it' % prop)
        elif not any(quote in t for t in texts):
            out.append('QUOTE: %s: "%s" is not in what the pinned text says (%s)' % (prop, quote, ' / '.join(sorted(texts))))
        path = os.path.join(ROOT, efile)
        if not os.path.exists(path) or etext not in open(path, encoding='utf-8').read():
            out.append('EVIDENCE: %s: %s does not contain "%s"' % (prop, efile, etext))
        if len(done) < 30:
            out.append('REASON: %s: what is done is not said' % prop)
    return out


def main():
    controls = '--controls' in sys.argv
    seen = found()
    rows = load()
    faults = check(seen, rows)
    if faults:
        print('check-pseudo-applies-to: %d faults' % len(faults))
        for f in faults[:40]:
            print('  ' + f)
        return 1
    if not controls:
        print('check-pseudo-applies-to: %d properties name a pseudo-element in an "Applies to" of the pinned data, each a line of CSS_PSEUDO_APPLIES_TO' % len(seen))
        return 0
    bad = 0

    def expect(name, want, fs):
        nonlocal bad
        if not any(want in x for x in fs):
            print('control %s: the gate did not say %r (%r)' % (name, want, fs[:2]))
            bad = 1
        else:
            print('control %s: caught' % name)

    first = sorted(rows)[0]
    expect('line-removed', 'UNLISTED', check(seen, {k: v for k, v in rows.items() if k != first}))
    expect('quote-changed', 'QUOTE', check(seen, dict(rows, **{first: ['zzzz not said'] + rows[first][1:]})))
    expect('evidence-changed', 'EVIDENCE', check(seen, dict(rows, **{first: rows[first][:3] + ['zzzz no such text']})))
    expect('stale-line', 'STALE', check(seen, dict(rows, **{'no-such-property': rows[first]})))
    return bad


if __name__ == '__main__':
    sys.exit(main())
