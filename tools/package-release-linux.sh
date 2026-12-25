#!/usr/bin/env bash
# The Linux half of tools\package-release.ps1, which starts it through wsl.exe: builds and tests the checkout that lives
# on a Windows drive, writes the Linux feature contract, packages the AppImage and copies the AppImage, its .sha256,
# the debug symbols and the contract back into the checkout. Local only: nothing is published, tagged or uploaded.
#
#   tools/package-release-linux.sh [--clean] [--skip-build]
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
require_ub_run
clean=0 skip_build=0
while (($#)); do
    case $1 in
        --clean) clean=1 ;;
        --skip-build) skip_build=1 ;;
        -h|--help) sed -n '2,12p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done

step() { printf '\n==> %s\n' "$*"; }
die() { echo "ERROR: $*" >&2; exit 1; }
# Compares the folders themselves: one drive can be mounted under two names.
is_in() { # path folder
    local path=$1
    until [[ ${path:-/} -ef $2 ]]; do
        [[ $path == /* ]] || return 1
        path=${path%/*}
    done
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

mirror=$(realpath -m -- "${TSR_WSL_BUILD_DIR:-${UB_WORK:-${XDG_CACHE_HOME:-$HOME/.cache}/13-sentinels-aegis-rim-pc-build}}")
home=$(realpath -m -- "$HOME")
if is_in "$mirror" "$source" || is_in "$source" "$mirror" || is_in "$home" "$mirror" ||
   [[ $mirror/ == */.git/* ]]; then
    die "$mirror cannot be the build folder: it is, holds or lies in the checkout, the home folder or a Git repository's data."
fi
# rsync --delete empties it of everything else, so a folder named by hand must be new, empty or an earlier mirror.
if [[ -n ${TSR_WSL_BUILD_DIR:-} && -d $mirror && -n $(ls -A -- "$mirror") ]]; then
    [[ ! -e $mirror/.git ]] && grep -qs '^project(thirteen_sentinels_aegis_rim_pc ' "$mirror/CMakeLists.txt" ||
        die "$mirror holds other files; name an empty folder in TSR_WSL_BUILD_DIR."
fi
mkdir -p "$mirror"

step "Mirroring the sources into $mirror"
# Content, not timestamps, decides what is copied: a restored older file must still rebuild.
rsync -rl --checksum --no-times --delete --chmod=D755,F644 \
    --exclude '/.git' --exclude '/game' --exclude '/user' --exclude '/cache' --exclude '/logs' --exclude '/build' \
    --exclude '/dist' --exclude '/out' --exclude '/.venv' --exclude '__pycache__' \
    --exclude '/.ub-lastuse' "$source/" "$mirror/"
chmod +x "$mirror"/tools/*.sh "$mirror"/packaging/linux/*.sh "$mirror"/packaging/linux/AppRun

cd "$mirror"
((clean)) && rm -rf build/cmake/linux
rm -rf dist
if ((skip_build)); then
    step 'Using the existing Linux build (--skip-build): its tests are not run again'
else
    step "Building and running every headless Linux test${TSR_TEST_IMAGES:+ (real boot images: $TSR_TEST_IMAGES)}"
    bash tools/build.sh --test
fi
parity=build/cmake/linux/bin/tsr-platform-parity-tests
[[ -x $parity ]] || die "Missing $parity (run without --skip-build)"
mkdir -p build/release
(cd build/cmake/linux/bin && ./tsr-platform-parity-tests --contract "$mirror/build/release/feature-contract-linux.txt")

step 'Release checks of the packaging script (fixtures)'
bash tools/package-linux.sh --self-test
TSR_SOURCE_CHECKOUT=$source bash tools/package-linux.sh --skip-build

step "Copying the AppImage into $source/dist"
mkdir -p "$source/dist" "$source/build/release"
shopt -s nullglob
images=(dist/13SentinelsAegisRimPC-v*-x86_64.AppImage)
((${#images[@]} == 1)) || die "Expected one AppImage in $mirror/dist, found ${#images[@]}"
name=$(basename -- "${images[0]}" .AppImage)
rm -rf "$source/dist/$name.AppImage" "$source/dist/$name.AppImage.sha256" "$source/dist/$name-symbols"
cp -- "dist/$name.AppImage" "dist/$name.AppImage.sha256" "$source/dist/"
cp -r -- "dist/$name-symbols" "$source/dist/"
cp -- build/release/feature-contract-linux.txt "$source/build/release/feature-contract-linux.txt"
(cd "$source/dist" && sha256sum -c "$name.AppImage.sha256")
printf '\nLinux AppImage: %s\n' "$source/dist/$name.AppImage"
