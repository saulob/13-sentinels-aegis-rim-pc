#!/usr/bin/env bash
# tools/_linux_tests.sh on made-up programs: one after another, and by orders within its limits, and the paths the Windows runner
# hands over. Started in UbuntuBuild by tests\linux_lane_tests.ps1: linux_lane_tests.sh SHA256-OF-THE-SAVE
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
mkdir "$work/bin" "$work/now" "$work/tools"
program() { printf '#!/usr/bin/env bash\n%s\n' "$2" > "$work/bin/$1"; chmod +x "$work/bin/$1"; }
for i in 1 2 3; do program "tsr-busy$i" "touch '$work/now/$i'; for n in 1 2 3; do echo \"busy$i line \$n\"; sleep 0.2; done; ls '$work/now' | wc -l >> '$work/most'; sleep 0.4; rm '$work/now/$i'"; done
program tsr-fails 'echo "FAIL something"; exit 3'
program tsr-crashes 'echo before; kill -SEGV $$'
program tsr-hangs 'echo waiting; sleep 60'
program tsr-no-newline 'printf "7 checks"'
program tsr-old 'echo "an older program ran"'
program tsr-core 'bash -c "grep -E \"^Max core file size +1 +1 \" /proc/self/limits"'
program tsr-eats 'head -c 400000000 /dev/zero | tail -c 399999999 | wc -c'
program tsr-leaves "sleep 300 & echo \$! > '$work/left'; echo left"
program tsr-steps 'echo "start   07 the large one"; x=$(head -c 60000000 /dev/zero | tr "\0" a); sleep 1.5; echo "start   08 the small one"; sleep 0.5'
program tsr-limits 'cat "/sys/fs/cgroup$(cut -d: -f3 /proc/self/cgroup)/"{cpu.max,memory.max}; nice'
result() { grep -qE "^TEST-RESULT $1" <<< "$out"; }

broken_tests=([tsr-old]='it did not build; no older program was run')
names=(tsr-busy1 tsr-fails tsr-crashes tsr-hangs tsr-no-newline tsr-old tsr-core)
run_tests "$work/bin" 2 "${names[@]}" > "$work/out" 2>/dev/null
out=$(tr -d '\r' < "$work/out")
check '((failed_tests == 4)) && [[ "${failed_names[*]}" == "tsr-fails tsr-crashes tsr-hangs tsr-old" ]]' "four failures are counted and named: ${failed_names[*]}"
check '[[ $(grep -c "^TEST-RESULT " <<< "$out") == ${#names[@]} ]]' 'one result for each'
check 'result "tsr-fails FAIL [0-9]+ exit code 3$"' 'the exit code'
check 'result "tsr-crashes FAIL [0-9]+ exit code 139$"' 'a crash'
check 'result "tsr-hangs FAIL [0-9]+ timed out after 2 s$"' 'the time limit'
check 'result "tsr-no-newline PASS "' 'output without a last line end'
check 'result "tsr-core PASS "' 'a program and its children leave no core dump'
check 'result "tsr-old FAIL [0-9]+ it did not build" && ! grep -q "an older program ran" <<< "$out"' 'nothing old runs'
broken_tests=()

# --- by orders

cat > "$work/tools/ninja" <<EOS
#!/usr/bin/env bash
echo "\$*" >> "$work/ninja.txt"
echo '[1/1] a'
[[ " \$* " != *' tsr-broken '* ]]
EOS
chmod +x "$work/tools/ninja"
PATH=$work/tools:$PATH
export TSR_RUN_OWNER="lane$$"
program_cpus=2 run_cpus=4 run_megabytes=1024
# start_server SECONDS-OF-A-TEST: its orders are in $orders, what it says in $work/said, its process is $server.
start_server() {
    orders=$work/orders
    echo BEAT > "$orders"
    : > "$work/said"
    (serve_tests "$work" "$1" "$orders") > "$work/said" 2>/dev/null &
    server=$!
}
order() { echo "$1" >> "$orders"; }
# said PATTERN [SECONDS]: waits for a line.
said() { local i; for ((i = 0; i < 10 * ${2:-20}; ++i)); do ! grep -qE "$1" "$work/said" || return 0; sleep 0.1; done; return 1; }
ended() { local i; for ((i = 0; i < 200; ++i)); do kill -0 "$server" 2>/dev/null || return 0; sleep 0.1; done; return 1; }

start_server 3
check 'said "^READY$"' 'the server is ready'
order 'BUILD 3 512 tsr-busy1 tsr-broken'
check 'said "^BUILT "' 'a build ends'
check 'grep -qx "BROKEN tsr-broken" "$work/said" && ! grep -qx "BROKEN tsr-busy1" "$work/said"' 'and only what did not build is broken'
check 'grep -qE "^MADE tsr-busy1 [0-9]+-[0-9]+$" "$work/said"' 'and which program it is now is told'
check '[[ $(grep -c -- "-j 3 " "$work/ninja.txt") == $(wc -l < "$work/ninja.txt") ]]' 'never with more compilers than it is given'
order 'BUILD 1 512 tsr-busy1'
check 'for i in {1..100}; do [[ $(grep -c "^BUILT " "$work/said") == 2 ]] && break; sleep 0.1; done; [[ $(tail -n 1 "$work/ninja.txt") == *" -j 1 "* ]]' 'each build with the compilers of its own order'
order 'CPU 1'
order 'RUN tsr-limits 128'
check 'said "^TEST-RESULT tsr-limits "' 'a program after the processors changed'
if grep -q '^LIMITS .*enforced by the kernel' "$work/said"; then check '[[ $(cut -d" " -f1 /sys/fs/cgroup/tsr-$TSR_RUN_OWNER.*/cpu.max) == 100000 ]]' 'the whole run then has one processor'; fi
order 'CPU 4'
rm -f "$work/most"
for i in 1 2; do order "RUN tsr-busy$i 256"; done
check 'said "^TEST-RESULT tsr-busy1 PASS " && said "^TEST-RESULT tsr-busy2 PASS "' 'two programs'
check '[[ $(sort -n "$work/most" | tail -n 1) == 2 ]]' 'beside each other'
mixed=$(awk '/^==> Test /{name=$3; sub("tsr-", "", name); next} /^TEST-RESULT /{name=""; next} /^busy[0-9]+ line /{if ($1 != name) print}' "$work/said")
check '[[ -z $mixed ]]' "their output is not mixed: $mixed"
for name in tsr-hangs tsr-crashes tsr-leaves tsr-limits tsr-eats; do order "RUN $name 128"; check "said '^TEST-RESULT $name '" "$name has a result"; done
out=$(< "$work/said")
check 'result "tsr-hangs FAIL [0-9]+ timed out after 3 s$" && result "tsr-crashes FAIL [0-9]+ exit code 139$"' 'a time limit and a crash are told apart by orders too'
enforced=0
if grep -q '^LIMITS .*enforced by the kernel' "$work/said"; then
    enforced=1
    check 'result "tsr-eats FAIL [0-9]+ reached its memory limit of 128 MB$" && grep -qE "^TEST-USED tsr-eats [0-9]+ [1-9]" "$work/said"' 'a program over its memory is ended and told'
    check 'grep -qx "200000 100000" "$work/said" && grep -qx 134217728 "$work/said"' 'a program has its own processors and memory'
    order 'RUN tsr-steps 512'
    check 'said "^TEST-RESULT tsr-steps PASS " && grep -qE "^TEST-USED tsr-steps [0-9]+ 0 [0-9]{2,3} [0-9]{2,3} 07 the large one$" "$work/said"' "the most it took and where it grew: $(grep '^TEST-USED' "$work/said" | tail -n 1)"
    check '! kill -0 "$(< "$work/left")" 2>/dev/null' 'what a program leaves behind ends with it'
    check 'said "^USE [1-9][0-9]* [0-9]+ [1-9][0-9]* [0-9]+$" 15' 'the use of the whole run is told'
else kill "$(< "$work/left")" 2>/dev/null || true; fi
check 'grep -A 9 "^==> Test tsr-limits" "$work/said" | grep -qx 10' 'at low priority'
order END
check 'ended && wait "$server"' 'END ends it, with 0'
check '[[ -z $(compgen -G "/sys/fs/cgroup/tsr-$TSR_RUN_OWNER.*") ]]' 'its group is gone'

# Without a group: what is over its limit is seen and ended, with what it started; the rest is left alone.
kept=$run_group run_group=
program tsr-grows 'x=$(head -c 120000000 /dev/zero | tr "\0" a); sleep 30; echo survived'
out=$(run_test "$work/bin" 20 tsr-grows '' 32)
check 'result "tsr-grows FAIL [0-9]+ reached its memory limit of 32 MB$" && grep -qx "TEST-USED tsr-grows 0 1" <<< "$out" && ! grep -q survived <<< "$out"' "without a group a program over its memory is ended and told: $out"
out=$(run_test "$work/bin" 20 tsr-no-newline '' 64)
check 'result "tsr-no-newline PASS " && ! grep -q TEST-USED <<< "$out"' 'and one within it is not'
out=$(run_test "$work/bin" 20 tsr-fails '' 64)
check 'result "tsr-fails FAIL [0-9]+ exit code 3$"' 'with its own exit code'
run_group=$kept

# A build that was ended for memory says so instead of naming targets as broken.
out=$(close_group() { echo '0 1'; }; in_group() { return 137; }; build_ordered "$work" 2 512 tsr-busy1)
check 'grep -q "^SHORT " <<< "$out" && ! grep -qE "^(BROKEN|BUILT) " <<< "$out"' "short of memory: $out"

# Windows went away: nobody says anything any more.
serve_patience=2
start_server 60
check 'said "^READY$"' 'a second server is ready'
rm -f "$work/left"
program tsr-long "echo \$\$ > '$work/left'; sleep 100"
order 'RUN tsr-long 128'
for i in {1..50}; do [[ ! -s $work/left ]] || break; sleep 0.1; done
check 'ended && ! wait "$server"' 'without a word from Windows it ends as a failure'
if ((enforced)); then check '! kill -0 "$(< "$work/left")" 2>/dev/null' 'with the program it was running'; fi
serve_patience=120
start_server 60
check 'said "^READY$"' 'a third server is ready'
rm -f "$work/left"
order 'RUN tsr-long 128'
for i in {1..50}; do [[ ! -s $work/left ]] || break; sleep 0.1; done
kill -TERM "$server"
check 'ended' 'a server that is told to stop does'
if ((enforced)); then check '! kill -0 "$(< "$work/left")" 2>/dev/null && [[ -z $(compgen -G "/sys/fs/cgroup/tsr-$TSR_RUN_OWNER.*") ]]' 'and takes its programs and its group along'; fi

rm -rf "$work"
((enforced)) || echo 'not covered: limits of the kernel: this system allows no group for a run'
echo "linux lane: $checks checks, $failed failed"
((failed == 0))
