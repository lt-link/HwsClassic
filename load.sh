#!/bin/bash
# Temporary load of the module produced by build.sh.
source "$(dirname -- "${BASH_SOURCE[0]}")/scripts/common.sh"
root_required
valid_kernel
need modinfo
need insmod
check_previous_driver
[[ ! -d /sys/module/$MODULE ]] || die 'Already loaded. Close capture clients and run sudo bash src/rmmod.sh first.'
KO="$TOP/build/$KVER/$MODULE.ko"
[[ -f $KO ]] || die "Run bash build.sh first. Missing $KO"
verify_module "$KO"
sh "$TOP/src/load.sh"
insmod "$KO"
[[ $(cat "/sys/module/$MODULE/version") == "$VERSION" ]] || die 'Loaded version mismatch'
log "Loaded $KO for this session. Run bash test.sh list."
