# os-shell-x64: a small operating system with a shell

A kernel for an x86_64 PC, written in Zevic (`--freestanding`, no runtime, no heap). Limine starts it by BIOS or UEFI. It has

- a **text console** on the framebuffer (8x8 font, doubled; scrolling) that is copied to the serial port,
- **interrupts**: an IDT, the two 8259 PICs, the PIT as a 100 Hz clock, and the PS/2 keyboard (Shift, Caps Lock, Ctrl-C, Ctrl-L),
- exception handlers that print the fault (a page fault shows the address),
- a **shell** with `peek`, `poke`, `dump`, `in`, `out`, `mem`, `cpuid` and more,
- a **persistent disk**: an ATA (IDE) PIO driver and a tiny file system (`ls`, `cat`, `write`, `append`, `cp`, `mv`, `rm`, `df`).

```
zevimg build
dd if=/dev/zero of=disk.img bs=1M count=4
zevimg run --disk disk.img            # a window; the serial port is the terminal too
zevimg run --headless --disk disk.img # only the terminal: type there, the shell reads the serial port as well
```

On a real PC: `zevimg write /dev/sdX` puts the image on a USB stick (BIOS and UEFI; turn Secure Boot off). A real machine has no `disk.img`; the kernel uses the first IDE disk it finds, and says `disk: none` otherwise.

## The shell

```
zevic> peek 0xffffffff80000000 q        read 8 bytes (b, w, d or q: 1, 2, 4 or 8 bytes)
zevic> poke 0xb8000 0x741 w             write memory
zevic> dump 0xffffffff80000000 64       hex dump
zevic> peekp 0xb8000 w                  the same by physical address (through the loader's direct map)
zevic> in 0x64                          read an I/O port;  out 0x64 0xfe  resets the PC
zevic> mem                              the memory map that the loader gave
zevic> peek 0 b                         a fault: it is printed, and you are back at the prompt
zevic> format                           make the file system (it asks for `yes`)
zevic> write notes.txt remember the milk
zevic> cat notes.txt                    ...and after a reboot, it is still there
```

## How it is made

| file | what |
| --- | --- |
| `native/boot.S` | the entry, port I/O, `lidt`, `cpuid`, the stubs of the 48 interrupt vectors, the Limine requests |
| `src/Hw.zev` | ports, memory by address, and the variables of the kernel (a block of memory, since there is no heap) |
| `src/Console.zev` | the serial port, the framebuffer, the font, numbers |
| `src/Cpu.zev` | the IDT, the PICs, the PIT, the handler `zv_isr` |
| `src/Keys.zev` | scancodes to characters, the queue |
| `src/Disk.zev` | ATA PIO: identify, read a sector, write a sector |
| `src/Store.zev` | the file system (the layout is at the top of the file) |
| `src/Shell.zev` | the command line and the commands |

A freestanding Zevic program cannot use `String` values that are built, `Array`, classes or closures. So the kernel keeps its state in numbered slots of one block of memory, the words of a line as (start, length) pairs, and reads and writes memory by address. A string literal can still be read (`s.Len()`, `s.ByteAt(i)`): the font and the keyboard tables are string literals.

When the shell touches an address that the user typed, a flag is set; if the CPU faults, the handler prints the fault and returns to `recover` in `boot.S`, which restarts the shell on a clean stack. Without the flag, a fault stops the kernel.

## The file system

Sector 0 is the superblock (`ZEVFS001`), sectors 1 and 2 are the directory (32 entries: a 19-character name, the first sector, the size), and the data comes after. A file is one run of sectors, at most 32 KiB; the first free run that is big enough is used. It has no directories, no times, and no journal: a power cut during `write` can lose that file.

## Not done

Paging of its own (it uses the tables of the loader), a memory allocator, USB, SATA/AHCI and NVMe disks (it needs a disk in IDE mode: QEMU's `if=ide`, or "Legacy/IDE" in the firmware of a real PC), multiple CPUs, programs other than the shell.
