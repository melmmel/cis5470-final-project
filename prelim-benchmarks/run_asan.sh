#!/usr/bin/env bash
# Ground truth check: compile each benchmark with AddressSanitizer, run it, and
# compare "did ASan report a double free?" with the EXPECT line in the file.
# Usage: ./run_asan.sh [directory]   (default: double_free)
# Uses $CC as the compiler if set (for example CC=clang-19), otherwise clang.
set -u
dir="${1:-double_free}"
out=$(mktemp -d)
pass=0; fail=0
for src in "$dir"/*.c; do
    name=$(basename "$src" .c)
    expect=$(grep -m1 -o 'EXPECT: [A-Z_]*' "$src" | cut -d' ' -f2)
    "${CC:-clang}" -g -O0 -fsanitize=address "$src" -o "$out/$name" 2>"$out/$name.cc.log" || {
        echo "COMPILE-ERROR $name"; fail=$((fail+1)); continue; }
    ASAN_OPTIONS=detect_leaks=0 "$out/$name" >/dev/null 2>"$out/$name.log"
    if grep -q "attempting double-free" "$out/$name.log"; then got=BUG; else got=NO_BUG; fi
    if [ "$got" = "$expect" ]; then status=OK; pass=$((pass+1)); else status=MISMATCH; fail=$((fail+1)); fi
    printf '%-9s %-32s expected=%-7s asan=%s\n' "$status" "$name" "$expect" "$got"
done
echo "$pass ok, $fail mismatched"
rm -rf "$out"
