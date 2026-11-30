/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   color.c for the Openbox window manager
   Copyright (c) 2006        Mikael Magnusson
   Copyright (c) 2003-2007   Dana Jansens
   Copyright (c) 2003        Derek Foreman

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
#include "color.h"
#include "instance.h"

#include <string.h>

static gboolean
rr_color_parse_hex_component (const gchar *s, gint *out)
{
    gsize len = strlen (s);
    gchar *end = NULL;
    guint64 val;

    if (len < 1 || len > 4) {
        return FALSE;
    }

    val = g_ascii_strtoull (s, &end, 16);
    if (!end || *end != '\0') {
        return FALSE;
    }

    /* Scale 4/8/12/16-bit X11 rgb: components to 8-bit [0..255]. */
    switch (len) {
    case 1:
        *out = (gint)((val << 4) | val);
        return TRUE;
    case 2:
        *out = (gint)val;
        return TRUE;
    case 3:
        *out = (gint)(val >> 4);
        return TRUE;
    case 4:
        *out = (gint)(val >> 8);
        return TRUE;
    default:
        return FALSE;
    }
}

static gboolean
rr_color_parse_rgb_spec (const gchar *spec, gint *r, gint *g, gint *b)
{
    if (!g_str_has_prefix (spec, "rgb:")) {
        return FALSE;
    }

    g_auto (GStrv) parts = g_strsplit (spec + 4, "/", -1);
    if (!parts || !parts[0] || !parts[1] || !parts[2] || parts[3] != NULL) {
        return FALSE;
    }

    return rr_color_parse_hex_component (parts[0], r) &&
           rr_color_parse_hex_component (parts[1], g) &&
           rr_color_parse_hex_component (parts[2], b);
}

RrColor
rr_color_rgba (double red, double green, double blue, double alpha)
{
    return (RrColor){
        .red = CLAMP (red, 0.0, 1.0),
        .green = CLAMP (green, 0.0, 1.0),
        .blue = CLAMP (blue, 0.0, 1.0),
        .alpha = CLAMP (alpha, 0.0, 1.0),
    };
}

RrColor
rr_color_rgb (gint r, gint g, gint b)
{
    g_assert (r >= 0 && r < 256);
    g_assert (g >= 0 && g < 256);
    g_assert (b >= 0 && b < 256);

    return rr_color_rgba (r / 255.0, g / 255.0, b / 255.0, 1.0);
}

gboolean
rr_color_parse (const gchar *colorname, RrColor *out)
{
    PangoColor pcol;
    gint r, g, b;

    g_assert (colorname != NULL);
    g_assert (out != NULL);

    if (pango_color_parse (&pcol, colorname)) {
        *out = rr_color_rgba (pcol.red / 65535.0, pcol.green / 65535.0,
                              pcol.blue / 65535.0, 1.0);
        return TRUE;
    }

    if (rr_color_parse_rgb_spec (colorname, &r, &g, &b)) {
        *out = rr_color_rgb (r, g, b);
        return TRUE;
    }

    g_message ("Unable to parse color '%s'", colorname);
    return FALSE;
}

gint
rr_color_red (RrColor c)
{
    return (gint)(CLAMP (c.red, 0.0, 1.0) * 255.0 + 0.5);
}

gint
rr_color_green (RrColor c)
{
    return (gint)(CLAMP (c.green, 0.0, 1.0) * 255.0 + 0.5);
}

gint
rr_color_blue (RrColor c)
{
    return (gint)(CLAMP (c.blue, 0.0, 1.0) * 255.0 + 0.5);
}

void
rr_color_set_source (cairo_t *cr, RrColor c)
{
    cairo_set_source_rgba (cr, c.red, c.green, c.blue, c.alpha);
}

gulong
rr_color_to_pixel (const RrInstance *inst, RrColor c)
{
    gint r = rr_color_red (c);
    gint g = rr_color_green (c);
    gint b = rr_color_blue (c);

    return ((gulong)(r >> rr_red_shift (inst)) << rr_red_offset (inst)) |
           ((gulong)(g >> rr_green_shift (inst)) << rr_green_offset (inst)) |
           ((gulong)(b >> rr_blue_shift (inst)) << rr_blue_offset (inst));
}
