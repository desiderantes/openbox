/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   obt/xml_unittest.c for the Openbox window manager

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

#include "xml.h"

#include <glib.h>
#include <string.h>

typedef struct {
    gint seen_items;
    gchar *last_label;
} ParseState;

static void on_item(xmlNodePtr node, gpointer data)
{
    ParseState *st = data;
    gchar *label = nullptr;

    st->seen_items++;
    if (obt_xml_attr_string(node, "label", &label)) {
        g_free(st->last_label);
        st->last_label = label;
    }
}

static void test_load_mem_and_helpers()
{
    static const char doc[] =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<openbox_test>\n"
        "  <flag>  yes  </flag>\n"
        "  <count> 42 </count>\n"
        "  <text>  hello world  </text>\n"
        "  <item label=\"  first  \" enabled=\"on\" num=\"7\"/>\n"
        "  <item label=\"second\" enabled=\"false\"/>\n"
        "</openbox_test>\n";

    g_autoptr(ObtXmlInst) inst = obt_xml_instance_new();
    g_assert_nonnull(inst);

    g_assert_true(obt_xml_load_mem(inst, doc, (guint)strlen(doc), "openbox_test"));
    g_assert_false(obt_xml_last_error(inst));
    g_assert_nonnull(obt_xml_doc(inst));
    g_assert_nonnull(obt_xml_root(inst));

    xmlNodePtr children = obt_xml_root(inst)->children;

    xmlNodePtr flag = obt_xml_find_node(children, "flag");
    g_assert_nonnull(flag);
    g_assert_true(obt_xml_node_bool(flag));
    g_assert_true(obt_xml_node_contains(flag, "YES"));

    xmlNodePtr count = obt_xml_find_node(children, "count");
    g_assert_nonnull(count);
    g_assert_cmpint(obt_xml_node_int(count), ==, 42);

    xmlNodePtr text = obt_xml_find_node(children, "text");
    g_assert_nonnull(text);
    g_autofree gchar *stripped = obt_xml_node_string(text);
    g_assert_cmpstr(stripped, ==, "hello world");
    g_autofree gchar *raw = obt_xml_node_string_unstripped(text);
    g_assert_cmpstr(raw, ==, "  hello world  ");

    xmlNodePtr item = obt_xml_find_node(children, "item");
    g_assert_nonnull(item);
    bool bval = false;
    gint ival = 0;
    g_assert_true(obt_xml_attr_bool(item, "enabled", &bval));
    g_assert_true(bval);
    g_assert_true(obt_xml_attr_int(item, "num", &ival));
    g_assert_cmpint(ival, ==, 7);
    g_assert_true(obt_xml_attr_contains(item, "label", "FIRST"));

    ParseState st = { 0, nullptr };
    obt_xml_register(inst, "item", on_item, &st);
    obt_xml_tree_from_root(inst);
    g_assert_cmpint(st.seen_items, ==, 2);
    g_assert_cmpstr(st.last_label, ==, "second");
    g_free(st.last_label);

    /* Intentionally rely on g_autoptr(ObtXmlInst) to close the doc without leaking. */
}

static void test_wrong_root_and_parse_error()
{
    static const char wrong_root[] = "<other_root/>";
    static const char malformed[] = "<openbox_test><unclosed></openbox_test>";

    g_autoptr(ObtXmlInst) inst = obt_xml_instance_new();

    g_assert_false(obt_xml_load_mem(inst, wrong_root, (guint)strlen(wrong_root),
                                    "openbox_test"));
    g_assert_false(obt_xml_last_error(inst));

    /* XML_PARSE_RECOVER still parses malformed XML, while recording the error. */
    g_assert_true(obt_xml_load_mem(inst, malformed, (guint)strlen(malformed),
                                   "openbox_test"));
    g_assert_true(obt_xml_last_error(inst));
    g_assert_cmpstr(obt_xml_last_error_file(inst), ==, "<memory>");
    g_assert_cmpint(obt_xml_last_error_line(inst), >=, 1);
    g_assert_nonnull(obt_xml_last_error_message(inst));

    obt_xml_close(inst);

    /* A subsequent clean load clears the previous error without leaking. */
    static const char clean[] = "<openbox_test/>";
    g_assert_true(obt_xml_load_mem(inst, clean, (guint)strlen(clean), "openbox_test"));
    g_assert_false(obt_xml_last_error(inst));
    g_assert_null(obt_xml_last_error_file(inst));
    g_assert_cmpint(obt_xml_last_error_line(inst), ==, -1);
    g_assert_null(obt_xml_last_error_message(inst));
}

static void test_malformed_inputs()
{
    static const char *const unparseable[] = {
        "",
        "   \n\t  ",
        "sh: 1: nonexistent-script: not found\n",
        "<<<>>>",
    };

    g_autoptr(ObtXmlInst) inst = obt_xml_instance_new();

    for (gsize i = 0; i < G_N_ELEMENTS(unparseable); ++i) {
        g_assert_false(obt_xml_load_mem(inst, unparseable[i],
                                        (guint)strlen(unparseable[i]),
                                        "openbox_pipe_menu"));
        /* Must be safe to reuse inst immediately after each failure */
        obt_xml_close(inst);
    }

    /* Truncated tags / attributes / mismatched tags inside a pipe menu: libxml2
       with XML_PARSE_RECOVER either rejects or recovers while recording an error. */
    static const char *const broken_pipe[] = {
        "<openbox_pipe_menu",
        "<openbox_pipe_menu><item label=\"unterminated",
        "<openbox_pipe_menu><item label=\"a\"></separator></openbox_pipe_menu>",
        "<openbox_pipe_menu><item label=\"ok\"/><broken",
    };

    ParseState st = {};
    obt_xml_register(inst, "item", on_item, &st);

    for (gsize i = 0; i < G_N_ELEMENTS(broken_pipe); ++i) {
        bool loaded = obt_xml_load_mem(inst, broken_pipe[i],
                                       (guint)strlen(broken_pipe[i]),
                                       "openbox_pipe_menu");
        g_assert_true(obt_xml_last_error(inst));
        g_assert_nonnull(obt_xml_last_error_message(inst));
        if (loaded) {
            obt_xml_tree_from_root(inst);
            obt_xml_close(inst);
        }
    }

    g_free(st.last_label);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, nullptr);

    g_test_add_func("/obt/xml/load-mem-and-helpers", test_load_mem_and_helpers);
    g_test_add_func("/obt/xml/wrong-root-and-parse-error", test_wrong_root_and_parse_error);
    g_test_add_func("/obt/xml/malformed-inputs", test_malformed_inputs);

    return g_test_run();
}
