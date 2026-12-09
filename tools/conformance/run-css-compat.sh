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
# Hold the library to the pinned Compatibility Standard and to the vendor-prefixed names both browsers accept (tools/css/check-compat.py says how); with --controls, show the
# gate fail. It reads the recorded answers of the browsers (tools/conformance/css_compat_answers.jsonl), so it needs no container engine.

set -e

root=$(cd "$(dirname "$0")/../.." && pwd)
. "$root/tools/conformance/lib.sh"

[ -n "$PREFIX" ] || { echo "PREFIX must be set, as for any build here" >&2; exit 1; }
[ -n "$DEP_PCS" ] || { echo "DEP_PCS must be set; the Makefile passes it" >&2; exit 1; }
command -v python3 >/dev/null 2>&1 || { echo "python3 is needed (tools/css/check-compat.py)" >&2; exit 1; }
[ -f "$root/third_party/css/compat/compatibility.bs" ] || { echo "the pinned Compatibility Standard is not in third_party/css/compat. Fetch it:  tools/css/fetch.sh" >&2; exit 1; }
cflags=$(PKG_CONFIG_PATH="$PREFIX/share/pkgconfig" pkg-config --cflags $DEP_PCS)
libs=$(PKG_CONFIG_PATH="$PREFIX/share/pkgconfig" pkg-config --libs $DEP_PCS)
conformance_library
mkdir -p "$root/build"
ours=$root/build/css-compat-ours
g++ -std=c++20 -D_GNU_SOURCE -O1 -Wall -Wextra -o "$ours" "$root/tools/oracle/css_cssom_ours.cpp" \
	-I"$root/include" -I"$root/src/css" -I"$generated" $cflags "$archive" $libs -lm -lpthread \
	-Wl,-rpath,"$PREFIX/lib/ghoti.io" -Wl,--allow-multiple-definition

python3 -I "$root/tools/css/check-compat.py" "$ours"
if [ "$1" = "--controls" ]; then
	python3 -I "$root/tools/css/check-compat.py" "$ours" --controls
fi
