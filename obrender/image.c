/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   image.c for the Openbox window manager
   Copyright (c) 2006        Mikael Magnusson
   Copyright (c) 2003-2008   Dana Jansens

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
#include <cairo.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <glib.h>
#include <string.h>

typedef struct _RrImagePic {
    cairo_surface_t *surface; /* premultiplied CAIRO_FORMAT_ARGB32 */
    gint width;
    gint height;
    guint hash;
} RrImagePic;

typedef struct _RrImageSet {
    RrImageCache *cache;
    GSList *names;       /* gchar* owned by set, also keys in cache->name_table */
    GSList *images;      /* RrImage* pointing at this set */
    GPtrArray *original; /* RrImagePic* (newest at index 0) */
    GPtrArray *resized;  /* RrImagePic* (most recently used at index 0) */
} RrImageSet;

struct _RrImage {
    RrImageSet *set;
};

struct _RrImageCache {
    gint max_resized_saved;
    GHashTable *pic_table;  /* RrImagePic* -> RrImageSet* */
    GHashTable *name_table; /* gchar*      -> RrImageSet* */
};

/* Fast FNV-1a 32-bit hash over premultiplied surface pixels */
static guint
surface_hash (cairo_surface_t *surf, gint w, gint h)
{
    cairo_surface_flush (surf);
    const guchar *data = cairo_image_surface_get_data (surf);
    gint stride = cairo_image_surface_get_stride (surf);
    gsize row_bytes = (gsize)w * 4;
    guint32 hval = 2166136261u;

    hval = (hval ^ (guint32)w) * 16777619u;
    hval = (hval ^ (guint32)h) * 16777619u;

    for (gint y = 0; y < h; ++y) {
        const guchar *row = data + (gsize)y * (gsize)stride;
        for (gsize i = 0; i < row_bytes; ++i) {
            hval = (hval ^ row[i]) * 16777619u;
        }
    }
    return (guint)hval;
}

static guint
pic_hash (gconstpointer key)
{
    const RrImagePic *p = key;
    return p->hash;
}

static gboolean
pic_equal (gconstpointer a, gconstpointer b)
{
    const RrImagePic *p1 = a;
    const RrImagePic *p2 = b;

    if (p1 == p2) {
        return true;
    }
    if (p1->width != p2->width || p1->height != p2->height ||
        p1->hash != p2->hash) {
        return false;
    }

    cairo_surface_flush (p1->surface);
    cairo_surface_flush (p2->surface);
    const guchar *d1 = cairo_image_surface_get_data (p1->surface);
    const guchar *d2 = cairo_image_surface_get_data (p2->surface);
    gint s1 = cairo_image_surface_get_stride (p1->surface);
    gint s2 = cairo_image_surface_get_stride (p2->surface);
    gsize row_bytes = (gsize)p1->width * 4;

    if (s1 == s2 && (gsize)s1 == row_bytes) {
        return memcmp (d1, d2, row_bytes * (gsize)p1->height) == 0;
    }
    for (gint y = 0; y < p1->height; ++y) {
        if (memcmp (d1 + (gsize)y * (gsize)s1, d2 + (gsize)y * (gsize)s2,
                    row_bytes) != 0) {
            return false;
        }
    }
    return true;
}

/* RrImageCache */

static void
rr_image_cache_free (RrImageCache *self)
{
    g_assert (g_hash_table_size (self->pic_table) == 0);
    g_clear_pointer (&self->pic_table, g_hash_table_unref);

    g_assert (g_hash_table_size (self->name_table) == 0);
    g_clear_pointer (&self->name_table, g_hash_table_destroy);
}

RrImageCache *
rr_image_cache_new (gint max_resized_saved)
{
    g_assert (max_resized_saved >= 0);

    RrImageCache *self = g_rc_box_new0 (RrImageCache);
    self->max_resized_saved = max_resized_saved;
    self->pic_table = g_hash_table_new (pic_hash, pic_equal);
    self->name_table = g_hash_table_new (g_str_hash, g_str_equal);
    return self;
}

void
rr_image_cache_ref (RrImageCache *self)
{
    g_return_if_fail (self != nullptr);
    g_rc_box_acquire (self);
}

void
rr_image_cache_unref (RrImageCache *self)
{
    if (self) {
        g_rc_box_release_full (self, (GDestroyNotify)rr_image_cache_free);
    }
}

/* Surface helpers */

/* Convert straight-alpha guint32 (0xAARRGGBB) into premultiplied Cairo ARGB32 */
static cairo_surface_t *
surface_from_argb_data (const guint32 *data, gint w, gint h)
{
    gsize npix;

    if (w <= 0 || h <= 0 || !g_size_checked_mul (&npix, (gsize)w, (gsize)h)) {
        return nullptr;
    }

    cairo_surface_t *surf = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, w, h);
    if (cairo_surface_status (surf) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy (surf);
        return nullptr;
    }

    guchar *dst = cairo_image_surface_get_data (surf);
    gint stride = cairo_image_surface_get_stride (surf);

    for (gint y = 0; y < h; ++y) {
        const guint32 *in_row = data + (gsize)y * (gsize)w;
        guint32 *out_row = (guint32 *)(dst + (gsize)y * (gsize)stride);
        for (gint x = 0; x < w; ++x) {
            guint32 px = in_row[x];
            guint a = (px >> RrDefaultAlphaOffset) & 0xff;
            guint r = (px >> RrDefaultRedOffset) & 0xff;
            guint g = (px >> RrDefaultGreenOffset) & 0xff;
            guint b = (px >> RrDefaultBlueOffset) & 0xff;
            if (a < 255) {
                r = (r * a + 127) / 255;
                g = (g * a + 127) / 255;
                b = (b * a + 127) / 255;
            }
            out_row[x] = ((guint32)a << RrDefaultAlphaOffset) |
                         ((guint32)r << RrDefaultRedOffset) |
                         ((guint32)g << RrDefaultGreenOffset) |
                         ((guint32)b << RrDefaultBlueOffset);
        }
    }
    cairo_surface_mark_dirty (surf);
    return surf;
}

static cairo_surface_t *
surface_from_pixbuf (GdkPixbuf *pixbuf)
{
    gint w = gdk_pixbuf_get_width (pixbuf);
    gint h = gdk_pixbuf_get_height (pixbuf);
    gint n_channels = gdk_pixbuf_get_n_channels (pixbuf);
    gint rowstride = gdk_pixbuf_get_rowstride (pixbuf);
    const guchar *pixels = gdk_pixbuf_read_pixels (pixbuf);

    if (w <= 0 || h <= 0 || (n_channels != 3 && n_channels != 4) ||
        gdk_pixbuf_get_bits_per_sample (pixbuf) != 8) {
        return nullptr;
    }

    cairo_surface_t *surf = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, w, h);
    if (cairo_surface_status (surf) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy (surf);
        return nullptr;
    }

    guchar *dst = cairo_image_surface_get_data (surf);
    gint dst_stride = cairo_image_surface_get_stride (surf);

    for (gint y = 0; y < h; ++y) {
        const guchar *in_row = pixels + (gsize)y * (gsize)rowstride;
        guint32 *out_row = (guint32 *)(dst + (gsize)y * (gsize)dst_stride);
        for (gint x = 0; x < w; ++x) {
            const guchar *p = in_row + (gsize)x * (gsize)n_channels;
            guint r = p[0];
            guint g = p[1];
            guint b = p[2];
            guint a = (n_channels == 4) ? p[3] : 0xff;
            if (a < 255) {
                r = (r * a + 127) / 255;
                g = (g * a + 127) / 255;
                b = (b * a + 127) / 255;
            }
            out_row[x] = ((guint32)a << RrDefaultAlphaOffset) |
                         ((guint32)r << RrDefaultRedOffset) |
                         ((guint32)g << RrDefaultGreenOffset) |
                         ((guint32)b << RrDefaultBlueOffset);
        }
    }
    cairo_surface_mark_dirty (surf);
    return surf;
}

static RrImagePic *
pic_new_from_surface (cairo_surface_t *surf)
{
    g_return_val_if_fail (surf != nullptr, nullptr);

    RrImagePic *pic = g_new (RrImagePic, 1);
    pic->surface = surf; /* takes ownership */
    pic->width = cairo_image_surface_get_width (surf);
    pic->height = cairo_image_surface_get_height (surf);
    pic->hash = surface_hash (surf, pic->width, pic->height);
    return pic;
}

static void
pic_free (RrImagePic *pic)
{
    if (pic) {
        g_clear_pointer (&pic->surface, cairo_surface_destroy);
        g_free (pic);
    }
}

/* Scale a Cairo surface while preserving aspect ratio. Returns NULL if no
   scaling is needed. */
static RrImagePic *
resize_surface (cairo_surface_t *src, gint srcW, gint srcH, gint dstW, gint dstH)
{
    g_assert (srcW > 0 && srcH > 0 && dstW > 0 && dstH > 0);

    gint aspectW = dstW;
    gint aspectH = (gint)(dstW * ((gdouble)srcH / srcW));
    if (aspectH > dstH) {
        aspectH = dstH;
        aspectW = (gint)(dstH * ((gdouble)srcW / srcH));
    }
    dstW = aspectW > 0 ? aspectW : 1;
    dstH = aspectH > 0 ? aspectH : 1;

    if (srcW == dstW && srcH == dstH) {
        return nullptr;
    }

    cairo_surface_t *dst =
        cairo_image_surface_create (CAIRO_FORMAT_ARGB32, dstW, dstH);
    if (cairo_surface_status (dst) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy (dst);
        return nullptr;
    }

    cairo_t *cr = cairo_create (dst);
    cairo_scale (cr, (double)dstW / (double)srcW, (double)dstH / (double)srcH);
    cairo_set_source_surface (cr, src, 0.0, 0.0);
    cairo_pattern_set_filter (cairo_get_source (cr), CAIRO_FILTER_BILINEAR);
    cairo_set_operator (cr, CAIRO_OPERATOR_SOURCE);
    cairo_paint (cr);
    cairo_destroy (cr);

    return pic_new_from_surface (dst);
}

/* RrImageSet */

static void
image_set_free (RrImageSet *self)
{
    if (!self) {
        return;
    }

    g_assert (self->images == nullptr);

    for (GSList *it = self->names; it; it = g_slist_next (it)) {
        g_hash_table_remove (self->cache->name_table, it->data);
        g_free (it->data);
    }
    g_slist_free (self->names);

    for (guint i = 0; i < self->original->len; ++i) {
        g_hash_table_remove (self->cache->pic_table,
                             g_ptr_array_index (self->original, i));
    }
    g_ptr_array_unref (self->original);

    for (guint i = 0; i < self->resized->len; ++i) {
        g_hash_table_remove (self->cache->pic_table,
                             g_ptr_array_index (self->resized, i));
    }
    g_ptr_array_unref (self->resized);

    g_free (self);
}

static void
image_set_remove_picture_at (RrImageSet *self, guint idx, bool original)
{
    GPtrArray *list = original ? self->original : self->resized;
    g_assert (idx < list->len);

    RrImagePic *pic = g_ptr_array_index (list, idx);
    g_hash_table_remove (self->cache->pic_table, pic);
    g_ptr_array_remove_index (list, idx);
}

static void
image_set_add_picture (RrImageSet *self, RrImagePic *pic, bool original)
{
    g_assert (pic->width > 0 && pic->height > 0);
    g_assert (g_hash_table_lookup (self->cache->pic_table, pic) == nullptr);

    GPtrArray *list;
    if (original) {
        for (guint i = 0; i < self->resized->len; ++i) {
            RrImagePic *r = g_ptr_array_index (self->resized, i);
            if (r->width == pic->width || r->height == pic->height) {
                image_set_remove_picture_at (self, i, false);
                break;
            }
        }
        list = self->original;
    } else {
        list = self->resized;
    }

    g_ptr_array_insert (list, 0, pic);
    g_hash_table_insert (self->cache->pic_table, pic, self);
}

static RrImageSet *
image_set_merge (RrImageSet *b, RrImageSet *a)
{
    if (!a) {
        return b;
    }
    if (!b || a == b) {
        return a;
    }

    g_assert (b->cache == a->cache);

    guint max_resized = (guint)a->cache->max_resized_saved;

    GPtrArray *merged_orig =
        g_ptr_array_new_with_free_func ((GDestroyNotify)pic_free);
    while (a->original->len > 0 || b->original->len > 0) {
        if (a->original->len > 0) {
            g_ptr_array_add (merged_orig,
                             g_ptr_array_steal_index (a->original, 0));
        }
        if (b->original->len > 0) {
            g_ptr_array_add (merged_orig,
                             g_ptr_array_steal_index (b->original, 0));
        }
    }

    GPtrArray *merged_res =
        g_ptr_array_new_with_free_func ((GDestroyNotify)pic_free);
    while (merged_res->len < max_resized &&
           (a->resized->len > 0 || b->resized->len > 0)) {
        if (a->resized->len > 0) {
            g_ptr_array_add (merged_res,
                             g_ptr_array_steal_index (a->resized, 0));
        }
        if (b->resized->len > 0 && merged_res->len < max_resized) {
            g_ptr_array_add (merged_res,
                             g_ptr_array_steal_index (b->resized, 0));
        }
    }

    /* Drop any excess resized pics that exceeded max_resized */
    for (guint i = 0; i < a->resized->len; ++i) {
        g_hash_table_remove (a->cache->pic_table,
                             g_ptr_array_index (a->resized, i));
    }
    for (guint i = 0; i < b->resized->len; ++i) {
        g_hash_table_remove (a->cache->pic_table,
                             g_ptr_array_index (b->resized, i));
    }

    for (GSList *it = b->names; it; it = g_slist_next (it)) {
        g_hash_table_insert (a->cache->name_table, it->data, a);
    }
    for (guint i = 0; i < merged_orig->len; ++i) {
        g_hash_table_insert (a->cache->pic_table,
                             g_ptr_array_index (merged_orig, i), a);
    }
    for (guint i = 0; i < merged_res->len; ++i) {
        g_hash_table_insert (a->cache->pic_table,
                             g_ptr_array_index (merged_res, i), a);
    }
    for (GSList *it = b->images; it; it = g_slist_next (it)) {
        ((RrImage *)it->data)->set = a;
    }

    a->images = g_slist_concat (a->images, b->images);
    b->images = nullptr;
    a->names = g_slist_concat (a->names, b->names);
    b->names = nullptr;

    /* Stolen slots are NULL so unref only frees excess un-stolen resized pics */
    g_ptr_array_unref (a->original);
    g_ptr_array_unref (a->resized);
    a->original = merged_orig;
    a->resized = merged_res;

    g_ptr_array_unref (b->original);
    g_ptr_array_unref (b->resized);
    g_free (b);

    return a;
}

static void
image_set_add_name (RrImageSet *set, const gchar *name)
{
    gchar *n = g_strdup (name);
    set->names = g_slist_prepend (set->names, n);
    g_assert (g_hash_table_lookup (set->cache->name_table, n) == nullptr);
    g_hash_table_insert (set->cache->name_table, n, set);
}

/* RrImage */

static void
rr_image_free (RrImage *self)
{
    RrImageSet *set = self->set;
    set->images = g_slist_remove (set->images, self);
    if (!set->images) {
        image_set_free (set);
    }
}

void
rr_image_ref (RrImage *self)
{
    g_return_if_fail (self != nullptr);
    g_rc_box_acquire (self);
}

void
rr_image_unref (RrImage *self)
{
    if (self) {
        g_rc_box_release_full (self, (GDestroyNotify)rr_image_free);
    }
}

static RrImage *
image_new_from_pic (RrImageCache *cache, RrImagePic *pic)
{
    RrImageSet *set = g_hash_table_lookup (cache->pic_table, pic);
    if (set) {
        pic_free (pic);
        RrImage *self = set->images->data;
        rr_image_ref (self);
        return self;
    }

    RrImage *self = g_rc_box_new0 (RrImage);
    self->set = g_new0 (RrImageSet, 1);
    self->set->cache = cache;
    self->set->images = g_slist_append (nullptr, self);
    self->set->original =
        g_ptr_array_new_with_free_func ((GDestroyNotify)pic_free);
    self->set->resized =
        g_ptr_array_new_with_free_func ((GDestroyNotify)pic_free);

    image_set_add_picture (self->set, pic, true);
    return self;
}

void
rr_image_add_from_surface (RrImage *self, cairo_surface_t *surface)
{
    g_return_if_fail (self != nullptr);
    g_return_if_fail (surface != nullptr);
    g_return_if_fail (
        cairo_surface_status (surface) == CAIRO_STATUS_SUCCESS);

    RrImagePic *pic = pic_new_from_surface (cairo_surface_reference (surface));
    RrImageSet *set = g_hash_table_lookup (self->set->cache->pic_table, pic);
    if (set) {
        pic_free (pic);
        self->set = image_set_merge (self->set, set);
    } else {
        image_set_add_picture (self->set, pic, true);
    }
}

RrImage *
rr_image_new_from_surface (RrImageCache *cache, cairo_surface_t *surface)
{
    g_return_val_if_fail (cache != nullptr, nullptr);
    g_return_val_if_fail (surface != nullptr, nullptr);
    g_return_val_if_fail (
        cairo_surface_status (surface) == CAIRO_STATUS_SUCCESS, nullptr);

    return image_new_from_pic (
        cache, pic_new_from_surface (cairo_surface_reference (surface)));
}

void
rr_image_add_from_data (RrImage *self, const guint32 *data, gint w, gint h)
{
    g_return_if_fail (self != nullptr);
    g_return_if_fail (data != nullptr);
    g_return_if_fail (w > 0 && h > 0);

    cairo_surface_t *surf = surface_from_argb_data (data, w, h);
    if (!surf) {
        return;
    }

    rr_image_add_from_surface (self, surf);
    cairo_surface_destroy (surf);
}

RrImage *
rr_image_new_from_data (RrImageCache *cache, const guint32 *data,
                        gint w, gint h)
{
    g_return_val_if_fail (cache != nullptr, nullptr);
    g_return_val_if_fail (data != nullptr, nullptr);
    g_return_val_if_fail (w > 0 && h > 0, nullptr);

    cairo_surface_t *surf = surface_from_argb_data (data, w, h);
    if (!surf) {
        return nullptr;
    }

    RrImage *img = rr_image_new_from_surface (cache, surf);
    cairo_surface_destroy (surf);
    return img;
}

RrImage *
rr_image_new_from_name (RrImageCache *cache, const gchar *name)
{
    g_return_val_if_fail (cache != nullptr, nullptr);
    g_return_val_if_fail (name != nullptr, nullptr);

    RrImageSet *set = g_hash_table_lookup (cache->name_table, name);
    if (set) {
        RrImage *self = set->images->data;
        rr_image_ref (self);
        return self;
    }

    g_autoptr (GError) err = nullptr;
    g_autoptr (GdkPixbuf) pixbuf = gdk_pixbuf_new_from_file (name, &err);
    if (!pixbuf) {
        g_message ("Cannot load image \"%s\": %s", name,
                   err ? err->message : "unknown error");
        return nullptr;
    }

    cairo_surface_t *surf = surface_from_pixbuf (pixbuf);
    if (!surf) {
        g_message ("Cannot convert image \"%s\"", name);
        return nullptr;
    }

    RrImage *self = image_new_from_pic (cache, pic_new_from_surface (surf));
    image_set_add_name (self->set, name);
    return self;
}

/* Drawing */

static void
draw_surface (cairo_t *cr, cairo_surface_t *src, gint src_w, gint src_h,
              gint alpha, const RrRect *area)
{
    if (!src || src_w <= 0 || src_h <= 0) {
        return;
    }

    gint dx = area->x + (area->width - src_w) / 2;
    gint dy = area->y + (area->height - src_h) / 2;

    cairo_save (cr);
    cairo_rectangle (cr, area->x, area->y, area->width, area->height);
    cairo_clip (cr);
    cairo_set_source_surface (cr, src, (double)dx, (double)dy);
    cairo_paint_with_alpha (cr, CLAMP (alpha, 0, 255) / 255.0);
    cairo_restore (cr);
}

void
rr_image_draw_image (cairo_t *cr, RrTextureImage *img, RrRect *area)
{
    RrImage *self = img->image;
    RrImageSet *set = self->set;
    RrImagePic *pic = nullptr;
    bool free_pic = false;

    if (area->width <= 0 || area->height <= 0) {
        return;
    }

    /* Exact-fit original? */
    for (guint i = 0; i < set->original->len; ++i) {
        RrImagePic *cand = g_ptr_array_index (set->original, i);
        if ((cand->width >= cand->height && cand->width == area->width) ||
            (cand->width <= cand->height && cand->height == area->height)) {
            pic = cand;
            break;
        }
    }

    /* Exact-fit cached resize? */
    if (!pic) {
        for (guint i = 0; i < set->resized->len; ++i) {
            RrImagePic *cand = g_ptr_array_index (set->resized, i);
            if ((cand->width >= cand->height && cand->width == area->width) ||
                (cand->width <= cand->height && cand->height == area->height)) {
                /* Move to front (MRU) */
                if (i > 0) {
                    g_ptr_array_steal_index (set->resized, i);
                    g_ptr_array_insert (set->resized, 0, cand);
                }
                pic = cand;
                break;
            }
        }
    }

    if (!pic) {
        gint min_diff = -1, min_aspect_diff = -1;
        guint min_i = 0, min_aspect_i = 0;
        gdouble aspect = (gdouble)area->width / area->height;

        for (guint i = 0; i < set->original->len; ++i) {
            RrImagePic *cand = g_ptr_array_index (set->original, i);
            gint wdiff = cand->width - area->width;
            if (wdiff < 0) {
                wdiff *= 2; /* prefer scaling down over up */
            }
            gint hdiff = cand->height - area->height;
            if (hdiff < 0) {
                hdiff *= 2;
            }
            gint diff = wdiff * wdiff + hdiff * hdiff;

            if (min_diff < 0 || diff < min_diff) {
                min_diff = diff;
                min_i = i;
            }

            gdouble myasp = (gdouble)cand->width / cand->height;
            if (ABS (aspect - myasp) < 1e-7 &&
                (min_aspect_diff < 0 || diff < min_aspect_diff)) {
                min_aspect_diff = diff;
                min_aspect_i = i;
            }
        }

        guint best_i = (min_aspect_diff >= 0) ? min_aspect_i : min_i;
        RrImagePic *best = g_ptr_array_index (set->original, best_i);

        pic = resize_surface (best->surface, best->width, best->height,
                              area->width, area->height);
        if (!pic) {
            pic = best;
        } else {
            RrImageSet *cache_set =
                g_hash_table_lookup (set->cache->pic_table, pic);
            if (cache_set) {
                set = image_set_merge (set, cache_set);
                free_pic = true;
            } else if (set->cache->max_resized_saved > 0) {
                if (set->resized->len >= (guint)set->cache->max_resized_saved) {
                    image_set_remove_picture_at (set, set->resized->len - 1,
                                                 false);
                }
                image_set_add_picture (set, pic, false);
            } else {
                free_pic = true;
            }
        }
    }

    self->set = set;
    draw_surface (cr, pic->surface, pic->width, pic->height, img->alpha, area);

    if (free_pic) {
        pic_free (pic);
    }
}
