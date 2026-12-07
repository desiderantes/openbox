/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   tests/startupnotify.c for the Openbox window manager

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

/* Pure-XCB live integration test for Openbox's built-in XCB startup
 * notification implementation.
 *
 * Usage: startupnotify <path-to-openbox-binary> [ignored]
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

static void broadcast_sn(xcb_connection_t *c, xcb_window_t root,
                         xcb_window_t sender, xcb_atom_t a_begin,
                         xcb_atom_t a_cont, const char *msg)
{
    const size_t total = strlen(msg) + 1;
    size_t off = 0;
    bool first = true;
    while (off < total) {
        xcb_client_message_event_t ev = {
            .response_type = XCB_CLIENT_MESSAGE,
            .format = 8,
            .window = sender,
            .type = first ? a_begin : a_cont,
        };
        size_t chunk = total - off;
        if (chunk > 20)
            chunk = 20;
        memcpy(ev.data.data8, msg + off, chunk);
        xcb_send_event(c, 0, root, XCB_EVENT_MASK_PROPERTY_CHANGE,
                       (const char *)&ev);
        off += chunk;
        first = false;
    }
    xcb_flush(c);
}

static bool wait_for_remove_msg(xcb_connection_t *c, xcb_atom_t a_begin,
                                xcb_atom_t a_cont, const char *expected_id,
                                uint64_t timeout_ms)
{
    char buf[512] = {};
    size_t len = 0;
    xcb_window_t cur_sender = XCB_WINDOW_NONE;

    const uint64_t deadline = now_ms() + timeout_ms;
    while (now_ms() < deadline) {
        xcb_generic_event_t *ev;
        while ((ev = xcb_poll_for_event(c)) != nullptr) {
            if ((ev->response_type & ~0x80) == XCB_CLIENT_MESSAGE) {
                const xcb_client_message_event_t *cm =
                    (const xcb_client_message_event_t *)ev;
                if (cm->format == 8 &&
                    (cm->type == a_begin ||
                     (cm->type == a_cont && cm->window == cur_sender)))
                {
                    if (cm->type == a_begin) {
                        cur_sender = cm->window;
                        len = 0;
                        buf[0] = '\0';
                    }
                    bool done = false;
                    for (size_t i = 0; i < 20; ++i) {
                        char ch = (char)cm->data.data8[i];
                        if (ch == '\0') {
                            done = true;
                            break;
                        }
                        if (len + 1 < sizeof(buf))
                            buf[len++] = ch;
                    }
                    buf[len] = '\0';
                    if (done) {
                        if (strncmp(buf, "remove:", 7) == 0 &&
                            strstr(buf, expected_id) != nullptr)
                        {
                            free(ev);
                            return true;
                        }
                        cur_sender = XCB_WINDOW_NONE;
                        len = 0;
                    }
                }
            }
            free(ev);
        }
        usleep(10000);
    }
    return false;
}

static bool wait_for_desktop(xcb_connection_t *c, xcb_window_t win,
                             xcb_atom_t a_desktop, uint32_t expected,
                             uint64_t timeout_ms)
{
    const uint64_t deadline = now_ms() + timeout_ms;
    while (now_ms() < deadline) {
        xcb_get_property_cookie_t ck =
            xcb_get_property(c, 0, win, a_desktop, XCB_ATOM_CARDINAL, 0, 1);
        xcb_get_property_reply_t *r = xcb_get_property_reply(c, ck, nullptr);
        bool ok = (r && xcb_get_property_value_length(r) == 4 &&
                   *(const uint32_t *)xcb_get_property_value(r) == expected);
        free(r);
        if (ok)
            return true;
        usleep(20000);
    }
    return false;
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

    /* Select PropertyChangeMask on root to receive startup-notification broadcasts */
    uint32_t root_mask = XCB_EVENT_MASK_PROPERTY_CHANGE;
    xcb_change_window_attributes(c, root, XCB_CW_EVENT_MASK, &root_mask);
    xcb_flush(c);

    pid_t wm_pid = fork();
    if (wm_pid == 0) {
        execl(argv[1], argv[1], "--sm-disable", (char *)nullptr);
        perror("execl");
        _exit(127);
    }

    xcb_atom_t a_check = intern_atom(c, "_NET_SUPPORTING_WM_CHECK");
    xcb_atom_t a_supported = intern_atom(c, "_NET_SUPPORTED");
    xcb_atom_t a_begin = intern_atom(c, "_NET_STARTUP_INFO_BEGIN");
    xcb_atom_t a_cont = intern_atom(c, "_NET_STARTUP_INFO");
    xcb_atom_t a_startup_id = intern_atom(c, "_NET_STARTUP_ID");
    xcb_atom_t a_desktop = intern_atom(c, "_NET_WM_DESKTOP");
    xcb_atom_t a_utf8 = intern_atom(c, "UTF8_STRING");

    int rc = 1;
    if (!wait_for_wm(c, root, a_check, a_supported, 5000)) {
        fprintf(stderr, "FAIL: Openbox did not become ready\n");
        goto cleanup;
    }

    /* Create a dummy sender window for broadcasting startup-notification */
    xcb_window_t sender = xcb_generate_id(c);
    xcb_create_window(c, 0, sender, root, -100, -100, 1, 1, 0,
                      XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT, 0,
                      nullptr);
    xcb_flush(c);

    /* 1. Multi-chunk new: with DESKTOP=1 + _NET_STARTUP_ID match */
    {
        const char *sn_id = "test-launcher/demo/100-1-host_TIME12345";
        const char *msg =
            "new: ID=\"test-launcher/demo/100-1-host_TIME12345\" "
            "NAME=\"Demo App\" BIN=\"demo\" SCREEN=0 DESKTOP=1";
        broadcast_sn(c, root, sender, a_begin, a_cont, msg);
        usleep(50000);

        xcb_window_t win = xcb_generate_id(c);
        uint32_t vals[1] = {scr->white_pixel};
        xcb_create_window(c, XCB_COPY_FROM_PARENT, win, root, 80, 80, 240, 160,
                          0, XCB_WINDOW_CLASS_INPUT_OUTPUT, scr->root_visual,
                          XCB_CW_BACK_PIXEL, vals);
        xcb_change_property(c, XCB_PROP_MODE_REPLACE, win, a_startup_id, a_utf8,
                            8, (uint32_t)strlen(sn_id), sn_id);
        xcb_map_window(c, win);
        xcb_flush(c);

        if (!wait_for_desktop(c, win, a_desktop, 1, 3000)) {
            fprintf(stderr,
                    "FAIL [id]: window was not placed on DESKTOP=1 from "
                    "startup-notification\n");
            goto cleanup;
        }
        if (!wait_for_remove_msg(c, a_begin, a_cont, sn_id, 3000)) {
            fprintf(stderr,
                    "FAIL [id]: Openbox did not broadcast remove: for %s\n",
                    sn_id);
            goto cleanup;
        }
        xcb_destroy_window(c, win);
        xcb_flush(c);
    }

    /* 2. WMCLASS fallback match (window without _NET_STARTUP_ID) */
    {
        const char *sn_id = "test-launcher/legacy/100-2-host_TIME23456";
        const char *msg =
            "new: ID=\"test-launcher/legacy/100-2-host_TIME23456\" "
            "NAME=\"Legacy\" WMCLASS=\"LegacyClass\" SCREEN=0";
        broadcast_sn(c, root, sender, a_begin, a_cont, msg);
        usleep(50000);

        xcb_window_t win = xcb_generate_id(c);
        uint32_t vals[1] = {scr->white_pixel};
        xcb_create_window(c, XCB_COPY_FROM_PARENT, win, root, 100, 100, 240,
                          160, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT,
                          scr->root_visual, XCB_CW_BACK_PIXEL, vals);
        const char wm_class[] = "legacy\0LegacyClass";
        xcb_change_property(c, XCB_PROP_MODE_REPLACE, win, XCB_ATOM_WM_CLASS,
                            XCB_ATOM_STRING, 8, sizeof(wm_class), wm_class);
        xcb_map_window(c, win);
        xcb_flush(c);

        if (!wait_for_remove_msg(c, a_begin, a_cont, sn_id, 3000)) {
            fprintf(stderr,
                    "FAIL [wmclass]: Openbox did not broadcast remove: for %s\n",
                    sn_id);
            goto cleanup;
        }
        xcb_destroy_window(c, win);
        xcb_flush(c);
    }

    xcb_destroy_window(c, sender);
    xcb_flush(c);
    printf("PASS: startupnotify (ID desktop placement + remove broadcast, "
           "WMCLASS fallback + remove broadcast)\n");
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
