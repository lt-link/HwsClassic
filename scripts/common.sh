#!/bin/bash
# Shared installer paths; source this from scripts/ only.
set -euo pipefail
TOP=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)
MODULE=HwsClassic
VERSION=$(sed -n 's/^PACKAGE_VERSION="\([0-9.]*\)"$/\1/p' "$TOP/src/dkms.conf")
[[ $VERSION =~ ^[0-9]+(\.[0-9]+)+$ ]] || { echo '[HwsClassic] Invalid package version'; exit 1; }
KVER=$(uname -r)
STATE=/usr/local/share/HwsClassic
log() { printf '[HwsClassic] %s\n' "$*"; }
die() { log "ERROR: $*" >&2; exit 1; }
root_required() { [[ $(id -u) == 0 ]] || die 'Run with sudo bash, or as root.'; }
need() { command -v "$1" >/dev/null 2>&1 || die "Missing tool: $1"; }
valid_kernel() { [[ $KVER =~ ^[a-zA-Z0-9][a-zA-Z0-9._+-]*$ ]] || die 'Invalid kernel release'; }
# Only the four old Classic families overlap this PCI table.
check_previous_driver() {
 local old
 for old in HwsCapture HwsUHDX1Capture HwsAHDCapture HwsAHDX8Capture; do
  if [[ -d /sys/module/$old ]] || modinfo -k "$KVER" "$old" >/dev/null 2>&1 ||
     { command -v dkms >/dev/null && dkms status -m "${old}ForLinux" 2>/dev/null | grep -E "^${old}ForLinux[/,]" >/dev/null; }; then
   die "$old conflicts with $MODULE. Uninstall the old driver using its own installer first."
  fi
 done
}
start_log() {
 local label=$1
 LOGDIR=${HWS_LOG_DIR:-$TOP/logs}
 if ! mkdir -p -- "$LOGDIR" 2>/dev/null || [[ ! -w $LOGDIR ]]; then LOGDIR=$(mktemp -d /tmp/HwsClassic-logs.XXXXXX); fi
 LOGFILE=$(mktemp "$LOGDIR/$label-$(date +%Y%m%d-%H%M%S)-XXXXXX.log")
 exec > >(tee -a "$LOGFILE") 2>&1
 log "Log: $LOGFILE"
 trap 'rc=$?; if (( rc )); then printf "[HwsClassic] Failed (%s). See %s\n" "$rc" "$LOGFILE"; fi' EXIT
}
# DKMS and out-of-tree builds must preserve products/<family>/.
source_files() {
 local dir
 for dir in "$TOP/src" "$TOP/src/products" "$TOP/src/products/"{hws,hwsuhdX1,ahd,ahdX8,HwsSDVideo}; do
  [[ -d $dir && ! -L $dir ]] || die "Missing or linked source directory: $dir"
 done
 local file
 for file in "$TOP"/src/{*.c,*.h,Makefile,dkms.conf} "$TOP"/src/products/{hws,hwsuhdX1,ahd,ahdX8,HwsSDVideo}/*.[ch]; do
  [[ -f $file && ! -L $file ]] || die "Missing or linked source: $file"
  [[ $file != *.mod.c ]] || continue
  printf '%s\n' "${file#"$TOP/src/"}"
 done
}
copy_source() {
 local dest=$1 file files
 files=$(source_files) || return 1
 while IFS= read -r file; do
  install -D -m 0644 -- "$TOP/src/$file" "$dest/$file" || return 1
 done <<< "$files"
}
check_source() {
 local dest=$1 file files
 files=$(source_files) || return 1
 while IFS= read -r file; do
  cmp -s "$TOP/src/$file" "$dest/$file" || die "Source mismatch: $dest/$file. Uninstall this DKMS version before replacing it."
 done <<< "$files"
}
verify_module() {
 local ko=$1 release
 [[ $(modinfo -F name "$ko") == "$MODULE" ]] || die "Unexpected module: $ko"
 [[ $(modinfo -F version "$ko") == "$VERSION" ]] || die "Module version mismatch: $ko"
 release=$(modinfo -F vermagic "$ko")
 [[ ${release%% *} == "$KVER" ]] || die "Module targets $release instead of $KVER"
 [[ $(modinfo -F alias "$ko" | grep -c '^pci:') == 23 ]] || die 'Expected 23 PCI aliases'
}
save_tools() {
 [[ $TOP == "$STATE" ]] && return 0
 mkdir -p "$STATE"/{scripts,src,doc,play,tests} || return 1
 local file
 for file in "$TOP"/{scripts,play,tests}/*.sh "$TOP"/doc/*.md; do
  install -m 0644 -- "$file" "$STATE/${file#"$TOP/"}" || return 1
 done
 copy_source "$STATE/src" || return 1
 for file in "$TOP"/src/{rmmod,load}.sh "$TOP"/*.sh "$TOP"/{README.md,quick_start.txt,COPYING,RelaseNote.txt}; do
  install -m 0644 -- "$file" "$STATE/${file#"$TOP/"}" || return 1
 done
 printf '%s\n' "$VERSION" > "$STATE/installed-version"
}
unload_current() {
 if [[ -d /sys/module/HwsClassic ]]; then
  log 'Stopping capture handles and unloading current module (no forced unload).'
  bash "$TOP/src/rmmod.sh" || die 'Module still busy; close applications and inspect printed handles.'
 fi
 require_unloaded
 log 'Confirmed: running driver has completely unloaded.'
}
require_unloaded() {
 [[ ! -d /sys/module/HwsClassic ]] || die 'Driver is still loaded/reloaded. No further package files will be removed; close device users and retry.'
}
configure_autoload() {
 local file=/etc/modules-load.d/HwsClassic.conf
 if [[ -e $file ]] && ! grep -q '^# Managed by HwsClassic installer$' "$file"; then
  die "$file exists but is not managed by this installer; preserve it and configure manually."
 fi
 mkdir -p /etc/modules-load.d
 printf '# Managed by HwsClassic installer\nHwsClassic\n' > "$file"
}

install_build_dependencies() {
 local mode=$1
 local extra=()
 [[ $mode != dkms ]] || extra=(dkms)
 if command -v apt-get >/dev/null; then
  apt-get update
  apt-get install -y build-essential "linux-headers-$KVER" kmod "${extra[@]}"
 elif command -v dnf >/dev/null; then
  dnf install -y gcc make "kernel-devel-$KVER" elfutils-libelf-devel kmod "${extra[@]}"
 elif command -v yum >/dev/null; then
  yum install -y gcc make "kernel-devel-$KVER" elfutils-libelf-devel kmod "${extra[@]}"
 else die 'Install matching kernel development packages, gcc, make and kmod manually.';fi
}
