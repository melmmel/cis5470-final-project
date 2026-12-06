#!/usr/bin/env bash
# Usage: bash run_benchmarks.sh [--mem2reg] [benchmark directory]
#   --mem2reg   run LLVM's mem2reg pass on the IR before both analyses
# Settings (environment variables, with defaults):
#   CLANG     clang-19
#   OPT       opt-19   (only used with --mem2reg)
#   ANDERSEN  ../andersen-analysis/target/debug/andersen-analysis
#   ANALYSIS  ./build/double-free
set -u
here="$(cd "$(dirname "$0")" && pwd)"
mem2reg=no
if [ "${1:-}" = "--mem2reg" ]; then
    mem2reg=yes
    shift
fi
dir="${1:-$here/../prelim-benchmarks/double_free}"
CLANG="${CLANG:-clang-19}"
OPT="${OPT:-opt-19}"
ANDERSEN="${ANDERSEN:-$here/../andersen-analysis/target/debug/andersen-analysis}"
ANALYSIS="${ANALYSIS:-$here/build/double-free}"
if [ "$mem2reg" = yes ]; then out="$here/bench-out/mem2reg"; else out="$here/bench-out"; fi
mkdir -p "$out"

make_ir() {
    if [ "$mem2reg" = yes ]; then
        "$CLANG" -S -emit-llvm -O0 -g -fno-discard-value-names -Xclang -disable-O0-optnone \
                 "$1" -o "$out/$2.O0.ll" \
        && "$OPT" -S -passes=mem2reg "$out/$2.O0.ll" -o "$out/$2.ll"
    else
        "$CLANG" -S -emit-llvm -O0 -g -fno-discard-value-names "$1" -o "$out/$2.ll"
    fi
}

tp=0; fp=0; fn=0; tn=0; err=0
echo "IR: $([ "$mem2reg" = yes ] && echo "-O0 + mem2reg" || echo "-O0")"
printf '%-32s %-7s %-9s %s\n' benchmark truth reported result
for src in "$dir"/*.c; do
    name=$(basename "$src" .c)
    truth=$(grep -m1 -o 'EXPECT: [A-Z_]*' "$src" | cut -d' ' -f2)

    if ! make_ir "$src" "$name" 2>"$out/$name.err" \
       || ! "$ANDERSEN" "$out/$name.ll" json "$out/$name.pts.json" >/dev/null 2>>"$out/$name.err"; then
        printf '%-32s %-7s %-9s %s\n' "$name" "$truth" - "ERROR (see $out/$name.err)"
        err=$((err+1)); continue
    fi
    "$ANALYSIS" "$out/$name.ll" "$out/$name.pts.json" > "$out/$name.report" 2>>"$out/$name.err"
    case $? in
        0) reported=no ;;
        1) reported=yes ;;
        *) printf '%-32s %-7s %-9s %s\n' "$name" "$truth" - "ERROR (see $out/$name.err)"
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
