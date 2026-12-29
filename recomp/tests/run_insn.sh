#!/bin/bash
# run_insn.sh <gen dir> <test dir> <target: mac-arm64|mac-x86_64|win>  - builds insn_test; run it yourself (see docs/recomp.md)
set -e; H=$(cd "$(dirname "$0")/.." && pwd); G=$1; T=$2; t=$3; mkdir -p $T/$t
case $t in mac-arm64) CC="clang -arch arm64";; mac-x86_64) CC="clang -arch x86_64 -march=x86-64-v2";; win) CC="x86_64-w64-mingw32-gcc -march=x86-64-v2";; esac
F="${OPT:--O2} -std=gnu11 -w -fwrapv -fno-strict-aliasing -ffp-contract=off -fno-math-errno -fno-trapping-math -I $G -I $H/runtime -I $T"
export CC F O=$T/$t
ls $T/it*.c $H/tests/insn_test.c $H/runtime/kkh_crypto.c | xargs -P4 -n1 sh -c '$CC $F -c $0 -o $O/$(basename $0 .c).o'
printf '%s\n' '#include "kkh_layout.h"' '#include "kkh_gen.h"' 'u8 kkh_image[16]; void kkh_trap(Cpu*c,u64 a,const char*w){__builtin_trap();} u64 kkh_cntvct(void){return 0;}' > $T/stub.c
$CC $F $T/$t/*.o $T/stub.c -lm -o $T/$t/insn_test
