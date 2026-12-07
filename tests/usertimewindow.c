/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   tests/usertimewindow.cfor the Openbox window manager

   Copyright (c) 2026        Mario Daniel Ruiz Saavedra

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

/*
 * Test: EWMH 1.4 _NET_WM_USER_TIME_WINDOW support (XCB).
 *
 * Self-contained X11 integration test. Launches Openbox on the current
 * $DISPLAY and verifies:
 *
 *   Usage: usertimewindow [path/to/openbox] [path/to/data/rc.xml]
 *
 *   1. Root _NET_SUPPORTED advertises _NET_WM_USER_TIME_WINDOW.
 *   2. Mapping window A gives it focus (_NET_ACTIVE_WINDOW == A).
 *   3. Mapping window B with _NET_WM_USER_TIME_WINDOW pointing to an unmapped
 *      window U_b whose _NET_WM_USER_TIME == 0 suppresses focus on map
 *      (_NET_ACTIVE_WINDOW remains A).
 *   4. Setting a shared _NET_WM_USER_TIME_WINDOW U_shared on both A and B
 *      causes Openbox to select PropertyChangeMask on U_shared.
 *   5. Unmanaging B keeps PropertyChangeMask selected on U_shared (refcount
 *      still 1 via A); updating _NET_WM_USER_TIME on U_shared works cleanly.
 *   6. Unmanaging A drops the refcount to 0 and clears PropertyChangeMask
 *      on U_shared.
 *
 * Exits 0 if all scenarios pass, non-zero on failure.
 */

#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <xcb/xcb.h>

static void sleep_ms (int ms)
{
    struct timespec ts = {
        .tv_sec = ms / 1000,
        .tv_nsec = (long)(ms % 1000) * 1000000L,
    };
    nanosleep (&ts, nullptr);
}

static xcb_atom_t intern_atom (xcb_connection_t *c, const char *name)
{
    xcb_intern_atom_cookie_t cookie =
        xcb_intern_atom (c, 0, (uint16_t)strlen (name), name);
    xcb_intern_atom_reply_t *reply = xcb_intern_atom_reply (c, cookie, nullptr);
    if (!reply) {
        return XCB_ATOM_NONE;
    }
    xcb_atom_t atom = reply->atom;
    free (reply);
    return atom;
}

static bool wait_for_wm (xcb_connection_t *c, xcb_window_t root, int timeout_ms)
{
    xcb_atom_t supporting = intern_atom (c, "_NET_SUPPORTING_WM_CHECK");
    xcb_atom_t supported = intern_atom (c, "_NET_SUPPORTED");
    for (int elapsed = 0; elapsed < timeout_ms; elapsed += 50) {
        xcb_get_property_cookie_t cookie =
            xcb_get_property (c, 0, root, supporting, XCB_ATOM_WINDOW, 0, 1);
        xcb_get_property_reply_t *reply =
            xcb_get_property_reply (c, cookie, nullptr);
        xcb_window_t wm_win = XCB_WINDOW_NONE;
        if (reply) {
            if (reply->type == XCB_ATOM_WINDOW && reply->format == 32 &&
                xcb_get_property_value_length (reply) >=
                    (int)sizeof (xcb_window_t)) {
                wm_win = *(xcb_window_t *)xcb_get_property_value (reply);
            }
            free (reply);
        }
        if (wm_win != XCB_WINDOW_NONE) {
            xcb_get_property_cookie_t c2 = xcb_get_property (
                c, 0, wm_win, supporting, XCB_ATOM_WINDOW, 0, 1);
            xcb_get_property_cookie_t c3 =
                xcb_get_property (c, 0, root, supported, XCB_ATOM_ATOM, 0, 1);
            xcb_get_property_reply_t *r2 =
                xcb_get_property_reply (c, c2, nullptr);
            xcb_get_property_reply_t *r3 =
                xcb_get_property_reply (c, c3, nullptr);
            bool ok = false;
            if (r2 && r3 && r2->type == XCB_ATOM_WINDOW && r2->format == 32 &&
                xcb_get_property_value_length (r2) >=
                    (int)sizeof (xcb_window_t) &&
                *(xcb_window_t *)xcb_get_property_value (r2) == wm_win &&
                r3->type == XCB_ATOM_ATOM &&
                xcb_get_property_value_length (r3) >=
                    (int)sizeof (xcb_atom_t)) {
                ok = true;
            }
            free (r2);
            free (r3);
            if (ok) {
                return true;
            }
        }
        sleep_ms (50);
    }
    return false;
}

static bool has_atom_in_prop (xcb_connection_t *c, xcb_window_t w,
                              xcb_atom_t prop, xcb_atom_t needle)
{
    xcb_get_property_cookie_t cookie =
        xcb_get_property (c, 0, w, prop, XCB_ATOM_ATOM, 0, 256);
    xcb_get_property_reply_t *reply =
        xcb_get_property_reply (c, cookie, nullptr);
    if (!reply) {
        return false;
    }

    bool found = false;
    if (reply->type == XCB_ATOM_ATOM && reply->format == 32) {
        size_t n = (size_t)xcb_get_property_value_length (reply) /
                   sizeof (xcb_atom_t);
        const xcb_atom_t *atoms =
            (const xcb_atom_t *)xcb_get_property_value (reply);
        for (size_t i = 0; i < n; ++i) {
            if (atoms[i] == needle) {
                found = true;
                break;
            }
        }
    }
    free (reply);
    return found;
}

static xcb_window_t get_active_window (xcb_connection_t *c, xcb_window_t root,
                                       xcb_atom_t net_active_window)
{
    xcb_get_property_cookie_t cookie =
        xcb_get_property (c, 0, root, net_active_window, XCB_ATOM_WINDOW, 0, 1);
    xcb_get_property_reply_t *reply =
        xcb_get_property_reply (c, cookie, nullptr);
    xcb_window_t active = XCB_WINDOW_NONE;
    if (reply) {
        if (reply->type == XCB_ATOM_WINDOW && reply->format == 32 &&
            xcb_get_property_value_length (reply) >=
                (int)sizeof (xcb_window_t)) {
            active = *(xcb_window_t *)xcb_get_property_value (reply);
        }
        free (reply);
    }
    return active;
}

static bool wait_for_active_window (xcb_connection_t *c, xcb_window_t root,
                                    xcb_atom_t net_active_window,
                                    xcb_window_t expected, int timeout_ms)
{
    for (int elapsed = 0; elapsed < timeout_ms; elapsed += 25) {
        if (get_active_window (c, root, net_active_window) == expected) {
            return true;
        }
        sleep_ms (25);
    }
    return false;
}

static bool wait_for_client_managed (xcb_connection_t *c, xcb_window_t root,
                                     xcb_atom_t client_list, xcb_window_t win,
                                     bool expected, int timeout_ms)
{
    for (int elapsed = 0; elapsed < timeout_ms; elapsed += 25) {
        xcb_get_property_cookie_t cookie =
            xcb_get_property (c, 0, root, client_list, XCB_ATOM_WINDOW, 0, 64);
        xcb_get_property_reply_t *reply =
            xcb_get_property_reply (c, cookie, nullptr);
        bool found = false;
        if (reply) {
            if (reply->type == XCB_ATOM_WINDOW && reply->format == 32) {
                size_t n = (size_t)xcb_get_property_value_length (reply) /
                           sizeof (xcb_window_t);
                const xcb_window_t *wins =
                    (const xcb_window_t *)xcb_get_property_value (reply);
                for (size_t i = 0; i < n; ++i) {
                    if (wins[i] == win) {
                        found = true;
                        break;
                    }
                }
            }
            free (reply);
        }
        if (found == expected) {
            return true;
        }
        sleep_ms (25);
    }
    return false;
}

static bool wait_for_prop_change_mask (xcb_connection_t *c, xcb_window_t win,
                                       bool expected, int timeout_ms)
{
    for (int elapsed = 0; elapsed < timeout_ms; elapsed += 25) {
        xcb_get_window_attributes_cookie_t ac =
            xcb_get_window_attributes (c, win);
        xcb_get_window_attributes_reply_t *ar =
            xcb_get_window_attributes_reply (c, ac, nullptr);
        bool selected = false;
        if (ar) {
            selected =
                (ar->all_event_masks & XCB_EVENT_MASK_PROPERTY_CHANGE) != 0;
            free (ar);
        }
        if (selected == expected) {
            return true;
        }
        sleep_ms (25);
    }
    return false;
}

int main (int argc, char **argv)
{
    const char *ob_bin = argc > 1 ? argv[1] : "./build/openbox/openbox";
    const char *rc_arg = argc > 2 ? argv[2] : "./data/rc.xml";
    char rc_resolved[PATH_MAX];
    const char *rc_path = realpath (rc_arg, rc_resolved) ? rc_resolved : rc_arg;

    int screen_num = 0;
    xcb_connection_t *c = xcb_connect (nullptr, &screen_num);
    if (xcb_connection_has_error (c)) {
        fprintf (stderr, "usertimewindow: cannot open X display\n");
        xcb_disconnect (c);
        return 1;
    }

    xcb_screen_iterator_t iter = xcb_setup_roots_iterator (xcb_get_setup (c));
    for (int i = 0; i < screen_num; ++i) {
        xcb_screen_next (&iter);
    }
    const xcb_screen_t *scr = iter.data;
    xcb_window_t root = scr->root;

    pid_t wm_pid = fork ();
    if (wm_pid == 0) {
        execl (ob_bin, ob_bin, "--config-file", rc_path, (char *)nullptr);
        perror ("execl openbox");
        _exit (127);
    }
    if (wm_pid < 0) {
        perror ("fork");
        xcb_disconnect (c);
        return 1;
    }

    int rc = 1;
    if (!wait_for_wm (c, root, 5000)) {
        fprintf (stderr, "usertimewindow: openbox did not start\n");
        goto cleanup;
    }

    xcb_atom_t net_supported = intern_atom (c, "_NET_SUPPORTED");
    xcb_atom_t net_client_list = intern_atom (c, "_NET_CLIENT_LIST");
    xcb_atom_t net_active_window = intern_atom (c, "_NET_ACTIVE_WINDOW");
    xcb_atom_t net_wm_user_time = intern_atom (c, "_NET_WM_USER_TIME");
    xcb_atom_t net_wm_user_time_window =
        intern_atom (c, "_NET_WM_USER_TIME_WINDOW");

    /* 1. _NET_SUPPORTED must advertise _NET_WM_USER_TIME_WINDOW */
    if (!has_atom_in_prop (c, root, net_supported, net_wm_user_time_window)) {
        fprintf (stderr,
                 "usertimewindow: _NET_WM_USER_TIME_WINDOW missing from "
                 "_NET_SUPPORTED\n");
        goto cleanup;
    }

    /* 2. Map window A -> gains focus */
    uint32_t vals[1] = {scr->white_pixel};
    xcb_window_t win_a = xcb_generate_id (c);
    xcb_create_window (c, XCB_COPY_FROM_PARENT, win_a, root, 40, 40, 220, 160,
                       0, XCB_WINDOW_CLASS_INPUT_OUTPUT, scr->root_visual,
                       XCB_CW_BACK_PIXEL, vals);
    xcb_map_window (c, win_a);
    xcb_flush (c);

    if (!wait_for_active_window (c, root, net_active_window, win_a, 3000)) {
        fprintf (stderr, "usertimewindow: window A did not receive focus\n");
        goto cleanup;
    }

    /* 3. Map window B with _NET_WM_USER_TIME == 0 on auxiliary window utw_b */
    xcb_window_t utw_b = xcb_generate_id (c);
    xcb_create_window (c, XCB_COPY_FROM_PARENT, utw_b, root, -10, -10, 1, 1, 0,
                       XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT, 0,
                       nullptr);
    uint32_t zero_time = 0;
    xcb_change_property (c, XCB_PROP_MODE_REPLACE, utw_b, net_wm_user_time,
                         XCB_ATOM_CARDINAL, 32, 1, &zero_time);

    xcb_window_t win_b = xcb_generate_id (c);
    xcb_create_window (c, XCB_COPY_FROM_PARENT, win_b, root, 300, 40, 220, 160,
                       0, XCB_WINDOW_CLASS_INPUT_OUTPUT, scr->root_visual,
                       XCB_CW_BACK_PIXEL, vals);
    xcb_change_property (c, XCB_PROP_MODE_REPLACE, win_b,
                         net_wm_user_time_window, XCB_ATOM_WINDOW, 32, 1,
                         &utw_b);
    xcb_map_window (c, win_b);
    xcb_flush (c);

    if (!wait_for_client_managed (c, root, net_client_list, win_b, true,
                                  3000)) {
        fprintf (stderr, "usertimewindow: window B was not managed\n");
        goto cleanup;
    }
    sleep_ms (150);
    if (get_active_window (c, root, net_active_window) != win_a) {
        fprintf (stderr,
                 "usertimewindow: window B stole focus despite "
                 "_NET_WM_USER_TIME=0 on _NET_WM_USER_TIME_WINDOW\n");
        goto cleanup;
    }

    /* 4. Point both A and B at a shared auxiliary window utw_shared */
    xcb_window_t utw_shared = xcb_generate_id (c);
    xcb_create_window (c, XCB_COPY_FROM_PARENT, utw_shared, root, -10, -10, 1, 1,
                       0, XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT, 0,
                       nullptr);
    xcb_change_property (c, XCB_PROP_MODE_REPLACE, win_a,
                         net_wm_user_time_window, XCB_ATOM_WINDOW, 32, 1,
                         &utw_shared);
    xcb_change_property (c, XCB_PROP_MODE_REPLACE, win_b,
                         net_wm_user_time_window, XCB_ATOM_WINDOW, 32, 1,
                         &utw_shared);
    xcb_flush (c);

    if (!wait_for_prop_change_mask (c, utw_shared, true, 3000)) {
        fprintf (stderr,
                 "usertimewindow: Openbox did not select PropertyChangeMask on "
                 "utw_shared\n");
        goto cleanup;
    }

    /* 5. Unmanage B -> utw_shared must remain watched (A still references it) */
    xcb_destroy_window (c, win_b);
    xcb_flush (c);
    if (!wait_for_client_managed (c, root, net_client_list, win_b, false,
                                  3000)) {
        fprintf (stderr, "usertimewindow: window B did not unmanage\n");
        goto cleanup;
    }
    sleep_ms (100);
    if (!wait_for_prop_change_mask (c, utw_shared, true, 1000)) {
        fprintf (stderr,
                 "usertimewindow: PropertyChangeMask cleared prematurely on "
                 "shared utw_shared\n");
        goto cleanup;
    }

    /* Update _NET_WM_USER_TIME on utw_shared while A is focused */
    uint32_t ts = 12345;
    xcb_change_property (c, XCB_PROP_MODE_REPLACE, utw_shared, net_wm_user_time,
                         XCB_ATOM_CARDINAL, 32, 1, &ts);
    xcb_flush (c);
    sleep_ms (100);

    /* 6. Unmanage A -> refcount hits 0, PropertyChangeMask must be cleared */
    xcb_destroy_window (c, win_a);
    xcb_flush (c);
    if (!wait_for_client_managed (c, root, net_client_list, win_a, false,
                                  3000)) {
        fprintf (stderr, "usertimewindow: window A did not unmanage\n");
        goto cleanup;
    }
    if (!wait_for_prop_change_mask (c, utw_shared, false, 3000)) {
        fprintf (stderr,
                 "usertimewindow: PropertyChangeMask not cleared on utw_shared "
                 "after all referencing clients unmanaged\n");
        goto cleanup;
    }

    printf ("usertimewindow: all 6 scenarios passed\n");
    rc = 0;

cleanup:
    kill (wm_pid, SIGTERM);
    waitpid (wm_pid, nullptr, 0);
    xcb_disconnect (c);
    return rc;
}
