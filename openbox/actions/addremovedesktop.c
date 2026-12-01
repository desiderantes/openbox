#include "openbox/actions.h"
#include "openbox/screen.h"
#include <glib.h>

typedef struct {
    bool current;
    bool add;
} Options;

static gpointer setup_func(xmlNodePtr node);
static gpointer setup_add_func(xmlNodePtr node);
static gpointer setup_remove_func(xmlNodePtr node);
static void free_func(gpointer o);
static bool run_func(ObActionsData *data, gpointer options);
/* 3.4-compatibility */
static gpointer setup_addcurrent_func(xmlNodePtr node);
static gpointer setup_addlast_func(xmlNodePtr node);
static gpointer setup_removecurrent_func(xmlNodePtr node);
static gpointer setup_removelast_func(xmlNodePtr node);

void action_addremovedesktop_startup(void)
{
    actions_register("AddDesktop", setup_add_func, free_func, run_func);
    actions_register("RemoveDesktop", setup_remove_func, free_func, run_func);

    /* 3.4-compatibility */
    actions_register("AddDesktopLast", setup_addlast_func,
                     free_func, run_func);
    actions_register("RemoveDesktopLast", setup_removelast_func,
                     free_func, run_func);
    actions_register("AddDesktopCurrent", setup_addcurrent_func,
                     free_func, run_func);
    actions_register("RemoveDesktopCurrent", setup_removecurrent_func,
                     free_func, run_func);
}

static gpointer setup_func(xmlNodePtr node)
{
    xmlNodePtr n;
    Options *o;

    o = g_new0(Options, 1);

    if ((n = obt_xml_find_node(node, "where"))) {
        gchar *s = obt_xml_node_string(n);
        if (!g_ascii_strcasecmp(s, "last"))
            o->current = false;
        else if (!g_ascii_strcasecmp(s, "current"))
            o->current = true;
        g_free(s);
    }

    return o;
}

static gpointer setup_add_func(xmlNodePtr node)
{
    Options *o = setup_func(node);
    o->add = true;
    return o;
}

static gpointer setup_remove_func(xmlNodePtr node)
{
    Options *o = setup_func(node);
    o->add = false;
    return o;
}

static void free_func(gpointer o)
{
    g_free(o);
}

/* Always return FALSE because its not interactive */
static bool run_func(ObActionsData *data, gpointer options)
{
    Options *o = options;

    actions_client_move(data, true);

    if (o->add)
        screen_add_desktop(o->current);
    else
        screen_remove_desktop(o->current);

    actions_client_move(data, false);

    return false;
}

/* 3.4-compatibility */
static gpointer setup_addcurrent_func(xmlNodePtr node)
{
    Options *o = setup_add_func(node);
    o->current = true;
    return o;
}

static gpointer setup_addlast_func(xmlNodePtr node)
{
    Options *o = setup_add_func(node);
    o->current = false;
    return o;
}

static gpointer setup_removecurrent_func(xmlNodePtr node)
{
    Options *o = setup_remove_func(node);
    o->current = true;
    return o;
}

static gpointer setup_removelast_func(xmlNodePtr node)
{
    Options *o = setup_remove_func(node);
    o->current = false;
    return o;
}
