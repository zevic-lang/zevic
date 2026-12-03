#!/bin/sh
# The collectors against each other: Boehm's, our own, and our own with 3 helper threads for the marking.
# usage: tests/bench/run.sh [zevic] (the compiler; build/zevicc by default). Prints the median of 5 runs and the peak memory.
Z=${1:-build/zevicc}
D=$(mktemp -d)
echo "processors: $(nproc 2>/dev/null || sysctl -n hw.ncpu)"
for b in trees strings; do
  "$Z" --gc boehm -O2 tests/bench/$b.zev -o "$D/${b}_boehm" || exit 1
  "$Z" --gc own -O2 tests/bench/$b.zev -o "$D/${b}_own" || exit 1
done
python3 - "$D" <<'PY'
import os, subprocess, sys, time, statistics
d = sys.argv[1]
def run(exe, env):
    e = dict(os.environ); e.update(env)
    t = time.time()
    p = subprocess.Popen([exe], stdout=subprocess.DEVNULL, env=e)
    _, _, ru = os.wait4(p.pid, 0)
    return time.time() - t, ru.ru_maxrss
for b in ("trees", "strings"):
    for name, exe, env in (("boehm", f"{d}/{b}_boehm", {}), ("own", f"{d}/{b}_own", {"ZEVIC_GC_MARKERS": "0"}),
                           ("own+3 markers", f"{d}/{b}_own", {"ZEVIC_GC_MARKERS": "3"})):
        r = [run(exe, env) for _ in range(5)]
        mem = max(x[1] for x in r)
        mem = mem // 1024 if sys.platform != "darwin" else mem // 1048576
        print(f"{b:8} {name:14} median {statistics.median(x[0] for x in r):.2f}s  min {min(x[0] for x in r):.2f}s  {mem} MB")
PY
rm -rf "$D"
