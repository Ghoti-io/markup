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
"""Run the queued controls of a gate side by side and show that each is caught.

    tools/conformance/run_controls.py QUEUE

QUEUE is a directory with one file for each control, in the order of their names: the fields of it end in a NUL and are the control's name, the text (a basic
regular expression, as grep reads it) its output has to have, one its output must not have (or nothing), and the words of the command. The command has to fail
and say the text; with no text it has to pass. As many run at once as tools/plant_jobs.py is given (the runners they start share RUNNER_SLOTS, runner_process.py), and each line is printed in the order of the queue. The
first one that is not caught is shown with the end of what it said, and the status is 1.

Copyright 2026 by Corey Pennycuff
"""

import os
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import plant_jobs   # noqa: E402
import runner_process   # noqa: E402


def says(text, pattern):
    return subprocess.run(["grep", "-q", "-e", pattern], input=text, stdout=subprocess.DEVNULL).returncode == 0


def control(path):
    """(the name, what is wrong or None, what the command said)."""
    with open(path, "rb") as f:
        name, want, refuse, *command = f.read().split(b"\0")[:-1]
    done = subprocess.run(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    wrong = None
    if not want:
        if done.returncode != 0:
            wrong = "it does not pass: the gate %s" % runner_process.ended(done.returncode)
    elif done.returncode == 0 or not says(done.stdout, want):
        wrong = "the gate %s and did not say '%s'" % (runner_process.ended(done.returncode) or "passed", os.fsdecode(want))
    if wrong is None and refuse and says(done.stdout, refuse):
        wrong = "the gate said '%s'" % os.fsdecode(refuse)
    return os.fsdecode(name), wrong, done.stdout.decode("utf-8", "replace"), bool(want)


def main(argv):
    queue = sorted(os.path.join(argv[1], n) for n in os.listdir(argv[1]))
    if not queue:
        sys.stderr.write("no control is queued\n")
        return 1
    status = 0
    with tempfile.TemporaryDirectory() as scratch:
        # each gate would start as many runners as the machine holds, and as many gates run at once: they share one number of runners
        os.environ["RUNNER_SLOTS"] = os.path.join(scratch, "slots")
        # half of the memory is for the runners and half for the gates themselves
        free = plant_jobs.free_megabytes()
        runner_process.make_slots(os.environ["RUNNER_SLOTS"], runner_process.script_jobs(None if free is None else free // 2))
        ran = plant_jobs.each(queue, control, 2 * runner_process.SUITE_MB)
    for name, wrong, text, fails in ran:
        if wrong is None:
            print("control %s: %s" % (name, "caught" if fails else "passes"))
        else:
            status = 1
            sys.stdout.flush()
            sys.stderr.write("control %s: %s\n%s\n" % (name, wrong, "\n".join(text.split("\n")[-31:])))
    print("%d controls run" % len(queue))
    return status


if __name__ == "__main__":
    sys.exit(main(sys.argv))
