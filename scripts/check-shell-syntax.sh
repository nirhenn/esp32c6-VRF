#!/bin/sh
set -eu

project_root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)

for script in "$project_root"/scripts/*.sh; do
    shebang=$(sed -n '1p' "$script")
    case "$shebang" in
        *bash*) bash -n "$script" ;;
        *) sh -n "$script" ;;
    esac
done

echo "Shell syntax checks passed"
