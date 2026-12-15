#!/bin/bash
set -euo pipefail
TOP=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)
source "$TOP/scripts/devices.sh"
DEST=${1:-$TOP/logs}
mkdir -p -- "$DEST"
OUT=$(mktemp -d "$DEST/HwsClassic-diagnostic-$(date +%Y%m%d-%H%M%S).XXXXXX")
bash "$TOP/scripts/check-environment.sh" > "$OUT/environment.log" 2>&1
if ! dmesg 2>"$OUT/dmesg-error.log" | grep -Ei 'HwsClassic|thunderbolt|pciehp|Busy!!!|HwsCapture|HWS:|MV360|videobuf|snd_pcm|module verification|lockdown|unknown symbol|dma_alloc|page allocation failure' > "$OUT/kernel.log"; then
 echo 'No matching kernel messages or no dmesg access.'
fi
for file in "$DEST"/{build,install,kylin-install,uninstall}-*.log; do
 if [[ -f $file && ! -L $file ]]; then cp -- "$file" "$OUT/"; fi
done
if (( EUID == 0 )); then
 sh "$TOP/src/rmmod.sh" --diagnose >> "$OUT/handles.log" 2>&1 || true
fi
while read -r node; do
 if command -v v4l2-ctl >/dev/null && command -v timeout >/dev/null; then
  timeout 10s v4l2-ctl -d "$node" --all --list-formats-ext > "$OUT/${node##*/}.log" 2>&1 || true
 fi
 if command -v fuser >/dev/null; then fuser -v "$node" >> "$OUT/handles.log" 2>&1 || true; fi
done < <(video_nodes)
printf 'Diagnostics: %s\nReview device and host identifiers before sharing.\n' "$OUT"
