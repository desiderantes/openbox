#include "openbox/actions.h"
#include "openbox/client.h"
#include "openbox/screen.h"
#include "openbox/frame.h"
#include "openbox/config.h"

enum {
    CURRENT_MONITOR = -1,
    ALL_MONITORS = -2,
    NEXT_MONITOR = -3,
    PREV_MONITOR = -4
};

typedef struct {
    GravityCoord x;
    GravityCoord y;
    gint w;
    gint w_denom;
    gint h;
    gint h_denom;
    gint monitor;
    gchar *monitor_name;
    bool w_sets_client_size;
    bool h_sets_client_size;
} Options;

static gpointer setup_func(xmlNodePtr node);
static void free_func(gpointer o);
static bool run_func(ObActionsData *data, gpointer options);
/* 3.4-compatibility */
static gpointer setup_center_func(xmlNodePtr node);

void action_moveresizeto_startup()
{
    actions_register("MoveResizeTo", setup_func, free_func, run_func);
    /* 3.4-compatibility */
    actions_register("MoveToCenter", setup_center_func, free_func, run_func);
}

static gpointer setup_func(xmlNodePtr node)
{
    xmlNodePtr n;
    Options *o;

    o = g_new0(Options, 1);
    o->x.pos = G_MININT;
    o->y.pos = G_MININT;
    o->w = G_MININT;
    o->h = G_MININT;
    o->monitor = CURRENT_MONITOR;

    if ((n = obt_xml_find_node(node, "x")))
        config_parse_gravity_coord(n, &o->x);

    if ((n = obt_xml_find_node(node, "y")))
        config_parse_gravity_coord(n, &o->y);

    if ((n = obt_xml_find_node(node, "width"))) {
        gchar *s = obt_xml_node_string(n);
        if (g_ascii_strcasecmp(s, "current") != 0)
            config_parse_relative_number(s, &o->w, &o->w_denom);
        g_free(s);

        obt_xml_attr_bool(n, "client", &o->w_sets_client_size);
    }
    if ((n = obt_xml_find_node(node, "height"))) {
        gchar *s = obt_xml_node_string(n);
        if (g_ascii_strcasecmp(s, "current") != 0)
            config_parse_relative_number(s, &o->h, &o->h_denom);
        g_free(s);

        obt_xml_attr_bool(n, "client", &o->h_sets_client_size);
    }

    if ((n = obt_xml_find_node(node, "monitor"))) {
        gchar *s = obt_xml_node_string(n);
        gint mon_idx;
        if (g_ascii_strcasecmp(s, "current") != 0) {
            if (!g_ascii_strcasecmp(s, "all"))
                o->monitor = ALL_MONITORS;
            else if(!g_ascii_strcasecmp(s, "next"))
                o->monitor = NEXT_MONITOR;
            else if(!g_ascii_strcasecmp(s, "prev"))
                o->monitor = PREV_MONITOR;
            else if (config_parse_positive_int(s, &mon_idx))
                o->monitor = mon_idx - 1;
            else if (*s)
                o->monitor_name = g_strdup(s);
        }
        g_free(s);
    }

    return o;
}

static void free_func(gpointer options)
{
    Options *o = options;
    g_free(o->monitor_name);
    g_free(o);
}

/* Always return FALSE because its not interactive */
static bool run_func(ObActionsData *data, gpointer options)
{
    Options *o = options;

    if (data->client) {
        Rect *area, *carea;
        ObClient *c;
        guint mon, cmon;
        gint x, y, lw, lh, w, h;

        c = data->client;
        mon = o->monitor;
        cmon = client_monitor(c);
        if (o->monitor_name) {
            gint named = screen_find_monitor_by_name(o->monitor_name);
            mon = (named >= 0) ? (guint)named : cmon;
        } else switch (mon) {
        case CURRENT_MONITOR:
            mon = cmon; break;
        case ALL_MONITORS:
            mon = SCREEN_AREA_ALL_MONITORS; break;
        case NEXT_MONITOR:
            mon = (cmon + 1 > screen_num_monitors - 1) ? 0 : (cmon + 1); break;
        case PREV_MONITOR:
            mon = (cmon == 0) ? (screen_num_monitors - 1) : (cmon - 1); break;
        default:
            /* desktop specified by number */
        }

        area = screen_area(c->desktop, mon, nullptr);
        carea = screen_area(c->desktop, cmon, nullptr);

        Rect vis;
        client_visible_area(c, &vis);
        const gint ext_l = vis.x - c->frame->area.x;
        const gint ext_t = vis.y - c->frame->area.y;
        const gint ext_r = RECT_RIGHT(c->frame->area) - RECT_RIGHT(vis);
        const gint ext_b = RECT_BOTTOM(c->frame->area) - RECT_BOTTOM(vis);

        /* find a target size for the client/frame. */
        w = o->w;
        if (w == G_MININT) { /* not given, so no-op with current value */
            if (o->w_sets_client_size)
                w = c->area.width;
            else
                w = vis.width;
        }
        else if (o->w_denom) /* used for eg. "1/3" or "55%" */
            w = (w * area->width) / o->w_denom;

        h = o->h;
        if (h == G_MININT) {
            if (o->h_sets_client_size)
                h = c->area.height;
            else
                h = vis.height;
        }
        else if (o->h_denom)
            h = (h * area->height) / o->h_denom;

        /* get back to the client's size. */
        if (!o->w_sets_client_size)
            w += (ext_l + ext_r) - (c->frame->size.left + c->frame->size.right);
        if (!o->h_sets_client_size)
            h += (ext_t + ext_b) - (c->frame->size.top + c->frame->size.bottom);

        /* it might not be able to resize how they requested, so find out what
           it will actually be resized to */
        x = c->area.x;
        y = c->area.y;
        client_try_configure(c, &x, &y, &w, &h, &lw, &lh, true);

        /* get the visible frame's size */
        const gint vw = w + c->frame->size.left + c->frame->size.right -
                        (ext_l + ext_r);
        const gint vh = h + c->frame->size.top + c->frame->size.bottom -
                        (ext_t + ext_b);

        /* get the visible position */
        x = o->x.pos;
        if (o->x.denom) /* relative positions */
            x = (x * area->width) / o->x.denom;
        if (o->x.center) x = (area->width - vw) / 2;
        else if (x == G_MININT) /* not specified */
            x = vis.x - carea->x;
        else if (o->x.opposite) /* value relative to right edge instead of left */
            x = area->width - vw - x;
        x += area->x - ext_l;

        y = o->y.pos;
        if (o->y.denom)
            y = (y * area->height) / o->y.denom;
        if (o->y.center) y = (area->height - vh) / 2;
        else if (y == G_MININT)
            y = vis.y - carea->y;
        else if (o->y.opposite)
            y = area->height - vh - y;
        y += area->y - ext_t;

        frame_frame_gravity(c->frame, &x, &y); /* get the client coords */
        client_try_configure(c, &x, &y, &w, &h, &lw, &lh, true);
        /* force it on screen if its moving to another monitor */
        client_find_onscreen(c, &x, &y, w, h, mon != cmon);

        actions_client_move(data, true);
        client_configure(c, x, y, w, h, true, true, false);
        actions_client_move(data, false);

        g_free(area);
        g_free(carea);
    }

    return false;
}

/* 3.4-compatibility */
static gpointer setup_center_func(xmlNodePtr node)
{
    Options *o;

    o = g_new0(Options, 1);
    o->x.pos = G_MININT;
    o->y.pos = G_MININT;
    o->w = G_MININT;
    o->h = G_MININT;
    o->monitor = CURRENT_MONITOR;
    o->x.center = true;
    o->y.center = true;
    return o;
}
