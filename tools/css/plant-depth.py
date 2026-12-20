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
"""Plant a defect in what keeps the work of a deep tree linear (the adapter's walk answers and its order of two elements, the computed layer's kept chain and per-element notes, the scoping roots, what `:host-context()` found, the tree's depth and heights, the ids a shape is referred to by, the targets of a subtree's animations, the flush of many targets and the tracker's entries by element) and show the tests that must see it fail.

    PREFIX=... DEP_PCS=... ARCHIVE=... tools/css/plant-depth.py [name ...]

A gate that has never failed has not been shown to be able to. Each plant is a line of tools/conformance/CSS_DEPTH_PLANTS: one edit (or the edits of one defect, as lines of one name) to one
file under src/, made in a copy of src/ in a scratch directory (the working tree is never touched). The edited file is compiled alone and linked ahead of the library's archive into the
test programs the plant names, which are run; each must fail. The **control** is the same procedure with no edit, and all programs must pass.

Columns (tab separated): name, file under src/, the text (exactly once), what replaces it (\\n is a line feed), the programs that must fail (comma separated, a key of PROGRAMS).
"""
import os
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))

PROGRAMS = {"walks": "test_css_markup_walks.cpp", "computed": "test_cssom_computed_depth.cpp", "tree": "test_tree_depth_memo.cpp",
            "sheet": "test_css_sheet.cpp",
            "version": "test_cssom_computed_version.cpp", "cmap": "test_css_custom_map.cpp",
            "svg": "test_cssom_svg_shape.cpp", "anim_world": "test_anim_world.cpp",
            "transition": "test_cssom_transition.cpp"}


# A planted program is given LIMIT seconds, or SCALE times what the unedited one took on this host if that is more: the control is timed, so that
# a slow host (an emulator, a small board) is not read as a defect. The control itself is given CONTROL_LIMIT.
LIMIT = 120
SCALE = 4
CONTROL_LIMIT = 4 * 3600


def load_plants():
    grouped = {}
    order = []
    with open(os.path.join(ROOT, "tools", "conformance", "CSS_DEPTH_PLANTS"), encoding="utf-8") as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            name, rel, old, new, programs = line.rstrip("\n").split("\t")
            if name not in grouped:
                grouped[name] = (rel, [], [], programs.split(","))
                order.append(name)
            if grouped[name][0] != rel:
                raise SystemExit("CSS_DEPTH_PLANTS: %s edits two files" % name)
            grouped[name][1].append(old.replace("\\n", "\n"))
            grouped[name][2].append(new.replace("\\n", "\n"))
    return [(n, grouped[n][0], grouped[n][1] if len(grouped[n][1]) > 1 else grouped[n][1][0], grouped[n][2] if len(grouped[n][2]) > 1 else grouped[n][2][0], grouped[n][3]) for n in order]


def sh(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, errors="replace", **kw)

def main(argv):
    prefix, dep_pcs, archive = (os.environ.get(k) for k in ("PREFIX", "DEP_PCS", "ARCHIVE"))
    if not (prefix and dep_pcs and archive):
        sys.stderr.write("PREFIX, DEP_PCS and ARCHIVE must be set; the Makefile (check-css-depth-plants) passes them\n")
        return 2
    archive = os.path.abspath(archive)
    generated = os.path.join(os.path.dirname(os.path.dirname(archive)), "generated")
    env = dict(os.environ, PKG_CONFIG_PATH=os.path.join(prefix, "share", "pkgconfig"))
    cflags = sh(["pkg-config", "--cflags"] + dep_pcs.split(), env=env).stdout.split()
    libs = sh(["pkg-config", "--libs"] + dep_pcs.split(), env=env).stdout.split()
    gtest = sh(["pkg-config", "--libs", "--cflags", "gtest", "gtest_main"], env=env).stdout.split()
    programs_all = PROGRAMS
    PLANT_LIST = load_plants()
    needed = {k for p in PLANT_LIST for k in p[4]}
    programs_all = {k: v for k, v in programs_all.items() if k in needed}
    names = argv[1:] or [p[0] for p in PLANT_LIST]
    names = ["control"] + [n for n in names if n != "control"]   # the plants' time limits are measured from it
    unknown = [n for n in names if n not in [p[0] for p in PLANT_LIST] + ["control"]]
    if unknown:
        sys.stderr.write("no such plant: %s\n" % " ".join(unknown))
        return 2
    scratch = tempfile.mkdtemp(prefix="css-depth-plants-")
    try:
        objects = {}
        for key, source in programs_all.items():
            obj = os.path.join(scratch, key + ".o")
            done = sh(["g++", "-std=c++20", "-O1", "-g", "-c", "-I", os.path.join(ROOT, "include"), "-I", generated] + cflags
                      + [os.path.join(ROOT, "tests", "unit", source), "-o", obj])
            if done.returncode != 0:
                sys.stderr.write(done.stderr[-3000:])
                return 2
            objects[key] = obj
        failures = 0
        took = {}
        for name in names:
            plant = next((p for p in PLANT_LIST if p[0] == name), None)
            work = os.path.join(scratch, name)
            os.makedirs(work)
            objs = []
            if plant:
                _, rel, old, new, _must = plant
                olds, news = (old, new) if isinstance(old, list) else ([old], [new])
                shutil.copytree(os.path.join(ROOT, "src"), os.path.join(work, "src"))
                path = os.path.join(work, "src", rel)
                text = open(path, encoding="utf-8").read()
                for o_ in olds:
                    if text.count(o_) != 1:
                        sys.stderr.write("plant %s: the text is in %s %d times, not once\n" % (name, rel, text.count(o_)))
                        return 2
                for o_, n_ in zip(olds, news):
                    text = text.replace(o_, n_)
                open(path, "w", encoding="utf-8").write(text)
                obj = os.path.join(work, "plant.o")
                done = sh(["cc", "-std=c17", "-O2", "-fPIC", "-fvisibility=hidden", "-DGMARK_BUILD", "-w", "-I", os.path.join(ROOT, "include"),
                           "-I", generated, "-I", os.path.dirname(path)] + cflags + ["-c", path, "-o", obj])
                if done.returncode != 0:
                    sys.stderr.write("plant %s did not compile:\n%s" % (name, done.stderr[-3000:]))
                    return 2
                objs = [obj]
            failed = []
            for key, tobj in objects.items():
                if plant and key not in plant[4]:
                    continue
                exe = os.path.join(work, key)
                done = sh(["g++", "-o", exe, tobj] + objs + [archive, "-lstdc++", "-lm", "-Wl,-rpath," + os.path.join(prefix, "lib", "ghoti.io")]
                          + libs + gtest + ["-Wl,--allow-multiple-definition"])
                if done.returncode != 0:
                    sys.stderr.write("plant %s did not link %s:\n%s" % (name, key, done.stderr[-3000:]))
                    return 2
                # a defect of this kind can cost a power of the depth: a program that does not finish in its limit has seen it
                limit = max(LIMIT, SCALE * took[key]) if plant else CONTROL_LIMIT
                start = time.monotonic()
                try:
                    done = sh([exe, "--gtest_brief=1"], timeout=limit, cwd=ROOT).returncode != 0
                except subprocess.TimeoutExpired:
                    done = True
                if not plant:
                    took[key] = time.monotonic() - start
                if done:
                    failed.append(key)
            if not plant:
                if failed:
                    print("control: FAILED, the unedited library does not pass %s" % ", ".join(failed))
                    failures += 1
                else:
                    print("control: passes")
                continue
            missing = [k for k in plant[4] if k not in failed]
            if missing:
                print("plant %s: NOT CAUGHT by %s (failed: %s)" % (name, ", ".join(missing), ", ".join(failed) or "nothing"))
                failures += 1
            else:
                print("plant %s: caught by %s" % (name, ", ".join(failed)))
        print("depth plants: %s" % ("all caught, control passes" if failures == 0 else "%d problems" % failures))
        return 0 if failures == 0 else 1
    finally:
        shutil.rmtree(scratch, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
