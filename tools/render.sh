#!/bin/sh
# Render the scenes in anim/index.html to clips for the SD card (needs Google Chrome, ffmpeg and python3).
# Another Chrome or Chromium: CHROME=/path/to/chrome tools/render.sh ...
#   tools/render.sh                          every scene in every weather and time of day
#   tools/render.sh snow/evening/event/walk  one clip, written to sdcard/snow/evening/event/walk.mjpeg
#   tools/render.sh layers                   only the countdown files sdcard/days/MMDD.lay
set -e
page() { "${CHROME:-/Applications/Google Chrome.app/Contents/MacOS/Google Chrome}" --headless --disable-gpu --dump-dom "file://$PWD/anim/index.html?$1" 2>/dev/null; }
layers() {
  mkdir -p sdcard/days
  page layers | python3 -c 'import sys, re, base64; [open(f"sdcard/{m[0]}.lay", "wb").write(base64.b64decode(m[1])) for m in re.findall(r"^LAYER (\S+) ([A-Za-z0-9+/=]+)", sys.stdin.read(), re.M)]'
}
if [ "$1" = layers ]; then layers; exit; fi
if [ $# -eq 0 ]; then  # all clips, four at a time
  page list | sed -n 's/^CLIP \([a-z0-9\/]*\) [0-9]*$/\1/p' | xargs -P 4 -n 8 "$0"
  layers
  exit
fi
for clip; do
  mkdir -p "sdcard/$(dirname "$clip")"
  page "render=$clip" |
    python3 -c 'import sys, re, base64; [sys.stdout.buffer.write(base64.b64decode(m)) for m in re.findall(r"base64,([A-Za-z0-9+/=]+)", sys.stdin.read())]' |
    ffmpeg -f image2pipe -framerate 10 -i - -q:v 4 -pix_fmt yuvj420p -an -y -loglevel error "sdcard/$clip.mjpeg"
done
