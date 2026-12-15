#!/bin/bash
exec bash "$(dirname -- "${BASH_SOURCE[0]}")/hws-install.sh" --kylin "$@"
