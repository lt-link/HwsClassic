#!/bin/bash
# Managed by HwsClassic kylin installer
set -euo pipefail
KVER=$(uname -r)
[[ $KVER =~ ^[a-zA-Z0-9._+-]+$ ]] || exit 1
KO=/opt/HwsClassic/ko/$KVER/HwsClassic.ko
[[ -f $KO ]] || { echo "[HwsClassic] Missing Kylin module for kernel $KVER. Run setup.sh and select Repair / Kylin." >&2;exit 1; }
if [[ -d /sys/module/HwsClassic ]]; then exit 0;fi
for dep in snd snd_pcm videodev videobuf2_common videobuf2_vmalloc videobuf2_v4l2; do
 modprobe "$dep" || { echo "[HwsClassic] Cannot load dependency: $dep" >&2;exit 1; }
done
insmod "$KO"
[[ -d /sys/module/HwsClassic ]] || exit 1
