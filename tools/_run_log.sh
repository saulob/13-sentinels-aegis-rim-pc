# Starts the loader for tools/build.sh --run and ends the run with the full path of the log it wrote.
# shellcheck shell=bash

# Returns the program's exit code; the log line is printed last, also after a crash or Ctrl+C.
run_with_log() {
    local report log='' code=0 name=${1##*/}
    # The loader names its own log here: the newest file in the folder can be another run's.
    report=$(mktemp "${TMPDIR:-/tmp}/tsr-run-log.XXXXXX") || report=
    # Ctrl+C ends the program, which shares the terminal; this shell has to outlive it.
    trap : INT
    TSR_RUN_LOG_REPORT=$report "$@" || code=$?
    trap - INT
    if [[ -n $report && -f $report ]]; then
        # The x keeps a trailing newline that is part of a file name.
        log=$(cat -- "$report"; printf x)
        log=${log%x}
        rm -f -- "$report"
    fi
    printf '%s exit code %s\n\n' "$name" "$code"
    if [[ -z $log ]]; then
        echo 'This run reported no log file.'
    elif [[ ! -f $log ]]; then
        echo "This run's log file no longer exists."
    else
        printf 'Full log: %s\n' "$log"
    fi
    return "$code"
}
