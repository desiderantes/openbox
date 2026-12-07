project(
    'openbox',
    'c',
    version: '3.7',
    license: 'GPL-2.0-or-later',
    meson_version: '>= 1.10.0',
    default_options: [
        'c_std=gnu23',
        'warning_level=2',
        'b_ndebug=if-release',
    ],
)

pkg = import('pkgconfig')
i18n = import('i18n')
fs = import('fs')
cc = meson.get_compiler('c')

ob_version = meson.project_version()
ob_bugreport = 'http://bugzilla.icculus.org'
default_theme = get_option('default-theme')

# Library versioning:
# RR_ is for obrender, OBT_ is for obt; keep major/minor in sync, treat the rest separately.
# How to update .so versioning on release:
#   *_micro_version += 1
#   *_interface_age += 1
#   *_binary_age += 1
# If any functions have been added, set *_interface_age to 0.
# If backwards compatibility has been broken, set *_binary_age and *_interface_age to 0.
# If you set anything to 0, also bump *_minor_version.
rr_major_version = 3
rr_minor_version = 7
rr_micro_version = 34
rr_interface_age = 0
rr_binary_age = 0
rr_version = f'@rr_major_version@.@rr_minor_version@'

rr_current = rr_micro_version - rr_interface_age
rr_revision = rr_interface_age
rr_age = rr_binary_age - rr_interface_age
rr_current_minus_age = rr_current - rr_age
rr_soversion = f'@rr_current_minus_age@'
rr_so_version = f'@rr_current_minus_age@.@rr_age@.@rr_revision@'

obt_major_version = 3
obt_minor_version = 7
obt_micro_version = 6
obt_interface_age = 0
obt_binary_age = 0
obt_version = f'@obt_major_version@.@obt_minor_version@'

obt_current = obt_micro_version - obt_interface_age
obt_revision = obt_interface_age
obt_age = obt_binary_age - obt_interface_age
obt_current_minus_age = obt_current - obt_age
obt_soversion = f'@obt_current_minus_age@'
obt_so_version = f'@obt_current_minus_age@.@obt_age@.@obt_revision@'

# Resolved paths for C macros and generated scripts/manpages
prefix = get_option('prefix')
bindir = prefix / get_option('bindir')
libexecdir = prefix / get_option('libexecdir')
datadir = prefix / get_option('datadir')
localedir = prefix / get_option('localedir')
sysconfdir = prefix / get_option('sysconfdir')
configdir = sysconfdir / 'xdg'
rcdir = configdir / 'openbox'

# Installation directories (relative to prefix unless overridden as absolute)
install_docdir = get_option('datadir') / 'doc' / 'openbox'
install_docxbmdir = install_docdir / 'xbm'
install_themedir = get_option('datadir') / 'themes'
install_rcdir = get_option('sysconfdir') / 'xdg' / 'openbox'
install_xsessionsdir = get_option('datadir') / 'xsessions'
install_gnomesessiondir = get_option('datadir') / 'gnome-session' / 'sessions'
install_gnomewmfilesdir = get_option('datadir') / 'gnome' / 'wm-properties'
install_pixmapdir = get_option('datadir') / 'pixmaps'
install_icondir = get_option('datadir') / 'icons' / 'hicolor' / 'scalable' / 'apps'
install_appsdir = get_option('datadir') / 'applications'

# Compiler flags and global defines
# Note: openbox/config.h is Openbox's runtime configuration header, so build
# feature macros are passed via compiler arguments rather than a config.h file.
add_project_arguments(
    cc.get_supported_arguments(['-fno-strict-aliasing', '-Wno-unused-parameter']),
    language: 'c',
)

if get_option('buildtype') == 'debug'
    add_project_arguments('-DDEBUG=1', language: 'c')
elif get_option('buildtype') in ['release', 'minsize']
    add_project_arguments('-DG_DISABLE_ASSERT', language: 'c')
endif

project_name = meson.project_name()
add_project_arguments(
    f'-DPACKAGE_NAME="@project_name@"',
    f'-DPACKAGE_VERSION="@ob_version@"',
    f'-DPACKAGE_BUGREPORT="@ob_bugreport@"',
    language: 'c',
)

# Minimum dependency versions (single source of truth for meson.build, fedora/, and debian/)
min_versions = {
    'meson': '1.10.0',
    'glib': '2.88.0',
    'pango': '1.57.0',
    'cairo': '1.18.0',
    'gdk_pixbuf': '2.44.0',
    'xml': '2.12.0',
    'x11': '1.8.0',
    'x11_xcb': '1.8.0',
    'xcb': '1.14',
    'xext': '1.3.0',
    'xi': '1.7.0',
    'xrandr': '1.5.0',
    'xau': '1.0.11',
    'libsn': '0.12',
    'xcursor': '1.2.0',
    'sm': '1.2.0',
    'ice': '1.1.0',
}

# Required dependencies
glib_dep = dependency('glib-2.0', version: '>= ' + min_versions['glib'])
add_project_arguments(
    '-DGLIB_VERSION_MIN_REQUIRED=GLIB_VERSION_2_88',
    '-DGLIB_VERSION_MAX_ALLOWED=GLIB_VERSION_2_88',
    language: 'c',
)
pango_dep = dependency('pango', version: '>= ' + min_versions['pango'])
pangocairo_dep = dependency('pangocairo', version: '>= ' + min_versions['pango'])
add_project_arguments(
    '-DPANGO_VERSION_MIN_REQUIRED=PANGO_VERSION_1_57',
    '-DPANGO_VERSION_MAX_ALLOWED=PANGO_VERSION_1_57',
    language: 'c',
)
cairo_dep = dependency('cairo', version: '>= ' + min_versions['cairo'])
gdk_pixbuf_dep = dependency(
    'gdk-pixbuf-2.0',
    version: '>= ' + min_versions['gdk_pixbuf'],
)
add_project_arguments(
    '-DGDK_PIXBUF_VERSION_MIN_REQUIRED=GDK_PIXBUF_VERSION_2_44',
    '-DGDK_PIXBUF_VERSION_MAX_ALLOWED=GDK_PIXBUF_VERSION_2_44',
    language: 'c',
)
xml_dep = dependency('libxml-2.0', version: '>= ' + min_versions['xml'])
x11_dep = dependency('x11', version: '>= ' + min_versions['x11'])
x11_xcb_dep = dependency('x11-xcb', version: '>= ' + min_versions['x11_xcb'])
xcb_dep = dependency('xcb', version: '>= ' + min_versions['xcb'])
xcb_shape_dep = dependency('xcb-shape', version: '>= ' + min_versions['xcb'])
xext_dep = dependency('xext', version: '>= ' + min_versions['xext'])
xi_dep = dependency('xi', version: '>= ' + min_versions['xi'])
xrandr_dep = dependency('xrandr', version: '>= ' + min_versions['xrandr'])
xau_dep = dependency('xau', version: '>= ' + min_versions['xau'])
add_project_arguments('-DAUTH=1', language: 'c')

# Optional dependencies
libsn_dep = dependency(
    'libstartup-notification-1.0',
    version: '>= ' + min_versions['libsn'],
    required: get_option('startup-notification'),
)
if libsn_dep.found()
    add_project_arguments('-DUSE_LIBSN=1', language: 'c')
endif

xcursor_dep = dependency(
    'xcursor',
    version: '>= ' + min_versions['xcursor'],
    required: get_option('xcursor'),
)
if xcursor_dep.found()
    add_project_arguments('-DUSE_XCURSOR=1', language: 'c')
endif

xcb_xfixes_dep = dependency(
    'xcb-xfixes',
    version: '>= ' + min_versions['xcb'],
    required: get_option('xfixes'),
)
if xcb_xfixes_dep.found()
    add_project_arguments('-DUSE_XFIXES=1', language: 'c')
endif

sm_opt = get_option('session-management')
sm_dep = dependency('sm', version: '>= ' + min_versions['sm'], required: sm_opt)
ice_dep = dependency(
    'ice',
    version: '>= ' + min_versions['ice'],
    required: sm_opt,
)
use_sm = sm_dep.found() and ice_dep.found()
if use_sm
    add_project_arguments('-DUSE_SM=1', language: 'c')
endif

# X11 extensions
if not (
    cc.has_header('X11/XKBlib.h', dependencies: x11_dep)
    and cc.has_function('XkbGetMap', dependencies: x11_dep)
)
    error(
        'XKB support is required, but X11/XKBlib.h or XkbGetMap() was not found',
    )
endif

if not (
    cc.has_header('X11/extensions/XInput2.h', dependencies: [x11_dep, xi_dep])
    and cc.has_function('XIQueryVersion', dependencies: [x11_dep, xi_dep])
)
    error(
        'XInput2 support is required, but X11/extensions/XInput2.h or XIQueryVersion() was not found',
    )
endif

if not (
    cc.has_header('X11/extensions/shape.h', dependencies: [x11_dep, xext_dep])
    and cc.has_function('XShapeCombineShape', dependencies: [x11_dep, xext_dep])
)
    error(
        'XShape support is required, but X11/extensions/shape.h or XShapeCombineShape() was not found',
    )
endif

if not (
    cc.has_header('X11/extensions/sync.h', dependencies: [x11_dep, xext_dep])
    and cc.has_function('XSyncInitialize', dependencies: [x11_dep, xext_dep])
)
    error(
        'XSync support is required, but X11/extensions/sync.h or XSyncInitialize() was not found',
    )
endif

nls_opt = get_option('nls')
intl_dep = dependency('intl', required: nls_opt)
msgfmt_prog = find_program('msgfmt', required: nls_opt)
use_nls = intl_dep.found() and msgfmt_prog.found()
if use_nls
    add_project_arguments('-DENABLE_NLS=1', language: 'c')
endif

# Shared configuration data for scripts, desktop files, and manpages
script_conf = configuration_data()
script_conf.set('version', ob_version)
script_conf.set('configdir', configdir)
script_conf.set('rcdir', rcdir)
script_conf.set('libexecdir', libexecdir)
script_conf.set('bindir', bindir)

# Generate top-level version.h
version_conf = configuration_data()
version_conf.set('OB_VERSION', ob_version)
configure_file(
    input: 'version.h.in',
    output: 'version.h',
    configuration: version_conf,
)

root_inc = include_directories('.')

install_data(
    'COMPLIANCE',
    'README',
    'AUTHORS',
    'CHANGELOG',
    'COPYING',
    install_dir: install_docdir,
)

# Packaging metadata shared between fedora/ and debian/ templates
deb_date = run_command('env', 'LC_ALL=C', 'date', '-R', check: true).stdout().strip()
rpm_date = run_command('env', 'LC_ALL=C', 'date', '+%a %b %d %Y', check: true).stdout().strip()

pkg_conf = configuration_data()
pkg_conf.set('OB_VERSION', ob_version)
pkg_conf.set('OBT_VERSION', obt_version)
pkg_conf.set('OBT_SOVERSION', obt_soversion)
pkg_conf.set('RR_VERSION', rr_version)
pkg_conf.set('RR_SOVERSION', rr_soversion)
pkg_conf.set(
    'PKG_MAINTAINER',
    'Mario Daniel Ruiz Saavedra <desiderantes93@gmail.com>',
)
pkg_conf.set('DEB_DATE', deb_date)
pkg_conf.set('RPM_DATE', rpm_date)
foreach key, ver : min_versions
    pkg_conf.set('MIN_' + key.to_upper() + '_VERSION', ver)
endforeach

subdir('obt')
subdir('obrender')
subdir('openbox')
subdir('tools')
subdir('data')
subdir('doc')
subdir('themes')
if fs.exists('fedora/meson.build')
    subdir('fedora')
endif
if fs.exists('debian/meson.build')
    subdir('debian')
endif
if use_nls
    subdir('po')
endif
if get_option('tests')
    subdir('tests')
endif

meson.add_dist_script('scripts/dist-packaging.sh')

summary(
    {
        'Prefix': prefix,
        'Binaries': bindir,
        'Libexec': libexecdir,
        'Config dir': configdir,
        'Data dir': datadir,
        'Locale dir': localedir,
        'Default theme': default_theme,
    },
    section: 'Directories',
)

summary(
    {
        'Startup Notification': libsn_dep.found(),
        'X Cursor': xcursor_dep.found(),
        'XFixes Barriers': xcb_xfixes_dep.found(),
        'Session Management': use_sm,
        'NLS (gettext)': use_nls,
        'Optional tests': get_option('tests'),
    },
    section: 'Features',
    bool_yn: true,
)
