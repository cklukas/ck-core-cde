/*
 * CDE - Common Desktop Environment
 * dtwm_wayland_main.c: wlroots-0.19 compositor core with server-side CDE 3D
 * bevel decorations, rootless XWayland, window menu, snap preview, Shift-grid
 * alignment, and keyboard task switcher.
 */

#include "dtwm_wayland.h"
#include "fifo-v1-protocol.h"
#include "commit-timing-v1-protocol.h"
#include "xdg-toplevel-tag-v1-protocol.h"

#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <drm_fourcc.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <limits.h>
#include "cde_evdev_compat.h"
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#if defined(__has_include)
#if __has_include(<xf86drm.h>)
#include <xf86drm.h>
#define DTWM_HAVE_XF86DRM_H 1
#if __has_include(<virtgpu_drm.h>)
#include <virtgpu_drm.h>
#define DTWM_HAVE_VIRTGPU_DRM_H 1
#elif __has_include(<libdrm/virtgpu_drm.h>)
#include <libdrm/virtgpu_drm.h>
#define DTWM_HAVE_VIRTGPU_DRM_H 1
#endif
#endif
#endif

#include <wlr/interfaces/wlr_tablet_pad.h>
#include <wlr/interfaces/wlr_tablet_tool.h>
#include <wlr/interfaces/wlr_touch.h>
#include <wlr/render/drm_format_set.h>
#include <wlr/util/log.h>
#include <xcb/xcb_icccm.h>
#include <xkbcommon/xkbcommon.h>

typedef struct {
    struct wl_list link;
    DtwmServer *server;
    DtwmView *owner_view;
    struct wlr_xdg_popup *xdg_popup;
    struct wlr_scene_tree *scene_tree;
    struct wl_listener commit;
    struct wl_listener reposition;
    struct wl_listener destroy;
} DtwmPopup;

typedef struct {
    DtwmServer *server;
    struct wlr_xdg_toplevel_decoration_v1 *decoration;
    struct wl_listener request_mode;
    struct wl_listener surface_commit;
    struct wl_listener destroy;
} DtwmDecoration;

typedef struct {
    DtwmServer *server;
    struct wlr_layer_surface_v1 *layer_surface;
    struct wlr_scene_layer_surface_v1 *scene_layer;
    struct wl_listener map;
    struct wl_listener unmap;
    struct wl_listener commit;
    struct wl_listener destroy;
} DtwmLayerSurface;

typedef struct {
    struct wl_list link;
    DtwmServer *server;
    struct wlr_pointer *wlr_pointer;
    uint32_t held_mask;
    uint32_t held_since_ms;
    bool is_virtual;
    struct wl_listener destroy;
} DtwmPointer;

typedef struct {
    struct wl_list link;
    DtwmServer *server;
    struct wlr_pointer_constraint_v1 *constraint;
    struct wl_listener set_region;
    struct wl_listener destroy;
} DtwmPointerConstraint;

typedef struct {
    struct wl_list link;
    DtwmServer *server;
    struct wlr_keyboard_shortcuts_inhibitor_v1 *inhibitor;
    struct wl_listener destroy;
} DtwmShortcutsInhibitor;

typedef struct {
    struct wl_list link;
    DtwmServer *server;
    struct wlr_touch *wlr_touch;
    struct wl_listener destroy;
} DtwmTouch;

typedef struct {
    struct wl_list link;
    DtwmServer *server;
    struct wlr_tablet *wlr_tablet;
    struct wlr_tablet_v2_tablet *tablet_v2;
    struct wl_listener destroy;
} DtwmTablet;

typedef struct {
    struct wl_list link;
    DtwmServer *server;
    struct wlr_tablet_pad *wlr_pad;
    struct wlr_tablet_v2_tablet_pad *pad_v2;
    struct wlr_tablet_v2_tablet *attached_tablet_v2;
    struct wlr_surface *current_surface;
    struct wl_listener button;
    struct wl_listener ring;
    struct wl_listener strip;
    struct wl_listener attach_tablet;
    struct wl_listener surface_destroy;
    struct wl_listener destroy;
} DtwmTabletPad;

typedef struct {
    struct wl_list link;
    DtwmServer *server;
    struct wlr_tablet_tool *wlr_tool;
    struct wlr_tablet_v2_tablet_tool *tool_v2;
    double tilt_x;
    double tilt_y;
    bool fallback_btn_down;
    struct wl_listener set_cursor;
    struct wl_listener destroy;
} DtwmTabletTool;

#define DTWM_MAX_TOUCH_SLOTS 16
typedef struct {
    bool active;
    int32_t touch_id;
    struct wlr_surface *surface;
    struct wl_listener surface_destroy;
} DtwmTouchSlot;

static DtwmTouchSlot g_touch_slots[DTWM_MAX_TOUCH_SLOTS];
static void sync_tablet_pads_for_focused_view(DtwmServer *server);
static void try_apply_wayland_session_rule(DtwmView *view);

static uint32_t pointer_button_bit(uint32_t btn) {
    if (btn >= BTN_MOUSE && btn < BTN_MOUSE + 16u) {
        return 1u << (btn - BTN_MOUSE);
    }
    return 1u << 16u;
}

static uint32_t pointer_bit_to_button(unsigned int bit_idx) {
    if (bit_idx < 16u) {
        return BTN_MOUSE + bit_idx;
    }
    return BTN_LEFT;
}

static bool any_device_button_held(const DtwmServer *server) {
    if (!server) return false;
    const DtwmPointer *ptr;
    wl_list_for_each(ptr, &server->pointers, link) {
        if (ptr->held_mask != 0) {
            return true;
        }
    }
    return false;
}

static void set_view_pressed_part(DtwmView *view, DtwmFramePart part) {
    if (!view) {
        return;
    }
    if (view->pressed_part == part) {
        return;
    }
    view->pressed_part = part;
    if (view->mapped && view->decorated) {
        dtwm_view_update_frame(view);
    }
}

static void close_window_menu(DtwmServer *server);
static void hide_task_switcher(DtwmServer *server, bool activate_selected);
static void hide_wireframe_outline(DtwmServer *server);
static void focus_view_ex(DtwmServer *server, DtwmView *view, struct wlr_surface *surface, bool raise_window);
static void focus_view(DtwmServer *server, DtwmView *view, struct wlr_surface *surface);
static void view_set_maximized(DtwmView *view, bool maximized);
static void view_set_minimized(DtwmView *view, bool minimized);
static void view_close(DtwmView *view);
static void view_apply_geometry(DtwmView *view, int x, int y, int client_w, int client_h);
static void process_cursor_motion(DtwmServer *server, uint32_t time_msec);
static void check_portal_pointer_barriers(
    DtwmServer *server, double old_x, double old_y, double raw_new_x, double raw_new_y
);
static void show_hardware_osd(
    DtwmServer *server, const char *kind, int level, bool muted, const char *label
);
static void sync_input_capture_for_focused_view(DtwmServer *server, bool show_osd);
static void deactivate_active_pointer_constraint(DtwmServer *server, bool apply_hint);
static DtwmView *find_view_owning_surface(const DtwmServer *server, struct wlr_surface *surf);
static DtwmView *surface_global_origin_and_scale(
    const DtwmServer *server,
    struct wlr_surface *surf,
    double *out_gx,
    double *out_gy,
    double *out_scale
);
static struct wlr_surface *view_wlr_surface(const DtwmView *view);
static void schedule_all_outputs_frame(DtwmServer *server);
static DtwmView *find_active_modal_child(DtwmServer *server, DtwmView *parent);
static void center_modal_view_on_parent(DtwmView *view);
static void sync_all_modal_dialogs(DtwmServer *server);
static void publish_presentation_state_ipc(DtwmServer *server);
static bool output_wants_tearing_flip(DtwmOutput *output);
static void fifo_latch_output_frame(DtwmServer *server);
static void fifo_finish_all(DtwmServer *server);
static void commit_timing_finish_all(DtwmServer *server);
static void update_view_hdr_tonemap(DtwmView *view);
static void refresh_all_views_hdr_tonemap(DtwmServer *server);
static void publish_color_profile_state_all(DtwmServer *server);
static void dtwm_overview_update_live_thumb_for_view(DtwmView *view);
static void dtwm_overview_on_view_gone(DtwmServer *server, DtwmView *view);
static void discover_split_resize_peers(DtwmView *view, uint32_t edges);
static void finish_split_resize_peers(DtwmServer *server);

static uint32_t dtwm_now_msec(void) {
    struct timespec ts = {0};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint32_t ms = (uint32_t)((uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L));
    return ms ? ms : 1u;
}

static int align_to_grid(int v, int grid_sz) {
    if (grid_sz < 2) grid_sz = DTWM_GRID_SIZE;
    int rem = v % grid_sz;
    if (rem < 0) {
        rem += grid_sz;
    }
    return (rem >= grid_sz / 2) ? (v + (grid_sz - rem)) : (v - rem);
}

static bool wl_client_is_native_dpi(const DtwmServer *server, struct wl_client *client) {
    if (!server || !client) return false;
    pid_t pid = 0;
    wl_client_get_credentials(client, &pid, nullptr, nullptr);
    if (pid <= 0) return false;
    for (size_t i = 0; i < server->native_dpi_pid_count; ++i) {
        if (server->native_dpi_pids[i] == pid) {
            return true;
        }
    }
    return false;
}

static void dtwm_notify_native_dpi_view_pos(DtwmView *view, bool during_move);

int dtwm_view_target_dpi(const DtwmView *view) {
    if (!view || !view->server) {
        return 96;
    }
    const DtwmServer *server = view->server;
    double rx = 0.0;
    double ry = 0.0;
    if (server->cursor_mode == DTWM_CURSOR_MOVE && server->grabbed_view == view && server->cursor) {
        rx = server->cursor->x;
        ry = server->cursor->y;
    } else if (view->mapped) {
        rx = (double)view->x + (double)(view->client_w > 0 ? view->client_w : 64) * 0.5;
        ry = (double)view->y + (double)(view->client_h > 0 ? view->client_h : 64) * 0.5;
    } else if (server->cursor) {
        rx = server->cursor->x;
        ry = server->cursor->y;
    }
    int dpi = dtwm_output_dpi_at(server, rx, ry);
    return dpi > 0 ? dpi : 96;
}

static double external_view_target_scale(const DtwmView *view) {
    if (!view || !view->server || view->kind != DTWM_VIEW_XDG || view->is_native_dpi) {
        return 1.0;
    }
    int dpi = dtwm_view_target_dpi(view);
    double s = (double)(dpi > 0 ? dpi : 96) / 96.0;
    if (s < 0.5) s = 0.5;
    if (s > 4.0) s = 4.0;
    return s;
}

typedef struct {
    struct wlr_color_manager_v1 *cm;
    enum wp_color_manager_v1_transfer_function tf;
    enum wp_color_manager_v1_primaries prim;
} DtwmPrefColorCtx;

static void notify_one_surface_color_iter(
    struct wlr_surface *surface, int sx, int sy, void *data
) {
    (void)sx;
    (void)sy;
    const DtwmPrefColorCtx *ctx = data;
    if (!surface || !ctx || !ctx->cm) return;
    struct wlr_image_description_v1_data desc = {
        .tf_named = ctx->tf,
        .primaries_named = ctx->prim,
    };
    wlr_color_manager_v1_set_surface_preferred_image_description(ctx->cm, surface, &desc);
}

static bool profile_spec_is_hdr10(const char *spec) {
    if (!spec || !spec[0]) return false;
    return strcasecmp(spec, "hdr10") == 0 ||
           strcasecmp(spec, "bt2020-pq") == 0 ||
           strcasecmp(spec, "bt2020") == 0;
}

static bool profile_spec_is_display_p3(const char *spec) {
    if (!spec || !spec[0]) return false;
    return strcasecmp(spec, "display-p3") == 0 || strcasecmp(spec, "p3") == 0;
}

static bool profile_spec_is_adobe_rgb(const char *spec) {
    if (!spec || !spec[0]) return false;
    return strcasecmp(spec, "adobe-rgb") == 0 || strcasecmp(spec, "adobergb") == 0;
}

static DtwmOutput *primary_or_first_output(const DtwmServer *server) {
    if (!server) return nullptr;
    DtwmOutput *o;
    wl_list_for_each(o, &server->outputs, link) {
        if (o->wlr_output && o->wlr_output->enabled) {
            return o;
        }
    }
    wl_list_for_each(o, &server->outputs, link) {
        return o;
    }
    return nullptr;
}

static void sync_surface_preferred_color_description(
    DtwmServer *server, struct wlr_surface *root_surf
) {
    if (!server || !server->color_manager || !root_surf) return;
    DtwmPrefColorCtx ctx = {
        .cm = server->color_manager,
        .tf = WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_SRGB,
        .prim = WP_COLOR_MANAGER_V1_PRIMARIES_SRGB,
    };
    /* Note: wlroots-0.19's get_information serializer only implements SRGB and
     * BT2020/ST2084_PQ in wlr_color_named_primaries / wlr_color_transfer_function
     * (aborting on DISPLAY_P3/GAMMA22 if a client calls get_information on the
     * preferred description), so advertise ST2084_PQ + BT2020 on HDR10 outputs
     * and SRGB + SRGB on SDR / ICC-LUT outputs. */
    const DtwmOutput *out = primary_or_first_output(server);
    if (out && out->color_profile_name[0] && profile_spec_is_hdr10(out->color_profile_name)) {
        ctx.tf = WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_ST2084_PQ;
        ctx.prim = WP_COLOR_MANAGER_V1_PRIMARIES_BT2020;
    }
    wlr_surface_for_each_surface(root_surf, notify_one_surface_color_iter, &ctx);
}

static void publish_color_profile_state_all(DtwmServer *server) {
    if (!server) return;
    char buf[4096];
    int pos = 0;
    buf[0] = '\0';
    DtwmOutput *o;
    wl_list_for_each(o, &server->outputs, link) {
        if (!o->wlr_output || !o->wlr_output->name) continue;
        const char *prof = o->color_profile_name[0] ? o->color_profile_name : "default";
        int n = snprintf(
            buf + pos, sizeof(buf) - (size_t)pos, "%s%s=%s",
            pos > 0 ? "," : "", o->wlr_output->name, prof
        );
        if (n > 0 && pos + n < (int)sizeof(buf)) {
            pos += n;
        }
    }
    dtwm_native_ipc_publish_prop(server, "_DT_COLOR_PROFILE_STATE", buf, (size_t)pos);
    if (server->xcb_conn && server->xcb_root != XCB_WINDOW_NONE) {
        xcb_intern_atom_cookie_t ck = xcb_intern_atom(
            server->xcb_conn, 0, strlen("_DT_COLOR_PROFILE_STATE"), "_DT_COLOR_PROFILE_STATE"
        );
        xcb_intern_atom_reply_t *rep = xcb_intern_atom_reply(server->xcb_conn, ck, nullptr);
        if (rep && rep->atom != XCB_ATOM_NONE) {
            xcb_change_property(
                server->xcb_conn, XCB_PROP_MODE_REPLACE, server->xcb_root,
                rep->atom, XCB_ATOM_STRING, 8, (uint32_t)pos, buf
            );
            xcb_flush(server->xcb_conn);
        }
        free(rep);
    }
}

static void publish_color_state_ipc(DtwmServer *server, struct wlr_surface *surf) {
    if (!server) return;
    uint32_t tf = 0, prim = 0, max_cll = 0, max_fall = 0;
    bool has_mdp = false;
    if (surf) {
        const struct wlr_image_description_v1_data *d =
            wlr_surface_get_image_description_v1_data(surf);
        if (d) {
            tf = d->tf_named;
            prim = d->primaries_named;
            max_cll = d->max_cll;
            max_fall = d->max_fall;
            has_mdp = d->has_mastering_display_primaries;
        }
    }
    unsigned int out_profiles = 0;
    const char *first_prof = "default";
    DtwmOutput *o;
    wl_list_for_each(o, &server->outputs, link) {
        if (o->color_transform || o->color_profile_name[0]) {
            if (out_profiles == 0 && o->color_profile_name[0]) {
                first_prof = o->color_profile_name;
            }
            if (o->color_transform) {
                out_profiles++;
            }
        }
    }
    unsigned int tm_surfaces = 0;
    DtwmView *v;
    wl_list_for_each(v, &server->views, link) {
        if (v->mapped && v->tonemap_active) {
            tm_surfaces++;
        }
    }
    const char *tm_backend = server->last_tonemap_backend[0]
                                 ? server->last_tonemap_backend
                                 : "none";
    char buf[2048];
    int n = snprintf(
        buf, sizeof(buf),
        "cm=%d;tf=%u;primaries=%u;mdp=%d;max_cll=%u;max_fall=%u;"
        "output_transforms=%u;profile=%s;tonemapped_surfaces=%u;tonemap_backend=%s;"
        "tm_sample_l=%06x;tm_sample_r=%06x",
        server->color_manager ? 1 : 0,
        tf, prim, has_mdp ? 1 : 0, max_cll, max_fall,
        out_profiles, first_prof, tm_surfaces, tm_backend,
        server->last_tonemap_sample_l & 0xffffffu,
        server->last_tonemap_sample_r & 0xffffffu
    );
    if (n > 0) {
        size_t len = (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1;
        dtwm_native_ipc_publish_prop(server, "_DT_WAYLAND_COLOR_STATE", buf, len);
    }
    publish_color_profile_state_all(server);
}

/* --- xdg-dialog-v1, wp-tearing-control-v1, and wp-fifo-v1 --- */

typedef struct {
    struct wl_list link;
    DtwmServer *server;
    struct wlr_xdg_dialog_v1 *dialog;
    struct wl_listener set_modal;
    struct wl_listener destroy;
} DtwmXdgDialog;

typedef struct {
    struct wl_list link;
    DtwmServer *server;
    struct wlr_tearing_control_v1 *control;
    struct wl_listener set_hint;
    struct wl_listener destroy;
} DtwmTearingControl;

typedef struct {
    bool set_barrier;
    bool wait_barrier;
} DtwmFifoSyncedState;

typedef struct {
    struct wl_list link;
    uint32_t seq;
} DtwmFifoLock;

typedef struct DtwmFifoSurface DtwmFifoSurface;

typedef struct {
    DtwmFifoSurface *fs;
    struct wl_resource *resource;
} DtwmFifoResource;

struct DtwmFifoSurface {
    struct wl_list link;
    DtwmServer *server;
    struct wlr_surface *surface;
    DtwmFifoResource *active_res;
    struct wlr_surface_synced synced;
    DtwmFifoSyncedState pending;
    DtwmFifoSyncedState current;
    bool barrier_active;
    struct wl_list wait_locks; /* DtwmFifoLock.link */
    struct wl_event_source *progress_timer;
    struct wl_listener client_commit;
    struct wl_listener surface_unmap;
    struct wl_listener surface_destroy;
};

static bool view_check_xdg_dialog_modal(const DtwmView *view) {
    if (!view || view->kind != DTWM_VIEW_XDG || !view->xdg_toplevel) {
        return false;
    }
    struct wlr_xdg_dialog_v1 *dlg =
        wlr_xdg_dialog_v1_try_from_wlr_xdg_toplevel(view->xdg_toplevel);
    return dlg && dlg->modal;
}

static DtwmView *find_parent_view_of(const DtwmServer *server, const DtwmView *child) {
    if (!server || !child) return nullptr;
    if (child->kind == DTWM_VIEW_XDG && child->xdg_toplevel && child->xdg_toplevel->parent) {
        struct wlr_xdg_toplevel *ptop = child->xdg_toplevel->parent;
        DtwmView *cand;
        wl_list_for_each(cand, &server->views, link) {
            if (cand != child && cand->kind == DTWM_VIEW_XDG && cand->xdg_toplevel == ptop) {
                return cand;
            }
        }
    } else if (child->kind == DTWM_VIEW_XWAYLAND && child->xwayland_surface &&
               child->xwayland_surface->parent) {
        struct wlr_xwayland_surface *pxw = child->xwayland_surface->parent;
        DtwmView *cand;
        wl_list_for_each(cand, &server->views, link) {
            if (cand != child && cand->kind == DTWM_VIEW_XWAYLAND &&
                cand->xwayland_surface == pxw) {
                return cand;
            }
        }
    }
    return nullptr;
}

static DtwmView *find_direct_modal_child(DtwmServer *server, DtwmView *parent) {
    if (!server || !parent) return nullptr;
    DtwmView *cand;
    wl_list_for_each(cand, &server->views, link) {
        if (cand == parent || !cand->mapped || cand->minimized ||
            !dtwm_view_visible_on_current_ws(cand)) {
            continue;
        }
        if ((cand->is_modal_dialog || view_check_xdg_dialog_modal(cand)) &&
            find_parent_view_of(server, cand) == parent) {
            return cand;
        }
    }
    return nullptr;
}

static DtwmView *find_active_modal_child(DtwmServer *server, DtwmView *parent) {
    if (!server || !parent) return nullptr;
    DtwmView *cur = parent;
    DtwmView *found = nullptr;
    for (int depth = 0; depth < 8; ++depth) {
        DtwmView *next = find_direct_modal_child(server, cur);
        if (!next || next == parent) {
            break;
        }
        found = next;
        cur = next;
    }
    return found;
}

static void center_modal_view_on_parent(DtwmView *view) {
    if (!view || !view->server) return;
    if (!view->is_modal_dialog && !view_check_xdg_dialog_modal(view)) {
        return;
    }
    DtwmView *pv = find_parent_view_of(view->server, view);
    if (!pv || !pv->mapped) {
        return;
    }
    int p_ow = 0, p_oh = 0, c_ow = 0, c_oh = 0;
    dtwm_view_outer_size(pv, &p_ow, &p_oh);
    dtwm_view_outer_size(view, &c_ow, &c_oh);
    if (p_ow <= 0 || p_oh <= 0 || c_ow <= 0 || c_oh <= 0) {
        return;
    }
    int nx = pv->x + (p_ow - c_ow) / 2;
    int ny = pv->y + (p_oh - c_oh) / 2;
    struct wlr_box ubox = {0};
    dtwm_get_usable_output_box(
        view->server, pv->x + p_ow * 0.5, pv->y + p_oh * 0.5, &ubox
    );
    if (ubox.width > 0 && ubox.height > 0) {
        if (nx + c_ow > ubox.x + ubox.width) nx = ubox.x + ubox.width - c_ow;
        if (ny + c_oh > ubox.y + ubox.height) ny = ubox.y + ubox.height - c_oh;
        if (nx < ubox.x) nx = ubox.x;
        if (ny < ubox.y) ny = ubox.y;
    }
    view->x = nx;
    view->y = ny;
    if (view->frame_tree) {
        wlr_scene_node_set_position(&view->frame_tree->node, view->x, view->y);
    }
    if (view->mapped && view->is_native_dpi) {
        dtwm_notify_native_dpi_view_pos(view, false);
    }
}

static void publish_presentation_state_ipc(DtwmServer *server) {
    if (!server) return;
    unsigned int modal_views = 0;
    DtwmView *v;
    wl_list_for_each(v, &server->views, link) {
        if (v->mapped && (v->is_modal_dialog || view_check_xdg_dialog_modal(v))) {
            modal_views++;
        }
    }
    unsigned int tearing_async = 0;
    if (server->tearing_control_mgr) {
        DtwmTearingControl *tc;
        wl_list_for_each(tc, &server->tearing_controls, link) {
            if (tc->control && tc->control->surface &&
                wlr_tearing_control_manager_v1_surface_hint_from_surface(
                    server->tearing_control_mgr, tc->control->surface
                ) == WP_TEARING_CONTROL_V1_PRESENTATION_HINT_ASYNC) {
                tearing_async++;
            }
        }
    }
    char buf[768];
    int n = snprintf(
        buf,
        sizeof(buf),
        "xdg_dialog=%d;modal_views=%u;tearing_mgr=%d;tearing_async=%u;tearing_flips=%u;"
        "fifo_mgr=%d;fifo_barriers=%u;fifo_waits=%u;"
        "commit_timing_mgr=%d;commit_timing_scheduled=%u;commit_timing_released=%u;"
        "ext_data_control=%d;ext_foreign_toplevel=%d;ext_toplevel_capture=%d;"
        "ext_toplevel_capture_frames=%u;"
        "toplevel_drag_mgr=%d;toplevel_drags=%u;"
        "scanout_candidates=%u;scanout_commits=%u;scanout_fallbacks=%u",
        server->xdg_wm_dialog ? 1 : 0,
        modal_views,
        server->tearing_control_mgr ? 1 : 0,
        tearing_async,
        server->tearing_flip_attempts,
        server->fifo_mgr_global ? 1 : 0,
        server->fifo_barrier_total,
        server->fifo_wait_total,
        server->commit_timing_mgr_global ? 1 : 0,
        server->commit_timing_scheduled_total,
        server->commit_timing_released_total,
        server->ext_data_control_enabled ? 1 : 0,
#ifdef HAVE_WLR_EXT_FOREIGN_TOPLEVEL_LIST_V1
        server->ext_foreign_toplevel_list ? 1 : 0,
#else
        0,
#endif
        server->ext_toplevel_capture_mgr_global ? 1 : 0,
        server->ext_toplevel_capture_frames,
        server->toplevel_drag_global ? 1 : 0,
        server->toplevel_drag_attach_total,
        server->scanout_candidates,
        server->scanout_commits,
        server->scanout_fallbacks
    );
    if (n > 0) {
        dtwm_native_ipc_publish_prop(server, "_DT_WAYLAND_PRESENTATION_STATE", buf, (size_t)n);
        if (server->xcb_conn && server->xcb_root != XCB_WINDOW_NONE) {
            xcb_intern_atom_cookie_t ck =
                xcb_intern_atom(server->xcb_conn, 0, strlen("_DT_WAYLAND_PRESENTATION_STATE"),
                                "_DT_WAYLAND_PRESENTATION_STATE");
            xcb_intern_atom_reply_t *rep = xcb_intern_atom_reply(server->xcb_conn, ck, nullptr);
            if (rep && rep->atom != XCB_ATOM_NONE) {
                xcb_change_property(
                    server->xcb_conn,
                    XCB_PROP_MODE_REPLACE,
                    server->xcb_root,
                    rep->atom,
                    XCB_ATOM_STRING,
                    8,
                    (uint32_t)n,
                    buf
                );
                xcb_flush(server->xcb_conn);
            }
            free(rep);
        }
    }
}

void dtwm_publish_presentation_state(DtwmServer *server) {
    publish_presentation_state_ipc(server);
}

static void sync_all_modal_dialogs(DtwmServer *server) {
    if (!server) return;
    DtwmView *v;
    wl_list_for_each(v, &server->views, link) {
        if (v->kind == DTWM_VIEW_XDG && v->xdg_toplevel) {
            bool want_modal = view_check_xdg_dialog_modal(v);
            if (want_modal != v->is_modal_dialog) {
                if (want_modal) {
                    if (!v->modal_saved_btns_valid) {
                        v->modal_has_min_saved = v->has_min_btn;
                        v->modal_has_max_saved = v->has_max_btn;
                        v->modal_saved_btns_valid = true;
                    }
                    v->is_modal_dialog = true;
                    v->has_min_btn = false;
                    v->has_max_btn = false;
                } else {
                    v->is_modal_dialog = false;
                    if (v->modal_saved_btns_valid) {
                        v->has_min_btn = v->modal_has_min_saved;
                        v->has_max_btn = v->modal_has_max_saved;
                    }
                }
                if (v->mapped) {
                    dtwm_view_update_frame(v);
                }
            }
        }
    }
    wl_list_for_each(v, &server->views, link) {
        if (!v->frame_tree || !v->modal_dim_rect) continue;
        DtwmView *mc = (v->mapped && !v->minimized && dtwm_view_visible_on_current_ws(v))
                           ? find_direct_modal_child(server, v)
                           : nullptr;
        bool want_dim = (mc != nullptr && v->client_w > 0 && v->client_h > 0);
        if (want_dim) {
            int l = 0, t = 0, r = 0, b = 0;
            dtwm_view_insets(v, &l, &t, &r, &b);
            wlr_scene_rect_set_size(v->modal_dim_rect, v->client_w, v->client_h);
            wlr_scene_node_set_position(&v->modal_dim_rect->node, l, t);
            if (mc->frame_tree) {
                wlr_scene_node_raise_to_top(&mc->frame_tree->node);
            }
        }
        wlr_scene_node_set_enabled(&v->modal_dim_rect->node, want_dim);
    }
    publish_presentation_state_ipc(server);
}

static void handle_xdg_dialog_set_modal(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmXdgDialog *xd = wl_container_of(listener, xd, set_modal);
    if (!xd || !xd->server || !xd->dialog) return;
    DtwmServer *server = xd->server;
    DtwmView *target = nullptr;
    DtwmView *v;
    wl_list_for_each(v, &server->views, link) {
        if (v->kind == DTWM_VIEW_XDG && v->xdg_toplevel == xd->dialog->xdg_toplevel) {
            target = v;
            break;
        }
    }
    sync_all_modal_dialogs(server);
    if (target && xd->dialog->modal && target->mapped) {
        center_modal_view_on_parent(target);
        if (dtwm_view_visible_on_current_ws(target)) {
            focus_view(server, target, view_wlr_surface(target));
        }
    }
    schedule_all_outputs_frame(server);
}

static void handle_xdg_dialog_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmXdgDialog *xd = wl_container_of(listener, xd, destroy);
    DtwmServer *server = xd->server;
    wl_list_remove(&xd->set_modal.link);
    wl_list_remove(&xd->destroy.link);
    wl_list_remove(&xd->link);
    free(xd);
    if (server && !server->shutting_down) {
        sync_all_modal_dialogs(server);
    }
}

static void handle_new_xdg_dialog(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, new_xdg_dialog);
    struct wlr_xdg_dialog_v1 *dialog = data;
    DtwmXdgDialog *xd = calloc(1, sizeof(*xd));
    if (!xd) return;
    xd->server = server;
    xd->dialog = dialog;
    xd->set_modal.notify = handle_xdg_dialog_set_modal;
    wl_signal_add(&dialog->events.set_modal, &xd->set_modal);
    xd->destroy.notify = handle_xdg_dialog_destroy;
    wl_signal_add(&dialog->events.destroy, &xd->destroy);
    wl_list_insert(&server->xdg_dialogs, &xd->link);
    sync_all_modal_dialogs(server);
}

static void handle_tearing_set_hint(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmTearingControl *tc = wl_container_of(listener, tc, set_hint);
    if (tc && tc->server && !tc->server->shutting_down) {
        publish_presentation_state_ipc(tc->server);
        schedule_all_outputs_frame(tc->server);
    }
}

static void handle_tearing_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmTearingControl *tc = wl_container_of(listener, tc, destroy);
    DtwmServer *server = tc->server;
    wl_list_remove(&tc->set_hint.link);
    wl_list_remove(&tc->destroy.link);
    wl_list_remove(&tc->link);
    free(tc);
    if (server && !server->shutting_down) {
        publish_presentation_state_ipc(server);
    }
}

static void handle_new_tearing_control(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, new_tearing_control);
    struct wlr_tearing_control_v1 *control = data;
    DtwmTearingControl *tc = calloc(1, sizeof(*tc));
    if (!tc) return;
    tc->server = server;
    tc->control = control;
    tc->set_hint.notify = handle_tearing_set_hint;
    wl_signal_add(&control->events.set_hint, &tc->set_hint);
    tc->destroy.notify = handle_tearing_destroy;
    wl_signal_add(&control->events.destroy, &tc->destroy);
    wl_list_insert(&server->tearing_controls, &tc->link);
    publish_presentation_state_ipc(server);
}

static bool output_wants_tearing_flip(DtwmOutput *output) {
    if (!output || !output->server || !output->server->tearing_control_mgr) {
        return false;
    }
    DtwmServer *server = output->server;
    DtwmTearingControl *tc;
    wl_list_for_each(tc, &server->tearing_controls, link) {
        if (!tc->control || !tc->control->surface || !tc->control->surface->mapped) {
            continue;
        }
        if (wlr_tearing_control_manager_v1_surface_hint_from_surface(
                server->tearing_control_mgr, tc->control->surface
            ) == WP_TEARING_CONTROL_V1_PRESENTATION_HINT_ASYNC) {
            return true;
        }
    }
    return false;
}

static void fifo_synced_init_state(void *state) {
    DtwmFifoSyncedState *st = state;
    st->set_barrier = false;
    st->wait_barrier = false;
}

static void fifo_synced_move_state(void *dst_v, void *src_v) {
    DtwmFifoSyncedState *dst = dst_v;
    DtwmFifoSyncedState *src = src_v;
    *dst = *src;
    src->set_barrier = false;
    src->wait_barrier = false;
}

static void fifo_release_one_latch(DtwmFifoSurface *fs) {
    if (!fs) return;
    fs->barrier_active = false;
    while (!fs->barrier_active && !wl_list_empty(&fs->wait_locks)) {
        DtwmFifoLock *lk = wl_container_of(fs->wait_locks.next, lk, link);
        wl_list_remove(&lk->link);
        uint32_t seq = lk->seq;
        free(lk);
        if (fs->surface) {
            wlr_surface_unlock_cached(fs->surface, seq);
        }
    }
    if ((fs->barrier_active || !wl_list_empty(&fs->wait_locks)) && fs->progress_timer) {
        wl_event_source_timer_update(fs->progress_timer, 32);
    } else if (fs->progress_timer) {
        wl_event_source_timer_update(fs->progress_timer, 0);
    }
}

static void fifo_synced_commit(struct wlr_surface_synced *synced) {
    DtwmFifoSurface *fs = wl_container_of(synced, fs, synced);
    if (!fs || !fs->server) return;
    if (fs->current.set_barrier) {
        fs->current.set_barrier = false;
        fs->barrier_active = true;
        fs->server->fifo_barrier_total++;
        if (fs->progress_timer) {
            wl_event_source_timer_update(fs->progress_timer, 32);
        }
        schedule_all_outputs_frame(fs->server);
        publish_presentation_state_ipc(fs->server);
    }
}

static const struct wlr_surface_synced_impl g_fifo_synced_impl = {
    .state_size = sizeof(DtwmFifoSyncedState),
    .init_state = fifo_synced_init_state,
    .move_state = fifo_synced_move_state,
    .commit = fifo_synced_commit,
};

static int handle_fifo_progress_timer(void *data) {
    DtwmFifoSurface *fs = data;
    if (fs && (fs->barrier_active || !wl_list_empty(&fs->wait_locks))) {
        fifo_release_one_latch(fs);
    }
    return 0;
}

static void handle_fifo_surface_client_commit(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmFifoSurface *fs = wl_container_of(listener, fs, client_commit);
    if (!fs || !fs->surface || !fs->server) return;
    if (!fs->pending.wait_barrier) return;
    struct wlr_subsurface *sub = wlr_subsurface_try_from_wlr_surface(fs->surface);
    if (sub && sub->synchronized) {
        /* Spec: constraint must be ignored if subsurface is in synchronized mode */
        return;
    }
    if (!fs->surface->mapped) {
        /* Unmapped/occluded surface: do not block initial map commits */
        return;
    }
    if (fs->barrier_active || !wl_list_empty(&fs->wait_locks)) {
        DtwmFifoLock *lk = calloc(1, sizeof(*lk));
        if (!lk) return;
        lk->seq = wlr_surface_lock_pending(fs->surface);
        wl_list_insert(fs->wait_locks.prev, &lk->link);
        fs->server->fifo_wait_total++;
        if (fs->progress_timer) {
            wl_event_source_timer_update(fs->progress_timer, 32);
        }
        schedule_all_outputs_frame(fs->server);
        publish_presentation_state_ipc(fs->server);
    }
}

static void handle_fifo_surface_unmap(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmFifoSurface *fs = wl_container_of(listener, fs, surface_unmap);
    if (!fs) return;
    fs->barrier_active = false;
    DtwmFifoLock *lk, *tmp;
    wl_list_for_each_safe(lk, tmp, &fs->wait_locks, link) {
        wl_list_remove(&lk->link);
        uint32_t seq = lk->seq;
        free(lk);
        if (fs->surface) {
            wlr_surface_unlock_cached(fs->surface, seq);
        }
    }
    if (fs->progress_timer) {
        wl_event_source_timer_update(fs->progress_timer, 0);
    }
}

static void fifo_surface_destroy_internal(DtwmFifoSurface *fs) {
    if (!fs) return;
    if (fs->active_res) {
        fs->active_res->fs = nullptr;
        fs->active_res = nullptr;
    }
    DtwmFifoLock *lk, *tmp;
    wl_list_for_each_safe(lk, tmp, &fs->wait_locks, link) {
        wl_list_remove(&lk->link);
        free(lk);
    }
    if (fs->progress_timer) {
        wl_event_source_remove(fs->progress_timer);
        fs->progress_timer = nullptr;
    }
    wl_list_remove(&fs->client_commit.link);
    wl_list_remove(&fs->surface_unmap.link);
    wl_list_remove(&fs->surface_destroy.link);
    wlr_surface_synced_finish(&fs->synced);
    wl_list_remove(&fs->link);
    free(fs);
}

static void handle_fifo_surface_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmFifoSurface *fs = wl_container_of(listener, fs, surface_destroy);
    fifo_surface_destroy_internal(fs);
}

static void fifo_latch_output_frame(DtwmServer *server) {
    if (!server) return;
    DtwmFifoSurface *fs, *tmp;
    wl_list_for_each_safe(fs, tmp, &server->fifo_surfaces, link) {
        if (fs->barrier_active || !wl_list_empty(&fs->wait_locks)) {
            fifo_release_one_latch(fs);
        }
    }
}

static void fifo_finish_all(DtwmServer *server) {
    if (!server) return;
    DtwmFifoSurface *fs, *tmp;
    wl_list_for_each_safe(fs, tmp, &server->fifo_surfaces, link) {
        fifo_surface_destroy_internal(fs);
    }
    if (server->fifo_mgr_global) {
        wl_global_destroy(server->fifo_mgr_global);
        server->fifo_mgr_global = nullptr;
    }
}

static void wp_fifo_handle_set_barrier(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    DtwmFifoResource *fres = wl_resource_get_user_data(resource);
    if (!fres || !fres->fs || !fres->fs->surface) {
        wl_resource_post_error(
            resource, WP_FIFO_V1_ERROR_SURFACE_DESTROYED, "wl_surface was destroyed"
        );
        return;
    }
    fres->fs->pending.set_barrier = true;
}

static void wp_fifo_handle_wait_barrier(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    DtwmFifoResource *fres = wl_resource_get_user_data(resource);
    if (!fres || !fres->fs || !fres->fs->surface) {
        wl_resource_post_error(
            resource, WP_FIFO_V1_ERROR_SURFACE_DESTROYED, "wl_surface was destroyed"
        );
        return;
    }
    fres->fs->pending.wait_barrier = true;
}

static void wp_fifo_handle_destroy(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static const struct wp_fifo_v1_interface g_wp_fifo_impl = {
    .set_barrier = wp_fifo_handle_set_barrier,
    .wait_barrier = wp_fifo_handle_wait_barrier,
    .destroy = wp_fifo_handle_destroy,
};

static void wp_fifo_resource_destroy(struct wl_resource *resource) {
    DtwmFifoResource *fres = wl_resource_get_user_data(resource);
    if (!fres) return;
    if (fres->fs && fres->fs->active_res == fres) {
        fres->fs->active_res = nullptr;
    }
    free(fres);
}

static DtwmFifoSurface *find_or_create_fifo_surface(
    DtwmServer *server, struct wlr_surface *surface
) {
    DtwmFifoSurface *fs;
    wl_list_for_each(fs, &server->fifo_surfaces, link) {
        if (fs->surface == surface) {
            return fs;
        }
    }
    fs = calloc(1, sizeof(*fs));
    if (!fs) return nullptr;
    fs->server = server;
    fs->surface = surface;
    wl_list_init(&fs->wait_locks);
    if (!wlr_surface_synced_init(
            &fs->synced, surface, &g_fifo_synced_impl, &fs->pending, &fs->current
        )) {
        free(fs);
        return nullptr;
    }
    struct wl_event_loop *ev_loop = wl_display_get_event_loop(server->wl_display);
    if (ev_loop) {
        fs->progress_timer = wl_event_loop_add_timer(ev_loop, handle_fifo_progress_timer, fs);
    }
    fs->client_commit.notify = handle_fifo_surface_client_commit;
    wl_signal_add(&surface->events.client_commit, &fs->client_commit);
    fs->surface_unmap.notify = handle_fifo_surface_unmap;
    wl_signal_add(&surface->events.unmap, &fs->surface_unmap);
    fs->surface_destroy.notify = handle_fifo_surface_destroy;
    wl_signal_add(&surface->events.destroy, &fs->surface_destroy);
    wl_list_insert(&server->fifo_surfaces, &fs->link);
    return fs;
}

static void wp_fifo_mgr_handle_destroy(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void wp_fifo_mgr_handle_get_fifo(
    struct wl_client *client,
    struct wl_resource *mgr_resource,
    uint32_t id,
    struct wl_resource *surface_resource
) {
    DtwmServer *server = wl_resource_get_user_data(mgr_resource);
    struct wlr_surface *surface = wlr_surface_from_resource(surface_resource);
    if (!server || !surface) {
        wl_client_post_no_memory(client);
        return;
    }
    DtwmFifoSurface *fs = find_or_create_fifo_surface(server, surface);
    if (!fs) {
        wl_client_post_no_memory(client);
        return;
    }
    if (fs->active_res != nullptr) {
        wl_resource_post_error(
            mgr_resource,
            WP_FIFO_MANAGER_V1_ERROR_ALREADY_EXISTS,
            "wp_fifo_v1 already exists for wl_surface"
        );
        return;
    }
    DtwmFifoResource *fres = calloc(1, sizeof(*fres));
    if (!fres) {
        wl_client_post_no_memory(client);
        return;
    }
    struct wl_resource *res =
        wl_resource_create(client, &wp_fifo_v1_interface, wl_resource_get_version(mgr_resource), id);
    if (!res) {
        free(fres);
        wl_client_post_no_memory(client);
        return;
    }
    fres->fs = fs;
    fres->resource = res;
    fs->active_res = fres;
    wl_resource_set_implementation(res, &g_wp_fifo_impl, fres, wp_fifo_resource_destroy);
}

static const struct wp_fifo_manager_v1_interface g_wp_fifo_mgr_impl = {
    .destroy = wp_fifo_mgr_handle_destroy,
    .get_fifo = wp_fifo_mgr_handle_get_fifo,
};

static void bind_fifo_manager(
    struct wl_client *client, void *data, uint32_t version, uint32_t id
) {
    DtwmServer *server = data;
    struct wl_resource *res = wl_resource_create(
        client, &wp_fifo_manager_v1_interface, version < 1 ? version : 1, id
    );
    if (!res) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(res, &g_wp_fifo_mgr_impl, server, nullptr);
}

/* -------------------------------------------------------------------------
 * wp-commit-timing-v1 (precise frame-timestamp scheduling)
 * ------------------------------------------------------------------------- */
typedef struct {
    struct wl_list link;
    uint32_t seq;
    int64_t target_ns;
} DtwmCommitTimingLock;

typedef struct DtwmCommitTimingSurface {
    struct wl_list link;
    DtwmServer *server;
    struct wlr_surface *surface;
    struct wl_resource *timer_resource;
    bool has_pending_ts;
    int64_t pending_target_ns;
    struct wl_list locks;
    struct wl_event_source *release_timer;
    struct wl_listener client_commit;
    struct wl_listener surface_unmap;
    struct wl_listener surface_destroy;
} DtwmCommitTimingSurface;

typedef struct {
    DtwmCommitTimingSurface *cts;
} DtwmCommitTimerResource;

static int64_t monotonic_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

static void commit_timing_rearm_timer(DtwmCommitTimingSurface *cts) {
    if (!cts || !cts->release_timer) return;
    if (wl_list_empty(&cts->locks)) {
        wl_event_source_timer_update(cts->release_timer, 0);
        return;
    }
    DtwmCommitTimingLock *head = wl_container_of(cts->locks.next, head, link);
    int64_t now_ns = monotonic_now_ns();
    int64_t delta_ns = head->target_ns - now_ns;
    int delay_ms = 1;
    if (delta_ns > 0) {
        int64_t ms = (delta_ns + 999999LL) / 1000000LL;
        if (ms > 10000) ms = 10000;
        if (ms < 1) ms = 1;
        delay_ms = (int)ms;
    }
    wl_event_source_timer_update(cts->release_timer, delay_ms);
}

static int handle_commit_timing_timer(void *data) {
    DtwmCommitTimingSurface *cts = data;
    if (!cts || !cts->server) return 0;
    int64_t now_ns = monotonic_now_ns();
    bool released = false;
    DtwmCommitTimingLock *lk, *tmp;
    wl_list_for_each_safe(lk, tmp, &cts->locks, link) {
        if (lk->target_ns <= now_ns + 1000000LL) {
            wl_list_remove(&lk->link);
            uint32_t seq = lk->seq;
            free(lk);
            if (cts->surface) {
                wlr_surface_unlock_cached(cts->surface, seq);
            }
            cts->server->commit_timing_released_total++;
            released = true;
        } else {
            break;
        }
    }
    if (released) {
        schedule_all_outputs_frame(cts->server);
        publish_presentation_state_ipc(cts->server);
    }
    commit_timing_rearm_timer(cts);
    return 0;
}

static void commit_timing_unlock_all(DtwmCommitTimingSurface *cts) {
    if (!cts) return;
    DtwmCommitTimingLock *lk, *tmp;
    wl_list_for_each_safe(lk, tmp, &cts->locks, link) {
        wl_list_remove(&lk->link);
        uint32_t seq = lk->seq;
        free(lk);
        if (cts->surface) {
            wlr_surface_unlock_cached(cts->surface, seq);
        }
        if (cts->server) {
            cts->server->commit_timing_released_total++;
        }
    }
    if (cts->release_timer) {
        wl_event_source_timer_update(cts->release_timer, 0);
    }
}

static void handle_commit_timing_client_commit(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmCommitTimingSurface *cts = wl_container_of(listener, cts, client_commit);
    if (!cts || !cts->surface || !cts->server || !cts->has_pending_ts) return;

    int64_t target_ns = cts->pending_target_ns;
    cts->has_pending_ts = false;
    cts->pending_target_ns = 0;

    int64_t now_ns = monotonic_now_ns();
    if (target_ns <= now_ns && wl_list_empty(&cts->locks)) {
        /* Target time already passed: allow immediate presentation */
        cts->server->commit_timing_scheduled_total++;
        cts->server->commit_timing_released_total++;
        publish_presentation_state_ipc(cts->server);
        return;
    }

    /* Cap maximum hold to 10s so a buggy client cannot wedge surface state */
    if (target_ns > now_ns && target_ns - now_ns > 10000000000LL) {
        target_ns = now_ns + 10000000000LL;
    }
    DtwmCommitTimingLock *lk = calloc(1, sizeof(*lk));
    if (!lk) return;
    lk->seq = wlr_surface_lock_pending(cts->surface);
    lk->target_ns = target_ns;
    wl_list_insert(cts->locks.prev, &lk->link);
    cts->server->commit_timing_scheduled_total++;
    commit_timing_rearm_timer(cts);
    publish_presentation_state_ipc(cts->server);
}

static void handle_commit_timing_unmap(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmCommitTimingSurface *cts = wl_container_of(listener, cts, surface_unmap);
    commit_timing_unlock_all(cts);
}

static void commit_timing_surface_destroy_internal(DtwmCommitTimingSurface *cts) {
    if (!cts) return;
    commit_timing_unlock_all(cts);
    if (cts->release_timer) {
        wl_event_source_remove(cts->release_timer);
        cts->release_timer = nullptr;
    }
    if (cts->timer_resource) {
        DtwmCommitTimerResource *ctr = wl_resource_get_user_data(cts->timer_resource);
        if (ctr) ctr->cts = nullptr;
        cts->timer_resource = nullptr;
    }
    wl_list_remove(&cts->client_commit.link);
    wl_list_remove(&cts->surface_unmap.link);
    wl_list_remove(&cts->surface_destroy.link);
    wl_list_remove(&cts->link);
    free(cts);
}

static void handle_commit_timing_surface_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmCommitTimingSurface *cts = wl_container_of(listener, cts, surface_destroy);
    cts->surface = nullptr;
    commit_timing_surface_destroy_internal(cts);
}

static void commit_timing_finish_all(DtwmServer *server) {
    if (!server) return;
    DtwmCommitTimingSurface *cts, *tmp;
    wl_list_for_each_safe(cts, tmp, &server->commit_timing_surfaces, link) {
        commit_timing_surface_destroy_internal(cts);
    }
    if (server->commit_timing_mgr_global) {
        wl_global_destroy(server->commit_timing_mgr_global);
        server->commit_timing_mgr_global = nullptr;
    }
}

static void wp_commit_timer_handle_set_timestamp(
    struct wl_client *client,
    struct wl_resource *resource,
    uint32_t tv_sec_hi,
    uint32_t tv_sec_lo,
    uint32_t tv_nsec
) {
    (void)client;
    DtwmCommitTimerResource *ctr = wl_resource_get_user_data(resource);
    if (!ctr || !ctr->cts || !ctr->cts->surface) {
        wl_resource_post_error(
            resource,
            WP_COMMIT_TIMER_V1_ERROR_SURFACE_DESTROYED,
            "wl_surface was destroyed"
        );
        return;
    }
    if (tv_nsec >= 1000000000u) {
        wl_resource_post_error(
            resource,
            WP_COMMIT_TIMER_V1_ERROR_INVALID_TIMESTAMP,
            "tv_nsec must be < 1000000000"
        );
        return;
    }
    if (ctr->cts->has_pending_ts) {
        wl_resource_post_error(
            resource,
            WP_COMMIT_TIMER_V1_ERROR_TIMESTAMP_EXISTS,
            "timestamp already set for pending commit"
        );
        return;
    }
    uint64_t sec = ((uint64_t)tv_sec_hi << 32) | (uint64_t)tv_sec_lo;
    if (sec >= (uint64_t)(INT64_MAX / 1000000000LL)) {
        ctr->cts->pending_target_ns = INT64_MAX;
    } else {
        ctr->cts->pending_target_ns = (int64_t)(sec * 1000000000ULL + (uint64_t)tv_nsec);
    }
    ctr->cts->has_pending_ts = true;
}

static void wp_commit_timer_handle_destroy(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static const struct wp_commit_timer_v1_interface g_wp_commit_timer_impl = {
    .set_timestamp = wp_commit_timer_handle_set_timestamp,
    .destroy = wp_commit_timer_handle_destroy,
};

static void wp_commit_timer_resource_destroy(struct wl_resource *resource) {
    DtwmCommitTimerResource *ctr = wl_resource_get_user_data(resource);
    if (!ctr) return;
    if (ctr->cts && ctr->cts->timer_resource == resource) {
        ctr->cts->timer_resource = nullptr;
    }
    free(ctr);
}

static DtwmCommitTimingSurface *find_or_create_commit_timing_surface(
    DtwmServer *server, struct wlr_surface *surface
) {
    DtwmCommitTimingSurface *cts;
    wl_list_for_each(cts, &server->commit_timing_surfaces, link) {
        if (cts->surface == surface) return cts;
    }
    cts = calloc(1, sizeof(*cts));
    if (!cts) return nullptr;
    cts->server = server;
    cts->surface = surface;
    wl_list_init(&cts->locks);
    struct wl_event_loop *ev_loop = wl_display_get_event_loop(server->wl_display);
    if (ev_loop) {
        cts->release_timer = wl_event_loop_add_timer(ev_loop, handle_commit_timing_timer, cts);
    }
    cts->client_commit.notify = handle_commit_timing_client_commit;
    wl_signal_add(&surface->events.client_commit, &cts->client_commit);
    cts->surface_unmap.notify = handle_commit_timing_unmap;
    wl_signal_add(&surface->events.unmap, &cts->surface_unmap);
    cts->surface_destroy.notify = handle_commit_timing_surface_destroy;
    wl_signal_add(&surface->events.destroy, &cts->surface_destroy);
    wl_list_insert(&server->commit_timing_surfaces, &cts->link);
    return cts;
}

static void wp_commit_timing_mgr_destroy(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void wp_commit_timing_mgr_get_timer(
    struct wl_client *client,
    struct wl_resource *mgr_res,
    uint32_t id,
    struct wl_resource *surface_res
) {
    DtwmServer *server = wl_resource_get_user_data(mgr_res);
    struct wlr_surface *surface = wlr_surface_from_resource(surface_res);
    if (!server || !surface) {
        wl_client_post_no_memory(client);
        return;
    }
    DtwmCommitTimingSurface *cts = find_or_create_commit_timing_surface(server, surface);
    if (!cts) {
        wl_client_post_no_memory(client);
        return;
    }
    if (cts->timer_resource) {
        wl_resource_post_error(
            mgr_res,
            WP_COMMIT_TIMING_MANAGER_V1_ERROR_COMMIT_TIMER_EXISTS,
            "wp_commit_timer_v1 already exists for wl_surface"
        );
        return;
    }
    DtwmCommitTimerResource *ctr = calloc(1, sizeof(*ctr));
    if (!ctr) {
        wl_client_post_no_memory(client);
        return;
    }
    struct wl_resource *res = wl_resource_create(
        client, &wp_commit_timer_v1_interface, wl_resource_get_version(mgr_res), id
    );
    if (!res) {
        free(ctr);
        wl_client_post_no_memory(client);
        return;
    }
    ctr->cts = cts;
    cts->timer_resource = res;
    wl_resource_set_implementation(res, &g_wp_commit_timer_impl, ctr, wp_commit_timer_resource_destroy);
}

static const struct wp_commit_timing_manager_v1_interface g_wp_commit_timing_mgr_impl = {
    .destroy = wp_commit_timing_mgr_destroy,
    .get_timer = wp_commit_timing_mgr_get_timer,
};

static void bind_commit_timing_manager(
    struct wl_client *client, void *data, uint32_t version, uint32_t id
) {
    DtwmServer *server = data;
    struct wl_resource *res = wl_resource_create(
        client, &wp_commit_timing_manager_v1_interface, version < 1 ? version : 1, id
    );
    if (!res) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(res, &g_wp_commit_timing_mgr_impl, server, nullptr);
}

static void notify_one_surface_scale_iter(
    struct wlr_surface *surface, int sx, int sy, void *data
) {
    (void)sx;
    (void)sy;
    const double *sp = data;
    if (!surface || !sp) return;
    double s = *sp;
    wlr_fractional_scale_v1_notify_scale(surface, s);
    int bscale = (int)ceil(s - 1e-4);
    if (bscale < 1) bscale = 1;
    wlr_surface_set_preferred_buffer_scale(surface, bscale);
}

static void notify_surface_tree_scale(struct wlr_surface *root_surf, double scale) {
    if (!root_surf) return;
    wlr_surface_for_each_surface(root_surf, notify_one_surface_scale_iter, &scale);
}

static wlr_scene_buffer_point_accepts_input_func_t g_orig_scene_surface_accepts_input = nullptr;

static bool external_surface_point_accepts_input(
    struct wlr_scene_buffer *sbuf, double *sx, double *sy
) {
    if (!sbuf || !sx || !sy) return false;
    struct wlr_scene_surface *ssurf = wlr_scene_surface_try_from_buffer(sbuf);
    if (!ssurf || !ssurf->surface) return false;

    double s = 1.0;
    struct wlr_scene_tree *tree = sbuf->node.parent;
    while (tree && !tree->node.data) {
        tree = tree->node.parent;
    }
    if (tree && tree->node.data) {
        const DtwmView *v = tree->node.data;
        if (v->kind == DTWM_VIEW_XDG && !v->is_native_dpi && v->external_client_scale > 0.25) {
            s = v->external_client_scale;
        }
    }

    double lsx = (*sx) / s;
    double lsy = (*sy) / s;
    if (g_orig_scene_surface_accepts_input) {
        if (!g_orig_scene_surface_accepts_input(sbuf, &lsx, &lsy)) {
            return false;
        }
    } else if (!wlr_surface_point_accepts_input(ssurf->surface, lsx, lsy)) {
        return false;
    }
    *sx = lsx;
    *sy = lsy;
    return true;
}

static void sync_external_scene_tree_recursive(
    struct wlr_scene_tree *tree, double scale, int max_log_w, int max_log_h, bool is_root_toplevel
) {
    if (!tree) return;
    struct wlr_scene_node *node;
    wl_list_for_each(node, &tree->children, link) {
        if (node->type == WLR_SCENE_NODE_BUFFER) {
            struct wlr_scene_buffer *sbuf = wlr_scene_buffer_from_node(node);
            struct wlr_scene_surface *ssurf = wlr_scene_surface_try_from_buffer(sbuf);
            if (ssurf && ssurf->surface) {
                while (!wl_list_empty(&sbuf->events.outputs_update.listener_list)) {
                    struct wl_list *elm = sbuf->events.outputs_update.listener_list.next;
                    wl_list_remove(elm);
                    wl_list_init(elm);
                }
                if (sbuf->point_accepts_input &&
                    sbuf->point_accepts_input != external_surface_point_accepts_input &&
                    !g_orig_scene_surface_accepts_input) {
                    g_orig_scene_surface_accepts_input = sbuf->point_accepts_input;
                }
                sbuf->point_accepts_input = external_surface_point_accepts_input;

                int lw = ssurf->surface->current.width;
                int lh = ssurf->surface->current.height;
                struct wlr_subsurface *sub = wlr_subsurface_try_from_wlr_surface(ssurf->surface);
                if (sub && node->parent) {
                    wlr_scene_node_set_position(
                        &node->parent->node,
                        (int)lround((double)sub->current.x * scale),
                        (int)lround((double)sub->current.y * scale)
                    );
                } else if (is_root_toplevel) {
                    if (max_log_w > 0 && lw > max_log_w) lw = max_log_w;
                    if (max_log_h > 0 && lh > max_log_h) lh = max_log_h;
                }
                if (lw > 0 && lh > 0) {
                    int dw = (int)lround((double)lw * scale);
                    int dh = (int)lround((double)lh * scale);
                    if (dw < 1) dw = 1;
                    if (dh < 1) dh = 1;
                    wlr_scene_buffer_set_dest_size(sbuf, dw, dh);
                }
            }
        } else if (node->type == WLR_SCENE_NODE_TREE) {
            struct wlr_scene_tree *child_tree = wlr_scene_tree_from_node(node);
            sync_external_scene_tree_recursive(
                child_tree, scale, max_log_w, max_log_h, is_root_toplevel
            );
        }
    }
}

void dtwm_sync_external_view_scene(DtwmView *view) {
    if (!view || view->kind != DTWM_VIEW_XDG || view->is_native_dpi || !view->xdg_toplevel) {
        return;
    }
    double s = view->external_client_scale > 0.25 ? view->external_client_scale : 1.0;
    int max_log_w = 0, max_log_h = 0;
    if (view->decorated && view->client_w > 0 && view->client_h > 0) {
        max_log_w = (int)lround((double)view->client_w / s);
        max_log_h = (int)lround((double)view->client_h / s);
    }
    if (view->content_tree) {
        struct wlr_box geo = view->xdg_toplevel->base->geometry;
        if (!wl_list_empty(&view->content_tree->children)) {
            struct wlr_scene_node *first =
                wl_container_of(view->content_tree->children.next, first, link);
            if (first->type == WLR_SCENE_NODE_TREE) {
                wlr_scene_node_set_position(
                    first,
                    -(int)lround((double)geo.x * s),
                    -(int)lround((double)geo.y * s)
                );
            }
        }
        sync_external_scene_tree_recursive(view->content_tree, s, max_log_w, max_log_h, true);
    }
    if (view->server) {
        DtwmPopup *popup;
        wl_list_for_each(popup, &view->server->popups, link) {
            if (popup->owner_view == view && popup->scene_tree && popup->xdg_popup) {
                struct wlr_box pgeo = popup->xdg_popup->current.geometry;
                int px = pgeo.x;
                int py = pgeo.y;
                if (popup->xdg_popup->parent) {
                    struct wlr_xdg_surface *pxdg =
                        wlr_xdg_surface_try_from_wlr_surface(popup->xdg_popup->parent);
                    if (pxdg && pxdg->role == WLR_XDG_SURFACE_ROLE_POPUP && pxdg->popup) {
                        px += pxdg->popup->current.geometry.x - pxdg->geometry.x;
                        py += pxdg->popup->current.geometry.y - pxdg->geometry.y;
                    } else if (pxdg) {
                        px -= pxdg->geometry.x;
                        py -= pxdg->geometry.y;
                    }
                }
                wlr_scene_node_set_position(
                    &popup->scene_tree->node,
                    (int)lround((double)px * s),
                    (int)lround((double)py * s)
                );
                if (!wl_list_empty(&popup->scene_tree->children)) {
                    struct wlr_scene_node *pfirst =
                        wl_container_of(popup->scene_tree->children.next, pfirst, link);
                    if (pfirst->type == WLR_SCENE_NODE_TREE) {
                        struct wlr_box bgeo = popup->xdg_popup->base->geometry;
                        wlr_scene_node_set_position(
                            pfirst,
                            -(int)lround((double)bgeo.x * s),
                            -(int)lround((double)bgeo.y * s)
                        );
                    }
                }
                sync_external_scene_tree_recursive(popup->scene_tree, s, 0, 0, false);
            }
        }
    }
}

static uint32_t send_xdg_toplevel_size_for_view(DtwmView *view, int phys_w, int phys_h) {
    if (!view || !view->xdg_toplevel) return 0;
    int lw = phys_w;
    int lh = phys_h;
    if (!view->is_native_dpi && view->external_client_scale > 0.25) {
        if (phys_w > 0) {
            lw = (int)lround((double)phys_w / view->external_client_scale);
            if (lw < 1) lw = 1;
        }
        if (phys_h > 0) {
            lh = (int)lround((double)phys_h / view->external_client_scale);
            if (lh < 1) lh = 1;
        }
    }
    return wlr_xdg_toplevel_set_size(view->xdg_toplevel, lw, lh);
}

static bool shift_is_held(DtwmServer *server) {
    struct wlr_keyboard *kbd = wlr_seat_get_keyboard(server->seat);
    if (!kbd) {
        return false;
    }
    return (wlr_keyboard_get_modifiers(kbd) & WLR_MODIFIER_SHIFT) != 0;
}

static struct wlr_surface *view_wlr_surface(const DtwmView *view) {
    if (!view) {
        return nullptr;
    }
    if (view->kind == DTWM_VIEW_XDG && view->xdg_toplevel && view->xdg_toplevel->base) {
        return view->xdg_toplevel->base->surface;
    }
    if (view->kind == DTWM_VIEW_XWAYLAND && view->xwayland_surface) {
        return view->xwayland_surface->surface;
    }
    return nullptr;
}

static void get_primary_output_box(DtwmServer *server, double ref_x, double ref_y, struct wlr_box *out_box) {
    struct wlr_output *out = wlr_output_layout_output_at(server->output_layout, ref_x, ref_y);
    if (!out && !wl_list_empty(&server->outputs)) {
        DtwmOutput *first = wl_container_of(server->outputs.next, first, link);
        out = first->wlr_output;
    }
    if (out) {
        wlr_output_layout_get_box(server->output_layout, out, out_box);
    } else {
        *out_box = (struct wlr_box){.x = 0, .y = 0, .width = 1280, .height = 720};
    }
}

static void sync_xwayland_client_pos(DtwmView *view) {
    if (view->kind != DTWM_VIEW_XWAYLAND || !view->xwayland_surface) {
        return;
    }
    if (view->xwayland_surface->override_redirect) {
        return;
    }
    int l, t, r, b;
    dtwm_view_insets(view, &l, &t, &r, &b);
    uint16_t cw = (uint16_t)(view->client_w > 1 ? view->client_w : 1);
    uint16_t ch = (uint16_t)(view->client_h > 1 ? view->client_h : 1);
    wlr_xwayland_surface_configure(
        view->xwayland_surface,
        (int16_t)(view->x + l),
        (int16_t)(view->y + t),
        cw,
        ch
    );
}

static void view_size_limits(
    const DtwmView *v,
    int *out_min_w,
    int *out_min_h,
    int *out_max_w,
    int *out_max_h
) {
    DtwmMetrics m = v ? dtwm_metrics_for_view(v) : dtwm_metrics_for_dpi(96);
    int min_w = (int)lround(64.0 * m.scale);
    int min_h = (int)lround(48.0 * m.scale);
    int max_w = 0;
    int max_h = 0;
    if (v && !v->is_panel && !v->is_subpanel && !v->is_swallowed && !v->is_desktop_pin) {
        if (v->kind == DTWM_VIEW_XWAYLAND && v->xwayland_surface && v->xwayland_surface->size_hints) {
            const xcb_size_hints_t *sh = v->xwayland_surface->size_hints;
            if ((sh->flags & XCB_ICCCM_SIZE_HINT_P_MIN_SIZE) != 0) {
                if (sh->min_width > min_w) min_w = sh->min_width;
                if (sh->min_height > min_h) min_h = sh->min_height;
            }
            if ((sh->flags & XCB_ICCCM_SIZE_HINT_P_MAX_SIZE) != 0) {
                if (sh->max_width > 0) max_w = sh->max_width;
                if (sh->max_height > 0) max_h = sh->max_height;
            }
        } else if (v->kind == DTWM_VIEW_XDG && v->xdg_toplevel) {
            double ext_s = (!v->is_native_dpi && v->external_client_scale > 0.25)
                               ? v->external_client_scale
                               : 1.0;
            int cmin_w = (int)lround((double)v->xdg_toplevel->current.min_width * ext_s);
            int cmin_h = (int)lround((double)v->xdg_toplevel->current.min_height * ext_s);
            int cmax_w = (int)lround((double)v->xdg_toplevel->current.max_width * ext_s);
            int cmax_h = (int)lround((double)v->xdg_toplevel->current.max_height * ext_s);
            if (cmin_w > min_w) min_w = cmin_w;
            if (cmin_h > min_h) min_h = cmin_h;
            if (cmax_w > 0) max_w = cmax_w;
            if (cmax_h > 0) max_h = cmax_h;
        }
    }
    if (max_w > 0 && max_w < min_w) max_w = min_w;
    if (max_h > 0 && max_h < min_h) max_h = min_h;
    *out_min_w = min_w;
    *out_min_h = min_h;
    *out_max_w = max_w;
    *out_max_h = max_h;
}

static struct wlr_surface *resolve_view_focus_surface(DtwmView *view, struct wlr_surface *requested) {
    if (requested) return requested;
    if (!view) return nullptr;
    if (view->server) {
        struct wlr_surface *cur =
            (view->server->seat && view->server->seat->keyboard_state.focused_surface)
                ? view->server->seat->keyboard_state.focused_surface
                : dtwm_ime_get_focused_surface(view->server);
        if (cur) {
            struct wlr_surface *root = cur;
            for (int depth = 0; depth < 16 && root; ++depth) {
                struct wlr_subsurface *sub = wlr_subsurface_try_from_wlr_surface(root);
                if (!sub || !sub->parent) break;
                root = sub->parent;
            }
            if (root == view_wlr_surface(view)) {
                return cur;
            }
        }
    }
    return view_wlr_surface(view);
}

static void view_apply_geometry(DtwmView *view, int x, int y, int client_w, int client_h) {
    int min_w = 64, min_h = 48, max_w = 0, max_h = 0;
    view_size_limits(view, &min_w, &min_h, &max_w, &max_h);
    if (client_w < min_w) client_w = min_w;
    if (client_h < min_h) client_h = min_h;
    if (!view || (!view->maximized && !view->fullscreen)) {
        if (max_w > 0 && client_w > max_w) client_w = max_w;
        if (max_h > 0 && client_h > max_h) client_h = max_h;
    }
    if (x == view->x && y == view->y &&
        client_w == view->client_w && client_h == view->client_h) {
        return;
    }
    view->x = x;
    view->y = y;
    view->client_w = client_w;
    view->client_h = client_h;

    if (view->frame_tree) {
        wlr_scene_node_set_position(&view->frame_tree->node, view->x, view->y);
    }
    if (view->kind == DTWM_VIEW_XDG && view->xdg_toplevel) {
        view->pending_resize_serial =
            send_xdg_toplevel_size_for_view(view, client_w, client_h);
    } else if (view->kind == DTWM_VIEW_XWAYLAND && view->xwayland_surface) {
        sync_xwayland_client_pos(view);
    }
    dtwm_view_update_frame(view);
    dtwm_ime_update_popups(view->server);
    if (view == view->server->focused_view) {
        dtwm_publish_active_window_box(view->server);
        dtwm_ime_set_focus(view->server, resolve_view_focus_surface(view, nullptr));
    }
}

static void view_send_xdg_interactive_resize(DtwmView *view, int client_w, int client_h) {
    int min_w = 64, min_h = 48, max_w = 0, max_h = 0;
    view_size_limits(view, &min_w, &min_h, &max_w, &max_h);
    if (client_w < min_w) client_w = min_w;
    if (client_h < min_h) client_h = min_h;
    if (!view || (!view->maximized && !view->fullscreen)) {
        if (max_w > 0 && client_w > max_w) client_w = max_w;
        if (max_h > 0 && client_h > max_h) client_h = max_h;
    }
    if (client_w == view->client_w && client_h == view->client_h &&
        view->pending_resize_serial == 0) {
        view->resize_inflight = false;
        return;
    }
    view->pending_resize_serial =
        send_xdg_toplevel_size_for_view(view, client_w, client_h);
}

static void view_dispatch_queued_resize(DtwmView *view, bool keep_inflight) {
    if (!view || !view->has_queued_resize) {
        return;
    }
    int qx = view->queued_x;
    int qy = view->queued_y;
    int qw = view->queued_w;
    int qh = view->queued_h;
    view->has_queued_resize = false;
    if (qx == view->x && qy == view->y && qw == view->client_w && qh == view->client_h &&
        view->pending_resize_serial == 0) {
        view->resize_inflight = false;
        return;
    }
    view->resize_inflight = keep_inflight;
    if (keep_inflight) {
        view->resize_sent_ms = dtwm_now_msec();
    }
    if (view->kind == DTWM_VIEW_XDG && view->mapped && view->xdg_toplevel &&
        view->active_resize_edges != 0) {
        view_send_xdg_interactive_resize(view, qw, qh);
    } else {
        view_apply_geometry(view, qx, qy, qw, qh);
    }
}

static int handle_resize_flush_timer(void *data) {
    DtwmServer *server = data;
    if (!server) {
        return 0;
    }
    uint32_t now_ms = dtwm_now_msec();
    uint32_t next_wait_ms = 0;
    DtwmView *v;
    wl_list_for_each(v, &server->views, link) {
        if (!v->mapped) {
            continue;
        }
        if (v->has_queued_resize) {
            uint32_t elapsed = now_ms - v->resize_sent_ms;
            if (!v->resize_inflight || elapsed >= 250u) {
                view_dispatch_queued_resize(v, true);
            } else {
                uint32_t rem = 250u - elapsed;
                if (next_wait_ms == 0 || rem < next_wait_ms) {
                    next_wait_ms = rem;
                }
            }
        } else if (v->resize_inflight && (now_ms - v->resize_sent_ms) >= 250u) {
            v->resize_inflight = false;
            v->pending_resize_serial = 0;
        }
    }
    if (next_wait_ms > 0 && server->resize_flush_timer) {
        wl_event_source_timer_update(server->resize_flush_timer, (int)next_wait_ms);
    }
    return 0;
}

static void clear_active_focus(DtwmServer *server) {
    if (server->focused_view) {
        DtwmView *prev = server->focused_view;
        server->focused_view = nullptr;
        prev->active = false;
        if (prev->kind == DTWM_VIEW_XDG && prev->xdg_toplevel && prev->xdg_toplevel->base->initialized) {
            wlr_xdg_toplevel_set_activated(prev->xdg_toplevel, false);
        } else if (prev->kind == DTWM_VIEW_XWAYLAND && prev->xwayland_surface) {
            wlr_xwayland_surface_activate(prev->xwayland_surface, false);
        }
        dtwm_view_update_frame(prev);
        dtwm_icons_refresh_focus_indicators(server);
        dtwm_foreign_toplevel_sync(prev);
    }
    wlr_seat_keyboard_notify_clear_focus(server->seat);
    dtwm_ime_set_focus(server, nullptr);
    dtwm_publish_active_window_box(server);
    sync_input_capture_for_focused_view(server, false);
    sync_tablet_pads_for_focused_view(server);
}

static uint64_t dtwm_now_nsec(void) {
    struct timespec ts = {0};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void raise_transient_children_above(DtwmServer *server, DtwmView *parent) {
    if (!server || !parent) {
        return;
    }
    DtwmView *cand;
    wl_list_for_each(cand, &server->views, link) {
        if (cand == parent || !cand->mapped || !dtwm_view_visible_on_current_ws(cand)) {
            continue;
        }
        bool is_modal_child = cand->is_modal_dialog || view_check_xdg_dialog_modal(cand);
        if (server->allow_primary_on_top && !is_modal_child) {
            continue;
        }
        bool is_child = false;
        if (parent->kind == DTWM_VIEW_XWAYLAND && cand->kind == DTWM_VIEW_XWAYLAND &&
            parent->xwayland_surface && cand->xwayland_surface &&
            cand->xwayland_surface->parent == parent->xwayland_surface) {
            is_child = true;
        } else if (parent->kind == DTWM_VIEW_XDG && cand->kind == DTWM_VIEW_XDG &&
                   parent->xdg_toplevel && cand->xdg_toplevel &&
                   cand->xdg_toplevel->parent == parent->xdg_toplevel) {
            is_child = true;
        }
        if (is_child && cand->frame_tree) {
            wlr_scene_node_raise_to_top(&cand->frame_tree->node);
            if (cand->kind == DTWM_VIEW_XWAYLAND && cand->xwayland_surface) {
                wlr_xwayland_surface_restack(cand->xwayland_surface, nullptr, XCB_STACK_MODE_ABOVE);
            }
        }
    }
}

static void focus_view_ex(
    DtwmServer *server, DtwmView *view, struct wlr_surface *surface, bool raise_window
) {
    if (server->session_locked && (!view || !view->is_lock_dialog)) {
        return;
    }
    if (!view) {
        clear_active_focus(server);
        return;
    }
    {
        DtwmView *modal_child = find_active_modal_child(server, view);
        if (modal_child && modal_child != view) {
            view = modal_child;
            surface = view_wlr_surface(modal_child);
            raise_window = true;
        }
    }
    dtwm_icon_box_deactivate(server);
    if (!surface) {
        surface = resolve_view_focus_surface(view, nullptr);
    }
    if (!surface) {
        return;
    }
    if (view->minimized) {
        view_set_minimized(view, false);
    }
    if (view->is_swallowed) {
        return;
    }
    if (view->kind == DTWM_VIEW_XWAYLAND && view->xwayland_surface &&
        view->xwayland_surface->override_redirect) {
        return;
    }

    DtwmView *prev = server->focused_view;
    if (prev && prev != view && server->input_escaped_view == prev) {
        server->input_escaped_view = nullptr;
    }
    if (prev && prev != view) {
        prev->active = false;
        if (prev->kind == DTWM_VIEW_XDG && prev->xdg_toplevel && prev->xdg_toplevel->base->initialized) {
            wlr_xdg_toplevel_set_activated(prev->xdg_toplevel, false);
        } else if (prev->kind == DTWM_VIEW_XWAYLAND && prev->xwayland_surface) {
            wlr_xwayland_surface_activate(prev->xwayland_surface, false);
        }
        dtwm_view_update_frame(prev);
        dtwm_icons_update_view(prev);
        dtwm_foreign_toplevel_sync(prev);
    }

    /* Raise in Z-order when requested and move to head of server->views MRU list */
    if (raise_window && view->frame_tree && !view->is_desktop_pin) {
        wlr_scene_node_raise_to_top(&view->frame_tree->node);
    }
    if (!view->is_desktop_pin) {
        wl_list_remove(&view->link);
        wl_list_insert(&server->views, &view->link);
    }

    server->focused_view = view;
    view->active = true;
    if (view->kind == DTWM_VIEW_XDG && view->xdg_toplevel && view->xdg_toplevel->base->initialized) {
        wlr_xdg_toplevel_set_activated(view->xdg_toplevel, true);
    } else if (view->kind == DTWM_VIEW_XWAYLAND && view->xwayland_surface) {
        wlr_xwayland_surface_activate(view->xwayland_surface, true);
        if (raise_window && !view->is_desktop_pin) {
            wlr_xwayland_surface_restack(view->xwayland_surface, nullptr, XCB_STACK_MODE_ABOVE);
        }
        if (server->greeter_mode && server->xcb_conn) {
            xcb_set_input_focus(
                server->xcb_conn,
                XCB_INPUT_FOCUS_POINTER_ROOT,
                view->xwayland_surface->window_id,
                XCB_CURRENT_TIME
            );
            xcb_flush(server->xcb_conn);
        }
    }
    if (raise_window && !view->is_desktop_pin) {
        raise_transient_children_above(server, view);
    }
    dtwm_view_update_frame(view);
    dtwm_ime_update_popups(view->server);
    dtwm_icons_refresh_focus_indicators(server);
    dtwm_foreign_toplevel_sync(view);
    dtwm_publish_active_window_box(server);

    struct wlr_surface *focus_surf = resolve_view_focus_surface(view, surface);
    struct wlr_keyboard *kbd = wlr_seat_get_keyboard(server->seat);
    dtwm_a11y_notify_keyboard_enter(server, focus_surf, kbd);
    dtwm_ime_set_focus(server, focus_surf);
    sync_input_capture_for_focused_view(server, true);
    sync_tablet_pads_for_focused_view(server);
}

static void focus_view(DtwmServer *server, DtwmView *view, struct wlr_surface *surface) {
    focus_view_ex(server, view, surface, true);
}

DtwmAnimStyle dtwm_parse_anim_style(const char *val) {
    if (!val) return DTWM_ANIM_STYLE_AUTO;
    while (*val && isspace((unsigned char)*val)) val++;
    char buf[32] = {0};
    size_t i = 0;
    while (val[i] && !isspace((unsigned char)val[i]) && i + 1 < sizeof(buf)) {
        buf[i] = (char)tolower((unsigned char)val[i]);
        i++;
    }
    buf[i] = '\0';

    if (strcmp(buf, "none") == 0 || strcmp(buf, "false") == 0 ||
        strcmp(buf, "off") == 0 || strcmp(buf, "0") == 0) {
        return DTWM_ANIM_STYLE_NONE;
    }
    if (strcmp(buf, "bevel") == 0 || strcmp(buf, "bevel_morph") == 0 ||
        strcmp(buf, "bevel_glide") == 0 || strcmp(buf, "bevelmorph") == 0 ||
        strcmp(buf, "bevelglide") == 0) {
        return DTWM_ANIM_STYLE_BEVEL;
    }
    if (strcmp(buf, "titlebar") == 0 || strcmp(buf, "titlebar_shuttle") == 0 ||
        strcmp(buf, "titlebarshuttle") == 0) {
        return DTWM_ANIM_STYLE_TITLEBAR;
    }
    if (strcmp(buf, "wireframe") == 0) {
        return DTWM_ANIM_STYLE_WIREFRAME;
    }
    return DTWM_ANIM_STYLE_AUTO;
}

DtwmAnimSpeed dtwm_parse_anim_speed(const char *val) {
    if (!val) return DTWM_ANIM_SPEED_STANDARD;
    while (*val && isspace((unsigned char)*val)) val++;
    char buf[32] = {0};
    size_t i = 0;
    while (val[i] && !isspace((unsigned char)val[i]) && i + 1 < sizeof(buf)) {
        char ch = (char)tolower((unsigned char)val[i]);
        buf[i] = (ch == '-') ? '_' : ch;
        i++;
    }
    buf[i] = '\0';

    if (strcmp(buf, "very_quick") == 0 || strcmp(buf, "veryquick") == 0 ||
        strcmp(buf, "fast") == 0 || strcmp(buf, "quick") == 0) {
        return DTWM_ANIM_SPEED_VERY_QUICK;
    }
    if (strcmp(buf, "slow") == 0 || strcmp(buf, "slower") == 0) {
        return DTWM_ANIM_SPEED_SLOW;
    }
    return DTWM_ANIM_SPEED_STANDARD;
}

static double anim_smoothstep(double edge0, double edge1, double x) {
    if (edge1 <= edge0) {
        return (x >= edge1) ? 1.0 : 0.0;
    }
    double t = (x - edge0) / (edge1 - edge0);
    if (!(t >= 0.0)) t = 0.0;
    if (t > 1.0) t = 1.0;
    double s = t * t * (3.0 - 2.0 * t);
    if (!(s >= 0.0)) return 0.0;
    if (s > 1.0) return 1.0;
    return s;
}

static float clamp_anim_opacity(double a) {
    if (!(a >= 0.0)) return 0.0f;
    if (a >= 1.0) return 1.0f;
    return (float)a;
}

/* Compute an aspect-matched center crop box guaranteed to satisfy both wlroots
 * wlr_scene_buffer_set_source_box (x,y,width,height >= 0) and renderer texture
 * bounds (x + width <= tex_w, y + height <= tex_h) without FMA 1-ULP overshoot.
 * Returns false when the full uncropped buffer should be sampled (nullptr). */
static bool compute_anim_client_source_box(
    int tex_w,
    int tex_h,
    int in_w,
    int in_h,
    double crop_blend,
    struct wlr_fbox *out_box
) {
    if (!out_box || tex_w <= 8 || tex_h <= 8 || in_w <= 0 || in_h <= 0 || !(crop_blend > 0.001)) {
        return false;
    }
    if (crop_blend > 1.0) {
        crop_blend = 1.0;
    }
    double sw = (double)tex_w;
    double sh = (double)tex_h;
    double dst_aspect = (double)in_w / (double)in_h;
    double src_aspect = sw / sh;
    double cw = sw;
    double ch = sh;
    if (src_aspect > dst_aspect) {
        double crop_w = fmin(sw, sh * dst_aspect);
        cw = sw - (sw - crop_w) * crop_blend;
    } else if (src_aspect < dst_aspect) {
        double crop_h = fmin(sh, sw / dst_aspect);
        ch = sh - (sh - crop_h) * crop_blend;
    } else {
        return false;
    }

    if (!(cw >= 1.0)) cw = 1.0;
    if (cw > sw) cw = sw;
    if (!(ch >= 1.0)) ch = 1.0;
    if (ch > sh) ch = sh;

    double sx = (sw > cw) ? ((sw - cw) * 0.5) : 0.0;
    double sy = (sh > ch) ? ((sh - ch) * 0.5) : 0.0;
    if (!(sx >= 0.0) || sx >= sw) sx = 0.0;
    if (!(sy >= 0.0) || sy >= sh) sy = 0.0;

    if (sx + cw > sw) {
        cw = sw - sx;
        if (sx + cw > sw) {
            cw = nextafter(cw, 0.0);
        }
    }
    if (sy + ch > sh) {
        ch = sh - sy;
        if (sy + ch > sh) {
            ch = nextafter(ch, 0.0);
        }
    }
    if (!(cw > 0.0) || !(ch > 0.0)) {
        return false;
    }
    *out_box = (struct wlr_fbox){
        .x = sx,
        .y = sy,
        .width = cw,
        .height = ch,
    };
    return true;
}

static int anim_latch_duration_ms(DtwmAnimSpeed speed) {
    switch (speed) {
    case DTWM_ANIM_SPEED_VERY_QUICK:
        return 32;
    case DTWM_ANIM_SPEED_SLOW:
        return 70;
    case DTWM_ANIM_SPEED_STANDARD:
    default:
        return 48;
    }
}

static int anim_flight_duration_ms(DtwmAnimSpeed speed, DtwmAnimStyle style, DtwmAnimKind kind) {
    bool is_max = (kind == DTWM_ANIM_KIND_MAXIMIZE || kind == DTWM_ANIM_KIND_UNMAXIMIZE);
    switch (speed) {
    case DTWM_ANIM_SPEED_VERY_QUICK:
        if (is_max) {
            return (style == DTWM_ANIM_STYLE_TITLEBAR) ? 90 : 95;
        }
        if (kind == DTWM_ANIM_KIND_MINIMIZE) {
            return (style == DTWM_ANIM_STYLE_BEVEL)
                       ? 125
                       : ((style == DTWM_ANIM_STYLE_TITLEBAR) ? 105 : 110);
        }
        return (style == DTWM_ANIM_STYLE_BEVEL)
                   ? 120
                   : ((style == DTWM_ANIM_STYLE_TITLEBAR) ? 105 : 110);

    case DTWM_ANIM_SPEED_SLOW:
        if (is_max) {
            return (style == DTWM_ANIM_STYLE_TITLEBAR) ? 320 : 350;
        }
        if (kind == DTWM_ANIM_KIND_MINIMIZE) {
            return (style == DTWM_ANIM_STYLE_BEVEL) ? 460 : 400;
        }
        return (style == DTWM_ANIM_STYLE_BEVEL) ? 430 : 380;

    case DTWM_ANIM_SPEED_STANDARD:
    default:
        if (is_max) {
            return (style == DTWM_ANIM_STYLE_TITLEBAR) ? 185 : 200;
        }
        if (kind == DTWM_ANIM_KIND_MINIMIZE) {
            return (style == DTWM_ANIM_STYLE_BEVEL) ? 260 : 225;
        }
        return (style == DTWM_ANIM_STYLE_BEVEL) ? 240 : 215;
    }
}

DtwmAnimStyle dtwm_resolve_anim_style(const DtwmServer *server, bool is_maximize) {
    if (!server || server->greeter_mode || server->session_locked || server->reduced_motion) {
        return DTWM_ANIM_STYLE_NONE;
    }
    DtwmAnimStyle raw = is_maximize ? server->maximize_anim_style : server->minimize_anim_style;
    if (raw != DTWM_ANIM_STYLE_AUTO) {
        return raw;
    }
    if (!is_maximize && !server->legacy_animate_minimize) {
        return DTWM_ANIM_STYLE_NONE;
    }
    /* Wayland default for both minimize/restore and maximize/unmaximize is Bevel */
    return DTWM_ANIM_STYLE_BEVEL;
}

static void schedule_all_outputs_frame(DtwmServer *server) {
    if (!server) return;
    DtwmOutput *out;
    wl_list_for_each(out, &server->outputs, link) {
        if (out->wlr_output && out->wlr_output->enabled) {
            wlr_output_schedule_frame(out->wlr_output);
        }
    }
}

static struct wlr_buffer *lock_view_client_buffer(DtwmView *view) {
    if (!view) return nullptr;
    struct wlr_surface *surf = view_wlr_surface(view);
    if (!surf || !surf->buffer || !surf->buffer->texture) return nullptr;
    return wlr_buffer_lock(&surf->buffer->base);
}

static void clear_anim_scene_nodes(DtwmServer *server) {
    if (!server) return;
    if (server->anim_trail_buf) {
        wlr_scene_buffer_set_buffer(server->anim_trail_buf, nullptr);
        wlr_scene_node_set_enabled(&server->anim_trail_buf->node, false);
    }
    if (server->anim_client_buf) {
        wlr_scene_buffer_set_buffer(server->anim_client_buf, nullptr);
        wlr_scene_buffer_set_source_box(server->anim_client_buf, nullptr);
        wlr_scene_buffer_set_dest_size(server->anim_client_buf, 0, 0);
        wlr_scene_buffer_set_opacity(server->anim_client_buf, 1.0f);
        wlr_scene_node_set_enabled(&server->anim_client_buf->node, false);
    }
    if (server->anim_icon_buf) {
        wlr_scene_buffer_set_buffer(server->anim_icon_buf, nullptr);
        wlr_scene_buffer_set_dest_size(server->anim_icon_buf, 0, 0);
        wlr_scene_buffer_set_opacity(server->anim_icon_buf, 1.0f);
        wlr_scene_node_set_enabled(&server->anim_icon_buf->node, false);
    }
    if (server->anim_frame_buf) {
        wlr_scene_buffer_set_buffer(server->anim_frame_buf, nullptr);
        wlr_scene_node_set_enabled(&server->anim_frame_buf->node, false);
    }
    if (server->anim_tree) {
        wlr_scene_node_set_enabled(&server->anim_tree->node, false);
    }
}

static void finish_or_cancel_anim(DtwmServer *server, bool allow_latch) {
    if (!server || server->anim_kind == DTWM_ANIM_KIND_NONE) {
        return;
    }
    DtwmView *v = server->anim_view;

    if (allow_latch && !server->anim_in_latch_phase &&
        server->anim_kind == DTWM_ANIM_KIND_MINIMIZE &&
        server->anim_active_style == DTWM_ANIM_STYLE_BEVEL &&
        v && v->mapped && v->minimized) {
        int latch_ms = anim_latch_duration_ms(server->anim_speed);
        clear_anim_scene_nodes(server);
        server->anim_in_latch_phase = true;
        server->anim_hides_view_frame = false;
        server->anim_start_ns = dtwm_now_nsec();
        server->anim_duration_ms = latch_ms;
        v->icon_latched = true;
        dtwm_icons_update_view(v);
        schedule_all_outputs_frame(server);
        if (server->anim_timer) {
            wl_event_source_timer_update(server->anim_timer, latch_ms + 2);
        }
        return;
    }

    clear_anim_scene_nodes(server);
    if (v) {
        if (v->icon_latched) {
            v->icon_latched = false;
            if (v->mapped) {
                dtwm_icons_update_view(v);
            }
        }
        if (server->anim_hides_view_frame && v->frame_tree && v->mapped) {
            wlr_scene_node_set_enabled(&v->frame_tree->node, dtwm_view_visible_on_current_ws(v));
        }
        if (v->desktop_icon_buf && v->mapped && (v->minimized || server->show_open_window_icons)) {
            wlr_scene_node_set_enabled(&v->desktop_icon_buf->node, !v->icon_clipped_out);
        }
    }

    server->anim_view = nullptr;
    server->anim_kind = DTWM_ANIM_KIND_NONE;
    server->anim_active_style = DTWM_ANIM_STYLE_NONE;
    server->anim_in_latch_phase = false;
    server->anim_hides_view_frame = false;
    server->anim_prev_box = (struct wlr_box){0};
    if (server->anim_timer) {
        wl_event_source_timer_update(server->anim_timer, 0);
    }
    schedule_all_outputs_frame(server);
}

void dtwm_anim_cancel_all(DtwmServer *server) {
    finish_or_cancel_anim(server, false);
}

void dtwm_anim_cancel_for_view(DtwmServer *server, DtwmView *view) {
    if (!server || !view) return;
    if (server->anim_view == view) {
        finish_or_cancel_anim(server, false);
    } else if (view->icon_latched) {
        view->icon_latched = false;
    }
}

static void step_window_anim(DtwmServer *server, uint64_t now_ns) {
    if (!server || server->anim_kind == DTWM_ANIM_KIND_NONE || !server->anim_tree) {
        return;
    }
    if (server->session_locked || server->greeter_mode ||
        (server->anim_view &&
         (!server->anim_view->mapped ||
          (server->anim_view->workspace_mask & (1u << server->current_workspace)) == 0))) {
        finish_or_cancel_anim(server, false);
        return;
    }

    uint64_t elapsed_ns = (now_ns >= server->anim_start_ns) ? (now_ns - server->anim_start_ns) : 0;
    double elapsed_ms = (double)elapsed_ns / 1000000.0;
    double dur_ms = (server->anim_duration_ms > 0) ? (double)server->anim_duration_ms : 1.0;

    if (server->anim_in_latch_phase) {
        if (elapsed_ms >= dur_ms) {
            finish_or_cancel_anim(server, false);
        } else {
            schedule_all_outputs_frame(server);
        }
        return;
    }

    if (elapsed_ms >= dur_ms) {
        finish_or_cancel_anim(server, true);
        return;
    }

    double raw_t = elapsed_ms / dur_ms;
    if (raw_t < 0.0) raw_t = 0.0;
    if (raw_t > 1.0) raw_t = 1.0;

    /* Balanced Hermite + cubic ease-out: responsive immediately on click while
     * keeping mid-flight window travel clearly observable across the workspace */
    bool is_minmax_ease = (server->anim_kind == DTWM_ANIM_KIND_MINIMIZE ||
                           server->anim_kind == DTWM_ANIM_KIND_RESTORE);
    double u;
    if (is_minmax_ease) {
        double herm = raw_t * raw_t * (3.0 - 2.0 * raw_t);
        double ease_out = 1.0 - pow(1.0 - raw_t, 2.3);
        u = 0.35 * herm + 0.65 * ease_out;
    } else {
        u = 1.0 - pow(1.0 - raw_t, 2.8);
    }

    int x = (int)lround(server->anim_from_box.x +
                        (server->anim_to_box.x - server->anim_from_box.x) * u);
    int y = (int)lround(server->anim_from_box.y +
                        (server->anim_to_box.y - server->anim_from_box.y) * u);
    int w = (int)lround(server->anim_from_box.width +
                        (server->anim_to_box.width - server->anim_from_box.width) * u);
    int h = (int)lround(server->anim_from_box.height +
                        (server->anim_to_box.height - server->anim_from_box.height) * u);
    if (w < 12) w = 12;
    if (h < 12) h = 12;

    struct wlr_box prev = server->anim_cur_box;
    server->anim_cur_box = (struct wlr_box){.x = x, .y = y, .width = w, .height = h};

    wlr_scene_node_set_position(&server->anim_tree->node, x, y);
    wlr_scene_node_set_enabled(&server->anim_tree->node, true);

    DtwmView *view = server->anim_view;
    DtwmAnimStyle style = server->anim_active_style;
    DtwmAnimKind kind = server->anim_kind;
    bool is_minmax_icon = (kind == DTWM_ANIM_KIND_MINIMIZE || kind == DTWM_ANIM_KIND_RESTORE);

    /* Refresh maximize/unmaximize client texture automatically once client commits new buffer */
    if (!is_minmax_icon && view && (style == DTWM_ANIM_STYLE_BEVEL || style == DTWM_ANIM_STYLE_TITLEBAR)) {
        struct wlr_surface *surf = view_wlr_surface(view);
        if (surf && surf->buffer && surf->buffer->texture && server->anim_client_buf) {
            struct wlr_buffer *live_b = &surf->buffer->base;
            if (live_b->width > 0 && live_b->height > 0 &&
                (live_b->width != server->anim_client_src_w ||
                 live_b->height != server->anim_client_src_h)) {
                wlr_scene_buffer_set_source_box(server->anim_client_buf, nullptr);
                wlr_scene_buffer_set_buffer(server->anim_client_buf, live_b);
                server->anim_client_src_w = live_b->width;
                server->anim_client_src_h = live_b->height;
            }
        }
    }

    if (style == DTWM_ANIM_STYLE_WIREFRAME) {
        const DtwmColorSet *cs =
            (view && view->active) ? &server->palette.active : &server->palette.inactive;
        if (server->anim_trail_buf) {
            if (prev.width >= 12 && prev.height >= 12 &&
                (abs(prev.x - x) > 1 || abs(prev.y - y) > 1 ||
                 abs(prev.width - w) > 1 || abs(prev.height - h) > 1)) {
                struct wlr_buffer *tbuf =
                    dtwm_render_palette_wireframe_outline(cs, prev.width, prev.height, 0.30);
                if (tbuf) {
                    wlr_scene_buffer_set_buffer(server->anim_trail_buf, tbuf);
                    wlr_buffer_drop(tbuf);
                    wlr_scene_node_set_position(&server->anim_trail_buf->node, prev.x - x, prev.y - y);
                    wlr_scene_node_set_enabled(&server->anim_trail_buf->node, true);
                }
            } else {
                wlr_scene_node_set_enabled(&server->anim_trail_buf->node, false);
            }
        }
        struct wlr_buffer *fbuf = dtwm_render_palette_wireframe_outline(cs, w, h, 1.0);
        if (fbuf && server->anim_frame_buf) {
            wlr_scene_buffer_set_buffer(server->anim_frame_buf, fbuf);
            wlr_buffer_drop(fbuf);
            wlr_scene_node_set_position(&server->anim_frame_buf->node, 0, 0);
            wlr_scene_node_set_enabled(&server->anim_frame_buf->node, true);
        }
    } else if (style == DTWM_ANIM_STYLE_TITLEBAR) {
        if (server->anim_trail_buf) {
            wlr_scene_node_set_enabled(&server->anim_trail_buf->node, false);
        }
        /* Brief client fade on minimize/restore while detached 3D titlebar shuttles */
        if (server->anim_client_buf && server->anim_client_buf->buffer &&
            server->anim_client_src_w > 0 && server->anim_client_src_h > 0) {
            if (is_minmax_icon) {
                double fade = (kind == DTWM_ANIM_KIND_MINIMIZE)
                                  ? (1.0 - raw_t / 0.40)
                                  : ((raw_t - 0.58) / 0.42);
                if (fade > 0.02) {
                    if (fade > 1.0) fade = 1.0;
                    struct wlr_box win_ref =
                        (kind == DTWM_ANIM_KIND_MINIMIZE) ? server->anim_from_box : server->anim_to_box;
                    DtwmMetrics am = view ? dtwm_metrics_for_view(view)
                                          : dtwm_metrics_for_dpi(dtwm_primary_output_dpi(server));
                    int l = am.border_w, t_in = am.border_w + am.title_h;
                    int r = am.border_w, b_in = am.border_w;
                    if (view) dtwm_view_insets(view, &l, &t_in, &r, &b_in);
                    int cw = win_ref.width - l - r;
                    int ch = win_ref.height - t_in - b_in;
                    if (cw > 8 && ch > 8) {
                        wlr_scene_node_set_position(
                            &server->anim_client_buf->node, win_ref.x - x + l, win_ref.y - y + t_in
                        );
                        wlr_scene_buffer_set_source_box(server->anim_client_buf, nullptr);
                        wlr_scene_buffer_set_dest_size(server->anim_client_buf, cw, ch);
                        wlr_scene_buffer_set_opacity(
                            server->anim_client_buf, clamp_anim_opacity(fade * 0.72)
                        );
                        wlr_scene_node_set_enabled(&server->anim_client_buf->node, true);
                    } else {
                        wlr_scene_node_set_enabled(&server->anim_client_buf->node, false);
                    }
                } else {
                    wlr_scene_node_set_enabled(&server->anim_client_buf->node, false);
                }
            } else {
                DtwmMetrics am = view ? dtwm_metrics_for_view(view)
                                      : dtwm_metrics_for_dpi(dtwm_primary_output_dpi(server));
                int l = am.border_w, t_in = am.border_w + am.title_h;
                int r = am.border_w, b_in = am.border_w;
                if (view) dtwm_view_insets(view, &l, &t_in, &r, &b_in);
                int cw = w - l - r;
                int ch = h - t_in - b_in;
                if (cw > 8 && ch > 8) {
                    wlr_scene_node_set_position(&server->anim_client_buf->node, l, t_in);
                    wlr_scene_buffer_set_source_box(server->anim_client_buf, nullptr);
                    wlr_scene_buffer_set_dest_size(server->anim_client_buf, cw, ch);
                    wlr_scene_buffer_set_opacity(server->anim_client_buf, 0.92f);
                    wlr_scene_node_set_enabled(&server->anim_client_buf->node, true);
                } else {
                    wlr_scene_node_set_enabled(&server->anim_client_buf->node, false);
                }
            }
        } else if (server->anim_client_buf) {
            wlr_scene_node_set_enabled(&server->anim_client_buf->node, false);
        }
        struct wlr_buffer *fbuf = dtwm_render_anim_bevel_frame(
            &server->palette, view, style, kind, w, h, u
        );
        if (fbuf && server->anim_frame_buf) {
            wlr_scene_buffer_set_buffer(server->anim_frame_buf, fbuf);
            wlr_buffer_drop(fbuf);
            wlr_scene_node_set_position(&server->anim_frame_buf->node, 0, 0);
            wlr_scene_node_set_enabled(&server->anim_frame_buf->node, true);
        }
    } else {
        /* DTWM_ANIM_STYLE_BEVEL ("Bevel Morph & Latch" / "Bevel Glide") */
        if (server->anim_trail_buf) {
            wlr_scene_node_set_enabled(&server->anim_trail_buf->node, false);
        }
        /* icon_prox: 0.0 at full window, 1.0 at desktop icon slot.
         * Keep the live window surface crisp for most of the flight and crossfade
         * symmetrically into/from the icon image only near the icon [0.68 .. 0.96]. */
        double icon_prox = 0.0;
        if (kind == DTWM_ANIM_KIND_MINIMIZE) {
            icon_prox = u;
        } else if (kind == DTWM_ANIM_KIND_RESTORE) {
            icon_prox = 1.0 - u;
        }
        double frame_condense = is_minmax_icon ? anim_smoothstep(0.60, 0.95, icon_prox) : 0.0;
        double crop_blend = is_minmax_icon ? anim_smoothstep(0.55, 0.95, icon_prox) : 0.0;

        DtwmMetrics am = view ? dtwm_metrics_for_view(view)
                              : dtwm_metrics_for_dpi(dtwm_primary_output_dpi(server));
        double min_b = (double)am.outer_bevel;
        int b_side = (int)lround((1.0 - frame_condense) * am.border_w + frame_condense * min_b);
        if (b_side < am.outer_bevel) b_side = am.outer_bevel;
        bool has_title = (!view || (view->decorated && view->has_title));
        int b_top = has_title
                        ? (int)lround((1.0 - frame_condense) * (am.border_w + am.title_h) +
                                      frame_condense * min_b)
                        : b_side;
        if (b_top < b_side) b_top = b_side;
        if (b_side * 2 >= w - 4) b_side = 2;
        if (b_top + b_side >= h - 4) b_top = b_side;

        int in_w = w - 2 * b_side;
        int in_h = h - b_top - b_side;

        /* 1. Client surface layer: stays 100% opaque until near the icon (icon_prox >= 0.70) */
        struct wlr_buffer *attached_cbuf =
            server->anim_client_buf ? server->anim_client_buf->buffer : nullptr;
        int tex_w = attached_cbuf ? attached_cbuf->width : 0;
        int tex_h = attached_cbuf ? attached_cbuf->height : 0;
        if (server->anim_client_buf && attached_cbuf && tex_w > 0 && tex_h > 0 &&
            in_w >= 4 && in_h >= 4) {
            double c_alpha = is_minmax_icon ? (1.0 - anim_smoothstep(0.70, 0.96, icon_prox)) : 1.0;
            if (c_alpha > 0.02) {
                struct wlr_fbox sbox = {0};
                bool use_crop = is_minmax_icon &&
                                compute_anim_client_source_box(
                                    tex_w, tex_h, in_w, in_h, crop_blend, &sbox
                                );
                wlr_scene_node_set_position(&server->anim_client_buf->node, b_side, b_top);
                wlr_scene_buffer_set_source_box(
                    server->anim_client_buf, use_crop ? &sbox : nullptr
                );
                wlr_scene_buffer_set_dest_size(server->anim_client_buf, in_w, in_h);
                wlr_scene_buffer_set_opacity(server->anim_client_buf, clamp_anim_opacity(c_alpha));
                wlr_scene_node_set_enabled(&server->anim_client_buf->node, true);
            } else {
                wlr_scene_node_set_enabled(&server->anim_client_buf->node, false);
            }
        } else if (server->anim_client_buf) {
            wlr_scene_node_set_enabled(&server->anim_client_buf->node, false);
        }

        /* 2. CDE Desktop Icon tile crossfade layer (fades in/out only near the icon [0.68 .. 0.94]) */
        if (server->anim_icon_buf && server->anim_icon_buf->buffer && is_minmax_icon && view) {
            double i_alpha = anim_smoothstep(0.68, 0.94, icon_prox);
            if (i_alpha > 0.02) {
                double iscale = (double)dtwm_primary_output_dpi(server) / 96.0;
                int img_dim = (int)lround((server->large_icons ? 96.0 : 48.0) * iscale);
                int img_box = img_dim + (int)lround(8.0 * iscale);
                int tile_w = view->icon_box_w > 0 ? view->icon_box_w : (int)lround(76.0 * iscale);
                int tile_h = view->icon_box_h > 0 ? view->icon_box_h : (img_box + (int)lround(22.0 * iscale));
                double sx = (double)w / (double)img_box;
                double sy = (double)h / (double)img_box;
                int dst_tw = (int)lround((double)tile_w * sx);
                int dst_th = (int)lround((double)tile_h * sy);
                int off_x = -(int)lround((double)((tile_w - img_box) / 2) * sx);
                wlr_scene_node_set_position(&server->anim_icon_buf->node, off_x, 0);
                wlr_scene_buffer_set_dest_size(
                    server->anim_icon_buf, dst_tw > 4 ? dst_tw : 4, dst_th > 4 ? dst_th : 4
                );
                wlr_scene_buffer_set_opacity(server->anim_icon_buf, clamp_anim_opacity(i_alpha));
                wlr_scene_node_set_enabled(&server->anim_icon_buf->node, true);
            } else {
                wlr_scene_node_set_enabled(&server->anim_icon_buf->node, false);
            }
        } else if (server->anim_icon_buf) {
            wlr_scene_node_set_enabled(&server->anim_icon_buf->node, false);
        }

        /* 3. Crisp unscaled 2px Motif bevel perimeter & HUD hairline */
        struct wlr_buffer *fbuf = dtwm_render_anim_bevel_frame(
            &server->palette, view, style, kind, w, h, u
        );
        if (fbuf && server->anim_frame_buf) {
            wlr_scene_buffer_set_buffer(server->anim_frame_buf, fbuf);
            wlr_buffer_drop(fbuf);
            wlr_scene_node_set_position(&server->anim_frame_buf->node, 0, 0);
            wlr_scene_node_set_enabled(&server->anim_frame_buf->node, true);
        }
    }

    schedule_all_outputs_frame(server);
    if (server->anim_timer) {
        wl_event_source_timer_update(server->anim_timer, 16);
    }
}

static int handle_anim_timer(void *data) {
    DtwmServer *server = data;
    if (!server || server->anim_kind == DTWM_ANIM_KIND_NONE) {
        return 0;
    }
    step_window_anim(server, dtwm_now_nsec());
    return 0;
}

static void start_window_anim(
    DtwmServer *server,
    DtwmView *view,
    DtwmAnimKind kind,
    struct wlr_box from_box,
    struct wlr_box to_box,
    struct wlr_buffer *client_buf_override,
    struct wlr_buffer *icon_buf_override
) {
    if (!server || !view || !server->anim_tree || !server->anim_timer) {
        return;
    }
    if (view->is_panel || view->is_subpanel || view->is_desktop_pin ||
        view->is_swallowed || view->is_lock_dialog) {
        return;
    }
    bool is_max = (kind == DTWM_ANIM_KIND_MAXIMIZE || kind == DTWM_ANIM_KIND_UNMAXIMIZE);
    DtwmAnimStyle style = dtwm_resolve_anim_style(server, is_max);
    if (style == DTWM_ANIM_STYLE_NONE) {
        return;
    }

    /* Smoothly reverse from current interpolated box when interrupting the same window,
     * retaining any locked client buffer across cancel if the surface dropped its buffer */
    struct wlr_buffer *retained_cbuf = nullptr;
    if (server->anim_view == view && server->anim_kind != DTWM_ANIM_KIND_NONE) {
        if (!server->anim_in_latch_phase && server->anim_cur_box.width > 0 &&
            server->anim_cur_box.height > 0) {
            from_box = server->anim_cur_box;
        }
        if (!client_buf_override && server->anim_client_buf && server->anim_client_buf->buffer) {
            retained_cbuf = wlr_buffer_lock(server->anim_client_buf->buffer);
        }
    }
    finish_or_cancel_anim(server, false);

    server->anim_view = view;
    server->anim_kind = kind;
    server->anim_active_style = style;
    server->anim_from_box = from_box;
    server->anim_to_box = to_box;
    server->anim_cur_box = from_box;
    server->anim_prev_box = from_box;
    server->anim_start_ns = dtwm_now_nsec();
    server->anim_in_latch_phase = false;

    server->anim_duration_ms = anim_flight_duration_ms(server->anim_speed, style, kind);

    server->anim_client_src_w = 0;
    server->anim_client_src_h = 0;
    if (style != DTWM_ANIM_STYLE_WIREFRAME && server->anim_client_buf) {
        struct wlr_buffer *chosen_cbuf = client_buf_override ? client_buf_override : retained_cbuf;
        if (!chosen_cbuf) {
            struct wlr_surface *surf = view_wlr_surface(view);
            if (surf && surf->buffer && surf->buffer->texture) {
                chosen_cbuf = &surf->buffer->base;
            }
        }
        if (chosen_cbuf && chosen_cbuf->width > 0 && chosen_cbuf->height > 0) {
            wlr_scene_buffer_set_source_box(server->anim_client_buf, nullptr);
            wlr_scene_buffer_set_buffer(server->anim_client_buf, chosen_cbuf);
            wlr_scene_buffer_set_filter_mode(server->anim_client_buf, WLR_SCALE_FILTER_BILINEAR);
            server->anim_client_src_w = chosen_cbuf->width;
            server->anim_client_src_h = chosen_cbuf->height;
        }
    }
    if (retained_cbuf) {
        wlr_buffer_unlock(retained_cbuf);
    }

    if (style == DTWM_ANIM_STYLE_BEVEL && !is_max && server->anim_icon_buf) {
        if (icon_buf_override) {
            wlr_scene_buffer_set_buffer(server->anim_icon_buf, icon_buf_override);
            wlr_scene_buffer_set_filter_mode(server->anim_icon_buf, WLR_SCALE_FILTER_BILINEAR);
        } else {
            struct wlr_buffer *ibuf = dtwm_icons_render_tile_buffer(view, nullptr, nullptr);
            if (ibuf) {
                wlr_scene_buffer_set_buffer(server->anim_icon_buf, ibuf);
                wlr_scene_buffer_set_filter_mode(server->anim_icon_buf, WLR_SCALE_FILTER_BILINEAR);
                wlr_buffer_drop(ibuf);
            }
        }
    }

    /* Hide live frame_tree during Restore/Maximize/Unmaximize morph so there is no double-draw */
    server->anim_hides_view_frame =
        (style != DTWM_ANIM_STYLE_WIREFRAME && kind != DTWM_ANIM_KIND_MINIMIZE);
    if (server->anim_hides_view_frame && view->frame_tree) {
        wlr_scene_node_set_enabled(&view->frame_tree->node, false);
    }
    /* When open-window icons are off, wait until arrival to reveal the newly created desktop icon */
    if (kind == DTWM_ANIM_KIND_MINIMIZE && style == DTWM_ANIM_STYLE_BEVEL &&
        !server->show_open_window_icons && view->desktop_icon_buf) {
        wlr_scene_node_set_enabled(&view->desktop_icon_buf->node, false);
    }

    step_window_anim(server, server->anim_start_ns);
}

static void view_set_maximized(DtwmView *view, bool maximized) {
    if (view->maximized == maximized) {
        return;
    }
    DtwmServer *server = view->server;
    bool can_anim = (view->mapped && !view->minimized && dtwm_view_visible_on_current_ws(view) &&
                     dtwm_resolve_anim_style(server, true) != DTWM_ANIM_STYLE_NONE);
    int pre_ow = 0, pre_oh = 0;
    dtwm_view_outer_size(view, &pre_ow, &pre_oh);
    struct wlr_box from_box = {.x = view->x, .y = view->y, .width = pre_ow, .height = pre_oh};
    struct wlr_buffer *pre_cbuf = can_anim ? lock_view_client_buffer(view) : nullptr;

    if (maximized) {
        view->saved_x = view->x;
        view->saved_y = view->y;
        view->saved_w = view->client_w;
        view->saved_h = view->client_h;
        view->has_saved_geom = true;

        struct wlr_box obox;
        dtwm_get_usable_output_box(view->server, view->x + 32, view->y + 32, &obox);
        view->maximized = true;
        int l, t, r, b;
        dtwm_view_insets(view, &l, &t, &r, &b);
        int cw = obox.width - l - r;
        int ch = obox.height - t - b;
        if (view->kind == DTWM_VIEW_XDG && view->xdg_toplevel) {
            wlr_xdg_toplevel_set_maximized(view->xdg_toplevel, true);
        } else if (view->kind == DTWM_VIEW_XWAYLAND && view->xwayland_surface) {
            wlr_xwayland_surface_set_maximized(view->xwayland_surface, true, true);
        }
        view_apply_geometry(view, obox.x, obox.y, cw, ch);
    } else {
        view->maximized = false;
        if (view->kind == DTWM_VIEW_XDG && view->xdg_toplevel) {
            wlr_xdg_toplevel_set_maximized(view->xdg_toplevel, false);
        } else if (view->kind == DTWM_VIEW_XWAYLAND && view->xwayland_surface) {
            wlr_xwayland_surface_set_maximized(view->xwayland_surface, false, false);
        }
        if (view->has_saved_geom) {
            view_apply_geometry(view, view->saved_x, view->saved_y, view->saved_w, view->saved_h);
        } else {
            dtwm_view_update_frame(view);
    dtwm_ime_update_popups(view->server);
        }
    }
    dtwm_foreign_toplevel_sync(view);

    if (can_anim) {
        int post_ow = 0, post_oh = 0;
        dtwm_view_outer_size(view, &post_ow, &post_oh);
        struct wlr_box to_box = {.x = view->x, .y = view->y, .width = post_ow, .height = post_oh};
        if (from_box.x != to_box.x || from_box.y != to_box.y ||
            from_box.width != to_box.width || from_box.height != to_box.height) {
            start_window_anim(
                server,
                view,
                maximized ? DTWM_ANIM_KIND_MAXIMIZE : DTWM_ANIM_KIND_UNMAXIMIZE,
                from_box,
                to_box,
                pre_cbuf,
                nullptr
            );
        }
    }
    if (pre_cbuf) {
        wlr_buffer_unlock(pre_cbuf);
    }
}

static void view_set_minimized(DtwmView *view, bool minimized) {
    if (view->minimized == minimized) {
        return;
    }
    DtwmServer *server = view->server;
    DtwmAnimStyle style = dtwm_resolve_anim_style(server, false);
    int ow = 0, oh = 0;
    dtwm_view_outer_size(view, &ow, &oh);
    struct wlr_box win_box = {.x = view->x, .y = view->y, .width = ow, .height = oh};
    double iscale = (double)dtwm_primary_output_dpi(server) / 96.0;
    int ipad = (int)lround(4.0 * iscale);
    int img_box = (int)lround(((server->large_icons ? 96.0 : 48.0) + 8.0) * iscale);
    struct wlr_box pre_icon_box = {
        .x = view->icon_x - ipad,
        .y = view->icon_y - ipad,
        .width = img_box,
        .height = img_box,
    };
    struct wlr_buffer *pre_cbuf =
        (view->mapped && style != DTWM_ANIM_STYLE_NONE) ? lock_view_client_buffer(view) : nullptr;
    struct wlr_buffer *pre_ibuf =
        (view->mapped && !minimized && style == DTWM_ANIM_STYLE_BEVEL)
            ? dtwm_icons_render_tile_buffer(view, nullptr, nullptr)
            : nullptr;

    view->minimized = minimized;
    view->icon_latched = false;
    if (view->frame_tree) {
        wlr_scene_node_set_enabled(&view->frame_tree->node, dtwm_view_visible_on_current_ws(view));
    }
    if (view->kind == DTWM_VIEW_XWAYLAND && view->xwayland_surface) {
        wlr_xwayland_surface_set_minimized(view->xwayland_surface, minimized);
        dtwm_icons_set_wm_state(view);
    }
    dtwm_icons_relayout(server);
    dtwm_foreign_toplevel_sync(view);
    sync_all_modal_dialogs(server);

    if (minimized && server->focused_view == view) {
        clear_active_focus(server);
        /* Focus next visible view on current workspace if any */
        DtwmView *cand;
        wl_list_for_each(cand, &server->views, link) {
            if (cand != view && dtwm_view_visible_on_current_ws(cand) &&
                !cand->is_swallowed && !cand->is_desktop_pin) {
                focus_view(server, cand, nullptr);
                break;
            }
        }
    }

    bool on_cur_ws = (view->workspace_mask & (1u << server->current_workspace)) != 0;
    if (view->mapped && on_cur_ws && style != DTWM_ANIM_STYLE_NONE) {
        struct wlr_box icon_box = minimized
            ? (struct wlr_box){
                  .x = view->icon_x - ipad,
                  .y = view->icon_y - ipad,
                  .width = img_box,
                  .height = img_box,
              }
            : pre_icon_box;
        if (icon_box.x > -32 || icon_box.y > -32) {
            start_window_anim(
                server,
                view,
                minimized ? DTWM_ANIM_KIND_MINIMIZE : DTWM_ANIM_KIND_RESTORE,
                minimized ? win_box : icon_box,
                minimized ? icon_box : win_box,
                pre_cbuf,
                pre_ibuf
            );
        }
    }
    if (pre_cbuf) wlr_buffer_unlock(pre_cbuf);
    if (pre_ibuf) wlr_buffer_drop(pre_ibuf);
}

static void view_close(DtwmView *view) {
    if (!view) {
        return;
    }
    if (view->kind == DTWM_VIEW_XDG && view->xdg_toplevel) {
        wlr_xdg_toplevel_send_close(view->xdg_toplevel);
    } else if (view->kind == DTWM_VIEW_XWAYLAND && view->xwayland_surface) {
        wlr_xwayland_surface_close(view->xwayland_surface);
    }
}

static void view_set_fullscreen(DtwmView *view, bool fullscreen) {
    if (!view || view->fullscreen == fullscreen) {
        return;
    }
    DtwmServer *server = view->server;
    if (fullscreen) {
        if (!view->has_fs_saved_geom) {
            view->fs_saved_x = view->x;
            view->fs_saved_y = view->y;
            view->fs_saved_w = view->client_w;
            view->fs_saved_h = view->client_h;
            view->has_fs_saved_geom = true;
        }
        struct wlr_output *target_out =
            wlr_output_layout_output_at(server->output_layout, view->x + 32, view->y + 32);
        struct wlr_box obox = {0};
        wlr_output_layout_get_box(server->output_layout, target_out, &obox);
        if (obox.width <= 0 || obox.height <= 0) {
            wlr_output_layout_get_box(server->output_layout, nullptr, &obox);
        }
        view->fullscreen = true;
        if (view->frame_tree && server->layer_top_tree) {
            wlr_scene_node_reparent(&view->frame_tree->node, server->layer_top_tree);
            wlr_scene_node_raise_to_top(&view->frame_tree->node);
        }
        if (view->kind == DTWM_VIEW_XDG && view->xdg_toplevel) {
            wlr_xdg_toplevel_set_fullscreen(view->xdg_toplevel, true);
        } else if (view->kind == DTWM_VIEW_XWAYLAND && view->xwayland_surface) {
            wlr_xwayland_surface_set_fullscreen(view->xwayland_surface, true);
        }
        if (obox.width > 0 && obox.height > 0) {
            view_apply_geometry(view, obox.x, obox.y, obox.width, obox.height);
        } else {
            dtwm_view_update_frame(view);
        }
    } else {
        view->fullscreen = false;
        if (view->frame_tree && server->workspace_tree) {
            wlr_scene_node_reparent(&view->frame_tree->node, server->workspace_tree);
            wlr_scene_node_raise_to_top(&view->frame_tree->node);
        }
        if (view->kind == DTWM_VIEW_XDG && view->xdg_toplevel) {
            wlr_xdg_toplevel_set_fullscreen(view->xdg_toplevel, false);
        } else if (view->kind == DTWM_VIEW_XWAYLAND && view->xwayland_surface) {
            wlr_xwayland_surface_set_fullscreen(view->xwayland_surface, false);
        }
        if (view->has_fs_saved_geom) {
            view->has_fs_saved_geom = false;
            view_apply_geometry(
                view, view->fs_saved_x, view->fs_saved_y, view->fs_saved_w, view->fs_saved_h
            );
        } else {
            dtwm_view_update_frame(view);
        }
    }
    dtwm_foreign_toplevel_sync(view);
    schedule_all_outputs_frame(server);
}

void dtwm_view_set_maximized(DtwmView *view, bool maximized) {
    if (view) view_set_maximized(view, maximized);
}

void dtwm_view_set_minimized(DtwmView *view, bool minimized) {
    if (view) view_set_minimized(view, minimized);
}

void dtwm_view_apply_geometry(DtwmView *view, int x, int y, int client_w, int client_h) {
    if (view) view_apply_geometry(view, x, y, client_w, client_h);
}

void dtwm_view_close(DtwmView *view) {
    view_close(view);
}

static int server_max_output_dpi(DtwmServer *server) {
    int max_dpi = dtwm_primary_output_dpi(server);
    DtwmOutput *out;
    wl_list_for_each(out, &server->outputs, link) {
        if (out->wlr_output && out->wlr_output->enabled && out->dpi > max_dpi) {
            max_dpi = out->dpi;
        }
    }
    return max_dpi > 0 ? max_dpi : 96;
}

static int g_loaded_cursor_phys_size = 0;

void dtwm_reload_cursor_theme(DtwmServer *server, const char *theme, int size) {
    if (!server) return;
    if (size < 12) size = 24;
    if (size > 128) size = 128;
    int max_dpi = server_max_output_dpi(server);
    int phys_size = (int)lround((double)size * (double)max_dpi / 96.0);
    if (phys_size < 12) phys_size = 12;
    if (phys_size > 256) phys_size = 256;
    const char *eff_theme = (theme && theme[0] && strcmp(theme, "default") != 0) ? theme : "";
    if (server->cursor_mgr && server->cursor_size == size &&
        g_loaded_cursor_phys_size == phys_size &&
        strcmp(server->cursor_theme, eff_theme) == 0) {
        wlr_xcursor_manager_load(server->cursor_mgr, 1.0f);
        return;
    }
    snprintf(server->cursor_theme, sizeof(server->cursor_theme), "%s", eff_theme);
    server->cursor_size = size;
    g_loaded_cursor_phys_size = phys_size;
    struct wlr_xcursor_manager *old_mgr = server->cursor_mgr;
    server->cursor_mgr = wlr_xcursor_manager_create(
        eff_theme[0] ? eff_theme : nullptr, (uint32_t)phys_size
    );
    if (server->cursor_mgr) {
        wlr_xcursor_manager_load(server->cursor_mgr, 1.0f);
        if (server->cursor) {
            wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr, "default");
        }
    }
    if (old_mgr) {
        wlr_xcursor_manager_destroy(old_mgr);
    }
}

static void reanchor_grabbed_view_for_cursor(DtwmServer *server, DtwmView *view) {
    if (!server || !view || server->grabbed_view != view ||
        server->cursor_mode != DTWM_CURSOR_MOVE || !server->cursor) {
        return;
    }
    int outer_w = 0, outer_h = 0, l = 0, t = 0, r = 0, b = 0;
    dtwm_view_outer_size(view, &outer_w, &outer_h);
    dtwm_view_insets(view, &l, &t, &r, &b);
    if (outer_w < 1) outer_w = 1;
    if (outer_h < 1) outer_h = 1;
    int ref_h = (server->grab_in_top_frame && t > 0) ? t : outer_h;
    view->x = (int)lround(server->cursor->x - server->grab_rx_ratio * (double)outer_w);
    view->y = (int)lround(server->cursor->y - server->grab_ry_ratio * (double)ref_h);
    server->grab_x = server->cursor->x;
    server->grab_y = server->cursor->y;
    server->grab_orig_box = (struct wlr_box){
        .x = view->x,
        .y = view->y,
        .width = view->client_w,
        .height = view->client_h,
    };
    server->pending_grab_box = server->grab_orig_box;
    server->last_title_click_view = nullptr;
}

static bool apply_external_view_scale_transition(DtwmView *view, double new_s) {
    if (!view || !view->server || view->kind != DTWM_VIEW_XDG || view->is_native_dpi ||
        !view->xdg_toplevel) {
        return false;
    }
    double old_s = view->external_client_scale > 0.25 ? view->external_client_scale : 1.0;
    if (fabs(new_s - old_s) <= 1e-4) {
        return false;
    }

    int log_w = 0, log_h = 0;
    if (view->mapped && !view->is_lock_dialog && view->client_w > 0 && view->client_h > 0) {
        log_w = (int)lround((double)view->client_w / old_s);
        log_h = (int)lround((double)view->client_h / old_s);
        if (log_w < 1) log_w = 1;
        if (log_h < 1) log_h = 1;
    }

    view->external_client_scale = new_s;
    notify_surface_tree_scale(view->xdg_toplevel->base->surface, new_s);
    sync_surface_preferred_color_description(view->server, view->xdg_toplevel->base->surface);
    DtwmPopup *popup;
    wl_list_for_each(popup, &view->server->popups, link) {
        if (popup->owner_view == view && popup->xdg_popup && popup->xdg_popup->base) {
            notify_surface_tree_scale(popup->xdg_popup->base->surface, new_s);
        }
    }

    if (log_w > 0 && log_h > 0) {
        if (!view->maximized) {
            int new_cw = (int)lround((double)log_w * new_s);
            int new_ch = (int)lround((double)log_h * new_s);
            if (new_cw < 1) new_cw = 1;
            if (new_ch < 1) new_ch = 1;
            view->client_w = new_cw;
            view->client_h = new_ch;
        }
        view->pending_resize_serial =
            send_xdg_toplevel_size_for_view(view, view->client_w, view->client_h);
    }

    if (view->server->grabbed_view == view && view->server->cursor_mode == DTWM_CURSOR_MOVE) {
        reanchor_grabbed_view_for_cursor(view->server, view);
    }
    if (view->frame_tree) {
        wlr_scene_node_set_position(&view->frame_tree->node, view->x, view->y);
    }
    dtwm_view_update_frame(view);
    dtwm_ime_update_popups(view->server);
    if (view == view->server->focused_view) {
        dtwm_publish_active_window_box(view->server);
    }
    return true;
}

void dtwm_sync_all_external_client_scales(DtwmServer *server) {
    if (!server) return;
    DtwmView *v;
    wl_list_for_each(v, &server->views, link) {
        if (v->kind != DTWM_VIEW_XDG || !v->xdg_toplevel) continue;
        struct wl_client *client = wl_resource_get_client(v->xdg_toplevel->resource);
        if (wl_client_is_native_dpi(server, client)) {
            v->is_native_dpi = true;
            v->external_client_scale = 1.0;
            if (v->mapped) {
                dtwm_notify_native_dpi_view_pos(
                    v, server->cursor_mode == DTWM_CURSOR_MOVE && server->grabbed_view == v
                );
            }
            continue;
        }
        double new_s = external_view_target_scale(v);
        if (!apply_external_view_scale_transition(v, new_s)) {
            notify_surface_tree_scale(v->xdg_toplevel->base->surface, new_s);
            dtwm_sync_external_view_scene(v);
        }
    }
}

void dtwm_reflow_views_for_outputs(DtwmServer *server) {
    if (!server) return;

    dtwm_reload_cursor_theme(server, server->cursor_theme, server->cursor_size);

    DtwmView *v;
    wl_list_for_each(v, &server->views, link) {
        if (!v->mapped || v->is_panel || v->is_subpanel || v->is_desktop_pin ||
            v->is_swallowed || v->is_lock_dialog) {
            continue;
        }
        if (v->kind == DTWM_VIEW_XWAYLAND && v->xwayland_surface && v->xwayland_surface->override_redirect) {
            continue;
        }
        int outer_w = 0, outer_h = 0, l = 0, t = 0, r = 0, b = 0;
        dtwm_view_outer_size(v, &outer_w, &outer_h);
        dtwm_view_insets(v, &l, &t, &r, &b);
        struct wlr_box ubox;
        dtwm_get_usable_output_box(server, (double)v->x + outer_w * 0.5, (double)v->y + outer_h * 0.5, &ubox);
        if (ubox.width <= 0 || ubox.height <= 0) continue;

        if (v->maximized) {
            int cw = ubox.width - l - r;
            int ch = ubox.height - t - b;
            if (cw < 64) cw = 64;
            if (ch < 64) ch = 64;
            view_apply_geometry(v, ubox.x, ubox.y, cw, ch);
            continue;
        }

        int nx = v->x;
        int ny = v->y;
        if (nx + outer_w > ubox.x + ubox.width) {
            nx = ubox.x + ubox.width - outer_w;
        }
        if (nx < ubox.x) {
            nx = ubox.x;
        }
        if (ny + outer_h > ubox.y + ubox.height) {
            ny = ubox.y + ubox.height - outer_h;
        }
        if (ny < ubox.y) {
            ny = ubox.y;
        }
        if (nx != v->x || ny != v->y) {
            view_apply_geometry(v, nx, ny, v->client_w, v->client_h);
        } else if (v->decorated) {
            dtwm_view_update_frame(v);
        }
    }
    wl_list_for_each(v, &server->views, link) {
        if (v->mapped && v->decorated && (v->is_panel || v->is_subpanel)) {
            dtwm_view_update_frame(v);
        }
    }
    dtwm_publish_active_window_box(server);
}

/* --- CDE Window Menu & Desktop Workspace Menu Overlay --- */
static void clamp_menu_to_output(DtwmServer *server, int mw, int mh) {
    struct wlr_box obox = {0};
    get_primary_output_box(server, server->menu_x, server->menu_y, &obox);
    if (obox.width > 0 && obox.height > 0) {
        if (server->menu_x + mw > obox.x + obox.width - 2) {
            server->menu_x = obox.x + obox.width - mw - 2;
        }
        if (server->menu_x < obox.x + 2) {
            server->menu_x = obox.x + 2;
        }
        if (server->menu_y + mh > obox.y + obox.height - 2) {
            server->menu_y = obox.y + obox.height - mh - 2;
        }
        if (server->menu_y < obox.y + 2) {
            server->menu_y = obox.y + 2;
        }
    }
}

static void update_window_menu_buffer(DtwmServer *server) {
    if (!server->menu_visible || !server->menu_buf) {
        return;
    }
    int mw = 0, mh = 0;
    int mdpi = server->menu_target
                   ? dtwm_metrics_for_view(server->menu_target).dpi
                   : dtwm_output_dpi_at(server, server->menu_x, server->menu_y);
    struct wlr_buffer *buf = nullptr;
    if (server->menu_is_root) {
        bool has_panel = (server->panel_view != nullptr && server->panel_view->mapped);
        bool panel_min = (has_panel && server->panel_view->minimized);
        buf = dtwm_render_root_menu(
            &server->palette, panel_min, has_panel, server->menu_hover_idx, mdpi, &mw, &mh
        );
    } else {
        buf = dtwm_render_window_menu(
            &server->palette, server->menu_target, server->menu_hover_idx, mdpi, &mw, &mh
        );
    }
    server->menu_w = mw;
    server->menu_h = mh;
    clamp_menu_to_output(server, mw, mh);
    if (buf) {
        wlr_scene_buffer_set_buffer(server->menu_buf, buf);
        wlr_buffer_drop(buf);
    }
    wlr_scene_node_set_position(&server->menu_buf->node, server->menu_x, server->menu_y);
    wlr_scene_node_set_enabled(&server->menu_buf->node, true);
}

static void open_window_menu(DtwmServer *server, DtwmView *view, int x, int y) {
    server->menu_visible = true;
    server->menu_is_root = false;
    server->menu_target = view;
    server->menu_x = x;
    server->menu_y = y;
    server->menu_hover_idx = -1;
    server->menu_open_ms = 0;
    server->menu_open_x = server->cursor ? server->cursor->x : x;
    server->menu_open_y = server->cursor ? server->cursor->y : y;
    server->menu_drag_moved = false;
    update_window_menu_buffer(server);
    if (view && view->mapped && view->decorated) {
        dtwm_view_update_frame(view);
    }
}

void dtwm_open_window_menu_for_view(DtwmServer *server, DtwmView *view, int x, int y) {
    if (!server || !view) return;
    open_window_menu(server, view, x, y);
}

static void open_root_menu(DtwmServer *server, int x, int y, uint32_t t_ms) {
    server->menu_visible = true;
    server->menu_is_root = true;
    server->menu_target = nullptr;
    server->menu_x = x;
    server->menu_y = y;
    server->menu_hover_idx = -1;
    server->menu_open_ms = t_ms;
    server->menu_open_x = server->cursor ? server->cursor->x : x;
    server->menu_open_y = server->cursor ? server->cursor->y : y;
    server->menu_drag_moved = false;
    update_window_menu_buffer(server);
}

static void close_window_menu(DtwmServer *server) {
    DtwmView *prev_target = (!server->menu_is_root) ? server->menu_target : nullptr;
    server->menu_visible = false;
    server->menu_is_root = false;
    server->menu_target = nullptr;
    server->menu_hover_idx = -1;
    server->menu_drag_moved = false;
    if (server->menu_buf) {
        wlr_scene_buffer_set_buffer(server->menu_buf, nullptr);
        wlr_scene_node_set_enabled(&server->menu_buf->node, false);
    }
    if (prev_target) {
        prev_target->pressed_part = DTWM_PART_NONE;
        if (prev_target->mapped && prev_target->decorated) {
            dtwm_view_update_frame(prev_target);
        }
    }
}

static int menu_item_at(DtwmServer *server, double lx, double ly) {
    int rx = (int)lx - server->menu_x;
    int ry = (int)ly - server->menu_y;
    int mdpi = server->menu_target
                   ? dtwm_metrics_for_view(server->menu_target).dpi
                   : dtwm_output_dpi_at(server, server->menu_x, server->menu_y);
    if (server->menu_is_root) {
        return dtwm_root_menu_item_at(rx, ry, server->menu_w, server->menu_h, mdpi);
    }
    DtwmMetrics m = dtwm_metrics_for_dpi(mdpi);
    int mh = m.menu_pad * 2 + DTWM_MENU_ITEM_COUNT * m.menu_item_h + m.menu_sep_h;
    if (rx < 0 || ry < 0 || rx >= m.menu_w || ry >= mh) {
        return -1;
    }
    int y = m.menu_pad;
    for (int i = 0; i < DTWM_MENU_ITEM_COUNT; ++i) {
        if (i == DTWM_MENU_ITEM_COUNT - 1) {
            y += m.menu_sep_h;
        }
        if (ry >= y && ry < y + m.menu_item_h) {
            return i;
        }
        y += m.menu_item_h;
    }
    return -1;
}

static void show_wireframe_outline(DtwmServer *server, int x, int y, int outer_w, int outer_h) {
    if (!server || !server->wireframe_buf) {
        return;
    }
    if (outer_w < 16) outer_w = 16;
    if (outer_h < 16) outer_h = 16;
    if (!server->wireframe_active || outer_w != server->wireframe_w || outer_h != server->wireframe_h) {
        struct wlr_buffer *buf = dtwm_render_wireframe_outline(outer_w, outer_h);
        if (!buf) {
            return;
        }
        wlr_scene_buffer_set_buffer(server->wireframe_buf, buf);
        wlr_buffer_drop(buf);
        server->wireframe_w = outer_w;
        server->wireframe_h = outer_h;
    }
    server->wireframe_active = true;
    wlr_scene_node_set_position(&server->wireframe_buf->node, x, y);
    wlr_scene_node_set_enabled(&server->wireframe_buf->node, true);
}

static void hide_wireframe_outline(DtwmServer *server) {
    if (!server) {
        return;
    }
    server->wireframe_active = false;
    server->wireframe_w = 0;
    server->wireframe_h = 0;
    if (server->wireframe_buf) {
        wlr_scene_buffer_set_buffer(server->wireframe_buf, nullptr);
        wlr_scene_node_set_enabled(&server->wireframe_buf->node, false);
    }
}

static bool view_is_open_xwayland_popup(const DtwmServer *server, const DtwmView *v) {
    if (!server || !v || v == server->popup_sink_view || !v->mapped ||
        v->kind != DTWM_VIEW_XWAYLAND || !v->xwayland_surface ||
        !v->xwayland_surface->override_redirect || !v->xwayland_surface->surface ||
        v->is_lock_dialog || v->is_desktop_pin || v->is_swallowed) {
        return false;
    }
    /* Ignore permanent off-screen / 1x1 X11 helper windows (e.g. _MOTIF_DRAG_WINDOW 10x10+-100+-100) */
    if (v->client_w <= 2 || v->client_h <= 2) {
        return false;
    }
    struct wlr_box vbox = {
        .x = v->x,
        .y = v->y,
        .width = v->client_w,
        .height = v->client_h,
    };
    return wlr_output_layout_intersects(server->output_layout, nullptr, &vbox);
}

static bool surface_is_open_xdg_popup(
    const DtwmServer *server, const struct wlr_surface *surface
) {
    if (!server || !surface) {
        return false;
    }
    const DtwmPopup *popup;
    wl_list_for_each(popup, &server->popups, link) {
        if (popup->xdg_popup && popup->xdg_popup->base &&
            popup->xdg_popup->base->surface == surface) {
            return true;
        }
    }
    struct wlr_xdg_surface *xdg =
        wlr_xdg_surface_try_from_wlr_surface((struct wlr_surface *)surface);
    return xdg && xdg->role == WLR_XDG_SURFACE_ROLE_POPUP;
}

static bool has_open_client_popup(const DtwmServer *server) {
    if (!server) return false;
    if (!wl_list_empty(&server->popups)) {
        return true;
    }
    const DtwmView *v;
    wl_list_for_each(v, &server->views, link) {
        if (view_is_open_xwayland_popup(server, v)) {
            return true;
        }
    }
    return false;
}

static void dismiss_open_client_popups_except_client(
    DtwmServer *server, uint32_t t_ms, const struct wl_client *keep_client
) {
    if (!server) {
        return;
    }
    /* Dismiss open native Wayland xdg_popups belonging to other clients */
    DtwmPopup *popup, *ptmp;
    wl_list_for_each_safe(popup, ptmp, &server->popups, link) {
        if (popup->xdg_popup) {
            if (keep_client && popup->xdg_popup->base && popup->xdg_popup->base->resource &&
                wl_resource_get_client(popup->xdg_popup->base->resource) == keep_client) {
                continue;
            }
            wlr_xdg_popup_destroy(popup->xdg_popup);
        }
    }

    /* Check whether any visible XWayland override-redirect popup/menu (e.g. Motif XmMenuShell) is open */
    DtwmView *or_view = nullptr;
    DtwmView *v;
    wl_list_for_each(v, &server->views, link) {
        if (!view_is_open_xwayland_popup(server, v)) {
            continue;
        }
        or_view = v;
        break;
    }
    if (!or_view || !server->xcb_conn || server->xcb_popup_sink_win == XCB_WINDOW_NONE) {
        return;
    }

    /* Choose a 1x1 X11 root coordinate outside all open override-redirect popups */
    struct wlr_box obox = {0};
    get_primary_output_box(server, server->cursor->x, server->cursor->y, &obox);
    int cand_pts[4][2] = {
        {obox.x, obox.y},
        {obox.x + (obox.width > 2 ? obox.width - 1 : 0), obox.y},
        {obox.x, obox.y + (obox.height > 2 ? obox.height - 1 : 0)},
        {obox.x + (obox.width > 2 ? obox.width - 1 : 0),
         obox.y + (obox.height > 2 ? obox.height - 1 : 0)},
    };
    int16_t sink_x = (int16_t)cand_pts[0][0];
    int16_t sink_y = (int16_t)cand_pts[0][1];
    for (int i = 0; i < 4; ++i) {
        int px = cand_pts[i][0];
        int py = cand_pts[i][1];
        bool inside_popup = false;
        wl_list_for_each(v, &server->views, link) {
            if (!view_is_open_xwayland_popup(server, v)) {
                continue;
            }
            if (px >= v->x && px < v->x + v->client_w &&
                py >= v->y && py < v->y + v->client_h) {
                inside_popup = true;
                break;
            }
        }
        if (!inside_popup) {
            sink_x = (int16_t)px;
            sink_y = (int16_t)py;
            break;
        }
    }

    /* Position and raise the X11 sink window at (sink_x, sink_y) so XAllowEvents(ReplayPointer)
     * lands harmlessly on xcb_popup_sink_win rather than any underlying X11 client window, then
     * inject the outside click via the mapped override-redirect surface's Wayland coordinates. */
    uint32_t cfg_vals[3] = {(uint32_t)(int32_t)sink_x, (uint32_t)(int32_t)sink_y, XCB_STACK_MODE_ABOVE};
    xcb_configure_window(
        server->xcb_conn,
        server->xcb_popup_sink_win,
        XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y | XCB_CONFIG_WINDOW_STACK_MODE,
        cfg_vals
    );
    xcb_flush(server->xcb_conn);

    struct wlr_xwayland_surface *or_xs = or_view->xwayland_surface;
    struct wlr_surface *or_surf = or_xs->surface;
    double sx = (double)sink_x - (double)or_xs->x;
    double sy = (double)sink_y - (double)or_xs->y;
    uint32_t ts = t_ms ? t_ms : dtwm_now_msec();
    wlr_seat_pointer_notify_enter(server->seat, or_surf, sx, sy);
    wlr_seat_pointer_notify_frame(server->seat);
    wlr_seat_pointer_notify_motion(server->seat, ts, sx, sy);
    wlr_seat_pointer_notify_frame(server->seat);
    wlr_seat_pointer_notify_button(server->seat, ts + 1u, BTN_LEFT, WL_POINTER_BUTTON_STATE_PRESSED);
    wlr_seat_pointer_notify_frame(server->seat);
    wlr_seat_pointer_notify_button(server->seat, ts + 2u, BTN_LEFT, WL_POINTER_BUTTON_STATE_RELEASED);
    wlr_seat_pointer_notify_frame(server->seat);
    wlr_seat_pointer_notify_clear_focus(server->seat);
    wlr_seat_pointer_notify_frame(server->seat);
}

static void dismiss_open_client_popups(DtwmServer *server, uint32_t t_ms) {
    dismiss_open_client_popups_except_client(server, t_ms, nullptr);
}

static void view_init_frame_scene_nodes(
    DtwmView *view,
    struct wlr_scene_tree *parent_tree,
    struct wlr_xdg_surface *xdg_base,
    struct wlr_surface *xw_surf
) {
    view->frame_tree = wlr_scene_tree_create(parent_tree);
    view->frame_tree->node.data = view;

    const DtwmRgba *wbg = &view->server->palette.window_bg.bg;
    float bg_col[4] = { (float)wbg->r, (float)wbg->g, (float)wbg->b, 1.0f };
    view->client_bg_rect = wlr_scene_rect_create(view->frame_tree, 1, 1, bg_col);
    wlr_scene_node_set_enabled(&view->client_bg_rect->node, false);

    if (xdg_base) {
        view->content_tree = wlr_scene_xdg_surface_create(view->frame_tree, xdg_base);
    } else if (xw_surf) {
        view->content_tree = wlr_scene_subsurface_tree_create(view->frame_tree, xw_surf);
    }
    if (view->content_tree) {
        view->content_tree->node.data = view;
    }
    view->tonemap_buf = wlr_scene_buffer_create(view->frame_tree, nullptr);
    if (view->tonemap_buf) {
        view->tonemap_buf->point_accepts_input = nullptr;
        wlr_scene_node_set_enabled(&view->tonemap_buf->node, false);
    }
    {
        float dim_col[4] = { 0.0f, 0.0f, 0.0f, 0.32f };
        view->modal_dim_rect = wlr_scene_rect_create(view->frame_tree, 1, 1, dim_col);
        wlr_scene_node_set_enabled(&view->modal_dim_rect->node, false);
    }

    view->frame_top_buf = wlr_scene_buffer_create(view->frame_tree, nullptr);
    view->frame_bottom_buf = wlr_scene_buffer_create(view->frame_tree, nullptr);
    view->frame_left_buf = wlr_scene_buffer_create(view->frame_tree, nullptr);
    view->frame_right_buf = wlr_scene_buffer_create(view->frame_tree, nullptr);

    view->popup_anchor_tree = wlr_scene_tree_create(view->frame_tree);
    view->popup_anchor_tree->node.data = view;
    if (xdg_base) {
        xdg_base->data = view->popup_anchor_tree;
    }
}

static void discover_split_resize_peers(DtwmView *view, uint32_t edges);

static bool view_in_active_resize(const DtwmServer *server, const DtwmView *view) {
    if (!server || !view || server->cursor_mode != DTWM_CURSOR_RESIZE) {
        return false;
    }
    if (server->grabbed_view == view) {
        return true;
    }
    for (int i = 0; i < server->split_peer_count; ++i) {
        if (server->split_peers[i] == view) {
            return true;
        }
    }
    return false;
}

static void clear_split_resize_peer(DtwmServer *server, DtwmView *view) {
    if (!server || !view) {
        return;
    }
    for (int i = 0; i < server->split_peer_count; ++i) {
        if (server->split_peers[i] == view) {
            server->split_peers[i] = nullptr;
        }
    }
}

static void begin_interactive(DtwmView *view, DtwmCursorMode mode, uint32_t edges) {
    DtwmServer *server = view->server;
    if (server->overview_visible) {
        dtwm_overview_set_visible(server, false);
    }
    dtwm_anim_cancel_for_view(server, view);
    close_window_menu(server);
    if (mode == DTWM_CURSOR_MOVE) {
        set_view_pressed_part(view, DTWM_PART_TITLE);
    }
    dismiss_open_client_popups(server, dtwm_now_msec());
    hide_wireframe_outline(server);
    server->split_peer_count = 0;
    if (mode == DTWM_CURSOR_RESIZE) {
        discover_split_resize_peers(view, edges);
        if (server->split_peer_count == 0) {
            view->tile_state = 0;
        }
    } else {
        view->tile_state = 0;
    }
    view->resize_inflight = false;
    view->has_queued_resize = false;
    view->resize_anchor_right = view->x + view->client_w;
    view->resize_anchor_bottom = view->y + view->client_h;
    view->active_resize_edges = (mode == DTWM_CURSOR_RESIZE) ? edges : 0;
    if (mode == DTWM_CURSOR_RESIZE && view->kind == DTWM_VIEW_XDG &&
        view->xdg_toplevel && view->xdg_toplevel->base->initialized) {
        wlr_xdg_toplevel_set_resizing(view->xdg_toplevel, true);
    }
    server->grabbed_view = view;
    server->cursor_mode = mode;
    server->grab_x = server->cursor->x;
    server->grab_y = server->cursor->y;
    {
        int ow = 0, oh = 0, l = 0, t = 0, r = 0, b = 0;
        dtwm_view_outer_size(view, &ow, &oh);
        dtwm_view_insets(view, &l, &t, &r, &b);
        double rx = ow > 0 ? (server->cursor->x - (double)view->x) / (double)ow : 0.5;
        if (rx < 0.0) rx = 0.0;
        if (rx > 1.0) rx = 1.0;
        server->grab_rx_ratio = rx;
        if (t > 0 && server->cursor->y >= (double)view->y &&
            server->cursor->y <= (double)(view->y + t)) {
            double ry = (server->cursor->y - (double)view->y) / (double)t;
            if (ry < 0.0) ry = 0.0;
            if (ry > 1.0) ry = 1.0;
            server->grab_in_top_frame = true;
            server->grab_ry_ratio = ry;
        } else {
            double ry = oh > 0 ? (server->cursor->y - (double)view->y) / (double)oh : 0.0;
            if (ry < 0.0) ry = 0.0;
            if (ry > 1.0) ry = 1.0;
            server->grab_in_top_frame = false;
            server->grab_ry_ratio = ry;
        }
    }
    server->grab_orig_box = (struct wlr_box){
        .x = view->x,
        .y = view->y,
        .width = view->client_w,
        .height = view->client_h,
    };
    server->pending_grab_box = server->grab_orig_box;
    server->grab_ignore_next_release = false;
    server->resize_edges = edges;
}

static void sync_xwayland_client_pos(DtwmView *view);

static void promote_subpanel_to_tool_window(DtwmView *view) {
    if (!view || !view->is_subpanel || view->subpanel_torn_off) {
        return;
    }
    DtwmMetrics m = dtwm_metrics_for_view(view);
    view->subpanel_torn_off = true;
    view->has_title = true;
    view->has_menu_btn = true;
    view->y -= m.title_h;
    if (view->y < 0) view->y = 0;
    if (view->frame_tree) {
        wlr_scene_node_set_position(&view->frame_tree->node, view->x, view->y);
    }
    sync_xwayland_client_pos(view);
    dtwm_view_update_frame(view);
    dtwm_ime_update_popups(view->server);

    if (view->kind == DTWM_VIEW_XWAYLAND && view->xwayland_surface && view->server->xcb_conn) {
        xcb_connection_t *conn = view->server->xcb_conn;
        const char *aname = "_DT_SUBPANEL_TORN_OFF";
        xcb_intern_atom_cookie_t ck = xcb_intern_atom(conn, 0, (uint16_t)strlen(aname), aname);
        xcb_intern_atom_reply_t *rep = xcb_intern_atom_reply(conn, ck, nullptr);
        if (rep && rep->atom != XCB_ATOM_NONE) {
            uint32_t one = 1;
            xcb_change_property(
                conn, XCB_PROP_MODE_REPLACE, view->xwayland_surface->window_id,
                rep->atom, XCB_ATOM_CARDINAL, 32, 1, &one
            );
            xcb_flush(conn);
        }
        free(rep);
    }
}

static bool view_is_normal_app(const DtwmView *v);

static void spawn_desktop_command(DtwmServer *server, const char *prog, const char *arg1) {
    if (!server || !prog || !prog[0]) {
        return;
    }
    const char *base = strrchr(prog, '/');
    base = base ? base + 1 : prog;
    if (strcmp(base, "dtaction") != 0) {
        dtwm_notify_panel_busy_start(server);
    }
    pid_t pid = fork();
    if (pid < 0) {
        return;
    }
    if (pid == 0) {
        /* Double-fork so init reaps the grandchild without interfering with wlr_xwayland */
        sigset_t empty_mask;
        sigemptyset(&empty_mask);
        sigprocmask(SIG_SETMASK, &empty_mask, nullptr);
        setsid();
        pid_t gpid = fork();
        if (gpid != 0) {
            _exit(0);
        }
        if (server->xwayland && server->xwayland->display_name) {
            setenv("DISPLAY", server->xwayland->display_name, 1);
        }
        if (server->wayland_socket) {
            setenv("WAYLAND_DISPLAY", server->wayland_socket, 1);
        }
        const char *home = getenv("HOME");
        if (home && home[0]) {
            (void)chdir(home);
        }
        char *args[3] = {(char *)prog, (char *)arg1, nullptr};
        execv(prog, args);
        _exit(127);
    }
    (void)waitpid(pid, nullptr, 0);
}

static void shuffle_workspace_up(DtwmServer *server) {
    if (!server || !server->workspace_tree) {
        return;
    }
    struct wlr_scene_node *node;
    wl_list_for_each(node, &server->workspace_tree->children, link) {
        DtwmView *v = node->data;
        if (v && view_is_normal_app(v)) {
            focus_view(server, v, nullptr);
            return;
        }
    }
}

static void shuffle_workspace_down(DtwmServer *server) {
    if (!server || !server->workspace_tree) {
        return;
    }
    DtwmView *top_v = nullptr;
    struct wlr_scene_node *node;
    wl_list_for_each_reverse(node, &server->workspace_tree->children, link) {
        DtwmView *v = node->data;
        if (v && view_is_normal_app(v)) {
            top_v = v;
            break;
        }
    }
    if (!top_v) {
        return;
    }
    if (top_v->frame_tree) {
        wlr_scene_node_lower_to_bottom(&top_v->frame_tree->node);
    }
    if (top_v->kind == DTWM_VIEW_XWAYLAND && top_v->xwayland_surface) {
        wlr_xwayland_surface_restack(top_v->xwayland_surface, nullptr, XCB_STACK_MODE_BELOW);
    }
    DtwmView *next_top = nullptr;
    wl_list_for_each_reverse(node, &server->workspace_tree->children, link) {
        DtwmView *v = node->data;
        if (v && view_is_normal_app(v)) {
            next_top = v;
            break;
        }
    }
    if (next_top && next_top != top_v) {
        focus_view_ex(server, next_top, nullptr, false);
    }
}

static void refresh_workspace_desktop(DtwmServer *server) {
    if (!server) {
        return;
    }
    dtwm_update_all_backdrops(server);
    dtwm_icons_relayout(server);
    dtwm_update_front_panel(server);
    DtwmView *v;
    wl_list_for_each(v, &server->views, link) {
        if (v->mapped && v->decorated) {
            dtwm_view_update_frame(v);
        }
    }
    DtwmOutput *out;
    wl_list_for_each(out, &server->outputs, link) {
        if (out->wlr_output) {
            wlr_output_schedule_frame(out->wlr_output);
        }
    }
}

static xcb_atom_t intern_xcb_atom_now(xcb_connection_t *conn, const char *name, bool only_if_exists) {
    if (!conn || !name) return XCB_ATOM_NONE;
    xcb_intern_atom_cookie_t ck = xcb_intern_atom(conn, only_if_exists ? 1 : 0, (uint16_t)strlen(name), name);
    xcb_intern_atom_reply_t *rep = xcb_intern_atom_reply(conn, ck, nullptr);
    if (!rep) return XCB_ATOM_NONE;
    xcb_atom_t atom = rep->atom;
    free(rep);
    return atom;
}

static xcb_window_t find_live_dtsession_window_xcb(DtwmServer *server) {
    if (!server || !server->xcb_conn || server->xcb_root == XCB_WINDOW_NONE) {
        return XCB_WINDOW_NONE;
    }
    xcb_atom_t sm_info = intern_xcb_atom_now(server->xcb_conn, "_DT_SM_WINDOW_INFO", true);
    if (sm_info == XCB_ATOM_NONE) return XCB_WINDOW_NONE;
    xcb_get_property_cookie_t ck = xcb_get_property(
        server->xcb_conn, 0, server->xcb_root, sm_info, sm_info, 0, 2
    );
    xcb_get_property_reply_t *rep = xcb_get_property_reply(server->xcb_conn, ck, nullptr);
    if (!rep) return XCB_WINDOW_NONE;
    xcb_window_t sm_win = XCB_WINDOW_NONE;
    if (rep->format == 32 && xcb_get_property_value_length(rep) >= 8) {
        const uint32_t *vals = (const uint32_t *)xcb_get_property_value(rep);
        sm_win = (xcb_window_t)vals[1];
    }
    free(rep);
    if (sm_win == XCB_WINDOW_NONE) return XCB_WINDOW_NONE;

    xcb_get_window_attributes_cookie_t ack = xcb_get_window_attributes(server->xcb_conn, sm_win);
    xcb_get_window_attributes_reply_t *arep = xcb_get_window_attributes_reply(server->xcb_conn, ack, nullptr);
    if (!arep) return XCB_WINDOW_NONE;
    free(arep);

    xcb_atom_t sm_state = intern_xcb_atom_now(server->xcb_conn, "_DT_SM_STATE_INFO", true);
    if (sm_state == XCB_ATOM_NONE) return XCB_WINDOW_NONE;
    xcb_get_property_cookie_t sck = xcb_get_property(
        server->xcb_conn, 0, sm_win, sm_state, sm_state, 0, 16
    );
    xcb_get_property_reply_t *srep = xcb_get_property_reply(server->xcb_conn, sck, nullptr);
    if (!srep) return XCB_WINDOW_NONE;
    bool has_state = xcb_get_property_value_length(srep) > 0;
    free(srep);
    return has_state ? sm_win : XCB_WINDOW_NONE;
}

static bool has_live_ttsession_prop_xcb(DtwmServer *server) {
    if (!server || !server->xcb_conn || server->xcb_root == XCB_WINDOW_NONE) {
        return false;
    }
    xcb_atom_t tt_atom = intern_xcb_atom_now(server->xcb_conn, "_SUN_TT_SESSION", true);
    if (tt_atom == XCB_ATOM_NONE) {
        tt_atom = intern_xcb_atom_now(server->xcb_conn, "_DT_TT_SESSION", true);
    }
    if (tt_atom == XCB_ATOM_NONE) return false;
    xcb_get_property_cookie_t ck = xcb_get_property(
        server->xcb_conn, 0, server->xcb_root, tt_atom, XCB_GET_PROPERTY_TYPE_ANY, 0, 64
    );
    xcb_get_property_reply_t *rep = xcb_get_property_reply(server->xcb_conn, ck, nullptr);
    if (!rep) return false;
    bool ok = xcb_get_property_value_length(rep) > 0;
    free(rep);
    return ok;
}

static void request_root_menu_logout(DtwmServer *server) {
    xcb_window_t sm_win = find_live_dtsession_window_xcb(server);
    bool tt_up = has_live_ttsession_prop_xcb(server);
    if (tt_up && (sm_win != XCB_WINDOW_NONE || server->panel_pid > 0)) {
        spawn_desktop_command(server, CDE_INSTALLATION_TOP "/bin/dtaction", "ExitSession");
        return;
    }
    if (sm_win != XCB_WINDOW_NONE && server->xcb_conn) {
        xcb_atom_t proto = intern_xcb_atom_now(server->xcb_conn, "_DT_SM_WM_PROTOCOL", false);
        xcb_atom_t exit_a = intern_xcb_atom_now(server->xcb_conn, "_DT_WM_EXIT_SESSION", false);
        if (proto != XCB_ATOM_NONE && exit_a != XCB_ATOM_NONE) {
            xcb_client_message_event_t ev = {0};
            ev.response_type = XCB_CLIENT_MESSAGE;
            ev.format = 32;
            ev.window = sm_win;
            ev.type = proto;
            ev.data.data32[0] = exit_a;
            ev.data.data32[1] = XCB_CURRENT_TIME;
            xcb_send_event(server->xcb_conn, 0, sm_win, XCB_EVENT_MASK_NO_EVENT, (const char *)&ev);
            xcb_flush(server->xcb_conn);
            return;
        }
    }
    server->shutting_down = true;
    wl_display_terminate(server->wl_display);
}

static void execute_root_menu_action(DtwmServer *server, int idx) {
    switch (idx) {
    case 0: /* Open Terminal */
        spawn_desktop_command(server, CDE_INSTALLATION_TOP "/bin/dtterm", nullptr);
        break;
    case 1: /* Open File Manager */
        spawn_desktop_command(server, CDE_INSTALLATION_TOP "/bin/dtfile", nullptr);
        break;
    case 2: /* Application Manager */
        spawn_desktop_command(server, CDE_INSTALLATION_TOP "/bin/dtaction", "Dtappmgr");
        break;
    case 3: /* Change Backdrop... */
        spawn_desktop_command(server, CDE_INSTALLATION_TOP "/bin/dtstyle", "-backdrop");
        break;
    case 4: /* Display Settings... */
        spawn_desktop_command(server, CDE_INSTALLATION_TOP "/bin/dtstyle", "-monitors");
        break;
    case 5: /* Style Manager... */
        spawn_desktop_command(server, CDE_INSTALLATION_TOP "/bin/dtstyle", nullptr);
        break;
    case 6: /* Clean Up Icons */
        dtwm_icons_pack(server);
        break;
    case 7: /* Shuffle Up */
        shuffle_workspace_up(server);
        break;
    case 8: /* Shuffle Down */
        shuffle_workspace_down(server);
        break;
    case 9: /* Minimize / Restore Front Panel */
        if (server->panel_view && server->panel_view->mapped) {
            view_set_minimized(server->panel_view, !server->panel_view->minimized);
            dtwm_update_front_panel(server);
        }
        break;
    case 10: /* Refresh */
        refresh_workspace_desktop(server);
        break;
    case 11: /* Lock Screen */
        spawn_desktop_command(server, CDE_INSTALLATION_TOP "/bin/dtaction", "LockDisplay");
        break;
    case 12: /* Log Out... */
        request_root_menu_logout(server);
        break;
    default:
        break;
    }
}

static void execute_menu_action(DtwmServer *server, int idx) {
    bool is_root = server->menu_is_root;
    DtwmView *v = server->menu_target;
    close_window_menu(server);
    if (is_root) {
        execute_root_menu_action(server, idx);
        return;
    }
    if (!v) {
        return;
    }
    switch (idx) {
    case 0: /* Restore */
        if (v->minimized) {
            focus_view(server, v, nullptr);
        } else if (v->maximized) {
            view_set_maximized(v, false);
        }
        break;
    case 1: /* Move */
        begin_interactive(v, DTWM_CURSOR_MOVE, 0);
        server->grab_ignore_next_release = (server->pointer_buttons_down > 0);
        if (!server->move_opaque && !v->is_panel) {
            int ow = 0, oh = 0;
            dtwm_view_outer_size(v, &ow, &oh);
            show_wireframe_outline(server, v->x, v->y, ow, oh);
        }
        break;
    case 2: /* Size */
        begin_interactive(v, DTWM_CURSOR_RESIZE, WLR_EDGE_BOTTOM | WLR_EDGE_RIGHT);
        server->grab_ignore_next_release = (server->pointer_buttons_down > 0);
        if (!server->move_opaque) {
            int ow = 0, oh = 0;
            dtwm_view_outer_size(v, &ow, &oh);
            show_wireframe_outline(server, v->x, v->y, ow, oh);
        }
        break;
    case 3: /* Minimize */
        view_set_minimized(v, true);
        break;
    case 4: /* Maximize */
        if (v->minimized) {
            focus_view(server, v, nullptr);
        }
        if (!v->maximized) {
            view_set_maximized(v, true);
        }
        break;
    case 5: /* Lower */
        if (v->frame_tree) {
            wlr_scene_node_lower_to_bottom(&v->frame_tree->node);
        }
        break;
    case 6: { /* Occupy All Workspaces / Unoccupy Other Workspaces */
        uint32_t all_mask = (1u << server->num_workspaces) - 1u;
        if ((v->workspace_mask & all_mask) == all_mask) {
            dtwm_view_set_workspace_mask(v, 1u << server->current_workspace);
        } else {
            dtwm_view_set_workspace_mask(v, all_mask);
        }
        break;
    }
    case 7: /* Close */
        view_close(v);
        break;
    default:
        break;
    }
}

/* --- Snap Preview & Task Switcher --- */
static DtwmSnapZone compute_snap_zone(DtwmServer *server, double cx, double cy, struct wlr_box *snap_box) {
    struct wlr_box obox;
    dtwm_get_usable_output_box(server, cx, cy, &obox);
    DtwmMetrics m = dtwm_metrics_for_dpi(dtwm_output_dpi_at(server, cx, cy));
    bool left = (cx - obox.x) < m.snap_thresh;
    bool right = (obox.x + obox.width - cx) < m.snap_thresh;
    bool top = (cy - obox.y) < m.snap_thresh;
    bool bottom = (obox.y + obox.height - cy) < m.snap_thresh;

    int hw = obox.width / 2;
    int hh = obox.height / 2;
    if (left && top) {
        *snap_box = (struct wlr_box){obox.x, obox.y, hw, hh};
        return DTWM_SNAP_NW;
    }
    if (right && top) {
        *snap_box = (struct wlr_box){obox.x + hw, obox.y, obox.width - hw, hh};
        return DTWM_SNAP_NE;
    }
    if (left && bottom) {
        *snap_box = (struct wlr_box){obox.x, obox.y + hh, hw, obox.height - hh};
        return DTWM_SNAP_SW;
    }
    if (right && bottom) {
        *snap_box = (struct wlr_box){obox.x + hw, obox.y + hh, obox.width - hw, obox.height - hh};
        return DTWM_SNAP_SE;
    }
    if (left) {
        *snap_box = (struct wlr_box){obox.x, obox.y, hw, obox.height};
        return DTWM_SNAP_LEFT;
    }
    if (right) {
        *snap_box = (struct wlr_box){obox.x + hw, obox.y, obox.width - hw, obox.height};
        return DTWM_SNAP_RIGHT;
    }
    return DTWM_SNAP_NONE;
}

static void update_snap_preview(DtwmServer *server, DtwmSnapZone zone, const struct wlr_box *box) {
    server->active_snap = zone;
    if (zone == DTWM_SNAP_NONE) {
        wlr_scene_buffer_set_buffer(server->snap_preview_buf, nullptr);
        wlr_scene_node_set_enabled(&server->snap_preview_buf->node, false);
        return;
    }
    struct wlr_buffer *buf = dtwm_render_snap_preview(&server->palette, box->width, box->height);
    if (buf) {
        wlr_scene_buffer_set_buffer(server->snap_preview_buf, buf);
        wlr_buffer_drop(buf);
        wlr_scene_node_set_position(&server->snap_preview_buf->node, box->x, box->y);
        wlr_scene_node_set_enabled(&server->snap_preview_buf->node, true);
    }
}

static bool view_is_normal_app(const DtwmView *v) {
    if (v->kind == DTWM_VIEW_XWAYLAND && v->xwayland_surface &&
        v->xwayland_surface->override_redirect) {
        return false;
    }
    return dtwm_view_visible_on_current_ws(v) &&
           !v->is_swallowed && !v->is_desktop_pin && !v->is_panel && !v->is_subpanel &&
           !v->is_lock_dialog;
}

void dtwm_restore_view_focus(DtwmServer *server, DtwmView *view) {
    if (!server || !view || !view->mapped) return;
    if ((view->workspace_mask & (1u << server->current_workspace)) == 0) {
        for (uint32_t ws = 0; ws < server->num_workspaces; ++ws) {
            if (view->workspace_mask & (1u << ws)) {
                dtwm_switch_workspace(server, ws);
                break;
            }
        }
    }
    focus_view(server, view, nullptr);
}

static void cycle_focus_without_osd(DtwmServer *server) {
    DtwmView *first = nullptr;
    DtwmView *after_focused = nullptr;
    bool seen_focused = false;
    DtwmView *v;
    wl_list_for_each(v, &server->views, link) {
        if (!view_is_normal_app(v)) {
            continue;
        }
        if (!first) {
            first = v;
        }
        if (v == server->focused_view) {
            seen_focused = true;
            continue;
        }
        if (seen_focused) {
            after_focused = v;
            break;
        }
    }
    DtwmView *chosen = after_focused ? after_focused : first;
    if (chosen) {
        focus_view_ex(server, chosen, nullptr, server->focus_auto_raise);
    }
}

static void show_or_cycle_task_switcher(DtwmServer *server) {
    int count = 0;
    DtwmView *v;
    wl_list_for_each(v, &server->views, link) {
        if (view_is_normal_app(v)) count++;
    }
    if (count == 0) {
        return;
    }
    if (!server->switcher_visible) {
        server->switcher_visible = true;
        server->switcher_index = (count > 1) ? 1 : 0;
    } else {
        server->switcher_index = (server->switcher_index + 1) % count;
    }
    int sw = 0, sh = 0;
    struct wlr_buffer *buf = dtwm_render_task_switcher(server, &sw, &sh);
    if (buf) {
        struct wlr_box obox;
        get_primary_output_box(server, server->cursor->x, server->cursor->y, &obox);
        wlr_scene_buffer_set_buffer(server->switcher_buf, buf);
        wlr_buffer_drop(buf);
        wlr_scene_node_set_position(
            &server->switcher_buf->node,
            obox.x + (obox.width - sw) / 2,
            obox.y + (obox.height - sh) / 2
        );
        wlr_scene_node_set_enabled(&server->switcher_buf->node, true);
    }
}

static void hide_task_switcher(DtwmServer *server, bool activate_selected) {
    if (!server->switcher_visible) {
        return;
    }
    DtwmView *chosen = nullptr;
    if (activate_selected) {
        int count = 0;
        DtwmView *v;
        wl_list_for_each(v, &server->views, link) {
            if (view_is_normal_app(v)) count++;
        }
        if (count > 0) {
            int target = server->switcher_index % count;
            int idx = 0;
            wl_list_for_each(v, &server->views, link) {
                if (!view_is_normal_app(v)) continue;
                if (idx == target) {
                    chosen = v;
                    break;
                }
                idx++;
            }
        }
    }
    server->switcher_visible = false;
    wlr_scene_buffer_set_buffer(server->switcher_buf, nullptr);
    wlr_scene_node_set_enabled(&server->switcher_buf->node, false);
    if (chosen) {
        focus_view(server, chosen, nullptr);
    }
}

/* --- Hit Testing Across Managed Views & Unmanaged Surfaces --- */
static DtwmView *desktop_view_at(
    DtwmServer *server,
    double lx,
    double ly,
    struct wlr_surface **out_surface,
    double *sx,
    double *sy,
    DtwmFramePart *out_part
) {
    *out_surface = nullptr;
    *out_part = DTWM_PART_NONE;

    /* First check scene graph for popups / unmanaged XWayland menus / layer surfaces / client surfaces.
     * Temporarily hide the cursor-attached drag_icon_tree and any xdg-toplevel-drag-v1 attached window
     * so they never intercept hit-testing over drop targets underneath. */
    bool restore_drag_icon = false;
    if (server->drag_icon_tree && server->drag_icon_tree->node.enabled) {
        wlr_scene_node_set_enabled(&server->drag_icon_tree->node, false);
        restore_drag_icon = true;
    }
    DtwmView *drag_attached_view = dtwm_toplevel_drag_attached_view(server);
    bool restore_drag_view = false;
    if (drag_attached_view && drag_attached_view->frame_tree &&
        drag_attached_view->frame_tree->node.enabled) {
        wlr_scene_node_set_enabled(&drag_attached_view->frame_tree->node, false);
        restore_drag_view = true;
    }
    struct wlr_scene_node *node = wlr_scene_node_at(&server->scene->tree.node, lx, ly, sx, sy);
    if (restore_drag_view && drag_attached_view && drag_attached_view->frame_tree) {
        wlr_scene_node_set_enabled(&drag_attached_view->frame_tree->node, true);
    }
    if (restore_drag_icon && server->drag_icon_tree) {
        wlr_scene_node_set_enabled(&server->drag_icon_tree->node, true);
    }
    if (node && node->type == WLR_SCENE_NODE_BUFFER) {
        struct wlr_scene_buffer *sbuf = wlr_scene_buffer_from_node(node);
        struct wlr_scene_surface *ssurf = wlr_scene_surface_try_from_buffer(sbuf);
        if (ssurf) {
            *out_surface = ssurf->surface;
            /* Walk ancestor scene_trees to see if owned by a DtwmView */
            struct wlr_scene_tree *tree = node->parent;
            while (tree && !tree->node.data) {
                tree = tree->node.parent;
            }
            if (tree && tree->node.data) {
                DtwmView *v = tree->node.data;
                *out_part = DTWM_PART_CLIENT;
                return v;
            }
            return nullptr;
        }
        /* Could be one of a view's server-side CDE bevel strip buffers! */
        if (node->parent && node->parent->node.data) {
            DtwmView *v = node->parent->node.data;
            *out_part = dtwm_frame_hit_test(v, (int)(lx - v->x), (int)(ly - v->y));
            return v;
        }
    } else if (node && node->type == WLR_SCENE_NODE_RECT &&
               node->parent && node->parent->node.data) {
        DtwmView *v = node->parent->node.data;
        *out_part = DTWM_PART_CLIENT;
        return v;
    }
    return nullptr;
}

/* --- Pointer Motion / Button / Axis --- */
static void process_cursor_move(DtwmServer *server) {
    DtwmView *v = server->grabbed_view;
    if (!v) return;
    if (v->maximized) {
        view_set_maximized(v, false);
        server->grab_orig_box.x = (int)server->cursor->x - v->client_w / 2;
        server->grab_orig_box.y = (int)server->cursor->y - 12;
        server->grab_orig_box.width = v->client_w;
        server->grab_orig_box.height = v->client_h;
        server->grab_x = server->cursor->x;
        server->grab_y = server->cursor->y;
    }
    int nx = server->grab_orig_box.x + (int)(server->cursor->x - server->grab_x);
    int ny = server->grab_orig_box.y + (int)(server->cursor->y - server->grab_y);
    if (shift_is_held(server)) {
        DtwmMetrics gm = dtwm_metrics_for_view(v);
        nx = align_to_grid(nx, gm.grid_sz);
        ny = align_to_grid(ny, gm.grid_sz);
    }
    if (v->is_panel) {
        if (nx == v->x && ny == v->y) {
            return;
        }
        v->x = nx;
        v->y = ny;
        wlr_scene_node_set_position(&v->frame_tree->node, v->x, v->y);
        sync_xwayland_client_pos(v);
        dtwm_publish_active_window_box(server);
        server->panel_user_moved = true;
        server->panel_x = v->x;
        server->panel_y = v->y;
        return;
    }

    struct wlr_box sbox = {0};
    DtwmSnapZone zone = compute_snap_zone(server, server->cursor->x, server->cursor->y, &sbox);
    update_snap_preview(server, zone, &sbox);

    if (!server->move_opaque) {
        int ow = 0, oh = 0;
        dtwm_view_outer_size(v, &ow, &oh);
        server->pending_grab_box = (struct wlr_box){
            .x = nx,
            .y = ny,
            .width = v->client_w,
            .height = v->client_h,
        };
        show_wireframe_outline(server, nx, ny, ow, oh);
        return;
    }

    hide_wireframe_outline(server);
    if (nx == v->x && ny == v->y) {
        return;
    }
    v->x = nx;
    v->y = ny;
    if (v->kind == DTWM_VIEW_XDG && !v->is_lock_dialog && !v->is_subpanel) {
        if (v->is_native_dpi) {
            dtwm_notify_native_dpi_view_pos(v, true);
        } else {
            double target_s = external_view_target_scale(v);
            if (apply_external_view_scale_transition(v, target_s)) {
                return;
            }
        }
    }
    wlr_scene_node_set_position(&v->frame_tree->node, v->x, v->y);
    sync_xwayland_client_pos(v);
    dtwm_ime_update_popups(server);
    dtwm_publish_active_window_box(server);
}

static void view_resize_increments(const DtwmView *v, int *out_inc_w, int *out_inc_h) {
    int iw = 1, ih = 1;
    if (v && v->kind == DTWM_VIEW_XWAYLAND && v->xwayland_surface && v->xwayland_surface->size_hints) {
        const xcb_size_hints_t *sh = v->xwayland_surface->size_hints;
        if ((sh->flags & XCB_ICCCM_SIZE_HINT_P_RESIZE_INC) != 0) {
            if (sh->width_inc > 1 && sh->width_inc <= 256) iw = sh->width_inc;
            if (sh->height_inc > 1 && sh->height_inc <= 256) ih = sh->height_inc;
        }
    }
    *out_inc_w = iw;
    *out_inc_h = ih;
}

static void discover_split_resize_peers(DtwmView *view, uint32_t edges) {
    if (!view || !view->server || view->tile_state == 0 || view->maximized) {
        return;
    }
    /* Only single inner divider edges participate in linked split resizing */
    if (edges != WLR_EDGE_LEFT && edges != WLR_EDGE_RIGHT &&
        edges != WLR_EDGE_TOP && edges != WLR_EDGE_BOTTOM) {
        return;
    }
    DtwmServer *server = view->server;
    server->split_peer_count = 0;
    int vow = 0, voh = 0;
    dtwm_view_outer_size(view, &vow, &voh);
    int vx1 = view->x, vy1 = view->y, vx2 = view->x + vow, vy2 = view->y + voh;
    int vinc_w = 1, vinc_h = 1;
    view_resize_increments(view, &vinc_w, &vinc_h);

    DtwmView *cand;
    wl_list_for_each(cand, &server->views, link) {
        if (server->split_peer_count >= DTWM_MAX_SPLIT_PEERS) break;
        if (cand == view || !cand->mapped || cand->minimized || cand->maximized ||
            cand->tile_state == 0 || !cand->has_resize_handles ||
            cand->is_panel || cand->is_subpanel || cand->is_desktop_pin ||
            !dtwm_view_visible_on_current_ws(cand)) {
            continue;
        }
        int cow = 0, coh = 0;
        dtwm_view_outer_size(cand, &cow, &coh);
        int cx1 = cand->x, cy1 = cand->y, cx2 = cand->x + cow, cy2 = cand->y + coh;
        int cinc_w = 1, cinc_h = 1;
        view_resize_increments(cand, &cinc_w, &cinc_h);
        int tol_x = 12 + (vinc_w > 1 ? vinc_w : 0) + (cinc_w > 1 ? cinc_w : 0);
        int tol_y = 12 + (vinc_h > 1 ? vinc_h : 0) + (cinc_h > 1 ? cinc_h : 0);
        uint32_t pedge = 0;

        if (edges == WLR_EDGE_RIGHT) {
            bool y_ov = (cy1 < vy2 - 24 && cy2 > vy1 + 24);
            if (y_ov && abs(cx1 - vx2) <= tol_x) pedge = WLR_EDGE_LEFT;
        } else if (edges == WLR_EDGE_LEFT) {
            bool y_ov = (cy1 < vy2 - 24 && cy2 > vy1 + 24);
            if (y_ov && abs(cx2 - vx1) <= tol_x) pedge = WLR_EDGE_RIGHT;
        } else if (edges == WLR_EDGE_BOTTOM) {
            bool x_ov = (cx1 < vx2 - 24 && cx2 > vx1 + 24);
            if (x_ov && abs(cy1 - vy2) <= tol_y) pedge = WLR_EDGE_TOP;
        } else if (edges == WLR_EDGE_TOP) {
            bool x_ov = (cx1 < vx2 - 24 && cx2 > vx1 + 24);
            if (x_ov && abs(cy2 - vy1) <= tol_y) pedge = WLR_EDGE_BOTTOM;
        }
        if (pedge != 0) {
            int idx = server->split_peer_count++;
            server->split_peers[idx] = cand;
            server->split_peer_edges[idx] = pedge;
            server->split_peer_orig_boxes[idx] = (struct wlr_box){
                .x = cand->x,
                .y = cand->y,
                .width = cand->client_w,
                .height = cand->client_h,
            };
            cand->resize_inflight = false;
            cand->has_queued_resize = false;
            cand->resize_anchor_right = cand->x + cand->client_w;
            cand->resize_anchor_bottom = cand->y + cand->client_h;
            cand->active_resize_edges = pedge;
            if (cand->kind == DTWM_VIEW_XDG && cand->xdg_toplevel &&
                cand->xdg_toplevel->base->initialized) {
                wlr_xdg_toplevel_set_resizing(cand->xdg_toplevel, true);
            }
        }
    }
}

static void dispatch_view_live_resize(DtwmView *pv, int nx, int ny, int nw, int nh, uint32_t now_ms) {
    if (!pv || !pv->mapped) return;
    if (nx == pv->x && ny == pv->y && nw == pv->client_w && nh == pv->client_h &&
        !pv->has_queued_resize) {
        return;
    }
    if (pv->resize_inflight && (now_ms - pv->resize_sent_ms) < 250u) {
        pv->has_queued_resize = true;
        pv->queued_x = nx;
        pv->queued_y = ny;
        pv->queued_w = nw;
        pv->queued_h = nh;
        if (pv->server && pv->server->resize_flush_timer) {
            wl_event_source_timer_update(pv->server->resize_flush_timer, 250);
        }
        return;
    }
    pv->resize_inflight = true;
    pv->has_queued_resize = false;
    pv->resize_sent_ms = now_ms;
    if (pv->kind == DTWM_VIEW_XDG && pv->xdg_toplevel) {
        view_send_xdg_interactive_resize(pv, nw, nh);
    } else {
        view_apply_geometry(pv, nx, ny, nw, nh);
    }
}

static void finish_split_resize_peers(DtwmServer *server) {
    if (!server) return;
    for (int i = 0; i < server->split_peer_count; ++i) {
        DtwmView *pv = server->split_peers[i];
        server->split_peers[i] = nullptr;
        if (!pv || !pv->mapped) continue;
        if (pv->kind == DTWM_VIEW_XDG && pv->xdg_toplevel &&
            pv->xdg_toplevel->base->initialized) {
            wlr_xdg_toplevel_set_resizing(pv->xdg_toplevel, false);
        }
        if (!pv->resize_inflight && pv->has_queued_resize) {
            view_dispatch_queued_resize(pv, true);
        } else if (!pv->resize_inflight && !pv->has_queued_resize) {
            pv->active_resize_edges = 0;
        }
    }
    server->split_peer_count = 0;
}

/* --- Live Spatial Window Overview (Super / 3-finger swipe-up / f.toggle_overview) --- */

static bool overview_reject_input(struct wlr_scene_buffer *buf, double *sx, double *sy) {
    (void)buf; (void)sx; (void)sy;
    return false;
}

static bool view_eligible_for_overview(const DtwmView *v) {
    if (!v || !v->mapped || v->is_panel || v->is_subpanel || v->is_desktop_pin ||
        v->is_swallowed || v->is_lock_dialog) {
        return false;
    }
    if (v->kind == DTWM_VIEW_XWAYLAND && v->xwayland_surface &&
        v->xwayland_surface->override_redirect) {
        return false;
    }
    return dtwm_view_visible_on_current_ws(v) ||
           ((v->workspace_mask & (1u << v->server->current_workspace)) != 0);
}

static void publish_overview_state_ipc(DtwmServer *server) {
    if (!server) return;
    char buf[2048];
    int pos = snprintf(
        buf,
        sizeof(buf),
        "visible=%d;count=%d;selected=%d;ws=%u;cards=",
        server->overview_visible ? 1 : 0,
        server->overview_count,
        server->overview_selected,
        server->current_workspace
    );
    if (pos < 0) pos = 0;
    for (int i = 0; i < server->overview_count && pos + 64 < (int)sizeof(buf); ++i) {
        const DtwmView *v = server->overview_views[i];
        const struct wlr_box *cb = &server->overview_card_boxes[i];
        const char *raw_t = v ? dtwm_view_title(v) : "";
        char clean_t[48];
        size_t ti = 0;
        while (raw_t && *raw_t && ti + 1 < sizeof(clean_t)) {
            char c = *raw_t++;
            if (c == ';' || c == '|' || c == '@' || c == ':') c = '_';
            clean_t[ti++] = c;
        }
        clean_t[ti] = '\0';
        int n = snprintf(
            buf + pos,
            sizeof(buf) - (size_t)pos,
            "%s%d:%s@%d,%d,%d,%d",
            i > 0 ? "|" : "",
            i,
            clean_t,
            cb->x,
            cb->y,
            cb->width,
            cb->height
        );
        if (n > 0 && pos + n < (int)sizeof(buf)) pos += n;
    }
    dtwm_native_ipc_publish_prop(server, "_DT_WAYLAND_OVERVIEW_STATE", buf, (size_t)pos);
    if (server->xcb_conn && server->xcb_root != XCB_WINDOW_NONE) {
        xcb_intern_atom_cookie_t ck = xcb_intern_atom(
            server->xcb_conn, 0, strlen("_DT_WAYLAND_OVERVIEW_STATE"), "_DT_WAYLAND_OVERVIEW_STATE"
        );
        xcb_intern_atom_reply_t *rep = xcb_intern_atom_reply(server->xcb_conn, ck, nullptr);
        if (rep && rep->atom != XCB_ATOM_NONE) {
            xcb_change_property(
                server->xcb_conn, XCB_PROP_MODE_REPLACE, server->xcb_root,
                rep->atom, XCB_ATOM_STRING, 8, (uint32_t)pos, buf
            );
            xcb_flush(server->xcb_conn);
        }
        free(rep);
    }
}

static void bind_overview_thumb_slot(DtwmServer *server, int slot) {
    if (!server || slot < 0 || slot >= DTWM_OVERVIEW_MAX_CARDS) return;
    struct wlr_scene_buffer *tbuf = server->overview_thumb_buf[slot];
    if (!tbuf) return;
    DtwmView *v = (slot < server->overview_count) ? server->overview_views[slot] : nullptr;
    if (!server->overview_visible || !v || !v->mapped) {
        wlr_scene_buffer_set_buffer(tbuf, nullptr);
        wlr_scene_node_set_enabled(&tbuf->node, false);
        return;
    }

    struct wlr_buffer *src = nullptr;
    if (v->tonemap_active && v->tonemap_buf && v->tonemap_buf->buffer) {
        src = wlr_buffer_lock(v->tonemap_buf->buffer);
    } else {
        src = lock_view_client_buffer(v);
    }
    if (!src || src->width <= 0 || src->height <= 0) {
        if (src) wlr_buffer_unlock(src);
        wlr_scene_buffer_set_buffer(tbuf, nullptr);
        wlr_scene_node_set_enabled(&tbuf->node, false);
        return;
    }

    struct wlr_box cb = server->overview_card_boxes[slot];
    int dpi = dtwm_output_dpi_at(server, cb.x + cb.width * 0.5, cb.y + cb.height * 0.5);
    double sc = (double)(dpi > 0 ? dpi : 96) / 96.0;
    int pad = (int)lround(10.0 * sc);
    int cap_h = (int)lround(28.0 * sc);
    int avail_w = cb.width - 2 * pad;
    int avail_h = cb.height - 2 * pad - cap_h;
    if (avail_w < 16) avail_w = 16;
    if (avail_h < 16) avail_h = 16;

    double sx = (double)avail_w / (double)src->width;
    double sy = (double)avail_h / (double)src->height;
    double k = sx < sy ? sx : sy;
    int dw = (int)lround((double)src->width * k);
    int dh = (int)lround((double)src->height * k);
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    int tx = cb.x + pad + (avail_w - dw) / 2;
    int ty = cb.y + pad + (avail_h - dh) / 2;

    wlr_scene_node_set_position(&tbuf->node, tx, ty);
    wlr_scene_buffer_set_filter_mode(tbuf, WLR_SCALE_FILTER_BILINEAR);
    wlr_scene_buffer_set_buffer(tbuf, src);
    wlr_scene_buffer_set_dest_size(tbuf, dw, dh);
    wlr_scene_node_set_enabled(&tbuf->node, true);
    wlr_buffer_unlock(src);
}

static void render_overview_card_chrome(DtwmServer *server, int slot) {
    if (!server || slot < 0 || slot >= DTWM_OVERVIEW_MAX_CARDS) return;
    struct wlr_scene_buffer *cbuf = server->overview_card_buf[slot];
    if (!cbuf) return;
    if (!server->overview_visible || slot >= server->overview_count) {
        wlr_scene_buffer_set_buffer(cbuf, nullptr);
        wlr_scene_node_set_enabled(&cbuf->node, false);
        return;
    }

    DtwmView *v = server->overview_views[slot];
    struct wlr_box cb = server->overview_card_boxes[slot];
    bool sel = (slot == server->overview_selected);
    int dpi = dtwm_output_dpi_at(server, cb.x + cb.width * 0.5, cb.y + cb.height * 0.5);
    double sc = (double)(dpi > 0 ? dpi : 96) / 96.0;
    int cap_h = (int)lround(28.0 * sc);
    double bev = fmax(2.0, round(2.0 * sc));

    cairo_t *cr = nullptr;
    cairo_surface_t *surf = nullptr;
    struct wlr_buffer *buf = dtwm_cairo_buffer_begin(cb.width, cb.height, &cr, &surf);
    if (!buf) return;

    const DtwmColorSet *cs = sel ? &server->palette.active : &server->palette.inactive;
    cairo_set_source_rgba(cr, cs->bg.r * 0.45, cs->bg.g * 0.45, cs->bg.b * 0.45, 0.92);
    cairo_rectangle(cr, 0, 0, cb.width, cb.height);
    cairo_fill(cr);

    /* Caption strip at bottom of card */
    cairo_set_source_rgba(cr, cs->bg.r, cs->bg.g, cs->bg.b, 0.98);
    cairo_rectangle(cr, bev, cb.height - cap_h - bev, cb.width - 2.0 * bev, cap_h);
    cairo_fill(cr);

    dtwm_draw_bevel(cr, 0, 0, cb.width, cb.height, bev, cs->top_shadow, cs->bottom_shadow);
    if (sel) {
        cairo_set_source_rgba(cr, 0.98, 0.80, 0.28, 0.95);
        cairo_set_line_width(cr, fmax(2.0, round(2.0 * sc)));
        cairo_rectangle(cr, bev + 1.0, bev + 1.0, cb.width - 2.0 * (bev + 1.0), cb.height - 2.0 * (bev + 1.0));
        cairo_stroke(cr);
    }

    const char *title = v ? dtwm_view_title(v) : "Window";
    dtwm_draw_label_dpi(
        cr, dpi, title, bev + 6.0, cb.height - cap_h - bev,
        cb.width - 2.0 * (bev + 6.0), cap_h, cs->fg, true, sel
    );

    dtwm_cairo_buffer_finish(cr, surf);
    wlr_scene_node_set_position(&cbuf->node, cb.x, cb.y);
    wlr_scene_buffer_set_buffer(cbuf, buf);
    wlr_scene_buffer_set_dest_size(cbuf, cb.width, cb.height);
    wlr_scene_node_set_enabled(&cbuf->node, true);
    wlr_buffer_drop(buf);
}

void dtwm_overview_refresh(DtwmServer *server) {
    if (!server || !server->overview_tree) return;
    if (!server->overview_visible) {
        wlr_scene_node_set_enabled(&server->overview_tree->node, false);
        for (int i = 0; i < DTWM_OVERVIEW_MAX_CARDS; ++i) {
            if (server->overview_card_buf[i]) {
                wlr_scene_buffer_set_buffer(server->overview_card_buf[i], nullptr);
                wlr_scene_node_set_enabled(&server->overview_card_buf[i]->node, false);
            }
            if (server->overview_thumb_buf[i]) {
                wlr_scene_buffer_set_buffer(server->overview_thumb_buf[i], nullptr);
                wlr_scene_node_set_enabled(&server->overview_thumb_buf[i]->node, false);
            }
            server->overview_views[i] = nullptr;
        }
        server->overview_count = 0;
        publish_overview_state_ipc(server);
        schedule_all_outputs_frame(server);
        return;
    }

    struct wlr_box obox = {0};
    double rx = server->cursor ? server->cursor->x : 0.0;
    double ry = server->cursor ? server->cursor->y : 0.0;
    get_primary_output_box(server, rx, ry, &obox);
    if (obox.width < 160 || obox.height < 120) {
        obox = (struct wlr_box){0, 0, 1280, 900};
    }

    if (server->overview_bg_rect) {
        wlr_scene_node_set_position(&server->overview_bg_rect->node, obox.x, obox.y);
        wlr_scene_rect_set_size(server->overview_bg_rect, obox.width, obox.height);
        wlr_scene_node_set_enabled(&server->overview_bg_rect->node, true);
    }

    int dpi = dtwm_output_dpi_at(server, obox.x + obox.width * 0.5, obox.y + obox.height * 0.5);
    double sc = (double)(dpi > 0 ? dpi : 96) / 96.0;
    int ws_bar_h = (int)lround(46.0 * sc);
    int top_pad = (int)lround(18.0 * sc);

    /* Render top CDE Workspace Switcher pills */
    uint32_t nws = server->num_workspaces > 0 ? server->num_workspaces : 1u;
    if (nws > DTWM_MAX_WORKSPACES) nws = DTWM_MAX_WORKSPACES;
    int pill_w = (int)lround(132.0 * sc);
    int pill_gap = (int)lround(10.0 * sc);
    int total_ws_w = (int)nws * pill_w + ((int)nws - 1) * pill_gap + (int)lround(24.0 * sc);
    if (total_ws_w > obox.width - 32) {
        total_ws_w = obox.width - 32;
        pill_w = (total_ws_w - (int)lround(24.0 * sc) - ((int)nws - 1) * pill_gap) / (int)nws;
        if (pill_w < 48) pill_w = 48;
    }
    int ws_x = obox.x + (obox.width - total_ws_w) / 2;
    int ws_y = obox.y + top_pad;

    if (server->overview_ws_buf && total_ws_w > 16 && ws_bar_h > 16) {
        cairo_t *cr = nullptr;
        cairo_surface_t *surf = nullptr;
        struct wlr_buffer *wbuf = dtwm_cairo_buffer_begin(total_ws_w, ws_bar_h, &cr, &surf);
        if (wbuf) {
            const DtwmColorSet *mcs = &server->palette.menu;
            double bev = fmax(2.0, round(2.0 * sc));
            cairo_set_source_rgba(cr, mcs->bg.r, mcs->bg.g, mcs->bg.b, 0.95);
            cairo_rectangle(cr, 0, 0, total_ws_w, ws_bar_h);
            cairo_fill(cr);
            dtwm_draw_bevel(cr, 0, 0, total_ws_w, ws_bar_h, bev, mcs->top_shadow, mcs->bottom_shadow);

            int px = (int)lround(12.0 * sc);
            int py = (int)lround(6.0 * sc);
            int ph = ws_bar_h - 2 * py;
            for (uint32_t wi = 0; wi < nws; ++wi) {
                bool cur = (wi == server->current_workspace);
                const DtwmColorSet *pcs = cur ? &server->palette.active : &server->palette.inactive;
                cairo_set_source_rgba(cr, pcs->bg.r, pcs->bg.g, pcs->bg.b, 1.0);
                cairo_rectangle(cr, px, py, pill_w, ph);
                cairo_fill(cr);
                if (cur) {
                    dtwm_draw_bevel(cr, px, py, pill_w, ph, bev, pcs->bottom_shadow, pcs->top_shadow);
                } else {
                    dtwm_draw_bevel(cr, px, py, pill_w, ph, bev, pcs->top_shadow, pcs->bottom_shadow);
                }
                char wlbl[96];
                const char *wt = server->workspaces[wi].title[0] ? server->workspaces[wi].title : "WS";
                snprintf(wlbl, sizeof(wlbl), "%u: %s", wi + 1u, wt);
                dtwm_draw_label_dpi(cr, dpi, wlbl, px + 4, py, pill_w - 8, ph, pcs->fg, true, cur);
                server->overview_ws_boxes[wi] = (struct wlr_box){
                    .x = ws_x + px,
                    .y = ws_y + py,
                    .width = pill_w,
                    .height = ph,
                };
                px += pill_w + pill_gap;
            }
            dtwm_cairo_buffer_finish(cr, surf);
            wlr_scene_node_set_position(&server->overview_ws_buf->node, ws_x, ws_y);
            wlr_scene_buffer_set_buffer(server->overview_ws_buf, wbuf);
            wlr_scene_buffer_set_dest_size(server->overview_ws_buf, total_ws_w, ws_bar_h);
            wlr_scene_node_set_enabled(&server->overview_ws_buf->node, true);
            wlr_buffer_drop(wbuf);
        }
    }

    /* Gather current-workspace windows */
    int count = 0;
    DtwmView *v;
    wl_list_for_each(v, &server->views, link) {
        if (count >= DTWM_OVERVIEW_MAX_CARDS) break;
        if (view_eligible_for_overview(v)) {
            server->overview_views[count++] = v;
        }
    }
    for (int i = count; i < DTWM_OVERVIEW_MAX_CARDS; ++i) {
        server->overview_views[i] = nullptr;
    }
    server->overview_count = count;
    if (server->overview_selected >= count) {
        server->overview_selected = count > 0 ? (count - 1) : 0;
    }
    if (server->overview_selected < 0) {
        server->overview_selected = 0;
    }

    int grid_x = obox.x + (int)lround(36.0 * sc);
    int grid_y = ws_y + ws_bar_h + (int)lround(22.0 * sc);
    int grid_w = obox.width - 2 * (int)lround(36.0 * sc);
    int grid_h = (obox.y + obox.height) - grid_y - (int)lround(32.0 * sc);
    if (grid_w < 120) grid_w = 120;
    if (grid_h < 100) grid_h = 100;

    if (count > 0) {
        int cols = (int)ceil(sqrt((double)count));
        if (cols < 1) cols = 1;
        int rows = (count + cols - 1) / cols;
        if (rows < 1) rows = 1;
        int gap = (int)lround(20.0 * sc);
        int cell_w = (grid_w - (cols - 1) * gap) / cols;
        int cell_h = (grid_h - (rows - 1) * gap) / rows;
        if (cell_w > (int)lround(520.0 * sc)) cell_w = (int)lround(520.0 * sc);
        if (cell_h > (int)lround(380.0 * sc)) cell_h = (int)lround(380.0 * sc);
        if (cell_w < 96) cell_w = 96;
        if (cell_h < 80) cell_h = 80;

        int used_h = rows * cell_h + (rows - 1) * gap;
        int start_y = grid_y + (grid_h - used_h) / 2;
        if (start_y < grid_y) start_y = grid_y;

        for (int i = 0; i < count; ++i) {
            int r_idx = i / cols;
            int c_idx = i % cols;
            int row_items = (r_idx == rows - 1) ? (count - r_idx * cols) : cols;
            int row_w = row_items * cell_w + (row_items - 1) * gap;
            int start_x = grid_x + (grid_w - row_w) / 2;
            server->overview_card_boxes[i] = (struct wlr_box){
                .x = start_x + c_idx * (cell_w + gap),
                .y = start_y + r_idx * (cell_h + gap),
                .width = cell_w,
                .height = cell_h,
            };
        }
    }

    for (int i = 0; i < DTWM_OVERVIEW_MAX_CARDS; ++i) {
        render_overview_card_chrome(server, i);
        bind_overview_thumb_slot(server, i);
    }

    wlr_scene_node_set_enabled(&server->overview_tree->node, true);
    wlr_scene_node_raise_to_top(&server->overview_tree->node);
    publish_overview_state_ipc(server);
    schedule_all_outputs_frame(server);
}

static void dtwm_overview_update_live_thumb_for_view(DtwmView *view) {
    if (!view || !view->server || !view->server->overview_visible) return;
    DtwmServer *server = view->server;
    for (int i = 0; i < server->overview_count; ++i) {
        if (server->overview_views[i] == view) {
            bind_overview_thumb_slot(server, i);
            break;
        }
    }
}

static void dtwm_overview_on_view_gone(DtwmServer *server, DtwmView *view) {
    if (!server) return;
    for (int i = 0; i < server->overview_count; ++i) {
        if (server->overview_views[i] == view) {
            if (server->overview_visible) {
                dtwm_overview_refresh(server);
            } else {
                server->overview_views[i] = nullptr;
            }
            return;
        }
    }
}

void dtwm_overview_set_visible(DtwmServer *server, bool visible) {
    if (!server || server->session_locked || server->greeter_mode) return;
    if (server->overview_visible == visible) return;
    if (visible) {
        close_window_menu(server);
        if (server->switcher_visible) {
            hide_task_switcher(server, false);
        }
        dismiss_open_client_popups(server, dtwm_now_msec());
        server->overview_selected = 0;
        wlr_seat_pointer_notify_clear_focus(server->seat);
    }
    server->overview_visible = visible;
    dtwm_overview_refresh(server);
    if (!visible && server->pointer_buttons_down == 0 && server->seat && !server->seat->drag) {
        dtwm_recheck_cursor_focus(server);
    }
}

void dtwm_overview_toggle(DtwmServer *server) {
    if (!server) return;
    dtwm_overview_set_visible(server, !server->overview_visible);
}

static void process_cursor_resize(DtwmServer *server) {
    DtwmView *v = server->grabbed_view;
    if (!v) return;
    double dx = server->cursor->x - server->grab_x;
    double dy = server->cursor->y - server->grab_y;

    int min_w = 64, min_h = 48, max_w = 0, max_h = 0;
    view_size_limits(v, &min_w, &min_h, &max_w, &max_h);

    int new_x = server->grab_orig_box.x;
    int new_y = server->grab_orig_box.y;
    int new_w = server->grab_orig_box.width;
    int new_h = server->grab_orig_box.height;

    if (server->resize_edges & WLR_EDGE_TOP) {
        new_y += (int)dy;
        new_h -= (int)dy;
        if (new_h < min_h) {
            new_y = server->grab_orig_box.y + server->grab_orig_box.height - min_h;
            new_h = min_h;
        }
        if (max_h > 0 && new_h > max_h) {
            new_y = server->grab_orig_box.y + server->grab_orig_box.height - max_h;
            new_h = max_h;
        }
    } else if (server->resize_edges & WLR_EDGE_BOTTOM) {
        new_h += (int)dy;
        if (new_h < min_h) new_h = min_h;
        if (max_h > 0 && new_h > max_h) new_h = max_h;
    }
    if (server->resize_edges & WLR_EDGE_LEFT) {
        new_x += (int)dx;
        new_w -= (int)dx;
        if (new_w < min_w) {
            new_x = server->grab_orig_box.x + server->grab_orig_box.width - min_w;
            new_w = min_w;
        }
        if (max_w > 0 && new_w > max_w) {
            new_x = server->grab_orig_box.x + server->grab_orig_box.width - max_w;
            new_w = max_w;
        }
    } else if (server->resize_edges & WLR_EDGE_RIGHT) {
        new_w += (int)dx;
        if (new_w < min_w) new_w = min_w;
        if (max_w > 0 && new_w > max_w) new_w = max_w;
    }

    if (shift_is_held(server)) {
        DtwmMetrics gm = dtwm_metrics_for_view(v);
        new_w = align_to_grid(new_w, gm.grid_sz);
        new_h = align_to_grid(new_h, gm.grid_sz);
        if (new_w < min_w) new_w = min_w;
        if (new_h < min_h) new_h = min_h;
        if (max_w > 0 && new_w > max_w) new_w = max_w;
        if (max_h > 0 && new_h > max_h) new_h = max_h;
    }

    /* Clamp against adjacent tiled split peers so neither side crushes its neighbor */
    if (server->split_peer_count > 0) {
        int vl = 0, vt = 0, vr = 0, vb = 0;
        dtwm_view_insets(v, &vl, &vt, &vr, &vb);
        for (int i = 0; i < server->split_peer_count; ++i) {
            DtwmView *pv = server->split_peers[i];
            if (!pv || !pv->mapped) continue;
            struct wlr_box pob = server->split_peer_orig_boxes[i];
            uint32_t pedge = server->split_peer_edges[i];
            int pmin_w = 64, pmin_h = 48, pmax_w = 0, pmax_h = 0;
            view_size_limits(pv, &pmin_w, &pmin_h, &pmax_w, &pmax_h);
            int pl = 0, pt = 0, pr = 0, pb = 0;
            dtwm_view_insets(pv, &pl, &pt, &pr, &pb);
            int p_orig_right = pob.x + pob.width + pl + pr;
            int p_orig_bottom = pob.y + pob.height + pt + pb;

            if (pedge == WLR_EDGE_LEFT && (server->resize_edges & WLR_EDGE_RIGHT)) {
                int max_seam_x = p_orig_right - (pmin_w + pl + pr);
                if (new_x + new_w + vl + vr > max_seam_x) {
                    new_w = max_seam_x - new_x - vl - vr;
                    if (new_w < min_w) new_w = min_w;
                }
                if (pmax_w > 0) {
                    int min_seam_x = p_orig_right - (pmax_w + pl + pr);
                    if (new_x + new_w + vl + vr < min_seam_x) {
                        new_w = min_seam_x - new_x - vl - vr;
                        if (max_w > 0 && new_w > max_w) new_w = max_w;
                    }
                }
            } else if (pedge == WLR_EDGE_RIGHT && (server->resize_edges & WLR_EDGE_LEFT)) {
                int min_seam_x = pob.x + pmin_w + pl + pr;
                if (new_x < min_seam_x) {
                    int orig_right = server->grab_orig_box.x + server->grab_orig_box.width;
                    new_x = min_seam_x;
                    new_w = orig_right - new_x;
                    if (new_w < min_w) new_w = min_w;
                }
                if (pmax_w > 0) {
                    int max_seam_x = pob.x + pmax_w + pl + pr;
                    if (new_x > max_seam_x) {
                        int orig_right = server->grab_orig_box.x + server->grab_orig_box.width;
                        new_x = max_seam_x;
                        new_w = orig_right - new_x;
                        if (max_w > 0 && new_w > max_w) new_w = max_w;
                    }
                }
            } else if (pedge == WLR_EDGE_TOP && (server->resize_edges & WLR_EDGE_BOTTOM)) {
                int max_seam_y = p_orig_bottom - (pmin_h + pt + pb);
                if (new_y + new_h + vt + vb > max_seam_y) {
                    new_h = max_seam_y - new_y - vt - vb;
                    if (new_h < min_h) new_h = min_h;
                }
                if (pmax_h > 0) {
                    int min_seam_y = p_orig_bottom - (pmax_h + pt + pb);
                    if (new_y + new_h + vt + vb < min_seam_y) {
                        new_h = min_seam_y - new_y - vt - vb;
                        if (max_h > 0 && new_h > max_h) new_h = max_h;
                    }
                }
            } else if (pedge == WLR_EDGE_BOTTOM && (server->resize_edges & WLR_EDGE_TOP)) {
                int min_seam_y = pob.y + pmin_h + pt + pb;
                if (new_y < min_seam_y) {
                    int orig_bottom = server->grab_orig_box.y + server->grab_orig_box.height;
                    new_y = min_seam_y;
                    new_h = orig_bottom - new_y;
                    if (new_h < min_h) new_h = min_h;
                }
                if (pmax_h > 0) {
                    int max_seam_y = pob.y + pmax_h + pt + pb;
                    if (new_y > max_seam_y) {
                        int orig_bottom = server->grab_orig_box.y + server->grab_orig_box.height;
                        new_y = max_seam_y;
                        new_h = orig_bottom - new_y;
                        if (max_h > 0 && new_h > max_h) new_h = max_h;
                    }
                }
            }
        }
    }

    if (!server->move_opaque) {
        int l = 0, t = 0, r = 0, b = 0;
        dtwm_view_insets(v, &l, &t, &r, &b);
        server->pending_grab_box = (struct wlr_box){
            .x = new_x,
            .y = new_y,
            .width = new_w,
            .height = new_h,
        };
        show_wireframe_outline(server, new_x, new_y, new_w + l + r, new_h + t + b);
        return;
    }

    hide_wireframe_outline(server);
    uint32_t now_ms = dtwm_now_msec();
    if (server->split_peer_count > 0) {
        int vl = 0, vt = 0, vr = 0, vb = 0;
        dtwm_view_insets(v, &vl, &vt, &vr, &vb);
        int seam_right = new_x + new_w + vl + vr;
        int seam_left = new_x;
        int seam_bottom = new_y + new_h + vt + vb;
        int seam_top = new_y;
        for (int i = 0; i < server->split_peer_count; ++i) {
            DtwmView *pv = server->split_peers[i];
            if (!pv || !pv->mapped) continue;
            struct wlr_box pob = server->split_peer_orig_boxes[i];
            uint32_t pedge = server->split_peer_edges[i];
            int pl = 0, pt = 0, pr = 0, pb = 0;
            dtwm_view_insets(pv, &pl, &pt, &pr, &pb);
            int pnx = pob.x, pny = pob.y, pnw = pob.width, pnh = pob.height;
            if (pedge == WLR_EDGE_LEFT) {
                int p_orig_r = pob.x + pob.width + pl + pr;
                pnx = seam_right;
                pnw = p_orig_r - pnx - pl - pr;
            } else if (pedge == WLR_EDGE_RIGHT) {
                pnw = seam_left - pob.x - pl - pr;
            } else if (pedge == WLR_EDGE_TOP) {
                int p_orig_b = pob.y + pob.height + pt + pb;
                pny = seam_bottom;
                pnh = p_orig_b - pny - pt - pb;
            } else if (pedge == WLR_EDGE_BOTTOM) {
                pnh = seam_top - pob.y - pt - pb;
            }
            if (pnw >= 64 && pnh >= 48) {
                dispatch_view_live_resize(pv, pnx, pny, pnw, pnh, now_ms);
            }
        }
    }
    if (new_x == v->x && new_y == v->y &&
        new_w == v->client_w && new_h == v->client_h && !v->has_queued_resize) {
        return;
    }
    if (v->resize_inflight && (now_ms - v->resize_sent_ms) < 250u) {
        /* Overwrite in-place so ONLY the single latest resize target is kept */
        v->has_queued_resize = true;
        v->queued_x = new_x;
        v->queued_y = new_y;
        v->queued_w = new_w;
        v->queued_h = new_h;
        if (server->resize_flush_timer) {
            wl_event_source_timer_update(server->resize_flush_timer, 250);
        }
        return;
    }
    v->resize_inflight = true;
    v->has_queued_resize = false;
    v->resize_sent_ms = now_ms;
    if (v->kind == DTWM_VIEW_XDG && v->mapped && v->xdg_toplevel) {
        view_send_xdg_interactive_resize(v, new_w, new_h);
    } else {
        view_apply_geometry(v, new_x, new_y, new_w, new_h);
    }
}

static const char *cursor_name_for_part(DtwmFramePart part) {
    switch (part) {
    case DTWM_PART_RESIZE_NW: return "nw-resize";
    case DTWM_PART_RESIZE_N:  return "n-resize";
    case DTWM_PART_RESIZE_NE: return "ne-resize";
    case DTWM_PART_RESIZE_E:  return "e-resize";
    case DTWM_PART_RESIZE_SE: return "se-resize";
    case DTWM_PART_RESIZE_S:  return "s-resize";
    case DTWM_PART_RESIZE_SW: return "sw-resize";
    case DTWM_PART_RESIZE_W:  return "w-resize";
    default:                  return "default";
    }
}

static void process_cursor_motion(DtwmServer *server, uint32_t time_msec) {
    dtwm_lock_notify_activity(server);
    dtwm_a11y_on_cursor_motion(server);
    if (server->session_locked) {
        double lsx = 0, lsy = 0;
        struct wlr_surface *lsurf =
            dtwm_lock_surface_at(server, server->cursor->x, server->cursor->y, &lsx, &lsy);
        if (lsurf) {
            wlr_seat_pointer_notify_enter(server->seat, lsurf, lsx, lsy);
            wlr_seat_pointer_notify_motion(server->seat, time_msec, lsx, lsy);
        } else {
            wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr, "default");
            wlr_seat_pointer_notify_clear_focus(server->seat);
        }
        dtwm_icons_sync_xwayland_pointer(server, server->cursor->x, server->cursor->y, lsurf);
        return;
    }

    if (server->pressed_btn_view) {
        DtwmView *pv = server->pressed_btn_view;
        if (pv->mapped) {
            DtwmFramePart cur = dtwm_frame_hit_test(
                pv, (int)(server->cursor->x - pv->x), (int)(server->cursor->y - pv->y)
            );
            set_view_pressed_part(pv, (cur == server->pressed_btn_part) ? server->pressed_btn_part : DTWM_PART_NONE);
        } else {
            server->pressed_btn_view = nullptr;
            server->pressed_btn_part = DTWM_PART_NONE;
        }
        return;
    }

    if (server->drag_icon_tree) {
        wlr_scene_node_set_position(
            &server->drag_icon_tree->node, (int)server->cursor->x, (int)server->cursor->y
        );
    }
    dtwm_toplevel_drag_on_cursor_motion(server);
    if (server->menu_visible) {
        double dx = server->cursor->x - server->menu_open_x;
        double dy = server->cursor->y - server->menu_open_y;
        if (dx * dx + dy * dy >= 16.0) {
            server->menu_drag_moved = true;
        }
        int idx = menu_item_at(server, server->cursor->x, server->cursor->y);
        if (idx != server->menu_hover_idx) {
            server->menu_hover_idx = idx;
            update_window_menu_buffer(server);
        }
        wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr, "default");
        return;
    }

    if (server->overview_visible) {
        int cx = (int)lround(server->cursor->x);
        int cy = (int)lround(server->cursor->y);
        int hovered = -1;
        for (int i = 0; i < server->overview_count; ++i) {
            struct wlr_box cb = server->overview_card_boxes[i];
            if (cx >= cb.x && cx < cb.x + cb.width &&
                cy >= cb.y && cy < cb.y + cb.height) {
                hovered = i;
                break;
            }
        }
        if (hovered >= 0 && hovered != server->overview_selected) {
            int prev = server->overview_selected;
            server->overview_selected = hovered;
            if (prev >= 0 && prev < server->overview_count) {
                render_overview_card_chrome(server, prev);
            }
            render_overview_card_chrome(server, hovered);
            publish_overview_state_ipc(server);
            schedule_all_outputs_frame(server);
        }
        wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr, "default");
        wlr_seat_pointer_notify_clear_focus(server->seat);
        return;
    }

    if (dtwm_icons_handle_drag_motion(server)) {
        return;
    }
    if (dtwm_icon_box_handle_motion(server)) {
        return;
    }
    if (server->cursor_mode == DTWM_CURSOR_MOVE) {
        process_cursor_move(server);
        return;
    }
    if (server->cursor_mode == DTWM_CURSOR_RESIZE) {
        process_cursor_resize(server);
        return;
    }

    if (server->subpanel_drag_candidate) {
        DtwmView *sp = server->subpanel_drag_candidate;
        if (!sp->mapped || !sp->is_subpanel || sp->subpanel_torn_off) {
            server->subpanel_drag_candidate = nullptr;
        } else {
            double dx = server->cursor->x - server->subpanel_drag_start_x;
            double dy = server->cursor->y - server->subpanel_drag_start_y;
            if (dx * dx + dy * dy >= 64.0) {
                server->subpanel_drag_candidate = nullptr;
                /* Disarm any armed gadget inside the subpanel before tearing off */
                wlr_seat_pointer_notify_motion(server->seat, time_msec, -200.0, -200.0);
                wlr_seat_pointer_notify_button(
                    server->seat, time_msec, BTN_LEFT, WL_POINTER_BUTTON_STATE_RELEASED
                );
                wlr_seat_pointer_notify_clear_focus(server->seat);
                promote_subpanel_to_tool_window(sp);
                begin_interactive(sp, DTWM_CURSOR_MOVE, 0);
                process_cursor_move(server);
                return;
            }
        }
    }

    if (server->pointer_buttons_down != 0 &&
        !any_device_button_held(server) &&
        server->seat->pointer_state.button_count == 0) {
        server->pointer_buttons_mask = 0;
        server->pointer_buttons_down = 0;
    }

    double sx = 0, sy = 0;
    struct wlr_surface *surface = nullptr;
    DtwmFramePart part = DTWM_PART_NONE;
    DtwmView *view = desktop_view_at(server, server->cursor->x, server->cursor->y, &surface, &sx, &sy, &part);

    if (server->focus_follows_mouse && server->pointer_buttons_down == 0 && !server->switcher_visible &&
        !has_open_client_popup(server) &&
        view && view != server->focused_view && view_is_normal_app(view)) {
        focus_view_ex(server, view, surface, server->focus_auto_raise);
    }

    if (surface) {
        dtwm_xdnd_on_cursor_motion(server, surface, sx, sy, time_msec);
    }

    /* While a mouse button is held without a Wayland DnD session, preserve implicit pointer grab
     * on the originally pressed surface so Motif menu-bar press-drag-release across override-
     * redirect XmMenuShell popups and X11 drags never suffer a spurious wl_pointer.leave! */
    if (server->seat->drag == nullptr && server->pointer_buttons_down > 0 &&
        server->seat->pointer_state.focused_surface != nullptr) {
        struct wlr_surface *fsurf = server->seat->pointer_state.focused_surface;
        if (surface == fsurf) {
            wlr_seat_pointer_notify_motion(server->seat, time_msec, sx, sy);
        } else {
            bool sent = false;
            DtwmView *fv;
            wl_list_for_each(fv, &server->views, link) {
                if (fv != server->popup_sink_view && fv->mapped && view_wlr_surface(fv) == fsurf) {
                    int gx = 0, gy = 0;
                    struct wlr_scene_tree *st = fv->content_tree ? fv->content_tree : fv->frame_tree;
                    if (st && wlr_scene_node_coords(&st->node, &gx, &gy)) {
                        wlr_seat_pointer_notify_motion(
                            server->seat,
                            time_msec,
                            server->cursor->x - (double)gx,
                            server->cursor->y - (double)gy
                        );
                        sent = true;
                    }
                    break;
                }
            }
            if (!sent) {
                struct wlr_xdg_surface *fxdg = wlr_xdg_surface_try_from_wlr_surface(fsurf);
                if (fxdg && fxdg->data) {
                    int gx = 0, gy = 0;
                    struct wlr_scene_tree *st = fxdg->data;
                    if (wlr_scene_node_coords(&st->node, &gx, &gy)) {
                        wlr_seat_pointer_notify_motion(
                            server->seat,
                            time_msec,
                            server->cursor->x - (double)gx,
                            server->cursor->y - (double)gy
                        );
                    }
                }
            }
        }
        dtwm_icons_sync_xwayland_pointer(server, server->cursor->x, server->cursor->y, fsurf);
        return;
    }

    if (!surface) {
        DtwmFramePart ib_part = dtwm_icon_box_is_topmost_at(server, server->cursor->x, server->cursor->y)
                                    ? dtwm_icon_box_part_at(server, server->cursor->x, server->cursor->y)
                                    : DTWM_PART_NONE;
        const char *cname = "default";
        if (view) {
            cname = cursor_name_for_part(part);
        } else if (ib_part != DTWM_PART_NONE) {
            cname = cursor_name_for_part(ib_part);
        }
        wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr, cname);
        wlr_seat_pointer_notify_clear_focus(server->seat);
    } else {
        wlr_seat_pointer_notify_enter(server->seat, surface, sx, sy);
        wlr_seat_pointer_notify_motion(server->seat, time_msec, sx, sy);
    }
    dtwm_icons_sync_xwayland_pointer(server, server->cursor->x, server->cursor->y, surface);
}

void dtwm_recheck_cursor_focus(DtwmServer *server) {
    if (!server || server->shutting_down || !server->cursor || !server->seat) return;
    process_cursor_motion(server, dtwm_now_msec());
    wlr_seat_pointer_notify_frame(server->seat);
}

static DtwmView *find_view_owning_surface(const DtwmServer *server, struct wlr_surface *surf) {
    if (!server || !surf) {
        return nullptr;
    }
    struct wlr_surface *root = surf;
    for (int depth = 0; depth < 16 && root; ++depth) {
        struct wlr_subsurface *sub = wlr_subsurface_try_from_wlr_surface(root);
        if (!sub || !sub->parent) {
            break;
        }
        root = sub->parent;
    }
    DtwmView *v;
    wl_list_for_each(v, &server->views, link) {
        if (v->mapped && view_wlr_surface(v) == root) {
            return v;
        }
    }
    return nullptr;
}

static DtwmView *surface_global_origin_and_scale(
    const DtwmServer *server,
    struct wlr_surface *surf,
    double *out_gx,
    double *out_gy,
    double *out_scale
) {
    DtwmView *v = find_view_owning_surface(server, surf);
    if (!v) {
        return nullptr;
    }
    int gx = 0, gy = 0;
    struct wlr_scene_tree *st = v->content_tree ? v->content_tree : v->frame_tree;
    if (st) {
        wlr_scene_node_coords(&st->node, &gx, &gy);
    }
    double s = (v->kind == DTWM_VIEW_XDG && !v->is_native_dpi && v->external_client_scale > 0.25)
                   ? v->external_client_scale
                   : 1.0;
    double off_x = 0.0, off_y = 0.0;
    struct wlr_surface *cur = surf;
    for (int depth = 0; depth < 16 && cur && cur != view_wlr_surface(v); ++depth) {
        struct wlr_subsurface *sub = wlr_subsurface_try_from_wlr_surface(cur);
        if (!sub || !sub->parent) {
            break;
        }
        off_x += (double)sub->current.x * s;
        off_y += (double)sub->current.y * s;
        cur = sub->parent;
    }
    if (out_gx) *out_gx = (double)gx + off_x;
    if (out_gy) *out_gy = (double)gy + off_y;
    if (out_scale) *out_scale = s;
    return v;
}

bool dtwm_surface_global_origin_and_scale(
    const DtwmServer *server,
    struct wlr_surface *surf,
    double *out_gx,
    double *out_gy,
    double *out_scale
) {
    if (!server || !surf) return false;
    if (surface_global_origin_and_scale(server, surf, out_gx, out_gy, out_scale)) {
        return true;
    }
    /* Walk subsurfaces to enclosing xdg_popup or layer_surface scene tree */
    double sub_x = 0.0, sub_y = 0.0;
    struct wlr_surface *cur = surf;
    for (int depth = 0; depth < 16 && cur; ++depth) {
        struct wlr_subsurface *sub = wlr_subsurface_try_from_wlr_surface(cur);
        if (!sub || !sub->parent) break;
        sub_x += (double)sub->current.x;
        sub_y += (double)sub->current.y;
        cur = sub->parent;
    }
    struct wlr_xdg_surface *xdg = cur ? wlr_xdg_surface_try_from_wlr_surface(cur) : nullptr;
    if (xdg && xdg->data) {
        struct wlr_scene_tree *st = xdg->data;
        int gx = 0, gy = 0;
        if (wlr_scene_node_coords(&st->node, &gx, &gy)) {
            double s = 1.0;
            if (xdg->role == WLR_XDG_SURFACE_ROLE_POPUP && xdg->popup && xdg->popup->parent) {
                double pgx = 0.0, pgy = 0.0, ps = 1.0;
                if (surface_global_origin_and_scale(server, xdg->popup->parent, &pgx, &pgy, &ps)) {
                    s = ps;
                }
            }
            if (out_gx) *out_gx = (double)gx + sub_x * s;
            if (out_gy) *out_gy = (double)gy + sub_y * s;
            if (out_scale) *out_scale = s;
            return true;
        }
    }
    if (cur && cur->data) {
        struct wlr_scene_node *sn = cur->data;
        int gx = 0, gy = 0;
        if (wlr_scene_node_coords(sn, &gx, &gy)) {
            if (out_gx) *out_gx = (double)gx + sub_x;
            if (out_gy) *out_gy = (double)gy + sub_y;
            if (out_scale) *out_scale = 1.0;
            return true;
        }
    }
    return false;
}

bool dtwm_view_has_input_capture(const DtwmView *view) {
    if (!view || !view->server || view->server->shutting_down) {
        return false;
    }
    const DtwmServer *srv = view->server;
    if (srv->active_pointer_constraint &&
        find_view_owning_surface(srv, srv->active_pointer_constraint->surface) == view) {
        return true;
    }
    if (srv->active_shortcuts_inhibitor && srv->active_shortcuts_inhibitor->active &&
        find_view_owning_surface(srv, srv->active_shortcuts_inhibitor->surface) == view) {
        return true;
    }
    return false;
}

static void publish_input_capture_ipc(DtwmServer *server) {
    if (!server || server->shutting_down || server->native_ipc_fd < 0) {
        return;
    }
    int locked = (server->active_pointer_constraint &&
                  server->active_pointer_constraint->type == WLR_POINTER_CONSTRAINT_V1_LOCKED)
                     ? 1
                     : 0;
    int confined = (server->active_pointer_constraint &&
                    server->active_pointer_constraint->type == WLR_POINTER_CONSTRAINT_V1_CONFINED)
                       ? 1
                       : 0;
    int shortcuts =
        (server->active_shortcuts_inhibitor && server->active_shortcuts_inhibitor->active) ? 1 : 0;
    int escaped = (server->input_escaped_view != nullptr) ? 1 : 0;
    char msg[128];
    int n = snprintf(
        msg,
        sizeof(msg),
        "locked=%d confined=%d shortcuts=%d escaped=%d",
        locked,
        confined,
        shortcuts,
        escaped
    );
    if (n > 0) {
        dtwm_native_ipc_publish_prop(server, "_DT_WAYLAND_INPUT_CAPTURE", msg, (size_t)n);
    }
}

static void build_pointer_constraint_region(
    struct wlr_pointer_constraint_v1 *c, pixman_region32_t *out_reg
) {
    int sw = (c && c->surface && c->surface->current.width > 0) ? c->surface->current.width : 1;
    int sh = (c && c->surface && c->surface->current.height > 0) ? c->surface->current.height : 1;
    pixman_region32_init_rect(out_reg, 0, 0, (unsigned)sw, (unsigned)sh);
    if (c && pixman_region32_not_empty(&c->region)) {
        pixman_region32_intersect(out_reg, out_reg, &c->region);
    }
}

static void clamp_point_into_region(const pixman_region32_t *reg, double *io_x, double *io_y) {
    if (!reg || !io_x || !io_y) return;
    if (pixman_region32_contains_point(reg, (int)floor(*io_x), (int)floor(*io_y), nullptr)) {
        return;
    }
    int nboxes = 0;
    const pixman_box32_t *boxes = pixman_region32_rectangles(reg, &nboxes);
    if (nboxes <= 0 || !boxes) {
        return;
    }
    double best_x = *io_x, best_y = *io_y;
    double best_d2 = 1e30;
    for (int i = 0; i < nboxes; ++i) {
        double min_x = (double)boxes[i].x1;
        double max_x = (double)boxes[i].x2 > min_x + 1.0 ? (double)boxes[i].x2 - 0.5 : min_x;
        double min_y = (double)boxes[i].y1;
        double max_y = (double)boxes[i].y2 > min_y + 1.0 ? (double)boxes[i].y2 - 0.5 : min_y;
        double cx = *io_x < min_x ? min_x : (*io_x > max_x ? max_x : *io_x);
        double cy = *io_y < min_y ? min_y : (*io_y > max_y ? max_y : *io_y);
        double dx = cx - *io_x;
        double dy = cy - *io_y;
        double d2 = dx * dx + dy * dy;
        if (d2 < best_d2) {
            best_d2 = d2;
            best_x = cx;
            best_y = cy;
        }
    }
    *io_x = best_x;
    *io_y = best_y;
}

static void deactivate_active_pointer_constraint(DtwmServer *server, bool apply_hint) {
    if (!server || !server->active_pointer_constraint) {
        return;
    }
    struct wlr_pointer_constraint_v1 *c = server->active_pointer_constraint;
    server->active_pointer_constraint = nullptr;
    DtwmView *owner = c->surface ? find_view_owning_surface(server, c->surface) : nullptr;
    if (apply_hint && !server->shutting_down &&
        c->type == WLR_POINTER_CONSTRAINT_V1_LOCKED &&
        c->current.cursor_hint.enabled && c->surface && server->cursor) {
        double gx = 0.0, gy = 0.0, s = 1.0;
        if (surface_global_origin_and_scale(server, c->surface, &gx, &gy, &s)) {
            wlr_cursor_warp_closest(
                server->cursor,
                nullptr,
                gx + c->current.cursor_hint.x * s,
                gy + c->current.cursor_hint.y * s
            );
            process_cursor_motion(server, dtwm_now_msec());
        }
    }
    wlr_pointer_constraint_v1_send_deactivated(c);
    if (owner && owner->mapped) {
        dtwm_view_update_frame(owner);
    }
    publish_input_capture_ipc(server);
}

static void activate_pointer_constraint(
    DtwmServer *server, struct wlr_pointer_constraint_v1 *c, bool show_osd
) {
    if (!server || server->active_pointer_constraint == c) {
        return;
    }
    deactivate_active_pointer_constraint(server, true);
    if (!c || !c->surface) {
        return;
    }
    double gx = 0.0, gy = 0.0, s = 1.0;
    DtwmView *owner = surface_global_origin_and_scale(server, c->surface, &gx, &gy, &s);
    if (!owner || !owner->mapped) {
        return;
    }
    double sx = (server->cursor->x - gx) / s;
    double sy = (server->cursor->y - gy) / s;
    pixman_region32_t creg;
    build_pointer_constraint_region(c, &creg);
    if (!pixman_region32_contains_point(&creg, (int)floor(sx), (int)floor(sy), nullptr)) {
        clamp_point_into_region(&creg, &sx, &sy);
        wlr_cursor_warp_closest(server->cursor, nullptr, gx + sx * s, gy + sy * s);
    }
    pixman_region32_fini(&creg);

    wlr_seat_pointer_notify_enter(server->seat, c->surface, sx, sy);
    wlr_seat_pointer_notify_frame(server->seat);

    server->active_pointer_constraint = c;
    wlr_pointer_constraint_v1_send_activated(c);
    dtwm_view_update_frame(owner);
    if (show_osd) {
        show_hardware_osd(
            server,
            "input",
            100,
            false,
            c->type == WLR_POINTER_CONSTRAINT_V1_LOCKED
                ? "Pointer Locked \xe2\x80\x94 Ctrl+Alt to Release"
                : "Pointer Confined \xe2\x80\x94 Ctrl+Alt to Release"
        );
    }
    publish_input_capture_ipc(server);
}

static void sync_input_capture_for_focused_view(DtwmServer *server, bool show_osd) {
    if (!server || server->shutting_down) {
        return;
    }
    DtwmView *fv = (!server->session_locked && server->focused_view && server->focused_view->mapped)
                       ? server->focused_view
                       : nullptr;
    if (!fv || fv == server->input_escaped_view) {
        deactivate_active_pointer_constraint(server, true);
        if (server->active_shortcuts_inhibitor) {
            struct wlr_keyboard_shortcuts_inhibitor_v1 *inh = server->active_shortcuts_inhibitor;
            DtwmView *owner =
                inh->surface ? find_view_owning_surface(server, inh->surface) : nullptr;
            server->active_shortcuts_inhibitor = nullptr;
            if (inh->active) {
                wlr_keyboard_shortcuts_inhibitor_v1_deactivate(inh);
            }
            if (owner && owner->mapped) {
                dtwm_view_update_frame(owner);
            }
            publish_input_capture_ipc(server);
        }
        return;
    }

    if (server->active_pointer_constraint &&
        find_view_owning_surface(server, server->active_pointer_constraint->surface) != fv) {
        deactivate_active_pointer_constraint(server, true);
    }
    if (!server->active_pointer_constraint) {
        DtwmPointerConstraint *pc;
        wl_list_for_each(pc, &server->tracked_pointer_constraints, link) {
            if (pc->constraint && find_view_owning_surface(server, pc->constraint->surface) == fv) {
                activate_pointer_constraint(server, pc->constraint, show_osd);
                break;
            }
        }
    }

    if (server->active_shortcuts_inhibitor &&
        find_view_owning_surface(server, server->active_shortcuts_inhibitor->surface) != fv) {
        struct wlr_keyboard_shortcuts_inhibitor_v1 *inh = server->active_shortcuts_inhibitor;
        DtwmView *owner = inh->surface ? find_view_owning_surface(server, inh->surface) : nullptr;
        server->active_shortcuts_inhibitor = nullptr;
        if (inh->active) {
            wlr_keyboard_shortcuts_inhibitor_v1_deactivate(inh);
        }
        if (owner && owner->mapped) {
            dtwm_view_update_frame(owner);
        }
        publish_input_capture_ipc(server);
    }
    if (!server->active_shortcuts_inhibitor) {
        DtwmShortcutsInhibitor *si;
        wl_list_for_each(si, &server->tracked_shortcuts_inhibitors, link) {
            if (si->inhibitor && find_view_owning_surface(server, si->inhibitor->surface) == fv) {
                server->active_shortcuts_inhibitor = si->inhibitor;
                wlr_keyboard_shortcuts_inhibitor_v1_activate(si->inhibitor);
                dtwm_view_update_frame(fv);
                if (show_osd && !server->active_pointer_constraint) {
                    show_hardware_osd(
                        server, "input", 100, false, "Shortcuts Captured \xe2\x80\x94 Ctrl+Alt to Release"
                    );
                }
                publish_input_capture_ipc(server);
                break;
            }
        }
    }
}

static bool release_input_capture_via_escape_hatch(DtwmServer *server) {
    if (!server || (!server->active_pointer_constraint && !server->active_shortcuts_inhibitor)) {
        return false;
    }
    DtwmView *fv = server->focused_view;
    server->input_escaped_view = fv;
    server->ctrl_alt_chord_pending = false;
    deactivate_active_pointer_constraint(server, true);
    if (server->active_shortcuts_inhibitor) {
        struct wlr_keyboard_shortcuts_inhibitor_v1 *inh = server->active_shortcuts_inhibitor;
        server->active_shortcuts_inhibitor = nullptr;
        if (inh->active) {
            wlr_keyboard_shortcuts_inhibitor_v1_deactivate(inh);
        }
    }
    if (fv && fv->mapped) {
        dtwm_view_update_frame(fv);
    }
    show_hardware_osd(server, "input", 0, false, "Input Released (Ctrl+Alt)");
    publish_input_capture_ipc(server);
    return true;
}

static void handle_pointer_constraint_set_region(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmPointerConstraint *pc = wl_container_of(listener, pc, set_region);
    DtwmServer *server = pc->server;
    if (!server || server->shutting_down || server->active_pointer_constraint != pc->constraint) {
        return;
    }
    if (pc->constraint->type == WLR_POINTER_CONSTRAINT_V1_CONFINED && pc->constraint->surface) {
        double gx = 0.0, gy = 0.0, s = 1.0;
        if (surface_global_origin_and_scale(server, pc->constraint->surface, &gx, &gy, &s)) {
            double sx = (server->cursor->x - gx) / s;
            double sy = (server->cursor->y - gy) / s;
            pixman_region32_t creg;
            build_pointer_constraint_region(pc->constraint, &creg);
            if (!pixman_region32_contains_point(&creg, (int)floor(sx), (int)floor(sy), nullptr)) {
                clamp_point_into_region(&creg, &sx, &sy);
                wlr_cursor_warp_closest(server->cursor, nullptr, gx + sx * s, gy + sy * s);
                process_cursor_motion(server, dtwm_now_msec());
            }
            pixman_region32_fini(&creg);
        }
    }
}

static void handle_pointer_constraint_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmPointerConstraint *pc = wl_container_of(listener, pc, destroy);
    DtwmServer *server = pc->server;
    bool was_active = (server && server->active_pointer_constraint == pc->constraint);
    DtwmView *owner =
        (server && pc->constraint && pc->constraint->surface)
            ? find_view_owning_surface(server, pc->constraint->surface)
            : nullptr;
    if (was_active) {
        if (!server->shutting_down &&
            pc->constraint->type == WLR_POINTER_CONSTRAINT_V1_LOCKED &&
            pc->constraint->current.cursor_hint.enabled &&
            pc->constraint->surface && server->cursor) {
            double gx = 0.0, gy = 0.0, s = 1.0;
            if (surface_global_origin_and_scale(server, pc->constraint->surface, &gx, &gy, &s)) {
                wlr_cursor_warp_closest(
                    server->cursor,
                    nullptr,
                    gx + pc->constraint->current.cursor_hint.x * s,
                    gy + pc->constraint->current.cursor_hint.y * s
                );
            }
        }
        server->active_pointer_constraint = nullptr;
    }
    wl_list_remove(&pc->set_region.link);
    wl_list_remove(&pc->destroy.link);
    wl_list_remove(&pc->link);
    free(pc);
    if (server && !server->shutting_down) {
        if (owner && owner->mapped) {
            dtwm_view_update_frame(owner);
        }
        publish_input_capture_ipc(server);
        if (was_active) {
            dtwm_recheck_cursor_focus(server);
        }
    }
}

static void handle_new_pointer_constraint(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, new_pointer_constraint);
    struct wlr_pointer_constraint_v1 *constraint = data;
    DtwmPointerConstraint *pc = calloc(1, sizeof(*pc));
    if (!pc) return;
    pc->server = server;
    pc->constraint = constraint;
    pc->set_region.notify = handle_pointer_constraint_set_region;
    wl_signal_add(&constraint->events.set_region, &pc->set_region);
    pc->destroy.notify = handle_pointer_constraint_destroy;
    wl_signal_add(&constraint->events.destroy, &pc->destroy);
    wl_list_insert(&server->tracked_pointer_constraints, &pc->link);
    sync_input_capture_for_focused_view(server, true);
}

static void handle_shortcuts_inhibitor_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmShortcutsInhibitor *si = wl_container_of(listener, si, destroy);
    DtwmServer *server = si->server;
    DtwmView *owner =
        (server && si->inhibitor && si->inhibitor->surface)
            ? find_view_owning_surface(server, si->inhibitor->surface)
            : nullptr;
    if (server && server->active_shortcuts_inhibitor == si->inhibitor) {
        server->active_shortcuts_inhibitor = nullptr;
    }
    wl_list_remove(&si->destroy.link);
    wl_list_remove(&si->link);
    free(si);
    if (server && !server->shutting_down) {
        if (owner && owner->mapped) {
            dtwm_view_update_frame(owner);
        }
        publish_input_capture_ipc(server);
    }
}

static void handle_new_shortcuts_inhibitor(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, new_shortcuts_inhibitor);
    struct wlr_keyboard_shortcuts_inhibitor_v1 *inhibitor = data;
    DtwmShortcutsInhibitor *si = calloc(1, sizeof(*si));
    if (!si) return;
    si->server = server;
    si->inhibitor = inhibitor;
    si->destroy.notify = handle_shortcuts_inhibitor_destroy;
    wl_signal_add(&inhibitor->events.destroy, &si->destroy);
    wl_list_insert(&server->tracked_shortcuts_inhibitors, &si->link);
    sync_input_capture_for_focused_view(server, true);
}

static void handle_cursor_motion(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, cursor_motion);
    struct wlr_pointer_motion_event *ev = data;
    uint32_t t_ms = ev->time_msec ? ev->time_msec : dtwm_now_msec();
    dtwm_lock_notify_activity(server);

    if (server->relative_pointer_mgr && !server->session_locked) {
        wlr_relative_pointer_manager_v1_send_relative_motion(
            server->relative_pointer_mgr,
            server->seat,
            (uint64_t)t_ms * 1000ull,
            ev->delta_x,
            ev->delta_y,
            ev->unaccel_dx,
            ev->unaccel_dy
        );
    }

    if (server->active_pointer_constraint && !server->session_locked &&
        server->cursor_mode == DTWM_CURSOR_PASSTHROUGH &&
        server->active_pointer_constraint->surface) {
        struct wlr_pointer_constraint_v1 *c = server->active_pointer_constraint;
        if (c->type == WLR_POINTER_CONSTRAINT_V1_LOCKED) {
            return;
        }
        if (c->type == WLR_POINTER_CONSTRAINT_V1_CONFINED) {
            double gx = 0.0, gy = 0.0, s = 1.0;
            if (surface_global_origin_and_scale(server, c->surface, &gx, &gy, &s)) {
                double sx1 = (server->cursor->x - gx) / s;
                double sy1 = (server->cursor->y - gy) / s;
                pixman_region32_t creg;
                build_pointer_constraint_region(c, &creg);
                clamp_point_into_region(&creg, &sx1, &sy1);
                double sx2 = sx1 + ev->delta_x / s;
                double sy2 = sy1 + ev->delta_y / s;
                double cx = sx1, cy = sy1;
                if (!wlr_region_confine(&creg, sx1, sy1, sx2, sy2, &cx, &cy)) {
                    cx = sx1;
                    cy = sy1;
                }
                pixman_region32_fini(&creg);
                wlr_cursor_warp_closest(server->cursor, nullptr, gx + cx * s, gy + cy * s);
                process_cursor_motion(server, t_ms);
                return;
            }
        }
    }

    double old_x = server->cursor->x;
    double old_y = server->cursor->y;
    check_portal_pointer_barriers(
        server, old_x, old_y, old_x + ev->delta_x, old_y + ev->delta_y
    );
    wlr_cursor_move(server->cursor, &ev->pointer->base, ev->delta_x, ev->delta_y);
    process_cursor_motion(server, t_ms);
}

static void handle_cursor_motion_absolute(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, cursor_motion_absolute);
    struct wlr_pointer_motion_absolute_event *ev = data;
    uint32_t t_ms = ev->time_msec ? ev->time_msec : dtwm_now_msec();
    dtwm_lock_notify_activity(server);

    double lx = 0.0, ly = 0.0;
    wlr_cursor_absolute_to_layout_coords(server->cursor, &ev->pointer->base, ev->x, ev->y, &lx, &ly);
    double dx = lx - server->cursor->x;
    double dy = ly - server->cursor->y;

    if (server->relative_pointer_mgr && !server->session_locked && (dx != 0.0 || dy != 0.0)) {
        wlr_relative_pointer_manager_v1_send_relative_motion(
            server->relative_pointer_mgr,
            server->seat,
            (uint64_t)t_ms * 1000ull,
            dx,
            dy,
            dx,
            dy
        );
    }

    if (server->active_pointer_constraint && !server->session_locked &&
        server->cursor_mode == DTWM_CURSOR_PASSTHROUGH &&
        server->active_pointer_constraint->surface) {
        struct wlr_pointer_constraint_v1 *c = server->active_pointer_constraint;
        if (c->type == WLR_POINTER_CONSTRAINT_V1_LOCKED) {
            return;
        }
        if (c->type == WLR_POINTER_CONSTRAINT_V1_CONFINED) {
            double gx = 0.0, gy = 0.0, s = 1.0;
            if (surface_global_origin_and_scale(server, c->surface, &gx, &gy, &s)) {
                double sx1 = (server->cursor->x - gx) / s;
                double sy1 = (server->cursor->y - gy) / s;
                pixman_region32_t creg;
                build_pointer_constraint_region(c, &creg);
                clamp_point_into_region(&creg, &sx1, &sy1);
                double sx2 = (lx - gx) / s;
                double sy2 = (ly - gy) / s;
                double cx = sx1, cy = sy1;
                if (!wlr_region_confine(&creg, sx1, sy1, sx2, sy2, &cx, &cy)) {
                    cx = sx1;
                    cy = sy1;
                }
                pixman_region32_fini(&creg);
                wlr_cursor_warp_closest(server->cursor, nullptr, gx + cx * s, gy + cy * s);
                process_cursor_motion(server, t_ms);
                return;
            }
        }
    }

    check_portal_pointer_barriers(server, server->cursor->x, server->cursor->y, lx, ly);
    wlr_cursor_warp_absolute(server->cursor, &ev->pointer->base, ev->x, ev->y);
    process_cursor_motion(server, t_ms);
}

static bool finish_interactive_grab(DtwmServer *server) {
    if (!server || server->cursor_mode == DTWM_CURSOR_PASSTHROUGH) {
        return false;
    }
    if (server->grab_ignore_next_release) {
        server->grab_ignore_next_release = false;
        return true;
    }
    bool had_wireframe = server->wireframe_active;
    struct wlr_box pending = server->pending_grab_box;
    hide_wireframe_outline(server);

    if (server->cursor_mode == DTWM_CURSOR_MOVE && server->grabbed_view) {
        if (server->grabbed_view->x != server->grab_orig_box.x ||
            server->grabbed_view->y != server->grab_orig_box.y) {
            server->last_title_click_view = nullptr;
        }
        if (server->active_snap != DTWM_SNAP_NONE) {
            struct wlr_box sbox = {0};
            DtwmSnapZone z = compute_snap_zone(server, server->cursor->x, server->cursor->y, &sbox);
            update_snap_preview(server, DTWM_SNAP_NONE, nullptr);
            if (z != DTWM_SNAP_NONE) {
                DtwmView *v = server->grabbed_view;
                v->saved_x = server->grab_orig_box.x;
                v->saved_y = server->grab_orig_box.y;
                v->saved_w = server->grab_orig_box.width;
                v->saved_h = server->grab_orig_box.height;
                v->has_saved_geom = true;
                switch (z) {
                case DTWM_SNAP_LEFT:  v->tile_state = 1; break;
                case DTWM_SNAP_RIGHT: v->tile_state = 2; break;
                case DTWM_SNAP_NW:    v->tile_state = 5; break;
                case DTWM_SNAP_NE:    v->tile_state = 6; break;
                case DTWM_SNAP_SW:    v->tile_state = 7; break;
                case DTWM_SNAP_SE:    v->tile_state = 8; break;
                default:              v->tile_state = 1; break;
                }
                int l, t, r, b;
                dtwm_view_insets(v, &l, &t, &r, &b);
                view_apply_geometry(v, sbox.x, sbox.y, sbox.width - l - r, sbox.height - t - b);
            }
        } else if (had_wireframe) {
            DtwmView *v = server->grabbed_view;
            v->x = pending.x;
            v->y = pending.y;
            if (v->frame_tree) {
                wlr_scene_node_set_position(&v->frame_tree->node, v->x, v->y);
            }
            sync_xwayland_client_pos(v);
            dtwm_publish_active_window_box(server);
        }
        if (server->grabbed_view->is_native_dpi) {
            dtwm_notify_native_dpi_view_pos(server->grabbed_view, false);
        } else if (server->grabbed_view->kind == DTWM_VIEW_XDG &&
                   !server->grabbed_view->is_lock_dialog) {
            double target_s = external_view_target_scale(server->grabbed_view);
            (void)apply_external_view_scale_transition(server->grabbed_view, target_s);
        }
    } else if (server->cursor_mode == DTWM_CURSOR_RESIZE && server->grabbed_view) {
        DtwmView *rv = server->grabbed_view;
        if (rv->kind == DTWM_VIEW_XDG && rv->xdg_toplevel &&
            rv->xdg_toplevel->base->initialized) {
            wlr_xdg_toplevel_set_resizing(rv->xdg_toplevel, false);
        }
        if (had_wireframe) {
            if (server->split_peer_count > 0) {
                int vl = 0, vt = 0, vr = 0, vb = 0;
                dtwm_view_insets(rv, &vl, &vt, &vr, &vb);
                int seam_right = pending.x + pending.width + vl + vr;
                int seam_left = pending.x;
                int seam_bottom = pending.y + pending.height + vt + vb;
                int seam_top = pending.y;
                uint32_t now_ms = dtwm_now_msec();
                for (int i = 0; i < server->split_peer_count; ++i) {
                    DtwmView *pv = server->split_peers[i];
                    if (!pv || !pv->mapped) continue;
                    struct wlr_box pob = server->split_peer_orig_boxes[i];
                    uint32_t pedge = server->split_peer_edges[i];
                    int pl = 0, pt = 0, pr = 0, pb = 0;
                    dtwm_view_insets(pv, &pl, &pt, &pr, &pb);
                    int pnx = pob.x, pny = pob.y, pnw = pob.width, pnh = pob.height;
                    if (pedge == WLR_EDGE_LEFT) {
                        int p_orig_r = pob.x + pob.width + pl + pr;
                        pnx = seam_right;
                        pnw = p_orig_r - pnx - pl - pr;
                    } else if (pedge == WLR_EDGE_RIGHT) {
                        pnw = seam_left - pob.x - pl - pr;
                    } else if (pedge == WLR_EDGE_TOP) {
                        int p_orig_b = pob.y + pob.height + pt + pb;
                        pny = seam_bottom;
                        pnh = p_orig_b - pny - pt - pb;
                    } else if (pedge == WLR_EDGE_BOTTOM) {
                        pnh = seam_top - pob.y - pt - pb;
                    }
                    if (pnw >= 64 && pnh >= 48) {
                        dispatch_view_live_resize(pv, pnx, pny, pnw, pnh, now_ms);
                    }
                }
            }
            rv->resize_inflight = true;
            rv->has_queued_resize = false;
            rv->resize_sent_ms = dtwm_now_msec();
            if (rv->kind == DTWM_VIEW_XDG && rv->mapped && rv->xdg_toplevel) {
                view_send_xdg_interactive_resize(rv, pending.width, pending.height);
            } else {
                view_apply_geometry(rv, pending.x, pending.y, pending.width, pending.height);
            }
        } else if (!rv->resize_inflight && rv->has_queued_resize) {
            view_dispatch_queued_resize(rv, true);
        } else if (!rv->resize_inflight && !rv->has_queued_resize) {
            rv->active_resize_edges = 0;
        }
        finish_split_resize_peers(server);
    }
    DtwmView *prev_grabbed = server->grabbed_view;
    server->cursor_mode = DTWM_CURSOR_PASSTHROUGH;
    server->grabbed_view = nullptr;
    set_view_pressed_part(prev_grabbed, DTWM_PART_NONE);
    update_snap_preview(server, DTWM_SNAP_NONE, nullptr);
    return true;
}

static void handle_cursor_button(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, cursor_button);
    struct wlr_pointer_button_event *ev = data;
    uint32_t t_ms = ev->time_msec ? ev->time_msec : dtwm_now_msec();
    dtwm_lock_notify_activity(server);
    server->super_tap_pending = false;

    uint32_t btn = ev->button;
    if (server->left_handed) {
        if (btn == BTN_LEFT) btn = BTN_RIGHT;
        else if (btn == BTN_RIGHT) btn = BTN_LEFT;
    }
    if (ev->pointer) {
        DtwmPointer *ptr;
        wl_list_for_each(ptr, &server->pointers, link) {
            if (ptr->wlr_pointer == ev->pointer) {
                uint32_t bbit = pointer_button_bit(btn);
                if (ev->state == WL_POINTER_BUTTON_STATE_PRESSED) {
                    uint32_t other_held = ptr->held_mask & ~bbit;
                    if (ptr->is_virtual && other_held != 0) {
                        /* Auto-release any orphaned button left stuck by a VNC/browser
                         * context-menu steal or client reconnect before handling a new click. */
                        uint32_t rel_ts = t_ms;
                        if (ptr->held_since_ms != 0 && (int32_t)(rel_ts - ptr->held_since_ms) < 600) {
                            rel_ts = ptr->held_since_ms + 600u;
                        }
                        ptr->held_mask &= ~other_held;
                        for (unsigned int b = 0; b <= 16u; ++b) {
                            if (other_held & (1u << b)) {
                                uint32_t obtn = pointer_bit_to_button(b);
                                dtwm_xdnd_on_button_state(server, obtn, false);
                                wlr_seat_pointer_notify_button(
                                    server->seat, rel_ts, obtn, WL_POINTER_BUTTON_STATE_RELEASED
                                );
                            }
                        }
                        wlr_seat_pointer_notify_frame(server->seat);
                        if ((int32_t)(t_ms - rel_ts) <= 0) {
                            t_ms = rel_ts + 1u;
                        }
                    }
                    ptr->held_mask |= bbit;
                    ptr->held_since_ms = t_ms;
                } else {
                    ptr->held_mask &= ~bbit;
                }
                break;
            }
        }
    }
    dtwm_xdnd_on_button_state(server, btn, ev->state == WL_POINTER_BUTTON_STATE_PRESSED);

    if (server->session_locked) {
        double lsx = 0, lsy = 0;
        struct wlr_surface *lsurf =
            dtwm_lock_surface_at(server, server->cursor->x, server->cursor->y, &lsx, &lsy);
        if (lsurf && ev->state == WL_POINTER_BUTTON_STATE_PRESSED) {
            dtwm_lock_focus_surface(server, lsurf);
            wlr_seat_pointer_notify_enter(server->seat, lsurf, lsx, lsy);
        }
        wlr_seat_pointer_notify_button(server->seat, t_ms, btn, ev->state);
        return;
    }

    if (ev->state == WL_POINTER_BUTTON_STATE_RELEASED) {
        if (server->overview_visible) {
            return;
        }
        server->subpanel_drag_candidate = nullptr;
        if (dtwm_icons_handle_desktop_button(server, nullptr, btn, false)) {
            return;
        }
        if (dtwm_icon_box_handle_button(server, btn, false, t_ms)) {
            return;
        }
        if (server->menu_visible) {
            /* Support classic Motif/CDE press-drag-release on popup menus while keeping
             * a stationary right-click posted for click-to-select interaction. */
            if (server->menu_drag_moved) {
                int idx = menu_item_at(server, server->cursor->x, server->cursor->y);
                if (idx >= 0) {
                    execute_menu_action(server, idx);
                }
                server->menu_drag_moved = false;
            }
            return;
        }
        if (server->pressed_btn_view) {
            DtwmView *pv = server->pressed_btn_view;
            DtwmFramePart pp = server->pressed_btn_part;
            server->pressed_btn_view = nullptr;
            server->pressed_btn_part = DTWM_PART_NONE;
            bool still_over = false;
            if (pv->mapped) {
                DtwmFramePart cur = dtwm_frame_hit_test(
                    pv, (int)(server->cursor->x - pv->x), (int)(server->cursor->y - pv->y)
                );
                still_over = (cur == pp);
            }
            set_view_pressed_part(pv, DTWM_PART_NONE);
            if (still_over && pv->mapped) {
                if (pp == DTWM_PART_BTN_MINIMIZE) {
                    view_set_minimized(pv, true);
                } else if (pp == DTWM_PART_BTN_MAXIMIZE) {
                    view_set_maximized(pv, !pv->maximized);
                }
            }
            return;
        }
        if (finish_interactive_grab(server)) {
            return;
        }
        wlr_seat_pointer_notify_button(server->seat, t_ms, btn, ev->state);
        wlr_seat_pointer_notify_frame(server->seat);
        if (server->pointer_buttons_down == 0 && server->seat->drag == nullptr) {
            dtwm_recheck_cursor_focus(server);
        }
        return;
    }

    /* Button press */
    if (server->active_pointer_constraint &&
        server->active_pointer_constraint->type == WLR_POINTER_CONSTRAINT_V1_LOCKED &&
        server->cursor_mode == DTWM_CURSOR_PASSTHROUGH &&
        server->active_pointer_constraint->surface) {
        wlr_seat_pointer_notify_button(server->seat, t_ms, btn, ev->state);
        wlr_seat_pointer_notify_frame(server->seat);
        return;
    }
    if (server->cursor_mode != DTWM_CURSOR_PASSTHROUGH) {
        /* Clicking while in Window Menu Move/Size mode commits on the subsequent release */
        server->grab_ignore_next_release = false;
        return;
    }
    if (server->switcher_visible) {
        hide_task_switcher(server, true);
        return;
    }
    if (server->overview_visible) {
        int cx = (int)lround(server->cursor->x);
        int cy = (int)lround(server->cursor->y);
        if (btn == BTN_LEFT) {
            uint32_t nws = server->num_workspaces > 0 ? server->num_workspaces : 1u;
            if (nws > DTWM_MAX_WORKSPACES) nws = DTWM_MAX_WORKSPACES;
            for (uint32_t wi = 0; wi < nws; ++wi) {
                struct wlr_box wb = server->overview_ws_boxes[wi];
                if (cx >= wb.x && cx < wb.x + wb.width &&
                    cy >= wb.y && cy < wb.y + wb.height) {
                    if (wi != server->current_workspace) {
                        dtwm_switch_workspace(server, wi);
                    }
                    return;
                }
            }
            for (int i = 0; i < server->overview_count; ++i) {
                struct wlr_box cb = server->overview_card_boxes[i];
                if (cx >= cb.x && cx < cb.x + cb.width &&
                    cy >= cb.y && cy < cb.y + cb.height) {
                    DtwmView *picked = server->overview_views[i];
                    dtwm_overview_set_visible(server, false);
                    if (picked && picked->mapped) {
                        if (picked->minimized) {
                            view_set_minimized(picked, false);
                        }
                        focus_view(server, picked, view_wlr_surface(picked));
                    }
                    return;
                }
            }
        }
        dtwm_overview_set_visible(server, false);
        return;
    }

    if (server->menu_visible) {
        if (!server->menu_is_root && server->menu_target && btn == BTN_LEFT) {
            DtwmView *mt = server->menu_target;
            DtwmFramePart mpart = dtwm_frame_hit_test(
                mt, (int)(server->cursor->x - mt->x), (int)(server->cursor->y - mt->y)
            );
            if (mpart == DTWM_PART_BTN_MENU) {
                uint32_t dc_ms = server->double_click_ms > 0 ? server->double_click_ms : 500u;
                if (server->last_menu_btn_view == mt && (t_ms - server->last_menu_btn_ms) <= dc_ms) {
                    server->last_menu_btn_view = nullptr;
                    close_window_menu(server);
                    view_close(mt);
                    return;
                }
                server->last_menu_btn_view = nullptr;
                close_window_menu(server);
                return;
            }
        }
        int idx = menu_item_at(server, server->cursor->x, server->cursor->y);
        if (idx >= 0) {
            execute_menu_action(server, idx);
        } else {
            close_window_menu(server);
        }
        return;
    }

    double sx = 0, sy = 0;
    struct wlr_surface *surface = nullptr;
    DtwmFramePart part = DTWM_PART_NONE;
    DtwmView *view = desktop_view_at(server, server->cursor->x, server->cursor->y, &surface, &sx, &sy, &part);

    if (!view && !surface) {
        dismiss_open_client_popups(server, t_ms);
        if (dtwm_icon_box_is_topmost_at(server, server->cursor->x, server->cursor->y)) {
            (void)dtwm_icon_box_handle_button(server, btn, true, t_ms);
            if (server->icon_box_active) {
                clear_active_focus(server);
            }
            return;
        }
        dtwm_icon_box_deactivate(server);
        DtwmView *icon_v = dtwm_icons_view_at(server, server->cursor->x, server->cursor->y);
        if (icon_v) {
            if (btn == BTN_LEFT) {
                (void)dtwm_icons_handle_desktop_button(server, icon_v, btn, true);
            } else if (btn == BTN_RIGHT) {
                open_window_menu(server, icon_v, (int)server->cursor->x, (int)server->cursor->y);
            }
            return;
        }
        /* Clicking empty CDE desktop clears active window focus; right-click opens Workspace Menu */
        clear_active_focus(server);
        if (btn == BTN_RIGHT && !server->greeter_mode && !server->session_locked) {
            open_root_menu(server, (int)server->cursor->x, (int)server->cursor->y, t_ms);
        }
        return;
    }

    const bool clicked_xdg_popup = surface_is_open_xdg_popup(server, surface);

    if (view && !(view->kind == DTWM_VIEW_XWAYLAND && view->xwayland_surface &&
                  view->xwayland_surface->override_redirect)) {
        if (!clicked_xdg_popup) {
            DtwmView *modal_child = find_active_modal_child(server, view);
            if (modal_child && modal_child != view) {
                dismiss_open_client_popups(server, t_ms);
                focus_view(server, modal_child, view_wlr_surface(modal_child));
                return;
            }
        }
        if (part != DTWM_PART_CLIENT) {
            dismiss_open_client_popups(server, t_ms);
        } else if (view->kind == DTWM_VIEW_XDG) {
            const struct wl_client *keep_cli =
                (surface && surface->resource) ? wl_resource_get_client(surface->resource) : nullptr;
            dismiss_open_client_popups_except_client(server, t_ms, keep_cli);
            if (surface) {
                wlr_seat_pointer_notify_enter(server->seat, surface, sx, sy);
            }
        }
        if (part == DTWM_PART_CLIENT && server->input_escaped_view == view) {
            server->input_escaped_view = nullptr;
        }
        if (!clicked_xdg_popup) {
            focus_view_ex(
                server,
                view,
                surface,
                (part == DTWM_PART_CLIENT) ? server->focus_auto_raise : true
            );
        } else if (server->focused_view != view) {
            focus_view_ex(server, view, view_wlr_surface(view), false);
        }

        if (view->is_subpanel && !view->subpanel_torn_off && btn == BTN_LEFT) {
            if (part != DTWM_PART_CLIENT) {
                promote_subpanel_to_tool_window(view);
                begin_interactive(view, DTWM_CURSOR_MOVE, 0);
                return;
            }
            server->subpanel_drag_candidate = view;
            server->subpanel_drag_start_x = server->cursor->x;
            server->subpanel_drag_start_y = server->cursor->y;
        }

        if (part != DTWM_PART_CLIENT) {
            if (btn == BTN_RIGHT && !view->is_panel && !server->greeter_mode) {
                open_window_menu(server, view, (int)server->cursor->x, (int)server->cursor->y);
                return;
            }
            if (btn == BTN_LEFT) {
                switch (part) {
                case DTWM_PART_BTN_MENU: {
                    uint32_t dc_ms = server->double_click_ms > 0 ? server->double_click_ms : 500u;
                    if (server->last_menu_btn_view == view &&
                        (t_ms - server->last_menu_btn_ms) <= dc_ms) {
                        server->last_menu_btn_view = nullptr;
                        close_window_menu(server);
                        view_close(view);
                        return;
                    }
                    server->last_menu_btn_view = view;
                    server->last_menu_btn_ms = t_ms;
                    set_view_pressed_part(view, DTWM_PART_BTN_MENU);
                    int l, t, r, b;
                    dtwm_view_insets(view, &l, &t, &r, &b);
                    open_window_menu(server, view, view->x + l, view->y + t);
                    return;
                }
                case DTWM_PART_BTN_MINIMIZE:
                    server->pressed_btn_view = view;
                    server->pressed_btn_part = DTWM_PART_BTN_MINIMIZE;
                    set_view_pressed_part(view, DTWM_PART_BTN_MINIMIZE);
                    return;
                case DTWM_PART_BTN_MAXIMIZE:
                    server->pressed_btn_view = view;
                    server->pressed_btn_part = DTWM_PART_BTN_MAXIMIZE;
                    set_view_pressed_part(view, DTWM_PART_BTN_MAXIMIZE);
                    return;
                case DTWM_PART_TITLE:
                    if (view->has_max_btn && server->last_title_click_view == view &&
                        (t_ms - server->last_title_click_ms) <=
                            (server->double_click_ms > 0 ? server->double_click_ms : 500u)) {
                        server->last_title_click_view = nullptr;
                        view_set_maximized(view, !view->maximized);
                    } else {
                        server->last_title_click_view = view;
                        server->last_title_click_ms = t_ms;
                        begin_interactive(view, DTWM_CURSOR_MOVE, 0);
                    }
                    return;
                default: {
                    uint32_t edges = dtwm_part_to_wlr_edges(part);
                    if (edges != WLR_EDGE_NONE) {
                        begin_interactive(view, DTWM_CURSOR_RESIZE, edges);
                    }
                    return;
                }
                }
            }
        }
    }

    if (surface && server->pointer_buttons_down <= 1) {
        wlr_seat_pointer_notify_enter(server->seat, surface, sx, sy);
        wlr_seat_pointer_notify_motion(server->seat, t_ms, sx, sy);
        wlr_seat_pointer_notify_frame(server->seat);
    }

    wlr_seat_pointer_notify_button(server->seat, t_ms, btn, ev->state);
}

static void handle_cursor_axis(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, cursor_axis);
    struct wlr_pointer_axis_event *ev = data;
    uint32_t t_ms = ev->time_msec ? ev->time_msec : dtwm_now_msec();
    dtwm_lock_notify_activity(server);

    double delta = ev->delta;
    int32_t delta_discrete = ev->delta_discrete;
    if (fabs(delta) < 1e-4 && delta_discrete != 0) {
        delta = (double)delta_discrete * (15.0 / 120.0);
    }
    /* Apple Virtualization.framework's Virtual USB Digitizer (05ac:8106)
     * advertises HID Resolution Multiplier = 120 to Linux hid-input while
     * forwarding unmultiplied host scroll deltas (1..15 units instead of 120),
     * attenuating wheel/trackpad scroll range by ~8x unless normalized. */
    if (dtwm_hw_pointer_needs_hires_boost(ev->pointer) &&
        ((delta_discrete > -60 && delta_discrete < 60 && delta_discrete != 0) ||
         (delta_discrete == 0 && fabs(delta) > 1e-4 && fabs(delta) < 7.5))) {
        delta *= 8.0;
        delta_discrete *= 8;
    }

    enum wl_pointer_axis_relative_direction rel_dir = ev->relative_direction;
    if (server->wheel_natural_scroll && !dtwm_hw_pointer_is_touchpad(ev->pointer)) {
        delta = -delta;
        delta_discrete = -delta_discrete;
        rel_dir = (rel_dir == WL_POINTER_AXIS_RELATIVE_DIRECTION_IDENTICAL)
                      ? WL_POINTER_AXIS_RELATIVE_DIRECTION_INVERTED
                      : WL_POINTER_AXIS_RELATIVE_DIRECTION_IDENTICAL;
    }

    if (dtwm_a11y_handle_axis(server, ev->orientation, delta, delta_discrete)) {
        return;
    }
    if (ev->orientation == WL_POINTER_AXIS_VERTICAL_SCROLL &&
        dtwm_icon_box_handle_axis(server, delta, delta_discrete)) {
        return;
    }
    if (!server->session_locked && server->seat->drag == nullptr &&
        server->pointer_buttons_down == 0 &&
        server->cursor_mode == DTWM_CURSOR_PASSTHROUGH && !server->menu_visible) {
        double sx = 0.0, sy = 0.0;
        struct wlr_surface *surface = nullptr;
        DtwmFramePart part = DTWM_PART_NONE;
        (void)desktop_view_at(server, server->cursor->x, server->cursor->y, &surface, &sx, &sy, &part);
        if (surface) {
            wlr_seat_pointer_notify_enter(server->seat, surface, sx, sy);
            wlr_seat_pointer_notify_motion(server->seat, t_ms, sx, sy);
        }
    }
    wlr_seat_pointer_notify_axis(
        server->seat, t_ms, ev->orientation, delta,
        delta_discrete, ev->source, rel_dir
    );
}

static void handle_cursor_frame(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmServer *server = wl_container_of(listener, server, cursor_frame);
    wlr_seat_pointer_notify_frame(server->seat);
}

static void handle_cursor_swipe_begin(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, cursor_swipe_begin);
    struct wlr_pointer_swipe_begin_event *ev = data;
    dtwm_lock_notify_activity(server);
    if (ev->fingers == 3 && !server->session_locked && !server->greeter_mode) {
        server->swipe_active = true;
        server->swipe_fingers = 3;
        server->swipe_dx = 0.0;
        server->swipe_dy = 0.0;
        return;
    }
    server->swipe_active = false;
    if (server->pointer_gestures) {
        wlr_pointer_gestures_v1_send_swipe_begin(server->pointer_gestures, server->seat, ev->time_msec, ev->fingers);
    }
}

static void handle_cursor_swipe_update(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, cursor_swipe_update);
    struct wlr_pointer_swipe_update_event *ev = data;
    dtwm_lock_notify_activity(server);
    if (server->swipe_active && server->swipe_fingers == 3) {
        server->swipe_dx += ev->dx;
        server->swipe_dy += ev->dy;
        return;
    }
    if (server->pointer_gestures) {
        wlr_pointer_gestures_v1_send_swipe_update(server->pointer_gestures, server->seat, ev->time_msec, ev->dx, ev->dy);
    }
}

static void handle_cursor_swipe_end(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, cursor_swipe_end);
    struct wlr_pointer_swipe_end_event *ev = data;
    dtwm_lock_notify_activity(server);
    if (server->swipe_active && server->swipe_fingers == 3) {
        server->swipe_active = false;
        if (!ev->cancelled) {
            dtwm_handle_touchpad_swipe(server, 3, server->swipe_dx, server->swipe_dy);
        }
        return;
    }
    if (server->pointer_gestures) {
        wlr_pointer_gestures_v1_send_swipe_end(server->pointer_gestures, server->seat, ev->time_msec, ev->cancelled);
    }
}

static void handle_cursor_pinch_begin(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, cursor_pinch_begin);
    struct wlr_pointer_pinch_begin_event *ev = data;
    dtwm_lock_notify_activity(server);
    if (server->pointer_gestures && !server->session_locked) {
        wlr_pointer_gestures_v1_send_pinch_begin(server->pointer_gestures, server->seat, ev->time_msec, ev->fingers);
    }
}

static void handle_cursor_pinch_update(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, cursor_pinch_update);
    struct wlr_pointer_pinch_update_event *ev = data;
    dtwm_lock_notify_activity(server);
    if (server->pointer_gestures && !server->session_locked) {
        wlr_pointer_gestures_v1_send_pinch_update(
            server->pointer_gestures, server->seat, ev->time_msec, ev->dx, ev->dy, ev->scale, ev->rotation
        );
    }
}

static void handle_cursor_pinch_end(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, cursor_pinch_end);
    struct wlr_pointer_pinch_end_event *ev = data;
    dtwm_lock_notify_activity(server);
    if (server->pointer_gestures && !server->session_locked) {
        wlr_pointer_gestures_v1_send_pinch_end(server->pointer_gestures, server->seat, ev->time_msec, ev->cancelled);
    }
}

static void handle_cursor_hold_begin(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, cursor_hold_begin);
    struct wlr_pointer_hold_begin_event *ev = data;
    dtwm_lock_notify_activity(server);
    if (server->pointer_gestures && !server->session_locked) {
        wlr_pointer_gestures_v1_send_hold_begin(server->pointer_gestures, server->seat, ev->time_msec, ev->fingers);
    }
}

static void handle_cursor_hold_end(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, cursor_hold_end);
    struct wlr_pointer_hold_end_event *ev = data;
    dtwm_lock_notify_activity(server);
    if (server->pointer_gestures && !server->session_locked) {
        wlr_pointer_gestures_v1_send_hold_end(server->pointer_gestures, server->seat, ev->time_msec, ev->cancelled);
    }
}

/* --- Touchscreen (wl_touch) & Graphics Tablet / Stylus (zwp_tablet_v2) --- */
static void handle_touch_slot_surface_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmTouchSlot *slot = wl_container_of(listener, slot, surface_destroy);
    wl_list_remove(&slot->surface_destroy.link);
    wl_list_init(&slot->surface_destroy.link);
    slot->surface = nullptr;
}

static DtwmTouchSlot *find_or_alloc_touch_slot(int32_t touch_id, bool create) {
    DtwmTouchSlot *free_slot = nullptr;
    for (int i = 0; i < DTWM_MAX_TOUCH_SLOTS; ++i) {
        if (g_touch_slots[i].active && g_touch_slots[i].touch_id == touch_id) {
            return &g_touch_slots[i];
        }
        if (!g_touch_slots[i].active && !free_slot) {
            free_slot = &g_touch_slots[i];
        }
    }
    if (create && free_slot) {
        memset(free_slot, 0, sizeof(*free_slot));
        free_slot->active = true;
        free_slot->touch_id = touch_id;
        wl_list_init(&free_slot->surface_destroy.link);
        free_slot->surface_destroy.notify = handle_touch_slot_surface_destroy;
        return free_slot;
    }
    return nullptr;
}

static void release_touch_slot(DtwmTouchSlot *slot) {
    if (!slot) return;
    if (slot->surface) {
        wl_list_remove(&slot->surface_destroy.link);
        wl_list_init(&slot->surface_destroy.link);
        slot->surface = nullptr;
    }
    slot->active = false;
}

static bool handle_cde_frame_press(
    DtwmServer *server, DtwmView *view, DtwmFramePart part, uint32_t t_ms
) {
    if (!server || !view || part == DTWM_PART_CLIENT || part == DTWM_PART_NONE) {
        return false;
    }
    switch (part) {
    case DTWM_PART_BTN_MENU: {
        uint32_t dc_ms = server->double_click_ms > 0 ? server->double_click_ms : 500u;
        if (server->last_menu_btn_view == view &&
            (t_ms - server->last_menu_btn_ms) <= dc_ms) {
            server->last_menu_btn_view = nullptr;
            close_window_menu(server);
            view_close(view);
            return true;
        }
        server->last_menu_btn_view = view;
        server->last_menu_btn_ms = t_ms;
        int l, t, r, b;
        dtwm_view_insets(view, &l, &t, &r, &b);
        open_window_menu(server, view, view->x + l, view->y + t);
        return true;
    }
    case DTWM_PART_BTN_MINIMIZE:
        view_set_minimized(view, true);
        return true;
    case DTWM_PART_BTN_MAXIMIZE:
        view_set_maximized(view, !view->maximized);
        return true;
    case DTWM_PART_TITLE:
        if (view->has_max_btn && server->last_title_click_view == view &&
            (t_ms - server->last_title_click_ms) <=
                (server->double_click_ms > 0 ? server->double_click_ms : 500u)) {
            server->last_title_click_view = nullptr;
            view_set_maximized(view, !view->maximized);
        } else {
            server->last_title_click_view = view;
            server->last_title_click_ms = t_ms;
            begin_interactive(view, DTWM_CURSOR_MOVE, 0);
        }
        return true;
    default: {
        uint32_t edges = dtwm_part_to_wlr_edges(part);
        if (edges != WLR_EDGE_NONE) {
            begin_interactive(view, DTWM_CURSOR_RESIZE, edges);
            return true;
        }
        break;
    }
    }
    return false;
}

static void handle_cursor_touch_down(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, cursor_touch_down);
    struct wlr_touch_down_event *ev = data;
    uint32_t t_ms = ev->time_msec ? ev->time_msec : dtwm_now_msec();
    dtwm_lock_notify_activity(server);
    server->super_tap_pending = false;

    double lx = 0.0, ly = 0.0;
    wlr_cursor_absolute_to_layout_coords(
        server->cursor, &ev->touch->base, ev->x, ev->y, &lx, &ly
    );

    if (server->session_locked) {
        double sx = 0.0, sy = 0.0;
        struct wlr_surface *ls = dtwm_lock_surface_at(server, lx, ly, &sx, &sy);
        if (ls) {
            dtwm_lock_focus_surface(server, ls);
            DtwmTouchSlot *slot = find_or_alloc_touch_slot(ev->touch_id, true);
            if (slot) {
                slot->surface = ls;
                wl_signal_add(&ls->events.destroy, &slot->surface_destroy);
            }
            wlr_seat_touch_notify_down(server->seat, ls, t_ms, ev->touch_id, sx, sy);
        }
        return;
    }

    if (ev->touch_id == 0) {
        wlr_cursor_warp_closest(server->cursor, nullptr, lx, ly);
        if (server->switcher_visible) {
            hide_task_switcher(server, true);
            return;
        }
        if (server->menu_visible) {
            int idx = menu_item_at(server, lx, ly);
            if (idx >= 0) {
                execute_menu_action(server, idx);
            } else {
                close_window_menu(server);
            }
            return;
        }
    }

    double sx = 0.0, sy = 0.0;
    struct wlr_surface *surface = nullptr;
    DtwmFramePart part = DTWM_PART_NONE;
    DtwmView *view = desktop_view_at(server, lx, ly, &surface, &sx, &sy, &part);

    if (!view && !surface) {
        if (ev->touch_id == 0) {
            dismiss_open_client_popups(server, t_ms);
            DtwmView *icon_v = dtwm_icons_view_at(server, lx, ly);
            if (icon_v) {
                (void)dtwm_icons_handle_desktop_button(server, icon_v, BTN_LEFT, true);
                (void)dtwm_icons_handle_desktop_button(server, icon_v, BTN_LEFT, false);
                return;
            }
            clear_active_focus(server);
        }
        return;
    }

    if (view && !(view->kind == DTWM_VIEW_XWAYLAND && view->xwayland_surface &&
                  view->xwayland_surface->override_redirect)) {
        if (ev->touch_id == 0) {
            bool is_popup = surface_is_open_xdg_popup(server, surface);
            if (part != DTWM_PART_CLIENT) {
                dismiss_open_client_popups(server, t_ms);
            } else if (view->kind == DTWM_VIEW_XDG) {
                const struct wl_client *keep_cli =
                    (surface && surface->resource) ? wl_resource_get_client(surface->resource) : nullptr;
                dismiss_open_client_popups_except_client(server, t_ms, keep_cli);
            }
            if (part == DTWM_PART_CLIENT && server->input_escaped_view == view) {
                server->input_escaped_view = nullptr;
            }
            if (!is_popup) {
                focus_view_ex(
                    server,
                    view,
                    surface,
                    (part == DTWM_PART_CLIENT) ? server->focus_auto_raise : true
                );
            }
            if (part != DTWM_PART_CLIENT) {
                if (handle_cde_frame_press(server, view, part, t_ms) &&
                    server->cursor_mode != DTWM_CURSOR_PASSTHROUGH) {
                    server->touch_grab_active = true;
                    server->touch_grab_id = ev->touch_id;
                }
                return;
            }
        }
    }

    if (surface) {
        DtwmTouchSlot *slot = find_or_alloc_touch_slot(ev->touch_id, true);
        if (slot) {
            if (slot->surface) {
                wl_list_remove(&slot->surface_destroy.link);
                wl_list_init(&slot->surface_destroy.link);
            }
            slot->surface = surface;
            wl_signal_add(&surface->events.destroy, &slot->surface_destroy);
        }
        wlr_seat_touch_notify_down(server->seat, surface, t_ms, ev->touch_id, sx, sy);
    }
}

static void handle_cursor_touch_motion(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, cursor_touch_motion);
    struct wlr_touch_motion_event *ev = data;
    uint32_t t_ms = ev->time_msec ? ev->time_msec : dtwm_now_msec();
    dtwm_lock_notify_activity(server);

    double lx = 0.0, ly = 0.0;
    wlr_cursor_absolute_to_layout_coords(
        server->cursor, &ev->touch->base, ev->x, ev->y, &lx, &ly
    );

    if (server->touch_grab_active && ev->touch_id == server->touch_grab_id) {
        wlr_cursor_warp_closest(server->cursor, nullptr, lx, ly);
        process_cursor_motion(server, t_ms);
        return;
    }

    DtwmTouchSlot *slot = find_or_alloc_touch_slot(ev->touch_id, false);
    double sx = 0.0, sy = 0.0;
    if (slot && slot->surface) {
        double gx = 0.0, gy = 0.0, sc = 1.0;
        if (surface_global_origin_and_scale(server, slot->surface, &gx, &gy, &sc)) {
            sx = (lx - gx) / sc;
            sy = (ly - gy) / sc;
            wlr_seat_touch_notify_motion(server->seat, t_ms, ev->touch_id, sx, sy);
            return;
        }
    }
    struct wlr_surface *surf = nullptr;
    DtwmFramePart part = DTWM_PART_NONE;
    (void)desktop_view_at(server, lx, ly, &surf, &sx, &sy, &part);
    if (surf) {
        wlr_seat_touch_notify_motion(server->seat, t_ms, ev->touch_id, sx, sy);
    }
}

static void handle_cursor_touch_up(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, cursor_touch_up);
    struct wlr_touch_up_event *ev = data;
    uint32_t t_ms = ev->time_msec ? ev->time_msec : dtwm_now_msec();
    dtwm_lock_notify_activity(server);

    if (server->touch_grab_active && ev->touch_id == server->touch_grab_id) {
        server->touch_grab_active = false;
        (void)finish_interactive_grab(server);
        return;
    }

    DtwmTouchSlot *slot = find_or_alloc_touch_slot(ev->touch_id, false);
    release_touch_slot(slot);
    wlr_seat_touch_notify_up(server->seat, t_ms, ev->touch_id);
}

static void handle_cursor_touch_cancel(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, cursor_touch_cancel);
    struct wlr_touch_cancel_event *ev = data;
    (void)ev;
    if (server->touch_grab_active) {
        server->touch_grab_active = false;
        (void)finish_interactive_grab(server);
    }
    for (int i = 0; i < DTWM_MAX_TOUCH_SLOTS; ++i) {
        if (g_touch_slots[i].active && g_touch_slots[i].surface &&
            g_touch_slots[i].surface->resource) {
            struct wlr_seat_client *sc = wlr_seat_client_for_wl_client(
                server->seat, wl_resource_get_client(g_touch_slots[i].surface->resource)
            );
            release_touch_slot(&g_touch_slots[i]);
            if (sc) {
                wlr_seat_touch_notify_cancel(server->seat, sc);
            }
        } else {
            release_touch_slot(&g_touch_slots[i]);
        }
    }
}

static void handle_cursor_touch_frame(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmServer *server = wl_container_of(listener, server, cursor_touch_frame);
    wlr_seat_touch_notify_frame(server->seat);
}

static void handle_tablet_tool_set_cursor(struct wl_listener *listener, void *data) {
    DtwmTabletTool *ttool = wl_container_of(listener, ttool, set_cursor);
    struct wlr_tablet_v2_event_cursor *ev = data;
    DtwmServer *server = ttool->server;
    if (!server || !ev || !ttool->tool_v2 || !ttool->tool_v2->focused_surface) {
        return;
    }
    struct wl_client *focused_cli =
        ttool->tool_v2->focused_surface->resource
            ? wl_resource_get_client(ttool->tool_v2->focused_surface->resource)
            : nullptr;
    if (ev->seat_client && ev->seat_client->client == focused_cli) {
        wlr_cursor_set_surface(server->cursor, ev->surface, ev->hotspot_x, ev->hotspot_y);
    }
}

static void handle_tablet_tool_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmTabletTool *ttool = wl_container_of(listener, ttool, destroy);
    wl_list_remove(&ttool->set_cursor.link);
    wl_list_remove(&ttool->destroy.link);
    wl_list_remove(&ttool->link);
    if (ttool->wlr_tool) {
        ttool->wlr_tool->data = nullptr;
    }
    free(ttool);
}

static DtwmTabletTool *ensure_tablet_tool(DtwmServer *server, struct wlr_tablet_tool *wlr_tool) {
    if (!server || !wlr_tool || !server->tablet_v2_mgr) {
        return nullptr;
    }
    if (wlr_tool->data) {
        return wlr_tool->data;
    }
    DtwmTabletTool *ttool = calloc(1, sizeof(*ttool));
    if (!ttool) return nullptr;
    ttool->server = server;
    ttool->wlr_tool = wlr_tool;
    ttool->tool_v2 = wlr_tablet_tool_create(server->tablet_v2_mgr, server->seat, wlr_tool);
    if (!ttool->tool_v2) {
        free(ttool);
        return nullptr;
    }
    wlr_tool->data = ttool;
    ttool->set_cursor.notify = handle_tablet_tool_set_cursor;
    wl_signal_add(&ttool->tool_v2->events.set_cursor, &ttool->set_cursor);
    ttool->destroy.notify = handle_tablet_tool_destroy;
    wl_signal_add(&wlr_tool->events.destroy, &ttool->destroy);
    wl_list_insert(&server->tablet_tools, &ttool->link);
    return ttool;
}

static void sync_tablet_pads_for_focused_view(DtwmServer *server) {
    if (!server) return;
    struct wlr_surface *fs =
        (!server->session_locked && server->focused_view) ? view_wlr_surface(server->focused_view) : nullptr;
    DtwmTabletPad *pad;
    wl_list_for_each(pad, &server->tablet_pads, link) {
        if (!pad->pad_v2) continue;
        struct wlr_tablet_v2_tablet *tab_v2 = pad->attached_tablet_v2;
        if (!tab_v2 && !wl_list_empty(&server->tablets)) {
            DtwmTablet *first_tab = wl_container_of(server->tablets.next, first_tab, link);
            tab_v2 = first_tab->tablet_v2;
        }
        struct wlr_surface *want_surf =
            (fs && tab_v2 && wlr_surface_accepts_tablet_v2(fs, tab_v2)) ? fs : nullptr;
        if (pad->current_surface == want_surf) {
            continue;
        }
        if (pad->current_surface) {
            wlr_tablet_v2_tablet_pad_notify_leave(pad->pad_v2, pad->current_surface);
            wl_list_remove(&pad->surface_destroy.link);
            wl_list_init(&pad->surface_destroy.link);
            pad->current_surface = nullptr;
        }
        if (want_surf && tab_v2) {
            pad->current_surface = want_surf;
            wl_signal_add(&want_surf->events.destroy, &pad->surface_destroy);
            wlr_tablet_v2_tablet_pad_notify_enter(pad->pad_v2, tab_v2, want_surf);
        }
    }
}

static void route_tablet_tool_position(
    DtwmServer *server,
    DtwmTablet *tab,
    DtwmTabletTool *ttool,
    uint32_t t_ms,
    const struct wlr_tablet_tool_axis_event *axis_ev
) {
    if (!server || !ttool || !ttool->tool_v2) return;

    if (server->cursor_mode != DTWM_CURSOR_PASSTHROUGH) {
        process_cursor_motion(server, t_ms);
        return;
    }

    if (wlr_tablet_tool_v2_has_implicit_grab(ttool->tool_v2) &&
        ttool->tool_v2->focused_surface) {
        double gx = 0.0, gy = 0.0, sc = 1.0;
        if (surface_global_origin_and_scale(
                server, ttool->tool_v2->focused_surface, &gx, &gy, &sc)) {
            double sx = (server->cursor->x - gx) / sc;
            double sy = (server->cursor->y - gy) / sc;
            wlr_tablet_v2_tablet_tool_notify_motion(ttool->tool_v2, sx, sy);
        }
    } else {
        double sx = 0.0, sy = 0.0;
        struct wlr_surface *surface = nullptr;
        DtwmFramePart part = DTWM_PART_NONE;
        (void)desktop_view_at(server, server->cursor->x, server->cursor->y, &surface, &sx, &sy, &part);
        bool accepts_tab = (surface && part == DTWM_PART_CLIENT && tab && tab->tablet_v2 &&
                            !server->session_locked &&
                            wlr_surface_accepts_tablet_v2(surface, tab->tablet_v2));
        if (accepts_tab) {
            if (ttool->fallback_btn_down) {
                ttool->fallback_btn_down = false;
                wlr_seat_pointer_notify_button(
                    server->seat, t_ms, BTN_LEFT, WL_POINTER_BUTTON_STATE_RELEASED
                );
                wlr_seat_pointer_notify_frame(server->seat);
            }
            wlr_seat_pointer_notify_clear_focus(server->seat);
            wlr_tablet_v2_tablet_tool_notify_proximity_in(ttool->tool_v2, tab->tablet_v2, surface);
            wlr_tablet_v2_tablet_tool_notify_motion(ttool->tool_v2, sx, sy);
        } else {
            if (ttool->tool_v2->focused_surface) {
                wlr_tablet_v2_tablet_tool_notify_proximity_out(ttool->tool_v2);
            }
            process_cursor_motion(server, t_ms);
            return;
        }
    }

    if (axis_ev) {
        if (axis_ev->updated_axes & WLR_TABLET_TOOL_AXIS_PRESSURE) {
            wlr_tablet_v2_tablet_tool_notify_pressure(ttool->tool_v2, axis_ev->pressure);
        }
        if (axis_ev->updated_axes & WLR_TABLET_TOOL_AXIS_DISTANCE) {
            wlr_tablet_v2_tablet_tool_notify_distance(ttool->tool_v2, axis_ev->distance);
        }
        if (axis_ev->updated_axes & (WLR_TABLET_TOOL_AXIS_TILT_X | WLR_TABLET_TOOL_AXIS_TILT_Y)) {
            if (axis_ev->updated_axes & WLR_TABLET_TOOL_AXIS_TILT_X) ttool->tilt_x = axis_ev->tilt_x;
            if (axis_ev->updated_axes & WLR_TABLET_TOOL_AXIS_TILT_Y) ttool->tilt_y = axis_ev->tilt_y;
            wlr_tablet_v2_tablet_tool_notify_tilt(ttool->tool_v2, ttool->tilt_x, ttool->tilt_y);
        }
        if (axis_ev->updated_axes & WLR_TABLET_TOOL_AXIS_ROTATION) {
            wlr_tablet_v2_tablet_tool_notify_rotation(ttool->tool_v2, axis_ev->rotation);
        }
        if (axis_ev->updated_axes & WLR_TABLET_TOOL_AXIS_SLIDER) {
            wlr_tablet_v2_tablet_tool_notify_slider(ttool->tool_v2, axis_ev->slider);
        }
        if (axis_ev->updated_axes & WLR_TABLET_TOOL_AXIS_WHEEL) {
            wlr_tablet_v2_tablet_tool_notify_wheel(ttool->tool_v2, axis_ev->wheel_delta, 0);
        }
    }
}

static void handle_cursor_tablet_tool_axis(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, cursor_tablet_tool_axis);
    struct wlr_tablet_tool_axis_event *ev = data;
    uint32_t t_ms = ev->time_msec ? ev->time_msec : dtwm_now_msec();
    dtwm_lock_notify_activity(server);

    DtwmTabletTool *ttool = ensure_tablet_tool(server, ev->tool);
    DtwmTablet *tab = ev->tablet ? ev->tablet->data : nullptr;

    uint32_t xy_mask = WLR_TABLET_TOOL_AXIS_X | WLR_TABLET_TOOL_AXIS_Y;
    if ((ev->updated_axes & xy_mask) == xy_mask) {
        wlr_cursor_warp_absolute(server->cursor, &ev->tablet->base, ev->x, ev->y);
    } else if (ev->updated_axes & xy_mask) {
        double lx = server->cursor->x, ly = server->cursor->y;
        double ax = 0.0, ay = 0.0;
        wlr_cursor_absolute_to_layout_coords(
            server->cursor, &ev->tablet->base, ev->x, ev->y, &ax, &ay
        );
        if (ev->updated_axes & WLR_TABLET_TOOL_AXIS_X) lx = ax;
        if (ev->updated_axes & WLR_TABLET_TOOL_AXIS_Y) ly = ay;
        wlr_cursor_warp_closest(server->cursor, &ev->tablet->base, lx, ly);
    } else if (ev->dx != 0.0 || ev->dy != 0.0) {
        wlr_cursor_move(server->cursor, &ev->tablet->base, ev->dx, ev->dy);
    }

    route_tablet_tool_position(server, tab, ttool, t_ms, ev);
}

static void handle_cursor_tablet_tool_proximity(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, cursor_tablet_tool_proximity);
    struct wlr_tablet_tool_proximity_event *ev = data;
    uint32_t t_ms = ev->time_msec ? ev->time_msec : dtwm_now_msec();
    dtwm_lock_notify_activity(server);

    DtwmTabletTool *ttool = ensure_tablet_tool(server, ev->tool);
    DtwmTablet *tab = ev->tablet ? ev->tablet->data : nullptr;
    if (!ttool || !ttool->tool_v2) return;

    if (ev->state == WLR_TABLET_TOOL_PROXIMITY_OUT) {
        if (ttool->fallback_btn_down) {
            ttool->fallback_btn_down = false;
            wlr_seat_pointer_notify_button(
                server->seat, t_ms, BTN_LEFT, WL_POINTER_BUTTON_STATE_RELEASED
            );
            wlr_seat_pointer_notify_frame(server->seat);
        }
        wlr_tablet_v2_tablet_tool_notify_proximity_out(ttool->tool_v2);
        return;
    }

    wlr_cursor_warp_absolute(server->cursor, &ev->tablet->base, ev->x, ev->y);
    route_tablet_tool_position(server, tab, ttool, t_ms, nullptr);
}

static void handle_cursor_tablet_tool_tip(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, cursor_tablet_tool_tip);
    struct wlr_tablet_tool_tip_event *ev = data;
    uint32_t t_ms = ev->time_msec ? ev->time_msec : dtwm_now_msec();
    dtwm_lock_notify_activity(server);
    server->super_tap_pending = false;

    DtwmTabletTool *ttool = ensure_tablet_tool(server, ev->tool);
    DtwmTablet *tab = ev->tablet ? ev->tablet->data : nullptr;
    if (!ttool || !ttool->tool_v2) return;

    wlr_cursor_warp_absolute(server->cursor, &ev->tablet->base, ev->x, ev->y);

    if (ev->state == WLR_TABLET_TOOL_TIP_UP) {
        if (server->pressed_btn_view) {
            DtwmView *pv = server->pressed_btn_view;
            DtwmFramePart pp = server->pressed_btn_part;
            server->pressed_btn_view = nullptr;
            server->pressed_btn_part = DTWM_PART_NONE;
            bool still_over = false;
            if (pv->mapped) {
                DtwmFramePart cur = dtwm_frame_hit_test(
                    pv, (int)(server->cursor->x - pv->x), (int)(server->cursor->y - pv->y)
                );
                still_over = (cur == pp);
            }
            set_view_pressed_part(pv, DTWM_PART_NONE);
            if (still_over && pv->mapped) {
                if (pp == DTWM_PART_BTN_MINIMIZE) {
                    view_set_minimized(pv, true);
                } else if (pp == DTWM_PART_BTN_MAXIMIZE) {
                    view_set_maximized(pv, !pv->maximized);
                }
            }
            return;
        }
        if (finish_interactive_grab(server)) {
            return;
        }
        if (ttool->tool_v2->is_down) {
            wlr_tablet_v2_tablet_tool_notify_up(ttool->tool_v2);
            return;
        }
        if (ttool->fallback_btn_down) {
            ttool->fallback_btn_down = false;
            wlr_seat_pointer_notify_button(
                server->seat, t_ms, BTN_LEFT, WL_POINTER_BUTTON_STATE_RELEASED
            );
            wlr_seat_pointer_notify_frame(server->seat);
        }
        return;
    }

    /* Tip down */
    if (server->switcher_visible) {
        hide_task_switcher(server, true);
        return;
    }
    if (server->overview_visible) {
        int cx = (int)lround(server->cursor->x);
        int cy = (int)lround(server->cursor->y);
        uint32_t nws = server->num_workspaces > 0 ? server->num_workspaces : 1u;
        if (nws > DTWM_MAX_WORKSPACES) nws = DTWM_MAX_WORKSPACES;
        for (uint32_t wi = 0; wi < nws; ++wi) {
            struct wlr_box wb = server->overview_ws_boxes[wi];
            if (cx >= wb.x && cx < wb.x + wb.width &&
                cy >= wb.y && cy < wb.y + wb.height) {
                if (wi != server->current_workspace) {
                    dtwm_switch_workspace(server, wi);
                }
                return;
            }
        }
        for (int i = 0; i < server->overview_count; ++i) {
            struct wlr_box cb = server->overview_card_boxes[i];
            if (cx >= cb.x && cx < cb.x + cb.width &&
                cy >= cb.y && cy < cb.y + cb.height) {
                DtwmView *picked = server->overview_views[i];
                dtwm_overview_set_visible(server, false);
                if (picked && picked->mapped) {
                    if (picked->minimized) {
                        view_set_minimized(picked, false);
                    }
                    focus_view(server, picked, view_wlr_surface(picked));
                }
                return;
            }
        }
        dtwm_overview_set_visible(server, false);
        return;
    }
    if (server->menu_visible) {
        int idx = menu_item_at(server, server->cursor->x, server->cursor->y);
        if (idx >= 0) {
            execute_menu_action(server, idx);
        } else {
            close_window_menu(server);
        }
        return;
    }

    double sx = 0.0, sy = 0.0;
    struct wlr_surface *surface = nullptr;
    DtwmFramePart part = DTWM_PART_NONE;
    DtwmView *view = desktop_view_at(server, server->cursor->x, server->cursor->y, &surface, &sx, &sy, &part);

    if (view && !(view->kind == DTWM_VIEW_XWAYLAND && view->xwayland_surface &&
                  view->xwayland_surface->override_redirect)) {
        bool is_popup = surface_is_open_xdg_popup(server, surface);
        if (part != DTWM_PART_CLIENT) {
            dismiss_open_client_popups(server, t_ms);
        } else if (view->kind == DTWM_VIEW_XDG) {
            const struct wl_client *keep_cli =
                (surface && surface->resource) ? wl_resource_get_client(surface->resource) : nullptr;
            dismiss_open_client_popups_except_client(server, t_ms, keep_cli);
        }
        if (part == DTWM_PART_CLIENT && server->input_escaped_view == view) {
            server->input_escaped_view = nullptr;
        }
        if (!is_popup) {
            focus_view_ex(
                server,
                view,
                surface,
                (part == DTWM_PART_CLIENT) ? server->focus_auto_raise : true
            );
        }
        if (part != DTWM_PART_CLIENT) {
            if (ttool->tool_v2->focused_surface) {
                wlr_tablet_v2_tablet_tool_notify_proximity_out(ttool->tool_v2);
            }
            (void)handle_cde_frame_press(server, view, part, t_ms);
            return;
        }
    } else if (!view && !surface && !server->session_locked) {
        dismiss_open_client_popups(server, t_ms);
        clear_active_focus(server);
        return;
    }

    if (surface && part == DTWM_PART_CLIENT && tab && tab->tablet_v2 &&
        !server->session_locked && wlr_surface_accepts_tablet_v2(surface, tab->tablet_v2)) {
        wlr_seat_pointer_notify_clear_focus(server->seat);
        wlr_tablet_v2_tablet_tool_notify_proximity_in(ttool->tool_v2, tab->tablet_v2, surface);
        wlr_tablet_v2_tablet_tool_notify_motion(ttool->tool_v2, sx, sy);
        wlr_tablet_v2_tablet_tool_notify_down(ttool->tool_v2);
        wlr_tablet_tool_v2_start_implicit_grab(ttool->tool_v2);
        return;
    }

    if (surface) {
        wlr_seat_pointer_notify_enter(server->seat, surface, sx, sy);
        wlr_seat_pointer_notify_motion(server->seat, t_ms, sx, sy);
        wlr_seat_pointer_notify_frame(server->seat);
        ttool->fallback_btn_down = true;
        wlr_seat_pointer_notify_button(
            server->seat, t_ms, BTN_LEFT, WL_POINTER_BUTTON_STATE_PRESSED
        );
        wlr_seat_pointer_notify_frame(server->seat);
    }
}

static void handle_cursor_tablet_tool_button(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, cursor_tablet_tool_button);
    struct wlr_tablet_tool_button_event *ev = data;
    uint32_t t_ms = ev->time_msec ? ev->time_msec : dtwm_now_msec();
    dtwm_lock_notify_activity(server);

    DtwmTabletTool *ttool = ensure_tablet_tool(server, ev->tool);
    if (!ttool || !ttool->tool_v2) return;

    if (ttool->tool_v2->focused_surface) {
        enum zwp_tablet_pad_v2_button_state st =
            (ev->state == WLR_BUTTON_PRESSED)
                ? ZWP_TABLET_PAD_V2_BUTTON_STATE_PRESSED
                : ZWP_TABLET_PAD_V2_BUTTON_STATE_RELEASED;
        wlr_tablet_v2_tablet_tool_notify_button(ttool->tool_v2, ev->button, st);
        return;
    }

    uint32_t pbtn = BTN_RIGHT;
    if (ev->button == BTN_STYLUS) pbtn = BTN_RIGHT;
    else if (ev->button == BTN_STYLUS2) pbtn = BTN_MIDDLE;
    else pbtn = ev->button;
    wlr_seat_pointer_notify_button(
        server->seat,
        t_ms,
        pbtn,
        (ev->state == WLR_BUTTON_PRESSED) ? WL_POINTER_BUTTON_STATE_PRESSED
                                          : WL_POINTER_BUTTON_STATE_RELEASED
    );
    wlr_seat_pointer_notify_frame(server->seat);
}

/* --- Keyboard Input & CDE Shortcuts (Alt+Tab, Alt+F4, Alt+Space) --- */
static void handle_keyboard_modifiers(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmKeyboard *kb = wl_container_of(listener, kb, modifiers);
    dtwm_lock_notify_activity(kb->server);
    wlr_seat_set_keyboard(kb->server->seat, kb->wlr_keyboard);
    dtwm_a11y_notify_seat_modifiers(kb->server, kb->wlr_keyboard);

    if (!kb->server->session_locked && kb->server->switcher_visible) {
        uint32_t mods = dtwm_a11y_effective_modifiers(kb->server, kb->wlr_keyboard);
        if (!(mods & WLR_MODIFIER_ALT)) {
            hide_task_switcher(kb->server, true);
        }
    }
}

static void publish_osd_state(DtwmServer *server) {
    if (!server || !server->xcb_conn || server->xcb_root == XCB_WINDOW_NONE ||
        server->atom_osd_state == XCB_ATOM_NONE) {
        return;
    }
    char buf[256];
    int n = snprintf(
        buf, sizeof(buf),
        "visible=%d;kind=%s;level=%d;muted=%d;label=%s",
        server->osd_visible ? 1 : 0,
        server->osd_kind[0] ? server->osd_kind : "none",
        server->osd_level,
        server->osd_muted ? 1 : 0,
        server->osd_label
    );
    if (n > 0) {
        xcb_change_property(
            server->xcb_conn, XCB_PROP_MODE_REPLACE, server->xcb_root,
            server->atom_osd_state, XCB_ATOM_STRING, 8, (uint32_t)n, buf
        );
        xcb_flush(server->xcb_conn);
    }
}

static int handle_osd_timer(void *data) {
    DtwmServer *server = data;
    if (!server || !server->osd_buf) return 0;
    server->osd_visible = false;
    wlr_scene_node_set_enabled(&server->osd_buf->node, false);
    wlr_scene_buffer_set_buffer(server->osd_buf, nullptr);
    publish_osd_state(server);
    return 0;
}

static void show_hardware_osd(
    DtwmServer *server, const char *kind, int level, bool muted, const char *label
) {
    if (!server || !server->osd_buf) return;
    snprintf(server->osd_kind, sizeof(server->osd_kind), "%s", kind ? kind : "volume");
    server->osd_level = level;
    server->osd_muted = muted;
    snprintf(server->osd_label, sizeof(server->osd_label), "%s", label ? label : "");

    int odpi = dtwm_output_dpi_at(
        server,
        server->cursor ? server->cursor->x : 0.0,
        server->cursor ? server->cursor->y : 0.0
    );
    DtwmMetrics om = dtwm_metrics_for_dpi(odpi);
    int ow = 0, oh = 0;
    struct wlr_buffer *buf = dtwm_render_osd_gauge(
        &server->palette, server->osd_kind, level, muted, server->osd_label, odpi, &ow, &oh
    );
    if (!buf) return;

    struct wlr_box usable = {0, 0, 1280, 900};
    dtwm_get_usable_output_box(server, server->cursor->x, server->cursor->y, &usable);
    int ox = usable.x + (usable.width - ow) / 2;
    int oy = usable.y + usable.height - oh - (int)lround(44.0 * om.scale);
    if (oy < usable.y + (int)lround(24.0 * om.scale)) {
        oy = usable.y + (int)lround(24.0 * om.scale);
    }

    wlr_scene_buffer_set_buffer(server->osd_buf, buf);
    wlr_buffer_drop(buf);
    wlr_scene_node_set_position(&server->osd_buf->node, ox, oy);
    wlr_scene_node_set_enabled(&server->osd_buf->node, true);
    server->osd_visible = true;
    publish_osd_state(server);

    if (server->osd_timer) {
        wl_event_source_timer_update(server->osd_timer, 1600);
    }
}

static void invoke_media_ctl_and_osd(DtwmServer *server, const char *action) {
    if (!server || server->greeter_mode) return;
    int pfd[2];
    if (pipe(pfd) != 0) return;
    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return;
    }
    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) {
            dup2(dn, STDIN_FILENO);
            dup2(dn, STDERR_FILENO);
            if (dn > 2) close(dn);
        }
        close(pfd[1]);
        if (server->exe_dir[0]) {
            char local_bin[1152];
            snprintf(local_bin, sizeof(local_bin), "%s/dtwm-media-ctl", server->exe_dir);
            execl(local_bin, "dtwm-media-ctl", action, (char *)nullptr);
        }
        execlp("dtwm-media-ctl", "dtwm-media-ctl", action, (char *)nullptr);
        execl(CDE_INSTALLATION_TOP "/bin/dtwm-media-ctl", "dtwm-media-ctl", action, (char *)nullptr);
        _exit(127);
    }
    close(pfd[1]);
    char line[256] = {0};
    size_t used = 0;
    while (used + 1 < sizeof(line)) {
        ssize_t r = read(pfd[0], line + used, sizeof(line) - 1 - used);
        if (r > 0) used += (size_t)r;
        else if (r == -1 && errno == EINTR) continue;
        else break;
    }
    close(pfd[0]);
    int st = 0;
    (void)waitpid(pid, &st, 0);

    char *nl = strpbrk(line, "\r\n");
    if (nl) *nl = '\0';
    if (strncmp(line, "OSD|", 4) == 0) {
        char *p = line + 4;
        char *save = nullptr;
        const char *kind = strtok_r(p, "|", &save);
        const char *lvl_s = strtok_r(nullptr, "|", &save);
        const char *mut_s = strtok_r(nullptr, "|", &save);
        const char *lbl = strtok_r(nullptr, "", &save);
        if (kind && lvl_s && mut_s) {
            show_hardware_osd(server, kind, atoi(lvl_s), atoi(mut_s) != 0, lbl ? lbl : "");
        }
    }
}

static void spawn_session_helper(
    DtwmServer *server, const char *prog, const char *arg1, const char *arg2
) {
    if (!server || server->session_locked || server->greeter_mode) return;
    const char *act_tok_str = nullptr;
    struct wlr_xdg_activation_token_v1 *act_tok = nullptr;
    if (server->xdg_activation) {
        act_tok = wlr_xdg_activation_token_v1_create(server->xdg_activation);
        if (act_tok) {
            act_tok_str = wlr_xdg_activation_token_v1_get_name(act_tok);
        }
    }
    pid_t pid = fork();
    if (pid == 0) {
        if (fork() == 0) {
            setsid();
            if (server->wayland_socket) setenv("WAYLAND_DISPLAY", server->wayland_socket, 1);
            if (server->xwayland && server->xwayland->display_name) {
                setenv("DISPLAY", server->xwayland->display_name, 1);
            }
            if (act_tok_str && act_tok_str[0]) {
                setenv("XDG_ACTIVATION_TOKEN", act_tok_str, 1);
            }
            if (arg1 && arg2) {
                execlp(prog, prog, arg1, arg2, (char *)nullptr);
                char dt_path[256];
                snprintf(dt_path, sizeof(dt_path), CDE_INSTALLATION_TOP "/bin/%s", prog);
                execl(dt_path, prog, arg1, arg2, (char *)nullptr);
            } else if (arg1) {
                execlp(prog, prog, arg1, (char *)nullptr);
                char dt_path[256];
                snprintf(dt_path, sizeof(dt_path), CDE_INSTALLATION_TOP "/bin/%s", prog);
                execl(dt_path, prog, arg1, (char *)nullptr);
            } else {
                execlp(prog, prog, (char *)nullptr);
                char dt_path[256];
                snprintf(dt_path, sizeof(dt_path), CDE_INSTALLATION_TOP "/bin/%s", prog);
                execl(dt_path, prog, (char *)nullptr);
                execl("/usr/bin/ck-grab", prog, (char *)nullptr);
            }
            _exit(127);
        }
        _exit(0);
    } else if (pid > 0) {
        int st = 0;
        (void)waitpid(pid, &st, 0);
    }
}

static void spawn_quick_launcher(DtwmServer *server) {
    if (!server || server->session_locked || server->greeter_mode) return;
    const char *act_tok_str = nullptr;
    if (server->xdg_activation) {
        struct wlr_xdg_activation_token_v1 *act_tok =
            wlr_xdg_activation_token_v1_create(server->xdg_activation);
        if (act_tok) {
            act_tok_str = wlr_xdg_activation_token_v1_get_name(act_tok);
        }
    }
    pid_t pid = fork();
    if (pid == 0) {
        if (fork() == 0) {
            setsid();
            if (server->wayland_socket) setenv("WAYLAND_DISPLAY", server->wayland_socket, 1);
            if (server->xwayland && server->xwayland->display_name) {
                setenv("DISPLAY", server->xwayland->display_name, 1);
            }
            if (act_tok_str && act_tok_str[0]) {
                setenv("XDG_ACTIVATION_TOKEN", act_tok_str, 1);
            }
            execlp("ck-launch", "ck-launch", "--toggle", (char *)nullptr);
            execl("/usr/dt/bin/ck-launch", "ck-launch", "--toggle", (char *)nullptr);
            execl("/usr/bin/ck-launch", "ck-launch", "--toggle", (char *)nullptr);
            _exit(127);
        }
        _exit(0);
    } else if (pid > 0) {
        int st = 0;
        (void)waitpid(pid, &st, 0);
    }
}

static bool handle_compositor_keybinding(DtwmServer *server, uint32_t mods, xkb_keysym_t sym) {
    if (dtwm_a11y_handle_shortcut(server, mods, sym)) {
        return true;
    }
    /* Hardware Multimedia, Backlight, Screenshot & Lock Keys (WP-13) */
    switch (sym) {
    case XKB_KEY_XF86AudioRaiseVolume:
        invoke_media_ctl_and_osd(server, "vol-up");
        return true;
    case XKB_KEY_XF86AudioLowerVolume:
        invoke_media_ctl_and_osd(server, "vol-down");
        return true;
    case XKB_KEY_XF86AudioMute:
        invoke_media_ctl_and_osd(server, "vol-mute");
        return true;
    case XKB_KEY_XF86AudioMicMute:
        invoke_media_ctl_and_osd(server, "mic-mute");
        return true;
    case XKB_KEY_XF86MonBrightnessUp:
        invoke_media_ctl_and_osd(server, "bright-up");
        return true;
    case XKB_KEY_XF86MonBrightnessDown:
        invoke_media_ctl_and_osd(server, "bright-down");
        return true;
    case XKB_KEY_XF86KbdBrightnessUp:
        invoke_media_ctl_and_osd(server, "kbd-bright-up");
        return true;
    case XKB_KEY_XF86KbdBrightnessDown:
        invoke_media_ctl_and_osd(server, "kbd-bright-down");
        return true;
    case XKB_KEY_XF86AudioPlay:
        invoke_media_ctl_and_osd(server, "media-play");
        return true;
    case XKB_KEY_XF86AudioPause:
        invoke_media_ctl_and_osd(server, "media-pause");
        return true;
    case XKB_KEY_XF86AudioNext:
        invoke_media_ctl_and_osd(server, "media-next");
        return true;
    case XKB_KEY_XF86AudioPrev:
        invoke_media_ctl_and_osd(server, "media-prev");
        return true;
    case XKB_KEY_XF86AudioStop:
        invoke_media_ctl_and_osd(server, "media-stop");
        return true;
    case XKB_KEY_Print:
    case XKB_KEY_Sys_Req:
        if (mods & WLR_MODIFIER_SHIFT) {
            spawn_session_helper(server, "ck-grab", "--region", "--clipboard");
        } else {
            spawn_session_helper(server, "ck-grab", nullptr, nullptr);
            show_hardware_osd(server, "screenshot", 100, false, "Screenshot: ck-grab");
        }
        return true;
    default:
        break;
    }

    if ((mods & WLR_MODIFIER_LOGO) && (sym == XKB_KEY_l || sym == XKB_KEY_L)) {
        show_hardware_osd(server, "lock", 100, false, "Session: Lock Screen");
        spawn_session_helper(server, "dtaction", "LockDisplay", nullptr);
        return true;
    }
    if (dtwm_power_display_handle_keybinding(server, mods, sym)) {
        return true;
    }

    if (((mods & WLR_MODIFIER_ALT) && sym == XKB_KEY_F2) ||
        ((mods & WLR_MODIFIER_LOGO) && sym == XKB_KEY_space)) {
        spawn_quick_launcher(server);
        return true;
    }
    if ((mods & WLR_MODIFIER_LOGO) &&
        (sym == XKB_KEY_Tab || sym == XKB_KEY_ISO_Left_Tab ||
         sym == XKB_KEY_w || sym == XKB_KEY_W)) {
        dtwm_overview_toggle(server);
        return true;
    }
    if (server->overview_visible) {
        if (sym == XKB_KEY_Escape) {
            dtwm_overview_set_visible(server, false);
            return true;
        }
        if ((sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter) &&
            server->overview_count > 0 &&
            server->overview_selected >= 0 &&
            server->overview_selected < server->overview_count) {
            DtwmView *picked = server->overview_views[server->overview_selected];
            dtwm_overview_set_visible(server, false);
            if (picked && picked->mapped) {
                if (picked->minimized) {
                    view_set_minimized(picked, false);
                }
                focus_view(server, picked, view_wlr_surface(picked));
            }
            return true;
        }
        if (server->overview_count > 0 &&
            (sym == XKB_KEY_Right || sym == XKB_KEY_Left ||
             sym == XKB_KEY_Down || sym == XKB_KEY_Up ||
             sym == XKB_KEY_Tab || sym == XKB_KEY_ISO_Left_Tab)) {
            int cols = (int)ceil(sqrt((double)server->overview_count));
            if (cols < 1) cols = 1;
            int prev = server->overview_selected;
            int next = prev;
            if (sym == XKB_KEY_Right || sym == XKB_KEY_Tab) {
                next = (prev + 1) % server->overview_count;
            } else if (sym == XKB_KEY_Left || sym == XKB_KEY_ISO_Left_Tab) {
                next = (prev - 1 + server->overview_count) % server->overview_count;
            } else if (sym == XKB_KEY_Down) {
                next = (prev + cols < server->overview_count) ? (prev + cols) : (server->overview_count - 1);
            } else if (sym == XKB_KEY_Up) {
                next = (prev - cols >= 0) ? (prev - cols) : 0;
            }
            if (next != prev) {
                server->overview_selected = next;
                if (prev >= 0 && prev < server->overview_count) {
                    render_overview_card_chrome(server, prev);
                }
                render_overview_card_chrome(server, next);
                publish_overview_state_ipc(server);
                schedule_all_outputs_frame(server);
            }
            return true;
        }
    }
    if ((mods & WLR_MODIFIER_CTRL) && (mods & WLR_MODIFIER_ALT)) {
        if (sym >= XKB_KEY_1 && sym <= XKB_KEY_8) {
            uint32_t ws = (uint32_t)(sym - XKB_KEY_1);
            if (ws < server->num_workspaces) {
                dtwm_switch_workspace(server, ws);
            }
            return true;
        }
        if (sym == XKB_KEY_Right && server->num_workspaces > 1) {
            dtwm_switch_workspace(server, (server->current_workspace + 1) % server->num_workspaces);
            return true;
        }
        if (sym == XKB_KEY_Left && server->num_workspaces > 1) {
            dtwm_switch_workspace(
                server, (server->current_workspace + server->num_workspaces - 1) % server->num_workspaces
            );
            return true;
        }
    }
    if ((mods & WLR_MODIFIER_ALT) && (sym == XKB_KEY_Tab || sym == XKB_KEY_ISO_Left_Tab)) {
        if (server->show_task_switcher) {
            show_or_cycle_task_switcher(server);
        } else {
            cycle_focus_without_osd(server);
        }
        return true;
    }
    if ((mods & WLR_MODIFIER_ALT) && sym == XKB_KEY_F4) {
        if (server->focused_view) {
            view_close(server->focused_view);
        }
        return true;
    }
    if ((mods & WLR_MODIFIER_ALT) && sym == XKB_KEY_space) {
        if (server->focused_view) {
            int l, t, r, b;
            dtwm_view_insets(server->focused_view, &l, &t, &r, &b);
            open_window_menu(
                server,
                server->focused_view,
                server->focused_view->x + l,
                server->focused_view->y + t
            );
        }
        return true;
    }
    if (sym == XKB_KEY_Escape) {
        if (server->cursor_mode != DTWM_CURSOR_PASSTHROUGH) {
            DtwmView *gv = server->grabbed_view;
            bool was_opaque = server->move_opaque || (gv && gv->is_panel);
            hide_wireframe_outline(server);
            update_snap_preview(server, DTWM_SNAP_NONE, nullptr);
            if (gv) {
                gv->active_resize_edges = 0;
                gv->resize_inflight = false;
                gv->has_queued_resize = false;
                if (gv->kind == DTWM_VIEW_XDG && gv->xdg_toplevel &&
                    gv->xdg_toplevel->base->initialized) {
                    wlr_xdg_toplevel_set_resizing(gv->xdg_toplevel, false);
                }
            }
            if (gv && was_opaque) {
                view_apply_geometry(
                    gv,
                    server->grab_orig_box.x,
                    server->grab_orig_box.y,
                    server->grab_orig_box.width,
                    server->grab_orig_box.height
                );
                if (server->cursor_mode == DTWM_CURSOR_RESIZE) {
                    for (int i = 0; i < server->split_peer_count; ++i) {
                        DtwmView *pv = server->split_peers[i];
                        if (pv && pv->mapped) {
                            struct wlr_box pob = server->split_peer_orig_boxes[i];
                            pv->resize_inflight = false;
                            pv->has_queued_resize = false;
                            pv->active_resize_edges = 0;
                            view_apply_geometry(pv, pob.x, pob.y, pob.width, pob.height);
                        }
                    }
                }
            }
            finish_split_resize_peers(server);
            server->cursor_mode = DTWM_CURSOR_PASSTHROUGH;
            server->grabbed_view = nullptr;
            return true;
        }
        if (server->menu_visible) {
            close_window_menu(server);
            return true;
        }
        if (server->switcher_visible) {
            hide_task_switcher(server, false);
            return true;
        }
    }
    if (server->menu_visible) {
        int max_items = server->menu_is_root ? DTWM_ROOT_MENU_ITEM_COUNT : DTWM_MENU_ITEM_COUNT;
        if (sym == XKB_KEY_Down) {
            server->menu_hover_idx = (server->menu_hover_idx + 1) % max_items;
            update_window_menu_buffer(server);
            return true;
        }
        if (sym == XKB_KEY_Up) {
            server->menu_hover_idx =
                (server->menu_hover_idx <= 0) ? (max_items - 1) : (server->menu_hover_idx - 1);
            update_window_menu_buffer(server);
            return true;
        }
        if ((sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter) && server->menu_hover_idx >= 0) {
            execute_menu_action(server, server->menu_hover_idx);
            return true;
        }
    }
    if (sym == XKB_KEY_Return && server->switcher_visible) {
        hide_task_switcher(server, true);
        return true;
    }
    return false;
}

static void publish_portal_shortcut_event(
    DtwmServer *server,
    const char *kind,
    const char *session_key,
    const char *shortcut_id,
    uint32_t t_ms
) {
    if (!server || !kind || !session_key || !shortcut_id) return;
    server->portal_shortcut_seq++;
    char buf[320];
    int n = snprintf(
        buf, sizeof(buf), "%s %s %s %u %u",
        kind, session_key, shortcut_id, server->portal_shortcut_seq, t_ms
    );
    if (n <= 0) return;
    dtwm_native_ipc_publish_prop(server, "_DT_PORTAL_SHORTCUT_EVENT", buf, (size_t)n);
    if (server->xcb_conn && server->xcb_root != XCB_WINDOW_NONE) {
        xcb_intern_atom_cookie_t ck = xcb_intern_atom(
            server->xcb_conn, 0, strlen("_DT_PORTAL_SHORTCUT_EVENT"), "_DT_PORTAL_SHORTCUT_EVENT"
        );
        xcb_intern_atom_reply_t *rep = xcb_intern_atom_reply(server->xcb_conn, ck, nullptr);
        if (rep && rep->atom != XCB_ATOM_NONE) {
            xcb_change_property(
                server->xcb_conn, XCB_PROP_MODE_REPLACE, server->xcb_root,
                rep->atom, XCB_ATOM_STRING, 8, (uint32_t)n, buf
            );
            xcb_flush(server->xcb_conn);
        }
        free(rep);
    }
}

static void publish_portal_barrier_hit(
    DtwmServer *server,
    uint32_t barrier_id,
    double cx,
    double cy
) {
    if (!server || barrier_id == 0u) return;
    server->portal_barrier_seq++;
    char buf[160];
    int n = snprintf(buf, sizeof(buf), "%u %.1f %.1f %u",
                     barrier_id, cx, cy, server->portal_barrier_seq);
    if (n <= 0) return;
    dtwm_native_ipc_publish_prop(server, "_DT_PORTAL_BARRIER_HIT", buf, (size_t)n);
    if (server->xcb_conn && server->xcb_root != XCB_WINDOW_NONE) {
        xcb_intern_atom_cookie_t ck = xcb_intern_atom(
            server->xcb_conn, 0, strlen("_DT_PORTAL_BARRIER_HIT"), "_DT_PORTAL_BARRIER_HIT"
        );
        xcb_intern_atom_reply_t *rep = xcb_intern_atom_reply(server->xcb_conn, ck, nullptr);
        if (rep && rep->atom != XCB_ATOM_NONE) {
            xcb_change_property(
                server->xcb_conn, XCB_PROP_MODE_REPLACE, server->xcb_root,
                rep->atom, XCB_ATOM_STRING, 8, (uint32_t)n, buf
            );
            xcb_flush(server->xcb_conn);
        }
        free(rep);
    }
}

static void check_portal_pointer_barriers(
    DtwmServer *server,
    double old_x,
    double old_y,
    double raw_new_x,
    double raw_new_y
) {
    if (!server || server->session_locked) return;
    for (size_t i = 0; i < 64; ++i) {
        if (!server->portal_barriers[i].in_use ||
            !server->portal_barriers[i].enabled ||
            server->portal_barriers[i].active) {
            continue;
        }
        int32_t x1 = server->portal_barriers[i].x1;
        int32_t y1 = server->portal_barriers[i].y1;
        int32_t x2 = server->portal_barriers[i].x2;
        int32_t y2 = server->portal_barriers[i].y2;
        bool hit = false;
        double hit_x = raw_new_x;
        double hit_y = raw_new_y;

        if (x1 == x2 && y1 != y2) {
            double bx = (double)x1;
            double ymin = (double)(y1 < y2 ? y1 : y2);
            double ymax = (double)(y1 > y2 ? y1 : y2);
            bool crossed =
                (old_x > bx && raw_new_x <= bx) ||
                (old_x < bx && raw_new_x >= bx) ||
                (old_x == bx && ((bx <= 0.0 && raw_new_x < bx) || (bx > 0.0 && raw_new_x > bx)));
            if (crossed) {
                hit_x = bx;
                if (raw_new_x != old_x) {
                    double t = (bx - old_x) / (raw_new_x - old_x);
                    if (t < 0.0) t = 0.0;
                    if (t > 1.0) t = 1.0;
                    hit_y = old_y + t * (raw_new_y - old_y);
                }
                if (hit_y >= ymin && hit_y <= ymax) {
                    hit = true;
                }
            }
        } else if (y1 == y2 && x1 != x2) {
            double by = (double)y1;
            double xmin = (double)(x1 < x2 ? x1 : x2);
            double xmax = (double)(x1 > x2 ? x1 : x2);
            bool crossed =
                (old_y > by && raw_new_y <= by) ||
                (old_y < by && raw_new_y >= by) ||
                (old_y == by && ((by <= 0.0 && raw_new_y < by) || (by > 0.0 && raw_new_y > by)));
            if (crossed) {
                hit_y = by;
                if (raw_new_y != old_y) {
                    double t = (by - old_y) / (raw_new_y - old_y);
                    if (t < 0.0) t = 0.0;
                    if (t > 1.0) t = 1.0;
                    hit_x = old_x + t * (raw_new_x - old_x);
                }
                if (hit_x >= xmin && hit_x <= xmax) {
                    hit = true;
                }
            }
        }

        if (hit) {
            char skey[96];
            snprintf(skey, sizeof(skey), "%s", server->portal_barriers[i].session_key);
            uint32_t bid = server->portal_barriers[i].barrier_id;
            for (size_t j = 0; j < 64; ++j) {
                if (server->portal_barriers[j].in_use &&
                    strcmp(server->portal_barriers[j].session_key, skey) == 0) {
                    server->portal_barriers[j].active = true;
                }
            }
            publish_portal_barrier_hit(server, bid, hit_x, hit_y);
            return;
        }
    }
}

static bool parse_portal_shortcut_trigger(
    const char *spec, uint32_t *out_mods, xkb_keysym_t *out_sym
) {
    if (!spec || !spec[0] || !out_mods || !out_sym) return false;
    uint32_t mods = 0;
    const char *p = spec;
    char key_tok[64] = {0};

    while (*p) {
        while (*p && (isspace((unsigned char)*p) || *p == '+')) p++;
        if (!*p) break;
        if (*p == '<') {
            const char *end = strchr(p + 1, '>');
            if (!end) return false;
            size_t len = (size_t)(end - (p + 1));
            if (len == 7 && strncasecmp(p + 1, "Control", 7) == 0) mods |= WLR_MODIFIER_CTRL;
            else if (len == 4 && strncasecmp(p + 1, "Ctrl", 4) == 0) mods |= WLR_MODIFIER_CTRL;
            else if (len == 3 && strncasecmp(p + 1, "Alt", 3) == 0) mods |= WLR_MODIFIER_ALT;
            else if (len == 5 && strncasecmp(p + 1, "Shift", 5) == 0) mods |= WLR_MODIFIER_SHIFT;
            else if ((len == 5 && strncasecmp(p + 1, "Super", 5) == 0) ||
                     (len == 4 && strncasecmp(p + 1, "Logo", 4) == 0) ||
                     (len == 4 && strncasecmp(p + 1, "Meta", 4) == 0)) mods |= WLR_MODIFIER_LOGO;
            p = end + 1;
            continue;
        }
        const char *plus = strchr(p, '+');
        if (plus) {
            size_t len = (size_t)(plus - p);
            while (len > 0 && isspace((unsigned char)p[len - 1])) len--;
            if ((len == 4 && strncasecmp(p, "CTRL", 4) == 0) ||
                (len == 7 && strncasecmp(p, "CONTROL", 7) == 0)) {
                mods |= WLR_MODIFIER_CTRL;
                p = plus + 1;
                continue;
            }
            if (len == 3 && strncasecmp(p, "ALT", 3) == 0) {
                mods |= WLR_MODIFIER_ALT;
                p = plus + 1;
                continue;
            }
            if (len == 5 && strncasecmp(p, "SHIFT", 5) == 0) {
                mods |= WLR_MODIFIER_SHIFT;
                p = plus + 1;
                continue;
            }
            if ((len == 5 && strncasecmp(p, "SUPER", 5) == 0) ||
                (len == 4 && strncasecmp(p, "LOGO", 4) == 0)) {
                mods |= WLR_MODIFIER_LOGO;
                p = plus + 1;
                continue;
            }
        }
        size_t ki = 0;
        while (*p && !isspace((unsigned char)*p) && ki + 1 < sizeof(key_tok)) {
            key_tok[ki++] = *p++;
        }
        key_tok[ki] = '\0';
    }
    if (!key_tok[0]) return false;
    xkb_keysym_t sym = xkb_keysym_from_name(key_tok, XKB_KEYSYM_CASE_INSENSITIVE);
    if (sym == XKB_KEY_NoSymbol) return false;
    *out_mods = xkb_keysym_to_lower(sym) != sym ? mods : mods;
    *out_sym = xkb_keysym_to_lower(sym);
    return true;
}

bool dtwm_portal_handle_wm_request(DtwmServer *server, const char *cmd) {
    if (!server || !cmd) return false;
    if (strncmp(cmd, "f.set_idle_inhibit", 18) == 0 && isspace((unsigned char)cmd[18])) {
        int v = 0;
        if (sscanf(cmd + 19, "%d", &v) == 1) {
            server->portal_idle_inhibited = (v != 0);
        }
        return true;
    }
    if (strncmp(cmd, "f.unregister_portal_session", 27) == 0 && isspace((unsigned char)cmd[27])) {
        char skey[96] = {0};
        if (sscanf(cmd + 28, "%95s", skey) == 1) {
            for (size_t i = 0; i < 64; ++i) {
                if (server->portal_shortcuts[i].in_use &&
                    strcmp(server->portal_shortcuts[i].session_key, skey) == 0) {
                    memset(&server->portal_shortcuts[i], 0, sizeof(server->portal_shortcuts[i]));
                }
                if (server->portal_barriers[i].in_use &&
                    strcmp(server->portal_barriers[i].session_key, skey) == 0) {
                    memset(&server->portal_barriers[i], 0, sizeof(server->portal_barriers[i]));
                }
            }
        }
        return true;
    }
    if (strncmp(cmd, "f.clear_portal_barriers", 23) == 0 && isspace((unsigned char)cmd[23])) {
        char skey[96] = {0};
        if (sscanf(cmd + 24, "%95s", skey) == 1) {
            for (size_t i = 0; i < 64; ++i) {
                if (server->portal_barriers[i].in_use &&
                    strcmp(server->portal_barriers[i].session_key, skey) == 0) {
                    memset(&server->portal_barriers[i], 0, sizeof(server->portal_barriers[i]));
                }
            }
        }
        return true;
    }
    if (strncmp(cmd, "f.register_portal_barrier", 25) == 0 && isspace((unsigned char)cmd[25])) {
        char skey[96] = {0};
        unsigned int bid = 0u;
        int x1 = 0, y1 = 0, x2 = 0, y2 = 0;
        if (sscanf(cmd + 26, "%95s %u %d %d %d %d", skey, &bid, &x1, &y1, &x2, &y2) == 6 &&
            bid > 0u) {
            int slot = -1;
            for (int i = 0; i < 64; ++i) {
                if (server->portal_barriers[i].in_use &&
                    strcmp(server->portal_barriers[i].session_key, skey) == 0 &&
                    server->portal_barriers[i].barrier_id == bid) {
                    slot = i;
                    break;
                }
                if (!server->portal_barriers[i].in_use && slot < 0) {
                    slot = i;
                }
            }
            if (slot >= 0) {
                server->portal_barriers[slot].in_use = true;
                server->portal_barriers[slot].enabled = false;
                server->portal_barriers[slot].active = false;
                snprintf(server->portal_barriers[slot].session_key,
                         sizeof(server->portal_barriers[slot].session_key), "%s", skey);
                server->portal_barriers[slot].barrier_id = (uint32_t)bid;
                server->portal_barriers[slot].x1 = (int32_t)x1;
                server->portal_barriers[slot].y1 = (int32_t)y1;
                server->portal_barriers[slot].x2 = (int32_t)x2;
                server->portal_barriers[slot].y2 = (int32_t)y2;
            }
        }
        return true;
    }
    if (strncmp(cmd, "f.enable_portal_barriers", 24) == 0 && isspace((unsigned char)cmd[24])) {
        char skey[96] = {0};
        int en = 0;
        if (sscanf(cmd + 25, "%95s %d", skey, &en) == 2) {
            for (size_t i = 0; i < 64; ++i) {
                if (server->portal_barriers[i].in_use &&
                    strcmp(server->portal_barriers[i].session_key, skey) == 0) {
                    server->portal_barriers[i].enabled = (en != 0);
                    server->portal_barriers[i].active = false;
                }
            }
        }
        return true;
    }
    if (strncmp(cmd, "f.release_portal_barriers", 25) == 0 && isspace((unsigned char)cmd[25])) {
        char skey[96] = {0};
        if (sscanf(cmd + 26, "%95s", skey) == 1) {
            for (size_t i = 0; i < 64; ++i) {
                if (server->portal_barriers[i].in_use &&
                    strcmp(server->portal_barriers[i].session_key, skey) == 0) {
                    server->portal_barriers[i].active = false;
                }
            }
        }
        return true;
    }
    if (strncmp(cmd, "f.register_portal_shortcut", 26) == 0 && isspace((unsigned char)cmd[26])) {
        char skey[96] = {0}, sid[96] = {0}, trig[128] = {0};
        if (sscanf(cmd + 27, "%95s %95s %127[^\r\n]", skey, sid, trig) == 3) {
            uint32_t mods = 0;
            xkb_keysym_t sym = XKB_KEY_NoSymbol;
            if (parse_portal_shortcut_trigger(trig, &mods, &sym)) {
                int slot = -1;
                for (int i = 0; i < 64; ++i) {
                    if (server->portal_shortcuts[i].in_use &&
                        strcmp(server->portal_shortcuts[i].session_key, skey) == 0 &&
                        strcmp(server->portal_shortcuts[i].shortcut_id, sid) == 0) {
                        slot = i;
                        break;
                    }
                    if (!server->portal_shortcuts[i].in_use && slot < 0) {
                        slot = i;
                    }
                }
                if (slot >= 0) {
                    server->portal_shortcuts[slot].in_use = true;
                    snprintf(server->portal_shortcuts[slot].session_key,
                             sizeof(server->portal_shortcuts[slot].session_key), "%s", skey);
                    snprintf(server->portal_shortcuts[slot].shortcut_id,
                             sizeof(server->portal_shortcuts[slot].shortcut_id), "%s", sid);
                    server->portal_shortcuts[slot].mods = mods;
                    server->portal_shortcuts[slot].keysym = sym;
                    server->portal_shortcuts[slot].pressed = false;
                }
            }
        }
        return true;
    }
    return false;
}

bool dtwm_server_dispatch_keybinding(DtwmServer *server, uint32_t mods, xkb_keysym_t sym) {
    return handle_compositor_keybinding(server, mods, sym);
}

static void handle_keyboard_key(struct wl_listener *listener, void *data) {
    DtwmKeyboard *kb = wl_container_of(listener, kb, key);
    DtwmServer *server = kb->server;
    struct wlr_keyboard_key_event *ev = data;
    uint32_t t_ms = ev->time_msec ? ev->time_msec : dtwm_now_msec();
    dtwm_lock_notify_activity(server);

    if (server->session_locked || server->greeter_mode) {
        wlr_seat_set_keyboard(server->seat, kb->wlr_keyboard);
        wlr_seat_keyboard_notify_key(server->seat, t_ms, ev->keycode, ev->state);
        return;
    }

    if (dtwm_a11y_filter_key(server, kb->wlr_keyboard, ev, t_ms)) {
        return;
    }

    uint32_t keycode = ev->keycode + 8;
    const xkb_keysym_t *syms = nullptr;
    int nsyms = xkb_state_key_get_syms(kb->wlr_keyboard->xkb_state, keycode, &syms);

    bool handled = false;
    uint32_t mods = wlr_keyboard_get_modifiers(kb->wlr_keyboard);
    bool is_super_sym = false;
    bool is_ctrl_or_alt_sym = false;
    bool is_escape_sym = false;
    uint32_t eff_mods = mods;
    for (int i = 0; i < nsyms; ++i) {
        xkb_keysym_t s = syms[i];
        if (s == XKB_KEY_Super_L || s == XKB_KEY_Super_R) {
            is_super_sym = true;
        }
        if (s == XKB_KEY_Control_L || s == XKB_KEY_Control_R) {
            is_ctrl_or_alt_sym = true;
            if (ev->state == WL_KEYBOARD_KEY_STATE_PRESSED) {
                eff_mods |= WLR_MODIFIER_CTRL;
            }
        } else if (s == XKB_KEY_Alt_L || s == XKB_KEY_Alt_R ||
                   s == XKB_KEY_Meta_L || s == XKB_KEY_Meta_R) {
            is_ctrl_or_alt_sym = true;
            if (ev->state == WL_KEYBOARD_KEY_STATE_PRESSED) {
                eff_mods |= WLR_MODIFIER_ALT;
            }
        }
        if (s == XKB_KEY_Escape) {
            is_escape_sym = true;
        }
    }

    bool capture_active =
        (server->active_pointer_constraint != nullptr) ||
        (server->active_shortcuts_inhibitor != nullptr &&
         server->active_shortcuts_inhibitor->active);
    if (capture_active) {
        uint32_t ca_mask = WLR_MODIFIER_CTRL | WLR_MODIFIER_ALT;
        if (ev->state == WL_KEYBOARD_KEY_STATE_PRESSED) {
            if ((eff_mods & ca_mask) == ca_mask && is_escape_sym) {
                release_input_capture_via_escape_hatch(server);
                return;
            }
            if (is_ctrl_or_alt_sym && (eff_mods & ca_mask) == ca_mask &&
                (eff_mods & ~(uint32_t)ca_mask) == 0) {
                server->ctrl_alt_chord_pending = true;
            } else if (!is_ctrl_or_alt_sym) {
                server->ctrl_alt_chord_pending = false;
            }
        } else if (ev->state == WL_KEYBOARD_KEY_STATE_RELEASED) {
            if (is_ctrl_or_alt_sym && server->ctrl_alt_chord_pending) {
                wlr_seat_set_keyboard(server->seat, kb->wlr_keyboard);
                if (!dtwm_ime_forward_key(server, kb->wlr_keyboard, ev)) {
                    wlr_seat_keyboard_notify_key(server->seat, t_ms, ev->keycode, ev->state);
                }
                release_input_capture_via_escape_hatch(server);
                return;
            }
        }
    } else {
        server->ctrl_alt_chord_pending = false;
    }

    bool shortcuts_inhibited =
        (server->active_shortcuts_inhibitor != nullptr &&
         server->active_shortcuts_inhibitor->active);

    if (!shortcuts_inhibited) {
        if (ev->state == WL_KEYBOARD_KEY_STATE_PRESSED) {
            if (is_super_sym) {
                if ((mods & ~(uint32_t)WLR_MODIFIER_LOGO) == 0) {
                    server->super_tap_pending = true;
                    server->super_tap_press_ms = t_ms;
                } else {
                    server->super_tap_pending = false;
                }
            } else {
                server->super_tap_pending = false;
                for (int i = 0; i < nsyms; ++i) {
                    xkb_keysym_t low_sym = xkb_keysym_to_lower(syms[i]);
                    uint32_t clean_mods =
                        mods & (WLR_MODIFIER_SHIFT | WLR_MODIFIER_CTRL | WLR_MODIFIER_ALT | WLR_MODIFIER_LOGO);
                    for (size_t pi = 0; pi < 64; ++pi) {
                        if (server->portal_shortcuts[pi].in_use &&
                            server->portal_shortcuts[pi].mods == clean_mods &&
                            server->portal_shortcuts[pi].keysym == low_sym) {
                            server->portal_shortcuts[pi].pressed = true;
                            server->portal_shortcuts[pi].press_keycode = ev->keycode;
                            publish_portal_shortcut_event(
                                server, "ACTIVATED",
                                server->portal_shortcuts[pi].session_key,
                                server->portal_shortcuts[pi].shortcut_id,
                                t_ms
                            );
                            handled = true;
                            break;
                        }
                    }
                    if (handled) break;
                    if (handle_compositor_keybinding(server, mods, syms[i])) {
                        handled = true;
                        break;
                    }
                }
            }
        } else if (ev->state == WL_KEYBOARD_KEY_STATE_RELEASED) {
            for (size_t pi = 0; pi < 64; ++pi) {
                if (server->portal_shortcuts[pi].in_use &&
                    server->portal_shortcuts[pi].pressed &&
                    server->portal_shortcuts[pi].press_keycode == ev->keycode) {
                    server->portal_shortcuts[pi].pressed = false;
                    publish_portal_shortcut_event(
                        server, "DEACTIVATED",
                        server->portal_shortcuts[pi].session_key,
                        server->portal_shortcuts[pi].shortcut_id,
                        t_ms
                    );
                    handled = true;
                }
            }
            if (is_super_sym && server->super_tap_pending) {
                server->super_tap_pending = false;
                if ((uint32_t)(t_ms - server->super_tap_press_ms) <= 600u) {
                    const char *super_act = getenv("DTWM_SUPER_ACTION");
                    if (super_act && strcasecmp(super_act, "launcher") == 0) {
                        spawn_quick_launcher(server);
                    } else {
                        dtwm_overview_toggle(server);
                    }
                }
            }
        }
    } else {
        server->super_tap_pending = false;
    }
    if (!handled) {
        if (ev->state == WL_KEYBOARD_KEY_STATE_PRESSED && server->focused_view &&
            server->focused_view->mapped && !server->focused_view->is_panel &&
            !server->focused_view->is_subpanel && (mods & (WLR_MODIFIER_ALT | WLR_MODIFIER_LOGO)) == 0) {
            bool is_enter = false;
            bool is_typing = false;
            for (int i = 0; i < nsyms; ++i) {
                xkb_keysym_t s = syms[i];
                bool is_mod =
                    (s >= XKB_KEY_Shift_L && s <= XKB_KEY_Hyper_R) ||
                    (s >= XKB_KEY_ISO_Lock && s <= XKB_KEY_ISO_Last_Group_Lock) ||
                    s == XKB_KEY_Mode_switch || s == XKB_KEY_Num_Lock;
                if (s == XKB_KEY_Return || s == XKB_KEY_KP_Enter) {
                    is_enter = true;
                } else if (!is_mod && s != XKB_KEY_Escape && s != XKB_KEY_Tab) {
                    is_typing = true;
                }
            }
            if (is_enter) {
                server->last_typing_ms = 0;
                server->last_typing_view = nullptr;
            } else if (is_typing) {
                server->last_typing_ms = dtwm_now_msec();
                server->last_typing_view = server->focused_view;
            }
        }
        wlr_seat_set_keyboard(server->seat, kb->wlr_keyboard);
        if (!dtwm_ime_forward_key(server, kb->wlr_keyboard, ev)) {
            wlr_seat_keyboard_notify_key(server->seat, t_ms, ev->keycode, ev->state);
        }
    }
}

static void handle_keyboard_keymap(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmKeyboard *kb = wl_container_of(listener, kb, keymap);
    DtwmServer *server = kb->server;
    wlr_seat_set_keyboard(server->seat, kb->wlr_keyboard);
    dtwm_ime_set_keyboard(server, kb->wlr_keyboard);
    if (!server->session_locked && server->focused_view) {
        struct wlr_surface *fs = view_wlr_surface(server->focused_view);
        if (fs) {
            dtwm_a11y_notify_keyboard_enter(server, fs, kb->wlr_keyboard);
        }
    }
}

static void handle_keyboard_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmKeyboard *kb = wl_container_of(listener, kb, destroy);
    DtwmServer *server = kb->server;
    wl_list_remove(&kb->keymap.link);
    wl_list_remove(&kb->modifiers.link);
    wl_list_remove(&kb->key.link);
    wl_list_remove(&kb->destroy.link);
    wl_list_remove(&kb->link);
    free(kb);
    if (server && !wl_list_empty(&server->keyboards)) {
        DtwmKeyboard *fallback = wl_container_of(server->keyboards.next, fallback, link);
        if (fallback->wlr_keyboard && fallback->wlr_keyboard->keymap) {
            wlr_seat_set_keyboard(server->seat, fallback->wlr_keyboard);
            dtwm_ime_set_keyboard(server, fallback->wlr_keyboard);
            if (!server->session_locked && server->focused_view) {
                struct wlr_surface *fs = view_wlr_surface(server->focused_view);
                if (fs) {
                    dtwm_a11y_notify_keyboard_enter(server, fs, fallback->wlr_keyboard);
                }
            }
        }
    }
}

static void server_add_keyboard(DtwmServer *server, struct wlr_keyboard *wlr_kbd, bool is_virtual) {
    DtwmKeyboard *kb = calloc(1, sizeof(*kb));
    if (!kb) return;
    kb->server = server;
    kb->wlr_keyboard = wlr_kbd;
    if (!is_virtual) {
        dtwm_hw_apply_keyboard_defaults(server, wlr_kbd);
    }

    kb->keymap.notify = handle_keyboard_keymap;
    wl_signal_add(&wlr_kbd->events.keymap, &kb->keymap);
    kb->modifiers.notify = handle_keyboard_modifiers;
    wl_signal_add(&wlr_kbd->events.modifiers, &kb->modifiers);
    kb->key.notify = handle_keyboard_key;
    wl_signal_add(&wlr_kbd->events.key, &kb->key);
    kb->destroy.notify = handle_keyboard_destroy;
    wl_signal_add(&wlr_kbd->base.events.destroy, &kb->destroy);

    if (wlr_kbd->keymap) {
        wlr_seat_set_keyboard(server->seat, wlr_kbd);
        dtwm_ime_set_keyboard(server, wlr_kbd);
    }
    wl_list_insert(&server->keyboards, &kb->link);
    if (!server->session_locked && server->focused_view && wlr_kbd->keymap) {
        struct wlr_surface *fs = view_wlr_surface(server->focused_view);
        if (fs) {
            dtwm_a11y_notify_keyboard_enter(server, fs, wlr_kbd);
        }
    }
}

static void update_seat_capabilities(DtwmServer *server) {
    uint32_t caps = WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD;
    if (!wl_list_empty(&server->touches)) {
        caps |= WL_SEAT_CAPABILITY_TOUCH;
    }
    wlr_seat_set_capabilities(server->seat, caps);
}

static void handle_touch_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmTouch *tch = wl_container_of(listener, tch, destroy);
    DtwmServer *server = tch->server;
    wl_list_remove(&tch->destroy.link);
    wl_list_remove(&tch->link);
    free(tch);
    if (server && !server->shutting_down && server->seat) {
        update_seat_capabilities(server);
    }
}

static void server_add_touch(DtwmServer *server, struct wlr_touch *wlr_tch) {
    if (!server || !wlr_tch) return;
    DtwmTouch *tch = calloc(1, sizeof(*tch));
    if (!tch) return;
    tch->server = server;
    tch->wlr_touch = wlr_tch;
    tch->destroy.notify = handle_touch_destroy;
    wl_signal_add(&wlr_tch->base.events.destroy, &tch->destroy);
    wl_list_insert(&server->touches, &tch->link);
    if (wlr_tch->output_name && wlr_tch->output_name[0]) {
        DtwmOutput *out;
        wl_list_for_each(out, &server->outputs, link) {
            if (out->wlr_output && strcmp(out->wlr_output->name, wlr_tch->output_name) == 0) {
                wlr_cursor_map_input_to_output(server->cursor, &wlr_tch->base, out->wlr_output);
                break;
            }
        }
    }
}

static void handle_tablet_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmTablet *tab = wl_container_of(listener, tab, destroy);
    DtwmServer *server = tab->server;
    if (server) {
        DtwmTabletPad *pad;
        wl_list_for_each(pad, &server->tablet_pads, link) {
            if (pad->attached_tablet_v2 == tab->tablet_v2) {
                pad->attached_tablet_v2 = nullptr;
            }
        }
    }
    if (tab->wlr_tablet) {
        tab->wlr_tablet->data = nullptr;
    }
    wl_list_remove(&tab->destroy.link);
    wl_list_remove(&tab->link);
    free(tab);
}

static void server_add_tablet(DtwmServer *server, struct wlr_tablet *wlr_tab) {
    if (!server || !wlr_tab || !server->tablet_v2_mgr) return;
    DtwmTablet *tab = calloc(1, sizeof(*tab));
    if (!tab) return;
    tab->server = server;
    tab->wlr_tablet = wlr_tab;
    tab->tablet_v2 = wlr_tablet_create(server->tablet_v2_mgr, server->seat, &wlr_tab->base);
    wlr_tab->data = tab;
    tab->destroy.notify = handle_tablet_destroy;
    wl_signal_add(&wlr_tab->base.events.destroy, &tab->destroy);
    wl_list_insert(&server->tablets, &tab->link);
    sync_tablet_pads_for_focused_view(server);
}

static void handle_tablet_pad_surface_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmTabletPad *pad = wl_container_of(listener, pad, surface_destroy);
    wl_list_remove(&pad->surface_destroy.link);
    wl_list_init(&pad->surface_destroy.link);
    pad->current_surface = nullptr;
}

static void handle_tablet_pad_button(struct wl_listener *listener, void *data) {
    DtwmTabletPad *pad = wl_container_of(listener, pad, button);
    struct wlr_tablet_pad_button_event *ev = data;
    dtwm_lock_notify_activity(pad->server);
    if (!pad->pad_v2 || !pad->current_surface) return;
    wlr_tablet_v2_tablet_pad_notify_mode(pad->pad_v2, ev->group, ev->mode, ev->time_msec);
    wlr_tablet_v2_tablet_pad_notify_button(
        pad->pad_v2,
        ev->button,
        ev->time_msec,
        (ev->state == WLR_BUTTON_PRESSED)
            ? ZWP_TABLET_PAD_V2_BUTTON_STATE_PRESSED
            : ZWP_TABLET_PAD_V2_BUTTON_STATE_RELEASED
    );
}

static void handle_tablet_pad_ring(struct wl_listener *listener, void *data) {
    DtwmTabletPad *pad = wl_container_of(listener, pad, ring);
    struct wlr_tablet_pad_ring_event *ev = data;
    dtwm_lock_notify_activity(pad->server);
    if (!pad->pad_v2 || !pad->current_surface) return;
    wlr_tablet_v2_tablet_pad_notify_ring(
        pad->pad_v2,
        ev->ring,
        ev->position,
        ev->source == WLR_TABLET_PAD_RING_SOURCE_FINGER,
        ev->time_msec
    );
}

static void handle_tablet_pad_strip(struct wl_listener *listener, void *data) {
    DtwmTabletPad *pad = wl_container_of(listener, pad, strip);
    struct wlr_tablet_pad_strip_event *ev = data;
    dtwm_lock_notify_activity(pad->server);
    if (!pad->pad_v2 || !pad->current_surface) return;
    wlr_tablet_v2_tablet_pad_notify_strip(
        pad->pad_v2,
        ev->strip,
        ev->position,
        ev->source == WLR_TABLET_PAD_STRIP_SOURCE_FINGER,
        ev->time_msec
    );
}

static void handle_tablet_pad_attach(struct wl_listener *listener, void *data) {
    DtwmTabletPad *pad = wl_container_of(listener, pad, attach_tablet);
    struct wlr_tablet_tool *wlr_tool = data;
    if (!wlr_tool) return;
    DtwmTabletTool *ttool = ensure_tablet_tool(pad->server, wlr_tool);
    (void)ttool;
    if (!wl_list_empty(&pad->server->tablets)) {
        DtwmTablet *tab = wl_container_of(pad->server->tablets.next, tab, link);
        pad->attached_tablet_v2 = tab->tablet_v2;
    }
    sync_tablet_pads_for_focused_view(pad->server);
}

static void handle_tablet_pad_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmTabletPad *pad = wl_container_of(listener, pad, destroy);
    if (pad->current_surface) {
        wl_list_remove(&pad->surface_destroy.link);
        wl_list_init(&pad->surface_destroy.link);
        pad->current_surface = nullptr;
    }
    wl_list_remove(&pad->button.link);
    wl_list_remove(&pad->ring.link);
    wl_list_remove(&pad->strip.link);
    wl_list_remove(&pad->attach_tablet.link);
    wl_list_remove(&pad->destroy.link);
    wl_list_remove(&pad->link);
    free(pad);
}

static void server_add_tablet_pad(DtwmServer *server, struct wlr_tablet_pad *wlr_pad) {
    if (!server || !wlr_pad || !server->tablet_v2_mgr) return;
    DtwmTabletPad *pad = calloc(1, sizeof(*pad));
    if (!pad) return;
    pad->server = server;
    pad->wlr_pad = wlr_pad;
    pad->pad_v2 = wlr_tablet_pad_create(server->tablet_v2_mgr, server->seat, &wlr_pad->base);
    wl_list_init(&pad->surface_destroy.link);
    pad->surface_destroy.notify = handle_tablet_pad_surface_destroy;
    pad->button.notify = handle_tablet_pad_button;
    wl_signal_add(&wlr_pad->events.button, &pad->button);
    pad->ring.notify = handle_tablet_pad_ring;
    wl_signal_add(&wlr_pad->events.ring, &pad->ring);
    pad->strip.notify = handle_tablet_pad_strip;
    wl_signal_add(&wlr_pad->events.strip, &pad->strip);
    pad->attach_tablet.notify = handle_tablet_pad_attach;
    wl_signal_add(&wlr_pad->events.attach_tablet, &pad->attach_tablet);
    pad->destroy.notify = handle_tablet_pad_destroy;
    wl_signal_add(&wlr_pad->base.events.destroy, &pad->destroy);
    wl_list_insert(&server->tablet_pads, &pad->link);
    sync_tablet_pads_for_focused_view(server);
}

static void handle_pointer_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmPointer *ptr = wl_container_of(listener, ptr, destroy);
    DtwmServer *server = ptr->server;
    uint32_t lost_mask = ptr->held_mask;
    uint32_t held_since = ptr->held_since_ms;
    wl_list_remove(&ptr->destroy.link);
    wl_list_remove(&ptr->link);
    free(ptr);

    if (!server || server->shutting_down || lost_mask == 0 || !server->seat) {
        return;
    }
    uint32_t remaining = 0;
    DtwmPointer *other;
    wl_list_for_each(other, &server->pointers, link) {
        remaining |= other->held_mask;
    }
    uint32_t orphaned = lost_mask & ~remaining;
    if (orphaned == 0) {
        return;
    }
    uint32_t ts = dtwm_now_msec();
    if (held_since != 0 && (int32_t)(ts - held_since) < 600) {
        ts = held_since + 600u;
    }
    if (server->seat->pointer_state.focused_surface != nullptr) {
        wlr_seat_pointer_notify_motion(server->seat, ts, -200.0, -200.0);
        wlr_seat_pointer_notify_frame(server->seat);
    }
    for (unsigned int b = 0; b <= 16u; ++b) {
        if (orphaned & (1u << b)) {
            uint32_t btn = pointer_bit_to_button(b);
            dtwm_xdnd_on_button_state(server, btn, false);
            wlr_seat_pointer_notify_button(
                server->seat, ts + 1u, btn, WL_POINTER_BUTTON_STATE_RELEASED
            );
        }
    }
    wlr_seat_pointer_notify_frame(server->seat);
    if (server->pointer_buttons_down == 0 && server->seat->drag == nullptr) {
        dismiss_open_client_popups(server, ts + 2u);
        dtwm_recheck_cursor_focus(server);
    }
}

static void server_add_pointer(
    DtwmServer *server, struct wlr_pointer *wlr_ptr, bool is_virtual
) {
    if (!server || !wlr_ptr) return;
    DtwmPointer *ptr = calloc(1, sizeof(*ptr));
    if (!ptr) return;
    ptr->server = server;
    ptr->wlr_pointer = wlr_ptr;
    ptr->is_virtual = is_virtual;
    ptr->destroy.notify = handle_pointer_destroy;
    wl_signal_add(&wlr_ptr->base.events.destroy, &ptr->destroy);
    wl_list_insert(&server->pointers, &ptr->link);
}

static void handle_backend_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmServer *server = wl_container_of(listener, server, backend_destroy);
    server->shutting_down = true;
    wl_list_remove(&server->new_input.link);
    wl_list_init(&server->new_input.link);
    wl_list_remove(&server->new_output.link);
    wl_list_init(&server->new_output.link);
    wl_list_remove(&server->backend_destroy.link);
    wl_list_init(&server->backend_destroy.link);
    server->backend = nullptr;
    if (server->wl_display) {
        wl_display_terminate(server->wl_display);
    }
}

static void handle_new_input(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, new_input);
    struct wlr_input_device *dev = data;
    switch (dev->type) {
    case WLR_INPUT_DEVICE_KEYBOARD:
        server_add_keyboard(server, wlr_keyboard_from_input_device(dev), false);
        break;
    case WLR_INPUT_DEVICE_POINTER:
        wlr_cursor_attach_input_device(server->cursor, dev);
        server_add_pointer(server, wlr_pointer_from_input_device(dev), false);
        dtwm_hw_apply_input_device(server, dev);
        break;
    case WLR_INPUT_DEVICE_TOUCH:
        wlr_cursor_attach_input_device(server->cursor, dev);
        server_add_touch(server, wlr_touch_from_input_device(dev));
        break;
    case WLR_INPUT_DEVICE_TABLET:
        wlr_cursor_attach_input_device(server->cursor, dev);
        server_add_tablet(server, wlr_tablet_from_input_device(dev));
        break;
    case WLR_INPUT_DEVICE_TABLET_PAD:
        server_add_tablet_pad(server, wlr_tablet_pad_from_input_device(dev));
        break;
    case WLR_INPUT_DEVICE_SWITCH:
        dtwm_power_display_on_new_input(server, dev);
        break;
    default:
        break;
    }
    update_seat_capabilities(server);
}

static void handle_new_virtual_pointer(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, new_virtual_pointer);
    struct wlr_virtual_pointer_v1_new_pointer_event *ev = data;
    wlr_cursor_attach_input_device(server->cursor, &ev->new_pointer->pointer.base);
    server_add_pointer(server, &ev->new_pointer->pointer, true);
    if (ev->suggested_output) {
        wlr_cursor_map_input_to_output(server->cursor, &ev->new_pointer->pointer.base, ev->suggested_output);
    }
    update_seat_capabilities(server);
}

static void handle_new_virtual_keyboard(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, new_virtual_keyboard);
    struct wlr_virtual_keyboard_v1 *vkbd = data;
    server_add_keyboard(server, &vkbd->keyboard, true);
    update_seat_capabilities(server);
}

static void handle_request_cursor(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, request_cursor);
    struct wlr_seat_pointer_request_set_cursor_event *ev = data;
    if (server->seat->pointer_state.focused_client == ev->seat_client) {
        wlr_cursor_set_surface(server->cursor, ev->surface, ev->hotspot_x, ev->hotspot_y);
    }
}

static void handle_request_cursor_shape(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, request_cursor_shape);
    struct wlr_cursor_shape_manager_v1_request_set_shape_event *ev = data;
    if (!ev || !server->cursor_mgr) {
        return;
    }
    bool allowed = false;
    const char *dev_tag = "pointer";
    if (ev->device_type == WLR_CURSOR_SHAPE_MANAGER_V1_DEVICE_TYPE_POINTER) {
        allowed = (server->seat->pointer_state.focused_client == ev->seat_client);
    } else if (ev->device_type == WLR_CURSOR_SHAPE_MANAGER_V1_DEVICE_TYPE_TABLET_TOOL) {
        dev_tag = "tablet_tool";
        if (ev->tablet_tool && ev->tablet_tool->focused_surface &&
            ev->tablet_tool->focused_surface->resource && ev->seat_client) {
            allowed = (wl_resource_get_client(ev->tablet_tool->focused_surface->resource) ==
                       ev->seat_client->client);
        }
    }
    if (allowed) {
        const char *name = wlr_cursor_shape_v1_name(ev->shape);
        const char *eff = name ? name : "default";
        wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr, eff);
        char sbuf[128];
        int sn = snprintf(sbuf, sizeof(sbuf), "device=%s;shape=%s", dev_tag, eff);
        if (sn > 0) {
            dtwm_native_ipc_publish_prop(server, "_DT_WAYLAND_CURSOR_SHAPE", sbuf, (size_t)sn);
        }
    }
}

static void handle_request_set_selection(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, request_set_selection);
    struct wlr_seat_request_set_selection_event *ev = data;
    if (!dtwm_toplevel_drag_check_set_selection(server, ev->source)) {
        return;
    }
    wlr_seat_set_selection(server->seat, ev->source, ev->serial);
}

static void handle_request_set_primary_selection(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, request_set_primary_selection);
    struct wlr_seat_request_set_primary_selection_event *ev = data;
    wlr_seat_set_primary_selection(server->seat, ev->source, ev->serial);
}

static void handle_drag_icon_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmServer *server = wl_container_of(listener, server, drag_icon_destroy);
    if (server->drag_icon_destroy_attached) {
        wl_list_remove(&server->drag_icon_destroy.link);
        server->drag_icon_destroy_attached = false;
    }
    server->drag_icon_tree = nullptr;
}

static void handle_drag_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmServer *server = wl_container_of(listener, server, drag_destroy);
    if (server->drag_destroy_attached) {
        wl_list_remove(&server->drag_destroy.link);
        server->drag_destroy_attached = false;
    }
    if (server->drag_icon_destroy_attached) {
        wl_list_remove(&server->drag_icon_destroy.link);
        server->drag_icon_destroy_attached = false;
    }
    server->drag_icon_tree = nullptr;
    if (server->focused_view) {
        struct wlr_surface *s = view_wlr_surface(server->focused_view);
        if (s) {
            focus_view(server, server->focused_view, s);
        }
    }
}

static void handle_start_drag(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, start_drag);
    struct wlr_drag *drag = data;
    if (server->drag_icon_destroy_attached) {
        wl_list_remove(&server->drag_icon_destroy.link);
        server->drag_icon_destroy_attached = false;
    }
    if (server->drag_destroy_attached) {
        wl_list_remove(&server->drag_destroy.link);
        server->drag_destroy_attached = false;
    }
    server->drag_icon_tree = nullptr;
    if (drag->icon) {
        server->drag_icon_tree = wlr_scene_drag_icon_create(server->overlay_tree, drag->icon);
        if (server->drag_icon_tree) {
            server->drag_icon_destroy.notify = handle_drag_icon_destroy;
            wl_signal_add(&server->drag_icon_tree->node.events.destroy, &server->drag_icon_destroy);
            server->drag_icon_destroy_attached = true;
            wlr_scene_node_set_position(
                &server->drag_icon_tree->node, (int)server->cursor->x, (int)server->cursor->y
            );
        }
    }
    server->drag_destroy.notify = handle_drag_destroy;
    wl_signal_add(&drag->events.destroy, &server->drag_destroy);
    server->drag_destroy_attached = true;
    dtwm_toplevel_drag_on_start_drag(server, drag);
    publish_presentation_state_ipc(server);
}

static void handle_request_start_drag(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, request_start_drag);
    struct wlr_seat_request_start_drag_event *ev = data;
    if (wlr_seat_validate_pointer_grab_serial(server->seat, ev->origin, ev->serial)) {
        wlr_seat_start_pointer_drag(server->seat, ev->drag, ev->serial);
    } else {
        wlr_data_source_destroy(ev->drag->source);
    }
}

/* --- Outputs, ICC Synthesis & Per-Surface HDR10 / Wide-Gamut Tone Mapping --- */

static bool tonemap_reject_input(struct wlr_scene_buffer *buf, double *sx, double *sy) {
    (void)buf;
    (void)sx;
    (void)sy;
    return false;
}

static void put_be16(uint8_t *dst, uint16_t v) {
    dst[0] = (uint8_t)(v >> 8);
    dst[1] = (uint8_t)(v & 0xffu);
}

static void put_be32(uint8_t *dst, uint32_t v) {
    dst[0] = (uint8_t)(v >> 24);
    dst[1] = (uint8_t)((v >> 16) & 0xffu);
    dst[2] = (uint8_t)((v >> 8) & 0xffu);
    dst[3] = (uint8_t)(v & 0xffu);
}

static void put_icc_xyz_tag(uint8_t *dst, double x, double y, double z) {
    memcpy(dst, "XYZ \0\0\0\0", 8);
    int32_t xi = (int32_t)llround(x * 65536.0);
    int32_t yi = (int32_t)llround(y * 65536.0);
    int32_t zi = (int32_t)llround(z * 65536.0);
    put_be32(dst + 8, (uint32_t)xi);
    put_be32(dst + 12, (uint32_t)yi);
    put_be32(dst + 16, (uint32_t)zi);
}

static uint8_t *synthesize_builtin_icc_profile(const char *spec, size_t *out_sz) {
    if (out_sz) *out_sz = 0;
    if (!spec || !spec[0]) return nullptr;

    /* D65 -> D50 Bradford-adapted XYZ primaries */
    double rx = 0, ry = 0, rz = 0;
    double gx = 0, gy = 0, gz = 0;
    double bx = 0, by = 0, bz = 0;
    bool is_pq = false;
    const char *desc_txt = nullptr;

    if (profile_spec_is_display_p3(spec)) {
        rx = 0.51512; ry = 0.24120; rz = -0.00105;
        gx = 0.29198; gy = 0.69225; gz = 0.04189;
        bx = 0.15710; by = 0.06657; bz = 0.78407;
        desc_txt = "CDE Display P3";
    } else if (profile_spec_is_adobe_rgb(spec)) {
        rx = 0.60974; ry = 0.31111; rz = 0.01947;
        gx = 0.20528; gy = 0.62567; gz = 0.06087;
        bx = 0.14919; by = 0.06322; bz = 0.74457;
        desc_txt = "CDE Adobe RGB";
    } else if (profile_spec_is_hdr10(spec)) {
        rx = 0.67349; ry = 0.27904; rz = -0.00193;
        gx = 0.16566; gy = 0.67534; gz = 0.02998;
        bx = 0.12505; by = 0.04562; bz = 0.79686;
        is_pq = true;
        desc_txt = "CDE HDR10 BT2020";
    } else {
        return nullptr;
    }

    /* Layout (4-byte aligned):
     *   0..127   : ICC v2.4 header (128 B)
     *   128..131 : tag count = 9 (4 B)
     *   132..239 : 9 tag table entries (108 B)
     *   240..347 : 'desc' tag (108 B)
     *   348..359 : 'text' copyright tag (12 B)
     *   360..379 : 'wtpt' D50 XYZ tag (20 B)
     *   380..399 : 'rXYZ' tag (20 B)
     *   400..419 : 'gXYZ' tag (20 B)
     *   420..439 : 'bXYZ' tag (20 B)
     *   440..end : 'curv' shared rTRC/gTRC/bTRC (16 B for gamma 2.2, or 524 B for PQ 256-entry LUT)
     */
    size_t trc_sz = is_pq ? (12u + 256u * 2u) : 16u;
    size_t total = 440u + trc_sz;
    uint8_t *buf = calloc(1, total);
    if (!buf) return nullptr;

    put_be32(buf + 0, (uint32_t)total);
    memcpy(buf + 4, "lcms", 4);
    put_be32(buf + 8, 0x02400000u);
    memcpy(buf + 12, "mntr", 4);
    memcpy(buf + 16, "RGB ", 4);
    memcpy(buf + 20, "XYZ ", 4);
    put_be16(buf + 24, 2026);
    put_be16(buf + 26, 1);
    put_be16(buf + 28, 1);
    memcpy(buf + 36, "acsp", 4);
    memcpy(buf + 40, "APPL", 4);
    /* D50 PCS illuminant (0.96420, 1.00000, 0.82491) */
    put_be32(buf + 68, 0x0000f6d6u);
    put_be32(buf + 72, 0x00010000u);
    put_be32(buf + 76, 0x0000d32du);
    memcpy(buf + 80, "lcms", 4);

    put_be32(buf + 128, 9u);
    struct {
        char sig[4];
        uint32_t off;
        uint32_t sz;
    } tags[9] = {
        { {'d','e','s','c'}, 240u, 108u },
        { {'c','p','r','t'}, 348u, 12u },
        { {'w','t','p','t'}, 360u, 20u },
        { {'r','X','Y','Z'}, 380u, 20u },
        { {'g','X','Y','Z'}, 400u, 20u },
        { {'b','X','Y','Z'}, 420u, 20u },
        { {'r','T','R','C'}, 440u, (uint32_t)trc_sz },
        { {'g','T','R','C'}, 440u, (uint32_t)trc_sz },
        { {'b','T','R','C'}, 440u, (uint32_t)trc_sz },
    };
    for (int i = 0; i < 9; ++i) {
        size_t toff = 132u + (size_t)i * 12u;
        memcpy(buf + toff, tags[i].sig, 4);
        put_be32(buf + toff + 4, tags[i].off);
        put_be32(buf + toff + 8, tags[i].sz);
    }

    /* 'desc' tag at 240 */
    memcpy(buf + 240, "desc\0\0\0\0", 8);
    size_t dlen = strlen(desc_txt) + 1u;
    if (dlen > 24u) dlen = 24u;
    put_be32(buf + 248, (uint32_t)dlen);
    memcpy(buf + 252, desc_txt, dlen - 1u);

    /* 'text' tag at 348 */
    memcpy(buf + 348, "text\0\0\0\0CC0\0", 12);

    /* XYZ tags */
    put_icc_xyz_tag(buf + 360, 0.96420, 1.00000, 0.82491);
    put_icc_xyz_tag(buf + 380, rx, ry, rz);
    put_icc_xyz_tag(buf + 400, gx, gy, gz);
    put_icc_xyz_tag(buf + 420, bx, by, bz);

    /* 'curv' tag at 440 */
    memcpy(buf + 440, "curv\0\0\0\0", 8);
    if (!is_pq) {
        put_be32(buf + 448, 1u);
        put_be16(buf + 452, 0x0233u); /* gamma 2.2 in u8Fixed8 */
    } else {
        put_be32(buf + 448, 256u);
        /* 256-entry TRC mapping encoded PQ [0..1] -> relative linear light [0..1] for lcms2 */
        const double m1 = 2610.0 / 16384.0;
        const double m2 = (2523.0 / 4096.0) * 128.0;
        const double c1 = 3424.0 / 4096.0;
        const double c2 = (2413.0 / 4096.0) * 32.0;
        const double c3 = (2392.0 / 4096.0) * 32.0;
        for (int i = 0; i < 256; ++i) {
            double e = (double)i / 255.0;
            double np = pow(e, 1.0 / m2);
            double num = fmax(np - c1, 0.0);
            double den = fmax(c2 - c3 * np, 1e-6);
            double l_norm = pow(num / den, 1.0 / m1);
            if (l_norm > 1.0) l_norm = 1.0;
            uint16_t u = (uint16_t)llround(l_norm * 65535.0);
            put_be16(buf + 452 + i * 2, u);
        }
    }

    if (out_sz) *out_sz = total;
    return buf;
}

static float pq_eotf_nits(float e) {
    if (e <= 0.0f) return 0.0f;
    if (e > 1.0f) e = 1.0f;
    const double m1 = 2610.0 / 16384.0;
    const double m2 = (2523.0 / 4096.0) * 128.0;
    const double c1 = 3424.0 / 4096.0;
    const double c2 = (2413.0 / 4096.0) * 32.0;
    const double c3 = (2392.0 / 4096.0) * 32.0;
    double np = pow((double)e, 1.0 / m2);
    double num = fmax(np - c1, 0.0);
    double den = fmax(c2 - c3 * np, 1e-6);
    return (float)(10000.0 * pow(num / den, 1.0 / m1));
}

static float hlg_oetf_inv_rel(float e) {
    if (e <= 0.0f) return 0.0f;
    if (e > 1.0f) e = 1.0f;
    const double a = 0.17883277;
    const double b = 1.0 - 4.0 * a;
    const double c = 0.5 - a * log(4.0 * a);
    double lin = (e <= 0.5f) ? ((double)e * (double)e / 3.0)
                             : ((exp(((double)e - c) / a) + b) / 12.0);
    /* Nominal 1000 cd/m² HLG system gamma 1.2 relative to 203 cd/m² SDR white */
    return (float)((1000.0 / 203.0) * pow(fmax(lin, 0.0), 1.2));
}

static float srgb_eotf_rel(float e) {
    if (e <= 0.0f) return 0.0f;
    if (e >= 1.0f) return 1.0f;
    return (e <= 0.04045f) ? (e / 12.92f) : powf((e + 0.055f) / 1.055f, 2.4f);
}

static uint8_t linear_to_srgb_u8(float v) {
    if (!(v > 0.0f)) return 0u;
    if (v >= 1.0f) return 255u;
    float s = (v <= 0.0031308f) ? (12.92f * v) : (1.055f * powf(v, 1.0f / 2.4f) - 0.055f);
    int iv = (int)lrintf(s * 255.0f);
    if (iv < 0) iv = 0;
    if (iv > 255) iv = 255;
    return (uint8_t)iv;
}

#if defined(DTWM_HAVE_WLR_GLES2_H) && defined(DTWM_HAVE_WLR_EGL_H)
typedef struct {
    bool resolved;
    bool ok;
    EGLDisplay (*p_eglGetCurrentDisplay)(void);
    EGLContext (*p_eglGetCurrentContext)(void);
    EGLSurface (*p_eglGetCurrentSurface)(EGLint);
    EGLBoolean (*p_eglMakeCurrent)(EGLDisplay, EGLSurface, EGLSurface, EGLContext);
    GLuint (*p_glCreateShader)(GLenum);
    void (*p_glShaderSource)(GLuint, GLsizei, const GLchar *const *, const GLint *);
    void (*p_glCompileShader)(GLuint);
    void (*p_glGetShaderiv)(GLuint, GLenum, GLint *);
    void (*p_glDeleteShader)(GLuint);
    GLuint (*p_glCreateProgram)(void);
    void (*p_glAttachShader)(GLuint, GLuint);
    void (*p_glBindAttribLocation)(GLuint, GLuint, const GLchar *);
    void (*p_glLinkProgram)(GLuint);
    void (*p_glGetProgramiv)(GLuint, GLenum, GLint *);
    void (*p_glUseProgram)(GLuint);
    GLint (*p_glGetUniformLocation)(GLuint, const GLchar *);
    void (*p_glUniform1i)(GLint, GLint);
    void (*p_glUniform1f)(GLint, GLfloat);
    void (*p_glBindFramebuffer)(GLenum, GLuint);
    void (*p_glViewport)(GLint, GLint, GLsizei, GLsizei);
    void (*p_glActiveTexture)(GLenum);
    void (*p_glBindTexture)(GLenum, GLuint);
    void (*p_glTexParameteri)(GLenum, GLenum, GLint);
    void (*p_glDisable)(GLenum);
    void (*p_glEnable)(GLenum);
    GLboolean (*p_glIsEnabled)(GLenum);
    void (*p_glGetIntegerv)(GLenum, GLint *);
    void (*p_glVertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void *);
    void (*p_glEnableVertexAttribArray)(GLuint);
    void (*p_glDisableVertexAttribArray)(GLuint);
    void (*p_glDrawArrays)(GLenum, GLint, GLsizei);
    void (*p_glFlush)(void);
    void (*p_glGenFramebuffers)(GLsizei, GLuint *);
    void (*p_glDeleteFramebuffers)(GLsizei, const GLuint *);
    void (*p_glFramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint);
    GLenum (*p_glCheckFramebufferStatus)(GLenum);
    void (*p_glGenTextures)(GLsizei, GLuint *);
    void (*p_glDeleteTextures)(GLsizei, const GLuint *);
    void (*p_glTexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
    void (*p_glReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *);
    void (*p_glBindBuffer)(GLenum, GLuint);
    EGLContext ctx;
    GLuint prog_2d;
    GLint u2d_tex;
    GLint u2d_tf_mode;
    GLint u2d_prim_mode;
    GLint u2d_peak_rel;
    GLint u2d_opaque;
    GLuint prog_ext;
    GLint uext_tex;
    GLint uext_tf_mode;
    GLint uext_prim_mode;
    GLint uext_peak_rel;
    GLint uext_opaque;
    bool ext_tried;
} DtwmGles2TonemapCtx;

#ifndef GL_TEXTURE_EXTERNAL_OES
#define GL_TEXTURE_EXTERNAL_OES 0x8D65
#endif
#ifndef GL_TEXTURE_BINDING_EXTERNAL_OES
#define GL_TEXTURE_BINDING_EXTERNAL_OES 0x8D67
#endif

static DtwmGles2TonemapCtx g_gl_tm = {0};

static bool ensure_gles2_symbols(void) {
    if (!g_gl_tm.resolved) {
        g_gl_tm.resolved = true;
        void *hegl = dlopen("libEGL.so.1", RTLD_LAZY | RTLD_LOCAL);
        void *hgl = dlopen("libGLESv2.so.2", RTLD_LAZY | RTLD_LOCAL);
#define RESOLVE_SYM(lib, name) \
        g_gl_tm.p_##name = (__typeof__(g_gl_tm.p_##name))( \
            dlsym(RTLD_DEFAULT, #name) ? dlsym(RTLD_DEFAULT, #name) : (lib ? dlsym(lib, #name) : nullptr))
        RESOLVE_SYM(hegl, eglGetCurrentDisplay);
        RESOLVE_SYM(hegl, eglGetCurrentContext);
        RESOLVE_SYM(hegl, eglGetCurrentSurface);
        RESOLVE_SYM(hegl, eglMakeCurrent);
        RESOLVE_SYM(hgl, glCreateShader);
        RESOLVE_SYM(hgl, glShaderSource);
        RESOLVE_SYM(hgl, glCompileShader);
        RESOLVE_SYM(hgl, glGetShaderiv);
        RESOLVE_SYM(hgl, glDeleteShader);
        RESOLVE_SYM(hgl, glCreateProgram);
        RESOLVE_SYM(hgl, glAttachShader);
        RESOLVE_SYM(hgl, glBindAttribLocation);
        RESOLVE_SYM(hgl, glLinkProgram);
        RESOLVE_SYM(hgl, glGetProgramiv);
        RESOLVE_SYM(hgl, glUseProgram);
        RESOLVE_SYM(hgl, glGetUniformLocation);
        RESOLVE_SYM(hgl, glUniform1i);
        RESOLVE_SYM(hgl, glUniform1f);
        RESOLVE_SYM(hgl, glBindFramebuffer);
        RESOLVE_SYM(hgl, glViewport);
        RESOLVE_SYM(hgl, glActiveTexture);
        RESOLVE_SYM(hgl, glBindTexture);
        RESOLVE_SYM(hgl, glTexParameteri);
        RESOLVE_SYM(hgl, glDisable);
        RESOLVE_SYM(hgl, glEnable);
        RESOLVE_SYM(hgl, glIsEnabled);
        RESOLVE_SYM(hgl, glGetIntegerv);
        RESOLVE_SYM(hgl, glVertexAttribPointer);
        RESOLVE_SYM(hgl, glEnableVertexAttribArray);
        RESOLVE_SYM(hgl, glDisableVertexAttribArray);
        RESOLVE_SYM(hgl, glDrawArrays);
        RESOLVE_SYM(hgl, glFlush);
        RESOLVE_SYM(hgl, glGenFramebuffers);
        RESOLVE_SYM(hgl, glDeleteFramebuffers);
        RESOLVE_SYM(hgl, glFramebufferTexture2D);
        RESOLVE_SYM(hgl, glCheckFramebufferStatus);
        RESOLVE_SYM(hgl, glGenTextures);
        RESOLVE_SYM(hgl, glDeleteTextures);
        RESOLVE_SYM(hgl, glTexImage2D);
        RESOLVE_SYM(hgl, glReadPixels);
        RESOLVE_SYM(hgl, glBindBuffer);
#undef RESOLVE_SYM
        g_gl_tm.ok = g_gl_tm.p_eglGetCurrentDisplay && g_gl_tm.p_eglMakeCurrent &&
                     g_gl_tm.p_glCreateShader && g_gl_tm.p_glCreateProgram &&
                     g_gl_tm.p_glDrawArrays && g_gl_tm.p_glFlush;
    }
    return g_gl_tm.ok;
}

static GLuint compile_gles2_tonemap_variant(
    bool external_oes,
    GLint *out_u_tex,
    GLint *out_u_tf,
    GLint *out_u_prim,
    GLint *out_u_peak,
    GLint *out_u_opaque
) {
    static const char *vs_src =
        "attribute vec2 a_pos;\n"
        "varying vec2 v_uv;\n"
        "void main() {\n"
        "    v_uv = a_pos * 0.5 + 0.5;\n"
        "    gl_Position = vec4(a_pos, 0.0, 1.0);\n"
        "}\n";
    static const char *fs_hdr_2d =
        "precision highp float;\n"
        "varying vec2 v_uv;\n"
        "uniform sampler2D u_tex;\n";
    static const char *fs_hdr_ext =
        "#extension GL_OES_EGL_image_external : require\n"
        "precision highp float;\n"
        "varying vec2 v_uv;\n"
        "uniform samplerExternalOES u_tex;\n";
    static const char *fs_body =
        "uniform int u_tf_mode;\n"
        "uniform int u_prim_mode;\n"
        "uniform float u_peak_rel;\n"
        "uniform int u_opaque;\n"
        "vec3 pq_eotf_rel(vec3 e) {\n"
        "    e = clamp(e, 0.0, 1.0);\n"
        "    vec3 np = pow(e, vec3(1.0 / 78.84375));\n"
        "    vec3 num = max(np - vec3(0.8359375), vec3(0.0));\n"
        "    vec3 den = max(vec3(18.8515625) - vec3(18.6875) * np, vec3(1e-6));\n"
        "    return (10000.0 / 203.0) * pow(num / den, vec3(1.0 / 0.1593017578125));\n"
        "}\n"
        "float hlg_ch(float e) {\n"
        "    e = clamp(e, 0.0, 1.0);\n"
        "    float lin = (e <= 0.5) ? (e * e / 3.0)\n"
        "                           : ((exp((e - 0.55991073) / 0.17883277) + 0.28466892) / 12.0);\n"
        "    return (1000.0 / 203.0) * pow(max(lin, 0.0), 1.2);\n"
        "}\n"
        "vec3 hlg_eotf_rel(vec3 e) {\n"
        "    return vec3(hlg_ch(e.r), hlg_ch(e.g), hlg_ch(e.b));\n"
        "}\n"
        "float srgb_in_ch(float e) {\n"
        "    e = clamp(e, 0.0, 1.0);\n"
        "    return (e <= 0.04045) ? (e / 12.92) : pow((e + 0.055) / 1.055, 2.4);\n"
        "}\n"
        "vec3 srgb_eotf(vec3 e) {\n"
        "    return vec3(srgb_in_ch(e.r), srgb_in_ch(e.g), srgb_in_ch(e.b));\n"
        "}\n"
        "float srgb_out_ch(float c) {\n"
        "    c = clamp(c, 0.0, 1.0);\n"
        "    return (c <= 0.0031308) ? (12.92 * c) : (1.055 * pow(c, 1.0 / 2.4) - 0.055);\n"
        "}\n"
        "vec3 srgb_oetf(vec3 c) {\n"
        "    return vec3(srgb_out_ch(c.r), srgb_out_ch(c.g), srgb_out_ch(c.b));\n"
        "}\n"
        "void main() {\n"
        "    vec4 src = texture2D(u_tex, v_uv);\n"
        "    vec3 lin;\n"
        "    if (u_tf_mode == 1) lin = pq_eotf_rel(src.rgb);\n"
        "    else if (u_tf_mode == 2) lin = hlg_eotf_rel(src.rgb);\n"
        "    else if (u_tf_mode == 3) lin = src.rgb;\n"
        "    else lin = srgb_eotf(src.rgb);\n"
        "    if (u_prim_mode == 1) {\n"
        "        lin = vec3(\n"
        "            1.6605 * lin.r - 0.5876 * lin.g - 0.0728 * lin.b,\n"
        "           -0.1246 * lin.r + 1.1329 * lin.g - 0.0083 * lin.b,\n"
        "           -0.0182 * lin.r - 0.1006 * lin.g + 1.1187 * lin.b);\n"
        "    } else if (u_prim_mode == 2) {\n"
        "        lin = vec3(\n"
        "            1.2249 * lin.r - 0.2247 * lin.g - 0.0002 * lin.b,\n"
        "           -0.0420 * lin.r + 1.0419 * lin.g + 0.0001 * lin.b,\n"
        "           -0.0197 * lin.r - 0.0786 * lin.g + 1.0983 * lin.b);\n"
        "    }\n"
        "    lin = max(lin, vec3(0.0));\n"
        "    if (u_tf_mode == 1 || u_tf_mode == 2) {\n"
        "        float y = dot(lin, vec3(0.2126, 0.7152, 0.0722));\n"
        "        if (y > 1e-6) {\n"
        "            float y_tm = (y * (1.0 + y / (u_peak_rel * u_peak_rel))) / (1.0 + y);\n"
        "            lin *= (y_tm / y);\n"
        "        }\n"
        "    }\n"
        "    gl_FragColor = vec4(srgb_oetf(lin), (u_opaque != 0) ? 1.0 : src.a);\n"
        "}\n";

    GLuint vs = g_gl_tm.p_glCreateShader(GL_VERTEX_SHADER);
    g_gl_tm.p_glShaderSource(vs, 1, &vs_src, nullptr);
    g_gl_tm.p_glCompileShader(vs);
    GLint ok_v = 0;
    g_gl_tm.p_glGetShaderiv(vs, GL_COMPILE_STATUS, &ok_v);

    const char *fs_parts[2] = { external_oes ? fs_hdr_ext : fs_hdr_2d, fs_body };
    GLuint fs = g_gl_tm.p_glCreateShader(GL_FRAGMENT_SHADER);
    g_gl_tm.p_glShaderSource(fs, 2, fs_parts, nullptr);
    g_gl_tm.p_glCompileShader(fs);
    GLint ok_f = 0;
    g_gl_tm.p_glGetShaderiv(fs, GL_COMPILE_STATUS, &ok_f);

    if (!ok_v || !ok_f) {
        g_gl_tm.p_glDeleteShader(vs);
        g_gl_tm.p_glDeleteShader(fs);
        return 0;
    }
    GLuint prog = g_gl_tm.p_glCreateProgram();
    g_gl_tm.p_glAttachShader(prog, vs);
    g_gl_tm.p_glAttachShader(prog, fs);
    g_gl_tm.p_glBindAttribLocation(prog, 0, "a_pos");
    g_gl_tm.p_glLinkProgram(prog);
    g_gl_tm.p_glDeleteShader(vs);
    g_gl_tm.p_glDeleteShader(fs);
    GLint linked = 0;
    g_gl_tm.p_glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    if (!linked) return 0;

    *out_u_tex = g_gl_tm.p_glGetUniformLocation(prog, "u_tex");
    *out_u_tf = g_gl_tm.p_glGetUniformLocation(prog, "u_tf_mode");
    *out_u_prim = g_gl_tm.p_glGetUniformLocation(prog, "u_prim_mode");
    *out_u_peak = g_gl_tm.p_glGetUniformLocation(prog, "u_peak_rel");
    *out_u_opaque = g_gl_tm.p_glGetUniformLocation(prog, "u_opaque");
    return prog;
}

static bool ensure_gles2_tonemap_program_current_ctx(EGLContext ectx, bool external_oes) {
    if (!ensure_gles2_symbols()) return false;
    if (g_gl_tm.ctx != ectx) {
        g_gl_tm.ctx = ectx;
        g_gl_tm.prog_2d = 0;
        g_gl_tm.prog_ext = 0;
        g_gl_tm.ext_tried = false;
    }
    if (!external_oes) {
        if (g_gl_tm.prog_2d == 0) {
            g_gl_tm.prog_2d = compile_gles2_tonemap_variant(
                false, &g_gl_tm.u2d_tex, &g_gl_tm.u2d_tf_mode,
                &g_gl_tm.u2d_prim_mode, &g_gl_tm.u2d_peak_rel, &g_gl_tm.u2d_opaque);
        }
        return g_gl_tm.prog_2d != 0;
    }
    if (!g_gl_tm.ext_tried) {
        g_gl_tm.ext_tried = true;
        g_gl_tm.prog_ext = compile_gles2_tonemap_variant(
            true, &g_gl_tm.uext_tex, &g_gl_tm.uext_tf_mode,
            &g_gl_tm.uext_prim_mode, &g_gl_tm.uext_peak_rel, &g_gl_tm.uext_opaque);
    }
    return g_gl_tm.prog_ext != 0;
}

static struct wlr_buffer *tonemap_via_gles2_shader(
    DtwmServer *server,
    struct wlr_texture *src_tex,
    int tf_mode,
    int prim_mode,
    float peak_rel
) {
    if (!server || !server->renderer || !server->allocator || !src_tex) return nullptr;
    if (!wlr_renderer_is_gles2(server->renderer) || !wlr_texture_is_gles2(src_tex)) {
        return nullptr;
    }
    struct wlr_gles2_texture_attribs attribs = {0};
    wlr_gles2_texture_get_attribs(src_tex, &attribs);
    bool is_ext = (attribs.target == GL_TEXTURE_EXTERNAL_OES);
    if ((attribs.target != GL_TEXTURE_2D && !is_ext) || attribs.tex == 0) {
        return nullptr;
    }
    struct wlr_egl *egl = wlr_gles2_renderer_get_egl(server->renderer);
    if (!egl) return nullptr;

    int w = (int)src_tex->width;
    int h = (int)src_tex->height;
    if (w <= 0 || h <= 0) return nullptr;

    EGLDisplay edpy = wlr_egl_get_display(egl);
    EGLContext ectx = wlr_egl_get_context(egl);
    if (!ensure_gles2_symbols() || edpy == EGL_NO_DISPLAY || ectx == EGL_NO_CONTEXT) {
        return nullptr;
    }

    /* Fast path: zero-copy render directly into allocator DMA-BUF FBO when supported */
    struct wlr_buffer *dst_buf = nullptr;
    GLuint fbo = 0;
    const struct wlr_drm_format_set *fmts =
        wlr_renderer_get_texture_formats(server->renderer, server->allocator->buffer_caps);
    const struct wlr_drm_format *fmt = nullptr;
    if (fmts) {
        fmt = attribs.has_alpha ? wlr_drm_format_set_get(fmts, DRM_FORMAT_ARGB8888)
                                : wlr_drm_format_set_get(fmts, DRM_FORMAT_XRGB8888);
        if (!fmt) fmt = wlr_drm_format_set_get(fmts, DRM_FORMAT_XRGB8888);
        if (!fmt) fmt = wlr_drm_format_set_get(fmts, DRM_FORMAT_ARGB8888);
    }
    if (fmt && (server->allocator->buffer_caps & server->renderer->render_buffer_caps) != 0) {
        dst_buf = wlr_allocator_create_buffer(server->allocator, w, h, fmt);
        if (dst_buf) {
            struct wlr_render_pass *init_pass =
                wlr_renderer_begin_buffer_pass(server->renderer, dst_buf, nullptr);
            if (init_pass && wlr_render_pass_submit(init_pass)) {
                fbo = wlr_gles2_renderer_get_buffer_fbo(server->renderer, dst_buf);
            }
            if (fbo == 0) {
                wlr_buffer_drop(dst_buf);
                dst_buf = nullptr;
            }
        }
    }

    EGLDisplay prev_dpy = g_gl_tm.p_eglGetCurrentDisplay();
    EGLContext prev_ctx = g_gl_tm.p_eglGetCurrentContext();
    EGLSurface prev_draw = (prev_dpy != EGL_NO_DISPLAY) ? g_gl_tm.p_eglGetCurrentSurface(EGL_DRAW) : EGL_NO_SURFACE;
    EGLSurface prev_read = (prev_dpy != EGL_NO_DISPLAY) ? g_gl_tm.p_eglGetCurrentSurface(EGL_READ) : EGL_NO_SURFACE;
    if (!g_gl_tm.p_eglMakeCurrent(edpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ectx)) {
        if (dst_buf) wlr_buffer_drop(dst_buf);
        return nullptr;
    }

    if (!ensure_gles2_tonemap_program_current_ctx(ectx, is_ext)) {
        if (prev_dpy != EGL_NO_DISPLAY) {
            g_gl_tm.p_eglMakeCurrent(prev_dpy, prev_draw, prev_read, prev_ctx);
        } else {
            g_gl_tm.p_eglMakeCurrent(edpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        }
        if (dst_buf) wlr_buffer_drop(dst_buf);
        return nullptr;
    }

    GLint prev_fbo = 0, prev_prog = 0, prev_vp[4] = {0}, prev_act = 0, prev_tex = 0, prev_vbo = 0;
    GLboolean prev_blend = g_gl_tm.p_glIsEnabled(GL_BLEND);
    GLboolean prev_scis = g_gl_tm.p_glIsEnabled(GL_SCISSOR_TEST);
    g_gl_tm.p_glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev_fbo);
    g_gl_tm.p_glGetIntegerv(GL_CURRENT_PROGRAM, &prev_prog);
    g_gl_tm.p_glGetIntegerv(GL_VIEWPORT, prev_vp);
    g_gl_tm.p_glGetIntegerv(GL_ACTIVE_TEXTURE, &prev_act);
    g_gl_tm.p_glActiveTexture(GL_TEXTURE0);
    g_gl_tm.p_glGetIntegerv(is_ext ? GL_TEXTURE_BINDING_EXTERNAL_OES : GL_TEXTURE_BINDING_2D, &prev_tex);
    if (g_gl_tm.p_glBindBuffer) {
        g_gl_tm.p_glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prev_vbo);
        g_gl_tm.p_glBindBuffer(GL_ARRAY_BUFFER, 0);
    }

    GLuint temp_fbo = 0, temp_tex = 0;
    if (fbo == 0) {
        if (!g_gl_tm.p_glGenFramebuffers || !g_gl_tm.p_glGenTextures ||
            !g_gl_tm.p_glTexImage2D || !g_gl_tm.p_glFramebufferTexture2D ||
            !g_gl_tm.p_glCheckFramebufferStatus || !g_gl_tm.p_glReadPixels) {
            goto out_restore;
        }
        g_gl_tm.p_glGenTextures(1, &temp_tex);
        g_gl_tm.p_glBindTexture(GL_TEXTURE_2D, temp_tex);
        g_gl_tm.p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        g_gl_tm.p_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        g_gl_tm.p_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        g_gl_tm.p_glGenFramebuffers(1, &temp_fbo);
        g_gl_tm.p_glBindFramebuffer(GL_FRAMEBUFFER, temp_fbo);
        g_gl_tm.p_glFramebufferTexture2D(
            GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, temp_tex, 0
        );
        if (g_gl_tm.p_glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            goto out_restore;
        }
        fbo = temp_fbo;
    } else {
        g_gl_tm.p_glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    }

    g_gl_tm.p_glViewport(0, 0, w, h);
    g_gl_tm.p_glDisable(GL_BLEND);
    g_gl_tm.p_glDisable(GL_SCISSOR_TEST);
    g_gl_tm.p_glUseProgram(is_ext ? g_gl_tm.prog_ext : g_gl_tm.prog_2d);
    g_gl_tm.p_glBindTexture(attribs.target, attribs.tex);
    g_gl_tm.p_glTexParameteri(attribs.target, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    g_gl_tm.p_glTexParameteri(attribs.target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    g_gl_tm.p_glUniform1i(is_ext ? g_gl_tm.uext_tex : g_gl_tm.u2d_tex, 0);
    g_gl_tm.p_glUniform1i(is_ext ? g_gl_tm.uext_tf_mode : g_gl_tm.u2d_tf_mode, tf_mode);
    g_gl_tm.p_glUniform1i(is_ext ? g_gl_tm.uext_prim_mode : g_gl_tm.u2d_prim_mode, prim_mode);
    g_gl_tm.p_glUniform1f(is_ext ? g_gl_tm.uext_peak_rel : g_gl_tm.u2d_peak_rel, peak_rel);
    g_gl_tm.p_glUniform1i(
        is_ext ? g_gl_tm.uext_opaque : g_gl_tm.u2d_opaque, attribs.has_alpha ? 0 : 1
    );

    static const float quad_verts[8] = {
        -1.0f, -1.0f,
         1.0f, -1.0f,
        -1.0f,  1.0f,
         1.0f,  1.0f,
    };
    g_gl_tm.p_glEnableVertexAttribArray(0);
    g_gl_tm.p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad_verts);
    g_gl_tm.p_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    g_gl_tm.p_glDisableVertexAttribArray(0);
    g_gl_tm.p_glFlush();

    if (dst_buf && g_gl_tm.p_glReadPixels && w >= 4 && h >= 2 &&
        (w <= 1024 && h <= 1024)) {
        uint8_t spx[4] = {0};
        g_gl_tm.p_glReadPixels(w / 4, h / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, spx);
        server->last_tonemap_sample_l =
            ((uint32_t)spx[0] << 16) | ((uint32_t)spx[1] << 8) | (uint32_t)spx[2];
        g_gl_tm.p_glReadPixels((w * 3) / 4, h / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, spx);
        server->last_tonemap_sample_r =
            ((uint32_t)spx[0] << 16) | ((uint32_t)spx[1] << 8) | (uint32_t)spx[2];
    }

    if (temp_fbo != 0 && !dst_buf) {
        cairo_t *cr = nullptr;
        cairo_surface_t *csurf = nullptr;
        dst_buf = dtwm_cairo_buffer_begin(w, h, &cr, &csurf);
        if (dst_buf) {
            cairo_surface_flush(csurf);
            uint8_t *dbase = cairo_image_surface_get_data(csurf);
            int dstride = cairo_image_surface_get_stride(csurf);
            uint32_t *rgba = malloc((size_t)w * (size_t)h * 4u);
            if (rgba) {
                g_gl_tm.p_glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
                for (int y = 0; y < h; ++y) {
                    const uint32_t *srow = rgba + (size_t)y * (size_t)w;
                    uint32_t *drow = (uint32_t *)(dbase + y * dstride);
                    for (int x = 0; x < w; ++x) {
                        uint32_t px = srow[x]; /* ABGR in little-endian u32 */
                        uint32_t r = px & 0xffu;
                        uint32_t g = (px >> 8) & 0xffu;
                        uint32_t b = (px >> 16) & 0xffu;
                        uint32_t a = attribs.has_alpha ? ((px >> 24) & 0xffu) : 0xffu;
                        drow[x] = (a << 24) | (r << 16) | (g << 8) | b;
                    }
                }
                if (w >= 4 && h >= 2) {
                    const uint32_t *mrow =
                        (const uint32_t *)(dbase + (size_t)(h / 2) * (size_t)dstride);
                    server->last_tonemap_sample_l = mrow[w / 4] & 0xffffffu;
                    server->last_tonemap_sample_r = mrow[(w * 3) / 4] & 0xffffffu;
                }
                free(rgba);
            }
            cairo_surface_mark_dirty(csurf);
            dtwm_cairo_buffer_finish(cr, csurf);
        }
    }

out_restore:
    if (temp_fbo != 0 && g_gl_tm.p_glDeleteFramebuffers) {
        g_gl_tm.p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
        g_gl_tm.p_glDeleteFramebuffers(1, &temp_fbo);
    }
    if (temp_tex != 0 && g_gl_tm.p_glDeleteTextures) {
        g_gl_tm.p_glBindTexture(GL_TEXTURE_2D, 0);
        g_gl_tm.p_glDeleteTextures(1, &temp_tex);
    }
    if (g_gl_tm.p_glBindBuffer) {
        g_gl_tm.p_glBindBuffer(GL_ARRAY_BUFFER, (GLuint)prev_vbo);
    }
    g_gl_tm.p_glBindTexture(attribs.target, (GLuint)prev_tex);
    g_gl_tm.p_glActiveTexture((GLenum)prev_act);
    g_gl_tm.p_glUseProgram((GLuint)prev_prog);
    g_gl_tm.p_glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev_fbo);
    g_gl_tm.p_glViewport(prev_vp[0], prev_vp[1], prev_vp[2], prev_vp[3]);
    if (prev_blend) g_gl_tm.p_glEnable(GL_BLEND);
    if (prev_scis) g_gl_tm.p_glEnable(GL_SCISSOR_TEST);

    if (prev_dpy != EGL_NO_DISPLAY) {
        g_gl_tm.p_eglMakeCurrent(prev_dpy, prev_draw, prev_read, prev_ctx);
    } else {
        g_gl_tm.p_eglMakeCurrent(edpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    }
    return dst_buf;
}
#endif

static struct wlr_buffer *tonemap_via_cpu_lut(
    struct wlr_texture *src_tex,
    int tf_mode,
    int prim_mode,
    float peak_rel
) {
    if (!src_tex || src_tex->width == 0 || src_tex->height == 0 ||
        src_tex->width > 8192 || src_tex->height > 8192) {
        return nullptr;
    }
    int w = (int)src_tex->width;
    int h = (int)src_tex->height;
    size_t stride = (size_t)w * 4u;
    uint32_t *raw = malloc(stride * (size_t)h);
    if (!raw) return nullptr;

    struct wlr_texture_read_pixels_options ropts = {
        .data = raw,
        .format = DRM_FORMAT_XRGB8888,
        .stride = (uint32_t)stride,
    };
    if (!wlr_texture_read_pixels(src_tex, &ropts)) {
        ropts.format = DRM_FORMAT_ARGB8888;
        if (!wlr_texture_read_pixels(src_tex, &ropts)) {
            free(raw);
            return nullptr;
        }
    }

    float tf_lut[256];
    for (int i = 0; i < 256; ++i) {
        float e = (float)i / 255.0f;
        if (tf_mode == 1) tf_lut[i] = pq_eotf_nits(e) / 203.0f;
        else if (tf_mode == 2) tf_lut[i] = hlg_oetf_inv_rel(e);
        else if (tf_mode == 3) tf_lut[i] = e;
        else tf_lut[i] = srgb_eotf_rel(e);
    }

    cairo_t *cr = nullptr;
    cairo_surface_t *csurf = nullptr;
    struct wlr_buffer *dst_buf = dtwm_cairo_buffer_begin(w, h, &cr, &csurf);
    if (!dst_buf) {
        free(raw);
        return nullptr;
    }
    cairo_surface_flush(csurf);
    uint8_t *dst_base = cairo_image_surface_get_data(csurf);
    int dst_stride = cairo_image_surface_get_stride(csurf);
    float peak_sq = peak_rel * peak_rel;

    for (int y = 0; y < h; ++y) {
        const uint32_t *srow = raw + (size_t)y * (size_t)w;
        uint32_t *drow = (uint32_t *)(dst_base + y * dst_stride);
        for (int x = 0; x < w; ++x) {
            uint32_t px = srow[x];
            float r = tf_lut[(px >> 16) & 0xffu];
            float g = tf_lut[(px >> 8) & 0xffu];
            float b = tf_lut[px & 0xffu];
            if (prim_mode == 1) {
                float nr =  1.6605f * r - 0.5876f * g - 0.0728f * b;
                float ng = -0.1246f * r + 1.1329f * g - 0.0083f * b;
                float nb = -0.0182f * r - 0.1006f * g + 1.1187f * b;
                r = nr; g = ng; b = nb;
            } else if (prim_mode == 2) {
                float nr =  1.2249f * r - 0.2247f * g - 0.0002f * b;
                float ng = -0.0420f * r + 1.0419f * g + 0.0001f * b;
                float nb = -0.0197f * r - 0.0786f * g + 1.0983f * b;
                r = nr; g = ng; b = nb;
            }
            if (r < 0.0f) r = 0.0f;
            if (g < 0.0f) g = 0.0f;
            if (b < 0.0f) b = 0.0f;
            if (tf_mode == 1 || tf_mode == 2) {
                float lum = 0.2126f * r + 0.7152f * g + 0.0722f * b;
                if (lum > 1e-6f) {
                    float lum_tm = (lum * (1.0f + lum / peak_sq)) / (1.0f + lum);
                    float scale = lum_tm / lum;
                    r *= scale;
                    g *= scale;
                    b *= scale;
                }
            }
            uint8_t sr = linear_to_srgb_u8(r);
            uint8_t sg = linear_to_srgb_u8(g);
            uint8_t sb = linear_to_srgb_u8(b);
            drow[x] = 0xff000000u | ((uint32_t)sr << 16) | ((uint32_t)sg << 8) | (uint32_t)sb;
        }
    }
    cairo_surface_mark_dirty(csurf);
    dtwm_cairo_buffer_finish(cr, csurf);
    free(raw);
    return dst_buf;
}

static DtwmOutput *output_for_view_center(const DtwmView *view) {
    if (!view || !view->server) return nullptr;
    double cx = view->x + (view->client_w > 0 ? view->client_w * 0.5 : 64.0);
    double cy = view->y + (view->client_h > 0 ? view->client_h * 0.5 : 64.0);
    struct wlr_output *wo = wlr_output_layout_output_at(view->server->output_layout, cx, cy);
    if (wo) {
        DtwmOutput *o;
        wl_list_for_each(o, &view->server->outputs, link) {
            if (o->wlr_output == wo) return o;
        }
    }
    return primary_or_first_output(view->server);
}

typedef struct {
    struct wlr_surface *surf;
    const struct wlr_image_description_v1_data *desc;
    int sx;
    int sy;
} DtwmHdrSurfProbe;

static void find_hdr_surface_iter(struct wlr_surface *surface, int sx, int sy, void *data) {
    if (!surface || !data) return;
    DtwmHdrSurfProbe *p = data;
    const struct wlr_image_description_v1_data *d =
        wlr_surface_get_image_description_v1_data(surface);
    if (!d) return;
    if (d->tf_named == WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_ST2084_PQ ||
        d->tf_named == WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_HLG ||
        d->primaries_named == WP_COLOR_MANAGER_V1_PRIMARIES_BT2020 ||
        d->primaries_named == WP_COLOR_MANAGER_V1_PRIMARIES_DISPLAY_P3 ||
        d->primaries_named == WP_COLOR_MANAGER_V1_PRIMARIES_DCI_P3) {
        p->surf = surface;
        p->desc = d;
        p->sx = sx;
        p->sy = sy;
    }
}

static void update_view_hdr_tonemap(DtwmView *view) {
    if (!view || !view->server || !view->tonemap_buf) return;
    view->tonemap_buf->point_accepts_input = tonemap_reject_input;

    if (!view->mapped || view->kind != DTWM_VIEW_XDG || !view->xdg_toplevel ||
        view->client_w <= 0 || view->client_h <= 0) {
        view->tonemap_active = false;
        wlr_scene_buffer_set_buffer(view->tonemap_buf, nullptr);
        wlr_scene_node_set_enabled(&view->tonemap_buf->node, false);
        return;
    }

    struct wlr_surface *root_surf = view->xdg_toplevel->base->surface;
    struct wlr_surface *csurf = root_surf;
    int sub_sx = 0, sub_sy = 0;
    const struct wlr_image_description_v1_data *d =
        csurf ? wlr_surface_get_image_description_v1_data(csurf) : nullptr;
    if (root_surf && !d) {
        DtwmHdrSurfProbe probe = {0};
        wlr_surface_for_each_surface(root_surf, find_hdr_surface_iter, &probe);
        if (probe.surf && probe.desc) {
            csurf = probe.surf;
            d = probe.desc;
            sub_sx = probe.sx;
            sub_sy = probe.sy;
        }
    }
    DtwmOutput *out = output_for_view_center(view);
    bool out_is_hdr10 = out && profile_spec_is_hdr10(out->color_profile_name);
    bool out_is_p3 = out && profile_spec_is_display_p3(out->color_profile_name);

    int tf_mode = 0; /* 0=sRGB, 1=ST2084_PQ, 2=HLG, 3=EXT_LINEAR */
    int prim_mode = 0; /* 0=sRGB, 1=BT2020->sRGB, 2=P3->sRGB */
    if (d) {
        if (d->tf_named == WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_ST2084_PQ) tf_mode = 1;
        else if (d->tf_named == WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_HLG) tf_mode = 2;
        else if (d->tf_named == WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_EXT_LINEAR) tf_mode = 3;

        if (d->primaries_named == WP_COLOR_MANAGER_V1_PRIMARIES_BT2020 && !out_is_hdr10) {
            prim_mode = 1;
        } else if ((d->primaries_named == WP_COLOR_MANAGER_V1_PRIMARIES_DISPLAY_P3 ||
                    d->primaries_named == WP_COLOR_MANAGER_V1_PRIMARIES_DCI_P3) &&
                   !out_is_hdr10 && !out_is_p3) {
            prim_mode = 2;
        }
    }

    bool need_tonemap = !out_is_hdr10 && (tf_mode == 1 || tf_mode == 2 || prim_mode != 0);
    struct wlr_texture *src_tex = (need_tonemap && csurf) ? wlr_surface_get_texture(csurf) : nullptr;
    if (!need_tonemap || !src_tex) {
        bool was_active = view->tonemap_active;
        view->tonemap_active = false;
        wlr_scene_buffer_set_buffer(view->tonemap_buf, nullptr);
        wlr_scene_node_set_enabled(&view->tonemap_buf->node, false);
        if (was_active) {
            publish_color_state_ipc(view->server, csurf);
        }
        return;
    }

    float peak_nits = (d && d->max_cll >= 250) ? (float)d->max_cll : 1000.0f;
    float peak_rel = fmaxf(peak_nits / 203.0f, 1.5f);
    struct wlr_buffer *tm_buf = nullptr;
#if defined(DTWM_HAVE_WLR_GLES2_H) && defined(DTWM_HAVE_WLR_EGL_H)
    tm_buf = tonemap_via_gles2_shader(view->server, src_tex, tf_mode, prim_mode, peak_rel);
    if (tm_buf) {
        snprintf(
            view->server->last_tonemap_backend,
            sizeof(view->server->last_tonemap_backend),
            "gles2_shader"
        );
    }
#endif
    if (!tm_buf) {
        tm_buf = tonemap_via_cpu_lut(src_tex, tf_mode, prim_mode, peak_rel);
        if (tm_buf) {
            snprintf(
                view->server->last_tonemap_backend,
                sizeof(view->server->last_tonemap_backend),
                "cpu_lut"
            );
            void *dp = nullptr;
            uint32_t dfmt = 0;
            size_t dstr = 0;
            if (wlr_buffer_begin_data_ptr_access(
                    tm_buf, WLR_BUFFER_DATA_PTR_ACCESS_READ, &dp, &dfmt, &dstr
                )) {
                if (dp && tm_buf->width >= 4 && tm_buf->height >= 2) {
                    const uint32_t *mrow =
                        (const uint32_t *)((const uint8_t *)dp + (size_t)(tm_buf->height / 2) * dstr);
                    view->server->last_tonemap_sample_l = mrow[tm_buf->width / 4] & 0xffffffu;
                    view->server->last_tonemap_sample_r = mrow[(tm_buf->width * 3) / 4] & 0xffffffu;
                }
                wlr_buffer_end_data_ptr_access(tm_buf);
            }
        }
    }
    if (!tm_buf) {
        view->tonemap_active = false;
        wlr_scene_node_set_enabled(&view->tonemap_buf->node, false);
        return;
    }

    int l = 0, t = 0, r = 0, b = 0;
    if (view->decorated) {
        dtwm_view_insets(view, &l, &t, &r, &b);
    }
    int tm_x = l, tm_y = t, tm_w = view->client_w, tm_h = view->client_h;
    if (csurf != root_surf) {
        double ext_s = (!view->is_native_dpi && view->external_client_scale > 0.25)
                           ? view->external_client_scale
                           : 1.0;
        tm_x = l + (int)lround((double)sub_sx * ext_s);
        tm_y = t + (int)lround((double)sub_sy * ext_s);
        if (csurf->current.width > 0 && csurf->current.height > 0) {
            tm_w = (int)lround((double)csurf->current.width * ext_s);
            tm_h = (int)lround((double)csurf->current.height * ext_s);
            if (tm_w < 1) tm_w = 1;
            if (tm_h < 1) tm_h = 1;
        }
    }
    view->tonemap_active = true;
    wlr_scene_node_set_position(&view->tonemap_buf->node, tm_x, tm_y);
    wlr_scene_buffer_set_buffer(view->tonemap_buf, tm_buf);
    wlr_scene_buffer_set_dest_size(view->tonemap_buf, tm_w, tm_h);
    wlr_scene_node_set_enabled(&view->tonemap_buf->node, true);
    wlr_buffer_drop(tm_buf);
    publish_color_state_ipc(view->server, csurf);
}

static void refresh_all_views_hdr_tonemap(DtwmServer *server) {
    if (!server) return;
    DtwmView *v;
    wl_list_for_each(v, &server->views, link) {
        if (v->mapped && v->kind == DTWM_VIEW_XDG && v->xdg_toplevel) {
            sync_surface_preferred_color_description(server, v->xdg_toplevel->base->surface);
            update_view_hdr_tonemap(v);
        }
    }
    schedule_all_outputs_frame(server);
}

static bool dtwm_apply_output_color_profile(DtwmOutput *output, const char *spec) {
    if (!output) return false;
    while (spec && isspace((unsigned char)*spec)) spec++;
    if (!spec || !spec[0] || strcasecmp(spec, "none") == 0 || strcasecmp(spec, "default") == 0) {
        if (output->color_transform) {
            wlr_color_transform_unref(output->color_transform);
            output->color_transform = nullptr;
        }
        output->color_profile_name[0] = '\0';
        if (output->wlr_output) {
            wlr_output_schedule_frame(output->wlr_output);
        }
        return true;
    }

    struct wlr_color_transform *nt = nullptr;
    if (strcasecmp(spec, "srgb") == 0) {
        nt = wlr_color_transform_init_srgb();
    } else if (profile_spec_is_display_p3(spec) || profile_spec_is_adobe_rgb(spec) ||
               profile_spec_is_hdr10(spec)) {
        size_t icc_sz = 0;
        uint8_t *icc = synthesize_builtin_icc_profile(spec, &icc_sz);
        if (icc && icc_sz > 0) {
            nt = wlr_color_transform_init_linear_to_icc(icc, icc_sz);
            free(icc);
        }
        if (!nt && profile_spec_is_hdr10(spec)) {
            /* Allow HDR10 passthrough mode even if lcms2 rejects non-monotonic PQ LUT */
            if (output->color_transform) {
                wlr_color_transform_unref(output->color_transform);
                output->color_transform = nullptr;
            }
            snprintf(output->color_profile_name, sizeof(output->color_profile_name), "hdr10");
            if (output->wlr_output) {
                wlr_output_schedule_frame(output->wlr_output);
            }
            return true;
        }
    } else {
        int fd = open(spec, O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            struct stat st;
            if (fstat(fd, &st) == 0 && st.st_size > 128 && st.st_size <= (8 * 1024 * 1024)) {
                size_t sz = (size_t)st.st_size;
                uint8_t *buf = malloc(sz);
                if (buf) {
                    size_t off = 0;
                    while (off < sz) {
                        ssize_t r = read(fd, buf + off, sz - off);
                        if (r <= 0) break;
                        off += (size_t)r;
                    }
                    if (off == sz) {
                        nt = wlr_color_transform_init_linear_to_icc(buf, sz);
                    }
                    free(buf);
                }
            }
            close(fd);
        }
    }
    if (!nt) return false;
    if (output->color_transform) {
        wlr_color_transform_unref(output->color_transform);
    }
    output->color_transform = nt;
    snprintf(output->color_profile_name, sizeof(output->color_profile_name), "%s", spec);
    if (output->wlr_output) {
        wlr_output_schedule_frame(output->wlr_output);
    }
    return true;
}

static bool scene_tree_has_enabled_child(const struct wlr_scene_tree *tree) {
    if (!tree || !tree->node.enabled) return false;
    const struct wlr_scene_node *child;
    wl_list_for_each(child, &tree->children, link) {
        if (!child->enabled) continue;
        if (child->type == WLR_SCENE_NODE_TREE) {
            const struct wlr_scene_tree *sub = wl_container_of(child, sub, node);
            if (scene_tree_has_enabled_child(sub)) return true;
        } else {
            return true;
        }
    }
    return false;
}

static void handle_output_frame(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmOutput *output = wl_container_of(listener, output, frame);
    DtwmServer *server = output->server;
    if (server && server->anim_kind != DTWM_ANIM_KIND_NONE) {
        step_window_anim(server, dtwm_now_nsec());
    }
    if (server) {
        uint32_t now_ms = dtwm_now_msec();
        DtwmView *ev;
        wl_list_for_each(ev, &server->views, link) {
            if (!ev->mapped || ev->kind != DTWM_VIEW_XDG) continue;
            if (ev->is_native_dpi) {
                if (ev->pending_native_dpi >= 48 &&
                    (now_ms - ev->pending_native_dpi_ms) >= 90u) {
                    ev->frame_dpi = ev->pending_native_dpi;
                    ev->pending_native_dpi = 0;
                    if (server->grabbed_view == ev && server->cursor_mode == DTWM_CURSOR_MOVE) {
                        reanchor_grabbed_view_for_cursor(server, ev);
                    }
                    if (ev->frame_tree) {
                        wlr_scene_node_set_position(&ev->frame_tree->node, ev->x, ev->y);
                    }
                    dtwm_view_update_frame(ev);
                    if (ev == server->focused_view) {
                        dtwm_publish_active_window_box(server);
                    }
                }
                continue;
            }
            if (server->grabbed_view != ev) {
                double target_s = external_view_target_scale(ev);
                if (apply_external_view_scale_transition(ev, target_s)) {
                    continue;
                }
            }
            dtwm_sync_external_view_scene(ev);
        }
    }
    struct wlr_scene_output *scene_output = wlr_scene_get_scene_output(server->scene, output->wlr_output);
    if (!scene_output) return;

    if (!dtwm_a11y_render_output_frame(output, scene_output)) {
        struct wlr_scene_output_state_options sopts = {
            .color_transform = output->color_transform,
        };
        const struct wlr_scene_output_state_options *sopts_ptr =
            (output->color_transform && server && server->renderer &&
             server->renderer->features.output_color_transform)
                ? &sopts
                : nullptr;
        bool committed = false;

        /* Unoccluded Fullscreen Direct KMS Scanout fast path */
        if (server && !server->session_locked && !server->overview_visible &&
            !server->menu_visible && !server->switcher_visible && !server->osd_visible &&
            !server->drag_icon_tree && !dtwm_ime_has_visible_popup(server) &&
            !output->color_transform &&
            !(output->night_light_buf && output->night_light_buf->node.enabled) &&
            dtwm_a11y_get_zoom_pct(server) == 100 &&
            !scene_tree_has_enabled_child(server->popup_tree) &&
            !scene_tree_has_enabled_child(server->layer_overlay_tree)) {
            struct wlr_box obox = {0};
            wlr_output_layout_get_box(server->output_layout, output->wlr_output, &obox);
            DtwmView *fs_view = nullptr;
            DtwmView *cand;
            wl_list_for_each(cand, &server->views, link) {
                if (!cand->mapped || cand->minimized || !cand->fullscreen) continue;
                if (!dtwm_view_visible_on_current_ws(cand)) continue;
                if (cand->x <= obox.x && cand->y <= obox.y &&
                    cand->x + cand->client_w >= obox.x + obox.width &&
                    cand->y + cand->client_h >= obox.y + obox.height) {
                    fs_view = cand;
                    break;
                }
            }
            bool layer_top_occluded = false;
            if (fs_view && fs_view->frame_tree && server->layer_top_tree &&
                fs_view->frame_tree->node.parent == server->layer_top_tree) {
                for (struct wl_list *pos = fs_view->frame_tree->node.link.next;
                     pos != &server->layer_top_tree->children;
                     pos = pos->next) {
                    struct wlr_scene_node *sib = wl_container_of(pos, sib, link);
                    if (sib->enabled) {
                        layer_top_occluded = true;
                        break;
                    }
                }
            }
            if (!layer_top_occluded && fs_view) {
                DtwmView *chk;
                wl_list_for_each(chk, &server->views, link) {
                    if (chk == fs_view) break;
                    if (!chk->mapped || chk->minimized || !dtwm_view_visible_on_current_ws(chk)) continue;
                    if (chk->kind == DTWM_VIEW_XDG && chk->xdg_toplevel && fs_view->xdg_toplevel &&
                        chk->xdg_toplevel->parent == fs_view->xdg_toplevel) {
                        layer_top_occluded = true;
                        break;
                    }
                }
            }
            if (fs_view && !layer_top_occluded && !fs_view->tonemap_active &&
                !(fs_view->modal_dim_rect && fs_view->modal_dim_rect->node.enabled) &&
                (fs_view->is_native_dpi || fabs(fs_view->external_client_scale - 1.0) < 0.01) &&
                !scene_tree_has_enabled_child(fs_view->popup_anchor_tree)) {
                struct wlr_surface *fs_surf = view_wlr_surface(fs_view);
                struct wlr_surface *scanout_surf = nullptr;
                if (fs_surf && wl_list_empty(&fs_surf->current.subsurfaces_below)) {
                    if (wl_list_empty(&fs_surf->current.subsurfaces_above)) {
                        scanout_surf = fs_surf;
                    } else if (wl_list_length(&fs_surf->current.subsurfaces_above) == 1) {
                        struct wlr_subsurface *only_sub = wl_container_of(
                            fs_surf->current.subsurfaces_above.next, only_sub, current.link
                        );
                        if (only_sub && only_sub->surface && only_sub->surface->mapped &&
                            only_sub->current.x == 0 && only_sub->current.y == 0 &&
                            only_sub->surface->current.width == obox.width &&
                            only_sub->surface->current.height == obox.height &&
                            wl_list_empty(&only_sub->surface->current.subsurfaces_below) &&
                            wl_list_empty(&only_sub->surface->current.subsurfaces_above)) {
                            scanout_surf = only_sub->surface;
                        }
                    }
                }
                if (scanout_surf && scanout_surf->buffer &&
                    scanout_surf->current.transform == output->wlr_output->transform &&
                    scanout_surf->buffer->base.width == output->wlr_output->width &&
                    scanout_surf->buffer->base.height == output->wlr_output->height) {
                    server->scanout_candidates++;
                    struct wlr_output_state scanout_state;
                    wlr_output_state_init(&scanout_state);
                    wlr_output_state_set_buffer(&scanout_state, &scanout_surf->buffer->base);
                    bool want_tear = output_wants_tearing_flip(output);
                    if (want_tear) {
                        scanout_state.tearing_page_flip = true;
                        server->tearing_flip_attempts++;
                    }
                    bool test_ok = wlr_output_test_state(output->wlr_output, &scanout_state);
                    if (!test_ok && want_tear) {
                        scanout_state.tearing_page_flip = false;
                        test_ok = wlr_output_test_state(output->wlr_output, &scanout_state);
                    }
                    if (test_ok &&
                        wlr_output_commit_state(output->wlr_output, &scanout_state)) {
                        committed = true;
                        server->scanout_commits++;
                    } else {
                        server->scanout_fallbacks++;
                    }
                    wlr_output_state_finish(&scanout_state);
                    publish_presentation_state_ipc(server);
                }
            }
        }

        if (!committed && output_wants_tearing_flip(output)) {
            struct wlr_output_state out_state;
            wlr_output_state_init(&out_state);
            if (wlr_scene_output_build_state(scene_output, &out_state, sopts_ptr)) {
                out_state.tearing_page_flip = true;
                server->tearing_flip_attempts++;
                committed = wlr_output_commit_state(output->wlr_output, &out_state);
            }
            wlr_output_state_finish(&out_state);
            publish_presentation_state_ipc(server);
        }
        if (!committed) {
            wlr_scene_output_commit(scene_output, sopts_ptr);
        }
    }
    fifo_latch_output_frame(server);

    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    wlr_scene_output_send_frame_done(scene_output, &now);
}

static void handle_output_request_state(struct wl_listener *listener, void *data) {
    DtwmOutput *output = wl_container_of(listener, output, request_state);
    const struct wlr_output_event_request_state *ev = data;
    wlr_output_commit_state(output->wlr_output, ev->state);
}

static void handle_output_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmOutput *output = wl_container_of(listener, output, destroy);
    DtwmServer *server = output->server;
    wl_list_remove(&output->frame.link);
    wl_list_remove(&output->request_state.link);
    wl_list_remove(&output->destroy.link);
    wl_list_remove(&output->link);
    dtwm_power_display_on_output_destroy(server, output);
    dtwm_a11y_on_output_destroy(output);
    if (output->color_transform) {
        wlr_color_transform_unref(output->color_transform);
        output->color_transform = nullptr;
    }
    if (output->backdrop_buf) {
        wlr_scene_node_destroy(&output->backdrop_buf->node);
    }
    if (output->bg_rect) {
        wlr_scene_node_destroy(&output->bg_rect->node);
    }
    if (output->lock_bg_rect) {
        wlr_scene_node_destroy(&output->lock_bg_rect->node);
    }
    free(output);
    dtwm_update_front_panel(server);
    dtwm_output_mgmt_sync(server);
}

static int resolve_initial_output_dpi(const DtwmServer *server, uint32_t output_idx, const char *name) {
    if (!server) return 96;
    if (output_idx < 16 && server->initial_output_dpi[output_idx] > 0) {
        return server->initial_output_dpi[output_idx];
    }
    if (name && name[0]) {
        for (int i = 0; i < server->cli_output_dpi_count; ++i) {
            if (strcmp(server->cli_output_dpi_names[i], name) == 0 &&
                server->cli_output_dpi_vals[i] > 0) {
                return server->cli_output_dpi_vals[i];
            }
        }
        int saved = dtwm_power_display_lookup_dpi(server, name);
        if (saved > 0) {
            return saved;
        }
    }
    return 96;
}

static void handle_new_output(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, new_output);
    struct wlr_output *wlr_output = data;

    wlr_output_init_render(wlr_output, server->allocator, server->renderer);

    struct wlr_output_state state;
    wlr_output_state_init(&state);
    wlr_output_state_set_enabled(&state, true);
    struct wlr_output_mode *mode = wlr_output_preferred_mode(wlr_output);
    if (mode) {
        wlr_output_state_set_mode(&state, mode);
    } else if (!wlr_output->current_mode) {
        wlr_output_state_set_custom_mode(&state, 1280, 900, 60000);
    }
    wlr_output_state_set_scale(&state, 1.0f);
    wlr_output_commit_state(wlr_output, &state);
    wlr_output_state_finish(&state);

    DtwmOutput *output = calloc(1, sizeof(*output));
    output->server = server;
    output->wlr_output = wlr_output;
    output->output_idx = server->next_output_idx++;
    output->dpi = resolve_initial_output_dpi(server, output->output_idx, wlr_output->name);
    {
        const char *icc_env = getenv("DTWM_ICC_PROFILE");
        const char *saved_cp =
            (wlr_output && wlr_output->name)
                ? dtwm_power_display_lookup_color_profile(server, wlr_output->name)
                : nullptr;
        if (icc_env && icc_env[0]) {
            (void)dtwm_apply_output_color_profile(output, icc_env);
        } else if (saved_cp && saved_cp[0]) {
            (void)dtwm_apply_output_color_profile(output, saved_cp);
        }
    }

    output->frame.notify = handle_output_frame;
    wl_signal_add(&wlr_output->events.frame, &output->frame);
    output->request_state.notify = handle_output_request_state;
    wl_signal_add(&wlr_output->events.request_state, &output->request_state);
    output->destroy.notify = handle_output_destroy;
    wl_signal_add(&wlr_output->events.destroy, &output->destroy);

    int next_x = 0;
    {
        DtwmOutput *prev_out;
        wl_list_for_each(prev_out, &server->outputs, link) {
            if (prev_out->wlr_output && prev_out->wlr_output->enabled) {
                struct wlr_box pbox = {0};
                wlr_output_layout_get_box(server->output_layout, prev_out->wlr_output, &pbox);
                if (pbox.x + pbox.width > next_x) {
                    next_x = pbox.x + pbox.width;
                }
            }
        }
    }

    wl_list_insert(server->outputs.prev, &output->link);

    struct wlr_output_layout_output *l_output =
        wlr_output_layout_add(server->output_layout, wlr_output, next_x, 0);
    struct wlr_scene_output *scene_output = wlr_scene_output_create(server->scene, wlr_output);
    wlr_scene_output_layout_add_output(server->scene_layout, l_output, scene_output);

    struct wlr_box obox;
    wlr_output_layout_get_box(server->output_layout, wlr_output, &obox);
    float bg[4] = {
        (float)server->palette.desktop_bg.r,
        (float)server->palette.desktop_bg.g,
        (float)server->palette.desktop_bg.b,
        1.0f,
    };
    output->bg_rect = wlr_scene_rect_create(server->bg_tree, obox.width, obox.height, bg);
    wlr_scene_node_set_position(&output->bg_rect->node, obox.x, obox.y);

    dtwm_sync_resource_manager_dpi(server);
    dtwm_reload_cursor_theme(server, server->cursor_theme, server->cursor_size);
    dtwm_update_output_backdrop(output);
    dtwm_update_front_panel(server);
    dtwm_icons_relayout(server);
    dtwm_sync_xwayland_randr_dpi(server);
    dtwm_lock_sync_outputs(server);
    dtwm_output_mgmt_sync(server);
    dtwm_power_display_on_new_output(server, output);
}

/* --- XDG Toplevels & Decorations --- */
static void place_initial_view(DtwmView *view) {
    DtwmServer *server = view->server;
    int idx = 0;
    DtwmView *it;
    wl_list_for_each(it, &server->views, link) {
        if (it != view && view_is_normal_app(it)) {
            idx++;
        }
    }
    struct wlr_box obox;
    dtwm_get_usable_output_box(server, server->cursor->x, server->cursor->y, &obox);
    DtwmMetrics m = dtwm_metrics_for_dpi(
        dtwm_output_dpi_at(server, obox.x + obox.width * 0.5, obox.y + obox.height * 0.5)
    );
    bool left_icons = !server->use_icon_box &&
                      (server->icon_placement == DTWM_ICON_PLACE_TOP_LEFT ||
                       server->icon_placement == DTWM_ICON_PLACE_BOTTOM_LEFT);
    int left_margin = (int)lround((left_icons ? 104.0 : 48.0) * m.scale);
    int step_x = (int)lround(36.0 * m.scale);
    int step_y = (int)lround(32.0 * m.scale);
    view->x = obox.x + left_margin + (idx % 6) * step_x;
    view->y = obox.y + step_x + (idx % 6) * step_y;
    if (view->frame_tree) {
        wlr_scene_node_set_position(&view->frame_tree->node, view->x, view->y);
    }
}

static void xdg_toplevel_map(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, map);
    view->mapped = true;

    struct wl_client *client = wl_resource_get_client(view->xdg_toplevel->resource);
    if (wl_client_is_native_dpi(view->server, client)) {
        view->is_native_dpi = true;
        view->external_client_scale = 1.0;
    } else {
        view->external_client_scale = external_view_target_scale(view);
        notify_surface_tree_scale(view->xdg_toplevel->base->surface, view->external_client_scale);
    }

    struct wlr_box geo = view->xdg_toplevel->base->geometry;
    int lw = geo.width > 0 ? geo.width : view->xdg_toplevel->base->surface->current.width;
    int lh = geo.height > 0 ? geo.height : view->xdg_toplevel->base->surface->current.height;
    if (!view->is_native_dpi && view->external_client_scale > 0.25) {
        view->client_w = (int)lround((double)lw * view->external_client_scale);
        view->client_h = (int)lround((double)lh * view->external_client_scale);
    } else {
        view->client_w = lw;
        view->client_h = lh;
    }

    const char *app_id = view->xdg_toplevel->app_id ? view->xdg_toplevel->app_id : "";
    const char *title = view->xdg_toplevel->title ? view->xdg_toplevel->title : "";
    if (!strcmp(app_id, "coverDialog") || !strcmp(title, "coverDialog") ||
        !strcmp(app_id, "lockDialog_popup") || !strcmp(title, "lockDialog_popup")) {
        view->is_lock_dialog = true;
        view->decorated = false;
        view->has_title = false;
        view->has_resize_handles = false;
        view->has_menu_btn = false;
        view->has_min_btn = false;
        view->has_max_btn = false;
        view->workspace_mask = (1u << DTWM_MAX_WORKSPACES) - 1u;
        struct wlr_box obox = {0};
        wlr_output_layout_get_box(view->server->output_layout, nullptr, &obox);
        bool is_cover = (!strcmp(app_id, "coverDialog") || !strcmp(title, "coverDialog"));
        if (is_cover && obox.width > 0 && obox.height > 0) {
            view->x = obox.x;
            view->y = obox.y;
            view->client_w = obox.width;
            view->client_h = obox.height;
            send_xdg_toplevel_size_for_view(view, obox.width, obox.height);
        } else if (obox.width > 0 && obox.height > 0) {
            view->x = obox.x + (obox.width - view->client_w) / 2;
            view->y = obox.y + (obox.height - view->client_h) / 2;
        }
        if (view->frame_tree && view->server->lock_dialog_tree) {
            wlr_scene_node_reparent(&view->frame_tree->node, view->server->lock_dialog_tree);
            wlr_scene_node_set_position(&view->frame_tree->node, view->x, view->y);
            wlr_scene_node_set_enabled(&view->frame_tree->node, true);
        }
        dtwm_view_update_frame(view);
    dtwm_ime_update_popups(view->server);
        if (view->server->session_locked) {
            dtwm_lock_focus_surface(view->server, view->xdg_toplevel->base->surface);
        }
        return;
    }
    if (!strcmp(app_id, "dtwm-front-panel") || !strcmp(app_id, "FrontPanel")) {
        view->is_panel = true;
        view->decorated = true;
        view->has_title = false;
        view->has_resize_handles = false;
        view->has_menu_btn = false;
        view->has_min_btn = false;
        view->has_max_btn = false;
        view->workspace_mask = (1u << DTWM_MAX_WORKSPACES) - 1u;
        view->server->panel_view = view;
        if (view->frame_tree && view->server->layer_top_tree) {
            wlr_scene_node_reparent(&view->frame_tree->node, view->server->layer_top_tree);
        }
        dtwm_icons_on_view_map(view);
        dtwm_update_front_panel(view->server);
        dtwm_icons_relayout(view->server);
        dtwm_notify_panel_mapped(view->server);
        return;
    }
    if (!strncmp(app_id, "dtwm-subpanel", 13) ||
        (view->server->panel_view && view->server->panel_view->xdg_toplevel &&
         view->xdg_toplevel->parent == view->server->panel_view->xdg_toplevel)) {
        view->is_subpanel = true;
        view->subpanel_torn_off = false;
        view->decorated = true;
        view->has_title = false;
        view->has_resize_handles = false;
        view->has_menu_btn = false;
        view->has_min_btn = false;
        view->has_max_btn = false;
        view->workspace_mask = (1u << DTWM_MAX_WORKSPACES) - 1u;
        if (view->frame_tree && view->server->layer_top_tree) {
            wlr_scene_node_reparent(&view->frame_tree->node, view->server->layer_top_tree);
        }
        int outer_w = 0, outer_h = 0;
        dtwm_view_outer_size(view, &outer_w, &outer_h);
        int rel_x = 0;
        bool has_rel_x = (!strncmp(app_id, "dtwm-subpanel:", 14) &&
                          sscanf(app_id + 14, "%d", &rel_x) == 1);
        int base_px = view->server->panel_x > 0 ? view->server->panel_x : 0;
        if (has_rel_x) {
            view->x = base_px + rel_x;
        } else {
            view->x = base_px > 0 ? base_px : 120;
        }
        struct wlr_box obox = {0};
        wlr_output_layout_get_box(view->server->output_layout, nullptr, &obox);
        if (obox.width > 0 && outer_w > 0) {
            if (view->x + outer_w > obox.x + obox.width) {
                view->x = obox.x + obox.width - outer_w;
            }
            if (view->x < obox.x) {
                view->x = obox.x;
            }
        }
        int py = (view->server->panel_h > 0) ? view->server->panel_y : 640;
        view->y = py - outer_h;
        if (view->y < 0) view->y = 0;
        wlr_scene_node_set_position(&view->frame_tree->node, view->x, view->y);
        wlr_scene_node_set_enabled(&view->frame_tree->node, true);
        dtwm_view_update_frame(view);
    dtwm_ime_update_popups(view->server);
        focus_view(view->server, view, view->xdg_toplevel->base->surface);
        return;
    }

    view->workspace_mask = 1u << view->server->current_workspace;
    place_initial_view(view);
    if (view->server->greeter_mode) {
        struct wlr_box obox = {0};
        wlr_output_layout_get_box(view->server->output_layout, nullptr, &obox);
        if (obox.width > 0 && obox.height > 0 &&
            view->client_w >= obox.width && view->client_h >= obox.height) {
            /* dtgreet's full-screen native Wayland login_shell maps frameless at (0, 0) */
            view->decorated = false;
            view->has_title = false;
            view->has_resize_handles = false;
            view->has_menu_btn = false;
            view->has_min_btn = false;
            view->has_max_btn = false;
            view->x = obox.x;
            view->y = obox.y;
            if (view->frame_tree) {
                wlr_scene_node_set_position(&view->frame_tree->node, view->x, view->y);
            }
        }
    }
    try_apply_wayland_session_rule(view);
    dtwm_toplevel_drag_on_view_mapped(view);
    if (view->xdg_toplevel->requested.fullscreen) {
        view_set_fullscreen(view, true);
    }
    if (view_check_xdg_dialog_modal(view)) {
        if (!view->modal_saved_btns_valid) {
            view->modal_has_min_saved = view->has_min_btn;
            view->modal_has_max_saved = view->has_max_btn;
            view->modal_saved_btns_valid = true;
        }
        view->is_modal_dialog = true;
        view->has_min_btn = false;
        view->has_max_btn = false;
        center_modal_view_on_parent(view);
    }
    sync_surface_preferred_color_description(view->server, view->xdg_toplevel->base->surface);
    if (view->is_native_dpi) {
        view->frame_dpi = dtwm_view_target_dpi(view);
        view->pending_native_dpi = 0;
        dtwm_notify_native_dpi_view_pos(view, false);
    }
    wlr_scene_node_set_enabled(
        &view->frame_tree->node, !view->minimized && dtwm_view_visible_on_current_ws(view)
    );
    dtwm_view_update_frame(view);
    dtwm_ime_update_popups(view->server);
    update_view_hdr_tonemap(view);
    sync_all_modal_dialogs(view->server);
    dtwm_icons_on_view_map(view);
    dtwm_foreign_toplevel_sync(view);
    bool had_activation = view->pending_activation;
    view->pending_activation = false;
    bool prevent_steal = false;
    if (!had_activation && view->server->focused_view &&
        view->server->focused_view != view && view->server->focused_view->mapped &&
        !view->server->focused_view->is_panel && !view->server->focused_view->is_subpanel &&
        view->server->last_typing_view == view->server->focused_view &&
        view->server->last_typing_ms != 0 &&
        (uint32_t)(dtwm_now_msec() - view->server->last_typing_ms) <= 2500u) {
        bool is_transient_of_focused =
            (view->server->focused_view->kind == DTWM_VIEW_XDG &&
             view->xdg_toplevel->parent != nullptr &&
             view->xdg_toplevel->parent == view->server->focused_view->xdg_toplevel);
        struct wl_client *new_cli = wl_resource_get_client(view->xdg_toplevel->resource);
        struct wl_client *foc_cli =
            (view->server->focused_view->kind == DTWM_VIEW_XDG &&
             view->server->focused_view->xdg_toplevel)
                ? wl_resource_get_client(view->server->focused_view->xdg_toplevel->resource)
                : nullptr;
        if (!is_transient_of_focused && new_cli != foc_cli &&
            strcasecmp(app_id, "ck-launch") != 0) {
            prevent_steal = true;
        }
    }
    if (view->server->pending_activation_tokens == 0 || had_activation) {
        dtwm_notify_panel_busy_stop(view->server);
    }
    if (dtwm_view_visible_on_current_ws(view)) {
        if (view->server->seat && view->server->seat->drag != nullptr) {
            /* Preserve active Wayland DnD pointer/keyboard grabs when a torn-off
             * xdg-toplevel-drag-v1 window maps mid-drag; focus transfers on drop. */
        } else if (!prevent_steal) {
            focus_view(view->server, view, view->xdg_toplevel->base->surface);
        } else if (view->frame_tree && view->server->focused_view->frame_tree) {
            wlr_scene_node_place_below(
                &view->frame_tree->node, &view->server->focused_view->frame_tree->node
            );
        }
    }
    if (view->server->overview_visible) {
        dtwm_overview_refresh(view->server);
    }
}

static void xdg_toplevel_unmap(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, unmap);
    clear_split_resize_peer(view->server, view);
    if (view == view->server->grabbed_view) {
        finish_split_resize_peers(view->server);
        hide_wireframe_outline(view->server);
        update_snap_preview(view->server, DTWM_SNAP_NONE, nullptr);
        view->server->cursor_mode = DTWM_CURSOR_PASSTHROUGH;
        view->server->grabbed_view = nullptr;
    }
    if (view == view->server->menu_target) {
        close_window_menu(view->server);
    }
    if (view == view->server->focused_view) {
        clear_active_focus(view->server);
    }
    if (view == view->server->last_title_click_view) {
        view->server->last_title_click_view = nullptr;
    }
    if (view == view->server->last_menu_btn_view) {
        view->server->last_menu_btn_view = nullptr;
    }
    if (view == view->server->pressed_btn_view) {
        view->server->pressed_btn_view = nullptr;
        view->server->pressed_btn_part = DTWM_PART_NONE;
    }
    if (view == view->server->last_typing_view) {
        view->server->last_typing_view = nullptr;
        view->server->last_typing_ms = 0;
    }
    if (view == view->server->input_escaped_view) {
        view->server->input_escaped_view = nullptr;
    }
    view->mapped = false;
    view->tonemap_active = false;
    if (view->tonemap_buf) {
        wlr_scene_buffer_set_buffer(view->tonemap_buf, nullptr);
        wlr_scene_node_set_enabled(&view->tonemap_buf->node, false);
    }
    sync_input_capture_for_focused_view(view->server, false);
    view->pending_activation = false;
    view->has_pending_geom = false;
    view->pending_pos_set = false;
    view->resize_inflight = false;
    view->has_queued_resize = false;
    view->active_resize_edges = 0;
    view->pending_resize_serial = 0;
    wlr_scene_node_set_enabled(&view->frame_tree->node, false);
    sync_all_modal_dialogs(view->server);
    dtwm_overview_on_view_gone(view->server, view);
    dtwm_foreign_toplevel_destroy(view);
    dtwm_icons_on_view_unmap_or_destroy(view, false);
}

static void xdg_toplevel_commit(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, commit);
    struct wl_client *client = wl_resource_get_client(view->xdg_toplevel->resource);
    if (!view->is_native_dpi && wl_client_is_native_dpi(view->server, client)) {
        view->is_native_dpi = true;
        view->external_client_scale = 1.0;
    }
    if (view->xdg_toplevel->base->initial_commit) {
        sync_surface_preferred_color_description(view->server, view->xdg_toplevel->base->surface);
        if (!view->is_native_dpi) {
            view->external_client_scale = external_view_target_scale(view);
            notify_surface_tree_scale(view->xdg_toplevel->base->surface, view->external_client_scale);
            dtwm_sync_external_view_scene(view);
        } else {
            view->frame_dpi = dtwm_view_target_dpi(view);
        }
        wlr_xdg_toplevel_set_wm_capabilities(
            view->xdg_toplevel,
            WLR_XDG_TOPLEVEL_WM_CAPABILITIES_WINDOW_MENU |
                WLR_XDG_TOPLEVEL_WM_CAPABILITIES_MAXIMIZE |
                WLR_XDG_TOPLEVEL_WM_CAPABILITIES_MINIMIZE |
                WLR_XDG_TOPLEVEL_WM_CAPABILITIES_FULLSCREEN
        );
        wlr_xdg_toplevel_set_size(view->xdg_toplevel, 0, 0);
        return;
    }
    if (view->mapped) {
        struct wlr_surface *csurf = view->xdg_toplevel->base->surface;
        if (csurf && wlr_surface_get_image_description_v1_data(csurf)) {
            publish_color_state_ipc(view->server, csurf);
        }
        uint32_t acked = view->xdg_toplevel->base->current.configure_serial;
        bool active_resize = view_in_active_resize(view->server, view);
        bool serial_settled =
            (view->pending_resize_serial == 0 || acked >= view->pending_resize_serial);

        /* Adopt newly committed client dimensions synchronously with the buffer
         * commit so the CDE bevel frame and surface clip always match the
         * visible client buffer without overhang or gaps. */
        struct wlr_box geo = view->xdg_toplevel->base->geometry;
        int lw = geo.width > 0 ? geo.width : view->xdg_toplevel->base->surface->current.width;
        int lh = geo.height > 0 ? geo.height : view->xdg_toplevel->base->surface->current.height;
        int nw = lw;
        int nh = lh;
        if (!view->is_native_dpi && view->external_client_scale > 0.25) {
            nw = (int)lround((double)lw * view->external_client_scale);
            nh = (int)lround((double)lh * view->external_client_scale);
        }
        if (!view->is_lock_dialog && nw > 0 && nh > 0 &&
            (nw != view->client_w || nh != view->client_h) &&
            (active_resize || view->active_resize_edges != 0 || serial_settled)) {
            bool native_dpi_rescaled = false;
            if (view->is_native_dpi) {
                int target_dpi = view->pending_native_dpi >= 48
                                     ? view->pending_native_dpi
                                     : dtwm_view_target_dpi(view);
                if (target_dpi != view->frame_dpi) {
                    native_dpi_rescaled = true;
                }
                view->frame_dpi = target_dpi;
                view->pending_native_dpi = 0;
            }
            int nx = view->x;
            int ny = view->y;
            if (view->active_resize_edges & WLR_EDGE_LEFT) {
                nx = view->resize_anchor_right - nw;
            }
            if (view->active_resize_edges & WLR_EDGE_TOP) {
                ny = view->resize_anchor_bottom - nh;
            }
            view->x = nx;
            view->y = ny;
            view->client_w = nw;
            view->client_h = nh;
            if (native_dpi_rescaled &&
                view->server->grabbed_view == view &&
                view->server->cursor_mode == DTWM_CURSOR_MOVE) {
                reanchor_grabbed_view_for_cursor(view->server, view);
            }
            if (view->frame_tree) {
                wlr_scene_node_set_position(&view->frame_tree->node, view->x, view->y);
            }
            dtwm_view_update_frame(view);
    dtwm_ime_update_popups(view->server);
            if (view == view->server->focused_view) {
                dtwm_publish_active_window_box(view->server);
            }
        } else if (!view->is_native_dpi) {
            dtwm_sync_external_view_scene(view);
        }

        if (serial_settled && view->pending_resize_serial != 0) {
            view->pending_resize_serial = 0;
        }
        if (view->resize_inflight && serial_settled) {
            view->resize_inflight = false;
            if (view->has_queued_resize) {
                view_dispatch_queued_resize(view, true);
            } else if (!active_resize) {
                view->active_resize_edges = 0;
            }
        } else if (!active_resize && !view->resize_inflight && !view->has_queued_resize &&
                   serial_settled) {
            view->active_resize_edges = 0;
        }
        if (view->client_bg_rect) {
            wlr_scene_node_set_enabled(
                &view->client_bg_rect->node, dtwm_view_wants_opaque_client_bg(view)
            );
        }
        update_view_hdr_tonemap(view);
        dtwm_overview_update_live_thumb_for_view(view);
        if (csurf && wlr_surface_get_image_description_v1_data(csurf)) {
            publish_color_state_ipc(view->server, csurf);
        }
    }
}

static void xdg_toplevel_set_title(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, set_title);
    if (view->mapped) {
        dtwm_view_update_frame(view);
    dtwm_ime_update_popups(view->server);
        dtwm_icons_update_view(view);
        dtwm_foreign_toplevel_sync(view);
    }
}

static void xdg_toplevel_set_app_id(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, set_app_id);
    if (view->mapped) {
        if (!view->session_rule_applied) {
            try_apply_wayland_session_rule(view);
        }
        dtwm_icons_update_view(view);
        dtwm_foreign_toplevel_sync(view);
    }
}

static void xdg_toplevel_request_move(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, request_move);
    begin_interactive(view, DTWM_CURSOR_MOVE, 0);
}

static void xdg_toplevel_request_resize(struct wl_listener *listener, void *data) {
    DtwmView *view = wl_container_of(listener, view, request_resize);
    struct wlr_xdg_toplevel_resize_event *ev = data;
    begin_interactive(view, DTWM_CURSOR_RESIZE, ev->edges);
}

static void xdg_toplevel_request_maximize(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, request_maximize);
    if (view->xdg_toplevel->base->initialized) {
        view_set_maximized(view, view->xdg_toplevel->requested.maximized);
        wlr_xdg_surface_schedule_configure(view->xdg_toplevel->base);
    }
}

static void xdg_toplevel_request_fullscreen(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, request_fullscreen);
    if (view->xdg_toplevel->base->initialized) {
        view_set_fullscreen(view, view->xdg_toplevel->requested.fullscreen);
        wlr_xdg_surface_schedule_configure(view->xdg_toplevel->base);
    }
}

static void xdg_toplevel_request_minimize(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, request_minimize);
    view_set_minimized(view, true);
}

static void xdg_toplevel_set_parent(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, set_parent);
    if (!view || !view->server) return;
    if (view->xdg_toplevel && view->xdg_toplevel->parent && view->frame_tree &&
        view->server->layer_top_tree) {
        DtwmView *pv;
        wl_list_for_each(pv, &view->server->views, link) {
            if (pv->kind == DTWM_VIEW_XDG && pv->xdg_toplevel == view->xdg_toplevel->parent &&
                pv->fullscreen) {
                wlr_scene_node_reparent(&view->frame_tree->node, view->server->layer_top_tree);
                wlr_scene_node_raise_to_top(&view->frame_tree->node);
                break;
            }
        }
    }
    if (view->is_modal_dialog || view_check_xdg_dialog_modal(view)) {
        if (view->mapped) {
            center_modal_view_on_parent(view);
        }
        sync_all_modal_dialogs(view->server);
    }
}

static void xdg_toplevel_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, destroy);
    DtwmServer *server = view->server;
    view->mapped = false;
    view->tonemap_active = false;
    if (view->tonemap_buf) {
        wlr_scene_buffer_set_buffer(view->tonemap_buf, nullptr);
        wlr_scene_node_set_enabled(&view->tonemap_buf->node, false);
    }
    dtwm_anim_cancel_for_view(server, view);
    clear_split_resize_peer(server, view);
    dtwm_overview_on_view_gone(server, view);
    if (view == server->focused_view) {
        server->focused_view = nullptr;
    }
    if (view == server->menu_target) {
        close_window_menu(server);
    }
    if (view == server->last_title_click_view) {
        server->last_title_click_view = nullptr;
    }
    if (view == server->last_menu_btn_view) {
        server->last_menu_btn_view = nullptr;
    }
    if (view == server->pressed_btn_view) {
        server->pressed_btn_view = nullptr;
        server->pressed_btn_part = DTWM_PART_NONE;
    }
    if (view == server->last_typing_view) {
        server->last_typing_view = nullptr;
        server->last_typing_ms = 0;
    }
    wl_list_remove(&view->map.link);
    wl_list_remove(&view->unmap.link);
    wl_list_remove(&view->commit.link);
    wl_list_remove(&view->destroy.link);
    wl_list_remove(&view->request_move.link);
    wl_list_remove(&view->request_resize.link);
    wl_list_remove(&view->request_maximize.link);
    wl_list_remove(&view->request_fullscreen.link);
    wl_list_remove(&view->request_minimize.link);
    wl_list_remove(&view->set_title.link);
    wl_list_remove(&view->set_app_id.link);
    wl_list_remove(&view->set_parent.link);
    wl_list_remove(&view->link);
    sync_all_modal_dialogs(server);
    dtwm_foreign_toplevel_destroy(view);
    dtwm_icons_on_view_unmap_or_destroy(view, true);
    if (view->frame_tree) {
        wlr_scene_node_destroy(&view->frame_tree->node);
    }
    free(view);
    if (server && server->pointer_buttons_down == 0 &&
        server->seat && server->seat->drag == nullptr) {
        dtwm_recheck_cursor_focus(server);
    }
}

static void handle_new_xdg_toplevel(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, new_xdg_toplevel);
    struct wlr_xdg_toplevel *toplevel = data;

    DtwmView *view = calloc(1, sizeof(*view));
    view->server = server;
    view->kind = DTWM_VIEW_XDG;
    view->xdg_toplevel = toplevel;
    view->decorated = true;
    view->has_title = true;
    view->has_resize_handles = true;
    view->has_menu_btn = true;
    view->has_min_btn = true;
    view->has_max_btn = true;
    view->workspace_mask = 1u << server->current_workspace;
    struct wl_client *client = wl_resource_get_client(toplevel->resource);
    if (server->security_context_mgr) {
        const struct wlr_security_context_v1_state *sec =
            wlr_security_context_manager_v1_lookup_client(server->security_context_mgr, client);
        if (sec) {
            view->is_sandboxed = true;
            if (sec->sandbox_engine) {
                snprintf(view->sandbox_engine, sizeof(view->sandbox_engine), "%s", sec->sandbox_engine);
            }
            if (sec->app_id) {
                snprintf(view->sandbox_app_id, sizeof(view->sandbox_app_id), "%s", sec->app_id);
            }
        }
    }
    view->is_native_dpi = wl_client_is_native_dpi(server, client);
    view->external_client_scale = view->is_native_dpi ? 1.0 : external_view_target_scale(view);

    view_init_frame_scene_nodes(view, server->workspace_tree, toplevel->base, nullptr);
    wlr_scene_node_set_enabled(&view->frame_tree->node, false);

    struct wlr_surface *surf = toplevel->base->surface;
    if (!view->is_native_dpi) {
        notify_surface_tree_scale(surf, view->external_client_scale);
        dtwm_sync_external_view_scene(view);
    }
    view->map.notify = xdg_toplevel_map;
    wl_signal_add(&surf->events.map, &view->map);
    view->unmap.notify = xdg_toplevel_unmap;
    wl_signal_add(&surf->events.unmap, &view->unmap);
    view->commit.notify = xdg_toplevel_commit;
    wl_signal_add(&surf->events.commit, &view->commit);
    view->destroy.notify = xdg_toplevel_destroy;
    wl_signal_add(&toplevel->events.destroy, &view->destroy);

    view->request_move.notify = xdg_toplevel_request_move;
    wl_signal_add(&toplevel->events.request_move, &view->request_move);
    view->request_resize.notify = xdg_toplevel_request_resize;
    wl_signal_add(&toplevel->events.request_resize, &view->request_resize);
    view->request_maximize.notify = xdg_toplevel_request_maximize;
    wl_signal_add(&toplevel->events.request_maximize, &view->request_maximize);
    view->request_fullscreen.notify = xdg_toplevel_request_fullscreen;
    wl_signal_add(&toplevel->events.request_fullscreen, &view->request_fullscreen);
    view->request_minimize.notify = xdg_toplevel_request_minimize;
    wl_signal_add(&toplevel->events.request_minimize, &view->request_minimize);
    view->set_title.notify = xdg_toplevel_set_title;
    wl_signal_add(&toplevel->events.set_title, &view->set_title);
    view->set_app_id.notify = xdg_toplevel_set_app_id;
    wl_signal_add(&toplevel->events.set_app_id, &view->set_app_id);
    view->set_parent.notify = xdg_toplevel_set_parent;
    wl_signal_add(&toplevel->events.set_parent, &view->set_parent);

    wl_list_insert(&server->views, &view->link);
}

/* XDG Popups */
static void xdg_popup_unconstrain(DtwmPopup *popup) {
    if (!popup || !popup->xdg_popup || !popup->server) {
        return;
    }
    struct wlr_box obox;
    double rx = popup->server->cursor ? popup->server->cursor->x : 0.0;
    double ry = popup->server->cursor ? popup->server->cursor->y : 0.0;
    if (popup->owner_view) {
        rx = popup->owner_view->x + popup->owner_view->client_w * 0.5;
        ry = popup->owner_view->y + popup->owner_view->client_h * 0.5;
    }
    get_primary_output_box(popup->server, rx, ry, &obox);
    if (popup->owner_view) {
        int l = 0, t = 0, r = 0, b = 0;
        dtwm_view_insets(popup->owner_view, &l, &t, &r, &b);
        double s = (!popup->owner_view->is_native_dpi &&
                    popup->owner_view->external_client_scale > 0.25)
                       ? popup->owner_view->external_client_scale
                       : 1.0;
        struct wlr_box rel = {
            .x = (int)lround((double)(obox.x - (popup->owner_view->x + l)) / s),
            .y = (int)lround((double)(obox.y - (popup->owner_view->y + t)) / s),
            .width = (int)lround((double)obox.width / s),
            .height = (int)lround((double)obox.height / s),
        };
        wlr_xdg_popup_unconstrain_from_box(popup->xdg_popup, &rel);
        return;
    }
    wlr_xdg_popup_unconstrain_from_box(popup->xdg_popup, &obox);
}

static void xdg_popup_commit(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmPopup *popup = wl_container_of(listener, popup, commit);
    if (popup->xdg_popup->base->initial_commit) {
        xdg_popup_unconstrain(popup);
    }
    if (popup->owner_view && !popup->owner_view->is_native_dpi) {
        notify_surface_tree_scale(
            popup->xdg_popup->base->surface, popup->owner_view->external_client_scale
        );
        dtwm_sync_external_view_scene(popup->owner_view);
    }
}

static void xdg_popup_reposition(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmPopup *popup = wl_container_of(listener, popup, reposition);
    xdg_popup_unconstrain(popup);
    if (popup->owner_view && !popup->owner_view->is_native_dpi) {
        dtwm_sync_external_view_scene(popup->owner_view);
    }
}

static void xdg_popup_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmPopup *popup = wl_container_of(listener, popup, destroy);
    wl_list_remove(&popup->link);
    wl_list_remove(&popup->commit.link);
    wl_list_remove(&popup->reposition.link);
    wl_list_remove(&popup->destroy.link);
    free(popup);
}

static void handle_new_xdg_popup(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, new_xdg_popup);
    struct wlr_xdg_popup *xdg_popup = data;

    DtwmPopup *popup = calloc(1, sizeof(*popup));
    popup->server = server;
    popup->xdg_popup = xdg_popup;
    wl_list_insert(&server->popups, &popup->link);

    struct wlr_scene_tree *parent_tree = server->popup_tree;
    if (xdg_popup->parent) {
        struct wlr_xdg_surface *parent_xdg = wlr_xdg_surface_try_from_wlr_surface(xdg_popup->parent);
        if (parent_xdg && parent_xdg->data) {
            parent_tree = parent_xdg->data;
        }
    }
    struct wlr_scene_tree *walk = parent_tree;
    while (walk && !walk->node.data) {
        walk = walk->node.parent;
    }
    if (walk && walk->node.data) {
        popup->owner_view = walk->node.data;
    }
    popup->scene_tree = wlr_scene_xdg_surface_create(parent_tree, xdg_popup->base);
    xdg_popup->base->data = popup->scene_tree;
    if (popup->owner_view && !popup->owner_view->is_native_dpi) {
        notify_surface_tree_scale(
            xdg_popup->base->surface, popup->owner_view->external_client_scale
        );
        dtwm_sync_external_view_scene(popup->owner_view);
    }

    popup->commit.notify = xdg_popup_commit;
    wl_signal_add(&xdg_popup->base->surface->events.commit, &popup->commit);
    popup->reposition.notify = xdg_popup_reposition;
    wl_signal_add(&xdg_popup->events.reposition, &popup->reposition);
    popup->destroy.notify = xdg_popup_destroy;
    wl_signal_add(&xdg_popup->events.destroy, &popup->destroy);
}

/* XDG Server-Side Decorations (Negotiate authentic CDE 3D bevels for Wayland clients) */
static void decoration_request_mode(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmDecoration *dec = wl_container_of(listener, dec, request_mode);
    if (dec->decoration->toplevel->base->initialized) {
        wlr_xdg_toplevel_decoration_v1_set_mode(
            dec->decoration, WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE
        );
    }
}

static void decoration_surface_commit(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmDecoration *dec = wl_container_of(listener, dec, surface_commit);
    if (dec->decoration->toplevel->base->initial_commit) {
        wlr_xdg_toplevel_decoration_v1_set_mode(
            dec->decoration, WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE
        );
    }
}

static void decoration_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmDecoration *dec = wl_container_of(listener, dec, destroy);
    wl_list_remove(&dec->request_mode.link);
    wl_list_remove(&dec->surface_commit.link);
    wl_list_remove(&dec->destroy.link);
    free(dec);
}

static void handle_new_xdg_decoration(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, new_xdg_decoration);
    struct wlr_xdg_toplevel_decoration_v1 *wlr_dec = data;

    DtwmDecoration *dec = calloc(1, sizeof(*dec));
    dec->server = server;
    dec->decoration = wlr_dec;
    dec->request_mode.notify = decoration_request_mode;
    wl_signal_add(&wlr_dec->events.request_mode, &dec->request_mode);
    dec->surface_commit.notify = decoration_surface_commit;
    wl_signal_add(&wlr_dec->toplevel->base->surface->events.commit, &dec->surface_commit);
    dec->destroy.notify = decoration_destroy;
    wl_signal_add(&wlr_dec->events.destroy, &dec->destroy);

    if (wlr_dec->toplevel->base->initialized) {
        wlr_xdg_toplevel_decoration_v1_set_mode(
            wlr_dec, WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE
        );
    }
}

/* --- Focus-Stealing Prevention & Startup Tokens (xdg-activation-v1) --- */
typedef struct {
    struct wl_list link;
    DtwmServer *server;
    struct wlr_xdg_activation_token_v1 *token;
    struct wl_listener destroy;
} DtwmActivationToken;

static DtwmView *find_view_by_wlr_surface(DtwmServer *server, struct wlr_surface *surf) {
    if (!server || !surf) {
        return nullptr;
    }
    DtwmView *v;
    wl_list_for_each(v, &server->views, link) {
        if (v->kind == DTWM_VIEW_XDG && v->xdg_toplevel &&
            v->xdg_toplevel->base && v->xdg_toplevel->base->surface == surf) {
            return v;
        }
        if (v->kind == DTWM_VIEW_XWAYLAND && v->xwayland_surface &&
            v->xwayland_surface->surface == surf) {
            return v;
        }
    }
    return nullptr;
}

static void handle_activation_token_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmActivationToken *trk = wl_container_of(listener, trk, destroy);
    DtwmServer *server = trk->server;
    wl_list_remove(&trk->destroy.link);
    wl_list_remove(&trk->link);
    free(trk);
    if (server && server->pending_activation_tokens > 0) {
        server->pending_activation_tokens--;
        if (!server->shutting_down && server->pending_activation_tokens == 0) {
            dtwm_notify_panel_busy_stop(server);
        }
    }
}

static void handle_xdg_activation_new_token(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, xdg_activation_new_token);
    struct wlr_xdg_activation_token_v1 *token = data;
    if (!server || !token || server->shutting_down) {
        return;
    }
    DtwmActivationToken *trk = calloc(1, sizeof(*trk));
    if (!trk) {
        return;
    }
    trk->server = server;
    trk->token = token;
    trk->destroy.notify = handle_activation_token_destroy;
    wl_signal_add(&token->events.destroy, &trk->destroy);
    wl_list_insert(&server->activation_tokens, &trk->link);
    server->pending_activation_tokens++;
    if (server->pending_activation_tokens == 1) {
        dtwm_notify_panel_busy_start(server);
    }
}

static void handle_xdg_activation_request_activate(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, xdg_activation_request_activate);
    struct wlr_xdg_activation_v1_request_activate_event *ev = data;
    if (!server || server->shutting_down || server->session_locked || !ev || !ev->surface || !ev->token) {
        return;
    }

    DtwmView *target = find_view_by_wlr_surface(server, ev->surface);
    if (!target || target->is_desktop_pin || target->is_swallowed) {
        return;
    }

    const char *tok_app = ev->token->app_id ? ev->token->app_id : "";
    const char *tgt_app =
        (target->kind == DTWM_VIEW_XDG && target->xdg_toplevel && target->xdg_toplevel->app_id)
            ? target->xdg_toplevel->app_id
            : "";
    bool is_quick_launcher =
        (strcasecmp(tok_app, "ck-launch") == 0 || strcasecmp(tgt_app, "ck-launch") == 0 ||
         strcasecmp(tgt_app, "CkLaunch") == 0);

    /* Reject unauthenticated self-activation from an unfocused background client
     * that did not provide a valid seat input serial when another window is focused. */
    if (!is_quick_launcher && ev->token->surface != nullptr && ev->token->seat == nullptr &&
        server->focused_view != nullptr) {
        DtwmView *src_view = find_view_by_wlr_surface(server, ev->token->surface);
        if (src_view && src_view != server->focused_view &&
            !src_view->is_panel && !src_view->is_subpanel) {
            return;
        }
    }

    if (!target->mapped) {
        target->pending_activation = true;
        return;
    }

    if (target->minimized) {
        view_set_minimized(target, false);
    }
    if ((target->workspace_mask & (1u << server->current_workspace)) == 0) {
        for (uint32_t ws = 0; ws < server->num_workspaces; ++ws) {
            if (target->workspace_mask & (1u << ws)) {
                dtwm_switch_workspace(server, ws);
                break;
            }
        }
    }
    focus_view_ex(server, target, ev->surface, true);
    dtwm_notify_panel_busy_stop(server);
}

/* --- Layer Shell v1 --- */
static void arrange_layer_surface(DtwmLayerSurface *ls) {
    if (!ls->layer_surface->output) {
        return;
    }
    struct wlr_box full = {0};
    wlr_output_layout_get_box(ls->server->output_layout, ls->layer_surface->output, &full);
    struct wlr_box usable = full;
    wlr_scene_layer_surface_v1_configure(ls->scene_layer, &full, &usable);
}

static void layer_surface_commit(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmLayerSurface *ls = wl_container_of(listener, ls, commit);
    arrange_layer_surface(ls);
}

static void layer_surface_map(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmLayerSurface *ls = wl_container_of(listener, ls, map);
    arrange_layer_surface(ls);
    if (!ls->server->session_locked &&
        ls->layer_surface->current.keyboard_interactive !=
            ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE) {
        struct wlr_keyboard *kb = wlr_seat_get_keyboard(ls->server->seat);
        if (kb) {
            wlr_seat_keyboard_notify_enter(
                ls->server->seat,
                ls->layer_surface->surface,
                kb->keycodes,
                kb->num_keycodes,
                &kb->modifiers
            );
        } else {
            wlr_seat_keyboard_notify_enter(
                ls->server->seat, ls->layer_surface->surface, nullptr, 0, nullptr
            );
        }
    }
    dtwm_recheck_cursor_focus(ls->server);
}

static void layer_surface_unmap(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmLayerSurface *ls = wl_container_of(listener, ls, unmap);
    if (!ls->server->session_locked &&
        ls->server->seat->keyboard_state.focused_surface == ls->layer_surface->surface) {
        wlr_seat_keyboard_notify_clear_focus(ls->server->seat);
        if (ls->server->focused_view && ls->server->focused_view->mapped) {
            focus_view_ex(ls->server, ls->server->focused_view, nullptr, false);
        }
    }
    dtwm_recheck_cursor_focus(ls->server);
}

static void layer_surface_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmLayerSurface *ls = wl_container_of(listener, ls, destroy);
    wl_list_remove(&ls->map.link);
    wl_list_remove(&ls->unmap.link);
    wl_list_remove(&ls->commit.link);
    wl_list_remove(&ls->destroy.link);
    free(ls);
}

static void handle_new_layer_surface(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, new_layer_surface);
    struct wlr_layer_surface_v1 *wlr_ls = data;

    if (!wlr_ls->output && !wl_list_empty(&server->outputs)) {
        DtwmOutput *first = wl_container_of(server->outputs.next, first, link);
        wlr_ls->output = first->wlr_output;
    }

    struct wlr_scene_tree *parent = server->layer_top_tree;
    switch (wlr_ls->pending.layer) {
    case ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND: parent = server->layer_bg_tree; break;
    case ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM:     parent = server->layer_bottom_tree; break;
    case ZWLR_LAYER_SHELL_V1_LAYER_TOP:        parent = server->layer_top_tree; break;
    case ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY:    parent = server->layer_overlay_tree; break;
    }

    DtwmLayerSurface *ls = calloc(1, sizeof(*ls));
    ls->server = server;
    ls->layer_surface = wlr_ls;
    ls->scene_layer = wlr_scene_layer_surface_v1_create(parent, wlr_ls);

    ls->map.notify = layer_surface_map;
    wl_signal_add(&wlr_ls->surface->events.map, &ls->map);
    ls->unmap.notify = layer_surface_unmap;
    wl_signal_add(&wlr_ls->surface->events.unmap, &ls->unmap);
    ls->commit.notify = layer_surface_commit;
    wl_signal_add(&wlr_ls->surface->events.commit, &ls->commit);
    ls->destroy.notify = layer_surface_destroy;
    wl_signal_add(&wlr_ls->events.destroy, &ls->destroy);
}

/* --- Rootless XWayland Integration (Honoring _MOTIF_WM_HINTS & WM_NORMAL_HINTS) --- */
static void apply_xwayland_decorations(DtwmView *view) {
    struct wlr_xwayland_surface *xs = view->xwayland_surface;
    if (!xs || xs->override_redirect) {
        view->decorated = false;
        view->has_title = false;
        view->has_resize_handles = false;
        view->has_menu_btn = false;
        view->has_min_btn = false;
        view->has_max_btn = false;
        return;
    }
    bool no_border = (xs->decorations & WLR_XWAYLAND_SURFACE_DECORATIONS_NO_BORDER) != 0;
    bool no_title = (xs->decorations & WLR_XWAYLAND_SURFACE_DECORATIONS_NO_TITLE) != 0;
    view->decorated = !(no_border && no_title);
    view->has_title = !no_title;
    view->has_resize_handles = !no_border;
    view->has_menu_btn = !no_title;
    view->has_min_btn = !no_title;
    view->has_max_btn = !no_title;

    /* Honor full 5-field _MOTIF_WM_HINTS (MWM_DECOR_ALL / MWM_FUNC_ALL subtraction semantics) */
    DtwmServer *server = view->server;
    if (server && server->xcb_conn && server->atom_mwm_hints != XCB_ATOM_NONE &&
        xs->window_id != XCB_WINDOW_NONE) {
        xcb_get_property_cookie_t ck = xcb_get_property(
            server->xcb_conn, 0, xs->window_id, server->atom_mwm_hints, XCB_GET_PROPERTY_TYPE_ANY, 0, 5
        );
        xcb_get_property_reply_t *rep = xcb_get_property_reply(server->xcb_conn, ck, nullptr);
        if (rep) {
            if (rep->format == 32 && xcb_get_property_value_length(rep) >= 12) {
                const uint32_t *h = (const uint32_t *)xcb_get_property_value(rep);
                uint32_t flags = h[0];
                uint32_t funcs = h[1];
                uint32_t decor = h[2];

                if (flags & 0x02u /* MWM_HINTS_DECORATIONS */) {
                    const uint32_t all_d = 0x02u | 0x04u | 0x08u | 0x10u | 0x20u | 0x40u;
                    uint32_t eff_d = (decor & 0x01u /* MWM_DECOR_ALL */)
                                         ? (all_d & ~(decor & ~0x01u))
                                         : decor;
                    view->decorated = (eff_d != 0);
                    view->has_title = (eff_d & 0x08u /* MWM_DECOR_TITLE */) != 0;
                    view->has_resize_handles = (eff_d & 0x04u /* MWM_DECOR_RESIZEH */) != 0;
                    view->has_menu_btn = view->has_title && ((eff_d & 0x10u /* MWM_DECOR_MENU */) != 0);
                    view->has_min_btn = view->has_title && ((eff_d & 0x20u /* MWM_DECOR_MINIMIZE */) != 0);
                    view->has_max_btn = view->has_title && ((eff_d & 0x40u /* MWM_DECOR_MAXIMIZE */) != 0);
                }
                if (flags & 0x01u /* MWM_HINTS_FUNCTIONS */) {
                    const uint32_t all_f = 0x02u | 0x04u | 0x08u | 0x10u | 0x20u;
                    uint32_t eff_f = (funcs & 0x01u /* MWM_FUNC_ALL */)
                                         ? (all_f & ~(funcs & ~0x01u))
                                         : funcs;
                    if (!(eff_f & 0x02u /* MWM_FUNC_RESIZE */)) {
                        view->has_resize_handles = false;
                    }
                    if (!(eff_f & 0x08u /* MWM_FUNC_MINIMIZE */)) {
                        view->has_min_btn = false;
                    }
                    if (!(eff_f & 0x10u /* MWM_FUNC_MAXIMIZE */)) {
                        view->has_max_btn = false;
                    }
                }
            }
            free(rep);
        }
    }

    /* Also suppress resize handles & maximize button on fixed-size WM_NORMAL_HINTS windows */
    if (xs->size_hints) {
        const uint32_t min_max = (uint32_t)(XCB_ICCCM_SIZE_HINT_P_MIN_SIZE | XCB_ICCCM_SIZE_HINT_P_MAX_SIZE);
        if ((xs->size_hints->flags & min_max) == min_max &&
            xs->size_hints->min_width > 0 && xs->size_hints->min_height > 0 &&
            xs->size_hints->min_width == xs->size_hints->max_width &&
            xs->size_hints->min_height == xs->size_hints->max_height) {
            view->has_resize_handles = false;
            view->has_max_btn = false;
        }
    }
}

void dtwm_begin_move_panel(DtwmServer *server) {
    if (!server || !server->panel_view || !server->panel_view->mapped) return;
    begin_interactive(server->panel_view, DTWM_CURSOR_MOVE, 0);
}

static uint32_t read_dt_wm_behaviors_sync(DtwmServer *server, xcb_window_t win) {
    if (!server->xcb_conn || server->atom_dt_wm_hints == XCB_ATOM_NONE) return 0;
    xcb_get_property_cookie_t ck = xcb_get_property(
        server->xcb_conn, 0, win, server->atom_dt_wm_hints, server->atom_dt_wm_hints, 0, 8
    );
    xcb_get_property_reply_t *rep = xcb_get_property_reply(server->xcb_conn, ck, nullptr);
    if (!rep) return 0;
    uint32_t behaviors = 0;
    if (rep->format == 32 && xcb_get_property_value_length(rep) >= 12) {
        const uint32_t *vals = (const uint32_t *)xcb_get_property_value(rep);
        /* DtWmHints: [0]=flags (DtWM_HINTS_BEHAVIORS=2), [1]=functions, [2]=behaviors */
        if (vals[0] & 2u) {
            behaviors = vals[2];
        }
    }
    free(rep);
    return behaviors;
}

static void xwayland_map(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, map);
    struct wlr_xwayland_surface *xs = view->xwayland_surface;
    view->mapped = true;

    bool had_pending_pos = view->pending_pos_set;
    apply_xwayland_decorations(view);
    if (!view->has_pending_geom || view->client_w <= 0 || view->client_h <= 0) {
        view->client_w = xs->width > 0 ? xs->width : 320;
        view->client_h = xs->height > 0 ? xs->height : 240;
    }
    view->has_pending_geom = false;
    view->pending_pos_set = false;

    if (dtwm_lock_is_sm_lock_window(view->server, xs->window_id)) {
        view->is_lock_dialog = true;
        view->decorated = !xs->override_redirect;
        view->has_title = false;
        view->has_resize_handles = false;
        view->has_menu_btn = false;
        view->has_min_btn = false;
        view->has_max_btn = false;
        view->x = xs->x;
        view->y = xs->y;
        view->frame_tree = wlr_scene_subsurface_tree_create(
            view->server->lock_dialog_tree, xs->surface
        );
        view->frame_tree->node.data = view;
        wlr_scene_node_set_position(&view->frame_tree->node, xs->x, xs->y);
        if (view->server->session_locked) {
            dtwm_lock_focus_surface(view->server, xs->surface);
        }
        return;
    }

    if (xs->override_redirect) {
        if (view->server->xcb_popup_sink_win != XCB_WINDOW_NONE &&
            xs->window_id == view->server->xcb_popup_sink_win) {
            view->server->popup_sink_view = view;
            view->frame_tree = nullptr;
            return;
        }
        view->x = xs->x;
        view->y = xs->y;
        view->client_w = xs->width > 0 ? xs->width : 1;
        view->client_h = xs->height > 0 ? xs->height : 1;
        wl_list_remove(&view->link);
        wl_list_insert(&view->server->views, &view->link);
        view->frame_tree = wlr_scene_subsurface_tree_create(
            view->server->unmanaged_xwayland_tree, xs->surface
        );
        view->frame_tree->node.data = view;
        wlr_scene_node_set_position(&view->frame_tree->node, xs->x, xs->y);
        wlr_scene_node_raise_to_top(&view->frame_tree->node);
        if (view->server->pointer_buttons_down == 0 && view->server->seat->drag == nullptr) {
            dtwm_recheck_cursor_focus(view->server);
        }
        return;
    }

    uint32_t dt_behaviors = read_dt_wm_behaviors_sync(view->server, xs->window_id);
    if (dt_behaviors & (1u << 2)) {
        /* Genuine CDE Subpanel (DtWM_BEHAVIOR_SUBPANEL): starts docked & frameless
         * flush above the Front Panel, promoting to a Tool Window only when torn off! */
        view->is_subpanel = true;
        view->subpanel_torn_off = false;
        view->decorated = true;
        view->has_title = false;
        view->has_resize_handles = false;
        view->has_menu_btn = false;
        view->has_min_btn = false;
        view->has_max_btn = false;
        view->workspace_mask = (1u << DTWM_MAX_WORKSPACES) - 1u;

        view_init_frame_scene_nodes(view, view->server->layer_top_tree, nullptr, xs->surface);

        int outer_w = 0, outer_h = 0;
        dtwm_view_outer_size(view, &outer_w, &outer_h);
        view->x = xs->x;
        int py = (view->server->panel_h > 0) ? view->server->panel_y : 640;
        view->y = py - outer_h;
        if (view->y < 0) view->y = 0;
        wlr_scene_node_set_position(&view->frame_tree->node, view->x, view->y);
        dtwm_workspaces_on_xwayland_view_map(view);
        dtwm_icons_on_view_map(view);
        sync_xwayland_client_pos(view);
        dtwm_view_update_frame(view);
    dtwm_ime_update_popups(view->server);
        focus_view(view->server, view, xs->surface);
        return;
    }
    if (dt_behaviors & (1u << 1)) {
        /* Genuine CDE Main Front Panel (DtWM_BEHAVIOR_PANEL) */
        view->is_panel = true;
        view->decorated = true;
        view->has_title = false;
        view->has_resize_handles = false;
        view->has_menu_btn = false;
        view->has_min_btn = false;
        view->has_max_btn = false;
        view->workspace_mask = (1u << DTWM_MAX_WORKSPACES) - 1u;
        view->server->panel_view = view;

        view_init_frame_scene_nodes(view, view->server->layer_top_tree, nullptr, xs->surface);

        dtwm_workspaces_on_xwayland_view_map(view);
        dtwm_icons_on_view_map(view);
        dtwm_update_front_panel(view->server);
        dtwm_icons_relayout(view->server);
        dtwm_notify_panel_mapped(view->server);
        return;
    }

    if (dtwm_icons_classify_xwayland_map(view)) {
        return;
    }

    view_init_frame_scene_nodes(view, view->server->workspace_tree, nullptr, xs->surface);

    if (view->server->greeter_mode) {
        struct wlr_box obox = {0};
        wlr_output_layout_get_box(view->server->output_layout, nullptr, &obox);
        if (obox.width > 0 && obox.height > 0 &&
            view->client_w >= obox.width && view->client_h >= obox.height) {
            /* dtgreet's full-screen login_shell maps frameless at (0, 0) */
            view->decorated = false;
            view->has_title = false;
            view->has_resize_handles = false;
            view->has_menu_btn = false;
            view->has_min_btn = false;
            view->has_max_btn = false;
            view->x = 0;
            view->y = 0;
        } else {
            view->x = xs->x;
            view->y = xs->y;
        }
    } else if (had_pending_pos) {
        /* Keep view->x / view->y recorded from pre-map ConfigureRequest */
    } else if (xs->x != 0 || xs->y != 0) {
        view->x = xs->x;
        view->y = xs->y;
    } else {
        place_initial_view(view);
    }
    wlr_scene_node_set_position(&view->frame_tree->node, view->x, view->y);
    dtwm_workspaces_on_xwayland_view_map(view);
    dtwm_icons_on_view_map(view);
    wlr_scene_node_set_enabled(&view->frame_tree->node, dtwm_view_visible_on_current_ws(view));
    sync_xwayland_client_pos(view);
    dtwm_view_update_frame(view);
    dtwm_ime_update_popups(view->server);
    if (!xs->override_redirect && xs->fullscreen) {
        view_set_fullscreen(view, true);
    }
    dtwm_foreign_toplevel_sync(view);
    dtwm_notify_panel_busy_stop(view->server);
    if (dtwm_view_visible_on_current_ws(view)) {
        focus_view(view->server, view, xs->surface);
    }
    if (view->server->overview_visible) {
        dtwm_overview_refresh(view->server);
    }
}

static void xwayland_unmap(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, unmap);
    clear_split_resize_peer(view->server, view);
    if (view == view->server->grabbed_view) {
        finish_split_resize_peers(view->server);
        hide_wireframe_outline(view->server);
        update_snap_preview(view->server, DTWM_SNAP_NONE, nullptr);
        view->server->cursor_mode = DTWM_CURSOR_PASSTHROUGH;
        view->server->grabbed_view = nullptr;
    }
    if (view == view->server->menu_target) {
        close_window_menu(view->server);
    }
    if (view == view->server->focused_view) {
        clear_active_focus(view->server);
    }
    if (view == view->server->last_title_click_view) {
        view->server->last_title_click_view = nullptr;
    }
    if (view == view->server->last_menu_btn_view) {
        view->server->last_menu_btn_view = nullptr;
    }
    if (view == view->server->pressed_btn_view) {
        view->server->pressed_btn_view = nullptr;
        view->server->pressed_btn_part = DTWM_PART_NONE;
    }
    if (view == view->server->popup_sink_view) {
        view->server->popup_sink_view = nullptr;
    } else if (view->xwayland_surface && view->xwayland_surface->override_redirect &&
               view->server->xcb_conn &&
               view->server->xcb_popup_sink_win != XCB_WINDOW_NONE) {
        uint32_t stack_below = XCB_STACK_MODE_BELOW;
        xcb_configure_window(
            view->server->xcb_conn,
            view->server->xcb_popup_sink_win,
            XCB_CONFIG_WINDOW_STACK_MODE,
            &stack_below
        );
        xcb_flush(view->server->xcb_conn);
    }
    view->mapped = false;
    view->tonemap_active = false;
    if (view->tonemap_buf) {
        wlr_scene_buffer_set_buffer(view->tonemap_buf, nullptr);
        wlr_scene_node_set_enabled(&view->tonemap_buf->node, false);
    }
    view->has_pending_geom = false;
    view->pending_pos_set = false;
    view->resize_inflight = false;
    view->has_queued_resize = false;
    if (view == view->server->panel_view) {
        view->server->panel_view = nullptr;
    }
    if (view == view->server->subpanel_drag_candidate) {
        view->server->subpanel_drag_candidate = nullptr;
    }
    view->is_panel = false;
    view->is_subpanel = false;
    view->subpanel_torn_off = false;
    view->is_desktop_pin = false;
    view->is_swallowed = false;
    dtwm_overview_on_view_gone(view->server, view);
    dtwm_foreign_toplevel_destroy(view);
    dtwm_icons_on_view_unmap_or_destroy(view, false);
    if (view->frame_tree) {
        wlr_scene_node_destroy(&view->frame_tree->node);
        view->frame_tree = nullptr;
        view->client_bg_rect = nullptr;
        view->content_tree = nullptr;
        view->tonemap_buf = nullptr;
        view->modal_dim_rect = nullptr;
        view->frame_top_buf = nullptr;
        view->frame_bottom_buf = nullptr;
        view->frame_left_buf = nullptr;
        view->frame_right_buf = nullptr;
        view->popup_anchor_tree = nullptr;
    }
    if (view->server->pointer_buttons_down == 0 && view->server->seat->drag == nullptr) {
        dtwm_recheck_cursor_focus(view->server);
    }
}

static void xwayland_surface_commit(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, commit);
    if (view->mapped) {
        dtwm_overview_update_live_thumb_for_view(view);
    }
    if (!view->mapped || !view->resize_inflight) {
        return;
    }
    bool active_resize = view_in_active_resize(view->server, view);
    view->resize_inflight = false;
    if (view->has_queued_resize) {
        view_dispatch_queued_resize(view, active_resize);
    }
}

static void xwayland_associate(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, associate);
    if (!wl_list_empty(&view->map.link)) {
        wl_list_remove(&view->map.link);
    }
    if (!wl_list_empty(&view->unmap.link)) {
        wl_list_remove(&view->unmap.link);
    }
    if (!wl_list_empty(&view->commit.link)) {
        wl_list_remove(&view->commit.link);
    }
    view->map.notify = xwayland_map;
    wl_signal_add(&view->xwayland_surface->surface->events.map, &view->map);
    view->unmap.notify = xwayland_unmap;
    wl_signal_add(&view->xwayland_surface->surface->events.unmap, &view->unmap);
    view->commit.notify = xwayland_surface_commit;
    wl_signal_add(&view->xwayland_surface->surface->events.commit, &view->commit);
}

static void xwayland_dissociate(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, dissociate);
    if (!wl_list_empty(&view->map.link)) {
        wl_list_remove(&view->map.link);
        wl_list_init(&view->map.link);
    }
    if (!wl_list_empty(&view->unmap.link)) {
        wl_list_remove(&view->unmap.link);
        wl_list_init(&view->unmap.link);
    }
    if (!wl_list_empty(&view->commit.link)) {
        wl_list_remove(&view->commit.link);
        wl_list_init(&view->commit.link);
    }
}

static void xwayland_request_configure(struct wl_listener *listener, void *data) {
    DtwmView *view = wl_container_of(listener, view, request_configure);
    struct wlr_xwayland_surface_configure_event *ev = data;
    struct wlr_xwayland_surface *xs = view->xwayland_surface;

    if (!view->mapped || xs->override_redirect || view->is_swallowed) {
        if (view->is_swallowed) {
            dtwm_icons_reposition_swallowed(view->server);
            return;
        }
        if (xs->override_redirect) {
            int16_t nx = (ev->mask & XCB_CONFIG_WINDOW_X) ? ev->x : xs->x;
            int16_t ny = (ev->mask & XCB_CONFIG_WINDOW_Y) ? ev->y : xs->y;
            uint16_t nw = (ev->mask & XCB_CONFIG_WINDOW_WIDTH)
                              ? ev->width
                              : (xs->width > 0 ? xs->width : 1);
            uint16_t nh = (ev->mask & XCB_CONFIG_WINDOW_HEIGHT)
                              ? ev->height
                              : (xs->height > 0 ? xs->height : 1);
            wlr_xwayland_surface_configure(xs, nx, ny, nw, nh);
            if (view->mapped && view->frame_tree) {
                wlr_scene_node_set_position(&view->frame_tree->node, nx, ny);
            }
            return;
        }
        int nx = (ev->mask & XCB_CONFIG_WINDOW_X)
                     ? ev->x
                     : (view->pending_pos_set ? view->x : xs->x);
        int ny = (ev->mask & XCB_CONFIG_WINDOW_Y)
                     ? ev->y
                     : (view->pending_pos_set ? view->y : xs->y);
        uint16_t nw = (ev->mask & XCB_CONFIG_WINDOW_WIDTH)
                          ? ev->width
                          : (uint16_t)((view->has_pending_geom && view->client_w > 0)
                                           ? view->client_w
                                           : (xs->width > 0 ? xs->width : 1));
        uint16_t nh = (ev->mask & XCB_CONFIG_WINDOW_HEIGHT)
                          ? ev->height
                          : (uint16_t)((view->has_pending_geom && view->client_h > 0)
                                           ? view->client_h
                                           : (xs->height > 0 ? xs->height : 1));
        if (ev->mask & (XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y)) {
            view->x = nx;
            view->y = ny;
            view->pending_pos_set = true;
        }
        if (ev->mask & (XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT)) {
            view->client_w = nw;
            view->client_h = nh;
            view->has_pending_geom = true;
        }
        wlr_xwayland_surface_configure(xs, (int16_t)nx, (int16_t)ny, nw, nh);
        return;
    }
    if (view->is_panel) {
        if (ev->mask & XCB_CONFIG_WINDOW_WIDTH) view->client_w = ev->width;
        if (ev->mask & XCB_CONFIG_WINDOW_HEIGHT) view->client_h = ev->height;
        dtwm_update_front_panel(view->server);
        dtwm_icons_relayout(view->server);
        return;
    }
    if (view->is_subpanel && !view->subpanel_torn_off) {
        int outer_w = 0, outer_h = 0;
        if (ev->mask & XCB_CONFIG_WINDOW_WIDTH) view->client_w = ev->width;
        if (ev->mask & XCB_CONFIG_WINDOW_HEIGHT) view->client_h = ev->height;
        dtwm_view_outer_size(view, &outer_w, &outer_h);
        if (ev->mask & XCB_CONFIG_WINDOW_X) view->x = ev->x;
        struct wlr_output *pout = wlr_output_layout_output_at(
            view->server->output_layout, view->server->panel_x + 8, view->server->panel_y
        );
        if (pout) {
            struct wlr_box obox = {0};
            wlr_output_layout_get_box(view->server->output_layout, pout, &obox);
            if (obox.width > 0) {
                if (view->x + outer_w > obox.x + obox.width) view->x = obox.x + obox.width - outer_w;
                if (view->x < obox.x) view->x = obox.x;
            }
        }
        int py = (view->server->panel_h > 0) ? view->server->panel_y : 640;
        view->y = py - outer_h;
        if (view->y < 0) view->y = 0;
        if (view->frame_tree) {
            wlr_scene_node_set_position(&view->frame_tree->node, view->x, view->y);
        }
        sync_xwayland_client_pos(view);
        dtwm_view_update_frame(view);
    dtwm_ime_update_popups(view->server);
        return;
    }
    int l, t, r, b;
    dtwm_view_insets(view, &l, &t, &r, &b);
    int nx = (ev->mask & XCB_CONFIG_WINDOW_X) ? (ev->x - l) : view->x;
    int ny = (ev->mask & XCB_CONFIG_WINDOW_Y) ? (ev->y - t) : view->y;
    int nw = (ev->mask & XCB_CONFIG_WINDOW_WIDTH) ? ev->width : view->client_w;
    int nh = (ev->mask & XCB_CONFIG_WINDOW_HEIGHT) ? ev->height : view->client_h;
    if (ev->mask & (XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y |
                    XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT)) {
        view_apply_geometry(view, nx, ny, nw, nh);
    } else {
        sync_xwayland_client_pos(view);
    }
}

static void xwayland_request_activate(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, request_activate);
    if (view->mapped && !view->xwayland_surface->override_redirect &&
        !view->is_panel && !view->is_subpanel && !view->is_swallowed && !view->is_desktop_pin) {
        dtwm_restore_view_focus(view->server, view);
    }
}

static void xwayland_request_close(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, request_close);
    view_close(view);
}

static void xwayland_request_maximize(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, request_maximize);
    bool want = view->xwayland_surface->maximized_horz && view->xwayland_surface->maximized_vert;
    view_set_maximized(view, want);
}

static void xwayland_request_fullscreen(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, request_fullscreen);
    if (view->xwayland_surface) {
        view_set_fullscreen(view, view->xwayland_surface->fullscreen);
    }
}

static void xwayland_request_minimize(struct wl_listener *listener, void *data) {
    DtwmView *view = wl_container_of(listener, view, request_minimize);
    struct wlr_xwayland_minimize_event *ev = data;
    view_set_minimized(view, ev->minimize);
}

static void xwayland_set_title(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, set_title);
    if (view->mapped) {
        dtwm_view_update_frame(view);
    dtwm_ime_update_popups(view->server);
        dtwm_icons_update_view(view);
        dtwm_foreign_toplevel_sync(view);
    }
}

static void xwayland_set_class(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, set_app_id);
    if (view->mapped) {
        dtwm_icons_update_view(view);
        dtwm_foreign_toplevel_sync(view);
    }
}

static void xwayland_set_decorations(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, set_decorations);
    if (view->is_swallowed || view->is_desktop_pin || view->is_panel || view->is_subpanel) return;
    apply_xwayland_decorations(view);
    if (view->mapped) {
        sync_xwayland_client_pos(view);
        dtwm_view_update_frame(view);
    dtwm_ime_update_popups(view->server);
    }
}

static void xwayland_set_hints(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, set_hints);
    if (view->is_swallowed || view->is_desktop_pin || view->is_panel || view->is_subpanel) return;
    apply_xwayland_decorations(view);
    if (view->mapped) {
        sync_xwayland_client_pos(view);
        dtwm_view_update_frame(view);
    dtwm_ime_update_popups(view->server);
        dtwm_icons_update_view(view);
    }
}

static void xwayland_set_geometry(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, set_geometry);
    struct wlr_xwayland_surface *xs = view->xwayland_surface;
    if (!xs) {
        return;
    }
    if (xs->override_redirect || view->is_lock_dialog) {
        view->x = xs->x;
        view->y = xs->y;
        if (xs->width > 0) view->client_w = xs->width;
        if (xs->height > 0) view->client_h = xs->height;
        if (view->mapped && view->frame_tree) {
            wlr_scene_node_set_position(&view->frame_tree->node, xs->x, xs->y);
            if (xs->override_redirect && !view->is_lock_dialog) {
                wlr_scene_node_raise_to_top(&view->frame_tree->node);
                if (view->server->pointer_buttons_down == 0 &&
                    view->server->seat->drag == nullptr) {
                    dtwm_recheck_cursor_focus(view->server);
                }
            }
        }
    }
}

static void xwayland_set_override_redirect(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, set_override_redirect);
    struct wlr_xwayland_surface *xs = view->xwayland_surface;
    if (!xs) {
        return;
    }
    apply_xwayland_decorations(view);
    if (view->mapped && xs->surface) {
        xwayland_unmap(&view->unmap, nullptr);
        xwayland_map(&view->map, nullptr);
    }
}

static void xwayland_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmView *view = wl_container_of(listener, view, destroy);
    DtwmServer *server = view->server;
    view->mapped = false;
    view->tonemap_active = false;
    if (view->tonemap_buf) {
        wlr_scene_buffer_set_buffer(view->tonemap_buf, nullptr);
        wlr_scene_node_set_enabled(&view->tonemap_buf->node, false);
    }
    dtwm_anim_cancel_for_view(server, view);
    clear_split_resize_peer(server, view);
    dtwm_overview_on_view_gone(server, view);
    if (view == server->grabbed_view) {
        finish_split_resize_peers(server);
        server->cursor_mode = DTWM_CURSOR_PASSTHROUGH;
        server->grabbed_view = nullptr;
    }
    if (view == server->focused_view) {
        server->focused_view = nullptr;
    }
    if (view == server->panel_view) {
        server->panel_view = nullptr;
    }
    if (view == server->menu_target) {
        close_window_menu(server);
    }
    if (view == server->last_title_click_view) {
        server->last_title_click_view = nullptr;
    }
    if (view == server->last_menu_btn_view) {
        server->last_menu_btn_view = nullptr;
    }
    if (view == server->pressed_btn_view) {
        server->pressed_btn_view = nullptr;
        server->pressed_btn_part = DTWM_PART_NONE;
    }
    if (view == server->last_typing_view) {
        server->last_typing_view = nullptr;
        server->last_typing_ms = 0;
    }
    if (view == server->popup_sink_view) {
        server->popup_sink_view = nullptr;
    }
    if (!wl_list_empty(&view->map.link)) {
        wl_list_remove(&view->map.link);
        wl_list_init(&view->map.link);
    }
    if (!wl_list_empty(&view->unmap.link)) {
        wl_list_remove(&view->unmap.link);
        wl_list_init(&view->unmap.link);
    }
    if (!wl_list_empty(&view->commit.link)) {
        wl_list_remove(&view->commit.link);
        wl_list_init(&view->commit.link);
    }
    wl_list_remove(&view->associate.link);
    wl_list_remove(&view->dissociate.link);
    wl_list_remove(&view->request_configure.link);
    wl_list_remove(&view->request_activate.link);
    wl_list_remove(&view->request_close.link);
    wl_list_remove(&view->request_maximize.link);
    wl_list_remove(&view->request_fullscreen.link);
    wl_list_remove(&view->request_minimize.link);
    wl_list_remove(&view->set_title.link);
    wl_list_remove(&view->set_app_id.link);
    wl_list_remove(&view->set_decorations.link);
    wl_list_remove(&view->set_hints.link);
    wl_list_remove(&view->set_geometry.link);
    wl_list_remove(&view->set_override_redirect.link);
    wl_list_remove(&view->destroy.link);
    wl_list_remove(&view->link);
    dtwm_foreign_toplevel_destroy(view);
    dtwm_icons_on_view_unmap_or_destroy(view, true);
    if (view->frame_tree) {
        wlr_scene_node_destroy(&view->frame_tree->node);
    }
    free(view);
    if (server && server->pointer_buttons_down == 0 &&
        server->seat && server->seat->drag == nullptr) {
        dtwm_recheck_cursor_focus(server);
    }
}

static bool handle_xwayland_xwm_event(struct wlr_xwayland *xwayland, xcb_generic_event_t *event) {
    DtwmServer *server = xwayland ? (DtwmServer *)xwayland->data : nullptr;
    if (!server || !event || server->session_locked) {
        return false;
    }
    uint8_t rt = event->response_type & ~0x80u;
    if (rt == XCB_CONFIGURE_REQUEST) {
        const xcb_configure_request_event_t *creq = (const xcb_configure_request_event_t *)event;
        if ((creq->value_mask & XCB_CONFIG_WINDOW_STACK_MODE) &&
            !(creq->value_mask & XCB_CONFIG_WINDOW_SIBLING) &&
            creq->stack_mode == XCB_STACK_MODE_ABOVE) {
            DtwmView *v;
            wl_list_for_each(v, &server->views, link) {
                if (v->kind == DTWM_VIEW_XWAYLAND && v->mapped && v->xwayland_surface &&
                    v->xwayland_surface->window_id == creq->window &&
                    !v->xwayland_surface->override_redirect &&
                    !v->is_panel && !v->is_subpanel && !v->is_desktop_pin &&
                    !v->is_swallowed && !v->is_lock_dialog) {
                    dtwm_restore_view_focus(server, v);
                    break;
                }
            }
        }
    } else if (rt == XCB_MAP_REQUEST) {
        const xcb_map_request_event_t *mreq = (const xcb_map_request_event_t *)event;
        DtwmView *v;
        wl_list_for_each(v, &server->views, link) {
            if (v->kind == DTWM_VIEW_XWAYLAND && v->mapped && v->minimized &&
                v->xwayland_surface && v->xwayland_surface->window_id == mreq->window &&
                !v->xwayland_surface->override_redirect &&
                !v->is_panel && !v->is_subpanel && !v->is_desktop_pin &&
                !v->is_swallowed && !v->is_lock_dialog) {
                dtwm_restore_view_focus(server, v);
                break;
            }
        }
    }
    return false;
}

static void handle_new_xwayland_surface(struct wl_listener *listener, void *data) {
    DtwmServer *server = wl_container_of(listener, server, new_xwayland_surface);
    struct wlr_xwayland_surface *xs = data;

    DtwmView *view = calloc(1, sizeof(*view));
    view->server = server;
    view->kind = DTWM_VIEW_XWAYLAND;
    view->xwayland_surface = xs;
    view->workspace_mask = 1u << server->current_workspace;
    wl_list_init(&view->map.link);
    wl_list_init(&view->unmap.link);
    wl_list_init(&view->commit.link);
    apply_xwayland_decorations(view);

    view->associate.notify = xwayland_associate;
    wl_signal_add(&xs->events.associate, &view->associate);
    view->dissociate.notify = xwayland_dissociate;
    wl_signal_add(&xs->events.dissociate, &view->dissociate);
    view->request_configure.notify = xwayland_request_configure;
    wl_signal_add(&xs->events.request_configure, &view->request_configure);
    view->request_activate.notify = xwayland_request_activate;
    wl_signal_add(&xs->events.request_activate, &view->request_activate);
    view->request_close.notify = xwayland_request_close;
    wl_signal_add(&xs->events.request_close, &view->request_close);
    view->request_maximize.notify = xwayland_request_maximize;
    wl_signal_add(&xs->events.request_maximize, &view->request_maximize);
    view->request_fullscreen.notify = xwayland_request_fullscreen;
    wl_signal_add(&xs->events.request_fullscreen, &view->request_fullscreen);
    view->request_minimize.notify = xwayland_request_minimize;
    wl_signal_add(&xs->events.request_minimize, &view->request_minimize);
    view->set_title.notify = xwayland_set_title;
    wl_signal_add(&xs->events.set_title, &view->set_title);
    view->set_app_id.notify = xwayland_set_class;
    wl_signal_add(&xs->events.set_class, &view->set_app_id);
    view->set_decorations.notify = xwayland_set_decorations;
    wl_signal_add(&xs->events.set_decorations, &view->set_decorations);
    view->set_hints.notify = xwayland_set_hints;
    wl_signal_add(&xs->events.set_hints, &view->set_hints);
    view->set_geometry.notify = xwayland_set_geometry;
    wl_signal_add(&xs->events.set_geometry, &view->set_geometry);
    view->set_override_redirect.notify = xwayland_set_override_redirect;
    wl_signal_add(&xs->events.set_override_redirect, &view->set_override_redirect);
    view->destroy.notify = xwayland_destroy;
    wl_signal_add(&xs->events.destroy, &view->destroy);

    wl_list_insert(&server->views, &view->link);
}

static void write_status_file(DtwmServer *server) {
    if (server->status_written) {
        return;
    }
    if (!server->status_file || !server->wayland_socket) {
        server->status_written = true;
        return;
    }
    server->status_written = true;
    char tmp_path[1024];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%d", server->status_file, (int)getpid());
    FILE *fp = fopen(tmp_path, "w");
    if (!fp) {
        return;
    }
    fprintf(fp, "WAYLAND_DISPLAY=%s\n", server->wayland_socket);
    if (server->xwayland && server->xwayland->display_name) {
        fprintf(fp, "DISPLAY=%s\n", server->xwayland->display_name);
    } else if (server->no_xwayland) {
        fprintf(fp, "NO_XWAYLAND=1\n");
    }
    const char *tts_env = getenv("TT_SESSION");
    if (!tts_env || !tts_env[0]) {
        tts_env = getenv("_SUN_TT_SESSION");
    }
    if (tts_env && tts_env[0]) {
        fprintf(fp, "TT_SESSION=%s\n", tts_env);
    }
    if (server->renderer_name[0]) {
        fprintf(fp, "RENDERER=%s\n", server->renderer_name);
    }
    fprintf(fp, "DMABUF=%d\n", server->linux_dmabuf ? 1 : 0);
    fprintf(fp, "PID=%d\n", (int)getpid());
    fclose(fp);
    rename(tmp_path, server->status_file);
}

static void ensure_wayland_ttsession_env(void) {
    const char *existing = getenv("TT_SESSION");
    if (!existing || !existing[0]) {
        existing = getenv("_SUN_TT_SESSION");
    }
    if (existing && existing[0]) {
        setenv("TT_SESSION", existing, 1);
        setenv("_SUN_TT_SESSION", existing, 1);
        return;
    }

    const char *cands[2] = {
#ifdef CDE_INSTALLATION_TOP
        CDE_INSTALLATION_TOP "/bin/ttsession",
#else
        "/usr/dt/bin/ttsession",
#endif
        "/usr/dt/bin/ttsession",
    };
    const char *tt_bin = nullptr;
    for (size_t i = 0; i < 2; ++i) {
        if (cands[i] && access(cands[i], X_OK) == 0) {
            tt_bin = cands[i];
            break;
        }
    }
    if (!tt_bin) return;

    int pfd[2] = {-1, -1};
    if (pipe(pfd) != 0) return;

    /* The session belongs to this compositor: -W makes ttsession end when
     * the compositor exits, however it exits, instead of staying behind as
     * an orphan after every session or test run. */
    char owner_arg[32];
    snprintf(owner_arg, sizeof(owner_arg), "%ld", (long)getpid());

    pid_t pid = fork();
    if (pid == 0) {
        close(pfd[0]);
        pid_t daemon_pid = fork();
        if (daemon_pid < 0) {
            _exit(127);
        }
        if (daemon_pid > 0) {
            _exit(0);
        }
        setsid();
        sigset_t empty_mask;
        sigemptyset(&empty_mask);
        sigprocmask(SIG_SETMASK, &empty_mask, nullptr);
        dup2(pfd[1], STDOUT_FILENO);
        if (pfd[1] > STDOUT_FILENO) close(pfd[1]);
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) close(devnull);
        }
        unsetenv("DISPLAY");
        execl(tt_bin, "ttsession", "-p", "-W", owner_arg, (char *)nullptr);
        _exit(127);
    }
    close(pfd[1]);
    if (pid < 0) {
        close(pfd[0]);
        return;
    }

    /* ttsession prints the id once it serves, normally within milliseconds,
     * but finding a free transient RPC program number can take seconds on a
     * busy portmapper.  Give up on it only after a generous total deadline:
     * a compositor without the id leaves every client (the Front Panel
     * first) to start a ToolTalk session of its own. */
    char line[512] = {0};
    size_t used = 0;
    struct pollfd pf = {.fd = pfd[0], .events = POLLIN, .revents = 0};
    const uint32_t tt_deadline = dtwm_now_msec() + 15000u;
    for (;;) {
        int32_t left = (int32_t)(tt_deadline - dtwm_now_msec());
        if (used + 1 >= sizeof(line) || left <= 0) break;
        int pr = poll(&pf, 1, left);
        if (pr < 0 && errno == EINTR) continue;
        if (pr <= 0 || !(pf.revents & (POLLIN | POLLHUP))) break;
        char ch = '\0';
        ssize_t nr = read(pfd[0], &ch, 1);
        if (nr < 0 && errno == EINTR) continue;
        if (nr <= 0 || ch == '\n' || ch == '\r') break;
        line[used++] = ch;
    }
    line[used] = '\0';
    close(pfd[0]);

    int st = 0;
    (void)waitpid(pid, &st, 0);

    if (line[0]) {
        setenv("TT_SESSION", line, 1);
        setenv("_SUN_TT_SESSION", line, 1);
    }
}

/* --- Native Session Root-Property & WM-Request IPC Bus (--no-xwayland) --- */
#define DTWM_MAX_IPC_PEERS 32
#define DTWM_MAX_IPC_PROPS 64

typedef struct {
    int fd;
    struct wl_event_source *ev_src;
    DtwmServer *server;
    pid_t client_pid;
    char *rx_buf;
    size_t rx_len;
    size_t rx_cap;
    char *tx_buf;
    size_t tx_len;
    size_t tx_cap;
} DtwmIpcPeer;

typedef struct {
    char name[128];
    uint8_t *data;
    size_t len;
    bool used;
} DtwmIpcCachedProp;

static DtwmIpcPeer g_ipc_peers[DTWM_MAX_IPC_PEERS];
static DtwmIpcCachedProp g_ipc_props[DTWM_MAX_IPC_PROPS];

static void close_ipc_peer(DtwmIpcPeer *peer);

static void peer_queue_send(DtwmIpcPeer *peer, const char *buf, size_t len) {
    if (!peer || peer->fd < 0 || !buf || len == 0) return;
    size_t sent = 0;
    if (peer->tx_len == 0) {
        while (sent < len) {
            ssize_t n = send(peer->fd, buf + sent, len - sent, MSG_DONTWAIT | MSG_NOSIGNAL);
            if (n > 0) {
                sent += (size_t)n;
                continue;
            }
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
            close_ipc_peer(peer);
            return;
        }
    }
    if (sent == len) return;

    size_t rem = len - sent;
    if (peer->tx_len + rem > 524288u) {
        /* Drop unresponsive/non-draining peer instead of stalling compositor */
        close_ipc_peer(peer);
        return;
    }
    if (peer->tx_len + rem > peer->tx_cap) {
        size_t ncap = peer->tx_cap ? peer->tx_cap * 2 : 16384u;
        while (ncap < peer->tx_len + rem) ncap *= 2;
        char *nb = realloc(peer->tx_buf, ncap);
        if (!nb) {
            close_ipc_peer(peer);
            return;
        }
        peer->tx_buf = nb;
        peer->tx_cap = ncap;
    }
    memcpy(peer->tx_buf + peer->tx_len, buf + sent, rem);
    peer->tx_len += rem;
    if (peer->ev_src) {
        wl_event_source_fd_update(peer->ev_src, WL_EVENT_READABLE | WL_EVENT_WRITABLE);
    }
}

static int ipc_hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void send_ipc_frame_peer(DtwmIpcPeer *peer, const char *atom_name, const void *data, size_t len) {
    static const char hex_chars[] = "0123456789abcdef";
    if (!peer || peer->fd < 0 || !atom_name || len > 262144u) return;
    size_t alen = strlen(atom_name);
    size_t total_cap = 5 + alen + 1 + len * 2 + 2;
    char *msg = malloc(total_cap);
    if (!msg) return;
    int hn = snprintf(msg, total_cap, "PROP %s ", atom_name);
    if (hn > 0 && (size_t)hn < total_cap) {
        const uint8_t *bytes = (const uint8_t *)data;
        size_t o = (size_t)hn;
        for (size_t i = 0; i < len && o + 2 < total_cap; ++i) {
            msg[o++] = hex_chars[bytes[i] >> 4];
            msg[o++] = hex_chars[bytes[i] & 0x0fu];
        }
        msg[o++] = '\n';
        peer_queue_send(peer, msg, o);
    }
    free(msg);
}

static void cache_ipc_prop(const char *atom_name, const void *data, size_t len) {
    if (!atom_name || !atom_name[0] || !strcmp(atom_name, "_DT_WM_REQUEST")) return;
    int slot = -1;
    for (int i = 0; i < DTWM_MAX_IPC_PROPS; ++i) {
        if (g_ipc_props[i].used && !strcmp(g_ipc_props[i].name, atom_name)) {
            slot = i;
            break;
        }
        if (!g_ipc_props[i].used && slot < 0) slot = i;
    }
    if (slot < 0) return;
    uint8_t *nb = len > 0 ? malloc(len) : nullptr;
    if (len > 0 && !nb) return;
    if (nb && data) memcpy(nb, data, len);
    free(g_ipc_props[slot].data);
    snprintf(g_ipc_props[slot].name, sizeof(g_ipc_props[slot].name), "%s", atom_name);
    g_ipc_props[slot].data = nb;
    g_ipc_props[slot].len = len;
    g_ipc_props[slot].used = true;
}

void dtwm_native_ipc_publish_prop(DtwmServer *server, const char *atom_name, const void *data, size_t len) {
    (void)server;
    cache_ipc_prop(atom_name, data, len);
    for (int i = 0; i < DTWM_MAX_IPC_PEERS; ++i) {
        if (g_ipc_peers[i].fd >= 0) {
            send_ipc_frame_peer(&g_ipc_peers[i], atom_name, data, len);
        }
    }
}

static bool rewrite_resource_manager_xft_dpi(
    const char *src, size_t src_len, int dpi, char **out_buf, size_t *out_len
) {
    if (!out_buf || !out_len) return false;
    if (dpi < 1 || dpi > 4096) dpi = 96;
    size_t cap = src_len + 64;
    char *dst = malloc(cap);
    if (!dst) return false;
    size_t dpos = 0;

    const char *p = src;
    const char *end = src ? (src + src_len) : nullptr;
    while (p && p < end && *p != '\0') {
        const char *nl = memchr(p, '\n', (size_t)(end - p));
        size_t llen = nl ? (size_t)(nl - p) : (size_t)(end - p);
        const char *t = p;
        size_t tlen = llen;
        while (tlen > 0 && (*t == ' ' || *t == '\t')) {
            t++;
            tlen--;
        }
        bool is_xft_dpi =
            (tlen >= 8 && strncasecmp(t, "Xft.dpi:", 8) == 0) ||
            (tlen >= 9 && strncasecmp(t, "*Xft.dpi:", 9) == 0);
        if (!is_xft_dpi && llen > 0) {
            memcpy(dst + dpos, p, llen);
            dpos += llen;
            dst[dpos++] = '\n';
        }
        if (!nl) break;
        p = nl + 1;
    }
    int n = snprintf(dst + dpos, cap - dpos, "Xft.dpi:\t%d\n", dpi);
    if (n > 0) {
        dpos += (size_t)n;
    }
    dst[dpos] = '\0';
    *out_buf = dst;
    *out_len = dpos;
    return !(src && src_len == dpos && memcmp(src, dst, dpos) == 0);
}

void dtwm_sync_resource_manager_dpi(DtwmServer *server) {
    if (!server) return;
    int dpi = dtwm_primary_output_dpi(server);
    const char *cur_data = nullptr;
    size_t cur_len = 0;
    for (int i = 0; i < DTWM_MAX_IPC_PROPS; ++i) {
        if (g_ipc_props[i].used && !strcmp(g_ipc_props[i].name, "RESOURCE_MANAGER")) {
            cur_data = (const char *)g_ipc_props[i].data;
            cur_len = g_ipc_props[i].len;
            break;
        }
    }
    char *new_buf = nullptr;
    size_t new_len = 0;
    bool changed = rewrite_resource_manager_xft_dpi(cur_data, cur_len, dpi, &new_buf, &new_len);
    if (!new_buf) return;
    if (changed || !cur_data) {
        dtwm_native_ipc_publish_prop(server, "RESOURCE_MANAGER", new_buf, new_len);
    }
    if (server->xcb_conn && server->xcb_root != XCB_WINDOW_NONE) {
        xcb_get_property_cookie_t ck = xcb_get_property(
            server->xcb_conn, 0, server->xcb_root, XCB_ATOM_RESOURCE_MANAGER, XCB_ATOM_STRING, 0, 65536
        );
        xcb_get_property_reply_t *rep = xcb_get_property_reply(server->xcb_conn, ck, nullptr);
        bool xcb_same = false;
        if (rep) {
            int rlen = xcb_get_property_value_length(rep);
            if (rlen >= 0 && (size_t)rlen == new_len &&
                memcmp(xcb_get_property_value(rep), new_buf, new_len) == 0) {
                xcb_same = true;
            }
            free(rep);
        }
        if (!xcb_same) {
            xcb_change_property(
                server->xcb_conn, XCB_PROP_MODE_REPLACE, server->xcb_root,
                XCB_ATOM_RESOURCE_MANAGER, XCB_ATOM_STRING, 8, (uint32_t)new_len, new_buf
            );
            xcb_flush(server->xcb_conn);
        }
    }
    free(new_buf);
}

static void register_native_dpi_pid(DtwmServer *server, pid_t pid) {
    if (!server || pid <= 0) return;
    bool found = false;
    for (size_t i = 0; i < server->native_dpi_pid_count; ++i) {
        if (server->native_dpi_pids[i] == pid) {
            found = true;
            break;
        }
    }
    if (!found && server->native_dpi_pid_count < DTWM_MAX_NATIVE_DPI_PIDS) {
        server->native_dpi_pids[server->native_dpi_pid_count++] = pid;
    }
    DtwmView *v;
    wl_list_for_each(v, &server->views, link) {
        if (v->kind == DTWM_VIEW_XDG && v->xdg_toplevel && !v->is_native_dpi) {
            pid_t vpid = 0;
            wl_client_get_credentials(
                wl_resource_get_client(v->xdg_toplevel->resource), &vpid, nullptr, nullptr
            );
            if (vpid == pid) {
                v->is_native_dpi = true;
                v->external_client_scale = 1.0;
                v->frame_dpi = dtwm_view_target_dpi(v);
                notify_surface_tree_scale(v->xdg_toplevel->base->surface, 1.0);
                if (v->mapped) {
                    dtwm_notify_native_dpi_view_pos(v, false);
                    dtwm_view_update_frame(v);
                }
            }
        }
    }
}

static void dtwm_notify_native_dpi_view_pos(DtwmView *view, bool during_move) {
    if (!view || !view->server || view->kind != DTWM_VIEW_XDG || !view->is_native_dpi ||
        !view->xdg_toplevel || !view->xdg_toplevel->base ||
        !view->xdg_toplevel->base->surface || !view->xdg_toplevel->base->surface->resource) {
        return;
    }
    DtwmServer *server = view->server;
    struct wl_client *wcli = wl_resource_get_client(view->xdg_toplevel->resource);
    pid_t vpid = 0;
    wl_client_get_credentials(wcli, &vpid, nullptr, nullptr);
    if (vpid <= 0) return;

    int target_dpi = dtwm_view_target_dpi(view);
    if (view->frame_dpi < 48) {
        view->frame_dpi = target_dpi;
    }
    if (view->mapped && target_dpi != view->frame_dpi) {
        view->pending_native_dpi = target_dpi;
        view->pending_native_dpi_ms = dtwm_now_msec();
    } else if (target_dpi == view->frame_dpi) {
        view->pending_native_dpi = 0;
    }

    int l = 0, t = 0, r = 0, b = 0;
    dtwm_view_insets(view, &l, &t, &r, &b);
    int pos_x = view->x + l;
    int pos_y = view->y + t;
    if (during_move && server->cursor) {
        pos_x = (int)lround(server->cursor->x) - (view->client_w > 0 ? view->client_w / 2 : 32);
        pos_y = (int)lround(server->cursor->y) - (view->client_h > 0 ? view->client_h / 2 : 32);
    }

    bool should_send = !view->has_sent_ipc_pos ||
                       (target_dpi != view->last_ipc_pos_dpi) ||
                       (!during_move && (pos_x != view->last_ipc_pos_x || pos_y != view->last_ipc_pos_y)) ||
                       (abs(pos_x - view->last_ipc_pos_x) >= 32 || abs(pos_y - view->last_ipc_pos_y) >= 32);
    if (!should_send) {
        return;
    }

    uint32_t sid = wl_resource_get_id(view->xdg_toplevel->base->surface->resource);
    char line[128];
    int n = snprintf(line, sizeof(line), "SURFACE_POS %u %d %d\n", sid, pos_x, pos_y);
    if (n <= 0 || (size_t)n >= sizeof(line)) return;

    bool sent = false;
    for (int i = 0; i < DTWM_MAX_IPC_PEERS; ++i) {
        if (g_ipc_peers[i].fd >= 0 && g_ipc_peers[i].client_pid == vpid) {
            peer_queue_send(&g_ipc_peers[i], line, (size_t)n);
            sent = true;
        }
    }
    if (sent) {
        view->has_sent_ipc_pos = true;
        view->last_ipc_pos_x = pos_x;
        view->last_ipc_pos_y = pos_y;
        view->last_ipc_pos_dpi = target_dpi;
    }
}

static void unregister_native_dpi_pid_if_unused(DtwmServer *server, pid_t pid) {
    if (!server || pid <= 0) return;
    for (int i = 0; i < DTWM_MAX_IPC_PEERS; ++i) {
        if (g_ipc_peers[i].fd >= 0 && g_ipc_peers[i].client_pid == pid) {
            return;
        }
    }
    for (size_t i = 0; i < server->native_dpi_pid_count; ++i) {
        if (server->native_dpi_pids[i] == pid) {
            server->native_dpi_pids[i] =
                server->native_dpi_pids[server->native_dpi_pid_count - 1];
            server->native_dpi_pid_count--;
            break;
        }
    }
}

static void close_ipc_peer(DtwmIpcPeer *peer) {
    if (!peer || peer->fd < 0) return;
    pid_t closed_pid = peer->client_pid;
    DtwmServer *srv = peer->server;
    if (peer->ev_src) {
        wl_event_source_remove(peer->ev_src);
        peer->ev_src = nullptr;
    }
    close(peer->fd);
    peer->fd = -1;
    peer->client_pid = 0;
    free(peer->rx_buf);
    peer->rx_buf = nullptr;
    peer->rx_len = 0;
    peer->rx_cap = 0;
    free(peer->tx_buf);
    peer->tx_buf = nullptr;
    peer->tx_len = 0;
    peer->tx_cap = 0;
    if (closed_pid > 0 && srv) {
        unregister_native_dpi_pid_if_unused(srv, closed_pid);
    }
}

typedef struct {
    bool active;
    struct wlr_touch touch;
    struct wlr_tablet tablet;
    struct wlr_tablet_tool tool;
    struct wlr_tablet_pad pad;
    struct wlr_tablet_pad_group pad_group;
    unsigned int pad_buttons[4];
    unsigned int pad_rings[1];
    unsigned int pad_strips[1];
} DtwmSynthRig;

static DtwmSynthRig g_synth_rig;
static const struct wlr_touch_impl g_synth_touch_impl = { .name = "dtwm-synth-touch" };
static const struct wlr_tablet_impl g_synth_tablet_impl = { .name = "dtwm-synth-tablet" };
static const struct wlr_tablet_pad_impl g_synth_pad_impl = { .name = "dtwm-synth-pad" };

static void synth_input_init(DtwmServer *server) {
    const char *env = getenv("DTWM_TEST_SYNTH_INPUT");
    if (!env || strcmp(env, "1") != 0 || g_synth_rig.active) {
        return;
    }
    memset(&g_synth_rig, 0, sizeof(g_synth_rig));
    g_synth_rig.active = true;

    wlr_touch_init(&g_synth_rig.touch, &g_synth_touch_impl, "dtwm-synth-touch");
    g_synth_rig.touch.width_mm = 300.0;
    g_synth_rig.touch.height_mm = 200.0;
    handle_new_input(&server->new_input, &g_synth_rig.touch.base);

    wlr_tablet_init(&g_synth_rig.tablet, &g_synth_tablet_impl, "dtwm-synth-tablet");
    g_synth_rig.tablet.width_mm = 216.0;
    g_synth_rig.tablet.height_mm = 135.0;
    handle_new_input(&server->new_input, &g_synth_rig.tablet.base);

    g_synth_rig.tool.type = WLR_TABLET_TOOL_TYPE_PEN;
    g_synth_rig.tool.hardware_serial = 0xCAFE1234ULL;
    g_synth_rig.tool.hardware_wacom = 0x0822ULL;
    g_synth_rig.tool.tilt = true;
    g_synth_rig.tool.pressure = true;
    g_synth_rig.tool.distance = true;
    g_synth_rig.tool.rotation = true;
    g_synth_rig.tool.slider = true;
    g_synth_rig.tool.wheel = true;
    wl_signal_init(&g_synth_rig.tool.events.destroy);

    wlr_tablet_pad_init(&g_synth_rig.pad, &g_synth_pad_impl, "dtwm-synth-pad");
    g_synth_rig.pad.button_count = 4;
    g_synth_rig.pad.ring_count = 1;
    g_synth_rig.pad.strip_count = 1;
    for (unsigned int i = 0; i < 4; ++i) g_synth_rig.pad_buttons[i] = i;
    g_synth_rig.pad_rings[0] = 0;
    g_synth_rig.pad_strips[0] = 0;
    g_synth_rig.pad_group.button_count = 4;
    g_synth_rig.pad_group.buttons = g_synth_rig.pad_buttons;
    g_synth_rig.pad_group.ring_count = 1;
    g_synth_rig.pad_group.rings = g_synth_rig.pad_rings;
    g_synth_rig.pad_group.strip_count = 1;
    g_synth_rig.pad_group.strips = g_synth_rig.pad_strips;
    g_synth_rig.pad_group.mode_count = 1;
    wl_list_insert(&g_synth_rig.pad.groups, &g_synth_rig.pad_group.link);
    handle_new_input(&server->new_input, &g_synth_rig.pad.base);
    wl_signal_emit_mutable(&g_synth_rig.pad.events.attach_tablet, &g_synth_rig.tool);
}

static void synth_input_finish(void) {
    if (!g_synth_rig.active) return;
    g_synth_rig.active = false;
    wl_signal_emit_mutable(&g_synth_rig.tool.events.destroy, &g_synth_rig.tool);
    wl_list_remove(&g_synth_rig.pad_group.link);
    wl_list_init(&g_synth_rig.pad_group.link);
    wlr_tablet_pad_finish(&g_synth_rig.pad);
    wlr_tablet_finish(&g_synth_rig.tablet);
    wlr_touch_finish(&g_synth_rig.touch);
}

static void handle_synth_input_cmd(DtwmServer *server, const char *line) {
    (void)server;
    if (!g_synth_rig.active || !line) return;
    uint32_t now_ms = dtwm_now_msec();
    if (!strncmp(line, "SYNTH_TOUCH down ", 17)) {
        int id = 0;
        double nx = 0.0, ny = 0.0;
        if (sscanf(line + 17, "%d %lf %lf", &id, &nx, &ny) == 3) {
            struct wlr_touch_down_event ev = {
                .touch = &g_synth_rig.touch, .time_msec = now_ms, .touch_id = id, .x = nx, .y = ny
            };
            wl_signal_emit_mutable(&g_synth_rig.touch.events.down, &ev);
        }
    } else if (!strncmp(line, "SYNTH_TOUCH motion ", 19)) {
        int id = 0;
        double nx = 0.0, ny = 0.0;
        if (sscanf(line + 19, "%d %lf %lf", &id, &nx, &ny) == 3) {
            struct wlr_touch_motion_event ev = {
                .touch = &g_synth_rig.touch, .time_msec = now_ms, .touch_id = id, .x = nx, .y = ny
            };
            wl_signal_emit_mutable(&g_synth_rig.touch.events.motion, &ev);
        }
    } else if (!strncmp(line, "SYNTH_TOUCH up ", 15)) {
        int id = 0;
        if (sscanf(line + 15, "%d", &id) == 1) {
            struct wlr_touch_up_event ev = {
                .touch = &g_synth_rig.touch, .time_msec = now_ms, .touch_id = id
            };
            wl_signal_emit_mutable(&g_synth_rig.touch.events.up, &ev);
        }
    } else if (!strcmp(line, "SYNTH_TOUCH frame")) {
        wl_signal_emit_mutable(&g_synth_rig.touch.events.frame, nullptr);
    } else if (!strncmp(line, "SYNTH_TABLET prox ", 18)) {
        int in_prox = 0;
        double nx = 0.0, ny = 0.0;
        if (sscanf(line + 18, "%d %lf %lf", &in_prox, &nx, &ny) == 3) {
            struct wlr_tablet_tool_proximity_event ev = {
                .tablet = &g_synth_rig.tablet,
                .tool = &g_synth_rig.tool,
                .time_msec = now_ms,
                .x = nx,
                .y = ny,
                .state = in_prox ? WLR_TABLET_TOOL_PROXIMITY_IN : WLR_TABLET_TOOL_PROXIMITY_OUT,
            };
            wl_signal_emit_mutable(&g_synth_rig.tablet.events.proximity, &ev);
        }
    } else if (!strncmp(line, "SYNTH_TABLET axis ", 18)) {
        double nx = 0.0, ny = 0.0, press = 0.0, tx = 0.0, ty = 0.0;
        if (sscanf(line + 18, "%lf %lf %lf %lf %lf", &nx, &ny, &press, &tx, &ty) == 5) {
            struct wlr_tablet_tool_axis_event ev = {
                .tablet = &g_synth_rig.tablet,
                .tool = &g_synth_rig.tool,
                .time_msec = now_ms,
                .updated_axes = WLR_TABLET_TOOL_AXIS_X | WLR_TABLET_TOOL_AXIS_Y |
                                WLR_TABLET_TOOL_AXIS_PRESSURE |
                                WLR_TABLET_TOOL_AXIS_TILT_X | WLR_TABLET_TOOL_AXIS_TILT_Y,
                .x = nx,
                .y = ny,
                .pressure = press,
                .tilt_x = tx,
                .tilt_y = ty,
            };
            wl_signal_emit_mutable(&g_synth_rig.tablet.events.axis, &ev);
        }
    } else if (!strncmp(line, "SYNTH_TABLET tip ", 17)) {
        int down = 0;
        double nx = 0.0, ny = 0.0;
        if (sscanf(line + 17, "%d %lf %lf", &down, &nx, &ny) == 3) {
            struct wlr_tablet_tool_tip_event ev = {
                .tablet = &g_synth_rig.tablet,
                .tool = &g_synth_rig.tool,
                .time_msec = now_ms,
                .x = nx,
                .y = ny,
                .state = down ? WLR_TABLET_TOOL_TIP_DOWN : WLR_TABLET_TOOL_TIP_UP,
            };
            wl_signal_emit_mutable(&g_synth_rig.tablet.events.tip, &ev);
        }
    } else if (!strncmp(line, "SYNTH_TABLET button ", 20)) {
        unsigned int btn = 0;
        int pressed = 0;
        if (sscanf(line + 20, "%u %d", &btn, &pressed) == 2) {
            struct wlr_tablet_tool_button_event ev = {
                .tablet = &g_synth_rig.tablet,
                .tool = &g_synth_rig.tool,
                .time_msec = now_ms,
                .button = btn,
                .state = pressed ? WLR_BUTTON_PRESSED : WLR_BUTTON_RELEASED,
            };
            wl_signal_emit_mutable(&g_synth_rig.tablet.events.button, &ev);
        }
    } else if (!strncmp(line, "SYNTH_TABLET pad_btn ", 21)) {
        unsigned int btn = 0;
        int pressed = 0;
        if (sscanf(line + 21, "%u %d", &btn, &pressed) == 2) {
            struct wlr_tablet_pad_button_event ev = {
                .time_msec = now_ms,
                .button = btn,
                .state = pressed ? WLR_BUTTON_PRESSED : WLR_BUTTON_RELEASED,
                .mode = 0,
                .group = 0,
            };
            wl_signal_emit_mutable(&g_synth_rig.pad.events.button, &ev);
        }
    } else if (!strncmp(line, "SYNTH_TABLET pad_ring ", 22)) {
        double pos = 0.0;
        if (sscanf(line + 22, "%lf", &pos) == 1) {
            struct wlr_tablet_pad_ring_event ev = {
                .time_msec = now_ms,
                .source = WLR_TABLET_PAD_RING_SOURCE_FINGER,
                .ring = 0,
                .position = pos,
                .mode = 0,
            };
            wl_signal_emit_mutable(&g_synth_rig.pad.events.ring, &ev);
        }
    }
}

static int handle_ipc_peer_fd(int fd, uint32_t mask, void *data) {
    DtwmIpcPeer *peer = data;
    if (!peer || peer->fd < 0) return 0;
    if (mask & (WL_EVENT_ERROR | WL_EVENT_HANGUP)) {
        close_ipc_peer(peer);
        return 0;
    }
    if ((mask & WL_EVENT_WRITABLE) && peer->tx_len > 0) {
        size_t sent = 0;
        while (sent < peer->tx_len) {
            ssize_t n = send(fd, peer->tx_buf + sent, peer->tx_len - sent, MSG_DONTWAIT | MSG_NOSIGNAL);
            if (n > 0) {
                sent += (size_t)n;
                continue;
            }
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
            close_ipc_peer(peer);
            return 0;
        }
        if (sent > 0) {
            if (sent < peer->tx_len) {
                memmove(peer->tx_buf, peer->tx_buf + sent, peer->tx_len - sent);
            }
            peer->tx_len -= sent;
        }
        if (peer->tx_len == 0 && peer->ev_src) {
            wl_event_source_fd_update(peer->ev_src, WL_EVENT_READABLE);
        }
    }
    if (!(mask & WL_EVENT_READABLE)) {
        return 0;
    }
    char tmp[8192];
    for (;;) {
        ssize_t n = recv(fd, tmp, sizeof(tmp), MSG_DONTWAIT);
        if (n > 0) {
            if (peer->rx_len + (size_t)n + 1 > peer->rx_cap) {
                size_t ncap = peer->rx_cap ? peer->rx_cap * 2 : 65536;
                while (ncap < peer->rx_len + (size_t)n + 1) ncap *= 2;
                if (ncap > 1048576u) { close_ipc_peer(peer); return 0; }
                char *nb = realloc(peer->rx_buf, ncap);
                if (!nb) { close_ipc_peer(peer); return 0; }
                peer->rx_buf = nb;
                peer->rx_cap = ncap;
            }
            memcpy(peer->rx_buf + peer->rx_len, tmp, (size_t)n);
            peer->rx_len += (size_t)n;
            peer->rx_buf[peer->rx_len] = '\0';
        } else if (n == 0) {
            close_ipc_peer(peer);
            return 0;
        } else if (errno == EINTR) {
            continue;
        } else {
            break;
        }
    }

    if (!peer->rx_buf || peer->rx_len == 0) return 0;

    char *start = peer->rx_buf;
    char *nl = nullptr;
    while ((nl = strchr(start, '\n')) != nullptr) {
        *nl = '\0';
        if (!strncmp(start, "CLIENT_CAP native_dpi", 21)) {
            long cpid = 0;
            if (sscanf(start + 21, "%ld", &cpid) == 1 && cpid > 0) {
                peer->client_pid = (pid_t)cpid;
                register_native_dpi_pid(peer->server, (pid_t)cpid);
            }
        } else if (!strncmp(start, "SYNTH_TOUCH ", 12) || !strncmp(start, "SYNTH_TABLET ", 13)) {
            handle_synth_input_cmd(peer->server, start);
        } else if (!strncmp(start, "SET ", 4)) {
            char *p = start + 4;
            char *sp = strrchr(p, ' ');
            if (sp) {
                *sp = '\0';
                const char *aname = p;
                const char *hex = sp + 1;
                size_t hlen = strlen(hex);
                uint8_t *payload = malloc(hlen / 2 + 1);
                if (payload) {
                    size_t dlen = 0;
                    for (size_t i = 0; i + 1 < hlen; i += 2) {
                        int hi = ipc_hex_nibble(hex[i]);
                        int lo = ipc_hex_nibble(hex[i + 1]);
                        if (hi < 0 || lo < 0) break;
                        payload[dlen++] = (uint8_t)((hi << 4) | lo);
                    }
                    payload[dlen] = 0;
                    if (!strcmp(aname, "_DT_WM_REQUEST")) {
                        dtwm_dispatch_wm_request_bytes(peer->server, (const char *)payload, dlen);
                    } else if (!strcmp(aname, "RESOURCE_MANAGER")) {
                        dtwm_apply_resource_manager_string(peer->server, (const char *)payload, dlen);
                        cache_ipc_prop(aname, payload, dlen);
                        dtwm_sync_resource_manager_dpi(peer->server);
                    } else {
                        if (strcmp(aname, "_DT_STYLE_DISPLAY_IPC") != 0 &&
                            strcmp(aname, "_DTSTYLE_DISPLAY_IPC") != 0) {
                            cache_ipc_prop(aname, payload, dlen);
                        }
                        for (int i = 0; i < DTWM_MAX_IPC_PEERS; ++i) {
                            if (g_ipc_peers[i].fd >= 0 && &g_ipc_peers[i] != peer) {
                                send_ipc_frame_peer(&g_ipc_peers[i], aname, payload, dlen);
                            }
                        }
                    }
                    free(payload);
                }
            }
        }
        start = nl + 1;
    }

    if (peer->fd >= 0 && peer->rx_buf) {
        size_t rem = strlen(start);
        if (rem > 0 && start != peer->rx_buf)
            memmove(peer->rx_buf, start, rem);
        peer->rx_len = rem;
        peer->rx_buf[rem] = '\0';
    }
    return 0;
}

static int handle_native_ipc_listen(int lfd, uint32_t mask, void *data) {
    (void)mask;
    DtwmServer *server = data;
    for (;;) {
        int cfd = accept(lfd, nullptr, nullptr);
        if (cfd < 0) break;
        int fl = fcntl(cfd, F_GETFL, 0);
        if (fl >= 0) fcntl(cfd, F_SETFL, fl | O_NONBLOCK);
        fcntl(cfd, F_SETFD, FD_CLOEXEC);

        int slot = -1;
        for (int i = 0; i < DTWM_MAX_IPC_PEERS; ++i) {
            if (g_ipc_peers[i].fd < 0) { slot = i; break; }
        }
        if (slot < 0) { close(cfd); continue; }
        g_ipc_peers[slot].fd = cfd;
        g_ipc_peers[slot].server = server;
        g_ipc_peers[slot].client_pid = 0;
        g_ipc_peers[slot].rx_buf = nullptr;
        g_ipc_peers[slot].rx_len = 0;
        g_ipc_peers[slot].rx_cap = 0;
        g_ipc_peers[slot].tx_buf = nullptr;
        g_ipc_peers[slot].tx_len = 0;
        g_ipc_peers[slot].tx_cap = 0;
        g_ipc_peers[slot].ev_src = wl_event_loop_add_fd(
            wl_display_get_event_loop(server->wl_display),
            cfd, WL_EVENT_READABLE, handle_ipc_peer_fd, &g_ipc_peers[slot]
        );
        for (int p = 0; p < DTWM_MAX_IPC_PROPS; ++p) {
            if (g_ipc_props[p].used && g_ipc_peers[slot].fd >= 0) {
                send_ipc_frame_peer(&g_ipc_peers[slot], g_ipc_props[p].name, g_ipc_props[p].data, g_ipc_props[p].len);
            }
        }
        if (g_ipc_peers[slot].fd >= 0) {
            peer_queue_send(&g_ipc_peers[slot], "READY\n", 6);
        }
    }
    return 0;
}

static void start_native_ipc_server(DtwmServer *server) {
    for (int i = 0; i < DTWM_MAX_IPC_PEERS; ++i) g_ipc_peers[i].fd = -1;
    server->native_ipc_fd = -1;
    const char *rt = getenv("XDG_RUNTIME_DIR");
    if (!rt || rt[0] != '/' || !server->wayland_socket) return;

    struct sockaddr_un addr = {0};
    addr.sun_family = AF_UNIX;
    int n = snprintf(
        server->native_ipc_path, sizeof(server->native_ipc_path),
        "%s/dtwm-wayland-%s.ipc", rt, server->wayland_socket
    );
    if (n <= 0 || (size_t)n >= sizeof(addr.sun_path)) {
        server->native_ipc_path[0] = '\0';
        return;
    }
    unlink(server->native_ipc_path);
    memcpy(addr.sun_path, server->native_ipc_path, (size_t)n + 1);

    int lfd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (lfd < 0) return;
    if (bind(lfd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(lfd, 16) != 0) {
        close(lfd);
        unlink(server->native_ipc_path);
        server->native_ipc_path[0] = '\0';
        return;
    }
    chmod(server->native_ipc_path, 0600);
    server->native_ipc_fd = lfd;
    server->native_ipc_source = wl_event_loop_add_fd(
        wl_display_get_event_loop(server->wl_display),
        lfd, WL_EVENT_READABLE, handle_native_ipc_listen, server
    );
}

static void stop_native_ipc_server(DtwmServer *server) {
    for (int i = 0; i < DTWM_MAX_IPC_PEERS; ++i) close_ipc_peer(&g_ipc_peers[i]);
    for (int p = 0; p < DTWM_MAX_IPC_PROPS; ++p) {
        free(g_ipc_props[p].data);
        g_ipc_props[p].data = nullptr;
        g_ipc_props[p].used = false;
    }
    if (server->native_ipc_source) {
        wl_event_source_remove(server->native_ipc_source);
        server->native_ipc_source = nullptr;
    }
    if (server->native_ipc_fd >= 0) {
        close(server->native_ipc_fd);
        server->native_ipc_fd = -1;
    }
    if (server->native_ipc_path[0]) {
        unlink(server->native_ipc_path);
        server->native_ipc_path[0] = '\0';
    }
}

static int handle_status_fallback_timer(void *data) {
    DtwmServer *server = data;
    write_status_file(server);
    return 0;
}

void dtwm_notify_panel_mapped(DtwmServer *server) {
    if (!server) return;
    if (server->status_fallback_timer) {
        wl_event_source_remove(server->status_fallback_timer);
        server->status_fallback_timer = nullptr;
    }
    write_status_file(server);
}

static void register_cde_xwayland_font_path(DtwmServer *server) {
    if (!server || !server->xcb_conn) return;
    const char *alias_dir = CDE_INSTALLATION_TOP "/share/cde/fontaliases";
    char dir_file[512];
    snprintf(dir_file, sizeof(dir_file), "%s/fonts.dir", alias_dir);
    if (access(dir_file, R_OK) != 0) return;

    xcb_get_font_path_cookie_t gck = xcb_get_font_path(server->xcb_conn);
    xcb_get_font_path_reply_t *rep = xcb_get_font_path_reply(server->xcb_conn, gck, nullptr);
    if (!rep) return;

    size_t add_len = strlen(alias_dir);
    if (add_len == 0 || add_len > 255) {
        free(rep);
        return;
    }

    int qty = xcb_get_font_path_path_length(rep);
    xcb_str_iterator_t it = xcb_get_font_path_path_iterator(rep);
    size_t total_bytes = 0;
    for (; it.rem > 0; xcb_str_next(&it)) {
        int slen = xcb_str_name_length(it.data);
        const char *sname = xcb_str_name(it.data);
        if ((size_t)slen == add_len && memcmp(sname, alias_dir, add_len) == 0) {
            free(rep);
            return;
        }
        total_bytes += 1u + (size_t)slen;
    }

    size_t new_bytes = total_bytes + 1u + add_len;
    uint8_t *buf = calloc(1, new_bytes);
    if (buf) {
        size_t pos = 0;
        it = xcb_get_font_path_path_iterator(rep);
        for (; it.rem > 0; xcb_str_next(&it)) {
            uint8_t slen = (uint8_t)xcb_str_name_length(it.data);
            buf[pos++] = slen;
            memcpy(buf + pos, xcb_str_name(it.data), slen);
            pos += slen;
        }
        buf[pos++] = (uint8_t)add_len;
        memcpy(buf + pos, alias_dir, add_len);
        pos += add_len;

        xcb_void_cookie_t sck = xcb_set_font_path_checked(
            server->xcb_conn, (uint16_t)(qty + 1), (const xcb_str_t *)buf
        );
        free(xcb_request_check(server->xcb_conn, sck));
        free(buf);
    }
    free(rep);
}

static void handle_xwayland_ready(struct wl_listener *listener, void *data) {
    (void)data;
    DtwmServer *server = wl_container_of(listener, server, xwayland_ready);
    wlr_xwayland_set_seat(server->xwayland, server->seat);
    struct wlr_xcursor *xcur = wlr_xcursor_manager_get_xcursor(server->cursor_mgr, "default", 1.0f);
    if (xcur && xcur->image_count > 0) {
        wlr_xwayland_set_cursor(
            server->xwayland,
            xcur->images[0]->buffer,
            xcur->images[0]->width * 4,
            xcur->images[0]->width,
            xcur->images[0]->height,
            (int32_t)xcur->images[0]->hotspot_x,
            (int32_t)xcur->images[0]->hotspot_y
        );
    }
    dtwm_workspaces_on_xwayland_ready(server);
    register_cde_xwayland_font_path(server);
    dtwm_icons_on_xwayland_ready(server);
    dtwm_xdnd_on_xwayland_ready(server);
    dtwm_lock_on_xwayland_ready(server);
    dtwm_output_mgmt_publish_x11(server);
    dtwm_sync_resource_manager_dpi(server);
    dtwm_power_display_on_xwayland_ready(server);
    dtwm_a11y_on_xwayland_ready(server);
    publish_overview_state_ipc(server);
    if (server->greeter_mode && server->xcb_conn) {
        /* Grant local root (dtlogin session manager, xrdb, dtgreet) access via
         * ServerInterpreted SI:localuser:root without opening XWayland to other users. */
        static const char si_root[] = "localuser\0root";
        xcb_void_cookie_t hck = xcb_change_hosts_checked(
            server->xcb_conn,
            XCB_HOST_MODE_INSERT,
            5 /* XCB_FAMILY_SERVER_INTERPRETED */,
            (uint16_t)(sizeof(si_root) - 1),
            (const uint8_t *)si_root
        );
        free(xcb_request_check(server->xcb_conn, hck));
    }
    if (server->show_front_panel && server->panel_pid > 0 && !server->status_written) {
        struct wl_event_loop *loop = wl_display_get_event_loop(server->wl_display);
        server->status_fallback_timer = wl_event_loop_add_timer(
            loop, handle_status_fallback_timer, server
        );
        wl_event_source_timer_update(server->status_fallback_timer, 3500);
    } else {
        write_status_file(server);
    }
}

static bool drm_fd_has_hw_3d(int fd) {
    if (fd < 0) {
        return false;
    }
#ifdef DTWM_HAVE_XF86DRM_H
    drmVersionPtr ver = drmGetVersion(fd);
    if (!ver || !ver->name) {
        if (ver) {
            drmFreeVersion(ver);
        }
        return false;
    }
    static const char *const sw_or_2d_drivers[] = {
        "vkms", "simpledrm", "efidrm", "ofdrm", "vesadrm",
        "bochs-drm", "qxl", "cirrus", "ast", "mgag200",
        "udl", "evdi", "gud", "hyperv_drm", nullptr
    };
    for (size_t i = 0; sw_or_2d_drivers[i]; ++i) {
        if (strcmp(ver->name, sw_or_2d_drivers[i]) == 0) {
            drmFreeVersion(ver);
            return false;
        }
    }
    if (strcmp(ver->name, "virtio_gpu") == 0) {
        bool ok3d = false;
#ifdef DTWM_HAVE_VIRTGPU_DRM_H
        struct drm_virtgpu_getparam gp3d = { .param = VIRTGPU_PARAM_3D_FEATURES, .value = 0 };
        struct drm_virtgpu_getparam gpcx = { .param = VIRTGPU_PARAM_CONTEXT_INIT, .value = 0 };
        if (drmIoctl(fd, DRM_IOCTL_VIRTGPU_GETPARAM, &gp3d) == 0 && gp3d.value != 0) {
            ok3d = true;
        } else if (drmIoctl(fd, DRM_IOCTL_VIRTGPU_GETPARAM, &gpcx) == 0 && gpcx.value != 0) {
            ok3d = true;
        }
#endif
        drmFreeVersion(ver);
        return ok3d;
    }
    drmFreeVersion(ver);
    return true;
#else
    return true;
#endif
}

static bool probe_hw_3d_render_support(struct wlr_backend *backend) {
    const char *explicit_dev = getenv("WLR_RENDER_DRM_DEVICE");
    if (explicit_dev && explicit_dev[0]) {
        int fd = open(explicit_dev, O_RDWR | O_CLOEXEC);
        if (fd < 0) {
            fd = open(explicit_dev, O_RDONLY | O_CLOEXEC);
        }
        if (fd < 0) {
            return false;
        }
        bool ok = drm_fd_has_hw_3d(fd);
        close(fd);
        return ok;
    }

    int bfd = backend ? wlr_backend_get_drm_fd(backend) : -1;
    if (bfd >= 0) {
        if (drm_fd_has_hw_3d(bfd)) {
            return true;
        }
        /* Multi-GPU split KMS/render check (e.g. DisplayLink/simpledrm + discrete/iGPU renderD*) */
    } else {
        const char *backends_env = getenv("WLR_BACKENDS");
        if (backends_env && strncasecmp(backends_env, "headless", 8) == 0 &&
            (backends_env[8] == '\0' || backends_env[8] == ',')) {
            return false;
        }
    }

    DIR *dir = opendir("/dev/dri");
    if (!dir) {
        return false;
    }
    bool found_hw = false;
    struct dirent *de;
    while ((de = readdir(dir)) != nullptr) {
        if (strncmp(de->d_name, "renderD", 7) != 0 &&
            strncmp(de->d_name, "card", 4) != 0) {
            continue;
        }
        char path[256];
        snprintf(path, sizeof(path), "/dev/dri/%s", de->d_name);
        int rfd = open(path, O_RDWR | O_CLOEXEC);
        if (rfd < 0) {
            rfd = open(path, O_RDONLY | O_CLOEXEC);
        }
        if (rfd >= 0) {
            bool ok = drm_fd_has_hw_3d(rfd);
            close(rfd);
            if (ok) {
                found_hw = true;
                break;
            }
        }
    }
    closedir(dir);
    return found_hw;
}

static void ensure_seatd_backend_env(void) {
    const char *backends = getenv("WLR_BACKENDS");
    if (backends && strncasecmp(backends, "headless", 8) == 0) {
        return;
    }
    struct stat st;
    if (stat("/run/systemd/seats", &st) == 0 && S_ISDIR(st.st_mode)) {
        return;
    }
    const char *explicit_sock = getenv("SEATD_SOCK");
    static const char *const seatd_candidates[] = {
        "/var/run/seatd.sock",
        "/run/seatd.sock",
        nullptr
    };
    const char *found_sock = nullptr;
    if (explicit_sock && explicit_sock[0] &&
        stat(explicit_sock, &st) == 0 && S_ISSOCK(st.st_mode)) {
        found_sock = explicit_sock;
    } else {
        for (int i = 0; seatd_candidates[i]; ++i) {
            if (stat(seatd_candidates[i], &st) == 0 && S_ISSOCK(st.st_mode) &&
                access(seatd_candidates[i], R_OK | W_OK) == 0) {
                found_sock = seatd_candidates[i];
                break;
            }
        }
    }
    if (found_sock) {
        if (!explicit_sock || !explicit_sock[0]) {
            setenv("SEATD_SOCK", found_sock, 0);
        }
        const char *lb = getenv("LIBSEAT_BACKEND");
        if (!lb || !lb[0]) {
            setenv("LIBSEAT_BACKEND", "seatd", 0);
        }
    }
}

static const char *identify_wlr_renderer_name(struct wlr_renderer *r) {
    if (!r) {
        return "none";
    }
    if (wlr_renderer_is_pixman(r)) {
        return "pixman";
    }
#ifdef DTWM_HAVE_WLR_GLES2_H
    if (wlr_renderer_is_gles2(r)) {
        return "gles2";
    }
#endif
#ifdef DTWM_HAVE_WLR_VULKAN_H
    if (wlr_renderer_is_vk(r)) {
        return "vulkan";
    }
#endif
    return "gpu";
}

static struct wlr_renderer *create_smart_wlr_renderer(
    struct wlr_backend *backend, char *out_name, size_t out_cap
) {
    struct wlr_renderer *r = nullptr;
    const char *req_env = getenv("WLR_RENDERER");
    bool auto_mode = (!req_env || req_env[0] == '\0' || strcasecmp(req_env, "auto") == 0);

    if (!auto_mode &&
        strcasecmp(req_env, "pixman") != 0 &&
        strcasecmp(req_env, "gles2") != 0 &&
        strcasecmp(req_env, "vulkan") != 0) {
        fprintf(
            stderr,
            "dtwm-wayland: unrecognized WLR_RENDERER=%s; falling back to auto selection\n",
            req_env
        );
        unsetenv("WLR_RENDERER");
        req_env = nullptr;
        auto_mode = true;
    }

    if (!auto_mode) {
        r = wlr_renderer_autocreate(backend);
        if (!r && strcasecmp(req_env, "pixman") != 0) {
            fprintf(
                stderr,
                "dtwm-wayland: WLR_RENDERER=%s unavailable; falling back to pixman\n",
                req_env
            );
            setenv("WLR_RENDERER", "pixman", 1);
            r = wlr_pixman_renderer_create();
        }
    } else {
        if (req_env && strcasecmp(req_env, "auto") == 0) {
            unsetenv("WLR_RENDERER");
        }
        if (probe_hw_3d_render_support(backend)) {
            r = wlr_renderer_autocreate(backend);
            if (r && !wlr_renderer_is_pixman(r) && wlr_renderer_get_drm_fd(r) < 0) {
                /* Reject unaccelerated software EGL/llvmpipe fallback in favor of native pixman */
                wlr_renderer_destroy(r);
                r = nullptr;
            }
        }
        if (!r) {
            setenv("WLR_RENDERER", "pixman", 1);
            r = wlr_pixman_renderer_create();
        }
    }

    const char *rname = identify_wlr_renderer_name(r);
    if (out_name && out_cap > 0) {
        snprintf(out_name, out_cap, "%s", rname);
    }
    return r;
}

/* --- wp-security-context-v1 Sandbox Filter & xdg-toplevel-tag-v1 Session Persistence --- */
static bool dtwm_wayland_global_filter(
    const struct wl_client *client, const struct wl_global *global, void *data
) {
    DtwmServer *server = data;
    if (!server || !server->security_context_mgr) {
        return true;
    }
    const struct wlr_security_context_v1_state *sec =
        wlr_security_context_manager_v1_lookup_client(server->security_context_mgr, client);
    if (!sec) {
        return true;
    }
    const struct wl_interface *iface = wl_global_get_interface(global);
    if (!iface || !iface->name) {
        return true;
    }
    static const char *const blocked_for_sandbox[] = {
        "wp_security_context_manager_v1",
        "zwlr_screencopy_manager_v1",
        "zwlr_export_dmabuf_manager_v1",
        "ext_image_copy_capture_manager_v1",
        "ext_output_image_capture_source_manager_v1",
        "ext_foreign_toplevel_image_capture_source_manager_v1",
        "zwlr_virtual_pointer_manager_v1",
        "zwp_virtual_keyboard_manager_v1",
        "zwp_input_method_manager_v2",
        "zwlr_data_control_manager_v1",
        "ext_data_control_manager_v1",
        "zwlr_output_manager_v1",
        "zwlr_output_power_manager_v1",
        "ext_session_lock_manager_v1",
        "zwlr_foreign_toplevel_manager_v1",
        "ext_foreign_toplevel_list_v1",
        "ext_workspace_manager_v1",
        "zwlr_layer_shell_v1",
    };
    for (size_t i = 0; i < sizeof(blocked_for_sandbox) / sizeof(blocked_for_sandbox[0]); ++i) {
        if (strcmp(iface->name, blocked_for_sandbox[i]) == 0) {
            return false;
        }
    }
    return true;
}

static DtwmView *find_xdg_view_by_toplevel_resource(
    DtwmServer *server, const struct wl_resource *toplevel_res
) {
    if (!server || !toplevel_res) return nullptr;
    DtwmView *v;
    wl_list_for_each(v, &server->views, link) {
        if (v->kind == DTWM_VIEW_XDG && v->xdg_toplevel &&
            v->xdg_toplevel->resource == toplevel_res) {
            return v;
        }
    }
    return nullptr;
}

static void sanitize_single_line_token(const char *src, char *dst, size_t dst_sz) {
    if (!dst || dst_sz == 0) return;
    size_t o = 0;
    if (src) {
        for (size_t i = 0; src[i] && o + 1 < dst_sz; ++i) {
            unsigned char ch = (unsigned char)src[i];
            if (ch == '\r' || ch == '\n' || ch == '\t') {
                dst[o++] = ' ';
            } else if (ch >= 0x20u) {
                dst[o++] = (char)ch;
            }
        }
    }
    dst[o] = '\0';
}

static void toplevel_tag_mgr_destroy(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void toplevel_tag_mgr_set_tag(
    struct wl_client *client,
    struct wl_resource *resource,
    struct wl_resource *toplevel_res,
    const char *tag
) {
    (void)client;
    DtwmServer *server = wl_resource_get_user_data(resource);
    DtwmView *view = find_xdg_view_by_toplevel_resource(server, toplevel_res);
    if (!view) return;
    sanitize_single_line_token(tag, view->toplevel_tag, sizeof(view->toplevel_tag));
    if (view->mapped && !view->session_rule_applied) {
        try_apply_wayland_session_rule(view);
    }
}

static void toplevel_tag_mgr_set_description(
    struct wl_client *client,
    struct wl_resource *resource,
    struct wl_resource *toplevel_res,
    const char *description
) {
    (void)client;
    DtwmServer *server = wl_resource_get_user_data(resource);
    DtwmView *view = find_xdg_view_by_toplevel_resource(server, toplevel_res);
    if (!view) return;
    sanitize_single_line_token(
        description, view->toplevel_description, sizeof(view->toplevel_description)
    );
}

static const struct xdg_toplevel_tag_manager_v1_interface g_toplevel_tag_mgr_impl = {
    .destroy = toplevel_tag_mgr_destroy,
    .set_toplevel_tag = toplevel_tag_mgr_set_tag,
    .set_toplevel_description = toplevel_tag_mgr_set_description,
};

static void bind_toplevel_tag_manager(
    struct wl_client *client, void *data, uint32_t version, uint32_t id
) {
    struct wl_resource *res = wl_resource_create(
        client, &xdg_toplevel_tag_manager_v1_interface, version < 1 ? (int)version : 1, id
    );
    if (!res) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(res, &g_toplevel_tag_mgr_impl, data, nullptr);
}

#define DTWM_MAX_WL_SESSION_ENTRIES 128
typedef struct {
    bool valid;
    bool consumed;
    char app_id[128];
    char tag[128];
    uint32_t workspace_mask;
    int x, y, w, h;
    bool maximized;
    bool minimized;
    bool sandboxed;
    char encoded_cmd[2048];
} DtwmWaylandSessionEntry;

static DtwmWaylandSessionEntry g_wl_session_entries[DTWM_MAX_WL_SESSION_ENTRIES];
static size_t g_wl_session_count = 0;

static const char *effective_view_app_id(const DtwmView *v) {
    if (!v) return "";
    if (v->is_sandboxed && v->sandbox_app_id[0]) {
        return v->sandbox_app_id;
    }
    if (v->kind == DTWM_VIEW_XDG && v->xdg_toplevel && v->xdg_toplevel->app_id &&
        v->xdg_toplevel->app_id[0]) {
        return v->xdg_toplevel->app_id;
    }
    return "";
}

static bool is_safe_flatpak_app_id(const char *s) {
    if (!s || !s[0]) return false;
    for (size_t i = 0; s[i]; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (!(isalnum(c) || c == '.' || c == '_' || c == '-')) {
            return false;
        }
    }
    return strchr(s, '.') != nullptr;
}

static bool is_cde_xsmp_managed_binary(const char *argv0) {
    if (!argv0 || !argv0[0]) return false;
    const char *base = strrchr(argv0, '/');
    base = base ? base + 1 : argv0;
    static const char *const xsmp_bins[] = {
        "dtsession", "dtwm", "dtwm-panel", "dtstyle", "dtfile",
        "dtpad", "dtterm", "dtmail", "dtcalc", "dthelpview",
    };
    for (size_t i = 0; i < sizeof(xsmp_bins) / sizeof(xsmp_bins[0]); ++i) {
        if (strcmp(base, xsmp_bins[i]) == 0) {
            return true;
        }
    }
    return false;
}

static bool encode_argv_token(const char *tok, char *out, size_t out_cap, size_t *io_pos) {
    static const char hex[] = "0123456789ABCDEF";
    size_t pos = *io_pos;
    if (!tok || !tok[0]) {
        if (pos + 3 >= out_cap) return false;
        memcpy(out + pos, "%00", 3);
        *io_pos = pos + 3;
        out[*io_pos] = '\0';
        return true;
    }
    for (size_t i = 0; tok[i]; ++i) {
        unsigned char c = (unsigned char)tok[i];
        bool safe = isalnum(c) || c == '_' || c == '-' || c == '.' ||
                    c == '/' || c == ':' || c == '=' || c == '+';
        if (safe) {
            if (pos + 1 >= out_cap) return false;
            out[pos++] = (char)c;
        } else {
            if (pos + 3 >= out_cap) return false;
            out[pos++] = '%';
            out[pos++] = hex[(c >> 4) & 0xF];
            out[pos++] = hex[c & 0xF];
        }
    }
    out[pos] = '\0';
    *io_pos = pos;
    return true;
}

static void capture_view_relaunch_cmd(const DtwmView *v, char *out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    out[0] = '\0';
    if (!v || v->kind != DTWM_VIEW_XDG || !v->xdg_toplevel) return;

    if (v->is_sandboxed) {
        if (strcmp(v->sandbox_engine, "org.flatpak") == 0 &&
            is_safe_flatpak_app_id(v->sandbox_app_id)) {
            snprintf(out, out_sz, "flatpak run %s", v->sandbox_app_id);
        } else {
            snprintf(out, out_sz, "-");
        }
        return;
    }

    struct wl_client *cli = wl_resource_get_client(v->xdg_toplevel->resource);
    pid_t pid = 0;
    uid_t uid = 0;
    gid_t gid = 0;
    wl_client_get_credentials(cli, &pid, &uid, &gid);
    if (pid <= 1) {
        snprintf(out, out_sz, "-");
        return;
    }

    char proc_path[64];
    snprintf(proc_path, sizeof(proc_path), "/proc/%ld/cmdline", (long)pid);
    int fd = open(proc_path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        snprintf(out, out_sz, "-");
        return;
    }
    char raw[4096];
    ssize_t nr = read(fd, raw, sizeof(raw) - 1);
    close(fd);
    if (nr <= 0) {
        snprintf(out, out_sz, "-");
        return;
    }
    raw[nr] = '\0';

    /* In hybrid XWayland sessions, classic CDE XSMP clients save/restore via dt.session */
    if (v->server && v->server->xwayland && is_cde_xsmp_managed_binary(raw)) {
        snprintf(out, out_sz, "-");
        return;
    }

    /* Resolve /proc/<pid>/exe for argv[0] when argv[0] is bare or relative */
    char exe_buf[PATH_MAX] = {0};
    if (raw[0] != '/') {
        char exe_link[64];
        snprintf(exe_link, sizeof(exe_link), "/proc/%ld/exe", (long)pid);
        ssize_t el = readlink(exe_link, exe_buf, sizeof(exe_buf) - 1);
        if (el > 0) exe_buf[el] = '\0';
    }

    size_t out_pos = 0;
    ssize_t off = 0;
    int arg_idx = 0;
    while (off < nr) {
        const char *tok = raw + off;
        size_t tlen = strlen(tok);
        if (arg_idx == 0 && exe_buf[0] == '/') {
            tok = exe_buf;
        }
        if (arg_idx > 0) {
            if (out_pos + 1 >= out_sz) break;
            out[out_pos++] = ' ';
        }
        if (!encode_argv_token(tok, out, out_sz, &out_pos)) {
            break;
        }
        arg_idx++;
        off += (ssize_t)tlen + 1;
    }
    if (out_pos == 0) {
        snprintf(out, out_sz, "-");
    }
}

static char *decode_argv_token(const char *enc, size_t len) {
    if (len == 3 && memcmp(enc, "%00", 3) == 0) {
        return strdup("");
    }
    char *dst = malloc(len + 1);
    if (!dst) return nullptr;
    size_t o = 0;
    for (size_t i = 0; i < len; ++i) {
        if (enc[i] == '%' && i + 2 < len) {
            int hi = ipc_hex_nibble(enc[i + 1]);
            int lo = ipc_hex_nibble(enc[i + 2]);
            if (hi >= 0 && lo >= 0) {
                dst[o++] = (char)((hi << 4) | lo);
                i += 2;
                continue;
            }
        }
        dst[o++] = enc[i];
    }
    dst[o] = '\0';
    return dst;
}

static bool spawn_encoded_wayland_cmd(DtwmServer *server, const char *encoded_cmd) {
    if (!server || !encoded_cmd || !encoded_cmd[0] || strcmp(encoded_cmd, "-") == 0) {
        return false;
    }
    char *argv_exec[64] = {nullptr};
    int argc_exec = 0;
    const char *p = encoded_cmd;
    while (*p && argc_exec < 63) {
        while (*p == ' ') p++;
        if (!*p) break;
        const char *sp = strchr(p, ' ');
        size_t len = sp ? (size_t)(sp - p) : strlen(p);
        char *decoded = decode_argv_token(p, len);
        if (!decoded) break;
        argv_exec[argc_exec++] = decoded;
        p += len;
    }
    if (argc_exec == 0 || !argv_exec[0] || !argv_exec[0][0]) {
        for (int i = 0; i < argc_exec; ++i) free(argv_exec[i]);
        return false;
    }

    pid_t pid = fork();
    if (pid == 0) {
        sigset_t empty_mask;
        sigemptyset(&empty_mask);
        sigprocmask(SIG_SETMASK, &empty_mask, nullptr);
        setsid();
        pid_t gpid = fork();
        if (gpid != 0) {
            _exit(0);
        }
        if (server->wayland_socket) {
            setenv("WAYLAND_DISPLAY", server->wayland_socket, 1);
        }
        if (server->xwayland && server->xwayland->display_name) {
            setenv("DISPLAY", server->xwayland->display_name, 1);
        } else if (server->no_xwayland) {
            unsetenv("DISPLAY");
        }
        const char *home = getenv("HOME");
        if (home && home[0]) {
            (void)chdir(home);
        }
        execvp(argv_exec[0], argv_exec);
        _exit(127);
    }
    if (pid > 0) {
        (void)waitpid(pid, nullptr, 0);
    }
    for (int i = 0; i < argc_exec; ++i) {
        free(argv_exec[i]);
    }
    return pid > 0;
}

static void try_apply_wayland_session_rule(DtwmView *view) {
    if (!view || view->session_rule_applied || view->kind != DTWM_VIEW_XDG ||
        view->is_panel || view->is_subpanel || view->is_lock_dialog ||
        view->is_desktop_pin || view->is_swallowed || g_wl_session_count == 0) {
        return;
    }
    const char *app_id = effective_view_app_id(view);
    if (!app_id[0]) {
        return;
    }
    const char *tag = view->toplevel_tag;
    DtwmWaylandSessionEntry *match = nullptr;

    /* 1. Exact (app_id, tag) match first when tag is non-empty */
    if (tag[0]) {
        for (size_t i = 0; i < g_wl_session_count; ++i) {
            DtwmWaylandSessionEntry *e = &g_wl_session_entries[i];
            if (e->valid && !e->consumed &&
                strcmp(e->app_id, app_id) == 0 && strcmp(e->tag, tag) == 0) {
                match = e;
                break;
            }
        }
        if (!match) {
            return;
        }
    } else {
        /* If an unconsumed tagged rule exists for this app_id and no untagged rule exists,
         * wait briefly in case set_toplevel_tag arrives right after set_app_id/map; otherwise
         * consume an untagged rule immediately. */
        for (size_t i = 0; i < g_wl_session_count; ++i) {
            DtwmWaylandSessionEntry *e = &g_wl_session_entries[i];
            if (e->valid && !e->consumed &&
                strcmp(e->app_id, app_id) == 0 && e->tag[0] == '\0') {
                match = e;
                break;
            }
        }
        if (!match) {
            return;
        }
    }

    match->consumed = true;
    view->session_rule_applied = true;

    DtwmServer *server = view->server;
    uint32_t valid_ws_bits = (1u << server->num_workspaces) - 1u;
    uint32_t mask = match->workspace_mask & valid_ws_bits;
    if (mask == 0) mask = 1u << server->current_workspace;
    dtwm_view_set_workspace_mask(view, mask);

    int rw = match->w > 48 ? match->w : view->client_w;
    int rh = match->h > 48 ? match->h : view->client_h;
    view_apply_geometry(view, match->x, match->y, rw, rh);
    if (match->maximized) {
        view_set_maximized(view, true);
    }
    if (match->minimized) {
        view_set_minimized(view, true);
    }
    if (view->frame_tree) {
        wlr_scene_node_set_enabled(
            &view->frame_tree->node, !view->minimized && dtwm_view_visible_on_current_ws(view)
        );
    }
}

static size_t dtwm_save_wayland_session(DtwmServer *server, const char *path) {
    if (!server || !path || !path[0]) return 0;
    char dir_copy[PATH_MAX];
    snprintf(dir_copy, sizeof(dir_copy), "%s", path);
    char *slash = strrchr(dir_copy, '/');
    if (slash && slash > dir_copy) {
        *slash = '\0';
        for (char *p = dir_copy + 1; *p; ++p) {
            if (*p == '/') {
                *p = '\0';
                (void)mkdir(dir_copy, 0700);
                *p = '/';
            }
        }
        (void)mkdir(dir_copy, 0700);
    }

    char tmp_path[PATH_MAX];
    int tn = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%ld", path, (long)getpid());
    if (tn <= 0 || (size_t)tn >= sizeof(tmp_path)) return 0;

    int fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return 0;
    FILE *fp = fdopen(fd, "w");
    if (!fp) {
        close(fd);
        unlink(tmp_path);
        return 0;
    }

    fprintf(fp, "# DTWM_WAYLAND_SESSION_V1\n");
    size_t saved = 0;
    DtwmView *v;
    /* Iterate reverse so bottom-to-top Z-order is preserved when restored */
    wl_list_for_each_reverse(v, &server->views, link) {
        if (!v->mapped || v->kind != DTWM_VIEW_XDG || !v->xdg_toplevel ||
            v->is_panel || v->is_subpanel || v->is_lock_dialog ||
            v->is_desktop_pin || v->is_swallowed) {
            continue;
        }
        const char *app_id = effective_view_app_id(v);
        if (!app_id[0]) continue;

        int sx = (v->maximized && v->has_saved_geom) ? v->saved_x : v->x;
        int sy = (v->maximized && v->has_saved_geom) ? v->saved_y : v->y;
        int sw = (v->maximized && v->has_saved_geom) ? v->saved_w : v->client_w;
        int sh = (v->maximized && v->has_saved_geom) ? v->saved_h : v->client_h;

        char cmd_buf[2048];
        capture_view_relaunch_cmd(v, cmd_buf, sizeof(cmd_buf));

        fprintf(
            fp,
            "%s\t%s\t0x%x\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%s\n",
            app_id,
            v->toplevel_tag[0] ? v->toplevel_tag : "-",
            v->workspace_mask,
            sx, sy, sw, sh,
            v->maximized ? 1 : 0,
            v->minimized ? 1 : 0,
            v->is_sandboxed ? 1 : 0,
            cmd_buf[0] ? cmd_buf : "-"
        );
        saved++;
    }
    fflush(fp);
    fsync(fileno(fp));
    fclose(fp);
    if (rename(tmp_path, path) != 0) {
        unlink(tmp_path);
        return 0;
    }

    char status_buf[PATH_MAX + 64];
    int sn = snprintf(status_buf, sizeof(status_buf), "saved=%zu;path=%s", saved, path);
    if (sn > 0) {
        dtwm_native_ipc_publish_prop(
            server, "_DT_WAYLAND_SESSION_STATUS", status_buf, (size_t)sn
        );
    }
    return saved;
}

static size_t dtwm_load_wayland_session(const char *path) {
    g_wl_session_count = 0;
    if (!path || !path[0]) return 0;
    FILE *fp = fopen(path, "r");
    if (!fp) return 0;

    char line[4096];
    while (g_wl_session_count < DTWM_MAX_WL_SESSION_ENTRIES &&
           fgets(line, sizeof(line), fp)) {
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (line[0] == '\0' || line[0] == '#') continue;

        char *fields[11] = {nullptr};
        int nf = 0;
        char *p = line;
        while (nf < 11) {
            fields[nf++] = p;
            if (nf == 11) break;
            char *tab = strchr(p, '\t');
            if (!tab) break;
            *tab = '\0';
            p = tab + 1;
        }
        if (nf < 11) continue;

        DtwmWaylandSessionEntry *e = &g_wl_session_entries[g_wl_session_count];
        memset(e, 0, sizeof(*e));
        e->valid = true;
        snprintf(e->app_id, sizeof(e->app_id), "%s", fields[0]);
        if (strcmp(fields[1], "-") != 0) {
            snprintf(e->tag, sizeof(e->tag), "%s", fields[1]);
        }
        e->workspace_mask = (uint32_t)strtoul(fields[2], nullptr, 0);
        e->x = atoi(fields[3]);
        e->y = atoi(fields[4]);
        e->w = atoi(fields[5]);
        e->h = atoi(fields[6]);
        e->maximized = atoi(fields[7]) != 0;
        e->minimized = atoi(fields[8]) != 0;
        e->sandboxed = atoi(fields[9]) != 0;
        snprintf(e->encoded_cmd, sizeof(e->encoded_cmd), "%s", fields[10]);
        g_wl_session_count++;
    }
    fclose(fp);
    return g_wl_session_count;
}

static size_t dtwm_restore_wayland_session(DtwmServer *server, const char *path, bool launch_apps) {
    size_t loaded = dtwm_load_wayland_session(path);
    size_t spawned = 0;

    /* Apply loaded rules immediately to any already-mapped matching views */
    DtwmView *v;
    wl_list_for_each(v, &server->views, link) {
        if (v->mapped && v->kind == DTWM_VIEW_XDG && !v->session_rule_applied) {
            try_apply_wayland_session_rule(v);
        }
    }

    if (launch_apps) {
        /* Avoid spawning duplicate instances of identical command lines for multi-window apps
         * unless the command line itself differs (e.g. separate invocations). */
        for (size_t i = 0; i < loaded; ++i) {
            DtwmWaylandSessionEntry *e = &g_wl_session_entries[i];
            if (!e->valid || e->consumed || strcmp(e->encoded_cmd, "-") == 0) {
                continue;
            }
            bool dup_same_app_cmd = false;
            for (size_t j = 0; j < i; ++j) {
                if (g_wl_session_entries[j].valid &&
                    strcmp(g_wl_session_entries[j].app_id, e->app_id) == 0 &&
                    strcmp(g_wl_session_entries[j].encoded_cmd, e->encoded_cmd) == 0) {
                    dup_same_app_cmd = true;
                    break;
                }
            }
            if (!dup_same_app_cmd && spawn_encoded_wayland_cmd(server, e->encoded_cmd)) {
                spawned++;
            }
        }
    }

    char status_buf[PATH_MAX + 64];
    int sn = snprintf(
        status_buf, sizeof(status_buf), "rules=%zu;spawned=%zu;path=%s", loaded, spawned, path ? path : ""
    );
    if (sn > 0) {
        dtwm_native_ipc_publish_prop(
            server, "_DT_WAYLAND_SESSION_STATUS", status_buf, (size_t)sn
        );
    }
    return loaded;
}

bool dtwm_wayland_session_handle_wm_request(DtwmServer *server, const char *cmd) {
    if (!server || !cmd) return false;
    if (strcmp(cmd, "f.toggle_overview") == 0 ||
        (strncmp(cmd, "f.toggle_overview", 17) == 0 && isspace((unsigned char)cmd[17]))) {
        dtwm_overview_toggle(server);
        return true;
    }
    if (strcmp(cmd, "f.show_overview") == 0 ||
        (strncmp(cmd, "f.show_overview", 15) == 0 && isspace((unsigned char)cmd[15]))) {
        dtwm_overview_set_visible(server, true);
        return true;
    }
    if (strcmp(cmd, "f.hide_overview") == 0 ||
        (strncmp(cmd, "f.hide_overview", 15) == 0 && isspace((unsigned char)cmd[15]))) {
        dtwm_overview_set_visible(server, false);
        return true;
    }
    if (strncmp(cmd, "f.set_output_color_profile", 26) == 0 && isspace((unsigned char)cmd[26])) {
        const char *p = cmd + 27;
        while (*p && isspace((unsigned char)*p)) p++;
        char target[64] = {0};
        size_t ti = 0;
        while (*p && !isspace((unsigned char)*p) && ti + 1 < sizeof(target)) {
            target[ti++] = *p++;
        }
        target[ti] = '\0';
        while (*p && isspace((unsigned char)*p)) p++;
        if (target[0] && *p) {
            bool all = (strcasecmp(target, "all") == 0);
            char *endp = nullptr;
            long idx = all ? -1 : strtol(target, &endp, 10);
            bool numeric = (!all && endp && *endp == '\0' && idx >= 0);
            DtwmOutput *o;
            wl_list_for_each(o, &server->outputs, link) {
                bool match = all ||
                             (numeric && o->output_idx == (uint32_t)idx) ||
                             (o->wlr_output && o->wlr_output->name &&
                              strcmp(o->wlr_output->name, target) == 0);
                if (match) {
                    if (dtwm_apply_output_color_profile(o, p) &&
                        o->wlr_output && o->wlr_output->name) {
                        dtwm_power_display_record_color_profile(server, o->wlr_output->name, p);
                    }
                }
            }
            refresh_all_views_hdr_tonemap(server);
            publish_color_state_ipc(
                server, server->focused_view ? view_wlr_surface(server->focused_view) : nullptr
            );
        }
        return true;
    }
    if (strncmp(cmd, "f.save_wayland_session", 22) == 0 && isspace((unsigned char)cmd[22])) {
        const char *arg = cmd + 23;
        while (*arg && isspace((unsigned char)*arg)) arg++;
        if (*arg) {
            (void)dtwm_save_wayland_session(server, arg);
        }
        return true;
    }
    if (strncmp(cmd, "f.load_wayland_session", 22) == 0 && isspace((unsigned char)cmd[22])) {
        const char *arg = cmd + 23;
        while (*arg && isspace((unsigned char)*arg)) arg++;
        if (*arg) {
            (void)dtwm_restore_wayland_session(server, arg, false);
        }
        return true;
    }
    if (strncmp(cmd, "f.restore_wayland_session", 25) == 0 && isspace((unsigned char)cmd[25])) {
        const char *arg = cmd + 26;
        while (*arg && isspace((unsigned char)*arg)) arg++;
        if (*arg) {
            (void)dtwm_restore_wayland_session(server, arg, true);
        }
        return true;
    }
    return false;
}

static int handle_signal_quit(int sig_num, void *data) {
    (void)sig_num;
    struct wl_display *display = data;
    wl_display_terminate(display);
    return 0;
}

int main(int argc, char **argv) {
    const char *startup_cmd = nullptr;
    const char *status_file = nullptr;
    const char *swallow_client = nullptr;
    const char *profile_arg = nullptr;
    const char *wayland_session_db = nullptr;
    bool restore_wayland_clients = false;
    bool greeter_mode = false;
    bool no_panel = false;
    bool no_open_icons = false;
    bool large_icons = false;
    bool no_xwayland = false;
    const char *env_nox = getenv("DTWM_WAYLAND_NO_XWAYLAND");
    if (env_nox && (!strcmp(env_nox, "1") || !strcasecmp(env_nox, "true"))) {
        no_xwayland = true;
    }

    int opt_output_dpi[16] = {0};
    char opt_output_dpi_names[16][64] = {{0}};
    int opt_output_dpi_vals[16] = {0};
    int opt_output_dpi_count = 0;

    static const struct option long_opts[] = {
        {"startup", required_argument, nullptr, 's'},
        {"status-file", required_argument, nullptr, 'f'},
        {"swallow", required_argument, nullptr, 'w'},
        {"appearance-profile", required_argument, nullptr, 'A'},
        {"output-dpi", required_argument, nullptr, 'D'},
        {"session", no_argument, nullptr, 'S'},
        {"greeter", no_argument, nullptr, 'g'},
        {"no-panel", no_argument, nullptr, 'P'},
        {"no-open-window-icons", no_argument, nullptr, 'I'},
        {"large-icons", no_argument, nullptr, 'L'},
        {"no-xwayland", no_argument, nullptr, 'X'},
        {"xwayland", no_argument, nullptr, 1003},
        {"wayland-session-db", required_argument, nullptr, 1001},
        {"restore-wayland-clients", no_argument, nullptr, 1002},
        {"help", no_argument, nullptr, 'h'},
        {nullptr, 0, nullptr, 0},
    };
    int opt;
    while ((opt = getopt_long(argc, argv, "s:f:w:A:D:SgPILXh", long_opts, nullptr)) != -1) {
        switch (opt) {
        case 's': startup_cmd = optarg; break;
        case 'f': status_file = optarg; break;
        case 'w': swallow_client = optarg; break;
        case 'A': profile_arg = optarg; break;
        case 'D': {
            unsigned int oidx = 0;
            int odpi = 96;
            char eq_chk = '\0';
            if (sscanf(optarg, "%u%c%d", &oidx, &eq_chk, &odpi) == 3 &&
                eq_chk == '=' && oidx < 16 && odpi >= 1 && odpi <= 4096) {
                opt_output_dpi[oidx] = odpi;
            } else {
                const char *eq = strchr(optarg, '=');
                if (eq && eq > optarg && opt_output_dpi_count < 16) {
                    int ndpi = atoi(eq + 1);
                    size_t nlen = (size_t)(eq - optarg);
                    if (ndpi >= 1 && ndpi <= 4096 && nlen < sizeof(opt_output_dpi_names[0])) {
                        memcpy(opt_output_dpi_names[opt_output_dpi_count], optarg, nlen);
                        opt_output_dpi_names[opt_output_dpi_count][nlen] = '\0';
                        opt_output_dpi_vals[opt_output_dpi_count] = ndpi;
                        opt_output_dpi_count++;
                    }
                }
            }
            break;
        }
        case 'S': break;
        case 'g': greeter_mode = true; break;
        case 'P': no_panel = true; break;
        case 'I': no_open_icons = true; break;
        case 'L': large_icons = true; break;
        case 'X': no_xwayland = true; break;
        case 1003: no_xwayland = false; break;
        case 1001: wayland_session_db = optarg; break;
        case 1002: restore_wayland_clients = true; break;
        case 'h':
            printf(
                "Usage: %s [--session] [--greeter] [--no-xwayland] [--no-panel] [--no-open-window-icons] "
                "[--large-icons] [--appearance-profile NAME] [--swallow NAME] "
                "[--status-file PATH] [--startup CMD]\n",
                argv[0]
            );
            return 0;
        default:
            return 2;
        }
    }

    wlr_log_init(WLR_INFO, nullptr);

    DtwmServer server = {0};
    server.no_xwayland = no_xwayland;
    server.native_ipc_fd = -1;
    memcpy(server.initial_output_dpi, opt_output_dpi, sizeof(opt_output_dpi));
    memcpy(server.cli_output_dpi_names, opt_output_dpi_names, sizeof(opt_output_dpi_names));
    memcpy(server.cli_output_dpi_vals, opt_output_dpi_vals, sizeof(opt_output_dpi_vals));
    server.cli_output_dpi_count = opt_output_dpi_count;
    server.status_file = status_file;
    {
        char resolved[PATH_MAX];
        if (argv[0] && realpath(argv[0], resolved)) {
            char *slash = strrchr(resolved, '/');
            if (slash) {
                *slash = '\0';
                snprintf(server.exe_dir, sizeof(server.exe_dir), "%s", resolved);
            }
        }
    }
    dtwm_palette_init_default(&server.palette);
    wl_list_init(&server.outputs);
    wl_list_init(&server.views);
    wl_list_init(&server.popups);
    wl_list_init(&server.keyboards);
    wl_list_init(&server.pointers);
    wl_list_init(&server.touches);
    wl_list_init(&server.tablets);
    wl_list_init(&server.tablet_pads);
    wl_list_init(&server.tablet_tools);
    wl_list_init(&server.activation_tokens);
    wl_list_init(&server.tracked_pointer_constraints);
    wl_list_init(&server.tracked_shortcuts_inhibitors);
    wl_list_init(&server.xdg_dialogs);
    wl_list_init(&server.tearing_controls);
    wl_list_init(&server.fifo_surfaces);
    wl_list_init(&server.commit_timing_surfaces);

    server.wl_display = wl_display_create();
    if (!server.wl_display) {
        return 1;
    }

    struct wl_event_loop *ev_loop = wl_display_get_event_loop(server.wl_display);
    server.sigint_source = wl_event_loop_add_signal(ev_loop, SIGINT, handle_signal_quit, server.wl_display);
    server.sigterm_source = wl_event_loop_add_signal(ev_loop, SIGTERM, handle_signal_quit, server.wl_display);

    ensure_seatd_backend_env();
    server.backend = wlr_backend_autocreate(ev_loop, &server.wlr_session);
    if (!server.backend) {
        fprintf(stderr, "dtwm-wayland: failed to create wlroots backend\n");
        return 1;
    }
    wl_list_init(&server.new_input.link);
    wl_list_init(&server.new_output.link);
    server.backend_destroy.notify = handle_backend_destroy;
    wl_signal_add(&server.backend->events.destroy, &server.backend_destroy);

    server.renderer = create_smart_wlr_renderer(
        server.backend, server.renderer_name, sizeof(server.renderer_name)
    );
    if (!server.renderer) {
        fprintf(stderr, "dtwm-wayland: failed to create wlroots renderer\n");
        return 1;
    }
    if (!wlr_renderer_init_wl_shm(server.renderer, server.wl_display)) {
        fprintf(stderr, "dtwm-wayland: failed to initialize wl_shm\n");
        return 1;
    }
    if (wlr_renderer_get_texture_formats(server.renderer, WLR_BUFFER_CAP_DMABUF) != nullptr) {
        server.linux_dmabuf = wlr_linux_dmabuf_v1_create_with_renderer(
            server.wl_display, 4, server.renderer
        );
        if (server.linux_dmabuf) {
            int r_drm_fd = wlr_renderer_get_drm_fd(server.renderer);
            if (r_drm_fd >= 0 &&
                server.renderer->features.timeline &&
                server.backend->features.timeline) {
                server.drm_syncobj_mgr = wlr_linux_drm_syncobj_manager_v1_create(
                    server.wl_display, 1, r_drm_fd
                );
            }
        }
    }

    server.allocator = wlr_allocator_autocreate(server.backend, server.renderer);
    if (!server.allocator) {
        fprintf(stderr, "dtwm-wayland: failed to create wlroots allocator\n");
        return 1;
    }

    server.compositor = wlr_compositor_create(server.wl_display, 6, server.renderer);
    wlr_subcompositor_create(server.wl_display);
    wlr_data_device_manager_create(server.wl_display);
    wlr_data_control_manager_v1_create(server.wl_display);
#ifdef HAVE_WLR_EXT_DATA_CONTROL_V1
    if (wlr_ext_data_control_manager_v1_create(server.wl_display, 1) != nullptr) {
        server.ext_data_control_enabled = true;
    }
#endif
    wlr_primary_selection_v1_device_manager_create(server.wl_display);
    wlr_viewporter_create(server.wl_display);
    wlr_fractional_scale_manager_v1_create(server.wl_display, 1);
    wlr_screencopy_manager_v1_create(server.wl_display);
    server.presentation = wlr_presentation_create(server.wl_display, server.backend, 2);
    server.single_pixel_mgr = wlr_single_pixel_buffer_manager_v1_create(server.wl_display);
    server.alpha_modifier_mgr = wlr_alpha_modifier_v1_create(server.wl_display);
    server.security_context_mgr = wlr_security_context_manager_v1_create(server.wl_display);
    wl_display_set_global_filter(server.wl_display, dtwm_wayland_global_filter, &server);
    server.toplevel_tag_global = wl_global_create(
        server.wl_display, &xdg_toplevel_tag_manager_v1_interface, 1, &server, bind_toplevel_tag_manager
    );

    server.output_layout = wlr_output_layout_create(server.wl_display);
    wlr_xdg_output_manager_v1_create(server.wl_display, server.output_layout);

    server.scene = wlr_scene_create();
    if (server.linux_dmabuf) {
        wlr_scene_set_linux_dmabuf_v1(server.scene, server.linux_dmabuf);
    }
    server.scene_layout = wlr_scene_attach_output_layout(server.scene, server.output_layout);

    /* Ordered scene-graph layers */
    server.bg_tree = wlr_scene_tree_create(&server.scene->tree);
    server.layer_bg_tree = wlr_scene_tree_create(&server.scene->tree);
    server.layer_bottom_tree = wlr_scene_tree_create(&server.scene->tree);
    server.desktop_icon_tree = wlr_scene_tree_create(&server.scene->tree);
    server.workspace_tree = wlr_scene_tree_create(&server.scene->tree);
    server.layer_top_tree = wlr_scene_tree_create(&server.scene->tree);
    server.panel_swallow_tree = wlr_scene_tree_create(&server.scene->tree);
    server.unmanaged_xwayland_tree = wlr_scene_tree_create(&server.scene->tree);
    server.popup_tree = wlr_scene_tree_create(&server.scene->tree);
    server.overlay_tree = wlr_scene_tree_create(&server.scene->tree);
    server.layer_overlay_tree = wlr_scene_tree_create(&server.scene->tree);

    server.snap_preview_buf = wlr_scene_buffer_create(server.overlay_tree, nullptr);
    wlr_scene_node_set_enabled(&server.snap_preview_buf->node, false);
    server.wireframe_buf = wlr_scene_buffer_create(server.overlay_tree, nullptr);
    wlr_scene_node_set_enabled(&server.wireframe_buf->node, false);
    server.anim_tree = wlr_scene_tree_create(server.overlay_tree);
    wlr_scene_node_set_enabled(&server.anim_tree->node, false);
    server.anim_trail_buf = wlr_scene_buffer_create(server.anim_tree, nullptr);
    wlr_scene_node_set_enabled(&server.anim_trail_buf->node, false);
    server.anim_client_buf = wlr_scene_buffer_create(server.anim_tree, nullptr);
    wlr_scene_node_set_enabled(&server.anim_client_buf->node, false);
    server.anim_icon_buf = wlr_scene_buffer_create(server.anim_tree, nullptr);
    wlr_scene_node_set_enabled(&server.anim_icon_buf->node, false);
    server.anim_frame_buf = wlr_scene_buffer_create(server.anim_tree, nullptr);
    wlr_scene_node_set_enabled(&server.anim_frame_buf->node, false);
    server.anim_timer = wl_event_loop_add_timer(ev_loop, handle_anim_timer, &server);
    server.resize_flush_timer = wl_event_loop_add_timer(ev_loop, handle_resize_flush_timer, &server);
    server.menu_buf = wlr_scene_buffer_create(server.overlay_tree, nullptr);
    wlr_scene_node_set_enabled(&server.menu_buf->node, false);
    server.switcher_buf = wlr_scene_buffer_create(server.overlay_tree, nullptr);
    wlr_scene_node_set_enabled(&server.switcher_buf->node, false);
    server.osd_buf = wlr_scene_buffer_create(server.overlay_tree, nullptr);
    wlr_scene_node_set_enabled(&server.osd_buf->node, false);
    server.osd_timer = wl_event_loop_add_timer(ev_loop, handle_osd_timer, &server);

    server.overview_tree = wlr_scene_tree_create(server.overlay_tree);
    wlr_scene_node_set_enabled(&server.overview_tree->node, false);
    {
        float ov_bg[4] = { 0.08f, 0.11f, 0.16f, 0.86f };
        server.overview_bg_rect = wlr_scene_rect_create(server.overview_tree, 1, 1, ov_bg);
        wlr_scene_node_set_enabled(&server.overview_bg_rect->node, false);
    }
    server.overview_ws_buf = wlr_scene_buffer_create(server.overview_tree, nullptr);
    if (server.overview_ws_buf) {
        server.overview_ws_buf->point_accepts_input = overview_reject_input;
        wlr_scene_node_set_enabled(&server.overview_ws_buf->node, false);
    }
    for (int i = 0; i < DTWM_OVERVIEW_MAX_CARDS; ++i) {
        server.overview_card_buf[i] = wlr_scene_buffer_create(server.overview_tree, nullptr);
        if (server.overview_card_buf[i]) {
            server.overview_card_buf[i]->point_accepts_input = overview_reject_input;
            wlr_scene_node_set_enabled(&server.overview_card_buf[i]->node, false);
        }
        server.overview_thumb_buf[i] = wlr_scene_buffer_create(server.overview_tree, nullptr);
        if (server.overview_thumb_buf[i]) {
            server.overview_thumb_buf[i]->point_accepts_input = overview_reject_input;
            wlr_scene_node_set_enabled(&server.overview_thumb_buf[i]->node, false);
        }
    }

    server.move_opaque = true;
    server.focus_follows_mouse = false;
    server.focus_auto_raise = true;
    server.allow_primary_on_top = false;
    server.legacy_animate_minimize = true;
    server.minimize_anim_style = DTWM_ANIM_STYLE_AUTO;
    server.maximize_anim_style = DTWM_ANIM_STYLE_AUTO;
    server.anim_speed = DTWM_ANIM_SPEED_STANDARD;
    server.show_task_switcher = true;
    server.double_click_ms = 500;
    server.cursor_size = 24;

    dtwm_workspaces_init(&server);
    dtwm_icons_init(&server);
    dtwm_lock_init(&server);
    dtwm_output_mgmt_init(&server);
    dtwm_ime_init(&server);
    dtwm_power_display_init(&server);
    dtwm_a11y_init(&server);
    server.greeter_mode = greeter_mode;
    if (greeter_mode || no_panel) {
        server.show_front_panel = false;
    }
    if (greeter_mode || no_open_icons) {
        server.show_open_window_icons = false;
    }
    if (large_icons) {
        server.large_icons = true;
    }
    if (swallow_client && swallow_client[0]) {
        snprintf(server.swallow_client_name, sizeof(server.swallow_client_name), "%s", swallow_client);
    }
    if (profile_arg && profile_arg[0]) {
        dtwm_server_apply_appearance_profile(&server, dtwm_parse_appearance_profile(profile_arg));
    }

    server.new_output.notify = handle_new_output;
    wl_signal_add(&server.backend->events.new_output, &server.new_output);

    server.xdg_shell = wlr_xdg_shell_create(server.wl_display, 5);
    server.new_xdg_toplevel.notify = handle_new_xdg_toplevel;
    wl_signal_add(&server.xdg_shell->events.new_toplevel, &server.new_xdg_toplevel);
    server.new_xdg_popup.notify = handle_new_xdg_popup;
    wl_signal_add(&server.xdg_shell->events.new_popup, &server.new_xdg_popup);

    server.xdg_decoration_mgr = wlr_xdg_decoration_manager_v1_create(server.wl_display);
    server.new_xdg_decoration.notify = handle_new_xdg_decoration;
    wl_signal_add(&server.xdg_decoration_mgr->events.new_toplevel_decoration, &server.new_xdg_decoration);

    server.xdg_wm_dialog = wlr_xdg_wm_dialog_v1_create(server.wl_display, 1);
    if (server.xdg_wm_dialog) {
        server.new_xdg_dialog.notify = handle_new_xdg_dialog;
        wl_signal_add(&server.xdg_wm_dialog->events.new_dialog, &server.new_xdg_dialog);
    }
    server.tearing_control_mgr = wlr_tearing_control_manager_v1_create(server.wl_display, 1);
    if (server.tearing_control_mgr) {
        server.new_tearing_control.notify = handle_new_tearing_control;
        wl_signal_add(
            &server.tearing_control_mgr->events.new_object, &server.new_tearing_control
        );
    }
    server.fifo_mgr_global = wl_global_create(
        server.wl_display, &wp_fifo_manager_v1_interface, 1, &server, bind_fifo_manager
    );
    server.commit_timing_mgr_global = wl_global_create(
        server.wl_display, &wp_commit_timing_manager_v1_interface, 1, &server,
        bind_commit_timing_manager
    );

    server.xdg_activation = wlr_xdg_activation_v1_create(server.wl_display);
    if (server.xdg_activation) {
        server.xdg_activation->token_timeout_msec = 15000;
        server.xdg_activation_new_token.notify = handle_xdg_activation_new_token;
        wl_signal_add(&server.xdg_activation->events.new_token, &server.xdg_activation_new_token);
        server.xdg_activation_request_activate.notify = handle_xdg_activation_request_activate;
        wl_signal_add(
            &server.xdg_activation->events.request_activate, &server.xdg_activation_request_activate
        );
    }

    server.layer_shell = wlr_layer_shell_v1_create(server.wl_display, 4);
    server.new_layer_surface.notify = handle_new_layer_surface;
    wl_signal_add(&server.layer_shell->events.new_surface, &server.new_layer_surface);

    server.cursor = wlr_cursor_create();
    wlr_cursor_attach_output_layout(server.cursor, server.output_layout);
    server.cursor_mgr = wlr_xcursor_manager_create(nullptr, 24);
    wlr_xcursor_manager_load(server.cursor_mgr, 1.0f);

    server.cursor_motion.notify = handle_cursor_motion;
    wl_signal_add(&server.cursor->events.motion, &server.cursor_motion);
    server.cursor_motion_absolute.notify = handle_cursor_motion_absolute;
    wl_signal_add(&server.cursor->events.motion_absolute, &server.cursor_motion_absolute);
    server.cursor_button.notify = handle_cursor_button;
    wl_signal_add(&server.cursor->events.button, &server.cursor_button);
    server.cursor_axis.notify = handle_cursor_axis;
    wl_signal_add(&server.cursor->events.axis, &server.cursor_axis);
    server.cursor_frame.notify = handle_cursor_frame;
    wl_signal_add(&server.cursor->events.frame, &server.cursor_frame);
    server.cursor_touch_down.notify = handle_cursor_touch_down;
    wl_signal_add(&server.cursor->events.touch_down, &server.cursor_touch_down);
    server.cursor_touch_up.notify = handle_cursor_touch_up;
    wl_signal_add(&server.cursor->events.touch_up, &server.cursor_touch_up);
    server.cursor_touch_motion.notify = handle_cursor_touch_motion;
    wl_signal_add(&server.cursor->events.touch_motion, &server.cursor_touch_motion);
    server.cursor_touch_cancel.notify = handle_cursor_touch_cancel;
    wl_signal_add(&server.cursor->events.touch_cancel, &server.cursor_touch_cancel);
    server.cursor_touch_frame.notify = handle_cursor_touch_frame;
    wl_signal_add(&server.cursor->events.touch_frame, &server.cursor_touch_frame);
    server.cursor_tablet_tool_axis.notify = handle_cursor_tablet_tool_axis;
    wl_signal_add(&server.cursor->events.tablet_tool_axis, &server.cursor_tablet_tool_axis);
    server.cursor_tablet_tool_proximity.notify = handle_cursor_tablet_tool_proximity;
    wl_signal_add(
        &server.cursor->events.tablet_tool_proximity, &server.cursor_tablet_tool_proximity
    );
    server.cursor_tablet_tool_tip.notify = handle_cursor_tablet_tool_tip;
    wl_signal_add(&server.cursor->events.tablet_tool_tip, &server.cursor_tablet_tool_tip);
    server.cursor_tablet_tool_button.notify = handle_cursor_tablet_tool_button;
    wl_signal_add(&server.cursor->events.tablet_tool_button, &server.cursor_tablet_tool_button);

    server.tablet_v2_mgr = wlr_tablet_v2_create(server.wl_display);
    {
        static const enum wp_color_manager_v1_render_intent k_cm_intents[] = {
            WP_COLOR_MANAGER_V1_RENDER_INTENT_PERCEPTUAL,
            WP_COLOR_MANAGER_V1_RENDER_INTENT_RELATIVE,
        };
        static const enum wp_color_manager_v1_transfer_function k_cm_tfs[] = {
            WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_SRGB,
            WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_GAMMA22,
            WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_BT1886,
            WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_EXT_LINEAR,
            WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_ST2084_PQ,
            WP_COLOR_MANAGER_V1_TRANSFER_FUNCTION_HLG,
        };
        static const enum wp_color_manager_v1_primaries k_cm_primaries[] = {
            WP_COLOR_MANAGER_V1_PRIMARIES_SRGB,
            WP_COLOR_MANAGER_V1_PRIMARIES_DISPLAY_P3,
            WP_COLOR_MANAGER_V1_PRIMARIES_DCI_P3,
            WP_COLOR_MANAGER_V1_PRIMARIES_ADOBE_RGB,
            WP_COLOR_MANAGER_V1_PRIMARIES_BT2020,
        };
        struct wlr_color_manager_v1_options cm_opts = {
            .features = {
                .parametric = true,
                .set_mastering_display_primaries = true,
            },
            .render_intents = k_cm_intents,
            .render_intents_len = sizeof(k_cm_intents) / sizeof(k_cm_intents[0]),
            .transfer_functions = k_cm_tfs,
            .transfer_functions_len = sizeof(k_cm_tfs) / sizeof(k_cm_tfs[0]),
            .primaries = k_cm_primaries,
            .primaries_len = sizeof(k_cm_primaries) / sizeof(k_cm_primaries[0]),
        };
        server.color_manager = wlr_color_manager_v1_create(server.wl_display, 1, &cm_opts);
    }
    server.pointer_gestures = wlr_pointer_gestures_v1_create(server.wl_display);
    server.relative_pointer_mgr = wlr_relative_pointer_manager_v1_create(server.wl_display);
    server.pointer_constraints = wlr_pointer_constraints_v1_create(server.wl_display);
    if (server.pointer_constraints) {
        server.new_pointer_constraint.notify = handle_new_pointer_constraint;
        wl_signal_add(
            &server.pointer_constraints->events.new_constraint, &server.new_pointer_constraint
        );
    }
    server.shortcuts_inhibit_mgr = wlr_keyboard_shortcuts_inhibit_v1_create(server.wl_display);
    if (server.shortcuts_inhibit_mgr) {
        server.new_shortcuts_inhibitor.notify = handle_new_shortcuts_inhibitor;
        wl_signal_add(
            &server.shortcuts_inhibit_mgr->events.new_inhibitor, &server.new_shortcuts_inhibitor
        );
    }
    server.cursor_swipe_begin.notify = handle_cursor_swipe_begin;
    wl_signal_add(&server.cursor->events.swipe_begin, &server.cursor_swipe_begin);
    server.cursor_swipe_update.notify = handle_cursor_swipe_update;
    wl_signal_add(&server.cursor->events.swipe_update, &server.cursor_swipe_update);
    server.cursor_swipe_end.notify = handle_cursor_swipe_end;
    wl_signal_add(&server.cursor->events.swipe_end, &server.cursor_swipe_end);
    server.cursor_pinch_begin.notify = handle_cursor_pinch_begin;
    wl_signal_add(&server.cursor->events.pinch_begin, &server.cursor_pinch_begin);
    server.cursor_pinch_update.notify = handle_cursor_pinch_update;
    wl_signal_add(&server.cursor->events.pinch_update, &server.cursor_pinch_update);
    server.cursor_pinch_end.notify = handle_cursor_pinch_end;
    wl_signal_add(&server.cursor->events.pinch_end, &server.cursor_pinch_end);
    server.cursor_hold_begin.notify = handle_cursor_hold_begin;
    wl_signal_add(&server.cursor->events.hold_begin, &server.cursor_hold_begin);
    server.cursor_hold_end.notify = handle_cursor_hold_end;
    wl_signal_add(&server.cursor->events.hold_end, &server.cursor_hold_end);

    server.seat = wlr_seat_create(server.wl_display, "seat0");
    wlr_seat_set_capabilities(server.seat, WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD);

    server.new_input.notify = handle_new_input;
    wl_signal_add(&server.backend->events.new_input, &server.new_input);

    server.virtual_pointer_mgr = wlr_virtual_pointer_manager_v1_create(server.wl_display);
    server.new_virtual_pointer.notify = handle_new_virtual_pointer;
    wl_signal_add(&server.virtual_pointer_mgr->events.new_virtual_pointer, &server.new_virtual_pointer);

    server.virtual_keyboard_mgr = wlr_virtual_keyboard_manager_v1_create(server.wl_display);
    server.new_virtual_keyboard.notify = handle_new_virtual_keyboard;
    wl_signal_add(&server.virtual_keyboard_mgr->events.new_virtual_keyboard, &server.new_virtual_keyboard);

    server.request_cursor.notify = handle_request_cursor;
    wl_signal_add(&server.seat->events.request_set_cursor, &server.request_cursor);
    server.cursor_shape_mgr = wlr_cursor_shape_manager_v1_create(server.wl_display, 1);
    if (server.cursor_shape_mgr) {
        server.request_cursor_shape.notify = handle_request_cursor_shape;
        wl_signal_add(
            &server.cursor_shape_mgr->events.request_set_shape, &server.request_cursor_shape
        );
    }
    server.request_set_selection.notify = handle_request_set_selection;
    wl_signal_add(&server.seat->events.request_set_selection, &server.request_set_selection);
    server.request_set_primary_selection.notify = handle_request_set_primary_selection;
    wl_signal_add(&server.seat->events.request_set_primary_selection, &server.request_set_primary_selection);
    server.request_start_drag.notify = handle_request_start_drag;
    wl_signal_add(&server.seat->events.request_start_drag, &server.request_start_drag);
    server.start_drag.notify = handle_start_drag;
    wl_signal_add(&server.seat->events.start_drag, &server.start_drag);
    dtwm_toplevel_drag_init(&server);

    if (!server.no_xwayland) {
        server.xwayland = wlr_xwayland_create(server.wl_display, server.compositor, false);
        if (server.xwayland) {
            server.xwayland->data = &server;
            server.xwayland->user_event_handler = handle_xwayland_xwm_event;
            server.new_xwayland_surface.notify = handle_new_xwayland_surface;
            wl_signal_add(&server.xwayland->events.new_surface, &server.new_xwayland_surface);
            server.xwayland_ready.notify = handle_xwayland_ready;
            wl_signal_add(&server.xwayland->events.ready, &server.xwayland_ready);
            setenv("DISPLAY", server.xwayland->display_name, 1);
        }
    } else {
        unsetenv("DISPLAY");
        setenv("DTWM_WAYLAND_NO_XWAYLAND", "1", 1);
        setenv("CK_MOTIF_BACKEND", "wayland", 1);
    }
    {
        const char *rname = server.renderer_name[0] ? server.renderer_name : "pixman";
        setenv("DTWM_WAYLAND_RENDERER", rname, 1);
    }

    int exit_code = 0;
    const char *socket = wl_display_add_socket_auto(server.wl_display);
    if (!socket) {
        exit_code = 1;
        goto cleanup;
    }
    server.wayland_socket = socket;
    setenv("WAYLAND_DISPLAY", socket, 1);

    if (server.no_xwayland && !server.greeter_mode) {
        ensure_wayland_ttsession_env();
    }

    if (!wlr_backend_start(server.backend)) {
        exit_code = 1;
        goto cleanup;
    }

    start_native_ipc_server(&server);
    synth_input_init(&server);
    if (server.renderer_name[0]) {
        dtwm_native_ipc_publish_prop(
            &server, "_DT_WAYLAND_RENDERER", server.renderer_name, strlen(server.renderer_name)
        );
    }
    {
        const char *tts = getenv("TT_SESSION");
        if (!tts || !tts[0]) {
            tts = getenv("_SUN_TT_SESSION");
        }
        if (tts && tts[0]) {
            dtwm_native_ipc_publish_prop(&server, "_SUN_TT_SESSION", tts, strlen(tts));
            dtwm_native_ipc_publish_prop(&server, "TT_SESSION", tts, strlen(tts));
        }
    }
    dtwm_workspace_sync_ipc(&server);
    dtwm_output_mgmt_publish_x11(&server);
    dtwm_sync_resource_manager_dpi(&server);
    dtwm_hw_publish_state(&server);
    publish_color_state_ipc(&server, nullptr);
    publish_presentation_state_ipc(&server);
    publish_overview_state_ipc(&server);
    if (wayland_session_db && wayland_session_db[0]) {
        (void)dtwm_restore_wayland_session(&server, wayland_session_db, restore_wayland_clients);
    }
    if (!server.xwayland) {
        dtwm_spawn_front_panel(&server);
        if (server.show_front_panel && server.panel_pid > 0 && !server.status_written) {
            server.status_fallback_timer = wl_event_loop_add_timer(
                ev_loop, handle_status_fallback_timer, &server
            );
            wl_event_source_timer_update(server.status_fallback_timer, 3500);
        } else {
            write_status_file(&server);
        }
    }
    fprintf(
        stderr,
        "dtwm-wayland: running on WAYLAND_DISPLAY=%s DISPLAY=%s RENDERER=%s DMABUF=%d%s\n",
        socket,
        server.xwayland ? server.xwayland->display_name : "(none)",
        server.renderer_name[0] ? server.renderer_name : "pixman",
        server.linux_dmabuf ? 1 : 0,
        server.no_xwayland ? " (--no-xwayland)" : ""
    );

    if (startup_cmd) {
        /* Detach the command like every other launch of the compositor, so
         * it is never left a zombie of the compositor when it ends. */
        pid_t spid = fork();
        if (spid == 0) {
            if (fork() == 0) {
                sigset_t empty_mask;
                sigemptyset(&empty_mask);
                sigprocmask(SIG_SETMASK, &empty_mask, nullptr);
                execl("/bin/sh", "/bin/sh", "-c", startup_cmd, (char *)nullptr);
                _exit(127);
            }
            _exit(0);
        }
        if (spid > 0) {
            while (waitpid(spid, nullptr, 0) < 0 && errno == EINTR) {
            }
        }
    }

    wl_display_run(server.wl_display);

cleanup:
    server.shutting_down = true;
    if (server.osd_timer) wl_event_source_remove(server.osd_timer);
    if (server.anim_timer) wl_event_source_remove(server.anim_timer);
    if (server.resize_flush_timer) wl_event_source_remove(server.resize_flush_timer);
    if (server.status_fallback_timer) wl_event_source_remove(server.status_fallback_timer);
    if (server.sigint_source) wl_event_source_remove(server.sigint_source);
    if (server.sigterm_source) wl_event_source_remove(server.sigterm_source);
    stop_native_ipc_server(&server);
    synth_input_finish();
    for (int i = 0; i < DTWM_MAX_TOUCH_SLOTS; ++i) {
        release_touch_slot(&g_touch_slots[i]);
    }
    if (server.xwayland) {
        wl_list_remove(&server.new_xwayland_surface.link);
        wl_list_remove(&server.xwayland_ready.link);
        wlr_xwayland_destroy(server.xwayland);
        server.xwayland = nullptr;
    }
    wl_display_destroy_clients(server.wl_display);
    dtwm_a11y_finish(&server);
    dtwm_power_display_finish(&server);
    dtwm_ime_finish(&server);
    dtwm_output_mgmt_finish(&server);
    dtwm_lock_finish(&server);
    dtwm_xdnd_finish();
    dtwm_icons_finish(&server);
    dtwm_workspaces_finish(&server);
    fifo_finish_all(&server);
    commit_timing_finish_all(&server);
    if (server.toplevel_tag_global) {
        wl_global_destroy(server.toplevel_tag_global);
        server.toplevel_tag_global = nullptr;
    }
    wl_list_remove(&server.cursor_motion.link);
    wl_list_remove(&server.cursor_motion_absolute.link);
    wl_list_remove(&server.cursor_button.link);
    wl_list_remove(&server.cursor_axis.link);
    wl_list_remove(&server.cursor_frame.link);
    wl_list_remove(&server.cursor_touch_down.link);
    wl_list_remove(&server.cursor_touch_up.link);
    wl_list_remove(&server.cursor_touch_motion.link);
    wl_list_remove(&server.cursor_touch_cancel.link);
    wl_list_remove(&server.cursor_touch_frame.link);
    wl_list_remove(&server.cursor_tablet_tool_axis.link);
    wl_list_remove(&server.cursor_tablet_tool_proximity.link);
    wl_list_remove(&server.cursor_tablet_tool_tip.link);
    wl_list_remove(&server.cursor_tablet_tool_button.link);
    wl_list_remove(&server.cursor_swipe_begin.link);
    wl_list_remove(&server.cursor_swipe_update.link);
    wl_list_remove(&server.cursor_swipe_end.link);
    wl_list_remove(&server.cursor_pinch_begin.link);
    wl_list_remove(&server.cursor_pinch_update.link);
    wl_list_remove(&server.cursor_pinch_end.link);
    wl_list_remove(&server.cursor_hold_begin.link);
    wl_list_remove(&server.cursor_hold_end.link);
    wl_list_remove(&server.request_cursor.link);
    if (server.cursor_shape_mgr) {
        wl_list_remove(&server.request_cursor_shape.link);
        server.cursor_shape_mgr = nullptr;
    }
    dtwm_toplevel_drag_finish(&server);
    wl_list_remove(&server.request_set_selection.link);
    wl_list_remove(&server.request_set_primary_selection.link);
    wl_list_remove(&server.request_start_drag.link);
    wl_list_remove(&server.start_drag.link);
    wl_list_remove(&server.new_virtual_pointer.link);
    wl_list_remove(&server.new_virtual_keyboard.link);
    wl_list_remove(&server.new_xdg_toplevel.link);
    wl_list_remove(&server.new_xdg_popup.link);
    wl_list_remove(&server.new_xdg_decoration.link);
    if (server.xdg_wm_dialog) {
        DtwmXdgDialog *xd, *xdtmp;
        wl_list_for_each_safe(xd, xdtmp, &server.xdg_dialogs, link) {
            wl_list_remove(&xd->set_modal.link);
            wl_list_remove(&xd->destroy.link);
            wl_list_remove(&xd->link);
            free(xd);
        }
        wl_list_remove(&server.new_xdg_dialog.link);
        server.xdg_wm_dialog = nullptr;
    }
    if (server.tearing_control_mgr) {
        DtwmTearingControl *tc, *tctmp;
        wl_list_for_each_safe(tc, tctmp, &server.tearing_controls, link) {
            wl_list_remove(&tc->set_hint.link);
            wl_list_remove(&tc->destroy.link);
            wl_list_remove(&tc->link);
            free(tc);
        }
        wl_list_remove(&server.new_tearing_control.link);
        server.tearing_control_mgr = nullptr;
    }
    if (server.xdg_activation) {
        DtwmActivationToken *trk, *ttmp;
        wl_list_for_each_safe(trk, ttmp, &server.activation_tokens, link) {
            wl_list_remove(&trk->destroy.link);
            wl_list_remove(&trk->link);
            free(trk);
        }
        wl_list_remove(&server.xdg_activation_new_token.link);
        wl_list_remove(&server.xdg_activation_request_activate.link);
        server.xdg_activation = nullptr;
    }
    if (server.pointer_constraints) {
        DtwmPointerConstraint *pc, *pctmp;
        wl_list_for_each_safe(pc, pctmp, &server.tracked_pointer_constraints, link) {
            wl_list_remove(&pc->set_region.link);
            wl_list_remove(&pc->destroy.link);
            wl_list_remove(&pc->link);
            free(pc);
        }
        wl_list_remove(&server.new_pointer_constraint.link);
        server.pointer_constraints = nullptr;
        server.active_pointer_constraint = nullptr;
    }
    if (server.shortcuts_inhibit_mgr) {
        DtwmShortcutsInhibitor *si, *sitmp;
        wl_list_for_each_safe(si, sitmp, &server.tracked_shortcuts_inhibitors, link) {
            wl_list_remove(&si->destroy.link);
            wl_list_remove(&si->link);
            free(si);
        }
        wl_list_remove(&server.new_shortcuts_inhibitor.link);
        server.shortcuts_inhibit_mgr = nullptr;
        server.active_shortcuts_inhibitor = nullptr;
    }
    wl_list_remove(&server.new_layer_surface.link);
    {
        DtwmPointer *ptr, *ptmp;
        wl_list_for_each_safe(ptr, ptmp, &server.pointers, link) {
            wl_list_remove(&ptr->destroy.link);
            wl_list_remove(&ptr->link);
            free(ptr);
        }
        DtwmTouch *tch, *ttmp;
        wl_list_for_each_safe(tch, ttmp, &server.touches, link) {
            wl_list_remove(&tch->destroy.link);
            wl_list_remove(&tch->link);
            free(tch);
        }
        DtwmTabletTool *ttool, *tooltmp;
        wl_list_for_each_safe(ttool, tooltmp, &server.tablet_tools, link) {
            if (ttool->wlr_tool) ttool->wlr_tool->data = nullptr;
            wl_list_remove(&ttool->set_cursor.link);
            wl_list_remove(&ttool->destroy.link);
            wl_list_remove(&ttool->link);
            free(ttool);
        }
        DtwmTabletPad *pad, *padtmp;
        wl_list_for_each_safe(pad, padtmp, &server.tablet_pads, link) {
            if (pad->current_surface) {
                wl_list_remove(&pad->surface_destroy.link);
            }
            wl_list_remove(&pad->button.link);
            wl_list_remove(&pad->ring.link);
            wl_list_remove(&pad->strip.link);
            wl_list_remove(&pad->attach_tablet.link);
            wl_list_remove(&pad->destroy.link);
            wl_list_remove(&pad->link);
            free(pad);
        }
        DtwmTablet *tab, *tabtmp;
        wl_list_for_each_safe(tab, tabtmp, &server.tablets, link) {
            if (tab->wlr_tablet) tab->wlr_tablet->data = nullptr;
            wl_list_remove(&tab->destroy.link);
            wl_list_remove(&tab->link);
            free(tab);
        }
    }
    if (server.backend) {
        struct wlr_backend *backend = server.backend;
        server.backend = nullptr;
        wl_list_remove(&server.new_input.link);
        wl_list_remove(&server.new_output.link);
        wl_list_remove(&server.backend_destroy.link);
        wlr_backend_destroy(backend);
    }
    wlr_scene_node_destroy(&server.scene->tree.node);
    wlr_xcursor_manager_destroy(server.cursor_mgr);
    wlr_cursor_destroy(server.cursor);
    wlr_allocator_destroy(server.allocator);
    wlr_renderer_destroy(server.renderer);
    wl_display_destroy(server.wl_display);
    return exit_code;
}
