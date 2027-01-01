#!/usr/bin/env bash
# The Linux half of tools\package-release.ps1, which starts it through wsl.exe: builds and tests the checkout that lives
# on a Windows drive, writes the Linux feature contract, packages the AppImage and copies the AppImage, its .sha256,
# the debug symbols and the contract back into the checkout. Local only: nothing is published, tagged or uploaded.
#
#   tools/package-release-linux.sh [--clean] [--skip-build | --skip-tests] [--out-dir DIR]
#   tools/package-release-linux.sh --verify FILE | --compare FILE   checks a finished AppImage and builds nothing
#
# --skip-build packages the existing build. --skip-tests compiles and runs no test: only the program that writes the
# feature contract is built besides the port, and every check of the AppImage stays. --out-dir takes the place of dist/
# in the checkout.
#
# A Windows drive is slow to build on and has no Unix file modes, so the sources are mirrored (only what changed) into
# ${TSR_WSL_BUILD_DIR:-${UB_WORK:-~/.cache/13-sentinels-aegis-rim-pc-build}}. There tools/build.sh --test builds and
# runs every headless Linux test (TSR_TEST_IMAGES names the real boot images of the nine builds),
# tsr-platform-parity-tests writes the contract and tools/package-linux.sh packages. Needs the build environment of
# UbuntuBuild (or of packaging/linux/ci-deps.sh) and rsync; nothing is installed here.
set -euo pipefail
[[ -z ${UB_RUN_ID:-} && -x /opt/ubuntu-build/bin/ub-run ]] && exec /opt/ubuntu-build/bin/ub-run --project 13s --config release -- bash "$0" "$@"
source=$(cd -- "$(dirname -- "$0")/.." && pwd -P)
# shellcheck source=_linux_env.sh
. "$source/tools/_linux_env.sh"
# shellcheck source=_linux_tests.sh
. "$source/tools/_linux_tests.sh"
require_ub_run
clean=0 skip_build=0 skip_tests=0 out_dir=$source/dist finished= option=
while (($#)); do
    case $1 in
        --clean) clean=1 ;;
        --skip-build) skip_build=1 ;;
        --skip-tests) skip_tests=1 ;;
        --out-dir) out_dir=${2:?--out-dir needs a folder}; shift ;;
        --verify) option=--verify-appimage finished=$(realpath -e -- "${2:?--verify needs a file}"); shift ;;
        --compare) option=--compare finished=$(realpath -e -- "${2:?--compare needs a file}"); shift ;;
        -h|--help) sed -n '2,17p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done
((skip_build == 0 || skip_tests == 0)) || { echo '--skip-tests builds and --skip-build does not: choose one of them' >&2; exit 2; }

step() { printf '\n==> %s\n' "$*"; }
die() { echo "ERROR: $*" >&2; exit 1; }

# This shell, and so everything it starts, in the group of the run; without groups, processor affinity and priority are left.
hold_to_limits() {
    local own last=$(($(nproc --all) - 1))
    renice -n 10 -p $$ >/dev/null || true
    open_group
    own=$(sed -n 's/^0:://p' "/proc/$$/cgroup" 2>/dev/null) || own=
    if [[ -n $run_group ]] && { mkdir "$run_group/release" && echo $$ >"$run_group/release/cgroup.procs"; } 2>/dev/null; then
        # shellcheck disable=SC2064
        trap "leave_limits '${own:-/}'" EXIT
    else
        [[ -z $run_group ]] || remove_group "$run_group"
        taskset -cp "0-$((last < run_cpus - 1 ? last : run_cpus - 1))" $$ >/dev/null || true
    fi
}
leave_limits() { # the group this shell came from
    { echo $$ >"$cgroups$1/cgroup.procs" || echo $$ >"$cgroups/cgroup.procs"; } 2>/dev/null || return 0
    close_group release >/dev/null || true
    remove_group "$run_group" || true
}

[[ $(uname -s) == Linux && $(uname -m) == x86_64 ]] || die 'This needs Linux x86_64 (WSL2 on a 64-bit PC).'
command -v rsync >/dev/null || die 'rsync is missing. UbuntuBuild is provisioned once for all projects (ub-doctor checks it); on another Ubuntu 20.04 machine run packaging/linux/ci-deps.sh.'
if [[ -n ${TSR_TEST_IMAGES:-} && ! -d $TSR_TEST_IMAGES ]]; then
    die "TSR_TEST_IMAGES names $TSR_TEST_IMAGES, which is not a folder"
fi
host_glibc=$(getconf GNU_LIBC_VERSION | cut -d' ' -f2)
max_glibc=$(sed -n 's/^max_glibc=//p' "$source/tools/package-linux.sh")
[[ $(printf '%s\n' "$host_glibc" "$max_glibc" | sort -V | tail -1) == "$max_glibc" ]] ||
    die "This system has glibc $host_glibc; the AppImage is built on Ubuntu 20.04 (glibc $max_glibc): UbuntuBuild, or a system prepared by packaging/linux/ci-deps.sh."

[[ $skip_tests == 0 && -z $finished ]] || hold_to_limits
record=$source/build/release/package-record-linux.txt
if [[ $option == --verify-appimage ]]; then
    TSR_SOURCE_CHECKOUT=$source bash "$source/tools/package-linux.sh" "$option" "$finished" --record "$record"
    exit
fi
step 'Mirroring the sources'
mirror_checkout "$source"

cd "$mirror"
if [[ -n $finished ]]; then
    TSR_SOURCE_CHECKOUT=$source bash tools/package-linux.sh "$option" "$finished" --record "$record"
    exit
fi
((clean)) && rm -rf build/cmake/linux
rm -rf dist
if ((skip_build)); then
    step 'Using the existing Linux build (--skip-build): its tests are not run again'
elif ((skip_tests)); then
    step 'Building without running any test (--skip-tests)'
    bash tools/build.sh
    ninja -C build/cmake/linux ${TSR_COMPILE_JOBS:+-j "$TSR_COMPILE_JOBS"} tsr-platform-parity-tests
    left=$(ninja -C build/cmake/linux tsr_game tsr-platform-parity-tests) || { echo "$left"; die 'The second look at the build failed'; }
    echo "$left"
    grep -q '^ninja: no work to do' <<<"$left" || die 'The programs are older than the sources: Ninja still had something to build'
else
    step "Building and running every headless Linux test${TSR_TEST_IMAGES:+ (real boot images: $TSR_TEST_IMAGES)}"
    bash tools/build.sh --test
fi
parity=build/cmake/linux/bin/tsr-platform-parity-tests
[[ -x $parity ]] || die "Missing $parity (run without --skip-build)"
mkdir -p build/release
contract=--contract
((skip_tests == 0)) || contract=--contract-only
(cd build/cmake/linux/bin && ./tsr-platform-parity-tests $contract "$mirror/build/release/feature-contract-linux.txt")

if ((skip_tests)); then
    step 'The fixtures of the packaging script are not run again (--skip-tests)'
else
    step 'Release checks of the packaging script (fixtures)'
    bash tools/package-linux.sh --self-test
fi
TSR_SOURCE_CHECKOUT=$source bash tools/package-linux.sh --skip-build

step "Copying the AppImage into $out_dir"
mkdir -p "$out_dir" "$source/build/release"
shopt -s nullglob
images=(dist/13SentinelsAegisRimPC-v*-x86_64.AppImage)
((${#images[@]} == 1)) || die "Expected one AppImage in $mirror/dist, found ${#images[@]}"
name=$(basename -- "${images[0]}" .AppImage)
rm -rf "$out_dir/$name.AppImage" "$out_dir/$name.AppImage.sha256" "$out_dir/$name-symbols"
cp -- "dist/$name.AppImage" "dist/$name.AppImage.sha256" "$out_dir/"
cp -r -- "dist/$name-symbols" "$out_dir/"
cp -- build/release/feature-contract-linux.txt build/release/package-record-linux.txt "$source/build/release/"
(cd "$out_dir" && sha256sum -c "$name.AppImage.sha256")
printf '\nLinux AppImage: %s\n' "$out_dir/$name.AppImage"
