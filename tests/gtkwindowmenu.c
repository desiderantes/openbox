/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   tests/gtkwindowmenu.cfor the Openbox window manager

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
 * Test: _GTK_SHOW_WINDOW_MENU support.
 *
 * Self-contained X11 integration test. Launches Openbox on the current
 * $DISPLAY and verifies:
 *
 *   Usage: gtkwindowmenu [path/to/openbox] [path/to/data/rc.xml]
 *
 *   1. Root _NET_SUPPORTED advertises _GTK_SHOW_WINDOW_MENU.
 *   2. Sending _GTK_SHOW_WINDOW_MENU for an unmapped window does not open a
 *      menu.
 *   3. Sending _GTK_SHOW_WINDOW_MENU for a mapped client at (220, 150) opens
 *      Openbox's client-menu popup positioned at (220, 150).
 *   4. Sending _GTK_SHOW_WINDOW_MENU again while the client-menu is already
 *      visible does not spawn a duplicate menu window.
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

static bool wait_for_client_managed (xcb_connection_t *c, xcb_window_t root,
                                     xcb_atom_t client_list, xcb_window_t win,
                                     int timeout_ms)
{
    for (int elapsed = 0; elapsed < timeout_ms; elapsed += 25) {
        xcb_get_property_cookie_t cookie =
            xcb_get_property (c, 0, root, client_list, XCB_ATOM_WINDOW, 0, 64);
        xcb_get_property_reply_t *reply =
            xcb_get_property_reply (c, cookie, nullptr);
        if (reply) {
            bool found = false;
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
            if (found) {
                return true;
            }
        }
        sleep_ms (25);
    }
    return false;
}

static void send_show_window_menu (xcb_connection_t *c, xcb_window_t root,
                                   xcb_window_t target, xcb_atom_t msg_type,
                                   int32_t x_root, int32_t y_root)
{
    xcb_client_message_event_t ev = {};
    ev.response_type = XCB_CLIENT_MESSAGE;
    ev.format = 32;
    ev.window = target;
    ev.type = msg_type;
    ev.data.data32[0] = 0;
    ev.data.data32[1] = (uint32_t)x_root;
    ev.data.data32[2] = (uint32_t)y_root;

    xcb_send_event (
        c, 0, root,
        XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT |
            XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,
        (const char *)&ev);
    xcb_flush (c);
}

typedef struct {
    xcb_window_t win;
    int16_t x;
    int16_t y;
    uint16_t width;
    uint16_t height;
} PopupInfo;

static int find_mapped_top_windows (xcb_connection_t *c, xcb_window_t root,
                                    PopupInfo *out, int max_out)
{
    xcb_query_tree_cookie_t tc = xcb_query_tree (c, root);
    xcb_query_tree_reply_t *tr = xcb_query_tree_reply (c, tc, nullptr);
    if (!tr) {
        return 0;
    }

    int nchildren = xcb_query_tree_children_length (tr);
    const xcb_window_t *children = xcb_query_tree_children (tr);

    int count = 0;
    for (int i = 0; i < nchildren; ++i) {
        xcb_get_window_attributes_cookie_t ac =
            xcb_get_window_attributes (c, children[i]);
        xcb_get_geometry_cookie_t gc = xcb_get_geometry (c, children[i]);
        xcb_get_window_attributes_reply_t *ar =
            xcb_get_window_attributes_reply (c, ac, nullptr);
        xcb_get_geometry_reply_t *gr = xcb_get_geometry_reply (c, gc, nullptr);

        if (ar && gr && ar->map_state == XCB_MAP_STATE_VIEWABLE) {
            if (out && count < max_out) {
                out[count].win = children[i];
                out[count].x = gr->x;
                out[count].y = gr->y;
                out[count].width = gr->width;
                out[count].height = gr->height;
            }
            ++count;
        }
        free (ar);
        free (gr);
    }

    free (tr);
    return count;
}

static bool contains_window (const PopupInfo *list, int n, xcb_window_t w)
{
    for (int i = 0; i < n; ++i) {
        if (list[i].win == w) {
            return true;
        }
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
        fprintf (stderr, "gtkwindowmenu: cannot open X display\n");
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
        fprintf (stderr, "gtkwindowmenu: openbox did not start\n");
        goto cleanup;
    }

    xcb_atom_t net_supported = intern_atom (c, "_NET_SUPPORTED");
    xcb_atom_t net_client_list = intern_atom (c, "_NET_CLIENT_LIST");
    xcb_atom_t gtk_show_window_menu = intern_atom (c, "_GTK_SHOW_WINDOW_MENU");

    /* 1. _NET_SUPPORTED must advertise _GTK_SHOW_WINDOW_MENU */
    if (!has_atom_in_prop (c, root, net_supported, gtk_show_window_menu)) {
        fprintf (stderr,
                 "gtkwindowmenu: _GTK_SHOW_WINDOW_MENU missing from "
                 "_NET_SUPPORTED\n");
        goto cleanup;
    }

    /* Create and map client A */
    xcb_window_t win_a = xcb_generate_id (c);
    uint32_t vals[1] = {scr->white_pixel};
    xcb_create_window (c, XCB_COPY_FROM_PARENT, win_a, root, 100, 100, 300, 200,
                       0, XCB_WINDOW_CLASS_INPUT_OUTPUT, scr->root_visual,
                       XCB_CW_BACK_PIXEL, vals);
    xcb_map_window (c, win_a);

    /* Create unmapped window B */
    xcb_window_t win_b = xcb_generate_id (c);
    xcb_create_window (c, XCB_COPY_FROM_PARENT, win_b, root, 100, 100, 200, 150,
                       0, XCB_WINDOW_CLASS_INPUT_OUTPUT, scr->root_visual,
                       XCB_CW_BACK_PIXEL, vals);
    xcb_flush (c);

    if (!wait_for_client_managed (c, root, net_client_list, win_a, 3000)) {
        fprintf (stderr, "gtkwindowmenu: window A was not managed\n");
        goto cleanup;
    }

    PopupInfo before[32];
    int n_before = find_mapped_top_windows (c, root, before, 32);

    /* 2. _GTK_SHOW_WINDOW_MENU on unmapped window B must not open a menu */
    send_show_window_menu (c, root, win_b, gtk_show_window_menu, 220, 150);
    sleep_ms (200);
    if (find_mapped_top_windows (c, root, nullptr, 0) != n_before) {
        fprintf (stderr,
                 "gtkwindowmenu: menu opened for unmapped window B\n");
        goto cleanup;
    }

    /* 3. _GTK_SHOW_WINDOW_MENU on mapped client A at (220, 150) */
    const int16_t target_x = 220;
    const int16_t target_y = 150;
    send_show_window_menu (c, root, win_a, gtk_show_window_menu, target_x,
                           target_y);

    PopupInfo menu_win = {};
    bool found_menu = false;
    for (int elapsed = 0; elapsed < 3000 && !found_menu; elapsed += 25) {
        PopupInfo after[32];
        int n_after = find_mapped_top_windows (c, root, after, 32);
        for (int i = 0; i < n_after; ++i) {
            if (!contains_window (before, n_before, after[i].win)) {
                menu_win = after[i];
                found_menu = true;
                break;
            }
        }
        if (!found_menu) {
            sleep_ms (25);
        }
    }

    if (!found_menu) {
        fprintf (stderr,
                 "gtkwindowmenu: client-menu did not appear after "
                 "_GTK_SHOW_WINDOW_MENU\n");
        goto cleanup;
    }

    if (menu_win.x != target_x || menu_win.y != target_y ||
        menu_win.width < 50 || menu_win.height < 100) {
        fprintf (stderr,
                 "gtkwindowmenu: unexpected menu geometry (%d,%d %ux%u), "
                 "expected (%d,%d)\n",
                 menu_win.x, menu_win.y, menu_win.width, menu_win.height,
                 target_x, target_y);
        goto cleanup;
    }

    /* 4. Duplicate _GTK_SHOW_WINDOW_MENU while open must not spawn a 2nd menu */
    send_show_window_menu (c, root, win_a, gtk_show_window_menu, 300, 200);
    sleep_ms (200);
    int n_after_dup = find_mapped_top_windows (c, root, nullptr, 0);
    if (n_after_dup != n_before + 1) {
        fprintf (stderr,
                 "gtkwindowmenu: expected %d popup(s) after duplicate request, "
                 "got %d\n",
                 n_before + 1, n_after_dup);
        goto cleanup;
    }

    printf ("gtkwindowmenu: all 4 scenarios passed (menu 0x%x at %d,%d %ux%u)\n",
            menu_win.win, menu_win.x, menu_win.y, menu_win.width,
            menu_win.height);
    rc = 0;

cleanup:
    kill (wm_pid, SIGTERM);
    waitpid (wm_pid, nullptr, 0);
    xcb_disconnect (c);
    return rc;
}
