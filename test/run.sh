#!/bin/sh
# Runs all tests, at the same time. The first argument is where the picture of the panel goes, if you want one.
cd "$(dirname "$0")/.." || exit 1
SDK=../OXI-ONE-MK1-SDK
OUT=$(mktemp -d)
CC="cc -std=c11 -O1 -Wall -Wextra -g -fsanitize=address,undefined -I$SDK/bsp/include -I$SDK/examples/common"
($CC test/test.c src/fugue.c src/cvout.c -o "$OUT/a" && "$OUT/a") > "$OUT/a.log" 2>&1 & A=$!
($CC test/saves.c src/saves.c src/fugue.c -o "$OUT/b" && "$OUT/b") > "$OUT/b.log" 2>&1 & B=$!
($CC test/preview.c src/ui.c src/fugue.c src/cvout.c src/saves.c -o "$OUT/c" && "$OUT/c" "$OUT/c.ppm") > "$OUT/c.log" 2>&1 & C=$!
($CC test/midiout.c src/midiout.c -o "$OUT/d" && "$OUT/d") > "$OUT/d.log" 2>&1 & D=$!
FAILED=0
wait $D || FAILED=1
wait $A || FAILED=1
wait $B || FAILED=1
wait $C || FAILED=1
cat "$OUT"/*.log
[ $FAILED = 0 ] && [ -n "$1" ] && sips -Z 1600 -s format png "$OUT/c.ppm" --out "$1" > /dev/null
[ $FAILED = 0 ] || echo "TESTS FAILED"
rm -rf "$OUT"
exit $FAILED
