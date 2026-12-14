#!/bin/bash
# Grep gate: flags synchronous GitRunner::isGitInstalled() calls in UI code.
#
# Usage: grep_gate_sync_gitrunner.sh <file> [<file> ...]
#
# Exit status: 0 = no synchronous call found (pass), 1 = regression found.
#
# Heuristics:
#  * test files (*test*) are excluded by the caller
#  * full-line C++ comments are excluded (comments mentioning isGitInstalled
#    are allowed)
#  * calls at function-body top level (entering depth == 1) block the GUI
#    thread and fail the gate
#  * a call on a line that opens and closes its own brace pair (a
#    runBackground lambda like `[] { return isGitInstalled(); }`) is
#    dispatched off the GUI thread and passes
#  * calls already inside a lambda/block (depth >= 2) pass
#  * GitRunner.cpp (core) is intentionally out of scope: this gate watches UI
#    classes only (see check_sync_gitrunner.sh)
set -euo pipefail

awk '
    {
        line = $0
        sub(/\/\/.*/, "", line)          # strip line comments
        before = depth
        tmp = line; opens = gsub(/\{/, "{", tmp)
        tmp = line; closes = gsub(/\}/, "}", tmp)
        for (i = 1; i <= length(line); i++) {
            c = substr(line, i, 1)
            if (c == "{") depth++
            else if (c == "}") depth--
        }
        if (line ~ /isGitInstalled\(/) {
            if (before >= 2) next                                    # inside a lambda/block: async
            if (before == 1 && opens > 0 && opens == closes) next    # self-contained lambda line: async
            print FILENAME ":" FNR ": " $0
            failures++
        }
    }
    END { exit failures ? 1 : 0 }
' "$@"
