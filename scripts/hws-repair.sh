#!/bin/bash
# Rebuild/reinstall this source version for the running kernel.
exec bash "$(dirname -- "${BASH_SOURCE[0]}")/hws-install.sh" "$@"
