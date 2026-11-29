# Entry point for the Limine boot protocol (x86_64, long mode, paging on).
.section .text
.global _start
_start:
    cli
    lea stack_top(%rip), %rsp
    xor %rbp, %rbp
    call kmain
1:  hlt
    jmp 1b

# fn zv_outb(port: CUShort, value: CUChar)
.global zv_outb
zv_outb:
    mov %edi, %edx
    mov %esi, %eax
    out %al, %dx
    ret

# fn zv_inb(port: CUShort) -> CUChar
.global zv_inb
zv_inb:
    mov %edi, %edx
    xor %eax, %eax
    in %dx, %al
    ret

# fn zv_framebuffer() -> U64   (the Limine framebuffer response, or 0)
.global zv_framebuffer
zv_framebuffer:
    mov fb_request+32(%rip), %rax
    ret

.section .bss
.balign 16
stack_bottom:
    .skip 65536
stack_top:

# Limine requests. The loader finds them by their magic numbers and fills the responses.
.section .limine_requests_start,"a"
.quad 0xf6b8f4b39de7d1ae, 0xfab91a6940fcb9ef, 0x785c6ed015d3e316, 0x181e920a7852b9d9

.section .limine_requests,"aw"
.balign 8
.global base_revision
base_revision:
    .quad 0xf9562b2d5c95a6c8, 0x6a7b384944536bdc, 3

.balign 8
fb_request:
    .quad 0xc7b1dd30df4c8b88, 0x0a82e883a194f07b, 0x9d5827dcd881dd75, 0xa3148604f6fab11b
    .quad 0       # revision
    .quad 0       # response (filled in by the loader)

.section .limine_requests_end,"a"
.quad 0xadc0e0531bb10d03, 0x9572709f31764c62
