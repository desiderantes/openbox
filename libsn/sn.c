/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   libsn/sn.c for the Openbox window manager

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

#include "sn.h"

#include <string.h>
#include <unistd.h>

#define SN_MAX_MSG_LEN 65536

struct _SnReassembler {
    GHashTable *buffers; /* uint32_t sender_win -> GString* */
};

static guint32 sn_id_seq = 0;

void sn_message_init(SnMessage *msg)
{
    *msg = (SnMessage){
        .type = SN_MSG_INVALID,
        .desktop = -1,
        .screen = -1,
    };
}

void sn_message_clear(SnMessage *msg)
{
    g_clear_pointer(&msg->id, g_free);
    g_clear_pointer(&msg->name, g_free);
    g_clear_pointer(&msg->description, g_free);
    g_clear_pointer(&msg->icon, g_free);
    g_clear_pointer(&msg->bin, g_free);
    g_clear_pointer(&msg->wmclass, g_free);
    sn_message_init(msg);
}

bool sn_id_extract_timestamp(const gchar *id, guint32 *out_ts)
{
    if (!id)
        return false;
    const gchar *p = g_strrstr(id, "_TIME");
    if (!p)
        return false;
    guint64 v = 0;
    if (!g_ascii_string_to_unsigned(p + 5, 10, 0, G_MAXUINT32, &v, nullptr))
        return false;
    *out_ts = (guint32)v;
    return true;
}

gchar *sn_id_generate(const gchar *launcher, const gchar *program,
                      guint32 timestamp)
{
    g_autofree gchar *safe_prog = g_strdup(program ? program : "app");
    for (gchar *p = safe_prog; *p; ++p) {
        if (*p == '/' || g_ascii_isspace(*p) || *p == '"' || *p == '\\')
            *p = '-';
    }

    char host[128] = "localhost";
    gethostname(host, sizeof(host) - 1);
    host[sizeof(host) - 1] = '\0';

    return g_strdup_printf("%s/%s/%ld-%u-%s_TIME%u",
                           launcher ? launcher : "launcher", safe_prog,
                           (long)getpid(), ++sn_id_seq, host, timestamp);
}

/* Startup Notification 0.1 wire message grammar (W3C EBNF):
 *
 *   Message       ::= S? MsgType ':' ( S Pair )* S?
 *   MsgType       ::= 'new' | 'change' | 'remove'
 *   Pair          ::= Key '=' Value
 *   Key           ::= KeyChar+
 *   Value         ::= QuotedValue | UnquotedValue
 *   QuotedValue   ::= '"' ( Escape | QuotedChar )* '"'
 *   UnquotedValue ::= ( Escape | UnquotedChar )*
 *   Escape        ::= '\' AnyChar
 *   KeyChar       ::= [^=#x09#x0A#x0D#x20]
 *   QuotedChar    ::= [^"\]
 *   UnquotedChar  ::= [^#x09#x0A#x0D#x20\]
 *   AnyChar       ::= [#x01-#x10FFFF]
 *   S             ::= [#x09#x0A#x0D#x20]+
 *
 * Example:
 *   new: ID="openbox/app/123-1-host_TIME42" NAME="My \"App\"" SCREEN=0 DESKTOP=1
 */
static bool sn_next_kv(const gchar **cursor, gchar **out_key, gchar **out_val)
{
    const gchar *p = *cursor;
    while (g_ascii_isspace(*p))
        ++p;
    if (*p == '\0')
        return false;

    const gchar *eq = strchr(p, '=');
    if (!eq || eq == p)
        return false;
    for (const gchar *k = p; k < eq; ++k) {
        if (g_ascii_isspace(*k))
            return false;
    }

    g_autofree gchar *key = g_strndup(p, (gsize)(eq - p));
    p = eq + 1;

    GString *val = g_string_new(nullptr);
    if (*p == '"') {
        ++p;
        while (*p && *p != '"') {
            if (*p == '\\' && p[1] != '\0')
                ++p;
            g_string_append_c(val, *p++);
        }
        if (*p != '"') {
            g_string_free(val, TRUE);
            return false;
        }
        ++p;
    } else {
        while (*p && !g_ascii_isspace(*p)) {
            if (*p == '\\' && p[1] != '\0')
                ++p;
            g_string_append_c(val, *p++);
        }
    }

    *cursor = p;
    *out_key = g_steal_pointer(&key);
    *out_val = g_string_free(val, FALSE);
    return true;
}

bool sn_message_parse(const gchar *text, SnMessage *out)
{
    sn_message_init(out);

    if (!text)
        return false;

    const gchar *p = text;
    while (g_ascii_isspace(*p))
        ++p;

    if (g_str_has_prefix(p, "new:")) {
        out->type = SN_MSG_NEW;
        p += 4;
    } else if (g_str_has_prefix(p, "change:")) {
        out->type = SN_MSG_CHANGE;
        p += 7;
    } else if (g_str_has_prefix(p, "remove:")) {
        out->type = SN_MSG_REMOVE;
        p += 7;
    } else {
        return false;
    }

    while (*p) {
        while (g_ascii_isspace(*p))
            ++p;
        if (*p == '\0')
            break;

        g_autofree gchar *key = nullptr;
        g_autofree gchar *val = nullptr;
        if (!sn_next_kv(&p, &key, &val)) {
            sn_message_clear(out);
            return false;
        }

        if (g_str_equal(key, "ID")) {
            g_free(out->id);
            out->id = g_steal_pointer(&val);
        } else if (g_str_equal(key, "NAME")) {
            g_free(out->name);
            out->name = g_steal_pointer(&val);
        } else if (g_str_equal(key, "DESCRIPTION")) {
            g_free(out->description);
            out->description = g_steal_pointer(&val);
        } else if (g_str_equal(key, "ICON")) {
            g_free(out->icon);
            out->icon = g_steal_pointer(&val);
        } else if (g_str_equal(key, "BIN")) {
            g_free(out->bin);
            out->bin = g_steal_pointer(&val);
        } else if (g_str_equal(key, "WMCLASS")) {
            g_free(out->wmclass);
            out->wmclass = g_steal_pointer(&val);
        } else if (g_str_equal(key, "DESKTOP")) {
            gint64 v = 0;
            if (g_ascii_string_to_signed(val, 10, -1, G_MAXINT, &v, nullptr))
                out->desktop = (gint)v;
        } else if (g_str_equal(key, "SCREEN")) {
            gint64 v = 0;
            if (g_ascii_string_to_signed(val, 10, -1, G_MAXINT, &v, nullptr))
                out->screen = (gint)v;
        } else if (g_str_equal(key, "TIMESTAMP")) {
            guint64 v = 0;
            if (g_ascii_string_to_unsigned(val, 10, 0, G_MAXUINT32, &v, nullptr)) {
                out->timestamp = (guint32)v;
                out->has_timestamp = true;
            }
        }
    }

    if (!out->id || out->id[0] == '\0') {
        sn_message_clear(out);
        return false;
    }

    if (!out->has_timestamp && sn_id_extract_timestamp(out->id, &out->timestamp))
        out->has_timestamp = true;

    return true;
}

static void append_quoted_kv(GString *s, const gchar *key, const gchar *val)
{
    if (!val)
        return;
    g_string_append_c(s, ' ');
    g_string_append(s, key);
    g_string_append(s, "=\"");
    for (const gchar *p = val; *p; ++p) {
        if (*p == '\\' || *p == '"')
            g_string_append_c(s, '\\');
        g_string_append_c(s, *p);
    }
    g_string_append_c(s, '"');
}

gchar *sn_message_format(const SnMessage *msg)
{
    if (!msg || !msg->id || msg->id[0] == '\0')
        return nullptr;

    const gchar *prefix = nullptr;
    switch (msg->type) {
    case SN_MSG_NEW:
        prefix = "new:";
        break;
    case SN_MSG_CHANGE:
        prefix = "change:";
        break;
    case SN_MSG_REMOVE:
        prefix = "remove:";
        break;
    case SN_MSG_INVALID:
        return nullptr;
    }

    GString *s = g_string_new(prefix);
    append_quoted_kv(s, "ID", msg->id);
    if (msg->type != SN_MSG_REMOVE) {
        append_quoted_kv(s, "NAME", msg->name);
        append_quoted_kv(s, "DESCRIPTION", msg->description);
        append_quoted_kv(s, "ICON", msg->icon);
        append_quoted_kv(s, "BIN", msg->bin);
        append_quoted_kv(s, "WMCLASS", msg->wmclass);
        if (msg->screen >= 0)
            g_string_append_printf(s, " SCREEN=%d", msg->screen);
        if (msg->desktop >= 0)
            g_string_append_printf(s, " DESKTOP=%d", msg->desktop);
        if (msg->has_timestamp)
            g_string_append_printf(s, " TIMESTAMP=%u", msg->timestamp);
    }
    return g_string_free(s, FALSE);
}

static void gstring_destroy(gpointer data)
{
    g_string_free(data, TRUE);
}

SnReassembler *sn_reassembler_new(void)
{
    SnReassembler *r = g_new0(SnReassembler, 1);
    r->buffers = g_hash_table_new_full(g_direct_hash, g_direct_equal, nullptr,
                                       gstring_destroy);
    return r;
}

void sn_reassembler_free(SnReassembler *r)
{
    if (!r)
        return;
    g_hash_table_destroy(r->buffers);
    g_free(r);
}

gchar *sn_reassembler_feed(SnReassembler *r, uint32_t sender_win, bool is_begin,
                           const char data[20])
{
    if (!r || !data)
        return nullptr;

    gpointer key = GUINT_TO_POINTER(sender_win);
    GString *buf = nullptr;

    if (is_begin) {
        buf = g_string_sized_new(64);
        g_hash_table_replace(r->buffers, key, buf);
    } else {
        buf = g_hash_table_lookup(r->buffers, key);
        if (!buf)
            return nullptr;
    }

    gsize len = 0;
    bool complete = false;
    for (gsize i = 0; i < 20; ++i) {
        if (data[i] == '\0') {
            complete = true;
            break;
        }
        ++len;
    }

    if (buf->len + len > SN_MAX_MSG_LEN) {
        g_hash_table_remove(r->buffers, key);
        return nullptr;
    }

    g_string_append_len(buf, data, (gssize)len);

    if (complete) {
        gchar *out = g_strdup(buf->str);
        g_hash_table_remove(r->buffers, key);
        return out;
    }

    return nullptr;
}

void sn_xcb_broadcast(xcb_connection_t *conn, xcb_window_t root,
                      xcb_window_t sender_win, xcb_atom_t atom_begin,
                      xcb_atom_t atom_cont, const gchar *msg)
{
    if (!conn || !msg || sender_win == XCB_WINDOW_NONE)
        return;

    const gsize total = strlen(msg) + 1; /* include NUL terminator */
    gsize offset = 0;
    bool first = true;

    while (offset < total) {
        xcb_client_message_event_t ev = {
            .response_type = XCB_CLIENT_MESSAGE,
            .format = 8,
            .window = sender_win,
            .type = first ? atom_begin : atom_cont,
        };
        const gsize chunk = MIN((gsize)20, total - offset);
        memcpy(ev.data.data8, msg + offset, chunk);
        xcb_send_event(conn, 0, root, XCB_EVENT_MASK_PROPERTY_CHANGE,
                       (const char *)&ev);
        offset += chunk;
        first = false;
    }
    xcb_flush(conn);
}
