/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   client_menu.c for the Openbox window manager
   Copyright (c) 2003-2007   Dana Jansens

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

#include "debug.h"
#include "menu.h"
#include "menuframe.h"
#include "config.h"
#include "screen.h"
#include "client.h"
#include "client_menu.h"
#include "openbox.h"
#include "frame.h"
#include "moveresize.h"
#include "event.h"
#include <glib/gi18n.h>
#include "obt/prop.h"

#include <glib.h>

#define CLIENT_MENU_NAME  "client-menu"
#define SEND_TO_MENU_NAME "client-send-to-menu"
#define LAYER_MENU_NAME   "client-layer-menu"

enum {
    LAYER_TOP    =  1,
    LAYER_NORMAL =  0,
    LAYER_BOTTOM = -1
};

enum {
    CLIENT_SEND_TO,
    CLIENT_LAYER,
    CLIENT_ICONIFY,
    CLIENT_RESTORE,
    CLIENT_MAXIMIZE,
    CLIENT_SHADE,
    CLIENT_DECORATE,
    CLIENT_MOVE,
    CLIENT_RESIZE,
    CLIENT_CLOSE
};

static void set_icon_color(ObMenuEntry *e)
{
    e->data.normal.mask_normal_color = ob_rr_theme->menu_color;
    e->data.normal.mask_selected_color = ob_rr_theme->menu_selected_color;
    e->data.normal.mask_disabled_color = ob_rr_theme->menu_disabled_color;
    e->data.normal.mask_disabled_selected_color =
        ob_rr_theme->menu_disabled_selected_color;
}

static bool client_menu_update(ObMenuFrame *frame, gpointer data)
{
    ObMenu *menu = frame->menu;
    GList *it;

    if (frame->client == nullptr || !client_normal(frame->client))
        return false; /* don't show the menu */

    for (it = menu->entries; it; it = g_list_next(it)) {
        ObMenuEntry *e = it->data;
        bool *en = &e->data.normal.enabled; /* save some typing */
        ObClient *c = frame->client;

        if (e->type == OB_MENU_ENTRY_TYPE_NORMAL) {
            switch (e->id) {
            case CLIENT_ICONIFY:
                *en = c->functions & OB_CLIENT_FUNC_ICONIFY;
                break;
            case CLIENT_RESTORE:
                *en = c->max_horz || c->max_vert;
                break;
            case CLIENT_MAXIMIZE:
                *en = ((c->functions & OB_CLIENT_FUNC_MAXIMIZE) &&
                       (!c->max_horz || !c->max_vert));
                break;
            case CLIENT_SHADE:
                *en = c->functions & OB_CLIENT_FUNC_SHADE;
                break;
            case CLIENT_MOVE:
                *en = c->functions & OB_CLIENT_FUNC_MOVE;
                break;
            case CLIENT_RESIZE:
                *en = c->functions & OB_CLIENT_FUNC_RESIZE;
                break;
            case CLIENT_CLOSE:
                *en = c->functions & OB_CLIENT_FUNC_CLOSE;
                break;
            case CLIENT_DECORATE:
                *en = c->functions & OB_CLIENT_FUNC_UNDECORATE;
                break;
            default:
                *en = true;
            }
        }
    }
    return true; /* show the menu */
}

static void client_menu_execute(ObMenuEntry *e, ObMenuFrame *f,
                                ObClient *c, guint state, gpointer data)
{
    gint x, y;
    gulong ignore_start = 0;

    if (!c)
        return;

    if (!config_focus_under_mouse)
        ignore_start = event_start_ignore_all_enters();

    switch (e->id) {
    case CLIENT_ICONIFY:
        /* the client won't be on screen anymore so hide the menu */
        menu_frame_hide_all();
        f = nullptr; /* and don't update */

        client_iconify(c, true, false, false);
        break;
    case CLIENT_RESTORE:
        client_maximize(c, false, 0);
        break;
    case CLIENT_MAXIMIZE:
        client_maximize(c, true, 0);
        break;
    case CLIENT_SHADE:
        client_shade(c, !c->shaded);
        break;
    case CLIENT_DECORATE:
        client_set_undecorated(c, !c->undecorated);
        break;
    case CLIENT_MOVE:
        /* this needs to grab the keyboard so hide the menu */
        menu_frame_hide_all();
        f = nullptr; /* and don't update */

        screen_pointer_pos(&x, &y);
        moveresize_start(c, x, y, 0,
                         OBT_PROP_ATOM(NET_WM_MOVERESIZE_MOVE_KEYBOARD));
        break;
    case CLIENT_RESIZE:
        /* this needs to grab the keyboard so hide the menu */
        menu_frame_hide_all();
        f = nullptr; /* and don't update */

        screen_pointer_pos(&x, &y);
        moveresize_start(c, x, y, 0,
                         OBT_PROP_ATOM(NET_WM_MOVERESIZE_SIZE_KEYBOARD));
        break;
    case CLIENT_CLOSE:
        client_close(c);
        break;
    default:
        g_assert_not_reached();
    }

    if (!config_focus_under_mouse)
        event_end_ignore_all_enters(ignore_start);

    /* update the menu cuz stuff can have changed */
    if (f) {
        client_menu_update(f, nullptr);
        menu_frame_render(f);
    }
}

static bool layer_menu_update(ObMenuFrame *frame, gpointer data)
{
    ObMenu *menu = frame->menu;
    GList *it;

    if (frame->client == nullptr || !client_normal(frame->client))
        return false; /* don't show the menu */

    for (it = menu->entries; it; it = g_list_next(it)) {
        ObMenuEntry *e = it->data;
        bool *en = &e->data.normal.enabled; /* save some typing */
        ObClient *c = frame->client;

        if (e->type == OB_MENU_ENTRY_TYPE_NORMAL) {
            switch (e->id) {
            case LAYER_TOP:
                *en = !c->above && (c->functions & OB_CLIENT_FUNC_ABOVE);
                break;
            case LAYER_NORMAL:
                *en = c->above || c->below;
                break;
            case LAYER_BOTTOM:
                *en = !c->below && (c->functions & OB_CLIENT_FUNC_BELOW);
                break;
            default:
                *en = true;
            }
        }
    }
    return true; /* show the menu */
}

static void layer_menu_execute(ObMenuEntry *e, ObMenuFrame *f,
                               ObClient *c, guint state, gpointer data)
{
    gulong ignore_start = 0;

    g_assert(c);

    if (!config_focus_under_mouse)
        ignore_start = event_start_ignore_all_enters();

    client_set_layer(c, e->id);

    if (!config_focus_under_mouse)
        event_end_ignore_all_enters(ignore_start);

    /* update the menu cuz stuff can have changed */
    if (f) {
        layer_menu_update(f, nullptr);
        menu_frame_render(f);
    }
}

static bool send_to_menu_update(ObMenuFrame *frame, gpointer data)
{
    ObMenu *menu = frame->menu;
    ObClient *c = frame->client;
    guint i;
    ObMenuEntry *e;
    GList *it;

    if (c == nullptr || !client_normal(c))
        return false; /* don't show the menu */

    if (!data)
        menu_clear_entries(menu);

    if (!menu->entries) {
        for (i = 0; i <= screen_num_desktops; ++i) {
            const gchar *name;
            guint desk;

            if (i == screen_num_desktops) {
                menu_add_separator(menu, -1, nullptr);

                desk = DESKTOP_ALL;
                name = _("All desktops");
            } else {
                desk = i;
                name = screen_desktop_names[i];
            }

            e = menu_add_normal(menu, desk, name, nullptr, false);
            e->id = desk;
        }
    }

    for (it = menu->entries; it; it = g_list_next(it)) {
        ObMenuEntry *e = it->data;
        guint desk = e->id;

        e->data.normal.enabled = c->desktop != desk;

        if ((desk == DESKTOP_ALL && c->desktop != DESKTOP_ALL) ||
            (c->desktop == DESKTOP_ALL && desk == screen_desktop))
        {
            e->data.normal.mask = ob_rr_theme->btn_desk->unpressed_mask;
            set_icon_color(e);
        } else
            e->data.normal.mask = nullptr;
    }

    return true; /* show the menu */
}

static void send_to_menu_execute(ObMenuEntry *e, ObMenuFrame *f,
                                 ObClient *c, guint state, gpointer data)
{
    g_assert(c);

    client_set_desktop(c, e->id, false, false);
    if (f && c->desktop != screen_desktop && c->desktop != DESKTOP_ALL)
        /* the client won't even be on the screen anymore, so hide the menu */
        menu_frame_hide_all();
    else if (f) {
        send_to_menu_update(f, (gpointer)1);
        menu_frame_render(f);
    }
}

static void client_menu_place(ObMenuFrame *frame, gint *x, gint *y,
                              bool mouse, gpointer data)
{
    gint dx, dy;

    if (!mouse && frame->client) {
        *x = frame->client->frame->area.x;

        /* try below the titlebar */
        *y = frame->client->frame->area.y + frame->client->frame->size.top -
            frame->client->frame->bwidth;
        menu_frame_move_on_screen(frame, *x, *y, &dx, &dy);
        if (dy != 0) {
            /* try above the titlebar */
            *y = frame->client->frame->area.y + frame->client->frame->bwidth -
                frame->area.height;
            menu_frame_move_on_screen(frame, *x, *y, &dx, &dy);
        }
        if (dy != 0) {
            /* didnt fit either way, use move on screen's values */
            *y = frame->client->frame->area.y + frame->client->frame->size.top;
            menu_frame_move_on_screen(frame, *x, *y, &dx, &dy);
        }

        *x += dx;
        *y += dy;
    } else {
        gint myx, myy;

        myx = *x;
        myy = *y;

        /* try to the bottom right of the cursor */
        menu_frame_move_on_screen(frame, myx, myy, &dx, &dy);
        if (dx != 0 || dy != 0) {
            /* try to the bottom left of the cursor */
            myx = *x - frame->area.width;
            myy = *y;
            menu_frame_move_on_screen(frame, myx, myy, &dx, &dy);
        }
        if (dx != 0 || dy != 0) {
            /* try to the top right of the cursor */
            myx = *x;
            myy = *y - frame->area.height;
            menu_frame_move_on_screen(frame, myx, myy, &dx, &dy);
        }
        if (dx != 0 || dy != 0) {
            /* try to the top left of the cursor */
            myx = *x - frame->area.width;
            myy = *y - frame->area.height;
            menu_frame_move_on_screen(frame, myx, myy, &dx, &dy);
        }
        if (dx != 0 || dy != 0) {
            /* if didnt fit on either side so just use what it says */
            myx = *x;
            myy = *y;
            menu_frame_move_on_screen(frame, myx, myy, &dx, &dy);
        }
        *x = myx + dx;
        *y = myy + dy;
    }
}

void client_menu_startup()
{
    ObMenu *menu;
    ObMenuEntry *e;

    menu = menu_new(LAYER_MENU_NAME, _("_Layer"), true, nullptr);
    menu_show_all_shortcuts(menu, true);
    menu_set_update_func(menu, layer_menu_update);
    menu_set_execute_func(menu, layer_menu_execute);

    menu_add_normal(menu, LAYER_TOP, _("Always on _top"), nullptr, true);
    menu_add_normal(menu, LAYER_NORMAL, _("_Normal"), nullptr, true);
    menu_add_normal(menu, LAYER_BOTTOM, _("Always on _bottom"),nullptr, true);

    menu = menu_new(SEND_TO_MENU_NAME, _("_Send to desktop"), true, nullptr);
    menu_set_update_func(menu, send_to_menu_update);
    menu_set_execute_func(menu, send_to_menu_execute);

    menu = menu_new(CLIENT_MENU_NAME, _("Client menu"), true, nullptr);
    menu_show_all_shortcuts(menu, true);
    menu_set_update_func(menu, client_menu_update);
    menu_set_place_func(menu, client_menu_place);
    menu_set_execute_func(menu, client_menu_execute);

    menu_add_submenu(menu, CLIENT_SEND_TO, SEND_TO_MENU_NAME);

    menu_add_submenu(menu, CLIENT_LAYER, LAYER_MENU_NAME);

    e = menu_add_normal(menu, CLIENT_RESTORE, _("R_estore"), nullptr, true);
    e->data.normal.mask = ob_rr_theme->btn_max->unpressed_toggled_mask;
    set_icon_color(e);

    menu_add_normal(menu, CLIENT_MOVE, _("_Move"), nullptr, true);

    menu_add_normal(menu, CLIENT_RESIZE, _("Resi_ze"), nullptr, true);

    e = menu_add_normal(menu, CLIENT_ICONIFY, _("Ico_nify"), nullptr, true);
    e->data.normal.mask = ob_rr_theme->btn_iconify->unpressed_mask;
    set_icon_color(e);

    e = menu_add_normal(menu, CLIENT_MAXIMIZE, _("Ma_ximize"), nullptr, true);
    e->data.normal.mask = ob_rr_theme->btn_max->unpressed_mask;
    set_icon_color(e);

    e = menu_add_normal(menu, CLIENT_SHADE, _("_Roll up/down"), nullptr, true);
    e->data.normal.mask = ob_rr_theme->btn_shade->unpressed_mask;
    set_icon_color(e);

    menu_add_normal(menu, CLIENT_DECORATE, _("Un/_Decorate"), nullptr, true);

    menu_add_separator(menu, -1, nullptr);

    e = menu_add_normal(menu, CLIENT_CLOSE, _("_Close"), nullptr, true);
    e->data.normal.mask = ob_rr_theme->btn_close->unpressed_mask;
    set_icon_color(e);
}
