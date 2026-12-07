/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   openbox/place_overlap_unittest.cfor the Openbox window manager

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

#include "openbox/geom.h"
#include "openbox/place_overlap.h"

#include <glib.h>

/* Global referenced by place_overlap.c */
bool config_place_center = false;

static void test_geom_macros(void)
{
    Rect a, b;
    RECT_SET(a, 10, 20, 100, 50);
    g_assert_cmpint(RECT_LEFT(a), ==, 10);
    g_assert_cmpint(RECT_TOP(a), ==, 20);
    g_assert_cmpint(RECT_RIGHT(a), ==, 109);
    g_assert_cmpint(RECT_BOTTOM(a), ==, 69);

    /* Overlapping rect */
    RECT_SET(b, 50, 40, 100, 50);
    g_assert_true(RECT_INTERSECTS_RECT(a, b));
    g_assert_false(RECT_CONTAINS_RECT(a, b));

    /* Adjacent non-overlapping rect (left edge == right+1) */
    RECT_SET(b, 110, 20, 50, 50);
    g_assert_false(RECT_INTERSECTS_RECT(a, b));

    /* Contained rect */
    RECT_SET(b, 20, 30, 10, 10);
    g_assert_true(RECT_CONTAINS_RECT(a, b));
    g_assert_true(RECT_CONTAINS(a, 10, 20));
    g_assert_true(RECT_CONTAINS(a, 109, 69));
    g_assert_false(RECT_CONTAINS(a, 110, 69));

    Strut s1, s2;
    STRUT_SET(s1, 15, 2, 30, 4);
    STRUT_SET(s2, 10, 20, 5, 40);
    STRUT_ADD(s1, s2);
    g_assert_cmpint(s1.left, ==, 15);
    g_assert_cmpint(s1.top, ==, 20);
    g_assert_cmpint(s1.right, ==, 30);
    g_assert_cmpint(s1.bottom, ==, 40);
}

static void test_empty_screen(void)
{
    const Rect mon = { 0, 0, 1000, 800 };
    const Size req = { 200, 100 };
    Point res = { -1, -1 };

    config_place_center = false;
    place_overlap_find_least_placement(nullptr, 0, &mon, &req, &res);
    g_assert_cmpint(res.x, ==, 0);
    g_assert_cmpint(res.y, ==, 0);

    config_place_center = true;
    place_overlap_find_least_placement(nullptr, 0, &mon, &req, &res);
    g_assert_cmpint(res.x, ==, 400);
    g_assert_cmpint(res.y, ==, 350);
}

static void test_avoids_obstacles(void)
{
    const Rect mon = { 0, 0, 1000, 800 };
    const Size req = { 300, 300 };
    /* Cover top-left, top-right, and bottom-left quadrants; only bottom-right is free */
    const Rect obstacles[] = {
        { 0, 0, 500, 400 },
        { 500, 0, 500, 400 },
        { 0, 400, 500, 400 },
    };
    Point res = { -1, -1 };

    config_place_center = false;
    place_overlap_find_least_placement(obstacles, G_N_ELEMENTS(obstacles),
                                       &mon, &req, &res);

    Rect placed = { res.x, res.y, req.width, req.height };
    g_assert_true(RECT_CONTAINS_RECT(mon, placed));
    for (gsize i = 0; i < G_N_ELEMENTS(obstacles); ++i)
        g_assert_false(RECT_INTERSECTS_RECT(placed, obstacles[i]));
}

static void test_secondary_monitor_offset(void)
{
    const Rect mon = { 1920, 100, 1280, 720 };
    const Size req = { 200, 200 };
    const Rect obstacles[] = {
        { 1920, 100, 640, 720 },
    };
    Point res = { 0, 0 };

    config_place_center = false;
    place_overlap_find_least_placement(obstacles, 1, &mon, &req, &res);

    Rect placed = { res.x, res.y, req.width, req.height };
    g_assert_true(RECT_CONTAINS_RECT(mon, placed));
    g_assert_false(RECT_INTERSECTS_RECT(placed, obstacles[0]));
}

static void test_oversized_and_full_screen(void)
{
    const Rect mon = { 0, 0, 600, 400 };
    const Rect full[] = {
        { 0, 0, 600, 400 },
    };
    const Size req = { 800, 600 };
    Point res = { -1, -1 };

    config_place_center = false;
    place_overlap_find_least_placement(full, 1, &mon, &req, &res);
    g_assert_cmpint(res.x, ==, 0);
    g_assert_cmpint(res.y, ==, 0);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, nullptr);

    g_test_add_func("/openbox/geom/macros", test_geom_macros);
    g_test_add_func("/openbox/place_overlap/empty-screen", test_empty_screen);
    g_test_add_func("/openbox/place_overlap/avoids-obstacles", test_avoids_obstacles);
    g_test_add_func("/openbox/place_overlap/secondary-monitor", test_secondary_monitor_offset);
    g_test_add_func("/openbox/place_overlap/oversized", test_oversized_and_full_screen);

    return g_test_run();
}
