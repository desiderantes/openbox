/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   openbox-xdg-autostart.c for the Openbox window manager
   Copyright (c) 2008        Dana Jansens

   Runs applications according to the XDG Autostart Specification:
   https://specifications.freedesktop.org/autostart-spec/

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

#include <glib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define ME "openbox-xdg-autostart"
#define VERSION "2.0"
#define GROUP G_KEY_FILE_DESKTOP_GROUP

typedef struct {
    gchar *path;
    gchar *name;
    gchar *exec_cmd;
    gchar *try_exec;
    gchar *work_path;
    gchar **only_show_in;
    gchar **not_show_in;
    bool hidden;
} AutostartEntry;

static void autostart_entry_free(AutostartEntry *e)
{
    if (!e)
        return;
    g_free(e->path);
    g_free(e->name);
    g_free(e->exec_cmd);
    g_free(e->try_exec);
    g_free(e->work_path);
    g_strfreev(e->only_show_in);
    g_strfreev(e->not_show_in);
    g_free(e);
}

static AutostartEntry *autostart_entry_load(const gchar *path)
{
    g_autoptr(GKeyFile) kf = g_key_file_new();
    g_autoptr(GError) err = nullptr;

    if (!g_key_file_load_from_file(kf, path, G_KEY_FILE_NONE, &err) ||
        !g_key_file_has_group(kf, GROUP))
    {
        g_print("Invalid .desktop file: %s\n", path);
        return nullptr;
    }

    AutostartEntry *e = g_new0(AutostartEntry, 1);
    e->path = g_strdup(path);
    e->name = g_key_file_get_locale_string(kf, GROUP, G_KEY_FILE_DESKTOP_KEY_NAME,
                                           nullptr, nullptr);
    if (!e->name)
        e->name = g_strdup("");
    e->exec_cmd = g_key_file_get_string(kf, GROUP, G_KEY_FILE_DESKTOP_KEY_EXEC,
                                        nullptr);
    e->try_exec = g_key_file_get_string(kf, GROUP, G_KEY_FILE_DESKTOP_KEY_TRY_EXEC,
                                        nullptr);
    e->work_path = g_key_file_get_string(kf, GROUP, G_KEY_FILE_DESKTOP_KEY_PATH,
                                         nullptr);
    e->only_show_in = g_key_file_get_string_list(
        kf, GROUP, G_KEY_FILE_DESKTOP_KEY_ONLY_SHOW_IN, nullptr, nullptr);
    e->not_show_in = g_key_file_get_string_list(
        kf, GROUP, G_KEY_FILE_DESKTOP_KEY_NOT_SHOW_IN, nullptr, nullptr);
    e->hidden = g_key_file_get_boolean(kf, GROUP, G_KEY_FILE_DESKTOP_KEY_HIDDEN,
                                       nullptr);
    return e;
}

static void print_alert(const gchar *msg, bool info)
{
    g_print("\t%c %s\n", info ? ' ' : '*', msg);
}

static bool strv_contains(const gchar *const *list, const gchar *needle)
{
    if (!list)
        return false;
    for (gsize i = 0; list[i] != nullptr; ++i) {
        if (g_strcmp0(list[i], needle) == 0)
            return true;
    }
    return false;
}

static bool try_exec_ok(const gchar *try_exec)
{
    if (!try_exec || !*try_exec)
        return true;
    if (g_path_is_absolute(try_exec))
        return access(try_exec, X_OK) == 0;
    g_autofree gchar *found = g_find_program_in_path(try_exec);
    return found != nullptr;
}

static bool show_in_environment(const AutostartEntry *e,
                                const gchar *const *envs,
                                bool verbose)
{
    bool has_only = (e->only_show_in != nullptr && e->only_show_in[0] != nullptr);
    bool default_show = !has_only;
    bool noshow = false;
    bool force = false;

    if (e->only_show_in) {
        for (gsize i = 0; e->only_show_in[i] != nullptr; ++i) {
            if (strv_contains(envs, e->only_show_in[i]))
                force = true;
        }
    }
    if (e->not_show_in) {
        for (gsize i = 0; e->not_show_in[i] != nullptr; ++i) {
            if (strv_contains(envs, e->not_show_in[i]))
                noshow = true;
        }
    }

    if (verbose) {
        if (!default_show && !force) {
            g_autofree gchar *joined = g_strjoinv(", ", e->only_show_in);
            g_autofree gchar *msg =
                g_strdup_printf("Excluded by: OnlyShowIn (%s)", joined);
            print_alert(msg, false);
        }
        if (default_show && noshow && !force) {
            g_autofree gchar *joined = g_strjoinv(", ", e->not_show_in);
            g_autofree gchar *msg =
                g_strdup_printf("Excluded by: NotShowIn (%s)", joined);
            print_alert(msg, false);
        }
    }

    return (default_show && !noshow) || force;
}

static bool should_run(const AutostartEntry *e,
                       const gchar *const *envs,
                       bool verbose)
{
    if (!e->exec_cmd || !*e->exec_cmd) {
        if (verbose)
            print_alert("Excluded by: Missing Exec field", false);
        return false;
    }
    if (e->hidden) {
        if (verbose)
            print_alert("Excluded by: Hidden", false);
        return false;
    }
    if (e->try_exec && *e->try_exec && !try_exec_ok(e->try_exec)) {
        if (verbose) {
            g_autofree gchar *msg =
                g_strdup_printf("Excluded by: TryExec (%s)", e->try_exec);
            print_alert(msg, false);
        }
        return false;
    }
    if (!show_in_environment(e, envs, verbose))
        return false;
    return true;
}

static void display_entry(const AutostartEntry *e, const gchar *const *envs)
{
    g_print("[%c] %s\n", should_run(e, envs, false) ? '*' : ' ', e->name);
    g_autofree gchar *file_msg = g_strdup_printf("File: %s", e->path);
    print_alert(file_msg, true);
    if (e->exec_cmd && *e->exec_cmd) {
        g_autofree gchar *exec_msg = g_strdup_printf("Executes: %s", e->exec_cmd);
        print_alert(exec_msg, true);
    }
    should_run(e, envs, true);
    g_print("\n");
}

static void run_entry(const AutostartEntry *e, const gchar *const *envs)
{
    if (!should_run(e, envs, false))
        return;

    g_autofree gchar *sh_cmd = g_strdup_printf("exec %s", e->exec_cmd);
    gchar *argv[] = { "/bin/sh", "-c", sh_cmd, nullptr };
    const gchar *workdir = (e->work_path && *e->work_path) ? e->work_path : nullptr;
    g_autoptr(GError) err = nullptr;

    if (!g_spawn_async(workdir, argv, nullptr,
                       G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD,
                       nullptr, nullptr, nullptr, &err))
    {
        g_printerr("%s: failed to launch %s: %s\n", ME, e->path, err->message);
    }
}

static void scan_dir(const gchar *config_dir,
                     GHashTable *seen,
                     GPtrArray *entries)
{
    g_autofree gchar *autodir = g_build_filename(config_dir, "autostart", nullptr);
    g_autoptr(GDir) dir = g_dir_open(autodir, 0, nullptr);
    if (!dir)
        return;

    g_autoptr(GPtrArray) names = g_ptr_array_new_with_free_func(g_free);
    const gchar *fname;
    while ((fname = g_dir_read_name(dir)) != nullptr) {
        if (g_str_has_suffix(fname, ".desktop"))
            g_ptr_array_add(names, g_strdup(fname));
    }
    g_ptr_array_sort(names, (GCompareFunc)g_strcmp0);

    for (guint i = 0; i < names->len; ++i) {
        const gchar *name = g_ptr_array_index(names, i);
        if (g_hash_table_contains(seen, name))
            continue;
        g_autofree gchar *full = g_build_filename(autodir, name, nullptr);
        AutostartEntry *entry = autostart_entry_load(full);
        if (entry) {
            g_hash_table_add(seen, g_strdup(name));
            g_ptr_array_add(entries, entry);
        }
    }
}

static void show_help(void)
{
    g_print(
        "Usage: %s [OPTION]... [ENVIRONMENT]...\n"
        "\n"
        "This tool will run xdg autostart .desktop files\n"
        "\n"
        "OPTIONS\n"
        "  --list        Show a list of the files which would be run\n"
        "                Files which would be run are marked with an asterisk\n"
        "                symbol [*].  For files which would not be run,\n"
        "                information is given for why they are excluded\n"
        "  --help        Show this help and exit\n"
        "  --version     Show version and copyright information\n"
        "\n"
        "ENVIRONMENT specifies a list of environments for which to run autostart\n"
        "applications.  If none are specified, only applications which do not\n"
        "limit themselves to certain environments will be run.\n"
        "\n"
        "ENVIRONMENT can be one or more of:\n"
        "  GNOME         Gnome Desktop\n"
        "  KDE           KDE Desktop\n"
        "  ROX           ROX Desktop\n"
        "  XFCE          XFCE Desktop\n"
        "  Old           Legacy systems\n"
        "\n",
        ME);
}

static void show_version(void)
{
    g_print("%s %s\n", ME, VERSION);
    g_print("Copyright (c) 2008        Dana Jansens\n\n");
}

int main(int argc, char **argv)
{
    bool list = false;
    g_autoptr(GPtrArray) env_arr = g_ptr_array_new();

    for (int i = 1; i < argc; ++i) {
        if (g_strcmp0(argv[i], "--help") == 0) {
            show_help();
            return 0;
        }
        if (g_strcmp0(argv[i], "--version") == 0) {
            show_version();
            return 0;
        }
        if (g_strcmp0(argv[i], "--list") == 0) {
            list = true;
            continue;
        }
        g_ptr_array_add(env_arr, argv[i]);
    }
    g_ptr_array_add(env_arr, nullptr);
    const gchar *const *envs = (const gchar *const *)env_arr->pdata;

    g_autoptr(GHashTable) seen =
        g_hash_table_new_full(g_str_hash, g_str_equal, g_free, nullptr);
    g_autoptr(GPtrArray) entries =
        g_ptr_array_new_with_free_func((GDestroyNotify)autostart_entry_free);

    scan_dir(g_get_user_config_dir(), seen, entries);
    const gchar *const *sysdirs = g_get_system_config_dirs();
    for (gsize i = 0; sysdirs && sysdirs[i] != nullptr; ++i)
        scan_dir(sysdirs[i], seen, entries);

    for (guint i = 0; i < entries->len; ++i) {
        const AutostartEntry *e = g_ptr_array_index(entries, i);
        if (list)
            display_entry(e, envs);
        else
            run_entry(e, envs);
    }

    return 0;
}
