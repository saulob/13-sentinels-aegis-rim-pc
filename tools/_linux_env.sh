# shellcheck shell=bash
# Sourced by the Linux scripts: the UbuntuBuild check, pinned downloads and the manifest of the AppImage runtime.

# Without ub-run the shared distribution has no lock, worker limit or private TMPDIR between projects.
require_ub_run() {
    [[ ${WSL_DISTRO_NAME:-} != UbuntuBuild || -n ${UB_RUN_ID:-} ]] && return 0
    echo 'ERROR: UbuntuBuild has no /opt/ubuntu-build/bin/ub-run, and nothing is built there without it. Check the distribution with ub-doctor (ubuntu-build/docs/MIGRATION.md).' >&2
    return 1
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
