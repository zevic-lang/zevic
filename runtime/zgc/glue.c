/* What the collector written in Zevic (Gc.zev) cannot do by itself yet: find the stack, the registers and the static
 * data. A collection calls zevic_gc_scan_native; this calls back zevic_gc_scan_range for each range. The registers are
 * spilled with setjmp for now; they will be written out by assembly (Raicho's) when Raicho assembly is used here. */
#define _GNU_SOURCE
#include <setjmp.h>
#include <stddef.h>

extern void zevic_gc_scan_range(void *lo, void *hi);
extern char __data_start, _end;
extern void *__libc_stack_end;

__attribute__((noinline)) void zevic_gc_scan_native(void) {
    jmp_buf jb;
    setjmp(jb);
    char *lo = (char *)&jb;
    zevic_gc_scan_range(lo, (char *)__libc_stack_end);
    zevic_gc_scan_range(&__data_start, &_end);
}
