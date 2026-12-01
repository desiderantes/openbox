#include "openbox/actions.h"
#include "openbox/openbox.h"
#include "openbox/prompt.h"
#include "openbox/session.h"
#include <glib/gi18n.h>

typedef struct {
    bool prompt;
} Options;

static gpointer setup_func(xmlNodePtr node);
static void free_func(gpointer o);
static bool run_func(ObActionsData *data, gpointer options);

void action_exit_startup(void)
{
    actions_register("Exit", setup_func, free_func, run_func);
    actions_register("SessionLogout", setup_func, free_func, run_func);
}

static gpointer setup_func(xmlNodePtr node)
{
    xmlNodePtr n;
    Options *o;

    o = g_new0(Options, 1);
    o->prompt = true;

    if ((n = obt_xml_find_node(node, "prompt")))
        o->prompt = obt_xml_node_bool(n);

    return o;
}

static void free_func(gpointer o)
{
    g_free(o);
}

static void do_exit(void)
{
    if (session_connected())
        session_request_logout(false);
    else
        ob_exit(0);
}

static bool prompt_cb(ObPrompt *p, gint result, gpointer data)
{
    if (result)
        do_exit();
    return true; /* call the cleanup func */
}

static void prompt_cleanup(ObPrompt *p, gpointer data)
{
    prompt_unref(p);
}


/* Always return FALSE because its not interactive */
static bool run_func(ObActionsData *data, gpointer options)
{
    Options *o = options;

    if (o->prompt) {
        ObPrompt *p;
        ObPromptAnswer answers[] = {
            { _("Cancel"), 0 },
            { _("Exit"), 1 }
        };

        if (session_connected())
            p = prompt_new(_("Are you sure you want to log out?"),
                           _("Log Out"),
                           answers, 2, 0, 0, prompt_cb, prompt_cleanup, nullptr);
        else
            p = prompt_new(_("Are you sure you want to exit Openbox?"),
                           _("Exit Openbox"),
                           answers, 2, 0, 0, prompt_cb, prompt_cleanup, nullptr);

        prompt_show(p, nullptr, false);
    }
    else
        do_exit();

    return false;
}
