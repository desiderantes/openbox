/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   openbox/execute_unittest.cfor the Openbox window manager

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

#include "openbox/actions.h"
#include "openbox/client.h"
#include "openbox/event.h"
#include "openbox/prompt.h"
#include "openbox/screen.h"
#include "openbox/startupnotify.h"

#include <glib.h>

/* Function under test from openbox/actions/execute.c */
gchar *execute_expand_variables(gchar *cmd, ObActionsData *data);

/* Minimal link stubs for unrelated functions in execute.c */
guint screen_desktop = 0;
bool actions_register(const gchar *name, ObActionsDataSetupFunc setup,
                      ObActionsDataFreeFunc free, ObActionsRunFunc run)
{
    return true;
}
bool actions_set_shutdown(const gchar *name, ObActionsShutdownFunc shutdown)
{
    return true;
}
bool actions_set_modifies_focused_window(const gchar *name, bool m)
{
    return true;
}
void client_add_destroy_notify(ObClientCallback func, gpointer data) {}
void client_remove_destroy_notify(ObClientCallback func) {}
void event_cancel_all_key_grabs(void) {}
ObPrompt *prompt_new(const gchar *msg, const gchar *title,
                     const ObPromptAnswer *answers, gint n_answers,
                     gint default_result, gint cancel_result,
                     ObPromptCallback func, ObPromptCleanup cleanup,
                     gpointer data)
{
    return nullptr;
}
void prompt_show(ObPrompt *self, ObClient *parent, bool modal) {}
void prompt_unref(ObPrompt *self) {}
void sn_setup_spawn_environment(const gchar *program, const gchar *name,
                                const gchar *icon_name, const gchar *wmclass,
                                gint desktop) {}
void sn_spawn_cancel(void) {}

static void test_no_variables(void)
{
    ObActionsData data = {};
    gchar *in = g_strdup("xterm -e vim");
    g_autofree gchar *out = execute_expand_variables(in, &data);
    g_assert_cmpstr(out, ==, "xterm -e vim");
}

static void test_expand_all_variables(void)
{
    ObClient client = { .pid = 4242, .window = 0x12345 };
    ObActionsData data = { .client = &client, .x = 640, .y = 480 };

    g_autofree gchar *out = execute_expand_variables(
        g_strdup("tool --pid=$pid --wid=$WID --pos=\"$PoInTeR\""), &data);
    g_assert_cmpstr(out, ==, "tool --pid=4242 --wid=74565 --pos=\"640 480\"");
}

static void test_null_client_defaults_to_zero(void)
{
    ObActionsData data = { .client = nullptr, .x = 10, .y = 20 };

    g_autofree gchar *out = execute_expand_variables(
        g_strdup("$pid/$wid/$pointer"), &data);
    g_assert_cmpstr(out, ==, "0/0/10 20");
}

static void test_edge_cases(void)
{
    ObClient client = { .pid = 7, .window = 9 };
    ObActionsData data = { .client = &client, .x = 1, .y = 2 };

    /* Trailing $, unknown $var, alnum suffix $pid1, and $$pid */
    g_autofree gchar *out = execute_expand_variables(
        g_strdup("$pid1 $unknown $$pid end$"), &data);
    g_assert_cmpstr(out, ==, "$pid1 $unknown $7 end$");
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, nullptr);

    g_test_add_func("/openbox/execute/no-variables", test_no_variables);
    g_test_add_func("/openbox/execute/expand-all", test_expand_all_variables);
    g_test_add_func("/openbox/execute/null-client", test_null_client_defaults_to_zero);
    g_test_add_func("/openbox/execute/edge-cases", test_edge_cases);

    return g_test_run();
}
