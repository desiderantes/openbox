/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   obt/xqueue.h for the Openbox window manager
   Copyright (c) 2010        Dana Jansens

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

#ifndef __obt_xqueue_h
#define __obt_xqueue_h

#include <glib.h>
#include <X11/Xlib.h>
#include "obt/version.h"

G_BEGIN_DECLS

typedef struct _ObtXQueueWindowType {
    Window window;
    int type;
} ObtXQueueWindowType;

typedef struct _ObtXQueueWindowMessage {
    Window window;
    Atom message;
} ObtXQueueWindowMessage;

typedef bool (*ObtXQueueMatchFunc)(XEvent *e, gpointer data);

/*! Returns TRUE if the event matches the window pointed to by @data */
[[gnu::visibility("default")]] bool obt_xqueue_match_window(XEvent *e, gpointer data);

/*! Returns TRUE if the event matches the type contained in the value of @data */
[[gnu::visibility("default")]] bool obt_xqueue_match_type(XEvent *e, gpointer data);

/*! Returns TRUE if the event matches the type and window in the
  ObtXQueueWindowType pointed to by @data */
[[gnu::visibility("default")]] bool obt_xqueue_match_window_type(XEvent *e, gpointer data);

/*! Returns TRUE if a ClientMessage event matches the message and window in the
  ObtXQueueWindowMessage pointed to by @data */
[[gnu::visibility("default")]] bool obt_xqueue_match_window_message(XEvent *e, gpointer data);

/*! Returns TRUE and passes the next event in the queue and removes it from
  the queue.  On error, returns FALSE */
[[gnu::visibility("default")]] bool obt_xqueue_next(XEvent *event_return);

/*! Returns TRUE and passes the next event in the local queue and removes it
  from the queue.  If no event is in the local queue, it returns FALSE. */
[[gnu::visibility("default")]] bool obt_xqueue_next_local(XEvent *event_return);

/*! Returns TRUE if there is anything in the local event queue, and FALSE
  otherwise. */
[[gnu::visibility("default")]] bool obt_xqueue_pending_local(void);

/*! Returns TRUE and passes the next event in the queue, or FALSE if there
  is an error */
[[gnu::visibility("default")]] bool obt_xqueue_peek(XEvent *event_return);

/*! Returns TRUE and passes the next event in the queue, if there is one,
  and returns FALSE otherwise. */
[[gnu::visibility("default")]] bool obt_xqueue_peek_local(XEvent *event_return);

/*! Returns TRUE if ObtXQueueMatchFunc returns TRUE for some event in the
  current event queue or in the stream of events from the server,
  and passes the matching event without removing it from the queue.
  This blocks until an event is found or an error occurs. */
[[gnu::visibility("default")]] bool obt_xqueue_exists(ObtXQueueMatchFunc match, gpointer data);

/*! Returns TRUE if ObtXQueueMatchFunc returns TRUE for some event in the
  current event queue, and passes the matching event without removing it
  from the queue. */
[[gnu::visibility("default")]] bool obt_xqueue_exists_local(ObtXQueueMatchFunc match, gpointer data);

/*! Returns TRUE if ObtXQueueMatchFunc returns TRUE for some event in the
  current event queue, and passes the matching event while removing it
  from the queue. */
[[gnu::visibility("default")]] bool obt_xqueue_remove_local(XEvent *event_return,
                                         ObtXQueueMatchFunc match, gpointer data);

/*! Free any cookie data associated with a GenericEvent removed from the queue. */
[[gnu::visibility("default")]] void obt_xqueue_free_event(XEvent *e);

typedef void (*ObtXQueueFunc)(const XEvent *ev, gpointer data);

/*! Begin listening for X events in the default GMainContext, and feed them
  to the registered callback functions, added with obt_xqueue_add_callback(). */
[[gnu::visibility("default")]] void obt_xqueue_listen(void);

[[gnu::visibility("default")]] void obt_xqueue_add_callback(ObtXQueueFunc f, gpointer data);
[[gnu::visibility("default")]] void obt_xqueue_remove_callback(ObtXQueueFunc f, gpointer data);

G_END_DECLS

#endif
