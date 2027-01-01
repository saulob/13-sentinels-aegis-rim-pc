#!/usr/bin/env bash
# Builds 13_sentinels_aegis_rim on Linux x86_64 incrementally (Clang, CMake + Ninja): the Linux counterpart of
# tools\build.ps1. The one build configuration, RelWithDebInfo, is what is tested and what the AppImage contains.
#
#   tools/build.sh                   build build/cmake/linux/bin/13_sentinels_aegis_rim
#   tools/build.sh --clean           delete build/cmake/linux first
#   tools/build.sh --test            also build and run the focused headless tests (no window, game, audio or network);
#                                    TSR_TEST_IMAGES names the folder with the real boot images of the nine builds,
#                                    TSR_TEST_MOD_PACKAGE the real Russian translation, TSR_TEST_GAMES the prepared games
#   tools/build.sh [--test-timeout SECONDS] --only-tests TEST...
#                                    build and run just these headless tests, without the program; with --serve ORDERS
#                                    before it, as tools\test.ps1 orders in that file and within its limits
#   tools/build.sh --run [args...]   start that loader (further arguments go to it); ends with "Full log: <path>"
#
# Missing tools or libraries are listed; UbuntuBuild has them, and packaging/linux/ci-deps.sh prepares another Ubuntu
# 20.04 (the release baseline).
# TSR_COMPILE_JOBS is the most compilers at once; without it Ninja decides.
# FFmpeg is built from its pinned source into build/deps/linux by tools/build-ffmpeg-linux.sh.
set -euo pipefail
[[ -z ${UB_RUN_ID:-} && -x /opt/ubuntu-build/bin/ub-run ]] && exec /opt/ubuntu-build/bin/ub-run --project 13s --config dev -- bash "$0" "$@"
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
# shellcheck source=_linux_env.sh
. "$root/tools/_linux_env.sh"
# shellcheck source=_run_log.sh
. "$root/tools/_run_log.sh"
# shellcheck source=_linux_tests.sh
. "$root/tools/_linux_tests.sh"
require_ub_run
build_dir=$root/build/cmake/linux
deps_dir=$root/build/deps/linux
config=RelWithDebInfo
clean=0 test=0 run=0 test_timeout=300 orders_file=
loader_args=() only_tests=()
while (($#)); do
    case $1 in
        --clean) clean=1 ;;
        --test) test=1 ;;
        --test-timeout) test_timeout=${2:-}; (($# < 2)) || shift ;;
        --serve) orders_file=${2:-}; (($# < 2)) || shift ;;
        --only-tests) shift; only_tests=("$@"); (($#)) || { echo '--only-tests needs the name of a test' >&2; exit 2; }; break ;;
        --run) run=1; shift; loader_args=("$@"); break ;;
        -h|--help) sed -n '2,18p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done

# The headless tests of tools\test.ps1 that build on Linux. Windows-only by design: tsr-memory-windows-tests (the
# Windows memory API), tsr-log-tests (GUI-subsystem streams) and tsr-update-helper-tests (trg-updater.exe).
linux_tests=(
    tsr-release-smoke-tests
    tsr-runtime-tests
    tsr-module-history-tests
    tsr-isa-tests
    tsr-mod-files-tests
    tsr-savedata-tests
    tsr-savedata-param-tests
    tsr-save-image-tests
    tsr-save-thumbnail-tests
    tsr-game-profile-tests
    tsr-folder-install-tests
    tsr-executable-identity-tests
    tsr-regional-edition-tests
    tsr-build-diagnosis-tests
    tsr-mods-tests
    tsr-mod-install-tests
    tsr-russian-translation-tests
    tsr-localization-tests
    tsr-descriptor-reads-tests
    tsr-text-watch-tests
    tsr-text-layout-tests
    tsr-ptbr-runtime-tests
    tsr-ptbr-counterproofs
    tsr-ptbr-tools-tests
    tsr-ptbr-real-tests
    tsr-ptbr-t01-tests
    tsr-ptbr-ui-tests
    tsr-ptbr-storage-tests
    tsr-ptbr-product-tests
    tsr-build-parity-tests
    tsr-feature-parity-tests
    tsr-bugreports01-tests
    tsr-bugreports02-tests
    tsr-bugreports03-tests
    tsr-bugreports03-counterproofs
    tsr-bugreports04-install-tests
    tsr-bugreports04-package-tests
    tsr-bugreports04-counterproofs
    tsr-bugreports04-map-tests
    tsr-bugreports04-report-tests
    tsr-bugreports04-map-counterproofs
    tsr-bugreports04-logs-tests
    tsr-bugreports04-logs-counterproofs
    tsr-bugreports04-discovery-tests
    tsr-bugreports04-preservation-tests
    tsr-bugreports04-discovery-counterproofs
    tsr-bugreports05-tests
    tsr-bugreports05-build-tests
    tsr-bugreports05-counterproofs
    tsr-bugreports06-shader-tests
    tsr-bugreports06-draw-tests
    tsr-bugreports06-counterproofs
    tsr-bugreports06-corpus-tests
    tsr-bugreports06-review-tests
    tsr-bugreports06-review-counterproofs
    tsr-pr09-metadata-tests
    tsr-pr09-install-tests
    tsr-pr09-trophy-tests
    tsr-pr09-counterproofs
    tsr-platform-parity-tests
    tsr-launcher-tests
    tsr-install-source-tests
    tsr-install-concurrency-tests
    tsr-menu-buttons-ui-tests
    tsr-cheats-ui-tests
    tsr-cheats-hotkey-tests
    tsr-cheats-hotkey-counterproofs
    tsr-cheats-menu-parity-tests
    tsr-cheats-menu-parity-counterproofs
    tsr-ultrawide-ui-tests
    tsr-mods-ui-tests
    tsr-bug-report-tests
    tsr-bug-report-feedback-tests
    tsr-bug-report-ui-tests
    tsr-window-tests
    tsr-window-startup-tests
    tsr-sdl-compat-tests
    tsr-update-tests
    tsr-update-network-tests
    tsr-game-hook-tests
    tsr-menu-buttons-tests
    tsr-input-release-tests
    tsr-input-release-counterproofs
    tsr-cheats-tests
    tsr-ultrawide-tests
    tsr-ultrawide-hooks-tests
    tsr-ultrawide-scenes-tests
    tsr-ultrawide-scenes-counterproofs
    tsr-ultrawide-renderers-tests
    tsr-ultrawide-title-tests
    tsr-ultrawide-title-card-tests
    tsr-ultrawide-title-counterproofs
    tsr-skip-intro-scene-tests
    tsr-exit-game-editions-tests
    tsr-ptbr-title-alignment-tests
    tsr-window-flow-tests
    tsr-exit-game-tests
    tsr-game-feature-tests
    tsr-ajm-tests
    tsr-videodec2-tests
    tsr-frame-pacing-tests
    tsr-command-snapshot-tests
    tsr-renderer-selection-tests
    tsr-launcher-no-vulkan-tests
    tsr-launcher-no-vulkan-ui-tests
    tsr-launcher-no-vulkan-integration-tests
    tsr-launcher-no-vulkan-loader-tests
    tsr-launcher-no-vulkan-loading-tests
    tsr-launcher-no-vulkan-instances-tests
    tsr-launcher-no-vulkan-counterproofs
    tsr-opengl-backend-tests
    tsr-opengl-perf-tests
    tsr-graphics-tests
    tsr-ultrawide-presentation-tests
    tsr-run-log-tests
)

step() { printf '\n==> %s\n' "$*"; }
die() { echo "ERROR: $*" >&2; exit 1; }

[[ $test_timeout =~ ^[1-9][0-9]*$ ]] || { echo '--test-timeout needs a number of seconds' >&2; exit 2; }
[[ -z $orders_file || -f $orders_file ]] || { echo '--serve needs the file with the orders' >&2; exit 2; }
for name in "${only_tests[@]}"; do
    [[ " ${linux_tests[*]} " == *" $name "* ]] || { echo "Unknown Linux test: $name" >&2; exit 2; }
done

[[ $(uname -s) == Linux && $(uname -m) == x86_64 ]] || die 'This script builds for Linux x86_64 only (Windows: tools\build.ps1).'

export CC=${CC:-clang} CXX=${CXX:-clang++}
serve_jobs=${TSR_COMPILE_JOBS:-4}
[[ -z $orders_file ]] || export UB_JOBS=$serve_jobs
missing=()
for tool in "$CC" "$CXX" cmake ninja pkg-config git make curl xz; do
    command -v "$tool" >/dev/null || missing+=("$tool")
done
command -v glslang >/dev/null || command -v glslangValidator >/dev/null || missing+=(glslang)
if command -v pkg-config >/dev/null; then
    for module in sdl3 freetype2 libpng zlib openssl libxxhash vulkan; do
        pkg-config --exists "$module" || missing+=("pkg-config:$module")
    done
fi
if ((${#missing[@]})); then
    echo "Missing: ${missing[*]}" >&2
    echo 'UbuntuBuild is provisioned once for all projects (ub-doctor checks it); packaging/linux/ci-deps.sh prepares another Ubuntu 20.04 system (docs/LINUX.md).' >&2
    exit 1
fi

step "Toolchain $($CC --version | head -1), $config"

prepare_sources() {
step 'Third-party sources (gpu/deps.txt)'
patches_of() {
    local LC_ALL=C dir=$1 file
    PATCHES=()
    for file in "$dir"/*.patch; do
        [[ -f $file ]] || continue
        PATCHES+=("$file")
    done
}
# The same fingerprint as Get-PatchFingerprint in tools\_common.ps1, so a checkout fetched on Windows stays current.
patches_fingerprint() {
    local file hash
    (($#)) || return 0
    for file in "$@"; do
        hash=$(sha256sum < "$file" | cut -d' ' -f1)
        printf '%s:%s\n' "$(basename "$file")" "${hash^^}"
    done | sha256sum | cut -d' ' -f1 | tr 'a-f' 'A-F'
}
while read -r path url commit; do
    [[ -z ${path:-} || $path == \#* ]] && continue
    dir=$root/gpu/$path
    patches_of "$root/gpu/patches/$(basename "$path")"
    fingerprint=$(patches_fingerprint "${PATCHES[@]}")
    expected=$commit
    [[ -n $fingerprint ]] && expected=$commit$'\n'$fingerprint
    [[ -f $dir/.tsr_commit && $(tr -d '\r' < "$dir/.tsr_commit") == "$expected" ]] && continue
    echo "Fetching $path (${commit:0:7})"
    rm -rf "$dir"
    mkdir -p "$dir"
    git -C "$dir" init --quiet
    git -C "$dir" fetch --quiet --depth 1 "$url" "$commit"
    git -C "$dir" -c advice.detachedHead=false checkout --quiet FETCH_HEAD
    [[ -f $dir/.gitmodules ]] && git -C "$dir" submodule update --quiet --init --recursive --depth 1
    for patch in "${PATCHES[@]}"; do
        git -C "$dir" apply "$patch"
    done
    printf '%s' "$expected" > "$dir/.tsr_commit"
done < <(tr -d '\r' < "$root/gpu/deps.txt")

step 'FFmpeg (packaging/linux/ffmpeg.env)'
bash "$root/tools/build-ffmpeg-linux.sh" "$deps_dir"

((clean)) && { step 'Cleaning build/cmake/linux'; rm -rf "$build_dir"; }
if ! grep -qs "CMAKE_BUILD_TYPE:STRING=$config" "$build_dir/CMakeCache.txt" || [[ ! -f $build_dir/build.ninja ]]; then
    step 'Configuring'
    cmake -S "$root" -B "$build_dir" -G Ninja -DCMAKE_BUILD_TYPE=$config \
        -DCMAKE_C_COMPILER="$CC" -DCMAKE_CXX_COMPILER="$CXX" -DCMAKE_PREFIX_PATH="$deps_dir/ffmpeg"
fi
}
# For the test runner the preparation is held to its limits too, not only what it orders later.
if [[ -n $orders_file ]]; then
    open_group
    if [[ -n $run_group ]]; then
        trap 'remove_group "$run_group"' EXIT
        # Not as part of a list: a list would let the steps go on after one failed.
        (
            mkdir "$run_group/prepare" 2>/dev/null && limit_memory "$run_group/prepare" "${TSR_PREPARE_MEGABYTES:-4096}" && echo "$BASHPID" > "$run_group/prepare/cgroup.procs"
            prepare_sources
        )
        close_group prepare > /dev/null
    else
        prepare_sources
    fi
else
    prepare_sources
fi
if ((${#only_tests[@]})); then
    echo "TIME preparation $SECONDS"
    if [[ -n $orders_file ]]; then
        serve_tests "$build_dir" "$test_timeout" "$orders_file"
        exit 0
    fi
    step "Building ${#only_tests[@]} test program(s)"
    # An older program never stands in for one that did not build.
    ninja -C "$build_dir" -k 0 "${only_tests[@]}" || for name in "${only_tests[@]}"; do
        ninja -C "$build_dir" "$name" >/dev/null 2>&1 || broken_tests[$name]='it did not build; no older program was run'
    done
    run_tests "$build_dir/bin" "$test_timeout" "${only_tests[@]}"
    ((failed_tests == 0)) || exit 1
    exit 0
fi
step 'Building'
targets=(tsr_game)
((test)) && targets+=("${linux_tests[@]}")
ninja -C "$build_dir" ${TSR_COMPILE_JOBS:+-j "$TSR_COMPILE_JOBS"} "${targets[@]}"
loader=$build_dir/bin/13_sentinels_aegis_rim
[[ -x $loader ]] || die "Missing $loader"

failed=()
if ((test)); then
    missed=()
    said=$(mktemp)
    whole_timeout=$((test_timeout > 900 ? test_timeout : 900)) # some read every real file
    for name in "${linux_tests[@]}"; do
        step "Test $name"
        if (cd "$build_dir/bin" && prlimit --core=1:1 timeout -k 10 "$whole_timeout" "./$name" 2>&1) | tee "$said"; then
            if grep -qE '^(skipped|not covered): ' "$said"; then
                echo "    PARTIAL ($name)"
                missed+=("$name")
            else
                echo "    PASS"
            fi
        else
            echo "    FAIL ($name)"
            failed+=("$name")
        fi
    done
    rm -f "$said"
    printf '\n13 Sentinels: Aegis Rim - Linux tests: %d run, %d failed, %d with parts that could not run\n' "${#linux_tests[@]}" "${#failed[@]}" "${#missed[@]}"
    ((${#missed[@]} == 0)) || printf '  not whole: %s\n' "${missed[@]}"
    ((${#failed[@]} == 0)) || { printf '  failed: %s\n' "${failed[@]}"; exit 1; }
fi

version=CUSA19610-1.00
view=$root/game/prepared/$version image=$root/build/image/$version
if [[ -f $view/.tsr_view.json ]]; then
    if [[ ! -f $image/boot.bin || $view/.tsr_view.json -nt $image/boot.bin ||
          $root/launcher/boot_image.cpp -nt $image/boot.bin || $root/launcher/game_profile.h -nt $image/boot.bin ]]; then
        step 'Updating the boot image'
        "$loader" --prepare-image "$view" "$image"
    fi
else
    echo 'The game is not installed yet: start the loader and use Install game... on the launcher'\''s Play page.'
fi
printf '\nBuilt %s\n' "$loader"
python3 -B "$root/tools/localization/size_report.py" --built || true
((run)) || exit 0
cd -- "$(dirname -- "$loader")"
code=0
run_with_log "$loader" "${loader_args[@]}" || code=$?
exit "$code"
