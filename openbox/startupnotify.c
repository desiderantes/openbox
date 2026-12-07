/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   startupnotify.c for the Openbox window manager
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

#include "startupnotify.h"
#include "event.h"
#include "openbox.h"
#include "screen.h"
#include "libsn/sn.h"
#include "obt/display.h"
#include "obt/prop.h"
#include "obt/xqueue.h"

#include <glib/gi18n.h>
#include <string.h>
#include <xcb/xcb.h>

constexpr guint SN_TIMEOUT_MS = 20000;

typedef struct {
    gchar *id;
    gchar *name;
    gchar *bin;
    gchar *wmclass;
    gint desktop;
    Time timestamp;
    guint timeout_id;
} ObStartupSequence;

static GSList *sn_waits = nullptr;
static SnReassembler *sn_reassembler = nullptr;
static xcb_window_t sn_sender_win = XCB_WINDOW_NONE;
static gchar *sn_last_launched_id = nullptr;

static void sequence_free(ObStartupSequence *seq)
{
    if (!seq)
        return;
    g_clear_handle_id(&seq->timeout_id, g_source_remove);
    g_free(seq->id);
    g_free(seq->name);
    g_free(seq->bin);
    g_free(seq->wmclass);
    g_free(seq);
}

static ObStartupSequence *sequence_find(const gchar *id)
{
    if (!id)
        return nullptr;
    for (GSList *it = sn_waits; it; it = g_slist_next(it)) {
        ObStartupSequence *seq = it->data;
        if (strcmp(id, seq->id) == 0)
            return seq;
    }
    return nullptr;
}

static void sn_broadcast(const SnMessage *msg)
{
    if (!obt_xcb_conn || sn_sender_win == XCB_WINDOW_NONE)
        return;
    g_autofree gchar *wire = sn_message_format(msg);
    if (!wire)
        return;
    sn_xcb_broadcast(obt_xcb_conn, (xcb_window_t)obt_root(ob_screen),
                     sn_sender_win,
                     (xcb_atom_t)OBT_PROP_ATOM(NET_STARTUP_INFO_BEGIN),
                     (xcb_atom_t)OBT_PROP_ATOM(NET_STARTUP_INFO), wire);
}

static void sn_broadcast_remove(const gchar *id)
{
    SnMessage rm = SN_MESSAGE_INIT;
    rm.type = SN_MSG_REMOVE;
    rm.id = (gchar *)id;
    sn_broadcast(&rm);
}

static gboolean sn_wait_timeout(gpointer data)
{
    ObStartupSequence *seq = data;
    seq->timeout_id = 0;
    sn_waits = g_slist_remove(sn_waits, seq);
    sequence_free(seq);
    screen_set_root_cursor();
    return G_SOURCE_REMOVE;
}

static void sequence_apply_msg(ObStartupSequence *seq, SnMessage *msg)
{
    if (msg->name) {
        g_free(seq->name);
        seq->name = g_steal_pointer(&msg->name);
    }
    if (msg->bin) {
        g_free(seq->bin);
        seq->bin = g_steal_pointer(&msg->bin);
    }
    if (msg->wmclass) {
        g_free(seq->wmclass);
        seq->wmclass = g_steal_pointer(&msg->wmclass);
    }
    if (msg->desktop >= 0)
        seq->desktop = msg->desktop;
    if (msg->has_timestamp)
        seq->timestamp = (Time)msg->timestamp;
}

static void sn_dispatch_message(const gchar *text)
{
    g_auto(SnMessage) msg = SN_MESSAGE_INIT;
    if (!sn_message_parse(text, &msg))
        return;

    if (msg.screen >= 0 && msg.screen != ob_screen)
        return;

    bool change = false;

    switch (msg.type) {
    case SN_MSG_NEW: {
        ObStartupSequence *seq = sequence_find(msg.id);
        if (!seq) {
            seq = g_new0(ObStartupSequence, 1);
            seq->id = g_steal_pointer(&msg.id);
            seq->desktop = -1;
            seq->timestamp = CurrentTime;
            sn_waits = g_slist_prepend(sn_waits, seq);
            seq->timeout_id = g_timeout_add(SN_TIMEOUT_MS, sn_wait_timeout, seq);
        }
        sequence_apply_msg(seq, &msg);
        change = true;
        break;
    }
    case SN_MSG_CHANGE: {
        ObStartupSequence *seq = sequence_find(msg.id);
        if (seq) {
            sequence_apply_msg(seq, &msg);
            change = true;
        }
        break;
    }
    case SN_MSG_REMOVE: {
        ObStartupSequence *seq = sequence_find(msg.id);
        if (seq) {
            sn_waits = g_slist_remove(sn_waits, seq);
            sequence_free(seq);
            change = true;
        }
        break;
    }
    case SN_MSG_INVALID:
        break;
    }

    if (change)
        screen_set_root_cursor();
}

static void sn_handler(const XEvent *e, gpointer data)
{
    if (e->type != ClientMessage || e->xclient.format != 8)
        return;

    const Atom mt = e->xclient.message_type;
    const bool is_begin = (mt == OBT_PROP_ATOM(NET_STARTUP_INFO_BEGIN));
    const bool is_cont = (mt == OBT_PROP_ATOM(NET_STARTUP_INFO));
    if (!is_begin && !is_cont)
        return;

    g_autofree gchar *msg = sn_reassembler_feed(
        sn_reassembler, (uint32_t)e->xclient.window, is_begin, e->xclient.data.b);
    if (msg)
        sn_dispatch_message(msg);
}

void sn_startup(bool reconfig)
{
    if (reconfig)
        return;

    sn_reassembler = sn_reassembler_new();

    sn_sender_win = xcb_generate_id(obt_xcb_conn);
    xcb_create_window(obt_xcb_conn, 0, sn_sender_win,
                      (xcb_window_t)obt_root(ob_screen), -100, -100, 1, 1, 0,
                      XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT, 0,
                      nullptr);

    obt_xqueue_add_callback(sn_handler, nullptr);
}

void sn_shutdown(bool reconfig)
{
    if (reconfig)
        return;

    obt_xqueue_remove_callback(sn_handler, nullptr);

    g_clear_slist(&sn_waits, (GDestroyNotify)sequence_free);
    g_clear_pointer(&sn_reassembler, sn_reassembler_free);
    g_clear_pointer(&sn_last_launched_id, g_free);

    if (sn_sender_win != XCB_WINDOW_NONE) {
        xcb_destroy_window(obt_xcb_conn, sn_sender_win);
        sn_sender_win = XCB_WINDOW_NONE;
    }

    screen_set_root_cursor();
}

bool sn_app_starting(void)
{
    return sn_waits != nullptr;
}

Time sn_app_started(const gchar *id, const gchar *wmclass, const gchar *name)
{
    Time t = CurrentTime;

    if (!id && !wmclass)
        return t;

    for (GSList *it = sn_waits; it; it = g_slist_next(it)) {
        ObStartupSequence *seq = it->data;
        bool found = false;

        if (id && seq->id) {
            if (strcmp(seq->id, id) == 0)
                found = true;
        } else if (seq->wmclass) {
            found = (wmclass && strcmp(seq->wmclass, wmclass) == 0) ||
                    (name && strcmp(seq->wmclass, name) == 0);
        } else if (seq->bin) {
            found = (wmclass && g_ascii_strcasecmp(seq->bin, wmclass) == 0) ||
                    (name && g_ascii_strcasecmp(seq->bin, name) == 0);
        }

        if (found) {
            t = seq->timestamp;
            sn_broadcast_remove(seq->id);
            sn_waits = g_slist_remove(sn_waits, seq);
            sequence_free(seq);
            screen_set_root_cursor();
            break;
        }
    }

    return t;
}

bool sn_get_desktop(gchar *id, guint *desktop)
{
    ObStartupSequence *seq;

    if (id && (seq = sequence_find(id)) && seq->desktop >= 0) {
        *desktop = (guint)seq->desktop;
        return true;
    }
    return false;
}

void sn_setup_spawn_environment(const gchar *program, const gchar *name,
                                const gchar *icon_name, const gchar *wmclass,
                                gint desktop)
{
    const Time ts = event_time();
    g_autofree gchar *desc = g_strdup_printf(_("Running %s"), program);
    g_autofree gchar *id = sn_id_generate("openbox", program, (guint32)ts);

    SnMessage msg = SN_MESSAGE_INIT;
    msg.type = SN_MSG_NEW;
    msg.id = id;
    msg.name = (gchar *)(name ? name : program);
    msg.description = desc;
    msg.icon = (gchar *)(icon_name ? icon_name : program);
    msg.bin = (gchar *)program;
    msg.wmclass = (gchar *)wmclass;
    msg.screen = ob_screen;
    msg.desktop =
        (desktop >= 0 && (guint)desktop < screen_num_desktops) ? desktop : -1;
    msg.has_timestamp = (ts != CurrentTime);
    msg.timestamp = (guint32)ts;

    sn_broadcast(&msg);

    g_free(sn_last_launched_id);
    sn_last_launched_id = g_strdup(id);

    g_setenv("DESKTOP_STARTUP_ID", id, true);
}

void sn_spawn_cancel(void)
{
    if (sn_last_launched_id) {
        sn_broadcast_remove(sn_last_launched_id);
        g_clear_pointer(&sn_last_launched_id, g_free);
    }
}
