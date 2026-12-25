#!/bin/sh
# Check the shadow trees (DOM, declarative parser, slots, flat tree, style scoping) against Chromium and Firefox.
#
#   tools/oracle/run-shadow-oracle.sh [--build DIR | --run DIR]
#
# tools/oracle/shadow_diff.py generates the documents and compares; the browsers are the pinned cssprop image's. With no argument the whole gate
# runs here. --build DIR builds this library's runner and the planted runners into DIR, for a machine that has the compiler and no container engine,
# and --run DIR runs the gate and then its controls over them, on a machine that has the engine and no compiler.
#
# The controls are defects planted in a copy of one source file (tools/oracle/SHADOW_ORACLE_PLANTS), each compiled into a runner of its own; the
# gate, over the browsers' answers recorded by the run before, must exit 3 with each.
set -e

root=$(cd "$(dirname "$0")/../.." && pwd)
. "$root/tools/conformance/lib.sh"
plants=$root/tools/oracle/SHADOW_ORACLE_PLANTS

build() {
	out=$1
	[ -n "$PREFIX" ] || { echo "PREFIX must be set, as for any build here" >&2; exit 1; }
	[ -n "$DEP_PCS" ] || { echo "DEP_PCS must be set; the Makefile passes it" >&2; exit 1; }
	cflags=$(PKG_CONFIG_PATH="$PREFIX/share/pkgconfig" pkg-config --cflags $DEP_PCS)
	libs=$(PKG_CONFIG_PATH="$PREFIX/share/pkgconfig" pkg-config --libs $DEP_PCS)
	conformance_library
	mkdir -p "$out"
	link() {
		cc -std=gnu17 -D_GNU_SOURCE -O1 -Wall -Wextra -o "$1" "$root/tools/oracle/shadow_ours.c" $2 \
			-I"$root/include" -I"$generated" $cflags "$archive" $libs -lm -Wl,-rpath,"$PREFIX/lib/ghoti.io"
	}
	link "$out/runner" ""
	while IFS="$(printf '\t')" read -r name file old new; do
		case $name in ''|'#'*) continue ;; esac
		# the planted file is linked ahead of the archive, so it supplies every symbol of its own and the archive's copy is never pulled in
		python3 -I - "$root/$file" "$out/planted.c" "$old" "$new" <<'PY'
import sys
src, dst, old, new = sys.argv[1:5]
text = open(src).read()
if text.count(old) != 1:
    raise SystemExit("the plant's text is in %s %d times, not once: %r" % (src, text.count(old), old))
open(dst, "w").write(text.replace(old, new))
PY
		cc -std=gnu17 -D_GNU_SOURCE -O1 -fPIC -DGMARK_BUILD -I"$root/$(dirname "$file")" -I"$root/src" -I"$root/include" -I"$generated" $cflags \
			-c "$out/planted.c" -o "$out/planted.o"
		link "$out/plant-$name" "$out/planted.o"
		rm -f "$out/planted.c" "$out/planted.o"
	done < "$plants"
}

run() {
	out=$1
	GHOTI_ORACLE_MODE=${GHOTI_ORACLE_MODE:-container}
	export GHOTI_ORACLE_MODE
	# the controls are about the default population, which the list counts
	unset SHADOW_ORACLE_COUNT SHADOW_ORACLE_SEED
	python3 -B "$root/tools/oracle/shadow_diff.py" "$out/runner" --record "$out/answers.json"
	ran=0
	while IFS="$(printf '\t')" read -r name file old new; do
		case $name in ''|'#'*) continue ;; esac
		status=0
		python3 -B "$root/tools/oracle/shadow_diff.py" "$out/plant-$name" --answers "$out/answers.json" --show 0 >"$out/control.log" 2>&1 || status=$?
		if [ "$status" != 3 ] || ! grep -q "Differences with no entry\|This library failed\|count has changed\|divergences that are gone" "$out/control.log"; then
			echo "control $name: the gate exited $status" >&2
			cat "$out/control.log" >&2
			exit 1
		fi
		echo "control $name: caught ($(sed -n 's/.*documents unexplained: \([0-9]*\).*/\1 documents unexplained/p' "$out/control.log"))"
		ran=$((ran + 1))
	done < "$plants"
	echo "shadow differential: $ran controls, all caught"
}

case "${1:-all}" in
	--build) build "$2" ;;
	--run) run "$2" ;;
	all) build "$root/build/shadow-oracle"; run "$root/build/shadow-oracle" ;;
	*) echo "usage: run-shadow-oracle.sh [--build DIR | --run DIR]" >&2; exit 2 ;;
esac
