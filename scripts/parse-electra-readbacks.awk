# Read one attended run on stdin. Emit only aggregate readback counts.
# Every sample must have its own ordered set of HTTP timing records.
function field(key,   i) {
    for (i = 1; i <= NF; ++i)
        if (index($i, key "=") == 1) return substr($i, length(key) + 2)
    return ""
}
/ELECTRA_BENCHMARK_SAMPLE / {
    if (remaining || field("readbacks") !~ /^[1-4]$/ || field("writes") != "1") bad = 1
    step = field("step")
    remaining = field("readbacks") + 0
    ++counts[remaining]
    ++samples
    next_index = 1
}
/ELECTRA_BENCHMARK_HTTP / && field("request") ~ /^readback_/ {
    if (!remaining || field("step") != step || field("request") != "readback_" next_index ||
        field("attempted") != "yes" || field("total_ms") !~ /^[0-9]+$/) bad = 1
    ++next_index
    --remaining
}
END {
    if (bad || remaining || !samples) exit 1
    printf "readbacks_1=%d readbacks_2=%d readbacks_3=%d readbacks_4=%d\n", counts[1], counts[2], counts[3], counts[4]
}
