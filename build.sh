#!/bin/sh
# bhrikk: ./build.sh [run | brick | package | test | shots]      without a word: just builds it for this computer
set -e
cd "$(dirname "$0")"
VERSION="$(cat version.txt)"                       # release-please raises it
CC="${CC:-cc}"
CFLAGS="-std=gnu11 -Wall -Wextra -DVERSION=\"$VERSION\""
SRC="src/main.c src/app.c src/presets.c src/engine.c src/btmidi.c src/gfx.c src/sdl_dyn.c dsp/fikh_core.c"
LIBS="-lm -lpthread -ldl"
mkdir -p build/brick build/home build/demo build/shots build/test
host() { $CC -O2 $CFLAGS -o build/bhrikk $SRC $LIBS; }
brick() {
  if command -v zig >/dev/null 2>&1; then ZIG=zig; else ZIG="python3 -m ziglang"; fi
  # glibc 2.28: old enough for every firmware we know of, so one binary starts on all of them
  $ZIG cc -target aarch64-linux-gnu.2.28 -mcpu=cortex_a53 -O3 $CFLAGS -s -o build/brick/bhrikk $SRC $LIBS
}
case "$1" in
  "") host ;;
  run) host; BHRIKK_HOME=build/home BHRIKK_WINDOW=1 build/bhrikk ;;
  brick) brick ;;
  package) brick; sh package/make.sh $VERSION ;;
  test)
    $CC -O2 $CFLAGS -o build/render_all tools/render_all.c dsp/fikh_core.c -lm
    $CC -O2 $CFLAGS -o build/test_app tools/test_app.c src/app.c src/presets.c src/engine.c src/btmidi.c src/gfx.c dsp/fikh_core.c -lm -lpthread -ldl
    build/render_all build/demo 8
    build/render_all --fuzz 12
    build/test_app build/test ;;
  shots) host; build/bhrikk --shots build/shots ;;
  *) echo "run, brick, package, test or shots"; exit 1 ;;
esac
