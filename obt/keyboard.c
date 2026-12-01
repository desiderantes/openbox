/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   obt/keyboard.c for the Openbox window manager
   Copyright (c) 2007        Dana Jansens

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

#include "obt/display.h"
#include "obt/internal.h"
#include "obt/keyboard.h"

#include <X11/Xlib.h>
#include <X11/XKBlib.h>
#include <X11/keysym.h>

struct _ObtIC
{
    XIC xic;
    Window client;
    Window focus;
};

/* These masks are constants and the modifier keys are bound to them as
   anyone sees fit:
        ShiftMask (1<<0), LockMask (1<<1), ControlMask (1<<2), Mod1Mask (1<<3),
        Mod2Mask (1<<4), Mod3Mask (1<<5), Mod4Mask (1<<6), Mod5Mask (1<<7)
*/
constexpr guchar ALL_MASKS = 0xff; /* an or'ing of all 8 keyboard masks */

static void set_modkey_mask(guchar mask, KeySym sym);
static void xim_init(void);
static void obt_keyboard_context_renew(ObtIC *ic);

static XkbDescPtr xkb = nullptr;
/*! This is a bitmask of the different masks for each modifier key */
static guchar modkeys_keys[OBT_KEYBOARD_NUM_MODKEYS];

static bool alt_l = false;
static bool meta_l = false;
static bool super_l = false;
static bool hyper_l = false;

static bool started = false;

static XIM xim = nullptr;
static XIMStyle xim_style = 0;
static GSList *xic_all = nullptr;

void obt_keyboard_reload(void)
{
    if (started) obt_keyboard_shutdown(); /* free stuff */
    started = true;

    xim_init();

    /* reset the keys to not be bound to any masks */
    for (gint i = 0; i < OBT_KEYBOARD_NUM_MODKEYS; ++i)
        modkeys_keys[i] = 0;

    alt_l = meta_l = super_l = hyper_l = false;

    if (obt_display_extension_xkb) {
        xkb = XkbGetMap(obt_display,
                        XkbKeyTypesMask | XkbKeySymsMask | XkbModifierMapMask,
                        XkbUseCoreKbd);
        if (!xkb)
            g_warning("Failed to fetch XKB keyboard map");
    }

    if (xkb && xkb->map && xkb->map->types && xkb->map->syms &&
        xkb->map->modmap) {
        for (guint kc = xkb->min_key_code; kc <= xkb->max_key_code; ++kc) {
            guchar mask = xkb->map->modmap[kc];
            if (!mask)
                continue;

            gint ngroups = XkbKeyNumGroups(xkb, kc);
            for (gint g = 0; g < ngroups; ++g) {
                gint width = XkbKeyGroupWidth(xkb, kc, g);
                for (gint l = 0; l < width; ++l) {
                    KeySym sym = XkbKeySymEntry(xkb, kc, l, g);
                    if (sym != NoSymbol)
                        set_modkey_mask(mask, sym);
                }
            }
        }
    }

    /* CapsLock, Shift, and Control are special and hard-coded */
    modkeys_keys[OBT_KEYBOARD_MODKEY_CAPSLOCK] = LockMask;
    modkeys_keys[OBT_KEYBOARD_MODKEY_SHIFT] = ShiftMask;
    modkeys_keys[OBT_KEYBOARD_MODKEY_CONTROL] = ControlMask;
}

void obt_keyboard_shutdown(void)
{
    GSList *it;

    if (xkb) {
        XkbFreeKeyboard(xkb, 0, true);
        xkb = nullptr;
    }
    for (it = xic_all; it; it = g_slist_next(it)) {
        ObtIC* ic = it->data;
        if (ic->xic) {
            XDestroyIC(ic->xic);
            ic->xic = nullptr;
        }
    }
    if (xim) XCloseIM(xim);
    xim = nullptr;
    xim_style = 0;
    started = false;
}

void xim_init(void)
{
    GSList *it;
    gchar *aname, *aclass;

    aname = g_strdup(g_get_prgname());
    if (!aname) aname = g_strdup("obt");

    aclass = g_strdup(aname);
    if (g_ascii_islower(aclass[0]))
        aclass[0] = g_ascii_toupper(aclass[0]);

    xim = XOpenIM(obt_display, nullptr, aname, aclass);

    if (!xim)
        g_message("Failed to open an Input Method");
    else {
        XIMStyles *xim_styles = nullptr;
        char *r;

        /* get the input method styles */
        r = XGetIMValues(xim, XNQueryInputStyle, &xim_styles, nullptr);
        if (r || !xim_styles)
            g_message("Input Method does not support any styles");
        if (xim_styles) {
            int i;

            /* find a style that doesnt need preedit or status */
            for (i = 0; i < xim_styles->count_styles; ++i) {
                if (xim_styles->supported_styles[i] == 
                    (XIMPreeditNothing | XIMStatusNothing))
                {
                    xim_style = xim_styles->supported_styles[i];
                    break;
                }
            }
            XFree(xim_styles);
        }

        if (!xim_style) {
            g_message("Input Method does not support a usable style");

            XCloseIM(xim);
            xim = nullptr;
        }
    }

    /* any existing contexts need to be recreated for the new input method */
    for (it = xic_all; it; it = g_slist_next(it))
        obt_keyboard_context_renew(it->data);

    g_free(aclass);
    g_free(aname);
}

guint obt_keyboard_keyevent_to_modmask(XEvent *e)
{
    g_return_val_if_fail(e->type == KeyPress || e->type == KeyRelease,
                         OBT_KEYBOARD_MODKEY_NONE);

    if (!xkb || !xkb->map || !xkb->map->modmap)
        return 0;

    if (e->xkey.keycode < xkb->min_key_code ||
        e->xkey.keycode > xkb->max_key_code)
        return 0;

    return xkb->map->modmap[e->xkey.keycode];
}

guint obt_keyboard_only_modmasks(guint mask)
{
    mask &= ALL_MASKS;
    /* strip off these lock keys. they shouldn't affect key bindings */
    mask &= ~LockMask; /* use the LockMask, not what capslock is bound to,
                          because you could bind it to something else and it
                          should work as that modifier then. i think capslock
                          is weird in xkb. */
    mask &= ~obt_keyboard_modkey_to_modmask(OBT_KEYBOARD_MODKEY_NUMLOCK);
    mask &= ~obt_keyboard_modkey_to_modmask(OBT_KEYBOARD_MODKEY_SCROLLLOCK);
    return mask;
}

guint obt_keyboard_modkey_to_modmask(ObtModkeysKey key)
{
    return modkeys_keys[key];
}

static void set_modkey_mask(guchar mask, KeySym sym)
{
    /* find what key this is, and bind it to the mask */

    if (sym == XK_Num_Lock)
        modkeys_keys[OBT_KEYBOARD_MODKEY_NUMLOCK] |= mask;
    else if (sym == XK_Scroll_Lock)
        modkeys_keys[OBT_KEYBOARD_MODKEY_SCROLLLOCK] |= mask;

    else if (sym == XK_Super_L && super_l)
        modkeys_keys[OBT_KEYBOARD_MODKEY_SUPER] |= mask;
    else if (sym == XK_Super_L && !super_l)
        /* left takes precident over right, so erase any masks the right
           key may have set */
        modkeys_keys[OBT_KEYBOARD_MODKEY_SUPER] = mask, super_l = true;
    else if (sym == XK_Super_R && !super_l)
        modkeys_keys[OBT_KEYBOARD_MODKEY_SUPER] |= mask;

    else if (sym == XK_Hyper_L && hyper_l)
        modkeys_keys[OBT_KEYBOARD_MODKEY_HYPER] |= mask;
    else if (sym == XK_Hyper_L && !hyper_l)
        modkeys_keys[OBT_KEYBOARD_MODKEY_HYPER] = mask, hyper_l = true;
    else if (sym == XK_Hyper_R && !hyper_l)
        modkeys_keys[OBT_KEYBOARD_MODKEY_HYPER] |= mask;

    else if (sym == XK_Alt_L && alt_l)
        modkeys_keys[OBT_KEYBOARD_MODKEY_ALT] |= mask;
    else if (sym == XK_Alt_L && !alt_l)
        modkeys_keys[OBT_KEYBOARD_MODKEY_ALT] = mask, alt_l = true;
    else if (sym == XK_Alt_R && !alt_l)
        modkeys_keys[OBT_KEYBOARD_MODKEY_ALT] |= mask;

    else if (sym == XK_Meta_L && meta_l)
        modkeys_keys[OBT_KEYBOARD_MODKEY_META] |= mask;
    else if (sym == XK_Meta_L && !meta_l)
        modkeys_keys[OBT_KEYBOARD_MODKEY_META] = mask, meta_l = true;
    else if (sym == XK_Meta_R && !meta_l)
        modkeys_keys[OBT_KEYBOARD_MODKEY_META] |= mask;

    /* CapsLock, Shift, and Control are special and hard-coded */
}

KeyCode* obt_keyboard_keysym_to_keycode(KeySym sym)
{
    GArray *ret = g_array_new(true, false, sizeof(KeyCode));

    if (xkb && xkb->map && xkb->map->types && xkb->map->syms) {
        /* go through each keycode and look for the keysym */
        for (guint kc = xkb->min_key_code; kc <= xkb->max_key_code; ++kc) {
            bool found = false;
            gint ngroups = XkbKeyNumGroups(xkb, kc);
            for (gint g = 0; !found && g < ngroups; ++g) {
                gint width = XkbKeyGroupWidth(xkb, kc, g);
                for (gint l = 0; l < width; ++l) {
                    if (XkbKeySymEntry(xkb, kc, l, g) == sym) {
                        KeyCode code = (KeyCode)kc;
                        g_array_append_val(ret, code);
                        found = true;
                        break;
                    }
                }
            }
        }
    }

    return (KeyCode *)g_array_free(ret, false);
}

gunichar obt_keyboard_keypress_to_unichar(ObtIC *ic, XEvent *ev)
{
    gunichar unikey = 0;
    KeySym sym;
    Status status;
    gchar *buf, fixbuf[4]; /* 4 is enough for a utf8 char */
    gint len, bufsz;
    bool got_string = false;

    g_return_val_if_fail(ev->type == KeyPress, 0);

    if (!ic)
        g_warning("Using obt_keyboard_keypress_to_unichar() without an "
                  "Input Context.  No i18n support!");

    if (ic && ic->xic) {
        buf = fixbuf;
        bufsz = sizeof(fixbuf);

#ifdef X_HAVE_UTF8_STRING
        len = Xutf8LookupString(ic->xic, &ev->xkey, buf, bufsz, &sym, &status);
#else
        len = XmbLookupString(ic->xic, &ev->xkey, buf, bufsz, &sym, &status);
#endif

        if (status == XBufferOverflow) {
            buf = g_new(char, len);
            bufsz = len;

#ifdef X_HAVE_UTF8_STRING
            len = Xutf8LookupString(ic->xic, &ev->xkey, buf, bufsz, &sym,
                                    &status);
#else
            len = XmbLookupString(ic->xic, &ev->xkey, buf, bufsz, &sym,
                                  &status);
#endif
        }

        if ((status == XLookupChars || status == XLookupBoth)) {
            if (len > 0 && (guchar)buf[0] >= 32) { /* not an ascii control character */
#ifndef X_HAVE_UTF8_STRING
                /* convert to utf8 */
                gchar *buf2 = buf;
                buf = g_locale_to_utf8(buf2, len, nullptr, nullptr, nullptr);
                g_free(buf2);
#endif

                got_string = true;
            }
        }
        else if (status == XLookupKeySym)
            /* this key doesn't have a text representation, it is a command
               key of some sort */;
        else
            g_message("Bad keycode lookup. Keysym 0x%x Status: %s",
                      (guint) sym,
                      (status == XBufferOverflow ? "BufferOverflow" :
                       status == XLookupNone ? "XLookupNone" :
                       status == XLookupKeySym ? "XLookupKeySym" :
                       "Unknown status"));
    }
    else {
        buf = fixbuf;
        bufsz = sizeof(fixbuf);
        len = XLookupString(&ev->xkey, buf, bufsz, &sym, nullptr);
        if (len > 0 && (guchar)buf[0] >= 32) /* not an ascii control character */
            got_string = true;
    }

    if (got_string) {
        gunichar u = g_utf8_get_char_validated(buf, len);
        if (u && u != (gunichar)-1 && u != (gunichar)-2)
            unikey = u;
    }

    if (buf != fixbuf) g_free(buf);

    return unikey;
}

KeySym obt_keyboard_keypress_to_keysym(XEvent *ev)
{
    KeySym sym = None;

    g_return_val_if_fail(ev->type == KeyPress, None);

    if (obt_display_extension_xkb) {
        if (!XkbLookupKeySym(obt_display, ev->xkey.keycode, ev->xkey.state,
                             nullptr, &sym))
            return None;
    }
    else {
        XLookupString(&ev->xkey, nullptr, 0, &sym, nullptr);
    }
    return sym;
}

static void obt_keyboard_context_renew(ObtIC *ic)
{
    if (xim) {
        ic->xic = XCreateIC(xim,
                            XNInputStyle, xim_style,
                            XNClientWindow, ic->client,
                            XNFocusWindow, ic->focus,
                            nullptr);
        if (!ic->xic)
            g_message("Error creating Input Context for window 0x%x 0x%x",
                      (guint)ic->client, (guint)ic->focus);
    }
}

static void obt_keyboard_context_free(ObtIC *ic)
{
    xic_all = g_slist_remove(xic_all, ic);
    if (ic->xic)
        XDestroyIC(ic->xic);
}

ObtIC* obt_keyboard_context_new(Window client, Window focus)
{
    ObtIC *ic;

    g_return_val_if_fail(client != None && focus != None, nullptr);

    ic = g_rc_box_new0(ObtIC);
    ic->client = client;
    ic->focus = focus;

    obt_keyboard_context_renew(ic);
    xic_all = g_slist_prepend(xic_all, ic);

    return ic;
}

void obt_keyboard_context_ref(ObtIC *ic)
{
    g_return_if_fail(ic != nullptr);
    g_rc_box_acquire(ic);
}

void obt_keyboard_context_unref(ObtIC *ic)
{
    if (ic)
        g_rc_box_release_full(ic, (GDestroyNotify)obt_keyboard_context_free);
}
