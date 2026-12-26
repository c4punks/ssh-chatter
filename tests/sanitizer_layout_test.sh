#!/usr/bin/env bash
# Verify that switching sanitizer modes cannot reuse an incompatible object.
# Compile a tiny local fixture with the real project Makefile; no application
# server, third-party library builds or test execution are needed.
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cp "$root/Makefile" "$work/Makefile"
mkdir "$work/src"
cat > "$work/src/probe.c" <<'C'
int sanitizer_layout_probe(const int *value)
{
    return *value + 1;
}
C

build_dir() {
    make --no-print-directory -s -C "$work" SANITIZE="$1" PORTABLE="$2" \
        --eval='print-build-dir: ; @printf "%s\n" "$(BUILD_DIR)"' \
        print-build-dir
}

normal_dir=$(build_dir "" 0)
asan_dir=$(build_dir address,undefined 0)
tsan_dir=$(build_dir thread 0)
portable_asan_dir=$(build_dir address,undefined 1)

# All four modes must have their own object and unit-test output namespace.
for left in "$normal_dir" "$asan_dir" "$tsan_dir" "$portable_asan_dir"; do
    count=0
    for right in "$normal_dir" "$asan_dir" "$tsan_dir" "$portable_asan_dir"; do
        if [[ "$left" == "$right" ]]; then
            count=$((count + 1))
        fi
    done
    if [[ "$count" != 1 ]]; then
        echo "Build modes share directory: $left" >&2
        exit 1
    fi
done

asan_obj="$asan_dir/src/probe.o"
tsan_obj="$tsan_dir/src/probe.o"
make --no-print-directory -s -C "$work" SANITIZE=address,undefined PORTABLE=0 "$asan_obj"
make --no-print-directory -s -C "$work" SANITIZE=thread PORTABLE=0 "$tsan_obj"

# Inspect the actual GCC instrumentation after switching without a clean.
nm -u "$work/$asan_obj" > "$work/asan.symbols"
nm -u "$work/$tsan_obj" > "$work/tsan.symbols"
grep -q '__asan_' "$work/asan.symbols"
grep -q '__ubsan_' "$work/asan.symbols"
grep -q '__tsan_' "$work/tsan.symbols"
if grep -Eq '__asan_|__ubsan_' "$work/tsan.symbols"; then
    echo "TSan object unexpectedly contains ASan/UBSan instrumentation" >&2
    exit 1
fi
echo "Sanitizer build directories and object instrumentation are independent."
