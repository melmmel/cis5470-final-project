# Double-free benchmarks

| File | Truth | Expected |
|---|---|---|
| df01_straight_line | bug | + |
| df02_single_free | no bug | - |
| df03_both_branches_then_free | bug | + |
| df04_one_branch_then_free | bug | +? |
| df05_free_on_each_branch | no bug | - |
| df06_free_in_loop | bug | +? |
| df07_malloc_free_in_loop | no bug | - |
| df08_alias_copy | bug | + |
| df09_two_objects | no bug | - |
| df10_reused_variable | no bug | + |
| df11_field_in_heap_struct | bug | + |
| df12_free_in_callee | bug | - |
| df13_null_after_free | no bug | + |

## Ground truth

`run_asan.sh` compiles every program with AddressSanitizer, runs them, and checks
that ASan reports a double free exactly for the `BUG` programs:

```
./run_asan.sh
```

## Producing IR for the analysis

```
clang -S -emit-llvm -O0 -g -fno-discard-value-names double_free/df01_straight_line.c -o df01.ll
```
