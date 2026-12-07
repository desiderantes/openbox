/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   tests/pointerbarriers.cfor the Openbox window manager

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
 * Test: Optional XFixes 5.0 pointer barriers along multi-monitor seams.
 *
 * Self-contained X11 integration test. Splits the current $DISPLAY into two
 * RandR 1.5 monitors ("OB-BAR-L" left half, "OB-BAR-R" right half), launches
 * Openbox with <resistance><pointer_barriers>60</pointer_barriers></resistance>,
 * and verifies:
 *
 *   Usage: pointerbarriers [path/to/openbox] [ignored]
 *
 *   1. Relative pointer motion from (half_w - 40, 20) by (+80, 0) across the
 *      top corner seam is blocked by the XFixes barrier (root_x < half_w).
 *   2. Relative pointer motion from (half_w - 40, scr_h / 2) by (+80, 0)
 *      across the middle of the seam crosses freely (root_x >= half_w).
 *   3. After Openbox exits cleanly, the barriers are destroyed and relative
 *      motion from (half_w - 40, 20) by (+80, 0) crosses freely.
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

static bool get_pointer_pos (xcb_connection_t *c, xcb_window_t root, int *x,
                             int *y)
{
    xcb_query_pointer_cookie_t qc = xcb_query_pointer (c, root);
    xcb_query_pointer_reply_t *qr = xcb_query_pointer_reply (c, qc, nullptr);
    if (!qr) {
        return false;
    }
    *x = qr->root_x;
    *y = qr->root_y;
    free (qr);
    return true;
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
        "    <strength>10</strength>\n"
        "    <screen_edge_strength>20</screen_edge_strength>\n"
        "    <pointer_barriers>60</pointer_barriers>\n"
        "  </resistance>\n"
        "  <desktops><number>1</number></desktops>\n"
        "</openbox_config>\n",
        f);
    fclose (f);
    return true;
}

int main (int argc, char **argv)
{
    const char *ob_bin = argc > 1 ? argv[1] : "./build/openbox/openbox";
    char tmpdir[] = "/tmp/ob-barriers-XXXXXX";
    char rc_path[PATH_MAX];
    if (!write_test_rc (tmpdir, rc_path, sizeof (rc_path))) {
        perror ("write_test_rc");
        return 1;
    }

    int screen_num = 0;
    xcb_connection_t *c = xcb_connect (nullptr, &screen_num);
    if (xcb_connection_has_error (c)) {
        fprintf (stderr, "pointerbarriers: cannot open X display\n");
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
    int half_w = scr_w / 2;

    xcb_atom_t name_l = intern_atom (c, "OB-BAR-L");
    xcb_atom_t name_r = intern_atom (c, "OB-BAR-R");

    xcb_randr_monitor_info_t ml = {
        .name = name_l,
        .primary = 1,
        .x = 0,
        .y = 0,
        .width = (uint16_t)half_w,
        .height = (uint16_t)scr_h,
    };
    xcb_randr_monitor_info_t mr = {
        .name = name_r,
        .primary = 0,
        .x = (int16_t)half_w,
        .y = 0,
        .width = (uint16_t)(scr_w - half_w),
        .height = (uint16_t)scr_h,
    };
    xcb_generic_error_t *el =
        xcb_request_check (c, xcb_randr_set_monitor_checked (c, root, &ml));
    xcb_generic_error_t *er =
        xcb_request_check (c, xcb_randr_set_monitor_checked (c, root, &mr));
    if (el || er) {
        fprintf (stderr, "pointerbarriers: xcb_randr_set_monitor failed\n");
        free (el);
        free (er);
        xcb_disconnect (c);
        unlink (rc_path);
        rmdir (tmpdir);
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
        xcb_randr_delete_monitor (c, root, name_l);
        xcb_randr_delete_monitor (c, root, name_r);
        xcb_flush (c);
        xcb_disconnect (c);
        unlink (rc_path);
        rmdir (tmpdir);
        return 1;
    }

    int rc = 1;
    bool wm_running = true;
    if (!wait_for_wm (c, root, 5000)) {
        fprintf (stderr, "pointerbarriers: openbox did not start\n");
        goto cleanup;
    }
    sleep_ms (100);

    /* 1. Top corner barrier at x = half_w, y in [0, 59]: relative motion
       from (half_w - 40, 20) by (+80, 0) must be clamped at x < half_w */
    xcb_warp_pointer (c, XCB_NONE, root, 0, 0, 0, 0, (int16_t)(half_w - 40),
                      20);
    xcb_flush (c);
    sleep_ms (50);
    xcb_test_fake_input (c, XCB_MOTION_NOTIFY, 1 /* relative */,
                         XCB_CURRENT_TIME, root, 80, 0, 0);
    xcb_flush (c);
    sleep_ms (50);

    int px = 0, py = 0;
    if (!get_pointer_pos (c, root, &px, &py) || px >= half_w) {
        fprintf (stderr,
                 "pointerbarriers: top corner barrier did not block pointer "
                 "(got x=%d, expected < %d)\n",
                 px, half_w);
        goto cleanup;
    }

    /* 2. Middle of seam (y = scr_h / 2) has no barrier -> crosses freely */
    xcb_warp_pointer (c, XCB_NONE, root, 0, 0, 0, 0, (int16_t)(half_w - 40),
                      (int16_t)(scr_h / 2));
    xcb_flush (c);
    sleep_ms (50);
    xcb_test_fake_input (c, XCB_MOTION_NOTIFY, 1 /* relative */,
                         XCB_CURRENT_TIME, root, 80, 0, 0);
    xcb_flush (c);
    sleep_ms (50);

    if (!get_pointer_pos (c, root, &px, &py) || px < half_w) {
        fprintf (stderr,
                 "pointerbarriers: middle seam unexpectedly blocked pointer "
                 "(got x=%d, expected >= %d)\n",
                 px, half_w);
        goto cleanup;
    }

    /* 3. Stop Openbox -> barriers must be destroyed so top corner crosses */
    kill (wm_pid, SIGTERM);
    waitpid (wm_pid, nullptr, 0);
    wm_running = false;
    sleep_ms (50);

    xcb_warp_pointer (c, XCB_NONE, root, 0, 0, 0, 0, (int16_t)(half_w - 40),
                      20);
    xcb_flush (c);
    sleep_ms (50);
    xcb_test_fake_input (c, XCB_MOTION_NOTIFY, 1 /* relative */,
                         XCB_CURRENT_TIME, root, 80, 0, 0);
    xcb_flush (c);
    sleep_ms (50);

    if (!get_pointer_pos (c, root, &px, &py) || px < half_w) {
        fprintf (stderr,
                 "pointerbarriers: barrier still active after Openbox exit "
                 "(got x=%d, expected >= %d)\n",
                 px, half_w);
        goto cleanup;
    }

    printf ("pointerbarriers: all 3 scenarios passed\n");
    rc = 0;

cleanup:
    if (wm_running) {
        kill (wm_pid, SIGTERM);
        waitpid (wm_pid, nullptr, 0);
    }
    xcb_randr_delete_monitor (c, root, name_l);
    xcb_randr_delete_monitor (c, root, name_r);
    xcb_flush (c);
    xcb_disconnect (c);
    unlink (rc_path);
    rmdir (tmpdir);
    return rc;
}
