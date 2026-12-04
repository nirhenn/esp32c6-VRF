#!/bin/sh
set -eu

PROJECT_ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
IDF_PATH="$PROJECT_ROOT/.toolchains/esp-idf-v5.5.6"
IDF_TOOLS_PATH="$PROJECT_ROOT/.espressif"

if [ ! -f "$IDF_PATH/export.sh" ]; then
    echo "ESP-IDF v5.5.6 is not installed at $IDF_PATH" >&2
    exit 1
fi

export IDF_PATH IDF_TOOLS_PATH
. "$IDF_PATH/export.sh" >/dev/null

cd "$PROJECT_ROOT"
exec idf.py "$@"
