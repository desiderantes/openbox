/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   event.c for the Openbox window manager
   Copyright (c) 2006        Mikael Magnusson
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

#include "event.h"
#include "debug.h"
#include "window.h"
#include "openbox.h"
#include "dock.h"
#include "actions.h"
#include "client.h"
#include "config.h"
#include "screen.h"
#include "frame.h"
#include "grab.h"
#include "menu.h"
#include "prompt.h"
#include "menuframe.h"
#include "keyboard.h"
#include "mouse.h"
#include "focus.h"
#include "focus_cycle.h"
#include "moveresize.h"
#include "group.h"
#include "stacking.h"
#include "ping.h"
#include "obt/display.h"
#include "obt/xqueue.h"
#include "obt/prop.h"
#include "obt/keyboard.h"

#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <glib.h>
#include <glib-unix.h>

#include <sys/select.h>
#include <signal.h>

#ifdef USE_SM
#include <X11/ICE/ICElib.h>
#endif

typedef struct
{
    bool ignored;
} ObEventData;

typedef struct
{
    ObClient *client;
    Time time;
    gulong serial;
} ObFocusDelayData;

typedef struct
{
    gulong start; /* inclusive */
    gulong end;   /* inclusive */
} ObSerialRange;

static void event_process(const XEvent *e, gpointer data);
static void event_handle_root(XEvent *e);
static bool event_handle_menu_input(XEvent *e);
static void event_handle_menu(ObMenuFrame *frame, XEvent *e);
static bool event_handle_prompt(ObPrompt *p, XEvent *e);
static void event_handle_dock(ObDock *s, XEvent *e);
static void event_handle_dockapp(ObDockApp *app, XEvent *e);
static void event_handle_client(ObClient *c, XEvent *e);
static bool event_handle_user_input(ObClient *client, XEvent *e);
static bool is_enter_focus_event_ignored(gulong serial);
static void event_ignore_enter_range(gulong start, gulong end);

static void focus_delay_dest(gpointer data);
static void unfocus_delay_dest(gpointer data);
static gboolean focus_delay_func(gpointer data);
static gboolean unfocus_delay_func(gpointer data);
static void focus_delay_client_dest(ObClient *client, gpointer data);

Time event_last_user_time = CurrentTime;

/*! The time of the current X event (if it had a timestamp) */
static Time event_curtime = CurrentTime;
/*! The source time that started the current X event (user-provided, so not
  to be trusted) */
static Time event_sourcetime = CurrentTime;

/*! The serial of the current X event */
static gulong event_curserial;
static bool focus_left_screen = false;
static bool waiting_for_focusin = false;
/*! A list of ObSerialRanges which are to be ignored for mouse enter events */
static GSList *ignore_serials = nullptr;
static guint focus_delay_timeout_id = 0;
static ObClient *focus_delay_timeout_client = nullptr;
static guint unfocus_delay_timeout_id = 0;
static ObClient *unfocus_delay_timeout_client = nullptr;

extern guint button;

static void event_handle_user_time(Window win, Time ev_time)
{
    guint32 t;
    if (OBT_PROP_GET32(win, NET_WM_USER_TIME, CARDINAL, &t) &&
        t && !event_time_after(t, ev_time) &&
        (!event_last_user_time || event_time_after(t, event_last_user_time)))
    {
        event_last_user_time = t;
    }
}

#ifdef USE_SM
static gboolean ice_handler(gint fd, GIOCondition cond, gpointer conn)
{
    Bool b;
    IceProcessMessages(conn, nullptr, &b);
    return G_SOURCE_CONTINUE;
}

static void ice_watch(IceConn conn, IcePointer data, Bool opening,
                      IcePointer *watch_data)
{
    static guint id = 0;

    if (opening) {
        id = g_unix_fd_add(IceConnectionNumber(conn), G_IO_IN,
                           ice_handler, conn);
    } else {
        g_clear_handle_id(&id, g_source_remove);
    }
}
#endif

typedef struct {
    gint sourceid;
    gint v_valuator;
    gdouble v_increment;
    gdouble v_last;
    bool v_has_last;
    gdouble v_accum;
    gint h_valuator;
    gdouble h_increment;
    gdouble h_last;
    bool h_has_last;
    gdouble h_accum;
} XiScrollDevice;

static GHashTable *xi_scroll_devices = nullptr;
static bool xi_touch_active = false;
static guint xi_touch_id = 0;

static void event_process_xevent(XEvent *e);

static void event_xi_refresh_scroll_devices(void)
{
    if (!obt_display_extension_xi)
        return;

    if (!xi_scroll_devices) {
        xi_scroll_devices = g_hash_table_new_full(
            g_direct_hash, g_direct_equal, nullptr, g_free);
    } else {
        g_hash_table_remove_all(xi_scroll_devices);
    }

    gint ndevices = 0;
    XIDeviceInfo *devs = XIQueryDevice(obt_display, XIAllDevices, &ndevices);
    if (!devs)
        return;

    for (gint i = 0; i < ndevices; ++i) {
        const XIDeviceInfo *d = &devs[i];
        XiScrollDevice tmp = {
            .sourceid = d->deviceid,
            .v_valuator = -1,
            .h_valuator = -1,
        };
        bool has_scroll = false;

        for (gint j = 0; j < d->num_classes; ++j) {
            if (d->classes[j]->type != XIScrollClass)
                continue;
            const XIScrollClassInfo *sc =
                (const XIScrollClassInfo *)d->classes[j];
            if (sc->increment == 0.0)
                continue;
            if (sc->scroll_type == XIScrollTypeVertical) {
                tmp.v_valuator = sc->number;
                tmp.v_increment = sc->increment;
                has_scroll = true;
            } else if (sc->scroll_type == XIScrollTypeHorizontal) {
                tmp.h_valuator = sc->number;
                tmp.h_increment = sc->increment;
                has_scroll = true;
            }
        }

        if (!has_scroll)
            continue;

        /* Seed initial valuator positions so the first motion computes a real delta */
        for (gint j = 0; j < d->num_classes; ++j) {
            if (d->classes[j]->type != XIValuatorClass)
                continue;
            const XIValuatorClassInfo *vc =
                (const XIValuatorClassInfo *)d->classes[j];
            if (vc->number == tmp.v_valuator) {
                tmp.v_last = vc->value;
                tmp.v_has_last = true;
            }
            if (vc->number == tmp.h_valuator) {
                tmp.h_last = vc->value;
                tmp.h_has_last = true;
            }
        }

        XiScrollDevice *entry = g_new(XiScrollDevice, 1);
        *entry = tmp;
        g_hash_table_insert(xi_scroll_devices, GINT_TO_POINTER(d->deviceid),
                            entry);
    }

    XIFreeDeviceInfo(devs);
}

void event_startup(bool reconfig)
{
    if (reconfig) return;

    obt_xqueue_add_callback(event_process, nullptr);

#ifdef USE_SM
    IceAddConnectionWatch(ice_watch, nullptr);
#endif

    if (obt_display_extension_xkb) {
        XkbSetDetectableAutoRepeat(obt_display, True, nullptr);
        XkbSelectEvents(obt_display, XkbUseCoreKbd,
                        XkbMapNotifyMask | XkbNewKeyboardNotifyMask,
                        XkbMapNotifyMask | XkbNewKeyboardNotifyMask);
    }

    event_xi_refresh_scroll_devices();

    client_add_destroy_notify(focus_delay_client_dest, nullptr);
}

void event_shutdown(bool reconfig)
{
    if (reconfig) return;

#ifdef USE_SM
    IceRemoveConnectionWatch(ice_watch, nullptr);
#endif

    g_clear_pointer(&xi_scroll_devices, g_hash_table_destroy);
    xi_touch_active = false;
    xi_touch_id = 0;

    client_remove_destroy_notify(focus_delay_client_dest);
}

static Window event_get_window(XEvent *e)
{
    Window window;

    /* pick a window */
    switch (e->type) {
    case SelectionClear:
        window = obt_root(ob_screen);
        break;
    case CreateNotify:
        window = e->xcreatewindow.window;
        break;
    case MapRequest:
        window = e->xmaprequest.window;
        break;
    case MapNotify:
        window = e->xmap.window;
        break;
    case UnmapNotify:
        window = e->xunmap.window;
        break;
    case DestroyNotify:
        window = e->xdestroywindow.window;
        break;
    case ConfigureRequest:
        window = e->xconfigurerequest.window;
        break;
    case ConfigureNotify:
        window = e->xconfigure.window;
        break;
    default:
        if (obt_display_extension_xkb &&
            e->type == obt_display_extension_xkb_basep)
        {
            switch (((XkbAnyEvent*)e)->xkb_type) {
            case XkbBellNotify:
                window = ((XkbBellNotifyEvent*)e)->window;
                break;
            default:
                window = None;
            }
        } else if (obt_display_extension_sync &&
                   e->type == obt_display_extension_sync_basep + XSyncAlarmNotify)
        {
            window = None;
        } else
            window = e->xany.window;
    }
    return window;
}

static inline Time event_get_timestamp(const XEvent *e)
{
    Time t = CurrentTime;

    /* grab the lasttime and hack up the state */
    switch (e->type) {
    case ButtonPress:
    case ButtonRelease:
        t = e->xbutton.time;
        break;
    case KeyPress:
        t = e->xkey.time;
        break;
    case KeyRelease:
        t = e->xkey.time;
        break;
    case MotionNotify:
        t = e->xmotion.time;
        break;
    case PropertyNotify:
        t = e->xproperty.time;
        break;
    case EnterNotify:
    case LeaveNotify:
        t = e->xcrossing.time;
        break;
    default:
        if (obt_display_extension_sync &&
            e->type == obt_display_extension_sync_basep + XSyncAlarmNotify)
        {
            t = ((const XSyncAlarmNotifyEvent*)e)->time;
        }
        /* if more event types are anticipated, get their timestamp
           explicitly */
        break;
    }

    return t;
}

static void event_set_curtime(XEvent *e)
{
    Time t = event_get_timestamp(e);

    /* watch that if we get an event earlier than the last specified user_time,
       which can happen if the clock goes backwards, we erase the last
       specified user_time */
    if (t && event_last_user_time && event_time_after(event_last_user_time, t))
        event_reset_user_time();

    event_sourcetime = CurrentTime;
    event_curtime = t;
}

static void event_hack_mods(XEvent *e)
{
    switch (e->type) {
    case ButtonPress:
    case ButtonRelease:
        e->xbutton.state = obt_keyboard_only_modmasks(e->xbutton.state);
        break;
    case KeyPress:
        break;
    case KeyRelease:
        break;
    case MotionNotify:
        e->xmotion.state = obt_keyboard_only_modmasks(e->xmotion.state);
        break;
    }
}

static bool event_match_motion_window(XEvent *e, gpointer data)
{
    Window win = *(Window *)data;
    if (e->type == MotionNotify)
        return e->xmotion.window == win;
    if (obt_display_extension_xi &&
        e->type == GenericEvent &&
        e->xcookie.extension == obt_display_extension_xi_opcode &&
        e->xcookie.evtype == XI_Motion &&
        e->xcookie.data)
    {
        const XIDeviceEvent *dev = e->xcookie.data;
        return dev->event == win;
    }
    return false;
}

static void event_compress_motion(XEvent *e)
{
    if (e->type != MotionNotify) return;

    XEvent ce;
    Window win = e->xmotion.window;

    while (obt_xqueue_remove_local(&ce, event_match_motion_window, &win)) {
        if (ce.type == MotionNotify) {
            e->xmotion.x = ce.xmotion.x;
            e->xmotion.y = ce.xmotion.y;
            e->xmotion.x_root = ce.xmotion.x_root;
            e->xmotion.y_root = ce.xmotion.y_root;
        } else if (ce.type == GenericEvent && ce.xcookie.data) {
            const XIDeviceEvent *dev = ce.xcookie.data;
            e->xmotion.x = (gint)dev->event_x;
            e->xmotion.y = (gint)dev->event_y;
            e->xmotion.x_root = (gint)dev->root_x;
            e->xmotion.y_root = (gint)dev->root_y;
            obt_xqueue_free_event(&ce);
        }
    }
}

static bool wanted_focusevent(XEvent *e, bool in_client_only)
{
    gint mode = e->xfocus.mode;
    gint detail = e->xfocus.detail;
    Window win = e->xany.window;

    if (e->type == FocusIn) {
        /* These are ones we never want.. */

        /* This means focus was given by a keyboard/mouse grab. */
        if (mode == NotifyGrab)
            return false;
        /* This means focus was given back from a keyboard/mouse grab. */
        if (mode == NotifyUngrab)
            return false;

        /* These are the ones we want.. */

        if (win == obt_root(ob_screen)) {
            /* If looking for a focus in on a client, then always return
               FALSE for focus in's to the root window */
            if (in_client_only)
                return false;
            /* This means focus reverted off of a client */
            else if (detail == NotifyPointerRoot ||
                     detail == NotifyDetailNone ||
                     detail == NotifyInferior ||
                     /* This means focus got here from another screen */
                     detail == NotifyNonlinear)
                return true;
            else
                return false;
        }

        /* It was on a client, was it a valid one?
           It's possible to get a FocusIn event for a client that was managed
           but has disappeared.
        */
        if (in_client_only) {
            ObWindow *w = window_find(e->xfocus.window);
            if (!w || !WINDOW_IS_CLIENT(w))
                return false;
        }
        else {
            /* This means focus reverted to parent from the client (this
               happens often during iconify animation) */
            if (detail == NotifyInferior)
                return true;
        }

        /* This means focus moved from the root window to a client */
        if (detail == NotifyVirtual)
            return true;
        /* This means focus moved from one client to another */
        if (detail == NotifyNonlinearVirtual)
            return true;

        /* Otherwise.. */
        return false;
    } else {
        g_assert(e->type == FocusOut);

        /* These are ones we never want.. */

        /* This means focus was taken by a keyboard/mouse grab. */
        if (mode == NotifyGrab)
            return false;
        /* This means focus was grabbed on a window and it was released. */
        if (mode == NotifyUngrab)
            return false;

        /* Focus left the root window revertedto state */
        if (win == obt_root(ob_screen))
            return false;

        /* These are the ones we want.. */

        /* This means focus moved from a client to the root window */
        if (detail == NotifyVirtual)
            return true;
        /* This means focus moved from one client to another */
        if (detail == NotifyNonlinearVirtual)
            return true;

        /* Otherwise.. */
        return false;
    }
}

static bool event_look_for_focusin(XEvent *e, gpointer data)
{
    return e->type == FocusIn && wanted_focusevent(e, false);
}

static bool event_look_for_focusin_client(XEvent *e, gpointer data)
{
    return e->type == FocusIn && wanted_focusevent(e, true);
}

static void print_focusevent(XEvent *e)
{
    gint mode = e->xfocus.mode;
    gint detail = e->xfocus.detail;
    Window win = e->xany.window;
    const gchar *modestr, *detailstr;

    switch (mode) {
    case NotifyNormal:       modestr="NotifyNormal";       break;
    case NotifyGrab:         modestr="NotifyGrab";         break;
    case NotifyUngrab:       modestr="NotifyUngrab";       break;
    case NotifyWhileGrabbed: modestr="NotifyWhileGrabbed"; break;
    default:                 g_assert_not_reached();
    }
    switch (detail) {
    case NotifyAncestor:    detailstr="NotifyAncestor";    break;
    case NotifyVirtual:     detailstr="NotifyVirtual";     break;
    case NotifyInferior:    detailstr="NotifyInferior";    break;
    case NotifyNonlinear:   detailstr="NotifyNonlinear";   break;
    case NotifyNonlinearVirtual: detailstr="NotifyNonlinearVirtual"; break;
    case NotifyPointer:     detailstr="NotifyPointer";     break;
    case NotifyPointerRoot: detailstr="NotifyPointerRoot"; break;
    case NotifyDetailNone:  detailstr="NotifyDetailNone";  break;
    default:                g_assert_not_reached();
    }

    if (mode == NotifyGrab || mode == NotifyUngrab)
        return;

    g_assert(modestr);
    g_assert(detailstr);
    ob_debug_type(OB_DEBUG_FOCUS, "Focus%s 0x%lx mode=%s detail=%s",
                  (e->xfocus.type == FocusIn ? "In" : "Out"),
                  win,
                  modestr, detailstr);

}

static void event_xi_dispatch_scroll_button(const XIDeviceEvent *dev,
                                            guint scroll_btn)
{
    XEvent ev = {
        .xbutton = {
            .type = ButtonPress,
            .serial = dev->serial,
            .send_event = dev->send_event,
            .display = dev->display,
            .window = dev->event,
            .root = dev->root,
            .subwindow = dev->child,
            .time = dev->time,
            .x = (gint)dev->event_x,
            .y = (gint)dev->event_y,
            .x_root = (gint)dev->root_x,
            .y_root = (gint)dev->root_y,
            .state = (guint)dev->mods.effective,
            .button = scroll_btn,
            .same_screen = True,
        },
    };
    event_process_xevent(&ev);
    ev.xbutton.type = ButtonRelease;
    event_process_xevent(&ev);
}

static void event_xi_accumulate_scroll(const XIDeviceEvent *dev,
                                       XiScrollDevice *sd,
                                       gdouble cur, gdouble *last,
                                       bool *has_last, gdouble *accum,
                                       gdouble increment,
                                       guint neg_btn, guint pos_btn)
{
    if (!*has_last) {
        *last = cur;
        *has_last = true;
        return;
    }

    gdouble delta = cur - *last;
    *last = cur;
    *accum += delta;

    gdouble abs_inc = ABS(increment);
    gint steps = 0;
    while (ABS(*accum) >= abs_inc && steps < 8) {
        bool positive = (*accum / increment) > 0.0;
        *accum -= positive ? increment : -increment;
        event_xi_dispatch_scroll_button(dev, positive ? pos_btn : neg_btn);
        ++steps;
    }
    if (steps == 8)
        *accum = 0.0;
}

static void event_xi_handle_smooth_scroll(const XIDeviceEvent *dev)
{
    if (!xi_scroll_devices || dev->valuators.mask_len <= 0)
        return;

    XiScrollDevice *sd =
        g_hash_table_lookup(xi_scroll_devices, GINT_TO_POINTER(dev->sourceid));
    if (!sd)
        return;

    const gdouble *val = dev->valuators.values;
    gint max_val = dev->valuators.mask_len * 8;
    for (gint k = 0; k < max_val; ++k) {
        if (!XIMaskIsSet(dev->valuators.mask, k))
            continue;
        gdouble cur = *val++;
        if (k == sd->v_valuator) {
            event_xi_accumulate_scroll(dev, sd, cur, &sd->v_last,
                                       &sd->v_has_last, &sd->v_accum,
                                       sd->v_increment, 4, 5);
        } else if (k == sd->h_valuator) {
            event_xi_accumulate_scroll(dev, sd, cur, &sd->h_last,
                                       &sd->h_has_last, &sd->h_accum,
                                       sd->h_increment, 6, 7);
        }
    }
}

static bool event_translate_xi2(const XEvent *ec, XEvent *out)
{
    if (!obt_display_extension_xi ||
        ec->type != GenericEvent ||
        ec->xcookie.extension != obt_display_extension_xi_opcode ||
        !ec->xcookie.data)
        return false;

    switch (ec->xcookie.evtype) {
    case XI_HierarchyChanged: {
        const XIHierarchyEvent *he = ec->xcookie.data;
        ob_debug("XI2 device hierarchy changed (flags=0x%x)", he->flags);
        if (he->flags & (XIMasterAdded | XIMasterRemoved))
            grab_set_pointer_device(0);
        if (he->flags & (XIMasterAdded | XIMasterRemoved |
                         XISlaveAdded | XISlaveRemoved |
                         XIDeviceEnabled | XIDeviceDisabled))
            event_xi_refresh_scroll_devices();
        return true;
    }
    case XI_ButtonPress:
    case XI_ButtonRelease: {
        const XIDeviceEvent *dev = ec->xcookie.data;
        /* Ignore pointer-emulated scroll buttons for smooth-scroll devices */
        if ((dev->flags & XIPointerEmulated) &&
            dev->detail >= 4 && dev->detail <= 7 &&
            xi_scroll_devices &&
            g_hash_table_contains(xi_scroll_devices,
                                  GINT_TO_POINTER(dev->sourceid)))
            return true;
        /* Ignore pointer-emulated clicks while a primary touch is active */
        if (xi_touch_active && (dev->flags & XIPointerEmulated))
            return true;

        grab_set_pointer_device(dev->deviceid);
        *out = (XEvent){
            .xbutton = {
                .type = (ec->xcookie.evtype == XI_ButtonPress)
                            ? ButtonPress
                            : ButtonRelease,
                .serial = dev->serial,
                .send_event = dev->send_event,
                .display = dev->display,
                .window = dev->event,
                .root = dev->root,
                .subwindow = dev->child,
                .time = dev->time,
                .x = (gint)dev->event_x,
                .y = (gint)dev->event_y,
                .x_root = (gint)dev->root_x,
                .y_root = (gint)dev->root_y,
                .state = (guint)dev->mods.effective,
                .button = (guint)dev->detail,
                .same_screen = True,
            },
        };
        return false;
    }
    case XI_Motion: {
        const XIDeviceEvent *dev = ec->xcookie.data;
        if (xi_touch_active && (dev->flags & XIPointerEmulated))
            return true;
        grab_set_pointer_device(dev->deviceid);
        event_xi_handle_smooth_scroll(dev);
        *out = (XEvent){
            .xmotion = {
                .type = MotionNotify,
                .serial = dev->serial,
                .send_event = dev->send_event,
                .display = dev->display,
                .window = dev->event,
                .root = dev->root,
                .subwindow = dev->child,
                .time = dev->time,
                .x = (gint)dev->event_x,
                .y = (gint)dev->event_y,
                .x_root = (gint)dev->root_x,
                .y_root = (gint)dev->root_y,
                .state = (guint)dev->mods.effective,
                .is_hint = NotifyNormal,
                .same_screen = True,
            },
        };
        return false;
    }
    case XI_TouchBegin: {
        const XIDeviceEvent *dev = ec->xcookie.data;
        if (xi_touch_active)
            return true;
        xi_touch_active = true;
        xi_touch_id = (guint)dev->detail;
        grab_set_pointer_device(dev->deviceid);
        *out = (XEvent){
            .xbutton = {
                .type = ButtonPress,
                .serial = dev->serial,
                .send_event = dev->send_event,
                .display = dev->display,
                .window = dev->event,
                .root = dev->root,
                .subwindow = dev->child,
                .time = dev->time,
                .x = (gint)dev->event_x,
                .y = (gint)dev->event_y,
                .x_root = (gint)dev->root_x,
                .y_root = (gint)dev->root_y,
                .state = (guint)dev->mods.effective,
                .button = 1,
                .same_screen = True,
            },
        };
        return false;
    }
    case XI_TouchUpdate: {
        const XIDeviceEvent *dev = ec->xcookie.data;
        if (!xi_touch_active || (guint)dev->detail != xi_touch_id)
            return true;
        *out = (XEvent){
            .xmotion = {
                .type = MotionNotify,
                .serial = dev->serial,
                .send_event = dev->send_event,
                .display = dev->display,
                .window = dev->event,
                .root = dev->root,
                .subwindow = dev->child,
                .time = dev->time,
                .x = (gint)dev->event_x,
                .y = (gint)dev->event_y,
                .x_root = (gint)dev->root_x,
                .y_root = (gint)dev->root_y,
                .state = (guint)dev->mods.effective | Button1Mask,
                .is_hint = NotifyNormal,
                .same_screen = True,
            },
        };
        return false;
    }
    case XI_TouchEnd: {
        const XIDeviceEvent *dev = ec->xcookie.data;
        if (!xi_touch_active || (guint)dev->detail != xi_touch_id)
            return true;
        xi_touch_active = false;
        xi_touch_id = 0;
        *out = (XEvent){
            .xbutton = {
                .type = ButtonRelease,
                .serial = dev->serial,
                .send_event = dev->send_event,
                .display = dev->display,
                .window = dev->event,
                .root = dev->root,
                .subwindow = dev->child,
                .time = dev->time,
                .x = (gint)dev->event_x,
                .y = (gint)dev->event_y,
                .x_root = (gint)dev->root_x,
                .y_root = (gint)dev->root_y,
                .state = (guint)dev->mods.effective,
                .button = 1,
                .same_screen = True,
            },
        };
        return false;
    }
    default:
        return true;
    }
}

static void event_process(const XEvent *ec, gpointer data)
{
    XEvent ee;

    /* make a copy we can mangle */
    ee = *ec;
    if (event_translate_xi2(ec, &ee))
        return;
    event_process_xevent(&ee);
}

static void event_process_xevent(XEvent *e)
{
    Window window;
    ObClient *client = nullptr;
    ObDock *dock = nullptr;
    ObDockApp *dockapp = nullptr;
    ObWindow *obwin = nullptr;
    ObMenuFrame *menu = nullptr;
    ObPrompt *prompt = nullptr;
    bool used;

    window = event_get_window(e);
    if (window == obt_root(ob_screen))
        /* don't do any lookups, waste of cpu */;
    else if ((obwin = window_find(window))) {
        switch (obwin->type) {
        case OB_WINDOW_CLASS_DOCK:
            dock = WINDOW_AS_DOCK(obwin);
            break;
        case OB_WINDOW_CLASS_CLIENT:
            client = WINDOW_AS_CLIENT(obwin);
            /* events on clients can be events on prompt windows too */
            prompt = client->prompt;
            break;
        case OB_WINDOW_CLASS_MENUFRAME:
            menu = WINDOW_AS_MENUFRAME(obwin);
            break;
        case OB_WINDOW_CLASS_INTERNAL:
            /* we don't do anything with events directly on these windows */
            break;
        case OB_WINDOW_CLASS_PROMPT:
            prompt = WINDOW_AS_PROMPT(obwin);
            break;
        }
    }
    else
        dockapp = dock_find_dockapp(window);

    event_set_curtime(e);
    event_curserial = e->xany.serial;
    event_hack_mods(e);
    event_compress_motion(e);

    /* deal with it in the kernel */

    if (e->type == FocusIn) {
        print_focusevent(e);
        if (!wanted_focusevent(e, false)) {
            if (waiting_for_focusin) {
                /* We were waiting for this FocusIn, since we got a FocusOut
                   earlier, but it went to a window that isn't a client. */
                ob_debug_type(OB_DEBUG_FOCUS,
                              "Focus went to an unmanaged window 0x%lx !",
                              e->xfocus.window);
                focus_fallback(true, config_focus_under_mouse, true, true);
            }
        }
        else if (client && e->xfocus.detail == NotifyInferior) {
            ob_debug_type(OB_DEBUG_FOCUS, "Focus went to the frame window");

            focus_left_screen = false;

            focus_fallback(false, config_focus_under_mouse, true, true);

            /* We don't get a FocusOut for this case, because it's just moving
               from our Inferior up to us. This happens when iconifying a
               window with RevertToParent focus */
            frame_adjust_focus(client->frame, false);
            /* focus_set_client(NULL) has already been called */
        }
        else if (e->xfocus.detail == NotifyPointerRoot ||
                 e->xfocus.detail == NotifyDetailNone ||
                 e->xfocus.detail == NotifyInferior ||
                 e->xfocus.detail == NotifyNonlinear)
        {
            ob_debug_type(OB_DEBUG_FOCUS,
                          "Focus went to root or pointer root/none");

            if (e->xfocus.detail == NotifyInferior ||
                e->xfocus.detail == NotifyNonlinear)
            {
                focus_left_screen = false;
            }

            /* If another FocusIn is in the queue then don't fallback yet. This
               fixes the fun case of:
               window map -> send focusin
               window unmap -> get focusout
               window map -> send focusin
               get first focus out -> fall back to something (new window
                 hasn't received focus yet, so something else) -> send focusin
               which means the "something else" is the last thing to get a
               focusin sent to it, so the new window doesn't end up with focus.

               But if the other focus in is something like PointerRoot then we
               still want to fall back.
            */
            if (obt_xqueue_exists_local(event_look_for_focusin_client, nullptr)) {
                ob_debug_type(OB_DEBUG_FOCUS,
                              "  but another FocusIn is coming");
            } else {
                /* Focus has been reverted.

                   FocusOut events come after UnmapNotify, so we don't need to
                   worry about focusing an invalid window
                */

                if (!focus_left_screen)
                    focus_fallback(false, config_focus_under_mouse,
                                   true, true);
            }
        }
        else if (!client)
        {
            ob_debug_type(OB_DEBUG_FOCUS,
                          "Focus went to a window that is already gone");

            /* If you send focus to a window and then it disappears, you can
               get the FocusIn for it, after it is unmanaged.
               Just wait for the next FocusOut/FocusIn pair, but make note that
               the window that was focused no longer is. */
            focus_set_client(nullptr);
        }
        else if (client != focus_client) {
            focus_left_screen = false;
            frame_adjust_focus(client->frame, true);
            focus_set_client(client);
            client_calc_layer(client);
            client_bring_helper_windows(client);
        }

        waiting_for_focusin = false;
    } else if (e->type == FocusOut) {
        print_focusevent(e);
        if (!wanted_focusevent(e, false))
            ; /* skip this one */
        /* Look for the followup FocusIn */
        else if (!obt_xqueue_exists_local(event_look_for_focusin, nullptr)) {
            /* There is no FocusIn, this means focus went to a window that
               is not being managed, or a window on another screen. */
            Window win, root;
            gint i;
            guint u;
            obt_display_ignore_errors(true);
            if (XGetInputFocus(obt_display, &win, &i) &&
                XGetGeometry(obt_display, win, &root, &i,&i,&u,&u,&u,&u) &&
                root != obt_root(ob_screen))
            {
                ob_debug_type(OB_DEBUG_FOCUS,
                              "Focus went to another screen !");
                focus_left_screen = true;
            }
            else
                ob_debug_type(OB_DEBUG_FOCUS,
                              "Focus went to a black hole !");
            obt_display_ignore_errors(false);
            /* nothing is focused */
            focus_set_client(nullptr);
        } else {
            /* Focus moved, so mark that we are waiting to process that
               FocusIn */
            waiting_for_focusin = true;

            /* nothing is focused right now, but will be again shortly */
            focus_set_client(nullptr);
        }

        if (client && client != focus_client)
            frame_adjust_focus(client->frame, false);
    }
    else if (client)
        event_handle_client(client, e);
    else if (dockapp)
        event_handle_dockapp(dockapp, e);
    else if (dock)
        event_handle_dock(dock, e);
    else if (menu)
        event_handle_menu(menu, e);
    else if (window == obt_root(ob_screen))
        event_handle_root(e);
    else if (e->type == MapRequest)
        window_manage(window);
    else if (e->type == PropertyNotify &&
             e->xproperty.atom == OBT_PROP_ATOM(NET_WM_USER_TIME) &&
             focus_client && focus_client->user_time_window == window)
    {
        event_handle_user_time(window, e->xproperty.time);
    }
    else if (e->type == MappingNotify ||
             (obt_display_extension_xkb &&
              e->type == obt_display_extension_xkb_basep &&
              (((XkbAnyEvent*)e)->xkb_type == XkbMapNotify ||
               ((XkbAnyEvent*)e)->xkb_type == XkbNewKeyboardNotify)))
    {
        if (obt_display_extension_xkb &&
            e->type == obt_display_extension_xkb_basep &&
            ((XkbAnyEvent*)e)->xkb_type == XkbMapNotify)
            XkbRefreshKeyboardMapping((XkbMapNotifyEvent*)e);

        /* keyboard layout changes or modifier mapping changes. reload the
           XKB map, and rebind all the key bindings as appropriate */
        if (config_keyboard_rebind_on_mapping_notify) {
            ob_debug("Keyboard map changed. Reloading keyboard bindings.");
            ob_set_state(OB_STATE_RECONFIGURING);
            obt_keyboard_reload();
            keyboard_rebind();
            ob_set_state(OB_STATE_RUNNING);
        }
    }
    else if (e->type == ClientMessage) {
        /* This is for _NET_WM_REQUEST_FRAME_EXTENTS messages. They come for
           windows that are not managed yet. */
        if (e->xclient.message_type ==
            OBT_PROP_ATOM(NET_REQUEST_FRAME_EXTENTS))
        {
            /* Pretend to manage the client, getting information used to
               determine its decorations */
            ObClient *c = client_fake_manage(e->xclient.window);
            gulong vals[4];

            /* set the frame extents on the window */
            vals[0] = c->frame->size.left;
            vals[1] = c->frame->size.right;
            vals[2] = c->frame->size.top;
            vals[3] = c->frame->size.bottom;
            OBT_PROP_SETA32(e->xclient.window, NET_FRAME_EXTENTS,
                            CARDINAL, vals, 4);

            /* Free the pretend client */
            client_fake_unmanage(c);
        }
    }
    else if (e->type == ConfigureRequest) {
        /* unhandled configure requests must be used to configure the
           window directly */
        XWindowChanges xwc;

        xwc.x = e->xconfigurerequest.x;
        xwc.y = e->xconfigurerequest.y;
        xwc.width = e->xconfigurerequest.width;
        xwc.height = e->xconfigurerequest.height;
        xwc.border_width = e->xconfigurerequest.border_width;
        xwc.sibling = e->xconfigurerequest.above;
        xwc.stack_mode = e->xconfigurerequest.detail;

        /* we are not to be held responsible if someone sends us an
           invalid request! */
        obt_display_ignore_errors(true);
        XConfigureWindow(obt_display, window,
                         e->xconfigurerequest.value_mask, &xwc);
        obt_display_ignore_errors(false);
    }
    else if (obt_display_extension_sync &&
             e->type == obt_display_extension_sync_basep + XSyncAlarmNotify)
    {
        XSyncAlarmNotifyEvent *se = (XSyncAlarmNotifyEvent*)e;
        if (se->alarm == moveresize_alarm && moveresize_in_progress)
            moveresize_event(e);
    }

    if (e->type == ButtonPress || e->type == ButtonRelease) {
        ObWindow *w;
        static guint pressed = 0;

        event_sourcetime = event_curtime;

        /* If the button press was on some non-root window, or was physically
           on the root window... */
        if (window != obt_root(ob_screen) ||
            e->xbutton.subwindow == None ||
            /* ...or if it is related to the last button press we handled... */
            pressed == e->xbutton.button ||
            /* ...or it if it was physically on an openbox
               internal window... */
            ((w = window_find(e->xbutton.subwindow)) &&
             (WINDOW_IS_INTERNAL(w) || WINDOW_IS_DOCK(w))))
            /* ...then process the event, otherwise ignore it */
        {
            used = event_handle_user_input(client, e);

            if (prompt && !used)
                used = event_handle_prompt(prompt, e);

            if (e->type == ButtonPress)
                pressed = e->xbutton.button;
            /* We ignored the release event so make sure we don't think
               the button is still pressed */
            else if (e->type == ButtonRelease)
                button = 0;
        }
    }
    else if (e->type == KeyPress || e->type == KeyRelease ||
             e->type == MotionNotify)
    {
        event_sourcetime = event_curtime;

        used = event_handle_user_input(client, e);

        if (prompt && !used)
            used = event_handle_prompt(prompt, e);
    }

    /* show any debug prompts that are queued */
    ob_debug_show_prompts();

    /* if something happens and it's not from an XEvent, then we don't know
       the time, so clear it here until the next event is handled */
    event_curtime = event_sourcetime = CurrentTime;
    event_curserial = 0;
}

static void event_handle_root(XEvent *e)
{
    Atom msgtype;

    switch(e->type) {
    case SelectionClear:
        ob_debug("Another WM has requested to replace us. Exiting.");
        ob_exit_replace();
        break;

    case ClientMessage:
        if (e->xclient.format != 32) break;

        msgtype = e->xclient.message_type;
        if (msgtype == OBT_PROP_ATOM(NET_CURRENT_DESKTOP)) {
            guint d = e->xclient.data.l[0];
            if (d < screen_num_desktops) {
                if (e->xclient.data.l[1] == 0)
                    ob_debug_type(OB_DEBUG_APP_BUGS,
                                  "_NET_CURRENT_DESKTOP message is missing "
                                  "a timestamp");
                else
                    event_sourcetime = e->xclient.data.l[1];
                screen_set_desktop(d, true);
            }
        } else if (msgtype == OBT_PROP_ATOM(NET_NUMBER_OF_DESKTOPS)) {
            guint d = e->xclient.data.l[0];
            if (d > 0 && d <= 1000)
                screen_set_num_desktops(d);
        } else if (msgtype == OBT_PROP_ATOM(NET_SHOWING_DESKTOP)) {
            ObScreenShowDestopMode show_mode;
            if (e->xclient.data.l[0] != 0)
                show_mode = SCREEN_SHOW_DESKTOP_UNTIL_WINDOW;
            else
                show_mode = SCREEN_SHOW_DESKTOP_NO;
            screen_show_desktop(show_mode, nullptr);
        } else if (msgtype == OBT_PROP_ATOM(OB_CONTROL)) {
            ob_debug("OB_CONTROL: %ld", e->xclient.data.l[0]);
            if (e->xclient.data.l[0] == 1)
                ob_reconfigure();
            else if (e->xclient.data.l[0] == 2)
                ob_restart();
            else if (e->xclient.data.l[0] == 3)
                ob_exit(0);
        } else if (msgtype == OBT_PROP_ATOM(WM_PROTOCOLS)) {
            if ((Atom)e->xclient.data.l[0] == OBT_PROP_ATOM(NET_WM_PING))
                ping_got_pong(e->xclient.data.l[1]);
        }
        break;
    case PropertyNotify:
        if (e->xproperty.atom == OBT_PROP_ATOM(NET_DESKTOP_NAMES)) {
            ob_debug("UPDATE DESKTOP NAMES");
            screen_update_desktop_names();
        }
        else if (e->xproperty.atom == OBT_PROP_ATOM(NET_DESKTOP_LAYOUT))
            screen_update_layout();
        else if (e->xproperty.atom == XA_RESOURCE_MANAGER && ob_rr_inst) {
            const gdouble old_dpi = rr_instance_get_dpi(ob_rr_inst);
            rr_instance_refresh_dpi(ob_rr_inst);
            if (rr_instance_get_dpi(ob_rr_inst) != old_dpi) {
                ob_debug("Xft.dpi changed (%.1f -> %.1f), reconfiguring",
                         old_dpi, rr_instance_get_dpi(ob_rr_inst));
                ob_reconfigure();
            }
        }
        break;
    case ConfigureNotify:
        if (obt_display_extension_randr)
            XRRUpdateConfiguration(e);
        screen_resize();
        break;
    default:
        if (obt_display_extension_randr &&
            (e->type == obt_display_extension_randr_basep + RRScreenChangeNotify ||
             e->type == obt_display_extension_randr_basep + RRNotify))
        {
            XRRUpdateConfiguration(e);
            screen_resize();
        }
        break;
    }
}

void event_enter_client(ObClient *client)
{
    g_assert(config_focus_follow);

    if (is_enter_focus_event_ignored(event_curserial)) {
        ob_debug_type(OB_DEBUG_FOCUS, "Ignoring enter event with serial %lu "
                      "on client 0x%lx", event_curserial, client->window);
        return;
    }

    ob_debug_type(OB_DEBUG_FOCUS, "using enter event with serial %lu "
                  "on client 0x%lx", event_curserial, client->window);

    if (client_enter_focusable(client) && client_can_focus(client)) {
        if (config_focus_delay) {
            ObFocusDelayData *data;

            g_clear_handle_id(&focus_delay_timeout_id, g_source_remove);

            data = g_new(ObFocusDelayData, 1);
            data->client = client;
            data->time = event_time();
            data->serial = event_curserial;

            focus_delay_timeout_id = g_timeout_add_full(G_PRIORITY_DEFAULT,
                                                        config_focus_delay,
                                                        focus_delay_func,
                                                        data,
                                                        focus_delay_dest);
            focus_delay_timeout_client = client;
        } else {
            ObFocusDelayData data;
            data.client = client;
            data.time = event_time();
            data.serial = event_curserial;
            focus_delay_func(&data);
        }
    }
}

void event_leave_client(ObClient *client)
{
    g_assert(config_focus_follow);

    if (is_enter_focus_event_ignored(event_curserial)) {
        ob_debug_type(OB_DEBUG_FOCUS, "Ignoring leave event with serial %lu\n"
                      "on client 0x%lx", event_curserial, client->window);
        return;
    }

    if (client == focus_client) {
        if (config_focus_delay) {
            ObFocusDelayData *data;

            g_clear_handle_id(&unfocus_delay_timeout_id, g_source_remove);

            data = g_new(ObFocusDelayData, 1);
            data->client = client;
            data->time = event_time();
            data->serial = event_curserial;

            unfocus_delay_timeout_id = g_timeout_add_full(G_PRIORITY_DEFAULT,
                                                          config_focus_delay,
                                                          unfocus_delay_func,
                                                          data,
                                                          unfocus_delay_dest);
            unfocus_delay_timeout_client = client;
        } else {
            ObFocusDelayData data;
            data.client = client;
            data.time = event_time();
            data.serial = event_curserial;
            unfocus_delay_func(&data);
        }
    }
}

static bool *context_to_button(ObFrame *f, ObFrameContext con, bool press)
{
    if (press) {
        switch (con) {
        case OB_FRAME_CONTEXT_MAXIMIZE:
            return &f->max_press;
        case OB_FRAME_CONTEXT_CLOSE:
            return &f->close_press;
        case OB_FRAME_CONTEXT_ICONIFY:
            return &f->iconify_press;
        case OB_FRAME_CONTEXT_ALLDESKTOPS:
            return &f->desk_press;
        case OB_FRAME_CONTEXT_SHADE:
            return &f->shade_press;
        default:
            return nullptr;
        }
    } else {
        switch (con) {
        case OB_FRAME_CONTEXT_MAXIMIZE:
            return &f->max_hover;
        case OB_FRAME_CONTEXT_CLOSE:
            return &f->close_hover;
        case OB_FRAME_CONTEXT_ICONIFY:
            return &f->iconify_hover;
        case OB_FRAME_CONTEXT_ALLDESKTOPS:
            return &f->desk_hover;
        case OB_FRAME_CONTEXT_SHADE:
            return &f->shade_hover;
        default:
            return nullptr;
        }
    }
}

static bool more_client_message_event(Window window, Atom msgtype)
{
    ObtXQueueWindowMessage wm;
    wm.window = window;
    wm.message = msgtype;
    return obt_xqueue_exists_local(obt_xqueue_match_window_message, &wm);
}

struct ObSkipPropertyChange {
    Window window;
    Atom prop;
};

static bool skip_property_change(XEvent *e, gpointer data)
{
    const struct ObSkipPropertyChange s = *(struct ObSkipPropertyChange*)data;

    if (e->type == PropertyNotify && e->xproperty.window == s.window) {
        const Atom a = e->xproperty.atom;
        const Atom b = s.prop;

        /* these are all updated together */
        if ((a == OBT_PROP_ATOM(NET_WM_NAME) ||
             a == OBT_PROP_ATOM(WM_NAME) ||
             a == OBT_PROP_ATOM(NET_WM_ICON_NAME) ||
             a == OBT_PROP_ATOM(WM_ICON_NAME))
            &&
            (b == OBT_PROP_ATOM(NET_WM_NAME) ||
             b == OBT_PROP_ATOM(WM_NAME) ||
             b == OBT_PROP_ATOM(NET_WM_ICON_NAME) ||
             b == OBT_PROP_ATOM(WM_ICON_NAME)))
        {
            return true;
        }
        else if (a == b && a == OBT_PROP_ATOM(NET_WM_ICON))
            return true;
    }
    return false;
}

static void event_handle_client(ObClient *client, XEvent *e)
{
    Atom msgtype;
    ObFrameContext con;
    bool *but;
    static gint px = -1, py = -1;
    static guint pb = 0;
    static ObFrameContext pcon = OB_FRAME_CONTEXT_NONE;

    switch (e->type) {
    case ButtonPress:
        /* save where the press occured for the first button pressed */
        if (!pb) {
            pb = e->xbutton.button;
            px = e->xbutton.x;
            py = e->xbutton.y;

            pcon = frame_context(client, e->xbutton.window, px, py);
            pcon = mouse_button_frame_context(pcon, e->xbutton.button,
                                              e->xbutton.state);
        }
        [[fallthrough]];
    case ButtonRelease:
        /* Wheel buttons don't draw because they are an instant click, so it
           is a waste of resources to go drawing it.
           if the user is doing an interactive thing, or has a menu open then
           the mouse is grabbed (possibly) and if we get these events we don't
           want to deal with them
        */
        if (!(e->xbutton.button == 4 || e->xbutton.button == 5) &&
            !grab_on_keyboard())
        {
            /* use where the press occured */
            con = frame_context(client, e->xbutton.window, px, py);
            con = mouse_button_frame_context(con, e->xbutton.button,
                                             e->xbutton.state);

            /* button presses on CLIENT_CONTEXTs are not accompanied by a
               release because they are Replayed to the client */
            if ((e->type == ButtonRelease || CLIENT_CONTEXT(con, client)) &&
                e->xbutton.button == pb)
                pb = 0, px = py = -1, pcon = OB_FRAME_CONTEXT_NONE;

            but = context_to_button(client->frame, con, true);
            if (but) {
                *but = (e->type == ButtonPress);
                frame_adjust_state(client->frame);
            }
        }
        break;
    case MotionNotify:
        /* when there is a grab on the pointer, we won't get enter/leave
           notifies, but we still get motion events */
        if (grab_on_pointer()) break;

        con = frame_context(client, e->xmotion.window,
                            e->xmotion.x, e->xmotion.y);
        switch (con) {
        case OB_FRAME_CONTEXT_TITLEBAR:
        case OB_FRAME_CONTEXT_TLCORNER:
        case OB_FRAME_CONTEXT_TRCORNER:
            /* we've left the button area inside the titlebar */
            if (client->frame->max_hover || client->frame->desk_hover ||
                client->frame->shade_hover || client->frame->iconify_hover ||
                client->frame->close_hover)
            {
                client->frame->max_hover =
                    client->frame->desk_hover =
                    client->frame->shade_hover =
                    client->frame->iconify_hover =
                    client->frame->close_hover = false;
                frame_adjust_state(client->frame);
            }
            break;
        default:
            but = context_to_button(client->frame, con, false);
            if (but && !*but && !pb) {
                *but = true;
                frame_adjust_state(client->frame);
            }
            break;
        }
        break;
    case LeaveNotify:
        con = frame_context(client, e->xcrossing.window,
                            e->xcrossing.x, e->xcrossing.y);
        switch (con) {
        case OB_FRAME_CONTEXT_TITLEBAR:
        case OB_FRAME_CONTEXT_TLCORNER:
        case OB_FRAME_CONTEXT_TRCORNER:
            /* we've left the button area inside the titlebar */
            client->frame->max_hover =
                client->frame->desk_hover =
                client->frame->shade_hover =
                client->frame->iconify_hover =
                client->frame->close_hover = false;
            if (e->xcrossing.mode == NotifyGrab) {
                client->frame->max_press =
                    client->frame->desk_press =
                    client->frame->shade_press =
                    client->frame->iconify_press =
                    client->frame->close_press = false;
            }
            break;
        case OB_FRAME_CONTEXT_FRAME:
            /* When the mouse leaves an animating window, don't use the
               corresponding enter events. Pretend like the animating window
               doesn't even exist..! */
            if (frame_iconify_animating(client->frame))
                event_end_ignore_all_enters(event_start_ignore_all_enters());

            ob_debug_type(OB_DEBUG_FOCUS,
                          "%sNotify mode %d detail %d on %lx",
                          (e->type == EnterNotify ? "Enter" : "Leave"),
                          e->xcrossing.mode,
                          e->xcrossing.detail, (client?client->window:0));
            if (grab_on_keyboard())
                break;
            if (config_focus_follow &&
                /* leave inferior events can happen when the mouse goes onto
                   the window's border and then into the window before the
                   delay is up */
                e->xcrossing.detail != NotifyInferior)
            {
                if (config_focus_delay)
                    g_clear_handle_id(&focus_delay_timeout_id, g_source_remove);
                if (config_unfocus_leave)
                    event_leave_client(client);
            }
            break;
        default:
            but = context_to_button(client->frame, con, false);
            if (but) {
                *but = false;
                if (e->xcrossing.mode == NotifyGrab) {
                    but = context_to_button(client->frame, con, true);
                    *but = false;
                }
                frame_adjust_state(client->frame);
            }
            break;
        }
        break;
    case EnterNotify:
    {
        con = frame_context(client, e->xcrossing.window,
                            e->xcrossing.x, e->xcrossing.y);
        switch (con) {
        case OB_FRAME_CONTEXT_FRAME:
            if (grab_on_keyboard())
                break;
            if (e->xcrossing.mode == NotifyGrab ||
                (e->xcrossing.mode == NotifyUngrab &&
                 /* ungrab enters are used when _under_ mouse is being used */
                 !(config_focus_follow && config_focus_under_mouse)) ||
                /*ignore enters when we're already in the window */
                e->xcrossing.detail == NotifyInferior)
            {
                ob_debug_type(OB_DEBUG_FOCUS,
                              "%sNotify mode %d detail %d serial %lu on %lx "
                              "IGNORED",
                              (e->type == EnterNotify ? "Enter" : "Leave"),
                              e->xcrossing.mode,
                              e->xcrossing.detail,
                              e->xcrossing.serial,
                              client?client->window:0);
            }
            else {
                ob_debug_type(OB_DEBUG_FOCUS,
                              "%sNotify mode %d detail %d serial %lu on %lx, "
                              "focusing window",
                              (e->type == EnterNotify ? "Enter" : "Leave"),
                              e->xcrossing.mode,
                              e->xcrossing.detail,
                              e->xcrossing.serial,
                              (client?client->window:0));
                if (config_focus_follow) {
                    if (config_focus_delay)
                        g_clear_handle_id(&unfocus_delay_timeout_id, g_source_remove);
                    event_enter_client(client);
                }
            }
            break;
        default:
            but = context_to_button(client->frame, con, false);
            if (but) {
                *but = true;
                if (e->xcrossing.mode == NotifyUngrab) {
                    but = context_to_button(client->frame, con, true);
                    *but = (con == pcon);
                }
                frame_adjust_state(client->frame);
            }
            break;
        }
        break;
    }
    case ConfigureRequest:
    {
        /* dont compress these unless you're going to watch for property
           notifies in between (these can change what the configure would
           do to the window).
           also you can't compress stacking events
        */

        gint x, y, w, h;
        bool move = false;
        bool resize = false;

        /* get the current area */
        RECT_TO_DIMS(client->area, x, y, w, h);

        ob_debug("ConfigureRequest for \"%s\" desktop %d wmstate %ld "
                 "visible %d",
                 client->title,
                 screen_desktop, client->wmstate, client->frame->visible);
        ob_debug("                     x %d y %d w %d h %d b %d",
                 x, y, w, h, client->border_width);

        if (e->xconfigurerequest.value_mask & CWBorderWidth)
            if (client->border_width != e->xconfigurerequest.border_width) {
                client->border_width = e->xconfigurerequest.border_width;

                /* if the border width is changing then that is the same
                   as requesting a resize, but we don't actually change
                   the client's border, so it will change their root
                   coordinates (since they include the border width) and
                   we need to a notify then */
                move = true;
            }

        if (e->xconfigurerequest.value_mask & CWStackMode) {
            ObWindow *sibling = nullptr;
            gulong ignore_start;
            bool ok = true;

            /* get the sibling */
            if (e->xconfigurerequest.value_mask & CWSibling) {
                ObWindow *win;
                win = window_find(e->xconfigurerequest.above);
                if (win && WINDOW_IS_CLIENT(win) &&
                    WINDOW_AS_CLIENT(win) != client)
                {
                    sibling = win;
                }
                else if (win && WINDOW_IS_DOCK(win))
                {
                    sibling = win;
                }
                else
                    /* an invalid sibling was specified so don't restack at
                       all, it won't make sense no matter what we do */
                    ok = false;
            }

            if (ok) {
                if (!config_focus_under_mouse)
                    ignore_start = event_start_ignore_all_enters();
                stacking_restack_request(client, sibling,
                                         e->xconfigurerequest.detail);
                if (!config_focus_under_mouse)
                    event_end_ignore_all_enters(ignore_start);
            }

            /* a stacking change moves the window without resizing */
            move = true;
        }

        if ((e->xconfigurerequest.value_mask & CWX) ||
            (e->xconfigurerequest.value_mask & CWY) ||
            (e->xconfigurerequest.value_mask & CWWidth) ||
            (e->xconfigurerequest.value_mask & CWHeight))
        {
            /* don't allow clients to move shaded windows (fvwm does this)
            */
            if (e->xconfigurerequest.value_mask & CWX) {
                if (!client->shaded)
                    x = e->xconfigurerequest.x;
                move = true;
            }
            if (e->xconfigurerequest.value_mask & CWY) {
                if (!client->shaded)
                    y = e->xconfigurerequest.y;
                move = true;
            }

            if (e->xconfigurerequest.value_mask & CWWidth) {
                w = e->xconfigurerequest.width;
                resize = true;
            }
            if (e->xconfigurerequest.value_mask & CWHeight) {
                h = e->xconfigurerequest.height;
                resize = true;
            }
        }

        ob_debug("ConfigureRequest x(%lu) %d y(%lu) %d w(%lu) %d h(%lu) %d "
                 "move %d resize %d",
                 e->xconfigurerequest.value_mask & CWX, x,
                 e->xconfigurerequest.value_mask & CWY, y,
                 e->xconfigurerequest.value_mask & CWWidth, w,
                 e->xconfigurerequest.value_mask & CWHeight, h,
                 move, resize);

        /* check for broken apps moving to their root position

           XXX remove this some day...that would be nice. right now all
           kde apps do this when they try activate themselves on another
           desktop. eg. open amarok window on desktop 1, switch to desktop
           2, click amarok tray icon. it will move by its decoration size.
        */
        if (x != client->area.x &&
            x == (client->frame->area.x + client->frame->size.left -
                  (gint)client->border_width) &&
            y != client->area.y &&
            y == (client->frame->area.y + client->frame->size.top -
                  (gint)client->border_width) &&
            w == client->area.width &&
            h == client->area.height)
        {
            ob_debug_type(OB_DEBUG_APP_BUGS,
                          "Application %s is trying to move via "
                          "ConfigureRequest to it's root window position "
                          "but it is not using StaticGravity",
                          client->title);
            /* don't move it */
            x = client->area.x;
            y = client->area.y;

            /* they still requested a move, so don't change whether a
               notify is sent or not */
        }

        /* check for broken apps (java swing) moving to 0,0 when there is a
           strut there.

           XXX remove this some day...that would be nice. but really unexpected
           from Sun Microsystems.
        */
        if (x == 0 && y == 0 && client->gravity == NorthWestGravity &&
            client_normal(client))
        {
            const Rect to = { x, y, w, h };

            /* oldschool fullscreen windows are allowed */
            if (!client_is_oldfullscreen(client, &to)) {
                Rect *r;

                r = screen_area(client->desktop, SCREEN_AREA_ALL_MONITORS,
                                nullptr);
                if (r->x || r->y) {
                    /* move the window only to the corner outside struts */
                    x = r->x;
                    y = r->y;

                    ob_debug_type(OB_DEBUG_APP_BUGS,
                                  "Application %s is trying to move via "
                                  "ConfigureRequest to 0,0 using "
                                  "NorthWestGravity, while there is a "
                                  "strut there. "
                                  "Moving buggy app from (0,0) to (%d,%d)",
                                  client->title, r->x, r->y);
                }

                g_free(r);

                /* they still requested a move, so don't change whether a
                   notify is sent or not */
            }
        }

        {
            gint lw, lh;

            client_try_configure(client, &x, &y, &w, &h, &lw, &lh, false);

            /* if x was not given, then use gravity to figure out the new
               x.  the reference point should not be moved */
            if ((e->xconfigurerequest.value_mask & CWWidth &&
                 !(e->xconfigurerequest.value_mask & CWX)))
                client_gravity_resize_w(client, &x, client->area.width, w);
            /* same for y */
            if ((e->xconfigurerequest.value_mask & CWHeight &&
                 !(e->xconfigurerequest.value_mask & CWY)))
                client_gravity_resize_h(client, &y, client->area.height,h);

            client_find_onscreen(client, &x, &y, w, h, false);

            ob_debug("Granting ConfigureRequest x %d y %d w %d h %d",
                     x, y, w, h);
            client_configure(client, x, y, w, h, false, true, true);
        }
        break;
    }
    case UnmapNotify:
        ob_debug("UnmapNotify for window 0x%lx eventwin 0x%lx sendevent %d "
                 "ignores left %d",
                 client->window, e->xunmap.event, e->xunmap.from_configure,
                 client->ignore_unmaps);
        if (client->ignore_unmaps) {
            client->ignore_unmaps--;
            break;
        }
        client_unmanage(client);
        break;
    case DestroyNotify:
        ob_debug("DestroyNotify for window 0x%lx", client->window);
        client_unmanage(client);
        break;
    case ReparentNotify:
        /* this is when the client is first taken captive in the frame */
        if (e->xreparent.parent == client->frame->window) break;

        /*
          This event is quite rare and is usually handled in unmapHandler.
          However, if the window is unmapped when the reparent event occurs,
          the window manager never sees it because an unmap event is not sent
          to an already unmapped window.
        */

        ob_debug("ReparentNotify for window 0x%lx", client->window);
        client_unmanage(client);
        break;
    case MapRequest:
        ob_debug("MapRequest for 0x%lx", client->window);
        if (!client->iconic) break; /* this normally doesn't happen, but if it
                                       does, we don't want it!
                                       it can happen now when the window is on
                                       another desktop, but we still don't
                                       want it! */
        client_activate(client, false, false, true, true, true);
        break;
    case ClientMessage:
        /* validate cuz we query stuff off the client here */
        if (!client_validate(client)) break;

        if (e->xclient.format != 32) return;

        msgtype = e->xclient.message_type;
        if (msgtype == OBT_PROP_ATOM(WM_CHANGE_STATE)) {
            if (!more_client_message_event(client->window, msgtype))
                client_set_wm_state(client, e->xclient.data.l[0]);
        } else if (msgtype == OBT_PROP_ATOM(NET_WM_DESKTOP)) {
            if (!more_client_message_event(client->window, msgtype) &&
                ((unsigned)e->xclient.data.l[0] < screen_num_desktops ||
                 (unsigned)e->xclient.data.l[0] == DESKTOP_ALL))
            {
                client_set_desktop(client, (unsigned)e->xclient.data.l[0],
                                   false, false);
            }
        } else if (msgtype == OBT_PROP_ATOM(NET_WM_STATE)) {
            gulong ignore_start;

            /* can't compress these */
            ob_debug("net_wm_state %s %ld %ld for 0x%lx",
                     (e->xclient.data.l[0] == 0 ? "Remove" :
                      e->xclient.data.l[0] == 1 ? "Add" :
                      e->xclient.data.l[0] == 2 ? "Toggle" : "INVALID"),
                     e->xclient.data.l[1], e->xclient.data.l[2],
                     client->window);

            /* ignore enter events caused by these like ob actions do */
            if (!config_focus_under_mouse)
                ignore_start = event_start_ignore_all_enters();
            client_set_state(client, e->xclient.data.l[0],
                             e->xclient.data.l[1], e->xclient.data.l[2]);
            if (!config_focus_under_mouse)
                event_end_ignore_all_enters(ignore_start);
        } else if (msgtype == OBT_PROP_ATOM(NET_CLOSE_WINDOW)) {
            ob_debug("net_close_window for 0x%lx", client->window);
            client_close(client);
        } else if (msgtype == OBT_PROP_ATOM(NET_ACTIVE_WINDOW)) {
            ob_debug("net_active_window for 0x%lx source=%s",
                     client->window,
                     (e->xclient.data.l[0] == 0 ? "unknown" :
                      (e->xclient.data.l[0] == 1 ? "application" :
                       (e->xclient.data.l[0] == 2 ? "user" : "INVALID"))));
            /* XXX make use of data.l[2] !? */
            if (e->xclient.data.l[0] == 1 || e->xclient.data.l[0] == 2) {
                /* we can not trust the timestamp from applications.
                   e.g. chromium passes a very old timestamp.  openbox thinks
                   the window will get focus and calls XSetInputFocus with the
                   (old) timestamp, which doesn't end up moving focus at all.
                   but the window is raised, not hilited, etc, as if it was
                   really going to get focus.

                   so do not use this timestamp in event_curtime, as this would
                   be used in XSetInputFocus.
                */
                event_sourcetime = e->xclient.data.l[1];
                if (e->xclient.data.l[1] == 0)
                    ob_debug_type(OB_DEBUG_APP_BUGS,
                                  "_NET_ACTIVE_WINDOW message for window %s is"
                                  " missing a timestamp", client->title);
            } else
                ob_debug_type(OB_DEBUG_APP_BUGS,
                              "_NET_ACTIVE_WINDOW message for window %s is "
                              "missing source indication", client->title);
            /* TODO(danakj) This should use
               (e->xclient.data.l[0] == 0 ||
                e->xclient.data.l[0] == 2)
               to determine if a user requested the activation, however GTK+
               applications seem unable to make this distinction ever
               (including panels such as xfce4-panel and gnome-panel).
               So we are left just assuming all activations are from the user.
            */
            client_activate(client, false, false, true, true, true);
        } else if (msgtype == OBT_PROP_ATOM(NET_WM_MOVERESIZE)) {
            ob_debug("net_wm_moveresize for 0x%lx direction %ld",
                     client->window, e->xclient.data.l[2]);
            if ((Atom)e->xclient.data.l[2] ==
                OBT_PROP_ATOM(NET_WM_MOVERESIZE_SIZE_TOPLEFT) ||
                (Atom)e->xclient.data.l[2] ==
                OBT_PROP_ATOM(NET_WM_MOVERESIZE_SIZE_TOP) ||
                (Atom)e->xclient.data.l[2] ==
                OBT_PROP_ATOM(NET_WM_MOVERESIZE_SIZE_TOPRIGHT) ||
                (Atom)e->xclient.data.l[2] ==
                OBT_PROP_ATOM(NET_WM_MOVERESIZE_SIZE_RIGHT) ||
                (Atom)e->xclient.data.l[2] ==
                OBT_PROP_ATOM(NET_WM_MOVERESIZE_SIZE_RIGHT) ||
                (Atom)e->xclient.data.l[2] ==
                OBT_PROP_ATOM(NET_WM_MOVERESIZE_SIZE_BOTTOMRIGHT) ||
                (Atom)e->xclient.data.l[2] ==
                OBT_PROP_ATOM(NET_WM_MOVERESIZE_SIZE_BOTTOM) ||
                (Atom)e->xclient.data.l[2] ==
                OBT_PROP_ATOM(NET_WM_MOVERESIZE_SIZE_BOTTOMLEFT) ||
                (Atom)e->xclient.data.l[2] ==
                OBT_PROP_ATOM(NET_WM_MOVERESIZE_SIZE_LEFT) ||
                (Atom)e->xclient.data.l[2] ==
                OBT_PROP_ATOM(NET_WM_MOVERESIZE_MOVE) ||
                (Atom)e->xclient.data.l[2] ==
                OBT_PROP_ATOM(NET_WM_MOVERESIZE_SIZE_KEYBOARD) ||
                (Atom)e->xclient.data.l[2] ==
                OBT_PROP_ATOM(NET_WM_MOVERESIZE_MOVE_KEYBOARD))
            {
                moveresize_start(client, e->xclient.data.l[0],
                                 e->xclient.data.l[1], e->xclient.data.l[3],
                                 e->xclient.data.l[2]);
            }
            else if ((Atom)e->xclient.data.l[2] ==
                     OBT_PROP_ATOM(NET_WM_MOVERESIZE_CANCEL))
                if (moveresize_client)
                    moveresize_end(true);
        } else if (msgtype == OBT_PROP_ATOM(NET_MOVERESIZE_WINDOW)) {
            gint ograv, x, y, w, h;

            ograv = client->gravity;

            if (e->xclient.data.l[0] & 0xff)
                client->gravity = e->xclient.data.l[0] & 0xff;

            if (e->xclient.data.l[0] & 1 << 8)
                x = e->xclient.data.l[1];
            else
                x = client->area.x;
            if (e->xclient.data.l[0] & 1 << 9)
                y = e->xclient.data.l[2];
            else
                y = client->area.y;

            if (e->xclient.data.l[0] & 1 << 10) {
                w = e->xclient.data.l[3];

                /* if x was not given, then use gravity to figure out the new
                   x.  the reference point should not be moved */
                if (!(e->xclient.data.l[0] & 1 << 8))
                    client_gravity_resize_w(client, &x, client->area.width, w);
            }
            else
                w = client->area.width;

            if (e->xclient.data.l[0] & 1 << 11) {
                h = e->xclient.data.l[4];

                /* same for y */
                if (!(e->xclient.data.l[0] & 1 << 9))
                    client_gravity_resize_h(client, &y, client->area.height,h);
            }
            else
                h = client->area.height;

            ob_debug("MOVERESIZE x %ld %d y %ld %d (gravity %d)",
                     e->xclient.data.l[0] & 1 << 8, x,
                     e->xclient.data.l[0] & 1 << 9, y,
                     client->gravity);

            client_find_onscreen(client, &x, &y, w, h, false);

            client_configure(client, x, y, w, h, false, true, false);

            client->gravity = ograv;
        } else if (msgtype == OBT_PROP_ATOM(NET_RESTACK_WINDOW)) {
            if (e->xclient.data.l[0] != 2) {
                ob_debug_type(OB_DEBUG_APP_BUGS,
                              "_NET_RESTACK_WINDOW sent for window %s with "
                              "invalid source indication %ld",
                              client->title, e->xclient.data.l[0]);
            } else {
                ObWindow *sibling = nullptr;
                if (e->xclient.data.l[1]) {
                    ObWindow *win = window_find(e->xclient.data.l[1]);
                    if (WINDOW_IS_CLIENT(win) &&
                        WINDOW_AS_CLIENT(win) != client)
                    {
                        sibling = win;
                    }
                    if (WINDOW_IS_DOCK(win))
                    {
                        sibling = win;
                    }
                    if (sibling == nullptr)
                        ob_debug_type(OB_DEBUG_APP_BUGS,
                                      "_NET_RESTACK_WINDOW sent for window %s "
                                      "with invalid sibling 0x%lx",
                                 client->title, e->xclient.data.l[1]);
                }
                if (e->xclient.data.l[2] == Below ||
                    e->xclient.data.l[2] == BottomIf ||
                    e->xclient.data.l[2] == Above ||
                    e->xclient.data.l[2] == TopIf ||
                    e->xclient.data.l[2] == Opposite)
                {
                    gulong ignore_start;

                    if (!config_focus_under_mouse)
                        ignore_start = event_start_ignore_all_enters();
                    /* just raise, don't activate */
                    stacking_restack_request(client, sibling,
                                             e->xclient.data.l[2]);
                    if (!config_focus_under_mouse)
                        event_end_ignore_all_enters(ignore_start);

                    /* send a synthetic ConfigureNotify, cuz this is supposed
                       to be like a ConfigureRequest. */
                    client_reconfigure(client, true);
                } else
                    ob_debug_type(OB_DEBUG_APP_BUGS,
                                  "_NET_RESTACK_WINDOW sent for window %s "
                                  "with invalid detail %ld",
                                  client->title, e->xclient.data.l[2]);
            }
        } else if (msgtype == OBT_PROP_ATOM(NET_WM_FULLSCREEN_MONITORS)) {
            ob_debug("net_wm_fullscreen_monitors (%ld,%ld,%ld,%ld) for 0x%lx",
                     e->xclient.data.l[0], e->xclient.data.l[1],
                     e->xclient.data.l[2], e->xclient.data.l[3],
                     client->window);
            client_set_fullscreen_monitors(client,
                                           (guint)e->xclient.data.l[0],
                                           (guint)e->xclient.data.l[1],
                                           (guint)e->xclient.data.l[2],
                                           (guint)e->xclient.data.l[3]);
        } else if (msgtype == OBT_PROP_ATOM(GTK_SHOW_WINDOW_MENU)) {
            if (client->frame->visible) {
                const Rect *allmon =
                    screen_physical_area_monitor(screen_num_monitors);
                GravityPoint pos = {};
                pos.x.pos = (gint)(gint32)e->xclient.data.l[1] - allmon->x;
                pos.y.pos = (gint)(gint32)e->xclient.data.l[2] - allmon->y;
                ob_debug("_GTK_SHOW_WINDOW_MENU for 0x%lx at (%d, %d)",
                         client->window, pos.x.pos, pos.y.pos);
                menu_show("client-menu", &pos, screen_num_monitors,
                          true, false, client);
            }
        }
        break;
    case PropertyNotify:
        /* validate cuz we query stuff off the client here */
        if (!client_validate(client)) break;

        msgtype = e->xproperty.atom;

        /* ignore changes to some properties if there is another change
           coming in the queue */
        {
            struct ObSkipPropertyChange s;
            s.window = client->window;
            s.prop = msgtype;
            if (obt_xqueue_exists_local(skip_property_change, &s))
                break;
        }

        msgtype = e->xproperty.atom;
        if (msgtype == XA_WM_NORMAL_HINTS) {
            int x, y, w, h, lw, lh;

            ob_debug("Update NORMAL hints");
            client_update_normal_hints(client);
            /* normal hints can make a window non-resizable */
            client_setup_decor_and_functions(client, false);

            x = client->area.x;
            y = client->area.y;
            w = client->area.width;
            h = client->area.height;

            /* apply the new normal hints */
            client_try_configure(client, &x, &y, &w, &h, &lw, &lh, false);
            /* make sure the window is visible, and if the window is resized
               off-screen due to the normal hints changing then this will push
               it back onto the screen. */
            client_find_onscreen(client, &x, &y, w, h, false);

            /* make sure the client's sizes are within its bounds, but don't
               make it reply with a configurenotify unless something changed.
               emacs will update its normal hints every time it receives a
               configurenotify */
            client_configure(client, x, y, w, h, false, true, false);
        } else if (msgtype == OBT_PROP_ATOM(MOTIF_WM_HINTS)) {
            client_get_mwm_hints(client);
            /* This can override some mwm hints */
            client_get_type_and_transientness(client);

            /* Apply the changes to the window */
            client_setup_decor_and_functions(client, true);
        } else if (msgtype == XA_WM_HINTS) {
            client_update_wmhints(client);
        } else if (msgtype == XA_WM_TRANSIENT_FOR) {
            /* get the transient-ness first, as this affects if the client
               decides to be transient for the group or not in
               client_update_transient_for() */
            client_get_type_and_transientness(client);
            client_update_transient_for(client);
            /* type may have changed, so update the layer */
            client_calc_layer(client);
            if (client->managed && client->parents) {
                stacking_remove(CLIENT_AS_WINDOW(client));
                stacking_add_nonintrusive(CLIENT_AS_WINDOW(client));
            }
            client_setup_decor_and_functions(client, true);
        } else if (msgtype == OBT_PROP_ATOM(NET_WM_NAME) ||
                   msgtype == OBT_PROP_ATOM(WM_NAME) ||
                   msgtype == OBT_PROP_ATOM(NET_WM_ICON_NAME) ||
                   msgtype == OBT_PROP_ATOM(WM_ICON_NAME)) {
            client_update_title(client);
        } else if (msgtype == OBT_PROP_ATOM(WM_PROTOCOLS)) {
            client_update_protocols(client);
        }
        else if (msgtype == OBT_PROP_ATOM(NET_WM_STRUT) ||
                 msgtype == OBT_PROP_ATOM(NET_WM_STRUT_PARTIAL)) {
            client_update_strut(client);
        }
        else if (msgtype == OBT_PROP_ATOM(NET_WM_ICON)) {
            client_update_icons(client);
        }
        else if (msgtype == OBT_PROP_ATOM(NET_WM_ICON_GEOMETRY)) {
            client_update_icon_geometry(client);
        }
        else if (msgtype == OBT_PROP_ATOM(NET_WM_USER_TIME)) {
            if (client == focus_client)
                event_handle_user_time(client->window, e->xproperty.time);
        }
        else if (msgtype == OBT_PROP_ATOM(NET_WM_USER_TIME_WINDOW)) {
            client_update_user_time_window(client);
        }
        else if (msgtype == OBT_PROP_ATOM(NET_WM_WINDOW_OPACITY)) {
            client_update_opacity(client);
        }
        else if (msgtype == OBT_PROP_ATOM(NET_WM_BYPASS_COMPOSITOR)) {
            client_update_bypass_compositor(client);
        }
        else if (msgtype == OBT_PROP_ATOM(NET_WM_OPAQUE_REGION)) {
            client_update_opaque_region(client);
        }
        else if (msgtype == OBT_PROP_ATOM(GTK_FRAME_EXTENTS)) {
            client_update_gtk_frame_extents(client);
        }
        else if (msgtype == OBT_PROP_ATOM(NET_WM_SYNC_REQUEST_COUNTER)) {
            /* if they are resizing right now this would cause weird behaviour.
               if one day a user reports clients stop resizing, then handle
               this better by resetting a new XSync alarm and stuff on the
               new counter, but I expect it will never happen */
            if (moveresize_client == client)
                moveresize_end(false);
            client_update_sync_request_counter(client);
        }
        break;
    case ColormapNotify:
        client_update_colormap(client, e->xcolormap.colormap);
        break;
    default:
        {
            int kind;
            if (obt_display_extension_shape &&
                e->type == obt_display_extension_shape_basep)
            {
                switch (((XShapeEvent*)e)->kind) {
                    case ShapeBounding:
                    case ShapeClip:
                        client->shaped = ((XShapeEvent*)e)->shaped;
                        kind = ShapeBounding;
                        break;
#ifdef ShapeInput
                    case ShapeInput:
                        client->shaped_input = ((XShapeEvent*)e)->shaped;
                        kind = ShapeInput;
                        break;
#endif
                    default:
                        g_assert_not_reached();
                }
                frame_adjust_shape_kind(client->frame, kind);
            }
        }
    }
}

static void event_handle_dock(ObDock *s, XEvent *e)
{
    switch (e->type) {
    case EnterNotify:
        dock_hide(false);
        break;
    case LeaveNotify:
        /* don't hide when moving into a dock app */
        if (e->xcrossing.detail != NotifyInferior)
            dock_hide(true);
        break;
    }
}

static void event_handle_dockapp(ObDockApp *app, XEvent *e)
{
    switch (e->type) {
    case MotionNotify:
        dock_app_drag(app, &e->xmotion);
        break;
    case UnmapNotify:
        if (app->ignore_unmaps) {
            app->ignore_unmaps--;
            break;
        }
        dock_unmanage(app, true);
        break;
    case DestroyNotify:
    case ReparentNotify:
        dock_unmanage(app, false);
        break;
    case ConfigureNotify:
        dock_app_configure(app, e->xconfigure.width, e->xconfigure.height);
        break;
    }
}

static ObMenuFrame* find_active_menu()
{
    GList *it;
    ObMenuFrame *ret = nullptr;

    for (it = menu_frame_visible; it; it = g_list_next(it)) {
        ret = it->data;
        if (ret->selected)
            break;
        ret = nullptr;
    }
    return ret;
}

static ObMenuFrame* find_active_or_last_menu()
{
    ObMenuFrame *ret = nullptr;

    ret = find_active_menu();
    if (!ret && menu_frame_visible)
        ret = menu_frame_visible->data;
    return ret;
}

static bool event_handle_prompt(ObPrompt *p, XEvent *e)
{
    switch (e->type) {
    case ButtonPress:
    case ButtonRelease:
    case MotionNotify:
        return prompt_mouse_event(p, e);
        break;
    case KeyPress:
        return prompt_key_event(p, e);
        break;
    }
    return false;
}

static bool event_handle_menu_input(XEvent *ev)
{
    bool ret = false;

    if (ev->type == ButtonRelease || ev->type == ButtonPress) {
        ObMenuEntryFrame *e;

        if ((ev->xbutton.button < 4 || ev->xbutton.button > 5) &&
            ((ev->type == ButtonRelease && menu_hide_delay_reached()) ||
             ev->type == ButtonPress))
        {
            if ((e = menu_entry_frame_under(ev->xbutton.x_root,
                                            ev->xbutton.y_root)))
            {
                if (ev->type == ButtonPress) {
                    /* We know this is a new press, so we don't have to
                     * block release events anymore */
                    menu_hide_delay_reset();

                    if (e->frame->child)
                        menu_frame_select(e->frame->child, nullptr, true);
                }
                menu_frame_select(e->frame, e, true);
                if (ev->type == ButtonRelease)
                    menu_entry_frame_execute(e, ev->xbutton.state);
            }
            else
                menu_frame_hide_all();
        }
        ret = true;
    }
    else if (ev->type == KeyPress || ev->type == KeyRelease) {
        guint mods;
        ObMenuFrame *frame;

        /* get the modifiers */
        mods = obt_keyboard_only_modmasks(ev->xkey.state);

        frame = find_active_or_last_menu();
        if (frame == nullptr)
            g_assert_not_reached(); /* there is no active menu */

        /* Allow control while going thru the menu */
        else if (ev->type == KeyPress && (mods & ~ControlMask) == 0) {
            gunichar unikey;
            KeySym sym;

            frame->got_press = true;
            frame->press_keycode = ev->xkey.keycode;
            frame->press_doexec = false;

            sym = obt_keyboard_keypress_to_keysym(ev);

            if (sym == XK_Escape) {
                menu_frame_hide_all();
                ret = true;
            }

            else if (sym == XK_Left) {
                /* Left goes to the parent menu */
                if (frame->parent) {
                    /* remove focus from the child */
                    menu_frame_select(frame, nullptr, true);
                    /* and put it in the parent */
                    menu_frame_select(frame->parent, frame->parent->selected,
                                      true);
                }
                ret = true;
            }

            else if (sym == XK_Right || sym == XK_Return || sym == XK_KP_Enter)
            {
                /* Right and enter goes to the selected submenu.
                   Enter executes instead if it's not on a submenu. */

                if (frame->selected) {
                    const ObMenuEntryType t = frame->selected->entry->type;

                    if (t == OB_MENU_ENTRY_TYPE_SUBMENU) {
                        /* make sure it is visible */
                        menu_frame_select(frame, frame->selected, true);
                        /* move focus to the child menu */
                        menu_frame_select_next(frame->child);
                    }
                    else if (sym != XK_Right) {
                        frame->press_doexec = true;
                    }
                }
                ret = true;
            }

            else if (sym == XK_Up) {
                menu_frame_select_previous(frame);
                ret = true;
            }

            else if (sym == XK_Down) {
                menu_frame_select_next(frame);
                ret = true;
            }

            else if (sym == XK_Home) {
                menu_frame_select_first(frame);
                ret = true;
            }

            else if (sym == XK_End) {
                menu_frame_select_last(frame);
                ret = true;
            }

            /* keyboard accelerator shortcuts. (if it was a valid key) */
            else if (frame->entries &&
                     (unikey =
                      obt_keyboard_keypress_to_unichar(menu_frame_ic(frame),
                                                       ev)))
            {
                GList *start;
                GList *it;
                ObMenuEntryFrame *found = nullptr;
                guint num_found = 0;

                /* start after the selected one */
                start = frame->entries;
                if (frame->selected) {
                    for (it = start; frame->selected != it->data;
                         it = g_list_next(it))
                        g_assert(it != nullptr); /* nothing was selected? */
                    /* next with wraparound */
                    start = g_list_next(it);
                    if (start == nullptr) start = frame->entries;
                }

                it = start;
                do {
                    ObMenuEntryFrame *e = it->data;
                    gunichar entrykey = 0;

                    if (e->entry->type == OB_MENU_ENTRY_TYPE_NORMAL)
                        entrykey = e->entry->data.normal.shortcut;
                    else if (e->entry->type == OB_MENU_ENTRY_TYPE_SUBMENU)
                        entrykey = e->entry->data.submenu.submenu->shortcut;

                    if (unikey == entrykey) {
                        if (found == nullptr) found = e;
                        ++num_found;
                    }

                    /* next with wraparound */
                    it = g_list_next(it);
                    if (it == nullptr) it = frame->entries;
                } while (it != start);

                if (found) {
                    menu_frame_select(frame, found, true);

                    if (num_found == 1) {
                        if (found->entry->type == OB_MENU_ENTRY_TYPE_SUBMENU) {
                            /* move focus to the child menu */
                            menu_frame_select_next(frame->child);
                        }
                        else {
                            frame->press_doexec = true;
                        }
                    }
                    ret = true;
                }
            }
        }

        /* Use KeyRelease events for running things so that the key release
           doesn't get sent to the focused application.

           Allow ControlMask only, and don't bother if the menu is empty */
        else if (ev->type == KeyRelease && (mods & ~ControlMask) == 0) {
            if (frame->press_keycode == ev->xkey.keycode &&
                frame->got_press &&
                frame->press_doexec)
            {
                if (frame->selected)
                    menu_entry_frame_execute(frame->selected, ev->xkey.state);
            }
        }
    }

    return ret;
}

static bool event_look_for_menu_enter(XEvent *ev, gpointer data)
{
    const ObMenuFrame *f = (ObMenuFrame*)data;
    ObMenuEntryFrame *e;
    return ev->type == EnterNotify &&
        (e = g_hash_table_lookup(menu_frame_map, &ev->xcrossing.window)) &&
        e->frame == f && !e->ignore_enters;
}

static void event_handle_menu(ObMenuFrame *frame, XEvent *ev)
{
    ObMenuFrame *f;
    ObMenuEntryFrame *e;

    switch (ev->type) {
    case MotionNotify:
        /* We need to catch MotionNotify in addition to EnterNotify because
           it is possible for the menu to be opened under the mouse cursor, and
           moving the mouse should select the item. */
        if ((e = g_hash_table_lookup(menu_frame_map, &ev->xmotion.window))) {
            if (e->ignore_enters)
                --e->ignore_enters;
            else if (!(f = find_active_menu()) ||
                     f == e->frame ||
                     f->parent == e->frame ||
                     f->child == e->frame)
                menu_frame_select(e->frame, e, false);
        }
        break;
    case EnterNotify:
        if ((e = g_hash_table_lookup(menu_frame_map, &ev->xcrossing.window))) {
            if (e->ignore_enters)
                --e->ignore_enters;
            else if (!(f = find_active_menu()) ||
                     f == e->frame ||
                     f->parent == e->frame ||
                     f->child == e->frame)
                menu_frame_select(e->frame, e, false);
        }
        break;
    case LeaveNotify:
        /* ignore leaves when we're already in the window */
        if (ev->xcrossing.detail == NotifyInferior)
            break;

        if ((e = g_hash_table_lookup(menu_frame_map, &ev->xcrossing.window))) {
            /* check if an EnterNotify event is coming, and if not, then select
               nothing in the menu */
            if (!obt_xqueue_exists_local(event_look_for_menu_enter, e->frame))
                menu_frame_select(e->frame, nullptr, false);
        }
        break;
    }
}

static bool event_handle_user_input(ObClient *client, XEvent *e)
{
    g_assert(e->type == ButtonPress || e->type == ButtonRelease ||
             e->type == MotionNotify || e->type == KeyPress ||
             e->type == KeyRelease);

    if (menu_frame_visible) {
        if (event_handle_menu_input(e))
            /* don't use the event if the menu used it, but if the menu
               didn't use it and it's a keypress that is bound, it will
               close the menu and be used */
            return true;
    }

    /* if the keyboard interactive action uses the event then dont
       use it for bindings. likewise is moveresize uses the event. */
    if (actions_interactive_input_event(e) || moveresize_event(e))
        return true;

    if (moveresize_in_progress)
        /* make further actions work on the client being
           moved/resized */
        client = moveresize_client;

    if (e->type == ButtonPress ||
        e->type == ButtonRelease ||
        e->type == MotionNotify)
    {
        /* the frame may not be "visible" but they can still click on it
           in the case where it is animating before disappearing */
        if (!client || !frame_iconify_animating(client->frame))
            return mouse_event(client, e);
    } else
        return keyboard_event((focus_cycle_target ? focus_cycle_target :
                               (client ? client : focus_client)), e);

    return false;
}

static void focus_delay_dest(gpointer data)
{
    g_free(data);
    focus_delay_timeout_id = 0;
    focus_delay_timeout_client = nullptr;
}

static void unfocus_delay_dest(gpointer data)
{
    g_free(data);
    unfocus_delay_timeout_id = 0;
    unfocus_delay_timeout_client = nullptr;
}

static gboolean focus_delay_func(gpointer data)
{
    ObFocusDelayData *d = data;
    Time old = event_curtime; /* save the curtime */

    event_curtime = d->time;
    event_curserial = d->serial;
    if (client_focus(d->client) && config_focus_raise)
        stacking_raise(CLIENT_AS_WINDOW(d->client));
    event_curtime = old;

    return false; /* no repeat */
}

static gboolean unfocus_delay_func(gpointer data)
{
    ObFocusDelayData *d = data;
    Time old = event_curtime; /* save the curtime */

    event_curtime = d->time;
    event_curserial = d->serial;
    focus_nothing();
    event_curtime = old;

    return false; /* no repeat */
}

static void focus_delay_client_dest(ObClient *client, gpointer data)
{
    if (focus_delay_timeout_client == client)
        g_clear_handle_id(&focus_delay_timeout_id, g_source_remove);
    if (unfocus_delay_timeout_client == client)
        g_clear_handle_id(&unfocus_delay_timeout_id, g_source_remove);
}

void event_halt_focus_delay()
{
    /* ignore all enter events up till the event which caused this to occur */
    if (event_curserial) event_ignore_enter_range(1, event_curserial);
    g_clear_handle_id(&focus_delay_timeout_id, g_source_remove);
    g_clear_handle_id(&unfocus_delay_timeout_id, g_source_remove);
}

gulong event_start_ignore_all_enters()
{
    return NextRequest(obt_display);
}

static void event_ignore_enter_range(gulong start, gulong end)
{
    ObSerialRange *r;

    g_assert(start != 0);
    g_assert(end != 0);

    r = g_new(ObSerialRange, 1);
    r->start = start;
    r->end = end;
    ignore_serials = g_slist_prepend(ignore_serials, r);

    ob_debug_type(OB_DEBUG_FOCUS, "ignoring enters from %lu until %lu",
                  r->start, r->end);

    /* increment the serial so we don't ignore events we weren't meant to */
    OBT_PROP_ERASE(screen_support_win, MOTIF_WM_HINTS);
}

void event_end_ignore_all_enters(gulong start)
{
    /* Use (NextRequest-1) so that we ignore up to the current serial only.
       Inside event_ignore_enter_range, we increment the serial by one, but if
       we ignore that serial too, then any enter events generated by mouse
       movement will be ignored until we create some further network traffic.
       Instead ignore up to NextRequest-1, then when we increment the serial,
       we will be *past* the range of ignored serials */
    event_ignore_enter_range(start, NextRequest(obt_display)-1);
}

static bool is_enter_focus_event_ignored(gulong serial)
{
    GSList *it, *next;

    for (it = ignore_serials; it; it = next) {
        ObSerialRange *r = it->data;

        next = g_slist_next(it);

        if ((glong)(serial - r->end) > 0) {
            /* past the end */
            ignore_serials = g_slist_delete_link(ignore_serials, it);
            g_free(r);
        }
        else if ((glong)(serial - r->start) >= 0)
            return true;
    }
    return false;
}

void event_cancel_all_key_grabs()
{
    if (actions_interactive_act_running()) {
        actions_interactive_cancel_act();
        ob_debug("KILLED interactive action");
    }
    else if (menu_frame_visible) {
        menu_frame_hide_all();
        ob_debug("KILLED open menus");
    }
    else if (moveresize_in_progress) {
        moveresize_end(true);
        ob_debug("KILLED interactive moveresize");
    }
    else if (grab_on_keyboard()) {
        ungrab_keyboard();
        ob_debug("KILLED active grab on keyboard");
    }
    else
        ungrab_passive_key();

    XSync(obt_display, false);
}

bool event_time_after(guint32 t1, guint32 t2)
{
    g_assert(t1 != CurrentTime);
    g_assert(t2 != CurrentTime);

    /*
      Timestamp values wrap around (after about 49.7 days). The server, given
      its current time is represented by timestamp T, always interprets
      timestamps from clients by treating half of the timestamp space as being
      later in time than T.
      - http://tronche.com/gui/x/xlib/input/pointer-grabbing.html
    */

    /* TIME_HALF is not half of the number space of a Time type variable.
     * Rather, it is half the number space of a timestamp value, which is
     * always 32 bits. */
    constexpr guint32 TIME_HALF = 1u << 31;

    if (t2 >= TIME_HALF)
        /* t2 is in the second half so t1 might wrap around and be smaller than
           t2 */
        return t1 >= t2 || t1 < (t2 + TIME_HALF);
    else
        /* t2 is in the first half so t1 has to come after it */
        return t1 >= t2 && t1 < (t2 + TIME_HALF);
}

bool find_timestamp(XEvent *e, gpointer data)
{
    const Time t = event_get_timestamp(e);
    if (t && t >= event_curtime) {
        event_curtime = t;
        return true;
    }
    else
        return false;
}

static Time next_time()
{
    /* Some events don't come with timestamps :(
       ...but we can get one anyways >:) */

    /* Generate a timestamp so there is guaranteed at least one in the queue
       eventually */
    XChangeProperty(obt_display, screen_support_win,
                    OBT_PROP_ATOM(WM_CLASS), OBT_PROP_ATOM(STRING),
                    8, PropModeAppend, nullptr, 0);

    /* Grab the first timestamp available */
    obt_xqueue_exists(find_timestamp, nullptr);

    /*g_assert(event_curtime != CurrentTime);*/

    /* Save the time so we don't have to do this again for this event */
    return event_curtime;
}

Time event_time()
{
    if (event_curtime) return event_curtime;

    return next_time();
}

Time event_source_time()
{
    return event_sourcetime;
}

void event_reset_time()
{
    next_time();
}

void event_update_user_time()
{
    event_last_user_time = event_time();
}

void event_reset_user_time()
{
    event_last_user_time = CurrentTime;
}
