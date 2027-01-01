# Running the tests

`tools\test.ps1` builds and runs the headless tests, on Windows and in `UbuntuBuild` ([LINUX.md](LINUX.md#ubuntubuild)). It
opens no window, starts no game and uses no network. The build has to be configured once with `tools\build.ps1`.

```powershell
.\tools\test.ps1 -Group Release020Final    # everything version 0.2.0 owes
.\tools\test.ps1 -Issue 7                  # the tests of a GitHub issue; -Issue 3,5 takes several
.\tools\test.ps1 -Group SaveData -Filter image -Platform Linux
.\tools\test.ps1 -Group SaveData -List     # only names them
.\tools\test.ps1 -Group PackageIntegrity   # packages, manifest, release notes, updater and parity
```

## Runs go on from each other

A run first looks through the earlier ones, whatever they were asked for, and runs only what is still open:

| Newest result of a test on that platform | This run |
| --- | --- |
| PASS, PARTIAL or SKIPPED, and nothing it is made of changed | kept, with the name of its run |
| PASS, PARTIAL or SKIPPED, and something changed (OUTDATED) | runs again, and the log names the file |
| FAIL, CRASH or TIMEOUT | runs again; an older PASS never counts in its place |
| INTERRUPTED, BLOCKED or NOT RUN | looked for in older runs; without an ended result there it runs |

So the same command goes on after Ctrl+C, a closed terminal, a restart of the computer or a build that failed. A result of
one group counts in every other group, `-Issue`, `-Filter` and `-All`; a result of only some scenarios counts for those
scenarios; a result of Windows never counts for Linux. `-Force` runs the chosen tests whatever is known about them; it
keeps the limits, cleans nothing and builds only what changed. `-Failed` is accepted and changes nothing.

After an hour nothing more starts. What is left is named, with what it was waiting for, the run is PARTIAL, and the same
command goes on. Each part of a build that finished stays built.

### What makes a result old

Contents are compared by SHA-256, or by size and time with runs that kept no SHA-256 (run_102 and earlier).

| Changed | Runs again |
| --- | --- |
| a source or header | the programs Ninja's own dependency records and the linked objects say are made of it |
| `CMakeLists.txt` | the programs whose compile or link commands changed |
| a document or script | the tests that read it by name, and the script tests it belongs to |
| the runner (`tools\test.ps1`, `tools\_*`) | the runner's own tests |
| the compiler on Windows, or a folder a `TSR_TEST_*` variable names | the programs, or the tests that read that folder |
| anything that cannot be placed | every test that could depend on it |

Windows and Linux are looked at apart, each with its own build. The version of the Linux compiler is not looked at: use
`-Force` after changing it. `tools\reviewed-changes.json` can say which tests a change concerns since a given run; it
holds only for the SHA-256 it names, so one more edit of the file and the general rules apply again.

## What a run takes of the computer

The limits are always on, for every group and option, and count Windows and UbuntuBuild together. Nothing has to be
closed and no amount of memory has to be free to start: a run takes what there is room for, looks again every two
seconds, and needs no option for it. The numbers are in `tools\_resources.ps1`.

| Memory available | Compilers | Tests at once | Budget of the run, at most |
| --- | --- | --- | --- |
| 24 GB or more | 4 | 2, one of them heavy | 12 GB |
| 16 to 24 GB | 3 | 2 light, or 1 heavy | 8 GB |
| 10 to 16 GB | 2 | 1 | 6 GB |
| 6 to 10 GB | 1 | 1 | 3 GB |
| under 6 GB | 1 | 1 | 1.5 GB |

Available is what Windows has free, or what can still be committed if that is less, plus what the run itself already
holds. The budget also leaves a fifth of it, and at least 1 GB, to everything else. Less memory counts at once; more
counts one line of the table at a time, once it has stayed 1 GB past that line for twenty seconds.

What runs is not ended because the line changed: the new figures hold for what starts next. Only when Windows is nearly
out of memory (under 384 MB free or 768 MB left to commit) is the youngest program or build ended, and it runs again. A
build goes eight targets at a time, so the compilers can change between parts, and one that ran out of memory goes on
with fewer compilers or more memory instead of being taken for broken.

Each program is held to a limit of its own out of the budget, and what is running cannot add up to more than the budget.
Before it starts, it needs what it took when it last ran (2 GB for a heavy one never measured, 768 MB for a light one). A
build needs 1.75 GB with one compiler. When the first thing in the queue does not fit, whatever else fits runs.

What fits no line of the table runs by itself and can have everything but the margin. A heavy program nobody has measured
always starts like that, so its first measure is of it alone. With 8 GB available that is 6.1 GB for one program, with
15 GB it is the 8 GB a heavy one may have. Only when that is not enough does the run wait; it says for how much and goes
on by itself, and Ctrl+C is safe then.

A measure above 2 GB holds only for the very file it was taken of: once the program is built anew it counts as never
measured. A program that reached its limit runs again at once if there is more to give, at most three times in a run;
otherwise it waits for a quarter more than it had, and the next run does not try it with less either.

| Limit | How |
| --- | --- |
| Compilers and builds | enforced: one build at a time, on one platform, with `-j` from the table |
| Processors, 25 % of all | enforced by a job object on Windows and a control group on Linux; while both work, each has half |
| Memory of one program or build | enforced: its own job object or control group, also over what it starts |
| Memory of the run, 12 GB at most | enforced by the scheduler giving out limits that add up to the budget, over both systems; the job object of Windows is a second limit of 12 GB |
| UbuntuBuild's free memory | watched: 1 GB stays free there, whatever the budget says |
| Priority | enforced: below normal; `nice` and `ionice` on Linux |

Watched only, not held to a limit: the runner's own two PowerShell processes (256 MB of the budget is set aside for
them), `wsl.exe`, what WSL keeps as file cache, and the commands that a script test or the reading of earlier runs start
in UbuntuBuild by themselves. Where Linux has no control groups, processor affinity and priority take the place of the
processor limit, UbuntuBuild stays at half the processors, and a program is ended when it is seen over its memory limit;
the log says so. Nothing of the system, of `.wslconfig` or of other programs is changed, and no administrator is needed.

Everything a run starts ends with it, also what a test left behind.

For each test the log has what it took: memory available before and after, the most committed at once by all its
processes and by one, processor time and the most of all processors, processes started and left behind, and, for a heavy
one, the scenario in which its memory grew most. From UbuntuBuild come the most memory in use, the processor time and
that scenario.

## Results

| State | Means |
| --- | --- |
| PASS | every check the test owes was made and held |
| FAIL, CRASH, TIMEOUT | a check or the build failed; the process crashed; no end within `-TimeoutSeconds` (900) |
| PARTIAL, SKIPPED | some checks, or all, could not be made here |
| BLOCKED | a tool or the platform is missing, or a critical first check failed |
| INTERRUPTED, NOT RUN | the run ended first |

The exit code is 0 when everything passed, now or in the run it is kept from, 1 when something failed and 3 when something
could not run or is left. A few quick checks go before the rest of any run that has them to do.

Each run has a folder `build\logs\validation\run_NNN`. The last line on the terminal is the path of its `validation.log`,
which has everything: what was kept and why the rest ran, all output, the use of processors and memory every half a
minute, and for the whole version the matrix of features, builds and platforms.

| File | Holds |
| --- | --- |
| `validation.log` | the whole run; personal paths, names and credentials are taken out |
| `summary.txt`, `summary.json`, `suites\` | the results, and the output of each test alone |
| `results.jsonl` | one line for each test that ended, on the disk before the next one starts |
| `sources.txt`, `recipes.txt`, `inputs.txt` | what the results were made of |

`build\test-history` has the times and the memory of earlier runs, for the ETA and the order. A damaged file there or in a
run costs only what it held. Deleting `build\logs\validation` makes the next run start from nothing.

`tools\test.ps1 -Group TestRunner` tests all of this on made-up checkouts, without building the port.
