#!/bin/sh
set -eu

if [ "$#" -ne 1 ]; then
    echo "Usage: $0 SDKCONFIG" >&2
    exit 2
fi

config=$1
[ -f "$config" ] || exit 0

enable_option()
{
    option=$1
    if grep -q "^# $option is not set$" "$config"; then
        sed -i.bak "s/^# $option is not set$/$option=y/" "$config"
        rm -f "$config.bak"
    elif ! grep -q "^$option=y$" "$config"; then
        printf '\n%s=y\n' "$option" >> "$config"
    fi
}

# Existing ignored profile configurations predate the production typography
# defaults. Keep incremental builds aligned with clean builds.
enable_option CONFIG_LV_FONT_MONTSERRAT_40
enable_option CONFIG_LV_FONT_MONTSERRAT_48
