#!/usr/bin/env bash
# UbuntuBuild integration of the Linux scripts. The real scripts run in a copy of the tree with synthetic files and
# stand-in commands: nothing is built, downloaded, installed or packaged, and the real caches, HOME and UbuntuBuild are
# not touched. One "STATE part: text" line is printed for every part.
#
#   bash tests/ubuntubuild_tests.sh [part...]
set -uo pipefail
root=$(cd -- "$(dirname -- "$0")/.." && pwd -P)
unset "${!UB_@}" "${!TSR_@}" "${!FAKE_@}" WSL_DISTRO_NAME XDG_CACHE_HOME SUDO_UID CC CXX
export LC_ALL=C.UTF-8
all_parts=(guards entry cache ffmpeg runtime store import mirror rsync skiptests)

checks=0 failures=0 skipped=
fail_check() { failures=$((failures + 1)); echo "  [$part] $1"; }
check() { # description command...
    local what=$1
    shift
    checks=$((checks + 1))
    "$@" >/dev/null 2>&1 || fail_check "$what"
}
check_not() { # description command...
    local what=$1
    shift
    checks=$((checks + 1))
    if "$@" >/dev/null 2>&1; then fail_check "$what"; fi
}
sha_of() { sha256sum <"$1" | cut -d' ' -f1; }
no_parts() { [[ -z $(find "$1" -name '*.part*' -o -name '*.new*') ]]; }
logged() { grep -c -- "^$1" "$FAKE_LOG" || true; }
stub() { cat >"$work/bin/$1"; chmod +x "$work/bin/$1"; }

declare -A configs=([tools/build.sh]=dev [tools/build-ffmpeg-linux.sh]=dev [tools/package-linux.sh]=release
                    [tools/package-release-linux.sh]=release [tools/test-linux.sh]=dev [tools/build-appimage-runtime.sh]=release)

make_tree() {
    work=$(mktemp -d -- "${TMPDIR:-/tmp}/tsr-ubuntubuild.XXXXXXXX") || exit 1
    work=$(cd -- "$work" && pwd -P)
    trap 'cd / && rm -rf -- "$work"' EXIT
    cd -- "$work" || exit 1
    tree="$work/Seção 日本 tree"
    mkdir -p "$tree/tools" "$tree/patches" "$tree/packaging" "$work/bin" "$work/home"
    cp "$root"/tools/*.sh "$tree/tools/"
    cp -r "$root/patches/appimage-runtime" "$tree/patches/"
    cp -r "$root/packaging/linux" "$tree/packaging/"
    echo 'project(thirteen_sentinels_aegis_rim_pc VERSION 9.9.9 LANGUAGES C CXX)' >"$tree/CMakeLists.txt"
    export HOME=$work/home FAKE_LOG=$work/commands.log FAKE_REMOTE=$work/remote FAKE_UB_RUN=$work/ub-run
    : >"$FAKE_LOG"
    # The copies look for this stand-in, so a real ub-run of the machine is never started.
    sed -i 's|/opt/ubuntu-build/bin/ub-run|"$FAKE_UB_RUN"|g' "$tree"/tools/*[!v].sh "$tree/packaging/linux/ci-deps.sh"
    local tool
    for tool in apt apt-get dpkg-reconfigure update-alternatives add-apt-repository sudo gpg wget git unshare chroot mount \
                cmake ninja make clang clang++ pkg-config wsl.exe; do
        printf '#!/usr/bin/env bash\necho "%s $*" >>"$FAKE_LOG"\nexit 1\n' "$tool" | stub "$tool"
    done
    stub curl <<'EOF'
#!/usr/bin/env bash
echo "curl ${*: -1}" >>"$FAKE_LOG"
url=${*: -1}
while (($#)); do [[ $1 == -o ]] && out=$2; shift; done
[[ -z ${FAKE_CURL_DELAY:-} ]] || sleep "$FAKE_CURL_DELAY"
source=$FAKE_REMOTE
[[ ! -d $FAKE_REMOTE ]] || source=$FAKE_REMOTE/${url##*/}
if [[ -n ${FAKE_CURL_CUT:-} ]]; then head -c 4 "$source" >"$out"; exit "$FAKE_CURL_CUT"; fi
cat "$source" >"$out"
EOF
    # A folder that can be read but not written: no temporary file can be made in it.
    real_mktemp=$(command -v mktemp)
    export REAL_MKTEMP=$real_mktemp
    stub mktemp <<'EOF'
#!/usr/bin/env bash
[[ -z ${FAKE_READONLY:-} || ${*: -1} != "$FAKE_READONLY"/* ]] || exit 1
exec "$REAL_MKTEMP" "$@"
EOF
    stub uname <<'EOF'
#!/usr/bin/env bash
[[ ${1:-} == -m ]] && echo x86_64 || echo Linux
EOF
    printf '#!/usr/bin/env bash\necho "glibc ${FAKE_GLIBC:-2.31}"\n' | stub getconf
    export PATH=$work/bin:$PATH
}

# A shell script that carries the type 2 magic at offset 8 and answers like the runtime; every run leaves a trace.
make_runtimes() {
    PATCH_DIR=$tree/patches/appimage-runtime
    . "$PATCH_DIR/baseline.env"
    local mark="https://github.com/AppImage/type2-runtime/commit/${RUNTIME_COMMIT:0:7}"
    fake_runtime() { printf ':\n#     AI\002\necho "ran %s" >>"$FAKE_LOG"\necho "%s"\n' "$1" "$2"; }
    fake_runtime reviewed "$mark+extract-fallback" >"$work/reviewed"
    fake_runtime rebuilt "$mark+extract-fallback" >"$work/rebuilt"
    fake_runtime stock "$mark" >"$work/stock"
    chmod +x "$work/reviewed" "$work/rebuilt" "$work/stock"
    pin_runtime "$work/reviewed"
    stub readelf <<'EOF'
#!/usr/bin/env bash
case $1 in
    -h) printf '  Class:   %s\n  Machine:   %s\n' "${FAKE_CLASS:-ELF64}" "${FAKE_MACHINE:-Advanced Micro Devices X86-64}" ;;
    -d) [[ -z ${FAKE_NEEDED:-} ]] || echo ' 0x01 (NEEDED) Shared library: [libc.so.6]' ;;
esac
EOF
    { runtime_manifest_pins | sed 's/^runtime: /runtime: runtime-other-x86_64 /'; echo '  musl-1.2.5-r12'; } >"$work/manifest"
    sed 's/^upstream: .*/upstream: other/' "$work/manifest" >"$work/other-manifest"
    out="$work/out dir/runtime-x86_64"
    store="$work/runtime store"
    entry=$store/$RUNTIME_SHA256
}
pin_runtime() { # runtime
    sed -i "s/^RUNTIME_SHA256=.*/RUNTIME_SHA256=$(sha_of "$1")/" "$PATCH_DIR/baseline.env"
    . "$PATCH_DIR/baseline.env"
    . "$tree/tools/_linux_env.sh"
}
runtime_script() { UB_RUN_ID=test bash "$tree/tools/build-appimage-runtime.sh" "$out" "$work/runtime work" 2>&1; }
reviewed() { cmp -s "$1" "$work/reviewed"; }
fill_store() { rm -rf "$store"; mkdir -p "$entry"; cp "$1" "$entry/runtime-x86_64"; [[ -z ${2:-} ]] || cp "$2" "$entry/runtime.manifest"; }
fresh() { rm -rf "$work/out dir"; : >"$FAKE_LOG"; }

part_guards() {
    local file guard
    for file in "$root"/tools/*.sh "$root"/packaging/linux/*.sh "$root/tests/ubuntubuild_tests.sh"; do
        check "bash -n ${file#"$root"/}" bash -n "$file"
    done
    for file in "$root"/tools/*.sh "$root"/packaging/linux/* "$root/tests/ubuntubuild_tests.sh" "$root"/patches/appimage-runtime/*; do
        check_not "${file#"$root"/} has LF line endings" grep -q $'\r' "$file"
    done
    . "$root/patches/appimage-runtime/baseline.env"
    check 'the reviewed runtime pin is unchanged' test "$RUNTIME_SHA256" = 9e458da0e30e2dd06a206af0f345d98a872bf7c1ce69eba31d44e139488e4ab8
    check 'its source is unchanged' test "$RUNTIME_REPO $RUNTIME_TAG $RUNTIME_COMMIT" = \
        'https://github.com/AppImage/type2-runtime.git 20251108 dd6cebedcbddde9c82f89b011e8e1d40b6e43868'
    check 'its Alpine root is unchanged' test "$ALPINE_VERSION $ALPINE_SHA256" = \
        '3.21.0 55ea3e5a7c2c35e6268c5dcbb8e45a9cd5b0e372e7b4e798499a526834f7ed90'
    check 'its patch is unchanged' test "$(sha_of "$root/patches/appimage-runtime/0001-extract-and-run-when-fuse-fails.patch")" = \
        9abff6b867bb89a228df024035f28b229ca1149ea1cc172ebc10b2744b798a4e
    check 'the packager keeps the glibc 2.31 baseline' grep -qx 'max_glibc=2.31' "$root/tools/package-linux.sh"
    check_not 'only tools/_linux_env.sh downloads files' grep -nE '^[^#]*\b(curl|wget) +-' "$root"/tools/*[!v].sh
    check_not 'no script removes packages or manages distributions' grep -nE \
        'apt(-get)? +(-[^ ]+ +)*(upgrade|dist-upgrade|remove|purge|autoremove)|wsl(\.exe)? +--(shutdown|terminate|unregister|import|install)' \
        "$root"/tools/*.sh "$root"/tools/*.ps1 "$root"/packaging/linux/*.sh

    # ci-deps.sh as root on a stand-in Ubuntu 20.04, where its first change is an apt-get that only leaves a trace.
    printf '#!/usr/bin/env bash\necho 0\n' | stub id
    printf 'ID=ubuntu\nVERSION_ID=20.04\nPRETTY_NAME="Ubuntu 20.04"\n' >"$work/os-release"
    sed -i "s|^\\. /etc/os-release|. '$work/os-release'|" "$tree/packaging/linux/ci-deps.sh"
    ci_deps() { : >"$FAKE_LOG"; env "$@" bash "$tree/packaging/linux/ci-deps.sh" 2>&1; }
    check 'ci-deps.sh ends without an error in UbuntuBuild' ci_deps WSL_DISTRO_NAME=UbuntuBuild
    check 'and runs no command there' test ! -s "$FAKE_LOG"
    check 'and says why' eval 'ci_deps WSL_DISTRO_NAME=UbuntuBuild | grep -q "provisioned once for all projects"'
    ci_deps WSL_DISTRO_NAME=Focal >/dev/null
    check 'another Ubuntu 20.04 is still prepared' grep -q '^apt-get update' "$FAKE_LOG"
    ci_deps WSL_DISTRO_NAME=UbuntuBuild UB_FORCE_SETUP=1 >/dev/null
    check 'UB_FORCE_SETUP=1 overrides the guard' grep -q '^apt-get update' "$FAKE_LOG"
    printf '#!/bin/sh\n' >"$FAKE_UB_RUN"
    chmod +x "$FAKE_UB_RUN"
    ci_deps >/dev/null
    check 'ub-run identifies UbuntuBuild when sudo dropped its name' test ! -s "$FAKE_LOG"
    printf 'ID=ubuntu\nVERSION_ID=22.04\nPRETTY_NAME="Ubuntu 22.04"\n' >"$work/os-release"
    rm "$FAKE_UB_RUN"
    check_not 'a system other than 20.04 is refused' ci_deps WSL_DISTRO_NAME=Focal
    check 'before anything is changed' test ! -s "$FAKE_LOG"
}

part_entry() {
    local script config said code
    cat >"$FAKE_UB_RUN" <<'EOF'
#!/usr/bin/env bash
echo entered >>"$FAKE_LOG"
printf '<%s>' "$@"
printf '{%s}' "${TSR_TEST_IMAGES:-}" "${TSR_APPIMAGE_RUNTIME:-}" "${TSR_WSL_BUILD_DIR:-}"
exit "${FAKE_UB_EXIT:-7}"
EOF
    chmod +x "$FAKE_UB_RUN"
    for script in "${!configs[@]}"; do
        config=${configs[$script]}
        check "$script has the entry line of the UbuntuBuild contract" test "$(grep -A1 '^set -euo pipefail$' "$root/$script" | tail -1)" = \
            "[[ -z \${UB_RUN_ID:-} && -x /opt/ubuntu-build/bin/ub-run ]] && exec /opt/ubuntu-build/bin/ub-run --project 13s --config $config -- bash \"\$0\" \"\$@\""
        said=$(TSR_TEST_IMAGES='/mnt/s/a b' TSR_APPIMAGE_RUNTIME='/r ção' TSR_WSL_BUILD_DIR=/w \
            bash "$tree/$script" --clean 'a b' '' 'ção "日本"' '$HOME;x' 2>&1)
        code=$?
        check "$script enters as 13s/$config with its arguments and environment" test "$said" = \
            "<--project><13s><--config><$config><--><bash><$tree/$script><--clean><a b><><ção \"日本\"><\$HOME;x>{/mnt/s/a b}{/r ção}{/w}"
        check "$script ends with the exit code of ub-run" test "$code" = 7
        FAKE_UB_EXIT=0 bash "$tree/$script" >/dev/null 2>&1
        check "$script ends with 0 when ub-run does" test $? = 0
        : >"$FAKE_LOG"
        UB_RUN_ID=1 WSL_DISTRO_NAME=UbuntuBuild bash "$tree/$script" --no-such-option >/dev/null 2>&1
        check "$script does not enter again inside ub-run" test "$(logged entered)" = 0
    done

    # A stand-in that runs the command as ub-run does.
    printf '#!/usr/bin/env bash\necho entered >>"$FAKE_LOG"\nwhile [[ $1 != -- ]]; do shift; done\nshift\nexec env UB_RUN_ID=1 "$@"\n' >"$FAKE_UB_RUN"
    for script in tools/build.sh tools/package-linux.sh tools/package-release-linux.sh tools/test-linux.sh; do
        : >"$FAKE_LOG"
        check "$script --help runs through ub-run" bash "$tree/$script" --help
        check "$script enters exactly once" test "$(logged entered)" = 1
        bash "$tree/$script" --no-such-option >/dev/null 2>&1
        check "$script keeps its own exit code through ub-run" test $? = 2
    done

    rm "$FAKE_UB_RUN"
    for script in "${!configs[@]}"; do
        said=$(WSL_DISTRO_NAME=UbuntuBuild bash "$tree/$script" --help 2>&1)
        check "$script stops in UbuntuBuild without ub-run" test $? = 1
        check "$script says what is missing there" grep -q 'has no .*ub-run.*ub-doctor' <<<"$said"
    done
    for script in tools/build.sh tools/package-linux.sh tools/package-release-linux.sh tools/test-linux.sh; do
        said=$(WSL_DISTRO_NAME=Focal bash "$tree/$script" --help 2>&1)
        check "$script works on a Linux without UbuntuBuild" test $? = 0
        check "$script --help shows its options and no code" eval '[[ $said == *"$script"* && $said != *"set -euo"* ]]'
    done
    : >"$FAKE_LOG"
    said=$(UB_RUN_ID=1 bash "$tree/tools/build.sh" 2>&1)
    check 'missing tools end the build with an error' test $? = 1
    check 'that names them and both environments' grep -qz 'Missing: .*pkg-config:sdl3.*UbuntuBuild.*ub-doctor.*ci-deps\.sh' <<<"$said"
    check_not 'and starts no build tool' grep -qE '^(cmake|ninja|make|git|curl|apt)' "$FAKE_LOG"

    local bin="$tree/build/cmake/linux/bin" broken=tsr-save-image-tests good=tsr-save-thumbnail-tests
    mkdir -p "$tree/gpu" "$bin"
    : >"$tree/gpu/deps.txt"
    echo 'exit 0' >"$tree/tools/build-ffmpeg-linux.sh"
    for tool in clang clang++ cmake pkg-config git make curl xz glslang; do printf '#!/usr/bin/env bash\nexit 0\n' | stub "$tool"; done
    printf '#!/usr/bin/env bash\necho "ninja $*" >>"$FAKE_LOG"\n[[ " $* " != *" %s "* ]]\n' "$broken" | stub ninja
    # MSYS2 has none; tests/linux_lane_tests.sh checks the real one.
    printf '#!/usr/bin/env bash\nwhile [[ $1 == --* ]]; do echo "prlimit $1" >>"$FAKE_LOG"; shift; done\nexec "$@"\n' | stub prlimit
    printf '#!/usr/bin/env bash\necho "old program" >>"$FAKE_LOG"\n' >"$bin/$broken"
    printf '#!/usr/bin/env bash\necho "its output"\necho "its errors" >&2\nexit "${FAKE_TEST_EXIT:-0}"\n' >"$bin/$good"
    chmod +x "$bin/$broken" "$bin/$good"
    : >"$FAKE_LOG"
    said=$(UB_RUN_ID=1 bash "$tree/tools/build.sh" --test-timeout 20 --only-tests "$broken" "$good" 2>&1)
    check '--only-tests ends with an error when a test does not build' test $? = 1
    check 'which is said' grep -q "^TEST-RESULT $broken FAIL [0-9]* it did not build" <<<"$said"
    check_not 'and never runs an older program' grep -q 'old program' "$FAKE_LOG"
    check 'the other test still runs' grep -q "^TEST-RESULT $good PASS " <<<"$said"
    check 'without a core dump' grep -qx 'prlimit --core=1:1' "$FAKE_LOG"
    check_not 'the program itself is not built' grep -q tsr_game "$FAKE_LOG"
    said=$(UB_RUN_ID=1 bash "$tree/tools/build.sh" --only-tests "$good" 2>/dev/null)
    check '--only-tests ends with 0 when its tests pass' test $? = 0
    check 'and gives all they say in one stream' eval '[[ $said == *"its output"* && $said == *"its errors"* ]]'
    said=$(FAKE_TEST_EXIT=4 UB_RUN_ID=1 bash "$tree/tools/build.sh" --only-tests "$good" 2>&1)
    check 'and with 1 when one fails' test $? = 1
    check 'with its exit code' grep -q "^TEST-RESULT $good FAIL [0-9]* exit code 4" <<<"$said"
    said=$(UB_RUN_ID=1 bash "$tree/tools/build.sh" --only-tests tsr-other-tests 2>&1)
    check 'an unknown test is refused' test $? = 2
    for tool in '' '--test-timeout'; do
        UB_RUN_ID=1 bash "$tree/tools/test-linux.sh" $tool >/dev/null 2>&1
        check "test-linux.sh '$tool' without a test is refused" test $? = 2
    done
}

part_cache() {
    local dl="$work/shared cache" files="$work/local ção" pin wrong before i pid pids=() together=0 damage said
    fetch() { bash -euo pipefail -c '. "$1/tools/_linux_env.sh"; fetch_pinned https://example.invalid/file "$2" "$3"' _ "$tree" "$@" 2>&1; }
    same() { cmp -s "$1" "$FAKE_REMOTE"; }
    printf 'pinned bytes' >"$FAKE_REMOTE"
    pin=$(sha_of "$FAKE_REMOTE")
    wrong=$(printf '0%.0s' {1..64})
    mkdir -p "$files"

    check 'without a shared cache the file is downloaded' fetch "$files/plain" "$pin"
    check 'and verified' same "$files/plain"
    check_not 'and no shared folder appears' test -e "$dl"
    export UB_DL_CACHE=$dl
    check 'a missing cache folder is created by the first download' fetch "$files/first" "$pin"
    check 'which is stored by its SHA-256' same "$dl/$pin"
    before=$(logged curl)
    touch -d '2020-01-02 03:04:05' "$dl/$pin"
    check 'a valid shared file is used' fetch "$files/second" "$pin"
    check 'and copied whole' same "$files/second"
    check 'and marked as used for ub-gc' test "$(stat -c %Y "$dl/$pin")" -gt 1600000000
    check 'a valid local file is used' fetch "$files/first" "$pin"
    check 'neither downloads again' test "$(logged curl)" = "$before"

    for damage in 'pinned byt' '' 'other bytes!'; do
        printf '%s' "$damage" >"$dl/$pin"
        rm -f "$files/third"
        before=$(logged curl)
        check "a shared file holding '$damage' is replaced by a download" eval 'fetch "$files/third" "$pin" && same "$files/third"'
        check "downloaded once ('$damage')" test "$(logged curl)" = $((before + 1))
        check "which repairs the shared cache ('$damage')" same "$dl/$pin"
        printf '%s' "$damage" >"$files/third"
        check "a local file holding '$damage' is replaced" eval 'fetch "$files/third" "$pin" && same "$files/third"'
        check "from the shared cache ('$damage')" test "$(logged curl)" = $((before + 1))
    done

    echo other >"$dl/other project"
    said=$(FAKE_READONLY=$dl fetch "$files/readonly" "$pin")
    check 'a valid entry of a read-only cache is used' eval '[[ -z $said ]] && same "$files/readonly"'
    rm "$dl/$pin"
    said=$(FAKE_READONLY=$dl fetch "$files/readonly2" "$pin")
    check 'a read-only cache without the file does not stop the build' same "$files/readonly2"
    check 'and is reported' grep -q 'NOTE: readonly2 was not stored' <<<"$said"
    printf 'damaged' >"$dl/$pin"
    check 'a damaged file in a read-only cache does not either' eval 'FAKE_READONLY=$dl fetch "$files/readonly3" "$pin" && same "$files/readonly3"'
    rm "$dl/$pin"
    echo file >"$work/not a folder"
    check 'nor does a cache that cannot be created' env UB_DL_CACHE="$work/not a folder/dl" bash -euo pipefail -c \
        '. "$1/tools/_linux_env.sh"; fetch_pinned u "$2" "$3"' _ "$tree" "$files/nocache" "$pin"

    check_not 'a download with another SHA-256 is refused' fetch "$files/wrong" "$wrong"
    check_not 'and kept nowhere' test -e "$files/wrong" -o -e "$dl/$wrong"
    check_not 'an interrupted download fails' eval 'FAKE_CURL_CUT=18 fetch "$files/cut" "$pin"'
    check_not 'a truncated download that reports success fails too' eval 'FAKE_CURL_CUT=0 fetch "$files/cut" "$pin"'
    check_not 'and neither leaves a file' test -e "$files/cut" -o -e "$dl/$pin"
    printf 'pinn' >"$dl/$pin.part.abc123"
    before=$(logged curl)
    check 'the partial copy of another run is not used' eval 'fetch "$files/partial" "$pin" && same "$files/partial"'
    check 'but downloaded' test "$(logged curl)" = $((before + 1))
    check 'and left to its owner' test -e "$dl/$pin.part.abc123"
    rm "$dl/$pin.part.abc123"
    check_not 'a copy cut short is refused' bash -c '. "$1/tools/_linux_env.sh"; cp() { head -c 4 "$2" >"$3"; }; copy_pinned "$2" "$3" "$4"' \
        _ "$tree" "$files/first" "$files/second" "$pin"
    check 'and the previous file stays' same "$files/second"

    rm "$dl/$pin"
    for i in 1 2 3 4; do FAKE_CURL_DELAY=0.3 fetch "$files/parallel$i" "$pin" >/dev/null & pids+=($!); done
    for pid in "${pids[@]}"; do wait "$pid" || together=1; done
    check 'simultaneous downloads all succeed' test "$together" = 0
    check 'with one valid shared file' same "$dl/$pin"
    check 'and a valid copy each' eval 'same "$files/parallel1" && same "$files/parallel2" && same "$files/parallel3" && same "$files/parallel4"'
    check 'no partial file is left' eval 'no_parts "$dl" && no_parts "$files"'
    check 'the rest of the shared cache is not touched' grep -qx other "$dl/other project"
}

part_ffmpeg() {
    command -v xz >/dev/null || { skipped='xz is not installed for this bash'; return; }
    local dir="$work/sources" deps="$work/deps ção" said
    export FAKE_REMOTE="$work/remote files" UB_DL_CACHE="$work/dl"
    . "$root/packaging/linux/ffmpeg.env"
    mkdir -p "$dir/nasm-$NASM_VERSION" "$dir/ffmpeg-$FFMPEG_VERSION" "$FAKE_REMOTE"
    printf '#!/usr/bin/env bash\nprintf "#!/usr/bin/env bash\\necho NASM version %s\\n" >nasm\nchmod +x nasm\n' "$NASM_VERSION" >"$dir/nasm-$NASM_VERSION/configure"
    printf '#!/usr/bin/env bash\nprintf "#define CONFIG_GPL 0\\n#define HAVE_X86ASM 1\\n" >config.h\n' >"$dir/ffmpeg-$FFMPEG_VERSION/configure"
    chmod +x "$dir"/*/configure
    touch "$dir/ffmpeg-$FFMPEG_VERSION/COPYING.LGPLv2.1" "$dir/ffmpeg-$FFMPEG_VERSION/LICENSE.md"
    tar -cJf "$FAKE_REMOTE/nasm-$NASM_VERSION.tar.xz" -C "$dir" "nasm-$NASM_VERSION"
    tar -cJf "$FAKE_REMOTE/ffmpeg-$FFMPEG_VERSION.tar.xz" -C "$dir" "ffmpeg-$FFMPEG_VERSION"
    sed -i "s/^NASM_SHA256=.*/NASM_SHA256=$(sha_of "$FAKE_REMOTE/nasm-$NASM_VERSION.tar.xz")/
            s/^FFMPEG_SHA256=.*/FFMPEG_SHA256=$(sha_of "$FAKE_REMOTE/ffmpeg-$FFMPEG_VERSION.tar.xz")/" "$tree/packaging/linux/ffmpeg.env"
    printf '#!/usr/bin/env bash\necho clang version 20\n' | stub clang
    printf '#!/usr/bin/env bash\nexit 0\n' | stub pkg-config
    stub make <<'EOF'
#!/usr/bin/env bash
for word in "$@"; do
    [[ $word != DESTDIR=* ]] || { d=${word#DESTDIR=}/opt/13-sentinels-ffmpeg/lib/pkgconfig; mkdir -p "$d"; echo prefix=/opt/13-sentinels-ffmpeg >"$d/libavcodec.pc"; }
done
EOF
    ffmpeg() { UB_RUN_ID=1 bash "$tree/tools/build-ffmpeg-linux.sh" "$1" 2>&1; }
    said=$(ffmpeg "$deps/one")
    check "the FFmpeg script finishes with stand-in tools" grep -q "FFmpeg $FFMPEG_VERSION: built into" <<<"$said"
    check 'after two downloads' test "$(logged curl)" = 2
    check 'both kept in the shared cache' test "$(find "$UB_DL_CACHE" -type f | wc -l)" = 2
    check 'a second project folder is built' ffmpeg "$deps/two"
    check 'without another download' test "$(logged curl)" = 2
    check 'an unchanged FFmpeg is not built again' eval 'ffmpeg "$deps/two" | grep -q ": current"'
    find "$UB_DL_CACHE" -type f -exec sh -c 'echo damaged >"$1"' _ {} \;
    check 'a damaged cache is not used' ffmpeg "$deps/three"
    check 'but downloaded again' test "$(logged curl)" = 4
    unset UB_DL_CACHE
    check 'and none is needed' ffmpeg "$deps/four"
    FAKE_CURL_CUT=0 ffmpeg "$deps/five" >/dev/null
    check 'a truncated source stops the build' test $? = 1
    check_not 'without a finished FFmpeg' test -e "$deps/five/ffmpeg/.tsr_ffmpeg"
}

part_runtime() {
    make_runtimes
    local given="$work/given runtime" said change number=0
    check_file() { UB_RUN_ID=1 bash "$tree/tools/build-appimage-runtime.sh" --check "$1" 2>&1; }
    check 'the patched runtime passes the checks' check_file "$work/reviewed"
    said=$(check_file "$work/stock"; echo "exit $?")
    check 'a stock runtime is refused' eval '[[ $said == *"not the runtime built from the pinned source"*"exit 1" ]]'
    check_not 'a 32-bit runtime is refused' eval 'FAKE_CLASS=ELF32 check_file "$work/reviewed"'
    check_not 'an ARM runtime is refused' eval 'FAKE_MACHINE=AArch64 check_file "$work/reviewed"'
    check_not 'a dynamically linked runtime is refused' eval 'FAKE_NEEDED=1 check_file "$work/reviewed"'
    sed 's/AI\x02/AI\x01/' "$work/reviewed" >"$work/type1"
    check_not 'a type 1 runtime is refused' check_file "$work/type1"

    given_script() { TSR_APPIMAGE_RUNTIME=$given runtime_script; }
    cp "$work/reviewed" "$given"
    fresh
    said=$(given_script)
    check 'a given runtime without a manifest is accepted by its SHA-256' reviewed "$out"
    check 'with a notice' grep -q 'has no manifest; accepted by its reviewed SHA-256' <<<"$said"
    check_not 'and no manifest is made up for it' test -e "$out.manifest"
    check 'the next run finds it current' eval 'runtime_script | grep -q ": current"'
    cp "$work/manifest" "$given.manifest"
    fresh
    check 'a given runtime with its manifest is accepted' given_script
    check 'and the manifest kept' cmp -s "$out.manifest" "$work/manifest"
    tr '\n' '\r' <"$work/manifest" | sed 's/\r/\r\n/g' >"$given.manifest"
    fresh
    check 'Windows line endings in a manifest are accepted' given_script

    for change in 's/^upstream: .*/upstream: other/' 's/ tag [0-9]*/ tag 20990101/' 's/ commit dd6/ commit aa6/' \
                  's/^patch: /patch: 0002-/' '/^patch: /d' 's/^alpine: .*/alpine: 3.22.0/' \
                  's/^runtime: .*/runtime: x sha256 0/' '1d' '$!d' 'd'; do
        number=$((number + 1))
        sed "$change" "$work/manifest" >"$given.manifest"
        fresh
        said=$(given_script)
        check "a manifest that conflicts is refused ($number: $change)" test $? = 1
        check "and named ($number)" grep -q 'given runtime.manifest is malformed or names other pins' <<<"$said"
        check_not "with nothing written ($number)" test -e "$out" -o -e "$out.stamp"
        check_not "or run ($number)" grep -q '^ran' "$FAKE_LOG"
    done

    rm "$given.manifest"
    cp "$work/rebuilt" "$given"
    fresh
    said=$(given_script)
    check 'a runtime with another SHA-256 is refused' eval '[[ $said == *"not the reviewed $RUNTIME_SHA256"* && ! -e $out ]]'
    check_not 'and never run' grep -q '^ran' "$FAKE_LOG"
    said=$(TSR_APPIMAGE_RUNTIME="$work/none" runtime_script)
    check 'a given file that does not exist is an error' grep -q 'names no file' <<<"$said"

    cp "$work/reviewed" "$given"
    given_script >/dev/null
    cp "$work/rebuilt" "$out"
    : >"$FAKE_LOG"
    check 'a tampered runtime with a valid stamp is replaced' eval 'given_script && reviewed "$out"'
    check_not 'and never run' grep -q '^ran rebuilt' "$FAKE_LOG"
    echo 000000000000 >"$out.stamp"
    cp "$work/other-manifest" "$out.manifest"
    said=$(given_script)
    check 'a stale stamp is not current' grep -q 'the reviewed runtime from' <<<"$said"
    check_not 'and no manifest of another runtime is left' test -e "$out.manifest"
    cp "$work/other-manifest" "$out.manifest"
    check 'a valid stamp beside a conflicting manifest is not current' eval 'given_script | grep -q "the reviewed runtime from"'
    echo '# changed' >>"$PATCH_DIR/0001-extract-and-run-when-fuse-fails.patch"
    check 'a changed patch makes the stamp stale' eval 'given_script | grep -q "the reviewed runtime from"'

    pin_runtime "$work/stock"
    cp "$work/stock" "$given"
    fresh
    said=$(given_script)
    check 'a stock runtime is refused even with the pinned SHA-256' eval '[[ $said == *"not the runtime built from the pinned source"* && ! -e $out ]]'
    check 'no partial runtime is left' no_parts "$work"
}

part_store() {
    make_runtimes
    export UB_RUNTIME_STORE=$store
    local alpine="$work/alpine" said
    fill_store "$work/reviewed" "$work/manifest"
    fresh
    check 'the stored runtime is used' eval 'runtime_script | grep -q "from the runtime store"'
    check 'with its manifest, although another project built it' eval 'reviewed "$out" && cmp -s "$out.manifest" "$work/manifest"'
    fill_store "$work/reviewed"
    fresh
    said=$(runtime_script)
    check 'a stored runtime without a manifest is accepted by its SHA-256' eval 'reviewed "$out" && [[ $said == *"has no manifest"* ]]'
    check_not 'and the store gets no manifest' test -e "$entry/runtime.manifest"

    # From here on the store has nothing to use, and the chroot build fails in its first command unless FAKE_BUILT is set.
    fill_store "$work/reviewed" "$work/other-manifest"
    fresh
    said=$(runtime_script)
    check 'a stored runtime with a conflicting manifest is not used' eval '[[ $said == *"runtime.manifest is malformed or names other pins"* && ! -e $out ]]'
    check 'and the entry stays as it was' eval 'reviewed "$entry/runtime-x86_64" && cmp -s "$entry/runtime.manifest" "$work/other-manifest"'
    fill_store "$work/rebuilt" "$work/manifest"
    fresh
    said=$(runtime_script)
    check 'a damaged stored runtime is not used' eval '[[ $said == *"does not have the reviewed SHA-256"* && ! -e $out ]]'
    check_not 'and never run' grep -q '^ran' "$FAKE_LOG"
    rm "$entry/runtime-x86_64"
    head -c 9 "$work/reviewed" >"$entry/runtime-x86_64.part.abc123"
    check_not 'the interrupted copy of another run is not used' runtime_script
    rm -rf "$store"

    # The real build steps with stand-in tools: git gives the pinned commit, unshare "builds" $FAKE_BUILT.
    printf '#!/usr/bin/env bash\necho 0\n' | stub id
    printf '#!/usr/bin/env bash\nexit 0\n' | stub objcopy
    export FAKE_COMMIT=$RUNTIME_COMMIT
    stub git <<'EOF'
#!/usr/bin/env bash
[[ $1 == -C ]] && { dir=$2; shift 2; }
case $1 in
    rev-parse) echo "$FAKE_COMMIT" ;;
    reset) mkdir -p "$dir/src/runtime" "$dir/patches" "$dir/scripts" ;;
esac
EOF
    stub unshare <<'EOF'
#!/usr/bin/env bash
echo "build" >>"$FAKE_LOG"
[[ -n ${FAKE_BUILT:-} ]] || exit 1
mkdir -p "${*: -1}/out"
cp "$FAKE_BUILT" "${*: -1}/out/runtime-x86_64"
echo musl-1.2.5-r12 >"${*: -1}/out/toolchain.txt"
EOF
    echo nameserver >"$work/resolv.conf"
    sed -i "s|/etc/resolv.conf \"|'$work/resolv.conf' \"|" "$tree/tools/build-appimage-runtime.sh"
    mkdir -p "$alpine/etc"
    tar -czf "$FAKE_REMOTE" -C "$alpine" .
    sed -i "s/^ALPINE_SHA256=.*/ALPINE_SHA256=$(sha_of "$FAKE_REMOTE")/" "$PATCH_DIR/baseline.env"
    pin_runtime "$work/reviewed"
    export UB_DL_CACHE="$work/dl"
    fresh
    said=$(FAKE_BUILT="$work/rebuilt" runtime_script)
    check 'a build that is not the reviewed runtime is refused' eval '[[ $said == *"the runtime built here has SHA-256"* && ! -e $out ]]'
    check_not 'and never stored' test -e "$entry/runtime-x86_64"
    check 'Alpine was downloaded once into the shared cache' eval '[[ $(logged curl) == 1 && -s $UB_DL_CACHE/$ALPINE_SHA256 ]]'
    rm -rf "$work/runtime work"
    fresh
    said=$(FAKE_BUILT="$work/reviewed" runtime_script)
    check 'a build that is the reviewed runtime is used' eval '[[ $said == *": built ("* ]] && reviewed "$out"'
    check 'with Alpine from the shared cache' test "$(logged curl)" = 0
    check 'its manifest names the pins' eval 'runtime_manifest_ok "$out.manifest" && grep -q "^  musl-1.2.5-r12$" "$out.manifest"'
    check 'and both are stored' eval 'reviewed "$entry/runtime-x86_64" && cmp -s "$entry/runtime.manifest" "$out.manifest"'
    fresh
    check 'so the next project does not build it' eval 'runtime_script && reviewed "$out" && [[ $(logged build) == 0 ]]'

    cp "$work/rebuilt" "$entry/runtime-x86_64"
    check 'a current runtime repairs a damaged entry' eval 'runtime_script && reviewed "$entry/runtime-x86_64"'
    cp "$work/rebuilt" "$entry/runtime-x86_64"
    cp "$work/other-manifest" "$entry/runtime.manifest"
    said=$(runtime_script)
    check 'but not one with a conflicting manifest' eval '[[ $said == *"was not stored"* ]] && cmp -s "$entry/runtime-x86_64" "$work/rebuilt"'
    rm -rf "$store"
    check 'a store that cannot be written does not stop the build' eval 'FAKE_READONLY=$store runtime_script'
    check_not 'and gets no partial entry' test -e "$entry/runtime-x86_64"
    unset UB_RUNTIME_STORE
    fresh
    check 'and none is needed' eval 'FAKE_BUILT="$work/reviewed" runtime_script && reviewed "$out"'
    check 'no partial runtime is left' no_parts "$work"
}

part_import() {
    make_runtimes
    local target="$work/import ção/cache/runtime-x86_64" wrong said cached mirror="$work/mirror/build/appimage"
    wrong=$(printf '0%.0s' {1..64})
    import() { UB_RUNTIME_STORE=$store bash "$tree/tools/import-appimage-runtime.sh" "$@" 2>&1; }
    fill_store "$work/reviewed" "$work/manifest"
    check 'the stored runtime is copied into a new folder' import "$RUNTIME_SHA256" "$target"
    check 'with its manifest' eval 'reviewed "$target" && cmp -s "$target.manifest" "$work/manifest"'
    check_not 'the runtime is not run' grep -q '^ran' "$FAKE_LOG"
    fill_store "$work/reviewed"
    said=$(import "$RUNTIME_SHA256" "$target")
    check 'one without a manifest is copied with a notice' grep -q 'has no manifest; accepted by its reviewed SHA-256' <<<"$said"
    check_not 'and the manifest of the previous copy goes' test -e "$target.manifest"
    check_not 'a store without a manifest completes nothing' import "$RUNTIME_SHA256" "$target" --manifest
    fill_store "$work/rebuilt" "$work/manifest"
    check_not 'nor does one with another runtime' import "$RUNTIME_SHA256" "$target" --manifest
    fill_store "$work/reviewed" "$work/other-manifest"
    check_not 'nor a manifest with other pins' import "$RUNTIME_SHA256" "$target" --manifest
    check_not 'none of them leaves one' test -e "$target.manifest"
    fill_store "$work/reviewed" "$work/manifest"
    check '--manifest completes a runtime that has none' import "$RUNTIME_SHA256" "$target" --manifest
    check 'with that of the store, and leaves the runtime' eval 'reviewed "$target" && cmp -s "$target.manifest" "$work/manifest"'
    check_not 'and never replaces one' import "$RUNTIME_SHA256" "$target" --manifest
    rm "$target.manifest"
    cp "$work/rebuilt" "$target"
    check_not 'nor vouches for another file' import "$RUNTIME_SHA256" "$target" --manifest
    check_not 'which gets none' test -e "$target.manifest"
    cp "$work/reviewed" "$target"
    import "$wrong" "$target" >/dev/null
    check 'a SHA-256 other than the pin of this project is refused' test $? = 2
    import nonsense "$target" >/dev/null
    check 'and so is anything that is no SHA-256' test $? = 2

    fill_store "$work/rebuilt" "$work/manifest"
    check_not 'a damaged store gives nothing' import "$RUNTIME_SHA256" "$target"
    check 'and the earlier copy stays' reviewed "$target"
    fill_store "$work/reviewed" "$work/other-manifest"
    rm "$target"
    said=$(import "$RUNTIME_SHA256" "$target")
    check 'a conflicting manifest gives nothing' test $? = 1
    check 'and is named' eval '[[ $said == *"runtime.manifest is malformed or names other pins"* && ! -e $target ]]'
    mkdir -p "$mirror"
    cp "$work/reviewed" "$mirror/runtime-x86_64"
    check 'the runtime in the mirror of this project is the next source' eval 'TSR_WSL_BUILD_DIR="$work/mirror" import "$RUNTIME_SHA256" "$target" && reviewed "$target"'
    rm -rf "$store" "$target"
    for cached in 13-sentinels-aegis-rim-pc-build/build/appimage/runtime-x86_64 dragons-crown-pro-pc-build/build/appimage/runtime-dcp-x86_64 \
                  odin-sphere-leifthrasir-pc-build/build/appimage/runtime-osl-x86_64; do
        mkdir -p "$(dirname "$HOME/.cache/$cached")"
        cp "$work/reviewed" "$HOME/.cache/$cached"
        check "the earlier cache ${cached%%/*} still works" eval 'import "$RUNTIME_SHA256" "$target" && reviewed "$target"'
        rm "$HOME/.cache/$cached" "$target"
    done
    check_not 'no source at all is an error' import "$RUNTIME_SHA256" "$target"
    check 'no partial import is left' no_parts "$work"
}

# What tools/package-release-linux.sh starts in the mirror, each leaving a trace.
mirror_stubs() {
    export FAKE_STUBS=$work/stubs
    mkdir -p "$FAKE_STUBS"
    cat >"$FAKE_STUBS/build.sh" <<'EOF'
echo "build $PWD <$*> <${TSR_TEST_IMAGES:-}>" >>"$FAKE_LOG"
[[ -z ${FAKE_BUILD_EXIT:-} ]] || exit "$FAKE_BUILD_EXIT"
mkdir -p build/cmake/linux/bin
printf '#!/usr/bin/env bash\necho contract >"$2"\n' >build/cmake/linux/bin/tsr-platform-parity-tests
chmod +x build/cmake/linux/bin/tsr-platform-parity-tests
EOF
    cat >"$FAKE_STUBS/package-linux.sh" <<'EOF'
echo "package <$*> <${TSR_APPIMAGE_RUNTIME:-}> <${TSR_SOURCE_CHECKOUT:-}>" >>"$FAKE_LOG"
[[ $1 != --self-test ]] || exit 0
[[ $1 != --verify-appimage && $1 != --compare ]] || exit "${FAKE_CHECK_EXIT:-0}"
[[ -z ${FAKE_PACKAGE_EXIT:-} ]] || exit "$FAKE_PACKAGE_EXIT"
name=13SentinelsAegisRimPC-v9.9.9-x86_64
mkdir -p "dist/$name-symbols" build/release
echo record >build/release/package-record-linux.txt
echo image >"dist/$name.AppImage"
(cd dist && sha256sum "$name.AppImage" >"$name.AppImage.sha256")
EOF
    stub rsync <<'EOF'
#!/usr/bin/env bash
mirror=${*: -1}
source=${*: -2:1}
echo "rsync $mirror" >>"$FAKE_LOG"
printf '%s\n' "$@" >"$FAKE_LOG.rsync"
if [[ -n ${REAL_RSYNC:-} ]]; then "$REAL_RSYNC" "$@" || exit; else mkdir -p "$mirror" && cp -r "$source"/{tools,packaging,patches,CMakeLists.txt} "$mirror"; fi
cp "$FAKE_STUBS"/*.sh "$mirror/tools/"
EOF
    release() { bash "$tree/tools/package-release-linux.sh" "$@" 2>&1; }
    last_mirror() { sed -n 's/^rsync //p' "$FAKE_LOG" | tail -1; }
    image="$tree/dist/13SentinelsAegisRimPC-v9.9.9-x86_64.AppImage"
}

part_mirror() {
    mirror_stubs
    local ub="$work/ub/13s/release" hand="$work/hand made" folder said before
    check 'a Linux without ub-run builds in the earlier cache folder' release
    check 'which is unchanged' test "$(last_mirror)" = "$HOME/.cache/13-sentinels-aegis-rim-pc-build/"
    check 'the AppImage and its .sha256 reach dist' eval '(cd "$tree/dist" && sha256sum -c "$(basename "$image").sha256")'
    check 'and the contract build/release' grep -qx contract "$tree/build/release/feature-contract-linux.txt"
    check 'with the record of its files' grep -qx record "$tree/build/release/package-record-linux.txt"
    check 'the symbols are copied' test -d "${image%.AppImage}-symbols"

    mkdir -p "$ub/build/cmake/linux" "$ub/build/deps/linux" "$work/boot images"
    touch "$ub/build/cmake/linux/object" "$ub/build/deps/linux/ffmpeg"
    check 'inside ub-run the mirror is UB_WORK' env UB_RUN_ID=1 UB_WORK="$ub" TSR_TEST_IMAGES="$work/boot images" TSR_APPIMAGE_RUNTIME=/r \
        bash "$tree/tools/package-release-linux.sh"
    check 'that folder' test "$(last_mirror)" = "$ub/"
    check 'the build and its tests run there with the boot images' grep -qxF "build $ub <--test> <$work/boot images>" "$FAKE_LOG"
    check 'the packager gets the runtime and the checkout' grep -qxF "package <--skip-build> </r> <$tree>" "$FAKE_LOG"
    check 'after its self-test' grep -q '^package <--self-test>' "$FAKE_LOG"
    check 'an earlier build tree is kept' test -e "$ub/build/cmake/linux/object"
    check '--clean builds again' env UB_RUN_ID=1 UB_WORK="$ub" bash "$tree/tools/package-release-linux.sh" --clean
    check_not 'without the earlier tree' test -e "$ub/build/cmake/linux/object"
    check 'and keeps the finished dependencies' test -e "$ub/build/deps/linux/ffmpeg"
    before=$(logged build)
    check '--skip-build packages the existing build' env UB_RUN_ID=1 UB_WORK="$ub" bash "$tree/tools/package-release-linux.sh" --skip-build
    check 'without building' test "$(logged build)" = "$before"
    for folder in .git game user cache logs build dist out .venv .ub-lastuse .tsr-mirrored; do
        check "/$folder is neither copied nor deleted" eval 'grep -A1 -xF -e --exclude "$FAKE_LOG.rsync" | grep -xF "/$folder"'
    done

    local dev="$work/ub/13s/dev"
    mkdir -p "$dev/build/cmake/linux"
    touch "$dev/build/cmake/linux/object"
    before=$(logged package)
    check 'the tests of an issue run in the dev mirror' env UB_RUN_ID=1 UB_WORK="$dev" TSR_TEST_IMAGES="$work/boot images" \
        bash "$tree/tools/test-linux.sh" --test-timeout 9 tsr-a-tests tsr-b-tests
    check 'brought up to date first' test "$(last_mirror)" = "$dev/"
    check 'and only they' grep -qxF "build $dev <--test-timeout 9 --only-tests tsr-a-tests tsr-b-tests> <$work/boot images>" "$FAKE_LOG"
    check 'its build tree is kept' test -e "$dev/build/cmake/linux/object"
    check 'and nothing is packaged' test "$(logged package)" = "$before"
    FAKE_BUILD_EXIT=5 UB_RUN_ID=1 UB_WORK="$dev" bash "$tree/tools/test-linux.sh" tsr-a-tests >/dev/null 2>&1
    check 'their exit code comes back' test $? = 5

    check 'TSR_WSL_BUILD_DIR comes first' env TSR_WSL_BUILD_DIR="$hand" UB_RUN_ID=1 UB_WORK="$ub" bash "$tree/tools/package-release-linux.sh"
    check 'and names the mirror' test "$(last_mirror)" = "$hand/"
    check 'which can be used again' env TSR_WSL_BUILD_DIR="$hand" bash "$tree/tools/package-release-linux.sh"
    mkdir "$work/one dirname"
    printf '#!/usr/bin/env bash\n[[ ! -e "%s/used" ]] || exit 1\n: >"%s/used"\nexec "%s" "$@"\n' "$work" "$work" "$(command -v dirname)" >"$work/one dirname/dirname"
    chmod +x "$work/one dirname/dirname"
    check 'the folder checks end when a program they could start fails' env PATH="$work/one dirname:$PATH" TSR_WSL_BUILD_DIR="$hand" \
        timeout 30 bash "$tree/tools/package-release-linux.sh"
    rm -f "$image"
    FAKE_BUILD_EXIT=5 release >/dev/null
    check 'a failed build keeps its exit code' test $? = 5
    FAKE_PACKAGE_EXIT=6 release >/dev/null
    check 'and so does a failed package' test $? = 6
    check_not 'neither leaves an AppImage' test -e "$image"
    rm -rf "$ub"
    check_not '--skip-build without a build is an error' env UB_RUN_ID=1 UB_WORK="$ub" bash "$tree/tools/package-release-linux.sh" --skip-build

    before=$(logged rsync)
    mkdir -p "$work/other files" "$work/clone" "$work/bare.git/.git"
    echo keep >"$work/other files/keep.txt"
    cp "$tree/CMakeLists.txt" "$work/clone/"
    echo 'gitdir: elsewhere' >"$work/clone/.git"
    for folder in / "$HOME" "$work" "$tree" "$tree/build" "$work/other files" "$work/clone" "$work/bare.git/.git/mirror"; do
        said=$(TSR_WSL_BUILD_DIR=$folder release)
        check "'${folder#"$work"}' is refused as the mirror" grep -qE '^ERROR: .* (cannot be the build folder|holds other files)' <<<"$said"
    done
    mkdir "$work/no realpath"
    printf '#!/usr/bin/env bash\n[[ ${*: -1} != "$HOME" ]] || exit 1\nexec "%s" "$@"\n' "$(command -v realpath)" >"$work/no realpath/realpath"
    chmod +x "$work/no realpath/realpath"
    PATH="$work/no realpath:$PATH" TSR_WSL_BUILD_DIR="$work/never" release >/dev/null
    check 'a home folder that cannot be resolved stops the run' test $? = 1
    said=$(FAKE_GLIBC=2.39 TSR_WSL_BUILD_DIR="$work/never" release)
    check 'a glibc newer than 2.31 is refused' grep -q 'has glibc 2.39; the AppImage is built on Ubuntu 20.04 (glibc 2.31)' <<<"$said"
    said=$(TSR_TEST_IMAGES="$work/none" TSR_WSL_BUILD_DIR="$work/never" release)
    check 'boot images that do not exist are refused' grep -q 'which is not a folder' <<<"$said"
    check_not 'nothing is created then' test -e "$work/never"
    check 'and nothing mirrored' test "$(logged rsync)" = "$before"
    check 'or deleted' grep -qx keep "$work/other files/keep.txt"
}

# tools/package-release-linux.sh --skip-tests: it compiles, and no suite, fixture or older program takes part.
part_skiptests() {
    mirror_stubs
    local ub="$work/ub/13s/release" out="$work/finished ção" script="$tree/tools/package-release-linux.sh" tool
    cat >"$work/parity" <<'EOF'
#!/usr/bin/env bash
echo "parity $1" >>"$FAKE_LOG"
echo contract >"$2"
EOF
    cat >"$FAKE_STUBS/build.sh" <<'EOF'
echo "build <$*> <${TSR_COMPILE_JOBS:-}>" >>"$FAKE_LOG"
[[ -z ${FAKE_BUILD_EXIT:-} ]] || exit "$FAKE_BUILD_EXIT"
mkdir -p build/cmake/linux/bin
[[ $* != --test ]] || install -m755 "$FAKE_PARITY" build/cmake/linux/bin/tsr-platform-parity-tests
EOF
    stub ninja <<'EOF'
#!/usr/bin/env bash
echo "ninja $*" >>"$FAKE_LOG"
if [[ " $* " == *' tsr_game '* ]]; then echo "${FAKE_LEFT:-ninja: no work to do.}"; exit 0; fi
[[ -z ${FAKE_PARITY_EXIT:-} ]] || exit "$FAKE_PARITY_EXIT"
install -m755 "$FAKE_PARITY" build/cmake/linux/bin/tsr-platform-parity-tests
EOF
    export FAKE_PARITY=$work/parity
    skip() { rm -rf "$out" "$ub"; : >"$FAKE_LOG"; env UB_RUN_ID=1 UB_WORK="$ub" TSR_COMPILE_JOBS=3 bash "$script" --skip-tests --out-dir "$out" "$@"; }
    suite_ran() { grep -qE '^build <--test>|^package <--self-test>|^parity --contract$' "$FAKE_LOG"; }
    finished() { (cd "$out" && sha256sum -c "$(basename "$image").sha256") && [[ -d $out/$(basename "$image" .AppImage)-symbols ]]; }

    check '--skip-tests packages' skip
    check 'after compiling the port, with the compilers it was given' grep -qxF 'build <> <3>' "$FAKE_LOG"
    check 'and the program that writes the contract' grep -qx 'ninja -C build/cmake/linux -j 3 tsr-platform-parity-tests' "$FAKE_LOG"
    check 'which writes nothing but the contract' grep -qx 'parity --contract-only' "$FAKE_LOG"
    check_not 'no suite or fixture runs' suite_ran
    check 'the real packager does, with its checks' grep -q '^package <--skip-build>' "$FAKE_LOG"
    check 'the AppImage, its .sha256 and symbols are where --out-dir says' finished
    check_not 'and not in dist' test -e "$image"
    check 'the contract reaches the checkout' grep -qx contract "$tree/build/release/feature-contract-linux.txt"

    check_not 'a build with something left to do is refused' env FAKE_LEFT='[1/2] Linking CXX executable' bash -c "$(declare -f skip); out='$out' ub='$ub' script='$script'; skip"
    check_not 'and leaves no AppImage' finished
    FAKE_BUILD_EXIT=5 skip >/dev/null 2>&1
    check 'a failed build keeps its exit code' test $? = 5
    check_not 'and packages nothing' grep -q '^package' "$FAKE_LOG"
    check_not 'without the program of the contract there is no package' env FAKE_PARITY_EXIT=1 bash -c "$(declare -f skip); out='$out' ub='$ub' script='$script'; skip"
    check_not 'not even one' grep -q '^package' "$FAKE_LOG"
    skip --skip-build >/dev/null 2>&1
    check '--skip-build beside it is refused' test $? = 2
    check 'before anything starts' test ! -s "$FAKE_LOG"

    sed 's/--skip-tests) skip_tests=1/--skip-tests) :/' "$script" >"$tree/tools/deaf.sh"
    script="$tree/tools/deaf.sh" skip >/dev/null 2>&1
    check 'counterproof: a script that ignores the option is noticed' suite_ran

    : >"$FAKE_LOG"
    check 'without the option nothing changed' env UB_RUN_ID=1 UB_WORK="$ub" bash "$script"
    check 'every test is asked for' grep -qxF 'build <--test> <>' "$FAKE_LOG"
    check 'the fixtures run' grep -q '^package <--self-test>' "$FAKE_LOG"
    check 'the contract comes with its checks' grep -qx 'parity --contract' "$FAKE_LOG"
    check 'and the AppImage is in dist' test -e "$image"

    local record="$tree/build/release/package-record-linux.txt"
    cp "$tree/tools/package-linux.sh" "$work/packager"
    { echo max_glibc=2.31; cat "$FAKE_STUBS/package-linux.sh"; } >"$tree/tools/package-linux.sh"
    cp "$image" "$work/finished"
    finished_check() { : >"$FAKE_LOG"; env UB_RUN_ID=1 UB_WORK="$ub" bash "$script" "$@"; }
    check '--verify checks a finished AppImage' finished_check --verify "$image"
    check 'with the packaging script of the checkout' grep -qxF "package <--verify-appimage $image --record $record> <> <$tree>" "$FAKE_LOG"
    check_not 'and neither mirrors nor builds' grep -qE '^(rsync|build|ninja|parity) ' "$FAKE_LOG"
    check '--compare compares it with the existing build' finished_check --compare "$image"
    check 'in the mirror' eval 'grep -q "^rsync " "$FAKE_LOG" && grep -qxF "package <--compare $image --record $record> <> <$tree>" "$FAKE_LOG"'
    check_not 'and builds nothing either' grep -qE '^(build|ninja|parity) ' "$FAKE_LOG"
    for tool in --verify --compare; do
        FAKE_CHECK_EXIT=4 finished_check "$tool" "$image" >/dev/null 2>&1
        check "$tool gives back a refusal" test $? = 4
        check_not "$tool needs a file that is there" finished_check "$tool" "$work/absent.AppImage"
    done
    check 'the AppImage stays as it was' cmp -s "$image" "$work/finished"
    cp "$work/packager" "$tree/tools/package-linux.sh"

    mkdir -p "$tree/gpu"
    : >"$tree/gpu/deps.txt"
    echo 'exit 0' >"$tree/tools/build-ffmpeg-linux.sh"
    for tool in clang clang++ cmake pkg-config git make curl xz glslang; do printf '#!/usr/bin/env bash\nexit 0\n' | stub "$tool"; done
    : >"$FAKE_LOG"
    UB_RUN_ID=1 TSR_COMPILE_JOBS=3 bash "$tree/tools/build.sh" >/dev/null 2>&1
    check 'build.sh keeps to the compilers it is given' grep -q '^ninja .* -j 3 tsr_game$' "$FAKE_LOG"
    : >"$FAKE_LOG"
    UB_RUN_ID=1 bash "$tree/tools/build.sh" >/dev/null 2>&1
    check 'and leaves the number to Ninja otherwise' grep -q '/linux tsr_game$' "$FAKE_LOG"
}

part_rsync() {
    [[ -n $real_rsync ]] || { skipped='rsync is not installed for this bash; run tests/ubuntubuild_tests.sh on Linux for it'; return; }
    mirror_stubs
    export REAL_RSYNC=$real_rsync
    local ub="$work/ub/13s/release" folder
    mkdir -p "$ub/tools" "$ub/build/cmake/linux"
    touch "$ub/.ub-lastuse" "$ub/tools/removed.sh" "$ub/removed.txt" "$ub/build/cmake/linux/object"
    for folder in game user cache logs out .venv .git; do mkdir -p "$tree/$folder"; echo private >"$tree/$folder/file"; done
    check 'the mirror is made' env UB_RUN_ID=1 UB_WORK="$ub" bash "$tree/tools/package-release-linux.sh"
    check 'with the sources' cmp -s "$tree/CMakeLists.txt" "$ub/CMakeLists.txt"
    check 'and runnable scripts' test -x "$ub/packaging/linux/AppRun"
    for folder in game user cache logs out .venv .git; do check_not "$folder/ is not copied" test -e "$ub/$folder"; done
    check_not 'files removed from the checkout go' test -e "$ub/removed.txt" -o -e "$ub/tools/removed.sh"
    check 'the build tree stays' test -e "$ub/build/cmake/linux/object"
    check 'and so does the mark ub-gc reads' test -e "$ub/.ub-lastuse"
    check 'the checkout keeps its files' eval 'for folder in game user cache logs out .venv .git; do grep -qx private "$tree/$folder/file" || exit 1; done'

    # The tests' mirror reads only what changed; everything a whole comparison would find has to reach it all the same.
    local dev="$work/ub/13s/dev" file='launcher/Seção 日本.cpp' before said
    mkdir -p "$tree/launcher"
    echo first >"$tree/$file"; echo same >"$tree/launcher/same.cpp"; echo gone >"$tree/launcher/gone.cpp"
    update() { : >"$FAKE_LOG"; said=$(UB_RUN_ID=1 UB_WORK="$dev" bash "$tree/tools/test-linux.sh" tsr-a-tests 2>&1); }
    whole() { grep -qx -e --delete "$FAKE_LOG.rsync"; }
    same() { diff -r -x build -x cache -x .tsr-mirrored -x tools -x game -x user -x logs -x out -x .venv -x .git -x dist "$tree" "$dev"; }
    update
    check 'the first time everything is compared' whole
    check 'and is there' same
    before=$(stat -c %Y.%i "$dev/launcher/same.cpp")
    update
    check 'nothing changed: nothing is copied' test "$(logged rsync)" = 0
    check 'and the tests run' test "$(logged build)" = 1
    check 'as the output says' grep -qx '0 changed files' <<<"$said"
    echo other >"$tree/$file"
    touch -d '2001-01-01' "$tree/$file"
    update
    check 'an older file of the same size is copied' grep -qx other "$dev/$file"
    check_not 'without reading the others' whole
    check 'its new time makes it build again' test "$(stat -c %Y "$dev/$file")" -gt 1000000000
    check 'and the others are as they were' test "$(stat -c %Y.%i "$dev/launcher/same.cpp")" = "$before"
    echo new >"$tree/launcher/new.cpp"
    echo touched in the mirror >"$dev/launcher/same.cpp"
    update
    check 'a new file and one that changed in the mirror' same
    rm "$dev/$file"
    update
    check 'a file that is gone from the mirror comes back' same
    mkdir -p "$dev/build"; echo object >"$dev/build/object"
    mv "$tree/launcher/new.cpp" "$tree/launcher/renamed 日本.cpp"
    update
    check 'a renamed file is there under its new name alone' same
    check 'the build tree stays through a whole comparison' grep -qx object "$dev/build/object"
    rm "$tree/launcher/gone.cpp"
    echo stale >"$dev/launcher/stale.cpp"
    update
    check 'a file that is gone from the checkout goes' same
    check 'after a whole comparison' whole
    echo listed >"$tree/$file"
    (cd "$tree" && find . \( -name build -o -name cache -o -path ./game -o -path ./user -o -path ./logs -o -path ./out -o -path ./.venv -o -path ./.git -o -path ./dist \) -prune -o -type f -printf '%s %Ts %P\n') >"$work/list"
    TSR_SOURCE_LIST="$work/list" update
    check 'the list that Windows made serves as well' same
    TSR_SOURCE_LIST="$work/list" update
    check 'and the next one like it' grep -qx '0 changed files' <<<"$said"
    echo third >"$tree/$file"
    printf '#!/usr/bin/env bash\nexit 23\n' | stub rsync
    update
    check_not 'a copy that failed is no update' test "$(logged build)" = 1
    check_not 'and leaves no list to trust' test -e "$dev/.tsr-mirrored"
}

if (($# != 1)); then
    (($#)) || set -- "${all_parts[@]}"
    status=0
    for part in "$@"; do bash "$0" "$part" || status=1; done
    exit "$status"
fi
part=$1
[[ " ${all_parts[*]} " == *" $part "* ]] || { echo "Unknown part: $part (${all_parts[*]})" >&2; exit 2; }
real_rsync=$(command -v rsync || true)
make_tree
"part_$part"
if ((failures)); then echo "FAIL $part: $failures of $checks checks failed"; exit 1; fi
if [[ -n $skipped ]]; then echo "SKIPPED $part: $skipped"; exit 0; fi
((checks)) || { echo "FAIL $part: no check ran"; exit 1; }
echo "PASS $part: $checks checks passed"
