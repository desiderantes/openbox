#!/usr/bin/env sh
# Local review and release-prep script for Openbox.
# Runs the same build/test/install/dist matrix as .github/workflows/ci.yml.

set -eu

ROOT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
RUN_X11=0
NO_TESTS=0
DIST_MODE=0
DEB_MODE=0
RPM_MODE=0
DIST_OUT=""

usage() {
    cat <<'EOF'
Usage: scripts/review.sh [OPTIONS]

Run the local Openbox review matrix (GCC full, Clang full, ASan+UBSan,
GCC minimal, staged install + pkg-config validation, and meson dist).

Options:
  --x11           Also run live X11 integration tests (pipemenu, xinput2)
                  under xvfb-run or rootful Xwayland.
  --no-tests      Skip test execution in --dist, --deb, or --rpm modes.
  --dist [DIR]    Prepare a clean release tarball via 'meson dist' (requires
                  a clean git working tree) and copy it + .sha256sum to DIR
                  (default: ./dist).
  --deb [DIR]     Build Debian/Ubuntu .deb packages (openbox, libobt6,
                  libobrender34, openbox-dev) via dpkg-buildpackage and copy
                  them + SHA256SUMS to DIR (default: ./dist).
  --rpm [DIR]     Build Fedora .rpm and .src.rpm packages (openbox,
                  openbox-libs, openbox-devel) via rpmbuild and copy them +
                  SHA256SUMS to DIR (default: ./dist).
  --help          Show this help and exit.
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        --x11)
            RUN_X11=1
            shift
            ;;
        --no-tests)
            NO_TESTS=1
            shift
            ;;
        --dist)
            DIST_MODE=1
            if [ $# -gt 1 ] && [ "${2#-}" = "$2" ]; then
                DIST_OUT="$2"
                shift 2
            else
                DIST_OUT="$ROOT_DIR/dist"
                shift
            fi
            ;;
        --deb)
            DEB_MODE=1
            if [ $# -gt 1 ] && [ "${2#-}" = "$2" ]; then
                DIST_OUT="$2"
                shift 2
            else
                DIST_OUT="$ROOT_DIR/dist"
                shift
            fi
            ;;
        --rpm)
            RPM_MODE=1
            if [ $# -gt 1 ] && [ "${2#-}" = "$2" ]; then
                DIST_OUT="$2"
                shift 2
            else
                DIST_OUT="$ROOT_DIR/dist"
                shift
            fi
            ;;
        --help|-h)
            usage
            exit 0
            ;;
        *)
            echo "Unknown option: $1" >&2
            usage >&2
            exit 2
            ;;
    esac
done

TMP_ROOT=$(mktemp -d "${TMPDIR:-/tmp}/openbox-review-XXXXXX")
trap 'rm -rf "$TMP_ROOT"' EXIT

step() {
    printf '\n==> %s\n' "$1"
}

run_config() {
    name="$1"
    cc="$2"
    shift 2
    bdir="$TMP_ROOT/$name"

    step "[$name] configure ($cc)"
    CC="$cc" meson setup "$bdir" "$ROOT_DIR" "$@" >/dev/null

    step "[$name] compile"
    meson compile -C "$bdir"

    step "[$name] test (headless)"
    env -u DISPLAY -u WAYLAND_DISPLAY \
        G_DEBUG=gc-friendly \
        meson test -C "$bdir" --print-errorlogs
}

if [ "$DIST_MODE" -eq 1 ]; then
    bdir="$TMP_ROOT/release-dist"
    step "Configure release build for meson dist"
    if [ "$NO_TESTS" -eq 1 ]; then
        meson setup "$bdir" "$ROOT_DIR" --prefix=/usr --sysconfdir=/etc -Dtests=false >/dev/null
        step "Build dist tarball (skipping tests)"
        meson dist -C "$bdir" --formats xztar --no-tests ${ACT:+--allow-dirty}
    else
        meson setup "$bdir" "$ROOT_DIR" --prefix=/usr --sysconfdir=/etc -Dtests=true >/dev/null
        step "Build & verify dist tarball (requires clean git tree)"
        meson dist -C "$bdir" --formats xztar ${ACT:+--allow-dirty}
    fi
    mkdir -p "$DIST_OUT"
    cp -v "$bdir"/meson-dist/openbox-*.tar.xz* "$DIST_OUT"/
    printf '\nRelease archive written to %s\n' "$DIST_OUT"
    exit 0
fi

if [ "$DEB_MODE" -eq 1 ]; then
    if ! command -v dpkg-buildpackage >/dev/null 2>&1; then
        echo "dpkg-buildpackage not found (run on Debian/Ubuntu or via 'act -W .github/workflows/release.yml -j deb')" >&2
        exit 1
    fi
    bdir="$TMP_ROOT/deb-dist"
    unpack="$TMP_ROOT/deb-unpack"
    mkdir -p "$unpack"
    step "Creating source tarball (with generated debian/) via meson dist"
    meson setup "$bdir" "$ROOT_DIR" -Dtests=false >/dev/null
    meson dist -C "$bdir" --formats xztar --no-tests --allow-dirty
    tar -xJf "$bdir"/meson-dist/openbox-*.tar.xz -C "$unpack"
    src_dir=$(find "$unpack" -mindepth 1 -maxdepth 1 -type d | head -n 1)
    step "Building .deb packages via dpkg-buildpackage"
    if [ "$NO_TESTS" -eq 1 ]; then
        (cd "$src_dir" && DEB_BUILD_OPTIONS="${DEB_BUILD_OPTIONS:+$DEB_BUILD_OPTIONS }nocheck" dpkg-buildpackage -us -uc -b)
    else
        (cd "$src_dir" && dpkg-buildpackage -us -uc -b)
    fi
    mkdir -p "$DIST_OUT"
    cp -v "$unpack"/*.deb "$DIST_OUT"/
    (cd "$DIST_OUT" && sha256sum *.deb > SHA256SUMS-deb)
    printf '\nDebian packages written to %s\n' "$DIST_OUT"
    exit 0
fi

if [ "$RPM_MODE" -eq 1 ]; then
    if ! command -v rpmbuild >/dev/null 2>&1; then
        echo "rpmbuild not found (run on Fedora or via 'act -W .github/workflows/release.yml -j rpm')" >&2
        exit 1
    fi
    bdir="$TMP_ROOT/rpm-dist"
    topdir="$TMP_ROOT/rpmbuild"
    mkdir -p "$topdir/SOURCES" "$topdir/SPECS" "$topdir/BUILD" "$topdir/RPMS" "$topdir/SRPMS"
    step "Creating source tarball (with generated fedora/openbox.spec) via meson dist"
    meson setup "$bdir" "$ROOT_DIR" -Dtests=false >/dev/null
    meson dist -C "$bdir" --formats xztar --no-tests --allow-dirty
    tarball=$(ls "$bdir"/meson-dist/openbox-*.tar.xz | head -n 1)
    step "Building Fedora RPMs directly from tarball via rpmbuild -ta"
    if [ "$NO_TESTS" -eq 1 ]; then
        rpmbuild --nocheck --define "_topdir $topdir" -ta "$tarball"
    else
        rpmbuild --define "_topdir $topdir" -ta "$tarball"
    fi
    mkdir -p "$DIST_OUT"
    find "$topdir/RPMS" "$topdir/SRPMS" -name '*.rpm' -exec cp -v {} "$DIST_OUT/" \;
    (cd "$DIST_OUT" && sha256sum *.rpm > SHA256SUMS-rpm)
    printf '\nRPM packages written to %s\n' "$DIST_OUT"
    exit 0
fi

# 1. GCC full + staged install + pkg-config + dist check
run_config gcc-full gcc \
    --prefix=/usr \
    --sysconfdir=/etc \
    -Dxcursor=auto \
    -Dsession-management=auto \
    -Dnls=auto \
    -Dtests=true

step "[gcc-full] stage install & pkg-config --validate"
stage="$TMP_ROOT/stage"
meson install -C "$TMP_ROOT/gcc-full" --destdir="$stage" >/dev/null
pc_path=$(find "$stage" -type d -name pkgconfig | paste -sd: -)
PKG_CONFIG_PATH="$pc_path" pkg-config --validate obt-4.0 obrender-4.0

step "[gcc-full] meson dist --allow-dirty"
meson dist -C "$TMP_ROOT/gcc-full" --formats xztar --allow-dirty

# 2. Clang full (if installed)
if command -v clang >/dev/null 2>&1; then
    run_config clang-full clang -Dtests=true
else
    printf '\n==> [clang-full] skipped (clang not installed)\n'
fi

# 3. GCC ASan + UBSan
run_config gcc-sanitizers gcc \
    -Db_sanitize=address,undefined \
    -Db_lundef=false \
    -Dtests=false

# 4. GCC minimal
run_config gcc-minimal gcc \
    -Dxcursor=disabled \
    -Dxfixes=disabled \
    -Dsession-management=disabled \
    -Dnls=disabled \
    -Dtests=false

# 5. Optional live X11 integration tests
if [ "$RUN_X11" -eq 1 ]; then
    step "[x11] live integration tests (pipemenu, xinput2, statefocused, gtkwindowmenu, gtkframeextents, usertimewindow, fullscreenmonitors, namedmonitors, pointerbarriers, syncrequest_ext, compositorhints, ping, startupnotify, livedpi, icccm, stacking_focus)"
    ob_bin="$TMP_ROOT/gcc-full/openbox/openbox"
    pipemenu_bin="$TMP_ROOT/gcc-full/tests/pipemenu"
    xi2_bin="$TMP_ROOT/gcc-full/tests/xinput2"
    statefocused_bin="$TMP_ROOT/gcc-full/tests/statefocused"
    gtkwindowmenu_bin="$TMP_ROOT/gcc-full/tests/gtkwindowmenu"
    gtkframeextents_bin="$TMP_ROOT/gcc-full/tests/gtkframeextents"
    usertimewindow_bin="$TMP_ROOT/gcc-full/tests/usertimewindow"
    fullscreenmonitors_bin="$TMP_ROOT/gcc-full/tests/fullscreenmonitors"
    namedmonitors_bin="$TMP_ROOT/gcc-full/tests/namedmonitors"
    pointerbarriers_bin="$TMP_ROOT/gcc-full/tests/pointerbarriers"
    syncrequest_ext_bin="$TMP_ROOT/gcc-full/tests/syncrequest_ext"
    compositorhints_bin="$TMP_ROOT/gcc-full/tests/compositorhints"
    ping_bin="$TMP_ROOT/gcc-full/tests/ping"
    startupnotify_bin="$TMP_ROOT/gcc-full/tests/startupnotify"
    livedpi_bin="$TMP_ROOT/gcc-full/tests/livedpi"
    icccm_bin="$TMP_ROOT/gcc-full/tests/icccm"
    stacking_focus_bin="$TMP_ROOT/gcc-full/tests/stacking_focus"

    if [ ! -x "$pipemenu_bin" ] || [ ! -x "$xi2_bin" ] || [ ! -x "$statefocused_bin" ] || [ ! -x "$gtkwindowmenu_bin" ] || [ ! -x "$gtkframeextents_bin" ] || [ ! -x "$usertimewindow_bin" ] || [ ! -x "$fullscreenmonitors_bin" ] || [ ! -x "$namedmonitors_bin" ] || [ ! -x "$pointerbarriers_bin" ] || [ ! -x "$syncrequest_ext_bin" ] || [ ! -x "$compositorhints_bin" ] || [ ! -x "$ping_bin" ] || [ ! -x "$startupnotify_bin" ] || [ ! -x "$livedpi_bin" ] || [ ! -x "$icccm_bin" ] || [ ! -x "$stacking_focus_bin" ]; then
        echo "X11 integration tests not built (libxtst-dev missing?)" >&2
        exit 1
    fi

    if command -v xvfb-run >/dev/null 2>&1; then
        XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            xvfb-run -a -s "-screen 0 1280x800x24" \
            "$pipemenu_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            xvfb-run -a -s "-screen 0 1280x800x24" \
            "$xi2_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            xvfb-run -a -s "-screen 0 1280x800x24" \
            "$statefocused_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            xvfb-run -a -s "-screen 0 1280x800x24" \
            "$gtkwindowmenu_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            xvfb-run -a -s "-screen 0 1280x800x24" \
            "$gtkframeextents_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            xvfb-run -a -s "-screen 0 1280x800x24" \
            "$usertimewindow_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            xvfb-run -a -s "-screen 0 1280x800x24" \
            "$fullscreenmonitors_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            xvfb-run -a -s "-screen 0 1280x800x24" \
            "$namedmonitors_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            xvfb-run -a -s "-screen 0 1280x800x24" \
            "$pointerbarriers_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            xvfb-run -a -s "-screen 0 1280x800x24" \
            "$syncrequest_ext_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            xvfb-run -a -s "-screen 0 1280x800x24" \
            "$compositorhints_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            xvfb-run -a -s "-screen 0 1280x800x24" \
            "$ping_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            xvfb-run -a -s "-screen 0 1280x800x24" \
            "$startupnotify_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            xvfb-run -a -s "-screen 0 1280x800x24" \
            "$livedpi_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            xvfb-run -a -s "-screen 0 1280x800x24" \
            "$icccm_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            xvfb-run -a -s "-screen 0 1280x800x24" \
            "$stacking_focus_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
    elif command -v Xwayland >/dev/null 2>&1; then
        Xwayland :99 -geometry 1280x800 -noreset >/dev/null 2>&1 &
        xw_pid=$!
        trap 'kill "$xw_pid" 2>/dev/null || true; rm -rf "$TMP_ROOT"' EXIT
        sleep 1
        DISPLAY=:99 XDG_SESSION_TYPE=x11 WAYLAND_DISPLAY= \
            XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            "$pipemenu_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        DISPLAY=:99 XDG_SESSION_TYPE=x11 WAYLAND_DISPLAY= \
            XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            "$xi2_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        DISPLAY=:99 XDG_SESSION_TYPE=x11 WAYLAND_DISPLAY= \
            XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            "$statefocused_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        DISPLAY=:99 XDG_SESSION_TYPE=x11 WAYLAND_DISPLAY= \
            XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            "$gtkwindowmenu_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        DISPLAY=:99 XDG_SESSION_TYPE=x11 WAYLAND_DISPLAY= \
            XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            "$gtkframeextents_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        DISPLAY=:99 XDG_SESSION_TYPE=x11 WAYLAND_DISPLAY= \
            XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            "$usertimewindow_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        DISPLAY=:99 XDG_SESSION_TYPE=x11 WAYLAND_DISPLAY= \
            XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            "$fullscreenmonitors_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        DISPLAY=:99 XDG_SESSION_TYPE=x11 WAYLAND_DISPLAY= \
            XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            "$namedmonitors_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        DISPLAY=:99 XDG_SESSION_TYPE=x11 WAYLAND_DISPLAY= \
            XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            "$pointerbarriers_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        DISPLAY=:99 XDG_SESSION_TYPE=x11 WAYLAND_DISPLAY= \
            XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            "$syncrequest_ext_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        DISPLAY=:99 XDG_SESSION_TYPE=x11 WAYLAND_DISPLAY= \
            XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            "$compositorhints_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        DISPLAY=:99 XDG_SESSION_TYPE=x11 WAYLAND_DISPLAY= \
            XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            "$ping_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        DISPLAY=:99 XDG_SESSION_TYPE=x11 WAYLAND_DISPLAY= \
            XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            "$startupnotify_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        DISPLAY=:99 XDG_SESSION_TYPE=x11 WAYLAND_DISPLAY= \
            XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            "$livedpi_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        DISPLAY=:99 XDG_SESSION_TYPE=x11 WAYLAND_DISPLAY= \
            XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            "$icccm_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
        DISPLAY=:99 XDG_SESSION_TYPE=x11 WAYLAND_DISPLAY= \
            XDG_DATA_DIRS="$ROOT_DIR:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}" \
            "$stacking_focus_bin" "$ob_bin" "$ROOT_DIR/data/rc.xml"
    else
        echo "Neither xvfb-run nor Xwayland found for --x11" >&2
        exit 1
    fi
fi

printf '\nALL REVIEW CHECKS PASSED\n'
