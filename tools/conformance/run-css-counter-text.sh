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
# Score counter text against the counter style reference tests of the pinned web-platform-tests (tools/css/extract-wpt-counter-text.py). Every failure is a line of
# CSS_COUNTER_EXCEPTIONS; the pages that are not read are UNSCORED_COUNTER_TEXT, one line a page with the reason. Then hold the library to the recorded answers of Chromium and Firefox
# (tools/css/check-counter-answers.py). --regenerate writes the list of unread pages; --controls shows the gate fails.

set -e

root=$(cd "$(dirname "$0")/../.." && pwd)
. "$root/tools/conformance/lib.sh"
wpt=${CSS_PROPERTY_WPT:-$root/third_party/css/wpt}
[ -d "$wpt/css/css-counter-styles" ] || { echo "the pinned pages are not in third_party/css/wpt. Fetch them:  tools/css/fetch.sh" >&2; exit 1; }
command -v python3 >/dev/null 2>&1 || { echo "python3 is needed (tools/css/extract-wpt-counter-text.py)" >&2; exit 1; }
[ -n "$PREFIX" ] || { echo "PREFIX must be set, as for any build here" >&2; exit 1; }
[ -n "$DEP_PCS" ] || { echo "DEP_PCS must be set; the Makefile passes it" >&2; exit 1; }
cflags=$(PKG_CONFIG_PATH="$PREFIX/share/pkgconfig" pkg-config --cflags $DEP_PCS)
libs=$(PKG_CONFIG_PATH="$PREFIX/share/pkgconfig" pkg-config --libs $DEP_PCS)
conformance_library
mkdir -p "$root/build"
runner=$root/build/css-counter-runner
cc -O1 -g -D_GNU_SOURCE -o "$runner" "$root/tools/conformance/css_counter_suite.c" \
	-I"$root/include" -I"$generated" $cflags "$archive" $libs -lm \
	-Wl,-rpath,"$PREFIX/lib/ghoti.io"
vectors=$root/build/css-counter-vectors.tsv
unread=$root/build/css-counter-unread.tsv
list=$root/tools/conformance/UNSCORED_COUNTER_TEXT
exceptions=$root/tools/conformance/CSS_COUNTER_EXCEPTIONS
python3 -I "$root/tools/css/extract-wpt-counter-text.py" "$wpt" "$vectors" "$unread"
if [ "$1" = "--regenerate" ]; then
	{ printf '%s\n' "# tools/css/extract-wpt-counter-text.py: the pages of css/css-counter-styles that are not read as data: page, reason."; cat "$unread"; } > "$list"
	echo "wrote $(grep -vc '^#' "$list") lines to $list"
	exit 0
fi
check_unread() {
	grep -v '^#' "$1" | diff - "$unread" > "$root/build/css-counter-unread.diff"
}
check_unread "$list" || {
	echo "UNSCORED: tools/conformance/UNSCORED_COUNTER_TEXT is not what the extractor leaves unread (run-css-counter-text.sh --regenerate, then read the change):" >&2
	head -20 "$root/build/css-counter-unread.diff" >&2
	exit 1
}
if [ "$1" = "--controls" ]; then
	scratch=$(mktemp -d)
	trap 'rm -rf "$scratch"' EXIT
	seen() { # name, then a command that must fail
		name=$1
		shift
		if "$@" >/dev/null 2>&1; then echo "control $name: NOT CAUGHT" >&2; exit 1; fi
		echo "control $name: caught"
	}
	awk -F'\t' 'BEGIN { OFS = "\t" } NR == 1 { $3 = $3 + 1 } { print }' "$vectors" > "$scratch/value"
	seen a-wrong-answer "$runner" "$scratch/value" "$exceptions"
	{ cat "$exceptions"; printf 'planted.html\t1\tdecimal\tplanted\n'; } > "$scratch/stale"
	seen a-stale-exception "$runner" "$vectors" "$scratch/stale"
	head -100 "$vectors" > "$scratch/few"
	seen too-few-vectors "$runner" "$scratch/few" "$exceptions"
	{ cat "$list"; printf 'planted.html\tplanted\n'; } > "$scratch/list"
	seen an-unread-list-out-of-date check_unread "$scratch/list"
	python3 -I "$root/tools/css/check-counter-answers.py" "$runner" --controls
	exit 0
fi
"$runner" "$vectors" "$exceptions"
python3 -I "$root/tools/css/check-counter-answers.py" "$runner"
