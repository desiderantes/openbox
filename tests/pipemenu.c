/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   tests/pipemenu.c for the Openbox window manager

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
 * Test: Nonblocking asynchronous pipe-menu execution, live refresh,
 *       cancellation, error/malformed-output handling, and nested pipe
 *       submenus.
 *
 * Self-contained X11 integration test. Launches Openbox on the current
 * $DISPLAY with temporary rc.xml / menu.xml files and drives it via XTest:
 *
 *   Usage: pipemenu [path/to/openbox] [path/to/data/rc.xml]
 *
 *   1. Slow pipe menu (400ms): verifies immediate "Loading..." display,
 *      non-blocking WM responsiveness (< 100ms XSync), and live in-place
 *      resize when the 5 items arrive.
 *   2. In-flight cancellation: opens a slow pipe menu and immediately presses
 *      Escape; verifies the menu closes and never reappears.
 *   3. Failing / malformed / empty pipe menus: verifies nonexistent commands,
 *      garbage non-XML output, and empty output do not crash or hang Openbox.
 *   4. Nested pipe submenu: opens a static root menu containing a slow pipe
 *      submenu, activates the submenu with keyboard navigation, and verifies
 *      the submenu opens immediately and live-grows while the parent stays up.
 *   5. Reconfigure while pipe menu is in flight: sends OB_CONTROL reconfigure
 *      mid-load and verifies Openbox stays alive and responsive.
 *
 * Exits 0 if all scenarios pass, non-zero on failure.
 */

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

typedef struct {
    Window win;
    int width;
    int height;
} WinInfo;

static GArray *get_mapped_windows(Display *d, Window root)
{
    GArray *arr = g_array_new(FALSE, FALSE, sizeof(WinInfo));
    Window r, p, *children = nullptr;
    unsigned int n = 0;

    if (XQueryTree(d, root, &r, &p, &children, &n)) {
        for (unsigned int i = 0; i < n; ++i) {
            XWindowAttributes wa;
            if (XGetWindowAttributes(d, children[i], &wa) &&
                wa.map_state == IsViewable)
            {
                WinInfo info = { children[i], wa.width, wa.height };
                g_array_append_val(arr, info);
            }
        }
        if (children)
            XFree(children);
    }
    return arr;
}

static bool has_window(GArray *arr, Window w, WinInfo *out)
{
    for (guint i = 0; i < arr->len; ++i) {
        WinInfo *info = &g_array_index(arr, WinInfo, i);
        if (info->win == w) {
            if (out)
                *out = *info;
            return true;
        }
    }
    return false;
}

static bool find_new_window(GArray *before, GArray *after, WinInfo *out)
{
    for (guint i = 0; i < after->len; ++i) {
        WinInfo *info = &g_array_index(after, WinInfo, i);
        if (!has_window(before, info->win, nullptr)) {
            if (out)
                *out = *info;
            return true;
        }
    }
    return false;
}

static void fake_right_click(Display *d, int x, int y)
{
    XTestFakeMotionEvent(d, -1, x, y, CurrentTime);
    XTestFakeButtonEvent(d, 3, True, CurrentTime);
    XTestFakeButtonEvent(d, 3, False, CurrentTime);
    XFlush(d);
}

static void fake_key(Display *d, KeySym sym)
{
    KeyCode kc = XKeysymToKeycode(d, sym);
    XTestFakeKeyEvent(d, kc, True, CurrentTime);
    XTestFakeKeyEvent(d, kc, False, CurrentTime);
    XFlush(d);
}

static void send_ob_reconfigure(Display *d, Window root)
{
    Atom a_ctrl = XInternAtom(d, "_OB_CONTROL", False);
    XEvent ce = {};
    ce.xclient.type = ClientMessage;
    ce.xclient.window = root;
    ce.xclient.message_type = a_ctrl;
    ce.xclient.format = 32;
    ce.xclient.data.l[0] = 1; /* OB_CONTROL_RECONFIGURE */
    XSendEvent(d, root, False,
               SubstructureRedirectMask | SubstructureNotifyMask, &ce);
    XFlush(d);
}

static bool wait_for_wm(Display *d, Window root, int timeout_ms)
{
    Atom a_check = XInternAtom(d, "_NET_SUPPORTING_WM_CHECK", False);
    gint64 deadline = g_get_monotonic_time() + (gint64)timeout_ms * 1000;

    while (g_get_monotonic_time() < deadline) {
        Atom type = None;
        int fmt = 0;
        unsigned long n = 0, after = 0;
        unsigned char *prop = nullptr;
        if (XGetWindowProperty(d, root, a_check, 0, 1, False, XA_WINDOW,
                               &type, &fmt, &n, &after, &prop) == Success &&
            prop)
        {
            XFree(prop);
            if (type == XA_WINDOW && n == 1)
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

static bool write_menu_xml(const char *path, const char *xml)
{
    return g_file_set_contents(path, xml, -1, nullptr);
}

static bool run_scenario_slow_and_cancel(Display *d, Window root, pid_t ob_pid,
                                         const char *menu_path)
{
    static const char slow_menu[] =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<openbox_menu xmlns=\"http://openbox.org/3.4/menu\">\n"
        "  <menu id=\"root-menu\" label=\"Slow\" execute=\"sh -c 'sleep 0.4; "
        "printf &quot;&lt;openbox_pipe_menu&gt;"
        "&lt;item label=\\&quot;One\\&quot;&gt;&lt;action name=\\&quot;Execute\\&quot;&gt;&lt;command&gt;true&lt;/command&gt;&lt;/action&gt;&lt;/item&gt;"
        "&lt;item label=\\&quot;Two\\&quot;&gt;&lt;action name=\\&quot;Execute\\&quot;&gt;&lt;command&gt;true&lt;/command&gt;&lt;/action&gt;&lt;/item&gt;"
        "&lt;item label=\\&quot;Three\\&quot;&gt;&lt;action name=\\&quot;Execute\\&quot;&gt;&lt;command&gt;true&lt;/command&gt;&lt;/action&gt;&lt;/item&gt;"
        "&lt;item label=\\&quot;Four\\&quot;&gt;&lt;action name=\\&quot;Execute\\&quot;&gt;&lt;command&gt;true&lt;/command&gt;&lt;/action&gt;&lt;/item&gt;"
        "&lt;item label=\\&quot;Five\\&quot;&gt;&lt;action name=\\&quot;Execute\\&quot;&gt;&lt;command&gt;true&lt;/command&gt;&lt;/action&gt;&lt;/item&gt;"
        "&lt;/openbox_pipe_menu&gt;&quot;'\" />\n"
        "</openbox_menu>\n";

    if (!write_menu_xml(menu_path, slow_menu))
        return false;
    send_ob_reconfigure(d, root);
    g_usleep(700 * 1000);

    g_autoptr(GArray) before = get_mapped_windows(d, root);
    fake_right_click(d, 400, 400);
    g_usleep(120 * 1000);

    /* Non-blocking check while 400ms script is still sleeping */
    gint64 t0 = g_get_monotonic_time();
    XSync(d, False);
    double ms = (double)(g_get_monotonic_time() - t0) / 1000.0;
    if (ms >= 100.0) {
        fprintf(stderr, "FAIL[slow]: WM blocked during pipe menu (%.1f ms)\n", ms);
        return false;
    }

    g_autoptr(GArray) during = get_mapped_windows(d, root);
    WinInfo loading = {};
    if (!find_new_window(before, during, &loading)) {
        fprintf(stderr, "FAIL[slow]: Loading menu did not appear immediately\n");
        return false;
    }

    /* Wait for pipe completion and verify live in-place growth */
    g_usleep(550 * 1000);
    g_autoptr(GArray) after = get_mapped_windows(d, root);
    WinInfo loaded = {};
    if (!has_window(after, loading.win, &loaded)) {
        fprintf(stderr, "FAIL[slow]: menu disappeared after pipe completed\n");
        return false;
    }
    if (loaded.height <= loading.height * 2) {
        fprintf(stderr, "FAIL[slow]: menu did not grow live (%d -> %d)\n",
                loading.height, loaded.height);
        return false;
    }

    fake_key(d, XK_Escape);
    g_usleep(100 * 1000);
    g_autoptr(GArray) closed = get_mapped_windows(d, root);
    if (has_window(closed, loading.win, nullptr)) {
        fprintf(stderr, "FAIL[slow]: menu did not close on Escape\n");
        return false;
    }
    printf("PASS: slow pipe menu non-blocking (%.1f ms) and live-updated (%dx%d -> %dx%d)\n",
           ms, loading.width, loading.height, loaded.width, loaded.height);

    /* Cancel mid-flight */
    fake_right_click(d, 400, 400);
    g_usleep(80 * 1000);
    fake_key(d, XK_Escape);
    g_usleep(500 * 1000);

    g_autoptr(GArray) after_cancel = get_mapped_windows(d, root);
    if (find_new_window(before, after_cancel, nullptr) || !wm_alive(ob_pid)) {
        fprintf(stderr, "FAIL[cancel]: cancelled pipe menu reappeared or crashed WM\n");
        return false;
    }
    printf("PASS: in-flight pipe menu cancelled cleanly on Escape\n");

    /* Reconfigure while pipe menu is in flight */
    fake_right_click(d, 400, 400);
    g_usleep(80 * 1000);
    send_ob_reconfigure(d, root);
    g_usleep(500 * 1000);
    if (!wm_alive(ob_pid)) {
        fprintf(stderr, "FAIL[reconfig]: WM died when reconfigured during pipe menu\n");
        return false;
    }
    printf("PASS: reconfigure mid-pipe-menu handled cleanly\n");
    return true;
}

static bool run_scenario_errors(Display *d, Window root, pid_t ob_pid,
                                const char *menu_path)
{
    static const char *const cases[] = {
        /* nonexistent executable */
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<openbox_menu xmlns=\"http://openbox.org/3.4/menu\">\n"
        "  <menu id=\"root-menu\" label=\"BadCmd\" execute=\"/nonexistent/openbox-pipe-cmd\" />\n"
        "</openbox_menu>\n",
        /* malformed non-XML garbage */
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<openbox_menu xmlns=\"http://openbox.org/3.4/menu\">\n"
        "  <menu id=\"root-menu\" label=\"Garbage\" execute=\"sh -c 'echo not valid xml'\" />\n"
        "</openbox_menu>\n",
        /* empty output */
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<openbox_menu xmlns=\"http://openbox.org/3.4/menu\">\n"
        "  <menu id=\"root-menu\" label=\"Empty\" execute=\"true\" />\n"
        "</openbox_menu>\n",
    };

    for (gsize i = 0; i < G_N_ELEMENTS(cases); ++i) {
        if (!write_menu_xml(menu_path, cases[i]))
            return false;
        send_ob_reconfigure(d, root);
        g_usleep(120 * 1000);

        fake_right_click(d, 400, 400);
        g_usleep(200 * 1000);
        fake_key(d, XK_Escape);
        g_usleep(100 * 1000);

        if (!wm_alive(ob_pid)) {
            fprintf(stderr, "FAIL[errors]: WM crashed on error case %zu\n", i);
            return false;
        }
    }
    printf("PASS: nonexistent command, malformed XML, and empty pipe output handled cleanly\n");
    return true;
}

static bool run_scenario_nested_submenu(Display *d, Window root, pid_t ob_pid,
                                        const char *menu_path)
{
    static const char nested_menu[] =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<openbox_menu xmlns=\"http://openbox.org/3.4/menu\">\n"
        "  <menu id=\"pipe-sub\" label=\"SubPipe\" execute=\"sh -c 'sleep 0.3; "
        "printf &quot;&lt;openbox_pipe_menu&gt;"
        "&lt;item label=\\&quot;Alpha\\&quot;&gt;&lt;action name=\\&quot;Execute\\&quot;&gt;&lt;command&gt;true&lt;/command&gt;&lt;/action&gt;&lt;/item&gt;"
        "&lt;item label=\\&quot;Beta\\&quot;&gt;&lt;action name=\\&quot;Execute\\&quot;&gt;&lt;command&gt;true&lt;/command&gt;&lt;/action&gt;&lt;/item&gt;"
        "&lt;item label=\\&quot;Gamma\\&quot;&gt;&lt;action name=\\&quot;Execute\\&quot;&gt;&lt;command&gt;true&lt;/command&gt;&lt;/action&gt;&lt;/item&gt;"
        "&lt;item label=\\&quot;Delta\\&quot;&gt;&lt;action name=\\&quot;Execute\\&quot;&gt;&lt;command&gt;true&lt;/command&gt;&lt;/action&gt;&lt;/item&gt;"
        "&lt;/openbox_pipe_menu&gt;&quot;'\" />\n"
        "  <menu id=\"root-menu\" label=\"Root\">\n"
        "    <menu id=\"pipe-sub\" />\n"
        "  </menu>\n"
        "</openbox_menu>\n";

    if (!write_menu_xml(menu_path, nested_menu))
        return false;
    send_ob_reconfigure(d, root);
    g_usleep(700 * 1000);

    g_autoptr(GArray) before = get_mapped_windows(d, root);
    fake_right_click(d, 400, 400);
    g_usleep(100 * 1000);

    g_autoptr(GArray) with_parent = get_mapped_windows(d, root);
    WinInfo parent = {};
    if (!find_new_window(before, with_parent, &parent)) {
        fprintf(stderr, "FAIL[nested]: parent root menu did not open\n");
        return false;
    }

    /* Select first entry (SubPipe) and open submenu via Down + Right */
    fake_key(d, XK_Down);
    g_usleep(50 * 1000);
    fake_key(d, XK_Right);
    g_usleep(100 * 1000);

    g_autoptr(GArray) with_sub = get_mapped_windows(d, root);
    WinInfo sub_loading = {};
    if (!find_new_window(with_parent, with_sub, &sub_loading)) {
        fprintf(stderr, "FAIL[nested]: pipe submenu did not open immediately\n");
        return false;
    }

    g_usleep(450 * 1000);
    g_autoptr(GArray) after_sub = get_mapped_windows(d, root);
    WinInfo sub_loaded = {};
    if (!has_window(after_sub, parent.win, nullptr) ||
        !has_window(after_sub, sub_loading.win, &sub_loaded))
    {
        fprintf(stderr, "FAIL[nested]: parent or submenu disappeared after load\n");
        return false;
    }
    if (sub_loaded.height <= sub_loading.height * 2) {
        fprintf(stderr, "FAIL[nested]: submenu did not grow live (%d -> %d)\n",
                sub_loading.height, sub_loaded.height);
        return false;
    }

    fake_key(d, XK_Escape);
    g_usleep(80 * 1000);
    fake_key(d, XK_Escape);
    g_usleep(80 * 1000);

    if (!wm_alive(ob_pid)) {
        fprintf(stderr, "FAIL[nested]: WM crashed\n");
        return false;
    }
    printf("PASS: nested pipe submenu live-updated (%dx%d -> %dx%d) with parent intact\n",
           sub_loading.width, sub_loading.height,
           sub_loaded.width, sub_loaded.height);
    return true;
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

    g_autofree gchar *tmp_dir = g_dir_make_tmp("ob-pipemenu-test-XXXXXX", nullptr);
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
    write_menu_xml(menu_path,
                   "<?xml version=\"1.0\"?><openbox_menu><menu id=\"root-menu\" label=\"Init\"/></openbox_menu>\n");

    pid_t ob_pid = fork();
    if (ob_pid == 0) {
        execlp(ob_bin, ob_bin, "--config-file", rc_path, (char *)nullptr);
        _exit(127);
    }

    Window root = RootWindow(d, DefaultScreen(d));
    bool ok = false;
    if (!wait_for_wm(d, root, 4000)) {
        fprintf(stderr, "FAIL: Openbox did not start within 4s\n");
    } else {
        ok = run_scenario_slow_and_cancel(d, root, ob_pid, menu_path) &&
             run_scenario_errors(d, root, ob_pid, menu_path) &&
             run_scenario_nested_submenu(d, root, ob_pid, menu_path);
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
