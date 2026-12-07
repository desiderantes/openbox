/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   data/autostart/xdg_autostart_unittest.cfor the Openbox window manager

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

#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

static void write_desktop(const gchar *dir, const gchar *name, const gchar *body)
{
    g_autofree gchar *path = g_build_filename(dir, name, nullptr);
    g_autoptr(GError) err = nullptr;
    g_assert_true(g_file_set_contents(path, body, -1, &err));
}

static gchar *run_autostart(const gchar *cfg_home, const gchar *cfg_dirs,
                            const gchar *const *extra_args, gint *exit_status)
{
    g_auto(GStrv) envp = g_get_environ();
    envp = g_environ_setenv(envp, "XDG_CONFIG_HOME", cfg_home, TRUE);
    envp = g_environ_setenv(envp, "XDG_CONFIG_DIRS", cfg_dirs, TRUE);

    const gchar *bin = g_getenv("AUTOSTART_BIN");
    g_assert_nonnull(bin);

    g_autoptr(GPtrArray) argv = g_ptr_array_new();
    g_ptr_array_add(argv, (gpointer)bin);
    for (gsize i = 0; extra_args && extra_args[i] != nullptr; ++i)
        g_ptr_array_add(argv, (gpointer)extra_args[i]);
    g_ptr_array_add(argv, nullptr);

    gchar *out = nullptr;
    g_autofree gchar *err_out = nullptr;
    g_autoptr(GError) err = nullptr;
    gint status = 0;

    g_assert_true(g_spawn_sync(nullptr, (gchar **)argv->pdata, envp,
                               G_SPAWN_DEFAULT, nullptr, nullptr,
                               &out, &err_out, &status, &err));
    g_assert_no_error(err);
    if (exit_status)
        *exit_status = status;
    return out;
}

static void rm_tree(const gchar *path)
{
    g_autoptr(GDir) dir = g_dir_open(path, 0, nullptr);
    if (dir) {
        const gchar *name;
        while ((name = g_dir_read_name(dir)) != nullptr) {
            g_autofree gchar *child = g_build_filename(path, name, nullptr);
            if (g_file_test(child, G_FILE_TEST_IS_DIR))
                rm_tree(child);
            else
                g_unlink(child);
        }
        g_rmdir(path);
    }
}

static void test_help_and_version(void)
{
    gint status = -1;
    const gchar *help_args[] = { "--help", nullptr };
    g_autofree gchar *help = run_autostart("/nonexistent", "/nonexistent",
                                           help_args, &status);
    g_assert_cmpint(status, ==, 0);
    g_assert_nonnull(strstr(help, "Usage: openbox-xdg-autostart"));

    const gchar *ver_args[] = { "--version", nullptr };
    g_autofree gchar *ver = run_autostart("/nonexistent", "/nonexistent",
                                          ver_args, &status);
    g_assert_cmpint(status, ==, 0);
    g_assert_nonnull(strstr(ver, "openbox-xdg-autostart"));
}

static void test_list_filtering_and_shadowing(void)
{
    g_autofree gchar *tmp = g_dir_make_tmp("ob-autostart-test-XXXXXX", nullptr);
    g_autofree gchar *user_cfg = g_build_filename(tmp, "user", nullptr);
    g_autofree gchar *sys_cfg = g_build_filename(tmp, "sys", nullptr);
    g_autofree gchar *user_auto = g_build_filename(user_cfg, "autostart", nullptr);
    g_autofree gchar *sys_auto = g_build_filename(sys_cfg, "autostart", nullptr);
    g_assert_cmpint(g_mkdir_with_parents(user_auto, 0700), ==, 0);
    g_assert_cmpint(g_mkdir_with_parents(sys_auto, 0700), ==, 0);

    /* System app enabled by default */
    write_desktop(sys_auto, "a-enabled.desktop",
                  "[Desktop Entry]\nName=EnabledApp\nExec=true\nTryExec=sh\n");

    /* System app shadowed by user Hidden=true */
    write_desktop(sys_auto, "b-shadowed.desktop",
                  "[Desktop Entry]\nName=ShadowedApp\nExec=true\n");
    write_desktop(user_auto, "b-shadowed.desktop",
                  "[Desktop Entry]\nName=ShadowedApp\nExec=true\nHidden=true\n");

    /* Missing TryExec binary */
    write_desktop(sys_auto, "c-tryexec.desktop",
                  "[Desktop Entry]\nName=MissingBin\nExec=true\nTryExec=/no/such/binary\n");

    /* OnlyShowIn=GNOME */
    write_desktop(sys_auto, "d-gnome.desktop",
                  "[Desktop Entry]\nName=GnomeOnly\nExec=true\nOnlyShowIn=GNOME;\n");

    /* NotShowIn=XFCE */
    write_desktop(sys_auto, "e-notxfce.desktop",
                  "[Desktop Entry]\nName=NotXfce\nExec=true\nNotShowIn=XFCE;\n");

    /* Invalid .desktop file should not abort */
    write_desktop(sys_auto, "z-invalid.desktop", "not valid ini content\n");

    gint status = -1;
    const gchar *list_default[] = { "--list", nullptr };
    g_autofree gchar *out1 = run_autostart(user_cfg, sys_cfg, list_default, &status);
    g_assert_cmpint(status, ==, 0);
    g_assert_nonnull(strstr(out1, "[*] EnabledApp"));
    g_assert_nonnull(strstr(out1, "[ ] ShadowedApp"));
    g_assert_nonnull(strstr(out1, "Excluded by: Hidden"));
    g_assert_nonnull(strstr(out1, "[ ] MissingBin"));
    g_assert_nonnull(strstr(out1, "Excluded by: TryExec (/no/such/binary)"));
    g_assert_nonnull(strstr(out1, "[ ] GnomeOnly"));
    g_assert_nonnull(strstr(out1, "Excluded by: OnlyShowIn (GNOME)"));
    g_assert_nonnull(strstr(out1, "[*] NotXfce"));

    /* With GNOME + XFCE passed: GnomeOnly runs, NotXfce is excluded */
    const gchar *list_envs[] = { "--list", "GNOME", "XFCE", nullptr };
    g_autofree gchar *out2 = run_autostart(user_cfg, sys_cfg, list_envs, &status);
    g_assert_cmpint(status, ==, 0);
    g_assert_nonnull(strstr(out2, "[*] GnomeOnly"));
    g_assert_nonnull(strstr(out2, "[ ] NotXfce"));
    g_assert_nonnull(strstr(out2, "Excluded by: NotShowIn (XFCE)"));

    rm_tree(tmp);
}

static void test_run_exec_and_path(void)
{
    g_autofree gchar *tmp = g_dir_make_tmp("ob-autostart-run-XXXXXX", nullptr);
    g_autofree gchar *user_cfg = g_build_filename(tmp, "user", nullptr);
    g_autofree gchar *sys_cfg = g_build_filename(tmp, "sys", nullptr);
    g_autofree gchar *user_auto = g_build_filename(user_cfg, "autostart", nullptr);
    g_autofree gchar *workdir = g_build_filename(tmp, "workdir", nullptr);
    g_autofree gchar *marker = g_build_filename(workdir, "ran.txt", nullptr);
    g_autofree gchar *blocked = g_build_filename(tmp, "blocked.txt", nullptr);

    g_assert_cmpint(g_mkdir_with_parents(user_auto, 0700), ==, 0);
    g_assert_cmpint(g_mkdir_with_parents(workdir, 0700), ==, 0);

    g_autofree gchar *run_desktop = g_strdup_printf(
        "[Desktop Entry]\nName=RunMe\nPath=%s\nExec=sh -c 'pwd > ran.txt'\n",
        workdir);
    write_desktop(user_auto, "runme.desktop", run_desktop);

    g_autofree gchar *hidden_desktop = g_strdup_printf(
        "[Desktop Entry]\nName=SkipMe\nHidden=true\nExec=touch %s\n",
        blocked);
    write_desktop(user_auto, "skipme.desktop", hidden_desktop);

    gint status = -1;
    g_autofree gchar *out = run_autostart(user_cfg, sys_cfg, nullptr, &status);
    g_assert_cmpint(status, ==, 0);
    (void)out;

    /* Child is spawned asynchronously; poll briefly for marker file */
    bool found = false;
    for (int i = 0; i < 40; ++i) {
        if (g_file_test(marker, G_FILE_TEST_EXISTS)) {
            found = true;
            break;
        }
        g_usleep(25 * 1000);
    }
    g_assert_true(found);

    g_autofree gchar *contents = nullptr;
    g_assert_true(g_file_get_contents(marker, &contents, nullptr, nullptr));
    g_strstrip(contents);
    g_assert_cmpstr(contents, ==, workdir);
    g_assert_false(g_file_test(blocked, G_FILE_TEST_EXISTS));

    rm_tree(tmp);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, nullptr);

    g_test_add_func("/autostart/help-and-version", test_help_and_version);
    g_test_add_func("/autostart/list-filtering-and-shadowing",
                    test_list_filtering_and_shadowing);
    g_test_add_func("/autostart/run-exec-and-path", test_run_exec_and_path);

    return g_test_run();
}
