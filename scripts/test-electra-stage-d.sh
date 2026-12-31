#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
mkdir -p build/stage-d
export UBSAN_OPTIONS=halt_on_error=1
check_records() {
    awk -v n="$1" 'BEGIN {
        print "ELECTRA_BENCHMARK_SAMPLE step=test readbacks=4 writes=1"
        for (i=1; i<=n; ++i)
            print "ELECTRA_BENCHMARK_HTTP step=test request=readback_" i " attempted=yes total_ms=7"
    }' | awk -f scripts/parse-electra-readbacks.awk
}
check_records 4
if check_records 3; then exit 1; fi
for mode in strict sanitized; do
    set -- -std=c++17 -Wall -Wextra -Werror -Icomponents/electra_cloud/include
    if [ "$mode" = sanitized ]; then
        set -- "$@" -fsanitize=address,undefined -fno-omit-frame-pointer
    fi
    for name in http_transport benchmark confirmation; do
        binary="build/stage-d/$name-$mode"
        source="components/electra_cloud/$name.cpp"
        if [ "$name" = confirmation ]; then
            "${CXX:-c++}" "$@" tests/host/test_electra_confirmation.cpp -o "$binary"
        else
            "${CXX:-c++}" "$@" "tests/host/test_electra_$name.cpp" "$source" -o "$binary"
        fi
        "$binary"
    done
done
