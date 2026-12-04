/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   obt/xml.c for the Openbox window manager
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

#include "obt/xml.h"
#include "obt/paths.h"

#include <libxml/xinclude.h>
#include <libxml/xmlsave.h>
#include <glib.h>

#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

struct Callback {
    gchar *tag;
    ObtXmlCallback func;
    gpointer data;
};

struct _ObtXmlInst {
    ObtPaths *xdg_paths;
    GHashTable *callbacks;
    xmlDocPtr doc;
    xmlNodePtr root;
    gchar *path;
    gchar *last_error_file;
    gint last_error_line;
    gchar *last_error_message;
};

static void obt_xml_save_last_error(ObtXmlInst* inst);

static void destfunc(struct Callback *c)
{
    g_free(c->tag);
    g_free(c);
}

static void obt_xml_instance_free(ObtXmlInst *i)
{
    obt_xml_close(i);
    obt_paths_unref(i->xdg_paths);
    g_hash_table_destroy(i->callbacks);
    g_free(i->last_error_file);
    g_free(i->last_error_message);
}

ObtXmlInst* obt_xml_instance_new()
{
    ObtXmlInst *i = g_rc_box_new0(ObtXmlInst);
    i->xdg_paths = obt_paths_new();
    i->callbacks = g_hash_table_new_full(g_str_hash, g_str_equal, nullptr,
                                         (GDestroyNotify)destfunc);
    i->last_error_line = -1;
    return i;
}

void obt_xml_instance_ref(ObtXmlInst *i)
{
    g_return_if_fail(i != nullptr);
    g_rc_box_acquire(i);
}

void obt_xml_instance_unref(ObtXmlInst *i)
{
    if (i)
        g_rc_box_release_full(i, (GDestroyNotify)obt_xml_instance_free);
}

xmlDocPtr obt_xml_doc(ObtXmlInst *i)
{
    g_assert(i->doc); /* a doc is open? */
    return i->doc;
}

xmlNodePtr obt_xml_root(ObtXmlInst *i)
{
    g_assert(i->doc); /* a doc is open? */
    return i->root;
}

void obt_xml_register(ObtXmlInst *i, const gchar *tag,
                      ObtXmlCallback func, gpointer data)
{
    struct Callback *c;

    if (g_hash_table_lookup(i->callbacks, tag)) {
        g_error("Tag '%s' already registered", tag);
        return;
    }

    c = g_new(struct Callback, 1);
    c->tag = g_strdup(tag);
    c->func = func;
    c->data = data;
    g_hash_table_insert(i->callbacks, c->tag, c);
}

void obt_xml_unregister(ObtXmlInst *i, const gchar *tag)
{
    g_hash_table_remove(i->callbacks, tag);
}

static bool load_file(ObtXmlInst *i,
                          const gchar *domain,
                          const gchar *filename,
                          const gchar *root_node,
                          GSList *paths)
{
    GSList *it;
    bool r = false;

    g_assert(i->doc == nullptr); /* another doc isn't open already? */

    xmlResetLastError();

    for (it = paths; !r && it; it = g_slist_next(it)) {
        gchar *path;
        struct stat s;

        if (!domain && !filename) /* given a full path to the file */
            path = g_strdup(it->data);
        else
            path = g_build_filename(it->data, domain, filename, nullptr);

        if (stat(path, &s) >= 0) {
            /* XML_PARSE_BLANKS is needed apparently, or the tree can end up
               with extra nodes in it. */
            i->doc = xmlReadFile(path, nullptr, (XML_PARSE_NOBLANKS |
                                              XML_PARSE_RECOVER));
            if (i->doc) {
                xmlXIncludeProcessFlags(i->doc, (XML_PARSE_NOBLANKS |
                                                 XML_PARSE_RECOVER));
                i->root = xmlDocGetRootElement(i->doc);
                if (!i->root) {
                    xmlFreeDoc(i->doc);
                    i->doc = nullptr;
                    g_message("%s is an empty XML document", path);
                }
                else if (xmlStrcmp(i->root->name,
                                   (const xmlChar*)root_node)) {
                    xmlFreeDoc(i->doc);
                    i->doc = nullptr;
                    i->root = nullptr;
                    g_message("XML document %s is of wrong type. Root "
                              "node is not '%s'", path, root_node);
                }
                else {
                    i->path = g_strdup(path);
                    r = true; /* ok! */
                }
            }
        }

        g_free(path);
    }

    obt_xml_save_last_error(i);

    return r;
}

bool obt_xml_load_file(ObtXmlInst *i,
                           const gchar *path,
                           const gchar *root_node)
{
    GSList *paths;
    bool r;

    paths = g_slist_append(nullptr, g_strdup(path));

    r = load_file(i, nullptr, nullptr, root_node, paths);

    g_slist_free_full(paths, g_free);
    return r;
}

bool obt_xml_load_config_file(ObtXmlInst *i,
                                  const gchar *domain,
                                  const gchar *filename,
                                  const gchar *root_node)
{
    GSList *it, *paths = nullptr;
    bool r;

    for (it = obt_paths_config_dirs(i->xdg_paths); it; it = g_slist_next(it))
        paths = g_slist_append(paths, g_strdup(it->data));

    r = load_file(i, domain, filename, root_node, paths);

    g_slist_free_full(paths, g_free);
    return r;
}

bool obt_xml_load_data_file(ObtXmlInst *i,
                                const gchar *domain,
                                const gchar *filename,
                                const gchar *root_node)
{
    GSList *it, *paths = nullptr;
    bool r;

    for (it = obt_paths_data_dirs(i->xdg_paths); it; it = g_slist_next(it))
        paths = g_slist_append(paths, g_strdup(it->data));

    r = load_file(i, domain, filename, root_node, paths);

    g_slist_free_full(paths, g_free);
    return r;
}

bool obt_xml_load_theme_file(ObtXmlInst *i,
                                 const gchar *theme,
                                 const gchar *domain,
                                 const gchar *filename,
                                 const gchar *root_node)
{
    GSList *it, *paths = nullptr;
    bool r;

    /* use ~/.themes for backwards compatibility */
    paths = g_slist_append
        (paths, g_build_filename(g_get_home_dir(), ".themes", theme, nullptr));

    for (it = obt_paths_data_dirs(i->xdg_paths); it; it = g_slist_next(it))
        paths = g_slist_append
            (paths, g_build_filename(it->data, "themes", theme, nullptr));

    r = load_file(i, domain, filename, root_node, paths);

    g_slist_free_full(paths, g_free);
    return r;
}


bool obt_xml_load_mem(ObtXmlInst *i,
                          gconstpointer data, guint len, const gchar *root_node)
{
    bool r = false;

    g_assert(i->doc == nullptr); /* another doc isn't open already? */

    xmlResetLastError();

    i->doc = xmlReadMemory(data, (int)len, "<memory>", nullptr,
                           XML_PARSE_NOBLANKS | XML_PARSE_RECOVER);
    if (i->doc) {
        i->root = xmlDocGetRootElement(i->doc);
        if (!i->root) {
            xmlFreeDoc(i->doc);
            i->doc = nullptr;
            g_message("Given memory is an empty document");
        }
        else if (xmlStrcmp(i->root->name, (const xmlChar*)root_node)) {
            xmlFreeDoc(i->doc);
            i->doc = nullptr;
            i->root = nullptr;
            g_message("XML Document in given memory is of wrong "
                      "type. Root node is not '%s'", root_node);
        }
        else
            r = true; /* ok ! */
    }

    obt_xml_save_last_error(i);

    return r;
}

static void obt_xml_save_last_error(ObtXmlInst* inst)
{
    const xmlError* error = xmlGetLastError();

    g_clear_pointer(&inst->last_error_file, g_free);
    g_clear_pointer(&inst->last_error_message, g_free);
    inst->last_error_line = -1;

    if (error) {
        inst->last_error_file = g_strdup(error->file);
        inst->last_error_line = error->line;
        inst->last_error_message = g_strdup(error->message);
        xmlResetLastError();
    }
}

bool obt_xml_last_error(ObtXmlInst *inst)
{
    return inst->last_error_file &&
        inst->last_error_line >= 0 &&
        inst->last_error_message;
}

const gchar* obt_xml_last_error_file(ObtXmlInst *inst)
{
    if (!obt_xml_last_error(inst))
        return nullptr;
    return inst->last_error_file;
}

gint obt_xml_last_error_line(ObtXmlInst *inst)
{
    if (!obt_xml_last_error(inst))
        return -1;
    return inst->last_error_line;
}

const gchar* obt_xml_last_error_message(ObtXmlInst *inst)
{
    if (!obt_xml_last_error(inst))
        return nullptr;
    return inst->last_error_message;
}

bool obt_xml_save_file(ObtXmlInst *inst,
                           const gchar *path,
                           bool pretty)
{
    xmlSaveCtxtPtr ctxt =
        xmlSaveToFilename(path, nullptr, pretty ? XML_SAVE_FORMAT : 0);
    if (!ctxt)
        return false;
    bool ok = xmlSaveDoc(ctxt, inst->doc) != -1;
    if (xmlSaveClose(ctxt) == -1)
        ok = false;
    return ok;
}

void obt_xml_close(ObtXmlInst *i)
{
    if (i && i->doc) {
        xmlFreeDoc(i->doc);
        g_free(i->path);
        i->doc = nullptr;
        i->root = nullptr;
        i->path = nullptr;
    }
}

void obt_xml_tree(ObtXmlInst *i, xmlNodePtr node)
{
    g_assert(i->doc); /* a doc is open? */

    while (node) {
        if (node->name) {
            struct Callback *c = g_hash_table_lookup(i->callbacks, node->name);
            if (c) c->func(node, c->data);
        }
        node = node->next;
    }
}

void obt_xml_tree_from_root(ObtXmlInst *i)
{
    obt_xml_tree(i, i->root->children);
}

gchar *obt_xml_node_string_unstripped(xmlNodePtr node)
{
    xmlChar *c = xmlNodeGetContent(node);
    gchar *s;
    s = g_strdup(c ? (gchar*)c : "");
    xmlFree(c);
    return s;
}

gchar *obt_xml_node_string(xmlNodePtr node)
{
    gchar* result = obt_xml_node_string_unstripped(node);
    g_strstrip(result); /* strip leading/trailing whitespace */
    return result;
}

gint obt_xml_node_int(xmlNodePtr node)
{
    xmlChar *c = xmlNodeGetContent(node);
    gint i;
    if (c) g_strstrip((char*)c); /* strip leading/trailing whitespace */
    i = c ? atoi((gchar*)c) : 0;
    xmlFree(c);
    return i;
}

bool obt_xml_node_bool(xmlNodePtr node)
{
    xmlChar *c = xmlNodeGetContent(node);
    bool b = false;
    if (c) g_strstrip((char*)c); /* strip leading/trailing whitespace */
    if (c && !xmlStrcasecmp(c, (const xmlChar*) "true"))
        b = true;
    else if (c && !xmlStrcasecmp(c, (const xmlChar*) "yes"))
        b = true;
    else if (c && !xmlStrcasecmp(c, (const xmlChar*) "on"))
        b = true;
    xmlFree(c);
    return b;
}

bool obt_xml_node_contains(xmlNodePtr node, const gchar *val)
{
    xmlChar *c = xmlNodeGetContent(node);
    bool r;
    if (c) g_strstrip((char*)c); /* strip leading/trailing whitespace */
    r = !xmlStrcasecmp(c, (const xmlChar*) val);
    xmlFree(c);
    return r;
}

xmlNodePtr obt_xml_find_node(xmlNodePtr node, const gchar *tag)
{
    while (node) {
        if (!xmlStrcmp(node->name, (const xmlChar*) tag))
            return node;
        node = node->next;
    }
    return nullptr;
}

bool obt_xml_attr_bool(xmlNodePtr node, const gchar *name,
                           bool *value)
{
    xmlChar *c = xmlGetProp(node, (const xmlChar*) name);
    bool r = false;
    if (c) {
        g_strstrip((char*)c); /* strip leading/trailing whitespace */
        if (!xmlStrcasecmp(c, (const xmlChar*) "true"))
            *value = true, r = true;
        else if (!xmlStrcasecmp(c, (const xmlChar*) "yes"))
            *value = true, r = true;
        else if (!xmlStrcasecmp(c, (const xmlChar*) "on"))
            *value = true, r = true;
        else if (!xmlStrcasecmp(c, (const xmlChar*) "false"))
            *value = false, r = true;
        else if (!xmlStrcasecmp(c, (const xmlChar*) "no"))
            *value = false, r = true;
        else if (!xmlStrcasecmp(c, (const xmlChar*) "off"))
            *value = false, r = true;
    }
    xmlFree(c);
    return r;
}

bool obt_xml_attr_int(xmlNodePtr node, const gchar *name, gint *value)
{
    xmlChar *c = xmlGetProp(node, (const xmlChar*) name);
    bool r = false;
    if (c) {
        g_strstrip((char*)c); /* strip leading/trailing whitespace */
        *value = atoi((gchar*)c);
        r = true;
    }
    xmlFree(c);
    return r;
}

bool obt_xml_attr_string_unstripped(xmlNodePtr node, const gchar *name,
                                        gchar **value)
{
    xmlChar *c = xmlGetProp(node, (const xmlChar*) name);
    bool r = false;
    if (c) {
        *value = g_strdup((gchar*)c);
        r = true;
    }
    xmlFree(c);
    return r;
}

bool obt_xml_attr_string(xmlNodePtr node, const gchar *name,
                             gchar **value)
{
    bool result = obt_xml_attr_string_unstripped(node, name, value);
    if (result)
        g_strstrip(*value); /* strip leading/trailing whitespace */
    return result;
}

bool obt_xml_attr_contains(xmlNodePtr node, const gchar *name,
                               const gchar *val)
{
    xmlChar *c = xmlGetProp(node, (const xmlChar*) name);
    bool r = false;
    if (c) {
        g_strstrip((char*)c); /* strip leading/trailing whitespace */
        r = !xmlStrcasecmp(c, (const xmlChar*) val);
    }
    xmlFree(c);
    return r;
}
