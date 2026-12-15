#!/bin/bash
source "$(dirname -- "${BASH_SOURCE[0]}")/../scripts/common.sh"
source "$TOP/scripts/devices.sh"
mapfile -t nodes < <(video_nodes)
(( ${#nodes[@]} )) || die 'No HwsClassic video channels found'
DIR=$(mktemp -d /tmp/HwsClassic-channels.XXXXXX)
log "Concurrent video capture. Logs: $DIR"
pids=()
for node in "${nodes[@]}"; do
 bash "$TOP/tests/test-video.sh" "$node" > "$DIR/${node##*/}.log" 2>&1 &
 pids+=("$!")
done
rc=0
for i in "${!nodes[@]}"; do
 if wait "${pids[i]}"; then log "${nodes[i]} OK"; else log "${nodes[i]} failed"; rc=1; fi
done
exit "$rc"
