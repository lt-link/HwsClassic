#!/bin/bash
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"
MODE=auto;LOAD=1;AUTOLOAD=1;DEPS=0;SIGN_KEY=;SIGN_CERT=
while (( $# )); do
 case $1 in
 --dkms) MODE=dkms;; --manual) MODE=manual;; --kylin) MODE=kylin;;
 --kernel) shift; (( $# )) || die '--kernel needs a value'; KVER=$1;;
 --sign-key) shift; (( $# )) || die "--sign-key needs a path";SIGN_KEY=$1;;
 --sign-cert) shift; (( $# )) || die "--sign-cert needs a path";SIGN_CERT=$1;;
 --no-load) LOAD=0;; --no-autoload) AUTOLOAD=0;; --install-deps) DEPS=1;;
 -h|--help) echo 'sudo bash scripts/hws-install.sh [--dkms|--manual|--kylin] [--kernel RELEASE] [--no-load] [--no-autoload] [--install-deps] [--sign-key PEM --sign-cert DER]'; exit 0;;
 *) die "Unknown option: $1";; esac; shift
done
root_required;valid_kernel
if [[ $MODE == kylin ]]; then
 args=()
 (( DEPS == 0 )) || args+=(--install-deps)
 (( LOAD != 0 )) || args+=(--no-load)
 (( AUTOLOAD != 0 )) || args+=(--no-autoload)
 [[ -z $SIGN_KEY && -z $SIGN_CERT ]] || die 'Kylin mode uses a pretrusted system signing workflow; contact support for signing.'
 exec bash "$TOP/scripts/hws-install-kylin.sh" --kernel "$KVER" "${args[@]}"
fi
start_log install
log "Package=$VERSION target=$KVER running=$(uname -r) mode=$MODE"
if [[ $MODE == auto ]]; then if command -v dkms >/dev/null; then MODE=dkms;else MODE=manual;fi;fi
if (( DEPS )); then install_build_dependencies "$MODE";fi
need modinfo;check_previous_driver
# A managed Kylin installation must be removed before changing modes.
[[ ! -f /opt/HwsClassic/ko/$KVER/HwsClassic.ko && ! -f /etc/systemd/system/HwsClassic-kylin.service ]] || die 'Kylin mode is installed for this kernel. Uninstall it from setup.sh before changing installation mode.'
for tool in make gcc modinfo depmod modprobe install cmp; do need "$tool";done
[[ -f /lib/modules/$KVER/build/Makefile ]] || die "Missing matching kernel headers: /lib/modules/$KVER/build"

log "Selected install mode=$MODE"
if [[ $MODE == dkms && -f /lib/modules/$KVER/extra/HwsClassic.ko ]]; then
 die 'A standard module copy exists. Uninstall it using setup.sh before switching to DKMS.'
fi
if [[ -n $SIGN_KEY || -n $SIGN_CERT ]]; then
 [[ $MODE == manual && -f $SIGN_KEY && -f $SIGN_CERT ]] || die "Signing options require --manual and both existing key/certificate files. DKMS uses distro signing configuration."
 [[ -x /lib/modules/$KVER/build/scripts/sign-file ]] || die "Kernel sign-file tool missing"
fi
# Never disable Secure Boot or silently import keys.
if command -v mokutil >/dev/null; then mokutil --sb-state || true;fi
if [[ $MODE == dkms ]]; then
 need dkms
 DEST=/usr/src/$MODULE-$VERSION
 if [[ -e $DEST ]]; then
  [[ -d $DEST && ! -L $DEST ]] || die "Unexpected source path: $DEST"
  [[ -f $DEST/.HwsClassic-owned ]] || die "Unmanaged DKMS directory: $DEST"
  check_source "$DEST"
 else copy_source "$DEST";printf 'HwsClassic installer\n' > "$DEST/.HwsClassic-owned";fi
 status=$(dkms status -m "$MODULE" -v "$VERSION")
 if [[ -z $status ]]; then dkms add -m "$MODULE" -v "$VERSION";fi
 dkms build -m "$MODULE" -v "$VERSION" -k "$KVER" --force
 if (( LOAD )) && [[ $KVER == "$(uname -r)" ]]; then unload_current;fi
 dkms install -m "$MODULE" -v "$VERSION" -k "$KVER" --force
else
 if command -v dkms >/dev/null && [[ -n $(dkms status -m "$MODULE") ]]; then
  die 'DKMS already manages HwsClassic. Use --dkms, or uninstall the DKMS package before manual install.'
 fi
 WORK=$(mktemp -d /tmp/HwsClassic-build.XXXXXX)
 cleanup_build() {
  rc=$?;trap - EXIT
  case $WORK in /tmp/HwsClassic-build.??????) [[ -d $WORK && ! -L $WORK ]] && rm -rf -- "$WORK";; esac
  log "Installer finished: status=$rc log=$LOGFILE";exit "$rc"
 }
 trap cleanup_build EXIT
 copy_source "$WORK"
 make -C "$WORK" KERNELDIR="/lib/modules/$KVER/build" -j"$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)"
 if [[ -n $SIGN_KEY ]]; then
  /lib/modules/"$KVER"/build/scripts/sign-file sha256 "$SIGN_KEY" "$SIGN_CERT" "$WORK/HwsClassic.ko"
  log "Built module signed; certificate must already be trusted by the target kernel."
 fi
 verify_module "$WORK/$MODULE.ko"
 if (( LOAD )) && [[ $KVER == "$(uname -r)" ]]; then unload_current;fi
 DEST=/lib/modules/$KVER/extra/HwsClassic.ko
 mkdir -p "$(dirname "$DEST")"
 [[ ! -L $DEST ]] || die "Refusing symlink: $DEST"
 if [[ -f $DEST ]]; then cp -p "$DEST" "$LOGDIR/HwsClassic-$KVER-before-$$.ko";fi
 install -m 0644 "$WORK/HwsClassic.ko" "$DEST"
fi
depmod -a "$KVER"
verify_module "$(modinfo -k "$KVER" -n "$MODULE")"
save_tools
if (( AUTOLOAD )); then configure_autoload;fi
log "Installed module: $(modinfo -k "$KVER" -n "$MODULE")"
if (( LOAD )) && [[ $KVER == "$(uname -r)" ]]; then
 if ! modprobe "$MODULE"; then
  die 'Module installed but load failed. Inspect dmesg. If a key was rejected, enroll a trusted signing certificate using your distribution DKMS/MOK procedure; see README.md.'
 fi
 [[ $(cat /sys/module/HwsClassic/version) == "$VERSION" ]] || die 'Loaded module version mismatch'
 log "Loaded version=$(cat /sys/module/HwsClassic/version)"
else log 'Installed on disk; not loaded into the running kernel.';fi
log 'Installation completed. Management menu: sudo bash setup.sh'
