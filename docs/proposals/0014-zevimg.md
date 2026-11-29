# Proposal 0014: `zevimg` (a bootable image from a freestanding program)

- Status: accepted (2026-11-29; implemented for x86_64)
- Date: 2026-11-29

## Motivation

Proposal 0013 made `zevpm build` produce `build/<Name>.elf` for a kernel. Turning that ELF into something that boots on a PC (a bootloader, a file system image, an emulator command line) is the same boring work for every kernel. `zevimg` does it.

## Proposal

```
zevimg build [--kernel file.elf] [-o out.iso]   # zevpm build, then an ISO that boots by BIOS and UEFI
zevimg run [--uefi] [--headless] [--debug] [--timeout s]   # QEMU (serial on stdio; --debug waits for gdb on :1234)
zevimg write <device> [--yes]                    # the ISO to a USB stick
zevimg setup                                     # fetches Limine (v9 binary branch) into ~/.zevic/cache
zevimg doctor                                    # which of xorriso, qemu, OVMF, Limine are found
```

- The boot protocol is Limine v9 (BSD-2). The kernel asks for what it needs with Limine requests (an example is `examples/hello-os-x64`). Only x86_64 is supported now; other targets are future work.
- `[image]` in `zevic.toml`: `title`, `files` (extra files for the ISO), `cmdline`, `limine` (directory of Limine), `memory`.
- `write` refuses anything that is not under `/dev/`, anything mounted, and asks the user to type the device name unless `--yes` is given. It is not available on Windows.
- `zevimg` calls `xorriso`, `qemu-system-x86_64` and `dd`; it does not implement them. `doctor` says what is missing.

## Not in this proposal

- aarch64 and riscv64 images, GRUB or other bootloaders, a file system of our own, a test mode that runs a kernel in CI and reads the result from the serial line.
