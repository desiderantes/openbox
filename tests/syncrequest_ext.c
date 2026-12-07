/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   tests/syncrequest_ext.cfor the Openbox window manager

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

/* Integration test for extended (2-counter) and basic (1-counter)
 * _NET_WM_SYNC_REQUEST resize synchronization.
 *
 * Usage: syncrequest_ext <path-to-openbox-binary>
 * Runs against the X server in $DISPLAY.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <xcb/sync.h>
#include <xcb/xcb.h>
#include <xcb/xtest.h>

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

static uint64_t sync_int64_to_u64(xcb_sync_int64_t v)
{
    return ((uint64_t)(uint32_t)v.hi << 32) | (uint64_t)v.lo;
}

static xcb_sync_int64_t u64_to_sync_int64(uint64_t v)
{
    xcb_sync_int64_t out = {
        .hi = (int32_t)(v >> 32),
        .lo = (uint32_t)(v & 0xffffffffULL),
    };
    return out;
}

static bool query_counter(xcb_connection_t *c, xcb_sync_counter_t counter,
                          uint64_t *out)
{
    xcb_sync_query_counter_cookie_t ck = xcb_sync_query_counter(c, counter);
    xcb_sync_query_counter_reply_t *r =
        xcb_sync_query_counter_reply(c, ck, nullptr);
    if (!r)
        return false;
    *out = sync_int64_to_u64(r->counter_value);
    free(r);
    return true;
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
            xcb_get_property(c, 0, root, a_supported, XCB_ATOM_ATOM, 0, 64);
        xcb_get_property_reply_t *r1 = xcb_get_property_reply(c, ck1, nullptr);
        xcb_get_property_reply_t *r2 = xcb_get_property_reply(c, ck2, nullptr);

        bool ready = false;
        if (r1 && xcb_get_property_value_length(r1) == 4 && r2 &&
            xcb_get_property_value_length(r2) > 0)
        {
            xcb_window_t wm_win = *(const xcb_window_t *)xcb_get_property_value(r1);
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

static bool wait_for_reparent(xcb_connection_t *c, xcb_window_t root,
                              xcb_window_t win, uint64_t timeout_ms)
{
    const uint64_t deadline = now_ms() + timeout_ms;
    while (now_ms() < deadline) {
        xcb_query_tree_cookie_t ck = xcb_query_tree(c, win);
        xcb_query_tree_reply_t *r = xcb_query_tree_reply(c, ck, nullptr);
        bool reparented = (r && r->parent != XCB_WINDOW_NONE && r->parent != root);
        free(r);
        if (reparented)
            return true;
        usleep(20000);
    }
    return false;
}

static bool get_window_root_rect(xcb_connection_t *c, xcb_window_t root,
                                 xcb_window_t win, int16_t *rx, int16_t *ry,
                                 uint16_t *w, uint16_t *h)
{
    xcb_get_geometry_cookie_t gck = xcb_get_geometry(c, win);
    xcb_translate_coordinates_cookie_t tck =
        xcb_translate_coordinates(c, win, root, 0, 0);
    xcb_get_geometry_reply_t *gr = xcb_get_geometry_reply(c, gck, nullptr);
    xcb_translate_coordinates_reply_t *tr =
        xcb_translate_coordinates_reply(c, tck, nullptr);
    if (!gr || !tr) {
        free(gr);
        free(tr);
        return false;
    }
    *rx = tr->dst_x;
    *ry = tr->dst_y;
    *w = gr->width;
    *h = gr->height;
    free(gr);
    free(tr);
    return true;
}

static void send_moveresize(xcb_connection_t *c, xcb_window_t root,
                            xcb_window_t win, xcb_atom_t a_moveresize,
                            int16_t x_root, int16_t y_root, uint32_t direction,
                            uint32_t button)
{
    xcb_client_message_event_t ev = {
        .response_type = XCB_CLIENT_MESSAGE,
        .format = 32,
        .window = win,
        .type = a_moveresize,
        .data = {
            .data32 = {
                (uint32_t)x_root,
                (uint32_t)y_root,
                direction,
                button,
                1, /* source: application */
            },
        },
    };
    xcb_send_event(c, 0, root,
                   XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT |
                       XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,
                   (const char *)&ev);
    xcb_flush(c);
}

static bool wait_for_sync_request(xcb_connection_t *c, xcb_window_t win,
                                  xcb_atom_t a_protocols, xcb_atom_t a_sync_req,
                                  uint64_t timeout_ms, uint64_t *out_val,
                                  uint32_t *out_flags)
{
    const uint64_t deadline = now_ms() + timeout_ms;
    while (now_ms() < deadline) {
        xcb_generic_event_t *ev;
        while ((ev = xcb_poll_for_event(c)) != nullptr) {
            uint8_t type = ev->response_type & ~0x80;
            if (type == XCB_CLIENT_MESSAGE) {
                const xcb_client_message_event_t *cm =
                    (const xcb_client_message_event_t *)ev;
                if (cm->window == win && cm->type == a_protocols &&
                    cm->data.data32[0] == a_sync_req)
                {
                    *out_val = ((uint64_t)cm->data.data32[3] << 32) |
                               (uint64_t)cm->data.data32[2];
                    *out_flags = cm->data.data32[4];
                    free(ev);
                    return true;
                }
            }
            free(ev);
        }
        usleep(10000);
    }
    return false;
}

static void drain_events(xcb_connection_t *c)
{
    xcb_generic_event_t *ev;
    while ((ev = xcb_poll_for_event(c)) != nullptr)
        free(ev);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <openbox-binary>\n", argv[0]);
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

    /* Verify SYNC and XTEST extensions */
    xcb_sync_initialize_cookie_t sck = xcb_sync_initialize(c, 3, 1);
    xcb_sync_initialize_reply_t *sr = xcb_sync_initialize_reply(c, sck, nullptr);
    if (!sr) {
        fprintf(stderr, "FAIL: SYNC extension not available\n");
        xcb_disconnect(c);
        return 1;
    }
    free(sr);

    const xcb_query_extension_reply_t *xt =
        xcb_get_extension_data(c, &xcb_test_id);
    if (!xt || !xt->present) {
        fprintf(stderr, "FAIL: XTEST extension not available\n");
        xcb_disconnect(c);
        return 1;
    }

    /* Write a minimal rc.xml with drawContents=yes */
    char rc_path[] = "/tmp/ob-syncreq-rc-XXXXXX";
    int rc_fd = mkstemp(rc_path);
    if (rc_fd < 0) {
        perror("mkstemp");
        xcb_disconnect(c);
        return 1;
    }
    const char *rc_xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<openbox_config xmlns=\"http://openbox.org/3.4/rc\">\n"
        "  <resize><drawContents>yes</drawContents></resize>\n"
        "</openbox_config>\n";
    if (write(rc_fd, rc_xml, strlen(rc_xml)) < 0) {
        perror("write");
        close(rc_fd);
        unlink(rc_path);
        xcb_disconnect(c);
        return 1;
    }
    close(rc_fd);

    /* Launch Openbox */
    pid_t wm_pid = fork();
    if (wm_pid == 0) {
        execl(argv[1], argv[1], "--config-file", rc_path, "--sm-disable",
              (char *)nullptr);
        perror("execl");
        _exit(127);
    }

    xcb_atom_t a_check = intern_atom(c, "_NET_SUPPORTING_WM_CHECK");
    xcb_atom_t a_supported = intern_atom(c, "_NET_SUPPORTED");
    xcb_atom_t a_protocols = intern_atom(c, "WM_PROTOCOLS");
    xcb_atom_t a_sync_req = intern_atom(c, "_NET_WM_SYNC_REQUEST");
    xcb_atom_t a_sync_counter = intern_atom(c, "_NET_WM_SYNC_REQUEST_COUNTER");
    xcb_atom_t a_moveresize = intern_atom(c, "_NET_WM_MOVERESIZE");

    int rc = 1;
    if (!wait_for_wm(c, root, a_check, a_supported, 5000)) {
        fprintf(stderr, "FAIL: Openbox did not become ready\n");
        goto cleanup;
    }

    /* ------------------------------------------------------------------
     * Scenario 1: Extended 2-counter _NET_WM_SYNC_REQUEST protocol
     * ------------------------------------------------------------------ */
    {
        xcb_sync_counter_t basic_c = xcb_generate_id(c);
        xcb_sync_counter_t ext_c = xcb_generate_id(c);
        xcb_sync_create_counter(c, basic_c, u64_to_sync_int64(0));
        xcb_sync_create_counter(c, ext_c, u64_to_sync_int64(10));

        xcb_window_t win = xcb_generate_id(c);
        uint32_t mask = XCB_CW_BACK_PIXEL | XCB_CW_EVENT_MASK;
        uint32_t vals[2] = {
            scr->white_pixel,
            XCB_EVENT_MASK_STRUCTURE_NOTIFY | XCB_EVENT_MASK_PROPERTY_CHANGE,
        };
        xcb_create_window(c, XCB_COPY_FROM_PARENT, win, root, 100, 100, 240,
                          180, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT,
                          scr->root_visual, mask, vals);

        xcb_change_property(c, XCB_PROP_MODE_REPLACE, win, a_protocols,
                            XCB_ATOM_ATOM, 32, 1, &a_sync_req);
        uint32_t counters[2] = {basic_c, ext_c};
        xcb_change_property(c, XCB_PROP_MODE_REPLACE, win, a_sync_counter,
                            XCB_ATOM_CARDINAL, 32, 2, counters);
        xcb_map_window(c, win);
        xcb_flush(c);

        if (!wait_for_reparent(c, root, win, 3000)) {
            fprintf(stderr, "FAIL [ext]: window was not reparented\n");
            goto cleanup;
        }
        usleep(100000);
        drain_events(c);

        /* Verify Openbox did NOT reset the extended counter on manage */
        uint64_t cur = 0;
        if (!query_counter(c, ext_c, &cur) || cur != 10) {
            fprintf(stderr,
                    "FAIL [ext]: extended counter was modified on manage "
                    "(got %llu, expected 10)\n",
                    (unsigned long long)cur);
            goto cleanup;
        }

        int16_t rx = 0, ry = 0;
        uint16_t ww = 0, wh = 0;
        if (!get_window_root_rect(c, root, win, &rx, &ry, &ww, &wh)) {
            fprintf(stderr, "FAIL [ext]: could not query window rect\n");
            goto cleanup;
        }

        /* Start interactive bottom-right resize (direction = 4) */
        int16_t sx = (int16_t)(rx + ww);
        int16_t sy = (int16_t)(ry + wh);
        xcb_test_fake_input(c, XCB_MOTION_NOTIFY, 0, XCB_CURRENT_TIME, root,
                            sx, sy, 0);
        xcb_flush(c);
        usleep(30000);
        send_moveresize(c, root, win, a_moveresize, sx, sy, 4, 1);
        usleep(50000);

        /* Move pointer to trigger first resize */
        xcb_test_fake_input(c, XCB_MOTION_NOTIFY, 0, XCB_CURRENT_TIME, root,
                            (int16_t)(sx + 40), (int16_t)(sy + 30), 0);
        xcb_flush(c);

        uint64_t req1 = 0;
        uint32_t flags1 = 99;
        if (!wait_for_sync_request(c, win, a_protocols, a_sync_req, 2000,
                                   &req1, &flags1))
        {
            fprintf(stderr, "FAIL [ext]: did not receive first sync request\n");
            goto cleanup;
        }
        if (flags1 != 1 || req1 != 12 || (req1 & 1ULL) != 0) {
            fprintf(stderr,
                    "FAIL [ext]: bad first sync request: val=%llu flags=%u "
                    "(expected val=12 flags=1)\n",
                    (unsigned long long)req1, flags1);
            goto cleanup;
        }

        /* Set counter to odd (frame started) and move pointer again:
           Openbox MUST keep waiting and NOT emit a second sync request yet. */
        xcb_sync_set_counter(c, ext_c, u64_to_sync_int64(req1 - 1));
        xcb_test_fake_input(c, XCB_MOTION_NOTIFY, 0, XCB_CURRENT_TIME, root,
                            (int16_t)(sx + 80), (int16_t)(sy + 60), 0);
        xcb_flush(c);

        uint64_t premature_val = 0;
        uint32_t premature_flags = 0;
        if (wait_for_sync_request(c, win, a_protocols, a_sync_req, 150,
                                  &premature_val, &premature_flags))
        {
            fprintf(stderr,
                    "FAIL [ext]: received premature sync request (%llu) while "
                    "extended counter was odd (%llu)\n",
                    (unsigned long long)premature_val,
                    (unsigned long long)(req1 - 1));
            goto cleanup;
        }

        /* Complete frame (even = req1): Openbox should immediately send req2 = 14 */
        xcb_sync_set_counter(c, ext_c, u64_to_sync_int64(req1));
        xcb_flush(c);

        uint64_t req2 = 0;
        uint32_t flags2 = 99;
        if (!wait_for_sync_request(c, win, a_protocols, a_sync_req, 2000,
                                   &req2, &flags2))
        {
            fprintf(stderr,
                    "FAIL [ext]: did not receive second sync request after "
                    "completing frame\n");
            goto cleanup;
        }
        if (flags2 != 1 || req2 != 14 || (req2 & 1ULL) != 0) {
            fprintf(stderr,
                    "FAIL [ext]: bad second sync request: val=%llu flags=%u "
                    "(expected val=14 flags=1)\n",
                    (unsigned long long)req2, flags2);
            goto cleanup;
        }

        /* Simulate an animating client advancing ext_c far ahead (e.g. 50)
           and moving the pointer again: Openbox must NOT stall (requires
           XSyncPositiveComparison) and must advance to 52. */
        xcb_sync_set_counter(c, ext_c, u64_to_sync_int64(50));
        xcb_test_fake_input(c, XCB_MOTION_NOTIFY, 0, XCB_CURRENT_TIME, root,
                            (int16_t)(sx + 120), (int16_t)(sy + 90), 0);
        xcb_flush(c);

        uint64_t req3 = 0;
        uint32_t flags3 = 99;
        if (!wait_for_sync_request(c, win, a_protocols, a_sync_req, 2000,
                                   &req3, &flags3))
        {
            fprintf(stderr,
                    "FAIL [ext]: stalled after client autonomously advanced "
                    "extended counter to 50\n");
            goto cleanup;
        }
        if (flags3 != 1 || req3 != 52 || (req3 & 1ULL) != 0) {
            fprintf(stderr,
                    "FAIL [ext]: bad third sync request after jump: val=%llu "
                    "flags=%u (expected val=52 flags=1)\n",
                    (unsigned long long)req3, flags3);
            goto cleanup;
        }

        /* Finish frame and end resize */
        xcb_sync_set_counter(c, ext_c, u64_to_sync_int64(req3));
        send_moveresize(c, root, win, a_moveresize, 0, 0, 11 /* CANCEL */, 0);
        xcb_destroy_window(c, win);
        xcb_sync_destroy_counter(c, basic_c);
        xcb_sync_destroy_counter(c, ext_c);
        xcb_flush(c);
        usleep(50000);
        drain_events(c);
        printf("PASS: extended 2-counter _NET_WM_SYNC_REQUEST "
               "(preserved=10, req1=12/flag=1, odd-held=11, req2=14/flag=1, "
               "jump50->req3=52/flag=1)\n");
    }

    /* ------------------------------------------------------------------
     * Scenario 2: Basic 1-counter _NET_WM_SYNC_REQUEST protocol
     * ------------------------------------------------------------------ */
    {
        xcb_sync_counter_t basic_c = xcb_generate_id(c);
        xcb_sync_create_counter(c, basic_c, u64_to_sync_int64(42));

        xcb_window_t win = xcb_generate_id(c);
        uint32_t mask = XCB_CW_BACK_PIXEL | XCB_CW_EVENT_MASK;
        uint32_t vals[2] = {
            scr->white_pixel,
            XCB_EVENT_MASK_STRUCTURE_NOTIFY | XCB_EVENT_MASK_PROPERTY_CHANGE,
        };
        xcb_create_window(c, XCB_COPY_FROM_PARENT, win, root, 120, 120, 240,
                          180, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT,
                          scr->root_visual, mask, vals);

        xcb_change_property(c, XCB_PROP_MODE_REPLACE, win, a_protocols,
                            XCB_ATOM_ATOM, 32, 1, &a_sync_req);
        uint32_t counters[1] = {basic_c};
        xcb_change_property(c, XCB_PROP_MODE_REPLACE, win, a_sync_counter,
                            XCB_ATOM_CARDINAL, 32, 1, counters);
        xcb_map_window(c, win);
        xcb_flush(c);

        if (!wait_for_reparent(c, root, win, 3000)) {
            fprintf(stderr, "FAIL [basic]: window was not reparented\n");
            goto cleanup;
        }
        usleep(100000);
        drain_events(c);

        /* Basic counter MUST be initialized to 0 by WM */
        uint64_t cur = 99;
        if (!query_counter(c, basic_c, &cur) || cur != 0) {
            fprintf(stderr,
                    "FAIL [basic]: basic counter was not initialized to 0 "
                    "(got %llu)\n",
                    (unsigned long long)cur);
            goto cleanup;
        }

        int16_t rx = 0, ry = 0;
        uint16_t ww = 0, wh = 0;
        if (!get_window_root_rect(c, root, win, &rx, &ry, &ww, &wh)) {
            fprintf(stderr, "FAIL [basic]: could not query window rect\n");
            goto cleanup;
        }

        int16_t sx = (int16_t)(rx + ww);
        int16_t sy = (int16_t)(ry + wh);
        xcb_test_fake_input(c, XCB_MOTION_NOTIFY, 0, XCB_CURRENT_TIME, root,
                            sx, sy, 0);
        xcb_flush(c);
        usleep(30000);
        send_moveresize(c, root, win, a_moveresize, sx, sy, 4, 1);
        usleep(50000);

        xcb_test_fake_input(c, XCB_MOTION_NOTIFY, 0, XCB_CURRENT_TIME, root,
                            (int16_t)(sx + 30), (int16_t)(sy + 20), 0);
        xcb_flush(c);

        uint64_t req1 = 0;
        uint32_t flags1 = 99;
        if (!wait_for_sync_request(c, win, a_protocols, a_sync_req, 2000,
                                   &req1, &flags1))
        {
            fprintf(stderr, "FAIL [basic]: did not receive first sync request\n");
            goto cleanup;
        }
        if (flags1 != 0 || req1 != 1) {
            fprintf(stderr,
                    "FAIL [basic]: bad first sync request: val=%llu flags=%u "
                    "(expected val=1 flags=0)\n",
                    (unsigned long long)req1, flags1);
            goto cleanup;
        }

        /* Ack req1 and move pointer again -> expect req2 = 2, flags = 0 */
        xcb_sync_set_counter(c, basic_c, u64_to_sync_int64(req1));
        xcb_test_fake_input(c, XCB_MOTION_NOTIFY, 0, XCB_CURRENT_TIME, root,
                            (int16_t)(sx + 60), (int16_t)(sy + 40), 0);
        xcb_flush(c);

        uint64_t req2 = 0;
        uint32_t flags2 = 99;
        if (!wait_for_sync_request(c, win, a_protocols, a_sync_req, 2000,
                                   &req2, &flags2))
        {
            fprintf(stderr,
                    "FAIL [basic]: did not receive second sync request\n");
            goto cleanup;
        }
        if (flags2 != 0 || req2 != 2) {
            fprintf(stderr,
                    "FAIL [basic]: bad second sync request: val=%llu flags=%u "
                    "(expected val=2 flags=0)\n",
                    (unsigned long long)req2, flags2);
            goto cleanup;
        }

        xcb_sync_set_counter(c, basic_c, u64_to_sync_int64(req2));
        send_moveresize(c, root, win, a_moveresize, 0, 0, 11 /* CANCEL */, 0);
        xcb_destroy_window(c, win);
        xcb_sync_destroy_counter(c, basic_c);
        xcb_flush(c);
        printf("PASS: basic 1-counter _NET_WM_SYNC_REQUEST "
               "(reset=0, req1=1/flag=0, req2=2/flag=0)\n");
    }

    rc = 0;

cleanup:
    if (wm_pid > 0) {
        kill(wm_pid, SIGTERM);
        int status = 0;
        waitpid(wm_pid, &status, 0);
    }
    unlink(rc_path);
    xcb_disconnect(c);
    return rc;
}
