/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   tests/livedpi.c for the Openbox window manager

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

/* Integration test for automatic HiDPI rescaling when
 * XA_RESOURCE_MANAGER (Xft.dpi) changes on the root window.
 *
 * Usage: livedpi <path-to-openbox-binary> [ignored]
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <xcb/xcb.h>

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

static xcb_atom_t intern_atom(xcb_connection_t *c, const char *name)
{
    xcb_intern_atom_cookie_t ck =
        xcb_intern_atom(c, 0, (uint16_t)strlen(name), name);
    xcb_intern_atom_reply_t *r = xcb_intern_atom_reply(c, ck, nullptr);
    xcb_atom_t a = r ? r->atom : XCB_ATOM_NONE;
    free(r);
    return a;
}

static bool wait_for_wm(xcb_connection_t *c, xcb_window_t root,
                        xcb_atom_t a_check, xcb_atom_t a_supported,
                        uint64_t timeout_ms)
{
    const uint64_t deadline = now_ms() + timeout_ms;
    while (now_ms() < deadline) {
        xcb_get_property_cookie_t ck1 =
            xcb_get_property(c, 0, root, a_check, XCB_ATOM_WINDOW, 0, 1);
        xcb_get_property_cookie_t ck2 =
            xcb_get_property(c, 0, root, a_supported, XCB_ATOM_ATOM, 0, 128);
        xcb_get_property_reply_t *r1 = xcb_get_property_reply(c, ck1, nullptr);
        xcb_get_property_reply_t *r2 = xcb_get_property_reply(c, ck2, nullptr);

        bool ready = false;
        if (r1 && xcb_get_property_value_length(r1) == 4 && r2 &&
            xcb_get_property_value_length(r2) > 0)
        {
            xcb_window_t wm_win =
                *(const xcb_window_t *)xcb_get_property_value(r1);
            xcb_get_property_cookie_t ck3 =
                xcb_get_property(c, 0, wm_win, a_check, XCB_ATOM_WINDOW, 0, 1);
            xcb_get_property_reply_t *r3 =
                xcb_get_property_reply(c, ck3, nullptr);
            if (r3 && xcb_get_property_value_length(r3) == 4 &&
                *(const xcb_window_t *)xcb_get_property_value(r3) == wm_win)
                ready = true;
            free(r3);
        }
        free(r1);
        free(r2);
        if (ready)
            return true;
        usleep(20000);
    }
    return false;
}

static bool get_frame_top(xcb_connection_t *c, xcb_window_t win,
                          xcb_atom_t a_extents, uint32_t *out_top)
{
    xcb_get_property_cookie_t ck =
        xcb_get_property(c, 0, win, a_extents, XCB_ATOM_CARDINAL, 0, 4);
    xcb_get_property_reply_t *r = xcb_get_property_reply(c, ck, nullptr);
    if (!r || xcb_get_property_value_length(r) != 16) {
        free(r);
        return false;
    }
    const uint32_t *vals = (const uint32_t *)xcb_get_property_value(r);
    *out_top = vals[2];
    free(r);
    return true;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <openbox-binary> [ignored]\n", argv[0]);
        return 2;
    }

    xcb_connection_t *c = xcb_connect(nullptr, nullptr);
    if (xcb_connection_has_error(c)) {
        fprintf(stderr, "FAIL: cannot connect to X server\n");
        return 1;
    }

    const xcb_setup_t *setup = xcb_get_setup(c);
    xcb_screen_t *scr = xcb_setup_roots_iterator(setup).data;
    xcb_window_t root = scr->root;

    /* Start clean at 96 DPI */
    const char *dpi96 = "Xft.dpi:\t96\n";
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, root,
                        XCB_ATOM_RESOURCE_MANAGER, XCB_ATOM_STRING, 8,
                        (uint32_t)strlen(dpi96), dpi96);
    xcb_flush(c);

    pid_t wm_pid = fork();
    if (wm_pid == 0) {
        execl(argv[1], argv[1], "--sm-disable", (char *)nullptr);
        perror("execl");
        _exit(127);
    }

    xcb_atom_t a_check = intern_atom(c, "_NET_SUPPORTING_WM_CHECK");
    xcb_atom_t a_supported = intern_atom(c, "_NET_SUPPORTED");
    xcb_atom_t a_extents = intern_atom(c, "_NET_FRAME_EXTENTS");

    int rc = 1;
    if (!wait_for_wm(c, root, a_check, a_supported, 5000)) {
        fprintf(stderr, "FAIL: Openbox did not become ready\n");
        goto cleanup;
    }

    xcb_window_t win = xcb_generate_id(c);
    uint32_t vals[1] = {scr->white_pixel};
    xcb_create_window(c, XCB_COPY_FROM_PARENT, win, root, 100, 100, 300, 200,
                      0, XCB_WINDOW_CLASS_INPUT_OUTPUT, scr->root_visual,
                      XCB_CW_BACK_PIXEL, vals);
    xcb_map_window(c, win);
    xcb_flush(c);

    uint32_t top_1x = 0;
    uint64_t deadline = now_ms() + 3000;
    while (now_ms() < deadline) {
        if (get_frame_top(c, win, a_extents, &top_1x) && top_1x > 0)
            break;
        usleep(20000);
    }
    if (top_1x == 0) {
        fprintf(stderr, "FAIL: initial 96 DPI _NET_FRAME_EXTENTS not set\n");
        goto cleanup;
    }

    /* Update Xft.dpi to 192 without manual reconfigure */
    const char *dpi192 = "Xft.dpi:\t192\n";
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, root,
                        XCB_ATOM_RESOURCE_MANAGER, XCB_ATOM_STRING, 8,
                        (uint32_t)strlen(dpi192), dpi192);
    xcb_flush(c);

    uint32_t top_2x = top_1x;
    deadline = now_ms() + 3000;
    while (now_ms() < deadline) {
        if (get_frame_top(c, win, a_extents, &top_2x) &&
            top_2x >= top_1x + (top_1x / 2))
            break;
        usleep(20000);
    }
    if (top_2x < top_1x + (top_1x / 2)) {
        fprintf(stderr,
                "FAIL: frame titlebar did not rescale live at 192 DPI "
                "(1x=%u, 2x=%u)\n",
                top_1x, top_2x);
        goto cleanup;
    }

    /* Switch back to 96 DPI and verify it scales back down */
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, root,
                        XCB_ATOM_RESOURCE_MANAGER, XCB_ATOM_STRING, 8,
                        (uint32_t)strlen(dpi96), dpi96);
    xcb_flush(c);

    uint32_t top_back = top_2x;
    deadline = now_ms() + 3000;
    while (now_ms() < deadline) {
        if (get_frame_top(c, win, a_extents, &top_back) && top_back == top_1x)
            break;
        usleep(20000);
    }
    if (top_back != top_1x) {
        fprintf(stderr,
                "FAIL: frame titlebar did not return to 96 DPI size "
                "(expected=%u, got=%u)\n",
                top_1x, top_back);
        goto cleanup;
    }

    xcb_destroy_window(c, win);
    xcb_flush(c);
    printf("PASS: livedpi (96 DPI top=%u -> 192 DPI top=%u -> 96 DPI top=%u)\n",
           top_1x, top_2x, top_back);
    rc = 0;

cleanup:
    if (wm_pid > 0) {
        kill(wm_pid, SIGTERM);
        int status = 0;
        waitpid(wm_pid, &status, 0);
    }
    xcb_disconnect(c);
    return rc;
}
