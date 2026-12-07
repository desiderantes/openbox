/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   tests/namedmonitors.cfor the Openbox window manager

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
 * Test: RandR 1.5 named monitors in rc.xml rules and actions.
 *
 * Self-contained X11 integration test. Splits the current $DISPLAY into two
 * named RandR 1.5 monitors ("DP-1" left half, "HDMI-1" right half), launches
 * Openbox with a temporary rc.xml using those monitor names, and verifies:
 *
 *   Usage: namedmonitors [path/to/openbox] [ignored]
 *
 *   1. <application class="RightApp"><position><monitor>HDMI-1</monitor>...
 *      places the matching window on HDMI-1 (x >= half_w).
 *   2. <action name="MoveResizeTo"><monitor>DP-1</monitor> moves the window
 *      onto DP-1 (x < half_w).
 *   3. <action name="If"><monitor>DP-1</monitor><then><action
 *      name="MaximizeFull"/></then></action> matches DP-1 and maximizes the
 *      window onto DP-1.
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
        "  <focus><focusNew>yes</focusNew></focus>\n"
        "  <placement>\n"
        "    <policy>Smart</policy>\n"
        "    <center>yes</center>\n"
        "    <primaryMonitor>OB-MON-L</primaryMonitor>\n"
        "  </placement>\n"
        "  <desktops><number>1</number></desktops>\n"
        "  <keyboard>\n"
        "    <keybind key=\"F1\">\n"
        "      <action name=\"MoveResizeTo\">\n"
        "        <monitor>OB-MON-L</monitor>\n"
        "        <x>center</x>\n"
        "        <y>center</y>\n"
        "      </action>\n"
        "    </keybind>\n"
        "    <keybind key=\"F2\">\n"
        "      <action name=\"If\">\n"
        "        <monitor>ob-mon-l</monitor>\n"
        "        <then><action name=\"MaximizeFull\"/></then>\n"
        "      </action>\n"
        "    </keybind>\n"
        "  </keyboard>\n"
        "  <applications>\n"
        "    <application class=\"RightApp\">\n"
        "      <decor>no</decor>\n"
        "      <position>\n"
        "        <monitor>OB-MON-R</monitor>\n"
        "        <x>center</x>\n"
        "        <y>center</y>\n"
        "      </position>\n"
        "    </application>\n"
        "  </applications>\n"
        "</openbox_config>\n",
        f);
    fclose (f);
    return true;
}

int main (int argc, char **argv)
{
    const char *ob_bin = argc > 1 ? argv[1] : "./build/openbox/openbox";
    char tmpdir[] = "/tmp/ob-namedmon-XXXXXX";
    char rc_path[PATH_MAX];
    if (!write_test_rc (tmpdir, rc_path, sizeof (rc_path))) {
        perror ("write_test_rc");
        return 1;
    }

    int screen_num = 0;
    xcb_connection_t *c = xcb_connect (nullptr, &screen_num);
    if (xcb_connection_has_error (c)) {
        fprintf (stderr, "namedmonitors: cannot open X display\n");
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

    xcb_atom_t name_dp1 = intern_atom (c, "OB-MON-L");
    xcb_atom_t name_hdmi1 = intern_atom (c, "OB-MON-R");

    xcb_randr_monitor_info_t ml = {
        .name = name_dp1,
        .primary = 1,
        .x = 0,
        .y = 0,
        .width = (uint16_t)half_w,
        .height = (uint16_t)scr_h,
    };
    xcb_randr_monitor_info_t mr = {
        .name = name_hdmi1,
        .primary = 0,
        .x = (int16_t)half_w,
        .y = 0,
        .width = (uint16_t)(scr_w - half_w),
        .height = (uint16_t)scr_h,
    };
    xcb_void_cookie_t cl = xcb_randr_set_monitor_checked (c, root, &ml);
    xcb_void_cookie_t cr = xcb_randr_set_monitor_checked (c, root, &mr);
    xcb_generic_error_t *el = xcb_request_check (c, cl);
    xcb_generic_error_t *er = xcb_request_check (c, cr);
    if (el || er) {
        fprintf (stderr,
                 "namedmonitors: xcb_randr_set_monitor failed (el=%d er=%d "
                 "scr=%dx%d half=%d dp1=%u hdmi1=%u)\n",
                 el ? el->error_code : 0, er ? er->error_code : 0, scr_w, scr_h,
                 half_w, name_dp1, name_hdmi1);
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
        xcb_randr_delete_monitor (c, root, name_dp1);
        xcb_randr_delete_monitor (c, root, name_hdmi1);
        xcb_flush (c);
        xcb_disconnect (c);
        unlink (rc_path);
        rmdir (tmpdir);
        return 1;
    }

    int rc = 1;
    if (!wait_for_wm (c, root, 5000)) {
        fprintf (stderr, "namedmonitors: openbox did not start\n");
        goto cleanup;
    }

    /* 1. Map window matching class="RightApp" -> placed on HDMI-1 (x >= half_w) */
    xcb_window_t win = xcb_generate_id (c);
    uint32_t vals[1] = {scr->white_pixel};
    xcb_create_window (c, XCB_COPY_FROM_PARENT, win, root, 0, 0, 200, 150, 0,
                       XCB_WINDOW_CLASS_INPUT_OUTPUT, scr->root_visual,
                       XCB_CW_BACK_PIXEL, vals);
    const char wm_class[] = "right\0RightApp";
    xcb_change_property (c, XCB_PROP_MODE_REPLACE, win, XCB_ATOM_WM_CLASS,
                         XCB_ATOM_STRING, 8, sizeof (wm_class), wm_class);
    xcb_map_window (c, win);
    xcb_flush (c);

    int gx = 0, gy = 0, gw = 0, gh = 0;
    bool ok = false;
    for (int elapsed = 0; elapsed < 3000; elapsed += 25) {
        if (get_root_geometry (c, root, win, &gx, &gy, &gw, &gh) &&
            gx >= half_w) {
            ok = true;
            break;
        }
        sleep_ms (25);
    }
    if (!ok) {
        fprintf (stderr,
                 "namedmonitors: <application><monitor>HDMI-1 placed at "
                 "(%d,%d %dx%d), expected x >= %d\n",
                 gx, gy, gw, gh, half_w);
        goto cleanup;
    }

    /* 2. Press F1 -> MoveResizeTo <monitor>DP-1</monitor> moves to DP-1 */
    xcb_keycode_t kc_f1 = keysym_to_keycode (c, 0xffbe /* XK_F1 */);
    xcb_keycode_t kc_f2 = keysym_to_keycode (c, 0xffbf /* XK_F2 */);
    if (!kc_f1 || !kc_f2) {
        fprintf (stderr, "namedmonitors: could not resolve F1/F2 keycodes\n");
        goto cleanup;
    }

    tap_key (c, root, kc_f1);
    ok = false;
    for (int elapsed = 0; elapsed < 3000; elapsed += 25) {
        if (get_root_geometry (c, root, win, &gx, &gy, &gw, &gh) &&
            gx < half_w && gx > 0) {
            ok = true;
            break;
        }
        sleep_ms (25);
    }
    if (!ok) {
        fprintf (stderr,
                 "namedmonitors: MoveResizeTo DP-1 got (%d,%d %dx%d), "
                 "expected x < %d\n",
                 gx, gy, gw, gh, half_w);
        goto cleanup;
    }

    /* 3. Press F2 -> If <monitor>ob-mon-l</monitor> (case-insensitive)
       maximizes onto OB-MON-L (allowing 1px keepBorder) */
    tap_key (c, root, kc_f2);
    ok = false;
    for (int elapsed = 0; elapsed < 3000; elapsed += 25) {
        if (get_root_geometry (c, root, win, &gx, &gy, &gw, &gh) && gx >= 0 &&
            gx <= 2 && gy >= 0 && gy <= 2 && gw >= half_w - 4 &&
            gw <= half_w && gh >= scr_h - 4 && gh <= scr_h) {
            ok = true;
            break;
        }
        sleep_ms (25);
    }
    if (!ok) {
        fprintf (stderr,
                 "namedmonitors: If <monitor>dp-1 MaximizeFull got "
                 "(%d,%d %dx%d), expected (0,0 %dx%d)\n",
                 gx, gy, gw, gh, half_w, scr_h);
        goto cleanup;
    }

    printf ("namedmonitors: all 3 scenarios passed\n");
    rc = 0;

cleanup:
    kill (wm_pid, SIGTERM);
    waitpid (wm_pid, nullptr, 0);
    xcb_randr_delete_monitor (c, root, name_dp1);
    xcb_randr_delete_monitor (c, root, name_hdmi1);
    xcb_flush (c);
    xcb_disconnect (c);
    unlink (rc_path);
    rmdir (tmpdir);
    return rc;
}
