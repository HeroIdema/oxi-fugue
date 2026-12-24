#!/bin/sh
# Test, build from scratch and draft a GitHub release: ./release.sh v0.2.0-alpha notes.md
# It stays a draft, visible to you only, until: gh release edit <version> --draft=false
# Versions with a - in them, such as -alpha, are marked as pre-releases.
set -e
cd "$(dirname "$0")"
[ $# -eq 2 ] || { echo "usage: $0 <version> <notes.md>"; exit 1; }
[ -d "$ARM_TOOLCHAIN_DIR" ] || { echo "set ARM_TOOLCHAIN_DIR, see README.md"; exit 1; }
[ -z "$(git status --porcelain)" ] || { echo "commit your changes first"; exit 1; }
git fetch -q
[ "$(git rev-parse HEAD)" = "$(git rev-parse origin/main)" ] || { echo "push main first"; exit 1; }
SDK=../OXI-ONE-MK1-SDK
OUT=$(mktemp -d)

cc -std=c11 -O1 test/test.c src/fugue.c -o "$OUT/test" && "$OUT/test"
cc -std=c11 -O1 -I$SDK/bsp/include -I$SDK/examples/common test/preview.c src/ui.c src/fugue.c -o "$OUT/preview" && "$OUT/preview"
cmake -S . -B "$OUT/build" -G Ninja -DSDK="$(cd $SDK && pwd)" > "$OUT/build.log"
cmake --build "$OUT/build" >> "$OUT/build.log" 2>&1 || { tail -30 "$OUT/build.log"; exit 1; }
cp "$OUT/build/oxi_fugue.syx" "$OUT/oxi-fugue-$1.syx"

# The notices of everything that is inside the firmware.
for f in $SDK/LICENSE $SDK/external/tinyusb/LICENSE $SDK/external/cmsis_core/LICENSE* \
         $SDK/external/cmsis_device_f4/LICENSE.md $SDK/external/stm32f4xx_hal_driver/LICENSE.md \
         "$ARM_TOOLCHAIN_DIR/share/doc/gcc-arm-none-eabi/license.txt"; do
    printf '\n==== %s ====\n\n' "$(echo "$f" | sed -e "s#^$SDK#OXI ONE MK1 SDK#" -e "s#^$ARM_TOOLCHAIN_DIR.*#Arm GNU toolchain (C library)#")"
    cat "$f"
done > "$OUT/third-party-licenses.txt"

PRE=; case $1 in *-*) PRE=--prerelease ;; esac
gh release create "$1" --draft $PRE --target "$(git rev-parse HEAD)" --title "Fugue machine $1" --notes-file "$2" \
    "$OUT/oxi-fugue-$1.syx" "$OUT/third-party-licenses.txt"
shasum -a 256 "$OUT/oxi-fugue-$1.syx"
