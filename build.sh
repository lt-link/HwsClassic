#!/bin/bash
# Build a clean source copy, also when the original path contains spaces.
set -euo pipefail
TOP=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
source "$TOP/scripts/common.sh"
JOBS=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)
while (( $# )); do
 case $1 in
  --kernel) KVER=${2:?Missing kernel release}; shift 2;;
  -j|--jobs) JOBS=${2:?Missing job count}; shift 2;;
  -h|--help) echo 'bash build.sh [--kernel RELEASE] [-j JOBS]   (build only)'; exit 0;;
  *) die "Unknown argument: $1";;
 esac
done
valid_kernel
[[ $JOBS =~ ^[1-9][0-9]*$ ]] || die 'Invalid job count'
start_log build
for tool in gcc make modinfo install; do need "$tool"; done
[[ -f /lib/modules/$KVER/build/Makefile ]] || die "Missing kernel headers: /lib/modules/$KVER/build"
WORK=$(mktemp -d /tmp/HwsClassic-build.XXXXXX)
cleanup() {
 local rc=$?
 trap - EXIT
 case $WORK in /tmp/HwsClassic-build.??????) rm -rf -- "$WORK";; esac
 log "Build status=$rc log=$LOGFILE"
 exit "$rc"
}
trap cleanup EXIT
log "$MODULE $VERSION kernel=$KVER jobs=$JOBS"
copy_source "$WORK"
make -C "$WORK" KERNELDIR="/lib/modules/$KVER/build" -j"$JOBS"
verify_module "$WORK/$MODULE.ko"
OUT="$TOP/build/$KVER/$MODULE.ko"
install -D -m 0644 -- "$WORK/$MODULE.ko" "$OUT"
modinfo "$OUT"
log "Built $OUT (not installed or loaded)"
