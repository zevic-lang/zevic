# llvm2rch

A reference translator from the LLVM IR that zevicc writes to Raicho IR text. It is not part of the build.
It checked the lowering rules (aggregates as stack slots, i1 as i8, phi as block arguments, `sret`, overflow pairs)
against the golden tests, before the same rules were put into zevicc's own Raicho backend.

    cc -O1 -o llvm2rch llvm2rch.c
    zevicc --emit-ll prog.zev -o prog.ll && llvm2rch prog.ll -o prog.rcht
    raicho cc prog.rcht -o prog.o && rcc prog.o zevic_rt.o gc_own.o -o prog

`rtest.sh NAME` runs one golden test through that path.
