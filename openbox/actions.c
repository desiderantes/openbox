/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   actions.c for the Openbox window manager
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

#include "actions.h"
#include <glib/gi18n.h>
#include "grab.h"
#include "screen.h"
#include "event.h"
#include "config.h"
#include "client.h"
#include "focus.h"
#include "openbox.h"
#include "debug.h"

#include "actions/all.h"

static void     actions_definition_ref(ObActionsDefinition *def);
static void     actions_definition_unref(ObActionsDefinition *def);
static bool actions_interactive_begin_act(ObActionsAct *act, guint state);
static void     actions_interactive_end_act();
static ObActionsAct* actions_build_act_from_string(const gchar *name);

static ObActionsAct *interactive_act = nullptr;
static guint         interactive_initial_state = 0;

struct _ObActionsDefinition {
    gchar *name;

    bool canbeinteractive;
    union {
        ObActionsIDataSetupFunc i;
        ObActionsDataSetupFunc n;
    } setup;
    ObActionsDataFreeFunc free;
    ObActionsRunFunc run;
    ObActionsShutdownFunc shutdown;
    bool modifies_focused_window;
    bool can_stop;
};

struct _ObActionsAct {
    ObActionsDefinition *def;
    ObActionsIPreFunc i_pre;
    ObActionsIInputFunc i_input;
    ObActionsICancelFunc i_cancel;
    ObActionsIPostFunc i_post;
    gpointer options;
};

static GSList *registered = nullptr;

void actions_startup(bool reconfig)
{
    if (reconfig) return;

    action_all_startup();
}

void actions_shutdown(bool reconfig)
{
    actions_interactive_cancel_act();

    if (reconfig) return;

    /* free all the registered actions */
    while (registered) {
        ObActionsDefinition *d = registered->data;
        if (d->shutdown) d->shutdown();
        actions_definition_unref(d);
        registered = g_slist_delete_link(registered, registered);
    }
}

ObActionsDefinition* do_register(const gchar *name,
                                 ObActionsDataFreeFunc free,
                                 ObActionsRunFunc run)
{
    GSList *it;
    ObActionsDefinition *def;

    g_assert(run != nullptr);

    for (it = registered; it; it = g_slist_next(it)) {
        def = it->data;
        if (!g_ascii_strcasecmp(name, def->name)) /* already registered */
            return nullptr;
    }

    def = g_rc_box_new0(ObActionsDefinition);
    def->name = g_strdup(name);
    def->free = free;
    def->run = run;
    def->shutdown = nullptr;
    def->modifies_focused_window = true;
    def->can_stop = false;

    registered = g_slist_prepend(registered, def);
    return def;
}

bool actions_register_i(const gchar *name,
                            ObActionsIDataSetupFunc setup,
                            ObActionsDataFreeFunc free,
                            ObActionsRunFunc run)
{
    ObActionsDefinition *def = do_register(name, free, run);
    if (def) {
        def->canbeinteractive = true;
        def->setup.i = setup;
    }
    return def != nullptr;
}

bool actions_register(const gchar *name,
                          ObActionsDataSetupFunc setup,
                          ObActionsDataFreeFunc free,
                          ObActionsRunFunc run)
{
    ObActionsDefinition *def = do_register(name, free, run);
    if (def) {
        def->canbeinteractive = false;
        def->setup.n = setup;
    }
    return def != nullptr;
}

bool actions_set_shutdown(const gchar *name,
                              ObActionsShutdownFunc shutdown)
{
    GSList *it;
    ObActionsDefinition *def;

    for (it = registered; it; it = g_slist_next(it)) {
        def = it->data;
        if (!g_ascii_strcasecmp(name, def->name)) {
            def->shutdown = shutdown;
            return true;
        }
    }
    return false;
}

bool actions_set_modifies_focused_window(const gchar *name,
                                             bool modifies)
{
    GSList *it;
    ObActionsDefinition *def;

    for (it = registered; it; it = g_slist_next(it)) {
        def = it->data;
        if (!g_ascii_strcasecmp(name, def->name)) {
            def->modifies_focused_window = modifies;
            return true;
        }
    }
    return false;
}

bool actions_set_can_stop(const gchar *name,
                              bool can_stop)
{
    GSList *it;
    ObActionsDefinition *def;

    for (it = registered; it; it = g_slist_next(it)) {
        def = it->data;
        if (!g_ascii_strcasecmp(name, def->name)) {
            def->can_stop = can_stop;
            return true;
        }
    }
    return false;
}

static void actions_definition_free(ObActionsDefinition *def)
{
    g_free(def->name);
}

static void actions_definition_ref(ObActionsDefinition *def)
{
    g_return_if_fail(def != nullptr);
    g_rc_box_acquire(def);
}

static void actions_definition_unref(ObActionsDefinition *def)
{
    if (def)
        g_rc_box_release_full(def, (GDestroyNotify)actions_definition_free);
}

static ObActionsAct* actions_build_act_from_string(const gchar *name)
{
    GSList *it;
    ObActionsDefinition *def = nullptr;
    ObActionsAct *act = nullptr;

    /* find the requested action */
    for (it = registered; it; it = g_slist_next(it)) {
        def = it->data;
        if (!g_ascii_strcasecmp(name, def->name))
            break;
        def = nullptr;
    }

    /* if we found the action */
    if (def) {
        act = g_rc_box_new0(ObActionsAct);
        act->def = def;
        actions_definition_ref(act->def);
    } else
        g_message(_("Invalid action \"%s\" requested. No such action exists."),
                  name);

    return act;
}

ObActionsAct* actions_parse_string(const gchar *name)
{
    ObActionsAct *act = nullptr;

    if ((act = actions_build_act_from_string(name))) {
        if (act->def->canbeinteractive) {
            if (act->def->setup.i)
                act->options = act->def->setup.i(nullptr,
                                                 &act->i_pre,
                                                 &act->i_input,
                                                 &act->i_cancel,
                                                 &act->i_post);
        }
        else {
            if (act->def->setup.n)
                act->options = act->def->setup.n(nullptr);
        }
    }
                

    return act;
}

ObActionsAct* actions_parse(xmlNodePtr node)
{
    gchar *name;
    ObActionsAct *act = nullptr;

    if (obt_xml_attr_string(node, "name", &name)) {
        if ((act = actions_build_act_from_string(name))) {
            /* there is more stuff to parse here */
            if (act->def->canbeinteractive) {
                if (act->def->setup.i)
                    act->options = act->def->setup.i(node->children,
                                                     &act->i_pre,
                                                     &act->i_input,
                                                     &act->i_cancel,
                                                     &act->i_post);
            }
            else {
                if (act->def->setup.n)
                    act->options = act->def->setup.n(node->children);
            }
        }
        g_free(name);
    }

    return act;
}

bool actions_act_is_interactive(ObActionsAct *act)
{
    return act->i_input != nullptr;
}

static void actions_act_free(ObActionsAct *act)
{
    /* free the action specific options */
    if (act->def->free)
        act->def->free(act->options);
    /* unref the definition */
    actions_definition_unref(act->def);
}

void actions_act_ref(ObActionsAct *act)
{
    g_return_if_fail(act != nullptr);
    g_rc_box_acquire(act);
}

void actions_act_unref(ObActionsAct *act)
{
    if (act)
        g_rc_box_release_full(act, (GDestroyNotify)actions_act_free);
}

static void actions_setup_data(ObActionsData *data,
                               ObUserAction uact,
                               guint state,
                               gint x,
                               gint y,
                               gint button,
                               ObFrameContext con,
                               struct _ObClient *client)
{
    data->uact = uact;
    data->state = state;
    data->x = x;
    data->y = y;
    data->button = button;
    data->context = con;
    data->client = client;
}

void actions_run_acts(GSList *acts,
                      ObUserAction uact,
                      guint state,
                      gint x,
                      gint y,
                      gint button,
                      ObFrameContext con,
                      struct _ObClient *client)
{
    GSList *it;
    bool update_user_time;

    /* Don't allow saving the initial state when running things from the
       menu */
    if (uact == OB_USER_ACTION_MENU_SELECTION)
        state = 0;
    /* If x and y are < 0 then use the current pointer position */
    if (x < 0 && y < 0)
        screen_pointer_pos(&x, &y);

    update_user_time = false;
    for (it = acts; it; it = g_slist_next(it)) {
        ObActionsData data;
        ObActionsAct *act = it->data;
        bool ok = true;

        actions_setup_data(&data, uact, state, x, y, button, con, client);

        /* if they have the same run function, then we'll assume they are
           cooperating and not cancel eachother out */
        if (!interactive_act || interactive_act->def->run != act->def->run) {
            if (actions_act_is_interactive(act)) {
                /* cancel the old one */
                if (interactive_act)
                    actions_interactive_cancel_act();
                if (act->i_pre)
                    if (!act->i_pre(state, act->options))
                        act->i_input = nullptr; /* remove the interactivity */
            }
            /* check again cuz it might have been cancelled */
            if (actions_act_is_interactive(act))
                ok = actions_interactive_begin_act(act, state);
        }

        /* fire the action's run function with this data */
        if (ok) {
            if (!act->def->run(&data, act->options)) {
                if (actions_act_is_interactive(act)) {
                    actions_interactive_end_act();
                }
                if (client && client == focus_client &&
                    act->def->modifies_focused_window)
                {
                    update_user_time = true;
                }
            } else {
                /* make sure its interactive or allowed to stop
                   if it returned TRUE */
                g_assert(act->i_input || act->def->can_stop);

                /* no actions are run after the interactive one */
                break;
            }
        }
    }
    if (update_user_time)
        event_update_user_time();
}

bool actions_interactive_act_running(void)
{
    return interactive_act != nullptr;
}

void actions_interactive_cancel_act(void)
{
    if (interactive_act) {
        if (interactive_act->i_cancel)
            interactive_act->i_cancel(interactive_act->options);
        actions_interactive_end_act();
    }
}

static bool actions_interactive_begin_act(ObActionsAct *act, guint state)
{
    if (grab_keyboard()) {
        interactive_act = act;
        actions_act_ref(interactive_act);

        interactive_initial_state = state;

        /* if using focus_delay, stop the timer now so that focus doesn't go
           moving on us, which would kill the action */
        event_halt_focus_delay();

        return true;
    }
    else
        return false;
}

static void actions_interactive_end_act(void)
{
    if (interactive_act) {
        ObActionsAct *ia = interactive_act;

        /* set this to NULL first so the i_post() function can't cause this to
           get called again (if it decides it wants to cancel any ongoing
           interactive action). */
        interactive_act = nullptr;

        ungrab_keyboard();

        if (ia->i_post)
            ia->i_post(ia->options);

        actions_act_unref(ia);
    }
}

bool actions_interactive_input_event(XEvent *e)
{
    bool used = false;
    if (interactive_act) {
        if (!interactive_act->i_input(interactive_initial_state, e,
                                      grab_input_context(),
                                      interactive_act->options, &used))
        {
            used = true; /* if it cancelled the action then it has to of
                            been used */
            actions_interactive_end_act();
        }
    }
    return used;
}

void actions_client_move(ObActionsData *data, bool start)
{
    static gulong ignore_start = 0;
    if (start)
        ignore_start = event_start_ignore_all_enters();
    else if (config_focus_follow &&
             data->context != OB_FRAME_CONTEXT_CLIENT)
    {
        if (data->uact == OB_USER_ACTION_MOUSE_PRESS) {
            struct _ObClient *c;

            /* usually this is sorta redundant, but with a press action
               that moves windows our from under the cursor, the enter
               event will come as a GrabNotify which is ignored, so this
               makes a fake enter event

               don't do this if there is a grab on the pointer.  enter events
               are ignored during a grab, so don't force fake ones when they
               should be ignored
            */
            if (!grab_on_pointer()) {
                if ((c = client_under_pointer()) && c != data->client) {
                    ob_debug_type(OB_DEBUG_FOCUS,
                                  "Generating fake enter because we did a "
                                  "mouse-event action");
                    event_enter_client(c);
                }
                else if (!c && c != data->client) {
                    ob_debug_type(OB_DEBUG_FOCUS,
                                  "Generating fake leave because we did a "
                                  "mouse-event action");
                    event_leave_client(data->client);
                }
            }
        }
        else if (!data->button && !config_focus_under_mouse)
            event_end_ignore_all_enters(ignore_start);
    }
}
