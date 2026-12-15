#!/bin/bash
set -u
source "$(dirname -- "${BASH_SOURCE[0]}")/devices.sh"
printf '=== OS and kernel ===\n'
cat /etc/os-release 2>/dev/null
uname -a
printf '\n=== Build and test tools ===\n'
for tool in gcc make dkms modprobe modinfo depmod mokutil lspci v4l2-ctl arecord timeout ffplay gst-launch-1.0; do
 command -v "$tool" || printf 'Missing: %s\n' "$tool"
done
ls -ld "/lib/modules/$(uname -r)/build" 2>/dev/null
[[ -f /lib/modules/$(uname -r)/build/Makefile ]] || echo 'Missing matching kernel headers'
printf '\n=== PCI devices (vendor 8888 or 1f33) ===\n'
if command -v lspci >/dev/null; then
 for vendor in 8888 1f33; do lspci -nnk -d "$vendor:"; done
fi
for path in /sys/bus/pci/devices/*; do
 [[ -r $path/vendor ]] || continue
 case $(cat "$path/vendor") in
  0x8888|0x1f33)
   printf '%s %s:%s subsystem %s:%s driver=%s\n' "${path##*/}" "$(cat "$path/vendor")" "$(cat "$path/device")" \
    "$(cat "$path/subsystem_vendor")" "$(cat "$path/subsystem_device")" "$(readlink "$path/driver" || echo unbound)";;
 esac
done
printf '\n=== HwsClassic ===\n'
if command -v modinfo >/dev/null; then modinfo HwsClassic 2>/dev/null || echo 'Not installed for this kernel'; fi
for name in HwsClassic HwsCapture HwsUHDX1Capture HwsAHDCapture HwsAHDX8Capture; do
 if [[ -d /sys/module/$name ]]; then printf 'Loaded: %s %s\n' "$name" "$(cat "/sys/module/$name/version" 2>/dev/null)"; fi
done
if command -v dkms >/dev/null; then dkms status -m HwsClassic; fi
if command -v mokutil >/dev/null; then mokutil --sb-state; fi
echo '=== HwsClassic video ==='
while read -r node; do
 path=$(classic_parent "/sys/class/video4linux/${node##*/}")
 printf '%s PCI=%s device=%s name=%s\n' "$node" "${path##*/}" "$(cat "$path/device")" "$(cat "/sys/class/video4linux/${node##*/}/name")"
done < <(video_nodes)
echo '=== HwsClassic audio ==='
while read -r pcm; do
 id=${pcm#hw:}; id=${id%,0}
 path=$(classic_parent "/sys/class/sound/card$id") || continue
 key=$(cat "/sys/class/sound/card$id/id")
 printf '%s PCI=%s id=%s' "$pcm" "${path##*/}" "$key"
 if [[ $key =~ ^HLI([0-9]{2})[[:xdigit:]]{8}$ ]]; then
  number=$((10#${BASH_REMATCH[1]}))
  printf ' LineIn=%d DIP=%d' "$number" "$((number-1))"
 fi
 printf '\n'
done < <(audio_nodes)
if command -v arecord >/dev/null; then arecord -l; fi
exit 0
