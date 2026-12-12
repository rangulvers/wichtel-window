#!/bin/sh
# Put a drawing in Lumpy's window: writes anim/picture.js (kept out of the repo) from a photo, cropped to 5:6.
#   tools/picture.sh photo.jpg [crop]     crop = ffmpeg crop filter values, e.g. 960:1150:0:130
# Then render and push every clip again (tools/render.sh, tools/push.sh).
set -e
[ $# -ge 1 ] || { sed -n '2,4p' "$0"; exit 1; }
crop="${2:-min(iw\,ih*5/6):min(ih\,iw*6/5)}"
printf "const PICTURE = 'data:image/jpeg;base64,%s';\n" \
  "$(ffmpeg -loglevel error -i "$1" -vf "crop=$crop,eq=brightness=0.06:contrast=1.25:saturation=1.35,scale=288:345:flags=lanczos" -q:v 3 -f mjpeg - | base64 | tr -d '\n')" > anim/picture.js
