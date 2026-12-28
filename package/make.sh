#!/bin/sh
# The zips for the SD card, from build/brick/bhrikk. package/make.sh <version>
set -e
cd "$(dirname "$0")/.."
VER="$1"; BIN="${2:-build/brick/bhrikk}"; W="$(mktemp -d)"; OUT="$PWD/dist"
mkdir -p "$OUT"
fill() {                                            # the folder every firmware gets
  mkdir -p "$1/recordings" "$1/licenses"
  cp "$BIN" "$1/bhrikk"; chmod +x "$1/bhrikk"
  cp package/icons/icon.png "$1/icon.png"
  cp LICENSE "$1/licenses/bhrikk-MPL-2.0.txt"; cp assets/BricolageGrotesque-OFL.txt "$1/licenses/"
  echo "bhrikk puts its recordings here." > "$1/recordings/readme.txt"
}
pack() { rm -f "$OUT/$2"; (cd "$1" && COPYFILE_DISABLE=1 zip -qr -X "$OUT/$2" .); echo "dist/$2"; }

A="$W/stock"; fill "$A/Apps/bhrikk"; cp package/run.sh "$A/Apps/bhrikk/launch.sh"
printf '{\n  "label": "bhrikk",\n  "icon": "icon.png",\n  "launch": "launch.sh",\n  "description": "Drones, basses, textures, noise"\n}\n' > "$A/Apps/bhrikk/config.json"
pack "$A" "bhrikk-$VER-trimui-stock.zip"

A="$W/nextui"; fill "$A/Tools/tg5040/bhrikk.pak"; cp package/run.sh "$A/Tools/tg5040/bhrikk.pak/launch.sh"
pack "$A" "bhrikk-$VER-nextui-minui.zip"

A="$W/knulli"; fill "$A/roms/ports/bhrikk"; cp package/run.sh "$A/roms/ports/bhrikk.sh"; chmod +x "$A/roms/ports/bhrikk.sh"
pack "$A" "bhrikk-$VER-knulli.zip"
rm -rf "$W"
