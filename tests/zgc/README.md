The collector written in Zevic (`runtime/zgc/Gc.zev`), tested alone. The exports are called `zevic_gc_*` there; for this test
rename them (so that they do not clash with `gc_own.c`):

    sed 's/zevic_gc_\([a-z_]*\)(/zgc_\1(/g; s/zevic_gc_scan_range/zgc_scan_range/g' runtime/zgc/Gc.zev > /tmp/Gc.zev
    sed 's/zevic_gc_scan_range/zgc_scan_range/g' runtime/zgc/glue.c > /tmp/glue.c
    zevicc /tmp/Gc.zev tests/zgc/T.zev /tmp/glue.c -o /tmp/t && /tmp/t

It must print `sum=499500` and a heap of about 500 blocks that is nearly all free.
