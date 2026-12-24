#!/bin/sh
# usage: rtest.sh NAME  -> prints PASS/FAIL stage
R=/home/claude/raicho-ir/raicho/build/raicho; C=/home/claude/raicho-ir/rcc/build/rcc
n=$1; d=/home/claude/zevic/tests/golden/$n; w=/tmp/rt/$n; mkdir -p $w
/home/claude/zevic/build/zevicc --emit-ll $d/input.zev -o $w/p.ll 2>/dev/null || { echo "SKIP $n"; exit 0; }
${LLVM2RCH:-/tmp/llvm2rch} $w/p.ll -o $w/p.rcht 2>$w/err || { echo "FAIL-conv $n: $(head -c 150 $w/err)"; exit 0; }
$R verify $w/p.rcht >$w/err 2>&1 || { echo "FAIL-verify $n: $(head -2 $w/err | tr '\n' ' ' | head -c 200)"; exit 0; }
$R cc $w/p.rcht -o $w/p.o >$w/err 2>&1 || { echo "FAIL-cc $n: $(head -c 150 $w/err)"; exit 0; }
$C $w/p.o ${RT_OBJS:-/tmp/rt.o /tmp/gc.o} -o $w/p.exe >$w/err 2>&1 || { echo "FAIL-link $n: $(head -c 150 $w/err)"; exit 0; }
timeout 20 $w/p.exe > $w/out 2>$w/e2 </dev/null
cmp -s $w/out $d/expected_output.txt && echo "PASS $n" || echo "FAIL-run $n"
