#!/bin/bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"
single_kernel=0
while (( $# )); do
 case $1 in
 --kernel) shift; (( $# )) || die '--kernel needs value';KVER=$1;single_kernel=1;;
 -h|--help) echo 'sudo bash scripts/hws-uninstall.sh [--kernel RELEASE] (default: all DKMS kernels or running manual kernel; --kernel: only this kernel)';exit 0;;
 *) die "Unknown option: $1";; esac;shift
done
root_required;valid_kernel;start_log uninstall
need depmod
# Keep the desktop device manager stopped until deletion is complete, rather
# than restoring it in the unload helper before DKMS/file removal.
restore_session=0
session_user=${SUDO_USER:-};session_uid=${SUDO_UID:-}
uninstall_user_systemctl() {
 runuser -u "$session_user" -- env XDG_RUNTIME_DIR="/run/user/$session_uid" DBUS_SESSION_BUS_ADDRESS="unix:path=/run/user/$session_uid/bus" systemctl --user "$@"
}
uninstall_cleanup() {
 local rc=$?
 trap - EXIT
 if (( restore_session )); then
  log "Restoring WirePlumber for $session_user after uninstall attempt."
  if ! uninstall_user_systemctl start wireplumber.service; then
   log 'ERROR: WirePlumber restore failed; restart it in your desktop session.'
   (( rc )) || rc=1
  fi
 fi
 log "Uninstall finished: status=$rc log=$LOGFILE"
 exit "$rc"
}
trap uninstall_cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
running=0
if [[ $KVER == "$(uname -r)" ]]; then running=1; fi
check_idle() { if (( running )); then require_unloaded; fi; }
if (( running )) && [[ -n $session_user && $session_user != root && $session_uid =~ ^[0-9]+$ ]] && command -v runuser >/dev/null && [[ -S /run/user/$session_uid/bus ]]; then
 if uninstall_user_systemctl is-active --quiet wireplumber.service; then
  restore_session=1
  log 'Stopping WirePlumber until driver unload AND package deletion finish.'
  uninstall_user_systemctl stop wireplumber.service || die 'Cannot stop WirePlumber; no package files removed.'
 fi
fi
KYL_UNIT=/etc/systemd/system/HwsClassic-kylin.service
KYL_KO=/opt/HwsClassic/ko/$KVER/HwsClassic.ko
KYL_LOADER=/opt/HwsClassic/kylin-load.sh
# Stop only our loader before unloading; do not delete anything while busy.
if (( running )) && [[ -f $KYL_UNIT ]] && grep -q '^# Managed by HwsClassic kylin installer$' "$KYL_UNIT"; then
 need systemctl
 systemctl stop HwsClassic-kylin.service
fi
if (( running )); then unload_current; fi
log "Removing package for $KVER"
DEST=/usr/src/$MODULE-$VERSION
if command -v dkms >/dev/null && [[ -n $(dkms status -m "$MODULE" -v "$VERSION") ]]; then
 [[ -f $DEST/.HwsClassic-owned && ! -L $DEST ]] || die "Unmanaged DKMS source: $DEST"
 check_idle
 if (( single_kernel )); then
  dkms remove -m "$MODULE" -v "$VERSION" -k "$KVER"
 else
  dkms remove -m "$MODULE" -v "$VERSION" --all
 fi
fi
# Only the exact manual module path belonging to this package version.
MANUAL=/lib/modules/$KVER/extra/HwsClassic.ko
if [[ -f $MANUAL && ! -L $MANUAL ]]; then
 need modinfo
 if [[ $(modinfo -F version "$MANUAL") == "$VERSION" ]]; then check_idle;rm -- "$MANUAL";
 else log "Preserving a different version at $MANUAL";fi
fi
# Remove the exact Kylin fallback for this version/kernel after successful unload.
if [[ -f $KYL_KO ]]; then
 need modinfo
 if [[ ! -L $KYL_KO && $(modinfo -F version "$KYL_KO") == "$VERSION" ]]; then
  check_idle
  rm -- "$KYL_KO"
  if [[ -f /opt/HwsClassic/ko/$KVER/.HwsClassic-version ]] && [[ $(cat "/opt/HwsClassic/ko/$KVER/.HwsClassic-version") == "$VERSION" ]]; then
   rm -- "/opt/HwsClassic/ko/$KVER/.HwsClassic-version"
  fi
  rmdir -- "/opt/HwsClassic/ko/$KVER" 2>/dev/null || true
 else log "Preserving a different or linked Kylin module: $KYL_KO";fi
fi
remaining_kylin=0
for candidate in /opt/HwsClassic/ko/*/HwsClassic.ko; do
 if [[ -f $candidate ]]; then remaining_kylin=1;break;fi
done
if (( remaining_kylin == 0 )); then
 if [[ -f $KYL_UNIT ]] && grep -q '^# Managed by HwsClassic kylin installer$' "$KYL_UNIT"; then
  check_idle
  systemctl disable HwsClassic-kylin.service
  rm -- "$KYL_UNIT"
  systemctl daemon-reload
 fi
 if [[ -f $KYL_LOADER && ! -L $KYL_LOADER ]] && grep -q '^# Managed by HwsClassic kylin installer$' "$KYL_LOADER"; then
  check_idle
  rm -- "$KYL_LOADER"
 fi
fi
DEST=/usr/src/$MODULE-$VERSION
if (( ! single_kernel )) && [[ -f $DEST/.HwsClassic-owned && ! -L $DEST ]] && command -v dkms >/dev/null; then
 check_idle
 case $DEST in /usr/src/HwsClassic-[0-9]*) rm -rf -- "$DEST";; esac
fi
if [[ -f /etc/modules-load.d/HwsClassic.conf ]] && grep -q '^# Managed by HwsClassic installer$' /etc/modules-load.d/HwsClassic.conf; then
 # Leave autoload enabled if another version remains installed for this kernel.
 depmod -a "$KVER"
 keep=0
 for dir in /lib/modules/*; do
  if modinfo -k "${dir##*/}" "$MODULE" >/dev/null 2>&1; then keep=1; break; fi
 done
 if (( ! keep && ! single_kernel )); then rm -- /etc/modules-load.d/HwsClassic.conf; fi
fi
depmod -a "$KVER"
log "Removed package version=$VERSION. Retained helper files under $STATE and all logs. No reboot performed."
