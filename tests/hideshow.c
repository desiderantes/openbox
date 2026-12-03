/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   hideshow.c for the Openbox window manager
   Copyright (c) 2007        Dana Jansens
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xcb/xcb.h>

static xcb_window_t create_test_window(xcb_connection_t *conn,
                                       const xcb_screen_t *screen,
                                       uint16_t width, uint16_t height,
                                       const char *title)
{
    xcb_window_t win = xcb_generate_id(conn);
    uint32_t values[] = { screen->white_pixel };

    xcb_create_window(conn, XCB_COPY_FROM_PARENT, win, screen->root,
                      0, 0, width, height, 0,
                      XCB_WINDOW_CLASS_INPUT_OUTPUT,
                      screen->root_visual,
                      XCB_CW_BACK_PIXEL, values);
    xcb_change_property(conn, XCB_PROP_MODE_REPLACE, win,
                        XCB_ATOM_WM_NAME, XCB_ATOM_STRING, 8,
                        (uint32_t)strlen(title), title);
    return win;
}

/*
 *  What is tested:
 *    Rapid map -> unmap -> unmap -> map sequence on a second top-level window
 *    immediately after creation (replacing the legacy PyGTK2 hideshow.py).
 *
 *  What to expect:
 *    Both white windows ("Jules", 150x320, and "Select Folder", 140x200)
 *    appear and remain mapped, decorated, and managed by Openbox rather than
 *    getting stuck unmapped or losing their frame.
 *
 *  Required:
 *    None.
 */
int main(void)
{
    xcb_connection_t *conn = xcb_connect(nullptr, nullptr);
    if (xcb_connection_has_error(conn)) {
        fprintf(stderr, "Cannot open X display\n");
        xcb_disconnect(conn);
        return 1;
    }

    const xcb_setup_t *setup = xcb_get_setup(conn);
    const xcb_screen_t *screen = xcb_setup_roots_iterator(setup).data;

    xcb_window_t main_win = create_test_window(conn, screen, 150, 320, "Jules");
    xcb_map_window(conn, main_win);

    xcb_window_t sub_win =
        create_test_window(conn, screen, 140, 200, "Select Folder");
    xcb_map_window(conn, sub_win);
    xcb_unmap_window(conn, sub_win);
    xcb_unmap_window(conn, sub_win);
    xcb_map_window(conn, sub_win);

    xcb_flush(conn);

    xcb_generic_event_t *event;
    while ((event = xcb_wait_for_event(conn)) != nullptr)
        free(event);

    xcb_disconnect(conn);
    return 0;
}
