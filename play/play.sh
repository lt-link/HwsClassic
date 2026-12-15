#!/bin/bash
source "$(dirname -- "${BASH_SOURCE[0]}")/../scripts/common.sh"
source "$TOP/scripts/devices.sh"
need ffplay
select_video "${1:-}"
SIZE=${3:-${WIDTH}x$HEIGHT}; FPS=${4:-$FPS}
[[ $# -le 4 && ${2:-yuyv422} =~ ^(yuyv422|nv12|rgb24|bgr24|bgr0)$ && $SIZE =~ ^[1-9][0-9]*x[1-9][0-9]*$ && $FPS =~ ^[1-9][0-9]*$ ]] ||
 die 'Usage: play.sh [NODE yuyv422|nv12|rgb24|bgr24|bgr0 WIDTHxHEIGHT FPS]'
exec ffplay -f v4l2 -input_format "${2:-yuyv422}" -video_size "$SIZE" -framerate "$FPS" "$DEV"
