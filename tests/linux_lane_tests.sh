#!/usr/bin/env bash
# run_tests of tools/_linux_tests.sh on made-up programs, and the paths the Windows runner hands over. Started in UbuntuBuild
# by tests\linux_lane_tests.ps1: linux_lane_tests.sh SHA256-OF-THE-SAVE
set -euo pipefail
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
# shellcheck source=../tools/_linux_tests.sh
. "$root/tools/_linux_tests.sh"
checks=0 failed=0 expected=${1,,}
check() {
    checks=$((checks + 1))
    if ! eval "$1"; then failed=$((failed + 1)); echo "FAIL $2"; fi
}

save=${TSR_TEST_SAVEDATA:-}/SAVEDATA00/ROBO13.DAT
check '[[ -f $save && $(sha256sum < "$save" | cut -d" " -f1) == "$expected" ]]' 'the save arrives whole under its Linux path'

work=$(mktemp -d)
mkdir "$work/bin" "$work/now"
program() { printf '#!/usr/bin/env bash\n%s\n' "$2" > "$work/bin/$1"; chmod +x "$work/bin/$1"; }
busy="touch '$work/now/'\$\$; ls '$work/now' | wc -l >> '$work/most'; sleep 0.4; rm '$work/now/'\$\$"
for i in 1 2 3 4 5 6; do program "tsr-busy$i" "for n in 1 2 3; do echo \"busy$i line \$n\"; done; $busy"; done
program tsr-fails 'echo "FAIL something"; exit 3'
program tsr-crashes 'echo before; kill -SEGV $$'
program tsr-hangs 'echo waiting; sleep 60'
program tsr-no-newline 'printf "7 checks"'
program tsr-old 'echo "an older program ran"'
program tsr-core 'bash -c "grep -E \"^Max core file size +1 +1 \" /proc/self/limits"'
names=(tsr-busy1 tsr-fails tsr-busy2 tsr-crashes tsr-busy3 tsr-hangs tsr-busy4 tsr-no-newline tsr-old tsr-core tsr-busy5 tsr-busy6)

for jobs in 1 3; do
    broken_tests=([tsr-old]='it did not build; no older program was run')
    rm -f "$work/most"
    run_tests "$work/bin" 2 "$jobs" "${names[@]}" > "$work/out" 2>/dev/null
    out=$(tr -d '\r' < "$work/out")
    has() { grep -qE "$1" <<< "$out"; }
    check '((failed_tests == 4))' "$jobs at once: four failures are counted, not $failed_tests"
    check '[[ $(grep -c "^TEST-RESULT " <<< "$out") == ${#names[@]} ]]' "$jobs at once: one result for each"
    check 'has "^TEST-RESULT tsr-fails FAIL [0-9]+ exit code 3$"' "$jobs at once: the exit code"
    check 'has "^TEST-RESULT tsr-crashes FAIL [0-9]+ exit code 139$"' "$jobs at once: a crash"
    check 'has "^TEST-RESULT tsr-hangs FAIL [0-9]+ timed out after 2 s$"' "$jobs at once: the time limit"
    check 'has "^TEST-RESULT tsr-no-newline PASS "' "$jobs at once: output without a last line end"
    check 'has "^TEST-RESULT tsr-core PASS "' "$jobs at once: a program and its children leave no core dump"
    check 'has "^TEST-RESULT tsr-old FAIL [0-9]+ it did not build" && ! has "an older program ran"' "$jobs at once: nothing old runs"
    check '[[ $(sort -n "$work/most" | tail -n 1) -le $jobs ]]' "$jobs at once: never more"
    check '((jobs == 1)) || [[ $(sort -n "$work/most" | tail -n 1) -gt 1 ]]' "$jobs at once: really beside each other"
    check '[[ $(grep -c "^TEST-START " <<< "$out") == $((jobs == 1 ? 0 : ${#names[@]})) ]]' "$jobs at once: starts are told"
    # From "==> Test" to its result no line of another program. Bash's own notes on a crash also say "line".
    mixed=$(awk '/^==> Test /{name=$3; sub("tsr-", "", name); next} /^TEST-RESULT /{name=""; next} /^busy[0-9]+ line /{if ($1 != name) print}' <<< "$out")
    [[ -z $mixed ]] || echo "mixed: $mixed"
    check '[[ -z $mixed ]]' "$jobs at once: the output of two programs is not mixed"
done
check '[[ -z $(jobs -p) ]]' 'no program is left running'
rm -rf "$work"
echo "linux lane: $checks checks, $failed failed"
((failed == 0))
