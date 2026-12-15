#!/bin/bash
source "$(dirname -- "${BASH_SOURCE[0]}")/../scripts/common.sh"
source "$TOP/scripts/devices.sh"
need gst-launch-1.0
select_video "${1:-}"
[[ $# -le 2 && ${2:-YUY2} == YUY2 ]] || die 'Usage: play2.sh [NODE YUY2]'
exec gst-launch-1.0 v4l2src device="$DEV" ! "video/x-raw,format=YUY2,width=$WIDTH,height=$HEIGHT,framerate=$FPS/1" ! videoconvert ! autovideosink
