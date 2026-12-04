#!/bin/sh
# Send clips and countdown files from sdcard/ to the window over WiFi (slow: about a minute per 10 MB).
#   tools/push.sh                          everything
#   tools/push.sh snow/evening/event/walk  one clip
#   tools/push.sh days/1206.lay            one countdown file
set -e
[ $# -gt 0 ] || set -- $(cd sdcard && find . -name '*.mjpeg' -o -name '*.lay' | sed 's/^\.\///; s/\.mjpeg$//')
for f; do
  case "$f" in *.lay) ;; *) f="$f.mjpeg" ;; esac
  curl -fsS -m 120 -F "f=@sdcard/$f;filename=/$f" http://lumpy.local/upload
  echo " $f"
done
