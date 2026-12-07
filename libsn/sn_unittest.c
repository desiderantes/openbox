/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   libsn/sn_unittest.c for the Openbox window manager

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

#include <glib.h>
#include <string.h>

static void test_id_timestamp(void)
{
    guint32 ts = 0;
    g_assert_true(
        sn_id_extract_timestamp("openbox/xterm/123-1-host_TIME98765", &ts));
    g_assert_cmpuint(ts, ==, 98765);

    g_assert_false(sn_id_extract_timestamp("openbox/xterm/123-1-host", &ts));
    g_assert_false(sn_id_extract_timestamp("openbox/xterm_TIMEabc", &ts));
    g_assert_false(sn_id_extract_timestamp(nullptr, &ts));

    g_autofree gchar *gen = sn_id_generate("openbox", "/usr/bin/foo bar", 54321);
    g_assert_nonnull(gen);
    g_assert_true(sn_id_extract_timestamp(gen, &ts));
    g_assert_cmpuint(ts, ==, 54321);
}

static void test_parse_new_message(void)
{
    SnMessage msg;
    const gchar *raw =
        "new: ID=\"openbox/app/1-1-h_TIME4242\" NAME=\"My \\\"Quoted\\\" App\" "
        "BIN=\"/usr/bin/my\\\\app\" WMCLASS=MyApp SCREEN=0 DESKTOP=2";

    g_assert_true(sn_message_parse(raw, &msg));
    g_assert_cmpint(msg.type, ==, SN_MSG_NEW);
    g_assert_cmpstr(msg.id, ==, "openbox/app/1-1-h_TIME4242");
    g_assert_cmpstr(msg.name, ==, "My \"Quoted\" App");
    g_assert_cmpstr(msg.bin, ==, "/usr/bin/my\\app");
    g_assert_cmpstr(msg.wmclass, ==, "MyApp");
    g_assert_cmpint(msg.screen, ==, 0);
    g_assert_cmpint(msg.desktop, ==, 2);
    g_assert_true(msg.has_timestamp);
    g_assert_cmpuint(msg.timestamp, ==, 4242);
    sn_message_clear(&msg);
}

static void test_parse_change_remove_and_edges(void)
{
    SnMessage msg;
    g_assert_true(sn_message_parse(
        "change: ID=\"seq-1_TIME100\" TIMESTAMP=5555 DESKTOP=3", &msg));
    g_assert_cmpint(msg.type, ==, SN_MSG_CHANGE);
    g_assert_cmpint(msg.desktop, ==, 3);
    g_assert_true(msg.has_timestamp);
    g_assert_cmpuint(msg.timestamp, ==, 5555);
    sn_message_clear(&msg);

    g_assert_true(sn_message_parse("remove: ID=\"seq-1_TIME100\"", &msg));
    g_assert_cmpint(msg.type, ==, SN_MSG_REMOVE);
    g_assert_cmpstr(msg.id, ==, "seq-1_TIME100");
    sn_message_clear(&msg);

    /* Unquoted escaped space + empty value */
    g_assert_true(
        sn_message_parse("new: ID=seq-2 EMPTY= NAME=Hello\\ World", &msg));
    g_assert_cmpstr(msg.id, ==, "seq-2");
    g_assert_cmpstr(msg.name, ==, "Hello World");
    sn_message_clear(&msg);
}

static void test_parse_invalid_messages(void)
{
    SnMessage msg;
    g_assert_false(sn_message_parse(nullptr, &msg));
    g_assert_false(sn_message_parse("", &msg));
    g_assert_false(sn_message_parse("unknown: ID=\"x\"", &msg));
    g_assert_false(sn_message_parse("new: NAME=\"no-id\"", &msg));
    g_assert_false(sn_message_parse("new: BADTOKEN", &msg));
    g_assert_false(sn_message_parse("new: ID=\"unterminated", &msg));
}

static void test_format_roundtrip(void)
{
    SnMessage in;
    sn_message_init(&in);
    in.type = SN_MSG_NEW;
    in.id = "openbox/demo/9-1-host_TIME777";
    in.name = "Demo \"App\"";
    in.description = "Running demo";
    in.icon = "demo-icon";
    in.bin = "demo\\bin";
    in.wmclass = "DemoClass";
    in.screen = 0;
    in.desktop = 1;
    in.has_timestamp = true;
    in.timestamp = 777;

    g_autofree gchar *formatted = sn_message_format(&in);
    g_assert_nonnull(formatted);

    SnMessage out;
    g_assert_true(sn_message_parse(formatted, &out));
    g_assert_cmpint(out.type, ==, SN_MSG_NEW);
    g_assert_cmpstr(out.id, ==, in.id);
    g_assert_cmpstr(out.name, ==, in.name);
    g_assert_cmpstr(out.description, ==, in.description);
    g_assert_cmpstr(out.icon, ==, in.icon);
    g_assert_cmpstr(out.bin, ==, in.bin);
    g_assert_cmpstr(out.wmclass, ==, in.wmclass);
    g_assert_cmpint(out.screen, ==, 0);
    g_assert_cmpint(out.desktop, ==, 1);
    g_assert_cmpuint(out.timestamp, ==, 777);
    sn_message_clear(&out);

    SnMessage rm;
    sn_message_init(&rm);
    rm.type = SN_MSG_REMOVE;
    rm.id = in.id;
    g_autofree gchar *rm_str = sn_message_format(&rm);
    g_assert_true(sn_message_parse(rm_str, &out));
    g_assert_cmpint(out.type, ==, SN_MSG_REMOVE);
    g_assert_cmpstr(out.id, ==, in.id);
    sn_message_clear(&out);
}

static void test_reassembler_interleaved(void)
{
    SnReassembler *r = sn_reassembler_new();
    const char *msg_a = "new: ID=\"sender-a/1\" NAME=\"Alpha App\" DESKTOP=1";
    const char *msg_b = "remove: ID=\"sender-b/2\"";

    char c_a0[20] = {}, c_a1[20] = {}, c_a2[20] = {};
    memcpy(c_a0, msg_a, 20);
    memcpy(c_a1, msg_a + 20, 20);
    memcpy(c_a2, msg_a + 40, strlen(msg_a) - 40 + 1);

    char c_b0[20] = {}, c_b1[20] = {};
    memcpy(c_b0, msg_b, 20);
    memcpy(c_b1, msg_b + 20, strlen(msg_b) - 20 + 1);

    /* Interleave chunks from two distinct senders */
    g_assert_null(sn_reassembler_feed(r, 0x100, true, c_a0));
    g_assert_null(sn_reassembler_feed(r, 0x200, true, c_b0));
    g_assert_null(sn_reassembler_feed(r, 0x100, false, c_a1));

    g_autofree gchar *got_b = sn_reassembler_feed(r, 0x200, false, c_b1);
    g_assert_cmpstr(got_b, ==, msg_b);

    g_autofree gchar *got_a = sn_reassembler_feed(r, 0x100, false, c_a2);
    g_assert_cmpstr(got_a, ==, msg_a);

    /* Stray continuation without begin is ignored */
    g_assert_null(sn_reassembler_feed(r, 0x999, false, c_b1));

    sn_reassembler_free(r);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, nullptr);
    g_test_add_func("/libsn/id_timestamp", test_id_timestamp);
    g_test_add_func("/libsn/parse_new_message", test_parse_new_message);
    g_test_add_func("/libsn/parse_change_remove_and_edges",
                    test_parse_change_remove_and_edges);
    g_test_add_func("/libsn/parse_invalid_messages",
                    test_parse_invalid_messages);
    g_test_add_func("/libsn/format_roundtrip", test_format_roundtrip);
    g_test_add_func("/libsn/reassembler_interleaved",
                    test_reassembler_interleaved);
    return g_test_run();
}
