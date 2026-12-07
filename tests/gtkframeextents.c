/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   tests/gtkframeextents.c for the Openbox window manager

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
 * Test: _GTK_FRAME_EXTENTS support.
 *
 * Self-contained X11 integration test. Launches Openbox on the current
 * $DISPLAY and verifies:
 *
 *   Usage: gtkframeextents [path/to/openbox] [ignored]
 *
 *   1. Root _NET_SUPPORTED advertises _GTK_FRAME_EXTENTS.
 *   2. An undecorated CSD window with _GTK_FRAME_EXTENTS = [20, 20, 15, 25]
 *      is placed centered by its visible bounds (360x260), not its shadow
 *      bounds (400x300).
 *   3. Maximizing the window expands its geometry by _GTK_FRAME_EXTENTS so
 *      the visible bounds match the workarea: (-20, -15, W+40, H+40).
 *   4. Updating _GTK_FRAME_EXTENTS to [0, 0, 0, 0] while maximized (as GTK3/4
 *      does) immediately reconfigures the window to (0, 0, W, H).
 *   5. Unmaximizing restores the pre-max geometry.
 *   6. _NET_MOVERESIZE_WINDOW to (-20, -15) allows the shadow overhang so the
 *      visible top-left sits flush at (0, 0).
 *   7. MoveToEdgeEast aligns the visible right edge flush with the screen's
 *      right edge (x = W - 400 + 20).
 *   8. GrowToEdgeSouth grows the visible bottom edge flush with the screen's
 *      bottom edge (h = H + 15 + 25).
 *   9. Interactive drag-move edge resistance snaps the visible left edge flush
 *      to x = 0 (X11 x = -20) when dragged 10px past the screen edge.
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
#include <xcb/xtest.h>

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

static xcb_keycode_t keysym_to_keycode (xcb_connection_t *c,
                                        xcb_keysym_t target)
{
    const xcb_setup_t *setup = xcb_get_setup (c);
    xcb_keycode_t min_kc = setup->min_keycode;
    xcb_keycode_t max_kc = setup->max_keycode;
    int count = (int)max_kc - (int)min_kc + 1;

    xcb_get_keyboard_mapping_cookie_t cookie =
        xcb_get_keyboard_mapping (c, min_kc, (uint8_t)count);
    xcb_get_keyboard_mapping_reply_t *reply =
        xcb_get_keyboard_mapping_reply (c, cookie, nullptr);
    if (!reply) {
        return 0;
    }

    xcb_keysym_t *syms = xcb_get_keyboard_mapping_keysyms (reply);
    int per_kc = reply->keysyms_per_keycode;
    xcb_keycode_t found = 0;

    for (int i = 0; i < count && !found; ++i) {
        for (int j = 0; j < per_kc; ++j) {
            if (syms[i * per_kc + j] == target) {
                found = (xcb_keycode_t)(min_kc + i);
                break;
            }
        }
    }
    free (reply);
    return found;
}

static void tap_key (xcb_connection_t *c, xcb_window_t root, xcb_keycode_t kc)
{
    xcb_test_fake_input (c, XCB_KEY_PRESS, kc, XCB_CURRENT_TIME, root, 0, 0, 0);
    xcb_flush (c);
    sleep_ms (30);
    xcb_test_fake_input (c, XCB_KEY_RELEASE, kc, XCB_CURRENT_TIME, root, 0, 0,
                         0);
    xcb_flush (c);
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

static bool write_test_rc (char *dir_tmpl, char *rc_out, size_t rc_out_sz)
{
    if (!mkdtemp (dir_tmpl)) {
        return false;
    }
    snprintf (rc_out, rc_out_sz, "%s/rc.xml", dir_tmpl);
    FILE *f = fopen (rc_out, "w");
    if (!f) {
        return false;
    }
    fputs (
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<openbox_config xmlns=\"http://openbox.org/3.4/rc\">\n"
        "  <resistance>\n"
        "    <strength>15</strength>\n"
        "    <screen_edge_strength>20</screen_edge_strength>\n"
        "  </resistance>\n"
        "  <focus><focusNew>yes</focusNew></focus>\n"
        "  <placement>\n"
        "    <policy>Smart</policy>\n"
        "    <center>yes</center>\n"
        "  </placement>\n"
        "  <desktops><number>1</number></desktops>\n"
        "  <resize><drawContents>yes</drawContents></resize>\n"
        "  <keyboard>\n"
        "    <keybind key=\"F1\">\n"
        "      <action name=\"MoveToEdge\"><direction>east</direction></action>\n"
        "    </keybind>\n"
        "    <keybind key=\"F2\">\n"
        "      <action name=\"GrowToEdge\"><direction>south</direction></action>\n"
        "    </keybind>\n"
        "    <keybind key=\"F3\">\n"
        "      <action name=\"MoveResizeTo\">\n"
        "        <x>0</x><y>0</y><width>50%</width><height>100%</height>\n"
        "      </action>\n"
        "    </keybind>\n"
        "  </keyboard>\n"
        "</openbox_config>\n",
        f);
    fclose (f);
    return true;
}

int main (int argc, char **argv)
{
    const char *ob_bin = argc > 1 ? argv[1] : "./build/openbox/openbox";
    char tmpdir[] = "/tmp/ob-gtkext-XXXXXX";
    char rc_path[PATH_MAX];
    if (!write_test_rc (tmpdir, rc_path, sizeof (rc_path))) {
        perror ("write_test_rc");
        return 1;
    }

    int screen_num = 0;
    xcb_connection_t *c = xcb_connect (nullptr, &screen_num);
    if (xcb_connection_has_error (c)) {
        fprintf (stderr, "gtkframeextents: cannot open X display\n");
        xcb_disconnect (c);
        unlink (rc_path);
        rmdir (tmpdir);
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

    pid_t wm_pid = fork ();
    if (wm_pid == 0) {
        execl (ob_bin, ob_bin, "--config-file", rc_path, (char *)nullptr);
        perror ("execl openbox");
        _exit (127);
    }
    if (wm_pid < 0) {
        perror ("fork");
        xcb_disconnect (c);
        unlink (rc_path);
        rmdir (tmpdir);
        return 1;
    }

    int rc = 1;
    if (!wait_for_wm (c, root, 5000)) {
        fprintf (stderr, "gtkframeextents: openbox did not start\n");
        goto cleanup;
    }

    xcb_atom_t net_supported = intern_atom (c, "_NET_SUPPORTED");
    xcb_atom_t gtk_frame_extents = intern_atom (c, "_GTK_FRAME_EXTENTS");
    xcb_atom_t motif_wm_hints = intern_atom (c, "_MOTIF_WM_HINTS");
    xcb_atom_t net_wm_state = intern_atom (c, "_NET_WM_STATE");
    xcb_atom_t max_horz = intern_atom (c, "_NET_WM_STATE_MAXIMIZED_HORZ");
    xcb_atom_t max_vert = intern_atom (c, "_NET_WM_STATE_MAXIMIZED_VERT");
    xcb_atom_t net_moveresize_window =
        intern_atom (c, "_NET_MOVERESIZE_WINDOW");
    xcb_atom_t net_wm_moveresize = intern_atom (c, "_NET_WM_MOVERESIZE");

    /* 1. _NET_SUPPORTED must advertise _GTK_FRAME_EXTENTS */
    if (!has_atom_in_prop (c, root, net_supported, gtk_frame_extents)) {
        fprintf (stderr,
                 "gtkframeextents: _GTK_FRAME_EXTENTS missing from "
                 "_NET_SUPPORTED\n");
        goto cleanup;
    }

    /* 2. Undecorated CSD window with _GTK_FRAME_EXTENTS = [20, 20, 15, 25] */
    const int ext_l = 20, ext_r = 20, ext_t = 15, ext_b = 25;
    const int init_w = 400, init_h = 300;

    xcb_window_t win = xcb_generate_id (c);
    uint32_t vals[1] = {scr->white_pixel};
    xcb_create_window (c, XCB_COPY_FROM_PARENT, win, root, 0, 0, init_w, init_h,
                       0, XCB_WINDOW_CLASS_INPUT_OUTPUT, scr->root_visual,
                       XCB_CW_BACK_PIXEL, vals);

    uint32_t mwm[5] = {2, 0, 0, 0, 0}; /* MWM_HINTS_DECORATIONS = 0 */
    xcb_change_property (c, XCB_PROP_MODE_REPLACE, win, motif_wm_hints,
                         motif_wm_hints, 32, 5, mwm);

    uint32_t extents[4] = {ext_l, ext_r, ext_t, ext_b};
    xcb_change_property (c, XCB_PROP_MODE_REPLACE, win, gtk_frame_extents,
                         XCB_ATOM_CARDINAL, 32, 4, extents);

    xcb_map_window (c, win);
    xcb_flush (c);

    const int vis_w = init_w - ext_l - ext_r;
    const int vis_h = init_h - ext_t - ext_b;
    const int placed_x = (scr_w - vis_w) / 2 - ext_l;
    const int placed_y = (scr_h - vis_h) / 2 - ext_t;

    if (!wait_for_geometry (c, root, win, placed_x, placed_y, init_w, init_h,
                            3000)) {
        int gx = 0, gy = 0, gw = 0, gh = 0;
        get_root_geometry (c, root, win, &gx, &gy, &gw, &gh);
        fprintf (stderr,
                 "gtkframeextents: initial placement got (%d,%d %dx%d), "
                 "expected (%d,%d %dx%d)\n",
                 gx, gy, gw, gh, placed_x, placed_y, init_w, init_h);
        goto cleanup;
    }

    /* 3. Maximize -> visible rect fills screen, X11 geometry expands by extents */
    send_root_msg (c, root, win, net_wm_state, 1 /* ADD */, max_horz, max_vert,
                   0, 0);
    if (!wait_for_geometry (c, root, win, -ext_l, -ext_t,
                            scr_w + ext_l + ext_r, scr_h + ext_t + ext_b,
                            3000)) {
        int gx = 0, gy = 0, gw = 0, gh = 0;
        get_root_geometry (c, root, win, &gx, &gy, &gw, &gh);
        fprintf (stderr,
                 "gtkframeextents: maximized with extents got (%d,%d %dx%d), "
                 "expected (%d,%d %dx%d)\n",
                 gx, gy, gw, gh, -ext_l, -ext_t, scr_w + ext_l + ext_r,
                 scr_h + ext_t + ext_b);
        goto cleanup;
    }

    /* 4. Dynamic update to [0, 0, 0, 0] while maximized -> exact screen size */
    uint32_t zero_ext[4] = {0, 0, 0, 0};
    xcb_change_property (c, XCB_PROP_MODE_REPLACE, win, gtk_frame_extents,
                         XCB_ATOM_CARDINAL, 32, 4, zero_ext);
    xcb_flush (c);

    if (!wait_for_geometry (c, root, win, 0, 0, scr_w, scr_h, 3000)) {
        int gx = 0, gy = 0, gw = 0, gh = 0;
        get_root_geometry (c, root, win, &gx, &gy, &gw, &gh);
        fprintf (stderr,
                 "gtkframeextents: maximized after zeroing extents got "
                 "(%d,%d %dx%d), expected (0,0 %dx%d)\n",
                 gx, gy, gw, gh, scr_w, scr_h);
        goto cleanup;
    }

    /* 5. Unmaximize + restore extents -> returns to pre-max geometry */
    xcb_change_property (c, XCB_PROP_MODE_REPLACE, win, gtk_frame_extents,
                         XCB_ATOM_CARDINAL, 32, 4, extents);
    send_root_msg (c, root, win, net_wm_state, 0 /* REMOVE */, max_horz,
                   max_vert, 0, 0);
    if (!wait_for_geometry (c, root, win, placed_x, placed_y, init_w, init_h,
                            3000)) {
        int gx = 0, gy = 0, gw = 0, gh = 0;
        get_root_geometry (c, root, win, &gx, &gy, &gw, &gh);
        fprintf (stderr,
                 "gtkframeextents: unmaximize got (%d,%d %dx%d), "
                 "expected (%d,%d %dx%d)\n",
                 gx, gy, gw, gh, placed_x, placed_y, init_w, init_h);
        goto cleanup;
    }

    /* 6. Move flush to top-left screen edge: visible (0,0) -> X11 (-20,-15) */
    send_root_msg (c, root, win, net_moveresize_window,
                   (1u << 8) | (1u << 9) | 1u /* NorthWest + x + y */,
                   (uint32_t)(-ext_l), (uint32_t)(-ext_t), 0, 0);
    if (!wait_for_geometry (c, root, win, -ext_l, -ext_t, init_w, init_h,
                            3000)) {
        int gx = 0, gy = 0, gw = 0, gh = 0;
        get_root_geometry (c, root, win, &gx, &gy, &gw, &gh);
        fprintf (stderr,
                 "gtkframeextents: flush-edge move got (%d,%d %dx%d), "
                 "expected (%d,%d %dx%d)\n",
                 gx, gy, gw, gh, -ext_l, -ext_t, init_w, init_h);
        goto cleanup;
    }

    /* 7. MoveToEdgeEast (F1) -> visible right edge flush with scr_w */
    xcb_keycode_t kc_f1 = keysym_to_keycode (c, 0xffbe /* XK_F1 */);
    xcb_keycode_t kc_f2 = keysym_to_keycode (c, 0xffbf /* XK_F2 */);
    if (!kc_f1 || !kc_f2) {
        fprintf (stderr, "gtkframeextents: could not resolve F1/F2 keycodes\n");
        goto cleanup;
    }

    tap_key (c, root, kc_f1);
    const int east_x = scr_w - vis_w - ext_l;
    if (!wait_for_geometry (c, root, win, east_x, -ext_t, init_w, init_h,
                            3000)) {
        int gx = 0, gy = 0, gw = 0, gh = 0;
        get_root_geometry (c, root, win, &gx, &gy, &gw, &gh);
        fprintf (stderr,
                 "gtkframeextents: MoveToEdgeEast got (%d,%d %dx%d), "
                 "expected (%d,%d %dx%d)\n",
                 gx, gy, gw, gh, east_x, -ext_t, init_w, init_h);
        goto cleanup;
    }

    /* 8. GrowToEdgeSouth (F2) -> visible bottom edge flush with scr_h */
    tap_key (c, root, kc_f2);
    const int grown_h = scr_h + ext_t + ext_b;
    if (!wait_for_geometry (c, root, win, east_x, -ext_t, init_w, grown_h,
                            3000)) {
        int gx = 0, gy = 0, gw = 0, gh = 0;
        get_root_geometry (c, root, win, &gx, &gy, &gw, &gh);
        fprintf (stderr,
                 "gtkframeextents: GrowToEdgeSouth got (%d,%d %dx%d), "
                 "expected (%d,%d %dx%d)\n",
                 gx, gy, gw, gh, east_x, -ext_t, init_w, grown_h);
        goto cleanup;
    }

    /* 9. Interactive drag edge resistance: move to (100,100,400x300),
       visible left at 120; drag left by 130px (to visible -10, inside
       screen_edge_strength=20) -> must snap visible left to 0 (X11 x=-20) */
    send_root_msg (c, root, win, net_moveresize_window,
                   (1u << 8) | (1u << 9) | (1u << 10) | (1u << 11) | 1u, 100,
                   100, init_w, init_h);
    if (!wait_for_geometry (c, root, win, 100, 100, init_w, init_h, 3000)) {
        fprintf (stderr, "gtkframeextents: failed to reset geometry for drag\n");
        goto cleanup;
    }

    xcb_test_fake_input (c, XCB_MOTION_NOTIFY, 0, XCB_CURRENT_TIME, root, 250,
                         200, 0);
    xcb_test_fake_input (c, XCB_BUTTON_PRESS, 1, XCB_CURRENT_TIME, root, 0, 0,
                         0);
    xcb_flush (c);
    sleep_ms (50);

    send_root_msg (c, root, win, net_wm_moveresize, 250, 200,
                   8 /* _NET_WM_MOVERESIZE_MOVE */, 1, 1);
    sleep_ms (80);

    /* Step motion toward the left edge, then 10px past visible x=0 */
    xcb_test_fake_input (c, XCB_MOTION_NOTIFY, 0, XCB_CURRENT_TIME, root, 160,
                         200, 0);
    xcb_flush (c);
    sleep_ms (50);
    xcb_test_fake_input (c, XCB_MOTION_NOTIFY, 0, XCB_CURRENT_TIME, root, 120,
                         200, 0);
    xcb_flush (c);
    sleep_ms (50);
    xcb_test_fake_input (c, XCB_BUTTON_RELEASE, 1, XCB_CURRENT_TIME, root, 0, 0,
                         0);
    xcb_flush (c);

    if (!wait_for_geometry (c, root, win, -ext_l, 100, init_w, init_h, 3000)) {
        int gx = 0, gy = 0, gw = 0, gh = 0;
        get_root_geometry (c, root, win, &gx, &gy, &gw, &gh);
        fprintf (stderr,
                 "gtkframeextents: drag resistance got (%d,%d %dx%d), "
                 "expected (%d,100 %dx%d)\n",
                 gx, gy, gw, gh, -ext_l, init_w, init_h);
        goto cleanup;
    }

    /* 10. MoveResizeTo (x=0, y=0, width=50%, height=100%) must align visible
       edges flush with (0, 0) and (scr_w/2 x scr_h) */
    {
        xcb_keycode_t kc_f3 = keysym_to_keycode (c, 0xffc0 /* XK_F3 */);
        if (!kc_f3) {
            fprintf (stderr, "gtkframeextents: cannot resolve F3 keycode\n");
            goto cleanup;
        }
        tap_key (c, root, kc_f3);
        const int exp_w = (scr_w / 2) + ext_l + ext_r;
        const int exp_h = scr_h + ext_t + ext_b;
        if (!wait_for_geometry (c, root, win, -ext_l, -ext_t, exp_w, exp_h,
                                3000)) {
            int gx = 0, gy = 0, gw = 0, gh = 0;
            get_root_geometry (c, root, win, &gx, &gy, &gw, &gh);
            fprintf (stderr,
                     "gtkframeextents: MoveResizeTo got (%d,%d %dx%d), "
                     "expected (%d,%d %dx%d)\n",
                     gx, gy, gw, gh, -ext_l, -ext_t, exp_w, exp_h);
            goto cleanup;
        }
    }

    printf ("gtkframeextents: all 10 scenarios passed\n");
    rc = 0;

cleanup:
    kill (wm_pid, SIGTERM);
    waitpid (wm_pid, nullptr, 0);
    xcb_disconnect (c);
    unlink (rc_path);
    rmdir (tmpdir);
    return rc;
}
