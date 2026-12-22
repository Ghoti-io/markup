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
"""Plant the defects of a list one at a time, and show that the tests each names see it.

The tools/css/plant-*.py and tools/tree/plant-stamps.py are this procedure over a list each: they give the programs, the plants and the name of their gate.

For each plant a copy of src/ is made in a scratch directory (the working tree is never touched) and edited, the edited file is compiled alone and linked ahead of
the library's archive into the test programs the plant names, and each of those must fail. The **control** is the same with no edit, over every program the plants
name, and all of them must pass, or a failure would prove nothing of a plant.

The programs are compiled, the control's programs run, and the plants made side by side, as many as tools/plant_jobs.py is given; what is printed is in the order of the list. Every plant
of the list has a line, and the last line has their number.

Copyright 2026 by Corey Pennycuff
"""

import os
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.dirname(HERE))
import plant_jobs   # noqa: E402

# A planted program is given LIMIT seconds (PLANT_TIMEOUT in the environment), or SCALE times what the unedited one took on this host if that is more: the control
# is timed, so that a slow host (an emulator, a small board) is not read as a defect. The control itself is given CONTROL_LIMIT.
LIMIT = 900
SCALE = 4
CONTROL_LIMIT = 4 * 3600


class Stop(Exception):
    """The run can say nothing: a program or a plant that does not build, an anchor that is not there once."""


def conformance_file(name):
    return os.path.join(ROOT, "tools", "conformance", name)


def load_programs(programs, file_name):
    """``programs`` (key -> file under tests/unit/) and those of the file, when there is one (key TAB file)."""
    out = dict(programs)
    path = conformance_file(file_name)
    if os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            for line in f:
                if line.strip() and not line.startswith("#"):
                    key, source = line.rstrip("\n").split("\t")
                    out[key] = source
    return out


def load_plants(file_name):
    """The plants of a list: (name, file, [old text, ...], [new text, ...], [program, ...]). The lines of one name are the edits of one defect, in one file."""
    grouped = {}
    with open(conformance_file(file_name), encoding="utf-8") as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            name, rel, old, new, programs = line.rstrip("\n").split("\t")
            entry = grouped.setdefault(name, (rel, [], [], programs.split(",")))
            if entry[0] != rel:
                raise SystemExit("%s: %s edits two files" % (file_name, name))
            entry[1].append(old.replace("\\n", "\n"))
            entry[2].append(new.replace("\\n", "\n"))
    return [(name,) + entry for name, entry in grouped.items()]


def sh(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, errors="replace", **kw)


def as_list(text):
    return text if isinstance(text, list) else [text]


def run(argv, gate, label, programs, plants, directories=("css",), limit=LIMIT, hang_is_seen=False):
    """The exit status of a plant tool: 0 when every plant is caught and the control passes, 1 when not, 2 when the run says nothing.

    ``gate`` is the make target and ``label`` what the last line calls the list. A plant's file is under one of the ``directories`` of src/. ``hang_is_seen``: a
    program that does not finish in its limit has seen the plant (a defect of cost, a loop); without it such a run says nothing.
    """
    prefix, dep_pcs, archive = (os.environ.get(k) for k in ("PREFIX", "DEP_PCS", "ARCHIVE"))
    if not (prefix and dep_pcs and archive):
        sys.stderr.write("PREFIX, DEP_PCS and ARCHIVE must be set; the Makefile (%s) passes them\n" % gate)
        return 2
    limit = int(os.environ.get("PLANT_TIMEOUT", limit))
    archive = os.path.abspath(archive)
    generated = os.path.join(os.path.dirname(os.path.dirname(archive)), "generated")
    env = dict(os.environ, PKG_CONFIG_PATH=os.path.join(prefix, "share", "pkgconfig"))
    cflags = sh(["pkg-config", "--cflags"] + dep_pcs.split(), env=env).stdout.split()
    libs = sh(["pkg-config", "--libs"] + dep_pcs.split(), env=env).stdout.split()
    gtest = sh(["pkg-config", "--libs", "--cflags", "gtest", "gtest_main"], env=env).stdout.split()

    by_name = {p[0]: p for p in plants}
    if len(by_name) != len(plants):
        sys.stderr.write("%s: two plants have one name\n" % label)
        return 2
    asked = [n for n in argv[1:] if n != "control"]
    unknown = [n for n in asked if n not in by_name]
    if unknown:
        sys.stderr.write("no such plant: %s\n" % " ".join(unknown))
        return 2
    chosen = [by_name[n] for n in asked] if len(argv) > 1 else plants
    needed = {k for p in (chosen or plants) for k in p[4]}
    missing = sorted(needed - set(programs))
    if missing:
        sys.stderr.write("no such program: %s\n" % " ".join(missing))
        return 2
    keys = [k for k in programs if k in needed]

    scratch = tempfile.mkdtemp(prefix="plants-")
    took = {}

    def compile_program(key):
        done = sh(["g++", "-std=c++20", "-O1", "-g", "-c", "-I", os.path.join(ROOT, "include"), "-I", generated] + cflags
                  + [os.path.join(ROOT, "tests", "unit", programs[key]), "-o", os.path.join(scratch, key + ".o")])
        if done.returncode != 0:
            raise Stop("%s did not compile:\n%s" % (programs[key], done.stderr[-3000:]))

    def link(key, objects, work, name):
        exe = os.path.join(work, key)
        done = sh(["g++", "-o", exe, os.path.join(scratch, key + ".o")] + objects + [archive, "-lstdc++", "-lm", "-Wl,-rpath," + os.path.join(prefix, "lib", "ghoti.io")]
                  + libs + gtest + ["-Wl,--allow-multiple-definition"])
        if done.returncode != 0:
            raise Stop("%s did not link %s:\n%s" % (name, key, done.stderr[-3000:]))
        return exe

    def control(key):
        """What the unedited library's program said if it failed, or None."""
        exe = link(key, [], scratch, "control")
        start = time.monotonic()
        try:
            done = sh([exe, "--gtest_brief=1"], timeout=CONTROL_LIMIT, cwd=ROOT)
        except subprocess.TimeoutExpired:
            return "it did not finish in %d s" % CONTROL_LIMIT
        finally:
            took[key] = time.monotonic() - start
            os.unlink(exe)
        return None if done.returncode == 0 else (done.stdout + done.stderr)[-1500:]

    def plant(entry):
        """The programs that fail with the defect of ``entry``."""
        name, rel, old, new, must = entry
        work = os.path.join(scratch, "plant-" + name)
        try:
            shutil.copytree(os.path.join(ROOT, "src"), os.path.join(work, "src"))
            path = next((p for p in (os.path.join(work, "src", d, rel) for d in directories) if os.path.exists(p)), None)
            if path is None:
                raise Stop("plant %s: there is no %s" % (name, rel))
            with open(path, encoding="utf-8") as f:
                text = f.read()
            for o in as_list(old):
                if text.count(o) != 1:
                    raise Stop("plant %s: the text is in %s %d times, not once" % (name, rel, text.count(o)))
            for o, n in zip(as_list(old), as_list(new)):
                text = text.replace(o, n)
            with open(path, "w", encoding="utf-8") as f:
                f.write(text)
            obj = os.path.join(work, "plant.o")
            done = sh(["cc", "-std=c17", "-O2", "-fPIC", "-fvisibility=hidden", "-DGMARK_BUILD", "-w", "-I", os.path.join(ROOT, "include"), "-I", generated,
                       "-I", os.path.dirname(path), "-I", os.path.join(work, "src", "css"), "-I", os.path.join(work, "src", "tree")] + cflags + ["-c", path, "-o", obj])
            if done.returncode != 0:
                raise Stop("plant %s did not compile:\n%s" % (name, done.stderr[-3000:]))
            failed = []
            for key in keys:
                if key not in must:
                    continue
                exe = link(key, [obj], work, "plant " + name)
                allowed = max(limit, SCALE * took[key])
                try:
                    bad = sh([exe, "--gtest_brief=1"], timeout=allowed, cwd=ROOT).returncode != 0
                except subprocess.TimeoutExpired:
                    if not hang_is_seen:
                        raise Stop("plant %s: %s did not finish in %d s, which is neither a catch nor a miss (PLANT_TIMEOUT=seconds gives it more)" % (name, key, allowed))
                    bad = True
                if bad:
                    failed.append(key)
            return failed
        finally:
            shutil.rmtree(work, ignore_errors=True)

    try:
        plant_jobs.each(keys, compile_program)
        failures = 0
        said = dict(zip(keys, plant_jobs.each(keys, control)))
        bad = [k for k in keys if said[k] is not None]
        if bad:
            for k in bad:
                sys.stderr.write("control %s:\n%s\n" % (k, said[k]))
            print("control: FAILED, the unedited library does not pass %s" % ", ".join(bad))
            failures += 1
        else:
            print("control: passes")
        for entry, failed in zip(chosen, plant_jobs.each(chosen, plant)):
            missed = [k for k in entry[4] if k not in failed]
            if missed:
                print("plant %s: NOT CAUGHT by %s (failed: %s)" % (entry[0], ", ".join(missed), ", ".join(failed) or "nothing"))
                failures += 1
            else:
                print("plant %s: caught by %s" % (entry[0], ", ".join(failed)))
        print("%s: %s (%d plants)" % (label, "all caught, control passes" if failures == 0 else "%d problems" % failures, len(chosen)))
        return 0 if failures == 0 else 1
    except Stop as e:
        sys.stderr.write("%s\n" % e)
        return 2
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
