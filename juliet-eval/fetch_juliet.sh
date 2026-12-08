#!/usr/bin/env bash
# Downloads the Juliet C/C++ test suite 1.3 from NIST and extracts the
# CWE-415 (double free), CWE-401 (memory leak) and CWE-562 (stack
# address escape) test cases and their support files into ./juliet/C.
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
cd "$here"
url=https://samate.nist.gov/SARD/downloads/test-suites/2017-10-01-juliet-test-suite-for-c-cplusplus-v1-3.zip
if [ ! -f juliet.zip ]; then
    curl -fL -o juliet.zip "$url"
fi
mkdir -p juliet
unzip -q -o juliet.zip \
    'C/testcases/CWE415_Double_Free/*' \
    'C/testcases/CWE401_Memory_Leak/*' \
    'C/testcases/CWE562_Return_of_Stack_Variable_Address/*' \
    'C/testcasesupport/*' -d juliet
echo "extracted to $here/juliet/C"
