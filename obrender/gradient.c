/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   gradient.c for the Openbox window manager
   Copyright (c) 2006        Mikael Magnusson
   Copyright (c) 2003-2008   Dana Jansens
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
#include "gradient.h"
#include "color.h"

#include <cairo.h>
#include <glib.h>
#include <string.h>

static void
add_stop (cairo_pattern_t *pat, double offset, RrColor c)
{
    cairo_pattern_add_color_stop_rgba (pat, offset, c.red, c.green, c.blue,
                                       c.alpha);
}

static void
highlight (RrSurface *s, RrPixel32 *x, RrPixel32 *y, gboolean raised)
{
    gint r, g, b;
    RrPixel32 *up = raised ? x : y;
    RrPixel32 *down = raised ? y : x;

    r = (*up >> RrDefaultRedOffset) & 0xff;
    r += (r * s->bevel_light_adjust) >> 8;
    g = (*up >> RrDefaultGreenOffset) & 0xff;
    g += (g * s->bevel_light_adjust) >> 8;
    b = (*up >> RrDefaultBlueOffset) & 0xff;
    b += (b * s->bevel_light_adjust) >> 8;
    if (r > 0xff) {
        r = 0xff;
    }
    if (g > 0xff) {
        g = 0xff;
    }
    if (b > 0xff) {
        b = 0xff;
    }
    *up = (0xffU << RrDefaultAlphaOffset) |
          ((RrPixel32)r << RrDefaultRedOffset) |
          ((RrPixel32)g << RrDefaultGreenOffset) |
          ((RrPixel32)b << RrDefaultBlueOffset);

    r = (*down >> RrDefaultRedOffset) & 0xff;
    r -= (r * s->bevel_dark_adjust) >> 8;
    g = (*down >> RrDefaultGreenOffset) & 0xff;
    g -= (g * s->bevel_dark_adjust) >> 8;
    b = (*down >> RrDefaultBlueOffset) & 0xff;
    b -= (b * s->bevel_dark_adjust) >> 8;
    *down = (0xffU << RrDefaultAlphaOffset) |
            ((RrPixel32)r << RrDefaultRedOffset) |
            ((RrPixel32)g << RrDefaultGreenOffset) |
            ((RrPixel32)b << RrDefaultBlueOffset);
}

static void
gradient_parentrelative (RrAppearance *a, cairo_t *cr, gint w, gint h)
{
    gint sw, sh, partial_w, partial_h;

    g_assert (a->surface.parent);
    g_assert (a->surface.parent->w);

    sw = a->surface.parent->w;
    sh = a->surface.parent->h;

    /* When a parentrelative surface covers the exact parent area and has its
       own bevel, rerender the parent gradient without the parent's bevel or
       border so the child's bevel isn't amplified on top of the parent's. */
    if (a->surface.relief != RR_RELIEF_FLAT &&
        (a->surface.parent->surface.relief != RR_RELIEF_FLAT ||
         a->surface.parent->surface.border) &&
        !a->surface.parentx && !a->surface.parenty && sw == w && sh == h) {
        RrSurface old = a->surface;
        a->surface = a->surface.parent->surface;
        a->surface.relief = RR_RELIEF_FLAT;
        a->surface.border = FALSE;
        a->surface.pixel_data = old.pixel_data;

        rr_render (a, cr, w, h);
        a->surface = old;
        return;
    }

    cairo_surface_t *target = cairo_get_target (cr);
    cairo_surface_flush (target);

    RrPixel32 *source = a->surface.parent->surface.pixel_data +
                        a->surface.parentx + sw * a->surface.parenty;
    RrPixel32 *dest = a->surface.pixel_data;

    partial_w = (a->surface.parentx + w > sw) ? (sw - a->surface.parentx) : w;
    partial_h = (a->surface.parenty + h > sh) ? (sh - a->surface.parenty) : h;

    for (gint i = 0; i < partial_h; ++i, source += sw, dest += w) {
        memcpy (dest, source, (gsize)partial_w * sizeof (RrPixel32));
    }
    cairo_surface_mark_dirty (target);
}

static void
paint_linear (cairo_t *cr, double x0, double y0, double x1, double y1,
              RrColor from, RrColor to)
{
    cairo_pattern_t *pat = cairo_pattern_create_linear (x0, y0, x1, y1);

    add_stop (pat, 0.0, from);
    add_stop (pat, 1.0, to);
    cairo_set_source (cr, pat);
    cairo_paint (cr);
    cairo_pattern_destroy (pat);
}

static void
gradient_splitvertical (const RrSurface *sf, cairo_t *cr, gint w, gint h)
{
    gint y1sz, y2sz;

    if (h <= 5) {
        y1sz = MAX (h / 2, 0);
        y2sz = (h < 3) ? 0 : (h & 1);
    } else {
        y1sz = h / 2 - (1 - (h & 1));
        y2sz = 1;
    }

    cairo_pattern_t *pat = cairo_pattern_create_linear (0.0, 0.0, 0.0, h);
    if (y1sz > 0) {
        add_stop (pat, 0.0, sf->split_primary);
        add_stop (pat, (double)y1sz / (double)h, sf->primary);
    } else {
        add_stop (pat, 0.0, sf->primary);
    }

    double mid_end = (double)(y1sz + y2sz) / (double)h;
    add_stop (pat, mid_end, sf->secondary);
    add_stop (pat, 1.0, sf->split_secondary);

    cairo_set_source (cr, pat);
    cairo_paint (cr);
    cairo_pattern_destroy (pat);
}

static void
gradient_mirrorhorizontal (const RrSurface *sf, cairo_t *cr, gint w)
{
    cairo_pattern_t *pat = cairo_pattern_create_linear (0.0, 0.0, w, 0.0);

    add_stop (pat, 0.0, sf->primary);
    add_stop (pat, 0.5, sf->secondary);
    add_stop (pat, 1.0, sf->primary);
    cairo_set_source (cr, pat);
    cairo_paint (cr);
    cairo_pattern_destroy (pat);
}

static void
gradient_pyramid (const RrSurface *sf, cairo_t *cr, gint w, gint h)
{
    double cx = w * 0.5;
    double cy = h * 0.5;
    const struct {
        double rx, ry, rw, rh;
        double x0, y0;
    } quads[4] = {
        {0.0, 0.0, cx, cy, 0.0, 0.0},
        {cx, 0.0, w - cx, cy, (double)w, 0.0},
        {0.0, cy, cx, h - cy, 0.0, (double)h},
        {cx, cy, w - cx, h - cy, (double)w, (double)h},
    };

    for (gint i = 0; i < 4; ++i) {
        cairo_save (cr);
        cairo_rectangle (cr, quads[i].rx, quads[i].ry, quads[i].rw,
                         quads[i].rh);
        cairo_clip (cr);
        paint_linear (cr, quads[i].x0, quads[i].y0, cx, cy, sf->primary,
                      sf->secondary);
        cairo_restore (cr);
    }
}

void
rr_render (RrAppearance *a, cairo_t *cr, gint w, gint h)
{
    RrSurface *sf = &a->surface;

    cairo_save (cr);
    cairo_set_operator (cr, CAIRO_OPERATOR_SOURCE);

    switch (sf->grad) {
    case RR_SURFACE_PARENTREL:
        gradient_parentrelative (a, cr, w, h);
        break;
    case RR_SURFACE_SOLID:
        rr_color_set_source (cr, sf->primary);
        cairo_paint (cr);
        break;
    case RR_SURFACE_SPLIT_VERTICAL:
        gradient_splitvertical (sf, cr, w, h);
        break;
    case RR_SURFACE_VERTICAL:
        paint_linear (cr, 0.0, 0.0, 0.0, h, sf->primary, sf->secondary);
        break;
    case RR_SURFACE_HORIZONTAL:
        paint_linear (cr, 0.0, 0.0, w, 0.0, sf->primary, sf->secondary);
        break;
    case RR_SURFACE_MIRROR_HORIZONTAL:
        gradient_mirrorhorizontal (sf, cr, w);
        break;
    case RR_SURFACE_DIAGONAL:
        paint_linear (cr, 0.0, 0.0, w, h, sf->primary, sf->secondary);
        break;
    case RR_SURFACE_CROSS_DIAGONAL:
        paint_linear (cr, w, 0.0, 0.0, h, sf->primary, sf->secondary);
        break;
    case RR_SURFACE_PYRAMID:
        gradient_pyramid (sf, cr, w, h);
        break;
    default:
        g_assert_not_reached ();
        cairo_restore (cr);
        return;
    }

    if (sf->interlaced) {
        cairo_set_antialias (cr, CAIRO_ANTIALIAS_NONE);
        rr_color_set_source (cr, sf->interlace_color);
        for (gint y = 0; y < h; y += 2) {
            cairo_rectangle (cr, 0.0, (double)y, (double)w, 1.0);
        }
        cairo_fill (cr);
    }

    if (sf->relief == RR_RELIEF_FLAT && sf->border) {
        cairo_set_antialias (cr, CAIRO_ANTIALIAS_NONE);
        rr_color_set_source (cr, sf->border_color);
        cairo_set_line_width (cr, 1.0);
        cairo_rectangle (cr, 0.5, 0.5, MAX (w - 1, 0), MAX (h - 1, 0));
        cairo_stroke (cr);
    }

    cairo_restore (cr);

    if (sf->relief != RR_RELIEF_FLAT) {
        cairo_surface_t *target = cairo_get_target (cr);
        RrPixel32 *data = sf->pixel_data;
        gboolean raised = (sf->relief == RR_RELIEF_RAISED);

        cairo_surface_flush (target);
        if (sf->bevel == RR_BEVEL_1) {
            for (gint x = 1; x < w - 1; ++x) {
                highlight (sf, data + x, data + x + (h - 1) * w, raised);
            }
            for (gint y = 0; y < h; ++y) {
                highlight (sf, data + y * w, data + y * w + w - 1, raised);
            }
        } else if (sf->bevel == RR_BEVEL_2 && w >= 4 && h >= 4) {
            for (gint x = 2; x < w - 2; ++x) {
                highlight (sf, data + x + w, data + x + (h - 2) * w, raised);
            }
            for (gint y = 1; y < h - 1; ++y) {
                highlight (sf, data + y * w + 1, data + y * w + w - 2, raised);
            }
        }
        cairo_surface_mark_dirty (target);
    }
}
