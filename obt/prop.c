/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   obt/prop.c for the Openbox window manager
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

#include "obt/prop.h"
#include "obt/display.h"

#include <X11/Xatom.h>
#include <stdlib.h>
#include <string.h>

Atom prop_atoms[OBT_PROP_NUM_ATOMS];
bool prop_started = false;

typedef struct {
    ObtPropAtom id;
    const char *name;
} ObtAtomDef;

#define ATOM_DEF_NAME(var, name) { OBT_PROP_##var, (name) }
#define ATOM_DEF(var) ATOM_DEF_NAME(var, #var)
#define ATOM_DEF_(var) ATOM_DEF_NAME(var, "_" #var)

static const ObtAtomDef atom_defs[] = {
    ATOM_DEF(CARDINAL),
    ATOM_DEF(WINDOW),
    ATOM_DEF(PIXMAP),
    ATOM_DEF(ATOM),
    ATOM_DEF(STRING),
    ATOM_DEF(COMPOUND_TEXT),
    ATOM_DEF(UTF8_STRING),

    ATOM_DEF(MANAGER),

    ATOM_DEF(WM_COLORMAP_WINDOWS),
    ATOM_DEF(WM_PROTOCOLS),
    ATOM_DEF(WM_STATE),
    ATOM_DEF(WM_CHANGE_STATE),
    ATOM_DEF(WM_DELETE_WINDOW),
    ATOM_DEF(WM_TAKE_FOCUS),
    ATOM_DEF(WM_NAME),
    ATOM_DEF(WM_ICON_NAME),
    ATOM_DEF(WM_CLASS),
    ATOM_DEF(WM_WINDOW_ROLE),
    ATOM_DEF(WM_CLIENT_MACHINE),
    ATOM_DEF(WM_COMMAND),
    ATOM_DEF(WM_CLIENT_LEADER),
    ATOM_DEF(WM_TRANSIENT_FOR),
    ATOM_DEF_(MOTIF_WM_HINTS),
    ATOM_DEF_(MOTIF_WM_INFO),

    ATOM_DEF(SM_CLIENT_ID),

    ATOM_DEF_(NET_WM_FULL_PLACEMENT),

    ATOM_DEF_(NET_SUPPORTED),
    ATOM_DEF_(NET_CLIENT_LIST),
    ATOM_DEF_(NET_CLIENT_LIST_STACKING),
    ATOM_DEF_(NET_NUMBER_OF_DESKTOPS),
    ATOM_DEF_(NET_DESKTOP_GEOMETRY),
    ATOM_DEF_(NET_DESKTOP_VIEWPORT),
    ATOM_DEF_(NET_CURRENT_DESKTOP),
    ATOM_DEF_(NET_DESKTOP_NAMES),
    ATOM_DEF_(NET_ACTIVE_WINDOW),
    ATOM_DEF_(NET_WORKAREA),
    ATOM_DEF_(NET_SUPPORTING_WM_CHECK),
    ATOM_DEF_(NET_DESKTOP_LAYOUT),
    ATOM_DEF_(NET_SHOWING_DESKTOP),

    ATOM_DEF_(NET_CLOSE_WINDOW),
    ATOM_DEF_(NET_WM_MOVERESIZE),
    ATOM_DEF_(NET_MOVERESIZE_WINDOW),
    ATOM_DEF_(NET_REQUEST_FRAME_EXTENTS),
    ATOM_DEF_(NET_RESTACK_WINDOW),

    ATOM_DEF_(NET_STARTUP_ID),
    ATOM_DEF_(NET_STARTUP_INFO_BEGIN),
    ATOM_DEF_(NET_STARTUP_INFO),

    ATOM_DEF_(NET_WM_NAME),
    ATOM_DEF_(NET_WM_VISIBLE_NAME),
    ATOM_DEF_(NET_WM_ICON_NAME),
    ATOM_DEF_(NET_WM_VISIBLE_ICON_NAME),
    ATOM_DEF_(NET_WM_DESKTOP),
    ATOM_DEF_(NET_WM_WINDOW_TYPE),
    ATOM_DEF_(NET_WM_STATE),
    ATOM_DEF_(NET_WM_STRUT),
    ATOM_DEF_(NET_WM_STRUT_PARTIAL),
    ATOM_DEF_(NET_WM_ICON),
    ATOM_DEF_(NET_WM_ICON_GEOMETRY),
    ATOM_DEF_(NET_WM_PID),
    ATOM_DEF_(NET_WM_ALLOWED_ACTIONS),
    ATOM_DEF_(NET_WM_WINDOW_OPACITY),
    ATOM_DEF_(NET_WM_BYPASS_COMPOSITOR),
    ATOM_DEF_(NET_WM_OPAQUE_REGION),
    ATOM_DEF_(NET_WM_USER_TIME),
    ATOM_DEF_(NET_WM_USER_TIME_WINDOW),
    ATOM_DEF_(KDE_NET_WM_FRAME_STRUT),
    ATOM_DEF_(NET_FRAME_EXTENTS),

    ATOM_DEF_(NET_WM_PING),
    ATOM_DEF_(NET_WM_SYNC_REQUEST),
    ATOM_DEF_(NET_WM_SYNC_REQUEST_COUNTER),

    ATOM_DEF_(NET_WM_WINDOW_TYPE_DESKTOP),
    ATOM_DEF_(NET_WM_WINDOW_TYPE_DOCK),
    ATOM_DEF_(NET_WM_WINDOW_TYPE_TOOLBAR),
    ATOM_DEF_(NET_WM_WINDOW_TYPE_MENU),
    ATOM_DEF_(NET_WM_WINDOW_TYPE_UTILITY),
    ATOM_DEF_(NET_WM_WINDOW_TYPE_SPLASH),
    ATOM_DEF_(NET_WM_WINDOW_TYPE_DIALOG),
    ATOM_DEF_(NET_WM_WINDOW_TYPE_NORMAL),
    ATOM_DEF_(NET_WM_WINDOW_TYPE_POPUP_MENU),

    ATOM_DEF_(NET_WM_ACTION_MOVE),
    ATOM_DEF_(NET_WM_ACTION_RESIZE),
    ATOM_DEF_(NET_WM_ACTION_MINIMIZE),
    ATOM_DEF_(NET_WM_ACTION_SHADE),
    ATOM_DEF_(NET_WM_ACTION_MAXIMIZE_HORZ),
    ATOM_DEF_(NET_WM_ACTION_MAXIMIZE_VERT),
    ATOM_DEF_(NET_WM_ACTION_FULLSCREEN),
    ATOM_DEF_(NET_WM_ACTION_CHANGE_DESKTOP),
    ATOM_DEF_(NET_WM_ACTION_CLOSE),
    ATOM_DEF_(NET_WM_ACTION_ABOVE),
    ATOM_DEF_(NET_WM_ACTION_BELOW),

    ATOM_DEF_(NET_WM_STATE_MODAL),
    ATOM_DEF_(NET_WM_STATE_MAXIMIZED_VERT),
    ATOM_DEF_(NET_WM_STATE_MAXIMIZED_HORZ),
    ATOM_DEF_(NET_WM_STATE_SHADED),
    ATOM_DEF_(NET_WM_STATE_SKIP_TASKBAR),
    ATOM_DEF_(NET_WM_STATE_SKIP_PAGER),
    ATOM_DEF_(NET_WM_STATE_HIDDEN),
    ATOM_DEF_(NET_WM_STATE_FULLSCREEN),
    ATOM_DEF_(NET_WM_STATE_ABOVE),
    ATOM_DEF_(NET_WM_STATE_BELOW),
    ATOM_DEF_(NET_WM_STATE_DEMANDS_ATTENTION),
    ATOM_DEF_(NET_WM_STATE_FOCUSED),
    ATOM_DEF_(NET_WM_FULLSCREEN_MONITORS),

    ATOM_DEF_(KDE_WM_CHANGE_STATE),
    ATOM_DEF_(KDE_NET_WM_WINDOW_TYPE_OVERRIDE),

    ATOM_DEF_(GTK_SHOW_WINDOW_MENU),
    ATOM_DEF_(GTK_FRAME_EXTENTS),

    ATOM_DEF_(OPENBOX_PID),
    ATOM_DEF_(OB_THEME),
    ATOM_DEF_(OB_CONFIG_FILE),
    ATOM_DEF_(OB_WM_ACTION_UNDECORATE),
    ATOM_DEF_(OB_WM_STATE_UNDECORATED),
    ATOM_DEF_(OB_LAST_DESKTOP),
    ATOM_DEF_(OB_CONTROL),
    ATOM_DEF_(OB_VERSION),
    ATOM_DEF_(OB_APP_ROLE),
    ATOM_DEF_(OB_APP_TITLE),
    ATOM_DEF_(OB_APP_NAME),
    ATOM_DEF_(OB_APP_CLASS),
    ATOM_DEF_(OB_APP_GROUP_NAME),
    ATOM_DEF_(OB_APP_GROUP_CLASS),
    ATOM_DEF_(OB_APP_TYPE),
};

void obt_prop_startup()
{
    if (prop_started) return;
    prop_started = true;

    g_assert(obt_display);
    g_assert(obt_xcb_conn);

    /* Pipeline all atom interning requests in a single round-trip */
    xcb_intern_atom_cookie_t cookies[G_N_ELEMENTS(atom_defs)];
    for (gsize i = 0; i < G_N_ELEMENTS(atom_defs); ++i) {
        cookies[i] = xcb_intern_atom(obt_xcb_conn, 0,
                                     (uint16_t)strlen(atom_defs[i].name),
                                     atom_defs[i].name);
    }

    for (gsize i = 0; i < G_N_ELEMENTS(atom_defs); ++i) {
        xcb_intern_atom_reply_t *reply =
            xcb_intern_atom_reply(obt_xcb_conn, cookies[i], nullptr);
        if (reply) {
            prop_atoms[atom_defs[i].id] = reply->atom;
            free(reply);
        } else {
            prop_atoms[atom_defs[i].id] = None;
        }
    }

    prop_atoms[OBT_PROP_NET_WM_MOVERESIZE_SIZE_TOPLEFT] = 0;
    prop_atoms[OBT_PROP_NET_WM_MOVERESIZE_SIZE_TOP] = 1;
    prop_atoms[OBT_PROP_NET_WM_MOVERESIZE_SIZE_TOPRIGHT] = 2;
    prop_atoms[OBT_PROP_NET_WM_MOVERESIZE_SIZE_RIGHT] = 3;
    prop_atoms[OBT_PROP_NET_WM_MOVERESIZE_SIZE_BOTTOMRIGHT] = 4;
    prop_atoms[OBT_PROP_NET_WM_MOVERESIZE_SIZE_BOTTOM] = 5;
    prop_atoms[OBT_PROP_NET_WM_MOVERESIZE_SIZE_BOTTOMLEFT] = 6;
    prop_atoms[OBT_PROP_NET_WM_MOVERESIZE_SIZE_LEFT] = 7;
    prop_atoms[OBT_PROP_NET_WM_MOVERESIZE_MOVE] = 8;
    prop_atoms[OBT_PROP_NET_WM_MOVERESIZE_SIZE_KEYBOARD] = 9;
    prop_atoms[OBT_PROP_NET_WM_MOVERESIZE_MOVE_KEYBOARD] = 10;
    prop_atoms[OBT_PROP_NET_WM_MOVERESIZE_CANCEL] = 11;

    prop_atoms[OBT_PROP_NET_WM_STATE_ADD] = 1;
    prop_atoms[OBT_PROP_NET_WM_STATE_REMOVE] = 0;
    prop_atoms[OBT_PROP_NET_WM_STATE_TOGGLE] = 2;

    prop_atoms[OBT_PROP_NET_WM_ORIENTATION_HORZ] = 0;
    prop_atoms[OBT_PROP_NET_WM_ORIENTATION_VERT] = 1;
    prop_atoms[OBT_PROP_NET_WM_TOPLEFT] = 0;
    prop_atoms[OBT_PROP_NET_WM_TOPRIGHT] = 1;
    prop_atoms[OBT_PROP_NET_WM_BOTTOMRIGHT] = 2;
    prop_atoms[OBT_PROP_NET_WM_BOTTOMLEFT] = 3;
}

Atom obt_prop_atom(ObtPropAtom a)
{
    g_assert(prop_started);
    g_assert(a < OBT_PROP_NUM_ATOMS);
    return prop_atoms[a];
}

#define MAX_PREFETCH_PROPS 32

typedef struct {
    xcb_atom_t atom;
    xcb_get_property_cookie_t cookie;
    bool consumed;
} PrefetchEntry;

static struct {
    Window win;
    guint count;
    PrefetchEntry entries[MAX_PREFETCH_PROPS];
} prop_prefetch;

void obt_prop_prefetch_begin(Window win, const ObtPropAtom *props, guint nprops)
{
    obt_prop_prefetch_end();

    if (!win || !props || !nprops)
        return;

    guint n = MIN(nprops, (guint)MAX_PREFETCH_PROPS);
    prop_prefetch.win = win;
    prop_prefetch.count = n;
    for (guint i = 0; i < n; ++i) {
        xcb_atom_t a = (xcb_atom_t)obt_prop_atom(props[i]);
        prop_prefetch.entries[i].atom = a;
        prop_prefetch.entries[i].cookie =
            xcb_get_property(obt_xcb_conn, 0, (xcb_window_t)win, a,
                             XCB_ATOM_ANY, 0, UINT32_MAX);
        prop_prefetch.entries[i].consumed = false;
    }
    xcb_flush(obt_xcb_conn);
}

void obt_prop_prefetch_end(void)
{
    for (guint i = 0; i < prop_prefetch.count; ++i) {
        if (!prop_prefetch.entries[i].consumed) {
            xcb_discard_reply(obt_xcb_conn,
                              prop_prefetch.entries[i].cookie.sequence);
            prop_prefetch.entries[i].consumed = true;
        }
    }
    prop_prefetch.win = None;
    prop_prefetch.count = 0;
}

static bool take_prefetched_cookie(Window win, Atom prop,
                                   xcb_get_property_cookie_t *out)
{
    if (prop_prefetch.win != win || prop_prefetch.count == 0)
        return false;

    xcb_atom_t a = (xcb_atom_t)prop;
    for (guint i = 0; i < prop_prefetch.count; ++i) {
        if (!prop_prefetch.entries[i].consumed &&
            prop_prefetch.entries[i].atom == a) {
            prop_prefetch.entries[i].consumed = true;
            *out = prop_prefetch.entries[i].cookie;
            return true;
        }
    }
    return false;
}

static bool get_prealloc(Window win, Atom prop, Atom type, gint size,
                             guchar *data, gulong num)
{
    bool ret = false;
    uint32_t num32 = (uint32_t)((32 / size) * num); /* num in 32-bit elements */
    xcb_generic_error_t *err = nullptr;
    xcb_get_property_cookie_t cookie;
    if (!take_prefetched_cookie(win, prop, &cookie)) {
        cookie = xcb_get_property(obt_xcb_conn, 0, (xcb_window_t)win,
                                  (xcb_atom_t)prop, (xcb_atom_t)type, 0, num32);
    }
    xcb_get_property_reply_t *reply =
        xcb_get_property_reply(obt_xcb_conn, cookie, &err);

    if (err) {
        free(err);
        free(reply);
        return false;
    }

    if (reply) {
        gsize elem_bytes = (gsize)(size / 8);
        gsize len = (gsize)xcb_get_property_value_length(reply);
        gsize ret_items = elem_bytes ? (len / elem_bytes) : 0;

        if ((type == AnyPropertyType || reply->type == (xcb_atom_t)type) &&
            reply->format == size && ret_items >= num) {
            memcpy(data, xcb_get_property_value(reply), num * elem_bytes);
            ret = true;
        }
        free(reply);
    }
    return ret;
}

static bool get_all(Window win, Atom prop, Atom type, gint size,
                        guchar **data, guint *num)
{
    bool ret = false;
    xcb_generic_error_t *err = nullptr;
    xcb_get_property_cookie_t cookie;
    if (!take_prefetched_cookie(win, prop, &cookie)) {
        cookie = xcb_get_property(obt_xcb_conn, 0, (xcb_window_t)win,
                                  (xcb_atom_t)prop, (xcb_atom_t)type, 0,
                                  UINT32_MAX);
    }
    xcb_get_property_reply_t *reply =
        xcb_get_property_reply(obt_xcb_conn, cookie, &err);

    if (err) {
        free(err);
        free(reply);
        return false;
    }

    if (reply) {
        gsize elem_bytes = (gsize)(size / 8);
        gsize len = (gsize)xcb_get_property_value_length(reply);
        gsize ret_items = elem_bytes ? (len / elem_bytes) : 0;

        if ((type == AnyPropertyType || reply->type == (xcb_atom_t)type) &&
            reply->format == size && ret_items > 0) {
            *data = g_malloc(ret_items * elem_bytes);
            memcpy(*data, xcb_get_property_value(reply), ret_items * elem_bytes);
            *num = (guint)ret_items;
            ret = true;
        }
        free(reply);
    }
    return ret;
}

/*! Get a text property from a window, and fill out the XTextProperty with it.
  @param win The window to read the property from.
  @param prop The atom of the property to read off the window.
  @param tprop The XTextProperty to fill out.
  @param type 0 to get text of any type, or a value from
    ObtPropTextType to restrict the value to a specific type.
  @return TRUE if the text was read and validated against the @type, and FALSE
    otherwise.
*/
static bool get_text_property(Window win, Atom prop,
                              XTextProperty *tprop, ObtPropTextType type)
{
    xcb_generic_error_t *err = nullptr;
    xcb_get_property_cookie_t cookie;
    if (!take_prefetched_cookie(win, prop, &cookie)) {
        cookie = xcb_get_property(obt_xcb_conn, 0, (xcb_window_t)win,
                                  (xcb_atom_t)prop, XCB_ATOM_ANY, 0,
                                  UINT32_MAX);
    }
    xcb_get_property_reply_t *reply =
        xcb_get_property_reply(obt_xcb_conn, cookie, &err);

    if (err || !reply) {
        free(err);
        free(reply);
        return false;
    }

    int len = xcb_get_property_value_length(reply);
    if (reply->format != 8 || len <= 0) {
        free(reply);
        return false;
    }

    if (type) {
        bool match = false;
        switch (type) {
        case OBT_PROP_TEXT_STRING:
        case OBT_PROP_TEXT_STRING_XPCS:
        case OBT_PROP_TEXT_STRING_NO_CC:
            match = (reply->type == OBT_PROP_ATOM(STRING));
            break;
        case OBT_PROP_TEXT_COMPOUND_TEXT:
            match = (reply->type == OBT_PROP_ATOM(COMPOUND_TEXT));
            break;
        case OBT_PROP_TEXT_UTF8_STRING:
            match = (reply->type == OBT_PROP_ATOM(UTF8_STRING));
            break;
        default:
            g_assert_not_reached();
        }
        if (!match) {
            free(reply);
            return false;
        }
    }

    /* Allocate with a trailing NUL byte (matching XGetTextProperty) so
       convert_text_property() can safely walk strings with strlen(). */
    guchar *buf = g_malloc((gsize)len + 1);
    memcpy(buf, xcb_get_property_value(reply), (gsize)len);
    buf[len] = '\0';

    tprop->value = buf;
    tprop->encoding = reply->type;
    tprop->format = reply->format;
    tprop->nitems = (gulong)len;
    free(reply);
    return true;
}

/*! Returns one or more UTF-8 encoded strings from the text property.
  @param tprop The XTextProperty to convert into UTF-8 string(s).
  @param type The type which specifies the format that the text must meet, or
    0 to allow any valid characters that can be converted to UTF-8 through.
  @param max The maximum number of strings to return.  -1 to return them all.
  @return If max is 1, then this returns a gchar* with the single string.
    Otherwise, this returns a gchar** of no more than max strings (or all
    strings read, if max is negative). If an error occurs, NULL is returned.
 */
static void* convert_text_property(XTextProperty *tprop,
                                   ObtPropTextType type, gint max)
{
    enum {
        LATIN1,
        UTF8,
        LOCALE
    } encoding;
    const bool return_single = (max == 1);
    bool ok = false;
    gchar **strlist = nullptr;
    gchar **retlist = nullptr;
    gint i, n_strs;

    /* Read each string in the text property and store a pointer to it in
       retlist.  These pointers point into the X data structures directly.

       Then we will convert them to UTF-8, and replace the retlist pointer with
       a new one.
    */
    if (tprop->encoding == OBT_PROP_ATOM(COMPOUND_TEXT))
    {
        encoding = LOCALE;
        ok = (XmbTextPropertyToTextList(
                   obt_display, tprop, &strlist, &n_strs) == Success);
        if (ok) {
            if (max >= 0)
                n_strs = MIN(max, n_strs);
            retlist = g_new0(gchar*, n_strs+1);
            if (retlist)
                for (i = 0; i < n_strs; ++i)
                    retlist[i] = strlist[i];
        }
    }
    else if (tprop->encoding == OBT_PROP_ATOM(UTF8_STRING) ||
             tprop->encoding == OBT_PROP_ATOM(STRING))
    {
        gchar *p; /* iterator */

        if (tprop->encoding == OBT_PROP_ATOM(STRING))
            encoding = LATIN1;
        else
            encoding = UTF8;
        ok = true;

        /* First, count the number of strings. Then make a structure for them
           and copy pointers to them into it. */
        p = (gchar*)tprop->value;
        n_strs = 0;
        while (p < (gchar*)tprop->value + tprop->nitems) {
            p += strlen(p) + 1; /* next string */
            ++n_strs;
        }

        if (max >= 0)
            n_strs = MIN(max, n_strs);
        retlist = g_new0(gchar*, n_strs+1);
        if (retlist) {
            p = (gchar*)tprop->value;
            for (i = 0; i < n_strs; ++i) {
                retlist[i] = p;
                p += strlen(p) + 1; /* next string */
            }
        }
    }

    if (!(ok && retlist)) {
        if (strlist) XFreeStringList(strlist);
        return nullptr;
    }

    /* convert each element in retlist to UTF-8, and replace it. */
    for (i = 0; i < n_strs; ++i) {
        if (encoding == UTF8) {
            const gchar *end; /* the first byte past the valid data */

            g_utf8_validate(retlist[i], -1, &end);
            retlist[i] = g_utf8_normalize(retlist[i], end-retlist[i], G_NORMALIZE_NFC);
        }
        else if (encoding == LOCALE) {
            gsize nvalid; /* the number of valid bytes at the front of the
                             string */
            gchar *utf; /* the string converted into utf8 */

            utf = g_locale_to_utf8(retlist[i], -1, &nvalid, nullptr, nullptr);
            if (!utf)
                utf = g_locale_to_utf8(retlist[i], nvalid, nullptr, nullptr, nullptr);
            g_assert(utf);
            retlist[i] = utf;
        }
        else { /* encoding == LATIN1 */
            gsize nvalid; /* the number of valid bytes at the front of the
                             string */
            gchar *utf; /* the string converted into utf8 */
            gchar *p; /* iterator */

            /* look for invalid characters */
            for (p = retlist[i], nvalid = 0; *p; ++p, ++nvalid) {
                /* The only valid control characters are TAB(HT)=9 and
                   NEWLINE(LF)=10.
                   This is defined in ICCCM section 2:
                     http://tronche.com/gui/x/icccm/sec-2.html.
                   See a definition of the latin1 codepage here:
                     http://en.wikipedia.org/wiki/ISO/IEC_8859-1.
                   The above page includes control characters in the table,
                   which we must explicitly exclude, as the g_convert function
                   will happily take them.
                */
                const guchar c = (guchar)*p; /* unsigned value at p */
                if ((c < 32 && c != 9 && c != 10) || (c >= 127 && c <= 160))
                    break; /* found a control character that isn't allowed */

                if (type == OBT_PROP_TEXT_STRING_NO_CC && c < 32)
                    break; /* absolutely no control characters are allowed */

                if (type == OBT_PROP_TEXT_STRING_XPCS) {
                    const bool valid = (
                        (c >= 32 && c < 128) || c == 9 || c == 10);
                    if (!valid)
                        break; /* strict whitelisting for XPCS */
                }
            }
            /* look for invalid latin1 characters */
            utf = g_convert(retlist[i], nvalid, "utf-8", "iso-8859-1",
                            &nvalid, nullptr, nullptr);
            if (!utf)
                utf = g_convert(retlist[i], nvalid, "utf-8", "iso-8859-1",
                                nullptr, nullptr, nullptr);
            g_assert(utf);
            retlist[i] = utf;
        }
    }

    if (strlist) XFreeStringList(strlist);
    if (return_single) {
        gchar *first = retlist[0];
        g_free(retlist);
        return first;
    }
    return retlist;
}

bool obt_prop_get32(Window win, Atom prop, Atom type, guint32 *ret)
{
    return get_prealloc(win, prop, type, 32, (guchar*)ret, 1);
}

bool obt_prop_get_array32(Window win, Atom prop, Atom type, guint32 **ret,
                              guint *nret)
{
    return get_all(win, prop, type, 32, (guchar**)ret, nret);
}

bool obt_prop_get_text(Window win, Atom prop, ObtPropTextType type,
                           gchar **ret_string)
{
    XTextProperty tprop = {};
    gchar *str;
    bool ret = false;

    if (get_text_property(win, prop, &tprop, type)) {
        str = (gchar*)convert_text_property(&tprop, type, 1);

        if (str) {
            *ret_string = str;
            ret = true;
        }
    }
    g_free(tprop.value);
    return ret;
}

bool obt_prop_get_array_text(Window win, Atom prop,
                                 ObtPropTextType type,
                                 gchar ***ret_strings)
{
    XTextProperty tprop = {};
    gchar **strs;
    bool ret = false;

    if (get_text_property(win, prop, &tprop, type)) {
        strs = (gchar**)convert_text_property(&tprop, type, -1);

        if (strs) {
            *ret_strings = strs;
            ret = true;
        }
    }
    g_free(tprop.value);
    return ret;
}

void obt_prop_set32(Window win, Atom prop, Atom type, gulong val)
{
    uint32_t v = (uint32_t)val;
    xcb_change_property(obt_xcb_conn, XCB_PROP_MODE_REPLACE,
                        (xcb_window_t)win, (xcb_atom_t)prop,
                        (xcb_atom_t)type, 32, 1, &v);
}

void obt_prop_set_array32(Window win, Atom prop, Atom type, gulong *val,
                      guint num)
{
    uint32_t stack_buf[64];
    g_autofree uint32_t *heap_buf = nullptr;
    uint32_t *buf = stack_buf;

    if (num > G_N_ELEMENTS(stack_buf))
        buf = heap_buf = g_new(uint32_t, num);
    for (guint i = 0; i < num; ++i)
        buf[i] = (uint32_t)val[i];

    xcb_change_property(obt_xcb_conn, XCB_PROP_MODE_REPLACE,
                        (xcb_window_t)win, (xcb_atom_t)prop,
                        (xcb_atom_t)type, 32, num, buf);
}

void obt_prop_set_text(Window win, Atom prop, const gchar *val)
{
    xcb_change_property(obt_xcb_conn, XCB_PROP_MODE_REPLACE,
                        (xcb_window_t)win, (xcb_atom_t)prop,
                        (xcb_atom_t)OBT_PROP_ATOM(UTF8_STRING), 8,
                        (uint32_t)strlen(val), val);
}

void obt_prop_set_array_text(Window win, Atom prop, const gchar *const *strs)
{
    g_autoptr(GString) str = g_string_sized_new(0);
    gchar const *const *s;

    for (s = strs; *s; ++s) {
        str = g_string_append(str, *s);
        str = g_string_append_c(str, '\0');
    }
    xcb_change_property(obt_xcb_conn, XCB_PROP_MODE_REPLACE,
                        (xcb_window_t)win, (xcb_atom_t)prop,
                        (xcb_atom_t)OBT_PROP_ATOM(UTF8_STRING), 8,
                        (uint32_t)str->len, str->str);
}

void obt_prop_erase(Window win, Atom prop)
{
    xcb_delete_property(obt_xcb_conn, (xcb_window_t)win, (xcb_atom_t)prop);
}

void obt_prop_message(gint screen, Window about, Atom messagetype,
                      glong data0, glong data1, glong data2, glong data3,
                      glong data4, glong mask)
{
    obt_prop_message_to(obt_root(screen), about, messagetype,
                        data0, data1, data2, data3, data4, mask);
}

void obt_prop_message_to(Window to, Window about,
                         Atom messagetype,
                         glong data0, glong data1, glong data2, glong data3,
                         glong data4, glong mask)
{
    xcb_client_message_event_t ce = {};
    ce.response_type = XCB_CLIENT_MESSAGE;
    ce.format = 32;
    ce.window = (xcb_window_t)about;
    ce.type = (xcb_atom_t)messagetype;
    ce.data.data32[0] = (uint32_t)data0;
    ce.data.data32[1] = (uint32_t)data1;
    ce.data.data32[2] = (uint32_t)data2;
    ce.data.data32[3] = (uint32_t)data3;
    ce.data.data32[4] = (uint32_t)data4;
    xcb_send_event(obt_xcb_conn, 0, (xcb_window_t)to, (uint32_t)mask,
                   (const char *)&ce);
}
