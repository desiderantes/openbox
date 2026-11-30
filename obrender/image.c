/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   image.c for the Openbox window manager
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

#include "geom.h"
#include "image.h"
#include "color.h"
#include "imagecache.h"
#include <cairo.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <glib.h>

/************************************************************************
 RrImagePic functions.

 RrImagePics are pictures that are grouped together into RrImageSets.  Each
 RrImagePic in the set has the same logical image inside it, but they are
 of different sizes.  An RrImagePic can be an original (which comes from some
 outside source, such as an image file), or resized from some other RrImagePic
 to meet the needs of the user.
**************************************************************************/


/*! Set up an RrImagePic.
  This does _not_ make a copy of the data. So the value of data must be
  owned by the caller of this function, and not freed afterward.
  This function does not allocate an RrImagePic, and can be used for setting
  up a temporary RrImagePic on the stack.  Such an object would then also
  not be freed with rr_image_pic_free.
*/
static void rr_image_pic_init(RrImagePic *pic, gint w, gint h, RrPixel32 *data)
{
    gint i;

    pic->width = w;
    pic->height = h;
    pic->data = data;
    pic->sum = 0;
    for (i = w*h; i > 0; --i)
        pic->sum += *(data++);
}

/*! Create a new RrImagePic from some picture data.
  This makes a duplicate of the data.
*/
static RrImagePic* rr_image_pic_new(gint w, gint h, RrPixel32 *data)
{
    RrImagePic *pic;
    gsize npix, nbytes;

    g_return_val_if_fail(w > 0 && h > 0, NULL);
    if (!g_size_checked_mul(&npix, (gsize)w, (gsize)h) ||
        !g_size_checked_mul(&nbytes, npix, sizeof(RrPixel32)))
        return NULL;

    pic = g_new(RrImagePic, 1);
    rr_image_pic_init(pic, w, h, g_memdup2(data, nbytes));
    return pic;
}


/*! Destroy an RrImagePic.
  This frees the RrImagePic object and everything inside it.
*/
static void rr_image_pic_free(RrImagePic *pic)
{
    if (pic) {
        g_free(pic->data);
        g_free(pic);
    }
}

/************************************************************************
 RrImageSet functions.

 RrImageSets hold a group of pictures, each of which represent the same logical
 image, but are physically different sizes.
 At any time, it may be discovered that two different RrImageSets are actually
 holding the same logical image.  At that time, they would be merged.
 An RrImageSet holds both original images which come from an outside source,
 and resized images, which are generated when requests for a specific size are
 made, and kept around in case they are request again.  There is a maximum
 number of resized images that an RrImageSet will keep around, however.

 Each RrImage points to a single RrImageSet, which keeps track of which
 RrImages point to it.  If two RrImageSets are merged, then the RrImages which
 pointed to the two RrImageSets will all point at the resulting merged set.
**************************************************************************/


/*! Free an RrImageSet and the stuff inside it.
  This should only occur when there are no more RrImages pointing to the set.
*/
static void rr_image_set_free(RrImageSet *self)
{
    GSList *it;
    gint i;

    if (self) {
        g_assert(self->images == NULL);

        /* remove all names associated with this RrImageSet */
        for (it = self->names; it; it = g_slist_next(it)) {
            g_hash_table_remove(self->cache->name_table, it->data);
            g_free(it->data);
        }
        g_slist_free(self->names);

        /* destroy the RrImagePic objects stored in the RrImageSet.  they will
           be keys in the cache to RrImageSet objects, so remove them from
           the cache's pic_table as well. */
        for (i = 0; i < self->n_original; ++i) {
            g_hash_table_remove(self->cache->pic_table, self->original[i]);
            rr_image_pic_free(self->original[i]);
        }
        g_free(self->original);
        for (i = 0; i < self->n_resized; ++i) {
            g_hash_table_remove(self->cache->pic_table, self->resized[i]);
            rr_image_pic_free(self->resized[i]);
        }
        g_free(self->resized);

        g_free(self);
    }
}

/*! Remove a picture from an RrImageSet as a given position.
   @param set The RrImageSet to remove the picture from.
   @param i The index of the picture in the RrImageSet in the list of
     originals (if @original is TRUE), or in the list of resized pictures (if
     @original is FALSE).
   @param original TRUE if the picture is an original, FALSE if it is a resized
     version of another picture in the RrImageSet.
 */
static void rr_image_set_remove_picture_at(RrImageSet *self, gint i,
                                      gboolean original)
{
    RrImagePic ***list;
    gint *len;

    if (original) {
        list = &self->original;
        len = &self->n_original;
    }
    else {
        list = &self->resized;
        len = &self->n_resized;
    }

    g_assert(i >= 0 && i < *len);

    /* remove the picture data as a key in the cache */
    g_hash_table_remove(self->cache->pic_table, (*list)[i]);

    /* free the picture being removed */
    rr_image_pic_free((*list)[i]);

    /* copy the elements after the removed one in the array forward one space
       and shrink the array down one size */
    for (i = i+1; i < *len; ++i)
        (*list)[i-1] = (*list)[i];
    --(*len);
    *list = g_renew(RrImagePic*, *list, *len);
}

/*! Add an RrImagePic to an RrImageSet.
  The RrImagePic should _not_ exist in the image cache already.
  Pictures are added to the front of the list, to maintain the ordering of
  newest to oldest.
*/
static void rr_image_set_add_picture(RrImageSet *self, RrImagePic *pic,
                                 gboolean original)
{
    gint i;
    RrImagePic ***list;
    gint *len;

    g_assert(pic->width > 0 && pic->height > 0);
    g_assert(g_hash_table_lookup(self->cache->pic_table, pic) == NULL);

    /* choose which list in the RrImageSet to add the new picture to. */
    if (original) {
        /* remove the resized picture of the same size if one exists */
        for (i = 0; i < self->n_resized; ++i)
            if (self->resized[i]->width == pic->width ||
                self->resized[i]->height == pic->height)
            {
                rr_image_set_remove_picture_at(self, i, FALSE);
                break;
            }

        list = &self->original;
        len = &self->n_original;
    }
    else {
        list = &self->resized;
        len = &self->n_resized;
    }

    /* grow the list by one spot, shift everything down one, and insert the new
       picture at the front of the list */
    *list = g_renew(RrImagePic*, *list, ++*len);
    for (i = *len-1; i > 0; --i)
        (*list)[i] = (*list)[i-1];
    (*list)[0] = pic;

    /* add the picture as a key to point to this image in the cache */
    g_hash_table_insert(self->cache->pic_table, (*list)[0], self);

/*
#ifdef DEBUG
    g_debug("Adding %s picture to the cache:\n    "
            "Image 0x%lx, w %d h %d Hash %u",
            (*list == self->original ? "ORIGINAL" : "RESIZED"),
            (gulong)self, pic->width, pic->height, rr_image_pic_hash(pic));
#endif
*/
}

/*! Merges two image sets, destroying one, and returning the other. */
RrImageSet* rr_image_set_merge_sets(RrImageSet *b, RrImageSet *a)
{
    gint a_i, b_i, merged_i;
    RrImagePic **original, **resized;
    gint n_original, n_resized, tmp;
    GSList *it;

    gint max_resized;

    if (!a)
        return b;
    if (!b)
        return a;
    if (a == b)
        return b;
    /* the original and resized picture lists in an RrImageSet are kept ordered
       as newest to oldest.  we don't have timestamps for them, so we cannot
       preserve this in the merged RrImageSet exactly.  a decent approximation,
       i think, is to add them in alternating order (one from a, one from b,
       repeat).  this way, the newest from each will be near the front at
       least, and in the resized list, when we drop an old picture, we will
       not always only drop from a or b only, but from each of them equally (or
       from whichever has more resized pictures.
    */

    g_assert(b->cache == a->cache);

    max_resized = a->cache->max_resized_saved;

    a_i = b_i = merged_i = 0;
    n_original = a->n_original + b->n_original;
    original = g_new(RrImagePic*, n_original);
    while (merged_i < n_original) {
        if (a_i < a->n_original)
            original[merged_i++] = a->original[a_i++];
        if (b_i < b->n_original)
            original[merged_i++] = b->original[b_i++];
    }

    a_i = b_i = merged_i = 0;
    n_resized = MIN(max_resized, a->n_resized + b->n_resized);
    resized = g_new(RrImagePic*, n_resized);
    while (merged_i < n_resized) {
        if (a_i < a->n_resized)
            resized[merged_i++] = a->resized[a_i++];
        if (b_i < b->n_resized && merged_i < n_resized)
            resized[merged_i++] = b->resized[b_i++];
    }

    /* if there are any RrImagePic objects left over in a->resized or
       b->resized, they need to be disposed of, and removed from the cache.

       updates the size of the list, as we want to remember which pointers
       were merged from which list (and don't want to remember the ones we
       did not merge and have freed).
    */
    tmp = a_i;
    for (; a_i < a->n_resized; ++a_i) {
        g_hash_table_remove(a->cache->pic_table, a->resized[a_i]);
        rr_image_pic_free(a->resized[a_i]);
    }
    a->n_resized = tmp;

    tmp = b_i;
    for (; b_i < b->n_resized; ++b_i) {
        g_hash_table_remove(a->cache->pic_table, b->resized[b_i]);
        rr_image_pic_free(b->resized[b_i]);
    }
    b->n_resized = tmp;

    /* we will use the a object as the merge destination, so things in b will
       be moving.

       the cache's name_table will point to b for all the names in b->names,
       so these need to be updated to point at a instead.
       also, the cache's pic_table will point to b for all the pictures in b,
       so these need to be updated to point at a as well.

       any RrImage objects that were using b should now use a instead.

       the names and images will be all moved into a, and the merged picture
       lists will be placed in a.  the pictures in a and b are moved to new
       arrays, so the arrays in a and b need to be freed explicitly (the
       rr_image_set_free function would free the picture data too which we do not
       want here). then b can be freed.
    */

    for (it = b->names; it; it = g_slist_next(it))
        g_hash_table_insert(a->cache->name_table, it->data, a);
    for (b_i = 0; b_i < b->n_original; ++b_i)
        g_hash_table_insert(a->cache->pic_table, b->original[b_i], a);
    for (b_i = 0; b_i < b->n_resized; ++b_i)
        g_hash_table_insert(a->cache->pic_table, b->resized[b_i], a);

    for (it = b->images; it; it = g_slist_next(it))
        ((RrImage*)it->data)->set = a;

    a->images = g_slist_concat(a->images, b->images);
    b->images = NULL;
    a->names = g_slist_concat(a->names, b->names);
    b->names = NULL;

    a->n_original = a->n_resized = 0;
    g_free(a->original);
    g_free(a->resized);
    a->original = a->resized = NULL;
    b->n_original = b->n_resized = 0;
    g_free(b->original);
    g_free(b->resized);
    b->original = b->resized = NULL;

    a->n_original = n_original;
    a->original = original;
    a->n_resized = n_resized;
    a->resized = resized;

    rr_image_set_free(b);

    return a;
}

static void rr_image_set_add_name(RrImageSet *set, const gchar *name)
{
    gchar *n;

    n = g_strdup(name);
    set->names = g_slist_prepend(set->names, n);

    /* add the new name to the hash table */
    g_assert(g_hash_table_lookup(set->cache->name_table, n) == NULL);
    g_hash_table_insert(set->cache->name_table, n, set);
}


/************************************************************************
 RrImage functions.
**************************************************************************/


static void rr_image_free(RrImage *self)
{
    RrImageSet *set;

    if (self->destroy_func)
        self->destroy_func(self, self->destroy_data);

    set = self->set;
    set->images = g_slist_remove(set->images, self);

    /* free the set as well if there are no images pointing to it */
    if (!set->images)
        rr_image_set_free(set);
}

void rr_image_ref(RrImage *self)
{
    g_return_if_fail(self != NULL);
    g_rc_box_acquire(self);
}

void rr_image_unref(RrImage *self)
{
    if (self)
        g_rc_box_release_full(self, (GDestroyNotify)rr_image_free);
}

/*! Set function that will be called just before RrImage is destroyed. */
void rr_image_set_destroy_func(RrImage *self, RrImageDestroyFunc func,
                           gpointer data)
{
    self->destroy_func = func;
    self->destroy_data = data;
}

void rr_image_add_from_data(RrImage *self, RrPixel32 *data, gint w, gint h)
{
    RrImagePic pic, *ppic;
    RrImageSet *set;

    g_return_if_fail(self != NULL);
    g_return_if_fail(data != NULL);
    g_return_if_fail(w > 0 && h > 0);

    rr_image_pic_init(&pic, w, h, data);
    set = g_hash_table_lookup(self->set->cache->pic_table, &pic);
    if (set)
        self->set = rr_image_set_merge_sets(self->set, set);
    else {
        ppic = rr_image_pic_new(w, h, data);
        rr_image_set_add_picture(self->set, ppic, TRUE);
    }
}

RrImage* rr_image_new_from_data(RrImageCache *cache, RrPixel32 *data,
                            gint w, gint h)
{
    RrImagePic pic, *ppic;
    RrImage *self;
    RrImageSet *set;

    g_return_val_if_fail(cache != NULL, NULL);
    g_return_val_if_fail(data != NULL, NULL);
    g_return_val_if_fail(w > 0 && h > 0, NULL);

    /* finds a picture in the cache, if it is already in there, and use the
       RrImageSet the picture lives in. */
    rr_image_pic_init(&pic, w, h, data);
    set = g_hash_table_lookup(cache->pic_table, &pic);
    if (set) {
        self = set->images->data; /* just grab any RrImage from the list */
        rr_image_ref(self);
        return self;
    }

    /* the image does not exist in any RrImageSet in the cache, so make
       a new RrImageSet, and a new RrImage that points to it, and place the
       new image inside the new RrImageSet */

    self = g_rc_box_new0(RrImage);
    self->set = g_new0(RrImageSet, 1);
    self->set->cache = cache;
    self->set->images = g_slist_append(self->set->images, self);

    ppic = rr_image_pic_new(w, h, data);
    rr_image_set_add_picture(self->set, ppic, TRUE);

    return self;
}

static gboolean
load_with_gdk_pixbuf (const gchar *path,
                      RrPixel32 **pixel_data,
                      gint *width,
                      gint *height)
{
    g_autoptr (GdkPixbuf) pixbuf = gdk_pixbuf_new_from_file (path, NULL);
    if (!pixbuf) {
        return FALSE;
    }

    gint w = gdk_pixbuf_get_width (pixbuf);
    gint h = gdk_pixbuf_get_height (pixbuf);
    gint n_channels = gdk_pixbuf_get_n_channels (pixbuf);
    gint rowstride = gdk_pixbuf_get_rowstride (pixbuf);
    const guchar *pixels = gdk_pixbuf_read_pixels (pixbuf);
    gsize npix;

    if (w <= 0 || h <= 0 || (n_channels != 3 && n_channels != 4) ||
        gdk_pixbuf_get_bits_per_sample (pixbuf) != 8 ||
        !g_size_checked_mul (&npix, (gsize)w, (gsize)h)) {
        return FALSE;
    }

    RrPixel32 *out = g_new (RrPixel32, npix);
    for (gint y = 0; y < h; ++y) {
        const guchar *in_row = pixels + (gsize)y * (gsize)rowstride;
        RrPixel32 *out_row = out + (gsize)y * (gsize)w;
        for (gint x = 0; x < w; ++x) {
            const guchar *p = in_row + (gsize)x * (gsize)n_channels;
            guchar a = (n_channels == 4) ? p[3] : 0xff;
            out_row[x] = ((RrPixel32)a << RrDefaultAlphaOffset) |
                         ((RrPixel32)p[0] << RrDefaultRedOffset) |
                         ((RrPixel32)p[1] << RrDefaultGreenOffset) |
                         ((RrPixel32)p[2] << RrDefaultBlueOffset);
        }
    }

    *pixel_data = out;
    *width = w;
    *height = h;
    return TRUE;
}

RrImage* rr_image_new_from_name(RrImageCache *cache, const gchar *name)
{
    RrImage *self;
    RrImageSet *set;
    gint w, h;
    g_autofree RrPixel32 *data = NULL;
    g_autofree gchar *path = NULL;

    g_return_val_if_fail(cache != NULL, NULL);
    g_return_val_if_fail(name != NULL, NULL);

    set = g_hash_table_lookup(cache->name_table, name);
    if (set) {
        self = set->images->data;
        rr_image_ref(self);
        return self;
    }

    /* XXX find the path via freedesktop icon spec (use obt) ! */
    path = g_strdup(name);

    if (!load_with_gdk_pixbuf(path, &data, &w, &h)) {
        g_message("Cannot load image \"%s\" from file \"%s\"", name, path);
        return NULL;
    }

    /* get an RrImage that contains an RrImageSet with this picture in it.
       the RrImage might be new, or reused if the picture was already in the
       cache.

       either way, we get back an RrImageSet (via the RrImage), and we must add
       the name to that RrImageSet.  because of the check above, we know that
       there is no RrImageSet in the cache which already has the given name
       asosciated with it.
    */

    self = rr_image_new_from_data(cache, data, w, h);
    rr_image_set_add_name(self->set, name);

    return self;
}

/************************************************************************
 Image drawing and resizing operations.
**************************************************************************/

/*! Given a picture in RGBA format, of a specified size, resize it to the new
  requested size (but keep its aspect ratio).  If the image does not need to
  be resized (it is already the right size) then this returns NULL.  Otherwise
  it returns a newly allocated RrImagePic with the resized picture inside it
  @return Returns a newly allocated RrImagePic object with a new version of the
    image in the requested size (keeping aspect ratio).
*/
static RrImagePic *
resize_image (RrPixel32 *src,
              gulong srcW, gulong srcH,
              gulong dstW, gulong dstH)
{
    gulong aspectW, aspectH;
    gsize src_npix, dst_npix, src_bytes;

    g_assert (srcW > 0);
    g_assert (srcH > 0);
    g_assert (dstW > 0);
    g_assert (dstH > 0);

    /* keep the aspect ratio */
    aspectW = dstW;
    aspectH = (gulong)(dstW * ((gdouble)srcH / srcW));
    if (aspectH > dstH) {
        aspectH = dstH;
        aspectW = (gulong)(dstH * ((gdouble)srcW / srcH));
    }
    dstW = aspectW ? aspectW : 1;
    dstH = aspectH ? aspectH : 1;

    if (srcW == dstW && srcH == dstH) {
        return NULL; /* no scaling needed! */
    }

    if (!g_size_checked_mul (&src_npix, (gsize)srcW, (gsize)srcH) ||
        !g_size_checked_mul (&src_bytes, src_npix, 4) ||
        !g_size_checked_mul (&dst_npix, (gsize)dstW, (gsize)dstH)) {
        return NULL;
    }

    /* Convert straight ARGB32 (RrPixel32) to straight RGBA byte order for GdkPixbuf */
    g_autofree guchar *rgba = g_malloc (src_bytes);
    for (gsize i = 0; i < src_npix; ++i) {
        RrPixel32 px = src[i];
        rgba[i * 4 + 0] = (px >> RrDefaultRedOffset) & 0xff;
        rgba[i * 4 + 1] = (px >> RrDefaultGreenOffset) & 0xff;
        rgba[i * 4 + 2] = (px >> RrDefaultBlueOffset) & 0xff;
        rgba[i * 4 + 3] = (px >> RrDefaultAlphaOffset) & 0xff;
    }

    g_autoptr (GdkPixbuf) src_pb = gdk_pixbuf_new_from_data (
        rgba, GDK_COLORSPACE_RGB, TRUE, 8, (gint)srcW, (gint)srcH,
        (gint)(srcW * 4), NULL, NULL);
    if (!src_pb) {
        return NULL;
    }

    g_autoptr (GdkPixbuf) dst_pb = gdk_pixbuf_scale_simple (
        src_pb, (gint)dstW, (gint)dstH, GDK_INTERP_BILINEAR);
    if (!dst_pb) {
        return NULL;
    }

    const guchar *pixels = gdk_pixbuf_read_pixels (dst_pb);
    gint rowstride = gdk_pixbuf_get_rowstride (dst_pb);
    RrPixel32 *dst = g_new (RrPixel32, dst_npix);

    for (gulong y = 0; y < dstH; ++y) {
        const guchar *in_row = pixels + (gsize)y * (gsize)rowstride;
        RrPixel32 *out_row = dst + (gsize)y * (gsize)dstW;
        for (gulong x = 0; x < dstW; ++x) {
            const guchar *p = in_row + (gsize)x * 4;
            out_row[x] = ((RrPixel32)p[3] << RrDefaultAlphaOffset) |
                         ((RrPixel32)p[0] << RrDefaultRedOffset) |
                         ((RrPixel32)p[1] << RrDefaultGreenOffset) |
                         ((RrPixel32)p[2] << RrDefaultBlueOffset);
        }
    }

    RrImagePic *pic = g_new (RrImagePic, 1);
    rr_image_pic_init (pic, (gint)dstW, (gint)dstH, dst);
    return pic;
}

/*! This draws an RGBA picture into the Cairo target, within the rectangle
  specified by the area parameter. If the area's size differs from the source's
  then it will be centered within the rectangle. */
static void
draw_rgba (cairo_t *cr,
           const RrPixel32 *source, gint source_w, gint source_h,
           gint alpha, const RrRect *area)
{
    gsize npix;
    gint dx, dy;

    g_assert (source_w <= area->width && source_h <= area->height);
    if (source_w <= 0 || source_h <= 0 ||
        !g_size_checked_mul (&npix, (gsize)source_w, (gsize)source_h)) {
        return;
    }

    g_autofree RrPixel32 *premul = g_new (RrPixel32, npix);
    for (gsize i = 0; i < npix; ++i) {
        RrPixel32 px = source[i];
        guint a = (px >> RrDefaultAlphaOffset) & 0xff;
        guint r = ((px >> RrDefaultRedOffset) & 0xff);
        guint g = ((px >> RrDefaultGreenOffset) & 0xff);
        guint b = ((px >> RrDefaultBlueOffset) & 0xff);
        if (a < 255) {
            r = (r * a + 127) / 255;
            g = (g * a + 127) / 255;
            b = (b * a + 127) / 255;
        }
        premul[i] = ((RrPixel32)a << RrDefaultAlphaOffset) |
                    ((RrPixel32)r << RrDefaultRedOffset) |
                    ((RrPixel32)g << RrDefaultGreenOffset) |
                    ((RrPixel32)b << RrDefaultBlueOffset);
    }

    cairo_surface_t *src = cairo_image_surface_create_for_data (
        (unsigned char *)premul, CAIRO_FORMAT_ARGB32, source_w, source_h,
        source_w * (gint)sizeof (RrPixel32));

    dx = area->x + (area->width - source_w) / 2;
    dy = area->y + (area->height - source_h) / 2;

    cairo_save (cr);
    cairo_rectangle (cr, area->x, area->y, area->width, area->height);
    cairo_clip (cr);
    cairo_set_source_surface (cr, src, (double)dx, (double)dy);
    cairo_paint_with_alpha (cr, CLAMP (alpha, 0, 255) / 255.0);
    cairo_restore (cr);

    cairo_surface_destroy (src);
}

/*! Draw an RGBA texture into a Cairo target. */
void
rr_image_draw_rgba (cairo_t *cr, RrTextureRGBA *rgba, RrRect *area)
{
    RrImagePic *scaled;

    scaled = resize_image (rgba->data, rgba->width, rgba->height,
                           area->width, area->height);

    if (scaled) {
#ifdef DEBUG
        g_warning ("Scaling an RGBA! You should avoid this and just make "
                   "it the right size yourself!");
#endif
        draw_rgba (cr, scaled->data, scaled->width, scaled->height,
                   rgba->alpha, area);
        rr_image_pic_free (scaled);
    } else {
        draw_rgba (cr, rgba->data, rgba->width, rgba->height,
                   rgba->alpha, area);
    }
}

/*! Draw an RrImage texture into a Cairo target. If the RrImage does
  not contain a picture of the appropriate size, then one of its "original"
  pictures will be resized and used (and stored in the RrImage as a "resized"
  picture).
 */
void
rr_image_draw_image (cairo_t *cr, RrTextureImage *img, RrRect *area)
{
    gint i, min_diff, min_i, min_aspect_diff, min_aspect_i;
    RrImage *self;
    RrImageSet *set;
    RrImagePic *pic;
    gboolean free_pic;

    self = img->image;
    set = self->set;
    pic = NULL;
    free_pic = FALSE;

    /* is there an original of this size? (only the larger of
       w or h has to be right cuz we maintain aspect ratios) */
    for (i = 0; i < set->n_original; ++i)
        if ((set->original[i]->width >= set->original[i]->height &&
             set->original[i]->width == area->width) ||
            (set->original[i]->width <= set->original[i]->height &&
             set->original[i]->height == area->height))
        {
            pic = set->original[i];
            break;
        }

    /* is there a resize of this size? */
    for (i = 0; i < set->n_resized; ++i)
        if ((set->resized[i]->width >= set->resized[i]->height &&
             set->resized[i]->width == area->width) ||
            (set->resized[i]->width <= set->resized[i]->height &&
             set->resized[i]->height == area->height))
        {
            gint j;
            RrImagePic *saved;

            /* save the selected one */
            saved = set->resized[i];

            /* shift all the others down */
            for (j = i; j > 0; --j)
                set->resized[j] = set->resized[j-1];

            /* and move the selected one to the top of the list */
            set->resized[0] = saved;

            pic = set->resized[0];
            break;
        }

    if (!pic) {
        gdouble aspect;
        RrImageSet *cache_set;

        /* find an original with a close size */
        min_diff = min_aspect_diff = -1;
        min_i = min_aspect_i = 0;
        aspect = ((gdouble)area->width) / area->height;
        for (i = 0; i < set->n_original; ++i) {
            gint diff;
            gint wdiff, hdiff;
            gdouble myasp;

            /* our size difference metric.. */
            wdiff = set->original[i]->width - area->width;
            if (wdiff < 0) wdiff *= 2; /* prefer scaling down than up */
            hdiff = set->original[i]->height - area->height;
            if (hdiff < 0) hdiff *= 2; /* prefer scaling down than up */
            diff = (wdiff * wdiff) + (hdiff * hdiff);

            /* find the smallest difference */
            if (min_diff < 0 || diff < min_diff) {
                min_diff = diff;
                min_i = i;
            }
            /* and also find the smallest difference with the same aspect
               ratio (and prefer this one) */
            myasp = ((gdouble)set->original[i]->width) /
                set->original[i]->height;
            if (ABS(aspect - myasp) < 0.0000001 &&
                (min_aspect_diff < 0 || diff < min_aspect_diff))
            {
                min_aspect_diff = diff;
                min_aspect_i = i;
            }
        }

        /* use the aspect ratio correct source if there is one */
        if (min_aspect_i >= 0)
            min_i = min_aspect_i;

        /* resize the original to the given area */
        pic = resize_image(set->original[min_i]->data,
                          set->original[min_i]->width,
                          set->original[min_i]->height,
                          area->width, area->height);

        /* is it already in the cache ? */
        cache_set = g_hash_table_lookup(set->cache->pic_table, pic);
        if (cache_set) {
            /* merge this set with the one found in the cache - they are
               apparently the same image !  then next time we won't have to do
               this resizing, we will use the cache_set's pic instead. */
            set = rr_image_set_merge_sets(set, cache_set);
            free_pic = TRUE;
        }
        else {
            /* add the resized image to the image, as the first in the resized
               list */
            while (set->n_resized >= set->cache->max_resized_saved)
                /* remove the last one (last used one) to make space for
                 adding our resized picture */
                rr_image_set_remove_picture_at(set, set->n_resized-1, FALSE);
            if (set->cache->max_resized_saved)
                /* add it to the resized list */
                rr_image_set_add_picture(set, pic, FALSE);
            else
                free_pic = TRUE; /* don't leak mem! */
        }
    }

    /* The RrImageSet may have changed if we merged it with another, so the
       RrImage object needs to be updated to use the new merged RrImageSet. */
    self->set = set;

    g_assert(pic != NULL);

    draw_rgba (cr, pic->data, pic->width, pic->height, img->alpha, area);
    if (free_pic)
        rr_image_pic_free(pic);
}
