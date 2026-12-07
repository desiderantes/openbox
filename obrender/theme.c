/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   theme.c for the Openbox window manager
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
#include "color.h"
#include "font.h"
#include "mask.h"
#include "theme.h"
#include "obt/paths.h"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

typedef struct _ThemeDb ThemeDb;

struct fallbacks {
    RrAppearance *focused_disabled;
    RrAppearance *unfocused_disabled;
    RrAppearance *focused_hover;
    RrAppearance *unfocused_hover;
    RrAppearance *focused_unpressed;
    RrAppearance *focused_pressed;
    RrAppearance *unfocused_unpressed;
    RrAppearance *unfocused_pressed;
    RrAppearance *focused_hover_toggled;
    RrAppearance *unfocused_hover_toggled;
    RrAppearance *focused_unpressed_toggled;
    RrAppearance *focused_pressed_toggled;
    RrAppearance *unfocused_unpressed_toggled;
    RrAppearance *unfocused_pressed_toggled;
};

static ThemeDb* loaddb(const gchar *name, gchar **path);
static void themedb_free(ThemeDb *db);
static bool read_int(ThemeDb *db, const gchar *rname, gint *value);
static bool read_string(ThemeDb *db, const gchar *rname, const gchar **value);
static bool read_color(ThemeDb *db, const gchar *rname, RrColor *value);
typedef enum {
    DEFAULT_MASK_CLOSE,
    DEFAULT_MASK_MAX,
    DEFAULT_MASK_MAX_TOGGLED,
    DEFAULT_MASK_ICONIFY,
    DEFAULT_MASK_DESK,
    DEFAULT_MASK_DESK_TOGGLED,
    DEFAULT_MASK_SHADE,
    DEFAULT_MASK_BULLET,
    DEFAULT_MASK_UP_ARROW,
    DEFAULT_MASK_DOWN_ARROW,
} DefaultMaskKind;

static RrPixmapMask *make_default_mask (const RrInstance *inst,
                                        DefaultMaskKind kind,
                                        gint w, gint h,
                                        const guchar *xbm_bits);
static bool read_mask(const RrInstance *inst, const gchar *path,
                          const gchar *maskname, RrPixmapMask **value);
static bool read_appearance(ThemeDb *db,
                                const gchar *rname, RrAppearance *value,
                                bool allow_trans);
static int parse_inline_number(const char *p);
static guint32 *read_default_win_icon (gint *out_w, gint *out_h);
static void set_default_appearance(RrAppearance *a);
static void read_button_styles(ThemeDb *db, const RrInstance *inst, 
                               gchar *path,
                               const RrTheme *theme, RrButton *btn, 
                               const gchar *btnname,
                               struct fallbacks *fbs,
                               guchar *normal_mask,
                               guchar *toggled_mask);

static RrFont *get_font(RrFont *target, RrFont **default_font,
                        const RrInstance *inst)
{
    if (target) {
        rr_font_ref(target);
        return target;
    } else {
        /* Only load the default font once */
        if (*default_font) {
            rr_font_ref(*default_font);
        } else {
            *default_font = rr_font_open_default(inst);
        }
        return *default_font;
    }
}

#define READ_INT(x_resstr, x_var, x_min, x_max, x_def) \
    if (!read_int(db, x_resstr, & (x_var)) || \
            (x_var) < (x_min) || (x_var) > (x_max)) \
        (x_var) = x_def;

#define READ_COLOR(x_resstr, x_var, x_def) \
    if (!read_color (db, x_resstr, & (x_var))) \
        (x_var) = x_def;

#define READ_COLOR_(x_res1, x_res2, x_var, x_def) \
    if (!read_color (db, x_res1, & (x_var)) && \
        !read_color (db, x_res2, & (x_var))) \
        (x_var) = x_def;

#define READ_MASK_COPY(x_file, x_var, x_copysrc) \
    if (!read_mask(inst, path, x_file, & (x_var))) \
        (x_var) = rr_pixmap_mask_copy(x_copysrc);

#define READ_APPEARANCE(x_resstr, x_var, x_parrel) \
    if (!read_appearance (db, x_resstr, x_var, x_parrel)) \
        set_default_appearance(x_var);

#define READ_APPEARANCE_COPY(x_resstr, x_var, x_parrel, x_defval) \
    if (!read_appearance (db, x_resstr, x_var, x_parrel)) {\
        rr_appearance_free(x_var); \
        (x_var) = rr_appearance_copy(x_defval); }

#define READ_APPEARANCE_COPY_TEXTURES(x_resstr, x_var, x_parrel, x_defval, n_tex) \
    if (!read_appearance (db, x_resstr, x_var, x_parrel)) {\
        rr_appearance_free(x_var); \
        (x_var) = rr_appearance_copy(x_defval); \
        rr_appearance_remove_textures(x_var); \
        rr_appearance_add_textures(x_var, 5); }

#define READ_APPEARANCE_(x_res1, x_res2, x_var, x_parrel, x_defval) \
    if (!read_appearance (db, x_res1, x_var, x_parrel) && \
        !read_appearance (db, x_res2, x_var, x_parrel)) {\
        rr_appearance_free(x_var); \
        (x_var) = rr_appearance_copy(x_defval); }

RrTheme* rr_theme_new(const RrInstance *inst, const gchar *name,
                    bool allow_fallback,
                    RrFont *active_window_font, RrFont *inactive_window_font,
                    RrFont *menu_title_font, RrFont *menu_item_font,
                    RrFont *active_osd_font, RrFont *inactive_osd_font)
{
    ThemeDb *db = nullptr;
    RrJustify winjust, mtitlejust;
    const gchar *str;
    RrTheme *theme;
    RrFont *default_font = nullptr;
    gchar *path;
    gint menu_overlap = 0;
    struct fallbacks fbs;

    if (name) {
        db = loaddb(name, &path);
        if (db == nullptr) {
            g_message("Unable to load the theme '%s'", name);
            if (allow_fallback)
                g_message("Falling back to the default theme '%s'",
                          DEFAULT_THEME);
            /* fallback to the default theme */
            name = nullptr;
        }
    }
    if (name == nullptr) {
        if (allow_fallback) {
            db = loaddb(DEFAULT_THEME, &path);
            if (db == nullptr) {
                g_message("Unable to load the theme '%s'", DEFAULT_THEME);
                return nullptr;
            }
        } else
            return nullptr;
    }

    /* initialize temp reading textures */
    fbs.focused_disabled = rr_appearance_new(inst, 1);
    fbs.unfocused_disabled = rr_appearance_new(inst, 1);
    fbs.focused_hover = rr_appearance_new(inst, 1);
    fbs.unfocused_hover = rr_appearance_new(inst, 1);
    fbs.focused_unpressed_toggled = rr_appearance_new(inst, 1);
    fbs.unfocused_unpressed_toggled = rr_appearance_new(inst, 1);
    fbs.focused_hover_toggled = rr_appearance_new(inst, 1);
    fbs.unfocused_hover_toggled = rr_appearance_new(inst, 1);
    fbs.focused_pressed_toggled = rr_appearance_new(inst, 1);
    fbs.unfocused_pressed_toggled = rr_appearance_new(inst, 1);
    fbs.focused_unpressed = rr_appearance_new(inst, 1);
    fbs.focused_pressed = rr_appearance_new(inst, 1);
    fbs.unfocused_unpressed = rr_appearance_new(inst, 1);
    fbs.unfocused_pressed = rr_appearance_new(inst, 1);

    /* initialize theme */
    theme = g_new0(RrTheme, 1);

    theme->inst = inst;
    theme->name = g_strdup(name ? name : DEFAULT_THEME);

    /* init buttons */
    theme->btn_max = rr_button_new(inst);
    theme->btn_close = rr_button_new(inst);
    theme->btn_desk = rr_button_new(inst);
    theme->btn_shade = rr_button_new(inst);
    theme->btn_iconify = rr_button_new(inst);

    /* init appearances */
    theme->a_focused_grip = rr_appearance_new(inst, 0);
    theme->a_unfocused_grip = rr_appearance_new(inst, 0);
    theme->a_focused_title = rr_appearance_new(inst, 0);
    theme->a_unfocused_title = rr_appearance_new(inst, 0);
    theme->a_focused_label = rr_appearance_new(inst, 1);
    theme->a_unfocused_label = rr_appearance_new(inst, 1);
    theme->a_icon = rr_appearance_new(inst, 1);
    theme->a_focused_handle = rr_appearance_new(inst, 0);
    theme->a_unfocused_handle = rr_appearance_new(inst, 0);
    theme->a_menu = rr_appearance_new(inst, 0);
    theme->a_menu_title = rr_appearance_new(inst, 0);
    theme->a_menu_text_title = rr_appearance_new(inst, 1);
    theme->a_menu_normal = rr_appearance_new(inst, 0);
    theme->a_menu_selected = rr_appearance_new(inst, 0);
    theme->a_menu_disabled = rr_appearance_new(inst, 0);
    /* a_menu_disabled_selected is copied from a_menu_selected */
    theme->a_menu_text_normal = rr_appearance_new(inst, 1);
    theme->a_menu_text_selected = rr_appearance_new(inst, 1);
    theme->a_menu_text_disabled = rr_appearance_new(inst, 1);
    theme->a_menu_text_disabled_selected = rr_appearance_new(inst, 1);
    theme->a_menu_bullet_normal = rr_appearance_new(inst, 1);
    theme->a_menu_bullet_selected = rr_appearance_new(inst, 1);
    theme->a_clear = rr_appearance_new(inst, 0);
    theme->a_clear_tex = rr_appearance_new(inst, 1);
    theme->osd_bg = rr_appearance_new(inst, 0);
    theme->osd_hilite_label = rr_appearance_new(inst, 1);
    theme->osd_hilite_bg = rr_appearance_new(inst, 0);
    theme->osd_unhilite_label = rr_appearance_new(inst, 1);
    theme->osd_unhilite_bg = rr_appearance_new(inst, 0);
    theme->osd_unpressed_button = rr_appearance_new(inst, 1);
    theme->osd_pressed_button = rr_appearance_new(inst, 5);
    theme->osd_focused_button = rr_appearance_new(inst, 5);

    /* load the font stuff */
    theme->win_font_focused = get_font(active_window_font,
                                       &default_font, inst);
    theme->win_font_unfocused = get_font(inactive_window_font,
                                         &default_font, inst);

    winjust = RR_JUSTIFY_LEFT;
    if (read_string(db, "window.label.text.justify", &str)) {
        if (!g_ascii_strcasecmp(str, "right"))
            winjust = RR_JUSTIFY_RIGHT;
        else if (!g_ascii_strcasecmp(str, "center"))
            winjust = RR_JUSTIFY_CENTER;
    }

    theme->menu_title_font = get_font(menu_title_font, &default_font, inst);

    mtitlejust = RR_JUSTIFY_LEFT;
    if (read_string(db, "menu.title.text.justify", &str)) {
        if (!g_ascii_strcasecmp(str, "right"))
            mtitlejust = RR_JUSTIFY_RIGHT;
        else if (!g_ascii_strcasecmp(str, "center"))
            mtitlejust = RR_JUSTIFY_CENTER;
    }

    theme->menu_font = get_font(menu_item_font, &default_font, inst);

    theme->osd_font_hilite = get_font(active_osd_font, &default_font, inst);
    theme->osd_font_unhilite = get_font(inactive_osd_font, &default_font,inst);

    /* load direct dimensions (then scale for HiDPI) */
    READ_INT("menu.overlap", menu_overlap, -100, 100, 0);
    READ_INT("menu.overlap.x", theme->menu_overlap_x, -100, 100, menu_overlap);
    READ_INT("menu.overlap.y", theme->menu_overlap_y, -100, 100, menu_overlap);
    READ_INT("window.handle.width", theme->handle_height, 0, 100, 6);
    READ_INT("padding.width", theme->paddingx, 0, 100, 3);
    READ_INT("padding.height", theme->paddingy, 0, 100, theme->paddingx);
    READ_INT("border.width", theme->fbwidth, 0, 100, 1);
    READ_INT("menu.border.width", theme->mbwidth, 0, 100, theme->fbwidth);
    READ_INT("osd.border.width", theme->obwidth, 0, 100, theme->fbwidth);
    READ_INT("undecorated.border.width", theme->ubwidth, 0, 100, theme->fbwidth);
    READ_INT("menu.separator.width", theme->menu_sep_width, 1, 100, 1);
    READ_INT("menu.separator.padding.width", theme->menu_sep_paddingx, 0, 100, 6);
    READ_INT("menu.separator.padding.height", theme->menu_sep_paddingy, 0, 100, 3);
    READ_INT("window.client.padding.width", theme->cbwidthx, 0, 100, theme->paddingx);
    READ_INT("window.client.padding.height", theme->cbwidthy, 0, 100, theme->cbwidthx);

    theme->menu_overlap_x = rr_instance_scale_px(inst, theme->menu_overlap_x);
    theme->menu_overlap_y = rr_instance_scale_px(inst, theme->menu_overlap_y);
    theme->handle_height = rr_instance_scale_px(inst, theme->handle_height);
    theme->paddingx = rr_instance_scale_px(inst, theme->paddingx);
    theme->paddingy = rr_instance_scale_px(inst, theme->paddingy);
    theme->fbwidth = rr_instance_scale_px(inst, theme->fbwidth);
    theme->mbwidth = rr_instance_scale_px(inst, theme->mbwidth);
    theme->obwidth = rr_instance_scale_px(inst, theme->obwidth);
    theme->ubwidth = rr_instance_scale_px(inst, theme->ubwidth);
    theme->menu_sep_width = rr_instance_scale_px(inst, theme->menu_sep_width);
    theme->menu_sep_paddingx = rr_instance_scale_px(inst, theme->menu_sep_paddingx);
    theme->menu_sep_paddingy = rr_instance_scale_px(inst, theme->menu_sep_paddingy);
    theme->cbwidthx = rr_instance_scale_px(inst, theme->cbwidthx);
    theme->cbwidthy = rr_instance_scale_px(inst, theme->cbwidthy);

    /* load colors */
    READ_COLOR_("window.active.border.color",
                "border.color",
                theme->frame_focused_border_color,
                rr_color_rgb(0, 0, 0));
    READ_COLOR("window.undecorated.active.border.color",
               theme->frame_undecorated_focused_border_color,
               theme->frame_focused_border_color);
    READ_COLOR("window.active.title.separator.color",
               theme->title_separator_focused_color,
               theme->frame_focused_border_color);

    READ_COLOR("window.inactive.border.color",
               theme->frame_unfocused_border_color,
               theme->frame_focused_border_color);

    READ_COLOR("window.undecorated.inactive.border.color",
               theme->frame_undecorated_unfocused_border_color,
               theme->frame_unfocused_border_color);

    READ_COLOR("window.inactive.title.separator.color",
               theme->title_separator_unfocused_color,
               theme->frame_unfocused_border_color);

    READ_COLOR("menu.border.color",
               theme->menu_border_color,
               theme->frame_focused_border_color);

    READ_COLOR("osd.border.color", 
               theme->osd_border_color,
               theme->frame_focused_border_color);

    READ_COLOR("window.active.client.color",
               theme->cb_focused_color,
               rr_color_rgb(0xff, 0xff, 0xff));

    READ_COLOR("window.inactive.client.color",
               theme->cb_unfocused_color,
               rr_color_rgb(0xff, 0xff, 0xff));

    READ_COLOR("window.active.label.text.color",
               theme->title_focused_color,
               rr_color_rgb(0x0, 0x0, 0x0));

    READ_COLOR("window.inactive.label.text.color",
               theme->title_unfocused_color,
               rr_color_rgb(0xff, 0xff, 0xff));

    READ_COLOR_("osd.active.label.text.color",
                "osd.label.text.color",
                theme->osd_text_active_color,
                theme->title_focused_color);

    READ_COLOR_("osd.inactive.label.text.color",
                "osd.label.text.color",
                theme->osd_text_inactive_color,
                theme->title_unfocused_color);

    READ_COLOR("window.active.button.unpressed.image.color",
               theme->titlebut_focused_unpressed_color,
               rr_color_rgb(0, 0, 0));

    READ_COLOR("window.inactive.button.unpressed.image.color",
               theme->titlebut_unfocused_unpressed_color,
               rr_color_rgb(0xff, 0xff, 0xff));

    READ_COLOR("window.active.button.pressed.image.color",
               theme->titlebut_focused_pressed_color,
               theme->titlebut_focused_unpressed_color);

    READ_COLOR("window.inactive.button.pressed.image.color",
               theme->titlebut_unfocused_pressed_color,
               theme->titlebut_unfocused_unpressed_color);

    READ_COLOR("window.active.button.disabled.image.color",
               theme->titlebut_focused_disabled_color,
               rr_color_rgb(0xff, 0xff, 0xff));

    READ_COLOR("window.inactive.button.disabled.image.color",
               theme->titlebut_unfocused_disabled_color,
               rr_color_rgb(0, 0, 0));

    READ_COLOR("window.active.button.hover.image.color",
               theme->titlebut_focused_hover_color,
               theme->titlebut_focused_unpressed_color);

    READ_COLOR("window.inactive.button.hover.image.color",
               theme->titlebut_unfocused_hover_color,
               theme->titlebut_unfocused_unpressed_color);

    READ_COLOR_("window.active.button.toggled.unpressed.image.color",
                "window.active.button.toggled.image.color",
                theme->titlebut_focused_unpressed_toggled_color,
                theme->titlebut_focused_pressed_color);

    READ_COLOR_("window.inactive.button.toggled.unpressed.image.color",
                "window.inactive.button.toggled.image.color",
                theme->titlebut_unfocused_unpressed_toggled_color,
                theme->titlebut_unfocused_pressed_color);

    READ_COLOR("window.active.button.toggled.hover.image.color",
               theme->titlebut_focused_hover_toggled_color,
               theme->titlebut_focused_unpressed_toggled_color);

    READ_COLOR("window.inactive.button.toggled.hover.image.color",
               theme->titlebut_unfocused_hover_toggled_color,
               theme->titlebut_unfocused_unpressed_toggled_color);

    READ_COLOR("window.active.button.toggled.pressed.image.color",
               theme->titlebut_focused_pressed_toggled_color,
               theme->titlebut_focused_pressed_color);

    READ_COLOR("window.inactive.button.toggled.pressed.image.color",
               theme->titlebut_unfocused_pressed_toggled_color,
               theme->titlebut_unfocused_pressed_color);

    READ_COLOR("menu.title.text.color",
               theme->menu_title_color,
               rr_color_rgb(0, 0, 0));

    READ_COLOR("menu.items.text.color",
               theme->menu_color,
               rr_color_rgb(0xff, 0xff, 0xff));

    READ_COLOR("menu.bullet.image.color",
               theme->menu_bullet_color,
               theme->menu_color);
   
    READ_COLOR("menu.items.disabled.text.color",
               theme->menu_disabled_color,
               rr_color_rgb(0, 0, 0));

    READ_COLOR("menu.items.active.disabled.text.color",
               theme->menu_disabled_selected_color,
               theme->menu_disabled_color);

    READ_COLOR("menu.items.active.text.color",
               theme->menu_selected_color,
               rr_color_rgb(0, 0, 0));

    READ_COLOR("menu.separator.color",
               theme->menu_sep_color,
               theme->menu_color);
    
    READ_COLOR("menu.bullet.selected.image.color", 
               theme->menu_bullet_selected_color,
               theme->menu_selected_color);

    READ_COLOR("osd.button.unpressed.text.color",
               theme->osd_unpressed_color,
               theme->osd_text_active_color);
    READ_COLOR("osd.button.pressed.text.color",
               theme->osd_pressed_color,
               theme->osd_text_active_color);
    READ_COLOR("osd.button.focused.text.color",
               theme->osd_focused_color,
               theme->osd_text_active_color);
    READ_COLOR("osd.button.pressed.box.color",
               theme->osd_pressed_lineart,
               theme->titlebut_focused_pressed_color);
    READ_COLOR("osd.button.focused.box.color",
               theme->osd_focused_lineart,
               theme->titlebut_focused_hover_color);
    READ_COLOR("focus.cycle.bg.color",
               theme->focus_cycle_bg_color,
               rr_color_rgb(0, 0, 0));
    READ_COLOR("focus.cycle.border.color",
               theme->focus_cycle_border_color,
               rr_color_rgb(0xFF, 0xFF, 0xFF));
 
    /* load window buttons */

    /* bases: unpressed, pressed, disabled */
    READ_APPEARANCE("window.active.button.unpressed.bg", fbs.focused_unpressed, true);
    READ_APPEARANCE("window.inactive.button.unpressed.bg", fbs.unfocused_unpressed, true);
    READ_APPEARANCE("window.active.button.pressed.bg", fbs.focused_pressed, true);
    READ_APPEARANCE("window.inactive.button.pressed.bg", fbs.unfocused_pressed, true);
    READ_APPEARANCE("window.active.button.disabled.bg", fbs.focused_disabled, true);
    READ_APPEARANCE("window.inactive.button.disabled.bg", fbs.unfocused_disabled, true);

    /* hover */
    READ_APPEARANCE_COPY("window.active.button.hover.bg",
                         fbs.focused_hover, true,
                         fbs.focused_unpressed);
    READ_APPEARANCE_COPY("window.inactive.button.hover.bg",
                         fbs.unfocused_hover, true,
                         fbs.unfocused_unpressed);

    /* toggled unpressed */
    READ_APPEARANCE_("window.active.button.toggled.unpressed.bg",
                     "window.active.button.toggled.bg",
                     fbs.focused_unpressed_toggled, true,
                     fbs.focused_pressed);
    READ_APPEARANCE_("window.inactive.button.toggled.unpressed.bg",
                     "window.inactive.button.toggled.bg",
                     fbs.unfocused_unpressed_toggled, true,
                     fbs.unfocused_pressed);

    /* toggled pressed */
    READ_APPEARANCE_COPY("window.active.button.toggled.pressed.bg",
                         fbs.focused_pressed_toggled, true,
                         fbs.focused_pressed);
    READ_APPEARANCE_COPY("window.inactive.button.toggled.pressed.bg",
                         fbs.unfocused_pressed_toggled, true,
                         fbs.unfocused_pressed);

    /* toggled hover */
    READ_APPEARANCE_COPY("window.active.button.toggled.hover.bg",
                         fbs.focused_hover_toggled, true,
                         fbs.focused_unpressed_toggled);
    READ_APPEARANCE_COPY("window.inactive.button.toggled.hover.bg",
                         fbs.unfocused_hover_toggled, true,
                         fbs.unfocused_unpressed_toggled);


    /* now do individual buttons, if specified */

    /* max button */
    {
        guchar normal_mask[] =  { 0x3f, 0x3f, 0x21, 0x21, 0x21, 0x3f };
        guchar toggled_mask[] = { 0x3e, 0x22, 0x2f, 0x29, 0x39, 0x0f };
        read_button_styles(db, inst, path, theme, theme->btn_max, "max",
                           &fbs, normal_mask, toggled_mask);
    }

    /* close button */
    {
        guchar normal_mask[] = { 0x33, 0x3f, 0x1e, 0x1e, 0x3f, 0x33 };
        read_button_styles(db, inst, path, theme, theme->btn_close, "close",
                           &fbs, normal_mask, nullptr);
    }

    /* all desktops button */
    {
        guchar normal_mask[] =  { 0x33, 0x33, 0x00, 0x00, 0x33, 0x33 };
        guchar toggled_mask[] = { 0x00, 0x1e, 0x1a, 0x16, 0x1e, 0x00 };
        read_button_styles(db, inst, path, theme, theme->btn_desk, "desk",
                           &fbs, normal_mask, toggled_mask);
    }

    /* shade button */
    {
        guchar normal_mask[] = { 0x3f, 0x3f, 0x00, 0x00, 0x00, 0x00 };
        read_button_styles(db, inst, path, theme, theme->btn_shade, "shade",
                           &fbs, normal_mask, normal_mask);
    }

    /* iconify button */
    {
        guchar normal_mask[] = { 0x00, 0x00, 0x00, 0x00, 0x3f, 0x3f };
        read_button_styles(db, inst, path, theme, theme->btn_iconify, "iconify",
                           &fbs, normal_mask, nullptr);
    }

    /* submenu bullet mask */
    if (!read_mask(inst, path, "bullet.xbm", &theme->menu_bullet_mask))
    {
        guchar data[] = { 0x01, 0x03, 0x07, 0x0f, 0x07, 0x03, 0x01 };
        theme->menu_bullet_mask =
            make_default_mask(inst, DEFAULT_MASK_BULLET, 4, 7, data);
    }

    /* up and down arrows */
    {
        guchar data[] = { 0xfe, 0x00, 0x7c, 0x00, 0x38, 0x00, 0x10, 0x00 };
        theme->down_arrow_mask =
            make_default_mask(inst, DEFAULT_MASK_DOWN_ARROW, 9, 4, data);
    }
    {
        guchar data[] = { 0x10, 0x00, 0x38, 0x00, 0x7c, 0x00, 0xfe, 0x00 };
        theme->up_arrow_mask =
            make_default_mask(inst, DEFAULT_MASK_UP_ARROW, 9, 4, data);
    }

    /* setup the default window icon */
    theme->def_win_icon =
        read_default_win_icon (&theme->def_win_icon_w, &theme->def_win_icon_h);

    /* read the decoration textures */
    READ_APPEARANCE("window.active.title.bg", theme->a_focused_title, false);
    READ_APPEARANCE("window.inactive.title.bg", theme->a_unfocused_title, false);
    READ_APPEARANCE("window.active.label.bg", theme->a_focused_label, true);
    READ_APPEARANCE("window.inactive.label.bg", theme->a_unfocused_label, true);
    READ_APPEARANCE("window.active.handle.bg", theme->a_focused_handle, false);
    READ_APPEARANCE("window.inactive.handle.bg",theme->a_unfocused_handle, false);
    READ_APPEARANCE("window.active.grip.bg", theme->a_focused_grip, true);
    READ_APPEARANCE("window.inactive.grip.bg", theme->a_unfocused_grip, true);
    READ_APPEARANCE("menu.items.bg", theme->a_menu, false);
    READ_APPEARANCE("menu.title.bg", theme->a_menu_title, true);
    READ_APPEARANCE("menu.items.active.bg", theme->a_menu_selected, true);

    theme->a_menu_disabled_selected =
        rr_appearance_copy(theme->a_menu_selected);

    /* read appearances for non-decorations (on-screen-display) */
    if (!read_appearance (db, "osd.bg", theme->osd_bg, false))
    {
        rr_appearance_free(theme->osd_bg);
        theme->osd_bg = rr_appearance_copy(theme->a_focused_title);
    }
    if (!read_appearance (db, "osd.active.label.bg",
                         theme->osd_hilite_label, true) &&
        !read_appearance (db, "osd.label.bg",
                         theme->osd_hilite_label, true))
    {
        rr_appearance_free(theme->osd_hilite_label);
        theme->osd_hilite_label = rr_appearance_copy(theme->a_focused_label);
    }
    if (!read_appearance (db, "osd.inactive.label.bg",
                         theme->osd_unhilite_label, true))
    {
        rr_appearance_free(theme->osd_unhilite_label);
        theme->osd_unhilite_label = rr_appearance_copy(theme->a_unfocused_label);
    }
    /* osd_hilite_fg can't be parentrel */
    if (!read_appearance (db, "osd.hilight.bg",
                         theme->osd_hilite_bg, false))
    {
        rr_appearance_free(theme->osd_hilite_bg);
        if (theme->a_focused_label->surface.grad != RR_SURFACE_PARENTREL)
            theme->osd_hilite_bg = rr_appearance_copy(theme->a_focused_label);
        else
            theme->osd_hilite_bg = rr_appearance_copy(theme->a_focused_title);
    }
    /* osd_unhilite_fg can't be parentrel either */
    if (!read_appearance (db, "osd.unhilight.bg",
                         theme->osd_unhilite_bg, false))
    {
        rr_appearance_free(theme->osd_unhilite_bg);
        if (theme->a_unfocused_label->surface.grad != RR_SURFACE_PARENTREL)
            theme->osd_unhilite_bg=rr_appearance_copy(theme->a_unfocused_label);
        else
            theme->osd_unhilite_bg=rr_appearance_copy(theme->a_unfocused_title);
    }

    /* osd buttons */
    READ_APPEARANCE_COPY("osd.button.unpressed.bg", theme->osd_unpressed_button, true, fbs.focused_unpressed);
    READ_APPEARANCE_COPY_TEXTURES("osd.button.pressed.bg", theme->osd_pressed_button, true, fbs.focused_pressed, 5);
    READ_APPEARANCE_COPY_TEXTURES("osd.button.focused.bg", theme->osd_focused_button, true, fbs.focused_unpressed, 5);

    theme->a_icon->surface.grad =
        theme->a_clear->surface.grad =
        theme->a_clear_tex->surface.grad =
        theme->a_menu_text_title->surface.grad =
        theme->a_menu_normal->surface.grad =
        theme->a_menu_disabled->surface.grad =
        theme->a_menu_text_normal->surface.grad =
        theme->a_menu_text_selected->surface.grad =
        theme->a_menu_text_disabled->surface.grad =
        theme->a_menu_text_disabled_selected->surface.grad =
        theme->a_menu_bullet_normal->surface.grad =
        theme->a_menu_bullet_selected->surface.grad = RR_SURFACE_PARENTREL;

    /* set up the textures */
    theme->a_focused_label->texture[0].type = RR_TEXTURE_TEXT;
    theme->a_focused_label->texture[0].data.text.justify = winjust;
    theme->a_focused_label->texture[0].data.text.font=theme->win_font_focused;
    theme->a_focused_label->texture[0].data.text.color =
        theme->title_focused_color;

    if (read_string(db, "window.active.label.text.font", &str)) {
        const char *p;
        gint i = 0;
        gint j;
        if (strstr(str, "shadow=y")) {
            if ((p = strstr(str, "shadowoffset=")))
                i = parse_inline_number(p + strlen("shadowoffset="));
            else
                i = 1;
            i = rr_instance_scale_px(inst, i);
            theme->a_focused_label->texture[0].data.text.shadow_offset_x = i;
            theme->a_focused_label->texture[0].data.text.shadow_offset_y = i;
        }
        if ((p = strstr(str, "shadowtint="))) {
            i = parse_inline_number(p + strlen("shadowtint="));
            j = (i > 0 ? 0 : 255);
            i = ABS(i*255/100);

            theme->title_focused_shadow_color = rr_color_rgb(j, j, j);
            theme->title_focused_shadow_alpha = i;
        } else {
            theme->title_focused_shadow_color = rr_color_rgb(0, 0, 0);
            theme->title_focused_shadow_alpha = 50;
        }
    }

    theme->a_focused_label->texture[0].data.text.shadow_color = theme->title_focused_shadow_color;
    theme->a_focused_label->texture[0].data.text.shadow_alpha = theme->title_focused_shadow_alpha;

    theme->osd_hilite_label->texture[0].type = RR_TEXTURE_TEXT;
    theme->osd_hilite_label->texture[0].data.text.justify = RR_JUSTIFY_LEFT;
    theme->osd_hilite_label->texture[0].data.text.font = theme->osd_font_hilite;
    theme->osd_hilite_label->texture[0].data.text.color = theme->osd_text_active_color;

    if (read_string(db, "osd.active.label.text.font", &str) ||
        read_string(db, "osd.label.text.font", &str))
    {
        const char *p;
        gint i = 0;
        gint j;
        if (strstr(str, "shadow=y")) {
            if ((p = strstr(str, "shadowoffset=")))
                i = parse_inline_number(p + strlen("shadowoffset="));
            else
                i = 1;
            i = rr_instance_scale_px(inst, i);
            theme->osd_hilite_label->texture[0].data.text.shadow_offset_x = i;
            theme->osd_hilite_label->texture[0].data.text.shadow_offset_y = i;
        }
        if ((p = strstr(str, "shadowtint="))) {
            i = parse_inline_number(p + strlen("shadowtint="));
            j = (i > 0 ? 0 : 255);
            i = ABS(i*255/100);

            theme->osd_text_active_shadow_color = rr_color_rgb(j, j, j);
            theme->osd_text_active_shadow_alpha = i;
        } else {
            theme->osd_text_active_shadow_color = rr_color_rgb(0, 0, 0);
            theme->osd_text_active_shadow_alpha = 50;
        }
    } else {
        /* inherit the font settings from the focused label */
        theme->osd_hilite_label->texture[0].data.text.shadow_offset_x =
            theme->a_focused_label->texture[0].data.text.shadow_offset_x;
        theme->osd_hilite_label->texture[0].data.text.shadow_offset_y =
            theme->a_focused_label->texture[0].data.text.shadow_offset_y;
        if (theme->title_focused_shadow_color.alpha > 0.0)
            theme->osd_text_active_shadow_color =
                theme->title_focused_shadow_color;
        else
            theme->osd_text_active_shadow_color = rr_color_rgb(0, 0, 0);
        theme->osd_text_active_shadow_alpha =
            theme->title_focused_shadow_alpha;
    }

    theme->osd_hilite_label->texture[0].data.text.shadow_color =
        theme->osd_text_active_shadow_color;
    theme->osd_hilite_label->texture[0].data.text.shadow_alpha =
        theme->osd_text_active_shadow_alpha;

    theme->osd_unpressed_button->texture[0].type =
        theme->osd_pressed_button->texture[0].type =
        theme->osd_focused_button->texture[0].type =
        RR_TEXTURE_TEXT;

    theme->osd_unpressed_button->texture[0].data.text.justify =
        theme->osd_pressed_button->texture[0].data.text.justify =
        theme->osd_focused_button->texture[0].data.text.justify =
        RR_JUSTIFY_CENTER;

    theme->osd_unpressed_button->texture[0].data.text.font =
        theme->osd_pressed_button->texture[0].data.text.font =
        theme->osd_focused_button->texture[0].data.text.font =
        theme->osd_font_hilite;

    theme->osd_unpressed_button->texture[0].data.text.color =
        theme->osd_unpressed_color;
    theme->osd_pressed_button->texture[0].data.text.color =
        theme->osd_pressed_color;
    theme->osd_focused_button->texture[0].data.text.color =
        theme->osd_focused_color;

    theme->osd_pressed_button->texture[1].data.lineart.color =
        theme->osd_pressed_button->texture[2].data.lineart.color =
        theme->osd_pressed_button->texture[3].data.lineart.color =
        theme->osd_pressed_button->texture[4].data.lineart.color =
        theme->osd_pressed_lineart;

    theme->osd_focused_button->texture[1].data.lineart.color =
        theme->osd_focused_button->texture[2].data.lineart.color =
        theme->osd_focused_button->texture[3].data.lineart.color =
        theme->osd_focused_button->texture[4].data.lineart.color =
        theme->osd_focused_lineart;

    theme->a_unfocused_label->texture[0].type = RR_TEXTURE_TEXT;
    theme->a_unfocused_label->texture[0].data.text.justify = winjust;
    theme->a_unfocused_label->texture[0].data.text.font = theme->win_font_unfocused;
    theme->a_unfocused_label->texture[0].data.text.color = theme->title_unfocused_color;

    if (read_string(db, "window.inactive.label.text.font", &str)) {
        const char *p;
        gint i = 0;
        gint j;
        if (strstr(str, "shadow=y")) {
            if ((p = strstr(str, "shadowoffset=")))
                i = parse_inline_number(p + strlen("shadowoffset="));
            else
                i = 1;
            i = rr_instance_scale_px(inst, i);
            theme->a_unfocused_label->texture[0].data.text.shadow_offset_x = i;
            theme->a_unfocused_label->texture[0].data.text.shadow_offset_y = i;
        }
        if ((p = strstr(str, "shadowtint="))) {
            i = parse_inline_number(p + strlen("shadowtint="));
            j = (i > 0 ? 0 : 255);
            i = ABS(i*255/100);

            theme->title_unfocused_shadow_color = rr_color_rgb(j, j, j);
            theme->title_unfocused_shadow_alpha = i;
        } else {
            theme->title_unfocused_shadow_color = rr_color_rgb(0, 0, 0);
            theme->title_unfocused_shadow_alpha = 50;
        }
    }

    theme->a_unfocused_label->texture[0].data.text.shadow_color =
        theme->title_unfocused_shadow_color;
    theme->a_unfocused_label->texture[0].data.text.shadow_alpha =
        theme->title_unfocused_shadow_alpha;

    theme->osd_unhilite_label->texture[0].type = RR_TEXTURE_TEXT;
    theme->osd_unhilite_label->texture[0].data.text.justify = RR_JUSTIFY_LEFT;
    theme->osd_unhilite_label->texture[0].data.text.font =
        theme->osd_font_unhilite;
    theme->osd_unhilite_label->texture[0].data.text.color =
        theme->osd_text_inactive_color;

    if (read_string(db, "osd.inactive.label.text.font", &str)) {
        const char *p;
        gint i = 0;
        gint j;
        if (strstr(str, "shadow=y")) {
            if ((p = strstr(str, "shadowoffset=")))
                i = parse_inline_number(p + strlen("shadowoffset="));
            else
                i = 1;
            i = rr_instance_scale_px(inst, i);
            theme->osd_unhilite_label->texture[0].data.text.shadow_offset_x=i;
            theme->osd_unhilite_label->texture[0].data.text.shadow_offset_y=i;
        }
        if ((p = strstr(str, "shadowtint="))) {
            i = parse_inline_number(p + strlen("shadowtint="));
            j = (i > 0 ? 0 : 255);
            i = ABS(i*255/100);

            theme->osd_text_inactive_shadow_color = rr_color_rgb(j, j, j);
            theme->osd_text_inactive_shadow_alpha = i;
        } else {
            theme->osd_text_inactive_shadow_color = rr_color_rgb(0, 0, 0);
            theme->osd_text_inactive_shadow_alpha = 50;
        }
    } else {
        /* inherit the font settings from the unfocused label */
        theme->osd_unhilite_label->texture[0].data.text.shadow_offset_x =
            theme->a_unfocused_label->texture[0].data.text.shadow_offset_x;
        theme->osd_unhilite_label->texture[0].data.text.shadow_offset_y =
            theme->a_unfocused_label->texture[0].data.text.shadow_offset_y;
        if (theme->title_unfocused_shadow_color.alpha > 0.0)
            theme->osd_text_inactive_shadow_color =
                theme->title_unfocused_shadow_color;
        else
            theme->osd_text_inactive_shadow_color = rr_color_rgb(0, 0, 0);
        theme->osd_text_inactive_shadow_alpha =
            theme->title_unfocused_shadow_alpha;
    }

    theme->osd_unhilite_label->texture[0].data.text.shadow_color =
        theme->osd_text_inactive_shadow_color;
    theme->osd_unhilite_label->texture[0].data.text.shadow_alpha =
        theme->osd_text_inactive_shadow_alpha;

    theme->a_menu_text_title->texture[0].type = RR_TEXTURE_TEXT;
    theme->a_menu_text_title->texture[0].data.text.justify = mtitlejust;
    theme->a_menu_text_title->texture[0].data.text.font = theme->menu_title_font;
    theme->a_menu_text_title->texture[0].data.text.color = theme->menu_title_color;

    if (read_string(db, "menu.title.text.font", &str)) {
        const char *p;
        gint i = 0;
        gint j;
        if (strstr(str, "shadow=y")) {
            if ((p = strstr(str, "shadowoffset=")))
                i = parse_inline_number(p + strlen("shadowoffset="));
            else
                i = 1;
            i = rr_instance_scale_px(inst, i);
            theme->a_menu_text_title->texture[0].data.text.shadow_offset_x = i;
            theme->a_menu_text_title->texture[0].data.text.shadow_offset_y = i;
        }
        if ((p = strstr(str, "shadowtint="))) {
            i = parse_inline_number(p + strlen("shadowtint="));
            j = (i > 0 ? 0 : 255);
            i = ABS(i*255/100);

            theme->menu_title_shadow_color = rr_color_rgb(j, j, j);
        } else {
            theme->menu_title_shadow_color = rr_color_rgb(0, 0, 0);
            i = 50;
        }

        theme->a_menu_text_title->texture[0].data.text.shadow_color =
            theme->menu_title_shadow_color;
        theme->a_menu_text_title->texture[0].data.text.shadow_alpha =
            i;
    }

    theme->a_menu_text_normal->texture[0].type =
        theme->a_menu_text_selected->texture[0].type =
        theme->a_menu_text_disabled->texture[0].type =
        theme->a_menu_text_disabled_selected->texture[0].type =
        RR_TEXTURE_TEXT;
    theme->a_menu_text_normal->texture[0].data.text.justify =
        theme->a_menu_text_selected->texture[0].data.text.justify =
        theme->a_menu_text_disabled->texture[0].data.text.justify =
        theme->a_menu_text_disabled_selected->texture[0].data.text.justify =
        RR_JUSTIFY_LEFT;
    theme->a_menu_text_normal->texture[0].data.text.font =
        theme->a_menu_text_selected->texture[0].data.text.font =
        theme->a_menu_text_disabled->texture[0].data.text.font =
        theme->a_menu_text_disabled_selected->texture[0].data.text.font =
        theme->menu_font;
    theme->a_menu_text_normal->texture[0].data.text.color = theme->menu_color;
    theme->a_menu_text_selected->texture[0].data.text.color =
        theme->menu_selected_color;
    theme->a_menu_text_disabled->texture[0].data.text.color =
        theme->menu_disabled_color;
    theme->a_menu_text_disabled_selected->texture[0].data.text.color =
        theme->menu_disabled_selected_color;

    if (read_string(db, "menu.items.font", &str)) {
        const char *p;
        gint i = 0;
        gint j;
        if (strstr(str, "shadow=y")) {
            if ((p = strstr(str, "shadowoffset=")))
                i = parse_inline_number(p + strlen("shadowoffset="));
            else
                i = 1;
            i = rr_instance_scale_px(inst, i);
            theme->a_menu_text_normal->
                texture[0].data.text.shadow_offset_x = i;
            theme->a_menu_text_normal->
                texture[0].data.text.shadow_offset_y = i;
            theme->a_menu_text_selected->
                texture[0].data.text.shadow_offset_x = i;
            theme->a_menu_text_selected->
                texture[0].data.text.shadow_offset_y = i;
            theme->a_menu_text_disabled->
                texture[0].data.text.shadow_offset_x = i;
            theme->a_menu_text_disabled->
                texture[0].data.text.shadow_offset_y = i;
            theme->a_menu_text_disabled_selected->
                texture[0].data.text.shadow_offset_x = i;
            theme->a_menu_text_disabled_selected->
                texture[0].data.text.shadow_offset_y = i;
        }
        if ((p = strstr(str, "shadowtint="))) {
            i = parse_inline_number(p + strlen("shadowtint="));
            j = (i > 0 ? 0 : 255);
            i = ABS(i*255/100);

            theme->menu_text_shadow_color = rr_color_rgb(j, j, j);
        } else {
            theme->menu_text_shadow_color = rr_color_rgb(0, 0, 0);
            i = 50;
        }

        theme->a_menu_text_normal->texture[0].data.text.shadow_color =
            theme->a_menu_text_selected->texture[0].data.text.shadow_color =
            theme->a_menu_text_disabled->texture[0].data.text.shadow_color =
            theme->a_menu_text_disabled_selected->texture[0].data.text.shadow_color =
            theme->menu_text_shadow_color;

        theme->a_menu_text_normal->texture[0].data.text.shadow_alpha =
            theme->a_menu_text_selected->texture[0].data.text.shadow_alpha =
            theme->a_menu_text_disabled->texture[0].data.text.shadow_alpha =
            theme->a_menu_text_disabled_selected->texture[0].data.text.shadow_alpha =
            i;
    }

    theme->a_menu_bullet_normal->texture[0].type =
        theme->a_menu_bullet_selected->texture[0].type = RR_TEXTURE_MASK;
    theme->a_menu_bullet_normal->texture[0].data.mask.mask =
    theme->a_menu_bullet_selected->texture[0].data.mask.mask =
        theme->menu_bullet_mask;
    theme->a_menu_bullet_normal->texture[0].data.mask.color =
        theme->menu_bullet_color;
    theme->a_menu_bullet_selected->texture[0].data.mask.color =
        theme->menu_bullet_selected_color;

    g_free(path);
    themedb_free(db);

    /* set the font heights */
    theme->win_font_height = rr_font_height(theme->win_font_focused,
        theme->a_focused_label->texture[0].data.text.shadow_offset_y);
    theme->win_font_height =
        MAX(theme->win_font_height,
            rr_font_height(theme->win_font_focused,
                theme->a_unfocused_label->texture[0].data.text.shadow_offset_y));
    theme->menu_title_font_height = rr_font_height(theme->menu_title_font,
        theme->a_menu_text_title->texture[0].data.text.shadow_offset_y);
    theme->menu_font_height = rr_font_height(theme->menu_font,
        theme->a_menu_text_normal->texture[0].data.text.shadow_offset_y);

    /* calculate some last extents */
    {
        gint ft, fb, fl, fr, ut, ub, ul, ur;

        rr_margins(theme->a_focused_label, &fl, &ft, &fr, &fb);
        rr_margins(theme->a_unfocused_label, &ul, &ut, &ur, &ub);
        theme->label_height = theme->win_font_height + MAX(ft + fb, ut + ub);
        theme->label_height += theme->label_height % 2;

        /* this would be nice I think, since padding.width can now be 0,
           but it breaks frame.c horribly and I don't feel like fixing that
           right now, so if anyone complains, here is how to keep text from
           going over the title's bevel/border with a padding.width of 0 and a
           bevelless/borderless label
           rr_margins(theme->a_focused_title, &fl, &ft, &fr, &fb);
           rr_margins(theme->a_unfocused_title, &ul, &ut, &ur, &ub);
           theme->title_height = theme->label_height +
           MAX(MAX(theme->padding * 2, ft + fb),
           MAX(theme->padding * 2, ut + ub));
        */
        theme->title_height = theme->label_height + theme->paddingy * 2;

        rr_margins(theme->a_menu_title, &ul, &ut, &ur, &ub);
        theme->menu_title_label_height = theme->menu_title_font_height+ut+ub;
        theme->menu_title_height = theme->menu_title_label_height +
            theme->paddingy * 2;
    }
    theme->button_size = MAX(1, theme->label_height - rr_instance_scale_px(inst, 2));
    theme->grip_width = rr_instance_scale_px(inst, 25);

    rr_appearance_free(fbs.focused_disabled);
    rr_appearance_free(fbs.unfocused_disabled);
    rr_appearance_free(fbs.focused_hover);
    rr_appearance_free(fbs.unfocused_hover);
    rr_appearance_free(fbs.focused_unpressed);
    rr_appearance_free(fbs.focused_pressed);
    rr_appearance_free(fbs.unfocused_unpressed);
    rr_appearance_free(fbs.unfocused_pressed);
    rr_appearance_free(fbs.focused_hover_toggled);
    rr_appearance_free(fbs.unfocused_hover_toggled);
    rr_appearance_free(fbs.focused_unpressed_toggled);
    rr_appearance_free(fbs.focused_pressed_toggled);
    rr_appearance_free(fbs.unfocused_unpressed_toggled);
    rr_appearance_free(fbs.unfocused_pressed_toggled);

    return theme;
}

void rr_theme_free(RrTheme *theme)
{
    if (theme) {
        g_free(theme->name);

        rr_button_free(theme->btn_max);
        rr_button_free(theme->btn_close);
        rr_button_free(theme->btn_desk);
        rr_button_free(theme->btn_shade);
        rr_button_free(theme->btn_iconify);


        g_free(theme->def_win_icon);
        
        rr_pixmap_mask_free(theme->menu_bullet_mask);
        rr_pixmap_mask_free(theme->down_arrow_mask);
        rr_pixmap_mask_free(theme->up_arrow_mask);

        rr_font_close(theme->win_font_focused);
        rr_font_close(theme->win_font_unfocused);
        rr_font_close(theme->menu_title_font);
        rr_font_close(theme->menu_font);
        rr_font_close(theme->osd_font_hilite);
        rr_font_close(theme->osd_font_unhilite);

        rr_appearance_free(theme->a_focused_grip);
        rr_appearance_free(theme->a_unfocused_grip);
        rr_appearance_free(theme->a_focused_title);
        rr_appearance_free(theme->a_unfocused_title);
        rr_appearance_free(theme->a_focused_label);
        rr_appearance_free(theme->a_unfocused_label);
        rr_appearance_free(theme->a_icon);
        rr_appearance_free(theme->a_focused_handle);
        rr_appearance_free(theme->a_unfocused_handle);
        rr_appearance_free(theme->a_menu);
        rr_appearance_free(theme->a_menu_title);
        rr_appearance_free(theme->a_menu_text_title);
        rr_appearance_free(theme->a_menu_normal);
        rr_appearance_free(theme->a_menu_selected);
        rr_appearance_free(theme->a_menu_disabled);
        rr_appearance_free(theme->a_menu_disabled_selected);
        rr_appearance_free(theme->a_menu_text_normal);
        rr_appearance_free(theme->a_menu_text_selected);
        rr_appearance_free(theme->a_menu_text_disabled);
        rr_appearance_free(theme->a_menu_text_disabled_selected);
        rr_appearance_free(theme->a_menu_bullet_normal);
        rr_appearance_free(theme->a_menu_bullet_selected);
        rr_appearance_free(theme->a_clear);
        rr_appearance_free(theme->a_clear_tex);
        rr_appearance_free(theme->osd_bg);
        rr_appearance_free(theme->osd_hilite_bg);
        rr_appearance_free(theme->osd_hilite_label);
        rr_appearance_free(theme->osd_unhilite_bg);
        rr_appearance_free(theme->osd_unhilite_label);
        rr_appearance_free(theme->osd_pressed_button);
        rr_appearance_free(theme->osd_unpressed_button);
        rr_appearance_free(theme->osd_focused_button);

        g_free(theme);
    }
}

typedef struct {
    gchar **tokens;
    gsize n_tokens;
    gchar *value;
    guint order;
} ThemeWildcard;

struct _ThemeDb {
    GHashTable *exact;    /* lowercased key -> gchar *value */
    GPtrArray *wildcards; /* ThemeWildcard* */
    guint next_order;
};

static void
theme_wildcard_free (ThemeWildcard *w)
{
    if (w) {
        g_strfreev (w->tokens);
        g_free (w->value);
        g_free (w);
    }
}

static void
themedb_free (ThemeDb *db)
{
    if (!db) {
        return;
    }
    g_clear_pointer (&db->exact, g_hash_table_destroy);
    g_clear_pointer (&db->wildcards, g_ptr_array_unref);
    g_free (db);
}

/* Split a wildcard resource pattern (lowercased) into component tokens where
   each '*' loose binding becomes a "*" token and adjacent '*' are collapsed. */
static gchar **
tokenize_pattern (const gchar *pat, gsize *out_n)
{
    GPtrArray *arr = g_ptr_array_new ();
    const gchar *p = pat;

    while (*p) {
        if (*p == '.') {
            ++p;
            continue;
        }
        if (*p == '*') {
            if (arr->len == 0 ||
                g_strcmp0 (g_ptr_array_index (arr, arr->len - 1), "*") != 0) {
                g_ptr_array_add (arr, g_strdup ("*"));
            }
            ++p;
            continue;
        }
        const gchar *start = p;
        while (*p && *p != '.' && *p != '*') {
            ++p;
        }
        g_ptr_array_add (arr, g_strndup (start, (gsize)(p - start)));
    }

    *out_n = arr->len;
    g_ptr_array_add (arr, nullptr);
    return (gchar **)g_ptr_array_free (arr, false);
}

static ThemeDb *
themedb_load_file (const gchar *filepath)
{
    g_autofree gchar *contents = nullptr;
    if (!g_file_get_contents (filepath, &contents, nullptr, nullptr)) {
        return nullptr;
    }

    ThemeDb *db = g_new0 (ThemeDb, 1);
    db->exact = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
    db->wildcards =
        g_ptr_array_new_with_free_func ((GDestroyNotify)theme_wildcard_free);

    g_autoptr (GString) line_buf = g_string_new (nullptr);
    const gchar *p = contents;

    while (*p) {
        g_string_truncate (line_buf, 0);

        /* Assemble logical line, joining trailing '\' continuations */
        while (*p) {
            const gchar *eol = strchr (p, '\n');
            gsize len = eol ? (gsize)(eol - p) : strlen (p);
            if (len > 0 && p[len - 1] == '\r') {
                --len;
            }
            bool cont = (len > 0 && p[len - 1] == '\\');
            if (cont) {
                --len;
            }
            g_string_append_len (line_buf, p, (gssize)len);
            p = eol ? eol + 1 : p + strlen (p);
            if (!cont) {
                break;
            }
        }

        gchar *s = g_strstrip (line_buf->str);
        if (*s == '\0' || *s == '!' || *s == '#') {
            continue;
        }

        gchar *colon = strchr (s, ':');
        if (!colon) {
            continue;
        }
        *colon = '\0';

        gchar *key = g_strstrip (s);
        gchar *val = g_strstrip (colon + 1);
        if (*key == '\0') {
            continue;
        }

        gchar *lkey = g_ascii_strdown (key, -1);
        if (strchr (lkey, '*') == nullptr) {
            g_hash_table_replace (db->exact, lkey, g_strdup (val));
        } else {
            ThemeWildcard *w = g_new0 (ThemeWildcard, 1);
            w->tokens = tokenize_pattern (lkey, &w->n_tokens);
            w->value = g_strdup (val);
            w->order = db->next_order++;
            g_ptr_array_add (db->wildcards, w);
            g_free (lkey);
        }
    }

    return db;
}

/* Recursive Xrm-compatible wildcard matcher.
   Returns TRUE if pat[pi..] matches query[qi..], writing the highest-precedence
   left-to-right bitmask (bit 63-i = 1 for exact match at query component i,
   0 for '*' match) into *best_mask. */
static bool
match_wildcard_rec (gchar *const *pat, gsize pn, gsize pi,
                    gchar *const *q, gsize qn, gsize qi,
                    guint64 cur_mask, guint64 *best_mask, bool *found)
{
    while (pi < pn && qi < qn) {
        if (pat[pi][0] == '*' && pat[pi][1] == '\0') {
            /* Try consuming 0..remaining query tokens with '*' */
            bool any = false;
            for (gsize skip = 0; qi + skip <= qn; ++skip) {
                if (match_wildcard_rec (pat, pn, pi + 1, q, qn, qi + skip,
                                        cur_mask, best_mask, found)) {
                    any = true;
                }
            }
            return any;
        }
        if (strcmp (pat[pi], q[qi]) != 0) {
            return false;
        }
        if (qi < 64) {
            cur_mask |= ((guint64)1 << (63 - qi));
        }
        ++pi;
        ++qi;
    }

    while (pi < pn && pat[pi][0] == '*' && pat[pi][1] == '\0') {
        ++pi;
    }

    if (pi == pn && qi == qn) {
        if (!*found || cur_mask > *best_mask) {
            *best_mask = cur_mask;
            *found = true;
        }
        return true;
    }
    return false;
}

static const gchar *
themedb_get (const ThemeDb *db, const gchar *rname)
{
    if (!db || !rname) {
        return nullptr;
    }

    g_autofree gchar *lkey = g_ascii_strdown (rname, -1);
    const gchar *exact = g_hash_table_lookup (db->exact, lkey);
    if (exact != nullptr) {
        return exact;
    }

    if (db->wildcards->len == 0) {
        return nullptr;
    }

    g_auto (GStrv) q_tokens = g_strsplit (lkey, ".", -1);
    gsize qn = g_strv_length (q_tokens);

    const gchar *best_val = nullptr;
    guint64 best_mask = 0;
    guint best_order = 0;

    for (guint i = 0; i < db->wildcards->len; ++i) {
        const ThemeWildcard *w = g_ptr_array_index (db->wildcards, i);
        guint64 mask = 0;
        bool found = false;
        if (match_wildcard_rec (w->tokens, w->n_tokens, 0, q_tokens, qn, 0,
                                0, &mask, &found) &&
            found) {
            if (!best_val || mask > best_mask ||
                (mask == best_mask && w->order > best_order)) {
                best_val = w->value;
                best_mask = mask;
                best_order = w->order;
            }
        }
    }

    return best_val;
}

static ThemeDb *
loaddb (const gchar *name, gchar **path)
{
    GSList *it;
    ThemeDb *db = nullptr;
    gchar *s;

    if (name[0] == '/') {
        s = g_build_filename (name, "openbox-3", "themerc", nullptr);
        if ((db = themedb_load_file (s))) {
            *path = g_path_get_dirname (s);
        }
        g_free (s);
    } else {
        g_autoptr (ObtPaths) p = obt_paths_new ();

        /* XXX backwards compatibility, remove me sometime later */
        s = g_build_filename (g_get_home_dir (), ".themes", name,
                              "openbox-3", "themerc", nullptr);
        if ((db = themedb_load_file (s))) {
            *path = g_path_get_dirname (s);
        }
        g_free (s);

        for (it = obt_paths_data_dirs (p); !db && it; it = g_slist_next (it)) {
            s = g_build_filename (it->data, "themes", name,
                                  "openbox-3", "themerc", nullptr);
            if ((db = themedb_load_file (s))) {
                *path = g_path_get_dirname (s);
            }
            g_free (s);
        }
    }

    if (db == nullptr) {
        s = g_build_filename (name, "themerc", nullptr);
        if ((db = themedb_load_file (s))) {
            *path = g_path_get_dirname (s);
        }
        g_free (s);
    }

    return db;
}

static bool
read_int (ThemeDb *db, const gchar *rname, gint *value)
{
    const gchar *val = themedb_get (db, rname);
    if (val != nullptr) {
        gchar *end;
        *value = (gint)strtol (val, &end, 10);
        if (end != val) {
            return true;
        }
    }
    return false;
}

static bool
read_string (ThemeDb *db, const gchar *rname, const gchar **value)
{
    const gchar *val = themedb_get (db, rname);
    if (val != nullptr) {
        *value = val;
        return true;
    }
    return false;
}

static bool
read_color (ThemeDb *db, const gchar *rname, RrColor *value)
{
    const gchar *val = themedb_get (db, rname);
    if (val != nullptr && rr_color_parse (val, value)) {
        return true;
    }
    return false;
}

/* Parse a standard XBM bitmap file into width, height, and packed LSB bits. */
static bool
read_xbm_file (const gchar *filepath, gint *out_w, gint *out_h,
               guchar **out_bits)
{
    g_autofree gchar *contents = nullptr;
    if (!g_file_get_contents (filepath, &contents, nullptr, nullptr)) {
        return false;
    }

    gint w = 0, h = 0;
    const gchar *p = contents;
    while (*p) {
        const gchar *eol = strchr (p, '\n');
        gsize len = eol ? (gsize)(eol - p) : strlen (p);
        if (g_str_has_prefix (p, "#define")) {
            g_autofree gchar *line = g_strndup (p, len);
            gchar *tok_name = nullptr;
            gint val = 0;
            gchar *scan = line + 7;
            while (*scan && g_ascii_isspace (*scan)) {
                ++scan;
            }
            tok_name = scan;
            while (*scan && !g_ascii_isspace (*scan)) {
                ++scan;
            }
            if (*scan) {
                *scan++ = '\0';
                val = (gint)strtol (scan, nullptr, 10);
                if (g_str_has_suffix (tok_name, "_width")) {
                    w = val;
                } else if (g_str_has_suffix (tok_name, "_height")) {
                    h = val;
                }
            }
        }
        p = eol ? eol + 1 : p + len;
    }

    if (w <= 0 || h <= 0) {
        return false;
    }

    gsize row_bytes = ((gsize)w + 7) / 8;
    gsize total_bytes;
    if (!g_size_checked_mul (&total_bytes, row_bytes, (gsize)h)) {
        return false;
    }

    const gchar *brace = strchr (contents, '{');
    if (!brace) {
        return false;
    }
    p = brace + 1;

    guchar *bits = g_malloc0 (total_bytes);
    gsize idx = 0;
    while (*p && *p != '}' && idx < total_bytes) {
        while (*p && (g_ascii_isspace (*p) || *p == ',')) {
            ++p;
        }
        if (*p == '}' || *p == '\0') {
            break;
        }
        gchar *end = nullptr;
        gulong v = strtoul (p, &end, 0);
        if (end == p) {
            g_free (bits);
            return false;
        }
        bits[idx++] = (guchar)(v & 0xff);
        p = end;
    }

    if (idx < total_bytes) {
        g_free (bits);
        return false;
    }

    *out_w = w;
    *out_h = h;
    *out_bits = bits;
    return true;
}

/* Load a PNG or SVG button mask via gdk-pixbuf into a CAIRO_FORMAT_A8 surface */
static RrPixmapMask *
read_pixbuf_mask (const RrInstance *inst, const gchar *filepath)
{
    g_autoptr (GdkPixbuf) pb = nullptr;
    gdouble scale = rr_instance_get_scale (inst);

    if (scale > 1.0) {
        gint nat_w = 0, nat_h = 0;
        if (gdk_pixbuf_get_file_info (filepath, &nat_w, &nat_h) != nullptr &&
            nat_w > 0 && nat_h > 0) {
            pb = gdk_pixbuf_new_from_file_at_size (
                filepath, rr_instance_scale_px (inst, nat_w),
                rr_instance_scale_px (inst, nat_h), nullptr);
        }
    }
    if (!pb) {
        pb = gdk_pixbuf_new_from_file (filepath, nullptr);
    }
    if (!pb) {
        return nullptr;
    }

    gint w = gdk_pixbuf_get_width (pb);
    gint h = gdk_pixbuf_get_height (pb);
    gint n_channels = gdk_pixbuf_get_n_channels (pb);
    gint rowstride = gdk_pixbuf_get_rowstride (pb);
    const guchar *pixels = gdk_pixbuf_read_pixels (pb);

    if (w <= 0 || h <= 0 || (n_channels != 3 && n_channels != 4) ||
        gdk_pixbuf_get_bits_per_sample (pb) != 8) {
        return nullptr;
    }

    cairo_surface_t *surf = cairo_image_surface_create (CAIRO_FORMAT_A8, w, h);
    if (cairo_surface_status (surf) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy (surf);
        return nullptr;
    }

    guchar *dst = cairo_image_surface_get_data (surf);
    gint dst_stride = cairo_image_surface_get_stride (surf);

    for (gint y = 0; y < h; ++y) {
        const guchar *in_row = pixels + (gsize)y * (gsize)rowstride;
        guchar *out_row = dst + (gsize)y * (gsize)dst_stride;
        for (gint x = 0; x < w; ++x) {
            const guchar *px = in_row + (gsize)x * (gsize)n_channels;
            if (n_channels == 4) {
                out_row[x] = px[3];
            } else {
                /* Opaque RGB mask: darker pixels = higher coverage */
                guint lum = (px[0] * 77 + px[1] * 150 + px[2] * 29) >> 8;
                out_row[x] = (guchar)(255 - lum);
            }
        }
    }
    cairo_surface_mark_dirty (surf);

    RrPixmapMask *mask = rr_pixmap_mask_new_from_surface (inst, surf);
    cairo_surface_destroy (surf);
    return mask;
}

/* Render crisp anti-aliased Cairo vector glyphs for Openbox's built-in
   default button and arrow masks when running at HiDPI (scale > 1.0). */
static RrPixmapMask *
render_default_vector_mask (const RrInstance *inst, DefaultMaskKind kind,
                            gint base_w, gint base_h)
{
    const gdouble scale = rr_instance_get_scale (inst);
    const gint sw = rr_instance_scale_px (inst, base_w);
    const gint sh = rr_instance_scale_px (inst, base_h);

    cairo_surface_t *surf = cairo_image_surface_create (CAIRO_FORMAT_A8, sw, sh);
    if (cairo_surface_status (surf) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy (surf);
        return nullptr;
    }

    cairo_t *cr = cairo_create (surf);
    cairo_scale (cr, (gdouble)sw / (gdouble)base_w, (gdouble)sh / (gdouble)base_h);
    cairo_set_source_rgba (cr, 1.0, 1.0, 1.0, 1.0);
    cairo_set_line_cap (cr, CAIRO_LINE_CAP_SQUARE);
    cairo_set_line_join (cr, CAIRO_LINE_JOIN_MITER);
    (void)scale;

    switch (kind) {
    case DEFAULT_MASK_CLOSE:
        cairo_set_line_width (cr, 1.2);
        cairo_move_to (cr, 0.9, 0.9);
        cairo_line_to (cr, 5.1, 5.1);
        cairo_move_to (cr, 5.1, 0.9);
        cairo_line_to (cr, 0.9, 5.1);
        cairo_stroke (cr);
        break;
    case DEFAULT_MASK_MAX:
        cairo_rectangle (cr, 0.0, 0.0, 6.0, 2.0);
        cairo_fill (cr);
        cairo_set_line_width (cr, 1.0);
        cairo_rectangle (cr, 0.5, 0.5, 5.0, 5.0);
        cairo_stroke (cr);
        break;
    case DEFAULT_MASK_MAX_TOGGLED:
        cairo_set_line_width (cr, 1.0);
        /* Back-right box */
        cairo_move_to (cr, 1.5, 2.0);
        cairo_line_to (cr, 1.5, 0.5);
        cairo_line_to (cr, 5.5, 0.5);
        cairo_line_to (cr, 5.5, 4.5);
        cairo_line_to (cr, 4.0, 4.5);
        cairo_stroke (cr);
        /* Front-left box */
        cairo_rectangle (cr, 0.5, 2.5, 3.0, 3.0);
        cairo_stroke (cr);
        break;
    case DEFAULT_MASK_ICONIFY:
        cairo_rectangle (cr, 0.0, 4.0, 6.0, 2.0);
        cairo_fill (cr);
        break;
    case DEFAULT_MASK_SHADE:
        cairo_rectangle (cr, 0.0, 0.0, 6.0, 2.0);
        cairo_fill (cr);
        break;
    case DEFAULT_MASK_DESK:
        cairo_rectangle (cr, 0.0, 0.0, 2.0, 2.0);
        cairo_rectangle (cr, 4.0, 0.0, 2.0, 2.0);
        cairo_rectangle (cr, 0.0, 4.0, 2.0, 2.0);
        cairo_rectangle (cr, 4.0, 4.0, 2.0, 2.0);
        cairo_fill (cr);
        break;
    case DEFAULT_MASK_DESK_TOGGLED:
        cairo_set_line_width (cr, 1.0);
        cairo_rectangle (cr, 1.5, 1.5, 3.0, 3.0);
        cairo_stroke (cr);
        break;
    case DEFAULT_MASK_BULLET:
        cairo_move_to (cr, 0.0, 0.0);
        cairo_line_to (cr, 4.0, 3.5);
        cairo_line_to (cr, 0.0, 7.0);
        cairo_close_path (cr);
        cairo_fill (cr);
        break;
    case DEFAULT_MASK_UP_ARROW:
        cairo_move_to (cr, 4.5, 0.0);
        cairo_line_to (cr, 9.0, 4.0);
        cairo_line_to (cr, 0.0, 4.0);
        cairo_close_path (cr);
        cairo_fill (cr);
        break;
    case DEFAULT_MASK_DOWN_ARROW:
        cairo_move_to (cr, 0.0, 0.0);
        cairo_line_to (cr, 9.0, 0.0);
        cairo_line_to (cr, 4.5, 4.0);
        cairo_close_path (cr);
        cairo_fill (cr);
        break;
    }

    cairo_destroy (cr);
    cairo_surface_flush (surf);

    RrPixmapMask *mask = rr_pixmap_mask_new_from_surface (inst, surf);
    cairo_surface_destroy (surf);
    return mask;
}

static RrPixmapMask *
make_default_mask (const RrInstance *inst, DefaultMaskKind kind,
                   gint w, gint h, const guchar *xbm_bits)
{
    if (rr_instance_get_scale (inst) > 1.0) {
        RrPixmapMask *vec = render_default_vector_mask (inst, kind, w, h);
        if (vec) {
            return vec;
        }
    }
    return rr_pixmap_mask_new (inst, w, h, (const gchar *)xbm_bits);
}

static bool
read_mask (const RrInstance *inst, const gchar *path,
           const gchar *maskname, RrPixmapMask **value)
{
    /* Prefer scalable SVG / PNG button masks over legacy 1-bit XBM when
       a theme ships both (e.g. close.svg alongside close.xbm). */
    if (g_str_has_suffix (maskname, ".xbm")) {
        static const gchar *const exts[] = {".svg", ".png"};
        gsize base_len = strlen (maskname) - 4;
        g_autofree gchar *base = g_strndup (maskname, base_len);
        for (gsize i = 0; i < G_N_ELEMENTS (exts); ++i) {
            g_autofree gchar *alt = g_strconcat (base, exts[i], nullptr);
            g_autofree gchar *alt_path = g_build_filename (path, alt, nullptr);
            RrPixmapMask *m = read_pixbuf_mask (inst, alt_path);
            if (m) {
                *value = m;
                return true;
            }
        }
    }

    g_autofree gchar *s = g_build_filename (path, maskname, nullptr);
    gint w, h;
    g_autofree guchar *bits = nullptr;

    if (read_xbm_file (s, &w, &h, &bits)) {
        *value = rr_pixmap_mask_new (inst, w, h, (const gchar *)bits);
        return *value != nullptr;
    }

    return false;
}

static void
parse_appearance (const gchar *tex_in, RrSurfaceColorType *grad,
                  RrReliefType *relief, RrBevelType *bevel,
                  bool *interlaced, bool *border,
                  bool allow_trans)
{
    g_autofree gchar *tex = g_ascii_strdown (tex_in, -1);

    if (allow_trans && strstr(tex, "parentrelative") != nullptr) {
        *grad = RR_SURFACE_PARENTREL;
    } else {
        if (strstr(tex, "gradient") != nullptr) {
            if (strstr(tex, "crossdiagonal") != nullptr)
                *grad = RR_SURFACE_CROSS_DIAGONAL;
            else if (strstr(tex, "pyramid") != nullptr)
                *grad = RR_SURFACE_PYRAMID;
            else if (strstr(tex, "mirrorhorizontal") != nullptr)
                *grad = RR_SURFACE_MIRROR_HORIZONTAL;
            else if (strstr(tex, "horizontal") != nullptr)
                *grad = RR_SURFACE_HORIZONTAL;
            else if (strstr(tex, "splitvertical") != nullptr)
                *grad = RR_SURFACE_SPLIT_VERTICAL;
            else if (strstr(tex, "vertical") != nullptr)
                *grad = RR_SURFACE_VERTICAL;
            else
                *grad = RR_SURFACE_DIAGONAL;
        } else {
            *grad = RR_SURFACE_SOLID;
        }
    }

    if (strstr(tex, "sunken") != nullptr)
        *relief = RR_RELIEF_SUNKEN;
    else if (strstr(tex, "flat") != nullptr)
        *relief = RR_RELIEF_FLAT;
    else if (strstr(tex, "raised") != nullptr)
        *relief = RR_RELIEF_RAISED;
    else
        *relief = (*grad == RR_SURFACE_PARENTREL) ?
                  RR_RELIEF_FLAT : RR_RELIEF_RAISED;

    *border = false;
    if (*relief == RR_RELIEF_FLAT) {
        if (strstr(tex, "border") != nullptr)
            *border = true;
    } else {
        if (strstr(tex, "bevel2") != nullptr)
            *bevel = RR_BEVEL_2;
        else
            *bevel = RR_BEVEL_1;
    }

    if (strstr(tex, "interlaced") != nullptr)
        *interlaced = true;
    else
        *interlaced = false;
}

static bool
read_appearance (ThemeDb *db, const gchar *rname, RrAppearance *value,
                 bool allow_trans)
{
    bool ret = false;
    const gchar *val;
    gint i;

    g_autofree gchar *cname = g_strconcat (rname, ".color", nullptr);
    g_autofree gchar *ctoname = g_strconcat (rname, ".colorTo", nullptr);
    g_autofree gchar *bcname = g_strconcat (rname, ".border.color", nullptr);
    g_autofree gchar *icname = g_strconcat (rname, ".interlace.color", nullptr);
    g_autofree gchar *hname = g_strconcat (rname, ".highlight", nullptr);
    g_autofree gchar *sname = g_strconcat (rname, ".shadow", nullptr);
    g_autofree gchar *csplitname = g_strconcat (rname, ".color.splitTo", nullptr);
    g_autofree gchar *ctosplitname =
        g_strconcat (rname, ".colorTo.splitTo", nullptr);

    if ((val = themedb_get(db, rname)) != nullptr) {
        parse_appearance(val,
                         &value->surface.grad,
                         &value->surface.relief,
                         &value->surface.bevel,
                         &value->surface.interlaced,
                         &value->surface.border,
                         allow_trans);
        if (!read_color (db, cname, &value->surface.primary))
            value->surface.primary = rr_color_rgb(0, 0, 0);
        if (!read_color (db, ctoname, &value->surface.secondary))
            value->surface.secondary = rr_color_rgb(0, 0, 0);
        if (value->surface.border)
            if (!read_color (db, bcname,
                            &value->surface.border_color))
                value->surface.border_color = rr_color_rgb(0, 0, 0);
        if (value->surface.interlaced)
            if (!read_color (db, icname,
                            &value->surface.interlace_color))
                value->surface.interlace_color = rr_color_rgb(0, 0, 0);
        if (read_int(db, hname, &i) && i >= 0)
            value->surface.bevel_light_adjust = i;
        if (read_int(db, sname, &i) && i >= 0 && i <= 256)
            value->surface.bevel_dark_adjust = i;

        if (value->surface.grad == RR_SURFACE_SPLIT_VERTICAL) {
            gint r, g, b;

            if (!read_color (db, csplitname,
                            &value->surface.split_primary))
            {
                r = rr_color_red(value->surface.primary);
                r += r >> 2;
                g = rr_color_green(value->surface.primary);
                g += g >> 2;
                b = rr_color_blue(value->surface.primary);
                b += b >> 2;
                if (r > 0xFF) r = 0xFF;
                if (g > 0xFF) g = 0xFF;
                if (b > 0xFF) b = 0xFF;
                value->surface.split_primary = rr_color_rgb(r, g, b);
            }

            if (!read_color (db, ctosplitname,
                            &value->surface.split_secondary))
            {
                r = rr_color_red(value->surface.secondary);
                r += r >> 4;
                g = rr_color_green(value->surface.secondary);
                g += g >> 4;
                b = rr_color_blue(value->surface.secondary);
                b += b >> 4;
                if (r > 0xFF) r = 0xFF;
                if (g > 0xFF) g = 0xFF;
                if (b > 0xFF) b = 0xFF;
                value->surface.split_secondary = rr_color_rgb(r, g, b);
            }
        }

        ret = true;
    }

    return ret;
}

static int parse_inline_number(const char *p)
{
    int neg = 1;
    int res = 0;
    if (*p == '-') {
        neg = -1;
        ++p;
    }
    for (; isdigit(*p); ++p)
        res = res * 10 + *p - '0';
    res *= neg;
    return res;
}

static void set_default_appearance(RrAppearance *a)
{
    a->surface.grad = RR_SURFACE_SOLID;
    a->surface.relief = RR_RELIEF_FLAT;
    a->surface.bevel = RR_BEVEL_1;
    a->surface.interlaced = false;
    a->surface.border = false;
    a->surface.primary = rr_color_rgb(0, 0, 0);
    a->surface.secondary = rr_color_rgb(0, 0, 0);
}

static const guchar default_win_icon_png[] = {
#embed "../data/openbox.png"
};

/* Decode the embedded default window icon PNG into straight-alpha ARGB32. */
static guint32 *
read_default_win_icon (gint *out_w, gint *out_h)
{
    g_autoptr (GdkPixbufLoader) loader = gdk_pixbuf_loader_new ();
    if (!gdk_pixbuf_loader_write (loader, default_win_icon_png,
                                  sizeof (default_win_icon_png), nullptr) ||
        !gdk_pixbuf_loader_close (loader, nullptr)) {
        *out_w = *out_h = 0;
        return nullptr;
    }

    GdkPixbuf *pb = gdk_pixbuf_loader_get_pixbuf (loader);
    if (!pb) {
        *out_w = *out_h = 0;
        return nullptr;
    }

    gint w = gdk_pixbuf_get_width (pb);
    gint h = gdk_pixbuf_get_height (pb);
    gint n_channels = gdk_pixbuf_get_n_channels (pb);
    gint rowstride = gdk_pixbuf_get_rowstride (pb);
    const guchar *pixels = gdk_pixbuf_read_pixels (pb);
    gsize npix;

    if (w <= 0 || h <= 0 || (n_channels != 3 && n_channels != 4) ||
        !g_size_checked_mul (&npix, (gsize)w, (gsize)h)) {
        *out_w = *out_h = 0;
        return nullptr;
    }

    guint32 *im = g_new (guint32, npix);
    for (gint y = 0; y < h; ++y) {
        const guchar *in_row = pixels + (gsize)y * (gsize)rowstride;
        guint32 *out_row = im + (gsize)y * (gsize)w;
        for (gint x = 0; x < w; ++x) {
            const guchar *p = in_row + (gsize)x * (gsize)n_channels;
            guchar a = (n_channels == 4) ? p[3] : 0xff;
            out_row[x] = ((guint32)a << RrDefaultAlphaOffset) |
                         ((guint32)p[0] << RrDefaultRedOffset) |
                         ((guint32)p[1] << RrDefaultGreenOffset) |
                         ((guint32)p[2] << RrDefaultBlueOffset);
        }
    }

    *out_w = w;
    *out_h = h;
    return im;
}

static DefaultMaskKind
default_mask_kind_for_button (const gchar *btnname, bool toggled)
{
    if (g_str_equal (btnname, "max"))
        return toggled ? DEFAULT_MASK_MAX_TOGGLED : DEFAULT_MASK_MAX;
    if (g_str_equal (btnname, "desk"))
        return toggled ? DEFAULT_MASK_DESK_TOGGLED : DEFAULT_MASK_DESK;
    if (g_str_equal (btnname, "shade"))
        return DEFAULT_MASK_SHADE;
    if (g_str_equal (btnname, "iconify"))
        return DEFAULT_MASK_ICONIFY;
    return DEFAULT_MASK_CLOSE;
}

static void read_button_styles(ThemeDb *db, const RrInstance *inst, 
                               gchar *path,
                               const RrTheme *theme, RrButton *btn, 
                               const gchar *btnname,
                               struct fallbacks *fbs,
                               guchar *normal_mask,
                               guchar *toggled_mask)
{
    gchar name[128], name2[128];
    bool userdef = true;

    g_snprintf(name, 128, "%s.xbm", btnname);
    if (!read_mask(inst, path, name, &btn->unpressed_mask) && normal_mask)
    {
        btn->unpressed_mask = make_default_mask(
            inst, default_mask_kind_for_button(btnname, false),
            6, 6, normal_mask);
        userdef = false;
    }
    g_snprintf(name, 128, "%s_toggled.xbm", btnname);
    if (toggled_mask && !read_mask(inst, path, name, &btn->unpressed_toggled_mask))
    {
        if (userdef)
            btn->unpressed_toggled_mask = rr_pixmap_mask_copy(btn->unpressed_mask);
        else
            btn->unpressed_toggled_mask = make_default_mask(
                inst, default_mask_kind_for_button(btnname, true),
                6, 6, toggled_mask);
    }
#define READ_BUTTON_MASK_COPY(type, fallback) \
    g_snprintf(name, 128, "%s_" #type ".xbm", btnname); \
    READ_MASK_COPY(name, btn->type##_mask, fallback);

    READ_BUTTON_MASK_COPY(pressed, btn->unpressed_mask);
    READ_BUTTON_MASK_COPY(disabled, btn->unpressed_mask);
    READ_BUTTON_MASK_COPY(hover, btn->unpressed_mask);
    if (toggled_mask) {
        READ_BUTTON_MASK_COPY(pressed_toggled, btn->unpressed_toggled_mask);
        READ_BUTTON_MASK_COPY(hover_toggled, btn->unpressed_toggled_mask);
    }

#define READ_BUTTON_APPEARANCE(typedots, type, fallback) \
    g_snprintf(name, 128, "window.active.button.%s." typedots ".image.color", btnname); \
    READ_COLOR(name, btn->focused_##type##_color, theme->titlebut_focused_##type##_color); \
    g_snprintf(name, 128, "window.inactive.button.%s." typedots ".image.color", btnname); \
    READ_COLOR(name, btn->unfocused_##type##_color, theme->titlebut_unfocused_##type##_color); \
    if (fallback) { \
        g_snprintf(name, 128, "window.active.button.%s." typedots ".bg", btnname); \
        g_snprintf(name2, 128, "window.active.button.%s.toggled.bg", btnname); \
        READ_APPEARANCE_(name, name2, btn->a_focused_##type, true, fbs->focused_##type); \
        g_snprintf(name, 128, "window.inactive.button.%s." typedots ".bg", btnname); \
        g_snprintf(name2, 128, "window.inactive.button.%s.toggled.bg", btnname); \
        READ_APPEARANCE_(name, name2, btn->a_unfocused_##type, true, fbs->unfocused_##type); \
    } else { \
        g_snprintf(name, 128, "window.active.button.%s." typedots ".bg", btnname); \
        READ_APPEARANCE_COPY(name, btn->a_focused_##type, true, fbs->focused_##type); \
        g_snprintf(name, 128, "window.inactive.button.%s." typedots ".bg", btnname); \
        READ_APPEARANCE_COPY(name, btn->a_unfocused_##type, true, fbs->unfocused_##type); \
    } \
    btn->a_unfocused_##type->texture[0].typ##e = \
      btn->a_focused_##type->texture[0].typ##e = \
        RR_TEXTURE_MASK; \
    btn->a_unfocused_##type->texture[0].data.mask.mask = \
      btn->a_focused_##type->texture[0].data.mask.mask = \
        btn->type##_mask; \
    btn->a_unfocused_##type->texture[0].data.mask.color = \
        btn->unfocused_##type##_color; \
    btn->a_focused_##type->texture[0].data.mask.color = \
        btn->focused_##type##_color;

    READ_BUTTON_APPEARANCE("unpressed", unpressed, 0);
    READ_BUTTON_APPEARANCE("pressed", pressed, 0);
    READ_BUTTON_APPEARANCE("disabled", disabled, 0);
    READ_BUTTON_APPEARANCE("hover", hover, 0);
    if (toggled_mask) {
        READ_BUTTON_APPEARANCE("unpressed.toggled", unpressed_toggled, 1);
        READ_BUTTON_APPEARANCE("pressed.toggled", pressed_toggled, 0);
        READ_BUTTON_APPEARANCE("hover.toggled", hover_toggled, 0);
    }
}
