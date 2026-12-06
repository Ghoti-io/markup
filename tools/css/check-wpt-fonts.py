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
"""Fail when a pinned layout draft (CSS Inline 3, CSS Text 5) or a font that a pinned css/css-inline page names is missing, or is not the bytes that were pinned.

    tools/css/check-wpt-fonts.py [--control]

Three things are read after tools/css/fetch.sh:
  * third_party/css/drafts/css-inline-3.bs and css-text-5.bs exist and hash as tools/css/DRAFTS_SHA256 says;
  * every file of tools/css/WPT_FONTS_SHA256 exists under third_party/css/wpt/fonts/ and hashes as pinned;
  * every font that a page of third_party/css/wpt/css/css-inline names is a file of that manifest: a page's own url(/fonts/...), a style sheet it links from /fonts/, and the
    url() of that sheet (resolved against the sheet), so a page that comes to need a font nobody pinned is reported, not silently run without it.

--control shows that the check can fail: a manifest line with one altered hash, a pinned font that is missing, a pinned draft (each of the two) whose bytes differ or that is missing or has no pin, a page that names a font the
manifest lacks, and a style sheet whose font is not listed are each reported (and the unaltered inputs pass).

Copyright 2026 by Corey Pennycuff
"""
import hashlib
import os
import re
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
DRAFTS = (("css-inline-3.bs", "css-inline-3/Overview.bs"), ("css-text-5.bs", "css-text-5/Overview.bs"))
PAGES = "css/css-inline"

REF = re.compile(r"""(?:url\(\s*|\b(?:href|src)\s*=\s*)(["']?)([^"')\s>]+)\1""", re.I)


def sha(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def manifest(path):
    out = {}
    with open(path) as f:
        for line in f:
            line = line.rstrip("\n")
            if not line or line.startswith("#"):
                continue
            h, name = line.split("  ", 1)
            out[name] = h
    return out


def refs_in(text, base_dir, wpt):
    """The paths under wpt/fonts/ that `text` names, relative to fonts/ (a reference to anything else is not ours)."""
    names = set()
    for m in REF.finditer(text):
        ref = m.group(2).split("#")[0].split("?")[0]
        if ref.startswith("/"):
            full = os.path.normpath(os.path.join(wpt, ref.lstrip("/")))
        elif re.match(r"[a-z][a-z0-9+.-]*:", ref, re.I):
            continue
        else:
            full = os.path.normpath(os.path.join(base_dir, ref))
        rel = os.path.relpath(full, os.path.join(wpt, "fonts"))
        if not rel.startswith(".."):
            names.add(rel)
    return names


def check(drafts, drafts_manifest, wpt, fonts_manifest):
    out = []
    pins = {}
    with open(drafts_manifest) as f:
        for line in f:
            p = line.rstrip("\n").split("\t")
            if len(p) >= 2 and not line.startswith("#"):
                pins[p[1]] = p[0]
    for draft, _ in DRAFTS:
        if draft not in pins:
            out.append("DRAFT: %s is not in DRAFTS_SHA256" % draft)
        elif not os.path.isfile(os.path.join(drafts, draft)):
            out.append("DRAFT: %s is not fetched (tools/css/fetch.sh)" % draft)
        elif sha(os.path.join(drafts, draft)) != pins[draft]:
            out.append("DRAFT: %s does not hash as pinned" % draft)

    pinned = manifest(fonts_manifest)
    if not pinned:
        out.append("FONT: WPT_FONTS_SHA256 lists no font")
    for name, h in sorted(pinned.items()):
        p = os.path.join(wpt, "fonts", name)
        if not os.path.isfile(p):
            out.append("FONT: fonts/%s is not fetched (tools/css/fetch.sh)" % name)
        elif sha(p) != h:
            out.append("FONT: fonts/%s does not hash as pinned" % name)

    pages = os.path.join(wpt, PAGES)
    if not os.path.isdir(pages):
        out.append("PAGES: %s is not fetched" % PAGES)
        return out
    named = {}   # font path under fonts/ -> one page that names it
    npages = 0
    for d, _, files in os.walk(pages):
        for fn in sorted(files):
            if not fn.endswith((".html", ".htm", ".xht", ".xhtml", ".svg", ".css")):
                continue
            path = os.path.join(d, fn)
            npages += 1
            with open(path, encoding="utf-8", errors="replace") as f:
                text = f.read()
            for n in refs_in(text, d, wpt):
                named.setdefault(n, os.path.relpath(path, wpt))
    # a linked style sheet of fonts/ names fonts of its own
    queue = [n for n in named if n.endswith(".css")]
    seen = set()
    while queue:
        n = queue.pop()
        if n in seen:
            continue
        seen.add(n)
        p = os.path.join(wpt, "fonts", n)
        if not os.path.isfile(p):
            continue
        with open(p, encoding="utf-8", errors="replace") as f:
            for m in refs_in(f.read(), os.path.dirname(p), wpt):
                named.setdefault(m, "fonts/" + n)
                if m.endswith(".css"):
                    queue.append(m)
    for n, page in sorted(named.items()):
        if n not in pinned:
            out.append("FONT: %s names fonts/%s, which is not in WPT_FONTS_SHA256" % (page, n))
    if npages == 0 or not named:
        out.append("PAGES: no page of %s names a font (the scan sees nothing)" % PAGES)
    return out


def control(drafts, drafts_manifest, wpt, fonts_manifest):
    problems = []
    base = check(drafts, drafts_manifest, wpt, fonts_manifest)
    if base:
        return ["control: the unaltered inputs do not pass: %s" % base[0]]
    tmp = tempfile.mkdtemp(prefix="wptfonts.")
    try:
        def expect(label, got, needle):
            if not any(needle in g for g in got):
                problems.append("control: %s was not reported (got %s)" % (label, got[:2]))
        # (1) one altered hash in the manifest
        lines = open(fonts_manifest).read().split("\n")
        i = next(k for k, l in enumerate(lines) if l and not l.startswith("#"))
        lines[i] = ("0" if lines[i][0] != "0" else "1") + lines[i][1:]
        m = os.path.join(tmp, "WPT_FONTS_SHA256")
        open(m, "w").write("\n".join(lines))
        expect("an altered manifest hash", check(drafts, drafts_manifest, wpt, m), "does not hash as pinned")
        # (2) an altered pin of each draft, and a draft with no pin line
        dm = os.path.join(tmp, "DRAFTS_SHA256")
        txt = open(drafts_manifest).read()
        for draft, path in DRAFTS:
            pin = next(l.split("\t")[0] for l in txt.split("\n") if l.endswith("\t" + draft + "\t" + path))
            open(dm, "w").write(txt.replace(pin, ("0" if pin[0] != "0" else "1") + pin[1:]))
            expect("an altered pin of " + draft, check(drafts, dm, wpt, fonts_manifest), draft + " does not hash")
            open(dm, "w").write("\n".join(l for l in txt.split("\n") if not l.endswith("\t" + draft + "\t" + path)))
            expect("a draft with no pin line (" + draft + ")", check(drafts, dm, wpt, fonts_manifest), draft + " is not in DRAFTS_SHA256")
        # (3) a manifest that lacks a font a page names
        names = manifest(fonts_manifest)
        keep = [l for l in lines if not l.endswith("  CSSTest/csstest-basic-regular.ttf")]
        open(m, "w").write("\n".join(keep))
        expect("a font a page names that is not pinned", check(drafts, drafts_manifest, wpt, m), "csstest-basic-regular.ttf, which is not in")
        # (4) a style sheet that names an unlisted font
        keep = [l for l in lines if not l.endswith("  baseline-diagnostic/BaselineDiagnostic.ttf")]
        open(m, "w").write("\n".join(keep))
        expect("a font of a style sheet that is not pinned", check(drafts, drafts_manifest, wpt, m), "BaselineDiagnostic.ttf, which is not in")
        # (5) a pinned font that is missing, and a draft that is missing (a copy of the trees with the files removed)
        cp = os.path.join(tmp, "wpt")
        os.makedirs(os.path.join(cp, "css"))
        shutil.copytree(os.path.join(wpt, PAGES), os.path.join(cp, PAGES))
        shutil.copytree(os.path.join(wpt, "fonts"), os.path.join(cp, "fonts"))
        os.remove(os.path.join(cp, "fonts", "Ahem.ttf"))
        expect("a missing pinned font", check(drafts, drafts_manifest, cp, fonts_manifest), "fonts/Ahem.ttf is not fetched")
        for draft, _ in DRAFTS:
            only = os.path.join(tmp, "drafts-" + draft)   # every draft but this one is present
            shutil.copytree(drafts, only)
            os.remove(os.path.join(only, draft))
            expect("a missing draft (" + draft + ")", check(only, drafts_manifest, wpt, fonts_manifest), draft + " is not fetched")
            with open(os.path.join(only, draft), "wb") as f:
                f.write(b"altered")
            expect("a draft whose bytes differ (" + draft + ")", check(only, drafts_manifest, wpt, fonts_manifest), draft + " does not hash")
        # (6) a font file whose bytes differ
        shutil.copy(os.path.join(wpt, "fonts", "Ahem.ttf"), os.path.join(cp, "fonts", "Ahem.ttf"))
        with open(os.path.join(cp, "fonts", "Ahem.ttf"), "ab") as f:
            f.write(b"\0")
        expect("a font whose bytes differ", check(drafts, drafts_manifest, cp, fonts_manifest), "fonts/Ahem.ttf does not hash")
        # (7) a page that names a font nobody pinned
        shutil.copy(os.path.join(wpt, "fonts", "Ahem.ttf"), os.path.join(cp, "fonts", "Ahem.ttf"))
        with open(os.path.join(cp, PAGES, "planted.html"), "w") as f:
            f.write("<style>@font-face { font-family: x; src: url(/fonts/Lato-Bold.ttf); }</style>")
        expect("a page that names an unpinned font", check(drafts, drafts_manifest, cp, fonts_manifest), "planted.html names fonts/Lato-Bold.ttf")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return problems


def main(argv):
    dest = os.path.join(ROOT, "third_party", "css")
    args = (os.path.join(dest, "drafts"), os.path.join(HERE, "DRAFTS_SHA256"), os.path.join(dest, "wpt"), os.path.join(HERE, "WPT_FONTS_SHA256"))
    if "--control" in argv:
        out = control(*args)
        what = "the gate shows each defect it is meant to catch"
    else:
        out = check(*args)
        what = "css-inline-3, css-text-5 and the fonts of the css-inline pages are as pinned"
    for line in out:
        print(line)
    if out:
        return 1
    print("check-wpt-fonts: %s" % what)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
