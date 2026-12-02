/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   grab.h for the Openbox window manager
   Copyright (c) 2003-2007   Dana Jansens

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

#ifndef __grab_h
#define __grab_h

#include "misc.h"
#include "obt/keyboard.h"

#include <glib.h>
#include <X11/Xlib.h>

void grab_startup(bool reconfig);
void grab_shutdown(bool reconfig);

ObtIC *grab_input_context(void);

bool grab_keyboard_full(bool grab);
/*! @param confine If true the pointer is confined to the screen */
bool grab_pointer_full(bool grab, bool owner_events,
                           bool confine, ObCursor cur);
gint grab_server(bool grab);

#define grab_keyboard() grab_keyboard_full(true)
#define ungrab_keyboard() grab_keyboard_full(false)
#define grab_pointer(o,c,u) grab_pointer_full(true, (o), (c), (u))
#define ungrab_pointer() grab_pointer_full(false, false, false, OB_CURSOR_NONE)

bool grab_on_keyboard(void);
bool grab_on_pointer(void);

void grab_button_full(guint button, guint state, Window win, guint mask,
                      gint pointer_mode, ObCursor cursor);
void ungrab_button(guint button, guint state, Window win);

void grab_key(guint keycode, guint state, Window win, gint keyboard_mode);

void ungrab_all_keys(Window win);

void grab_key_passive_count(int change);
void ungrab_passive_key(void);

void grab_set_pointer_device(gint deviceid);
gint grab_pointer_device(void);
void grab_xi_select_pointer_mask(Window win, glong core_mask);

#endif
