/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   tests/xinput2.c for the Openbox window manager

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
 * Test: XInput2 pointer grabs, XIAllowEvents sync-grab replay, active
 *       XIGrabDevice drag-move, and modifier passive button grabs.
 *
 * Self-contained X11 integration test. Launches Openbox on the current
 * $DISPLAY and drives it via XTest:
 *
 *   Usage: xinput2 [path/to/openbox] [path/to/data/rc.xml]
 *
 *   1. Click-to-focus replay: clicks an unfocused client window and verifies
 *      both _NET_ACTIVE_WINDOW changes and the client receives the replayed
 *      ButtonPress (tests XIGrabButton(XIGrabModeSync) + XIReplayDevice).
 *   2. Titlebar drag-move: drags the window titlebar by (+80, +60) and
 *      verifies the new position and clean grab release.
 *   3. Alt+Left-drag move: holds Alt and drags inside the client area by
 *      (-40, +40), verifying modifier passive grabs on XIAllMasterDevices.
 *
 * Exits 0 if all scenarios pass, non-zero on failure.
 */

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

static bool wait_for_wm(Display *d, Window root, int timeout_ms)
{
    Atom supporting = XInternAtom(d, "_NET_SUPPORTING_WM_CHECK", False);
    for (int elapsed = 0; elapsed < timeout_ms; elapsed += 50) {
        Atom type;
        int format;
        unsigned long nitems, bytes_after;
        unsigned char *data = nullptr;
        if (XGetWindowProperty(d, root, supporting, 0, 1, False, XA_WINDOW,
                               &type, &format, &nitems, &bytes_after,
                               &data) == Success && data) {
            bool ok = (nitems >= 1 && *(Window *)data != None);
            XFree(data);
            if (ok)
                return true;
        }
        g_usleep(50 * 1000);
    }
    return false;
}

static bool wm_alive(pid_t pid)
{
    int status = 0;
    return waitpid(pid, &status, WNOHANG) == 0;
}

static Window get_active_window(Display *d, Window root)
{
    Atom active = XInternAtom(d, "_NET_ACTIVE_WINDOW", False);
    Atom type;
    int fmt;
    unsigned long n, after;
    unsigned char *data = nullptr;
    Window w = None;
    if (XGetWindowProperty(d, root, active, 0, 1, False, XA_WINDOW,
                           &type, &fmt, &n, &after, &data) == Success && data) {
        if (n >= 1)
            w = *(Window *)data;
        XFree(data);
    }
    return w;
}

static void get_root_pos(Display *d, Window root, Window w, int *x, int *y)
{
    Window child;
    XTranslateCoordinates(d, w, root, 0, 0, x, y, &child);
}

static bool run_scenarios(Display *d, Window root, pid_t ob_pid)
{
    int screen = DefaultScreen(d);
    Window a = XCreateSimpleWindow(d, root, 100, 100, 200, 200, 0, 0,
                                   WhitePixel(d, screen));
    Window b = XCreateSimpleWindow(d, root, 450, 100, 200, 200, 0, 0,
                                   WhitePixel(d, screen));
    XSizeHints hints_a = { .flags = USPosition, .x = 100, .y = 100 };
    XSizeHints hints_b = { .flags = USPosition, .x = 450, .y = 100 };
    XSetWMNormalHints(d, a, &hints_a);
    XSetWMNormalHints(d, b, &hints_b);
    XSelectInput(d, a, ButtonPressMask | ButtonReleaseMask | StructureNotifyMask);
    XSelectInput(d, b, ButtonPressMask | ButtonReleaseMask | StructureNotifyMask);
    XMapWindow(d, a);
    XMapWindow(d, b);
    XSync(d, False);
    g_usleep(400 * 1000);

    bool ok = false;
    int ax, ay, bx, by;
    get_root_pos(d, root, a, &ax, &ay);
    get_root_pos(d, root, b, &bx, &by);

    /* 1. Focus A first, then click inside B to verify sync-grab replay */
    XTestFakeMotionEvent(d, -1, ax + 50, ay + 50, CurrentTime);
    XTestFakeButtonEvent(d, 1, True, CurrentTime);
    XTestFakeButtonEvent(d, 1, False, CurrentTime);
    XSync(d, False);
    g_usleep(200 * 1000);
    if (get_active_window(d, root) != a) {
        fprintf(stderr, "FAIL[focus]: window A did not become active\n");
        goto cleanup;
    }

    XEvent ev;
    while (XPending(d))
        XNextEvent(d, &ev);

    XTestFakeMotionEvent(d, -1, bx + 50, by + 50, CurrentTime);
    XTestFakeButtonEvent(d, 1, True, CurrentTime);
    XTestFakeButtonEvent(d, 1, False, CurrentTime);
    XSync(d, False);
    g_usleep(250 * 1000);

    bool b_got_press = false;
    while (XPending(d)) {
        XNextEvent(d, &ev);
        if (ev.type == ButtonPress && ev.xbutton.window == b)
            b_got_press = true;
    }
    if (get_active_window(d, root) != b) {
        fprintf(stderr, "FAIL[replay]: window B did not become active\n");
        goto cleanup;
    }
    if (!b_got_press) {
        fprintf(stderr, "FAIL[replay]: window B did not receive replayed ButtonPress\n");
        goto cleanup;
    }
    printf("PASS: XI2 sync passive grab focused B and replayed ButtonPress\n");

    /* 2. Drag B by its titlebar by (+80, +60) */
    int bx0, by0;
    get_root_pos(d, root, b, &bx0, &by0);
    XTestFakeMotionEvent(d, -1, bx0 + 50, by0 - 10, CurrentTime);
    XTestFakeButtonEvent(d, 1, True, CurrentTime);
    XSync(d, False);
    g_usleep(50 * 1000);
    for (int i = 1; i <= 8; ++i) {
        XTestFakeMotionEvent(d, -1, bx0 + 50 + i * 10,
                             by0 - 10 + (i * 60) / 8, CurrentTime);
        XSync(d, False);
        g_usleep(15 * 1000);
    }
    XTestFakeButtonEvent(d, 1, False, CurrentTime);
    XSync(d, False);
    g_usleep(200 * 1000);

    int bx1, by1;
    get_root_pos(d, root, b, &bx1, &by1);
    if (bx1 - bx0 != 80 || by1 - by0 != 60) {
        fprintf(stderr, "FAIL[titlebar-drag]: moved by (%d, %d), expected (80, 60)\n",
                bx1 - bx0, by1 - by0);
        goto cleanup;
    }
    printf("PASS: XI2 titlebar drag moved B by (+80, +60) and released grab cleanly\n");

    /* 3. Alt+Left-drag inside B's client area by (-40, +40) */
    KeyCode alt = XKeysymToKeycode(d, XK_Alt_L);
    if (alt != 0) {
        XTestFakeMotionEvent(d, -1, bx1 + 60, by1 + 60, CurrentTime);
        XTestFakeKeyEvent(d, alt, True, CurrentTime);
        XTestFakeButtonEvent(d, 1, True, CurrentTime);
        XSync(d, False);
        g_usleep(50 * 1000);
        for (int i = 1; i <= 8; ++i) {
            XTestFakeMotionEvent(d, -1, bx1 + 60 - i * 5,
                                 by1 + 60 + i * 5, CurrentTime);
            XSync(d, False);
            g_usleep(15 * 1000);
        }
        XTestFakeButtonEvent(d, 1, False, CurrentTime);
        XTestFakeKeyEvent(d, alt, False, CurrentTime);
        XSync(d, False);
        g_usleep(200 * 1000);

        int bx2, by2;
        get_root_pos(d, root, b, &bx2, &by2);
        if (bx2 - bx1 != -40 || by2 - by1 != 40) {
            fprintf(stderr, "FAIL[alt-drag]: moved by (%d, %d), expected (-40, 40)\n",
                    bx2 - bx1, by2 - by1);
            goto cleanup;
        }
        printf("PASS: XI2 Alt+Left passive grab moved B by (-40, +40)\n");
    }

    if (!wm_alive(ob_pid)) {
        fprintf(stderr, "FAIL: Openbox exited unexpectedly\n");
        goto cleanup;
    }
    ok = true;

cleanup:
    XDestroyWindow(d, a);
    XDestroyWindow(d, b);
    XSync(d, False);
    return ok;
}

int main(int argc, char **argv)
{
    const char *ob_bin = (argc > 1) ? argv[1] : "openbox";
    const char *base_rc = (argc > 2) ? argv[2] : "data/rc.xml";

    Display *d = XOpenDisplay(nullptr);
    if (!d) {
        fprintf(stderr, "Cannot open X display\n");
        return 1;
    }

    int ev, err, maj, min;
    if (!XTestQueryExtension(d, &ev, &err, &maj, &min)) {
        fprintf(stderr, "XTest extension not available\n");
        XCloseDisplay(d);
        return 1;
    }

    g_autofree gchar *tmp_dir = g_dir_make_tmp("ob-xi2-test-XXXXXX", nullptr);
    g_autofree gchar *menu_path = g_build_filename(tmp_dir, "menu.xml", nullptr);
    g_autofree gchar *rc_path = g_build_filename(tmp_dir, "rc.xml", nullptr);

    g_autofree gchar *rc_contents = nullptr;
    if (!g_file_get_contents(base_rc, &rc_contents, nullptr, nullptr)) {
        fprintf(stderr, "Cannot read base rc.xml at %s\n", base_rc);
        XCloseDisplay(d);
        return 1;
    }

    g_autofree gchar *replacement =
        g_strdup_printf("<file>%s</file>", menu_path);
    g_autoptr(GString) rc_str = g_string_new(rc_contents);
    g_string_replace(rc_str, "<file>menu.xml</file>", replacement, 1);
    g_file_set_contents(rc_path, rc_str->str, -1, nullptr);
    g_file_set_contents(
        menu_path,
        "<?xml version=\"1.0\"?><openbox_menu><menu id=\"root-menu\" label=\"Test\"/></openbox_menu>\n",
        -1, nullptr);

    pid_t ob_pid = fork();
    if (ob_pid == 0) {
        execlp(ob_bin, ob_bin, "--sm-disable", "--config-file", rc_path,
               (char *)nullptr);
        _exit(127);
    }

    Window root = RootWindow(d, DefaultScreen(d));
    bool ok = false;
    if (!wait_for_wm(d, root, 4000)) {
        fprintf(stderr, "FAIL: Openbox did not start within 4s\n");
    } else {
        ok = run_scenarios(d, root, ob_pid);
    }

    kill(ob_pid, SIGTERM);
    int status = 0;
    waitpid(ob_pid, &status, 0);

    g_unlink(menu_path);
    g_unlink(rc_path);
    g_rmdir(tmp_dir);
    XCloseDisplay(d);
    return ok ? 0 : 1;
}
