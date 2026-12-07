/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   instance.c for the Openbox window manager
   Copyright (c) 2006        Mikael Magnusson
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

#include "render.h"
#include "instance.h"

#include <X11/Xlib-xcb.h>
#include <stdlib.h>
#include <string.h>
#include <xcb/xcb.h>

constexpr gdouble RR_DEFAULT_DPI = 96.0;

static RrInstance *definst = nullptr;

static void rr_true_color_setup (RrInstance *inst);

static gdouble
parse_xft_dpi_from_resources (const char *res)
{
    if (!res) {
        return RR_DEFAULT_DPI;
    }

    const char *p = res;
    while (*p) {
        const char *eol = strchr (p, '\n');
        gsize len = eol ? (gsize)(eol - p) : strlen (p);

        if (len > 8 && strncmp (p, "Xft.dpi:", 8) == 0) {
            const char *val = p + 8;
            while (val < p + len && g_ascii_isspace (*val)) {
                ++val;
            }
            char *end = nullptr;
            gdouble dpi = g_ascii_strtod (val, &end);
            if (end != val && dpi >= 48.0 && dpi <= 960.0) {
                return dpi;
            }
        }

        if (!eol) {
            break;
        }
        p = eol + 1;
    }

    return RR_DEFAULT_DPI;
}

static gdouble
detect_display_dpi (Display *display)
{
    if (!display) {
        return RR_DEFAULT_DPI;
    }

    xcb_connection_t *conn = XGetXCBConnection (display);
    if (!conn) {
        return RR_DEFAULT_DPI;
    }

    xcb_get_property_cookie_t ck = xcb_get_property (
        conn, 0, (xcb_window_t)RootWindow (display, 0),
        XCB_ATOM_RESOURCE_MANAGER, XCB_ATOM_STRING, 0, 65536);
    xcb_get_property_reply_t *reply = xcb_get_property_reply (conn, ck, nullptr);
    if (!reply) {
        return RR_DEFAULT_DPI;
    }

    gdouble dpi = RR_DEFAULT_DPI;
    if (reply->type == XCB_ATOM_STRING && reply->format == 8) {
        int len = xcb_get_property_value_length (reply);
        if (len > 0) {
            gchar *res = g_strndup (
                (const char *)xcb_get_property_value (reply), (gsize)len);
            dpi = parse_xft_dpi_from_resources (res);
            g_free (res);
        }
    }
    free (reply);
    return dpi;
}

void
rr_instance_set_dpi (RrInstance *inst, gdouble dpi)
{
    RrInstance *target = inst ? inst : definst;
    g_return_if_fail (target != nullptr);

    if (dpi < 48.0 || dpi > 960.0) {
        dpi = RR_DEFAULT_DPI;
    }

    target->dpi = dpi;
    target->scale = MAX (dpi / RR_DEFAULT_DPI, 1.0);
    if (target->pango) {
        pango_cairo_context_set_resolution (target->pango, dpi);
    }
}

void
rr_instance_refresh_dpi (RrInstance *inst)
{
    RrInstance *target = inst ? inst : definst;
    g_return_if_fail (target != nullptr);

    rr_instance_set_dpi (target, detect_display_dpi (target->display));
}

gdouble
rr_instance_get_dpi (const RrInstance *inst)
{
    const RrInstance *target = inst ? inst : definst;
    return (target && target->dpi > 0.0) ? target->dpi : RR_DEFAULT_DPI;
}

gdouble
rr_instance_get_scale (const RrInstance *inst)
{
    const RrInstance *target = inst ? inst : definst;
    return (target && target->scale >= 1.0) ? target->scale : 1.0;
}

gint
rr_instance_scale_px (const RrInstance *inst, gint px)
{
    if (px == 0) {
        return 0;
    }

    gdouble scale = rr_instance_get_scale (inst);
    if (scale <= 1.0) {
        return px;
    }

    gint scaled = (gint)(px > 0 ? (double)px * scale + 0.5
                                : (double)px * scale - 0.5);
    if (scaled == 0) {
        return (px > 0) ? 1 : -1;
    }
    return scaled;
}

RrInstance *
rr_instance_new_headless ()
{
    RrInstance *inst = g_new0 (RrInstance, 1);

    inst->depth = 32;
    inst->pango = pango_font_map_create_context (
        pango_cairo_font_map_get_default ());
    rr_instance_set_dpi (inst, RR_DEFAULT_DPI);

    inst->red_offset = RrDefaultRedOffset;
    inst->green_offset = RrDefaultGreenOffset;
    inst->blue_offset = RrDefaultBlueOffset;

    if (!definst) {
        definst = inst;
    }

    return inst;
}

RrInstance* rr_instance_new (Display *display, gint screen)
{
    definst = g_new0(RrInstance, 1);
    definst->display = display;
    definst->screen = screen;

    definst->depth = DefaultDepth(display, screen);
    definst->visual = DefaultVisual(display, screen);
    definst->colormap = DefaultColormap(display, screen);
    definst->pango = pango_font_map_create_context(
        pango_cairo_font_map_get_default());
    rr_instance_refresh_dpi (definst);

    if (definst->visual->class == TrueColor) {
        rr_true_color_setup(definst);
        return definst;
    }

    g_critical("Unsupported visual class");
    g_object_unref(definst->pango);
    g_free(definst);
    return definst = nullptr;
}

static void rr_true_color_setup (RrInstance *inst)
{
    gulong red_mask = inst->visual->red_mask;
    gulong green_mask = inst->visual->green_mask;
    gulong blue_mask = inst->visual->blue_mask;

    inst->red_offset = 0;
    inst->green_offset = 0;
    inst->blue_offset = 0;

    while (red_mask && !(red_mask & 1)) {
        inst->red_offset++;
        red_mask >>= 1;
    }
    while (green_mask && !(green_mask & 1)) {
        inst->green_offset++;
        green_mask >>= 1;
    }
    while (blue_mask && !(blue_mask & 1)) {
        inst->blue_offset++;
        blue_mask >>= 1;
    }

    inst->red_shift = inst->green_shift = inst->blue_shift = 8;
    while (red_mask) {
        red_mask >>= 1;
        inst->red_shift--;
    }
    while (green_mask) {
        green_mask >>= 1;
        inst->green_shift--;
    }
    while (blue_mask) {
        blue_mask >>= 1;
        inst->blue_shift--;
    }
}

void rr_instance_free (RrInstance *inst)
{
    if (inst) {
        if (inst == definst) definst = nullptr;
        g_object_unref(inst->pango);
        g_free(inst);
    }
}

Display* rr_display (const RrInstance *inst)
{
    return (inst ? inst : definst)->display;
}

gint rr_screen (const RrInstance *inst)
{
    return (inst ? inst : definst)->screen;
}

Window rr_root_window (const RrInstance *inst)
{
    return RootWindow (rr_display (inst), rr_screen (inst));
}

Visual *rr_visual (const RrInstance *inst)
{
    return (inst ? inst : definst)->visual;
}

gint rr_depth (const RrInstance *inst)
{
    return (inst ? inst : definst)->depth;
}

Colormap rr_colormap (const RrInstance *inst)
{
    return (inst ? inst : definst)->colormap;
}

gint rr_red_offset (const RrInstance *inst)
{
    return (inst ? inst : definst)->red_offset;
}

gint rr_green_offset (const RrInstance *inst)
{
    return (inst ? inst : definst)->green_offset;
}

gint rr_blue_offset (const RrInstance *inst)
{
    return (inst ? inst : definst)->blue_offset;
}

gint rr_red_shift (const RrInstance *inst)
{
    return (inst ? inst : definst)->red_shift;
}

gint rr_green_shift (const RrInstance *inst)
{
    return (inst ? inst : definst)->green_shift;
}

gint rr_blue_shift (const RrInstance *inst)
{
    return (inst ? inst : definst)->blue_shift;
}
