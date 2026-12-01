/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   mask.c for the Openbox window manager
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
#include "mask.h"

RrPixmapMask *
rr_pixmap_mask_new_from_surface (const RrInstance *inst,
                                 cairo_surface_t *surface)
{
    g_return_val_if_fail (surface != nullptr, nullptr);
    g_return_val_if_fail (
        cairo_surface_status (surface) == CAIRO_STATUS_SUCCESS, nullptr);

    gint w = cairo_image_surface_get_width (surface);
    gint h = cairo_image_surface_get_height (surface);
    g_return_val_if_fail (w > 0 && h > 0, nullptr);

    RrPixmapMask *m = g_new (RrPixmapMask, 1);
    m->inst = inst;
    m->width = w;
    m->height = h;
    m->surface = cairo_surface_reference (surface);
    return m;
}

RrPixmapMask *
rr_pixmap_mask_new (const RrInstance *inst,
                    gint w, gint h, const gchar *data)
{
    gsize byte_size;

    g_return_val_if_fail (w > 0 && h > 0, nullptr);
    g_return_val_if_fail (data != nullptr, nullptr);
    /* round up to nearest byte */
    if (!g_size_checked_mul (&byte_size, ((gsize)w + 7) / 8, (gsize)h)) {
        return nullptr;
    }

    gint sw = rr_instance_scale_px (inst, w);
    gint sh = rr_instance_scale_px (inst, h);

    cairo_surface_t *surf = cairo_image_surface_create (CAIRO_FORMAT_A8, sw, sh);
    if (cairo_surface_status (surf) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy (surf);
        return nullptr;
    }

    gint row_bytes = (w + 7) / 8;
    guchar *dst = cairo_image_surface_get_data (surf);
    gint stride = cairo_image_surface_get_stride (surf);

    for (gint row = 0; row < sh; ++row) {
        gint src_y = (row * h) / sh;
        const guchar *src_row = (const guchar *)data + src_y * row_bytes;
        guchar *dst_row = dst + row * stride;
        for (gint col = 0; col < sw; ++col) {
            gint src_x = (col * w) / sw;
            dst_row[col] = ((src_row[src_x / 8] >> (src_x % 8)) & 0x1) ? 0xff : 0x00;
        }
    }
    cairo_surface_mark_dirty (surf);

    RrPixmapMask *m = rr_pixmap_mask_new_from_surface (inst, surf);
    cairo_surface_destroy (surf);
    return m;
}

void
rr_pixmap_mask_free (RrPixmapMask *m)
{
    if (m) {
        g_clear_pointer (&m->surface, cairo_surface_destroy);
        g_free (m);
    }
}

void
rr_mask_draw (cairo_t *cr, const RrTextureMask *m, const RrRect *area)
{
    if (m->mask == nullptr || m->mask->surface == nullptr) {
        return;
    }

    gint x = area->x + (area->width - m->mask->width) / 2;
    gint y = area->y + (area->height - m->mask->height) / 2;

    if (x < 0) {
        x = 0;
    }
    if (y < 0) {
        y = 0;
    }

    cairo_save (cr);
    rr_color_set_source (cr, m->color);
    cairo_mask_surface (cr, m->mask->surface, x, y);
    cairo_restore (cr);
}

RrPixmapMask *
rr_pixmap_mask_copy (const RrPixmapMask *src)
{
    g_return_val_if_fail (src != nullptr, nullptr);
    g_return_val_if_fail (src->surface != nullptr, nullptr);
    return rr_pixmap_mask_new_from_surface (src->inst, src->surface);
}
