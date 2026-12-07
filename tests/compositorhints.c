/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   tests/compositorhints.c for the Openbox window manager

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

/* Integration test for _NET_WM_BYPASS_COMPOSITOR and
 * _NET_WM_OPAQUE_REGION propagation to the Openbox frame window.
 *
 * Usage: compositorhints <path-to-openbox-binary> [ignored]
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

static bool root_supports_atom(xcb_connection_t *c, xcb_window_t root,
                               xcb_atom_t a_supported, xcb_atom_t target)
{
    xcb_get_property_cookie_t ck =
        xcb_get_property(c, 0, root, a_supported, XCB_ATOM_ATOM, 0, 256);
    xcb_get_property_reply_t *r = xcb_get_property_reply(c, ck, nullptr);
    if (!r)
        return false;
    const xcb_atom_t *atoms = (const xcb_atom_t *)xcb_get_property_value(r);
    const size_t n = (size_t)xcb_get_property_value_length(r) / sizeof(xcb_atom_t);
    bool found = false;
    for (size_t i = 0; i < n; ++i) {
        if (atoms[i] == target) {
            found = true;
            break;
        }
    }
    free(r);
    return found;
}

static xcb_window_t wait_for_frame(xcb_connection_t *c, xcb_window_t root,
                                   xcb_window_t win, uint64_t timeout_ms)
{
    const uint64_t deadline = now_ms() + timeout_ms;
    while (now_ms() < deadline) {
        xcb_query_tree_cookie_t ck = xcb_query_tree(c, win);
        xcb_query_tree_reply_t *r = xcb_query_tree_reply(c, ck, nullptr);
        xcb_window_t parent = r ? r->parent : XCB_WINDOW_NONE;
        free(r);
        if (parent != XCB_WINDOW_NONE && parent != root)
            return parent;
        usleep(20000);
    }
    return XCB_WINDOW_NONE;
}

static bool get_cardinal_array(xcb_connection_t *c, xcb_window_t win,
                               xcb_atom_t prop, uint32_t *buf, size_t cap,
                               size_t *out_n)
{
    xcb_get_property_cookie_t ck =
        xcb_get_property(c, 0, win, prop, XCB_ATOM_CARDINAL, 0, (uint32_t)cap);
    xcb_get_property_reply_t *r = xcb_get_property_reply(c, ck, nullptr);
    if (!r || r->type != XCB_ATOM_CARDINAL || r->format != 32) {
        free(r);
        *out_n = 0;
        return false;
    }
    size_t n = (size_t)xcb_get_property_value_length(r) / sizeof(uint32_t);
    if (n > cap)
        n = cap;
    memcpy(buf, xcb_get_property_value(r), n * sizeof(uint32_t));
    *out_n = n;
    free(r);
    return true;
}

static bool wait_for_cardinal_eq(xcb_connection_t *c, xcb_window_t win,
                                 xcb_atom_t prop, const uint32_t *expected,
                                 size_t expected_n, uint64_t timeout_ms)
{
    const uint64_t deadline = now_ms() + timeout_ms;
    uint32_t got[32];
    while (now_ms() < deadline) {
        size_t n = 0;
        bool present = get_cardinal_array(c, win, prop, got, 32, &n);
        if (expected_n == 0) {
            if (!present || n == 0)
                return true;
        } else if (present && n == expected_n &&
                   memcmp(got, expected, expected_n * sizeof(uint32_t)) == 0)
        {
            return true;
        }
        usleep(20000);
    }
    return false;
}

static void send_wm_state(xcb_connection_t *c, xcb_window_t root,
                          xcb_window_t win, xcb_atom_t a_wm_state,
                          uint32_t action, xcb_atom_t prop1)
{
    xcb_client_message_event_t ev = {
        .response_type = XCB_CLIENT_MESSAGE,
        .format = 32,
        .window = win,
        .type = a_wm_state,
        .data = {
            .data32 = {action, prop1, 0, 1, 0},
        },
    };
    xcb_send_event(c, 0, root,
                   XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT |
                       XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,
                   (const char *)&ev);
    xcb_flush(c);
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

    pid_t wm_pid = fork();
    if (wm_pid == 0) {
        execl(argv[1], argv[1], "--sm-disable", (char *)nullptr);
        perror("execl");
        _exit(127);
    }

    xcb_atom_t a_check = intern_atom(c, "_NET_SUPPORTING_WM_CHECK");
    xcb_atom_t a_supported = intern_atom(c, "_NET_SUPPORTED");
    xcb_atom_t a_bypass = intern_atom(c, "_NET_WM_BYPASS_COMPOSITOR");
    xcb_atom_t a_opaque = intern_atom(c, "_NET_WM_OPAQUE_REGION");
    xcb_atom_t a_extents = intern_atom(c, "_NET_FRAME_EXTENTS");
    xcb_atom_t a_wm_state = intern_atom(c, "_NET_WM_STATE");
    xcb_atom_t a_shaded = intern_atom(c, "_NET_WM_STATE_SHADED");
    xcb_atom_t a_motif = intern_atom(c, "_MOTIF_WM_HINTS");

    int rc = 1;
    if (!wait_for_wm(c, root, a_check, a_supported, 5000)) {
        fprintf(stderr, "FAIL: Openbox did not become ready\n");
        goto cleanup;
    }

    /* 1. Verify _NET_SUPPORTED advertises both atoms */
    if (!root_supports_atom(c, root, a_supported, a_bypass) ||
        !root_supports_atom(c, root, a_supported, a_opaque))
    {
        fprintf(stderr,
                "FAIL: _NET_SUPPORTED missing _NET_WM_BYPASS_COMPOSITOR or "
                "_NET_WM_OPAQUE_REGION\n");
        goto cleanup;
    }

    /* 2. Initial propagation on manage */
    xcb_window_t win = xcb_generate_id(c);
    uint32_t mask = XCB_CW_BACK_PIXEL | XCB_CW_EVENT_MASK;
    uint32_t vals[2] = {scr->white_pixel, XCB_EVENT_MASK_STRUCTURE_NOTIFY};
    xcb_create_window(c, XCB_COPY_FROM_PARENT, win, root, 100, 100, 300, 200,
                      0, XCB_WINDOW_CLASS_INPUT_OUTPUT, scr->root_visual, mask,
                      vals);

    uint32_t bypass1 = 1;
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, win, a_bypass,
                        XCB_ATOM_CARDINAL, 32, 1, &bypass1);
    uint32_t region1[4] = {10, 20, 200, 100};
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, win, a_opaque,
                        XCB_ATOM_CARDINAL, 32, 4, region1);
    xcb_map_window(c, win);
    xcb_flush(c);

    xcb_window_t frame = wait_for_frame(c, root, win, 3000);
    if (frame == XCB_WINDOW_NONE) {
        fprintf(stderr, "FAIL: window was not reparented\n");
        goto cleanup;
    }

    uint32_t extents[4] = {0, 0, 0, 0};
    size_t ext_n = 0;
    const uint64_t ext_deadline = now_ms() + 2000;
    while (now_ms() < ext_deadline) {
        if (get_cardinal_array(c, win, a_extents, extents, 4, &ext_n) &&
            ext_n == 4 && extents[2] > 0)
            break;
        usleep(20000);
    }
    if (ext_n != 4 || extents[2] == 0) {
        fprintf(stderr, "FAIL: _NET_FRAME_EXTENTS not set on decorated client\n");
        goto cleanup;
    }
    const uint32_t left = extents[0];
    const uint32_t top = extents[2];

    if (!wait_for_cardinal_eq(c, frame, a_bypass, &bypass1, 1, 2000)) {
        fprintf(stderr, "FAIL: initial _NET_WM_BYPASS_COMPOSITOR=1 not on frame\n");
        goto cleanup;
    }
    uint32_t exp_region1[4] = {10 + left, 20 + top, 200, 100};
    if (!wait_for_cardinal_eq(c, frame, a_opaque, exp_region1, 4, 2000)) {
        fprintf(stderr,
                "FAIL: initial _NET_WM_OPAQUE_REGION not translated on frame\n");
        goto cleanup;
    }

    /* 3. Live updates and deletion of _NET_WM_BYPASS_COMPOSITOR */
    uint32_t bypass2 = 2;
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, win, a_bypass,
                        XCB_ATOM_CARDINAL, 32, 1, &bypass2);
    xcb_flush(c);
    if (!wait_for_cardinal_eq(c, frame, a_bypass, &bypass2, 1, 2000)) {
        fprintf(stderr, "FAIL: updated _NET_WM_BYPASS_COMPOSITOR=2 not on frame\n");
        goto cleanup;
    }

    xcb_delete_property(c, win, a_bypass);
    xcb_flush(c);
    if (!wait_for_cardinal_eq(c, frame, a_bypass, nullptr, 0, 2000)) {
        fprintf(stderr, "FAIL: deleted _NET_WM_BYPASS_COMPOSITOR still on frame\n");
        goto cleanup;
    }

    /* 4. Multi-rect _NET_WM_OPAQUE_REGION update + shade/unshade */
    uint32_t region2[8] = {0, 0, 100, 50, 100, 50, 80, 40};
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, win, a_opaque,
                        XCB_ATOM_CARDINAL, 32, 8, region2);
    xcb_flush(c);
    uint32_t exp_region2[8] = {
        0 + left, 0 + top, 100, 50, 100 + left, 50 + top, 80, 40,
    };
    if (!wait_for_cardinal_eq(c, frame, a_opaque, exp_region2, 8, 2000)) {
        fprintf(stderr,
                "FAIL: multi-rect _NET_WM_OPAQUE_REGION not translated on frame\n");
        goto cleanup;
    }

    send_wm_state(c, root, win, a_wm_state, 1 /* ADD */, a_shaded);
    if (!wait_for_cardinal_eq(c, frame, a_opaque, nullptr, 0, 2000)) {
        fprintf(stderr, "FAIL: _NET_WM_OPAQUE_REGION not erased while shaded\n");
        goto cleanup;
    }

    send_wm_state(c, root, win, a_wm_state, 0 /* REMOVE */, a_shaded);
    if (!wait_for_cardinal_eq(c, frame, a_opaque, exp_region2, 8, 2000)) {
        fprintf(stderr,
                "FAIL: _NET_WM_OPAQUE_REGION not restored after unshade\n");
        goto cleanup;
    }

    /* 5. Undecorating changes frame->size to 0 -> re-translates to client coords */
    uint32_t motif_undecor[5] = {2 /* MWM_HINTS_DECORATIONS */, 0, 0, 0, 0};
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, win, a_motif, a_motif, 32, 5,
                        motif_undecor);
    xcb_flush(c);
    if (!wait_for_cardinal_eq(c, frame, a_opaque, region2, 8, 2000)) {
        fprintf(stderr,
                "FAIL: _NET_WM_OPAQUE_REGION not re-translated after undecorate\n");
        goto cleanup;
    }

    xcb_delete_property(c, win, a_opaque);
    xcb_flush(c);
    if (!wait_for_cardinal_eq(c, frame, a_opaque, nullptr, 0, 2000)) {
        fprintf(stderr, "FAIL: deleted _NET_WM_OPAQUE_REGION still on frame\n");
        goto cleanup;
    }

    xcb_destroy_window(c, win);
    xcb_flush(c);
    printf("PASS: compositorhints (all 5 scenarios passed; frame offset was "
           "+%u,+%u)\n",
           left, top);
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
