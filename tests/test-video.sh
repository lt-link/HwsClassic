#!/bin/bash
source "$(dirname -- "${BASH_SOURCE[0]}")/../scripts/common.sh"
source "$TOP/scripts/devices.sh"
need v4l2-ctl
need timeout
export LC_ALL=C
select_video "${1:-}"
FMT=${2:-YUYV}
[[ $FMT =~ ^(YUYV|NV12|RGB3|BGR3|XR24)$ && $# -le 6 ]] || die 'Usage: test-video.sh [NODE FORMAT WIDTH HEIGHT FPS COUNT]'
WIDTH=${3:-$WIDTH}; HEIGHT=${4:-$HEIGHT}; FPS=${5:-$FPS}; COUNT=${6:-120}
for n in "$WIDTH" "$HEIGHT" "$FPS" "$COUNT"; do
 [[ $n =~ ^[1-9][0-9]{0,5}$ ]] || die 'Expected a positive integer (up to six digits)'
done
(( WIDTH <= 4096 && HEIGHT <= 2160 && FPS <= 240 )) || die 'Invalid dimensions or frame rate'
log "$DEV $FMT ${WIDTH}x$HEIGHT requested=$FPS fps frames=$COUNT"
if [[ ${HWS_KEEP_FORMAT:-0} != 1 ]]; then
 timeout -k 5s 10s v4l2-ctl -d "$DEV" --set-fmt-video="width=$WIDTH,height=$HEIGHT,pixelformat=$FMT"
fi
actual=$(timeout -k 5s 10s v4l2-ctl -d "$DEV" --get-fmt-video)
printf '%s\n' "$actual"
grep -Eq "Width/Height[[:space:]]*:[[:space:]]*$WIDTH/$HEIGHT([^0-9]|$)" <<< "$actual" &&
 grep -q "'$FMT'" <<< "$actual" || die 'Negotiated frame size or format differs'
# Keep v4l2-ctl messages on stderr. Count the raw stream without saving frames.
limit=$((20 + COUNT / 5 + 2 * COUNT / FPS))
case $FMT in
 YUYV) pitch=$((WIDTH * 2));;
 NV12) pitch=$WIDTH;;
 RGB3|BGR3) pitch=$(((WIDTH * 3 + 3) / 4 * 4));;
 XR24) pitch=$((WIDTH * 4));;
esac
frame=$((pitch * HEIGHT))
if [[ $FMT == NV12 ]]; then frame=$((frame + pitch * HEIGHT / 2)); fi
grep -Eq "Bytes per Line[[:space:]]*:[[:space:]]*$pitch([[:space:]]|$)" <<< "$actual" &&
 grep -Eq "Size Image[[:space:]]*:[[:space:]]*$frame([[:space:]]|$)" <<< "$actual" ||
 die "Expected pitch=$pitch sizeimage=$frame"
expected=$((frame * COUNT))
# S_PARM is per open. Negotiate and stream on the same descriptor.
start=$(date +%s%N)
bytes=$(timeout -k 5s "${limit}s" v4l2-ctl -d "$DEV" --set-parm="$FPS" --get-parm --stream-mmap=4 \
 --stream-count="$COUNT" --stream-to=/dev/fd/3 3>&1 >&2 | wc -c) || die 'Streaming failed or timed out'
elapsed=$(( $(date +%s%N) - start ))
(( bytes == expected )) || die "Short or unexpected stream: $bytes bytes, expected $expected"
log "$DEV received $COUNT $FMT frames ($bytes bytes)"
if (( elapsed > 0 )); then
 awk -v frames="$COUNT" -v ns="$elapsed" 'BEGIN { printf "Approximate throughput including startup: %.2f fps\n", frames*1e9/ns }'
fi
