# hello-os-x64: a bootable x86_64 kernel

A freestanding (proposal 0013) kernel for a real PC or QEMU. It boots with the [Limine](https://github.com/limine-bootloader/limine) boot protocol (BIOS and UEFI), writes `Hello, World!` to the serial port COM1, and paints a band on the screen when the loader gives it a framebuffer.

- `native/boot.S`: the entry point, port I/O (`zv_outb`, `zv_inb`), and the Limine requests
- `src/Main.zev`: the 16550 serial driver, the framebuffer, `zevic_panic`, and `kmain`
- `linker.ld`: the higher-half memory map (`0xffffffff80000000`)

Build the kernel:

```
zevpm build                       # build/Kernel.elf
```

Make an ISO and boot it (needs `xorriso` and the Limine binaries, branch `v9.x-binary`):

```
mkdir -p iso/boot/limine iso/EFI/BOOT
cp build/Kernel.elf iso/boot/kernel.elf
cp limine/limine-bios.sys limine/limine-bios-cd.bin limine/limine-uefi-cd.bin iso/boot/limine/
cp limine/BOOTX64.EFI iso/EFI/BOOT/
printf 'timeout: 0\n\n/Zevic\n    protocol: limine\n    path: boot():/boot/kernel.elf\n' > iso/boot/limine/limine.conf
xorriso -as mkisofs -R -r -J -b boot/limine/limine-bios-cd.bin -no-emul-boot -boot-load-size 4 \
    -boot-info-table -hfsplus -apm-block-size 2048 --efi-boot boot/limine/limine-uefi-cd.bin \
    -efi-boot-part --efi-boot-image --protective-msdos-label iso -o kernel.iso
limine bios-install kernel.iso
qemu-system-x86_64 -cdrom kernel.iso -serial stdio -display none
```

`zevimg` (proposal 0014) is meant to do all of this from `zevic.toml`.

A bigger kernel (interrupts, a keyboard, a shell with peek and poke, a disk) is [Zevos](https://github.com/zevic-lang/zevos).
