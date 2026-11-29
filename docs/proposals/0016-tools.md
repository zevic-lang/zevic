# Proposal 0016: `zevdoc`, `zevpkg`, `zevls` and `zevpm check`

- Status: accepted (2026-11-29; implemented)
- Date: 2026-11-29

## Proposal

- **`zevdoc`** writes documentation from the `//` or `///` comments above public (capitalised) declarations: HTML (with a filter box and dark mode) or Markdown (`--format md`). `--check` lists public names with no comment and exits 1. `[doc]` in `zevic.toml`: `title`, `source_url`, `intro`.
- **`zevpkg`** packs a built program: `tar`, `zip`, `deb`, `all`, and `sums` (`SHA256SUMS.txt`), into `dist/<name>-<version>-<platform>.*`. `[dist]` in `zevic.toml`: `name`, `summary`, `description`, `maintainer`, `license`, `homepage`, `depends`, `files`. It is the packaging that `zevic` itself uses, for anyone's program.
- **`zevls`** is a language server (LSP over stdin and stdout): errors (from `zevpm check`, on a copy of the package with the text of the open files), completion, hover, go to definition, document symbols, formatting (`zevfmt`). The index is the standard library and the package's `src`.
- **`zevpm check`** prints the compiler's errors as `file:line:col: error: message` and builds nothing.

The tools share `tools/common`, the `Tools` library (`Tools.Os`, `Tools.Scan`), as a `path` dependency. `[image]`, `[doc]` and `[dist]` are accepted (and ignored) by `zevpm`.

## Not in this proposal

- Rename, find references and semantic highlighting in `zevls` (it needs the compiler to keep its tables, not a text scan); a debugger adapter; coverage, fuzzing and benchmark tools.
