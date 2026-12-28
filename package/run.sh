#!/bin/sh
# bhrikk: starts the instrument from the folder this file is in. The same for every firmware.
DIR="$(cd "$(dirname "$0")" && pwd)"
[ -d "$DIR/bhrikk" ] && DIR="$DIR/bhrikk"      # KNULLI: this script sits next to the folder
cd "$DIR" || exit 1
chmod +x ./bhrikk 2>/dev/null
export BHRIKK_HOME="$DIR"
export LD_LIBRARY_PATH="$LD_LIBRARY_PATH:/usr/trimui/lib:/usr/lib"
# Sound needs steady CPU: full speed while it runs, then as it was.
OLD=""
for g in /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; do
  [ -w "$g" ] && OLD="$OLD $g=$(cat "$g")" && echo performance > "$g" 2>/dev/null
done
AWAKE=0
[ -e /tmp/stay_awake ] || { AWAKE=1; echo 1 > /tmp/stay_awake; }        # MinUI and NextUI: a drone is not idleness
back() {
  for o in $OLD; do echo "${o#*=}" > "${o%%=*}" 2>/dev/null; done
  [ "$AWAKE" = 1 ] && rm -f /tmp/stay_awake
}
trap back EXIT
[ -f log.txt ] && mv -f log.txt log.prev.txt
{ echo "bhrikk $(date)"; uname -a; ./bhrikk; echo "exit $?"; } > log.txt 2>&1
