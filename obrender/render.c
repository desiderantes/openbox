/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   render.c for the Openbox window manager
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
#include "gradient.h"
#include "font.h"
#include "mask.h"
#include "color.h"
#include "image.h"
#include "theme.h"

#include <cairo.h>
#include <cairo-xlib.h>
#include <glib.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <stdlib.h>

static void pixel_data_to_pixmap (RrAppearance *l,
                                  gint x, gint y, gint w, gint h);

gboolean
rr_appearance_render (RrAppearance *a, gint w, gint h)
{
    RrRect tarea;
    gboolean resized;
    cairo_surface_t *surf;
    cairo_t *cr;

    if (w <= 0 || h <= 0) {
        return FALSE;
    }

    if (a->surface.parentx < 0 || a->surface.parenty < 0) {
        return FALSE;
    }

    if (a->surface.grad == RR_SURFACE_PARENTREL &&
        (a->surface.parentx >= a->surface.parent->w ||
         a->surface.parenty >= a->surface.parent->h)) {
        return FALSE;
    }

    resized = (a->w != w || a->h != h);
    if (resized || a->surface.pixel_data == NULL) {
        gsize npix;
        if (!g_size_checked_mul (&npix, (gsize)w, (gsize)h)) {
            return FALSE;
        }
        g_free (a->surface.pixel_data);
        a->surface.pixel_data = g_new (RrPixel32, npix);
    }

    a->w = w;
    a->h = h;

    surf = cairo_image_surface_create_for_data (
        (unsigned char *)a->surface.pixel_data,
        CAIRO_FORMAT_RGB24,
        w,
        h,
        w * (gint)sizeof (RrPixel32));
    cr = cairo_create (surf);

    rr_render (a, cr, w, h);

    {
        gint l, t, r, b;
        rr_margins (a, &l, &t, &r, &b);
        RECT_SET (tarea, l, t, w - l - r, h - t - b);
    }

    for (gint i = 0; i < a->textures; ++i) {
        switch (a->texture[i].type) {
        case RR_TEXTURE_NONE:
            break;
        case RR_TEXTURE_TEXT:
            rr_font_draw (cr, &a->texture[i].data.text, &tarea);
            break;
        case RR_TEXTURE_LINE_ART: {
            RrTextureLineArt *line = &a->texture[i].data.lineart;
            cairo_save (cr);
            cairo_set_antialias (cr, CAIRO_ANTIALIAS_NONE);
            cairo_set_line_cap (cr, CAIRO_LINE_CAP_SQUARE);
            rr_color_set_source (cr, line->color);
            cairo_set_line_width (cr, 1.0);
            cairo_move_to (cr, line->x1 + 0.5, line->y1 + 0.5);
            cairo_line_to (cr, line->x2 + 0.5, line->y2 + 0.5);
            cairo_stroke (cr);
            cairo_restore (cr);
            break;
        }
        case RR_TEXTURE_MASK:
            rr_mask_draw (cr, &a->texture[i].data.mask, &tarea);
            break;
        case RR_TEXTURE_IMAGE: {
            RrRect narea = tarea;
            RrTextureImage *img = &a->texture[i].data.image;
            cairo_surface_flush (surf);
            narea.x += img->tx;
            narea.width -= img->tx;
            narea.y += img->ty;
            narea.height -= img->ty;
            if (img->twidth) {
                narea.width = MIN (narea.width, img->twidth);
            }
            if (img->theight) {
                narea.height = MIN (narea.height, img->theight);
            }
            rr_image_draw_image (a->surface.pixel_data, img, a->w, a->h, &narea);
            cairo_surface_mark_dirty (surf);
            break;
        }
        case RR_TEXTURE_RGBA: {
            RrRect narea = tarea;
            RrTextureRGBA *rgb = &a->texture[i].data.rgba;
            cairo_surface_flush (surf);
            narea.x += rgb->tx;
            narea.width -= rgb->tx;
            narea.y += rgb->ty;
            narea.height -= rgb->ty;
            if (rgb->twidth) {
                narea.width = MIN (narea.width, rgb->twidth);
            }
            if (rgb->theight) {
                narea.height = MIN (narea.height, rgb->theight);
            }
            rr_image_draw_rgba (a->surface.pixel_data, rgb, a->w, a->h, &narea);
            cairo_surface_mark_dirty (surf);
            break;
        }
        case RR_TEXTURE_NUM_TYPES:
            g_assert_not_reached ();
        }
    }

    cairo_destroy (cr);
    cairo_surface_flush (surf);
    cairo_surface_destroy (surf);

    return TRUE;
}

Pixmap rr_paint_pixmap(RrAppearance *a, gint w, gint h)
{
    Pixmap oldp;

    if (!rr_appearance_render (a, w, h)) {
        return None;
    }

    oldp = a->pixmap; /* save to free after changing the visible pixmap */
    a->pixmap = XCreatePixmap (rr_display (a->inst), rr_root_window (a->inst),
                               w, h, rr_depth (a->inst));
    g_assert (a->pixmap != None);

    pixel_data_to_pixmap (a, 0, 0, w, h);

    return oldp;
}

void rr_paint(RrAppearance *a, Window win, gint w, gint h)
{
    Pixmap oldp;

    oldp = rr_paint_pixmap(a, w, h);
    XSetWindowBackgroundPixmap(rr_display(a->inst), win, a->pixmap);
    XClearWindow(rr_display(a->inst), win);
    /* free this after changing the visible pixmap */
    if (oldp) XFreePixmap(rr_display(a->inst), oldp);
}

RrAppearance *rr_appearance_new(const RrInstance *inst, gint numtex)
{
  RrAppearance *out;

  out = g_new0(RrAppearance, 1);
  out->inst = inst;
  out->textures = numtex;
  out->surface.bevel_light_adjust = 128;
  out->surface.bevel_dark_adjust = 64;
  if (numtex) out->texture = g_new0(RrTexture, numtex);

  return out;
}

void rr_appearance_remove_textures(RrAppearance *a)
{
    g_free(a->texture);
    a->textures = 0;
}

void rr_appearance_add_textures(RrAppearance *a, gint numtex)
{
    g_assert(a->textures == 0);

    a->textures = numtex;
    if (numtex) a->texture = g_new0(RrTexture, numtex);
}

void rr_appearance_clear_textures(RrAppearance *a)
{
    memset(a->texture, 0, a->textures * sizeof(RrTexture));
}

/* deep copy of orig, means reset ref to 1 on copy
 * and copy each thing memwise. */
RrAppearance *rr_appearance_copy(RrAppearance *orig)
{
    RrSurface *spo, *spc;
    RrAppearance *copy = g_new(RrAppearance, 1);

    copy->inst = orig->inst;

    spo = &(orig->surface);
    spc = &(copy->surface);
    spc->grad = spo->grad;
    spc->relief = spo->relief;
    spc->bevel = spo->bevel;
    spc->primary = spo->primary;
    spc->secondary = spo->secondary;
    spc->border_color = spo->border_color;
    spc->interlace_color = spo->interlace_color;
    spc->split_primary = spo->split_primary;
    spc->split_secondary = spo->split_secondary;

    spc->interlaced = spo->interlaced;
    spc->bevel_light_adjust = spo->bevel_light_adjust;
    spc->bevel_dark_adjust = spo->bevel_dark_adjust;
    spc->border = spo->border;
    spc->parent = NULL;
    spc->parentx = spc->parenty = 0;
    spc->pixel_data = NULL;

    copy->textures = orig->textures;
    copy->texture = g_memdup2(orig->texture,
                              orig->textures * sizeof(RrTexture));
    copy->pixmap = None;
    copy->w = copy->h = 0;
    return copy;
}

/* now decrements ref counter, and frees only if ref <= 0 */
void rr_appearance_free(RrAppearance *a)
{
    if (a) {
        RrSurface *p;
        if (a->pixmap != None && rr_display(a->inst))
            XFreePixmap(rr_display(a->inst), a->pixmap);
        if (a->textures)
            g_free(a->texture);
        p = &a->surface;
        g_clear_pointer(&p->pixel_data, g_free);
        g_free(a);
    }
}

static void
pixel_data_to_pixmap (RrAppearance *l, gint x, gint y, gint w, gint h)
{
    cairo_surface_t *src = cairo_image_surface_create_for_data (
        (unsigned char *)l->surface.pixel_data,
        CAIRO_FORMAT_RGB24,
        l->w,
        l->h,
        l->w * (gint)sizeof (RrPixel32));
    cairo_surface_t *dst = cairo_xlib_surface_create (
        rr_display (l->inst), l->pixmap, rr_visual (l->inst), l->w, l->h);
    cairo_t *cr = cairo_create (dst);

    cairo_set_operator (cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_surface (cr, src, 0.0, 0.0);
    cairo_rectangle (cr, x, y, w, h);
    cairo_fill (cr);

    cairo_destroy (cr);
    cairo_surface_flush (dst);
    cairo_surface_destroy (dst);
    cairo_surface_destroy (src);
}

void rr_margins (RrAppearance *a, gint *l, gint *t, gint *r, gint *b)
{
    *l = *t = *r = *b = 0;

    if (a->surface.grad != RR_SURFACE_PARENTREL) {
        if (a->surface.relief != RR_RELIEF_FLAT) {
            switch (a->surface.bevel) {
            case RR_BEVEL_1:
                *l = *t = *r = *b = 1;
                break;
            case RR_BEVEL_2:
                *l = *t = *r = *b = 2;
                break;
            case RR_BEVEL_NUM_TYPES:
                g_assert_not_reached();
            }
        } else if (a->surface.border) {
            *l = *t = *r = *b = 1;
        }
    }
}

void rr_min_size(RrAppearance *a, gint *w, gint *h)
{
    *w = rr_min_width(a);
    *h = rr_min_height(a);
}

gint rr_min_width(RrAppearance *a)
{
    gint i;
    RrSize *m;
    gint l, t, r, b;
    gint w = 0;

    rr_margins(a, &l, &t, &r, &b);

    for (i = 0; i < a->textures; ++i) {
        switch (a->texture[i].type) {
        case RR_TEXTURE_NONE:
            break;
        case RR_TEXTURE_MASK:
            w = MAX(w, a->texture[i].data.mask.mask->width);
            break;
        case RR_TEXTURE_TEXT:
            m = rr_font_measure_string(a->texture[i].data.text.font,
                                    a->texture[i].data.text.string,
                                    a->texture[i].data.text.shadow_offset_x,
                                    a->texture[i].data.text.shadow_offset_y,
                                    a->texture[i].data.text.flow,
                                    a->texture[i].data.text.maxwidth);
            w = MAX(w, m->width);
            g_free(m);
            break;
        case RR_TEXTURE_RGBA:
            w += MAX(w, a->texture[i].data.rgba.width);
            break;
        case RR_TEXTURE_IMAGE:
            /* images resize so they don't contribute anything to the min */
            break;
        case RR_TEXTURE_LINE_ART:
            w = MAX(w, MAX(a->texture[i].data.lineart.x1 - l - r,
                           a->texture[i].data.lineart.x2 - l - r));
            break;
        case RR_TEXTURE_NUM_TYPES:
            g_assert_not_reached();
        }
    }

    w += l + r;

    if (w < 1) w = 1;
    return w;
}

gint rr_min_height(RrAppearance *a)
{
    gint i;
    gint l, t, r, b;
    RrSize *m;
    gint h = 0;

    rr_margins(a, &l, &t, &r, &b);

    for (i = 0; i < a->textures; ++i) {
        switch (a->texture[i].type) {
        case RR_TEXTURE_NONE:
            break;
        case RR_TEXTURE_MASK:
            h = MAX(h, a->texture[i].data.mask.mask->height);
            break;
        case RR_TEXTURE_TEXT:
            if (a->texture[i].data.text.flow) {
                g_assert(a->texture[i].data.text.string != NULL);

                m = rr_font_measure_string
                    (a->texture[i].data.text.font,
                     a->texture[i].data.text.string,
                     a->texture[i].data.text.shadow_offset_x,
                     a->texture[i].data.text.shadow_offset_y,
                     a->texture[i].data.text.flow,
                     a->texture[i].data.text.maxwidth);
                h += MAX(h, m->height);
                g_free(m);
            }
            else
                h += MAX(h,
                         rr_font_height
                         (a->texture[i].data.text.font,
                          a->texture[i].data.text.shadow_offset_y));
            break;
        case RR_TEXTURE_RGBA:
            h += MAX(h, a->texture[i].data.rgba.height);
            break;
        case RR_TEXTURE_IMAGE:
            /* images resize so they don't contribute anything to the min */
            break;
        case RR_TEXTURE_LINE_ART:
            h = MAX(h, MAX(a->texture[i].data.lineart.y1 - t - b,
                           a->texture[i].data.lineart.y2 - t - b));
            break;
        case RR_TEXTURE_NUM_TYPES:
            g_assert_not_reached();
        }
    }

    h += t + b;

    if (h < 1) h = 1;
    return h;
}

gboolean
rr_pixmap_to_rgba (const RrInstance *inst,
                   Pixmap pmap, Pixmap mask,
                   gint *w, gint *h, RrPixel32 **data)
{
    Display *dpy = rr_display (inst);
    gint scr = rr_screen (inst);
    Window xr;
    gint xx, xy;
    guint pw, ph, mw = 0, mh = 0, xb, pdepth, mdepth = 0;
    gsize npix;
    cairo_surface_t *src = NULL;
    cairo_surface_t *dst;
    cairo_t *cr;

    if (!XGetGeometry (dpy, pmap, &xr, &xx, &xy, &pw, &ph, &xb, &pdepth)) {
        return FALSE;
    }

    if (mask) {
        if (!XGetGeometry (dpy, mask, &xr, &xx, &xy, &mw, &mh, &xb, &mdepth)) {
            return FALSE;
        }
        if (pw != mw || ph != mh || mdepth != 1) {
            return FALSE;
        }
    }

    if (!g_size_checked_mul (&npix, (gsize)pw, (gsize)ph)) {
        return FALSE;
    }

    if (pdepth == 1) {
        src = cairo_xlib_surface_create_for_bitmap (
            dpy, pmap, ScreenOfDisplay (dpy, scr), (gint)pw, (gint)ph);
    } else if ((gint)pdepth == rr_depth (inst)) {
        src = cairo_xlib_surface_create (dpy, pmap, rr_visual (inst),
                                         (gint)pw, (gint)ph);
    } else {
        XVisualInfo vinfo;
        if (!XMatchVisualInfo (dpy, scr, (gint)pdepth, TrueColor, &vinfo)) {
            return FALSE;
        }
        src = cairo_xlib_surface_create (dpy, pmap, vinfo.visual,
                                         (gint)pw, (gint)ph);
    }

    *data = g_new0 (RrPixel32, npix);
    dst = cairo_image_surface_create_for_data (
        (unsigned char *)*data, CAIRO_FORMAT_ARGB32, (gint)pw, (gint)ph,
        (gint)pw * (gint)sizeof (RrPixel32));
    cr = cairo_create (dst);

    if (pdepth == 1) {
        cairo_set_operator (cr, CAIRO_OPERATOR_SOURCE);
        cairo_set_source_rgba (cr, 0.0, 0.0, 0.0, 1.0);
        cairo_paint (cr);
        cairo_set_source_rgba (cr, 1.0, 1.0, 1.0, 1.0);
        cairo_mask_surface (cr, src, 0.0, 0.0);
    } else {
        cairo_set_operator (cr, CAIRO_OPERATOR_SOURCE);
        cairo_set_source_surface (cr, src, 0.0, 0.0);
        cairo_paint (cr);
    }

    if (mask) {
        cairo_surface_t *msrc = cairo_xlib_surface_create_for_bitmap (
            dpy, mask, ScreenOfDisplay (dpy, scr), (gint)mw, (gint)mh);
        cairo_set_operator (cr, CAIRO_OPERATOR_DEST_IN);
        cairo_set_source_surface (cr, msrc, 0.0, 0.0);
        cairo_paint (cr);
        cairo_surface_destroy (msrc);
    }

    cairo_destroy (cr);
    cairo_surface_flush (dst);
    cairo_surface_destroy (dst);
    cairo_surface_destroy (src);

    if (pdepth != 32 && !mask) {
        for (gsize i = 0; i < npix; ++i) {
            (*data)[i] |= 0xffU << RrDefaultAlphaOffset;
        }
    }

    *w = (gint)pw;
    *h = (gint)ph;
    return TRUE;
}
