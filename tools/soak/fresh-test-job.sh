#!/bin/sh
# SPDX-License-Identifier: LGPL-3.0-only
#
# `suite/install.sh --test` for markup, as one job on a build host, from a tree that has no third_party/ (a copy of what git
# tracks, so a fresh clone's state): the dependencies are built and installed into $PREFIX, every tools/*/fetch.sh
# runs (network), the pins are checked (tools/consumer/check-pins.sh), and `make test` runs, gates included.
#
# The job directory is $JOB and holds src/<library> for cutil, security, chron, unicode, regex, math, text and markup (text for the tests only); PREFIX names an empty
# prefix and RESULTS (default $JOB/results) the directory the results go to:
#
#   JOB=DIR PREFIX=DIR/prefix sh DIR/src/markup/tools/soak/fresh-test-job.sh
set -u
R=${RESULTS:-$JOB/results}
mkdir -p "$R"
cd "$JOB/src" || exit 1
for l in cutil security chron unicode regex math text; do
	make -C "$l" -j8 install PREFIX="$PREFIX" > "$R/dep-$l.log" 2>&1 || { echo "dependency $l failed"; tail -20 "$R/dep-$l.log"; exit 1; }
done
cd markup || exit 1
test ! -d third_party || { echo "third_party/ exists: not a fresh tree"; exit 1; }
for f in tools/*/fetch.sh; do
	echo "== $f"
	sh "$f" > "$R/fetch-$(basename "$(dirname "$f")").log" 2>&1 || { echo "FETCH FAILED"; tail -5 "$R/fetch-$(basename "$(dirname "$f")").log"; exit 1; }
done
sh tools/consumer/check-pins.sh . || exit 1
# Every gate of make test runs; none of them asks a reference in a container.
make -j8 test PREFIX="$PREFIX" > "$R/make-test.log" 2>&1
rc=$?
echo "make test exit $rc"
tail -40 "$R/make-test.log"
exit $rc
