/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   debug.c for the Openbox window manager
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

#include "debug.h"
#include "prompt.h"
#include "openbox.h"
#include "obt/paths.h"

#include <glib.h>
#include <glib/gi18n.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static bool  enabled_types[OB_DEBUG_TYPE_NUM] = {};
static FILE *log_file = nullptr;
static GList *prompt_queue = nullptr;
static bool  allow_prompts = true;

static const gchar *const debug_domains[] = {
    [OB_DEBUG_NORMAL]   = "Openbox",
    [OB_DEBUG_FOCUS]    = "Openbox-Focus",
    [OB_DEBUG_APP_BUGS] = "Openbox-AppBugs",
    [OB_DEBUG_SM]       = "Openbox-Session",
};
static_assert(G_N_ELEMENTS(debug_domains) == OB_DEBUG_TYPE_NUM);

static bool is_openbox_domain(const gchar *domain)
{
    if (!domain)
        return false;
    return g_str_equal(domain, "ObRender") ||
           g_str_equal(domain, "Obt") ||
           g_str_equal(domain, "Openbox") ||
           g_str_has_prefix(domain, "Openbox-");
}

static GLogWriterOutput ob_log_writer(GLogLevelFlags log_level,
                                      const GLogField *fields,
                                      gsize n_fields,
                                      gpointer user_data)
{
    const gchar *domain = nullptr;
    const gchar *message = nullptr;

    for (gsize i = 0; i < n_fields; i++) {
        if (g_str_equal(fields[i].key, "GLIB_DOMAIN"))
            domain = fields[i].value;
        else if (g_str_equal(fields[i].key, "MESSAGE"))
            message = fields[i].value;
    }

    if (!is_openbox_domain(domain))
        return g_log_writer_default(log_level, fields, n_fields, user_data);

    if (g_str_equal(domain, "Openbox") &&
        !(log_level & G_LOG_LEVEL_DEBUG) &&
        ob_state() == OB_STATE_RUNNING &&
        allow_prompts &&
        message != nullptr) {
        prompt_queue = g_list_prepend(prompt_queue, g_strdup(message));
        return G_LOG_WRITER_HANDLED;
    }

    FILE *out = (log_level & (G_LOG_LEVEL_WARNING | G_LOG_LEVEL_CRITICAL |
                              G_LOG_LEVEL_ERROR))
                    ? stderr
                    : stdout;
    g_autofree gchar *formatted =
        g_log_writer_format_fields(log_level, fields, n_fields, false);

    fprintf(out, "%s\n", formatted);
    fflush(out);
    if (log_file) {
        fprintf(log_file, "%s\n", formatted);
        fflush(log_file);
    }

    return G_LOG_WRITER_HANDLED;
}

void ob_debug_startup(void)
{
    g_autoptr(ObtPaths) p = obt_paths_new();
    g_autofree gchar *dir = g_build_filename(obt_paths_cache_home(p),
                                             "openbox", nullptr);

    g_log_set_writer_func(ob_log_writer, nullptr, nullptr);

    /* log messages to a log file!  fancy, no? */
    if (!obt_paths_mkdir_path(dir, 0777))
        g_message(_("Unable to make directory '%s': %s"),
                  dir, g_strerror(errno));
    else {
        g_autofree gchar *name = g_build_filename(obt_paths_cache_home(p),
                                                  "openbox", "openbox.log",
                                                  nullptr);
        /* unlink it before opening to remove competition */
        unlink(name);
        log_file = fopen(name, "w");
    }
}

void ob_debug_shutdown(void)
{
    g_list_free_full(g_steal_pointer(&prompt_queue), g_free);

    if (log_file) {
        fclose(log_file);
        log_file = nullptr;
    }
}

void ob_debug_enable(ObDebugType type, bool enable)
{
    g_assert(type < OB_DEBUG_TYPE_NUM);
    enabled_types[type] = enable;
}

void ob_debug(const gchar *a, ...)
{
    va_list vl;

    if (!enabled_types[OB_DEBUG_NORMAL])
        return;

    va_start(vl, a);
    g_logv(debug_domains[OB_DEBUG_NORMAL], G_LOG_LEVEL_DEBUG, a, vl);
    va_end(vl);
}

void ob_debug_type(ObDebugType type, const gchar *a, ...)
{
    va_list vl;

    g_assert(type < OB_DEBUG_TYPE_NUM);
    if (!enabled_types[type])
        return;

    va_start(vl, a);
    g_logv(debug_domains[type], G_LOG_LEVEL_DEBUG, a, vl);
    va_end(vl);
}

void ob_debug_show_prompts(void)
{
    if (prompt_queue) {
        allow_prompts = false; /* avoid recursive prompts */
        while (prompt_queue) {
            prompt_show_message(prompt_queue->data, "Openbox", _("Close"));
            g_free(prompt_queue->data);
            prompt_queue = g_list_delete_link(prompt_queue, prompt_queue);
        }
        allow_prompts = true;
    }
}
