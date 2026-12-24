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
"""What the suites say of a runner that is killed or fails, each seen once with a runner planted to do it, and how many runners run at once."""

import contextlib
import io
import os
import sys
import tempfile
import threading
import time
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import css_computed_suite   # noqa: E402
import css_conditions_suite   # noqa: E402
import css_cssom_script_suite as script   # noqa: E402
import css_cssom_suite   # noqa: E402
import css_mixins_suite   # noqa: E402
import css_property_suite   # noqa: E402
import css_selector_dom_suite   # noqa: E402
import css_selector_suite   # noqa: E402
import css_values_suite   # noqa: E402
import css_variables_suite   # noqa: E402
import html_encoding_suite   # noqa: E402
import html_serializer_suite   # noqa: E402
import html_tree_suite   # noqa: E402
import runner_process   # noqa: E402

KILLED = 'the runner was ended by SIGKILL; nothing in the runner sends that signal, and the likely cause is memory'
PROGRAM = b''.join(b'P\tpage-%02d.html\t0\t1\nO\ttest\t0\n' % i for i in range(14))


class Planted(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.where = scratch.name
        self.killed = self.runner('killed', 'cat > /dev/null; kill -KILL $$')
        self.failed = self.runner('failed', 'cat > /dev/null; exit 3')

    def runner(self, name, body):
        path = os.path.join(self.where, name)
        with open(path, 'w') as f:
            f.write('#!/bin/sh\n%s\n' % body)
        os.chmod(path, 0o755)
        return path

    def said(self, call):
        """What ``call`` prints and ends with: the suites print and leave, or raise SystemExit with the text."""
        out = io.StringIO()
        end = ''
        with contextlib.redirect_stdout(out):
            try:
                call()
            except SystemExit as e:
                end = str(e.code)
        return out.getvalue() + end


class Suites(Planted):
    def both(self, call):
        self.assertIn(KILLED, self.said(lambda: call(self.killed)))
        self.assertIn('the runner exited with status 3', self.said(lambda: call(self.failed)))

    def test_functions(self):
        calls = {
            css_computed_suite: lambda r: css_computed_suite.ask(r, {}, []),
            css_property_suite: lambda r: css_property_suite.run_runner(r, []),
            css_selector_dom_suite: lambda r: css_selector_dom_suite.run_runner(r, 'fixture', []),
            css_selector_suite: lambda r: css_selector_suite.run_runner(r, []),
            css_values_suite: lambda r: css_values_suite.run_runner(r, []),
            html_encoding_suite: lambda r: html_encoding_suite.run_batch(r, []),
        }
        for suite, call in calls.items():
            with self.subTest(suite.__name__):
                self.both(call)

    def test_programs(self):
        """The suites whose main() starts the runner."""
        for name, text in (('media.json', '[]'), ('declaration.tsv', '')):
            with open(os.path.join(self.where, name), 'w') as f:
                f.write(text)
        for suite in (css_conditions_suite, css_cssom_suite):
            def call(runner):
                with mock.patch.object(sys, 'argv', [suite.__name__, self.where, runner, os.devnull, os.devnull]):
                    sys.exit(suite.main())
            with self.subTest(suite.__name__):
                self.both(call)

    def test_kept_messages(self):
        """The suites that keep what the runner said for the report of the case."""
        for suite in (html_tree_suite, html_serializer_suite):
            def call(runner):
                suite.run_batch(runner, ['x'])
                print(suite.LAST_STDERR)
            with self.subTest(suite.__name__):
                self.both(call)

    def test_conversations(self):
        """The suites that write to a runner and read its answer, one at a time: the runner ends in the middle."""
        for suite in (css_mixins_suite, css_variables_suite):
            for body, want in (('kill -KILL $$', KILLED.split(' ', 2)[2]), ('exit 3', 'exited with status 3')):
                with self.subTest(suite.__name__, want=want):
                    made = []

                    def call():
                        made.append(suite.Runner(self.runner('gone', body)))
                        made[0].line()
                    self.assertIn('the runner stopped answering: it ' + want, self.said(call))
                    made[0].p.stdin.close()
                    made[0].p.stdout.close()


class Script(Planted):
    def run_with(self, runner, jobs='1'):
        with mock.patch.dict(os.environ, {'CSSOM_RUNNER_JOBS': jobs}):
            return script.run_processes(runner, PROGRAM, dict(os.environ))

    def test_killed_part_of_the_way(self):
        runner = self.runner('part', r"cat > /dev/null; printf 'R\tpage-00.html\t0\tPASS\nR\tpage-01.html\t0\tPASS\n'; kill -KILL $$")
        said, bad = self.run_with(runner)
        self.assertEqual(said.count(b'PASS'), 2)
        self.assertEqual(len(bad), 1)
        self.assertIn(KILLED, bad[0])
        self.assertIn('it had 14 pages, the last it answered for is page-01.html, and these are left, in order: page-02.html, ', bad[0])
        self.assertTrue(bad[0].endswith('page-11.html and 2 more'), bad[0])

    def test_failed_before_the_first(self):
        _, bad = self.run_with(self.failed)
        self.assertIn('the runner exited with status 3; it had 14 pages, it answered for none', bad[0])

    def test_each_process_is_named(self):
        _, bad = self.run_with(self.killed, '3')
        self.assertEqual(len(bad), 3)


class HowMany(unittest.TestCase):
    def test_ended(self):
        self.assertIsNone(runner_process.ended(0))
        self.assertEqual(runner_process.ended(1), 'exited with status 1')
        self.assertEqual(runner_process.ended(-11), 'was ended by SIGSEGV')
        self.assertIn('memory', runner_process.ended(137))   # a shell between

    def test_memory_and_threads(self):
        self.assertEqual(runner_process.how_many(8, 256, 100000), 8)
        self.assertEqual(runner_process.how_many(8, 256, 1024), 4)
        self.assertEqual(runner_process.how_many(8, 256, 10), 1)

    def test_the_variable_wins(self):
        with mock.patch.dict(os.environ, {'CSSOM_RUNNER_JOBS': '5'}), mock.patch.object(runner_process.plant_jobs, 'free_megabytes', lambda: 1):
            self.assertEqual(runner_process.script_jobs(), 5)
        with mock.patch.dict(os.environ), mock.patch.object(runner_process.plant_jobs, 'free_megabytes', lambda: 1):
            os.environ.pop('CSSOM_RUNNER_JOBS', None)
            self.assertEqual(runner_process.script_jobs(), 1)

    def test_cache_that_can_be_dropped_is_free(self):
        with tempfile.TemporaryDirectory() as d:
            for name, text in (('memory.max', '%d' % (1000 << 20)), ('memory.current', '%d' % (900 << 20)), ('memory.stat', 'anon 1\ninactive_file %d\n' % (600 << 20)), ('meminfo', '')):
                with open(os.path.join(d, name), 'w') as f:
                    f.write(text)
            self.assertEqual(runner_process.plant_jobs.free_megabytes(os.path.join(d, 'meminfo'), d), 700)

    def test_slots_are_shared(self):
        with tempfile.TemporaryDirectory() as d:
            slots = os.path.join(d, 'slots')
            runner_process.make_slots(slots, 2)
            now, most, lock = [0], [0], threading.Lock()

            def hold():
                with runner_process.slot():
                    with lock:
                        now[0] += 1
                        most[0] = max(most[0], now[0])
                    time.sleep(0.05)
                    with lock:
                        now[0] -= 1
            with mock.patch.dict(os.environ, {'RUNNER_SLOTS': slots}):
                threads = [threading.Thread(target=hold) for _ in range(6)]
                for t in threads:
                    t.start()
                for t in threads:
                    t.join()
            self.assertEqual(most[0], 2)


if __name__ == '__main__':
    unittest.main()
