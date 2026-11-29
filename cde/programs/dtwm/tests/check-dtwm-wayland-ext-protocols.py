#!/usr/bin/env python3
"""End-to-end Wayland protocol test for newer upstream protocols in dtwm-wayland:
1. ext-foreign-toplevel-list-v1 (advertises mapped xdg_toplevel title, app_id, identifier).
2. ext-foreign-toplevel-image-capture-source-manager-v1 + ext-image-copy-capture-v1
   (captures actual per-window SHM pixels of the mapped xdg_toplevel and verifies exact RGB).
3. wp-commit-timing-v1 (schedules a surface commit 60 ms into the future on CLOCK_MONOTONIC
   and verifies presentation timing + _DT_WAYLAND_PRESENTATION_STATE telemetry).
4. ext-data-control-v1 (sets a clipboard selection via ext_data_control_source_v1 and reads
   the exact payload back through a second ext_data_control_device_v1 offer).
"""

from __future__ import annotations

import argparse
from contextlib import suppress
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import time


CLIENT_C = r"""
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>

#include "xdg-shell-client-protocol.h"
#include "ext-foreign-toplevel-list-v1-client-protocol.h"
#include "ext-image-capture-source-v1-client-protocol.h"
#include "ext-image-copy-capture-v1-client-protocol.h"
#include "commit-timing-v1-client-protocol.h"
#include "ext-data-control-v1-client-protocol.h"

static int create_shm_file(size_t sz) {
    int fd = memfd_create("cde-ext-proto-test", MFD_CLOEXEC);
    if (fd < 0) return -1;
    if (ftruncate(fd, (off_t)sz) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

typedef struct {
    struct wl_display *dpy;
    struct wl_compositor *comp;
    struct wl_shm *shm;
    struct wl_seat *seat;
    struct xdg_wm_base *wm_base;
    struct ext_foreign_toplevel_list_v1 *tl_list;
    struct ext_foreign_toplevel_image_capture_source_manager_v1 *tl_cap_mgr;
    struct ext_image_copy_capture_manager_v1 *copy_mgr;
    struct wp_commit_timing_manager_v1 *timing_mgr;
    struct ext_data_control_manager_v1 *dc_mgr;

    /* Toplevel window state */
    bool xdg_configured;

    /* Foreign toplevel list discovery */
    struct ext_foreign_toplevel_handle_v1 *found_handle;
    char found_title[128];
    char found_app_id[128];
    char found_ident[128];
    bool found_done;

    /* Image copy capture session/frame state */
    uint32_t cap_w;
    uint32_t cap_h;
    uint32_t cap_shm_fmt;
    bool cap_session_done;
    bool cap_frame_ready;
    bool cap_frame_failed;

    /* Commit timing frame callback */
    bool frame_cb_done;
    int64_t frame_cb_ns;

    /* ext-data-control-v1 clipboard round-trip */
    struct ext_data_control_offer_v1 *dc_offer;
    bool dc_saw_mime;
    bool dc_got_selection;
} App;

static int64_t now_mono_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

/* --- xdg_wm_base / xdg_surface --- */
static void wm_ping(void *d, struct xdg_wm_base *wm, uint32_t serial) {
    (void)d;
    xdg_wm_base_pong(wm, serial);
}
static const struct xdg_wm_base_listener g_wm_listener = { .ping = wm_ping };

static void xs_configure(void *d, struct xdg_surface *xs, uint32_t serial) {
    App *a = d;
    xdg_surface_ack_configure(xs, serial);
    a->xdg_configured = true;
}
static const struct xdg_surface_listener g_xs_listener = { .configure = xs_configure };

static void xt_configure(void *d, struct xdg_toplevel *xt, int32_t w, int32_t h, struct wl_array *st) {
    (void)d; (void)xt; (void)w; (void)h; (void)st;
}
static void xt_close(void *d, struct xdg_toplevel *xt) { (void)d; (void)xt; }
static const struct xdg_toplevel_listener g_xt_listener = {
    .configure = xt_configure,
    .close = xt_close,
};

/* --- ext_foreign_toplevel_list_v1 --- */
static void tl_handle_closed(void *d, struct ext_foreign_toplevel_handle_v1 *h) {
    (void)d; (void)h;
}
static void tl_handle_done(void *d, struct ext_foreign_toplevel_handle_v1 *h) {
    App *a = d;
    if (strcmp(a->found_app_id, "org.cde.ExtCap") == 0) {
        a->found_handle = h;
        a->found_done = true;
    }
}
static void tl_handle_title(void *d, struct ext_foreign_toplevel_handle_v1 *h, const char *title) {
    (void)h;
    App *a = d;
    snprintf(a->found_title, sizeof(a->found_title), "%s", title ? title : "");
}
static void tl_handle_app_id(void *d, struct ext_foreign_toplevel_handle_v1 *h, const char *app_id) {
    (void)h;
    App *a = d;
    snprintf(a->found_app_id, sizeof(a->found_app_id), "%s", app_id ? app_id : "");
}
static void tl_handle_ident(void *d, struct ext_foreign_toplevel_handle_v1 *h, const char *ident) {
    (void)h;
    App *a = d;
    snprintf(a->found_ident, sizeof(a->found_ident), "%s", ident ? ident : "");
}
static const struct ext_foreign_toplevel_handle_v1_listener g_tl_handle_listener = {
    .closed = tl_handle_closed,
    .done = tl_handle_done,
    .title = tl_handle_title,
    .app_id = tl_handle_app_id,
    .identifier = tl_handle_ident,
};

static void tl_list_toplevel(
    void *d, struct ext_foreign_toplevel_list_v1 *l, struct ext_foreign_toplevel_handle_v1 *h
) {
    (void)l;
    ext_foreign_toplevel_handle_v1_add_listener(h, &g_tl_handle_listener, d);
}
static void tl_list_finished(void *d, struct ext_foreign_toplevel_list_v1 *l) {
    (void)d; (void)l;
}
static const struct ext_foreign_toplevel_list_v1_listener g_tl_list_listener = {
    .toplevel = tl_list_toplevel,
    .finished = tl_list_finished,
};

/* --- ext_image_copy_capture_v1 --- */
static void cap_sess_buf_size(void *d, struct ext_image_copy_capture_session_v1 *s, uint32_t w, uint32_t h) {
    (void)s;
    App *a = d;
    a->cap_w = w;
    a->cap_h = h;
}
static void cap_sess_shm_fmt(void *d, struct ext_image_copy_capture_session_v1 *s, uint32_t fmt) {
    (void)s;
    App *a = d;
    if (a->cap_shm_fmt == 0) a->cap_shm_fmt = fmt;
}
static void cap_sess_dmabuf_dev(void *d, struct ext_image_copy_capture_session_v1 *s, struct wl_array *dev) {
    (void)d; (void)s; (void)dev;
}
static void cap_sess_dmabuf_fmt(void *d, struct ext_image_copy_capture_session_v1 *s, uint32_t f, struct wl_array *m) {
    (void)d; (void)s; (void)f; (void)m;
}
static void cap_sess_done(void *d, struct ext_image_copy_capture_session_v1 *s) {
    (void)s;
    ((App *)d)->cap_session_done = true;
}
static void cap_sess_stopped(void *d, struct ext_image_copy_capture_session_v1 *s) {
    (void)d; (void)s;
}
static const struct ext_image_copy_capture_session_v1_listener g_cap_sess_listener = {
    .buffer_size = cap_sess_buf_size,
    .shm_format = cap_sess_shm_fmt,
    .dmabuf_device = cap_sess_dmabuf_dev,
    .dmabuf_format = cap_sess_dmabuf_fmt,
    .done = cap_sess_done,
    .stopped = cap_sess_stopped,
};

static void cap_frame_transform(void *d, struct ext_image_copy_capture_frame_v1 *f, uint32_t t) {
    (void)d; (void)f; (void)t;
}
static void cap_frame_damage(void *d, struct ext_image_copy_capture_frame_v1 *f, int32_t x, int32_t y, int32_t w, int32_t h) {
    (void)d; (void)f; (void)x; (void)y; (void)w; (void)h;
}
static void cap_frame_pres_time(void *d, struct ext_image_copy_capture_frame_v1 *f, uint32_t hi, uint32_t lo, uint32_t ns) {
    (void)d; (void)f; (void)hi; (void)lo; (void)ns;
}
static void cap_frame_ready(void *d, struct ext_image_copy_capture_frame_v1 *f) {
    (void)f;
    ((App *)d)->cap_frame_ready = true;
}
static void cap_frame_failed(void *d, struct ext_image_copy_capture_frame_v1 *f, uint32_t reason) {
    (void)f;
    fprintf(stderr, "cap_frame_failed reason=%u\n", reason);
    ((App *)d)->cap_frame_failed = true;
}
static const struct ext_image_copy_capture_frame_v1_listener g_cap_frame_listener = {
    .transform = cap_frame_transform,
    .damage = cap_frame_damage,
    .presentation_time = cap_frame_pres_time,
    .ready = cap_frame_ready,
    .failed = cap_frame_failed,
};

/* --- wl_callback for commit-timing --- */
static void on_frame_cb(void *d, struct wl_callback *cb, uint32_t time_ms) {
    (void)time_ms;
    App *a = d;
    a->frame_cb_done = true;
    a->frame_cb_ns = now_mono_ns();
    wl_callback_destroy(cb);
}
static const struct wl_callback_listener g_frame_cb_listener = { .done = on_frame_cb };

/* --- ext_data_control_v1 --- */
static void dc_src_send(void *d, struct ext_data_control_source_v1 *s, const char *mime, int32_t fd) {
    (void)d; (void)s; (void)mime;
    const char *payload = "CDE-EXT-CLIPBOARD-42";
    (void)write(fd, payload, strlen(payload));
    close(fd);
}
static void dc_src_cancelled(void *d, struct ext_data_control_source_v1 *s) {
    (void)d; (void)s;
}
static const struct ext_data_control_source_v1_listener g_dc_src_listener = {
    .send = dc_src_send,
    .cancelled = dc_src_cancelled,
};

static void dc_offer_mime(void *d, struct ext_data_control_offer_v1 *o, const char *mime) {
    (void)o;
    App *a = d;
    if (mime && strcmp(mime, "text/plain;charset=utf-8") == 0) {
        a->dc_saw_mime = true;
    }
}
static const struct ext_data_control_offer_v1_listener g_dc_offer_listener = {
    .offer = dc_offer_mime,
};

static void dc_dev_data_offer(void *d, struct ext_data_control_device_v1 *dev, struct ext_data_control_offer_v1 *offer) {
    (void)dev;
    App *a = d;
    a->dc_offer = offer;
    ext_data_control_offer_v1_add_listener(offer, &g_dc_offer_listener, a);
}
static void dc_dev_selection(void *d, struct ext_data_control_device_v1 *dev, struct ext_data_control_offer_v1 *offer) {
    (void)dev;
    App *a = d;
    if (offer) {
        a->dc_offer = offer;
        a->dc_got_selection = true;
    }
}
static void dc_dev_finished(void *d, struct ext_data_control_device_v1 *dev) { (void)d; (void)dev; }
static void dc_dev_primary(void *d, struct ext_data_control_device_v1 *dev, struct ext_data_control_offer_v1 *o) {
    (void)d; (void)dev; (void)o;
}
static const struct ext_data_control_device_v1_listener g_dc_dev_listener = {
    .data_offer = dc_dev_data_offer,
    .selection = dc_dev_selection,
    .finished = dc_dev_finished,
    .primary_selection = dc_dev_primary,
};

/* --- Registry --- */
static void reg_global(void *d, struct wl_registry *reg, uint32_t name, const char *iface, uint32_t ver) {
    App *a = d;
    if (strcmp(iface, wl_compositor_interface.name) == 0) {
        a->comp = wl_registry_bind(reg, name, &wl_compositor_interface, ver < 4 ? ver : 4);
    } else if (strcmp(iface, wl_shm_interface.name) == 0) {
        a->shm = wl_registry_bind(reg, name, &wl_shm_interface, 1);
    } else if (strcmp(iface, wl_seat_interface.name) == 0) {
        a->seat = wl_registry_bind(reg, name, &wl_seat_interface, 1);
    } else if (strcmp(iface, xdg_wm_base_interface.name) == 0) {
        a->wm_base = wl_registry_bind(reg, name, &xdg_wm_base_interface, 1);
        xdg_wm_base_add_listener(a->wm_base, &g_wm_listener, a);
    } else if (strcmp(iface, ext_foreign_toplevel_list_v1_interface.name) == 0) {
        a->tl_list = wl_registry_bind(reg, name, &ext_foreign_toplevel_list_v1_interface, 1);
        ext_foreign_toplevel_list_v1_add_listener(a->tl_list, &g_tl_list_listener, a);
    } else if (strcmp(iface, ext_foreign_toplevel_image_capture_source_manager_v1_interface.name) == 0) {
        a->tl_cap_mgr = wl_registry_bind(
            reg, name, &ext_foreign_toplevel_image_capture_source_manager_v1_interface, 1
        );
    } else if (strcmp(iface, ext_image_copy_capture_manager_v1_interface.name) == 0) {
        a->copy_mgr = wl_registry_bind(reg, name, &ext_image_copy_capture_manager_v1_interface, 1);
    } else if (strcmp(iface, wp_commit_timing_manager_v1_interface.name) == 0) {
        a->timing_mgr = wl_registry_bind(reg, name, &wp_commit_timing_manager_v1_interface, 1);
    } else if (strcmp(iface, ext_data_control_manager_v1_interface.name) == 0) {
        a->dc_mgr = wl_registry_bind(reg, name, &ext_data_control_manager_v1_interface, 1);
    }
}
static void reg_remove(void *d, struct wl_registry *r, uint32_t n) { (void)d; (void)r; (void)n; }
static const struct wl_registry_listener g_reg_listener = {
    .global = reg_global,
    .global_remove = reg_remove,
};

static void pump_until(App *a, bool *flag, int max_ms) {
    int64_t end = now_mono_ns() + (int64_t)max_ms * 1000000LL;
    while (!(*flag) && now_mono_ns() < end) {
        wl_display_flush(a->dpy);
        struct pollfd pfd = { .fd = wl_display_get_fd(a->dpy), .events = POLLIN };
        if (poll(&pfd, 1, 20) > 0) {
            wl_display_dispatch(a->dpy);
        } else {
            wl_display_dispatch_pending(a->dpy);
        }
    }
}

int main(int argc, char **argv) {
    App app;
    memset(&app, 0, sizeof(app));
    app.dpy = wl_display_connect(NULL);
    if (!app.dpy) {
        fprintf(stderr, "FAIL: wl_display_connect\n");
        return 1;
    }
    struct wl_registry *reg = wl_display_get_registry(app.dpy);
    wl_registry_add_listener(reg, &g_reg_listener, &app);
    wl_display_roundtrip(app.dpy);
    wl_display_roundtrip(app.dpy);

    if (argc > 1 && strncmp(argv[1], "--err-", 6) == 0) {
        if (!app.comp || !app.timing_mgr) return 2;
        struct wl_surface *esurf = wl_compositor_create_surface(app.comp);
        if (strcmp(argv[1], "--err-invalid-nsec") == 0) {
            struct wp_commit_timer_v1 *et = wp_commit_timing_manager_v1_get_timer(app.timing_mgr, esurf);
            wp_commit_timer_v1_set_timestamp(et, 0, 10, 1000000000u);
        } else if (strcmp(argv[1], "--err-dup-timer") == 0) {
            (void)wp_commit_timing_manager_v1_get_timer(app.timing_mgr, esurf);
            (void)wp_commit_timing_manager_v1_get_timer(app.timing_mgr, esurf);
        } else if (strcmp(argv[1], "--err-dup-ts") == 0) {
            struct wp_commit_timer_v1 *et = wp_commit_timing_manager_v1_get_timer(app.timing_mgr, esurf);
            wp_commit_timer_v1_set_timestamp(et, 0, 10, 0);
            wp_commit_timer_v1_set_timestamp(et, 0, 11, 0);
        } else if (strcmp(argv[1], "--err-surf-destroyed") == 0) {
            struct wp_commit_timer_v1 *et = wp_commit_timing_manager_v1_get_timer(app.timing_mgr, esurf);
            wl_surface_destroy(esurf);
            wl_display_roundtrip(app.dpy);
            wp_commit_timer_v1_set_timestamp(et, 0, 10, 0);
        }
        int rt = wl_display_roundtrip(app.dpy);
        int perr = wl_display_get_error(app.dpy);
        uint32_t code = 999;
        const struct wl_interface *iface = NULL;
        if (perr == EPROTO) {
            code = wl_display_get_protocol_error(app.dpy, &iface, NULL);
        }
        printf("PROTO_ERR rt=%d err=%d iface=%s code=%u\n",
               rt, perr, iface ? iface->name : "none", code);
        return (perr == EPROTO) ? 0 : 99;
    }

    if (!app.comp || !app.shm || !app.seat || !app.wm_base ||
        !app.tl_list || !app.tl_cap_mgr || !app.copy_mgr ||
        !app.timing_mgr || !app.dc_mgr) {
        fprintf(stderr, "FAIL: missing globals: tl_list=%p tl_cap=%p copy=%p timing=%p dc=%p\n",
                (void *)app.tl_list, (void *)app.tl_cap_mgr, (void *)app.copy_mgr,
                (void *)app.timing_mgr, (void *)app.dc_mgr);
        return 2;
    }

    /* 1. Create and map a 160x120 solid green (0xFF00CC44) xdg_toplevel */
    const int W = 160, H = 120;
    size_t sz = (size_t)(W * H * 4);
    int fd = create_shm_file(sz);
    uint32_t *px = mmap(NULL, sz, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    for (int i = 0; i < W * H; ++i) px[i] = 0xFF00CC44u;
    struct wl_shm_pool *pool = wl_shm_create_pool(app.shm, fd, (int32_t)sz);
    struct wl_buffer *buf = wl_shm_pool_create_buffer(pool, 0, W, H, W * 4, WL_SHM_FORMAT_XRGB8888);

    struct wl_surface *surf = wl_compositor_create_surface(app.comp);
    struct xdg_surface *xs = xdg_wm_base_get_xdg_surface(app.wm_base, surf);
    xdg_surface_add_listener(xs, &g_xs_listener, &app);
    struct xdg_toplevel *xt = xdg_surface_get_toplevel(xs);
    xdg_toplevel_add_listener(xt, &g_xt_listener, &app);
    xdg_toplevel_set_title(xt, "CDE ExtCapture Target");
    xdg_toplevel_set_app_id(xt, "org.cde.ExtCap");
    wl_surface_commit(surf);
    pump_until(&app, &app.xdg_configured, 3000);
    if (!app.xdg_configured) return 3;

    wl_surface_attach(surf, buf, 0, 0);
    wl_surface_damage_buffer(surf, 0, 0, W, H);
    wl_surface_commit(surf);
    wl_display_roundtrip(app.dpy);

    /* Verify ext-foreign-toplevel-list-v1 discovered our window */
    pump_until(&app, &app.found_done, 3000);
    if (!app.found_done || !app.found_handle ||
        strcmp(app.found_title, "CDE ExtCapture Target") != 0 ||
        app.found_ident[0] == '\0') {
        fprintf(stderr, "FAIL: ext-foreign-toplevel-list missing/wrong: title=%s app=%s id=%s\n",
                app.found_title, app.found_app_id, app.found_ident);
        return 4;
    }

    /* 2. Stress create_source -> destroy loop (50x) on live toplevel, then capture pixels */
    for (int iter = 0; iter < 50; ++iter) {
        struct ext_image_capture_source_v1 *tmp_src =
            ext_foreign_toplevel_image_capture_source_manager_v1_create_source(
                app.tl_cap_mgr, app.found_handle
            );
        ext_image_capture_source_v1_destroy(tmp_src);
    }
    wl_display_roundtrip(app.dpy);

    struct ext_image_capture_source_v1 *cap_src =
        ext_foreign_toplevel_image_capture_source_manager_v1_create_source(
            app.tl_cap_mgr, app.found_handle
        );
    struct ext_image_copy_capture_session_v1 *cap_sess =
        ext_image_copy_capture_manager_v1_create_session(app.copy_mgr, cap_src, 0);
    ext_image_copy_capture_session_v1_add_listener(cap_sess, &g_cap_sess_listener, &app);
    pump_until(&app, &app.cap_session_done, 3000);
    if (!app.cap_session_done || app.cap_w != (uint32_t)W || app.cap_h != (uint32_t)H) {
        fprintf(stderr, "FAIL: capture session constraints w=%u h=%u\n", app.cap_w, app.cap_h);
        return 5;
    }

    int cfd = create_shm_file(sz);
    uint32_t *cpx = mmap(NULL, sz, PROT_READ | PROT_WRITE, MAP_SHARED, cfd, 0);
    memset(cpx, 0, sz);
    struct wl_shm_pool *cpool = wl_shm_create_pool(app.shm, cfd, (int32_t)sz);
    struct wl_buffer *cbuf = wl_shm_pool_create_buffer(cpool, 0, W, H, W * 4, WL_SHM_FORMAT_XRGB8888);

    struct ext_image_copy_capture_frame_v1 *cframe =
        ext_image_copy_capture_session_v1_create_frame(cap_sess);
    ext_image_copy_capture_frame_v1_add_listener(cframe, &g_cap_frame_listener, &app);
    ext_image_copy_capture_frame_v1_attach_buffer(cframe, cbuf);
    ext_image_copy_capture_frame_v1_damage_buffer(cframe, 0, 0, W, H);
    ext_image_copy_capture_frame_v1_capture(cframe);
    pump_until(&app, &app.cap_frame_ready, 3000);
    if (!app.cap_frame_ready || app.cap_frame_failed) {
        fprintf(stderr, "FAIL: ext-toplevel-image-capture frame failed\n");
        return 6;
    }
    uint32_t sample = cpx[(H / 2) * W + (W / 2)] & 0x00FFFFFFu;
    if (sample != 0x0000CC44u) {
        fprintf(stderr, "FAIL: captured pixel mismatch: got 0x%06x expected 0x00cc44\n", sample);
        return 7;
    }

    /* 3. wp-commit-timing-v1: schedule commit 60 ms into the future */
    struct wp_commit_timer_v1 *ctimer =
        wp_commit_timing_manager_v1_get_timer(app.timing_mgr, surf);
    int64_t t0 = now_mono_ns();
    int64_t target = t0 + 60000000LL;
    uint64_t tsec = (uint64_t)(target / 1000000000LL);
    uint32_t tnsec = (uint32_t)(target % 1000000000LL);
    wp_commit_timer_v1_set_timestamp(ctimer, (uint32_t)(tsec >> 32), (uint32_t)(tsec & 0xFFFFFFFFu), tnsec);
    struct wl_callback *fcb = wl_surface_frame(surf);
    wl_callback_add_listener(fcb, &g_frame_cb_listener, &app);
    wl_surface_attach(surf, buf, 0, 0);
    wl_surface_damage_buffer(surf, 0, 0, W, H);
    wl_surface_commit(surf);
    pump_until(&app, &app.frame_cb_done, 2000);
    if (!app.frame_cb_done) {
        fprintf(stderr, "FAIL: wp-commit-timing frame callback did not fire\n");
        return 8;
    }
    int64_t elapsed_ms = (app.frame_cb_ns - t0) / 1000000LL;
    if (elapsed_ms < 45) {
        fprintf(stderr, "FAIL: wp-commit-timing presented too early (%lld ms < 45 ms)\n",
                (long long)elapsed_ms);
        return 9;
    }
    /* Verify huge tv_sec_hi (potential int64 overflow) clamps safely and unlocks on unmap */
    wp_commit_timer_v1_set_timestamp(ctimer, 0x10000000u, 0u, 123456u);
    wl_surface_commit(surf);
    wl_display_roundtrip(app.dpy);
    wp_commit_timer_v1_destroy(ctimer);

    /* Close toplevel and verify create_source on inert handle does not crash/leak */
    xdg_toplevel_destroy(xt);
    xdg_surface_destroy(xs);
    wl_surface_destroy(surf);
    wl_display_roundtrip(app.dpy);
    wl_display_roundtrip(app.dpy);
    struct ext_image_capture_source_v1 *inert_src =
        ext_foreign_toplevel_image_capture_source_manager_v1_create_source(
            app.tl_cap_mgr, app.found_handle
        );
    wl_display_roundtrip(app.dpy);
    ext_image_capture_source_v1_destroy(inert_src);
    wl_display_roundtrip(app.dpy);

    /* 4. ext-data-control-v1: clipboard round-trip across two data_control devices */
    struct ext_data_control_device_v1 *dc_dev1 =
        ext_data_control_manager_v1_get_data_device(app.dc_mgr, app.seat);
    struct ext_data_control_device_v1 *dc_dev2 =
        ext_data_control_manager_v1_get_data_device(app.dc_mgr, app.seat);
    ext_data_control_device_v1_add_listener(dc_dev2, &g_dc_dev_listener, &app);
    struct ext_data_control_source_v1 *dc_src =
        ext_data_control_manager_v1_create_data_source(app.dc_mgr);
    ext_data_control_source_v1_add_listener(dc_src, &g_dc_src_listener, &app);
    ext_data_control_source_v1_offer(dc_src, "text/plain;charset=utf-8");
    ext_data_control_device_v1_set_selection(dc_dev1, dc_src);

    pump_until(&app, &app.dc_got_selection, 3000);
    if (!app.dc_got_selection || !app.dc_offer || !app.dc_saw_mime) {
        fprintf(stderr, "FAIL: ext-data-control selection offer missing\n");
        return 10;
    }
    int pfd[2];
    if (pipe2(pfd, O_CLOEXEC) != 0) return 11;
    ext_data_control_offer_v1_receive(app.dc_offer, "text/plain;charset=utf-8", pfd[1]);
    close(pfd[1]);
    wl_display_roundtrip(app.dpy);
    char clip[64] = {0};
    ssize_t rn = read(pfd[0], clip, sizeof(clip) - 1);
    close(pfd[0]);
    if (rn <= 0 || strcmp(clip, "CDE-EXT-CLIPBOARD-42") != 0) {
        fprintf(stderr, "FAIL: ext-data-control clipboard payload mismatch: %s\n", clip);
        return 12;
    }

    printf("EXT_PROTOCOLS_OK=1\n");
    return 0;
}
"""


def parse_kv(path: Path) -> dict[str, str]:
    if not path.is_file():
        return {}
    out: dict[str, str] = {}
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            out[k.strip()] = v.strip()
    return out


def wait_until(pred, timeout: float = 10.0, interval: float = 0.04) -> bool:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if pred():
            return True
        time.sleep(interval)
    return pred()


def ipc_read_props(ipc_path: Path) -> dict[str, bytes]:
    props: dict[str, bytes] = {}
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
        s.settimeout(2.0)
        s.connect(str(ipc_path))
        buf = b""
        while b"\nREADY\n" not in buf and not buf.startswith(b"READY\n"):
            chunk = s.recv(65536)
            if not chunk:
                break
            buf += chunk
        for raw in buf.decode("utf-8", errors="replace").splitlines():
            if raw == "READY":
                break
            if raw.startswith("PROP "):
                parts = raw.split(" ", 2)
                if len(parts) == 3:
                    props[parts[1]] = bytes.fromhex(parts[2])
    return props


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--compositor", required=True)
    args = ap.parse_args()

    comp_bin = Path(args.compositor).resolve()
    cc = os.environ.get("CC", "cc")
    wp_dir = subprocess.check_output(
        ["pkg-config", "--variable=pkgdatadir", "wayland-protocols"], text=True
    ).strip()

    with tempfile.TemporaryDirectory(prefix="dtwm-ext-proto-") as td:
        tmp = Path(td)
        rt_dir = tmp / "rt"
        rt_dir.mkdir(mode=0o700)

        protos = [
            ("xdg-shell", f"{wp_dir}/stable/xdg-shell/xdg-shell.xml"),
            ("ext-foreign-toplevel-list-v1", f"{wp_dir}/staging/ext-foreign-toplevel-list/ext-foreign-toplevel-list-v1.xml"),
            ("ext-image-capture-source-v1", f"{wp_dir}/staging/ext-image-capture-source/ext-image-capture-source-v1.xml"),
            ("ext-image-copy-capture-v1", f"{wp_dir}/staging/ext-image-copy-capture/ext-image-copy-capture-v1.xml"),
            ("commit-timing-v1", f"{wp_dir}/staging/commit-timing/commit-timing-v1.xml"),
            ("ext-data-control-v1", f"{wp_dir}/staging/ext-data-control/ext-data-control-v1.xml"),
        ]
        gen_srcs: list[str] = []
        for stem, xml in protos:
            hdr = tmp / f"{stem}-client-protocol.h"
            src = tmp / f"{stem}-client-protocol.c"
            subprocess.run(["wayland-scanner", "client-header", xml, str(hdr)], check=True)
            subprocess.run(["wayland-scanner", "private-code", xml, str(src)], check=True)
            gen_srcs.append(str(src))

        client_c = tmp / "ext_proto_client.c"
        client_bin = tmp / "ext_proto_client"
        client_c.write_text(CLIENT_C, encoding="utf-8")
        subprocess.run(
            [cc, "-O2", "-Wall", f"-I{tmp}", str(client_c), *gen_srcs, "-lwayland-client", "-o", str(client_bin)],
            check=True,
        )

        env = os.environ.copy()
        for k in ("DISPLAY", "WAYLAND_DISPLAY"):
            env.pop(k, None)
        env.update({
            "XDG_RUNTIME_DIR": str(rt_dir),
            "WLR_BACKENDS": "headless",
            "WLR_HEADLESS_OUTPUTS": "1",
            "WLR_RENDERER": "pixman",
        })

        status_file = tmp / "comp.status"
        comp = subprocess.Popen(
            [str(comp_bin), "--no-xwayland", "--no-panel", "--status-file", str(status_file)],
            env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        )
        try:
            if not wait_until(lambda: "WAYLAND_DISPLAY" in parse_kv(status_file), timeout=10.0):
                raise RuntimeError("dtwm-wayland failed to start")
            wl_sock = parse_kv(status_file)["WAYLAND_DISPLAY"]
            env["WAYLAND_DISPLAY"] = wl_sock
            ipc_path = rt_dir / f"dtwm-wayland-{wl_sock}.ipc"
            if not wait_until(lambda: ipc_path.exists(), timeout=5.0):
                raise RuntimeError("missing .ipc socket")

            out = subprocess.check_output([str(client_bin)], env=env, text=True, timeout=15.0)
            assert "EXT_PROTOCOLS_OK=1" in out, f"unexpected client output: {out!r}"

            # Verify wp-commit-timing-v1 protocol error codes on separate connections
            for flag, exp_iface, exp_code in (
                ("--err-invalid-nsec", "wp_commit_timer_v1", "0"),
                ("--err-dup-ts", "wp_commit_timer_v1", "1"),
                ("--err-surf-destroyed", "wp_commit_timer_v1", "2"),
                ("--err-dup-timer", "wp_commit_timing_manager_v1", "0"),
            ):
                eout = subprocess.check_output([str(client_bin), flag], env=env, text=True, timeout=5.0)
                assert f"iface={exp_iface} code={exp_code}" in eout, (
                    f"expected {exp_iface} code {exp_code} for {flag}, got: {eout!r}"
                )

            props = ipc_read_props(ipc_path)
            pstate = props.get("_DT_WAYLAND_PRESENTATION_STATE", b"").decode("utf-8", errors="replace")
            for needle in (
                "commit_timing_mgr=1",
                "ext_data_control=1",
                "ext_foreign_toplevel=1",
                "ext_toplevel_capture=1",
                "ext_toplevel_capture_frames=1",
            ):
                assert needle in pstate, f"missing {needle!r} in _DT_WAYLAND_PRESENTATION_STATE={pstate!r}"

            print("PASS: check-dtwm-wayland-ext-protocols (ext-foreign-toplevel-list-v1, ext-toplevel-image-capture-source-v1, wp-commit-timing-v1, ext-data-control-v1)")
            return 0
        finally:
            if comp.poll() is None:
                with suppress(Exception):
                    comp.terminate()
                    comp.wait(timeout=4.0)
                if comp.poll() is None:
                    with suppress(Exception):
                        comp.kill()


if __name__ == "__main__":
    raise SystemExit(main())
