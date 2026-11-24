#!/usr/bin/env bash
# Usage: bash run_benchmarks.sh [benchmark directory]
# Settings (environment variables, with defaults):
#   CLANG     clang-19
#   ANDERSEN  ../andersen-analysis/target/debug/andersen-analysis
#   ANALYSIS  ./build/double-free
set -u
here="$(cd "$(dirname "$0")" && pwd)"
dir="${1:-$here/../prelim-benchmarks/double_free}"
CLANG="${CLANG:-clang-19}"
ANDERSEN="${ANDERSEN:-$here/../andersen-analysis/target/debug/andersen-analysis}"
ANALYSIS="${ANALYSIS:-$here/build/double-free}"
out="$here/bench-out"
mkdir -p "$out"

tp=0; fp=0; fn=0; tn=0; err=0
printf '%-32s %-7s %-9s %s\n' benchmark truth reported result
for src in "$dir"/*.c; do
    name=$(basename "$src" .c)
    truth=$(grep -m1 -o 'EXPECT: [A-Z_]*' "$src" | cut -d' ' -f2)

    if ! "$CLANG" -S -emit-llvm -O0 -g -fno-discard-value-names "$src" -o "$out/$name.ll" 2>"$out/$name.err" \
       || ! "$ANDERSEN" "$out/$name.ll" --json "$out/$name.pts.json" >/dev/null 2>>"$out/$name.err"; then
        printf '%-32s %-7s %-9s %s\n' "$name" "$truth" - "ERROR (see bench-out/$name.err)"
        err=$((err+1)); continue
    fi
    "$ANALYSIS" "$out/$name.ll" "$out/$name.pts.json" > "$out/$name.report" 2>>"$out/$name.err"
    case $? in
        0) reported=no ;;
        1) reported=yes ;;
        *) printf '%-32s %-7s %-9s %s\n' "$name" "$truth" - "ERROR (see bench-out/$name.err)"
           err=$((err+1)); continue ;;
    esac

    case "$truth/$reported" in
        BUG/yes)    result="true positive";  tp=$((tp+1)) ;;
        BUG/no)     result="FALSE NEGATIVE"; fn=$((fn+1)) ;;
        NO_BUG/yes) result="FALSE POSITIVE"; fp=$((fp+1)) ;;
        NO_BUG/no)  result="true negative";  tn=$((tn+1)) ;;
    esac
    printf '%-32s %-7s %-9s %s\n' "$name" "$truth" "$reported" "$result"
done

echo
echo "TP=$tp FP=$fp FN=$fn TN=$tn errors=$err"
awk -v tp=$tp -v fp=$fp -v fn=$fn 'BEGIN {
    if (tp+fp) printf "precision = %d/%d = %.2f\n", tp, tp+fp, tp/(tp+fp);
    if (tp+fn) printf "recall    = %d/%d = %.2f\n", tp, tp+fn, tp/(tp+fn) }'
echo "reports and intermediate files: $out"
