#!/bin/bash
source "$(dirname -- "${BASH_SOURCE[0]}")/../scripts/common.sh"
source "$TOP/scripts/devices.sh"
need timeout
need arecord
if [[ ${1:-} == --linein ]]; then
 shift
 select_linein "${1:-}"
else
 select_audio "${1:-}"
fi
OUT=${2:-HwsClassic-$(date +%Y%m%d-%H%M%S)-$$.wav}
[[ $# -le 2 && ! -e $OUT && ! -L $OUT ]] || die 'Choose a new output file: test-audio.sh [hw:N,0 OUTPUT.wav]'
log "Recording $DEVICE, PCM16 stereo 48000 Hz, 10 seconds"
timeout -k 5s 20s arecord -D "$DEVICE" -t wav -f S16_LE -r 48000 -c 2 --period-size=1024 --buffer-size=8192 -d 10 -- "$OUT"
(( $(stat -c %s -- "$OUT") >= 48000*2*2*10+44 )) || die 'Incomplete WAV file'
log "Recorded $OUT. Check audio with aplay."
