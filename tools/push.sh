#!/bin/sh
# Send clips from sdcard/ to the window over WiFi (slow: about a minute per 10 MB).
#   tools/push.sh                          every clip
#   tools/push.sh snow/evening/event/walk  one clip
set -e
[ $# -gt 0 ] || set -- $(cd sdcard && find . -name '*.mjpeg' | sed 's/^\.\///; s/\.mjpeg$//')
for clip; do
  curl -fsS -m 120 -F "f=@sdcard/$clip.mjpeg;filename=/$clip.mjpeg" http://lumpy.local/upload
  echo " $clip"
done
