#!/bin/bash
# Find the parent PCI device; ALSA and V4L2 have different sysfs layouts.
classic_parent() {
 local path
 path=$(readlink -e -- "$1") || return 1
 while [[ $path == /sys/devices/* ]]; do
  if [[ -r $path/vendor && -r $path/device && -L $path/driver/module &&
        $(readlink -f "$path/driver/module") == /sys/module/HwsClassic ]]; then
   printf '%s\n' "$path"
   return 0
  fi
  path=${path%/*}
 done
 return 1
}
video_nodes() {
 local node
 for node in /sys/class/video4linux/video[0-9]*; do
  if [[ -c /dev/${node##*/} ]] && classic_parent "$node" >/dev/null; then
   printf '/dev/%s\n' "${node##*/}"
  fi
 done
}
audio_nodes() {
 local card id
 for card in /sys/class/sound/card[0-9]*; do
  id=${card##*card}
  if [[ -c /dev/snd/pcmC${id}D0c ]] && classic_parent "$card" >/dev/null; then
   printf 'hw:%s,0\n' "$id"
  fi
 done
}
select_video() {
 local pci
 DEV=${1:-}
 if [[ -z $DEV ]]; then DEV=$(video_nodes | sed -n '1p'); fi
 [[ $DEV =~ ^/dev/video[0-9]+$ && -c $DEV ]] || die 'No HwsClassic video node. Check PCI visibility, driver binding and /dev permissions.'
 pci=$(classic_parent "/sys/class/video4linux/${DEV##*/}") || die "$DEV is not bound to HwsClassic"
 PCI_ID=$(cat "$pci/device")
 case ${PCI_ID,,} in
  0x5301|0x5304) WIDTH=720; HEIGHT=480; FPS=60;;
  0x8508) WIDTH=1280; HEIGHT=720; FPS=30;;
  0x5502|0x5504) WIDTH=1920; HEIGHT=1080; FPS=30;;
  *) WIDTH=1920; HEIGHT=1080; FPS=60;;
 esac
}
select_audio() {
 local id pcm
 DEVICE=${1:-}
 if [[ -z $DEVICE ]]; then
  while read -r pcm; do
   id=${pcm#hw:}; id=${id%,0}
   [[ $(cat "/sys/class/sound/card$id/id" 2>/dev/null) == HLI* ]] && continue
   DEVICE=$pcm
   break
  done < <(audio_nodes)
 fi
 [[ $DEVICE =~ ^hw:([0-9]+),0$ ]] || die 'No HwsClassic PCM capture found. AHD and SD 5304 have no PCM input.'
 id=${BASH_REMATCH[1]}
 [[ -c /dev/snd/pcmC${id}D0c ]] && classic_parent "/sys/class/sound/card$id" >/dev/null ||
  die "$DEVICE is not an HwsClassic PCM input"
}

# HLI + two decimal digits (DIP+1) + domain/bus/devfn in hex.
linein_nodes() {
 local pcm id key
 while read -r pcm; do
  id=${pcm#hw:}; id=${id%,0}
  key=$(cat "/sys/class/sound/card$id/id" 2>/dev/null) || continue
  if [[ $key =~ ^HLI[0-9]{2}[[:xdigit:]]{8}$ ]]; then printf '%s\n' "$pcm"; fi
 done < <(audio_nodes)
}

select_linein() {
 local requested=${1:-} pcm
 local -a inputs
 mapfile -t inputs < <(linein_nodes)
 (( ${#inputs[@]} )) || die 'No HwsClassic Line In found. Check model and driver version.'
 if [[ -z $requested ]]; then
  (( ${#inputs[@]} == 1 )) || die 'Multiple Line In cards: run bash test.sh list and specify hw:N,0'
  requested=${inputs[0]}
 fi
 for pcm in "${inputs[@]}"; do
  if [[ $pcm == "$requested" ]]; then select_audio "$pcm"; return 0; fi
 done
 die "$requested is not a HwsClassic Line In"
}
