#!/bin/sh
set -eu

PROJECT_ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
IDF_PATH="$PROJECT_ROOT/.toolchains/esp-idf-v5.5.6"
IDF_TOOLS_PATH="$PROJECT_ROOT/.espressif"

if [ ! -d "$IDF_PATH/.git" ]; then
    mkdir -p "$PROJECT_ROOT/.toolchains"
    git clone --recursive --branch v5.5.6 --depth 1 \
        https://github.com/espressif/esp-idf.git "$IDF_PATH"
fi

export IDF_TOOLS_PATH
"$IDF_PATH/install.sh" esp32c6

echo "ESP-IDF v5.5.6 development environment is ready."
echo "Run project commands through: $PROJECT_ROOT/scripts/idf.sh"
