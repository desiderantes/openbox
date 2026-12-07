/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   openbox/translate_unittest.cfor the Openbox window manager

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

#include "openbox/translate.h"
#include "obt/keyboard.h"

#include <glib.h>

/* Deterministic modifier bitmask stub (no X11 display required) */
guint obt_keyboard_modkey_to_modmask(ObtModkeysKey modkey)
{
    switch (modkey) {
    case OBT_KEYBOARD_MODKEY_SHIFT:   return 1u << 0;
    case OBT_KEYBOARD_MODKEY_CONTROL: return 1u << 2;
    case OBT_KEYBOARD_MODKEY_ALT:     return 1u << 3;
    case OBT_KEYBOARD_MODKEY_META:    return 1u << 4;
    case OBT_KEYBOARD_MODKEY_SUPER:   return 1u << 6;
    case OBT_KEYBOARD_MODKEY_HYPER:   return 1u << 7;
    default:                          return 0;
    }
}

static void test_translate_button_valid(void)
{
    guint state = 999, button = 999;

    g_assert_true(translate_button("Left", &state, &button));
    g_assert_cmpuint(state, ==, 0);
    g_assert_cmpuint(button, ==, 1);

    g_assert_true(translate_button("Middle", &state, &button));
    g_assert_cmpuint(button, ==, 2);

    g_assert_true(translate_button("Right", &state, &button));
    g_assert_cmpuint(button, ==, 3);

    g_assert_true(translate_button("Up", &state, &button));
    g_assert_cmpuint(button, ==, 4);

    g_assert_true(translate_button("Down", &state, &button));
    g_assert_cmpuint(button, ==, 5);

    g_assert_true(translate_button("Button8", &state, &button));
    g_assert_cmpuint(button, ==, 8);

    g_assert_true(translate_button("C-S-A-Left", &state, &button));
    g_assert_cmpuint(state, ==, (1u << 2) | (1u << 0) | (1u << 3));
    g_assert_cmpuint(button, ==, 1);

    g_assert_true(translate_button("Control-Mod1-Super-Right", &state, &button));
    g_assert_cmpuint(state, ==, (1u << 2) | (1u << 3) | (1u << 6));
    g_assert_cmpuint(button, ==, 3);
}

static void test_translate_button_invalid(void)
{
    guint state = 0, button = 0;

    g_assert_false(translate_button("", &state, &button));
    g_assert_false(translate_button("Bogus", &state, &button));
    g_assert_false(translate_button("Button0", &state, &button));
    g_assert_false(translate_button("Z-Left", &state, &button));
}

static void test_translate_key_hex(void)
{
    guint state = 0, keycode = 0;

    g_assert_true(translate_key("0x24", &state, &keycode));
    g_assert_cmpuint(state, ==, 0);
    g_assert_cmpuint(keycode, ==, 0x24);

    g_assert_true(translate_key("C-S-0x41", &state, &keycode));
    g_assert_cmpuint(state, ==, (1u << 2) | (1u << 0));
    g_assert_cmpuint(keycode, ==, 0x41);

    g_assert_false(translate_key("0x0", &state, &keycode));
    g_assert_false(translate_key("0xZZ", &state, &keycode));
    g_assert_false(translate_key("", &state, &keycode));
    g_assert_false(translate_key("InvalidMod-0x24", &state, &keycode));
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, nullptr);

    g_test_add_func("/openbox/translate/button-valid", test_translate_button_valid);
    g_test_add_func("/openbox/translate/button-invalid", test_translate_button_invalid);
    g_test_add_func("/openbox/translate/key-hex", test_translate_key_hex);

    return g_test_run();
}
