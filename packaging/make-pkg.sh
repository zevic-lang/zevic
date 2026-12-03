#!/bin/sh
# Build a macOS .pkg from an unpacked release directory.
#   sh packaging/make-pkg.sh RELEASE_DIR OUT_DIR
# Installs into /usr/local/zevic and links the tools into /usr/local/bin.
set -eu
SRC="$1"; OUT="$2"
case "$(uname -m)" in arm64|aarch64) PLATFORM=macos-arm64 ;; *) PLATFORM=macos-x64 ;; esac
VERSION="$(cat "$SRC/VERSION")"
ROOT="$(mktemp -d)"
SCRIPTS="$(mktemp -d)"
mkdir -p "$ROOT/usr/local/zevic"
cp -R "$SRC/bin" "$SRC/packages" "$SRC/runtime" "$SRC/examples" "$SRC/LICENSE" "$SRC/README.md" "$SRC/CHANGELOG.md" "$SRC/VERSION" "$ROOT/usr/local/zevic/"
cat > "$SCRIPTS/postinstall" <<'PI'
#!/bin/sh
mkdir -p /usr/local/bin
for t in zevicc zevpm zevfmt zevup zevimg zevdoc zevpkg zevls; do ln -sf /usr/local/zevic/bin/$t /usr/local/bin/$t; done
# zevic is the old name of zevicc, for now
ln -sf /usr/local/zevic/bin/zevicc /usr/local/bin/zevic
exit 0
PI
chmod +x "$SCRIPTS/postinstall"
mkdir -p "$OUT"
pkgbuild --root "$ROOT" --scripts "$SCRIPTS" --identifier dev.zevic.zevic --version "$VERSION" --install-location / "$OUT/zevic-${VERSION}-${PLATFORM}.pkg"
rm -rf "$ROOT" "$SCRIPTS"
