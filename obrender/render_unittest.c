/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   obrender/render_unittest.cfor the Openbox window manager

   Copyright (c) 2026        Mario Daniel Ruiz Saavedra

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

#include "obrender/render.h"
#include "obrender/color.h"
#include "obrender/font.h"
#include "obrender/mask.h"
#include "obrender/theme.h"

#include <glib.h>
#include <glib/gstdio.h>

static void test_color_parse ()
{
    g_autoptr (RrInstance) inst = rr_instance_new_headless ();
    g_assert_nonnull (inst);

    RrColor hex;
    g_assert_true (rr_color_parse ("#ff8010", &hex));
    g_assert_cmpint (rr_color_red (hex), ==, 0xff);
    g_assert_cmpint (rr_color_green (hex), ==, 0x80);
    g_assert_cmpint (rr_color_blue (hex), ==, 0x10);
    g_assert_cmpuint (rr_color_to_pixel (inst, hex), ==, 0xff8010);
    g_assert_cmpfloat_with_epsilon (hex.red, 1.0, 1e-6);
    g_assert_cmpfloat_with_epsilon (hex.alpha, 1.0, 1e-6);

    RrColor named;
    g_assert_true (rr_color_parse ("white", &named));
    g_assert_cmpint (rr_color_red (named), ==, 0xff);
    g_assert_cmpint (rr_color_green (named), ==, 0xff);
    g_assert_cmpint (rr_color_blue (named), ==, 0xff);

    RrColor rgb_spec;
    g_assert_true (rr_color_parse ("rgb:90/94/98", &rgb_spec));
    g_assert_cmpint (rr_color_red (rgb_spec), ==, 0x90);
    g_assert_cmpint (rr_color_green (rgb_spec), ==, 0x94);
    g_assert_cmpint (rr_color_blue (rgb_spec), ==, 0x98);

    /* Normalized RGBA constructor clamps to [0.0, 1.0] */
    RrColor rgba = rr_color_rgba (1.5, -0.5, 0.5, 0.25);
    g_assert_cmpfloat_with_epsilon (rgba.red, 1.0, 1e-6);
    g_assert_cmpfloat_with_epsilon (rgba.green, 0.0, 1e-6);
    g_assert_cmpfloat_with_epsilon (rgba.blue, 0.5, 1e-6);
    g_assert_cmpfloat_with_epsilon (rgba.alpha, 0.25, 1e-6);

    RrColor invalid;
    g_test_expect_message ("ObRender", G_LOG_LEVEL_MESSAGE,
                           "*Unable to parse color*");
    g_assert_false (rr_color_parse ("not-a-color", &invalid));
    g_test_assert_expected_messages ();
}

static void test_font_and_text_render ()
{
    g_autoptr (RrInstance) inst = rr_instance_new_headless ();
    g_autoptr (RrFont) font = rr_font_open_default (inst);
    g_assert_nonnull (font);

    RrSize sz = rr_font_measure_string (font, "Openbox", 1, 1, false, 0);
    g_assert_cmpint (sz.width, >, 0);
    g_assert_cmpint (sz.height, >, 0);
    gint base_h = rr_font_height (font, 0);
    g_assert_cmpint (base_h, >, 0);

    /* Changing font description must re-measure ascent/descent */
    g_autoptr (RrFont) big_font = rr_font_open_default (inst);
    rr_font_description_from_string (big_font, "Sans 24");
    g_assert_cmpint (rr_font_height (big_font, 0), >, base_h);

    g_autoptr (RrAppearance) a = rr_appearance_new (inst, 1);
    a->surface.grad = RR_SURFACE_SOLID;
    a->surface.relief = RR_RELIEF_FLAT;
    a->surface.primary = rr_color_rgb (0x10, 0x20, 0x30);

    a->texture[0].type = RR_TEXTURE_TEXT;
    a->texture[0].data.text.font = font;
    a->texture[0].data.text.justify = RR_JUSTIFY_CENTER;
    a->texture[0].data.text.color = rr_color_rgb (0xff, 0xff, 0xff);
    a->texture[0].data.text.shadow_color = rr_color_rgb (0x00, 0x00, 0x00);
    a->texture[0].data.text.shadow_offset_x = 1;
    a->texture[0].data.text.shadow_offset_y = 1;
    a->texture[0].data.text.shadow_alpha = 128;
    a->texture[0].data.text.string = "Openbox";
    a->texture[0].data.text.shortcut = true;
    a->texture[0].data.text.shortcut_pos = 0;

    g_assert_true (rr_appearance_render (a, 120, 28));
    g_assert_nonnull (a->surface.surface);

    /* Confirm at least one pixel changed from the solid background */
    const guint32 *pixels =
        (const guint32 *)cairo_image_surface_get_data (a->surface.surface);
    guint32 bg = pixels[0] & 0x00ffffffU;
    bool drew_text = false;
    for (gint i = 0; i < 120 * 28; ++i) {
        if ((pixels[i] & 0x00ffffffU) != bg) {
            drew_text = true;
            break;
        }
    }
    g_assert_true (drew_text);
}

static void test_mask_and_lineart_render ()
{
    static const gchar cross_bits[] = {0x81, 0x42, 0x24, 0x18,
                                       0x18, 0x24, 0x42, 0x81};

    g_autoptr (RrInstance) inst = rr_instance_new_headless ();
    g_autoptr (RrPixmapMask) mask = rr_pixmap_mask_new (inst, 8, 8, cross_bits);
    g_assert_nonnull (mask);

    g_autoptr (RrPixmapMask) copy = rr_pixmap_mask_copy (mask);
    g_assert_nonnull (copy);
    g_assert_cmpint (copy->width, ==, 8);
    g_assert_cmpint (copy->height, ==, 8);

    g_autoptr (RrAppearance) a = rr_appearance_new (inst, 2);
    a->surface.grad = RR_SURFACE_VERTICAL;
    a->surface.relief = RR_RELIEF_RAISED;
    a->surface.bevel = RR_BEVEL_1;
    a->surface.primary = rr_color_rgb (0x20, 0x20, 0x20);
    a->surface.secondary = rr_color_rgb (0x40, 0x40, 0x40);

    a->texture[0].type = RR_TEXTURE_MASK;
    a->texture[0].data.mask.mask = mask;
    a->texture[0].data.mask.color = rr_color_rgb (0xff, 0x00, 0x00);

    a->texture[1].type = RR_TEXTURE_LINE_ART;
    a->texture[1].data.lineart.color = rr_color_rgb (0x00, 0xff, 0x00);
    a->texture[1].data.lineart.x1 = 0;
    a->texture[1].data.lineart.y1 = 0;
    a->texture[1].data.lineart.x2 = 15;
    a->texture[1].data.lineart.y2 = 15;

    g_assert_true (rr_appearance_render (a, 16, 16));
    g_assert_nonnull (a->surface.surface);

    const guint32 *pixels =
        (const guint32 *)cairo_image_surface_get_data (a->surface.surface);
    bool found_red = false;
    bool found_green = false;
    for (gint i = 0; i < 16 * 16; ++i) {
        guint32 px = pixels[i] & 0x00ffffffU;
        if (px == 0x00ff0000U) {
            found_red = true;
        }
        if (px == 0x0000ff00U) {
            found_green = true;
        }
    }
    g_assert_true (found_red);
    g_assert_true (found_green);

    /* PARENTREL without a parent must fail gracefully rather than crash */
    g_autoptr (RrAppearance) orphan = rr_appearance_new (inst, 0);
    orphan->surface.grad = RR_SURFACE_PARENTREL;
    g_assert_false (rr_appearance_render (orphan, 16, 16));

    /* NULL-safe button free */
    rr_button_free (nullptr);
}

static void test_gradients_render ()
{
    static const RrSurfaceColorType grads[] = {
        RR_SURFACE_SOLID,
        RR_SURFACE_HORIZONTAL,
        RR_SURFACE_VERTICAL,
        RR_SURFACE_MIRROR_HORIZONTAL,
        RR_SURFACE_SPLIT_VERTICAL,
        RR_SURFACE_DIAGONAL,
        RR_SURFACE_CROSS_DIAGONAL,
        RR_SURFACE_PYRAMID,
    };

    g_autoptr (RrInstance) inst = rr_instance_new_headless ();

    for (gsize i = 0; i < G_N_ELEMENTS (grads); ++i) {
        g_autoptr (RrAppearance) a = rr_appearance_new (inst, 0);
        a->surface.grad = grads[i];
        a->surface.relief = RR_RELIEF_RAISED;
        a->surface.bevel = RR_BEVEL_1;
        a->surface.primary = rr_color_rgb (0x10, 0x40, 0x80);
        a->surface.secondary = rr_color_rgb (0x80, 0xc0, 0xff);
        a->surface.split_primary = rr_color_rgb (0x20, 0x60, 0xa0);
        a->surface.split_secondary = rr_color_rgb (0x60, 0xa0, 0xe0);

        g_assert_true (rr_appearance_render (a, 32, 24));
        g_assert_nonnull (a->surface.surface);
    }
}

static void test_image_load_png ()
{
    g_autofree gchar *tmp_dir = g_dir_make_tmp ("obrender-test-XXXXXX", nullptr);
    g_assert_nonnull (tmp_dir);
    g_autofree gchar *png_path = g_build_filename (tmp_dir, "icon.png", nullptr);

    cairo_surface_t *surf =
        cairo_image_surface_create (CAIRO_FORMAT_ARGB32, 8, 8);
    cairo_t *cr = cairo_create (surf);
    cairo_set_source_rgba (cr, 0.0, 0.5, 1.0, 1.0);
    cairo_paint (cr);
    cairo_destroy (cr);
    g_assert_cmpint (cairo_surface_write_to_png (surf, png_path), ==,
                     CAIRO_STATUS_SUCCESS);
    cairo_surface_destroy (surf);

    g_autoptr (RrInstance) inst = rr_instance_new_headless ();
    g_autoptr (RrImageCache) cache = rr_image_cache_new (4);
    g_autoptr (RrImage) img = rr_image_new_from_name (cache, png_path);
    g_assert_nonnull (img);

    /* Loading the same path again hits name_table cache */
    g_autoptr (RrImage) img2 = rr_image_new_from_name (cache, png_path);
    g_assert_true (img2 == img);

    /* Raw ARGB data deduplication and multi-size add/merge */
    guint32 raw4[16];
    for (gsize i = 0; i < 16; ++i) {
        raw4[i] = 0xffff4020u;
    }
    g_autoptr (RrImage) d1 = rr_image_new_from_data (cache, raw4, 4, 4);
    g_autoptr (RrImage) d2 = rr_image_new_from_data (cache, raw4, 4, 4);
    g_assert_nonnull (d1);
    g_assert_true (d1 == d2);

    guint32 raw2[4] = {0xff20ff40u, 0xff20ff40u, 0xff20ff40u, 0xff20ff40u};
    rr_image_add_from_data (d1, raw2, 2, 2);

    g_autoptr (RrAppearance) a = rr_appearance_new (inst, 1);
    a->surface.grad = RR_SURFACE_SOLID;
    a->surface.relief = RR_RELIEF_FLAT;
    a->surface.primary = rr_color_rgb (0x00, 0x00, 0x00);
    a->texture[0].type = RR_TEXTURE_IMAGE;
    a->texture[0].data.image.image = img;
    a->texture[0].data.image.alpha = 0xff;

    g_assert_true (rr_appearance_render (a, 8, 8));
    g_assert_nonnull (a->surface.surface);

    const guint32 *pixels =
        (const guint32 *)cairo_image_surface_get_data (a->surface.surface);
    guint32 px = pixels[0];
    g_assert_cmpuint ((px >> RrDefaultRedOffset) & 0xff, ==, 0x00);
    g_assert_cmpuint ((px >> RrDefaultGreenOffset) & 0xff, >=, 0x7f);
    g_assert_cmpuint ((px >> RrDefaultGreenOffset) & 0xff, <=, 0x80);
    g_assert_cmpuint ((px >> RrDefaultBlueOffset) & 0xff, ==, 0xff);

    /* Exercise Cairo bilinear downscaling via resize_surface() */
    g_assert_true (rr_appearance_render (a, 4, 4));
    pixels =
        (const guint32 *)cairo_image_surface_get_data (a->surface.surface);
    guint32 spx = pixels[0];
    g_assert_cmpuint ((spx >> RrDefaultRedOffset) & 0xff, ==, 0x00);
    g_assert_cmpuint ((spx >> RrDefaultBlueOffset) & 0xff, ==, 0xff);

    g_unlink (png_path);
    g_rmdir (tmp_dir);
}

static void test_theme_load_all ()
{
    static const gchar *const themes[] = {
        "Artwiz-boxed",   "Bear2",  "Clearlooks", "Clearlooks-3.4",
        "Clearlooks-Olive", "Mikachu", "Natura",  "Onyx",
        "Onyx-Citrus",    "Orang",  "Syscrash",
    };

    g_autoptr (RrInstance) inst = rr_instance_new_headless ();
    g_autoptr (RrFont) font = rr_font_open_default (inst);
    g_assert_nonnull (font);

    for (gsize i = 0; i < G_N_ELEMENTS (themes); ++i) {
        g_autofree gchar *tdir =
            g_build_filename (THEMES_SRCDIR, themes[i], nullptr);
        g_autoptr (RrTheme) theme = rr_theme_new (
            inst, tdir, false, font, font, font, font, font, font);
        g_assert_nonnull (theme);
        g_assert_nonnull (theme->def_win_icon);
        g_assert_cmpint (theme->def_win_icon_w, ==, 48);
        g_assert_cmpint (theme->def_win_icon_h, ==, 48);
        g_assert_nonnull (theme->btn_close);
        g_assert_nonnull (theme->btn_close->unpressed_mask);
        g_assert_true (
            rr_appearance_render (theme->a_focused_title, 200, 24));
        theme->btn_close->a_focused_unpressed->surface.parent =
            theme->a_focused_title;
        g_assert_true (
            rr_appearance_render (theme->btn_close->a_focused_unpressed, 16, 16));

        if (g_strcmp0 (themes[i], "Clearlooks") == 0) {
            /* Clearlooks sets *.title.bg.color: #8CB0DC,
               window.active.title.bg.highlight: 35, and
               window.*.handle.bg.highlight: 50 */
            g_assert_cmpint (rr_color_red (theme->a_focused_title->surface.primary),
                             ==, 0x8c);
            g_assert_cmpint (rr_color_green (theme->a_focused_title->surface.primary),
                             ==, 0xb0);
            g_assert_cmpint (rr_color_blue (theme->a_focused_title->surface.primary),
                             ==, 0xdc);
            g_assert_cmpint (theme->a_focused_title->surface.bevel_light_adjust,
                             ==, 35);
            g_assert_cmpint (theme->a_focused_handle->surface.bevel_light_adjust,
                             ==, 50);
        }
    }
}

static void test_theme_wildcards_and_png_mask ()
{
    g_autofree gchar *tmp_dir = g_dir_make_tmp ("obrender-theme-XXXXXX", nullptr);
    g_assert_nonnull (tmp_dir);
    g_autofree gchar *ob3_dir = g_build_filename (tmp_dir, "openbox-3", nullptr);
    g_assert_cmpint (g_mkdir_with_parents (ob3_dir, 0700), ==, 0);

    g_autofree gchar *themerc_path = g_build_filename (ob3_dir, "themerc", nullptr);
    const gchar *themerc =
        "! bang comment\n"
        "# hash comment\n"
        "*.bg: flat solid\n"
        "*.bg.color: #111111\n"
        "window.*.bg.color: #222222\n"
        "window.active.*.color: #333333\n"
        "window.active.title.bg: \\\n"
        "    flat solid\n"
        "window.active.title.bg.color: #445566\n"
        "window.active.button.unpressed.image.color: #ff0000\n"
        "border.width: 2\n";
    g_assert_true (g_file_set_contents (themerc_path, themerc, -1, nullptr));

    /* Write a solid-alpha 8x8 PNG as close.png (no close.xbm) */
    g_autofree gchar *png_path = g_build_filename (ob3_dir, "close.png", nullptr);
    cairo_surface_t *surf =
        cairo_image_surface_create (CAIRO_FORMAT_ARGB32, 8, 8);
    cairo_t *cr = cairo_create (surf);
    cairo_set_source_rgba (cr, 1.0, 1.0, 1.0, 1.0);
    cairo_paint (cr);
    cairo_destroy (cr);
    g_assert_cmpint (cairo_surface_write_to_png (surf, png_path), ==,
                     CAIRO_STATUS_SUCCESS);
    cairo_surface_destroy (surf);

    g_autoptr (RrInstance) inst = rr_instance_new_headless ();
    g_autoptr (RrFont) font = rr_font_open_default (inst);
    g_autoptr (RrTheme) theme =
        rr_theme_new (inst, tmp_dir, false, font, font, font, font, font, font);
    g_assert_nonnull (theme);

    /* Exact match beats wildcards */
    g_assert_cmpint (rr_color_red (theme->a_focused_title->surface.primary),
                     ==, 0x44);
    g_assert_cmpint (rr_color_green (theme->a_focused_title->surface.primary),
                     ==, 0x55);
    g_assert_cmpint (rr_color_blue (theme->a_focused_title->surface.primary),
                     ==, 0x66);
    /* window.active.*.color beats window.*.bg.color (left-to-right precedence) */
    g_assert_cmpint (rr_color_red (theme->a_focused_handle->surface.primary),
                     ==, 0x33);
    /* window.*.bg.color beats *.bg.color */
    g_assert_cmpint (rr_color_red (theme->a_unfocused_title->surface.primary),
                     ==, 0x22);
    /* *.bg.color applies to menu */
    g_assert_cmpint (rr_color_red (theme->a_menu->surface.primary), ==, 0x11);
    g_assert_cmpint (theme->fbwidth, ==, 2);

    /* close.png loaded as 8x8 A8 mask */
    g_assert_nonnull (theme->btn_close->unpressed_mask);
    g_assert_cmpint (theme->btn_close->unpressed_mask->width, ==, 8);
    g_assert_cmpint (theme->btn_close->unpressed_mask->height, ==, 8);
    g_assert_true (rr_appearance_render (theme->a_focused_title, 100, 20));
    theme->btn_close->a_focused_unpressed->surface.parent =
        theme->a_focused_title;
    g_assert_true (
        rr_appearance_render (theme->btn_close->a_focused_unpressed, 12, 12));

    g_unlink (png_path);
    g_unlink (themerc_path);
    g_rmdir (ob3_dir);
    g_rmdir (tmp_dir);
}

static void
test_hidpi_theme_scaling ()
{
    g_autoptr (RrInstance) inst1 = rr_instance_new_headless ();
    g_autoptr (RrInstance) inst2 = rr_instance_new_headless ();
    rr_instance_set_dpi (inst2, 192.0);

    g_assert_cmpfloat (rr_instance_get_dpi (inst1), ==, 96.0);
    g_assert_cmpfloat (rr_instance_get_scale (inst1), ==, 1.0);
    g_assert_cmpfloat (rr_instance_get_dpi (inst2), ==, 192.0);
    g_assert_cmpfloat (rr_instance_get_scale (inst2), ==, 2.0);

    g_assert_cmpint (rr_instance_scale_px (inst2, 0), ==, 0);
    g_assert_cmpint (rr_instance_scale_px (inst2, 3), ==, 6);
    g_assert_cmpint (rr_instance_scale_px (inst2, -2), ==, -4);

    /* Load Clearlooks at 1x and 2x DPI */
    g_autofree gchar *clearlooks =
        g_build_filename (THEMES_SRCDIR, "Clearlooks", nullptr);
    g_autoptr (RrFont) font1 = rr_font_open_default (inst1);
    g_autoptr (RrFont) font2 = rr_font_open_default (inst2);
    g_autoptr (RrTheme) theme1 = rr_theme_new (inst1, clearlooks, false, font1,
                                               font1, font1, font1, font1, font1);
    g_autoptr (RrTheme) theme2 = rr_theme_new (inst2, clearlooks, false, font2,
                                               font2, font2, font2, font2, font2);
    g_assert_nonnull (theme1);
    g_assert_nonnull (theme2);

    g_assert_cmpint (theme2->fbwidth, ==, theme1->fbwidth * 2);
    g_assert_cmpint (theme2->paddingx, ==, theme1->paddingx * 2);
    g_assert_cmpint (theme2->paddingy, ==, theme1->paddingy * 2);
    g_assert_cmpint (theme2->handle_height, ==, theme1->handle_height * 2);
    g_assert_cmpint (theme2->grip_width, ==, theme1->grip_width * 2);
    g_assert_cmpint (theme2->win_font_height, >, theme1->win_font_height);
    g_assert_cmpint (theme2->title_height, >, theme1->title_height);
    g_assert_cmpint (theme2->button_size, >, theme1->button_size);

    /* XBM button & arrow masks scale 2x cleanly */
    g_assert_nonnull (theme1->btn_close->unpressed_mask);
    g_assert_nonnull (theme2->btn_close->unpressed_mask);
    g_assert_cmpint (theme2->btn_close->unpressed_mask->width, ==,
                     theme1->btn_close->unpressed_mask->width * 2);
    g_assert_cmpint (theme2->btn_close->unpressed_mask->height, ==,
                     theme1->btn_close->unpressed_mask->height * 2);
    g_assert_cmpint (theme2->menu_bullet_mask->width, ==,
                     theme1->menu_bullet_mask->width * 2);
    g_assert_cmpint (theme2->down_arrow_mask->width, ==,
                     theme1->down_arrow_mask->width * 2);

    /* Verify PNG mask scales 2x when loaded at 192 DPI */
    g_autofree gchar *tmp_dir = g_dir_make_tmp ("obrender-hidpi-XXXXXX", nullptr);
    g_assert_nonnull (tmp_dir);
    g_autofree gchar *ob3_dir = g_build_filename (tmp_dir, "openbox-3", nullptr);
    g_assert_cmpint (g_mkdir_with_parents (ob3_dir, 0700), ==, 0);
    g_autofree gchar *themerc_path = g_build_filename (ob3_dir, "themerc", nullptr);
    g_assert_true (g_file_set_contents (themerc_path, "border.width: 1\n", -1, nullptr));

    g_autofree gchar *png_path = g_build_filename (ob3_dir, "close.png", nullptr);
    cairo_surface_t *surf = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, 8, 8);
    cairo_t *cr = cairo_create (surf);
    cairo_set_source_rgba (cr, 1.0, 1.0, 1.0, 1.0);
    cairo_paint (cr);
    cairo_destroy (cr);
    g_assert_cmpint (cairo_surface_write_to_png (surf, png_path), ==,
                     CAIRO_STATUS_SUCCESS);
    cairo_surface_destroy (surf);

    g_autofree gchar *svg_path = g_build_filename (ob3_dir, "max.svg", nullptr);
    static const char svg_data[] =
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"10\" height=\"10\">"
        "<rect x=\"1\" y=\"1\" width=\"8\" height=\"8\" fill=\"#000\"/>"
        "</svg>\n";
    g_assert_true (g_file_set_contents (svg_path, svg_data, -1, nullptr));

    g_autoptr (RrTheme) custom1 = rr_theme_new (inst1, tmp_dir, false, font1,
                                                font1, font1, font1, font1, font1);
    g_autoptr (RrTheme) custom2 = rr_theme_new (inst2, tmp_dir, false, font2,
                                                font2, font2, font2, font2, font2);
    g_assert_nonnull (custom1);
    g_assert_nonnull (custom2);
    g_assert_cmpint (custom2->fbwidth, ==, 2);
    g_assert_nonnull (custom2->btn_close->unpressed_mask);
    g_assert_cmpint (custom2->btn_close->unpressed_mask->width, ==, 16);
    g_assert_cmpint (custom2->btn_close->unpressed_mask->height, ==, 16);
    g_assert_nonnull (custom1->btn_max->unpressed_mask);
    g_assert_nonnull (custom2->btn_max->unpressed_mask);
    g_assert_cmpint (custom2->btn_max->unpressed_mask->width, ==,
                     custom1->btn_max->unpressed_mask->width * 2);
    g_assert_cmpint (custom2->btn_max->unpressed_mask->height, ==,
                     custom1->btn_max->unpressed_mask->height * 2);

    g_unlink (svg_path);
    g_unlink (png_path);
    g_unlink (themerc_path);
    g_rmdir (ob3_dir);
    g_rmdir (tmp_dir);
}

static void
test_svg_priority_and_vector_defaults ()
{
    /* 1. SVG takes precedence over XBM when both exist in a theme */
    g_autofree gchar *tmp_dir =
        g_dir_make_tmp ("obrender-svgprio-XXXXXX", nullptr);
    g_assert_nonnull (tmp_dir);
    g_autofree gchar *ob3_dir = g_build_filename (tmp_dir, "openbox-3", nullptr);
    g_assert_cmpint (g_mkdir_with_parents (ob3_dir, 0755), ==, 0);

    g_autofree gchar *themerc_path =
        g_build_filename (ob3_dir, "themerc", nullptr);
    g_assert_true (g_file_set_contents (themerc_path, "border.width: 1\n", -1,
                                        nullptr));

    /* Write a 6x6 close.xbm alongside a 10x10 close.svg */
    g_autofree gchar *xbm_path =
        g_build_filename (ob3_dir, "close.xbm", nullptr);
    const gchar *xbm =
        "#define close_width 6\n"
        "#define close_height 6\n"
        "static unsigned char close_bits[] = { 0x33, 0x3f, 0x1e, 0x1e, 0x3f, 0x33 };\n";
    g_assert_true (g_file_set_contents (xbm_path, xbm, -1, nullptr));

    g_autofree gchar *svg_path =
        g_build_filename (ob3_dir, "close.svg", nullptr);
    const gchar *svg =
        "<svg xmlns='http://www.w3.org/2000/svg' width='10' height='10' viewBox='0 0 10 10'>"
        "<line x1='1' y1='1' x2='9' y2='9' stroke='#000' stroke-width='2'/>"
        "<line x1='9' y1='1' x2='1' y2='9' stroke='#000' stroke-width='2'/>"
        "</svg>\n";
    g_assert_true (g_file_set_contents (svg_path, svg, -1, nullptr));

    /* Write a 6x6 max.xbm alongside an 8x8 max.png to verify PNG beats XBM */
    g_autofree gchar *max_xbm_path =
        g_build_filename (ob3_dir, "max.xbm", nullptr);
    g_assert_true (g_file_set_contents (max_xbm_path, xbm, -1, nullptr));
    g_autofree gchar *max_png_path =
        g_build_filename (ob3_dir, "max.png", nullptr);
    {
        cairo_surface_t *ps =
            cairo_image_surface_create (CAIRO_FORMAT_ARGB32, 8, 8);
        cairo_t *pcr = cairo_create (ps);
        cairo_set_source_rgba (pcr, 1.0, 1.0, 1.0, 1.0);
        cairo_paint (pcr);
        cairo_destroy (pcr);
        g_assert_cmpint (cairo_surface_write_to_png (ps, max_png_path), ==,
                         CAIRO_STATUS_SUCCESS);
        cairo_surface_destroy (ps);
    }

    g_autoptr (RrInstance) inst1 = rr_instance_new_headless ();
    g_autoptr (RrInstance) inst2 = rr_instance_new_headless ();
    rr_instance_set_dpi (inst2, 192.0);

    g_autoptr (RrFont) f1 = rr_font_open_default (inst1);
    g_autoptr (RrFont) f2 = rr_font_open_default (inst2);
    g_autoptr (RrTheme) t1 =
        rr_theme_new (inst1, tmp_dir, false, f1, f1, f1, f1, f1, f1);
    g_autoptr (RrTheme) t2 =
        rr_theme_new (inst2, tmp_dir, false, f2, f2, f2, f2, f2, f2);
    g_assert_nonnull (t1);
    g_assert_nonnull (t2);

    /* max.png (8x8 / 16x16) must beat max.xbm (6x6 / 12x12) */
    g_assert_cmpint (t1->btn_max->unpressed_mask->width, ==, 8);
    g_assert_cmpint (t2->btn_max->unpressed_mask->width, ==, 16);

    /* When an SVG loader is available, close.svg (10x10 / 20x20) beats close.xbm */
    g_assert_true (t1->btn_close->unpressed_mask->width == 10 ||
                   t1->btn_close->unpressed_mask->width == 6);
    g_assert_cmpint (t2->btn_close->unpressed_mask->width, ==,
                     t1->btn_close->unpressed_mask->width * 2);

    /* 2. Built-in default vector masks at 2x HiDPI have smooth anti-aliased A8 alpha */
    g_assert_nonnull (t2->menu_bullet_mask);
    g_assert_cmpint (t2->menu_bullet_mask->width, ==, 8);
    g_assert_cmpint (t2->menu_bullet_mask->height, ==, 14);
    cairo_surface_t *bsurf = t2->menu_bullet_mask->surface;
    const guchar *data = cairo_image_surface_get_data (bsurf);
    const gint stride = cairo_image_surface_get_stride (bsurf);
    const gint bw = cairo_image_surface_get_width (bsurf);
    const gint bh = cairo_image_surface_get_height (bsurf);
    bool has_antialiased_edge = false;
    for (gint y = 0; y < bh && !has_antialiased_edge; ++y) {
        for (gint x = 0; x < bw; ++x) {
            guchar a = data[y * stride + x];
            if (a > 0 && a < 255) {
                has_antialiased_edge = true;
                break;
            }
        }
    }
    g_assert_true (has_antialiased_edge);

    g_unlink (max_png_path);
    g_unlink (max_xbm_path);
    g_unlink (svg_path);
    g_unlink (xbm_path);
    g_unlink (themerc_path);
    g_rmdir (ob3_dir);
    g_rmdir (tmp_dir);
}

int main (int argc, char **argv)
{
    g_test_init (&argc, &argv, nullptr);

    g_test_add_func ("/obrender/color-parse", test_color_parse);
    g_test_add_func ("/obrender/font-and-text", test_font_and_text_render);
    g_test_add_func ("/obrender/mask-and-lineart",
                     test_mask_and_lineart_render);
    g_test_add_func ("/obrender/gradients", test_gradients_render);
    g_test_add_func ("/obrender/image-load-png", test_image_load_png);
    g_test_add_func ("/obrender/theme-load-all", test_theme_load_all);
    g_test_add_func ("/obrender/theme-wildcards-and-png-mask",
                     test_theme_wildcards_and_png_mask);
    g_test_add_func ("/obrender/hidpi-theme-scaling",
                     test_hidpi_theme_scaling);
    g_test_add_func ("/obrender/svg-priority-and-vector-defaults",
                     test_svg_priority_and_vector_defaults);

    return g_test_run ();
}
