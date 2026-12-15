#!/bin/bash
set -eu
TOP=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
action=${1:-list}
if (( $# )); then shift; fi
case $action in
 list) exec bash "$TOP/scripts/check-environment.sh";;
 linein) exec bash "$TOP/tests/test-audio.sh" --linein "$@";;
 video|audio|multiapp|camera|all) exec bash "$TOP/tests/test-$action.sh" "$@";;
 play|play2) exec bash "$TOP/play/$action.sh" "$@";;
 log) exec bash "$TOP/scripts/collect-log.sh" "$@";;
 -h|--help) echo 'bash test.sh list | camera | video [NODE FORMAT WIDTH HEIGHT FPS COUNT] | linein [hw:N,0 OUTPUT.wav] | audio [hw:N,0 OUTPUT.wav] | multiapp [NODE FORMAT] | all | play | play2 | log'
 echo 'FORMAT: YUYV (default), NV12, RGB3, BGR3, XR24';;
 *) echo 'Unknown test. Run bash test.sh --help' >&2; exit 2;;
esac
