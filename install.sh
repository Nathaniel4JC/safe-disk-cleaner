#!/usr/bin/env bash
# Builds and installs Safe Disk Cleaner (Cutefish Toolkit edition) from source into /usr/local.
#
#   sudo bash install.sh                  # installs into /usr/local
#   sudo PREFIX=/opt/sdc bash install.sh  # or somewhere else
#
# Requirements: a C++20 compiler, CMake 3.16+, pkexec (polkit) and the Cutefish Toolkit
# (CutefishToolkit CMake package / cutefish-toolkit).
set -euo pipefail

APP_ID="io.github.cyb3rl00m.SafeDiskCleaner"
SRC="$(cd "$(dirname "$(readlink -f "$0")")" && pwd)"
PREFIX="${PREFIX:-/usr/local}"
PREFIX="${PREFIX%/}"
# polkit only reads actions from this folder, whatever the prefix is
POLKIT_DIR="/usr/share/polkit-1/actions"

if [[ $EUID -ne 0 ]]; then
    echo "Please run with sudo:  sudo bash install.sh"
    exit 1
fi
if [[ "$PREFIX" != /* || "$PREFIX" == *[[:space:]#]* ]]; then
    echo "PREFIX must be an absolute path without spaces, e.g. /usr/local"
    exit 1
fi
if command -v dpkg-query >/dev/null \
   && dpkg-query -W -f='${Status}' safe-disk-cleaner 2>/dev/null | grep -q "ok installed"; then
    echo "Safe Disk Cleaner is already installed as a .deb package."
    echo "Use that (update it with a newer .deb), or remove it first:  sudo apt remove safe-disk-cleaner"
    exit 1
fi

remove_from() {   # remove an install.sh installation from prefix $1
    local p="$1"
    rm -rf "$p/lib/safe-disk-cleaner"
    rm -f "$p/libexec/safe-disk-cleaner-helper" \
          "$p/bin/safe-disk-cleaner" \
          "$p/share/applications/$APP_ID.desktop" \
          "$p/share/metainfo/$APP_ID.metainfo.xml" \
          "$p/share/polkit-1/actions/$APP_ID.policy" \
          "$p/share/icons/hicolor/scalable/apps/$APP_ID.svg" \
          "$p/share/icons/hicolor/256x256/apps/$APP_ID.png"
}

if ! command -v cmake >/dev/null; then
    echo "CMake is required to build Safe Disk Cleaner. Install cmake and a C++20 compiler first."
    exit 1
fi

echo "==> Building Safe Disk Cleaner with the Cutefish Toolkit"
BUILD="$(mktemp -d)"
trap 'rm -rf "$BUILD"' EXIT
if ! cmake -S "$SRC" -B "$BUILD" -DCMAKE_BUILD_TYPE=RelWithDebInfo \
        -DCMAKE_INSTALL_PREFIX="$PREFIX" -DBUILD_TESTING=OFF; then
    echo
    echo "CMake could not find the Cutefish Toolkit (CutefishToolkit)."
    echo "Install the cutefish-toolkit package (headers, libraries and CMake files) and try again."
    exit 1
fi
cmake --build "$BUILD" -j"$(nproc 2>/dev/null || echo 2)"

# Version 1.0.0 of the original Python installer used /usr; clear that old layout out of the way.
if [[ "$PREFIX" != "/usr" && -e /usr/lib/safe-disk-cleaner ]]; then
    echo "==> Removing an older Safe Disk Cleaner install from /usr"
    remove_from /usr
fi

echo "==> Installing files to $PREFIX"
remove_from "$PREFIX"
DESTDIR="" cmake --install "$BUILD" --prefix "$PREFIX"

# The polkit policy names the exact helper path, so point it at this prefix.
install -d -m 755 "$POLKIT_DIR"
sed "s#/usr/libexec/safe-disk-cleaner-helper#$PREFIX/libexec/safe-disk-cleaner-helper#" \
    "$SRC/data/$APP_ID.policy" > "$POLKIT_DIR/$APP_ID.policy"
chmod 644 "$POLKIT_DIR/$APP_ID.policy"
# polkit only reads /usr/share/polkit-1/actions; keep a copy under another prefix from confusing things.
if [[ "$PREFIX" != "/usr" ]]; then
    rm -f "$PREFIX/share/polkit-1/actions/$APP_ID.policy"
    rmdir -p --ignore-fail-on-non-empty "$PREFIX/share/polkit-1/actions" 2>/dev/null || true
fi

for dir in "$PREFIX/share/icons/hicolor" /usr/share/icons/hicolor; do
    [[ -f "$dir/icon-theme.cache" ]] && gtk-update-icon-cache -q -t "$dir" 2>/dev/null || true
done
update-desktop-database -q "$PREFIX/share/applications" 2>/dev/null || true

if [[ ":$PATH:" != *":$PREFIX/bin:"* ]]; then
    echo "Note: $PREFIX/bin is not in your PATH; start it from the app menu or run $PREFIX/bin/safe-disk-cleaner"
fi
echo "==> Done. Open “Safe Disk Cleaner” from your app menu, or run: safe-disk-cleaner"
echo "    To remove it later:  sudo bash uninstall.sh"
