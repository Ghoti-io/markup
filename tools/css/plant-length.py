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
"""Plant a defect in the arithmetic of lengths and in a property's calculation tree, and show the length gates fail.

    PREFIX=... DEP_PCS=... ARCHIVE=... tools/css/plant-length.py [name ...]

A gate that has never failed has not been shown to be able to. Each plant is a line of tools/conformance/CSS_LENGTH_PLANTS: one edit to one file of
src/css/, made in a copy of src/ in a scratch directory (the working tree is never touched). The edited file is compiled alone and linked ahead of the
library's archive into the driver of the gates (tools/css/length_audit.cpp), and the gate the plant names is run on it: it must fail, and its message
must name the class (the audit) or the property (the tree gate) the plant perturbs. The **control** is the same with no edit: both gates must pass.

Columns (tab separated): name, file under src/css/, the text (exactly once, \\n is a line feed), what replaces it, the gate (`audit` or `tree`), the
class (for the audit: it is run alone, `--classes`) or the property (for the tree gate) that the failure must name.

The plants run side by side in the jobs of make (tools/plant_jobs.py); what is printed is in the order of the list.
"""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.dirname(HERE))
import plant_jobs   # noqa: E402


class Stop(Exception):
    """The run can say nothing: a plant that does not build, an anchor that is not there once."""


def sh(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, errors="replace", **kw)


def load_plants():
    plants = []
    with open(os.path.join(ROOT, "tools", "conformance", "CSS_LENGTH_PLANTS"), encoding="utf-8") as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            name, rel, old, new, gate, target = line.rstrip("\n").split("\t")
            plants.append((name, rel, old.replace("\\n", "\n"), new.replace("\\n", "\n"), gate, target))
    return plants


def main(argv):
    prefix, dep_pcs, archive = (os.environ.get(k) for k in ("PREFIX", "DEP_PCS", "ARCHIVE"))
    if not (prefix and dep_pcs and archive):
        sys.stderr.write("PREFIX, DEP_PCS and ARCHIVE must be set; the Makefile (check-css-length-plants) passes them\n")
        return 2
    archive = os.path.abspath(archive)
    generated = os.path.join(os.path.dirname(os.path.dirname(archive)), "generated")
    env = dict(os.environ, PKG_CONFIG_PATH=os.path.join(prefix, "share", "pkgconfig"))
    cflags = sh(["pkg-config", "--cflags"] + dep_pcs.split(), env=env).stdout.split()
    libs = sh(["pkg-config", "--libs"] + dep_pcs.split(), env=env).stdout.split()
    plants = load_plants()
    names = argv[1:] or ["control"] + [p[0] for p in plants]
    unknown = [n for n in names if n not in [p[0] for p in plants] + ["control"]]
    if unknown:
        sys.stderr.write("no such plant: %s\n" % " ".join(unknown))
        return 2
    scratch = tempfile.mkdtemp(prefix="css-length-plants-")
    try:
        driver = os.path.join(scratch, "driver.o")
        done = sh(["g++", "-std=c++20", "-O1", "-c", "-I", os.path.join(ROOT, "include"), "-I", generated] + cflags
                  + [os.path.join(ROOT, "tools", "css", "length_audit.cpp"), "-o", driver])
        if done.returncode != 0:
            sys.stderr.write(done.stderr[-3000:])
            return 2

        def attempt(name):
            """One plant, or the control: (whether it is as it must be, its line, what the gate said when it is not)."""
            plant = next((p for p in plants if p[0] == name), None)
            work = os.path.join(scratch, name)
            os.makedirs(work)
            objs = []
            if plant:
                _, rel, old, new, _gate, _target = plant
                shutil.copytree(os.path.join(ROOT, "src"), os.path.join(work, "src"))
                path = os.path.join(work, "src", "css", rel)
                text = open(path, encoding="utf-8").read()
                if text.count(old) != 1:
                    raise Stop("plant %s: the text is in %s %d times, not once" % (name, rel, text.count(old)))
                open(path, "w", encoding="utf-8").write(text.replace(old, new))
                obj = os.path.join(work, "plant.o")
                done = sh(["cc", "-std=c17", "-O2", "-fPIC", "-fvisibility=hidden", "-DGMARK_BUILD", "-w", "-I", os.path.join(ROOT, "include"),
                           "-I", generated, "-I", os.path.join(work, "src", "css"), "-I", os.path.join(work, "src", "tree")] + cflags + ["-c", path, "-o", obj])
                if done.returncode != 0:
                    raise Stop("plant %s did not compile:\n%s" % (name, done.stderr[-3000:]))
                objs = [obj]
            exe = os.path.join(work, "length-audit")
            done = sh(["g++", "-o", exe, driver] + objs + [archive, "-lstdc++", "-lm", "-Wl,-rpath," + os.path.join(prefix, "lib", "ghoti.io")]
                      + libs + ["-Wl,--allow-multiple-definition"])
            if done.returncode != 0:
                raise Stop("plant %s did not link:\n%s" % (name, done.stderr[-3000:]))
            audit = [sys.executable, os.path.join(HERE, "length-audit.py"), "--exe", exe]
            tree = [sys.executable, os.path.join(HERE, "check-length-tree.py"), "--exe", exe]
            if not plant:
                bad = [g for g, cmd in (("audit", audit), ("tree", tree)) if sh(cmd, cwd=ROOT).returncode != 0]
                if bad:
                    return False, "control: FAILED, the unedited library does not pass the %s gate" % " and ".join(bad), ""
                return True, "control: both gates pass", ""
            gate, target = plant[4], plant[5]
            # the boundary ties are a part of the `tie` class, reported and bounded on their own row (`tie-edge`)
            cmd = audit + ["--classes", "tie" if target == "tie-edge" else target] if gate == "audit" else tree
            run = sh(cmd, cwd=ROOT)
            shutil.rmtree(work, ignore_errors=True)
            if run.returncode == 1 and (target + ":") in run.stderr:
                return True, "%s: seen to fail (%s gate: %s)" % (name, gate, target), ""
            return False, "%s: NOT SEEN: the %s gate exited %d and did not name %s" % (name, gate, run.returncode, target), run.stderr[-1500:]

        done = plant_jobs.each(names, attempt)
        for _good, line, said in done:
            print(line)
            sys.stderr.write(said)
        failures = sum(1 for good, _line, _said in done if not good)
        print("length plants: %s (%d plants)" % ("all caught" if failures == 0 else "%d problems" % failures, sum(1 for n in names if n != "control")))
        return 1 if failures else 0
    except Stop as e:
        sys.stderr.write("%s\n" % e)
        return 2
    finally:
        shutil.rmtree(scratch, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
