/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The panel and the keyboard for a web page. The page shares this program's memory: it reads
 * the picture where QEMU draws it, and queues its keys here for the display timer.
 */
#include "qemu/osdep.h"
#include "qemu/notify.h"
#include "system/system.h"
#include "ui/console.h"
#include "ui/input.h"
#include <emscripten.h>

#define KEYS 64

static uint32_t keys[KEYS], key_in, key_out;    /* Linux code, and bit 31 for a press */
static uint32_t frames;
static void *pixels;

/* Called by the page */
EMSCRIPTEN_KEEPALIVE void page_key(int code, int down)
{
    uint32_t in = qatomic_read(&key_in);

    if (in - qatomic_load_acquire(&key_out) < KEYS) {
        keys[in % KEYS] = code | (down ? 1u << 31 : 0);
        qatomic_store_release(&key_in, in + 1);
    }
}

EMSCRIPTEN_KEEPALIVE int page_frames(void)
{
    return qatomic_read(&frames);
}

/* 1080x2160, 32 bits a pixel, blue first */
EMSCRIPTEN_KEEPALIVE double page_pixels(void)
{
    return (uintptr_t)qatomic_read(&pixels);
}

static void page_refresh(DisplayChangeListener *dcl)
{
    uint32_t pressed = 0;

    while (key_out != qatomic_load_acquire(&key_in)) {
        uint32_t key = keys[key_out % KEYS];

        if (key == pressed) {
            break;      /* a press has to last, or the keyboard scan misses it */
        }
        if (key >> 31) {
            pressed = key & 0xffff;
        }
        qatomic_store_release(&key_out, key_out + 1);
        qemu_input_event_send_key_linux(dcl->con, key & 0xffff, key >> 31);
    }
    qemu_console_hw_update(dcl->con);
}

static void page_update(DisplayChangeListener *dcl, int x, int y, int w, int h)
{
    qatomic_set(&frames, frames + 1);
}

static void page_switch(DisplayChangeListener *dcl, DisplaySurface *surface)
{
    qatomic_set(&pixels, surface_data(surface));
}

static const DisplayChangeListenerOps page_ops = {
    .dpy_name = "page",
    .dpy_refresh = page_refresh,
    .dpy_gfx_update = page_update,
    .dpy_gfx_switch = page_switch,
};

static DisplayChangeListener page_listener;

static void page_start(Notifier *notifier, void *data)
{
    qemu_console_register_listener(qemu_console_lookup_by_index(0), &page_listener, &page_ops);
    /* Each refresh composes the whole panel, which holds up the guest. */
    qemu_console_listener_set_refresh(&page_listener, 100);
}

static Notifier page_notifier = { .notify = page_start };

static void page_init(void)
{
    qemu_add_machine_init_done_notifier(&page_notifier);
}

type_init(page_init)
