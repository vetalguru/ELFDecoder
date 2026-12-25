#!/usr/bin/env bash
# Runs all fuzzers side by side, each for the given time.
#
# Usage: tools/fuzz.sh <build directory> <seconds>
set -euo pipefail
build="$(realpath "$1")"
seconds="$2"
cd "$(dirname "$0")/.."
corpus="$(mktemp -d)"
trap 'rm -rf "$corpus"' EXIT

pids=()
for fuzzer in "$build"/fuzz/fuzz_*; do
    [[ -f "$fuzzer" && -x "$fuzzer" ]] || continue
    name="$(basename "$fuzzer")"
    mkdir "$corpus/$name"
    if [[ "$name" == fuzz_content ]]; then
        cp tests/data/*.so tests/data/*.o "$corpus/$name"
        ar rc "$corpus/$name/library.a" tests/data/x86_64.o tests/data/arm.so
    elif [[ "$name" == fuzz_unpack ]]; then
        # In front are the format, 0 or 1, and a size of 20000 bytes.
        for file in tests/data/packed/*.zlib; do
            { printf '\x00\x4e\x20' && cat "$file"; } >"$corpus/$name/$(basename "$file")"
        done
        for file in tests/data/packed/*.zst; do
            { printf '\x01\x4e\x20' && cat "$file"; } >"$corpus/$name/$(basename "$file")"
        done
    fi
    "$fuzzer" -max_total_time="$seconds" -max_len=16384 -timeout=5 -rss_limit_mb=2048 -print_final_stats=1 \
        -artifact_prefix="$name-" "$corpus/$name" >"$corpus/$name.log" 2>&1 &
    pids+=("$!:$name")
done

status=0
for entry in "${pids[@]}"; do
    name="${entry#*:}"
    if wait "${entry%%:*}"; then
        echo "$name: ok, $(grep -oP 'number_of_executed_units: \K\d+' "$corpus/$name.log") runs"
    else
        echo "$name: FAILED"
        tail -n 60 "$corpus/$name.log"
        status=1
    fi
done
exit "$status"
