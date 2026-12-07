#!/bin/sh
# Measure one or more AVI fixtures. Generate fixtures separately to avoid
# including encoding work in playback measurements.
set -eu
if [ "$#" -eq 0 ]; then
    echo "Usage: $0 INPUT.avi [INPUT.avi ...]" >&2
    exit 2
fi
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
build_probe() {
    "${CXX:-c++}" -std=c++11 -O2 -Wall -Wextra -Werror \
        -I"$root/src" -I"$root/benchmark" "$@" \
        "$root/benchmark/phase_a.cpp" "$root/src/avi.cpp" \
        "$root/src/cinepak.cpp" "$root/src/palette_render.cpp" "$root/src/pcm_alaw.cpp"
}
build_probe -o "$build/timing"
build_probe -DCINEMA_CINEPAK_PROBE -o "$build/counting"
for fixture do
    echo "input=$fixture"
    sha256sum -- "$fixture"
    "$build/timing" "$fixture" > "$build/timing.txt"
    "$build/counting" "$fixture" > "$build/counting.txt"
    timing_checksum=$(sed -n 's/^indexed_checksum=//p' "$build/timing.txt")
    counting_checksum=$(sed -n 's/^indexed_checksum=//p' "$build/counting.txt")
    if [ "$timing_checksum" != "$counting_checksum" ]; then
        echo "Indexed output differs with instrumentation enabled" >&2
        exit 1
    fi
    cat "$build/timing.txt"
    sed -n '/^v1_blocks=/,$p' "$build/counting.txt"
done
