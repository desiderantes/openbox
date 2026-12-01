#include "openbox/actions.h"
#include "openbox/event.h"
#include "openbox/stacking.h"
#include "openbox/window.h"
#include "openbox/focus_cycle.h"
#include "openbox/openbox.h"
#include "openbox/misc.h"
#include <glib/gi18n.h>
#include "obt/keyboard.h"

typedef struct {
    bool interactive;
    bool dialog;
    bool dock_windows;
    bool desktop_windows;
    ObDirection direction;
    bool bar;
    bool raise;
    GSList *actions;
} Options;

static bool cycling = false;

static gpointer setup_func(xmlNodePtr node);
static gpointer setup_cycle_func(xmlNodePtr node,
                                 ObActionsIPreFunc *pre,
                                 ObActionsIInputFunc *input,
                                 ObActionsICancelFunc *cancel,
                                 ObActionsIPostFunc *post);
static gpointer setup_target_func(xmlNodePtr node);
static void     free_func(gpointer options);
static bool run_func(ObActionsData *data, gpointer options);
static bool i_input_func(guint initial_state,
                             XEvent *e,
                             ObtIC *ic,
                             gpointer options,
                             bool *used);
static void     i_cancel_func(gpointer options);

static void     end_cycle(bool cancel, guint state, Options *o);

/* 3.4-compatibility */
static gpointer setup_north_cycle_func(xmlNodePtr node,
                                       ObActionsIPreFunc *pre,
                                       ObActionsIInputFunc *in,
                                       ObActionsICancelFunc *c,
                                       ObActionsIPostFunc *post);
static gpointer setup_south_cycle_func(xmlNodePtr node,
                                       ObActionsIPreFunc *pre,
                                       ObActionsIInputFunc *in,
                                       ObActionsICancelFunc *c,
                                       ObActionsIPostFunc *post);
static gpointer setup_east_cycle_func(xmlNodePtr node,
                                      ObActionsIPreFunc *pre,
                                      ObActionsIInputFunc *in,
                                      ObActionsICancelFunc *c,
                                      ObActionsIPostFunc *post);
static gpointer setup_west_cycle_func(xmlNodePtr node,
                                      ObActionsIPreFunc *pre,
                                      ObActionsIInputFunc *in,
                                      ObActionsICancelFunc *c,
                                      ObActionsIPostFunc *post);
static gpointer setup_northwest_cycle_func(xmlNodePtr node,
                                           ObActionsIPreFunc *pre,
                                           ObActionsIInputFunc *in,
                                           ObActionsICancelFunc *c,
                                           ObActionsIPostFunc *post);
static gpointer setup_northeast_cycle_func(xmlNodePtr node,
                                           ObActionsIPreFunc *pre,
                                           ObActionsIInputFunc *in,
                                           ObActionsICancelFunc *c,
                                           ObActionsIPostFunc *post);
static gpointer setup_southwest_cycle_func(xmlNodePtr node,
                                           ObActionsIPreFunc *pre,
                                           ObActionsIInputFunc *in,
                                           ObActionsICancelFunc *c,
                                           ObActionsIPostFunc *post);
static gpointer setup_southeast_cycle_func(xmlNodePtr node,
                                           ObActionsIPreFunc *pre,
                                           ObActionsIInputFunc *in,
                                           ObActionsICancelFunc *c,
                                           ObActionsIPostFunc *post);
static gpointer setup_north_target_func(xmlNodePtr node);
static gpointer setup_south_target_func(xmlNodePtr node);
static gpointer setup_east_target_func(xmlNodePtr node);
static gpointer setup_west_target_func(xmlNodePtr node);
static gpointer setup_northwest_target_func(xmlNodePtr node);
static gpointer setup_northeast_target_func(xmlNodePtr node);
static gpointer setup_southwest_target_func(xmlNodePtr node);
static gpointer setup_southeast_target_func(xmlNodePtr node);

void action_directionalwindows_startup(void)
{
    actions_register_i("DirectionalCycleWindows", setup_cycle_func, free_func,
                       run_func);
    actions_register("DirectionalTargetWindow", setup_target_func, free_func,
                     run_func);
    /* 3.4-compatibility */
    actions_register_i("DirectionalFocusNorth", setup_north_cycle_func,
                       free_func, run_func);
    actions_register_i("DirectionalFocusSouth", setup_south_cycle_func,
                       free_func, run_func);
    actions_register_i("DirectionalFocusWest", setup_west_cycle_func,
                       free_func, run_func);
    actions_register_i("DirectionalFocusEast", setup_east_cycle_func,
                       free_func, run_func);
    actions_register_i("DirectionalFocusNorthWest", setup_northwest_cycle_func,
                       free_func, run_func);
    actions_register_i("DirectionalFocusNorthEast", setup_northeast_cycle_func,
                       free_func, run_func);
    actions_register_i("DirectionalFocusSouthWest", setup_southwest_cycle_func,
                       free_func, run_func);
    actions_register_i("DirectionalFocusSouthEast", setup_southeast_cycle_func,
                       free_func, run_func);
    actions_register("DirectionalTargetNorth", setup_north_target_func,
                     free_func, run_func);
    actions_register("DirectionalTargetSouth", setup_south_target_func,
                     free_func, run_func);
    actions_register("DirectionalTargetWest", setup_west_target_func,
                     free_func, run_func);
    actions_register("DirectionalTargetEast", setup_east_target_func,
                     free_func, run_func);
    actions_register("DirectionalTargetNorthWest", setup_northwest_target_func,
                     free_func, run_func);
    actions_register("DirectionalTargetNorthEast", setup_northeast_target_func,
                     free_func, run_func);
    actions_register("DirectionalTargetSouthWest", setup_southwest_target_func,
                     free_func, run_func);
    actions_register("DirectionalTargetSouthEast", setup_southeast_target_func,
                     free_func, run_func);
}

static gpointer setup_func(xmlNodePtr node)
{
    xmlNodePtr n;
    Options *o;

    o = g_new0(Options, 1);
    o->dialog = true;
    o->bar = true;

    if ((n = obt_xml_find_node(node, "dialog")))
        o->dialog = obt_xml_node_bool(n);
    if ((n = obt_xml_find_node(node, "bar")))
        o->bar = obt_xml_node_bool(n);
    if ((n = obt_xml_find_node(node, "raise")))
        o->raise = obt_xml_node_bool(n);
    if ((n = obt_xml_find_node(node, "panels")))
        o->dock_windows = obt_xml_node_bool(n);
    if ((n = obt_xml_find_node(node, "desktop")))
        o->desktop_windows = obt_xml_node_bool(n);
    if ((n = obt_xml_find_node(node, "direction"))) {
        gchar *s = obt_xml_node_string(n);
        if (!g_ascii_strcasecmp(s, "north") ||
            !g_ascii_strcasecmp(s, "up"))
            o->direction = OB_DIRECTION_NORTH;
        else if (!g_ascii_strcasecmp(s, "northwest"))
            o->direction = OB_DIRECTION_NORTHWEST;
        else if (!g_ascii_strcasecmp(s, "northeast"))
            o->direction = OB_DIRECTION_NORTHEAST;
        else if (!g_ascii_strcasecmp(s, "west") ||
                 !g_ascii_strcasecmp(s, "left"))
            o->direction = OB_DIRECTION_WEST;
        else if (!g_ascii_strcasecmp(s, "east") ||
                 !g_ascii_strcasecmp(s, "right"))
            o->direction = OB_DIRECTION_EAST;
        else if (!g_ascii_strcasecmp(s, "south") ||
                 !g_ascii_strcasecmp(s, "down"))
            o->direction = OB_DIRECTION_SOUTH;
        else if (!g_ascii_strcasecmp(s, "southwest"))
            o->direction = OB_DIRECTION_SOUTHWEST;
        else if (!g_ascii_strcasecmp(s, "southeast"))
            o->direction = OB_DIRECTION_SOUTHEAST;
        g_free(s);
    }

    if ((n = obt_xml_find_node(node, "finalactions"))) {
        xmlNodePtr m;

        m = obt_xml_find_node(n->children, "action");
        while (m) {
            ObActionsAct *action = actions_parse(m);
            if (action) o->actions = g_slist_append(o->actions, action);
            m = obt_xml_find_node(m->next, "action");
        }
    }
    else {
        o->actions = g_slist_prepend(o->actions,
                                     actions_parse_string("Focus"));
        o->actions = g_slist_prepend(o->actions,
                                     actions_parse_string("Raise"));
        o->actions = g_slist_prepend(o->actions,
                                     actions_parse_string("Unshade"));
    }

    return o;
}

static gpointer setup_cycle_func(xmlNodePtr node,
                                 ObActionsIPreFunc *pre,
                                 ObActionsIInputFunc *input,
                                 ObActionsICancelFunc *cancel,
                                 ObActionsIPostFunc *post)
{
    Options *o = setup_func(node);
    o->interactive = true;
    *input = i_input_func;
    *cancel = i_cancel_func;
    return o;
}

static gpointer setup_target_func(xmlNodePtr node)
{
    Options *o = setup_func(node);
    o->interactive = false;
    return o;
}

static void free_func(gpointer options)
{
    Options *o = options;

    g_slist_free_full(o->actions, (GDestroyNotify)actions_act_unref);

    g_free(o);
}

static bool run_func(ObActionsData *data, gpointer options)
{
    Options *o = options;

    if (!o->interactive)
        end_cycle(false, data->state, o);
    else {
        struct _ObClient *ft;

        ft = focus_directional_cycle(o->direction,
                                     o->dock_windows,
                                     o->desktop_windows,
                                     true,
                                     o->bar,
                                     o->dialog,
                                     false, false);
        cycling = true;

        stacking_restore();
        if (o->raise && ft) stacking_temp_raise(CLIENT_AS_WINDOW(ft));
    }

    return o->interactive;
}

static bool i_input_func(guint initial_state,
                             XEvent *e,
                             ObtIC *ic,
                             gpointer options,
                             bool *used)
{
    guint mods, initial_mods;

    initial_mods = obt_keyboard_only_modmasks(initial_state);
    mods = obt_keyboard_only_modmasks(e->xkey.state);
    if (e->type == KeyRelease) {
        /* remove from the state the mask of the modifier key being
           released, if it is a modifier key being released that is */
        mods &= ~obt_keyboard_keyevent_to_modmask(e);
    }

    if (e->type == KeyPress) {
        KeySym sym = obt_keyboard_keypress_to_keysym(e);

        /* Escape cancels no matter what */
        if (sym == XK_Escape) {
            end_cycle(true, e->xkey.state, options);
            return false;
        }

        /* There were no modifiers and they pressed enter */
        else if ((sym == XK_Return || sym == XK_KP_Enter) && !initial_mods) {
            end_cycle(false, e->xkey.state, options);
            return false;
        }
    }
    /* They released the modifiers */
    else if (e->type == KeyRelease && initial_mods && !(mods & initial_mods)) {
        end_cycle(false, e->xkey.state, options);
        return false;
    }

    return true;
}

static void i_cancel_func(gpointer options)
{
    /* we get cancelled when we move focus, but we're not cycling anymore, so
       just ignore that */
    if (cycling)
        end_cycle(true, 0, options);
}

static void end_cycle(bool cancel, guint state, Options *o)
{
    struct _ObClient *ft;

    ft = focus_directional_cycle(o->direction,
                                 o->dock_windows,
                                 o->desktop_windows,
                                 o->interactive,
                                 o->bar,
                                 o->dialog,
                                 true, cancel);
    cycling = false;

    if (ft)
        actions_run_acts(o->actions, OB_USER_ACTION_KEYBOARD_KEY,
                         state, -1, -1, 0, OB_FRAME_CONTEXT_NONE, ft);

    stacking_restore();
}

/* 3.4-compatibility */
static gpointer setup_north_cycle_func(xmlNodePtr node,
                                       ObActionsIPreFunc *pre,
                                       ObActionsIInputFunc *input,
                                       ObActionsICancelFunc *cancel,
                                       ObActionsIPostFunc *post)
{
    Options *o = setup_cycle_func(node, pre, input, cancel, post);
    o->direction = OB_DIRECTION_NORTH;
    return o;
}

static gpointer setup_south_cycle_func(xmlNodePtr node,
                                       ObActionsIPreFunc *pre,
                                       ObActionsIInputFunc *input,
                                       ObActionsICancelFunc *cancel,
                                       ObActionsIPostFunc *post)
{
    Options *o = setup_cycle_func(node, pre, input, cancel, post);
    o->direction = OB_DIRECTION_SOUTH;
    return o;
}

static gpointer setup_east_cycle_func(xmlNodePtr node,
                                      ObActionsIPreFunc *pre,
                                      ObActionsIInputFunc *input,
                                      ObActionsICancelFunc *cancel,
                                      ObActionsIPostFunc *post)
{
    Options *o = setup_cycle_func(node, pre, input, cancel, post);
    o->direction = OB_DIRECTION_EAST;
    return o;
}

static gpointer setup_west_cycle_func(xmlNodePtr node,
                                      ObActionsIPreFunc *pre,
                                      ObActionsIInputFunc *input,
                                      ObActionsICancelFunc *cancel,
                                      ObActionsIPostFunc *post)
{
    Options *o = setup_cycle_func(node, pre, input, cancel, post);
    o->direction = OB_DIRECTION_WEST;
    return o;
}

static gpointer setup_northwest_cycle_func(xmlNodePtr node,
                                           ObActionsIPreFunc *pre,
                                           ObActionsIInputFunc *input,
                                           ObActionsICancelFunc *cancel,
                                           ObActionsIPostFunc *post)
{
    Options *o = setup_cycle_func(node, pre, input, cancel, post);
    o->direction = OB_DIRECTION_NORTHWEST;
    return o;
}

static gpointer setup_northeast_cycle_func(xmlNodePtr node,
                                           ObActionsIPreFunc *pre,
                                           ObActionsIInputFunc *input,
                                           ObActionsICancelFunc *cancel,
                                           ObActionsIPostFunc *post)
{
    Options *o = setup_cycle_func(node, pre, input, cancel, post);
    o->direction = OB_DIRECTION_EAST;
    return o;
}

static gpointer setup_southwest_cycle_func(xmlNodePtr node,
                                           ObActionsIPreFunc *pre,
                                           ObActionsIInputFunc *input,
                                           ObActionsICancelFunc *cancel,
                                           ObActionsIPostFunc *post)
{
    Options *o = setup_cycle_func(node, pre, input, cancel, post);
    o->direction = OB_DIRECTION_SOUTHWEST;
    return o;
}

static gpointer setup_southeast_cycle_func(xmlNodePtr node,
                                           ObActionsIPreFunc *pre,
                                           ObActionsIInputFunc *input,
                                           ObActionsICancelFunc *cancel,
                                           ObActionsIPostFunc *post)
{
    Options *o = setup_cycle_func(node, pre, input, cancel, post);
    o->direction = OB_DIRECTION_SOUTHEAST;
    return o;
}

static gpointer setup_north_target_func(xmlNodePtr node)
{
    Options *o = setup_target_func(node);
    o->direction = OB_DIRECTION_NORTH;
    return o;
}

static gpointer setup_south_target_func(xmlNodePtr node)
{
    Options *o = setup_target_func(node);
    o->direction = OB_DIRECTION_SOUTH;
    return o;
}

static gpointer setup_east_target_func(xmlNodePtr node)
{
    Options *o = setup_target_func(node);
    o->direction = OB_DIRECTION_EAST;
    return o;
}

static gpointer setup_west_target_func(xmlNodePtr node)
{
    Options *o = setup_target_func(node);
    o->direction = OB_DIRECTION_WEST;
    return o;
}

static gpointer setup_northwest_target_func(xmlNodePtr node)
{
    Options *o = setup_target_func(node);
    o->direction = OB_DIRECTION_NORTHWEST;
    return o;
}

static gpointer setup_northeast_target_func(xmlNodePtr node)
{
    Options *o = setup_target_func(node);
    o->direction = OB_DIRECTION_NORTHEAST;
    return o;
}

static gpointer setup_southwest_target_func(xmlNodePtr node)
{
    Options *o = setup_target_func(node);
    o->direction = OB_DIRECTION_SOUTHWEST;
    return o;
}

static gpointer setup_southeast_target_func(xmlNodePtr node)
{
    Options *o = setup_target_func(node);
    o->direction = OB_DIRECTION_SOUTHEAST;
    return o;
}

