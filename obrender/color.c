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

#include <X11/Xlib.h>
#include <X11/Xutil.h>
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

RrColor *
rr_color_new_rgba (double red, double green, double blue, double alpha)
{
    RrColor *out = g_new (RrColor, 1);

    out->red = CLAMP (red, 0.0, 1.0);
    out->green = CLAMP (green, 0.0, 1.0);
    out->blue = CLAMP (blue, 0.0, 1.0);
    out->alpha = CLAMP (alpha, 0.0, 1.0);
    return out;
}

RrColor *rr_color_parse(const RrInstance *inst, gchar *colorname)
{
    PangoColor pcol;
    gint r, g, b;

    g_assert(colorname != NULL);

    if (pango_color_parse (&pcol, colorname)) {
        return rr_color_new_rgba (pcol.red / 65535.0, pcol.green / 65535.0,
                             pcol.blue / 65535.0, 1.0);
    }

    if (rr_color_parse_rgb_spec (colorname, &r, &g, &b)) {
        return rr_color_new_rgba (r / 255.0, g / 255.0, b / 255.0, 1.0);
    }

    g_message ("Unable to parse color '%s'", colorname);
    return NULL;
}

RrColor *rr_color_new(const RrInstance *inst, gint r, gint g, gint b)
{
    g_assert(r >= 0 && r < 256);
    g_assert(g >= 0 && g < 256);
    g_assert(b >= 0 && b < 256);

    return rr_color_new_rgba (r / 255.0, g / 255.0, b / 255.0, 1.0);
}

RrColor *rr_color_copy(const RrColor *c)
{
    return c ? g_memdup2 (c, sizeof (*c)) : NULL;
}

void rr_color_free(RrColor *c)
{
    g_free (c);
}

void rr_reduce_depth(const RrInstance *inst, RrPixel32 *data, XImage *im)
{
    gint r, g, b;
    gint x,y;
    gint ro = rr_red_offset(inst);
    gint bo = rr_blue_offset(inst);
    gint go = rr_green_offset(inst);
    gint rs = rr_red_shift(inst);
    gint bs = rr_blue_shift(inst);
    gint gs = rr_green_shift(inst);
    RrPixel32 *p32 = (RrPixel32 *) im->data;
    RrPixel16 *p16 = (RrPixel16 *) im->data;
    RrPixel8  *p8  = (RrPixel8 *)  im->data;
    switch (im->bits_per_pixel) {
    case 32:
        if ((ro != RrDefaultRedOffset) ||
            (bo != RrDefaultBlueOffset) ||
            (go != RrDefaultGreenOffset)) {
            for (y = 0; y < im->height; y++) {
                for (x = 0; x < im->width; x++) {
                    r = (data[x] >> RrDefaultRedOffset) & 0xFF;
                    g = (data[x] >> RrDefaultGreenOffset) & 0xFF;
                    b = (data[x] >> RrDefaultBlueOffset) & 0xFF;
                    p32[x] = (r << ro) + (g << go) + (b << bo);
                }
                data += im->width;
                p32 += im->width;
            }
        } else im->data = (gchar*) data;
        break;
    case 24:
    {
        /* reverse the ordering, shifting left 16bit should be the first byte
           out of three, etc */
        const guint roff = (16 - ro) / 8;
        const guint goff = (16 - go) / 8;
        const guint boff = (16 - bo) / 8;
        gint outx;
        for (y = 0; y < im->height; y++) {
            for (x = 0, outx = 0; x < im->width; x++, outx += 3) {
                r = (data[x] >> RrDefaultRedOffset) & 0xFF;
                g = (data[x] >> RrDefaultGreenOffset) & 0xFF;
                b = (data[x] >> RrDefaultBlueOffset) & 0xFF;
                p8[outx+roff] = r;
                p8[outx+goff] = g;
                p8[outx+boff] = b;
            }
            data += im->width;
            p8 += im->bytes_per_line;
        }
        break;
    }
    case 16:
        for (y = 0; y < im->height; y++) {
            for (x = 0; x < im->width; x++) {
                r = (data[x] >> RrDefaultRedOffset) & 0xFF;
                r = r >> rs;
                g = (data[x] >> RrDefaultGreenOffset) & 0xFF;
                g = g >> gs;
                b = (data[x] >> RrDefaultBlueOffset) & 0xFF;
                b = b >> bs;
                p16[x] = (r << ro) + (g << go) + (b << bo);
            }
            data += im->width;
            p16 += im->bytes_per_line/2;
        }
        break;
    case 8:
        for (y = 0; y < im->height; y++) {
            for (x = 0; x < im->width; x++) {
                r = (data[x] >> RrDefaultRedOffset) & 0xFF;
                r = r >> rs;
                g = (data[x] >> RrDefaultGreenOffset) & 0xFF;
                g = g >> gs;
                b = (data[x] >> RrDefaultBlueOffset) & 0xFF;
                b = b >> bs;
                p8[x] = (r << ro) + (g << go) + (b << bo);
            }
            data += im->width;
            p8 += im->bytes_per_line;
        }
        break;
    default:
        g_error("This image bit depth (%i) is currently unhandled", im->bits_per_pixel);

    }
}

static void swap_byte_order(XImage *im)
{
    gint x, y, di;

    di = 0;
    for (y = 0; y < im->height; ++y) {
        for (x = 0; x < im->width; ++x) {
            gchar *c = &im->data[di + x * im->bits_per_pixel / 8];
            gchar t;

            switch (im->bits_per_pixel) {
            case 32:
                t = c[2];
                c[2] = c[3];
                c[3] = t;
            case 16:
                t = c[0];
                c[0] = c[1];
                c[1] = t;
            case 8:
            case 1:
                break;
            default:
                g_error("Your bit depth (%i) is currently unhandled",
                        im->bits_per_pixel);
            }
        }
        di += im->bytes_per_line;
    }

    if (im->byte_order == LSBFirst)
        im->byte_order = MSBFirst;
    else
        im->byte_order = LSBFirst;
}

void rr_increase_depth(const RrInstance *inst, RrPixel32 *data, XImage *im)
{
    gint r, g, b;
    gint x,y;
    RrPixel32 *p32 = (RrPixel32 *) im->data;
    RrPixel16 *p16 = (RrPixel16 *) im->data;
    guchar *p8 = (guchar *)im->data;

    if (im->byte_order != LSBFirst)
        swap_byte_order(im);

    switch (im->bits_per_pixel) {
    case 32:
        for (y = 0; y < im->height; y++) {
            for (x = 0; x < im->width; x++) {
                r = (p32[x] >> rr_red_offset(inst)) & 0xff;
                g = (p32[x] >> rr_green_offset(inst)) & 0xff;
                b = (p32[x] >> rr_blue_offset(inst)) & 0xff;
                data[x] = ((RrPixel32)r << RrDefaultRedOffset)
                    | ((RrPixel32)g << RrDefaultGreenOffset)
                    | ((RrPixel32)b << RrDefaultBlueOffset)
                    | (0xffU << RrDefaultAlphaOffset);
            }
            data += im->width;
            p32 += im->bytes_per_line/4;
        }
        break;
    case 16:
        for (y = 0; y < im->height; y++) {
            for (x = 0; x < im->width; x++) {
                r = (p16[x] & rr_red_mask(inst)) >>
                    rr_red_offset(inst) <<
                    rr_red_shift(inst);
                g = (p16[x] & rr_green_mask(inst)) >>
                    rr_green_offset(inst) <<
                    rr_green_shift(inst);
                b = (p16[x] & rr_blue_mask(inst)) >>
                    rr_blue_offset(inst) <<
                    rr_blue_shift(inst);
                data[x] = ((RrPixel32)r << RrDefaultRedOffset)
                    | ((RrPixel32)g << RrDefaultGreenOffset)
                    | ((RrPixel32)b << RrDefaultBlueOffset)
                    | (0xffU << RrDefaultAlphaOffset);
            }
            data += im->width;
            p16 += im->bytes_per_line/2;
        }
        break;
    case 8:
        g_error("This image bit depth (%i) is currently unhandled", 8);
        break;
    case 1:
        for (y = 0; y < im->height; y++) {
            for (x = 0; x < im->width; x++) {
                if (!(((p8[x / 8]) >> (x % 8)) & 0x1))
                    data[x] = 0xffU << RrDefaultAlphaOffset; /* black */
                else
                    data[x] = 0xffffffff; /* white */
            }
            data += im->width;
            p8 += im->bytes_per_line;
        }
        break;
    default:
        g_error("This image bit depth (%i) is currently unhandled",
                im->bits_per_pixel);
    }
}

gint rr_color_red(const RrColor *c)
{
    return (gint)(CLAMP (c->red, 0.0, 1.0) * 255.0 + 0.5);
}

gint rr_color_green(const RrColor *c)
{
    return (gint)(CLAMP (c->green, 0.0, 1.0) * 255.0 + 0.5);
}

gint rr_color_blue(const RrColor *c)
{
    return (gint)(CLAMP (c->blue, 0.0, 1.0) * 255.0 + 0.5);
}

void
rr_color_set_source (cairo_t *cr, const RrColor *c)
{
    cairo_set_source_rgba (cr, c->red, c->green, c->blue, c->alpha);
}

gulong
rr_color_to_pixel (const RrInstance *inst, const RrColor *c)
{
    gint r = rr_color_red (c);
    gint g = rr_color_green (c);
    gint b = rr_color_blue (c);

    return ((gulong)(r >> rr_red_shift (inst)) << rr_red_offset (inst)) |
           ((gulong)(g >> rr_green_shift (inst)) << rr_green_offset (inst)) |
           ((gulong)(b >> rr_blue_shift (inst)) << rr_blue_offset (inst));
}
