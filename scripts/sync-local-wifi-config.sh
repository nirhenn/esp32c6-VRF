#!/bin/sh
set -eu

if [ "$#" -ne 3 ]; then
    echo "Usage: $0 SOURCE_SDKCONFIG LOCAL_DEFAULTS TARGET_SDKCONFIG" >&2
    exit 2
fi

source_config=$1
local_defaults=$2
target_config=$3

clear_previous_import()
{
    if [ ! -f "$local_defaults" ]; then
        return
    fi
    rm -f -- "$local_defaults"
    if [ ! -f "$target_config" ]; then
        return
    fi
    umask 077
    clean_temp=$(mktemp "${target_config}.XXXXXX")
    trap 'rm -f "$clean_temp"' EXIT HUP INT TERM
    awk '
        $0 == "CONFIG_APP_RELEASE_BUILD=y" { next }
        $0 == "# CONFIG_APP_RELEASE_BUILD is not set" { next }
        /^CONFIG_APP_WIFI_DEV_SSID=/ { next }
        /^CONFIG_APP_WIFI_DEV_PASSWORD=/ { next }
        { print }
        END { print "CONFIG_APP_RELEASE_BUILD=y" }
    ' "$target_config" > "$clean_temp"
    mv "$clean_temp" "$target_config"
    trap - EXIT HUP INT TERM
    chmod 600 "$target_config"
}

# A deployable/release configuration must never inherit embedded credentials.
# The source and generated files are both ignored by Git.
if [ ! -f "$source_config" ] ||
   ! grep -Fxq '# CONFIG_APP_RELEASE_BUILD is not set' "$source_config"; then
    clear_previous_import
    exit 0
fi

ssid_line=$(grep -m 1 '^CONFIG_APP_WIFI_DEV_SSID=' "$source_config" || true)
password_line=$(grep -m 1 '^CONFIG_APP_WIFI_DEV_PASSWORD=' "$source_config" || true)
if [ -z "$ssid_line" ] || [ "$ssid_line" = 'CONFIG_APP_WIFI_DEV_SSID=""' ] ||
   [ -z "$password_line" ]; then
    clear_previous_import
    exit 0
fi

umask 077
mkdir -p "$(dirname "$local_defaults")"
defaults_temp=$(mktemp "${local_defaults}.XXXXXX")
trap 'rm -f "$defaults_temp"' EXIT HUP INT TERM
{
    echo '# Local development credentials copied from ignored sdkconfig.'
    echo '# CONFIG_APP_RELEASE_BUILD is not set'
    printf '%s\n' "$ssid_line"
    printf '%s\n' "$password_line"
} > "$defaults_temp"
mv "$defaults_temp" "$local_defaults"
trap - EXIT HUP INT TERM
chmod 600 "$local_defaults"

# sdkconfig defaults affect a clean profile build. Synchronize an existing
# generated profile config as well so changing local credentials takes effect
# on the next ordinary build without menuconfig or deleting the build tree.
if [ -f "$target_config" ]; then
    target_temp=$(mktemp "${target_config}.XXXXXX")
    trap 'rm -f "$target_temp"' EXIT HUP INT TERM
    awk '
        $0 == "CONFIG_APP_RELEASE_BUILD=y" { next }
        $0 == "# CONFIG_APP_RELEASE_BUILD is not set" { next }
        /^CONFIG_APP_WIFI_DEV_SSID=/ { next }
        /^CONFIG_APP_WIFI_DEV_PASSWORD=/ { next }
        { print }
    ' "$target_config" > "$target_temp"
    {
        echo '# CONFIG_APP_RELEASE_BUILD is not set'
        printf '%s\n' "$ssid_line"
        printf '%s\n' "$password_line"
    } >> "$target_temp"
    mv "$target_temp" "$target_config"
    trap - EXIT HUP INT TERM
    chmod 600 "$target_config"
fi
