#!/usr/bin/env bash
# The end of tools/build.sh --run (tools/_run_log.sh) over a simulated loader. Temporary folders only; nothing is built
# and the game is never started.
set -uo pipefail
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
checks=0 failures=0
check() {
    local name=$1
    shift
    checks=$((checks + 1))
    "$@" && return 0
    failures=$((failures + 1))
    printf 'FAIL: %s\n  code %s, last line: %s\n' "$name" "${code-}" "${last-}"
}

temp=$(mktemp -d "${TMPDIR:-/tmp}/tsr run log çã 測 XXXXXX") || exit 1
trap 'rm -rf -- "$temp"' EXIT
temp=$(realpath -- "$temp")
bin="$temp/build ü"
mkdir -p "$bin"
game=$bin/13_sentinels_aegis_rim
cp -- "$1" "$game" && chmod +x "$game" || exit 1
printf 'width=1920\ndetailed_logging=0\n' >"$temp/tsr.ini"
cp -- "$temp/tsr.ini" "$temp/tsr.ini.before"

# run SCRIPT [timeout SECONDS] ARGS...: what build.sh does after the build. Sets out, last and code.
run() {
    local script=$1 limit=()
    shift
    [[ $1 == timeout ]] && { limit=(timeout --preserve-status -s INT "$2"); shift 2; }
    code=0
    out=$(cd -- "$bin" && "${limit[@]}" bash -c '
        . "$1"; shift
        code=0
        run_with_log "$@" || code=$?
        exit "$code"' harness "$script" "$game" --fake-loader "$@" 2>&1) || code=$?
    last=${out##*$'\n'}
}

# A folder that already holds older runs, numbered with gaps and past 999; the next run takes 1205.
new_logs() {
    logs=$temp/$1
    mkdir -p "$logs"
    echo 'old run' >"$logs/13_sentinels_aegis_rim_007.log"
    echo 'old run' >"$logs/13_sentinels_aegis_rim_1204.log"
    next=$logs/13_sentinels_aegis_rim_1205.log
}

full_log() { # EXPECTED NAME
    check "$2 ends with the path of its own log" test "$last" = "Full log: $1"
    check "$2 prints an absolute .log path" test "${1:0:1}${1: -4}" = '/.log'
    check "$2 leaves the log it names" grep -qs 'mark launcher' "$1"
}

script=$root/tools/_run_log.sh

new_logs normal
run "$script" clean --logs "$logs" --settings "$temp/tsr.ini"
check 'a normal run keeps exit code 0' test "$code" = 0
full_log "$next" 'a closed launcher with Detailed logging off'
check 'the player settings are not changed' cmp -s "$temp/tsr.ini" "$temp/tsr.ini.before"

new_logs 'no script'
(cd -- "$bin" && "$game" --fake-loader clean --logs "$logs" --settings "$temp/tsr.ini" >/dev/null 2>&1)
check 'without the script, Detailed logging off still discards a clean run' test ! -e "$next"

for case in 'fail 7' 'loadexec 30' 'crash 139'; do
    read -r mode want <<<"$case"
    new_logs "$mode"
    run "$script" "$mode" --logs "$logs" --settings "$temp/tsr.ini"
    check "$mode keeps its exit code" test "$code" = "$want"
    full_log "$next" "$mode"
done

# An interrupt reaches the program and the script together, as Ctrl+C or a time limit does.
new_logs interrupted
run "$script" timeout 3 hang --logs "$logs"
check 'an interrupted run fails' test "$code" != 0
full_log "$next" 'an interrupted run'

new_logs 'no log'
run "$script" no-log --logs "$logs"
check 'a failure before the log keeps its exit code' test "$code" = 9
check 'a failure before the log says there is none, older logs or not' test "$last" = 'This run reported no log file.'

new_logs vanished
run "$script" vanish --logs "$logs"
check 'a removed log is not presented as one' test "$last" = "This run's log file no longer exists."

new_logs concurrent
run "$script" concurrent --logs "$logs"
full_log "$next" 'a run beside a newer log of another session'
check 'that newer log exists' test -e "$logs/13_sentinels_aegis_rim_1206.log"

run "$script" clean --logs "$temp/my own ñ/deeper"
full_log "$temp/my own ñ/deeper/13_sentinels_aegis_rim_001.log" 'a custom --logs folder'
run "$script" clean --log "$temp/one file é/my run.log" --settings "$temp/tsr.ini"
full_log "$temp/one file é/my run.log" 'a custom --log file'
run "$script" clean --logs 'relative logs'
full_log "$bin/relative logs/13_sentinels_aegis_rim_001.log" 'a relative --logs folder'

# Each defect is put into a copy of the script and has to show against the same expectation the real script meets.
source_text=$(<"$script")
broken=$temp/broken_run_log.sh
defect() { # NAME OLD NEW MODE
    local expected want=0
    check "the script still has the text the defect '$1' replaces" test "${source_text/"$2"/}" != "$source_text"
    printf '%s\n' "${source_text/"$2"/$3}" >"$broken"
    new_logs "defect $1"
    export TSR_TEST_LOGS=$logs
    expected="Full log: $next"
    case $4 in
        vanish) expected="This run's log file no longer exists." ;;
        no-log)
            expected='This run reported no log file.' want=9
            printf '%s' "$logs/13_sentinels_aegis_rim_1204.log" >"$temp/stale"
            export TSR_TEST_STALE=$temp/stale
            ;;
        fail) want=7 ;;
    esac
    run "$broken" "$4" --logs "$logs" --settings "$temp/tsr.ini"
    check "caught: $1" test "$code:$last" != "$want:$expected"
}
defect 'the newest log is picked' 'log=$(cat -- "$report"; printf x)' 'log=$(ls -t -- "$TSR_TEST_LOGS"/*.log | head -n 1)x' concurrent
defect 'only the folder is printed' "printf 'Full log: %s\\n' \"\$log\"" "printf 'Full log: %s\\n' \"\${log%/*}\"" clean
defect 'the path is cut' "printf 'Full log: %s\\n' \"\$log\"" "printf 'Full log: %s...\\n' \"\${log:0:\${#log}-12}\"" clean
defect 'a removed log is presented' 'elif [[ ! -f $log ]]; then' 'elif false; then' vanish
defect 'the exit code is lost' 'return "$code"' 'return 0' fail
defect 'something follows the path' "printf 'Full log: %s\\n' \"\$log\"" "printf 'Full log: %s\\ndone\\n' \"\$log\"" clean
defect 'the log is not kept' 'TSR_RUN_LOG_REPORT=$report "$@"' 'TSR_RUN_LOG_REPORT= "$@"' clean
defect "an older run's report is read" 'report=$(mktemp "${TMPDIR:-/tmp}/tsr-run-log.XXXXXX") || report=' 'report=$TSR_TEST_STALE' no-log

printf 'run log: %s checks, %s failures\n' "$checks" "$failures"
((failures == 0))
