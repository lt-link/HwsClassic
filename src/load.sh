#!/bin/sh
# Load HwsClassic kernel dependencies. Run on the Linux host: sudo sh ./load.sh
# This script does not compile, unload, install or insert HwsClassic.ko.
set -eu

if [ "$(id -u)" -ne 0 ]; then
    echo "Run as root: sudo sh ./load.sh" >&2
    exit 1
fi

# ALSA PCM capture dependencies.
modprobe snd
modprobe snd-pcm

# V4L2 / VB2 vmalloc capture queue dependencies.
modprobe videodev
modprobe videobuf2-common
modprobe videobuf2-vmalloc
modprobe videobuf2-v4l2

printf '%s\n' 'HwsClassic dependencies loaded. Load HwsClassic.ko separately after a successful build.'
