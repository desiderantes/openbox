/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   tests/ping.c for the Openbox window manager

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

/* Pure-XCB integration test for _NET_WM_PING and _NET_WM_PID.
 *
 * Usage: ping <path-to-openbox-binary> [ignored]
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
    const size_t n =
        (size_t)xcb_get_property_value_length(r) / sizeof(xcb_atom_t);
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

static bool wait_for_reparent(xcb_connection_t *c, xcb_window_t root,
                              xcb_window_t win, uint64_t timeout_ms)
{
    const uint64_t deadline = now_ms() + timeout_ms;
    while (now_ms() < deadline) {
        xcb_query_tree_cookie_t ck = xcb_query_tree(c, win);
        xcb_query_tree_reply_t *r = xcb_query_tree_reply(c, ck, nullptr);
        bool ok = (r && r->parent != XCB_WINDOW_NONE && r->parent != root);
        free(r);
        if (ok)
            return true;
        usleep(20000);
    }
    return false;
}

static bool get_utf8_prop(xcb_connection_t *c, xcb_window_t win,
                          xcb_atom_t prop, xcb_atom_t utf8, char *buf,
                          size_t cap)
{
    xcb_get_property_cookie_t ck =
        xcb_get_property(c, 0, win, prop, utf8, 0, (uint32_t)(cap / 4));
    xcb_get_property_reply_t *r = xcb_get_property_reply(c, ck, nullptr);
    if (!r || r->type != utf8 || r->format != 8) {
        free(r);
        buf[0] = '\0';
        return false;
    }
    size_t len = (size_t)xcb_get_property_value_length(r);
    if (len >= cap)
        len = cap - 1;
    memcpy(buf, xcb_get_property_value(r), len);
    buf[len] = '\0';
    free(r);
    return true;
}

static void send_close_window(xcb_connection_t *c, xcb_window_t root,
                              xcb_window_t win, xcb_atom_t a_close)
{
    xcb_client_message_event_t ev = {
        .response_type = XCB_CLIENT_MESSAGE,
        .format = 32,
        .window = win,
        .type = a_close,
        .data = {.data32 = {0, 1, 0, 0, 0}},
    };
    xcb_send_event(c, 0, root,
                   XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT |
                       XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,
                   (const char *)&ev);
    xcb_flush(c);
}

static void send_pong(xcb_connection_t *c, xcb_window_t root,
                      const xcb_client_message_event_t *ping)
{
    xcb_client_message_event_t pong = *ping;
    pong.window = root;
    xcb_send_event(c, 0, root,
                   XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT |
                       XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,
                   (const char *)&pong);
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
    xcb_atom_t a_protocols = intern_atom(c, "WM_PROTOCOLS");
    xcb_atom_t a_delete = intern_atom(c, "WM_DELETE_WINDOW");
    xcb_atom_t a_ping = intern_atom(c, "_NET_WM_PING");
    xcb_atom_t a_pid = intern_atom(c, "_NET_WM_PID");
    xcb_atom_t a_close = intern_atom(c, "_NET_CLOSE_WINDOW");
    xcb_atom_t a_name = intern_atom(c, "_NET_WM_NAME");
    xcb_atom_t a_vis_name = intern_atom(c, "_NET_WM_VISIBLE_NAME");
    xcb_atom_t a_utf8 = intern_atom(c, "UTF8_STRING");

    int rc = 1;
    if (!wait_for_wm(c, root, a_check, a_supported, 5000)) {
        fprintf(stderr, "FAIL: Openbox did not become ready\n");
        goto cleanup;
    }

    /* 1. Verify _NET_SUPPORTED advertises _NET_WM_PING and _NET_WM_PID */
    if (!root_supports_atom(c, root, a_supported, a_ping) ||
        !root_supports_atom(c, root, a_supported, a_pid))
    {
        fprintf(stderr,
                "FAIL: _NET_SUPPORTED missing _NET_WM_PING or _NET_WM_PID\n");
        goto cleanup;
    }

    /* Create test client advertising WM_DELETE_WINDOW + _NET_WM_PING */
    xcb_window_t win = xcb_generate_id(c);
    uint32_t mask = XCB_CW_BACK_PIXEL | XCB_CW_EVENT_MASK;
    uint32_t vals[2] = {scr->white_pixel, XCB_EVENT_MASK_STRUCTURE_NOTIFY};
    xcb_create_window(c, XCB_COPY_FROM_PARENT, win, root, 100, 100, 260, 180,
                      0, XCB_WINDOW_CLASS_INPUT_OUTPUT, scr->root_visual, mask,
                      vals);

    xcb_atom_t protos[2] = {a_delete, a_ping};
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, win, a_protocols,
                        XCB_ATOM_ATOM, 32, 2, protos);
    const char *title = "PingTestWin";
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, win, a_name, a_utf8, 8,
                        (uint32_t)strlen(title), title);
    /* Also set a bogus _NET_WM_PID = 0xffffffff (-1) with localhost to ensure
       Openbox safely ignores invalid PIDs. */
    char host[128] = {};
    if (gethostname(host, sizeof(host) - 1) == 0) {
        xcb_change_property(c, XCB_PROP_MODE_REPLACE, win,
                            XCB_ATOM_WM_CLIENT_MACHINE, XCB_ATOM_STRING, 8,
                            (uint32_t)strlen(host), host);
    }
    uint32_t bogus_pid = 0xffffffffu;
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, win, a_pid,
                        XCB_ATOM_CARDINAL, 32, 1, &bogus_pid);

    xcb_map_window(c, win);
    xcb_flush(c);

    if (!wait_for_reparent(c, root, win, 3000)) {
        fprintf(stderr, "FAIL: window was not reparented\n");
        goto cleanup;
    }

    /* 2. Responsive client: reply to _NET_WM_PING promptly */
    send_close_window(c, root, win, a_close);

    bool got_delete = false;
    bool got_ping = false;
    uint64_t deadline = now_ms() + 2000;
    while (now_ms() < deadline && !(got_delete && got_ping)) {
        xcb_generic_event_t *ev;
        while ((ev = xcb_poll_for_event(c)) != nullptr) {
            if ((ev->response_type & ~0x80) == XCB_CLIENT_MESSAGE) {
                const xcb_client_message_event_t *cm =
                    (const xcb_client_message_event_t *)ev;
                if (cm->window == win && cm->type == a_protocols) {
                    if (cm->data.data32[0] == a_delete)
                        got_delete = true;
                    else if (cm->data.data32[0] == a_ping) {
                        got_ping = true;
                        send_pong(c, root, cm);
                    }
                }
            }
            free(ev);
        }
        usleep(10000);
    }
    if (!got_delete || !got_ping) {
        fprintf(stderr, "FAIL: did not receive WM_DELETE_WINDOW (%d) and "
                        "_NET_WM_PING (%d)\n",
                got_delete, got_ping);
        goto cleanup;
    }

    /* 3. Unresponsive client: ignore pings until Openbox marks Not Responding,
       then reply with the latest ping to verify recovery. */
    send_close_window(c, root, win, a_close);

    xcb_client_message_event_t last_ping = {};
    bool have_last_ping = false;
    bool marked_unresponsive = false;
    char vis[256] = {};

    deadline = now_ms() + 9000;
    while (now_ms() < deadline) {
        xcb_generic_event_t *ev;
        while ((ev = xcb_poll_for_event(c)) != nullptr) {
            if ((ev->response_type & ~0x80) == XCB_CLIENT_MESSAGE) {
                const xcb_client_message_event_t *cm =
                    (const xcb_client_message_event_t *)ev;
                if (cm->window == win && cm->type == a_protocols &&
                    cm->data.data32[0] == a_ping)
                {
                    last_ping = *cm;
                    have_last_ping = true;
                }
            }
            free(ev);
        }
        if (get_utf8_prop(c, win, a_vis_name, a_utf8, vis, sizeof(vis)) &&
            strstr(vis, "Not Responding") != nullptr)
        {
            marked_unresponsive = true;
            break;
        }
        usleep(50000);
    }

    if (!marked_unresponsive || !have_last_ping) {
        fprintf(stderr,
                "FAIL: client was not marked 'Not Responding' (vis='%s', "
                "have_ping=%d)\n",
                vis, have_last_ping);
        goto cleanup;
    }

    /* Now answer the latest ping -> Openbox should clear Not Responding */
    send_pong(c, root, &last_ping);

    bool recovered = false;
    deadline = now_ms() + 2000;
    while (now_ms() < deadline) {
        if (!get_utf8_prop(c, win, a_vis_name, a_utf8, vis, sizeof(vis)) ||
            strstr(vis, "Not Responding") == nullptr)
        {
            recovered = true;
            break;
        }
        usleep(20000);
    }
    if (!recovered) {
        fprintf(stderr,
                "FAIL: client did not recover after PONG (vis='%s')\n", vis);
        goto cleanup;
    }

    xcb_destroy_window(c, win);
    xcb_flush(c);
    printf("PASS: ping (_NET_SUPPORTED, responsive pong, unresponsive "
           "detection + recovery)\n");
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
