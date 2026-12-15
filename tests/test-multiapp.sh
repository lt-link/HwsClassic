#!/bin/bash
source "$(dirname -- "${BASH_SOURCE[0]}")/../scripts/common.sh"
source "$TOP/scripts/devices.sh"
select_video "${1:-}"
FMT=${2:-YUYV}
[[ $# -le 3 && $FMT =~ ^(YUYV|NV12|RGB3|BGR3|XR24)$ && ${3:-$FMT} == "$FMT" ]] ||
 die 'Use the same format on both clients (YUYV, NV12, RGB3, BGR3 or XR24)'
DIR=$(mktemp -d /tmp/HwsClassic-multiapp.XXXXXX)
log "Two clients on $DEV. Logs: $DIR"
args=("$DEV" "$FMT" "$WIDTH" "$HEIGHT")
case $PCI_ID in
 0x8508) slow=25;;
 0x5502|0x5504) slow=25;;
 *) slow=30;;
esac
log "Requested rates A=$FPS B=$slow. Compare both logs for measured rates."
bash "$TOP/tests/test-video.sh" "${args[@]}" "$FPS" 360 > "$DIR/A.log" 2>&1 & A=$!
sleep 1
rc=0
if kill -0 "$A" 2>/dev/null; then
 HWS_KEEP_FORMAT=1 bash "$TOP/tests/test-video.sh" "${args[@]}" "$slow" 90 > "$DIR/B.log" 2>&1 || rc=1
 kill -0 "$A" 2>/dev/null || { log 'First capture ended before the second closed'; rc=1; }
else rc=1; fi
wait "$A" || rc=1
log "Multiapp status=$rc (0 means both captures completed with overlap)"
exit "$rc"
