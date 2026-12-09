#!/bin/sh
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
#
# Hold the flag stamps of the Makefile to what they are for: a stamp is rewritten when a flag changes and on nothing else.
#
#   PREFIX=<the prefix the library is built with> tools/check-flag-stamp.sh      (make check-flag-stamp)
#
# The flags that make up the stamp come from `pkg-config`, whose `--libs` ends with a space on one host and not on another, and a stamp that differed by that space made a host that
# had not built the tree rebuild every object. The check makes each of the four stamps with one spelling of the include flags, again with the same flags spaced differently (the stamp
# must not move) and again with another flag (the stamp must move: the control that shows the comparison can see a change). It builds nothing but the stamps, which it puts in a scratch directory (the tree's own are not touched).
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
fail=0

for var in FLAGS_STAMP ASAN_FLAGS_STAMP TSAN_FLAGS_STAMP FUZZ_FLAGS_STAMP; do
	stamp=$scratch/$var
	mk() { make -s -C "$root" ${PREFIX:+PREFIX="$PREFIX"} "$var=$stamp" INCLUDE="$1" "$stamp"; }
	mk '-I/a/include  -I/b/include '
	[ -f "$stamp" ] || { echo "check-flag-stamp: $var was not made" >&2; exit 1; }
	before=$(stat -c '%i %y' "$stamp")
	sleep 1
	mk ' -I/a/include -I/b/include'
	if [ "$(stat -c '%i %y' "$stamp")" != "$before" ]; then
		echo "check-flag-stamp: $var was rewritten for a flag spelled with other whitespace" >&2
		fail=1
	fi
	mk '-I/a/include -I/c/include'
	if [ "$(stat -c '%i %y' "$stamp")" = "$before" ]; then
		echo "check-flag-stamp: $var was not rewritten for another flag (the check cannot see a change)" >&2
		fail=1
	fi
done
[ $fail = 0 ] || exit 1
echo "check-flag-stamp: the four stamps ignore whitespace and see a flag"
