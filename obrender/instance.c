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

static RrInstance *definst = NULL;

static void rr_true_color_setup (RrInstance *inst);

RrInstance *
rr_instance_new_headless (void)
{
    RrInstance *inst = g_new0 (RrInstance, 1);

    inst->depth = 32;
    inst->pango = pango_font_map_create_context (
        pango_cairo_font_map_get_default ());

    inst->red_offset = RrDefaultRedOffset;
    inst->green_offset = RrDefaultGreenOffset;
    inst->blue_offset = RrDefaultBlueOffset;
    inst->red_mask = 0xff << RrDefaultRedOffset;
    inst->green_mask = 0xff << RrDefaultGreenOffset;
    inst->blue_mask = 0xff << RrDefaultBlueOffset;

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

    if (definst->visual->class == TrueColor) {
        rr_true_color_setup(definst);
        return definst;
    }

    g_critical("Unsupported visual class");
    g_object_unref(definst->pango);
    g_free(definst);
    return definst = NULL;
}

static void rr_true_color_setup (RrInstance *inst)
{
  gulong red_mask, green_mask, blue_mask;
  XImage *timage = NULL;

  timage = XCreateImage(inst->display, inst->visual, inst->depth,
                        ZPixmap, 0, NULL, 1, 1, 32, 0);
  g_assert(timage != NULL);
  /* find the offsets for each color in the visual's masks */
  inst->red_mask = red_mask = timage->red_mask;
  inst->green_mask = green_mask = timage->green_mask;
  inst->blue_mask = blue_mask = timage->blue_mask;

  inst->red_offset = 0;
  inst->green_offset = 0;
  inst->blue_offset = 0;

  while (! (red_mask & 1))   { inst->red_offset++;   red_mask   >>= 1; }
  while (! (green_mask & 1)) { inst->green_offset++; green_mask >>= 1; }
  while (! (blue_mask & 1))  { inst->blue_offset++;  blue_mask  >>= 1; }

  inst->red_shift = inst->green_shift = inst->blue_shift = 8;
  while (red_mask)   { red_mask   >>= 1; inst->red_shift--;   }
  while (green_mask) { green_mask >>= 1; inst->green_shift--; }
  while (blue_mask)  { blue_mask  >>= 1; inst->blue_shift--;  }
  XFree(timage);
}

void rr_instance_free (RrInstance *inst)
{
    if (inst) {
        if (inst == definst) definst = NULL;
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

gint rr_red_mask (const RrInstance *inst)
{
    return (inst ? inst : definst)->red_mask;
}

gint rr_green_mask (const RrInstance *inst)
{
    return (inst ? inst : definst)->green_mask;
}

gint rr_blue_mask (const RrInstance *inst)
{
    return (inst ? inst : definst)->blue_mask;
}
