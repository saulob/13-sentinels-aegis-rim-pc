# shellcheck shell=bash
# Sourced by the Linux scripts: the UbuntuBuild check, the mirror of a Windows checkout, pinned downloads and the
# manifest of the AppImage runtime.

# Without ub-run the shared distribution has no lock, worker limit or private TMPDIR between projects.
require_ub_run() {
    [[ ${WSL_DISTRO_NAME:-} != UbuntuBuild || -n ${UB_RUN_ID:-} ]] && return 0
    echo 'ERROR: UbuntuBuild has no /opt/ubuntu-build/bin/ub-run, and nothing is built there without it. Check the distribution with ub-doctor (ubuntu-build/docs/MIGRATION.md).' >&2
    return 1
}

# Compares the folders themselves: one drive can be mounted under two names.
is_in() { # path folder
    local path=$1
    until [[ ${path:-/} -ef $2 ]]; do
        [[ $path == /* ]] || return 1
        path=${path%/*}
    done
}

# What stays out of a mirror, and in it when files are deleted there.
not_mirrored=(
    --exclude '/.git' --exclude '/game' --exclude '/user' --exclude '/cache' --exclude '/logs' --exclude '/build'
    --exclude '/dist' --exclude '/out' --exclude '/.venv' --exclude '__pycache__'
    --exclude '/.ub-lastuse' --exclude '/.tsr-mirrored'
)

# "SIZE TIME PATH" of each file that is mirrored.
list_mirrored() { # folder
    local name skip=()
    for name in "${not_mirrored[@]}"; do
        case $name in
            --exclude) ;;
            /*) skip+=(-path "$1$name" -o) ;;
            *) skip+=(-name "$name" -o) ;;
        esac
    done
    find "$1" \( "${skip[@]}" -false \) -prune -o ! -type d -printf '%s %T@ %P\n' | LC_ALL=C sort
}

# The files whose size or time changed in either folder since .tsr-mirrored was written. Fails when only the whole
# comparison can tell: no such list, another checkout, a file to delete.
changed_files() { # source source-list
    local state=$mirror/.tsr-mirrored paths='s/^[^ ]* [^ ]* //' now
    [[ -f $state && $(head -n 1 -- "$state") == "$1" ]] || return
    now=$(list_mirrored "$mirror") || return
    [[ -z $(LC_ALL=C comm -13 <(sed "$paths" <<<"$2" | LC_ALL=C sort) <(sed "$paths" <<<"$now" | LC_ALL=C sort)) ]] || return
    { LC_ALL=C comm -13 <(sed -n 's/^source //p' "$state") - <<<"$2"
      LC_ALL=C comm -3 <(sed -n 's/^mirror //p' "$state") - <<<"$now" | sed 's/^\t//'; } | sed "$paths" | LC_ALL=C sort -u
}

# Brings a Linux folder up to date with a checkout on a Windows drive, which is slow to build on and has no Unix file
# modes, and names it in $mirror: ${TSR_WSL_BUILD_DIR:-${UB_WORK:-~/.cache/13-sentinels-aegis-rim-pc-build}}. With
# "changes" only files whose size or time changed since the last time are read, which takes seconds; a release reads all.
mirror_checkout() { # source [changes]
    local home source=$1 list='' changed copy
    mirror=$(realpath -m -- "${TSR_WSL_BUILD_DIR:-${UB_WORK:-${XDG_CACHE_HOME:-$HOME/.cache}/13-sentinels-aegis-rim-pc-build}}") || return
    home=$(realpath -m -- "$HOME") || return
    if is_in "$mirror" "$source" || is_in "$source" "$mirror" || is_in "$home" "$mirror" ||
       [[ $mirror/ == */.git/* ]]; then
        echo "ERROR: $mirror cannot be the build folder: it is, holds or lies in the checkout, the home folder or a Git repository's data." >&2
        return 1
    fi
    # rsync --delete empties it of everything else, so a folder named by hand must be new, empty or an earlier mirror.
    if [[ -n ${TSR_WSL_BUILD_DIR:-} && -d $mirror && -n $(ls -A -- "$mirror") ]]; then
        [[ ! -e $mirror/.git ]] && grep -qs '^project(thirteen_sentinels_aegis_rim_pc ' "$mirror/CMakeLists.txt" || {
            echo "ERROR: $mirror holds other files; name an empty folder in TSR_WSL_BUILD_DIR." >&2
            return 1
        }
    fi
    mkdir -p -- "$mirror" || return
    echo "$mirror"
    # Content, not timestamps, decides what is copied: a restored older file must still rebuild.
    copy=(rsync -l --checksum --no-times --chmod=D755,F644)
    if [[ ${2:-} == changes ]]; then
        # tools/_issue_tests.ps1 has it from Windows, which is much faster.
        if [[ -s ${TSR_SOURCE_LIST:-} ]]; then list=$(LC_ALL=C sort -- "$TSR_SOURCE_LIST"); else list=$(list_mirrored "$source"); fi || return
    fi
    if [[ -n $list ]] && changed=$(changed_files "$source" "$list"); then
        if [[ -n $changed ]]; then
            rm -f -- "$mirror/.tsr-mirrored"
            "${copy[@]}" --files-from=- "$source/" "$mirror/" <<<"$changed" || return
        fi
        echo "$(grep -c . <<<"$changed") changed files"
    else
        rm -f -- "$mirror/.tsr-mirrored"
        "${copy[@]}" -r --delete "${not_mirrored[@]}" "$source/" "$mirror/" || return
    fi
    chmod +x -- "$mirror"/tools/*.sh "$mirror"/packaging/linux/*.sh "$mirror"/packaging/linux/AppRun || return
    [[ -z $list ]] || { echo "$source"; sed 's/^/source /' <<<"$list"; list_mirrored "$mirror" | sed 's/^/mirror /'; } >"$mirror/.tsr-mirrored"
}

has_sha256() { # file sha256
    [[ -f $1 && $(sha256sum 2>/dev/null <"$1" | cut -d' ' -f1) == "$2" ]]
}

# TARGET is only ever absent, its previous file or the complete verified copy.
copy_pinned() { # source target sha256 [mode]
    local part
    part=$(mktemp -- "$2.part.XXXXXX") || return 1
    if cp -- "$1" "$part" && has_sha256 "$part" "$3" && chmod -- "${4:-644}" "$part" && mv -fT -- "$part" "$2"; then return 0; fi
    rm -f -- "$part"
    return 1
}

# FILE comes from itself, the shared download cache (UB_DL_CACHE, files named by their SHA-256) or the network. The cache
# is optional and best effort: a valid entry is never rewritten, a damaged one is replaced by the verified file.
fetch_pinned() { # url file sha256
    local part shared=${UB_DL_CACHE:+$UB_DL_CACHE/$3}
    if ! has_sha256 "$2" "$3"; then
        if [[ -n $shared ]] && has_sha256 "$shared" "$3" && copy_pinned "$shared" "$2" "$3"; then
            touch -c -- "$shared" 2>/dev/null || true # ub-gc removes the least recently used files first
            return 0
        fi
        part=$(mktemp -- "$2.part.XXXXXX") || return 1
        if command -v curl >/dev/null; then
            curl -fsSL --retry 3 --connect-timeout 30 -o "$part" "$1"
        else
            wget -q -O "$part" "$1"
        fi || { rm -f -- "$part"; echo "ERROR: $1 could not be downloaded" >&2; return 1; }
        has_sha256 "$part" "$3" || { rm -f -- "$part"; echo "ERROR: $1 does not match its pinned SHA-256 $3" >&2; return 1; }
        { chmod 644 -- "$part" && mv -fT -- "$part" "$2"; } || { rm -f -- "$part"; return 1; }
    fi
    if [[ -n $shared ]] && ! has_sha256 "$shared" "$3"; then
        { mkdir -p -- "$UB_DL_CACHE" && copy_pinned "$2" "$shared" "$3"; } 2>/dev/null ||
            echo "NOTE: ${2##*/} was not stored in $UB_DL_CACHE" >&2
    fi
}

# What a manifest must say. The caller sets PATCH_DIR and sources its baseline.env.
runtime_manifest_pins() {
    local patch
    echo 'AppImage runtime build manifest'
    echo "upstream: $RUNTIME_REPO tag $RUNTIME_TAG commit $RUNTIME_COMMIT"
    for patch in "$PATCH_DIR"/*.patch; do echo "patch: ${patch##*/} sha256 $(sha256sum <"$patch" | cut -d' ' -f1)"; done
    echo "alpine: $ALPINE_VERSION minirootfs sha256 $ALPINE_SHA256"
    echo "runtime: sha256 $RUNTIME_SHA256"
}

# The runtime store names it runtime.manifest, every other place <runtime>.manifest.
runtime_manifest_of() { # runtime
    local stored
    stored=$(dirname -- "$1")/runtime.manifest
    if [[ ! -e $1.manifest && ${1##*/} == runtime-x86_64 && -e $stored ]]; then echo "$stored"; else echo "$1.manifest"; fi
}

# RUNTIME_SHA256 is what makes a runtime authentic; its manifest records the origin. It may be missing, but one that is
# malformed or names another source, patch, Alpine root or runtime makes the pair unusable (docs/LINUX.md).
runtime_manifest_ok() { # manifest
    [[ -e $1 || -L $1 ]] || return 0
    [[ $(tr -d '\r\0' 2>/dev/null <"$1" | sed -nE '1p; /^(upstream|patch|alpine): /p; s/^runtime: (.* )?sha256 /runtime: sha256 /p') == "$(runtime_manifest_pins)" ]]
}
