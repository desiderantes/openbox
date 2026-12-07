libsn = static_library(
    'sn',
    files('sn.c'),
    dependencies: [glib_dep, xcb_dep],
    c_args: ['-DG_LOG_DOMAIN="LibSN"'],
    install: false,
)

libsn_dep = declare_dependency(
    link_with: libsn,
    include_directories: root_inc,
    dependencies: [glib_dep, xcb_dep],
)

sn_unittest = executable(
    'test_sn',
    files('sn_unittest.c'),
    dependencies: [libsn_dep],
    c_args: ['-UG_DISABLE_ASSERT', '-DG_LOG_DOMAIN="LibSN-Test"'],
    install: false,
)

test(
    'sn',
    sn_unittest,
    args: ['--tap'],
    protocol: 'tap',
    suite: 'libsn',
)
