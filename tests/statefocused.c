/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   tests/statefocused.cfor the Openbox window manager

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
 * Test: EWMH 1.4 _NET_WM_STATE_FOCUSED support.
 *
 * Self-contained X11 integration test. Launches Openbox on the current
 * $DISPLAY and verifies:
 *
 *   Usage: statefocused [path/to/openbox] [path/to/data/rc.xml]
 *
 *   1. Root _NET_SUPPORTED advertises _NET_WM_STATE_FOCUSED.
 *   2. Mapping window A gives it focus and sets _NET_WM_STATE_FOCUSED on A.
 *   3. Mapping window B moves focus to B: B has _NET_WM_STATE_FOCUSED and
 *      A no longer has _NET_WM_STATE_FOCUSED.
 *   4. A client _NET_WM_STATE remove request for _NET_WM_STATE_FOCUSED is
 *      ignored (WM-managed state per EWMH 1.4).
 *   5. Sending _NET_ACTIVE_WINDOW for A moves _NET_WM_STATE_FOCUSED back to A
 *      and clears it from B.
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
        int len = xcb_get_property_value_length (reply);
        size_t n = (size_t)len / sizeof (xcb_atom_t);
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

static bool wait_for_state_focused (xcb_connection_t *c, xcb_window_t w,
                                    xcb_atom_t net_wm_state,
                                    xcb_atom_t focused_atom, bool expected,
                                    int timeout_ms)
{
    for (int elapsed = 0; elapsed < timeout_ms; elapsed += 25) {
        xcb_generic_event_t *ev;
        while ((ev = xcb_poll_for_event (c)) != nullptr) {
            free (ev);
        }
        if (has_atom_in_prop (c, w, net_wm_state, focused_atom) == expected) {
            return true;
        }
        sleep_ms (25);
    }
    return false;
}

static void send_root_client_message (xcb_connection_t *c, xcb_window_t root,
                                      xcb_window_t target, xcb_atom_t msg_type,
                                      uint32_t d0, uint32_t d1, uint32_t d2)
{
    xcb_client_message_event_t ev = {};
    ev.response_type = XCB_CLIENT_MESSAGE;
    ev.format = 32;
    ev.window = target;
    ev.type = msg_type;
    ev.data.data32[0] = d0;
    ev.data.data32[1] = d1;
    ev.data.data32[2] = d2;

    xcb_send_event (
        c, 0, root,
        XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT |
            XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,
        (const char *)&ev);
    xcb_flush (c);
}

static xcb_window_t create_and_map_window (xcb_connection_t *c,
                                           const xcb_screen_t *scr, int16_t x,
                                           int16_t y, uint16_t w, uint16_t h)
{
    xcb_window_t win = xcb_generate_id (c);
    uint32_t mask = XCB_CW_BACK_PIXEL | XCB_CW_EVENT_MASK;
    uint32_t vals[2] = {
        scr->white_pixel,
        XCB_EVENT_MASK_PROPERTY_CHANGE | XCB_EVENT_MASK_FOCUS_CHANGE,
    };
    xcb_create_window (c, XCB_COPY_FROM_PARENT, win, scr->root, x, y, w, h, 0,
                       XCB_WINDOW_CLASS_INPUT_OUTPUT, scr->root_visual, mask,
                       vals);
    xcb_map_window (c, win);
    xcb_flush (c);
    return win;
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
        fprintf (stderr, "statefocused: cannot open X display\n");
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
        fprintf (stderr, "statefocused: openbox did not start\n");
        goto cleanup;
    }

    xcb_atom_t net_supported = intern_atom (c, "_NET_SUPPORTED");
    xcb_atom_t net_wm_state = intern_atom (c, "_NET_WM_STATE");
    xcb_atom_t net_wm_state_focused =
        intern_atom (c, "_NET_WM_STATE_FOCUSED");
    xcb_atom_t net_active_window = intern_atom (c, "_NET_ACTIVE_WINDOW");

    /* 1. _NET_SUPPORTED must advertise _NET_WM_STATE_FOCUSED */
    if (!has_atom_in_prop (c, root, net_supported, net_wm_state_focused)) {
        fprintf (stderr,
                 "statefocused: _NET_WM_STATE_FOCUSED missing from "
                 "_NET_SUPPORTED\n");
        goto cleanup;
    }

    /* 2. Map window A -> must gain _NET_WM_STATE_FOCUSED */
    xcb_window_t win_a = create_and_map_window (c, scr, 40, 40, 200, 150);
    if (!wait_for_state_focused (c, win_a, net_wm_state, net_wm_state_focused,
                                 true, 3000)) {
        fprintf (stderr,
                 "statefocused: window A did not receive "
                 "_NET_WM_STATE_FOCUSED\n");
        goto cleanup;
    }

    /* 3. Map window B -> B gains _NET_WM_STATE_FOCUSED, A loses it */
    xcb_window_t win_b = create_and_map_window (c, scr, 300, 40, 200, 150);
    if (!wait_for_state_focused (c, win_b, net_wm_state, net_wm_state_focused,
                                 true, 3000) ||
        !wait_for_state_focused (c, win_a, net_wm_state, net_wm_state_focused,
                                 false, 3000)) {
        fprintf (stderr,
                 "statefocused: focus transfer A -> B did not update "
                 "_NET_WM_STATE_FOCUSED\n");
        goto cleanup;
    }

    /* 4. Client attempt to remove _NET_WM_STATE_FOCUSED must be ignored */
    send_root_client_message (c, root, win_b, net_wm_state,
                              0 /* _NET_WM_STATE_REMOVE */,
                              net_wm_state_focused, 0);
    sleep_ms (200);
    if (!has_atom_in_prop (c, win_b, net_wm_state, net_wm_state_focused)) {
        fprintf (stderr,
                 "statefocused: client was allowed to clear "
                 "_NET_WM_STATE_FOCUSED\n");
        goto cleanup;
    }

    /* 5. _NET_ACTIVE_WINDOW back to A -> A gains it, B loses it */
    send_root_client_message (c, root, win_a, net_active_window, 1,
                              XCB_CURRENT_TIME, 0);
    if (!wait_for_state_focused (c, win_a, net_wm_state, net_wm_state_focused,
                                 true, 3000) ||
        !wait_for_state_focused (c, win_b, net_wm_state, net_wm_state_focused,
                                 false, 3000)) {
        fprintf (stderr,
                 "statefocused: _NET_ACTIVE_WINDOW B -> A did not update "
                 "_NET_WM_STATE_FOCUSED\n");
        goto cleanup;
    }

    printf ("statefocused: all 5 scenarios passed\n");
    rc = 0;

cleanup:
    kill (wm_pid, SIGTERM);
    waitpid (wm_pid, nullptr, 0);
    xcb_disconnect (c);
    return rc;
}
