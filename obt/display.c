/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   obt/display.c for the Openbox window manager
   Copyright (c) 2007        Dana Jansens

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; either version 2 of the License, or
   (at your option) any later version.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   See the COPYING file for a copy of the GNU General Public License.
*/

#include "obt/display.h"
#include "obt/prop.h"
#include "obt/internal.h"
#include "obt/keyboard.h"
#include "obt/xqueue.h"

#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#ifdef USE_XFIXES
#include <stdlib.h>
#include <xcb/xfixes.h>
#endif

Display* obt_display = nullptr;
xcb_connection_t* obt_xcb_conn = nullptr;

bool obt_display_error_occured = false;

bool obt_display_extension_xkb       = false;
gint     obt_display_extension_xkb_basep;
bool obt_display_extension_xi        = false;
gint     obt_display_extension_xi_opcode;
bool obt_display_extension_shape     = false;
gint     obt_display_extension_shape_basep;
bool obt_display_extension_randr     = false;
gint     obt_display_extension_randr_basep;
bool obt_display_extension_sync      = false;
gint     obt_display_extension_sync_basep;
bool obt_display_extension_xfixes    = false;

static gint xerror_handler(Display *d, XErrorEvent *e);

static bool xerror_ignore = false;

bool obt_display_open(const char *display_name)
{
    Display *d = nullptr;

    obt_display = d = XOpenDisplay(display_name);
    if (d) {
        gint junk, major, minor;
        (void)junk, (void)major, (void)minor;

        obt_xcb_conn = XGetXCBConnection(d);
        g_assert(obt_xcb_conn != nullptr);

        if (fcntl(ConnectionNumber(d), F_SETFD, 1) == -1)
            g_message("Failed to set display as close-on-exec");
        XSetErrorHandler(xerror_handler);

        /* read what extensions are present */
        major = XkbMajorVersion;
        minor = XkbMinorVersion;
        obt_display_extension_xkb =
            XkbQueryExtension(d, &junk,
                              &obt_display_extension_xkb_basep, &junk,
                              &major, &minor);
        if (!obt_display_extension_xkb)
            g_message("XKB extension is not present on the server or too old");

        major = 2;
        minor = 2;
        obt_display_extension_xi =
            XQueryExtension(d, "XInputExtension",
                            &obt_display_extension_xi_opcode, &junk, &junk) &&
            XIQueryVersion(d, &major, &minor) == Success &&
            major >= 2;
        if (!obt_display_extension_xi)
            g_message("XInput2 extension is not present on the server or too old");

        obt_display_extension_shape =
            XShapeQueryExtension(d, &obt_display_extension_shape_basep,
                                 &junk);
        if (!obt_display_extension_shape)
            g_message("X Shape extension is not present on the server");

        obt_display_extension_randr =
            XRRQueryExtension(d, &obt_display_extension_randr_basep,
                              &junk) &&
            XRRQueryVersion(d, &major, &minor) &&
            (major > 1 || (major == 1 && minor >= 5));
        if (!obt_display_extension_randr)
            g_message("XRandR 1.5+ extension is not present on the server");

        obt_display_extension_sync =
            XSyncQueryExtension(d, &obt_display_extension_sync_basep,
                                &junk) && XSyncInitialize(d, &junk, &junk);
        if (!obt_display_extension_sync)
            g_message("X Sync extension is not present on the server or is an "
                      "incompatible version");

#ifdef USE_XFIXES
        {
            const xcb_query_extension_reply_t *xf_ext =
                xcb_get_extension_data(obt_xcb_conn, &xcb_xfixes_id);
            if (xf_ext && xf_ext->present) {
                xcb_xfixes_query_version_cookie_t xc =
                    xcb_xfixes_query_version(obt_xcb_conn, 5, 0);
                xcb_xfixes_query_version_reply_t *xr =
                    xcb_xfixes_query_version_reply(obt_xcb_conn, xc, nullptr);
                if (xr) {
                    obt_display_extension_xfixes = (xr->major_version >= 5);
                    free(xr);
                }
            }
        }
#endif

        obt_prop_startup();
        obt_keyboard_reload();
    }

    if (obt_display)
        obt_xqueue_init();

    return obt_display != nullptr;
}

void obt_display_close()
{
    obt_keyboard_shutdown();
    if (obt_display) {
        obt_xqueue_destroy();
        obt_xcb_conn = nullptr;
        XCloseDisplay(obt_display);
        obt_display = nullptr;
    }
}

static gint xerror_handler(Display *d, XErrorEvent *e)
{
#ifdef DEBUG
    gchar errtxt[128];

    XGetErrorText(d, e->error_code, errtxt, 127);
    if (!xerror_ignore) {
        if (e->error_code == BadWindow)
            /*g_debug(_("X Error: %s\n"), errtxt)*/;
        else
            g_error("X Error: %s", errtxt);
    } else
        g_debug("Ignoring XError code %d '%s'", e->error_code, errtxt);
#else
    (void)d; (void)e;
#endif

    obt_display_error_occured = true;
    return 0;
}

void obt_display_ignore_errors(bool ignore)
{
    XSync(obt_display, false);
    xerror_ignore = ignore;
    if (ignore) obt_display_error_occured = false;
}
