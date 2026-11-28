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

RrPixmapMask *rr_pixmap_mask_new(const RrInstance *inst,
                              gint w, gint h, const gchar *data)
{
    gsize byte_size;
    RrPixmapMask *m;

    g_return_val_if_fail(w > 0 && h > 0, NULL);
    /* round up to nearest byte */
    if (!g_size_checked_mul(&byte_size, ((gsize)w + 7) / 8, (gsize)h))
        return NULL;

    m = g_new(RrPixmapMask, 1);
    m->inst = inst;
    m->width = w;
    m->height = h;
    m->data = g_memdup2(data, byte_size);
    return m;
}

void rr_pixmap_mask_free(RrPixmapMask *m)
{
    if (m) {
        g_free(m->data);
        g_free(m);
    }
}

void
rr_mask_draw (cairo_t *cr, const RrTextureMask *m, const RrRect *area)
{
    gint x, y;
    gint w, h;
    gint row_bytes;
    cairo_surface_t *surf;
    guchar *dst;
    gint stride;

    if (m->mask == NULL) {
        return;
    }

    w = m->mask->width;
    h = m->mask->height;
    x = area->x + (area->width - w) / 2;
    y = area->y + (area->height - h) / 2;

    if (x < 0) {
        x = 0;
    }
    if (y < 0) {
        y = 0;
    }

    surf = cairo_image_surface_create (CAIRO_FORMAT_A8, w, h);
    if (cairo_surface_status (surf) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy (surf);
        return;
    }

    row_bytes = (w + 7) / 8;
    dst = cairo_image_surface_get_data (surf);
    stride = cairo_image_surface_get_stride (surf);

    for (gint row = 0; row < h; ++row) {
        const guchar *src_row = (const guchar *)m->mask->data + row * row_bytes;
        guchar *dst_row = dst + row * stride;
        for (gint col = 0; col < w; ++col) {
            dst_row[col] = ((src_row[col / 8] >> (col % 8)) & 0x1) ? 0xff : 0x00;
        }
    }
    cairo_surface_mark_dirty (surf);

    cairo_save (cr);
    rr_color_set_source (cr, m->color);
    cairo_mask_surface (cr, surf, x, y);
    cairo_restore (cr);
    cairo_surface_destroy (surf);
}

RrPixmapMask *rr_pixmap_mask_copy(const RrPixmapMask *src)
{
    gsize byte_size;
    RrPixmapMask *m;

    g_return_val_if_fail(src->width > 0 && src->height > 0, NULL);
    /* round up to nearest byte */
    if (!g_size_checked_mul(&byte_size, ((gsize)src->width + 7) / 8,
                            (gsize)src->height))
        return NULL;

    m = g_new(RrPixmapMask, 1);
    m->inst = src->inst;
    m->width = src->width;
    m->height = src->height;
    m->data = g_memdup2(src->data, byte_size);
    return m;
}
