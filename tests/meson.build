manual_tests = [
    'aspect',
    'big',
    'borderchange',
    'compositorhints',
    'confignotify',
    'confignotifymax',
    'cursorio',
    'duplicatesession',
    'extentsrequest',
    'fakeunmap',
    'fallback',
    'focusout',
    'fullscreen',
    'grav',
    'groupmodal',
    'grouptran',
    'grouptran2',
    'grouptrancircular',
    'grouptrancircular2',
    'gtkwindowmenu',
    'hideshow',
    'iconifydelay',
    'icons',
    'mapiconic',
    'mingrow',
    'modal',
    'modal2',
    'modal3',
    'noresize',
    'oldfullscreen',
    'override',
    'overrideinputonly',
    'ping',
    'positioned',
    'resize',
    'restack',
    'showhide',
    'skiptaskbar',
    'skiptaskbar2',
    'stackabove',
    'stacking',
    'statefocused',
    'strut',
    'title',
    'urgent',
    'usertimewin',
    'usertimewindow',
    'wmhints',
]

foreach name : manual_tests
    executable(
        name,
        files(f'@name@.c'),
        dependencies: [glib_dep, x11_dep, xcb_dep],
        install: false,
    )
endforeach

executable(
    'shape',
    files('shape.c'),
    dependencies: [glib_dep, x11_dep, xext_dep],
    install: false,
)

xtst_dep = dependency('xtst', required: false)
if xtst_dep.found()
    executable(
        'pipemenu',
        files('pipemenu.c'),
        dependencies: [glib_dep, x11_dep, xtst_dep],
        install: false,
    )
    executable(
        'xinput2',
        files('xinput2.c'),
        dependencies: [glib_dep, x11_dep, xtst_dep],
        install: false,
    )
endif

xcb_xtest_dep = dependency('xcb-xtest', required: false)
xcb_sync_dep = dependency('xcb-sync', required: false)
if xcb_xtest_dep.found()
    executable(
        'gtkframeextents',
        files('gtkframeextents.c'),
        dependencies: [xcb_dep, xcb_xtest_dep],
        install: false,
    )
    if xcb_sync_dep.found()
        executable(
            'syncrequest_ext',
            files('syncrequest_ext.c'),
            dependencies: [xcb_dep, xcb_sync_dep, xcb_xtest_dep],
            install: false,
        )
    endif
endif

xcb_randr_dep = dependency('xcb-randr', required: false)
if xcb_randr_dep.found()
    executable(
        'fullscreenmonitors',
        files('fullscreenmonitors.c'),
        dependencies: [xcb_dep, xcb_randr_dep],
        install: false,
    )
    if xcb_xtest_dep.found()
        executable(
            'namedmonitors',
            files('namedmonitors.c'),
            dependencies: [xcb_dep, xcb_randr_dep, xcb_xtest_dep],
            install: false,
        )
        executable(
            'pointerbarriers',
            files('pointerbarriers.c'),
            dependencies: [xcb_dep, xcb_randr_dep, xcb_xtest_dep],
            install: false,
        )
    endif
endif
