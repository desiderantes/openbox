/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   tests/fullscreenmonitors.c for the Openbox window manager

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
 * Test: EWMH 1.4 _NET_WM_FULLSCREEN_MONITORS support.
 *
 * Self-contained X11 integration test. Splits the current $DISPLAY into two
 * virtual RandR 1.5 monitors (left half + right half), launches Openbox, and
 * verifies:
 *
 *   Usage: fullscreenmonitors [path/to/openbox] [path/to/data/rc.xml]
 *
 *   1. Root _NET_SUPPORTED advertises _NET_WM_FULLSCREEN_MONITORS.
 *   2. Normal _NET_WM_STATE_FULLSCREEN fills only the monitor containing the
 *      window (left half).
 *   3. _NET_WM_FULLSCREEN_MONITORS [L, L, L, R] spans both monitors
 *      (full screen width) and sets the _NET_WM_FULLSCREEN_MONITORS property
 *      on the client window.
 *   4. _NET_WM_FULLSCREEN_MONITORS [R, R, R, R] moves the fullscreen window
 *      to the right monitor only.
 *   5. Out-of-range _NET_WM_FULLSCREEN_MONITORS [99, 99, 99, 99] erases the
 *      property from the client window.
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
#include <xcb/randr.h>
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

static bool get_root_geometry (xcb_connection_t *c, xcb_window_t root,
                               xcb_window_t win, int *x, int *y, int *w, int *h)
{
    xcb_get_geometry_cookie_t gc = xcb_get_geometry (c, win);
    xcb_translate_coordinates_cookie_t tc =
        xcb_translate_coordinates (c, win, root, 0, 0);
    xcb_get_geometry_reply_t *gr = xcb_get_geometry_reply (c, gc, nullptr);
    xcb_translate_coordinates_reply_t *tr =
        xcb_translate_coordinates_reply (c, tc, nullptr);
    if (!gr || !tr) {
        free (gr);
        free (tr);
        return false;
    }
    *x = tr->dst_x;
    *y = tr->dst_y;
    *w = gr->width;
    *h = gr->height;
    free (gr);
    free (tr);
    return true;
}

static bool wait_for_geometry (xcb_connection_t *c, xcb_window_t root,
                               xcb_window_t win, int ex, int ey, int ew, int eh,
                               int timeout_ms)
{
    for (int elapsed = 0; elapsed < timeout_ms; elapsed += 25) {
        int x = 0, y = 0, w = 0, h = 0;
        if (get_root_geometry (c, root, win, &x, &y, &w, &h) && x == ex &&
            y == ey && w == ew && h == eh) {
            return true;
        }
        sleep_ms (25);
    }
    return false;
}

static bool read_u32_prop4 (xcb_connection_t *c, xcb_window_t win,
                            xcb_atom_t prop, uint32_t out[4])
{
    xcb_get_property_cookie_t cookie =
        xcb_get_property (c, 0, win, prop, XCB_ATOM_CARDINAL, 0, 4);
    xcb_get_property_reply_t *reply =
        xcb_get_property_reply (c, cookie, nullptr);
    if (!reply) {
        return false;
    }
    bool ok = false;
    if (reply->type == XCB_ATOM_CARDINAL && reply->format == 32 &&
        xcb_get_property_value_length (reply) == 4 * (int)sizeof (uint32_t)) {
        memcpy (out, xcb_get_property_value (reply), 4 * sizeof (uint32_t));
        ok = true;
    }
    free (reply);
    return ok;
}

static void send_root_msg (xcb_connection_t *c, xcb_window_t root,
                           xcb_window_t win, xcb_atom_t type, uint32_t d0,
                           uint32_t d1, uint32_t d2, uint32_t d3, uint32_t d4)
{
    xcb_client_message_event_t ev = {};
    ev.response_type = XCB_CLIENT_MESSAGE;
    ev.format = 32;
    ev.window = win;
    ev.type = type;
    ev.data.data32[0] = d0;
    ev.data.data32[1] = d1;
    ev.data.data32[2] = d2;
    ev.data.data32[3] = d3;
    ev.data.data32[4] = d4;

    xcb_send_event (
        c, 0, root,
        XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT |
            XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,
        (const char *)&ev);
    xcb_flush (c);
}

static bool setup_two_monitors (xcb_connection_t *c, xcb_window_t root,
                                int scr_w, int scr_h, xcb_atom_t name_l,
                                xcb_atom_t name_r, uint32_t *idx_l,
                                uint32_t *idx_r)
{
    uint16_t half_w = (uint16_t)(scr_w / 2);

    xcb_randr_monitor_info_t ml = {};
    ml.name = name_l;
    ml.primary = 1;
    ml.x = 0;
    ml.y = 0;
    ml.width = half_w;
    ml.height = (uint16_t)scr_h;

    xcb_randr_monitor_info_t mr = {};
    mr.name = name_r;
    mr.primary = 0;
    mr.x = (int16_t)half_w;
    mr.y = 0;
    mr.width = (uint16_t)(scr_w - half_w);
    mr.height = (uint16_t)scr_h;

    xcb_void_cookie_t cl = xcb_randr_set_monitor_checked (c, root, &ml);
    xcb_void_cookie_t cr = xcb_randr_set_monitor_checked (c, root, &mr);
    xcb_generic_error_t *el = xcb_request_check (c, cl);
    xcb_generic_error_t *er = xcb_request_check (c, cr);
    if (el || er) {
        free (el);
        free (er);
        return false;
    }

    xcb_randr_get_monitors_cookie_t gc = xcb_randr_get_monitors (c, root, 1);
    xcb_randr_get_monitors_reply_t *gr =
        xcb_randr_get_monitors_reply (c, gc, nullptr);
    if (!gr) {
        return false;
    }

    bool found_l = false, found_r = false;
    uint32_t i = 0;
    for (xcb_randr_monitor_info_iterator_t it =
             xcb_randr_get_monitors_monitors_iterator (gr);
         it.rem; xcb_randr_monitor_info_next (&it), ++i) {
        if (it.data->name == name_l) {
            *idx_l = i;
            found_l = true;
        } else if (it.data->name == name_r) {
            *idx_r = i;
            found_r = true;
        }
    }
    free (gr);
    return found_l && found_r;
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
        fprintf (stderr, "fullscreenmonitors: cannot open X display\n");
        xcb_disconnect (c);
        return 1;
    }

    xcb_screen_iterator_t iter = xcb_setup_roots_iterator (xcb_get_setup (c));
    for (int i = 0; i < screen_num; ++i) {
        xcb_screen_next (&iter);
    }
    const xcb_screen_t *scr = iter.data;
    xcb_window_t root = scr->root;
    int scr_w = scr->width_in_pixels;
    int scr_h = scr->height_in_pixels;
    int half_w = scr_w / 2;

    xcb_atom_t mon_name_l = intern_atom (c, "OB-TEST-L");
    xcb_atom_t mon_name_r = intern_atom (c, "OB-TEST-R");
    uint32_t idx_l = 0, idx_r = 0;

    if (!setup_two_monitors (c, root, scr_w, scr_h, mon_name_l, mon_name_r,
                             &idx_l, &idx_r)) {
        fprintf (stderr,
                 "fullscreenmonitors: failed to configure 2 RandR 1.5 "
                 "monitors\n");
        xcb_disconnect (c);
        return 1;
    }

    pid_t wm_pid = fork ();
    if (wm_pid == 0) {
        execl (ob_bin, ob_bin, "--config-file", rc_path, (char *)nullptr);
        perror ("execl openbox");
        _exit (127);
    }
    if (wm_pid < 0) {
        perror ("fork");
        xcb_randr_delete_monitor (c, root, mon_name_l);
        xcb_randr_delete_monitor (c, root, mon_name_r);
        xcb_flush (c);
        xcb_disconnect (c);
        return 1;
    }

    int rc = 1;
    if (!wait_for_wm (c, root, 5000)) {
        fprintf (stderr, "fullscreenmonitors: openbox did not start\n");
        goto cleanup;
    }

    xcb_atom_t net_supported = intern_atom (c, "_NET_SUPPORTED");
    xcb_atom_t net_wm_state = intern_atom (c, "_NET_WM_STATE");
    xcb_atom_t state_fs = intern_atom (c, "_NET_WM_STATE_FULLSCREEN");
    xcb_atom_t net_wm_fs_mon = intern_atom (c, "_NET_WM_FULLSCREEN_MONITORS");

    /* 1. _NET_SUPPORTED must advertise _NET_WM_FULLSCREEN_MONITORS */
    if (!has_atom_in_prop (c, root, net_supported, net_wm_fs_mon)) {
        fprintf (stderr,
                 "fullscreenmonitors: _NET_WM_FULLSCREEN_MONITORS missing "
                 "from _NET_SUPPORTED\n");
        goto cleanup;
    }

    /* 2. Map window on left monitor and fullscreen -> fills left half only */
    xcb_window_t win = xcb_generate_id (c);
    uint32_t vals[1] = {scr->white_pixel};
    xcb_create_window (c, XCB_COPY_FROM_PARENT, win, root, 50, 50, 300, 200, 0,
                       XCB_WINDOW_CLASS_INPUT_OUTPUT, scr->root_visual,
                       XCB_CW_BACK_PIXEL, vals);
    xcb_map_window (c, win);
    xcb_flush (c);
    sleep_ms (150);

    send_root_msg (c, root, win, net_wm_state, 1 /* ADD */, state_fs, 0, 0, 0);
    if (!wait_for_geometry (c, root, win, 0, 0, half_w, scr_h, 3000)) {
        int gx = 0, gy = 0, gw = 0, gh = 0;
        get_root_geometry (c, root, win, &gx, &gy, &gw, &gh);
        fprintf (stderr,
                 "fullscreenmonitors: single-monitor fullscreen got "
                 "(%d,%d %dx%d), expected (0,0 %dx%d)\n",
                 gx, gy, gw, gh, half_w, scr_h);
        goto cleanup;
    }

    /* 3. Span both monitors: top=L, bottom=L, left=L, right=R */
    send_root_msg (c, root, win, net_wm_fs_mon, idx_l, idx_l, idx_l, idx_r, 1);
    if (!wait_for_geometry (c, root, win, 0, 0, scr_w, scr_h, 3000)) {
        int gx = 0, gy = 0, gw = 0, gh = 0;
        get_root_geometry (c, root, win, &gx, &gy, &gw, &gh);
        fprintf (stderr,
                 "fullscreenmonitors: dual-monitor span got (%d,%d %dx%d), "
                 "expected (0,0 %dx%d)\n",
                 gx, gy, gw, gh, scr_w, scr_h);
        goto cleanup;
    }
    uint32_t prop_vals[4] = {};
    if (!read_u32_prop4 (c, win, net_wm_fs_mon, prop_vals) ||
        prop_vals[0] != idx_l || prop_vals[1] != idx_l ||
        prop_vals[2] != idx_l || prop_vals[3] != idx_r) {
        fprintf (stderr,
                 "fullscreenmonitors: _NET_WM_FULLSCREEN_MONITORS property "
                 "mismatch\n");
        goto cleanup;
    }

    /* 4. Move fullscreen to right monitor only: [R, R, R, R] */
    send_root_msg (c, root, win, net_wm_fs_mon, idx_r, idx_r, idx_r, idx_r, 1);
    if (!wait_for_geometry (c, root, win, half_w, 0, scr_w - half_w, scr_h,
                            3000)) {
        int gx = 0, gy = 0, gw = 0, gh = 0;
        get_root_geometry (c, root, win, &gx, &gy, &gw, &gh);
        fprintf (stderr,
                 "fullscreenmonitors: right-monitor fullscreen got "
                 "(%d,%d %dx%d), expected (%d,0 %dx%d)\n",
                 gx, gy, gw, gh, half_w, scr_w - half_w, scr_h);
        goto cleanup;
    }

    /* 5. Out-of-range indices clear _NET_WM_FULLSCREEN_MONITORS property */
    send_root_msg (c, root, win, net_wm_fs_mon, 99, 99, 99, 99, 1);
    sleep_ms (150);
    if (read_u32_prop4 (c, win, net_wm_fs_mon, prop_vals)) {
        fprintf (stderr,
                 "fullscreenmonitors: property was not cleared on "
                 "out-of-range request\n");
        goto cleanup;
    }

    printf ("fullscreenmonitors: all 5 scenarios passed\n");
    rc = 0;

cleanup:
    kill (wm_pid, SIGTERM);
    waitpid (wm_pid, nullptr, 0);
    xcb_randr_delete_monitor (c, root, mon_name_l);
    xcb_randr_delete_monitor (c, root, mon_name_r);
    xcb_flush (c);
    xcb_disconnect (c);
    return rc;
}
