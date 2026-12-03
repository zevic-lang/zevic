#!/bin/sh
# Build a .deb from an unpacked release directory.
#   sh packaging/make-deb.sh RELEASE_DIR OUT_DIR
set -eu
SRC="$1"; OUT="$2"
ARCH="$(dpkg --print-architecture)"   # amd64 or arm64
VERSION="$(cat "$SRC/VERSION")"
ROOT="$(mktemp -d)"
mkdir -p "$ROOT/usr/lib/zevic" "$ROOT/usr/bin" "$ROOT/DEBIAN"
cp -R "$SRC/bin" "$SRC/packages" "$SRC/runtime" "$SRC/examples" "$SRC/LICENSE" "$SRC/README.md" "$SRC/CHANGELOG.md" "$SRC/VERSION" "$ROOT/usr/lib/zevic/"
for t in zevicc zevpm zevfmt zevup zevimg zevdoc zevpkg zevls; do ln -s "../lib/zevic/bin/$t" "$ROOT/usr/bin/$t"; done
# zevic is the old name of zevicc, for now
ln -s zevicc "$ROOT/usr/bin/zevic"
SIZE="$(du -sk "$ROOT/usr" | cut -f1)"
cat > "$ROOT/DEBIAN/control" <<CTL
Package: zevic
Version: $VERSION
Section: devel
Priority: optional
Architecture: $ARCH
Depends: clang (>= 1:15)
Installed-Size: $SIZE
Maintainer: rimsky-yamatov <ja.yamatov.dev@gmail.com>
Description: Zevic programming language: compiler, package manager and formatter
 zevic compiles Zevic to LLVM IR and builds it with clang; zevpm is the
 package manager and zevfmt the formatter; zevup, zevimg, zevdoc, zevpkg and zevls are the version manager, the boot-image builder, the documentation generator, the packager and the language server. The standard library is the
 Zevic package.
CTL
mkdir -p "$OUT"
dpkg-deb --root-owner-group --build "$ROOT" "$OUT/zevic_${VERSION}_${ARCH}.deb"
rm -rf "$ROOT"
