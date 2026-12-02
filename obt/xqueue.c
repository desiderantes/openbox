/* -*- indent-tabs-mode: nil; tab-width: 4; c-basic-offset: 4; -*-

   obt/display.c for the Openbox window manager
   Copyright (c) 2007        Dana Jansens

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

#include "obt/xqueue.h"
#include "obt/display.h"
#include "obt/internal.h"

constexpr gulong MINSZ = 16;

static XEvent *q = nullptr;
static gulong qsz = 0;
static gulong qstart; /* the first event in the queue */
static gulong qend; /* the last event in the queue */
static gulong qnum = 0;

static inline void shrink() {
    if (qsz > MINSZ && qnum < qsz / 4) {
        const gulong newsz = qsz/2;
        gulong i;

        if (qnum == 0) {
            qstart = 0;
            qend = -1;
        }

        /* all in the shinking part, move it to pos 0 */
        else if (qstart >= newsz && qend >= newsz) {
            for (i = 0; i < qnum; ++i)
                q[i] = q[qstart+i];
            qstart = 0;
            qend = qnum - 1;
        }

        /* it wraps around to 0 right now, move the part between newsz and qsz
           to be before newsz */
        else if (qstart >= newsz) {
            const gulong n = qsz - qstart;
            for (i = 0; i < n; ++i)
                q[newsz-n+i] = q[qstart+i];
            qstart = newsz-n;
        }

        /* it needs to wrap around to 0, move the stuff after newsz to pos 0 */
        else if (qend >= newsz) {
            const gulong n = qend + 1 - newsz;
            for (i = 0; i < n; ++i)
                q[i] = q[newsz+i];
            qend = n - 1;
        }

        q = g_renew(XEvent, q, newsz);
        qsz = newsz;
    }
}

static inline void grow() {
    if (qnum == qsz) {
        const gulong newsz = qsz*2;
        gulong i;
 
        q = g_renew(XEvent, q, newsz);

        g_assert(qnum > 0);

        if (qend < qstart) { /* it wraps around to 0 right now */
            for (i = 0; i <= qend; ++i)
                q[qsz+i] = q[i];
            qend = qsz + qend;
        }

        qsz = newsz;
    }
}

/* Grab all pending X events */
static bool read_events(bool block)
{
    gint sth, n;

    n = XEventsQueued(obt_display, QueuedAfterFlush) > 0;
    sth = false;

    while ((block && !sth) || n > 0) {
        XEvent e;

        if (XNextEvent(obt_display, &e) != Success)
            return false;

        if (e.type == GenericEvent)
            XGetEventData(obt_display, &e.xcookie);

        grow(); /* make sure there is room */

        ++qnum;
        qend = (qend + 1) % qsz; /* move the end */
        q[qend] = e; /* stick the event at the end */

        --n;
        sth = true;
    }

    return sth; /* return if we read anything */
}

static void pop(const gulong p)
{
    /* remove the event */
    --qnum;
    if (qnum == 0) {
        qstart = 0;
        qend = -1;
    }
    else if (p == qstart)
        qstart = (qstart + 1) % qsz;
    else {
        gulong pi;

        /* is it cheaper to move the start or the end ? */
        if ((p >= qstart && p < qstart + qnum/2) ||
            (p < qstart && p < (qstart + qnum/2) % qsz))
        {
            /* move the start */
            pi = p;
            while (pi != qstart) {
                const gulong pi_next = (pi == 0 ? qsz-1 : pi-1);

                q[pi] = q[pi_next];
                pi = pi_next;
            }
            qstart = (qstart + 1) % qsz;
        }
        else {
            /* move the end */
            pi = p;
            while (pi != qend) {
                const gulong pi_next = (pi + 1) % qsz;

                q[pi] = q[pi_next];
                pi = pi_next;
            }
            qend = (qend == 0 ? qsz-1 : qend-1);
        }
    }

    shrink(); /* shrink the q if too little in it */
}

static GSource *x_source_handle = nullptr;

typedef struct _ObtXQueueCB {
    ObtXQueueFunc func;
    gpointer data;
} ObtXQueueCB;

static ObtXQueueCB *callbacks = nullptr;
static guint n_callbacks = 0;

void obt_xqueue_init()
{
    if (q != nullptr) return;
    qsz = MINSZ;
    q = g_new(XEvent, qsz);
    qstart = 0;
    qend = -1;
    qnum = 0;
}

void obt_xqueue_free_event(XEvent *e)
{
    if (e && e->type == GenericEvent && e->xcookie.data)
        XFreeEventData(obt_display, &e->xcookie);
}

void obt_xqueue_destroy()
{
    if (x_source_handle != nullptr) {
        g_source_destroy(x_source_handle);
        g_clear_pointer(&x_source_handle, g_source_unref);
    }
    if (q != nullptr) {
        for (gulong i = 0; i < qnum; ++i)
            obt_xqueue_free_event(&q[(qstart + i) % qsz]);
    }
    g_clear_pointer(&callbacks, g_free);
    n_callbacks = 0;
    g_clear_pointer(&q, g_free);
    qsz = 0;
    qnum = 0;
}

bool obt_xqueue_match_window(XEvent *e, gpointer data)
{
    const Window w = *(Window*)data;
    return e->xany.window == w;
}

bool obt_xqueue_match_type(XEvent *e, gpointer data)
{
    return e->type == GPOINTER_TO_INT(data);
}

bool obt_xqueue_match_window_type(XEvent *e, gpointer data)
{
    const ObtXQueueWindowType x = *(ObtXQueueWindowType*)data;
    return e->xany.window == x.window && e->type == x.type;
}

bool obt_xqueue_match_window_message(XEvent *e, gpointer data)
{
    const ObtXQueueWindowMessage x = *(ObtXQueueWindowMessage*)data;
    return e->xany.window == x.window && e->type == ClientMessage &&
        e->xclient.message_type == x.message;
}

bool obt_xqueue_peek(XEvent *event_return)
{
    g_return_val_if_fail(q != nullptr, false);
    g_return_val_if_fail(event_return != nullptr, false);

    if (!qnum) read_events(true);
    if (!qnum) return false;
    *event_return = q[qstart]; /* get the head */
    return true;
}

bool obt_xqueue_peek_local(XEvent *event_return)
{
    g_return_val_if_fail(q != nullptr, false);
    g_return_val_if_fail(event_return != nullptr, false);

    if (!qnum) read_events(false);
    if (!qnum) return false;
    *event_return = q[qstart]; /* get the head */
    return true;
}

bool obt_xqueue_next(XEvent *event_return)
{
    g_return_val_if_fail(q != nullptr, false);
    g_return_val_if_fail(event_return != nullptr, false);

    if (!qnum) read_events(true);
    if (qnum) {
        *event_return = q[qstart]; /* get the head */
        pop(qstart);
        return true;
    }

    return false;
}

bool obt_xqueue_next_local(XEvent *event_return)
{
    g_return_val_if_fail(q != nullptr, false);
    g_return_val_if_fail(event_return != nullptr, false);

    if (!qnum) read_events(false);
    if (qnum) {
        *event_return = q[qstart]; /* get the head */
        pop(qstart);
        return true;
    }

    return false;
}

bool obt_xqueue_exists(ObtXQueueMatchFunc match, gpointer data)
{
    gulong i, checked;

    g_return_val_if_fail(q != nullptr, false);
    g_return_val_if_fail(match != nullptr, false);

    checked = 0;
    while (true) {
        for (i = checked; i < qnum; ++i, ++checked) {
            const gulong p = (qstart + i) % qsz;
            if (match(&q[p], data))
                return true;
        }
        if (!read_events(true)) break; /* error */
    }
    return false;
}

bool obt_xqueue_exists_local(ObtXQueueMatchFunc match, gpointer data)
{
    gulong i, checked;

    g_return_val_if_fail(q != nullptr, false);
    g_return_val_if_fail(match != nullptr, false);

    checked = 0;
    while (true) {
        for (i = checked; i < qnum; ++i, ++checked) {
            const gulong p = (qstart + i) % qsz;
            if (match(&q[p], data))
                return true;
        }
        if (!read_events(false)) break;
    }
    return false;
}

bool obt_xqueue_remove_local(XEvent *event_return,
                                 ObtXQueueMatchFunc match, gpointer data)
{
    gulong i, checked;

    g_return_val_if_fail(q != nullptr, false);
    g_return_val_if_fail(event_return != nullptr, false);
    g_return_val_if_fail(match != nullptr, false);

    checked = 0;
    while (true) {
        for (i = checked; i < qnum; ++i, ++checked) {
            const gulong p = (qstart + i) % qsz;
            if (match(&q[p], data)) {
                *event_return = q[p];
                pop(p);
                return true;
            }
        }
        if (!read_events(false)) break;
    }
    return false;
}

bool obt_xqueue_pending_local()
{
    g_return_val_if_fail(q != nullptr, false);
    
    if (!qnum) read_events(false);
    return qnum != 0;
}

static gboolean event_read(GSource *source, GSourceFunc callback,
                           gpointer data)
{
    XEvent ev;

    while (obt_xqueue_next_local(&ev)) {
        guint i;
        for (i = 0; i < n_callbacks; ++i)
            callbacks[i].func(&ev, callbacks[i].data);
        obt_xqueue_free_event(&ev);
    }

    return true; /* repeat */
}

static gboolean x_source_prepare(GSource *source, gint *timeout)
{
    *timeout = -1;
    return XPending(obt_display);
}

static gboolean x_source_check(GSource *source)
{
    return XPending(obt_display);
}

struct x_source {
    GSource source;

    GPollFD pfd;
};

static GSourceFuncs x_source_funcs = {
    .prepare = x_source_prepare,
    .check = x_source_check,
    .dispatch = event_read,
};

void obt_xqueue_listen()
{
    if (x_source_handle != nullptr)
        return;

    GSource *source = g_source_new(&x_source_funcs, sizeof(struct x_source));
    struct x_source *x_source = (struct x_source *)source;
    GPollFD *pfd = &x_source->pfd;

    *pfd = (GPollFD){ ConnectionNumber(obt_display), G_IO_IN, G_IO_IN };
    g_source_add_poll(source, pfd);
    g_source_attach(source, nullptr);
    x_source_handle = source;
}

void obt_xqueue_add_callback(ObtXQueueFunc f, gpointer data)
{
    guint i;

    g_return_if_fail(f != nullptr);

    for (i = 0; i < n_callbacks; ++i)
        if (callbacks[i].func == f && callbacks[i].data == data)
            return;

    callbacks = g_renew(ObtXQueueCB, callbacks, n_callbacks + 1);
    callbacks[n_callbacks].func = f;
    callbacks[n_callbacks].data = data;
    ++n_callbacks;
}

void obt_xqueue_remove_callback(ObtXQueueFunc f, gpointer data)
{
    guint i;

    g_return_if_fail(f != nullptr);

    for (i = 0; i < n_callbacks; ++i) {
        if (callbacks[i].func == f && callbacks[i].data == data) {
            /* remove it */
            for (; i < n_callbacks - 1; ++i)
                callbacks[i] = callbacks[i+1];
            callbacks = g_renew(ObtXQueueCB, callbacks, n_callbacks - 1);
            --n_callbacks;
            break;
        }
    }
}
