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
"""Hold the library to the Compatibility Standard and to the vendor-prefixed names that both browsers accept.

    check-compat.py <css-cssom-ours> [--controls]

<css-cssom-ours> is the reader of tools/oracle/css_cssom_ours.cpp (the same operations the browsers are asked: a style rule, a declaration set on it, the rule written back).

1. The pinned Compatibility Standard (third_party/css/compat/compatibility.bs, tools/css/COMPAT_COMMIT and COMPAT_SHA256) defines names: the at-rule alias, the media features, the four
   gradient functions, the property aliases and mappings, the three text stroke and fill properties, the keywords of `display`, `touch-action: pinch-zoom` and the pseudo-element alias.
   The library has to accept each (a name the standard defines is not left out for a reason of ours; a line of CSS_COMPAT_LEDGER of kind `standard` would say why, and there is none).
2. A name the standard does not define and that both Chromium and Firefox accept (tools/conformance/css_compat_answers.jsonl, written by tools/oracle/css_compat_record.py) is the library's
   to accept or to refuse, and a refusal is a decision: a line of CSS_COMPAT_LEDGER of kind `outside` names the declaration and says why, and the gate checks that no pinned text
   defines it (the token the line gives is in no pinned file, or the pinned grammar of the property does not have it). A line the library does not need (it accepts the declaration, or only one
   browser accepts it, or a pinned text defines it) is stale and fails.

--controls shows the gate fail: a line removed, a line for a declaration the library accepts, a line whose token a pinned text has, a name of the standard the library is made to refuse.
"""
import hashlib
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
CONF = os.path.join(ROOT, 'tools', 'conformance')
sys.path.insert(0, os.path.join(ROOT, 'tools', 'oracle'))
import css_cssom_diff as cssom   # ops_tsv, run_ours

THIRD = os.path.join(ROOT, 'third_party', 'css')


def verified_source():
    manifest = os.path.join(ROOT, 'tools', 'css', 'COMPAT_SHA256')
    for line in open(manifest, encoding='utf-8'):
        if line.startswith('#') or not line.strip():
            continue
        sha, name, _path = line.split()
        path = os.path.join(THIRD, 'compat', name)
        if not os.path.exists(path):
            raise SystemExit('check-compat: %s is not fetched (tools/css/fetch.sh)' % path)
        if hashlib.sha256(open(path, 'rb').read()).hexdigest() != sha:
            raise SystemExit('check-compat: %s does not hash as pinned (tools/css/COMPAT_SHA256)' % path)
        return open(path, encoding='utf-8').read()
    raise SystemExit('check-compat: tools/css/COMPAT_SHA256 lists no file')


def standard_names(text):
    """What the standard defines, as (kind, name): read from the Bikeshed source, not remembered."""
    out = []
    for m in re.finditer(r'<dfn at-rule>(@-webkit-[a-z-]+)</dfn>', text):
        out.append(('at-rule', m.group(1)))
    for m in re.finditer(r'<dfn descriptor for="@media">(-webkit-[a-z0-9-]+)</dfn>', text):
        out.append(('media', m.group(1)))
    for m in re.finditer(r"<pre class='descdef[^']*'>\s*(?:[^\n]*\n)*?Name: (-webkit-[a-z0-9-]+)", text):
        out.append(('media', m.group(1)))
    for m in re.finditer(r'<dfn export>(-webkit-[a-z-]+-gradient)\(\)</dfn>', text):
        out.append(('gradient', m.group(1)))
    for m in re.finditer(r'<dfn property[^>]*>(-webkit-[a-z-]+)</dfn>', text):
        out.append(('property', m.group(1)))
    for m in re.finditer(r"<pre class='propdef'>\s*Name: (-webkit-[a-z-]+)", text):
        out.append(('property', m.group(1)))
    for m in re.finditer(r'<dfn value[^>]*>(-webkit-[a-z-]+)</dfn>', text):
        out.append(('value', m.group(1)))
    for m in re.finditer(r'<dfn selector>(::-webkit-[a-z-]+)</dfn>', text):
        out.append(('selector', m.group(1)))
    if re.search(r'Name: touch-action\nValue: [^\n]*pinch-zoom', text):
        out.append(('touch-action', 'pinch-zoom'))
    seen, uniq = set(), []
    for x in out:
        if x not in seen:
            seen.add(x)
            uniq.append(x)
    return uniq


def media_names():
    names = set()
    for f in ('media-features.tsv', 'media-features-supplement.tsv'):
        for line in open(os.path.join(ROOT, 'tools', 'css', f), encoding='utf-8'):
            if not line.startswith('#') and line.strip():
                names.add(line.split('\t')[0])
    return names


def probe_of(kind, name):
    """The operations that ask whether the library takes the name: (property, value) as the browsers were asked."""
    if kind == 'at-rule':
        return ('S', name + ' k { from { color: red } to { color: blue } }')
    if kind == 'gradient':
        return ('background-image', name + '(red, blue)')
    if kind == 'property':
        return (name, 'inherit')
    if kind == 'value':
        return ('display', name)
    if kind == 'selector':
        return ('S', name + ' { color: red }')
    if kind == 'touch-action':
        return ('touch-action', name)
    return None


def ask(binary, cases):
    docs = [{'g': 'probe', 'ops': ([['S', v], ['V', '0', 'cssText']] if p == 'S' else [['S', 'a{}'], ['P', '0', p, v, ''], ['V', '0', 'cssText']])} for p, v in cases]
    rows = cssom.run_ours(binary, docs)
    return [r['r'][-1] for r in rows]


def accepted(prop, answer):
    """The answer of a reader for a declaration or a rule: whether it kept it."""
    a = str(answer).strip()
    if prop == 'S':
        return bool(a) and a != 'TypeError' and re.search(r'\{[^{}]*[:{][^}]*\}', a) is not None
    return bool(re.search(r'\{\s*[^\s}]', a)) and a != 'TypeError'


def load_ledger(path):
    rows = []
    for n, line in enumerate(open(path, encoding='utf-8'), 1):
        if line.startswith('#') or not line.strip():
            continue
        f = line.rstrip('\n').split('\t')
        if len(f) != 5 or f[0] not in ('standard', 'outside'):
            raise SystemExit('%s:%d: five columns (kind, property, value, absent-from, reason) with kind standard or outside' % (os.path.basename(path), n))
        rows.append(f)
    return rows


def pinned_texts():
    out = []
    for d in ('drafts', 'compat', 'html-standard', 'mathml-core'):
        base = os.path.join(THIRD, d)
        for name in sorted(os.listdir(base)) if os.path.isdir(base) else []:
            out.append((d + '/' + name, open(os.path.join(base, name), encoding='utf-8', errors='replace').read()))
    base = os.path.join(THIRD, 'webref', 'ed', 'css')
    for name in sorted(os.listdir(base)) if os.path.isdir(base) else []:
        out.append(('webref/' + name, open(os.path.join(base, name), encoding='utf-8', errors='replace').read()))
    return out


def webref_grammar(prop):
    gs = []
    base = os.path.join(THIRD, 'webref', 'ed', 'css')
    for name in sorted(os.listdir(base)):
        j = json.load(open(os.path.join(base, name), encoding='utf-8'))
        for p in j.get('properties', []):
            if p['name'] == prop and p.get('value'):
                gs.append(p['value'])
    return gs


def check_absent(prop, value, absent, texts):
    """The faults of one `outside` line's claim that no pinned text defines the declaration."""
    if absent.startswith('grammar:'):
        gs = webref_grammar(absent[8:])
        if not gs:
            return ['the pinned data has no grammar for %s' % absent[8:]]
        return ['the pinned grammar of %s has %r: %s' % (absent[8:], value, g) for g in gs if re.search(r'(?<![a-z-])%s(?![a-z-])' % re.escape(value), g)]
    return ['%s defines %r' % (n, absent) for n, t in texts if absent in t]


def check(binary, ledger, record, text, texts, forced_refusals=()):
    faults = []
    # 1. the standard
    names = standard_names(text)
    kinds = {k for k, _ in names}
    for want in ('at-rule', 'media', 'gradient', 'property', 'value', 'selector', 'touch-action'):
        if want not in kinds:
            faults.append('PARSE: the pinned standard gave no name of kind %s (the reader of check-compat.py no longer reads it)' % want)
    mnames = media_names()
    probes = [(k, n, probe_of(k, n)) for k, n in names if k != 'media']
    answers = ask(binary, [p for _, _, p in probes])
    standard_rows = {(r[1], r[2]) for r in ledger if r[0] == 'standard'}
    for (k, n, p), a in zip(probes, answers):
        ok = accepted(p[0], a) and (n, '') not in forced_refusals
        if not ok and (p[0], p[1]) not in standard_rows and (n, '*') not in standard_rows:
            faults.append('STANDARD: the library refuses %s %s (%s: %s -> %s)' % (k, n, p[0], p[1], str(a)[:60]))
    for k, n in names:
        if k == 'media' and re.sub(r'^-webkit-(?:min|max)-', '-webkit-', n) not in mnames:   # the min- and max- forms are the range feature's, spelled the way the standard spells them
            faults.append('STANDARD: the media feature %s is in no table of tools/css/media-features*.tsv' % n)
    # 2. outside the standard
    outside = {(r[1], r[2]): r for r in ledger if r[0] == 'outside'}
    cases = [(r['property'], r['value']) for r in record]
    ours = dict(zip(cases, ask(binary, cases)))
    used = set()
    for r in record:
        key = (r['property'], r['value'])
        both = accepted(r['property'], r['chromium']) and accepted(r['property'], r['firefox'])
        mine = accepted(key[0], ours[key])
        if key in outside:
            used.add(key)
            row = outside[key]
            if not both:
                faults.append('STALE: %s: %s is listed and both browsers do not accept it' % key)
            elif mine:
                faults.append('STALE: %s: %s is listed and the library accepts it' % key)
            for f in check_absent(key[0], key[1], row[3], texts):
                faults.append('DEFINED: %s: %s is listed as outside the standards and %s' % (key + (f,)))
            if len(row[4]) < 40:
                faults.append('REASON: %s: %s has no reason' % key)
        elif both and not mine and key[0] != 'S':
            faults.append('UNLISTED: %s: %s is accepted by both browsers, refused by the library, and has no line of CSS_COMPAT_LEDGER' % key)
        elif both and not mine and key[0] == 'S':
            faults.append('UNLISTED: the sheet text %r is accepted by both browsers, refused by the library, and has no line of CSS_COMPAT_LEDGER' % key[1])
    for key in outside:
        if key not in used:
            faults.append('STALE: %s: %s is listed and is no case of the record' % key)
    for r in ledger:
        if r[0] == 'standard':
            faults.append('STANDARD: a line of kind standard (%s) says the library refuses what the standard defines; there is none to be had (fix the library)' % r[1])
    return faults


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    if len(args) != 1:
        raise SystemExit(__doc__)
    binary = args[0]
    controls = '--controls' in sys.argv
    text = verified_source()
    ledger = load_ledger(os.path.join(CONF, 'CSS_COMPAT_LEDGER'))
    record = [json.loads(l) for l in open(os.path.join(CONF, 'css_compat_answers.jsonl'), encoding='utf-8') if not l.startswith('#') and l.strip()]
    texts = pinned_texts()
    faults = check(binary, ledger, record, text, texts)
    if not controls:
        if faults:
            print('check-compat: %d faults' % len(faults))
            for f in faults[:40]:
                print('  ' + f)
            return 1
        names = standard_names(text)
        print('check-compat: the library takes the %d names the pinned Compatibility Standard defines; %d vendor-prefixed declarations that both browsers accept and no pinned text defines are refused, each a line of CSS_COMPAT_LEDGER' % (len(names), sum(1 for r in ledger if r[0] == 'outside')))
        return 0
    if faults:
        print('check-compat: the gate does not pass unedited:')
        for f in faults[:20]:
            print('  ' + f)
        return 1
    bad = 0

    def expect(name, want, fs):
        nonlocal bad
        if not any(want in x for x in fs):
            print('control %s: the gate did not say %r (%r)' % (name, want, fs[:3]))
            bad = 1
        else:
            print('control %s: caught' % name)

    outside = [r for r in ledger if r[0] == 'outside']
    if outside:
        gone = [r for r in ledger if r is not outside[0]]
        expect('line-removed', 'UNLISTED', check(binary, gone, record, text, texts))
        wrong = [list(r) for r in ledger]
        wrong[ledger.index(outside[0])][3] = '-webkit-' if outside[0][3] != '-webkit-' else 'display'
        expect('token-defined', 'is listed as outside the standards and', check(binary, [tuple(r) for r in wrong], record, text, texts))
    accept = ('display', 'block')
    extra = ledger + [('outside', 'display', 'block', 'zzzz-not-a-token', 'a reason that is long enough to be one, for a declaration that the library accepts')]
    rec2 = record + [{'property': accept[0], 'value': accept[1], 'chromium': 'a { display: block; }', 'firefox': 'a { display: block; }'}]
    expect('line-for-accepted', 'the library accepts it', check(binary, extra, rec2, text, texts))
    expect('standard-name-refused', 'STANDARD: the library refuses', check(binary, ledger, record, text, texts, forced_refusals=[('-webkit-box-flex', '')]))
    expect('standard-line', 'a line of kind standard', check(binary, ledger + [('standard', 'x', 'y', '-', 'z')], record, text, texts))
    return bad


if __name__ == '__main__':
    sys.exit(main())
