xdg_autostart = executable(
    'openbox-xdg-autostart',
    files('openbox-xdg-autostart.c'),
    dependencies: [glib_dep],
    install: true,
    install_dir: get_option('libexecdir'),
)

test_xdg_autostart = executable(
    'test_xdg_autostart',
    files('xdg_autostart_unittest.c'),
    dependencies: [glib_dep],
    c_args: ['-UG_DISABLE_ASSERT'],
    install: false,
)
test(
    'xdg_autostart',
    test_xdg_autostart,
    args: ['--tap'],
    env: {'AUTOSTART_BIN': xdg_autostart.full_path()},
    protocol: 'tap',
    suite: 'autostart',
    depends: [xdg_autostart],
)

configure_file(
    input: 'autostart.in',
    output: 'autostart',
    configuration: script_conf,
    install: true,
    install_dir: install_rcdir,
    install_mode: 'rwxr-xr-x',
)

configure_file(
    input: 'openbox-autostart.in',
    output: 'openbox-autostart',
    configuration: script_conf,
    install: true,
    install_dir: get_option('libexecdir'),
    install_mode: 'rwxr-xr-x',
)
