if fs.exists('control.in')
    configure_file(
        input: 'control.in',
        output: 'control',
        configuration: pkg_conf,
    )
    configure_file(
        input: 'changelog.in',
        output: 'changelog',
        configuration: pkg_conf,
    )
    configure_file(
        input: 'libobt.install.in',
        output: f'libobt@obt_soversion@.install',
        configuration: pkg_conf,
    )
    configure_file(
        input: 'libobrender.install.in',
        output: f'libobrender@rr_soversion@.install',
        configuration: pkg_conf,
    )
    configure_file(
        input: 'openbox-dev.install.in',
        output: 'openbox-dev.install',
        configuration: pkg_conf,
    )
endif
