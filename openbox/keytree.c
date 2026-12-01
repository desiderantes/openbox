/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   keytree.c for the Openbox window manager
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

#include "keyboard.h"
#include "translate.h"
#include "actions.h"
#include <glib.h>

void tree_destroy(KeyBindingTree *tree)
{
    KeyBindingTree *c;

    while (tree) {
        tree_destroy(tree->next_sibling);
        c = tree->first_child;
        g_list_free_full(tree->keylist, g_free);
        if (c == nullptr)
            g_slist_free_full(tree->actions, (GDestroyNotify)actions_act_unref);
        g_free(tree);
        tree = c;
    }
}

KeyBindingTree *tree_build(GList *keylist, bool grab, bool no_repeat)
{
    GList *it;
    KeyBindingTree *ret = nullptr, *p;

    if (g_list_length(keylist) <= 0)
        return nullptr; /* nothing in the list.. */

    for (it = g_list_last(keylist); it; it = g_list_previous(it)) {
        GList *kit;

        p = ret;
        ret = g_new0(KeyBindingTree, 1);

        for (kit = it; kit != nullptr; kit = g_list_previous(kit))
            ret->keylist = g_list_prepend(ret->keylist,
                                          g_strdup(kit->data)); /* deep copy */
        ret->first_child = p;
        ret->grab = grab;
        ret->no_repeat = no_repeat;
        if (p != nullptr) p->parent = ret;
        translate_key(it->data, &ret->state, &ret->key);
    }
    return ret;
}

void tree_assimilate(KeyBindingTree *node)
{
    KeyBindingTree *a, *b, *tmp, *last;

    if (keyboard_firstnode == nullptr) {
        /* there are no nodes at this level yet */
        keyboard_firstnode = node;
    } else {
        a = keyboard_firstnode;
        last = a;
        b = node;
        while (a) {
            last = a;
            /* check b->key != 0 for key bindings that didn't get translated */
            if (!(a->state == b->state && a->key == b->key && b->key != 0)) {
                a = a->next_sibling;
            } else {
                tmp = b;
                b = b->first_child;
                g_list_free_full(tmp->keylist, g_free);
                g_free(tmp);
                a = a->first_child;
            }
        }
        /* check b->key != 0, and save key bindings that didn't get translated
           as siblings here */
        if (!(last->state == b->state && last->key == b->key && b->key != 0)) {
            last->next_sibling = b;
            b->parent = last->parent;
        } else {
            last->first_child = b->first_child;
            last->first_child->parent = last;
            g_list_free_full(b->keylist, g_free);
            g_free(b);
        }
    }
}

KeyBindingTree *tree_find(KeyBindingTree *search, bool *conflict)
{
    KeyBindingTree *a, *b;

    *conflict = false;

    a = keyboard_firstnode;
    b = search;
    while (a && b) {
        /* check b->key != 0 for key bindings that didn't get translated, and
           don't make them conflict with anything else so that they can all
           live together in peace and harmony */
        if (!(a->state == b->state && a->key == b->key && b->key != 0)) {
            a = a->next_sibling;
        } else {
            if ((a->first_child == nullptr) == (b->first_child == nullptr)) {
                if (a->first_child == nullptr) {
                    /* found it! (return the actual node, not the search's) */
                    return a;
                }
            } else {
                *conflict = true;
                return nullptr; /* the chain status' don't match (conflict!) */
            }
            b = b->first_child;
            a = a->first_child;
        }
    }
    return nullptr; /* it just isn't in here */
}

bool tree_chroot(KeyBindingTree *tree, GList *keylist)
{
    guint key, state;
    translate_key(keylist->data, &state, &key);
    while (tree != nullptr && !(tree->state == state && tree->key == key))
        tree = tree->next_sibling;
    if (tree != nullptr) {
        if (keylist->next == nullptr) {
            tree->chroot = true;
            return true;
        } else
            return tree_chroot(tree->first_child, keylist->next);
    }
    return false;
}
