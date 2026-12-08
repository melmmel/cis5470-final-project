# Temporal Memory Safety Using Pointer Analysis and Dataflow

## Team

- Mel Han: double-free dataflow analysis, Juliet evaluation pipeline
- Parth Sarkar: Andersen pointer analysis (+ablation), memory-leak and stack-escape checkers

## Dictionary

- CWE-401 = Memory leak
- CWE-415 = Double Free
- CWE-562 = Return of Stack Variable Address

## Repo layout

- `andersen-analysis/`: Andersen pointer analysis in Rust (in as a git submodule). Also contains the memory-leak and stack-escape checkers, the pointer-analysis ablation, and its test programs in `test_progs/`.
- `double-free/`: double-free dataflow analysis in C++ (uses LLVM API). Reads the LLVM IR and the points-to sets that `andersen-analysis` exports as JSON.
  - `src/main.cpp`: the whole analysis
  - `CMakeLists.txt`: build file
- `juliet-eval/`: evaluation on the NIST Juliet 1.3 test suite, with Clang Static Analyzer (CSA) as a baseline.
  - `fetch_juliet.sh`: script for downloading the test cases
  - `run_juliet.sh`: script for building the test cases, runs the checkers and CSA, and scores them
- `results/`: where evaluation results are stored
- `Dockerfile`, `.devcontainer/`: environment with LLVM 19, Rust and all dependencies.

## Setup

1. Clone the repo (don't forget the --recursive flag for the submodule!):
   ```
   git clone --recursive https://github.com/melmmel/cis5470-final-project.git
   cd cis5470-final-project
   ```

2. Download the Juliet test cases.
   ```
   bash juliet-eval/fetch_juliet.sh
   ```

3. Build the image (this compiles both analyses) and start a container:
   ```
   docker build -t cis5470 .
   docker run -d --name cis5470 cis5470
   ```

All commands below should run inside the container! Easiest way is to open a shell with `docker exec -it cis5470 bash` and run them ther. Alternatively, you could also just prefix each command with `docker exec cis5470`.

## Running the analyses on a single program

1. Compile the C file to LLVM IR. (The second command below, applying mem2reg pass, is optional but recommended, since it gives better results):
   ```
   clang-19 -S -emit-llvm -O0 -g -fno-discard-value-names -Xclang -disable-O0-optnone prog.c -o prog.O0.ll
   opt-19 -S -passes=mem2reg prog.O0.ll -o prog.ll
   ```

2. Pointer analysis and its checkers. For brevity, `ANDERSEN` below stands for `andersen-analysis/target/debug/andersen-analysis` (If the container doesn't automatically bulid the executable, build it with `cargo build` in the Docker terminal):
   - `ANDERSEN prog.ll mem_leak`: memory-leak checker
   - `ANDERSEN prog.ll stack_escape`: stack-escape checker
   - `ANDERSEN prog.ll raw_dump`: print the raw output of the points-to analysis
   - `ANDERSEN prog.ll ablation`: toggle inclusion and removal of Call / Ret constraints
   - `ANDERSEN prog.ll call_graph`: print the call graph
   - `ANDERSEN prog.ll json prog.pts.json`: export the points-to sets for the double-free analysis

3. Double-free analysis (needs the JSON file from the last command above):
   - `double-free/build/double-free prog.ll prog.pts.json`
   - add `-v` before the file names to also print the IN and OUT facts of every basic block

## Commands to reproduce the experiments

### Juliet evaluation (run inside container):
```
bash juliet-eval/run_juliet.sh --cwe 415 --csa
bash juliet-eval/run_juliet.sh --cwe 415 --csa --supported
bash juliet-eval/run_juliet.sh --cwe 401 --csa
bash juliet-eval/run_juliet.sh --cwe 401 --csa --supported
```
The CWE-401 (on our machine) took about 5 minutes each. The others took 1-2 minutes. To copy the results to your machine afterwards, you can run `docker cp cis5470:/project/results .` or an equivalent command outside the container.

Explaination of the flags for `run_juliet.sh`:
- `--cwe 415|401`: double free (our dataflow analysis) or memory leak (our pointer-analysis checker). Without the flag, it defaults to 415.
- `--csa`: also run Clang Static Analyzer on the same builds, as a baseline.
- `--supported`: only run test cases that our analyses promises to handle:
  - For CWE-415 (double-free), we keep tests cases with Juliet flow variants 01-18, 31, 32 and 34, where both `free` calls are in the same function
  - For CWE-401 (memory-leak), we keep test cases that allocate using `malloc` (not `calloc`, `realloc`, etc)
- `--keep`: keep the intermediate files (IR, points-to JSON, reports) and print where they are.

### Pointer-analysis ablation:
```
./andersen-analysis/target/debug/andersen-analysis test_progs/miniz.ll ablation
```

### Stack Escape Analysis
```
./andersen-analysis/test_progs/llvm_progs/stack_escape/gemini_* stack_escape
```
(where you must replace "*" with the suffix of one of the 6 programs in the directory)

## (FYI) How the evaluation metrics are generated

- Ground truth: each Juliet test case contains a function with the bug (`bad`) and functions without it (`good`). `run_juliet.sh` compiles each test case twice: with only the buggy code (`-DOMITGOOD`) and with only the correct code (`-DOMITBAD`). 
- How it tells analyses reported or not: each tool gives a yes/no answer per build.
  - `double-free`: exit code 1 means a double free was reported, 0 means none.
  - `mem_leak`: a line starting with `WARNING!` means reported.
  - CSA: reported if its output contains the warning for the bug class (`Attempt to free released memory` or `Potential leak of memory`).
- Scoring (Metrics)
  - a report on a buggy build is a true positive (TP)
  - a report on a correct build is a false positive (FP)
  - precision = TP / (TP + FP)
  - recall = TP / (TP + FN)
- Time: measured per build and per tool. Note that compiling time is excluded, but time running pointer analysis is included.

## Interpreting the outputs

- Double-free report, one line per finding. For example,
  `prog.c:12: definite double free of malloc@line 7 in main`
  - `prog.c:12` is where the second, problematic `free` is. `malloc@line 7` is where the object was allocated.
  - `definite`: it means that on every path to this `free`, the object was already freed. `possible`: it was freed on some paths only, or the pointer may refer to several objects.
  - If nothing is found, it prints `no double free found`.
- Memory-leak report: a list of `MallocPoint(function, name)` entries, the allocation sites that are never freed, or `No memory leaks detected!`.
- Stack-escape report: one `Warning!` line per function that may dereference another function's stack, or `No stack ecape found!`.
- Juliet result files (they're in `results/juliet-CWE<n>[-supported].txt`).
  1. one line quick summary per analyses: TP, FP, FN, TN, errors, precision, recall, and mean and maximum analysis time per build
  2. a table per Juliet flow variant (consisting of the number that's at the end of each test case name, which describes the code structure around the bug, and how many buggy and correct builds each tool reported)
  3. a list of every false negative and false positive, by tool and test case name
