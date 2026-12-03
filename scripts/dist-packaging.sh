#!/usr/bin/env sh
# Meson dist script: embed Meson-generated Fedora and Debian packaging files
# into the release tarball and remove the .in templates from the archive.

set -eu

if [ -f "$MESON_BUILD_ROOT/fedora/openbox.spec" ]; then
    mkdir -p "$MESON_DIST_ROOT/fedora"
    cp "$MESON_BUILD_ROOT/fedora/openbox.spec" "$MESON_DIST_ROOT/fedora/openbox.spec"
    rm -f "$MESON_DIST_ROOT/fedora/openbox.spec.in"
fi

if [ -f "$MESON_BUILD_ROOT/debian/control" ]; then
    mkdir -p "$MESON_DIST_ROOT/debian/source"
    for f in rules copyright openbox.install; do
        [ -f "$MESON_SOURCE_ROOT/debian/$f" ] && cp -p "$MESON_SOURCE_ROOT/debian/$f" "$MESON_DIST_ROOT/debian/$f"
    done
    if [ -f "$MESON_SOURCE_ROOT/debian/source/format" ]; then
        cp -p "$MESON_SOURCE_ROOT/debian/source/format" "$MESON_DIST_ROOT/debian/source/format"
    fi
    for f in "$MESON_BUILD_ROOT/debian/"*; do
        [ -f "$f" ] && cp "$f" "$MESON_DIST_ROOT/debian/"
    done
    rm -f "$MESON_DIST_ROOT/debian/"*.in
fi
