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
"""What a gate says of a runner that did not end well, and how many runners fit in the memory there is.

    said = runner_process.ended(done.returncode)      # None, 'exited with status 3', 'was ended by SIGKILL ...'

A runner that the kernel kills for memory says nothing itself, and "it failed" sends a reader to look for a defect in the library. So a gate says how the
process ended, and of SIGKILL what it most often is.

    with runner_process.slot():                       # one of the runners that several gates side by side may have at once
        ...

Copyright 2026 by Corey Pennycuff
"""

import contextlib
import fcntl
import os
import signal
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import plant_jobs   # noqa: E402

# The most memory one process of css_cssom_script_suite.c takes, in megabytes. The process says its peak and the suite fails above this, so the number of processes rests on a size that is held.
SCRIPT_RUNNER_MB = 100

# What a suite's own process takes beside its runners, at most, in megabytes: css_cssom_script_suite.py reads two records of the browsers' answers.
SUITE_MB = 288

KILLED = '; nothing in the runner sends that signal, and the likely cause is memory: the kernel kills a process when the machine or the control group (a container\'s limit) has none left'


def ended(status):
    """How a process with this ``returncode`` of subprocess ended, as words that follow "the runner"; None when it ended well."""
    if status == 0:
        return None
    if status is None:
        return 'closed its output and still runs'
    # a shell between gives 128 and the number of the signal
    number = -status if status < 0 else status - 128 if status - 128 in (signal.SIGKILL, signal.SIGSEGV, signal.SIGABRT, signal.SIGBUS, signal.SIGTERM) else 0
    if not number:
        return 'exited with status %d' % status
    try:
        name = signal.Signals(number).name
    except ValueError:
        name = 'signal %d' % number
    return 'was ended by %s%s' % (name, KILLED if number == signal.SIGKILL else '')


def how_many(threads, megabytes, free=None):
    """How many processes that need ``megabytes`` each to run at once: ``threads``, or as many as fit in the memory that is free, and always one."""
    free = plant_jobs.free_megabytes() if free is None else free
    return max(1, threads if free is None else min(threads, free // megabytes))


def script_jobs(free=None):
    """How many processes of css_cssom_script_suite.c to run at once: CSSOM_RUNNER_JOBS, or by default the machine's threads less two, at most eight, and no more than fit in the memory."""
    n = os.environ.get('CSSOM_RUNNER_JOBS')
    return max(1, int(n)) if n else how_many(max(1, min(8, (os.cpu_count() or 2) - 2)), SCRIPT_RUNNER_MB, free)


def make_slots(where, n):
    """Make the directory ``where`` with ``n`` slots, for gates that are given its name in RUNNER_SLOTS."""
    os.makedirs(where)
    for k in range(n):
        open(os.path.join(where, str(k)), 'w').close()


@contextlib.contextmanager
def slot():
    """Hold one of the slots of RUNNER_SLOTS while a runner runs; without that variable there is nothing to share. A lock of the kernel, so a gate that is killed holds none."""
    where = os.environ.get('RUNNER_SLOTS')
    if not where:
        yield
        return
    files = [open(os.path.join(where, n)) for n in sorted(os.listdir(where))]
    try:
        held = None
        while held is None:
            for f in files:
                try:
                    fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
                    held = f
                    break
                except BlockingIOError:
                    pass
            else:
                time.sleep(0.1)
        yield
    finally:
        for f in files:
            f.close()
