# Changelog

## 0.12.0 (2026-12-27)
This release adds an experimental second backend (Raicho) and an experimental collector written in Zevic. Both are off by default: programs build as before.
- **A collector written in Zevic (experimental).** `--gc zevic` (or `ZEVIC_GC=zevic`) links the program with `runtime/zgc/Gc.zev`, a conservative mark and sweep collector written in Zevic with `Unsafe.Slot` and `mmap`, and a small C file for the stack, the registers and the static data. Linux only, with threads; about 1.8 times slower than `gc_own.c` when the compiler compiles itself. All the golden tests pass with it, and a compiler built with it writes the same IR as the others.
- **`Unsafe.Slot`, `Unsafe.TlsSlot`, atomic pointer methods and `Unsafe.Fence`** (proposal 0020): state that lives as long as the program and atomic operations, only inside `unsafe`. They are what the collector needs to be written in Zevic. LLVM and Raicho backends.
- **A Raicho backend (experimental).** `zevicc --backend raicho` writes [Raicho](https://github.com/raicho-ir/raicho) IR and builds the program with `raicho cc` and rcc, without LLVM or clang; `--emit-rch` writes only the IR text. rcc and raicho come as the submodule `third_party/rcc` (`make raicho-toolchain`; or set `ZEVIC_RCC` and `ZEVIC_RAICHO`). The LLVM backend is unchanged and still the default. C++ files are built by the system C++ compiler (`clang++`, `g++`, `c++` or `ZEVIC_CXX`), which also links. Not supported yet: `Unsafe.Asm`, `--freestanding`, `--target`.
- The compiler can be built with no LLVM and no clang: `bootstrap/rch/` is the compiler as Raicho IR (in parts, as raicho needs memory in proportion to the functions of a file), `make bootstrap-rch` builds a seed from it and checks that it writes the same IR; `make bootstrap-rch-update` refreshes it. `zevicc --rch-parts N` cuts the output.
- The compiler runtime builds with rcc (`ZEVIC_NO_UNWIND_INIT`, and no pointer initializer in a thread-local variable).
- `tools/llvm2rch` is a reference translator from LLVM IR to Raicho IR (not part of the build).

## 0.11.2 (2026-12-17)
- **A module with a lower-case name is private to its parent.** `import Server.internal` works only from `Server` and the modules below it, as names that start with a lower-case letter were already private to their module. Nothing in the standard library or the examples used such a module before.
- **zevdoc skips private modules**, and the spec now says a module name may have lower-case parts after the first.

## 0.11.1 (2026-12-14)
A release with two new standard library modules and no change to the language: programs of 0.11.0 build as they are.
- **New standard library modules:** `Zevic.NdArray` is an array of numbers with a shape in the spirit of NumPy (`Zeros`, `Arange`, `Linspace`, `Reshape`, `Transpose`, `MatMul`, `Dot`, `SumAxis`, elementwise operations, a vector added to every row, `Det`, `Inverse`, `Solve`, `Var`, `Std`, `CumSum`, `Clip`, `Concat`, `VStack`, `RandomUniform`, `RandomNormal`). `Zevic.Sim` is discrete-event simulation in the spirit of SimPy: an `Environment` with a clock, `Resource` (counters with a queue, with `Utilization` and `AverageQueueLength`), `Container` (an amount), `Store<T>`, `Monitor` (a value averaged over time), and `Every`, `Exponential` and `Steps` (a process as a list of steps). Zevic has no generators, so a process is a chain of functions given to `Schedule`, `Request` and `Get`.

## 0.11.0 (2026-12-09)
This release has the language changes that were to be done before 1.0. **Programs may need changes**: a name that hides an outer variable (rename it), a variable called `is` (use `` `is` `` or another name), `%u` and `%{Type}` in a format (use `%d` and the letters), a `match` on `ErrorKind` without `_ =>`, `Bitset.Size` (now `Capacity`), `Seq.ProductOf` (now `Multiply`) and `Seq.SumF` (use `Stats.Sum`). Each is under "Breaking" below.
- **`*p` reads and writes through a pointer** (in `unsafe`): `let v: I64 = *p`, `*p = 3`, `*p += 1`, `*p.Offset(2) = 0`. It is the same as `p.Read(0)` and `p.Write(0, v)`, and it has their limits on the type pointed to.
- **Formats in string interpolation:** `"${price:8.2}"`, `"${n:05}"`, `"${flags:08b}"`, `"${name:-10}"`. The part after the `:` is a `Printf` format without the `%`; `${x:5.2}` is the same as `Text.Format("%5.2v", x)`. `%v` and a format without a letter now print a decimal number as `f` when there is a precision (`%.2v` of `3.14159` is `3.14`; it was `3.1`).
- **`Main` can return `Result<Unit, Error>`.** `fn Main() -> Result<Unit, Error>` (also with `args`) lets a program use `?` at the top: an `Err` is written to stderr as `error: message` and the exit code is 1. A `Main` that returns anything else is an error.
- The error messages of `Convert` read `number "abc": found a character that is not a digit` (they were `cannot read "abc" as a number: ...`): where first, then what is wrong, as in the other modules. The specification says so in the naming rules.
- **The kinds of error of the standard library follow the rules in the specification.** A text that cannot be read now gives `ErrorKind.Parse` (it was `Invalid` in `Csv`, `Ini`, `Toml`, `Semver`, `Url`, `Uuid`, `Regex`, `Template`, `Encoding`, `Time`, `Rational` and the readers of `DateTime`, and `InvalidFormat` in `Yaml` and `Id`); data that is read but has the wrong structure or bytes gives `InvalidFormat` (`Bytes`, `Utf16`, a TOML document that is not a table); a number out of range gives `OutOfRange` (`Fmt.Roman`). A program that tests the kind may need to follow.
- **Breaking: three names of the standard library changed.** `Bitset.Size` is `Bitset.Capacity` (how many bits it can hold; `Count` is the number of set bits). `Seq.ProductOf` is `Seq.Multiply` (it was easy to take for `Seq.Product`, the cartesian product). `Seq.SumF` is removed: `Stats.Sum` sums `Array<F64>`. The specification has a new section, "Naming rules of the standard library".
- **Breaking: `ErrorKind` is an open enum.** A `match` on an `ErrorKind` needs a `_ =>` arm (or a name), because a later release may add a kind; the compiler reports it. The specification now says what each kind means.
- **Breaking: `is` is a keyword.** It was a word only after an operand and could still be a name (`let is`); now it cannot (write `` `is` `` in backticks). `as` already was a keyword. With them, no new keyword needs to be reserved for the conversion syntax.
- **Breaking: shadowing is an error.** A `let`, a `for` variable, a pattern variable or a lambda parameter cannot have the name of a variable of an outer scope of the same function: `` `x` hides a variable of an outer scope``, with a note that names the line of the outer one. Smart casts and `_` are not affected. Rename the inner variable.
- **Breaking: `%u` and `%{Type}` are removed** from `Printf`, `Eprintf` and `Text.Format` (deprecated since 0.9.1). `%d` already shows an unsigned integer as unsigned; use `%d`, `%f`, `%s`, `%c`, `%t` or `%v`, and convert the value (`x.ToI32()`) where the exact type matters. The compiler says so in the error.

## 0.10.0 (2026-12-07)
- **Sixth batch of the standard library** (specification: "Sixth batch"): `Parse`, `Schema`, `Unit`, `Mime`, `Cookie`, `Color`, `Prop`, `Metrics`, `Cron` and `Pretty`.
- **Shifts.** The shift amount can be of any integer type (it had to be `I32`), and `>>>` and `>>>=` shift logically also a signed integer: `(-16_I32) >>> 28` is `15`. `zevfmt` formats them.

## 0.9.1 (2026-12-06)
- **Fifth batch of the standard library** (specification: "Fifth batch"): `Seq`, `Fmt`, `Cache`, `Retry`, `Bench`, `Id`, `Yaml`, `Markdown` and `Config`; `Option` and `Result` have `Map`, `AndThen`, `Filter`, `Or`, `OrElse`, `UnwrapOrElse`, `Expect` (and `MapErr`, `Ok`, `Err` on `Result`). The standard library has no `Http`: `zevic-lang/curl` (client) and `zevic-lang/httpd` (server) are packages, because HTTPS needs TLS.
- **The format specifiers of `Printf`, `Eprintf` and `Text.Format` are one table** (see the standard library chapter of the specification). New: `%b` (binary), `%t` (`Bool`) and `%v` (the notation that fits the type). `%d` shows an unsigned integer as unsigned (`U64` above 2^63 was shown as negative), and `%x`, `%X`, `%o` show the bits of the type's own width (`-1: I32` is `ffffffff`, it was `ffffffffffffffff`). `%u` and `%{Type}` are deprecated: they still work, with a warning.
- **The collector no longer pads objects by one byte.** A pointer just after the end of an object is now found by looking at the byte before every word of the stacks and registers (not of the heap), so a 32-byte object takes a 32-byte cell instead of a 48-byte one. A tree of 4.2 million nodes takes 134 MB instead of 202 MB, and runs about 10% faster. `ZEVIC_GC_STATS=1` prints the number of collections and the time spent marking and sweeping when the program ends.

## 0.9.0 (2026-12-05)
- **Many new standard library modules** (specification: "Fourth batch"): `Bits`, `Bitset`, `Deque`, `Heap`, `Lru`, `Semver`, `Uuid`, `Url`, `Glob`, `Ini`, `Utf16`, `Html`, `Stats`, `Diff`, `Ansi`, `Table`, `Rational`, `Template`; and more in `Encoding` (Base32, `Hexdump`), `Digest` (MD5, SHA-1, SHA-384, SHA-512, FNV-1a, HMAC-SHA-1/512) and `Time` (`FormatDuration`, `ParseDuration`). All are written in Zevic and have golden tests; the hashes were checked against Python's `hashlib`, and `Diff.Unified` against GNU `diff -u`.
- **The standard library moved to `stdlib/`**, one directory per module: `packages/Zevic/src/Console.zev` is now `stdlib/Zevic/Console/Console.zev` (the module `Zevic.Name` is `Name/Name.zev`; other `.zev` files in that directory are part of the module). The installed layout has `stdlib/` instead of `packages/` next to `bin/` and `runtime/`; `zevicc --print-stdlib` prints it. Programs are not affected.
- **Breaking: the compiler's command is `zevicc`** (it was `zevic`). The language, the `ZEVIC_*` variables, `zevic.toml` and the other tools (`zevpm`, `zevfmt`, `zevls`, `zevup`) keep their names. The error prefix and `--version` say `zevicc` too. `zevup` links `zevic` to `zevicc` for now, so old scripts keep working; scripts should use `zevicc`. The packages, the installers and CI look for `zevicc` (and fall back to `zevic` for an older installation).
- **Our own collector is the default** on Linux, Windows and macOS (proposal 0018, step 2). `runtime/gc_own.c` replaces Boehm's: conservative, non-moving mark and sweep that scans the static data, the registers and the stacks of all threads (stopped with a signal on Linux, `SuspendThread` on Windows, `thread_suspend` on macOS), keeps pointers into the middle of an object and just after its end alive, collects by itself, marks with helper threads on machines with 4 or more processors, gives threads their own allocation caches, tunes how often it collects to the time the collections take, and gives free memory back to the system. `--gc boehm` (or `ZEVIC_GC=boehm`) links the vendored Boehm collector as before; the other targets (WASI, ...) keep it. The golden tests, the examples and zevpm pass on both (`make test-boehm` runs them on Boehm's), and the compiler on the own collector compiles itself to the same IR. `make test-gc` has the collector's own tests, `tests/bench/run.sh` compares the two.
## 0.8.0 (2026-12-02)
- **Inline assembly** (proposal 0019): `Unsafe.Asm<T>("code", "constraints", args...)` in `unsafe` — LLVM's inline assembly, Intel syntax on x86; the memory and the flags are always clobbered
- the compiler moved from `tools/zevic1` to `tools/zevicc` (its package is `Zevicc`: `Zevic` is the standard library); the bootstrap stages are still called stage 1, stage 2
- **WebAssembly** (proposal 0017): `zevic --target wasm32 f.zev -o f.wasm` makes a module (freestanding: no runtime, no GC) whose `export "C"` functions and memory are exported; `zevpm build --target wasm32`; `tests/cross/wasm32.sh` runs it under Node
- **The runtime and a collector on WebAssembly** (proposals 0017, 0018): `zevic --target wasm32` links the runtime (`runtime/zevic_rt_wasm.c`, no C library: strings, arrays, `Handle`, exact `printf` and `strtod`) and our own collector (`runtime/gc_own.c`), so ordinary programs run (`main`, or a module without `Main` whose `export "C"` functions the host calls); the collection runs between host calls (`zevic_gc_collect`). `--freestanding --target wasm32` is the bare module. `tests/cross/wasm_host.js` is a host for Node
- The collector is behind `runtime/zevic_gc.h`: Boehm is one back end (the default), so it can be replaced; `make test-gc` tests ours and the number routines

## 0.7.0 (2026-11-30)
- **New tools**, in the release next to `zevic`, `zevpm` and `zevfmt`:
  - `zevup` (proposal 0015): install and switch versions of Zevic (`zevup install 0.6.0`, `use`, `run`, `.zevic-version`, checksums, `$ZEVUP_MIRROR`)
  - `zevimg` (proposal 0014): a freestanding program to a bootable ISO (BIOS and UEFI, Limine), `run` in QEMU, `write` to a USB stick; x86_64. `examples/hello-os-x64` is a kernel that prints on the serial line and the screen
  - `zevdoc` (proposal 0016): documentation in HTML or Markdown from comments; `--check` for the names without one
  - `zevpkg` (proposal 0016): `.tar.gz`, `.zip`, `.deb` and `SHA256SUMS.txt` for a program
  - `zevls` (proposal 0016): the language server, with errors, completion, hover, go to definition, the outline and formatting
- **Zevos** ([zevic-lang/zevos](https://github.com/zevic-lang/zevos)): a small operating system for a PC in Zevic: framebuffer console, interrupts (IDT, PIC, PIT), keyboard, a shell with `peek`/`poke`/`dump`/`in`/`out`/`mem`/`cpuid`, and a persistent disk (ATA PIO and a tiny file system). It was `examples/os-shell-x64` and has its own repository now, with images built by CI. `zevimg run --disk disk.img` gives a kernel a disk
- Fixed: `examples/hello-os-x64` read the Limine response at the wrong offset, so it never painted the screen
- `zevpm check`: the compiler's errors without a build
- `zevic.toml`: sections `[image]`, `[doc]` and `[dist]` for the tools above
- `Tar.TarWriter.AddMode(name, data, mode)`

## 0.6.0
- **Moving code from 0.5.x** (this release has a breaking change, before 1.0): `Zevic.Http` is gone. Use the package `zevic-lang/curl` for the client (`Curl.Get`, `Curl.Request`) and `zevic-lang/httpd` for the server; `Zevic.Net` stays
- **Structs by value** in `zevic bind` and `import C`: a function that takes or returns a struct by value (`Vector2Add`, `ClearBackground(Color)`) is bound through a small C shim that the compiler writes and compiles; the Zevic function keeps the plain signature (`fn Vector2Add(a: Vector2, b: Vector2) -> Vector2`). `zevic bind` needs `--shims file.c` for it. A function that mixes a callback with a struct by value, or has an array parameter, is still listed as not bound
- `Unsafe.CallbackAt<fn(...)>(value)`: the callbacks that C defines by a number (`SQLITE_TRANSIENT`, `SIG_IGN`), to pass to C. With it the `Sqlite` package needs no C file: its 64 lines of shim are replaced by `import C "sqlite3.h"`
- **`import C "header.h" as Name strip "prefix_"`** (proposal 0012, second stage): the module is made from the C header while compiling; no file, no C shim. `sqlite3.h` is used from Zevic with one line
- **Breaking:** the standard library has no `Zevic.Http` any more. The HTTP client is the package [`zevic-lang/curl`](https://github.com/zevic-lang/curl) (`Curl.Get`, `Curl.Request`, `Curl.Response`; HTTPS, redirects and proxies work there), and the HTTP server is the package [`zevic-lang/httpd`](https://github.com/zevic-lang/httpd). `Zevic.Net` (TCP and UDP) stays. See `docs/proposals/0003-http.md`
- `Net.TcpListener.Shutdown()` makes an `Accept` that waits in another task return an error, and it can be called on a listener that is not `mut`
- **`zevic bind header.h`** (proposal 0012, first stage): writes a Zevic module from a C header: functions, structs, enum and `#define` constants. `sqlite3.h` (283 functions) and `zlib.h` (79 functions) bind and work with no C written by hand
- `extern` functions whose names start with a capital letter (`fn Sum(...) = "pt_sum"`) are public to other modules; `Null` can be passed for a callback
- **`zevic --freestanding`** (proposal 0013): compile without the runtime and the GC, to write a kernel or firmware. `-T`/`--linker-script`, `--entry`, `--cflag`, `--ldflag`, and `.S`/`.s`/`.c` inputs; `-o x.o` makes only an object. Anything that needs the runtime (`String`, `Array`, classes, closures…) is a compile error, and `export "C" fn zevic_panic(...)` is required when the code can panic. RISC-V gets `-mcmodel=medany`
- `zevic.toml`: a `[freestanding]` section makes a `kind = "bin"` package freestanding (`target`, `linker_script`, `entry`, `cflags`, `ldflags`); `zevpm build` makes `build/<Name>.elf`, `zevpm run` and `zevpm test` refuse it
- `Unsafe.At<T>(address)`, `p.Address()`, `p.ReadVolatile(i)` and `p.WriteVolatile(i, v)` for memory-mapped registers. `volatile` was already reserved
- `zevpm new` writes `zevic = ">=X.Y"` for the version of Zevic that made the package, not the fixed `">=0.1"` (the package itself still starts at `version = "0.1.0"`)

## 0.5.0
- **Moving code from 0.4.x** (this release has breaking changes, before 1.0): write fields as `mut name: Type` (or `let name: Type` when only `Init` sets them; `name: Type` is an error now); rename variables or functions called `union`, `volatile`, `pub` or `try` (or enclose them in backquotes); use `Env.Os()` and `DateTime.Nanosecond()`
- **Breaking:** `union`, `volatile`, `pub` and `try` are reserved for the future, like `macro`, `type`, `where`, `const`, `yield` and `impl`: they cannot be used as names (backquotes still work)
- **Breaking:** `Env.OS()` is `Env.Os()` (acronyms are written like `Json`, `Utf8`, `Http`), and `DateTime.Nano()` is `DateTime.Nanosecond()` (like `Millisecond()`)
- The types the standard library uses inside `Regex`, `Toml`, `Json` and `DateTime` (`Regex.Node`, `Regex.CharClass`, `Regex.Parser`, `Regex.Compiler`, `Regex.Thread`, `Toml.Parser`, `Json.Parser`, `DateTime.Reader`) are private now. They were public only by the capital letter of their names, and nothing was meant to use them
- `Unsafe.Alloc` goes through the runtime (`zevic_calloc`) instead of calling `calloc` with 64-bit sizes, so it also works where `size_t` is 32 bits (wasm32, 32-bit targets)
- Fields of a `class` or `struct` are declared with `let` or `mut`, like variables: `let name: String`, `mut count: I64 = 0`, `static let Limit: I64 = 10`. A `let` field can be set only in `Init`. **Breaking:** the old form `name: Type` is now an error; write `mut name: Type` (the same meaning). The fields of an `extern struct` are unchanged
- `unsafe fn` (top-level functions and methods): the body is `unsafe`, and it can be called only from `unsafe` code. It cannot be used as a value, and an interface method cannot be `unsafe`
- `unsafe { ... }` blocks and manual memory (proposal 0011): `Zevic.Unsafe` has `Alloc<T>(n)`, `Free(p)` and `Cast<U>(p)`, and a pointer `*T` has `Read(i)`, `Write(i, v)`, `Offset(n)` and `IsNull()`. They work only inside `unsafe`; `T` cannot hold a reference the GC manages (`String`, classes, `Array`, functions…). `unsafe` is no longer only a reserved word
- `Printf`, `Eprintf` and `Text.Format` accept `%{Type}` (`%{I32}`, `%.2{F64}`, `%{String}`, `%{Bool}`…) besides `%d`, `%s` and the rest; both can be mixed in one format. The argument must be exactly that type, checked at compile time

## 0.4.8
- `zevic_rt.c` builds for WebAssembly (wasm32-wasi, `__wasi__`): no collector, no threads, sockets, processes or temporary files. It is what the playground on the site runs (together with `zevic` itself, built from `bootstrap/zevic.ll`)
- `zevic` accepts Zig as the C compiler (`ZEVIC_CLANG=/path/to/zig`, run as `zig cc`, LLVM triples turned into zig targets). With `--target`, the Zig installed next to zevic (`<home>/zig/zig`) is used when no compiler is named.
- `install.sh --with-zig` and `install.ps1 -WithZig` (asked when interactive, off by default) install Zig, checked against ziglang.org's SHA-256, for `--target`. `--no-zig`/`-NoZig` skip the question; `--zig-version`/`-ZigVersion` pick another Zig. The Windows setup has an unchecked "Install Zig" task (`/TASKS="zig"` when silent).
- `zevic --target <name|triple>` builds for another system (proposal 0010, first step): `linux-x64`, `linux-arm64`, `macos-x64`, `macos-arm64`, `windows-x64`, `windows-arm64`, `host`, or an LLVM triple. `--sysroot <dir>` (or `ZEVIC_SYSROOT`) gives the C headers and libraries of the target; a `ZEVIC_CLANG` that knows the target, such as a wrapper around `zig cc`, works too. The size of `CLong`, the `.exe` suffix, `-lws2_32` and the cached runtime objects follow the target. `--test` cannot be combined with `--target`
- `zevpm build --target <name>` builds for another system into `build/<name>/`; `run` and `test` refuse `--target`, because they start the program here
- Releases: archives and installers for Linux arm64 (`linux-arm64`, with a `.deb` for arm64), macOS Intel (`macos-x64`) and Windows on Arm (`windows-arm64`, with its installer) join Linux x64, macOS Apple silicon and Windows x64. The `.pkg` and the Windows installer carry the platform in their file name
- `zevic --lib` on Windows makes the static library with `llvm-lib` first (then `llvm-ar`, then `ar`), also when clang is found through PATH. The `ar` that was picked up there wrote an empty symbol table for Windows on Arm objects, so the library could not be linked

## 0.4.7

- zevpm: `[native]` in `zevic.toml` accepts `lib_dirs`, `include_dirs` and `defines` (as the specification says), not only `libs`. They become `-L`, `-I` and `-D`; a relative directory is relative to the package that names them, an absolute one is used as it is, and the keys of dependencies are used too
- `Zevic.Http`: an `https://` address is still an error, but the message now points to the Curl package (`zevpm get zevic-lang/curl`). The documentation says what each is for: `Zevic.Http` for servers and plain HTTP without dependencies, `Curl` for HTTPS

## 0.4.6

- Examples: every example under `examples/` is now a package of its own (`zevic.toml`, `src/Main.zev`, `native/` for C and C++ files); run one with `zevpm run` inside its directory
- Error messages: after an unknown name, an unknown function or a missing module member, the compiler suggests the closest name (`note: did you mean `Println`?`)
- Error messages: `null` explains that Zevic has no null and points to `Option`; passing a number, `Bool` or `Char` where a `String` is expected suggests string interpolation
- Error messages: a function that does not end with a value points at its closing `}` instead of the opening `{`
- Error messages: after an unterminated string the compiler reports that error alone, not the parse errors that follow from it

## 0.4.5

- Termux and other systems without a writable `/tmp`: the compiler writes its process output under `$TMPDIR` (falling back to `/tmp`). Before, every process call failed there and clang was reported as not found
- Local builds: `make` produces `build/zevpm` (was `build/zevpm2`); the internal seed compiler moved to `build/bootstrap/zevicc`

## 0.4.4

- Windows: threads started by `Thread.Spawn` (and `Async.Spawn`) register with the Boehm GC, so they can allocate and be collected safely
- Optimisation: `zevic` and `zevpm` build with `-O0` by default (fast builds for development). `zevpm build --release` keeps `-O2`; `zevic -O2` opts in explicitly

## 0.4.3

- `<`, `<=`, `>` and `>=` work on a struct or class that implements `Comparable`: they call its `Compare` method
- `==` on a struct that implements `Equatable` calls its `Equals` method (it used to compare the fields)
- Usage messages name `zevic`
- `Async.Spawn` now starts its task on a `Thread.Thread` (detached), and `Thread` has `Detach()`

## 0.4.2

Threads and arbitrary-precision integers, and the specification brought up to date with the implementation.

- `Zevic.Thread`: OS threads that can be waited for. `Thread.Spawn(f)` starts a function on a new thread and returns a `Thread.Thread`; `Join()` waits for it (joining twice is a Panic); `Thread.Yield()` gives up the time slice
- `Zevic.BigInt`: integers of any size, as the `BigInt.BigInt` type. `FromI64`, `Parse`, `Add`, `Sub`, `Mul`, `DivRem` (truncated toward 0), `Pow`, `Neg`, `Abs`, `IsZero`, `ToString`, `ToI64` (an `Err` when out of range), `Equals` and `Compare`. It implements `Equatable` and `Comparable`
- Specification (`docs/spec/zevic-spec.md`): concurrency uses OS threads; `Integer` is replaced by `Zevic.BigInt`; the open items that the implementation has settled are removed; the `Net`, `Thread` and `BigInt` sections describe the implemented APIs
- Known gap (fixed in Unreleased): `<` on a struct that implements `Comparable` was not generated.

## 0.4.1

Standard library growth, and examples for other languages.

Language and prelude:

- `Text.Format("%5d|%-8s|%.2f", ...)` (proposal 0008): C-style formatting that returns a `String`. Like `Printf`, the format is a string literal and the compiler checks the number and the types of the values. `Printf` / `Eprintf` / `Format` now also accept `%o %e %E %g %G`. Both compilers implement it; the runtime collects the pieces in a per-thread buffer
- `StringBuilder` in the prelude
- `Iterable`: `Take` `Skip` `TakeWhile` `SkipWhile` `FlatMap` `Zip` `Chunk` `Partition` `GroupBy` `Distinct` `Min` `Max` `MinBy` `MaxBy`; `Array`: `Repeat` `Reversed` `Sorted` `SortedBy` `Swap` `Fill` `RetainWhere` `IndexWhere` `BinarySearch`; `Map`: `GetOr` `GetOrInsert` `Update` `Extend` `RemoveWhere` `Entries` `FromPairs`; `Set`: `FromArray` `AddAll` `Union` `Intersect` `Difference` `SymmetricDifference` `IsSubset` `IsSuperset` `IsDisjoint` `Equals`
- `Text`: UTF-8 aware `ToChars` `FromChars` `CharAt` `SliceChars` `Reverse`, `PadLeft` `PadRight` `Center`, `TrimPrefix` `TrimSuffix` `IsBlank` `LastIndexOf` `Count` `SplitN` `Words` `ReplaceFirst` `EqualsIgnoreCase` `Capitalize` `Truncate`; `StartsWith` / `EndsWith` compare bytes (they panicked on some non-ASCII text)

New modules:

- `Zevic.Chars`, `Zevic.Path`, `Zevic.Bytes`, `Zevic.Encoding` (hex, Base64, URL, form), `Zevic.Digest` (CRC-32, Adler-32, SHA-256, HMAC-SHA-256; checked against the NIST and RFC 4231 vectors)
- `Zevic.DateTime` (calendar, fixed-offset zones, arithmetic, ISO 8601 and pattern formatting and parsing), `Zevic.Log` (levels, text and JSON lines, fields, sinks), `Zevic.Cli` (flags, options, positionals, subcommands, generated help)
- `Zevic.Regex` (Pike VM: groups, named groups, lazy repeats, replace, split), `Zevic.Csv` (RFC 4180), `Zevic.Toml` (TOML 1.0)
- `Zevic.Net`: TCP streams and listeners, UDP sockets, `Resolve`, timeouts
- archives: `Zevic.Deflate` / `Zlib` / `Gzip` (RFC 1951/1950/1952, with a decompression size limit), `Zevic.Zip` and `Zevic.Tar` (read, write, extract with zip-slip protection, `ZipDir` / `Unzip` / `TarDir` / `Untar`, `.tar.gz`)
- `Fs`: `ReadBytes` `WriteBytes` `AppendBytes` `ReadLines` `WriteLines` `Size` `ModifiedMillis` `IsSymlink` `Copy` `CreateDirAll` `RemoveAll` `Walk` `CopyDir` `MakeTempDir`; `Env.OS`; `Json.Quote`

Tools and examples:

- the C implementation (`zevic0/`, the C `zevpm/`) moved to its own repository, zevic-lang/zevic-c. This repository builds with `make` from `bootstrap/zevic.ll` and clang alone (the seed compiler builds `tools/zevic1`); `make bootstrap` checks the fixed point; CI no longer needs a C compiler for Zevic

- `zevic --lib --pic` (also in `zevic1`): the library archive is position independent, so it can go into a shared library (Python `ctypes`)
- `examples/interop/`: C++, Rust, Go and Python call a Zevic library, and Zevic calls Rust and C++ (`make test-interop`)
- `zevfmt` compares operators by bytes, so non-ASCII sources no longer panic

Known limits: DateTime zones are fixed offsets only; TOML date-times stay as text; regex flags apply to the whole pattern; the Windows branches of `Path` and the runtime are not run on Windows here (CI covers them).

## 0.4.0

Self-hosting: the compiler is written in Zevic.

- `zevic1` (`tools/zevic1/`, about 13,000 lines of Zevic) is a complete port of `zevic0`: lexer, parser, module resolution, type checking, LLVM IR generation and the clang driver. It compiles every program the C compiler does: all 99 golden tests pass with it
- bootstrap: `zevic` (C) builds `zevic1`, `zevic1` builds `zevic2`, `zevic2` builds `zevic3`, and all of them write byte-identical LLVM IR (`make bootstrap`). That IR is committed as `bootstrap/zevic.ll`: `tools/bootstrap-build.sh` rebuilds the compiler from it with clang alone, no C compiler for Zevic needed. CI checks all of this on every push (Linux: also the committed IR and the golden tests with the self-hosted compiler; macOS and Windows: the fixed point and the golden tests)
- the standard library's files are named `Zevic/<file>` in panic locations, so the IR does not depend on where Zevic is installed
- `make zevic1`, `make bootstrap`, `make bootstrap-update` (after changing the compiler), `make test-selfhost`

Other changes in this release:

- the release archive works with only `bin` on PATH, from any directory: the executables are tested in that setting (a directory name with a space, started by name and by full path), on Linux, macOS and Windows
- Windows: names are UTF-8 throughout. `zevic` and the runtime read the command line, the environment, the program path and the files through the wide-character functions, so non-ASCII user names and folders work (before, the ANSI code page and UTF-8 were mixed)
- `zevic` says where it looked when it cannot find the standard library and the runtime
- the tests are written in C (`tests/zevtest.c`) instead of Python; the repository no longer contains any Python (`tools/release_notes.c` and `tools/gen_convert.c` replace the scripts)
- the self-hosting compiler (`zevic1`) is part of this release (see above)

- the standard library is now a real package, `Zevic` (`packages/Zevic/` with a `zevic.toml` and `src/`), instead of a flat `stdlib/` directory. The compiler finds it through `ZEVIC_HOME` / `share/zevic/packages/Zevic`; `zevic --print-stdlib` prints its directory; zevpm checks a package's `zevic = ">=..."` against the version of the `Zevic` package. Release archives carry `packages/Zevic/`
- release notes: `tools/release_notes.c` builds them from `CHANGELOG.md` and the commits since the previous tag; CI uses them as the body of every GitHub release (and no longer uses generated notes)
- proper releases: every release has the archives (with `install.sh` / `install.ps1` inside), a Debian package (`zevic_<version>_amd64.deb`), a macOS installer (`.pkg`), the standalone installers, `SHA256SUMS.txt` and notes with a download table; CI installs each of them and runs a program from the installed copy (`packaging/`)

- union types (proposal 0007): `A | B | C`, Kotlin style. Members convert to the union and a union converts to a larger union; `x is T` / `x !is T`; smart casts for non-`mut` locals (`if`/`else`, `&&`, `||`, early `return`); `match` type patterns (`n: I32 =>`, `_: Error =>`) with exhaustiveness checking; `if`/`match` branches convert to the expected union. No `==` or `${}` on unions. zevfmt keeps `A | B` in type arguments together

## 0.3.1

Small language and library additions, and the first Zevic tools. (zevfmt, loop labels, async and HTTP also arrive in this release.)

- `Zevic.Random` (proposal 0005): SplitMix64 `Rng` (`New(seed)`, `Seeded()`, `Int(low, high)` without bias, `Float`, `Bool`, `NextU64`), `Shuffle` and `Pick`; the same seed gives the same numbers everywhere; not for secrets
- `Zevic.Json` (proposal 0006): `Value` (`Null` `Bool` `Number` `Str` `List` `Object`) with `AsBool` `AsF64` `AsI64` `AsString` `AsArray` `AsObject` `Get` `At`; `Parse` (RFC 8259, errors with line and column, 512 levels of nesting), `Stringify` and `Pretty`; objects keep the order of their keys

- `xs[i].F = v` and `xs[i].F += v` work on a `mut` array whose elements are classes or structs (proposal 0004); a struct element is changed and stored back, so its array and index must be simple expressions
- the specification's appendix B is the working wordcount example; a test keeps them equal
- fixes found by the first CI runs: `Http.Server.Close` now stops a waiting `accept` on macOS and Windows too (the listener is polled in short slices); the runtime includes `winsock2.h` before `windows.h`; the Boehm GC no longer asks for executable pages (macOS/arm64 aborted); the collector is built without its Windows message box (it needed user32); on Windows `Fs.Remove` removes directories, `Fs.Rename` replaces an existing file and `Process.Run` of a missing program gives exit code 127, as on POSIX; zevpm builds Windows paths with `/`, keeps its git cache directory names short and starts programs without cmd.exe (command lines are quoted correctly, and read-only files such as git objects can be removed); the test runners time out instead of hanging

Stage 7, first part: zevpm and zevfmt are written in Zevic.

- `zevfmt` (`tools/zevfmt/`): `zevfmt file` prints the formatted source, `zevfmt -w path...` rewrites files, `zevfmt -check path...` lists files that are not formatted (exit code 1). It keeps comments and line breaks, fixes indentation (4 spaces), spacing, blank lines, trailing commas in multi-line lists and the order of imports; it refuses files that do not parse. Formatting is idempotent and never changes the AST (tested on the whole repository); `zevpm fmt` uses it. `make fmt` / `make fmt-check`
- `for (k, v in map)` now gives the (key, value) pair, as the specification says (it used to give an index and a pair)
- loop labels (proposal 0001): `outer@ for (...) { ... break@outer ... continue@outer ... }` for `while`, `loop` and `for`; `defer` runs on the way out; labels do not cross lambdas
- async (proposal 0002): `async { ... }` and `await e` (reserved words now), `Zevic.Async` with `Task`, `Spawn`, `Channel` and `Mutex`; tasks are threads, the collector and the runtime are built with thread support; an `async` block cannot use a `mut` local of the surrounding function (unless it is a class value)
- HTTP (proposal 0003): `Zevic.Http` with `Get`, `Post`, `Send` (plain `http://`, `Content-Length`, chunked and read-to-close bodies, 16 MiB limit, 30 s timeout; no TLS, no redirects) and `Listen` / `Server.Serve` / `Close` (a task per connection). The runtime gets small `zevic_net_*` socket functions (POSIX; Winsock written but not tested), and system calls that the collector interrupts are retried
- `Text.Repeat` takes linear time (it was quadratic)
- fix: `Option<Unit>` (an enum whose payloads are all empty) no longer produces invalid IR
- the Zevic sources of the repository are formatted with zevfmt; CI checks it

- `tools/zevpm/` is a Zevic package (the first real program of the language). It passes the same integration tests as the C version (`zevpm/`, now frozen); the release ships the Zevic one
- `Process.Inherit` (run a program with the shared standard input and output), `Fs.Rename`, `Env.ExePath`, `Env.CurrentDir`, `Array.Contains` and `Array.IndexOf`

## 0.3.0

Stage 6: tools and the second tier of the standard library.

- `zevpm`: `new`, `init`, `build [--release]`, `run [-- args]`, `test [filter]`, `clean`, `get`, `remove`, `update` (`fmt` waits for zevfmt)
- `zevic.toml` (`[package]`, `[deps]`, `[native]`); dependencies from `git` (tag, branch or commit) or a local `path`; downloads are cached in `~/.zevpm` (`ZEVPM_HOME`), the exact commits go to `zevic.lock`; dependencies of dependencies are fetched too, and two different versions of one package are an error; a dependency's `native/` files are built with the program
- `kind = "lib"`: `zevic --lib` makes a static library (with the runtime and the collector inside) and `--emit-header` its C header; `zevpm build` puts them in `build/` and `build/include/`
- tests: `test "name" { }` blocks and `_test.zev` files (ignored in normal builds), `zevic --test`, `Zevic.Test` (`Equal` `NotEqual` `True` `False` `Some` `None` `Ok` `Err` `Panics` `Fail`); a panic inside a test fails only that test; failures show the file and line of the assertion
- `fn Main(args: Array<String>)`
- `Array.Sort`, `Array.SortBy` (stable) and `Array<String>.Join`
- standard library: `Zevic.Math`, `Zevic.Env`, `Zevic.Text`, `Zevic.Time`, `Zevic.Fs`, `Zevic.Process`, and reading from standard input in `Zevic.Console`
- examples 07 to 10 and `examples/apps/wordcount` (a zevpm package with tests); `tests/zevpm_test.py` and `tests/examples_test.py`

## 0.2.0

Stage 5: closures and memory.

- lambdas and closures: `(x: I32) => x + n`, `fn(I32) -> I32` types, named functions as values; captured variables are shared (a counter made by `MakeCounter()` keeps its own state); the type of a lambda parameter must be written
- `defer`, and `params` (a parameter that collects the trailing arguments into an array)
- `Iterable` gets `Each`, `EachIndexed`, `Map`, `Filter`, `Reduce`, `Find`, `Any`, `All`, `Count`
- garbage collection: the runtime allocates through the Boehm collector (vendored in `runtime/third_party/bgc`, bdwgc v8.2.12)
- the driver compiles the runtime and the collector once into a cache (`~/.cache/zevic`, `%LOCALAPPDATA%\zevic\cache` on Windows, or `ZEVIC_CACHE`); the second build of a program takes a fraction of a second
- C callbacks: a named function or a lambda that captures nothing can be passed to C as a `fn` type (`qsort`)
- `Handle<T>`: lets C hold a number for a Zevic object (`Handle.New`, `h.Id()`, `Handle.Get<T>(id)`, `h.Release()`); registered objects are kept alive
- a number literal that must infer a type parameter waits for the other arguments (`a.Reduce(0, f)`)

## 0.1.0

Stage 4: classes, interfaces and C.

- C interop: `extern "C" { fn ... }`, C types (`CInt`, `CLong`, `CSizeT`, `CDouble`, `CString`, `CVoid`, `*T`), conversions (`x.ToCInt()`, `c.ToI32()`, `ToCIntWrap()`, `"..".ToC()`, `String.FromC`, `String.FromCLossy`), `NewString`, `Free`, `&x`, `Null`, `Array.Ptr()`, variadic C functions, `extern struct`
- `export "C"` functions, `--emit-header` writes a C header for them
- link C and C++ files (`.c`, `.cpp`, `.o`, `.a`), `-I` `-D` `-L` `-l`, `--cc`, `--cxx`
- `interface`: required methods, default methods, extending interfaces, interface values (a class is referenced, a `struct` or `enum` is copied to the heap) and dynamic calls
- generic constraints (`<T: Comparable + Hashable>`)
- standard `Equatable`, `Hashable`, `Comparable`, `Iterator`, `Iterable`; the built-in types satisfy the first three
- `for (x in v)` over anything with `Iter()`; `Array` is `Iterable`
- `Map<K, V>` (insertion ordered) and `Set<T>`, written in Zevic
- an unsuffixed number literal becomes the C type that is expected (`let n: CInt = 5`)
- a `loop` without `break` has type `Never`

## 0.0.3

Stage 3: data.

- `struct`, `class` and `enum` (positional and named-field variants, `match` with guards, ranges and nested patterns, exhaustiveness check)
- `Option` and `Result` written in Zevic (`Zevic.Core`), the `?` operator, `Context`, `Error` and `ErrorKind`
- `Array<T>` written in Zevic on top of `Intrinsics.Buf<T>`; `a[i]`, `a[i] = v`, `[1, 2, 3]` and `for (x in a)` / `for (i, x in a)`
- generics with monomorphisation (no constraints yet)
- tuples and tuple patterns
- `==` and `!=` for structs, tuples, enums, arrays and classes (`Equals` method or reference)
- conversions that can fail return `Result` (`I64.ToI32()`, `String.ToI32()`, `String.ToF64()`, ...), `WrapAdd` / `WrapSub` / `WrapMul`, `Clamp`
- F64 is printed the short way (`1000.0`, `0.1`)
- spec: how a variant with named fields is built

## 0.0.2

Stage 2: numbers, control flow and functions (FizzBuzz, factorial, primes); overflow checks, `Panic`, `Printf`.

## 0.0.1

Stage 1: Hello World. zevic0, the first compiler (written in C), emits textual LLVM IR and builds it with clang.
