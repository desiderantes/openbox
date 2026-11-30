#include "obrender/render.h"
#include "obrender/color.h"
#include "obrender/font.h"
#include "obrender/mask.h"

#include <glib.h>
#include <glib/gstdio.h>

static void test_color_parse (void)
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

static void test_font_and_text_render (void)
{
    g_autoptr (RrInstance) inst = rr_instance_new_headless ();
    g_autoptr (RrFont) font = rr_font_open_default (inst);
    g_assert_nonnull (font);

    g_autofree RrSize *sz =
        rr_font_measure_string (font, "Openbox", 1, 1, FALSE, 0);
    g_assert_nonnull (sz);
    g_assert_cmpint (sz->width, >, 0);
    g_assert_cmpint (sz->height, >, 0);
    g_assert_cmpint (rr_font_height (font, 0), >, 0);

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
    a->texture[0].data.text.shortcut = TRUE;
    a->texture[0].data.text.shortcut_pos = 0;

    g_assert_true (rr_appearance_render (a, 120, 28));
    g_assert_nonnull (a->surface.pixel_data);

    /* Confirm at least one pixel changed from the solid background */
    RrPixel32 bg = a->surface.pixel_data[0] & 0x00ffffffU;
    gboolean drew_text = FALSE;
    for (gint i = 0; i < 120 * 28; ++i) {
        if ((a->surface.pixel_data[i] & 0x00ffffffU) != bg) {
            drew_text = TRUE;
            break;
        }
    }
    g_assert_true (drew_text);
}

static void test_mask_and_lineart_render (void)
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
    g_assert_nonnull (a->surface.pixel_data);

    gboolean found_red = FALSE;
    gboolean found_green = FALSE;
    for (gint i = 0; i < 16 * 16; ++i) {
        RrPixel32 px = a->surface.pixel_data[i] & 0x00ffffffU;
        if (px == 0x00ff0000U) {
            found_red = TRUE;
        }
        if (px == 0x0000ff00U) {
            found_green = TRUE;
        }
    }
    g_assert_true (found_red);
    g_assert_true (found_green);
}

static void test_gradients_render (void)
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
        g_assert_nonnull (a->surface.pixel_data);
    }
}

static void test_image_load_png (void)
{
    g_autofree gchar *tmp_dir = g_dir_make_tmp ("obrender-test-XXXXXX", NULL);
    g_assert_nonnull (tmp_dir);
    g_autofree gchar *png_path = g_build_filename (tmp_dir, "icon.png", NULL);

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

    /* Verify exact pixels decoded by gdk-pixbuf */
    g_assert_cmpint (img->set->n_original, ==, 1);
    RrPixel32 loaded_px = img->set->original[0]->data[0];
    g_assert_cmpuint ((loaded_px >> RrDefaultAlphaOffset) & 0xff, ==, 0xff);
    g_assert_cmpuint ((loaded_px >> RrDefaultRedOffset) & 0xff, ==, 0x00);
    g_assert_cmpuint ((loaded_px >> RrDefaultGreenOffset) & 0xff, >=, 0x7f);
    g_assert_cmpuint ((loaded_px >> RrDefaultGreenOffset) & 0xff, <=, 0x80);
    g_assert_cmpuint ((loaded_px >> RrDefaultBlueOffset) & 0xff, ==, 0xff);

    g_autoptr (RrAppearance) a = rr_appearance_new (inst, 1);
    a->surface.grad = RR_SURFACE_SOLID;
    a->surface.relief = RR_RELIEF_FLAT;
    a->surface.primary = rr_color_rgb (0x00, 0x00, 0x00);
    a->texture[0].type = RR_TEXTURE_IMAGE;
    a->texture[0].data.image.image = img;
    a->texture[0].data.image.alpha = 0xff;

    g_assert_true (rr_appearance_render (a, 8, 8));
    g_assert_nonnull (a->surface.pixel_data);

    RrPixel32 px = a->surface.pixel_data[0];
    g_assert_cmpuint ((px >> RrDefaultRedOffset) & 0xff, ==, 0x00);
    g_assert_cmpuint ((px >> RrDefaultGreenOffset) & 0xff, >=, 0x7f);
    g_assert_cmpuint ((px >> RrDefaultGreenOffset) & 0xff, <=, 0x80);
    g_assert_cmpuint ((px >> RrDefaultBlueOffset) & 0xff, ==, 0xff);

    /* Also exercise gdk-pixbuf downscaling via resize_image() */
    g_assert_true (rr_appearance_render (a, 4, 4));
    RrPixel32 spx = a->surface.pixel_data[0];
    g_assert_cmpuint ((spx >> RrDefaultRedOffset) & 0xff, ==, 0x00);
    g_assert_cmpuint ((spx >> RrDefaultBlueOffset) & 0xff, ==, 0xff);

    g_unlink (png_path);
    g_rmdir (tmp_dir);
}

int main (int argc, char **argv)
{
    g_test_init (&argc, &argv, NULL);

    g_test_add_func ("/obrender/color-parse", test_color_parse);
    g_test_add_func ("/obrender/font-and-text", test_font_and_text_render);
    g_test_add_func ("/obrender/mask-and-lineart",
                     test_mask_and_lineart_render);
    g_test_add_func ("/obrender/gradients", test_gradients_render);
    g_test_add_func ("/obrender/image-load-png", test_image_load_png);

    return g_test_run ();
}
