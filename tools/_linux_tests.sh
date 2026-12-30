# Runs headless test programs for tools/build.sh, several at a time. Sourced, not executed.
#
# tools\test.ps1 reads the lines "TEST-START name", "==> Test name" and "TEST-RESULT name PASS|FAIL seconds why".

# run_test FOLDER SECONDS NAME WHY: with a WHY the program is not run and fails with it.
run_test() {
    local folder=$1 limit=$2 name=$3 why=$4 began=$SECONDS code=0
    printf '\n==> Test %s\n' "$name"
    if [[ -z $why ]]; then
        # One stream: wsl.exe cuts the lines of two into each other, and a cut TEST-RESULT is lost.
        # A core limit of 1 refuses the dump of a crash, gigabytes under WSL; the test's own report of it stays.
        (cd "$folder" && exec prlimit --core=1:1 timeout -k 10 "$limit" "./$name" 2>&1) || code=$?
        case $code in
            0) ;;
            124 | 137) why="timed out after $limit s" ;;
            *) why="exit code $code" ;;
        esac
    fi
    printf '\nTEST-RESULT %s %s %s %s\n' "$name" "$([[ -z $why ]] && echo PASS || echo FAIL)" "$((SECONDS - began))" "$why"
}

show_finished() {
    local file name
    for file in "$1"/*.done; do
        [[ -f $file ]] || continue
        name=$(basename "$file" .done)
        cat "$file"
        tail -n 1 "$file" | grep -q "^TEST-RESULT $name PASS " || failed_tests=$((failed_tests + 1))
        rm -f "$file"
    done
}

# run_tests FOLDER SECONDS JOBS NAME...: leaves the number of failures in failed_tests. broken_tests has the ones not built.
# With several at a time each output is kept in a file and shown whole.
declare -A broken_tests=()
failed_tests=0
run_tests() {
    local folder=$1 limit=$2 jobs=$3 name why running=0 results
    shift 3
    failed_tests=0
    results=$(mktemp -d)
    # shellcheck disable=SC2064
    trap "kill \$(jobs -p) 2>/dev/null || true; rm -rf '$results'" EXIT
    for name in "$@"; do
        why=${broken_tests[$name]:-}
        if ((jobs == 1)); then
            run_test "$folder" "$limit" "$name" "$why" | tee "$results/$name.last"
            tail -n 1 "$results/$name.last" | grep -q "^TEST-RESULT $name PASS " || failed_tests=$((failed_tests + 1))
            continue
        fi
        if ((running >= jobs)); then
            wait -n || true
            running=$((running - 1))
            show_finished "$results"
        fi
        echo "TEST-START $name"
        (run_test "$folder" "$limit" "$name" "$why" >"$results/$name.log" 2>&1; mv "$results/$name.log" "$results/$name.done") </dev/null &
        running=$((running + 1))
    done
    while ((running > 0)); do
        wait -n || true
        running=$((running - 1))
        show_finished "$results"
    done
    for name in "$@"; do
        [[ -f $results/$name.log ]] || continue
        cat "$results/$name.log"
        printf '\nTEST-RESULT %s FAIL 0 its result was lost\n' "$name"
        failed_tests=$((failed_tests + 1))
    done
    rm -rf "$results"
    trap - EXIT
}
