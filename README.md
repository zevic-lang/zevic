# Zevic

Zevic is a small, easy-to-write native language that can use C code as it is.
It turns source code into **textual LLVM IR** and lets `clang` produce the machine code.

- Language specification: [`docs/spec/zevic-spec.md`](docs/spec/zevic-spec.md)
- Implementation plan: [`docs/plan.md`](docs/plan.md)
- The compiler is written in Zevic itself (`tools/zevicc/`). The first compiler, `zevic0`, written in C (C11), now lives in its own repository, [zevic-lang/zevic-c](https://github.com/zevic-lang/zevic-c) (split off in v0.4.1).

```
module Main

import Zevic.Console

fn Main() {
    Console.Println("Hello, World!")
}
```

## Direction: Raicho

Zevic uses LLVM (through `clang`) today. **In the future, the main backend will be [Raicho](https://github.com/raicho-ir/raicho)** (the IR is `raicho-ir`), and LLVM will no longer be the main way to produce code. The first part is there: `zevicc --backend raicho` writes Raicho IR directly and builds the program with `raicho cc` and [rcc](https://github.com/raicho-ir/rcc) (a C compiler and linker, also used for the runtime), with no LLVM and no clang. It is the git submodule `third_party/rcc`; `make raicho-toolchain` builds it. It passes all the golden tests on Linux. C++ files are built by the system C++ compiler (`clang++`, `g++` or `c++`, or `ZEVIC_CXX`), because rcc is a C compiler. It is not the default yet: it does not support `Unsafe.Asm`, `--freestanding` or `--target`. `zevicc --emit-rch` writes the Raicho IR text only. Work on the move is tracked in [`docs/plan.md`](docs/plan.md).

## Installing

Each of these installs clang together with zevic.

| OS | Command |
| --- | --- |
| Ubuntu / Debian | `curl -fsSL https://zevic-lang.github.io/zevic/zevic.gpg \| sudo tee /usr/share/keyrings/zevic.gpg >/dev/null`<br>`echo "deb [signed-by=/usr/share/keyrings/zevic.gpg] https://zevic-lang.github.io/zevic stable main" \| sudo tee /etc/apt/sources.list.d/zevic.list`<br>`sudo apt update && sudo apt install zevic` |
| Windows | `winget install zevic-lang.Zevic` (also installs `LLVM.LLVM`; the Visual Studio Build Tools are needed for linking) |
| macOS | the `.pkg` or `install.sh` from the [releases](https://github.com/zevic-lang/zevic/releases) (`brew install llvm` first) |

Maintainers: see [`packaging/README.md`](packaging/README.md) for how the apt repository and the winget manifests are published.

## Building

You need `make` and **clang 15 or newer**. The first compiler (the seed) is built by clang from the committed LLVM IR (`bootstrap/zevic.ll`). The C compiler is not needed.

### Installing LLVM (clang)

| OS | Command |
| --- | --- |
| Ubuntu / Debian | `sudo apt install clang` |
| Windows | `winget install LLVM.LLVM` (the MSVC libraries are needed too, so install the Visual Studio Build Tools as well) |
| macOS | `brew install llvm` |

`zevic` looks for clang in this order: `--cc`, the `ZEVIC_CLANG` environment variable, `clang` on `PATH`, and then the usual install locations (`C:\Program Files\LLVM\bin`, Homebrew, `/usr/lib/llvm-*/bin`).
If clang is missing or too old, it prints the installation instructions above and exits.

```sh
make            # builds build/zevicc, build/zevpm and build/zevfmt (build/bootstrap/zevicc is an internal seed)
make bootstrap  # checks that the compiler emits the same IR as bootstrap/zevic.ll (the fixed point)
make test       # runs the golden tests, the zevpm tests and the examples
./build/zevicc examples/01_hello/src/Main.zev -o hello && ./hello
```

## Usage

```sh
zevicc hello.zev -o hello                # build
zevicc hello.zev native/a.c -o hello     # build C files together (.c .cpp .o .a)
zevicc app.zev -Iinc -DDEBUG -L. -lfoo   # -I -D -L -l go straight to the compiler / linker
zevicc app.zev --emit-header zevic.h     # also write a C header for the export "C" functions
zevicc hello.zev --emit-ll -o hello.ll   # emit only the LLVM IR
zevicc --version
```

The standard library (the `Zevic` package, `stdlib/`: one directory per module, as in `stdlib/Zevic/Console/Console.zev`) and the runtime (`runtime/`) are looked up in `share/zevic/` next to the executable,
or where the `ZEVIC_HOME` environment variable points. No extra setup is needed when you run from the repository root.

## zevpm (packages and builds)

```sh
zevpm new myapp          # creates myapp/ with zevic.toml and src/Main.zev (--lib for a library)
cd myapp
zevpm run                # build and run (arguments: zevpm run -- a b)
zevpm test               # run the test blocks and _test.zev files (zevpm test name to filter)
zevpm get owner/name@v1.0.0   # add a git dependency (the commit goes in zevic.lock, cached in ~/.zevpm)
zevpm build --release    # output goes to build/ (a library gives a .a and include/<Name>.h)
```

`zevpm` calls `zevic`, so put it in the same directory (or on `PATH`, or point the `ZEVIC` environment variable at the compiler). Git dependencies need `git`.

## The runtime and the GC

The runtime and the Boehm GC (`runtime/third_party/bgc`) are written in C. They are compiled once, by the first build, and reused from
`~/.cache/zevic` (`%LOCALAPPDATA%\zevic\cache` on Windows; change it with `ZEVIC_CACHE`).

## Releases

Every time a build of `main` succeeds, `.github/workflows/ci.yml` publishes the Linux, macOS and Windows executables to GitHub Releases.

## Examples

- [`examples/`](examples/): Hello, FizzBuzz, factorial, a calculator, `interface`, working with C (`06_c_interop/`), working with other languages (`interop/`), files, external programs, statistics, collections (`07` to `10`), `async` (`11`), JSON (`13`) and a `zevpm` package (`apps/wordcount/`).
- Many more, each with its expected output, are in the [zevic-lang/examples](https://github.com/zevic-lang/examples) repository.

## Status

v0.4.1: types, `struct` / `class` / `enum`, union types (`A | B`, `is`, type patterns), `interface`, generics, closures, `defer`, the GC, working with C,
`test` blocks, loop labels (`break@name`), `async` / `await`, HTTP (the [`curl`](https://github.com/zevic-lang/curl) package is the client and [`httpd`](https://github.com/zevic-lang/httpd) the server), `zevpm` and the standard library (`Fs` `Env` `Text` `Math` `Time` `Process` `Random` `Json` `Path` `DateTime` `Regex` `Csv` `Toml` `Net` `Zip` `Gzip` and more) all work.
`zevfmt` (format with `zevfmt -w .`, check with `zevfmt -check .`) works too. The plan is in [`docs/plan.md`](docs/plan.md).

See [`CHANGELOG.md`](CHANGELOG.md) for how far the implementation has come.

## License

Apache-2.0 (`LICENSE`).
