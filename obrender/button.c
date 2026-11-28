/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   button.c for the Openbox window manager
   Copyright (c) 2012        Mikael Magnusson
   Copyright (c) 2012        Dana Jansens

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

#include "render.h"
#include "instance.h"
#include "mask.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <string.h>

RrButton *rr_button_new (const RrInstance *inst)
{
    RrButton *out = NULL;

    /* no need to alloc colors and masks, set them null (for freeing later) */
    out = g_new0(RrButton, 1);
    out->inst = inst;

    /* allocate appearances */
    out->a_focused_unpressed = rr_appearance_new(inst, 1);
    out->a_unfocused_unpressed = rr_appearance_new(inst, 1);
    out->a_focused_pressed = rr_appearance_new(inst, 1);
    out->a_unfocused_pressed = rr_appearance_new(inst, 1);
    out->a_focused_disabled = rr_appearance_new(inst, 1);
    out->a_unfocused_disabled = rr_appearance_new(inst, 1);
    out->a_focused_hover = rr_appearance_new(inst, 1);
    out->a_unfocused_hover = rr_appearance_new(inst, 1);
    out->a_focused_unpressed_toggled = rr_appearance_new(inst, 1);
    out->a_unfocused_unpressed_toggled = rr_appearance_new(inst, 1);
    out->a_focused_pressed_toggled = rr_appearance_new(inst, 1);
    out->a_unfocused_pressed_toggled = rr_appearance_new(inst, 1);
    out->a_focused_hover_toggled = rr_appearance_new(inst, 1);
    out->a_unfocused_hover_toggled = rr_appearance_new(inst, 1);

    return out;
}

void rr_button_free(RrButton *b)
{
    /* colors */
    rr_color_free(b->focused_unpressed_color);
    rr_color_free(b->unfocused_unpressed_color);
    rr_color_free(b->focused_pressed_color);
    rr_color_free(b->unfocused_pressed_color);
    rr_color_free(b->focused_disabled_color);
    rr_color_free(b->unfocused_disabled_color);
    rr_color_free(b->focused_hover_color);
    rr_color_free(b->unfocused_hover_color);
    rr_color_free(b->focused_hover_toggled_color);
    rr_color_free(b->unfocused_hover_toggled_color);
    rr_color_free(b->focused_pressed_toggled_color);
    rr_color_free(b->unfocused_pressed_toggled_color);
    rr_color_free(b->focused_unpressed_toggled_color);
    rr_color_free(b->unfocused_unpressed_toggled_color);

    /* masks */
    rr_pixmap_mask_free(b->unpressed_mask);
    rr_pixmap_mask_free(b->pressed_mask);
    rr_pixmap_mask_free(b->disabled_mask);
    rr_pixmap_mask_free(b->hover_mask);
    rr_pixmap_mask_free(b->unpressed_toggled_mask);
    rr_pixmap_mask_free(b->hover_toggled_mask);
    rr_pixmap_mask_free(b->pressed_toggled_mask);

    /* appearances */
    rr_appearance_free(b->a_focused_unpressed);
    rr_appearance_free(b->a_unfocused_unpressed);
    rr_appearance_free(b->a_focused_pressed);
    rr_appearance_free(b->a_unfocused_pressed);
    rr_appearance_free(b->a_focused_disabled);
    rr_appearance_free(b->a_unfocused_disabled);
    rr_appearance_free(b->a_focused_hover);
    rr_appearance_free(b->a_unfocused_hover);
    rr_appearance_free(b->a_focused_unpressed_toggled);
    rr_appearance_free(b->a_unfocused_unpressed_toggled);
    rr_appearance_free(b->a_focused_pressed_toggled);
    rr_appearance_free(b->a_unfocused_pressed_toggled);
    rr_appearance_free(b->a_focused_hover_toggled);
    rr_appearance_free(b->a_unfocused_hover_toggled);
}
