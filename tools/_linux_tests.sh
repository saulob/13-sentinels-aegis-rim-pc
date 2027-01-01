# Runs headless test programs for tools/build.sh: a list of them one after another, or what the Windows side orders. Sourced,
# not executed.
#
# tools\test.ps1 reads the lines "==> Test name", "TEST-RESULT name PASS|FAIL seconds why" and those of serve_tests.

# run_test FOLDER SECONDS NAME WHY [MEGABYTES]: with a WHY the program is not run and fails with it, with MEGABYTES it runs in a
# group of its own.
run_test() {
    local folder=$1 limit=$2 name=$3 why=$4 megabytes=${5:-} began=$SECONDS code=0 used=
    # One stream: wsl.exe cuts the lines of two into each other, and a cut TEST-RESULT is lost.
    # A core limit of 1 refuses the dump of a crash, gigabytes under WSL; the test's own report of it stays.
    local -a program=(prlimit --core=1:1 timeout -k 10 "$limit" "./$name")
    printf '\n==> Test %s\n' "$name"
    if [[ -z $why ]]; then
        if [[ -n $megabytes && -n $run_group ]]; then (cd "$folder" && in_group "$name" "$megabytes" "${program[@]}" 2>&1) || code=$?
        elif [[ -n $megabytes ]]; then watched "$folder" "$megabytes" "${program[@]}" || code=$?
        else (cd "$folder" && exec "${program[@]}" 2>&1) || code=$?; fi
        case $code in
            0) ;;
            99) used='0 1' ;;
            124 | 137) why="timed out after $limit s" ;;
            *) why="exit code $code" ;;
        esac
        [[ -z $megabytes || -z $run_group ]] || used=$(close_group "$name")
        [[ $code == 0 || $used != *' '[1-9]* ]] || why="reached its memory limit of $megabytes MB"
        [[ -z $used ]] || printf '\nTEST-USED %s %s %s\n' "$name" "$used" "$(cat "$use_folder/$name" 2>/dev/null)" | sed 's/ *$//'
    fi
    printf '\nTEST-RESULT %s %s %s %s\n' "$name" "$([[ -z $why ]] && echo PASS || echo FAIL)" "$((SECONDS - began))" "$why"
}

# Without a group the kernel holds no limit: the program and what it started are ended, with code 99, when seen over it.
watched() { # folder megabytes command...
    local folder=$1 megabytes=$2 child over=0 tree
    shift 2
    (cd "$folder" && exec nice -n 10 taskset -c "0-$((run_cpus - 1))" "$@" 2>&1) &
    child=$!
    while kill -0 "$child" 2>/dev/null; do
        tree=$(ps -e -o pid=,ppid=,rss= | awk -v root="$child" -v most=$((megabytes * 1024)) '
            { parent[$1] = $2; size[$1] = $3 }
            END { for (p in size) { q = p; while (q > 1 && q != root) q = parent[q]; if (q == root) { sum += size[p]; all = all " " p } } if (sum > most) print all }')
        # shellcheck disable=SC2086
        [[ -z $tree ]] || { over=1; kill -KILL $tree 2>/dev/null || true; }
        sleep 0.5
    done
    if ((over)); then wait "$child" 2>/dev/null || true; return 99; fi
    wait "$child"
}

# run_tests FOLDER SECONDS NAME...: one after another; leaves the number of failures in failed_tests and their names in
# failed_names. broken_tests has the ones not built.
declare -A broken_tests=()
failed_tests=0 failed_names=()
run_tests() {
    local folder=$1 limit=$2 name said
    shift 2
    failed_tests=0 failed_names=()
    said=$(mktemp)
    for name in "$@"; do
        run_test "$folder" "$limit" "$name" "${broken_tests[$name]:-}" | tee "$said"
        tail -n 1 "$said" | grep -q "^TEST-RESULT $name PASS " || { failed_tests=$((failed_tests + 1)); failed_names+=("$name"); }
    done
    rm -f "$said"
}

# --- limits

# Processors of one program and of the run, and memory of the run; tools\_resources.ps1 has the numbers.
program_cpus=${TSR_PROGRAM_CPUS:-4} run_cpus=${TSR_RUN_CPUS:-8} run_megabytes=${TSR_RUN_MEGABYTES:-12288}
cgroups=/sys/fs/cgroup run_group=

# A group of the kernel for this run alone, which goes with it: no setting of the distribution or of WSL is changed.
open_group() {
    local group=$cgroups/tsr-${TSR_RUN_OWNER:-run}.$BASHPID old
    run_group=
    # What a run that was ended left; another one can be going on.
    for old in "$cgroups"/tsr-*.*/; do old=${old%/}; [[ ! -d $old || -d /proc/${old##*.} ]] || remove_group "$old"; done
    if { mkdir "$group" && echo "$((run_cpus * 100000)) 100000" > "$group/cpu.max" && limit_memory "$group" "$run_megabytes" &&
         echo '+cpu +memory +pids' > "$group/cgroup.subtree_control"; } 2>/dev/null; then
        run_group=$group
        echo "LIMITS processors $run_cpus and memory $run_megabytes MB, enforced by the kernel; low priority"
    else
        remove_group "$group"
        echo "LIMITS processors $run_cpus by affinity and low priority; memory is only watched, a program seen over its limit is ended: this system allows no group for the run"
    fi
}
# Without swap: a program over its limit ends instead of slowing the computer down.
limit_memory() { # folder megabytes
    echo "$2M" > "$1/memory.max" && { [[ ! -e $1/memory.swap.max ]] || echo 0 > "$1/memory.swap.max"; }
}
remove_group() { # folder
    local child
    for child in "$1"/*/; do [[ ! -d $child ]] || rmdir "$child" 2>/dev/null || true; done
    [[ ! -d $1 ]] || rmdir "$1" 2>/dev/null || true
}
# in_group NAME MEGABYTES COMMAND...: takes the place of the shell that calls it.
in_group() {
    local group=$run_group/$1 megabytes=$2 last=$(($(nproc --all) - 1))
    shift 2
    if [[ -n $run_group ]] && { mkdir "$group" && limit_memory "$group" "$megabytes" && echo 1 > "$group/memory.oom.group" && echo "$((program_cpus * 100000)) 100000" > "$group/cpu.max" &&
        echo "$BASHPID" > "$group/cgroup.procs"; } 2>/dev/null; then
        exec nice -n 10 ionice -c 2 -n 7 "$@"
    fi
    exec nice -n 10 ionice -c 2 -n 7 taskset -c "0-$((last < run_cpus - 1 ? last : run_cpus - 1))" "$@"
}
# Ends what a program left behind and prints "SECONDS-OF-PROCESSOR KILLED-FOR-MEMORY".
close_group() { # name
    local group=$run_group/$1 cpu killed i
    [[ -n $run_group && -d $group ]] || return 0
    cpu=$(awk '/^usage_usec/ {print int($2 / 1000000)}' "$group/cpu.stat")
    killed=$(awk '/^oom_kill / {print $2}' "$group/memory.events")
    echo 1 > "$group/cgroup.kill" 2>/dev/null || true
    for i in 1 2 3 4 5 6 7 8 9 10; do rmdir "$group" 2>/dev/null && break; sleep 0.1; done
    echo "$cpu ${killed:-0}"
}
# "USE FREE-MB USED-MB PROCESSOR-MICROSECONDS PROCESSES"; memory without the kernel's own cache of files.
show_use() {
    local free used=0 cpu=0 count=0
    free=$(awk '/^MemAvailable:/ {print int($2 / 1024)}' /proc/meminfo)
    if [[ -n $run_group ]]; then
        used=$(awk '/^anon / {print int($2 / 1048576)}' "$run_group/memory.stat")
        cpu=$(awk '/^usage_usec/ {print $2}' "$run_group/cpu.stat")
        count=$(<"$run_group/pids.current")
    fi
    echo "USE ${free:-0} ${used:-0} ${cpu:-0} ${count:-0}"
}

# What each running program had at most, without the kernel's cache of files, and how much of it came in which scenario:
# "MB MB NUMBER NAME" in a file of its own in $use_folder.
use_folder=
declare -A use_most=() use_scenario=() use_step=() use_best=()
watch_use() { # folder of the outputs
    local group name key bytes scenario
    [[ -n $run_group && -n $use_folder ]] || return 0
    for group in "$run_group"/tsr-*/; do
        name=${group%/} name=${name##*/} key=
        { read -r key bytes < "$group/memory.stat"; } 2>/dev/null || continue
        [[ $key == anon ]] && ((bytes > ${use_most[$name]:-0} + 1048576)) || continue
        scenario=$(tail -c 65536 "$1/$name.log" 2>/dev/null | tr -d '\0\r' | sed -n 's/^start  *//p' | tail -n 1) || scenario=
        [[ $scenario == "${use_scenario[$name]:-}" ]] || use_step[$name]=0
        use_scenario[$name]=$scenario
        use_step[$name]=$((${use_step[$name]:-0} + bytes - ${use_most[$name]:-0}))
        use_most[$name]=$bytes
        if ((${use_step[$name]} > ${use_best[$name]:-0})); then
            use_best[$name]=${use_step[$name]}
            use_best[$name.scenario]=$scenario
        fi
        echo "$((bytes / 1048576)) $((${use_best[$name]} / 1048576)) ${use_best[$name.scenario]}" > "$use_folder/$name"
    done
}
forget_use() { # name
    rm -f "$use_folder/$1"
    unset "use_most[$1]" "use_scenario[$1]" "use_step[$1]" "use_best[$1]" "use_best[$1.scenario]"
}

# --- orders from Windows

# serve_tests BUILD-FOLDER SECONDS ORDERS: follows a file the Windows side adds lines to: "BUILD compilers megabytes
# name...", "RUN name megabytes", "CPU processors", "BEAT" while it is there, and "END". Windows decides what runs beside
# what, on both platforms together.
serve_patience=120
serve_tests() {
    local folder=$1 limit=$2 line part='' heard=$SECONDS told=-100 ended=0 verb rest file name megabytes built= said=
    exec {orders}<"$3"
    served=$(mktemp -d)
    use_folder=$(mktemp -d)
    trap stop_serving EXIT
    trap 'exit 143' INT TERM HUP
    [[ -n $run_group ]] || open_group
    echo READY
    for (( ; ; )); do
        if IFS= read -r -u "$orders" line; then
            line=${part}${line%$'\r'} part= heard=$SECONDS
            read -r verb rest <<< "$line"
            case $verb in
                BUILD)
                    : > "$served/build.txt"
                    exec {built}<"$served/build.txt"
                    # shellcheck disable=SC2086
                    build_ordered "$folder" $rest </dev/null > "$served/build.txt" & ;;
                CPU)
                    run_cpus=$rest
                    [[ -z $run_group ]] || echo "$((run_cpus * 100000)) 100000" > "$run_group/cpu.max" 2>/dev/null || true ;;
                RUN)
                    read -r name megabytes <<< "$rest"
                    forget_use "$name"
                    (run_test "$folder/bin" "$limit" "$name" '' "$megabytes" > "$served/$name.log" 2>&1; mv "$served/$name.log" "$served/$name.done") </dev/null & ;;
                END) ended=1 ;;
            esac
            continue
        fi
        part+=$line
        watch_use "$served"
        # One writer: what two print at once is cut into each other.
        while [[ -n $built ]]; do
            if IFS= read -r -u "$built" line; then echo "$said$line"; said=
            else said+=$line; break; fi
            [[ $line != 'BUILT '* && $line != 'SHORT '* ]] || { exec {built}<&-; built=; rm -f "$served/build.txt"; }
        done
        for file in "$served"/*.done; do
            [[ ! -f $file ]] || { cat "$file"; rm -f "$file"; }
        done
        [[ $ended == 0 || -n $(jobs -pr) || -n $(ls -A "$served") ]] || break
        if ((SECONDS - heard > serve_patience)); then echo 'ERROR: nothing was heard from Windows; its run is over'; exit 1; fi
        if ((SECONDS - told >= 10)); then told=$SECONDS; show_use; fi
        jobs > /dev/null # forgets those that ended
        sleep 0.2
    done
}
# An older program never stands in for one that did not build. "SHORT" instead of "BUILT": it ran out of memory.
build_ordered() { # folder jobs megabytes name...
    local folder=$1 jobs=$2 megabytes=$3 name began=$SECONDS
    shift 3
    if ! (in_group build "$megabytes" ninja -C "$folder" -j "$jobs" -k 0 "$@" 2>&1); then
        if out_of_memory; then echo "SHORT $((SECONDS - began))"; return; fi
        for name in "$@"; do
            (in_group build "$megabytes" ninja -C "$folder" -j "$jobs" "$name" > /dev/null 2>&1) && { close_group build > /dev/null; continue; }
            if out_of_memory; then echo "SHORT $((SECONDS - began))"; return; fi
            echo "BROKEN $name"
        done
    fi
    close_group build > /dev/null
    (cd "$folder/bin" && stat -c 'MADE %n %s-%Y' -- "$@" 2>/dev/null) || true
    echo "BUILT $((SECONDS - began))"
}
# Closes the group of the build that just failed.
out_of_memory() {
    local killed
    read -r _ killed <<< "$(close_group build)"
    ((${killed:-0} > 0))
}
stop_serving() {
    trap - EXIT
    if [[ -n $run_group ]]; then
        echo 1 > "$run_group/cgroup.kill" 2>/dev/null || true
        for i in 1 2 3 4 5; do remove_group "$run_group"; [[ -d $run_group ]] || break; sleep 0.1; done
    fi
    # shellcheck disable=SC2046
    kill $(jobs -p) 2>/dev/null || true
    rm -rf "$served" "$use_folder"
}
