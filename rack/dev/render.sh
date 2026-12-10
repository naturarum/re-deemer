#!/usr/bin/env bash
# RE-DEEMER Rack panel dev loop: build the module, install it, and regenerate
# the headless screenshot so the panel can be viewed without manual capture.
#
#   rack/dev/render.sh
#   -> ~/Library/Application Support/Rack2/screenshots/ReDeemer/ReDeemer.png
#
# Requires VCV Rack 2 installed (path below) and Rack-SDK/ in the rack dir.
# KEY GOTCHA: `Rack -t <zoom>` only screenshots modules that DON'T already
# have one, so we delete the existing shot first to force regeneration. It
# also screenshots every installed plugin, so we poll for ours then kill it.
# (Faceplate-only SVG iteration, no Rack needed: `magick -density 200 res/ReDeemer.svg out.png`)
set -u
RACKDIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
APP="/Applications/VCV Rack 2 Free.app/Contents/MacOS/Rack"
DST="$HOME/Library/Application Support/Rack2/plugins-mac-arm64/ReDeemer"
SHOT="$HOME/Library/Application Support/Rack2/screenshots/ReDeemer"

cd "$RACKDIR" || exit 1
make RACK_DIR=Rack-SDK -j8 > /tmp/rack-build.log 2>&1
if grep -q "error:" /tmp/rack-build.log; then
  echo "BUILD ERRORS:"; grep -iE "error" /tmp/rack-build.log | head -25; exit 1
fi
echo "build OK"
make RACK_DIR=Rack-SDK install > /dev/null 2>&1
rm -rf "$DST" && cp -R dist/ReDeemer "$DST"   # ensure the freshly-built dir loads
# NEVER disturb an already-running Rack (e.g. an interactive test session): the
# headless shot needs its own instance, and the cleanup below must only kill the
# instance WE launch — never pkill the user's window.
if pgrep -f "VCV Rack 2 Free.app/Contents/MacOS/Rack" >/dev/null 2>&1; then
  echo "Rack is already running — installed the fresh build but SKIPPED the screenshot."
  echo "Reopen Rack to load the new build, or quit Rack and re-run for a render."
  exit 0
fi
rm -rf "$SHOT"                                  # force Rack to regenerate the shot
"$APP" -t 2 > /tmp/rack-shot.log 2>&1 &
RPID=$!
for i in $(seq 1 90); do
  [ -f "$SHOT/ReDeemer.png" ] && { echo "rendered after ~$((i*2))s"; break; }
  kill -0 "$RPID" 2>/dev/null || { echo "rack exited early (no shot)"; break; }
  sleep 2
done
sleep 1
kill "$RPID" 2>/dev/null   # only the instance we launched, never the user's
ls "$SHOT/ReDeemer.png" 2>/dev/null && echo "OK: $SHOT/ReDeemer.png" || echo "NO SHOT"
