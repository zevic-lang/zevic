# Proposal 0015: `zevup` (versions of Zevic)

- Status: accepted (2026-11-29; implemented)
- Date: 2026-11-29

## Motivation

Zevic is before 1.0 and releases break things on purpose. A project must be able to say "this builds with 0.5.2" and a person must be able to have both 0.5.2 and 0.6.0.

## Proposal

```
zevup install [version|latest]    zevup use <version>    zevup list    zevup list-remote
zevup uninstall <version>         zevup run <version> <command...>    zevup which    zevup show
```

- Home is `~/.zevic` (or `$ZEVUP_HOME`): `versions/<v>/` holds a release as the archive made it, `bin/` links to the active one (copies on Windows), `current` names it.
- A release is `zevic-<version>-<platform>.tar.gz|zip` from GitHub Releases; `SHA256SUMS.txt` is checked, and a mismatch is refused. `$ZEVUP_MIRROR` is a URL or a directory with `v<version>/<archive>`, for offline use and tests.
- `.zevic-version` in a project (or a parent directory) is the version `zevup run` and `zevup show` use.
- `zevup` links every tool of the release (`zevic`, `zevpm`, `zevfmt`, `zevimg`, `zevdoc`, `zevpkg`, `zevls`) that the archive contains.

## Not in this proposal

- Switching automatically when entering a directory (a shell hook), and installing from source.
