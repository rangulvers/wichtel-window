#!/bin/sh
# Make a clip for the SD card (240x320 portrait, 10 fps):
#   tools/convert.sh in.mp4 sdcard/event/walk.mjpeg
# Make the test clip (colour bars and a running counter) for the first flash:
#   tools/convert.sh --test sdcard/idle/test.mjpeg
set -e
[ $# -eq 2 ] || { sed -n '2,5p' "$0"; exit 1; }
opts="-q:v 7 -pix_fmt yuvj420p -an -y -loglevel error"
if [ "$1" = --test ]; then
  ffmpeg -f lavfi -i testsrc=size=240x320:rate=10 -t 10 $opts "$2"
else
  ffmpeg -i "$1" -vf "fps=10,scale=240:320:force_original_aspect_ratio=increase,crop=240:320" $opts "$2"
fi
