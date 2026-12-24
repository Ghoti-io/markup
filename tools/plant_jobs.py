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
"""Run independent pieces of a gate side by side, as many as make allows.

    for result in plant_jobs.each(items, work): ...

A gate that builds and runs one program after another holds the end of `make -j` for as long as all of them take: the longest list
of planted defects was one process of two and a half hours. ``each`` runs ``work(item)`` in threads (the work is in the programs it
starts) and gives the results in the order of the items.

How many run at once is make's to say. A recipe holds one job of `make -j`; GNU make 4.4 and later names its job pool in MAKEFLAGS
(`--jobserver-auth=fifo:PATH`), and one more piece runs for each job this takes from the pool, which it gives back when that piece
is done. So `make -j12` never runs more than twelve things, and `make` alone runs one. PLANT_JOBS=N in the environment says the
number instead, for a run without make or under one whose pool cannot be read.

Make knows nothing of memory. A piece that needs much of it says how much (``megabytes``), and no more pieces run at once than fit
in what is free when the first one starts, on the machine and in the control group (a container's limit).

Copyright 2026 by Corey Pennycuff
"""

import concurrent.futures
import os
import re


class Pool:
    """The jobs that may be taken beside the one this process holds."""

    def __init__(self):
        self.fd = None
        self.free = 0
        n = os.environ.get("PLANT_JOBS")
        if n:
            self.free = max(0, int(n) - 1)
            return
        found = re.search(r"--jobserver-auth=fifo:(\S+)", os.environ.get("MAKEFLAGS", ""))
        if found:
            try:
                self.fd = os.open(found.group(1), os.O_RDWR | os.O_NONBLOCK)
            except OSError:
                pass   # not a pool of ours to use: one piece at a time

    def side_by_side(self):
        return self.fd is not None or self.free > 0

    def take(self):
        """One more job, or None when there is none now."""
        if self.fd is not None:
            try:
                return os.read(self.fd, 1) or None
            except BlockingIOError:
                return None
        if self.free:
            self.free -= 1
            return b"+"
        return None

    def give(self, token):
        if self.fd is not None:
            os.write(self.fd, token)   # the byte that was read, as make asks
        else:
            self.free += 1

    def close(self):
        if self.fd is not None:
            os.close(self.fd)
            self.fd = None


def free_megabytes(meminfo="/proc/meminfo", group="/sys/fs/cgroup"):
    """The memory that can be taken now, by the machine and by the limit of the control group, or None where neither says."""
    said = []
    try:
        with open(meminfo) as f:
            said += [int(l.split()[1]) // 1024 for l in f if l.startswith("MemAvailable:")]
    except OSError:
        pass
    try:
        with open(os.path.join(group, "memory.max")) as most, open(os.path.join(group, "memory.current")) as now:
            limit = most.read().strip()
            if limit != "max":
                used = int(now.read())
                try:
                    with open(os.path.join(group, "memory.stat")) as f:   # files that were read are counted as used, and dropped when the room is needed
                        used -= sum(int(l.split()[1]) for l in f if l.startswith("inactive_file "))
                except OSError:
                    pass
                said.append(max(0, int(limit) - used) >> 20)
    except OSError:
        pass
    return min(said) if said else None


def each(items, work, megabytes=0):
    """The results of ``work`` for every item, in order. ``megabytes`` is the most memory one piece takes, when that is much. The first exception is raised when the pieces that run have ended; no other is started."""
    items = list(items)
    results = [None] * len(items)
    pool = Pool()
    running = {}   # future -> (index, the token it holds, None for this process's own job)
    failure = None
    following = 0
    free = free_megabytes() if megabytes else None
    most = len(items) if free is None else max(1, free // megabytes)
    try:
        with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, len(items))) as threads:
            while running or (following < len(items) and failure is None):
                while following < len(items) and failure is None and len(running) < most:
                    own = all(token is not None for _, token in running.values())
                    token = None if own else pool.take()
                    if not own and token is None:
                        break
                    running[threads.submit(work, items[following])] = (following, token)
                    following += 1
                # a job may come free elsewhere in make while the pieces here run on, so this looks again now and then
                done, _ = concurrent.futures.wait(running, timeout=0.5, return_when=concurrent.futures.FIRST_COMPLETED)
                for future in done:
                    index, token = running.pop(future)
                    if token is not None:
                        pool.give(token)
                    try:
                        results[index] = future.result()
                    except BaseException as e:   # raised below, when the tokens are back
                        failure = failure or e
    finally:
        pool.close()
    if failure is not None:
        raise failure
    return results
