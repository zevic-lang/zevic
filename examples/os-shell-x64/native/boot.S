# Entry point and CPU glue for os-shell-x64 (Limine boot protocol, x86_64 long mode).
.section .text
.global _start
_start:
    cli
    lea stack_top(%rip), %rsp
    xor %rbp, %rbp
    call kmain
1:  hlt
    jmp 1b

# ---- port I/O ----
.global zv_outb
zv_outb:
    mov %edi, %edx
    mov %esi, %eax
    out %al, %dx
    ret
.global zv_inb
zv_inb:
    mov %edi, %edx
    xor %eax, %eax
    in %dx, %al
    ret
.global zv_outw
zv_outw:
    mov %edi, %edx
    mov %esi, %eax
    out %ax, %dx
    ret
.global zv_inw
zv_inw:
    mov %edi, %edx
    xor %eax, %eax
    in %dx, %ax
    ret
.global zv_outl
zv_outl:
    mov %edi, %edx
    mov %esi, %eax
    out %eax, %dx
    ret
.global zv_inl
zv_inl:
    mov %edi, %edx
    in %dx, %eax
    ret

# ---- CPU ----
.global zv_sti
zv_sti:
    sti
    ret
.global zv_cli
zv_cli:
    cli
    ret
.global zv_hlt
zv_hlt:
    hlt
    ret
.global zv_cs
zv_cs:
    xor %eax, %eax
    mov %cs, %ax
    ret
.global zv_cr2
zv_cr2:
    mov %cr2, %rax
    ret
.global zv_lidt
zv_lidt:                      # (base, limit)
    sub $16, %rsp
    mov %si, (%rsp)
    mov %rdi, 2(%rsp)
    lidt (%rsp)
    add $16, %rsp
    ret
.global zv_trap                # a breakpoint, to try the exception path
zv_trap:
    int3
    ret
.global zv_ud                  # an invalid opcode
zv_ud:
    ud2
    ret
.global zv_cpuid               # (leaf, which) -> eax/ebx/ecx/edx by `which` 0..3
zv_cpuid:
    push %rbx
    mov %edi, %eax
    xor %ecx, %ecx
    cpuid
    cmp $1, %esi
    cmove %ebx, %eax
    cmp $2, %esi
    cmove %ecx, %eax
    cmp $3, %esi
    cmove %edx, %eax
    pop %rbx
    ret

# ---- memory the kernel owns ----
.global zv_arena
zv_arena:
    lea arena(%rip), %rax
    ret
.global zv_isr_table
zv_isr_table:
    lea isr_table(%rip), %rax
    ret
.global zv_recover_addr
zv_recover_addr:
    lea recover(%rip), %rax
    ret

# After a fault that the shell expected (peek of an address that is not mapped) the stub returns here
# with a fresh stack; the shell starts again.
recover:
    lea stack_top(%rip), %rsp
    xor %rbp, %rbp
    call kshell
1:  hlt
    jmp 1b

# ---- Limine answers ----
.global zv_framebuffer
zv_framebuffer:
    mov fb_request+40(%rip), %rax
    ret
.global zv_hhdm
zv_hhdm:
    mov hhdm_request+40(%rip), %rax
    ret
.global zv_memmap
zv_memmap:
    mov memmap_request+40(%rip), %rax
    ret

# ---- interrupts: every vector pushes (error code, vector) and meets in isr_common ----
isr0:
    push $0
    push $0
    jmp isr_common
isr1:
    push $0
    push $1
    jmp isr_common
isr2:
    push $0
    push $2
    jmp isr_common
isr3:
    push $0
    push $3
    jmp isr_common
isr4:
    push $0
    push $4
    jmp isr_common
isr5:
    push $0
    push $5
    jmp isr_common
isr6:
    push $0
    push $6
    jmp isr_common
isr7:
    push $0
    push $7
    jmp isr_common
isr8:
    push $8
    jmp isr_common
isr9:
    push $0
    push $9
    jmp isr_common
isr10:
    push $10
    jmp isr_common
isr11:
    push $11
    jmp isr_common
isr12:
    push $12
    jmp isr_common
isr13:
    push $13
    jmp isr_common
isr14:
    push $14
    jmp isr_common
isr15:
    push $0
    push $15
    jmp isr_common
isr16:
    push $0
    push $16
    jmp isr_common
isr17:
    push $17
    jmp isr_common
isr18:
    push $0
    push $18
    jmp isr_common
isr19:
    push $0
    push $19
    jmp isr_common
isr20:
    push $0
    push $20
    jmp isr_common
isr21:
    push $21
    jmp isr_common
isr22:
    push $0
    push $22
    jmp isr_common
isr23:
    push $0
    push $23
    jmp isr_common
isr24:
    push $0
    push $24
    jmp isr_common
isr25:
    push $0
    push $25
    jmp isr_common
isr26:
    push $0
    push $26
    jmp isr_common
isr27:
    push $0
    push $27
    jmp isr_common
isr28:
    push $0
    push $28
    jmp isr_common
isr29:
    push $29
    jmp isr_common
isr30:
    push $30
    jmp isr_common
isr31:
    push $0
    push $31
    jmp isr_common
isr32:
    push $0
    push $32
    jmp isr_common
isr33:
    push $0
    push $33
    jmp isr_common
isr34:
    push $0
    push $34
    jmp isr_common
isr35:
    push $0
    push $35
    jmp isr_common
isr36:
    push $0
    push $36
    jmp isr_common
isr37:
    push $0
    push $37
    jmp isr_common
isr38:
    push $0
    push $38
    jmp isr_common
isr39:
    push $0
    push $39
    jmp isr_common
isr40:
    push $0
    push $40
    jmp isr_common
isr41:
    push $0
    push $41
    jmp isr_common
isr42:
    push $0
    push $42
    jmp isr_common
isr43:
    push $0
    push $43
    jmp isr_common
isr44:
    push $0
    push $44
    jmp isr_common
isr45:
    push $0
    push $45
    jmp isr_common
isr46:
    push $0
    push $46
    jmp isr_common
isr47:
    push $0
    push $47
    jmp isr_common

isr_common:
    push %rax
    push %rcx
    push %rdx
    push %rsi
    push %rdi
    push %r8
    push %r9
    push %r10
    push %r11
    push %rbx
    mov 80(%rsp), %rdi         # vector
    mov 88(%rsp), %rsi         # error code
    mov 96(%rsp), %rdx         # rip
    mov %rsp, %rbx
    and $-16, %rsp
    cld
    call zv_isr
    mov %rbx, %rsp
    test %rax, %rax            # an address returned: go there instead
    jz 1f
    mov %rax, 96(%rsp)
1:  pop %rbx
    pop %r11
    pop %r10
    pop %r9
    pop %r8
    pop %rdi
    pop %rsi
    pop %rdx
    pop %rcx
    pop %rax
    add $16, %rsp
    iretq

.section .rodata
.balign 8
isr_table:
    .quad isr0
    .quad isr1
    .quad isr2
    .quad isr3
    .quad isr4
    .quad isr5
    .quad isr6
    .quad isr7
    .quad isr8
    .quad isr9
    .quad isr10
    .quad isr11
    .quad isr12
    .quad isr13
    .quad isr14
    .quad isr15
    .quad isr16
    .quad isr17
    .quad isr18
    .quad isr19
    .quad isr20
    .quad isr21
    .quad isr22
    .quad isr23
    .quad isr24
    .quad isr25
    .quad isr26
    .quad isr27
    .quad isr28
    .quad isr29
    .quad isr30
    .quad isr31
    .quad isr32
    .quad isr33
    .quad isr34
    .quad isr35
    .quad isr36
    .quad isr37
    .quad isr38
    .quad isr39
    .quad isr40
    .quad isr41
    .quad isr42
    .quad isr43
    .quad isr44
    .quad isr45
    .quad isr46
    .quad isr47

.section .bss
.balign 4096
arena:
    .skip 262144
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
    .quad 0
    .quad 0
.balign 8
hhdm_request:
    .quad 0xc7b1dd30df4c8b88, 0x0a82e883a194f07b, 0x48dcf1cb8ad2b852, 0x63984e959a98244b
    .quad 0
    .quad 0
.balign 8
memmap_request:
    .quad 0xc7b1dd30df4c8b88, 0x0a82e883a194f07b, 0x67cf3d9d378a806f, 0xe304acdfc50c3c62
    .quad 0
    .quad 0

.section .limine_requests_end,"a"
.quad 0xadc0e0531bb10d03, 0x9572709f31764c62
