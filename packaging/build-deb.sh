#!/usr/bin/env bash
# Builds dist/safe-disk-cleaner_<version>_<arch>.deb  (native package for the build machine's architecture)
# Usage:  bash packaging/build-deb.sh          (no root needed; needs cmake + CutefishToolkit)
set -euo pipefail

ROOT="$(cd "$(dirname "$(readlink -f "$0")")/.." && pwd)"
APP_ID="io.github.cyb3rl00m.SafeDiskCleaner"
VERSION="$(sed -n 's/.*kVersion = "\([0-9.]*\)".*/\1/p' "$ROOT/src/version.cpp")"
PKG="safe-disk-cleaner"
ARCH="$(dpkg --print-architecture)"
OUT="$ROOT/dist"
BUILD="$ROOT/build/deb"
STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT
chmod 755 "$STAGE"

echo "==> Building $PKG $VERSION ($ARCH)"
rm -rf "$BUILD"
cmake -S "$ROOT" -B "$BUILD" -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_INSTALL_PREFIX=/usr -DBUILD_TESTING=OFF
cmake --build "$BUILD" -j"$(nproc 2>/dev/null || echo 2)"

# --- files (same layout as an install into /usr) ---------------------------
DESTDIR="$STAGE" cmake --install "$BUILD" --prefix /usr
install -d "$STAGE/usr/share/doc/$PKG"
install -m 644 "$ROOT/README.md"    "$STAGE/usr/share/doc/$PKG/README.md"
install -m 644 "$ROOT/CHANGELOG.md" "$STAGE/usr/share/doc/$PKG/CHANGELOG.md"
install -m 644 "$ROOT/LICENSE"      "$STAGE/usr/share/doc/$PKG/copyright"

# --- control -----------------------------------------------------------------
SIZE_KB="$(du -sk "$STAGE" | cut -f1)"
install -d "$STAGE/DEBIAN"
cat > "$STAGE/DEBIAN/control" <<EOF
Package: $PKG
Version: $VERSION
Section: utils
Priority: optional
Architecture: $ARCH
Installed-Size: $SIZE_KB
Depends: cutefish-toolkit, pkexec | policykit-1, libc6, libstdc++6
Suggests: flatpak, snapd
Maintainer: cyb3rl00m <https://github.com/cyb3rl00m>
Homepage: https://github.com/Nathaniel4JC/safe-disk-cleaner
Description: see where disk space is wasted and what is safe to delete
 Safe Disk Cleaner finds wasted space on Linux systems — old kernels,
 package caches, old Snap versions, unused Flatpak runtimes, an oversized
 journal, crash dumps, old logs, stale picture previews, app caches and the
 Trash — and explains each one in plain language: what it is, why it grows,
 whether it is safe to delete and exactly which command will run. This is
 the native Cutefish Toolkit edition. System work goes through a small
 pkexec helper that re-validates every operation.
EOF

# --- build -------------------------------------------------------------------
mkdir -p "$OUT"
DEB="$OUT/${PKG}_${VERSION}_${ARCH}.deb"
dpkg-deb --root-owner-group --build "$STAGE" "$DEB" >/dev/null
echo "==> $DEB"
