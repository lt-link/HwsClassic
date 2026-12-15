#!/bin/bash
exec bash "$(dirname -- "${BASH_SOURCE[0]}")/scripts/hws-dkms-install.sh" "$@"
