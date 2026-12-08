/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   tests/icccm.c for the Openbox window manager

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

/* Self-contained ICCCM 2.0 & EWMH conformance test suite.
 *
 * Covers:
 *  1. WM_NORMAL_HINTS gravity (NorthWest, Center, SouthEast, Static) and
 *     synthetic ConfigureNotify root-coordinate accuracy (ICCCM 4.1.2.3, 4.1.5)
 *  2. WM_NORMAL_HINTS size constraints (PMinSize, PMaxSize, PBaseSize,
 *     PResizeInc, PAspect)
 *  3. WM_STATE lifecycle, WM_CHANGE_STATE (IconicState), and ICCCM 4.1.4
 *     withdraw (unmap + synthetic UnmapNotify -> reparent to root)
 *  4. WM_TRANSIENT_FOR stacking, WM_HINTS UrgencyHint <->
 *     _NET_WM_STATE_DEMANDS_ATTENTION, and Globally Active WM_TAKE_FOCUS
 *  5. EWMH _NET_REQUEST_FRAME_EXTENTS on an unmapped window and
 *     _NET_WM_STRUT_PARTIAL <-> _NET_WORKAREA updates
 *
 * Usage: icccm <path-to-openbox-binary> [rc.xml]
 */

#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <xcb/xcb.h>

/* ICCCM 2.0 WM_NORMAL_HINTS flags */
enum {
    HINT_P_POSITION = 1u << 2,
    HINT_P_MIN_SIZE = 1u << 4,
    HINT_P_MAX_SIZE = 1u << 5,
    HINT_P_RESIZE_INC = 1u << 6,
    HINT_P_ASPECT = 1u << 7,
    HINT_P_BASE_SIZE = 1u << 8,
    HINT_P_WIN_GRAVITY = 1u << 9,
};

/* ICCCM 2.0 WM_HINTS flags */
enum {
    WMH_INPUT = 1u << 0,
    WMH_STATE = 1u << 1,
    WMH_URGENCY = 1u << 8,
};

/* ICCCM 2.0 WM_STATE values */
enum {
    STATE_WITHDRAWN = 0,
    STATE_NORMAL = 1,
    STATE_ICONIC = 3,
};

typedef struct {
    xcb_atom_t supporting_wm_check;
    xcb_atom_t supported;
    xcb_atom_t frame_extents;
    xcb_atom_t request_frame_extents;
    xcb_atom_t wm_state;
    xcb_atom_t wm_change_state;
    xcb_atom_t wm_protocols;
    xcb_atom_t wm_take_focus;
    xcb_atom_t net_wm_state;
    xcb_atom_t net_wm_state_demands_attention;
    xcb_atom_t net_active_window;
    xcb_atom_t net_client_list_stacking;
    xcb_atom_t net_wm_window_type;
    xcb_atom_t net_wm_window_type_dock;
    xcb_atom_t net_wm_strut_partial;
    xcb_atom_t net_workarea;
} Atoms;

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

static void drain_events(xcb_connection_t *c)
{
    xcb_generic_event_t *ev;
    while ((ev = xcb_poll_for_event(c)) != nullptr)
        free(ev);
}

static bool wait_for_wm(xcb_connection_t *c, xcb_window_t root,
                        const Atoms *a, uint64_t timeout_ms)
{
    const uint64_t deadline = now_ms() + timeout_ms;
    while (now_ms() < deadline) {
        xcb_get_property_cookie_t ck1 = xcb_get_property(
            c, 0, root, a->supporting_wm_check, XCB_ATOM_WINDOW, 0, 1);
        xcb_get_property_cookie_t ck2 = xcb_get_property(
            c, 0, root, a->supported, XCB_ATOM_ATOM, 0, 128);
        xcb_get_property_reply_t *r1 = xcb_get_property_reply(c, ck1, nullptr);
        xcb_get_property_reply_t *r2 = xcb_get_property_reply(c, ck2, nullptr);

        bool ready = false;
        if (r1 && xcb_get_property_value_length(r1) == 4 && r2 &&
            xcb_get_property_value_length(r2) > 0)
        {
            xcb_window_t wm_win =
                *(const xcb_window_t *)xcb_get_property_value(r1);
            xcb_get_property_cookie_t ck3 = xcb_get_property(
                c, 0, wm_win, a->supporting_wm_check, XCB_ATOM_WINDOW, 0, 1);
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

static bool get_frame_extents(xcb_connection_t *c, xcb_window_t win,
                              xcb_atom_t a_extents, uint32_t out[4])
{
    xcb_get_property_cookie_t ck =
        xcb_get_property(c, 0, win, a_extents, XCB_ATOM_CARDINAL, 0, 4);
    xcb_get_property_reply_t *r = xcb_get_property_reply(c, ck, nullptr);
    if (!r || xcb_get_property_value_length(r) != 16) {
        free(r);
        return false;
    }
    memcpy(out, xcb_get_property_value(r), 16);
    free(r);
    return true;
}

static bool get_wm_state(xcb_connection_t *c, xcb_window_t win,
                         xcb_atom_t a_wm_state, uint32_t *out_state)
{
    xcb_get_property_cookie_t ck =
        xcb_get_property(c, 0, win, a_wm_state, a_wm_state, 0, 2);
    xcb_get_property_reply_t *r = xcb_get_property_reply(c, ck, nullptr);
    if (!r || xcb_get_property_value_length(r) < 4) {
        free(r);
        return false;
    }
    *out_state = *(const uint32_t *)xcb_get_property_value(r);
    free(r);
    return true;
}

static bool wait_for_wm_state(xcb_connection_t *c, xcb_window_t win,
                              xcb_atom_t a_wm_state, uint32_t expected,
                              uint64_t timeout_ms)
{
    const uint64_t deadline = now_ms() + timeout_ms;
    while (now_ms() < deadline) {
        uint32_t st = 0;
        if (get_wm_state(c, win, a_wm_state, &st) && st == expected)
            return true;
        usleep(15000);
    }
    return false;
}

static bool get_root_geom(xcb_connection_t *c, xcb_window_t root,
                          xcb_window_t win, int16_t *x, int16_t *y,
                          uint16_t *w, uint16_t *h)
{
    xcb_get_geometry_cookie_t gck = xcb_get_geometry(c, win);
    xcb_translate_coordinates_cookie_t tck =
        xcb_translate_coordinates(c, win, root, 0, 0);
    xcb_get_geometry_reply_t *gr = xcb_get_geometry_reply(c, gck, nullptr);
    xcb_translate_coordinates_reply_t *tr =
        xcb_translate_coordinates_reply(c, tck, nullptr);
    bool ok = (gr != nullptr && tr != nullptr);
    if (ok) {
        *x = tr->dst_x;
        *y = tr->dst_y;
        *w = gr->width;
        *h = gr->height;
    }
    free(gr);
    free(tr);
    return ok;
}

static xcb_window_t get_parent(xcb_connection_t *c, xcb_window_t win)
{
    xcb_query_tree_cookie_t ck = xcb_query_tree(c, win);
    xcb_query_tree_reply_t *r = xcb_query_tree_reply(c, ck, nullptr);
    xcb_window_t p = r ? r->parent : XCB_WINDOW_NONE;
    free(r);
    return p;
}

static xcb_window_t create_test_window(xcb_connection_t *c, xcb_screen_t *scr,
                                       int16_t x, int16_t y, uint16_t w,
                                       uint16_t h)
{
    xcb_window_t win = xcb_generate_id(c);
    uint32_t vals[2] = {
        scr->white_pixel,
        XCB_EVENT_MASK_STRUCTURE_NOTIFY | XCB_EVENT_MASK_PROPERTY_CHANGE,
    };
    xcb_create_window(c, XCB_COPY_FROM_PARENT, win, scr->root, x, y, w, h, 0,
                      XCB_WINDOW_CLASS_INPUT_OUTPUT, scr->root_visual,
                      XCB_CW_BACK_PIXEL | XCB_CW_EVENT_MASK, vals);
    return win;
}

static void send_client_message(xcb_connection_t *c, xcb_window_t dest,
                                xcb_window_t win, xcb_atom_t type,
                                const uint32_t data[5], uint32_t mask)
{
    xcb_client_message_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.response_type = XCB_CLIENT_MESSAGE;
    ev.format = 32;
    ev.window = win;
    ev.type = type;
    for (int i = 0; i < 5; i++)
        ev.data.data32[i] = data[i];
    xcb_send_event(c, 0, dest, mask, (const char *)&ev);
    xcb_flush(c);
}

static bool has_atom_in_prop(xcb_connection_t *c, xcb_window_t win,
                             xcb_atom_t prop, xcb_atom_t target)
{
    xcb_get_property_cookie_t ck =
        xcb_get_property(c, 0, win, prop, XCB_ATOM_ATOM, 0, 64);
    xcb_get_property_reply_t *r = xcb_get_property_reply(c, ck, nullptr);
    if (!r)
        return false;
    int n = xcb_get_property_value_length(r) / 4;
    const xcb_atom_t *atoms = (const xcb_atom_t *)xcb_get_property_value(r);
    bool found = false;
    for (int i = 0; i < n; i++) {
        if (atoms[i] == target) {
            found = true;
            break;
        }
    }
    free(r);
    return found;
}

static bool get_workarea(xcb_connection_t *c, xcb_window_t root,
                         xcb_atom_t a_workarea, uint32_t out[4])
{
    xcb_get_property_cookie_t ck =
        xcb_get_property(c, 0, root, a_workarea, XCB_ATOM_CARDINAL, 0, 4);
    xcb_get_property_reply_t *r = xcb_get_property_reply(c, ck, nullptr);
    if (!r || xcb_get_property_value_length(r) < 16) {
        free(r);
        return false;
    }
    memcpy(out, xcb_get_property_value(r), 16);
    free(r);
    return true;
}

/* Scenario 1: ICCCM 4.1.2.3 gravity placement & 4.1.5 synthetic ConfigureNotify */
static bool test_gravity_and_configure_notify(xcb_connection_t *c,
                                              xcb_screen_t *scr,
                                              const Atoms *a)
{
    const struct {
        const char *name;
        uint32_t gravity;
    } cases[] = {
        {"NorthWest", XCB_GRAVITY_NORTH_WEST},
        {"Center", XCB_GRAVITY_CENTER},
        {"SouthEast", XCB_GRAVITY_SOUTH_EAST},
        {"Static", XCB_GRAVITY_STATIC},
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const int16_t req_x = 220;
        const int16_t req_y = 180;
        const uint16_t req_w = 240;
        const uint16_t req_h = 160;

        drain_events(c);
        xcb_window_t win =
            create_test_window(c, scr, req_x, req_y, req_w, req_h);

        uint32_t hints[18] = {0};
        hints[0] = HINT_P_POSITION | HINT_P_WIN_GRAVITY;
        hints[17] = cases[i].gravity;
        xcb_change_property(c, XCB_PROP_MODE_REPLACE, win,
                            XCB_ATOM_WM_NORMAL_HINTS, XCB_ATOM_WM_SIZE_HINTS,
                            32, 18, hints);
        xcb_map_window(c, win);
        xcb_flush(c);

        if (!wait_for_wm_state(c, win, a->wm_state, STATE_NORMAL, 3000)) {
            fprintf(stderr, "FAIL[S1]: %s window did not reach NormalState\n",
                    cases[i].name);
            xcb_destroy_window(c, win);
            return false;
        }

        uint32_t ext[4] = {0};
        uint64_t deadline = now_ms() + 2000;
        while (now_ms() < deadline) {
            if (get_frame_extents(c, win, a->frame_extents, ext) && ext[2] > 0)
                break;
            usleep(15000);
        }
        if (ext[2] == 0) {
            fprintf(stderr, "FAIL[S1]: %s _NET_FRAME_EXTENTS not set\n",
                    cases[i].name);
            xcb_destroy_window(c, win);
            return false;
        }

        int16_t ax = 0, ay = 0;
        uint16_t aw = 0, ah = 0;
        if (!get_root_geom(c, scr->root, win, &ax, &ay, &aw, &ah)) {
            fprintf(stderr, "FAIL[S1]: %s get_root_geom failed\n",
                    cases[i].name);
            xcb_destroy_window(c, win);
            return false;
        }

        int expected_x = req_x;
        int expected_y = req_y;
        const int l = (int)ext[0];
        const int r = (int)ext[1];
        const int t = (int)ext[2];
        const int b = (int)ext[3];

        switch (cases[i].gravity) {
        case XCB_GRAVITY_NORTH_WEST:
            expected_x = req_x + l;
            expected_y = req_y + t;
            break;
        case XCB_GRAVITY_STATIC:
            expected_x = req_x;
            expected_y = req_y;
            break;
        case XCB_GRAVITY_SOUTH_EAST:
            expected_x = req_x - r;
            expected_y = req_y - b;
            break;
        case XCB_GRAVITY_CENTER:
            expected_x = req_x + (l - r) / 2;
            expected_y = req_y + (t - b) / 2;
            break;
        default:
            break;
        }

        if (abs((int)ax - expected_x) > 1 || abs((int)ay - expected_y) > 1 ||
            aw != req_w || ah != req_h)
        {
            fprintf(stderr,
                    "FAIL[S1]: %s gravity mismatch: got (%d,%d %ux%u), "
                    "expected (%d,%d %ux%u) [ext=%u,%u,%u,%u]\n",
                    cases[i].name, ax, ay, aw, ah, expected_x, expected_y,
                    req_w, req_h, ext[0], ext[1], ext[2], ext[3]);
            xcb_destroy_window(c, win);
            return false;
        }

        /* Move the window via ConfigureWindow and verify ICCCM 4.1.5 synthetic
         * ConfigureNotify carries accurate root-relative coordinates. */
        drain_events(c);
        uint32_t move_vals[2] = {340, 250};
        xcb_configure_window(c, win, XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y,
                             move_vals);
        xcb_flush(c);

        bool got_synth = false;
        int16_t synth_x = 0, synth_y = 0;
        deadline = now_ms() + 2000;
        while (now_ms() < deadline) {
            xcb_generic_event_t *ev = xcb_poll_for_event(c);
            if (!ev) {
                if (got_synth)
                    break;
                usleep(15000);
                continue;
            }
            if ((ev->response_type & 0x80) != 0 &&
                (ev->response_type & ~0x80) == XCB_CONFIGURE_NOTIFY)
            {
                const xcb_configure_notify_event_t *cn =
                    (const xcb_configure_notify_event_t *)ev;
                if (cn->window == win) {
                    got_synth = true;
                    synth_x = cn->x;
                    synth_y = cn->y;
                }
            }
            free(ev);
        }

        if (!got_synth) {
            fprintf(stderr,
                    "FAIL[S1]: %s did not receive synthetic ConfigureNotify "
                    "after move\n",
                    cases[i].name);
            xcb_destroy_window(c, win);
            return false;
        }

        int16_t mx = 0, my = 0;
        uint16_t mw = 0, mh = 0;
        get_root_geom(c, scr->root, win, &mx, &my, &mw, &mh);
        if (synth_x != mx || synth_y != my) {
            fprintf(stderr,
                    "FAIL[S1]: %s synthetic ConfigureNotify (%d,%d) != actual "
                    "root coords (%d,%d)\n",
                    cases[i].name, synth_x, synth_y, mx, my);
            xcb_destroy_window(c, win);
            return false;
        }

        xcb_destroy_window(c, win);
        xcb_flush(c);
        usleep(40000);
    }

    printf("  [PASS] S1: WM_NORMAL_HINTS gravity (NW/Center/SE/Static) & "
           "synthetic ConfigureNotify\n");
    return true;
}

/* Scenario 2: ICCCM 4.1.2.3 size constraints (min/max/base/inc/aspect) */
static bool test_size_constraints(xcb_connection_t *c, xcb_screen_t *scr,
                                  const Atoms *a)
{
    xcb_window_t win = create_test_window(c, scr, 120, 120, 260, 170);

    uint32_t hints[18] = {0};
    hints[0] = HINT_P_MIN_SIZE | HINT_P_MAX_SIZE | HINT_P_BASE_SIZE |
               HINT_P_RESIZE_INC;
    hints[5] = 200; /* min_w */
    hints[6] = 150; /* min_h */
    hints[7] = 400; /* max_w */
    hints[8] = 300; /* max_h */
    hints[9] = 20;  /* inc_w */
    hints[10] = 10; /* inc_h */
    hints[15] = 100; /* base_w */
    hints[16] = 50;  /* base_h */
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, win,
                        XCB_ATOM_WM_NORMAL_HINTS, XCB_ATOM_WM_SIZE_HINTS, 32,
                        18, hints);
    xcb_map_window(c, win);
    xcb_flush(c);

    if (!wait_for_wm_state(c, win, a->wm_state, STATE_NORMAL, 3000)) {
        fprintf(stderr, "FAIL[S2]: constrained window did not map\n");
        xcb_destroy_window(c, win);
        return false;
    }

    const struct {
        const char *label;
        uint32_t req_w, req_h;
        uint16_t min_w, max_w, min_h, max_h;
        bool check_inc;
    } steps[] = {
        {"below-min", 100, 80, 200, 200, 150, 150, true},
        {"above-max", 600, 500, 400, 400, 300, 300, true},
        {"off-increment", 253, 177, 200, 400, 150, 300, true},
    };

    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        uint32_t sz[2] = {steps[i].req_w, steps[i].req_h};
        xcb_configure_window(c, win,
                             XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT,
                             sz);
        xcb_flush(c);

        uint16_t w = 0, h = 0;
        int16_t x = 0, y = 0;
        bool ok = false;
        uint64_t deadline = now_ms() + 2000;
        while (now_ms() < deadline) {
            if (get_root_geom(c, scr->root, win, &x, &y, &w, &h)) {
                bool in_bounds = (w >= steps[i].min_w && w <= steps[i].max_w &&
                                  h >= steps[i].min_h && h <= steps[i].max_h);
                bool on_grid =
                    !steps[i].check_inc ||
                    (((w - 100) % 20 == 0) && ((h - 50) % 10 == 0));
                if (in_bounds && on_grid) {
                    ok = true;
                    break;
                }
            }
            usleep(15000);
        }
        if (!ok) {
            fprintf(stderr,
                    "FAIL[S2]: %s request %ux%u resulted in %ux%u\n",
                    steps[i].label, steps[i].req_w, steps[i].req_h, w, h);
            xcb_destroy_window(c, win);
            return false;
        }
    }
    xcb_destroy_window(c, win);
    xcb_flush(c);

    /* Aspect ratio constraint: min_aspect=1/1, max_aspect=2/1 */
    xcb_window_t awin = create_test_window(c, scr, 140, 140, 300, 200);
    uint32_t ahints[18] = {0};
    ahints[0] = HINT_P_ASPECT | HINT_P_MIN_SIZE;
    ahints[5] = 100; /* min_w */
    ahints[6] = 100; /* min_h */
    ahints[11] = 1;  /* min_aspect_num */
    ahints[12] = 1;  /* min_aspect_den */
    ahints[13] = 2;  /* max_aspect_num */
    ahints[14] = 1;  /* max_aspect_den */
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, awin,
                        XCB_ATOM_WM_NORMAL_HINTS, XCB_ATOM_WM_SIZE_HINTS, 32,
                        18, ahints);
    xcb_map_window(c, awin);
    xcb_flush(c);

    if (!wait_for_wm_state(c, awin, a->wm_state, STATE_NORMAL, 3000)) {
        fprintf(stderr, "FAIL[S2]: aspect window did not map\n");
        xcb_destroy_window(c, awin);
        return false;
    }

    uint32_t bad_aspect[2] = {600, 120}; /* 5:1 violates max_aspect 2:1 */
    xcb_configure_window(c, awin,
                         XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT,
                         bad_aspect);
    xcb_flush(c);

    uint16_t w = 0, h = 0;
    int16_t x = 0, y = 0;
    bool aspect_ok = false;
    uint64_t deadline = now_ms() + 2000;
    while (now_ms() < deadline) {
        if (get_root_geom(c, scr->root, awin, &x, &y, &w, &h)) {
            if (w >= h && w <= 2 * h + 2) {
                aspect_ok = true;
                break;
            }
        }
        usleep(15000);
    }
    xcb_destroy_window(c, awin);
    xcb_flush(c);

    if (!aspect_ok) {
        fprintf(stderr,
                "FAIL[S2]: PAspect 1:1..2:1 not enforced (got %ux%u)\n", w, h);
        return false;
    }

    printf("  [PASS] S2: WM_NORMAL_HINTS min/max/inc/aspect constraints\n");
    return true;
}

/* Scenario 3: WM_STATE, WM_CHANGE_STATE (Iconic), & ICCCM 4.1.4 withdraw */
static bool test_wm_state_and_withdraw(xcb_connection_t *c, xcb_screen_t *scr,
                                       const Atoms *a)
{
    xcb_window_t win = create_test_window(c, scr, 150, 150, 220, 160);
    xcb_map_window(c, win);
    xcb_flush(c);

    if (!wait_for_wm_state(c, win, a->wm_state, STATE_NORMAL, 3000)) {
        fprintf(stderr, "FAIL[S3]: window did not enter NormalState\n");
        xcb_destroy_window(c, win);
        return false;
    }
    if (get_parent(c, win) == scr->root) {
        fprintf(stderr, "FAIL[S3]: mapped window was not reparented into frame\n");
        xcb_destroy_window(c, win);
        return false;
    }

    /* Request iconify via WM_CHANGE_STATE */
    uint32_t iconic_msg[5] = {STATE_ICONIC, 0, 0, 0, 0};
    send_client_message(c, scr->root, win, a->wm_change_state, iconic_msg,
                        XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT |
                            XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY);

    if (!wait_for_wm_state(c, win, a->wm_state, STATE_ICONIC, 3000)) {
        fprintf(stderr, "FAIL[S3]: WM_CHANGE_STATE(IconicState) did not "
                        "transition WM_STATE to IconicState\n");
        xcb_destroy_window(c, win);
        return false;
    }

    /* Map again -> NormalState */
    xcb_map_window(c, win);
    xcb_flush(c);
    if (!wait_for_wm_state(c, win, a->wm_state, STATE_NORMAL, 3000)) {
        fprintf(stderr, "FAIL[S3]: re-mapping iconic window did not return to "
                        "NormalState\n");
        xcb_destroy_window(c, win);
        return false;
    }

    /* ICCCM 4.1.4 withdraw: UnmapWindow + synthetic UnmapNotify to root */
    xcb_unmap_window(c, win);
    xcb_unmap_notify_event_t unmap_ev;
    memset(&unmap_ev, 0, sizeof(unmap_ev));
    unmap_ev.response_type = XCB_UNMAP_NOTIFY;
    unmap_ev.event = scr->root;
    unmap_ev.window = win;
    unmap_ev.from_configure = 0;
    xcb_send_event(c, 0, scr->root,
                   XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT |
                       XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,
                   (const char *)&unmap_ev);
    xcb_flush(c);

    bool withdrawn = false;
    uint64_t deadline = now_ms() + 3000;
    while (now_ms() < deadline) {
        xcb_window_t parent = get_parent(c, win);
        uint32_t st = STATE_NORMAL;
        bool has_st = get_wm_state(c, win, a->wm_state, &st);
        if (parent == scr->root && (!has_st || st == STATE_WITHDRAWN)) {
            withdrawn = true;
            break;
        }
        usleep(15000);
    }

    xcb_destroy_window(c, win);
    xcb_flush(c);

    if (!withdrawn) {
        fprintf(stderr,
                "FAIL[S3]: ICCCM 4.1.4 withdraw did not reparent window back "
                "to root / clear WM_STATE\n");
        return false;
    }

    printf("  [PASS] S3: WM_STATE lifecycle, WM_CHANGE_STATE(Iconic), & "
           "ICCCM 4.1.4 withdraw\n");
    return true;
}

/* Scenario 4: WM_TRANSIENT_FOR, UrgencyHint, & Globally Active WM_TAKE_FOCUS */
static bool test_transient_urgency_take_focus(xcb_connection_t *c,
                                            xcb_screen_t *scr, const Atoms *a)
{
    /* 4a. WM_TRANSIENT_FOR stacking */
    xcb_window_t parent = create_test_window(c, scr, 100, 100, 300, 220);
    xcb_map_window(c, parent);
    xcb_flush(c);
    if (!wait_for_wm_state(c, parent, a->wm_state, STATE_NORMAL, 3000)) {
        fprintf(stderr, "FAIL[S4]: parent window did not map\n");
        xcb_destroy_window(c, parent);
        return false;
    }

    xcb_window_t dialog = create_test_window(c, scr, 160, 140, 180, 120);
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, dialog,
                        XCB_ATOM_WM_TRANSIENT_FOR, XCB_ATOM_WINDOW, 32, 1,
                        &parent);
    xcb_map_window(c, dialog);
    xcb_flush(c);
    if (!wait_for_wm_state(c, dialog, a->wm_state, STATE_NORMAL, 3000)) {
        fprintf(stderr, "FAIL[S4]: transient dialog did not map\n");
        xcb_destroy_window(c, dialog);
        xcb_destroy_window(c, parent);
        return false;
    }

    bool stacked_above = false;
    uint64_t deadline = now_ms() + 2000;
    while (now_ms() < deadline) {
        xcb_get_property_cookie_t ck = xcb_get_property(
            c, 0, scr->root, a->net_client_list_stacking, XCB_ATOM_WINDOW, 0,
            64);
        xcb_get_property_reply_t *r = xcb_get_property_reply(c, ck, nullptr);
        if (r) {
            int n = xcb_get_property_value_length(r) / 4;
            const xcb_window_t *wins =
                (const xcb_window_t *)xcb_get_property_value(r);
            int idx_p = -1, idx_d = -1;
            for (int i = 0; i < n; i++) {
                if (wins[i] == parent)
                    idx_p = i;
                if (wins[i] == dialog)
                    idx_d = i;
            }
            free(r);
            if (idx_p >= 0 && idx_d > idx_p) {
                stacked_above = true;
                break;
            }
        }
        usleep(15000);
    }
    if (!stacked_above) {
        fprintf(stderr,
                "FAIL[S4]: transient dialog not stacked above parent in "
                "_NET_CLIENT_LIST_STACKING\n");
        xcb_destroy_window(c, dialog);
        xcb_destroy_window(c, parent);
        return false;
    }

    /* 4b. UrgencyHint on unfocused window (parent is unfocused while dialog is
     * active) -> _NET_WM_STATE_DEMANDS_ATTENTION */
    uint32_t wmh[9] = {0};
    wmh[0] = WMH_INPUT | WMH_URGENCY;
    wmh[1] = 1;
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, parent, XCB_ATOM_WM_HINTS,
                        XCB_ATOM_WM_HINTS, 32, 9, wmh);
    xcb_flush(c);

    bool got_demands = false;
    deadline = now_ms() + 2000;
    while (now_ms() < deadline) {
        if (has_atom_in_prop(c, parent, a->net_wm_state,
                             a->net_wm_state_demands_attention))
        {
            got_demands = true;
            break;
        }
        usleep(15000);
    }
    if (!got_demands) {
        fprintf(stderr,
                "FAIL[S4]: UrgencyHint did not set "
                "_NET_WM_STATE_DEMANDS_ATTENTION\n");
        xcb_destroy_window(c, dialog);
        xcb_destroy_window(c, parent);
        return false;
    }

    /* Clear UrgencyHint -> DEMANDS_ATTENTION clears */
    wmh[0] = WMH_INPUT;
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, parent, XCB_ATOM_WM_HINTS,
                        XCB_ATOM_WM_HINTS, 32, 9, wmh);
    xcb_flush(c);

    bool cleared_demands = false;
    deadline = now_ms() + 2000;
    while (now_ms() < deadline) {
        if (!has_atom_in_prop(c, parent, a->net_wm_state,
                              a->net_wm_state_demands_attention))
        {
            cleared_demands = true;
            break;
        }
        usleep(15000);
    }
    if (!cleared_demands) {
        fprintf(stderr,
                "FAIL[S4]: clearing UrgencyHint did not clear "
                "_NET_WM_STATE_DEMANDS_ATTENTION\n");
        xcb_destroy_window(c, dialog);
        xcb_destroy_window(c, parent);
        return false;
    }

    xcb_destroy_window(c, dialog);
    xcb_flush(c);

    /* 4c. Globally Active input model (InputHint=False + WM_TAKE_FOCUS) */
    xcb_window_t gwin = create_test_window(c, scr, 420, 120, 220, 160);
    uint32_t gwmh[9] = {0};
    gwmh[0] = WMH_INPUT;
    gwmh[1] = 0; /* InputHint = False */
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, gwin, XCB_ATOM_WM_HINTS,
                        XCB_ATOM_WM_HINTS, 32, 9, gwmh);
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, gwin, a->wm_protocols,
                        XCB_ATOM_ATOM, 32, 1, &a->wm_take_focus);
    drain_events(c);
    xcb_map_window(c, gwin);
    xcb_flush(c);

    if (!wait_for_wm_state(c, gwin, a->wm_state, STATE_NORMAL, 3000)) {
        fprintf(stderr, "FAIL[S4]: globally-active window did not map\n");
        xcb_destroy_window(c, gwin);
        xcb_destroy_window(c, parent);
        return false;
    }

    /* Request activation via _NET_ACTIVE_WINDOW */
    uint32_t act_msg[5] = {1, XCB_CURRENT_TIME, 0, 0, 0};
    send_client_message(c, scr->root, gwin, a->net_active_window, act_msg,
                        XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT |
                            XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY);

    bool got_take_focus = false;
    deadline = now_ms() + 2000;
    while (now_ms() < deadline) {
        xcb_generic_event_t *ev = xcb_poll_for_event(c);
        if (!ev) {
            usleep(15000);
            continue;
        }
        if ((ev->response_type & ~0x80) == XCB_CLIENT_MESSAGE) {
            const xcb_client_message_event_t *cm =
                (const xcb_client_message_event_t *)ev;
            if (cm->window == gwin && cm->type == a->wm_protocols &&
                cm->data.data32[0] == a->wm_take_focus)
            {
                got_take_focus = true;
                free(ev);
                break;
            }
        }
        free(ev);
    }

    xcb_get_input_focus_cookie_t fck = xcb_get_input_focus(c);
    xcb_get_input_focus_reply_t *fr = xcb_get_input_focus_reply(c, fck, nullptr);
    xcb_window_t focused = fr ? fr->focus : XCB_WINDOW_NONE;
    free(fr);

    xcb_destroy_window(c, gwin);
    xcb_destroy_window(c, parent);
    xcb_flush(c);

    if (!got_take_focus) {
        fprintf(stderr,
                "FAIL[S4]: globally-active window did not receive "
                "WM_TAKE_FOCUS\n");
        return false;
    }
    if (focused == gwin) {
        fprintf(stderr,
                "FAIL[S4]: WM forcibly set X input focus onto InputHint=False "
                "window\n");
        return false;
    }

    printf("  [PASS] S4: WM_TRANSIENT_FOR stacking, UrgencyHint, & "
           "Globally Active WM_TAKE_FOCUS\n");
    return true;
}

/* Scenario 5: EWMH _NET_REQUEST_FRAME_EXTENTS & _NET_WM_STRUT_PARTIAL */
static bool test_ewmh_extents_and_struts(xcb_connection_t *c,
                                         xcb_screen_t *scr, const Atoms *a)
{
    /* 5a. _NET_REQUEST_FRAME_EXTENTS on an unmapped window */
    xcb_window_t unmapped = create_test_window(c, scr, 100, 100, 200, 150);
    xcb_flush(c);

    uint32_t zero_msg[5] = {0};
    send_client_message(c, scr->root, unmapped, a->request_frame_extents,
                        zero_msg,
                        XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT |
                            XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY);

    uint32_t ext[4] = {0};
    bool got_ext = false;
    uint64_t deadline = now_ms() + 2000;
    while (now_ms() < deadline) {
        if (get_frame_extents(c, unmapped, a->frame_extents, ext) &&
            ext[2] > 0)
        {
            got_ext = true;
            break;
        }
        usleep(15000);
    }
    xcb_destroy_window(c, unmapped);
    xcb_flush(c);

    if (!got_ext) {
        fprintf(stderr,
                "FAIL[S5]: _NET_REQUEST_FRAME_EXTENTS did not populate "
                "_NET_FRAME_EXTENTS on unmapped window\n");
        return false;
    }

    /* 5b. _NET_WM_STRUT_PARTIAL on a dock window updates _NET_WORKAREA */
    uint32_t wa_before[4] = {0};
    if (!get_workarea(c, scr->root, a->net_workarea, wa_before)) {
        fprintf(stderr, "FAIL[S5]: initial _NET_WORKAREA not available\n");
        return false;
    }

    const uint32_t dock_h = 40;
    xcb_window_t dock =
        create_test_window(c, scr, 0, 0, scr->width_in_pixels, dock_h);
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, dock, a->net_wm_window_type,
                        XCB_ATOM_ATOM, 32, 1, &a->net_wm_window_type_dock);
    uint32_t strut[12] = {
        0, 0, dock_h, 0, /* left, right, top, bottom */
        0, 0, 0,      0, /* left_start_y, left_end_y, right_start_y, right_end_y */
        0, (uint32_t)(scr->width_in_pixels - 1), 0, 0, /* top_start_x, top_end_x, bottom... */
    };
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, dock, a->net_wm_strut_partial,
                        XCB_ATOM_CARDINAL, 32, 12, strut);
    xcb_map_window(c, dock);
    xcb_flush(c);

    uint32_t wa_dock[4] = {0};
    bool shrunk = false;
    deadline = now_ms() + 3000;
    while (now_ms() < deadline) {
        if (get_workarea(c, scr->root, a->net_workarea, wa_dock) &&
            wa_dock[1] >= wa_before[1] + dock_h &&
            wa_dock[3] <= wa_before[3] - dock_h)
        {
            shrunk = true;
            break;
        }
        usleep(15000);
    }

    xcb_destroy_window(c, dock);
    xcb_flush(c);

    if (!shrunk) {
        fprintf(stderr,
                "FAIL[S5]: _NET_WORKAREA did not shrink for top strut "
                "(before=%u,%u,%u,%u after=%u,%u,%u,%u)\n",
                wa_before[0], wa_before[1], wa_before[2], wa_before[3],
                wa_dock[0], wa_dock[1], wa_dock[2], wa_dock[3]);
        return false;
    }

    uint32_t wa_after[4] = {0};
    bool restored = false;
    deadline = now_ms() + 3000;
    while (now_ms() < deadline) {
        if (get_workarea(c, scr->root, a->net_workarea, wa_after) &&
            memcmp(wa_after, wa_before, sizeof(wa_before)) == 0)
        {
            restored = true;
            break;
        }
        usleep(15000);
    }
    if (!restored) {
        fprintf(stderr,
                "FAIL[S5]: _NET_WORKAREA did not restore after dock destroy "
                "(expected=%u,%u,%u,%u got=%u,%u,%u,%u)\n",
                wa_before[0], wa_before[1], wa_before[2], wa_before[3],
                wa_after[0], wa_after[1], wa_after[2], wa_after[3]);
        return false;
    }

    printf("  [PASS] S5: _NET_REQUEST_FRAME_EXTENTS & _NET_WM_STRUT_PARTIAL / "
           "_NET_WORKAREA\n");
    return true;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <openbox-binary> [rc.xml]\n", argv[0]);
        return 2;
    }

    xcb_connection_t *c = xcb_connect(nullptr, nullptr);
    if (xcb_connection_has_error(c)) {
        fprintf(stderr, "FAIL: cannot connect to X server\n");
        return 1;
    }

    const xcb_setup_t *setup = xcb_get_setup(c);
    xcb_screen_t *scr = xcb_setup_roots_iterator(setup).data;

    pid_t wm_pid = fork();
    if (wm_pid == 0) {
        if (argc >= 3) {
            execl(argv[1], argv[1], "--sm-disable", "--config-file", argv[2],
                  (char *)nullptr);
        } else {
            execl(argv[1], argv[1], "--sm-disable", (char *)nullptr);
        }
        perror("execl");
        _exit(127);
    }

    Atoms a = {
        .supporting_wm_check = intern_atom(c, "_NET_SUPPORTING_WM_CHECK"),
        .supported = intern_atom(c, "_NET_SUPPORTED"),
        .frame_extents = intern_atom(c, "_NET_FRAME_EXTENTS"),
        .request_frame_extents = intern_atom(c, "_NET_REQUEST_FRAME_EXTENTS"),
        .wm_state = intern_atom(c, "WM_STATE"),
        .wm_change_state = intern_atom(c, "WM_CHANGE_STATE"),
        .wm_protocols = intern_atom(c, "WM_PROTOCOLS"),
        .wm_take_focus = intern_atom(c, "WM_TAKE_FOCUS"),
        .net_wm_state = intern_atom(c, "_NET_WM_STATE"),
        .net_wm_state_demands_attention =
            intern_atom(c, "_NET_WM_STATE_DEMANDS_ATTENTION"),
        .net_active_window = intern_atom(c, "_NET_ACTIVE_WINDOW"),
        .net_client_list_stacking = intern_atom(c, "_NET_CLIENT_LIST_STACKING"),
        .net_wm_window_type = intern_atom(c, "_NET_WM_WINDOW_TYPE"),
        .net_wm_window_type_dock =
            intern_atom(c, "_NET_WM_WINDOW_TYPE_DOCK"),
        .net_wm_strut_partial = intern_atom(c, "_NET_WM_STRUT_PARTIAL"),
        .net_workarea = intern_atom(c, "_NET_WORKAREA"),
    };

    int rc = 1;
    if (!wait_for_wm(c, scr->root, &a, 5000)) {
        fprintf(stderr, "FAIL: Openbox did not become ready\n");
        goto cleanup;
    }

    if (!test_gravity_and_configure_notify(c, scr, &a))
        goto cleanup;
    if (!test_size_constraints(c, scr, &a))
        goto cleanup;
    if (!test_wm_state_and_withdraw(c, scr, &a))
        goto cleanup;
    if (!test_transient_urgency_take_focus(c, scr, &a))
        goto cleanup;
    if (!test_ewmh_extents_and_struts(c, scr, &a))
        goto cleanup;

    printf("PASS: icccm (all 5 ICCCM 2.0 & EWMH scenarios passed)\n");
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
