/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   borderchange.c for the Openbox window manager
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

#include <stdio.h>
#include <unistd.h>
#include <X11/Xlib.h>

/*
 *  What is tested:
 *    Dynamic X11 client border width changes via XSetWindowBorderWidth
 *    (10 -> 0 -> 50) while managed.
 *
 *  What to expect:
 *    A 200x200 white window maps with a 10px border, changes its border width
 *    to 0 after 2 seconds, changes it to 50 after another 2 seconds, and exits.
 *    Openbox should keep the window framed cleanly without shifting or
 *    corrupting its geometry.
 *
 *  Required:
 *    None.
 */
int main () {
  Display   *display;
  Window     win;
  XEvent     report;
  XEvent     msg;
  int        x=10,y=10,h=200,w=200;

  display = XOpenDisplay(NULL);

  if (display == NULL) {
    fprintf(stderr, "couldn't connect to X server :0\n");
    return 0;
  }

  win = XCreateWindow(display, RootWindow(display, 0),
		      x, y, w, h, 10, CopyFromParent, CopyFromParent,
		      CopyFromParent, 0, NULL);

  XSetWindowBackground(display,win,WhitePixel(display,0));
  XSelectInput(display, win, ExposureMask | StructureNotifyMask);

  XMapWindow(display, win);
  XFlush(display);

  while (XPending(display)) {
    XNextEvent(display, &report);
    switch (report.type) {
    case Expose:
      printf("exposed\n");
      break;
    case ConfigureNotify:
      x = report.xconfigure.x;
      y = report.xconfigure.y;
      w = report.xconfigure.width;
      h = report.xconfigure.height;
      printf("confignotify %i,%i-%ix%i\n",x,y,w,h);
      break;
    }
  }
  sleep(2);

  printf("setting border to 0\n");
  XSetWindowBorderWidth(display, win, 0);
  XFlush(display);

  while (XPending(display)) {
    XNextEvent(display, &report);
    switch (report.type) {
    case Expose:
      printf("exposed\n");
      break;
    case ConfigureNotify:
      x = report.xconfigure.x;
      y = report.xconfigure.y;
      w = report.xconfigure.width;
      h = report.xconfigure.height;
      printf("confignotify %i,%i-%ix%i\n",x,y,w,h);
      break;
    }
  }
  sleep(2);

  printf("setting border to 50\n");
  XSetWindowBorderWidth(display, win, 50);
  XFlush(display);

  while (XPending(display)) {
    XNextEvent(display, &report);
    switch (report.type) {
    case Expose:
      printf("exposed\n");
      break;
    case ConfigureNotify:
      x = report.xconfigure.x;
      y = report.xconfigure.y;
      w = report.xconfigure.width;
      h = report.xconfigure.height;
      printf("confignotify %i,%i-%ix%i\n",x,y,w,h);
      break;
    }

  }

  return 0;
}
