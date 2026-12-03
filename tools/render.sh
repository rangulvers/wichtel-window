#!/bin/sh
# Render the scenes in anim/index.html to clips for the SD card (needs Google Chrome, ffmpeg and python3).
#   tools/render.sh                          every scene in every weather and time of day
#   tools/render.sh snow/evening/event/walk  one clip, written to sdcard/snow/evening/event/walk.mjpeg
set -e
page() { "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" --headless --disable-gpu --dump-dom "file://$PWD/anim/index.html?$1" 2>/dev/null; }
if [ $# -eq 0 ]; then  # all clips, four at a time
  page list | sed -n 's/^CLIP \([a-z\/]*\) [0-9]*$/\1/p' | xargs -P 4 -n 8 "$0"
  exit
fi
for clip; do
  mkdir -p "sdcard/$(dirname "$clip")"
  page "render=$clip" |
    python3 -c 'import sys, re, base64; [sys.stdout.buffer.write(base64.b64decode(m)) for m in re.findall(r"base64,([A-Za-z0-9+/=]+)", sys.stdin.read())]' |
    ffmpeg -f image2pipe -framerate 10 -i - -q:v 4 -pix_fmt yuvj420p -an -y -loglevel error "sdcard/$clip.mjpeg"
done
