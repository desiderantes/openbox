/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   libsn/sn.h for the Openbox window manager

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

#pragma once

#include <glib.h>
#include <stdint.h>
#include <xcb/xcb.h>

typedef enum {
    SN_MSG_INVALID = 0,
    SN_MSG_NEW,
    SN_MSG_CHANGE,
    SN_MSG_REMOVE,
} SnMsgType;

typedef struct {
    SnMsgType type;
    gchar *id;
    gchar *name;
    gchar *description;
    gchar *icon;
    gchar *bin;
    gchar *wmclass;
    gint desktop;        /* -1 if unset */
    gint screen;         /* -1 if unset */
    bool has_timestamp;
    guint32 timestamp;
} SnMessage;

#define SN_MESSAGE_INIT ((SnMessage){ .type = SN_MSG_INVALID, .desktop = -1, .screen = -1 })

typedef struct _SnReassembler SnReassembler;

/* Message lifecycle, parsing, and serialization (Startup Notification 0.1) */
void sn_message_init(SnMessage *msg);
void sn_message_clear(SnMessage *msg);
[[nodiscard]] bool sn_message_parse(const gchar *text, SnMessage *out);
[[nodiscard]] gchar *sn_message_format(const SnMessage *msg);

/* Startup ID helpers */
[[nodiscard]] gchar *sn_id_generate(const gchar *launcher, const gchar *program,
                                    guint32 timestamp);
[[nodiscard]] bool sn_id_extract_timestamp(const gchar *id, guint32 *out_ts);

/* Per-sender 20-byte ClientMessage chunk reassembler */
[[nodiscard]] SnReassembler *sn_reassembler_new(void);
void sn_reassembler_free(SnReassembler *r);
[[nodiscard]] gchar *sn_reassembler_feed(SnReassembler *r, uint32_t sender_win,
                                         bool is_begin, const char data[20]);

/* XCB broadcast helper (_NET_STARTUP_INFO_BEGIN / _NET_STARTUP_INFO) */
void sn_xcb_broadcast(xcb_connection_t *conn, xcb_window_t root,
                      xcb_window_t sender_win, xcb_atom_t atom_begin,
                      xcb_atom_t atom_cont, const gchar *msg);

G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC(SnMessage, sn_message_clear)
G_DEFINE_AUTOPTR_CLEANUP_FUNC(SnReassembler, sn_reassembler_free)
