#!/bin/sh
set -eu

PROJECT_ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
IDF_PATH="$PROJECT_ROOT/.toolchains/esp-idf-v5.5.6"
IDF_TOOLS_PATH="$PROJECT_ROOT/.espressif"
ESP_MATTER_PATH="$PROJECT_ROOT/.toolchains/esp-matter-v1.5"
HOMEKIT_PATH="$PROJECT_ROOT/.toolchains/esp-homekit-sdk"
ESP_MATTER_REV="83f476dc583fb2be89a4b278479f71dfa6caab27"
CHIP_REV="9c2a63634e880b92e29b25a49543b70a4baf1572"
HOMEKIT_REV="3b1229f99476cb720f4117a9fd733bb29b0560ab"

if [ ! -d "$IDF_PATH/.git" ]; then
    mkdir -p "$PROJECT_ROOT/.toolchains"
    git clone --recursive --branch v5.5.6 --depth 1 \
        https://github.com/espressif/esp-idf.git "$IDF_PATH"
fi

export IDF_TOOLS_PATH
"$IDF_PATH/install.sh" esp32c6

if [ ! -d "$ESP_MATTER_PATH/.git" ]; then
    git clone --branch release/v1.5 --single-branch \
        https://github.com/espressif/esp-matter.git "$ESP_MATTER_PATH"
    git -C "$ESP_MATTER_PATH" checkout --detach "$ESP_MATTER_REV"
elif [ "$(git -C "$ESP_MATTER_PATH" rev-parse HEAD)" != "$ESP_MATTER_REV" ]; then
    echo "Unexpected ESP-Matter revision in $ESP_MATTER_PATH" >&2
    echo "Move that directory aside and rerun this installer." >&2
    exit 1
fi

python3 "$ESP_MATTER_PATH/scripts/checkout_submodules.py" \
    --platform esp32 --shallow --deinit-unmatched --force --recursive --jobs 8
if [ "$(git -C "$ESP_MATTER_PATH/connectedhomeip/connectedhomeip" rev-parse HEAD)" != "$CHIP_REV" ]; then
    echo "Unexpected Connected Home over IP revision" >&2
    exit 1
fi
"$ESP_MATTER_PATH/install.sh" --no-host-tool

if [ ! -d "$HOMEKIT_PATH/.git" ]; then
    git clone https://github.com/espressif/esp-homekit-sdk.git "$HOMEKIT_PATH"
    git -C "$HOMEKIT_PATH" checkout --detach "$HOMEKIT_REV"
elif [ "$(git -C "$HOMEKIT_PATH" rev-parse HEAD)" != "$HOMEKIT_REV" ]; then
    echo "Unexpected ESP HomeKit SDK revision in $HOMEKIT_PATH" >&2
    echo "Move that directory aside and rerun this installer." >&2
    exit 1
fi

echo "ESP-IDF, ESP-Matter, and ESP HomeKit development environments are ready."
echo "Run project commands through: $PROJECT_ROOT/scripts/idf.sh"
