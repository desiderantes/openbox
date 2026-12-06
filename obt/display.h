/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   obt/display.h for the Openbox window manager
   Copyright (c) 2007        Dana Jansens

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

#ifndef __obt_display_h
#define __obt_display_h

#include <X11/Xlib.h>
#include <X11/Xlib-xcb.h>
#include <xcb/xcb.h>
#include <glib.h>
#include "obt/version.h"

#include <X11/Xutil.h> /* shape.h uses Region which is in here */
#include <X11/XKBlib.h>
#include <X11/extensions/XInput2.h>
#include <X11/extensions/shape.h>
#include <X11/extensions/Xrandr.h>
#include <X11/extensions/sync.h>

G_BEGIN_DECLS

[[gnu::visibility("default")]] extern bool obt_display_error_occured;

[[gnu::visibility("default")]] extern bool obt_display_extension_xkb;
[[gnu::visibility("default")]] extern gint     obt_display_extension_xkb_basep;
[[gnu::visibility("default")]] extern bool obt_display_extension_xi;
[[gnu::visibility("default")]] extern gint     obt_display_extension_xi_opcode;
[[gnu::visibility("default")]] extern bool obt_display_extension_shape;
[[gnu::visibility("default")]] extern gint     obt_display_extension_shape_basep;
[[gnu::visibility("default")]] extern bool obt_display_extension_randr;
[[gnu::visibility("default")]] extern gint     obt_display_extension_randr_basep;
[[gnu::visibility("default")]] extern bool obt_display_extension_sync;
[[gnu::visibility("default")]] extern gint     obt_display_extension_sync_basep;
[[gnu::visibility("default")]] extern bool obt_display_extension_xfixes;

[[gnu::visibility("default")]] extern Display* obt_display;
[[gnu::visibility("default")]] extern xcb_connection_t* obt_xcb_conn;

/*! Open the X display.  You should call g_set_prgname() before calling this
  function for X Input Methods to work correctly. */
[[gnu::visibility("default")]] bool obt_display_open(const char *display_name);
[[gnu::visibility("default")]] void     obt_display_close(void);

[[gnu::visibility("default")]] void     obt_display_ignore_errors(bool ignore);

#define  obt_root(screen) (RootWindow(obt_display, screen))

G_END_DECLS

#endif /*__obt_display_h*/
