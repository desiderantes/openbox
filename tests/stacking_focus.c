/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   tests/stacking_focus.c for the Openbox window manager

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

/* Self-contained stacking, focus, and geometry state-machine tests
 * inspired by Mutter's stacking regression suite.
 *
 * Covers:
 *  1. Closed-transient focus fallback, modal dialog focus/stacking enforcement,
 *     and dynamic WM_TRANSIENT_FOR re-stacking after map
 *  2. Maximize / Fullscreen / Restore geometry round-trips (no frame drift)
 *     and transient dialog stacking above a fullscreen parent
 *  3. Minimize focus fallback, desktop switching, and sticky windows
 *  4. Override-redirect & initial_state=IconicState non-interference
 *  5. Focus fallback to a Globally Active (InputHint=False + WM_TAKE_FOCUS)
 *     window when the active window closes
 *
 * Usage: stacking_focus <path-to-openbox-binary> [rc.xml]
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

enum {
    HINT_P_POSITION = 1u << 2,
    WMH_INPUT = 1u << 0,
    WMH_STATE = 1u << 1,
    STATE_NORMAL = 1,
    STATE_ICONIC = 3,
    NET_WM_STATE_REMOVE = 0,
    NET_WM_STATE_ADD = 1,
};

typedef struct {
    xcb_atom_t supporting_wm_check;
    xcb_atom_t supported;
    xcb_atom_t wm_state;
    xcb_atom_t wm_change_state;
    xcb_atom_t wm_protocols;
    xcb_atom_t wm_take_focus;
    xcb_atom_t net_wm_state;
    xcb_atom_t net_wm_state_modal;
    xcb_atom_t net_wm_state_max_vert;
    xcb_atom_t net_wm_state_max_horz;
    xcb_atom_t net_wm_state_fullscreen;
    xcb_atom_t net_active_window;
    xcb_atom_t net_client_list_stacking;
    xcb_atom_t net_current_desktop;
    xcb_atom_t net_number_of_desktops;
    xcb_atom_t net_wm_desktop;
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

static bool wait_for_wm(xcb_connection_t *c, xcb_window_t root, const Atoms *a,
                        uint64_t timeout_ms)
{
    const uint64_t deadline = now_ms() + timeout_ms;
    while (now_ms() < deadline) {
        xcb_get_property_cookie_t ck1 = xcb_get_property(
            c, 0, root, a->supporting_wm_check, XCB_ATOM_WINDOW, 0, 1);
        xcb_get_property_cookie_t ck2 =
            xcb_get_property(c, 0, root, a->supported, XCB_ATOM_ATOM, 0, 128);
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

static bool get_cardinal(xcb_connection_t *c, xcb_window_t win,
                         xcb_atom_t prop, uint32_t *out)
{
    xcb_get_property_cookie_t ck =
        xcb_get_property(c, 0, win, prop, XCB_ATOM_CARDINAL, 0, 1);
    xcb_get_property_reply_t *r = xcb_get_property_reply(c, ck, nullptr);
    if (!r || xcb_get_property_value_length(r) < 4) {
        free(r);
        return false;
    }
    *out = *(const uint32_t *)xcb_get_property_value(r);
    free(r);
    return true;
}

static xcb_window_t get_active_window(xcb_connection_t *c, xcb_window_t root,
                                      xcb_atom_t a_active)
{
    xcb_get_property_cookie_t ck =
        xcb_get_property(c, 0, root, a_active, XCB_ATOM_WINDOW, 0, 1);
    xcb_get_property_reply_t *r = xcb_get_property_reply(c, ck, nullptr);
    xcb_window_t w = XCB_WINDOW_NONE;
    if (r && xcb_get_property_value_length(r) == 4)
        w = *(const xcb_window_t *)xcb_get_property_value(r);
    free(r);
    return w;
}

static bool wait_for_active(xcb_connection_t *c, xcb_window_t root,
                            xcb_atom_t a_active, xcb_window_t expected,
                            uint64_t timeout_ms)
{
    const uint64_t deadline = now_ms() + timeout_ms;
    while (now_ms() < deadline) {
        if (get_active_window(c, root, a_active) == expected)
            return true;
        usleep(15000);
    }
    return false;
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

static bool is_stacked_above(xcb_connection_t *c, xcb_window_t root,
                             xcb_atom_t a_stacking, xcb_window_t upper,
                             xcb_window_t lower)
{
    xcb_get_property_cookie_t ck =
        xcb_get_property(c, 0, root, a_stacking, XCB_ATOM_WINDOW, 0, 64);
    xcb_get_property_reply_t *r = xcb_get_property_reply(c, ck, nullptr);
    if (!r)
        return false;
    int n = xcb_get_property_value_length(r) / 4;
    const xcb_window_t *wins = (const xcb_window_t *)xcb_get_property_value(r);
    int iu = -1, il = -1;
    for (int i = 0; i < n; i++) {
        if (wins[i] == upper)
            iu = i;
        if (wins[i] == lower)
            il = i;
    }
    free(r);
    return (iu >= 0 && il >= 0 && iu > il);
}

static bool wait_for_stacked_above(xcb_connection_t *c, xcb_window_t root,
                                   xcb_atom_t a_stacking, xcb_window_t upper,
                                   xcb_window_t lower, uint64_t timeout_ms)
{
    const uint64_t deadline = now_ms() + timeout_ms;
    while (now_ms() < deadline) {
        if (is_stacked_above(c, root, a_stacking, upper, lower))
            return true;
        usleep(15000);
    }
    return false;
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

static xcb_window_t create_win(xcb_connection_t *c, xcb_screen_t *scr,
                               int16_t x, int16_t y, uint16_t w, uint16_t h,
                               bool override_redirect)
{
    xcb_window_t win = xcb_generate_id(c);
    uint32_t mask = XCB_CW_BACK_PIXEL | XCB_CW_EVENT_MASK;
    uint32_t vals[3];
    vals[0] = scr->white_pixel;
    if (override_redirect) {
        mask |= XCB_CW_OVERRIDE_REDIRECT;
        vals[1] = 1;
        vals[2] = XCB_EVENT_MASK_STRUCTURE_NOTIFY;
    } else {
        vals[1] =
            XCB_EVENT_MASK_STRUCTURE_NOTIFY | XCB_EVENT_MASK_PROPERTY_CHANGE;
    }
    xcb_create_window(c, XCB_COPY_FROM_PARENT, win, scr->root, x, y, w, h, 0,
                      XCB_WINDOW_CLASS_INPUT_OUTPUT, scr->root_visual, mask,
                      vals);
    return win;
}

static void send_root_msg(xcb_connection_t *c, xcb_window_t root,
                          xcb_window_t win, xcb_atom_t type,
                          const uint32_t data[5])
{
    xcb_client_message_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.response_type = XCB_CLIENT_MESSAGE;
    ev.format = 32;
    ev.window = win;
    ev.type = type;
    for (int i = 0; i < 5; i++)
        ev.data.data32[i] = data[i];
    xcb_send_event(c, 0, root,
                   XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT |
                       XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,
                   (const char *)&ev);
    xcb_flush(c);
}

static void activate_window(xcb_connection_t *c, xcb_window_t root,
                            const Atoms *a, xcb_window_t win)
{
    uint32_t msg[5] = {1, XCB_CURRENT_TIME, 0, 0, 0};
    send_root_msg(c, root, win, a->net_active_window, msg);
}

/* S1: Closed-transient focus fallback, modal enforcement, dynamic set-parent */
static bool test_transients_and_modals(xcb_connection_t *c, xcb_screen_t *scr,
                                       const Atoms *a)
{
    /* 1a. Closed-transient focus fallback to parent */
    xcb_window_t wa = create_win(c, scr, 80, 80, 260, 180, false);
    xcb_map_window(c, wa);
    xcb_flush(c);
    if (!wait_for_active(c, scr->root, a->net_active_window, wa, 3000)) {
        fprintf(stderr, "FAIL[S1]: window A did not become active\n");
        xcb_destroy_window(c, wa);
        return false;
    }

    xcb_window_t wb = create_win(c, scr, 380, 80, 260, 180, false);
    xcb_map_window(c, wb);
    xcb_flush(c);
    if (!wait_for_active(c, scr->root, a->net_active_window, wb, 3000)) {
        fprintf(stderr, "FAIL[S1]: window B did not become active\n");
        xcb_destroy_window(c, wb);
        xcb_destroy_window(c, wa);
        return false;
    }

    /* Activate A so focus_order is [A, B], then open transient T of A.
     * Closing T must return focus to A (not B or None). */
    activate_window(c, scr->root, a, wa);
    if (!wait_for_active(c, scr->root, a->net_active_window, wa, 3000)) {
        fprintf(stderr, "FAIL[S1]: window A did not re-activate\n");
        xcb_destroy_window(c, wb);
        xcb_destroy_window(c, wa);
        return false;
    }

    xcb_window_t wt = create_win(c, scr, 120, 120, 180, 120, false);
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, wt, XCB_ATOM_WM_TRANSIENT_FOR,
                        XCB_ATOM_WINDOW, 32, 1, &wa);
    xcb_map_window(c, wt);
    xcb_flush(c);
    if (!wait_for_active(c, scr->root, a->net_active_window, wt, 3000)) {
        fprintf(stderr, "FAIL[S1]: transient T did not map/activate\n");
        xcb_destroy_window(c, wt);
        xcb_destroy_window(c, wb);
        xcb_destroy_window(c, wa);
        return false;
    }

    xcb_destroy_window(c, wt);
    xcb_flush(c);
    if (!wait_for_active(c, scr->root, a->net_active_window, wa, 3000)) {
        fprintf(stderr,
                "FAIL[S1]: closing transient T did not return focus to parent "
                "A (active=0x%x, A=0x%x, B=0x%x)\n",
                get_active_window(c, scr->root, a->net_active_window), wa, wb);
        xcb_destroy_window(c, wb);
        xcb_destroy_window(c, wa);
        return false;
    }

    xcb_destroy_window(c, wb);
    xcb_flush(c);

    /* 1b. Modal dialog keeps focus & stays above parent */
    xcb_window_t wm = create_win(c, scr, 140, 140, 180, 120, false);
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, wm, XCB_ATOM_WM_TRANSIENT_FOR,
                        XCB_ATOM_WINDOW, 32, 1, &wa);
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, wm, a->net_wm_state,
                        XCB_ATOM_ATOM, 32, 1, &a->net_wm_state_modal);
    xcb_map_window(c, wm);
    xcb_flush(c);

    if (!wait_for_active(c, scr->root, a->net_active_window, wm, 3000) ||
        !wait_for_stacked_above(c, scr->root, a->net_client_list_stacking, wm,
                                wa, 3000))
    {
        fprintf(stderr, "FAIL[S1]: modal M did not activate above parent A\n");
        xcb_destroy_window(c, wm);
        xcb_destroy_window(c, wa);
        return false;
    }

    /* Attempt to activate parent A while modal M is open */
    activate_window(c, scr->root, a, wa);
    usleep(120000);
    if (get_active_window(c, scr->root, a->net_active_window) != wm ||
        !is_stacked_above(c, scr->root, a->net_client_list_stacking, wm, wa))
    {
        fprintf(stderr,
                "FAIL[S1]: activating parent A bypassed modal dialog M\n");
        xcb_destroy_window(c, wm);
        xcb_destroy_window(c, wa);
        return false;
    }

    xcb_destroy_window(c, wm);
    xcb_flush(c);
    if (!wait_for_active(c, scr->root, a->net_active_window, wa, 3000)) {
        fprintf(stderr, "FAIL[S1]: destroying modal M did not refocus A\n");
        xcb_destroy_window(c, wa);
        return false;
    }

    /* 1c. Dynamic WM_TRANSIENT_FOR after map re-stacks transient above parent */
    xcb_window_t wc = create_win(c, scr, 200, 160, 200, 140, false);
    xcb_map_window(c, wc);
    xcb_flush(c);
    if (!wait_for_active(c, scr->root, a->net_active_window, wc, 3000)) {
        fprintf(stderr, "FAIL[S1]: window C did not map/activate\n");
        xcb_destroy_window(c, wc);
        xcb_destroy_window(c, wa);
        return false;
    }
    /* Raise A above C */
    activate_window(c, scr->root, a, wa);
    if (!wait_for_stacked_above(c, scr->root, a->net_client_list_stacking, wa,
                                wc, 3000))
    {
        fprintf(stderr, "FAIL[S1]: window A did not raise above C\n");
        xcb_destroy_window(c, wc);
        xcb_destroy_window(c, wa);
        return false;
    }
    /* Now dynamically set C transient-for A -> C must re-stack above A */
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, wc, XCB_ATOM_WM_TRANSIENT_FOR,
                        XCB_ATOM_WINDOW, 32, 1, &wa);
    xcb_flush(c);
    if (!wait_for_stacked_above(c, scr->root, a->net_client_list_stacking, wc,
                                wa, 3000))
    {
        fprintf(stderr,
                "FAIL[S1]: dynamic WM_TRANSIENT_FOR did not restack C above "
                "A\n");
        xcb_destroy_window(c, wc);
        xcb_destroy_window(c, wa);
        return false;
    }

    xcb_destroy_window(c, wc);
    xcb_destroy_window(c, wa);
    xcb_flush(c);
    usleep(40000);
    printf("  [PASS] S1: closed-transient fallback, modal enforcement, & "
           "dynamic WM_TRANSIENT_FOR\n");
    return true;
}

/* S2: Maximize / Fullscreen / Restore round-trips & fullscreen transient */
static bool test_maximize_fullscreen_restore(xcb_connection_t *c,
                                             xcb_screen_t *scr, const Atoms *a)
{
    xcb_window_t win = create_win(c, scr, 180, 140, 300, 200, false);
    uint32_t hints[18] = {0};
    hints[0] = HINT_P_POSITION;
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, win, XCB_ATOM_WM_NORMAL_HINTS,
                        XCB_ATOM_WM_SIZE_HINTS, 32, 18, hints);
    xcb_map_window(c, win);
    xcb_flush(c);

    if (!wait_for_active(c, scr->root, a->net_active_window, win, 3000)) {
        fprintf(stderr, "FAIL[S2]: window did not map/activate\n");
        xcb_destroy_window(c, win);
        return false;
    }

    int16_t x0 = 0, y0 = 0;
    uint16_t w0 = 0, h0 = 0;
    get_root_geom(c, scr->root, win, &x0, &y0, &w0, &h0);

    /* Maximize */
    uint32_t max_add[5] = {NET_WM_STATE_ADD, a->net_wm_state_max_vert,
                           a->net_wm_state_max_horz, 1, 0};
    send_root_msg(c, scr->root, win, a->net_wm_state, max_add);

    int16_t mx = 0, my = 0;
    uint16_t mw = 0, mh = 0;
    bool maxed = false;
    uint64_t deadline = now_ms() + 3000;
    while (now_ms() < deadline) {
        if (has_atom_in_prop(c, win, a->net_wm_state,
                             a->net_wm_state_max_horz) &&
            has_atom_in_prop(c, win, a->net_wm_state,
                             a->net_wm_state_max_vert) &&
            get_root_geom(c, scr->root, win, &mx, &my, &mw, &mh) && mw > w0 &&
            mh > h0)
        {
            maxed = true;
            break;
        }
        usleep(15000);
    }
    if (!maxed) {
        fprintf(stderr, "FAIL[S2]: window did not maximize\n");
        xcb_destroy_window(c, win);
        return false;
    }

    /* Fullscreen on top of maximized */
    uint32_t fs_add[5] = {NET_WM_STATE_ADD, a->net_wm_state_fullscreen, 0, 1,
                          0};
    send_root_msg(c, scr->root, win, a->net_wm_state, fs_add);

    int16_t fx = 0, fy = 0;
    uint16_t fw = 0, fh = 0;
    bool is_fs = false;
    deadline = now_ms() + 3000;
    while (now_ms() < deadline) {
        if (has_atom_in_prop(c, win, a->net_wm_state,
                             a->net_wm_state_fullscreen) &&
            get_root_geom(c, scr->root, win, &fx, &fy, &fw, &fh) && fx == 0 &&
            fy == 0 && fw == scr->width_in_pixels &&
            fh == scr->height_in_pixels)
        {
            is_fs = true;
            break;
        }
        usleep(15000);
    }
    if (!is_fs) {
        fprintf(stderr,
                "FAIL[S2]: window did not enter fullscreen (%d,%d %ux%u)\n", fx,
                fy, fw, fh);
        xcb_destroy_window(c, win);
        return false;
    }

    /* Transient dialog of fullscreen window must stack above it */
    xcb_window_t dlg = create_win(c, scr, 300, 200, 220, 140, false);
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, dlg,
                        XCB_ATOM_WM_TRANSIENT_FOR, XCB_ATOM_WINDOW, 32, 1,
                        &win);
    xcb_map_window(c, dlg);
    xcb_flush(c);
    if (!wait_for_stacked_above(c, scr->root, a->net_client_list_stacking, dlg,
                                win, 3000))
    {
        fprintf(stderr,
                "FAIL[S2]: transient dialog not stacked above fullscreen "
                "parent\n");
        xcb_destroy_window(c, dlg);
        xcb_destroy_window(c, win);
        return false;
    }
    xcb_destroy_window(c, dlg);
    xcb_flush(c);

    /* Un-fullscreen -> must still be maximized */
    uint32_t fs_rem[5] = {NET_WM_STATE_REMOVE, a->net_wm_state_fullscreen, 0, 1,
                          0};
    send_root_msg(c, scr->root, win, a->net_wm_state, fs_rem);

    bool still_max = false;
    deadline = now_ms() + 3000;
    while (now_ms() < deadline) {
        if (!has_atom_in_prop(c, win, a->net_wm_state,
                              a->net_wm_state_fullscreen) &&
            has_atom_in_prop(c, win, a->net_wm_state,
                             a->net_wm_state_max_horz) &&
            has_atom_in_prop(c, win, a->net_wm_state,
                             a->net_wm_state_max_vert))
        {
            still_max = true;
            break;
        }
        usleep(15000);
    }
    if (!still_max) {
        fprintf(stderr,
                "FAIL[S2]: un-fullscreening lost maximized state\n");
        xcb_destroy_window(c, win);
        return false;
    }

    /* Unmaximize -> must restore exact original (x0, y0, w0, h0) */
    uint32_t max_rem[5] = {NET_WM_STATE_REMOVE, a->net_wm_state_max_vert,
                           a->net_wm_state_max_horz, 1, 0};
    send_root_msg(c, scr->root, win, a->net_wm_state, max_rem);

    int16_t rx = 0, ry = 0;
    uint16_t rw = 0, rh = 0;
    bool restored = false;
    deadline = now_ms() + 3000;
    while (now_ms() < deadline) {
        if (!has_atom_in_prop(c, win, a->net_wm_state,
                              a->net_wm_state_max_horz) &&
            !has_atom_in_prop(c, win, a->net_wm_state,
                              a->net_wm_state_max_vert) &&
            get_root_geom(c, scr->root, win, &rx, &ry, &rw, &rh) && rx == x0 &&
            ry == y0 && rw == w0 && rh == h0)
        {
            restored = true;
            break;
        }
        usleep(15000);
    }

    xcb_destroy_window(c, win);
    xcb_flush(c);
    usleep(40000);

    if (!restored) {
        fprintf(stderr,
                "FAIL[S2]: geometry drifted after max->fs->unfs->unmax "
                "(expected %d,%d %ux%u, got %d,%d %ux%u)\n",
                x0, y0, w0, h0, rx, ry, rw, rh);
        return false;
    }

    printf("  [PASS] S2: max->fullscreen->unfullscreen->unmax geometry "
           "round-trip & fullscreen transient\n");
    return true;
}

/* S3: Minimize focus fallback, desktop switching, and sticky windows */
static bool test_minimize_and_desktops(xcb_connection_t *c, xcb_screen_t *scr,
                                       const Atoms *a)
{
    uint32_t ndesks = 1;
    get_cardinal(c, scr->root, a->net_number_of_desktops, &ndesks);
    if (ndesks < 2) {
        fprintf(stderr, "FAIL[S3]: expected >= 2 desktops (got %u)\n", ndesks);
        return false;
    }

    xcb_window_t w1 = create_win(c, scr, 100, 100, 220, 160, false);
    xcb_map_window(c, w1);
    xcb_flush(c);
    if (!wait_for_active(c, scr->root, a->net_active_window, w1, 3000)) {
        fprintf(stderr, "FAIL[S3]: W1 did not activate\n");
        xcb_destroy_window(c, w1);
        return false;
    }

    xcb_window_t w2 = create_win(c, scr, 360, 100, 220, 160, false);
    xcb_map_window(c, w2);
    xcb_flush(c);
    if (!wait_for_active(c, scr->root, a->net_active_window, w2, 3000)) {
        fprintf(stderr, "FAIL[S3]: W2 did not activate\n");
        xcb_destroy_window(c, w2);
        xcb_destroy_window(c, w1);
        return false;
    }

    /* Minimize W2 -> focus must fall back to W1 */
    uint32_t icon_msg[5] = {STATE_ICONIC, 0, 0, 0, 0};
    send_root_msg(c, scr->root, w2, a->wm_change_state, icon_msg);

    if (!wait_for_wm_state(c, w2, a->wm_state, STATE_ICONIC, 3000) ||
        !wait_for_active(c, scr->root, a->net_active_window, w1, 3000))
    {
        fprintf(stderr,
                "FAIL[S3]: minimizing W2 did not transfer focus to W1\n");
        xcb_destroy_window(c, w2);
        xcb_destroy_window(c, w1);
        return false;
    }
    xcb_destroy_window(c, w2);
    xcb_flush(c);

    /* Sticky window S on all desktops (0xFFFFFFFF) */
    xcb_window_t ws = create_win(c, scr, 620, 100, 180, 140, false);
    uint32_t all_desks = 0xFFFFFFFFu;
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, ws, a->net_wm_desktop,
                        XCB_ATOM_CARDINAL, 32, 1, &all_desks);
    xcb_map_window(c, ws);
    xcb_flush(c);
    if (!wait_for_wm_state(c, ws, a->wm_state, STATE_NORMAL, 3000)) {
        fprintf(stderr, "FAIL[S3]: sticky window S did not map\n");
        xcb_destroy_window(c, ws);
        xcb_destroy_window(c, w1);
        return false;
    }

    /* Make W1 active on desktop 0, then switch to desktop 1 */
    activate_window(c, scr->root, a, w1);
    if (!wait_for_active(c, scr->root, a->net_active_window, w1, 3000)) {
        fprintf(stderr, "FAIL[S3]: W1 did not re-activate on desktop 0\n");
        xcb_destroy_window(c, ws);
        xcb_destroy_window(c, w1);
        return false;
    }

    uint32_t sw1[5] = {1, XCB_CURRENT_TIME, 0, 0, 0};
    send_root_msg(c, scr->root, scr->root, a->net_current_desktop, sw1);

    bool on_d1 = false;
    uint64_t deadline = now_ms() + 3000;
    while (now_ms() < deadline) {
        uint32_t cur = 0;
        if (get_cardinal(c, scr->root, a->net_current_desktop, &cur) &&
            cur == 1)
        {
            on_d1 = true;
            break;
        }
        usleep(15000);
    }
    if (!on_d1) {
        fprintf(stderr, "FAIL[S3]: failed to switch to desktop 1\n");
        xcb_destroy_window(c, ws);
        xcb_destroy_window(c, w1);
        return false;
    }

    /* Sticky window S must remain in NormalState on desktop 1 */
    uint32_t s_state = 0;
    if (!get_wm_state(c, ws, a->wm_state, &s_state) || s_state != STATE_NORMAL)
    {
        fprintf(stderr,
                "FAIL[S3]: sticky window S did not stay NormalState on "
                "desktop 1\n");
        xcb_destroy_window(c, ws);
        xcb_destroy_window(c, w1);
        return false;
    }

    /* Map W3 on desktop 1 */
    xcb_window_t w3 = create_win(c, scr, 140, 140, 220, 160, false);
    xcb_map_window(c, w3);
    xcb_flush(c);
    if (!wait_for_active(c, scr->root, a->net_active_window, w3, 3000)) {
        fprintf(stderr, "FAIL[S3]: W3 did not activate on desktop 1\n");
        xcb_destroy_window(c, w3);
        xcb_destroy_window(c, ws);
        xcb_destroy_window(c, w1);
        return false;
    }

    /* Switch back to desktop 0 -> focus must restore to W1 (not W3) */
    uint32_t sw0[5] = {0, XCB_CURRENT_TIME, 0, 0, 0};
    send_root_msg(c, scr->root, scr->root, a->net_current_desktop, sw0);
    if (!wait_for_active(c, scr->root, a->net_active_window, w1, 3000)) {
        fprintf(stderr,
                "FAIL[S3]: switching back to desktop 0 did not restore focus "
                "to W1 (active=0x%x, W1=0x%x, W3=0x%x)\n",
                get_active_window(c, scr->root, a->net_active_window), w1, w3);
        xcb_destroy_window(c, w3);
        xcb_destroy_window(c, ws);
        xcb_destroy_window(c, w1);
        return false;
    }

    xcb_destroy_window(c, w3);
    xcb_destroy_window(c, ws);
    xcb_destroy_window(c, w1);
    xcb_flush(c);
    usleep(40000);
    printf("  [PASS] S3: minimize focus fallback, desktop switching, & sticky "
           "windows\n");
    return true;
}

/* S4: Override-redirect & initial_state=IconicState non-interference */
static bool test_override_and_map_iconic(xcb_connection_t *c, xcb_screen_t *scr,
                                         const Atoms *a)
{
    xcb_window_t w1 = create_win(c, scr, 120, 120, 240, 160, false);
    xcb_map_window(c, w1);
    xcb_flush(c);
    if (!wait_for_active(c, scr->root, a->net_active_window, w1, 3000)) {
        fprintf(stderr, "FAIL[S4]: W1 did not activate\n");
        xcb_destroy_window(c, w1);
        return false;
    }

    /* Override-redirect popup must not be reparented or steal active focus */
    xcb_window_t ovr = create_win(c, scr, 200, 200, 120, 80, true);
    xcb_map_window(c, ovr);
    xcb_flush(c);
    usleep(120000);

    if (get_parent(c, ovr) != scr->root) {
        fprintf(stderr, "FAIL[S4]: override-redirect window was reparented\n");
        xcb_destroy_window(c, ovr);
        xcb_destroy_window(c, w1);
        return false;
    }
    if (get_active_window(c, scr->root, a->net_active_window) != w1) {
        fprintf(stderr,
                "FAIL[S4]: override-redirect window stole _NET_ACTIVE_WINDOW\n");
        xcb_destroy_window(c, ovr);
        xcb_destroy_window(c, w1);
        return false;
    }
    xcb_destroy_window(c, ovr);
    xcb_flush(c);
    usleep(60000);
    if (get_active_window(c, scr->root, a->net_active_window) != w1) {
        fprintf(stderr,
                "FAIL[S4]: destroying override-redirect broke active focus\n");
        xcb_destroy_window(c, w1);
        return false;
    }

    /* Map window with initial_state = IconicState: starts iconic, no focus steal */
    xcb_window_t wi = create_win(c, scr, 400, 120, 200, 140, false);
    uint32_t wmh[9] = {0};
    wmh[0] = WMH_STATE | WMH_INPUT;
    wmh[1] = 1;
    wmh[2] = STATE_ICONIC;
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, wi, XCB_ATOM_WM_HINTS,
                        XCB_ATOM_WM_HINTS, 32, 9, wmh);
    xcb_map_window(c, wi);
    xcb_flush(c);

    if (!wait_for_wm_state(c, wi, a->wm_state, STATE_ICONIC, 3000)) {
        fprintf(stderr,
                "FAIL[S4]: initial_state=IconicState window did not start "
                "iconic\n");
        xcb_destroy_window(c, wi);
        xcb_destroy_window(c, w1);
        return false;
    }
    if (get_active_window(c, scr->root, a->net_active_window) != w1) {
        fprintf(stderr,
                "FAIL[S4]: map-iconic window stole _NET_ACTIVE_WINDOW from "
                "W1\n");
        xcb_destroy_window(c, wi);
        xcb_destroy_window(c, w1);
        return false;
    }

    xcb_destroy_window(c, wi);
    xcb_destroy_window(c, w1);
    xcb_flush(c);
    usleep(40000);
    printf("  [PASS] S4: override-redirect & initial_state=IconicState "
           "invariants\n");
    return true;
}

/* S5: Focus fallback to Globally Active window when active window closes */
static bool test_globally_active_fallback(xcb_connection_t *c,
                                          xcb_screen_t *scr, const Atoms *a)
{
    xcb_window_t gwin = create_win(c, scr, 100, 100, 220, 160, false);
    uint32_t gwmh[9] = {0};
    gwmh[0] = WMH_INPUT;
    gwmh[1] = 0; /* InputHint = False */
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, gwin, XCB_ATOM_WM_HINTS,
                        XCB_ATOM_WM_HINTS, 32, 9, gwmh);
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, gwin, a->wm_protocols,
                        XCB_ATOM_ATOM, 32, 1, &a->wm_take_focus);
    xcb_map_window(c, gwin);
    xcb_flush(c);

    if (!wait_for_wm_state(c, gwin, a->wm_state, STATE_NORMAL, 3000)) {
        fprintf(stderr, "FAIL[S5]: globally-active window did not map\n");
        xcb_destroy_window(c, gwin);
        return false;
    }

    xcb_window_t nwin = create_win(c, scr, 360, 100, 220, 160, false);
    xcb_map_window(c, nwin);
    xcb_flush(c);
    if (!wait_for_active(c, scr->root, a->net_active_window, nwin, 3000)) {
        fprintf(stderr, "FAIL[S5]: normal window N did not activate\n");
        xcb_destroy_window(c, nwin);
        xcb_destroy_window(c, gwin);
        return false;
    }

    drain_events(c);
    xcb_destroy_window(c, nwin);
    xcb_flush(c);

    bool got_take_focus = false;
    uint64_t deadline = now_ms() + 3000;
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
    xcb_get_input_focus_reply_t *fr =
        xcb_get_input_focus_reply(c, fck, nullptr);
    xcb_window_t focused = fr ? fr->focus : XCB_WINDOW_NONE;
    free(fr);

    xcb_destroy_window(c, gwin);
    xcb_flush(c);

    if (!got_take_focus) {
        fprintf(stderr,
                "FAIL[S5]: globally-active window G did not receive "
                "WM_TAKE_FOCUS on fallback\n");
        return false;
    }
    if (focused == gwin) {
        fprintf(stderr,
                "FAIL[S5]: WM forcibly set X input focus onto InputHint=False "
                "window G on fallback\n");
        return false;
    }

    printf("  [PASS] S5: focus fallback to Globally Active (WM_TAKE_FOCUS) "
           "window\n");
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
        .wm_state = intern_atom(c, "WM_STATE"),
        .wm_change_state = intern_atom(c, "WM_CHANGE_STATE"),
        .wm_protocols = intern_atom(c, "WM_PROTOCOLS"),
        .wm_take_focus = intern_atom(c, "WM_TAKE_FOCUS"),
        .net_wm_state = intern_atom(c, "_NET_WM_STATE"),
        .net_wm_state_modal = intern_atom(c, "_NET_WM_STATE_MODAL"),
        .net_wm_state_max_vert = intern_atom(c, "_NET_WM_STATE_MAXIMIZED_VERT"),
        .net_wm_state_max_horz = intern_atom(c, "_NET_WM_STATE_MAXIMIZED_HORZ"),
        .net_wm_state_fullscreen = intern_atom(c, "_NET_WM_STATE_FULLSCREEN"),
        .net_active_window = intern_atom(c, "_NET_ACTIVE_WINDOW"),
        .net_client_list_stacking = intern_atom(c, "_NET_CLIENT_LIST_STACKING"),
        .net_current_desktop = intern_atom(c, "_NET_CURRENT_DESKTOP"),
        .net_number_of_desktops = intern_atom(c, "_NET_NUMBER_OF_DESKTOPS"),
        .net_wm_desktop = intern_atom(c, "_NET_WM_DESKTOP"),
    };

    int rc = 1;
    if (!wait_for_wm(c, scr->root, &a, 5000)) {
        fprintf(stderr, "FAIL: Openbox did not become ready\n");
        goto cleanup;
    }

    if (!test_transients_and_modals(c, scr, &a))
        goto cleanup;
    if (!test_maximize_fullscreen_restore(c, scr, &a))
        goto cleanup;
    if (!test_minimize_and_desktops(c, scr, &a))
        goto cleanup;
    if (!test_override_and_map_iconic(c, scr, &a))
        goto cleanup;
    if (!test_globally_active_fallback(c, scr, &a))
        goto cleanup;

    printf("PASS: stacking_focus (all 5 scenarios passed)\n");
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
