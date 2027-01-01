#!/usr/bin/env bash
# tools/package-linux.sh --verify-appimage on made-up AppImages: small system files behind a made-up runtime, on a Linux with
# mksquashfs and patchelf. Every file is in a temporary folder; no AppImage is started and nothing is packaged.
set -uo pipefail
root=$(cd -- "$(dirname -- "$0")/.." && pwd -P)
export LC_ALL=C.UTF-8 UB_RUN_ID=test
for tool in mksquashfs unsquashfs patchelf readelf objcopy; do
    command -v "$tool" >/dev/null || { echo "SKIPPED package-verify: $tool is missing"; exit 0; }
done
work=$(mktemp -d) || exit 1
trap 'rm -rf -- "$work"' EXIT
checks=0 failures=0
fail_check() { failures=$((failures + 1)); echo "  [package-verify] $1"; }

tree=$work/tree name=13SentinelsAegisRimPC-v9.9.9-x86_64.AppImage
mkdir -p "$tree/tools" "$tree/patches/appimage-runtime" "$work/out"
cp "$root/tools/package-linux.sh" "$root/tools/_linux_env.sh" "$tree/tools/"
image=$work/out/$name
app=$work/app texts=usr/share/licenses/13SentinelsAegisRimPC

# A program with the four sections appimagetool fills; its section header table is its end, as in the real runtime.
head -c 16 /dev/zero >"$work/zero16"
head -c 1024 /dev/zero >"$work/zero1024"
objcopy --add-section .digest_md5="$work/zero16" --add-section .upd_info="$work/zero1024" --add-section .sha256_sig="$work/zero1024" \
    --add-section .sig_key="$work/zero1024" /bin/true "$work/runtime" || exit 1
echo "RUNTIME_SHA256=$(sha256sum <"$work/runtime" | cut -d' ' -f1)" >"$tree/patches/appimage-runtime/baseline.env"
digest_at=$(readelf -S -W "$work/runtime" | awk '{for (i = 1; i < NF; i++) if ($i == ".digest_md5") print $(i + 3)}')

library=$(readlink -f /lib/x86_64-linux-gnu/libbz2.so.1.0)
make_app() {
    local file
    rm -rf "$app"
    mkdir -p "$app/usr/bin/assets/launcher" "$app/usr/lib" "$app/usr/share/doc/13SentinelsAegisRimPC" "$app/$texts/LibAtrac9" \
        "$app/$texts/NotoSansTC" "$app/$texts/system/ffmpeg"
    printf '#!/bin/sh\n' >"$app/AppRun"
    cp /bin/true "$app/usr/bin/13_sentinels_aegis_rim"
    patchelf --force-rpath --set-rpath '$ORIGIN/../lib' "$app/usr/bin/13_sentinels_aegis_rim"
    for file in libavcodec.so.62 libavutil.so.60 libswscale.so.9 libSDL3.so.0 libssl.so.3 libcrypto.so.3; do
        patchelf --add-needed "$file" "$app/usr/bin/13_sentinels_aegis_rim"
    done
    printf '13-Sentinels-Aegis-Rim-PC/9.9.9 bug-report' >>"$app/usr/bin/13_sentinels_aegis_rim"
    chmod 755 "$app/AppRun" "$app/usr/bin/13_sentinels_aegis_rim"
    for file in 13-sentinels-aegis-rim-pc.desktop 13-sentinels-aegis-rim-pc.png usr/bin/assets/launcher/{header-art,sponsor-heart}.png \
        "$texts"/{LICENSE.txt,THIRD-PARTY-LICENSES.txt,LibAtrac9/LICENSE,NotoSansTC/LICENSE-NotoSansTC.txt} \
        "$texts"/system/ffmpeg/{COPYING.LGPLv2.1,SOURCE.txt} usr/share/doc/13SentinelsAegisRimPC/README.txt; do echo text >"$app/$file"; done
    for file in libavcodec.so.62 libavutil.so.60 libswscale.so.9 libSDL3.so.0 libssl.so.3 libcrypto.so.3; do
        install -m755 "$library" "$app/usr/lib/$file"
        printf '%s (made up 1.0)\n' "$file" >>"$app/$texts/SYSTEM-PACKAGES.txt"
    done
    ln -s 13-sentinels-aegis-rim-pc.png "$app/.DirIcon"
}
pack() { # without execute permission: what is checked cannot have been started
    rm -f "$work/files" "$image"
    mksquashfs "$app" "$work/files" -root-owned -noappend -no-progress >/dev/null || exit 1
    cat "$work/runtime" "$work/files" >"$image"
    printf 'the digest 16 by' | dd of="$image" bs=1 seek=$((16#$digest_at)) conv=notrunc status=none
    chmod 644 "$image"
    sum
}
sum() { (cd "$work/out" && sha256sum "$name" >"$name.sha256"); }
verify() { said=$(bash "${script:-$tree/tools/package-linux.sh}" --verify-appimage "${1:-$image}" --record "$work/record" 2>&1); }
accepted() { checks=$((checks + 1)); verify || fail_check "$1 is refused: $said"; }
refused() { # what the script says
    checks=$((checks + 1))
    if verify; then fail_check "$1 is accepted"; elif ! grep -qF -- "$2" <<<"$said"; then fail_check "$1 is refused for another reason: $said"; fi
}
changed() { # what says command...: a change of the files before they are packed
    local what=$1 says=$2
    shift 2
    make_app
    (cd "$app" && "$@") || fail_check "$what could not be made"
    pack
    refused "$what" "$says"
}

make_app
pack
accepted 'a clean AppImage'
checks=$((checks + 3))
[[ $(grep -c '^file' "$work/record") == "$(find "$app" -type f | wc -l)" && $(grep -c '^link' "$work/record") == 1 ]] || fail_check 'the record does not have every file and link'
grep -qxF "$(printf 'package\t-\t%s\t%s\t%s' "$(stat -c %s "$image")" "$(sha256sum <"$image" | cut -d' ' -f1)" "$name")" "$work/record" || fail_check 'the record does not name the AppImage'
grep -qxF "$(printf 'file\t755\t%s\t%s\tAppRun' "$(stat -c %s "$app/AppRun")" "$(sha256sum <"$app/AppRun" | cut -d' ' -f1)")" "$work/record" || fail_check 'the record does not have AppRun as it is'

cp "$image" "$work/clean"
again() { cp "$work/clean" "$image"; sum; }
echo "$(printf '%064d' 0)  $name" >"$image.sha256"
refused 'another .sha256' 'does not match the AppImage'
rm "$image.sha256"
refused 'a missing .sha256' 'is missing or does not match'
again
cp "$image" "$work/out/other.AppImage"
checks=$((checks + 1))
if verify "$work/out/other.AppImage" || ! grep -q 'not the name of a release' <<<"$said"; then fail_check 'another name is accepted'; fi
printf 'x' | dd of="$image" bs=1 seek=8192 conv=notrunc status=none
sum
refused 'a runtime with another byte' 'not the pinned runtime'
again
printf 'behind' >>"$image"
sum
refused 'data behind the file system' 'behind its file system'
again
head -c 8192 /dev/zero >>"$image"
sum
refused 'more zeros than a block behind it' 'behind its file system'
again
truncate -s -5000 "$image"
sum
refused 'a file that is cut short' 'cut short'
cp "$work/runtime" "$image"
sum
refused 'a runtime alone' 'no runtime in front of a file system'

docs=usr/share/doc/13SentinelsAegisRimPC
changed 'an extra file' 'unexpected item: usr/bin/extra' touch usr/bin/extra
changed 'a program among the texts' 'unexpected program or library' cp /bin/true "$texts/LibAtrac9/tool"
changed 'a Windows program among the texts' 'Windows program' bash -c "printf 'MZ\x90\x00' >$texts/LibAtrac9/tool"
changed 'a script among the texts' 'unexpected script' bash -c "printf '#!/bin/sh\n' >$docs/README.txt"
changed 'an executable text' 'unexpected executable permission' chmod 755 "$docs/README.txt"
changed 'a setuid program' 'unsafe permissions' chmod 4755 usr/bin/13_sentinels_aegis_rim
changed 'a file others can write' 'unsafe permissions' chmod 666 "$docs/README.txt"
changed 'a link out of the package' 'unexpected symbolic link' ln -sf /etc/passwd "$texts/LibAtrac9/link"
changed 'a library that is a text' 'not a program or library' bash -c 'echo text >usr/lib/libssl.so.3'
changed 'a library without an origin' 'no origin in SYSTEM-PACKAGES.txt: usr/lib/libextra.so.1' \
    bash -c "cp $library usr/lib/libextra.so.1 && patchelf --add-needed libextra.so.1 usr/lib/libssl.so.3"
extra="cp $library usr/lib/libextra.so.1 && echo 'libextra.so.1 (made up 1.0)' >>$texts/SYSTEM-PACKAGES.txt"
changed 'a library nothing needs' 'no program needs the bundled library usr/lib/libextra.so.1' bash -c "$extra"
changed 'a dependency nobody ships' 'libx264.so.155, which is neither bundled' patchelf --add-needed libx264.so.155 usr/lib/libssl.so.3
changed 'a library that looks elsewhere' 'only $ORIGIN is allowed' patchelf --set-rpath /usr/local/lib usr/lib/libssl.so.3
changed 'a missing library' 'missing bundled library' rm usr/lib/libssl.so.3
changed 'a build path' 'local path, secret or stale name' bash -c "echo /var/lib/ubuntu-build/work/x >$docs/README.txt"
changed 'a program of another version' 'is not version 9.9.9' env LC_ALL=C sed -i 's|Rim-PC/9\.9\.9|Rim-PC/9.9.8|' usr/bin/13_sentinels_aegis_rim

# The same script without a check lets its defect through.
blind() { # what sed-expression command...
    local what=$1 change=$2
    shift 2
    make_app
    (cd "$app" && "$@")
    pack
    sed "$change" "$tree/tools/package-linux.sh" >"$tree/tools/blind.sh"
    cmp -s "$tree/tools/package-linux.sh" "$tree/tools/blind.sh" && fail_check "counterproof, $what: nothing was changed"
    script=$tree/tools/blind.sh accepted "counterproof, $what"
}
blind 'without the check of permissions' 's/^    check_layout "\$verify_work.*/    :/' chmod 4755 usr/bin/13_sentinels_aegis_rim
blind 'without the list of files' 's/ || problem "unexpected item: \$rel"/ || :/' touch usr/bin/extra
blind 'without the libraries nothing needs' 's/^    check_closure_text "\$closure"/    :/' bash -c "$extra"
echo 'RUNTIME_SHA256='"$(printf '%064d' 0)" >"$tree/patches/appimage-runtime/baseline.env"
blind 'without the pin of the runtime' 's/^    \[\[ \$actual == "\$pinned" \]\].*/    :/' true
script= refused 'a runtime with another pin' 'not the pinned runtime'

checks=$((checks + 2))
bash "$tree/tools/package-linux.sh" --self-test >"$work/self" 2>&1 || fail_check "the fixtures of the packaging script fail: $(tail -5 "$work/self")"
bash "$tree/tools/package-linux.sh" --check-loader /bin/true >/dev/null 2>&1 || fail_check 'a program without the Vulkan loader is refused'

if ((failures)); then echo "FAIL package-verify: $failures of $checks checks failed"; exit 1; fi
echo "PASS package-verify: $checks checks passed"
