#!/usr/bin/env bash
# Usage: bash run_juliet.sh [--cwe 415|401|562] [--supported] [--csa] [--keep]
#   --cwe N       which Juliet test cases to run (default 415):
#                   415  double free   our double-free analysis (dataflow + pointer analysis)
#                   401  memory leak   andersen-analysis mem_leak (pointer analysis only)
#                   562  stack escape  andersen-analysis stack_escape (pointer analysis only)
#   --supported   only the test cases whose bug uses features our checker models:
#                   415  flow variants 01-18, 31, 32, 34 (both frees in one function;
#                        drops 21, 22, 41-68, where the second free is in another function)
#                   401  test cases that allocate with malloc (drops calloc, realloc,
#                        strdup and malloc_realloc, whose allocators are not modeled)
#                   562  no filter
#   --csa         also run Clang Static Analyzer on the same builds, scored by the
#                 warning that matches the CWE:
#                   415  "Attempt to free released memory"
#                   401  "Potential leak of memory" / "Potential memory leak"
#                   562  StackAddressEscape warnings
#   --keep        keep the intermediate files (IR, points-to JSON, reports, CSA
#                 output) and print where they are; by default they are deleted
#
# Only the C test cases (.c files) are used. Each test case is built twice: bad
# code only (-DOMITGOOD) and good code only (-DOMITBAD). A report on the bad
# build is a true positive (else a false negative); a report on the good build
# is a false positive (else a true negative). The IR is compiled at -O0 and then
# cleaned up with LLVM's mem2reg pass. Analysis time is measured per build and
# per tool, without compiling (for our tools it includes the pointer analysis).
#
# Output: one file, ../results/juliet-CWE<N>[-supported].txt, with the totals,
# a per-variant table, and every false positive and false negative.
#
# Settings (environment variables, with defaults):
#   JULIET     ./juliet/C            (run fetch_juliet.sh first)
#   CLANG      clang-19
#   OPT        opt-19
#   LLVM_LINK  llvm-link-19
#   ANDERSEN   ../andersen-analysis/target/debug/andersen-analysis
#   ANALYSIS   ../double-free/build/double-free
set -u
here="$(cd "$(dirname "$0")" && pwd)"
cwe=415; supported=no; csa=no; keep=no
while [ $# -gt 0 ]; do
    case "$1" in
        --cwe)       cwe="${2:-}"; shift ;;
        --supported) supported=yes ;;
        --csa)       csa=yes ;;
        --keep)      keep=yes ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done
case "$cwe" in
    415) dirname=CWE415_Double_Free;                      tool=double-free ;;
    401) dirname=CWE401_Memory_Leak;                      tool=mem-leak ;;
    562) dirname=CWE562_Return_of_Stack_Variable_Address; tool=stack-escape ;;
    *) echo "--cwe must be 415, 401 or 562" >&2; exit 2 ;;
esac
JULIET="${JULIET:-$here/juliet/C}"
CLANG="${CLANG:-clang-19}"
OPT="${OPT:-opt-19}"
LLVM_LINK="${LLVM_LINK:-llvm-link-19}"
ANDERSEN="${ANDERSEN:-$here/../andersen-analysis/target/debug/andersen-analysis}"
ANALYSIS="${ANALYSIS:-$here/../double-free/build/double-free}"
tests="$JULIET/testcases/$dirname"
support="$JULIET/testcasesupport"
if [ ! -d "$tests" ]; then
    echo "Juliet test cases not found at $tests (run fetch_juliet.sh first)" >&2; exit 2
fi

mkdir -p "$here/../results"
result="$(cd "$here/.." && pwd)/results/juliet-CWE$cwe$([ "$supported" = yes ] && echo -supported).txt"
work=$(mktemp -d)                       # intermediate files
csv="$work/results.csv"
echo "case,variant,build,tool,reported,seconds" > "$csv"

# One file to compile to IR: $1 source, $2 -D flag, $3 output .ll
compile() {
    "$CLANG" -S -emit-llvm -O0 -g -fno-discard-value-names -Xclang -disable-O0-optnone \
             -I "$support" "$2" "$1" -o "$3.O0.ll" \
    && "$OPT" -S -passes=mem2reg "$3.O0.ll" -o "$3"
}

now() { date +%s.%N; }
elapsed() { awk -v a="$1" -v b="$(now)" 'BEGIN { printf "%.3f", b - a }'; }

# Runs our checker on $base.ll; prints yes, no or error.
run_ours() {
    local r="$base.$tool.report"
    case "$tool" in
        double-free)
            "$ANDERSEN" "$base.ll" json "$base.pts.json" >/dev/null 2>>"$base.err" || { echo error; return; }
            "$ANALYSIS" "$base.ll" "$base.pts.json" > "$r" 2>>"$base.err"
            case $? in 0) echo no ;; 1) echo yes ;; *) echo error ;; esac ;;
        mem-leak)
            "$ANDERSEN" "$base.ll" mem_leak > "$r" 2>>"$base.err" || { echo error; return; }
            grep -q "^WARNING!" "$r" && echo yes || echo no ;;
        stack-escape)
            "$ANDERSEN" "$base.ll" stack_escape > "$r" 2>>"$base.err" || { echo error; return; }
            grep -q "^Warning!" "$r" && echo yes || echo no ;;
    esac
}

case "$cwe" in
    415) csa_checker=unix.Malloc
         csa_pattern="Attempt to free released memory" ;;
    401) csa_checker=unix.Malloc
         csa_pattern="Potential leak of memory|Potential memory leak" ;;
    562) csa_checker=core.StackAddressEscape
         csa_pattern="\[core.StackAddressEscape\]" ;;
esac

# A test case is one .c file (..._01.c) or several (..._51a.c, ..._51b.c).
cases=$(find "$tests" -name "${dirname}__*.c" | sed -E 's/[a-e]?\.c$//' | sort -u)
if [ "$supported" = yes ]; then
    case "$cwe" in
        415) cases=$(echo "$cases" | grep -E '_(0[1-9]|1[0-8]|31|32|34)$') ;;
        401) cases=$(echo "$cases" | grep -E '__[A-Za-z0-9_]+_malloc_[0-9]+$' | grep -v malloc_realloc) ;;
    esac
fi
total=$(echo "$cases" | wc -l)
echo "CWE-$cwe$([ "$supported" = yes ] && echo " (supported cases only)"), $total test cases, IR: -O0 + mem2reg"
echo "running... (intermediate files in $work)"

for c in $cases; do
    name=$(basename "$c")                                   # CWE415_Double_Free__malloc_free_char_51
    variant=$(echo "$name" | sed -E 's/.*_([0-9]+)$/\1/')   # 51
    files=$(ls "$c".c "$c"[a-e].c 2>/dev/null)
    for build in bad good; do
        if [ "$build" = bad ]; then flag=-DOMITGOOD; else flag=-DOMITBAD; fi
        base="$work/$name.$build"
        lls=""; ok=yes
        for f in $files; do
            ll="$work/$(basename "$f" .c).$build.ll"
            compile "$f" "$flag" "$ll" 2>>"$base.err" || ok=no
            lls="$lls $ll"
        done
        if [ "$ok" = yes ] && [ "$(echo $lls | wc -w)" -gt 1 ]; then
            "$LLVM_LINK" -S $lls -o "$base.ll" 2>>"$base.err" || ok=no
        elif [ "$ok" = yes ] && [ "$(echo $lls)" != "$base.ll" ]; then
            cp $lls "$base.ll"
        fi

        start=$(now)
        if [ "$ok" = yes ]; then reported=$(run_ours); else reported=error; fi
        echo "$name,$variant,$build,$tool,$reported,$(elapsed "$start")" >> "$csv"

        if [ "$csa" = yes ]; then
            start=$(now)
            for f in $files; do       # CSA works on source files, one at a time
                "$CLANG" --analyze -Xanalyzer -analyzer-checker="$csa_checker" \
                         -Wno-return-stack-address -I "$support" "$flag" \
                         "$f" -o /dev/null 2>>"$base.csa"
            done
            secs=$(elapsed "$start")
            if grep -qE "$csa_pattern" "$base.csa" 2>/dev/null
            then reported=yes; else reported=no; fi
            echo "$name,$variant,$build,csa,$reported,$secs" >> "$csv"
        fi
    done
done

tools="$tool"; [ "$csa" = yes ] && tools="$tool csa"

summary() {   # $1 tool
    awk -F, -v tool="$1" '$4 == tool {
        n++; secs += $6; if ($6 > max) max = $6
        if ($5 == "error") err++
        else if ($3 == "bad"  && $5 == "yes") tp++
        else if ($3 == "bad"  && $5 == "no")  fn++
        else if ($3 == "good" && $5 == "yes") fp++
        else if ($3 == "good" && $5 == "no")  tn++
    } END {
        printf "%-13s TP=%d FP=%d FN=%d TN=%d errors=%d", tool, tp, fp, fn, tn, err
        printf "  precision=%s", (tp+fp) ? sprintf("%.2f", tp/(tp+fp)) : "n/a"
        printf "  recall=%s",    (tp+fn) ? sprintf("%.2f", tp/(tp+fn)) : "n/a"
        if (n) printf "  time: mean %.3fs, max %.3fs per build", secs/n, max
        printf "\n"
    }' "$csv"
}

{
    echo "CWE-$cwe$([ "$supported" = yes ] && echo " (supported cases only)"), $total test cases, IR: -O0 + mem2reg"
    echo
    for t in $tools; do summary "$t"; done
    echo
    echo "per flow variant: bad builds reported / good builds reported (out of the cases in that variant)"
    printf '%-8s' variant; for t in $tools; do printf '  %-24s' "$t"; done; echo
    for v in $(cut -d, -f2 "$csv" | tail -n +2 | sort -u); do
        printf '%-8s' "$v"
        for t in $tools; do
            n=$(grep -c ",$v,bad,$t," "$csv")
            b=$(grep -c ",$v,bad,$t,yes," "$csv"); g=$(grep -c ",$v,good,$t,yes," "$csv")
            printf '  %-24s' "bad $b/$n  good $g/$n"
        done
        echo
    done
    echo
    echo "wrong results (FN = bug not reported in the bad build, FP = report in the good build):"
    awk -F, 'NR > 1 {
        if ($3 == "bad"  && $5 == "no")    print "FN     " $4 "\t" $1
        if ($3 == "good" && $5 == "yes")   print "FP     " $4 "\t" $1
        if ($5 == "error")                 print "ERROR  " $4 "\t" $1 " (" $3 ")"
    }' "$csv" | sort
} > "$result"

cat "$result"
echo
echo "saved to $result"
if [ "$keep" = yes ]; then echo "intermediate files kept in $work"; else rm -rf "$work"; fi
