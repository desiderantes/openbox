/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   openbox/keytree_unittest.cfor the Openbox window manager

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

#include "openbox/keytree.h"
#include "openbox/actions.h"

#include <glib.h>
#include <string.h>

/* Stubs for keytree.c dependencies */
KeyBindingTree *keyboard_firstnode = nullptr;
static gint unref_count = 0;

void actions_act_unref(ObActionsAct *act)
{
    if (act)
        ++unref_count;
}

bool translate_key(const gchar *str, guint *state, guint *keycode)
{
    *state = 0;
    *keycode = 0;
    if (!str || !*str)
        return false;

    const gchar *p = str;
    if (g_str_has_prefix(p, "C-")) {
        *state |= 4;
        p += 2;
    }
    if (g_str_has_prefix(p, "S-")) {
        *state |= 1;
        p += 2;
    }
    if (*p)
        *keycode = (guint)(unsigned char)*p;
    return *keycode != 0;
}

static GList *make_keylist(const gchar *k1, const gchar *k2)
{
    GList *l = nullptr;
    if (k1) l = g_list_append(l, (gpointer)k1);
    if (k2) l = g_list_append(l, (gpointer)k2);
    return l;
}

static void test_build_and_destroy(void)
{
    g_assert_null(tree_build(nullptr, true, false));

    GList *kl = make_keylist("C-x", "k");
    KeyBindingTree *t = tree_build(kl, true, true);
    g_list_free(kl);

    g_assert_nonnull(t);
    g_assert_cmpuint(t->state, ==, 4);
    g_assert_cmpuint(t->key, ==, 'x');
    g_assert_true(t->grab);
    g_assert_true(t->no_repeat);
    g_assert_null(t->parent);
    g_assert_nonnull(t->first_child);

    KeyBindingTree *child = t->first_child;
    g_assert_true(child->parent == t);
    g_assert_cmpuint(child->state, ==, 0);
    g_assert_cmpuint(child->key, ==, 'k');
    g_assert_cmpuint(g_list_length(child->keylist), ==, 2);
    g_assert_cmpstr(child->keylist->data, ==, "C-x");
    g_assert_cmpstr(child->keylist->next->data, ==, "k");

    /* Attach a dummy action to leaf and ensure destroy unrefs it */
    unref_count = 0;
    child->actions = g_slist_append(child->actions, GINT_TO_POINTER(1));
    tree_destroy(t);
    g_assert_cmpint(unref_count, ==, 1);
}

static void test_assimilate_find_and_chroot(void)
{
    keyboard_firstnode = nullptr;

    /* Insert C-x a and C-x b: they must share the C-x parent node */
    GList *kl1 = make_keylist("C-x", "a");
    KeyBindingTree *n1 = tree_build(kl1, true, false);
    g_list_free(kl1);
    tree_assimilate(n1);

    GList *kl2 = make_keylist("C-x", "b");
    KeyBindingTree *n2 = tree_build(kl2, true, false);
    g_list_free(kl2);
    tree_assimilate(n2);

    /* Root should have 1 node (C-x) with 2 children (a, b) */
    g_assert_nonnull(keyboard_firstnode);
    g_assert_null(keyboard_firstnode->next_sibling);
    g_assert_nonnull(keyboard_firstnode->first_child);
    g_assert_nonnull(keyboard_firstnode->first_child->next_sibling);

    /* Exact match for C-x b */
    GList *kl_find = make_keylist("C-x", "b");
    KeyBindingTree *q = tree_build(kl_find, true, false);
    g_list_free(kl_find);
    bool conflict = false;
    KeyBindingTree *found = tree_find(q, &conflict);
    g_assert_nonnull(found);
    g_assert_false(conflict);
    g_assert_cmpuint(found->key, ==, 'b');
    tree_destroy(q);

    /* Prefix conflict: binding just C-x conflicts with C-x a / C-x b */
    GList *kl_prefix = make_keylist("C-x", nullptr);
    KeyBindingTree *qp = tree_build(kl_prefix, true, false);
    conflict = false;
    found = tree_find(qp, &conflict);
    g_assert_null(found);
    g_assert_true(conflict);
    tree_destroy(qp);

    /* Chroot on C-x */
    g_assert_true(tree_chroot(keyboard_firstnode, kl_prefix));
    g_assert_true(keyboard_firstnode->chroot);
    g_list_free(kl_prefix);

    tree_destroy(keyboard_firstnode);
    keyboard_firstnode = nullptr;
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, nullptr);

    g_test_add_func("/openbox/keytree/build-and-destroy", test_build_and_destroy);
    g_test_add_func("/openbox/keytree/assimilate-find-chroot", test_assimilate_find_and_chroot);

    return g_test_run();
}
