#!/usr/bin/env bash
# Copies the reviewed AppImage runtime to TARGET, and its manifest to TARGET.manifest, from the runtime store of
# UbuntuBuild (files named by their SHA-256) or from a WSL packaging cache that holds it: this project's, or Dragon's
# Crown Pro PC's and Odin Sphere Leifthrasir PC's, which pin the same runtime. SHA256 must be the pin of
# patches/appimage-runtime/baseline.env. TARGET is replaced only by a verified copy (docs/LINUX.md).
# tools\package-release.ps1 runs this when cache\appimage-runtime\runtime-x86_64 is missing.
#
#   tools/import-appimage-runtime.sh SHA256 TARGET [--manifest]   --manifest: only the manifest, for a TARGET without one
set -euo pipefail
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
PATCH_DIR=$root/patches/appimage-runtime
# shellcheck source=_linux_env.sh
. "$root/tools/_linux_env.sh"
# shellcheck source=../patches/appimage-runtime/baseline.env
. "$PATCH_DIR/baseline.env"
sha256=${1:?usage: tools/import-appimage-runtime.sh SHA256 TARGET}
target=${2:?usage: tools/import-appimage-runtime.sh SHA256 TARGET}
only_manifest=0
[[ ${3:-} != --manifest ]] || only_manifest=1
[[ $sha256 =~ ^[0-9a-f]{64}$ ]] || { echo "ERROR: not a SHA-256: $sha256" >&2; exit 2; }
[[ $sha256 == "$RUNTIME_SHA256" ]] || { echo "ERROR: $sha256 is not the reviewed runtime ($RUNTIME_SHA256)" >&2; exit 2; }
mkdir -p -- "$(dirname -- "$target")"
if ((only_manifest)) && { ! has_sha256 "$target" "$sha256" || [[ -e $target.manifest ]]; }; then
    echo "ERROR: $target is not the reviewed runtime without a manifest" >&2
    exit 2
fi
cache=${XDG_CACHE_HOME:-$HOME/.cache}
store=${UB_RUNTIME_STORE:-/var/lib/ubuntu-build/cache/appimage-runtime}
for candidate in "$store/$sha256/runtime-x86_64" \
                 "${TSR_WSL_BUILD_DIR:-${UB_WORK:-$cache/13-sentinels-aegis-rim-pc-build}}/build/appimage/runtime-x86_64" \
                 "$cache/dragons-crown-pro-pc-build/build/appimage/runtime-dcp-x86_64" \
                 "$cache/odin-sphere-leifthrasir-pc-build/build/appimage/runtime-osl-x86_64"; do
    has_sha256 "$candidate" "$sha256" || continue
    manifest=$(runtime_manifest_of "$candidate")
    if ! runtime_manifest_ok "$manifest"; then
        echo "AppImage runtime: $manifest is malformed or names other pins; $candidate is not used" >&2
        continue
    fi
    if ((only_manifest)); then
        [[ -e $manifest ]] && copy_pinned "$manifest" "$target.manifest" "$(sha256sum <"$manifest" | cut -d' ' -f1)" || continue
        echo "AppImage runtime: its build manifest copied from $manifest"
        exit 0
    fi
    copy_pinned "$candidate" "$target" "$sha256" 755 || continue
    rm -f -- "$target.manifest"
    if [[ -e $manifest ]]; then
        copy_pinned "$manifest" "$target.manifest" "$(sha256sum <"$manifest" | cut -d' ' -f1)"
    else
        echo "AppImage runtime: $candidate has no manifest; accepted by its reviewed SHA-256" >&2
    fi
    echo "AppImage runtime: the reviewed runtime copied from $candidate"
    exit 0
done
echo 'AppImage runtime: neither the UbuntuBuild runtime store nor a WSL packaging cache holds the reviewed runtime' >&2
exit 1
