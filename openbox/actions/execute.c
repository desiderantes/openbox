#include "openbox/actions.h"
#include "openbox/event.h"
#include "openbox/startupnotify.h"
#include "openbox/client.h"
#include "openbox/prompt.h"
#include "openbox/screen.h"
#include "obt/paths.h"
#include <glib/gi18n.h>

#include <stdlib.h>

typedef struct {
    gchar   *cmd;
    bool sn;
    gchar   *sn_name;
    gchar   *sn_icon;
    gchar   *sn_wmclass;
    gchar   *prompt;
    ObActionsData *data;
} Options;

static gpointer setup_func(xmlNodePtr node);
static void     free_func(gpointer options);
static bool run_func(ObActionsData *data, gpointer options);
static void shutdown_func();
static void client_dest(ObClient *client, gpointer data);

static GSList *prompt_opts = nullptr;

void action_execute_startup()
{
    actions_register("Execute", setup_func, free_func, run_func);
    actions_set_shutdown("Execute", shutdown_func);
    actions_set_modifies_focused_window("Execute", false);

    client_add_destroy_notify(client_dest, nullptr);
}

static void client_dest(ObClient *client, gpointer data)
{
    GSList *it;

    for (it = prompt_opts; it; it = g_slist_next(it)) {
        Options *o = it->data;
        if (o->data->client == client)
            o->data->client = nullptr;
    }
}

static gpointer setup_func(xmlNodePtr node)
{
    xmlNodePtr n;
    Options *o;

    o = g_new0(Options, 1);

    if ((n = obt_xml_find_node(node, "command")) ||
        (n = obt_xml_find_node(node, "execute")))
    {
        gchar *s = obt_xml_node_string(n);
        o->cmd = obt_paths_expand_tilde(s);
        g_free(s);
    }

    if ((n = obt_xml_find_node(node, "prompt")))
        o->prompt = obt_xml_node_string(n);

    if ((n = obt_xml_find_node(node, "startupnotify"))) {
        xmlNodePtr m;
        if ((m = obt_xml_find_node(n->children, "enabled")))
            o->sn = obt_xml_node_bool(m);
        if ((m = obt_xml_find_node(n->children, "name")))
            o->sn_name = obt_xml_node_string(m);
        if ((m = obt_xml_find_node(n->children, "icon")))
            o->sn_icon = obt_xml_node_string(m);
        if ((m = obt_xml_find_node(n->children, "wmclass")))
            o->sn_wmclass = obt_xml_node_string(m);
    }
    return o;
}

static void shutdown_func()
{
    client_remove_destroy_notify(client_dest);
}

static void free_func(gpointer options)
{
    Options *o = options;

    if (o) {
        prompt_opts = g_slist_remove(prompt_opts, o);

        g_free(o->cmd);
        g_free(o->sn_name);
        g_free(o->sn_icon);
        g_free(o->sn_wmclass);
        g_free(o->prompt);
        g_free(o->data);
        g_free(o);
    }
}

static Options* dup_options(Options *in, ObActionsData *data)
{
    Options *o = g_new(Options, 1);
    o->cmd = g_strdup(in->cmd);
    o->sn = in->sn;
    o->sn_name = g_strdup(in->sn_name);
    o->sn_icon = g_strdup(in->sn_icon);
    o->sn_wmclass = g_strdup(in->sn_wmclass);
    o->prompt = nullptr;
    o->data = g_new(ObActionsData, 1);
    memcpy(o->data, data, sizeof(ObActionsData));
    return o;
}

static bool prompt_cb(ObPrompt *p, gint result, gpointer options)
{
    Options *o = options;
    if (result)
        run_func(o->data, o);
    return true; /* call the cleanup func */
}

static void prompt_cleanup(ObPrompt *p, gpointer options)
{
    prompt_unref(p);
    free_func(options);
}

/* Replace occurrences of $variables */
gchar* execute_expand_variables(gchar* cmd, ObActionsData* data)
{
    gchar *c, *before = cmd;
    g_autoptr(GString) expand = nullptr;

    while ((c = strchr(before, '$'))) {
        if (!expand)
            expand = g_string_new(nullptr);

        g_string_append_len(expand, before, c - before);

        if ((c[1] == 'p' || c[1] == 'P') &&
            (c[2] == 'i' || c[2] == 'I') &&
            (c[3] == 'd' || c[3] == 'D') &&
            !g_ascii_isalnum(c[4]))
        {
            /* found $pid */
            g_string_append_printf(expand, "%u",
                                   data->client ? data->client->pid : 0);
            before = c + 4; /* 4 = strlen("$pid") */
        }
        else if ((c[1] == 'w' || c[1] == 'W') &&
                 (c[2] == 'i' || c[2] == 'I') &&
                 (c[3] == 'd' || c[3] == 'D') &&
                 !g_ascii_isalnum(c[4]))
        {
            /* found $wid */
            g_string_append_printf(expand, "%lu",
                                   data->client ? data->client->window : 0);
            before = c + 4; /* 4 = strlen("$wid") */
        }
        else if ((c[1] == 'p' || c[1] == 'P') &&
                 (c[2] == 'o' || c[2] == 'O') &&
                 (c[3] == 'i' || c[3] == 'I') &&
                 (c[4] == 'n' || c[4] == 'N') &&
                 (c[5] == 't' || c[5] == 'T') &&
                 (c[6] == 'e' || c[6] == 'E') &&
                 (c[7] == 'r' || c[7] == 'R') &&
                 !g_ascii_isalnum(c[8]))
        {
            /* found $pointer */
            g_string_append_printf(expand, "%u %u", data->x, data->y);
            before = c + 8; /* 8 = strlen("$pointer") */
        }
        else {
            /* found something unknown, copy the $ and continue */
            g_string_append_c(expand, '$');
            before = c + 1; /* 1 = strlen("$") */
        }
    }

    if (expand) {
        /* add on the end of the string after the last replacement */
        g_string_append(expand, before);

        /* replace the command with the expanded one */
        g_free(cmd);
        cmd = g_string_free(g_steal_pointer(&expand), false);
    }
    return cmd;
}

/* Always return FALSE because its not interactive */
static bool run_func(ObActionsData *data, gpointer options)
{
    g_autoptr(GError) e = nullptr;
    g_auto(GStrv) argv = nullptr;
    g_autofree gchar *cmd = nullptr;
    Options *o = options;

    if (!o->cmd) return false;

    if (o->prompt) {
        ObPrompt *p;
        Options *ocp;
        ObPromptAnswer answers[] = {
            { _("No"), 0 },
            { _("Yes"), 1 }
        };

        ocp = dup_options(options, data);
        p = prompt_new(o->prompt, _("Execute"), answers, 2, 0, 0,
                       prompt_cb, prompt_cleanup, ocp);
        prompt_show(p, nullptr, false);

        return false;
    }

    cmd = g_filename_from_utf8(o->cmd, -1, nullptr, nullptr, nullptr);
    if (!cmd) {
        g_message(_("Failed to convert the path \"%s\" from utf8"), o->cmd);
        return false;
    }

    cmd = execute_expand_variables(cmd, data);

    /* If there is a keyboard grab going on then we need to cancel
       it so the application can grab things */
    if (data->uact != OB_USER_ACTION_MENU_SELECTION &&
        data->uact != OB_USER_ACTION_KEYBOARD_KEY_NO_REPEAT)
        event_cancel_all_key_grabs();

    if (!g_shell_parse_argv(cmd, nullptr, &argv, &e)) {
        g_message("%s", e->message);
    }
    else {
        g_autofree gchar *program = nullptr;
        bool ok;

        if (o->sn) {
            program = g_path_get_basename(argv[0]);
            /* sets up the environment */
            sn_setup_spawn_environment(program, o->sn_name, o->sn_icon,
                                       o->sn_wmclass,
                                       /* launch it on the current desktop */
                                       screen_desktop);
        }

        ok = g_spawn_async(nullptr, argv, nullptr,
                           G_SPAWN_SEARCH_PATH |
                           G_SPAWN_DO_NOT_REAP_CHILD,
                           nullptr, nullptr, nullptr, &e);
        if (!ok) {
            g_message("%s", e->message);
        }

        if (o->sn) {
            if (!ok) sn_spawn_cancel();
            g_unsetenv("DESKTOP_STARTUP_ID");
        }
    }

    return false;
}
