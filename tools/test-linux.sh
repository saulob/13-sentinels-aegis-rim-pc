#!/usr/bin/env bash
# The Linux half of tools\test.ps1 -Issue, which starts it through wsl.exe: brings the Linux mirror of the checkout up to
# date and builds and runs only the named headless tests there, incrementally. The program is not built, nothing is
# packaged, and nothing is written into the checkout but the title's frames, in TSR_TITLE_PROOF where that names a folder,
# and the small packs and scans of the translation's tests, in TSR_TEST_LOCALIZATION.
#
#   tools/test-linux.sh [--test-timeout SECONDS] [--test-jobs N] TEST...
#
# TSR_TEST_IMAGES names the folder with the real boot images of the nine builds, TSR_TEST_MOD_PACKAGE the real Russian
# translation, TSR_TEST_GAMES the prepared games and TSR_TEST_SAVEDATA a folder of saves; all are only read.
set -euo pipefail
[[ -z ${UB_RUN_ID:-} && -x /opt/ubuntu-build/bin/ub-run ]] && exec /opt/ubuntu-build/bin/ub-run --project 13s --config dev -- bash "$0" "$@"
source=$(cd -- "$(dirname -- "$0")/.." && pwd -P)
# shellcheck source=_linux_env.sh
. "$source/tools/_linux_env.sh"
require_ub_run
options=()
while (($#)); do
    case $1 in
        --test-timeout) options+=(--test-timeout "${2:-}"); (($# < 2)) || shift ;;
        --test-jobs) options+=(--test-jobs "${2:-}"); (($# < 2)) || shift ;;
        -h|--help) sed -n '2,10p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
        -*) echo "Unknown option: $1" >&2; exit 2 ;;
        *) break ;;
    esac
    shift
done
(($#)) || { echo 'Name the tests to run (tools/build.sh lists them).' >&2; exit 2; }
command -v rsync >/dev/null || { echo 'ERROR: rsync is missing. UbuntuBuild is provisioned once for all projects (ub-doctor checks it).' >&2; exit 1; }

printf '\n==> Mirroring the sources\n'
mirror_checkout "$source" changes
echo "TIME mirror $SECONDS"
cd "$mirror"
exec bash tools/build.sh "${options[@]}" --only-tests "$@"
