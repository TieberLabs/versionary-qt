#!/bin/bash
# Runs the synchronous-GitRunner grep gate over a directory of UI sources.
#
# Usage: check_sync_gitrunner.sh <dir>
set -euo pipefail

dir="${1:?usage: check_sync_gitrunner.sh <dir>}"
script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

mapfile -t files < <(find "$dir" -type f \( -name '*.cpp' -o -name '*.h' \) ! -name '*test*')
if (( ${#files[@]} == 0 )); then
    echo "no UI source files found under $dir"
    exit 0
fi

"${script_dir}/grep_gate_sync_gitrunner.sh" "${files[@]}"
