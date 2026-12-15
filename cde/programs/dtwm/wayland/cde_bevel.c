/*
 * CDE - Common Desktop Environment
 * cde_bevel.c: Server-side CDE 3D mitered bevel window frames, hit-testing,
 * window menu, snap feedback preview, and keyboard task switcher.
 */

#include "dtwm_wayland.h"

#include <drm_fourcc.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct {
    struct wlr_buffer base;
    cairo_surface_t *surface;
    void *data;
    size_t stride;
    uint32_t drm_format;
} DtwmCairoBuffer;

static void cairo_buf_destroy(struct wlr_buffer *wlr_buffer) {
    DtwmCairoBuffer *buf = wl_container_of(wlr_buffer, buf, base);
    if (buf->surface) {
        cairo_surface_destroy(buf->surface);
    }
    free(buf);
}

static bool cairo_buf_begin_data_ptr_access(
    struct wlr_buffer *wlr_buffer, uint32_t flags, void **data, uint32_t *format, size_t *stride
) {
    (void)flags;
    DtwmCairoBuffer *buf = wl_container_of(wlr_buffer, buf, base);
    *data = buf->data;
    *format = buf->drm_format;
    *stride = buf->stride;
    return true;
}

static void cairo_buf_end_data_ptr_access(struct wlr_buffer *wlr_buffer) {
    (void)wlr_buffer;
}

static const struct wlr_buffer_impl cairo_buf_impl = {
    .destroy = cairo_buf_destroy,
    .begin_data_ptr_access = cairo_buf_begin_data_ptr_access,
    .end_data_ptr_access = cairo_buf_end_data_ptr_access,
};

static DtwmCairoBuffer *dtwm_cairo_buffer_create_fmt(
    int width, int height, bool opaque, cairo_t **out_cr
) {
    if (width <= 0 || height <= 0) {
        return nullptr;
    }
    DtwmCairoBuffer *buf = calloc(1, sizeof(*buf));
    if (!buf) {
        return nullptr;
    }
    buf->surface = cairo_image_surface_create(
        opaque ? CAIRO_FORMAT_RGB24 : CAIRO_FORMAT_ARGB32, width, height
    );
    if (cairo_surface_status(buf->surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(buf->surface);
        free(buf);
        return nullptr;
    }
    buf->data = cairo_image_surface_get_data(buf->surface);
    buf->stride = (size_t)cairo_image_surface_get_stride(buf->surface);
    buf->drm_format = opaque ? DRM_FORMAT_XRGB8888 : DRM_FORMAT_ARGB8888;
    wlr_buffer_init(&buf->base, &cairo_buf_impl, width, height);
    *out_cr = cairo_create(buf->surface);
    return buf;
}

static DtwmCairoBuffer *dtwm_cairo_buffer_create(int width, int height, cairo_t **out_cr) {
    return dtwm_cairo_buffer_create_fmt(width, height, false, out_cr);
}

struct wlr_buffer *dtwm_cairo_buffer_begin(
    int width, int height, cairo_t **out_cr, cairo_surface_t **out_surf
) {
    DtwmCairoBuffer *buf = dtwm_cairo_buffer_create(width, height, out_cr);
    if (!buf) {
        return nullptr;
    }
    if (out_surf) {
        *out_surf = buf->surface;
    }
    return &buf->base;
}

void dtwm_cairo_buffer_finish(cairo_t *cr, cairo_surface_t *surf) {
    if (surf) {
        cairo_surface_flush(surf);
    }
    if (cr) {
        cairo_destroy(cr);
    }
}

static inline void set_rgba(cairo_t *cr, DtwmRgba c) {
    cairo_set_source_rgba(cr, c.r, c.g, c.b, c.a);
}

/* Mitered 3D Motif/CDE bevel matching WmGraphics.c BevelRectangle() */
static void draw_bevel(
    cairo_t *cr, double x, double y, double w, double h, double t, DtwmRgba tl_col, DtwmRgba br_col
) {
    if (w <= 0.0 || h <= 0.0 || t <= 0.0) {
        return;
    }
    /* Top + Left mitered shadow */
    set_rgba(cr, tl_col);
    cairo_new_path(cr);
    cairo_move_to(cr, x, y);
    cairo_line_to(cr, x + w, y);
    cairo_line_to(cr, x + w - t, y + t);
    cairo_line_to(cr, x + t, y + t);
    cairo_line_to(cr, x + t, y + h - t);
    cairo_line_to(cr, x, y + h);
    cairo_close_path(cr);
    cairo_fill(cr);

    /* Bottom + Right mitered shadow */
    set_rgba(cr, br_col);
    cairo_new_path(cr);
    cairo_move_to(cr, x + w, y);
    cairo_line_to(cr, x + w, y + h);
    cairo_line_to(cr, x, y + h);
    cairo_line_to(cr, x + t, y + h - t);
    cairo_line_to(cr, x + w - t, y + h - t);
    cairo_line_to(cr, x + w - t, y + t);
    cairo_close_path(cr);
    cairo_fill(cr);
}

void dtwm_draw_bevel(
    cairo_t *cr, double x, double y, double w, double h, double t, DtwmRgba tl_col, DtwmRgba br_col
) {
    draw_bevel(cr, x, y, w, h, t, tl_col, br_col);
}

static void draw_groove_line_v_w(
    cairo_t *cr, double x, double y1, double y2, double lw, DtwmRgba shadow, DtwmRgba hilite
) {
    set_rgba(cr, shadow);
    cairo_rectangle(cr, x, y1, lw, y2 - y1);
    cairo_fill(cr);
    set_rgba(cr, hilite);
    cairo_rectangle(cr, x + lw, y1, lw, y2 - y1);
    cairo_fill(cr);
}

static void draw_groove_line_h_w(
    cairo_t *cr, double x1, double x2, double y, double lw, DtwmRgba shadow, DtwmRgba hilite
) {
    set_rgba(cr, shadow);
    cairo_rectangle(cr, x1, y, x2 - x1, lw);
    cairo_fill(cr);
    set_rgba(cr, hilite);
    cairo_rectangle(cr, x1, y + lw, x2 - x1, lw);
    cairo_fill(cr);
}

int dtwm_primary_output_dpi(const DtwmServer *server) {
    if (!server) return 96;
    const DtwmOutput *first_enabled = nullptr;
    const DtwmOutput *out;
    wl_list_for_each(out, &server->outputs, link) {
        if (!out->wlr_output || !out->wlr_output->enabled) continue;
        if (!first_enabled) first_enabled = out;
        struct wlr_box obox = {0};
        if (server->output_layout) {
            wlr_output_layout_get_box(server->output_layout, out->wlr_output, &obox);
            if (obox.x == 0 && obox.y == 0) {
                return out->dpi >= 72 ? out->dpi : 96;
            }
        }
    }
    if (first_enabled && first_enabled->dpi >= 72) {
        return first_enabled->dpi;
    }
    if (server->initial_output_dpi[0] >= 72) {
        return server->initial_output_dpi[0];
    }
    return 96;
}

int dtwm_output_dpi_at(const DtwmServer *server, double lx, double ly) {
    if (!server) return 96;
    if (server->output_layout) {
        struct wlr_output *wo = wlr_output_layout_output_at(server->output_layout, lx, ly);
        if (wo) {
            const DtwmOutput *out;
            wl_list_for_each(out, &server->outputs, link) {
                if (out->wlr_output == wo) {
                    return out->dpi >= 72 ? out->dpi : 96;
                }
            }
        }
    }
    return dtwm_primary_output_dpi(server);
}

DtwmMetrics dtwm_metrics_for_dpi(int dpi) {
    if (dpi < 72) dpi = 96;
    if (dpi > 384) dpi = 384;
    double s = (double)dpi / 96.0;
    DtwmMetrics m;
    m.dpi = dpi;
    m.scale = s;
    m.border_w = (int)lround((double)DTWM_BORDER_WIDTH * s);
    if (m.border_w < 4) m.border_w = 4;
    m.panel_border_w = (int)lround(4.0 * s);
    if (m.panel_border_w < 3) m.panel_border_w = 3;
    m.title_h = (int)lround((double)DTWM_TITLE_HEIGHT * s);
    if (m.title_h < 18) m.title_h = 18;
    /* Classic CDE/MWM corner handles span border_w + title_h so the outer
     * resize grooves continue the inner edges of the left/right title buttons
     * and the bottom seam of the titlebar. */
    m.corner_len = m.border_w + m.title_h;
    if (m.corner_len < 22) m.corner_len = 22;
    m.outer_bevel = (int)lround(2.0 * s);
    if (m.outer_bevel < 1) m.outer_bevel = 1;
    m.inner_bevel = (int)lround(1.0 * s);
    if (m.inner_bevel < 1) m.inner_bevel = 1;
    m.menu_w = (int)lround((double)DTWM_MENU_WIDTH * s);
    m.root_menu_w = (int)lround((double)DTWM_ROOT_MENU_WIDTH * s);
    m.menu_item_h = (int)lround((double)DTWM_MENU_ITEM_H * s);
    m.root_header_h = (int)lround((double)DTWM_ROOT_MENU_HEADER_H * s);
    m.menu_pad = (int)lround((double)DTWM_MENU_PAD * s);
    if (m.menu_pad < 2) m.menu_pad = 2;
    m.menu_sep_h = (int)lround(6.0 * s);
    if (m.menu_sep_h < 4) m.menu_sep_h = 4;
    m.grid_sz = (int)lround((double)DTWM_GRID_SIZE * s);
    if (m.grid_sz < 8) m.grid_sz = 8;
    m.snap_thresh = (int)lround((double)DTWM_SNAP_THRESHOLD * s);
    if (m.snap_thresh < 16) m.snap_thresh = 16;
    return m;
}

DtwmMetrics dtwm_metrics_for_view(const DtwmView *view) {
    if (!view || !view->server) {
        return dtwm_metrics_for_dpi(96);
    }
    if (view->is_native_dpi && view->frame_dpi >= 48) {
        return dtwm_metrics_for_dpi(view->frame_dpi);
    }
    return dtwm_metrics_for_dpi(dtwm_view_target_dpi(view));
}

DtwmAppearanceProfile dtwm_parse_appearance_profile(const char *name) {
    if (!name || !name[0]) return DTWM_PROFILE_CLASSIC;
    while (*name == ' ' || *name == '\t' || *name == '"' || *name == '\'') name++;
    if (strncasecmp(name, "modern_light", 12) == 0 || strncasecmp(name, "modern-light", 12) == 0 ||
        strncasecmp(name, "ModernLight", 11) == 0) {
        return DTWM_PROFILE_MODERN_LIGHT;
    }
    if (strncasecmp(name, "modern_dark", 11) == 0 || strncasecmp(name, "modern-dark", 11) == 0 ||
        strncasecmp(name, "ModernDark", 10) == 0) {
        return DTWM_PROFILE_MODERN_DARK;
    }
    if (strncasecmp(name, "high_contrast", 13) == 0 || strncasecmp(name, "high-contrast", 13) == 0 ||
        strncasecmp(name, "HighContrast", 12) == 0) {
        return DTWM_PROFILE_HIGH_CONTRAST;
    }
    return DTWM_PROFILE_CLASSIC;
}

void dtwm_palette_init_profile(DtwmPalette *pal, DtwmAppearanceProfile profile) {
    pal->profile = profile;
    switch (profile) {
    case DTWM_PROFILE_MODERN_LIGHT:
        /* Matches cde/programs/palettes/ModernLight.dp (#4a79b0 / #9da6b5 / #d9dee6) */
        pal->active = (DtwmColorSet){
            .bg = {0.290, 0.475, 0.690, 1.0},            /* #4A79B0 */
            .fg = {1.000, 1.000, 1.000, 1.0},
            .top_shadow = {0.569, 0.698, 0.855, 1.0},
            .bottom_shadow = {0.153, 0.259, 0.388, 1.0},
        };
        pal->inactive = (DtwmColorSet){
            .bg = {0.616, 0.651, 0.710, 1.0},            /* #9DA6B5 */
            .fg = {0.106, 0.133, 0.173, 1.0},
            .top_shadow = {0.831, 0.855, 0.890, 1.0},
            .bottom_shadow = {0.345, 0.380, 0.435, 1.0},
        };
        pal->menu = (DtwmColorSet){
            .bg = {0.851, 0.871, 0.902, 1.0},            /* #D9DEE6 */
            .fg = {0.090, 0.114, 0.149, 1.0},
            .top_shadow = {0.949, 0.957, 0.973, 1.0},
            .bottom_shadow = {0.490, 0.514, 0.557, 1.0},
        };
        pal->window_bg = pal->menu;
        pal->desktop_bg = (DtwmRgba){0.486, 0.576, 0.678, 1.0}; /* #7C93AD */
        return;

    case DTWM_PROFILE_MODERN_DARK:
        /* Matches cde/programs/palettes/ModernDark.dp (#3d74b8 / #353942 / #253142) */
        pal->active = (DtwmColorSet){
            .bg = {0.239, 0.455, 0.722, 1.0},            /* #3D74B8 */
            .fg = {0.969, 0.980, 0.996, 1.0},
            .top_shadow = {0.431, 0.620, 0.847, 1.0},
            .bottom_shadow = {0.118, 0.235, 0.384, 1.0},
        };
        pal->inactive = (DtwmColorSet){
            .bg = {0.208, 0.224, 0.259, 1.0},            /* #353942 */
            .fg = {0.867, 0.886, 0.918, 1.0},
            .top_shadow = {0.345, 0.369, 0.416, 1.0},
            .bottom_shadow = {0.098, 0.106, 0.125, 1.0},
        };
        pal->menu = (DtwmColorSet){
            .bg = {0.176, 0.235, 0.322, 1.0},            /* #2D3C52 */
            .fg = {0.933, 0.949, 0.969, 1.0},
            .top_shadow = {0.314, 0.392, 0.506, 1.0},
            .bottom_shadow = {0.086, 0.118, 0.165, 1.0},
        };
        pal->window_bg = (DtwmColorSet){
            .bg = {0.129, 0.141, 0.169, 1.0},            /* #21242B */
            .fg = {1.000, 1.000, 1.000, 1.0},
            .top_shadow = {0.565, 0.571, 0.584, 1.0},
            .bottom_shadow = {0.391, 0.399, 0.418, 1.0},
        };
        pal->desktop_bg = (DtwmRgba){0.145, 0.192, 0.259, 1.0}; /* #253142 */
        return;

    case DTWM_PROFILE_HIGH_CONTRAST:
        /* Matches cde/programs/palettes/HighContrast.dp (#ffff00 active / #000000 surfaces) */
        pal->active = (DtwmColorSet){
            .bg = {1.000, 1.000, 0.000, 1.0},            /* #FFFF00 */
            .fg = {0.000, 0.000, 0.000, 1.0},            /* #000000 */
            .top_shadow = {1.000, 1.000, 1.000, 1.0},
            .bottom_shadow = {0.600, 0.600, 0.000, 1.0},
        };
        pal->inactive = (DtwmColorSet){
            .bg = {0.000, 0.000, 0.000, 1.0},            /* #000000 */
            .fg = {1.000, 1.000, 1.000, 1.0},            /* #FFFFFF */
            .top_shadow = {1.000, 1.000, 1.000, 1.0},
            .bottom_shadow = {0.800, 0.800, 0.800, 1.0},
        };
        pal->menu = pal->inactive;
        pal->window_bg = pal->inactive;
        pal->desktop_bg = (DtwmRgba){0.000, 0.000, 0.000, 1.0};
        return;

    case DTWM_PROFILE_CLASSIC:
    default:
        /* Matches cde/programs/palettes/Default.dp + Motif XmDEFAULT_FOREGROUND_THRESHOLD (70%) */
        pal->active = (DtwmColorSet){
            .bg = {0.929, 0.659, 0.439, 1.0},            /* #EDA870 */
            .fg = {1.000, 1.000, 1.000, 1.0},            /* #FFFFFF */
            .top_shadow = {0.976, 0.843, 0.725, 1.0},
            .bottom_shadow = {0.502, 0.357, 0.239, 1.0},
        };
        pal->inactive = (DtwmColorSet){
            .bg = {0.600, 0.600, 0.600, 1.0},            /* #999999 */
            .fg = {1.000, 1.000, 1.000, 1.0},            /* #FFFFFF */
            .top_shadow = {0.820, 0.820, 0.820, 1.0},
            .bottom_shadow = {0.312, 0.312, 0.312, 1.0},
        };
        pal->menu = pal->inactive;
        pal->window_bg = (DtwmColorSet){
            .bg = {0.776, 0.698, 0.659, 1.0},            /* #C6B2A8 (Default.dp ColorSet 5) */
            .fg = {0.000, 0.000, 0.000, 1.0},            /* #000000 */
            .top_shadow = {0.895, 0.858, 0.839, 1.0},
            .bottom_shadow = {0.421, 0.379, 0.358, 1.0},
        };
        /* Workspace 0 ("One"): Default.dp ColorSet 2 (#8998AA) */
        pal->desktop_bg = (DtwmRgba){0.538, 0.596, 0.667, 1.0};
        return;
    }
}

void dtwm_palette_init_default(DtwmPalette *pal) {
    dtwm_palette_init_profile(pal, DTWM_PROFILE_CLASSIC);
}

void dtwm_view_insets(const DtwmView *view, int *left, int *top, int *right, int *bottom) {
    if (!view || !view->decorated || view->fullscreen) {
        *left = *top = *right = *bottom = 0;
        return;
    }
    DtwmMetrics m = dtwm_metrics_for_view(view);
    int b = view->is_panel ? m.panel_border_w : m.border_w;
    int t = view->has_title ? m.title_h : 0;
    *left = b;
    *right = b;
    *bottom = b;
    *top = b + t;
}

void dtwm_view_outer_size(const DtwmView *view, int *out_w, int *out_h) {
    int l, t, r, b;
    dtwm_view_insets(view, &l, &t, &r, &b);
    *out_w = view->client_w + l + r;
    *out_h = view->client_h + t + b;
}

const char *dtwm_view_title(const DtwmView *view) {
    const char *title = nullptr;
    if (view->kind == DTWM_VIEW_XDG && view->xdg_toplevel) {
        title = view->xdg_toplevel->title;
        if (!title || !title[0]) {
            title = view->xdg_toplevel->app_id;
        }
    } else if (view->kind == DTWM_VIEW_XWAYLAND && view->xwayland_surface) {
        title = view->xwayland_surface->title;
        if (!title || !title[0]) {
            title = view->xwayland_surface->class;
        }
    }
    return (title && title[0]) ? title : "Untitled";
}

/* --- Desktop UI font (Style Manager *systemFont) for compositor-drawn text --- */

static DtwmUiFontSpec g_ui_font_spec = {DTWM_UI_FONT_SANS, DTWM_UI_FONT_DEFAULT_PX96, false};
static PangoFontDescription *g_ui_font_desc[DTWM_UI_FONT_ROLE_COUNT];

const DtwmUiFontSpec *dtwm_ui_font_current(void) {
    return &g_ui_font_spec;
}

bool dtwm_ui_font_set(const DtwmUiFontSpec *spec) {
    DtwmUiFontSpec next;
    if (spec) {
        next = *spec;
    } else {
        dtwm_ui_font_spec_default(&next);
    }
    if (dtwm_ui_font_spec_equal(&next, &g_ui_font_spec)) {
        return false;
    }
    g_ui_font_spec = next;
    for (int i = 0; i < DTWM_UI_FONT_ROLE_COUNT; ++i) {
        if (g_ui_font_desc[i]) {
            pango_font_description_free(g_ui_font_desc[i]);
            g_ui_font_desc[i] = nullptr;
        }
    }
    return true;
}

/* Pango sizes are points at the layout resolution, which callers set to the
 * output DPI: points = px96 * 72 / 96 yields px96 * dpi / 96 device pixels. */
const PangoFontDescription *dtwm_ui_font_desc(DtwmUiFontRole role) {
    if (role < 0 || role >= DTWM_UI_FONT_ROLE_COUNT) {
        role = DTWM_UI_FONT_LABEL;
    }
    if (!g_ui_font_desc[role]) {
        const DtwmUiFontSpec *s = &g_ui_font_spec;
        double px = (role == DTWM_UI_FONT_ICON) ? dtwm_ui_font_icon_px96(s) : dtwm_ui_font_frame_px96(s);
        bool bold = s->bold || role == DTWM_UI_FONT_LABEL_BOLD;
        PangoFontDescription *d = pango_font_description_new();
        pango_font_description_set_family(d, s->family[0] ? s->family : DTWM_UI_FONT_SANS);
        pango_font_description_set_weight(d, bold ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL);
        pango_font_description_set_style(d, PANGO_STYLE_NORMAL);
        pango_font_description_set_size(d, (gint)lround(px * 72.0 / 96.0 * PANGO_SCALE));
        g_ui_font_desc[role] = d;
    }
    return g_ui_font_desc[role];
}

static void draw_pango_label_with_font_dpi(
    cairo_t *cr,
    const PangoFontDescription *font_desc,
    int dpi,
    const char *text,
    double x,
    double y,
    double w,
    double h,
    DtwmRgba fg,
    bool centered
) {
    if (dpi < 72) dpi = 96;
    double pad = floor(6.0 * ((double)dpi / 96.0));
    if (pad < 4.0) pad = 4.0;
    if (w <= pad + 2.0 || h <= 4.0) {
        return;
    }
    PangoLayout *layout = pango_cairo_create_layout(cr);
    pango_cairo_context_set_resolution(pango_layout_get_context(layout), (double)dpi);
    pango_layout_set_font_description(layout, font_desc);
    pango_layout_set_text(layout, text ? text : "", -1);
    pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    pango_layout_set_width(layout, (int)((w - pad * 1.35) * PANGO_SCALE));

    int tw = 0, th = 0;
    pango_layout_get_pixel_size(layout, &tw, &th);
    double tx = centered ? (x + (w - tw) * 0.5) : (x + pad);
    if (tx < x + floor(pad * 0.65)) {
        tx = x + floor(pad * 0.65);
    }
    double ty = y + (h - th) * 0.5;

    set_rgba(cr, fg);
    cairo_move_to(cr, floor(tx), floor(ty));
    pango_cairo_show_layout(cr, layout);
    g_object_unref(layout);
}

static void draw_pango_label_dpi(
    cairo_t *cr, int dpi, const char *text, double x, double y, double w, double h, DtwmRgba fg, bool centered, bool bold
) {
    draw_pango_label_with_font_dpi(
        cr, dtwm_ui_font_desc(bold ? DTWM_UI_FONT_LABEL_BOLD : DTWM_UI_FONT_LABEL),
        dpi, text, x, y, w, h, fg, centered
    );
}

void dtwm_draw_label_dpi(
    cairo_t *cr, int dpi, const char *text, double x, double y, double w, double h, DtwmRgba fg, bool centered, bool bold
) {
    draw_pango_label_dpi(cr, dpi, text, x, y, w, h, fg, centered, bold);
}

void dtwm_draw_label(
    cairo_t *cr, const char *text, double x, double y, double w, double h, DtwmRgba fg, bool centered, bool bold
) {
    draw_pango_label_dpi(cr, 96, text, x, y, w, h, fg, centered, bold);
}

static void render_frame_strip(
    const DtwmView *view,
    const DtwmMetrics *m,
    struct wlr_scene_buffer *sbuf,
    int ox,
    int oy,
    int rw,
    int rh,
    int outer_w,
    int outer_h,
    int left,
    const DtwmColorSet *cs,
    bool is_modern,
    bool is_hc,
    bool include_title
) {
    if (!sbuf) {
        return;
    }
    if (rw <= 0 || rh <= 0) {
        wlr_scene_buffer_set_buffer(sbuf, nullptr);
        wlr_scene_buffer_set_dest_size(sbuf, 0, 0);
        return;
    }

    cairo_t *cr = nullptr;
    DtwmCairoBuffer *buf = dtwm_cairo_buffer_create_fmt(rw, rh, true, &cr);
    if (!buf) {
        return;
    }

    cairo_translate(cr, -ox, -oy);

    double ob = (double)m->outer_bevel;
    double ib = (double)m->inner_bevel;
    int bw = view->is_panel ? m->panel_border_w : m->border_w;
    int b_in = left > m->inner_bevel ? (left - m->inner_bevel) : 1;

    /* 1. Fill strip background */
    set_rgba(cr, cs->bg);
    cairo_rectangle(cr, ox, oy, rw, rh);
    cairo_fill(cr);

    if (is_modern) {
        set_rgba(cr, cs->bottom_shadow);
        cairo_set_line_width(cr, ib);
        cairo_rectangle(cr, ib * 0.5, ib * 0.5, outer_w - ib, outer_h - ib);
        cairo_stroke(cr);
        cairo_rectangle(cr, b_in + ib * 0.5, b_in + ib * 0.5, outer_w - 2 * b_in - ib, outer_h - 2 * b_in - ib);
        cairo_stroke(cr);
    } else {
        /* 2. Outer raised bevel */
        draw_bevel(cr, 0, 0, outer_w, outer_h, ob, cs->top_shadow, cs->bottom_shadow);

        /* 3. Inner sunken bevel framing the titlebar + client area */
        draw_bevel(
            cr,
            b_in,
            b_in,
            outer_w - 2 * b_in,
            outer_h - 2 * b_in,
            ib,
            cs->bottom_shadow,
            cs->top_shadow
        );

        /* 4. Iconic CDE/MWM corner resize handle notches — aligned with the
         * inner edges of the left/right titlebar buttons (c = border_w + title_h). */
        if (view->has_resize_handles && !is_hc) {
            int c = m->corner_len;
            int gl = (int)ib;
            if (outer_w > 2 * c + 16) {
                draw_groove_line_v_w(cr, c - gl, gl, bw - gl, ib, cs->bottom_shadow, cs->top_shadow);
                draw_groove_line_v_w(cr, outer_w - c - gl, gl, bw - gl, ib, cs->bottom_shadow, cs->top_shadow);
                draw_groove_line_v_w(cr, c - gl, outer_h - bw + gl, outer_h - gl, ib, cs->bottom_shadow, cs->top_shadow);
                draw_groove_line_v_w(cr, outer_w - c - gl, outer_h - bw + gl, outer_h - gl, ib, cs->bottom_shadow, cs->top_shadow);
            }
            if (outer_h > 2 * c + 16) {
                draw_groove_line_h_w(cr, gl, bw - gl, c - gl, ib, cs->bottom_shadow, cs->top_shadow);
                draw_groove_line_h_w(cr, outer_w - bw + gl, outer_w - gl, c - gl, ib, cs->bottom_shadow, cs->top_shadow);
                draw_groove_line_h_w(cr, gl, bw - gl, outer_h - c - gl, ib, cs->bottom_shadow, cs->top_shadow);
                draw_groove_line_h_w(cr, outer_w - bw + gl, outer_w - gl, outer_h - c - gl, ib, cs->bottom_shadow, cs->top_shadow);
            }
        }
    }

    /* 5. Titlebar and MWM buttons (top strip only) */
    if (include_title && view->has_title) {
        double tx = bw;
        double ty = bw;
        double tw = view->client_w;
        double th = m->title_h;
        double btn_w = m->title_h;
        double s = m->scale;

        double title_x = tx;
        double title_w = tw;
        bool menu_pressed = (view->pressed_part == DTWM_PART_BTN_MENU) ||
                            (view->server && view->server->menu_visible &&
                             !view->server->menu_is_root && view->server->menu_target == view);
        bool max_pressed = (view->pressed_part == DTWM_PART_BTN_MAXIMIZE);
        bool min_pressed = (view->pressed_part == DTWM_PART_BTN_MINIMIZE);
        bool title_pressed = (view->pressed_part == DTWM_PART_TITLE);

        if (view->has_menu_btn && title_w >= btn_w * 2) {
            if (is_modern) {
                if (menu_pressed) {
                    cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.14);
                    cairo_rectangle(cr, tx, ty, btn_w, th);
                    cairo_fill(cr);
                }
                set_rgba(cr, cs->bottom_shadow);
                cairo_set_line_width(cr, ib);
                cairo_move_to(cr, tx + btn_w - ib * 0.5, ty);
                cairo_line_to(cr, tx + btn_w - ib * 0.5, ty + th);
                cairo_stroke(cr);
                set_rgba(cr, cs->fg);
                double gp = round(6.0 * s);
                double gh = round(2.0 * s);
                cairo_rectangle(cr, tx + gp, ty + floor((th - gh) * 0.5), btn_w - 2.0 * gp, gh);
                cairo_fill(cr);
            } else {
                draw_bevel(
                    cr, tx, ty, btn_w, th, ib,
                    menu_pressed ? cs->bottom_shadow : cs->top_shadow,
                    menu_pressed ? cs->top_shadow : cs->bottom_shadow
                );
                double gp = round(4.0 * s);
                double gh = round(4.0 * s);
                double gx = tx + gp;
                double gy = ty + floor((th - gh) * 0.5);
                double gw = btn_w - 2.0 * gp;
                draw_bevel(
                    cr, gx, gy, gw, gh, ib,
                    menu_pressed ? cs->bottom_shadow : cs->top_shadow,
                    menu_pressed ? cs->top_shadow : cs->bottom_shadow
                );
            }
            title_x += btn_w;
            title_w -= btn_w;
        }

        double right_edge = tx + tw;
        if (view->has_max_btn && title_w >= btn_w * 2) {
            right_edge -= btn_w;
            title_w -= btn_w;
            if (is_modern) {
                if (max_pressed) {
                    cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.14);
                    cairo_rectangle(cr, right_edge, ty, btn_w, th);
                    cairo_fill(cr);
                }
                set_rgba(cr, cs->bottom_shadow);
                cairo_set_line_width(cr, ib);
                cairo_move_to(cr, right_edge + ib * 0.5, ty);
                cairo_line_to(cr, right_edge + ib * 0.5, ty + th);
                cairo_stroke(cr);
                double sq = round(10.0 * s);
                double sx = right_edge + floor((btn_w - sq) * 0.5) + 0.5;
                double sy = ty + floor((th - sq) * 0.5) + 0.5;
                set_rgba(cr, cs->fg);
                cairo_set_line_width(cr, round(1.5 * s));
                cairo_rectangle(cr, sx, sy, sq - 1.0, sq - 1.0);
                cairo_stroke(cr);
            } else {
                draw_bevel(
                    cr, right_edge, ty, btn_w, th, ib,
                    max_pressed ? cs->bottom_shadow : cs->top_shadow,
                    max_pressed ? cs->top_shadow : cs->bottom_shadow
                );
                double pad_sq = round(8.0 * s);
                double sq = (th > pad_sq + 4.0) ? (th - pad_sq) : round(4.0 * s);
                double sx = right_edge + floor((btn_w - sq) * 0.5);
                double sy = ty + floor((th - sq) * 0.5);
                bool sq_sunken = view->maximized ^ max_pressed;
                if (sq_sunken) {
                    draw_bevel(cr, sx, sy, sq, sq, ib, cs->bottom_shadow, cs->top_shadow);
                } else {
                    draw_bevel(cr, sx, sy, sq, sq, ib, cs->top_shadow, cs->bottom_shadow);
                }
            }
        }

        if (view->has_min_btn && title_w >= btn_w * 1.5) {
            right_edge -= btn_w;
            title_w -= btn_w;
            if (is_modern) {
                if (min_pressed) {
                    cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.14);
                    cairo_rectangle(cr, right_edge, ty, btn_w, th);
                    cairo_fill(cr);
                }
                set_rgba(cr, cs->bottom_shadow);
                cairo_set_line_width(cr, ib);
                cairo_move_to(cr, right_edge + ib * 0.5, ty);
                cairo_line_to(cr, right_edge + ib * 0.5, ty + th);
                cairo_stroke(cr);
                set_rgba(cr, cs->fg);
                double gp = round(7.0 * s);
                double gh = round(2.0 * s);
                cairo_rectangle(cr, right_edge + gp, ty + th - round(8.0 * s), btn_w - 2.0 * gp, gh);
                cairo_fill(cr);
            } else {
                draw_bevel(
                    cr, right_edge, ty, btn_w, th, ib,
                    min_pressed ? cs->bottom_shadow : cs->top_shadow,
                    min_pressed ? cs->top_shadow : cs->bottom_shadow
                );
                double sq = round(4.0 * s);
                double sx = right_edge + floor((btn_w - sq) * 0.5);
                double sy = ty + floor((th - sq) * 0.5);
                draw_bevel(
                    cr, sx, sy, sq, sq, ib,
                    min_pressed ? cs->bottom_shadow : cs->top_shadow,
                    min_pressed ? cs->top_shadow : cs->bottom_shadow
                );
            }
        }

        if (title_w > 4.0) {
            if (is_modern) {
                if (title_pressed) {
                    cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.10);
                    cairo_rectangle(cr, title_x, ty, title_w, th);
                    cairo_fill(cr);
                }
                set_rgba(cr, cs->bottom_shadow);
                cairo_set_line_width(cr, ib);
                cairo_move_to(cr, tx, ty + th - ib * 0.5);
                cairo_line_to(cr, tx + tw, ty + th - ib * 0.5);
                cairo_stroke(cr);
            } else {
                draw_bevel(
                    cr, title_x, ty, title_w, th, ib,
                    title_pressed ? cs->bottom_shadow : cs->top_shadow,
                    title_pressed ? cs->top_shadow : cs->bottom_shadow
                );
            }
            /* Classic CDE titles use the plain system font; the modern
             * profiles keep their bold title emphasis in the same family. */
            const PangoFontDescription *tfont = dtwm_ui_font_desc(
                (view->server->palette.profile == DTWM_PROFILE_CLASSIC) ? DTWM_UI_FONT_LABEL
                                                                        : DTWM_UI_FONT_LABEL_BOLD
            );
            const char *base_title = dtwm_view_title(view);
            char cap_title[384];
            const char *disp_title = base_title;
            if (dtwm_view_has_input_capture(view)) {
                snprintf(
                    cap_title,
                    sizeof(cap_title),
                    "%s  [Captured \xe2\x80\x94 Ctrl+Alt]",
                    base_title ? base_title : ""
                );
                disp_title = cap_title;
            }
            draw_pango_label_with_font_dpi(
                cr, tfont, m->dpi, disp_title, title_x, ty, title_w, th, cs->fg, true
            );
        }
    }

    cairo_surface_flush(buf->surface);
    cairo_destroy(cr);

    wlr_scene_node_set_position(&sbuf->node, ox, oy);
    wlr_scene_buffer_set_filter_mode(sbuf, WLR_SCALE_FILTER_NEAREST);
    wlr_scene_buffer_set_buffer(sbuf, &buf->base);
    wlr_scene_buffer_set_dest_size(sbuf, rw, rh);
    wlr_buffer_drop(&buf->base);
}

bool dtwm_view_wants_opaque_client_bg(const DtwmView *view) {
    if (!view || !view->decorated || view->client_w <= 0 || view->client_h <= 0) {
        return false;
    }
    if (view->kind == DTWM_VIEW_XDG && view->xdg_toplevel &&
        view->xdg_toplevel->base && view->xdg_toplevel->base->surface) {
        struct wlr_surface *surf = view->xdg_toplevel->base->surface;
        const struct wlr_alpha_modifier_surface_v1_state *ast =
            wlr_alpha_modifier_v1_get_surface_state(surf);
        if (ast && ast->multiplier < 0.9999) {
            return false;
        }
        if (!view->resize_inflight && wlr_surface_has_buffer(surf) &&
            !pixman_region32_not_empty(&surf->opaque_region)) {
            return false;
        }
    }
    return true;
}

void dtwm_view_update_frame(DtwmView *view) {
    if (!view || !view->frame_tree) {
        return;
    }
    if (!view->decorated || view->fullscreen || view->client_w <= 0 || view->client_h <= 0) {
        if (view->frame_top_buf) wlr_scene_buffer_set_buffer(view->frame_top_buf, nullptr);
        if (view->frame_bottom_buf) wlr_scene_buffer_set_buffer(view->frame_bottom_buf, nullptr);
        if (view->frame_left_buf) wlr_scene_buffer_set_buffer(view->frame_left_buf, nullptr);
        if (view->frame_right_buf) wlr_scene_buffer_set_buffer(view->frame_right_buf, nullptr);
        if (view->client_bg_rect) wlr_scene_node_set_enabled(&view->client_bg_rect->node, false);
        if (view->modal_dim_rect) {
            if (view->client_w > 0 && view->client_h > 0) {
                wlr_scene_rect_set_size(view->modal_dim_rect, view->client_w, view->client_h);
                wlr_scene_node_set_position(&view->modal_dim_rect->node, 0, 0);
            } else {
                wlr_scene_node_set_enabled(&view->modal_dim_rect->node, false);
            }
        }
        if (view->content_tree) {
            wlr_scene_node_set_position(&view->content_tree->node, 0, 0);
            wlr_scene_subsurface_tree_set_clip(&view->content_tree->node, nullptr);
        }
        if (view->tonemap_buf) {
            if (view->tonemap_active && view->client_w > 0 && view->client_h > 0) {
                wlr_scene_node_set_position(&view->tonemap_buf->node, 0, 0);
                wlr_scene_buffer_set_dest_size(view->tonemap_buf, view->client_w, view->client_h);
            } else {
                wlr_scene_node_set_enabled(&view->tonemap_buf->node, false);
            }
        }
        if (view->popup_anchor_tree) {
            wlr_scene_node_set_position(&view->popup_anchor_tree->node, 0, 0);
        }
        dtwm_sync_external_view_scene(view);
        return;
    }

    int left, top, right, bottom;
    dtwm_view_insets(view, &left, &top, &right, &bottom);
    if (view->content_tree) {
        wlr_scene_node_set_position(&view->content_tree->node, left, top);
        int clip_w = view->client_w;
        int clip_h = view->client_h;
        if (view->kind == DTWM_VIEW_XDG && !view->is_native_dpi &&
            view->external_client_scale > 0.25) {
            clip_w = (int)lround((double)view->client_w / view->external_client_scale);
            clip_h = (int)lround((double)view->client_h / view->external_client_scale);
            if (clip_w < 1) clip_w = 1;
            if (clip_h < 1) clip_h = 1;
        }
        struct wlr_box clip = { .x = 0, .y = 0, .width = clip_w, .height = clip_h };
        wlr_scene_subsurface_tree_set_clip(&view->content_tree->node, &clip);
    }
    if (view->popup_anchor_tree) {
        wlr_scene_node_set_position(&view->popup_anchor_tree->node, left, top);
    }
    if (view->client_bg_rect) {
        bool want_bg = dtwm_view_wants_opaque_client_bg(view);
        if (want_bg) {
            const DtwmRgba *wbg = &view->server->palette.window_bg.bg;
            float bg_col[4] = { (float)wbg->r, (float)wbg->g, (float)wbg->b, 1.0f };
            wlr_scene_rect_set_color(view->client_bg_rect, bg_col);
            wlr_scene_rect_set_size(view->client_bg_rect, view->client_w, view->client_h);
            wlr_scene_node_set_position(&view->client_bg_rect->node, left, top);
        }
        wlr_scene_node_set_enabled(&view->client_bg_rect->node, want_bg);
    }
    if (view->modal_dim_rect) {
        wlr_scene_rect_set_size(view->modal_dim_rect, view->client_w, view->client_h);
        wlr_scene_node_set_position(&view->modal_dim_rect->node, left, top);
    }
    if (view->tonemap_buf) {
        wlr_scene_node_set_position(&view->tonemap_buf->node, left, top);
        if (view->tonemap_active && view->client_w > 0 && view->client_h > 0) {
            wlr_scene_buffer_set_dest_size(view->tonemap_buf, view->client_w, view->client_h);
        } else {
            wlr_scene_node_set_enabled(&view->tonemap_buf->node, false);
        }
    }

    int outer_w = view->client_w + left + right;
    int outer_h = view->client_h + top + bottom;

    static const DtwmColorSet classic_panel_border = {
        .bg = {0.929, 0.659, 0.439, 1.0},            /* Default.dp #EDA870 */
        .fg = {1.000, 1.000, 1.000, 1.0},
        .top_shadow = {0.976, 0.843, 0.725, 1.0},
        .bottom_shadow = {0.490, 0.345, 0.227, 1.0},
    };
    const DtwmColorSet *cs = view->active ? &view->server->palette.active : &view->server->palette.inactive;
    if (view->is_panel || (view->is_subpanel && !view->subpanel_torn_off)) {
        cs = (view->server->palette.profile == DTWM_PROFILE_CLASSIC)
                 ? &classic_panel_border
                 : &view->server->palette.inactive;
    }

    bool is_modern = (view->server->palette.profile == DTWM_PROFILE_MODERN_LIGHT ||
                      view->server->palette.profile == DTWM_PROFILE_MODERN_DARK);
    bool is_hc = (view->server->palette.profile == DTWM_PROFILE_HIGH_CONTRAST);
    DtwmMetrics m = dtwm_metrics_for_view(view);

    render_frame_strip(
        view, &m, view->frame_top_buf, 0, 0, outer_w, top,
        outer_w, outer_h, left, cs, is_modern, is_hc, true
    );
    render_frame_strip(
        view, &m, view->frame_bottom_buf, 0, top + view->client_h, outer_w, bottom,
        outer_w, outer_h, left, cs, is_modern, is_hc, false
    );
    render_frame_strip(
        view, &m, view->frame_left_buf, 0, top, left, view->client_h,
        outer_w, outer_h, left, cs, is_modern, is_hc, false
    );
    render_frame_strip(
        view, &m, view->frame_right_buf, left + view->client_w, top, right, view->client_h,
        outer_w, outer_h, left, cs, is_modern, is_hc, false
    );
    dtwm_sync_external_view_scene(view);
}

DtwmFramePart dtwm_frame_hit_test(const DtwmView *view, int lx, int ly) {
    int left, top, right, bottom;
    dtwm_view_insets(view, &left, &top, &right, &bottom);
    int ow = view->client_w + left + right;
    int oh = view->client_h + top + bottom;

    if (lx < 0 || ly < 0 || lx >= ow || ly >= oh) {
        return DTWM_PART_NONE;
    }
    if (!view->decorated) {
        return DTWM_PART_CLIENT;
    }
    if (lx >= left && lx < left + view->client_w && ly >= top && ly < top + view->client_h) {
        return DTWM_PART_CLIENT;
    }

    DtwmMetrics m = dtwm_metrics_for_view(view);
    /* Outer border & corner resize handles */
    int b = view->is_panel ? m.panel_border_w : m.border_w;
    int c = m.corner_len;
    bool in_outer_border = (lx < b || lx >= ow - b || ly < b || ly >= oh - b);
    if (in_outer_border) {
        if (!view->has_resize_handles) {
            return DTWM_PART_TITLE;
        }
        bool near_l = lx < c;
        bool near_r = lx >= ow - c;
        bool near_t = ly < c;
        bool near_b = ly >= oh - c;
        if (near_t && near_l) return DTWM_PART_RESIZE_NW;
        if (near_t && near_r) return DTWM_PART_RESIZE_NE;
        if (near_b && near_l) return DTWM_PART_RESIZE_SW;
        if (near_b && near_r) return DTWM_PART_RESIZE_SE;
        if (ly < b) return DTWM_PART_RESIZE_N;
        if (ly >= oh - b) return DTWM_PART_RESIZE_S;
        if (lx < b) return DTWM_PART_RESIZE_W;
        return DTWM_PART_RESIZE_E;
    }

    /* Titlebar region */
    if (view->has_title && ly >= b && ly < b + m.title_h) {
        int tx = b;
        int tw = view->client_w;
        int btn_w = m.title_h;
        int rem_w = tw;
        if (view->has_menu_btn && rem_w >= btn_w * 2) {
            if (lx >= tx && lx < tx + btn_w) {
                return DTWM_PART_BTN_MENU;
            }
            rem_w -= btn_w;
        }
        int right_edge = b + tw;
        if (view->has_max_btn && rem_w >= btn_w * 2) {
            right_edge -= btn_w;
            rem_w -= btn_w;
            if (lx >= right_edge && lx < right_edge + btn_w) {
                return DTWM_PART_BTN_MAXIMIZE;
            }
        }
        if (view->has_min_btn && rem_w >= (btn_w * 3) / 2) {
            right_edge -= btn_w;
            if (lx >= right_edge && lx < right_edge + btn_w) {
                return DTWM_PART_BTN_MINIMIZE;
            }
        }
        return DTWM_PART_TITLE;
    }

    return DTWM_PART_CLIENT;
}

uint32_t dtwm_part_to_wlr_edges(DtwmFramePart part) {
    switch (part) {
    case DTWM_PART_RESIZE_NW: return WLR_EDGE_TOP | WLR_EDGE_LEFT;
    case DTWM_PART_RESIZE_N:  return WLR_EDGE_TOP;
    case DTWM_PART_RESIZE_NE: return WLR_EDGE_TOP | WLR_EDGE_RIGHT;
    case DTWM_PART_RESIZE_E:  return WLR_EDGE_RIGHT;
    case DTWM_PART_RESIZE_SE: return WLR_EDGE_BOTTOM | WLR_EDGE_RIGHT;
    case DTWM_PART_RESIZE_S:  return WLR_EDGE_BOTTOM;
    case DTWM_PART_RESIZE_SW: return WLR_EDGE_BOTTOM | WLR_EDGE_LEFT;
    case DTWM_PART_RESIZE_W:  return WLR_EDGE_LEFT;
    default:                  return WLR_EDGE_NONE;
    }
}

struct wlr_buffer *dtwm_render_window_menu(
    const DtwmPalette *pal, const DtwmView *view, int hover_idx, int dpi, int *out_w, int *out_h
) {
    DtwmMetrics m = dtwm_metrics_for_dpi(dpi);
    uint32_t all_mask = 0xFu;
    if (view && view->server && view->server->num_workspaces > 0) {
        all_mask = (1u << view->server->num_workspaces) - 1u;
    }
    bool occupies_all = view && ((view->workspace_mask & all_mask) == all_mask);
    const char *items[DTWM_MENU_ITEM_COUNT] = {
        "Restore",
        "Move",
        "Size",
        "Minimize",
        "Maximize",
        "Lower",
        occupies_all ? "Unoccupy Other Workspaces" : "Occupy All Workspaces",
        "Close          Alt+F4",
    };
    int w = m.menu_w;
    int h = m.menu_pad * 2 + DTWM_MENU_ITEM_COUNT * m.menu_item_h + m.menu_sep_h;
    *out_w = w;
    *out_h = h;

    cairo_t *cr = nullptr;
    DtwmCairoBuffer *buf = dtwm_cairo_buffer_create(w, h, &cr);
    if (!buf) {
        return nullptr;
    }

    const DtwmColorSet *cs = &pal->menu;
    set_rgba(cr, cs->bg);
    cairo_rectangle(cr, 0, 0, w, h);
    cairo_fill(cr);
    draw_bevel(cr, 0, 0, w, h, (double)m.outer_bevel, cs->top_shadow, cs->bottom_shadow);

    double ib = (double)m.inner_bevel;
    double pad_x = round(8.0 * m.scale);
    double hi_in = round(3.0 * m.scale);
    double y = m.menu_pad;
    for (int i = 0; i < DTWM_MENU_ITEM_COUNT; ++i) {
        if (i == DTWM_MENU_ITEM_COUNT - 1) {
            draw_groove_line_h_w(
                cr, m.menu_pad, w - m.menu_pad, y + floor(m.menu_sep_h * 0.35),
                ib, cs->bottom_shadow, cs->top_shadow
            );
            y += m.menu_sep_h;
        }
        if (i == hover_idx) {
            draw_bevel(
                cr, hi_in, y, w - 2.0 * hi_in, m.menu_item_h,
                (double)m.outer_bevel, cs->top_shadow, cs->bottom_shadow
            );
        }
        bool enabled = true;
        if (view) {
            if (i == 0 && !view->maximized) enabled = false;
            if (i == 4 && view->maximized) enabled = false;
        }
        DtwmRgba fg = enabled ? cs->fg : cs->bottom_shadow;
        draw_pango_label_dpi(cr, m.dpi, items[i], pad_x, y, w - 2.0 * pad_x, m.menu_item_h, fg, false, false);
        y += m.menu_item_h;
    }

    cairo_surface_flush(buf->surface);
    cairo_destroy(cr);
    return &buf->base;
}

static bool root_menu_has_separator_before(int idx) {
    return (idx == 3 || idx == 6 || idx == 11);
}

int dtwm_root_menu_item_at(int rx, int ry, int menu_w, int menu_h, int dpi) {
    if (rx < 0 || ry < 0 || rx >= menu_w || ry >= menu_h) {
        return -1;
    }
    DtwmMetrics m = dtwm_metrics_for_dpi(dpi);
    int hdr_sep = (int)lround(8.0 * m.scale);
    int y = m.menu_pad + m.root_header_h + hdr_sep;
    for (int i = 0; i < DTWM_ROOT_MENU_ITEM_COUNT; ++i) {
        if (root_menu_has_separator_before(i)) {
            y += m.menu_sep_h;
        }
        if (ry >= y && ry < y + m.menu_item_h) {
            return i;
        }
        y += m.menu_item_h;
    }
    return -1;
}

struct wlr_buffer *dtwm_render_root_menu(
    const DtwmPalette *pal,
    bool panel_minimized,
    bool has_panel,
    int hover_idx,
    int dpi,
    int *out_w,
    int *out_h
) {
    DtwmMetrics m = dtwm_metrics_for_dpi(dpi);
    const char *items[DTWM_ROOT_MENU_ITEM_COUNT] = {
        "Open Terminal",
        "Open File Manager",
        "Application Manager",
        "Change Backdrop...",
        "Display Settings...",
        "Style Manager...",
        "Clean Up Icons",
        "Shuffle Up",
        "Shuffle Down",
        panel_minimized ? "Restore Front Panel" : "Minimize Front Panel",
        "Refresh",
        "Lock Screen",
        "Log Out...",
    };

    int hdr_sep = (int)lround(8.0 * m.scale);
    int w = m.root_menu_w;
    int h = m.menu_pad + m.root_header_h + hdr_sep +
            DTWM_ROOT_MENU_ITEM_COUNT * m.menu_item_h + 3 * m.menu_sep_h + m.menu_pad;
    *out_w = w;
    *out_h = h;

    cairo_t *cr = nullptr;
    DtwmCairoBuffer *buf = dtwm_cairo_buffer_create(w, h, &cr);
    if (!buf) {
        return nullptr;
    }

    const DtwmColorSet *cs = &pal->menu;
    set_rgba(cr, cs->bg);
    cairo_rectangle(cr, 0, 0, w, h);
    cairo_fill(cr);
    draw_bevel(cr, 0, 0, w, h, (double)m.outer_bevel, cs->top_shadow, cs->bottom_shadow);

    double ib = (double)m.inner_bevel;
    double pad_x = round(10.0 * m.scale);
    double hi_in = round(3.0 * m.scale);

    /* Classic CDE DtRootMenu f.title header + iconic double etched separator */
    double y = m.menu_pad;
    draw_pango_label_dpi(cr, m.dpi, "Workspace Menu", pad_x, y, w - 2.0 * pad_x, m.root_header_h, cs->fg, true, true);
    y += m.root_header_h;
    draw_groove_line_h_w(cr, m.menu_pad, w - m.menu_pad, y + ib, ib, cs->bottom_shadow, cs->top_shadow);
    draw_groove_line_h_w(cr, m.menu_pad, w - m.menu_pad, y + round(4.0 * m.scale), ib, cs->bottom_shadow, cs->top_shadow);
    y += hdr_sep;

    for (int i = 0; i < DTWM_ROOT_MENU_ITEM_COUNT; ++i) {
        if (root_menu_has_separator_before(i)) {
            draw_groove_line_h_w(
                cr, m.menu_pad, w - m.menu_pad, y + floor(m.menu_sep_h * 0.35),
                ib, cs->bottom_shadow, cs->top_shadow
            );
            y += m.menu_sep_h;
        }
        bool enabled = true;
        if (i == 9 && !has_panel) {
            enabled = false;
        }
        if (i == hover_idx && enabled) {
            draw_bevel(
                cr, hi_in, y, w - 2.0 * hi_in, m.menu_item_h,
                (double)m.outer_bevel, cs->top_shadow, cs->bottom_shadow
            );
        }
        DtwmRgba fg = enabled ? cs->fg : cs->bottom_shadow;
        draw_pango_label_dpi(cr, m.dpi, items[i], pad_x, y, w - 2.0 * pad_x, m.menu_item_h, fg, false, false);
        y += m.menu_item_h;
    }

    cairo_surface_flush(buf->surface);
    cairo_destroy(cr);
    return &buf->base;
}

struct wlr_buffer *dtwm_render_snap_preview(const DtwmPalette *pal, int w, int h) {
    cairo_t *cr = nullptr;
    DtwmCairoBuffer *buf = dtwm_cairo_buffer_create(w, h, &cr);
    if (!buf) {
        return nullptr;
    }
    DtwmRgba fill = {pal->active.bg.r, pal->active.bg.g, pal->active.bg.b, 0.28};
    set_rgba(cr, fill);
    cairo_rectangle(cr, 0, 0, w, h);
    cairo_fill(cr);
    draw_bevel(cr, 0, 0, w, h, 3.0, pal->active.top_shadow, pal->active.bottom_shadow);
    cairo_surface_flush(buf->surface);
    cairo_destroy(cr);
    return &buf->base;
}

struct wlr_buffer *dtwm_render_wireframe_outline(int w, int h) {
    if (w < 16) w = 16;
    if (h < 16) h = 16;
    if (w > 8192) w = 8192;
    if (h > 8192) h = 8192;

    cairo_t *cr = nullptr;
    DtwmCairoBuffer *buf = dtwm_cairo_buffer_create(w, h, &cr);
    if (!buf) {
        return nullptr;
    }

    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_restore(cr);

    /* Classic CDE / Motif 3x3 rubberband outline (WmFeedback.c DrawOutline),
     * rendered with high-contrast dark halo + bright core so it remains crisp
     * over both dark and light application surfaces without X11 GXxor. */
    double x1 = floor((double)w / 3.0) + 0.5;
    double x2 = floor((2.0 * (double)w) / 3.0) + 0.5;
    double y1 = floor((double)h / 3.0) + 0.5;
    double y2 = floor((2.0 * (double)h) / 3.0) + 0.5;

    cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);

    /* Dark outer/inner contrast backing */
    cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.88);
    cairo_set_line_width(cr, 3.0);
    cairo_rectangle(cr, 1.5, 1.5, (double)w - 3.0, (double)h - 3.0);
    cairo_stroke(cr);

    if (w >= 48 && h >= 48) {
        cairo_set_line_width(cr, 3.0);
        cairo_move_to(cr, x1, 2.0);
        cairo_line_to(cr, x1, (double)h - 2.0);
        cairo_move_to(cr, x2, 2.0);
        cairo_line_to(cr, x2, (double)h - 2.0);
        cairo_move_to(cr, 2.0, y1);
        cairo_line_to(cr, (double)w - 2.0, y1);
        cairo_move_to(cr, 2.0, y2);
        cairo_line_to(cr, (double)w - 2.0, y2);
        cairo_stroke(cr);
    }

    /* Bright white/silver core lines */
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.96);
    cairo_set_line_width(cr, 1.0);
    cairo_rectangle(cr, 1.5, 1.5, (double)w - 3.0, (double)h - 3.0);
    cairo_stroke(cr);

    if (w >= 48 && h >= 48) {
        cairo_move_to(cr, x1, 2.0);
        cairo_line_to(cr, x1, (double)h - 2.0);
        cairo_move_to(cr, x2, 2.0);
        cairo_line_to(cr, x2, (double)h - 2.0);
        cairo_move_to(cr, 2.0, y1);
        cairo_line_to(cr, (double)w - 2.0, y1);
        cairo_move_to(cr, 2.0, y2);
        cairo_line_to(cr, (double)w - 2.0, y2);
        cairo_stroke(cr);
    }

    cairo_surface_flush(buf->surface);
    cairo_destroy(cr);
    return &buf->base;
}

struct wlr_buffer *dtwm_render_palette_wireframe_outline(
    const DtwmColorSet *cs, int w, int h, double alpha
) {
    if (w < 12) w = 12;
    if (h < 12) h = 12;
    if (w > 8192) w = 8192;
    if (h > 8192) h = 8192;
    if (alpha <= 0.01) return nullptr;
    if (alpha > 1.0) alpha = 1.0;

    cairo_t *cr = nullptr;
    DtwmCairoBuffer *buf = dtwm_cairo_buffer_create(w, h, &cr);
    if (!buf) {
        return nullptr;
    }

    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_restore(cr);

    double x1 = floor((double)w / 3.0) + 0.5;
    double x2 = floor((2.0 * (double)w) / 3.0) + 0.5;
    double y1 = floor((double)h / 3.0) + 0.5;
    double y2 = floor((2.0 * (double)h) / 3.0) + 0.5;

    cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);

    DtwmRgba halo = cs ? cs->bottom_shadow : (DtwmRgba){0.0, 0.0, 0.0, 1.0};
    DtwmRgba core = cs ? cs->top_shadow : (DtwmRgba){1.0, 1.0, 1.0, 1.0};

    cairo_set_source_rgba(cr, halo.r * 0.45, halo.g * 0.45, halo.b * 0.45, 0.84 * alpha);
    cairo_set_line_width(cr, 3.0);
    cairo_rectangle(cr, 1.5, 1.5, (double)w - 3.0, (double)h - 3.0);
    cairo_stroke(cr);

    if (w >= 48 && h >= 48) {
        cairo_move_to(cr, x1, 2.0);
        cairo_line_to(cr, x1, (double)h - 2.0);
        cairo_move_to(cr, x2, 2.0);
        cairo_line_to(cr, x2, (double)h - 2.0);
        cairo_move_to(cr, 2.0, y1);
        cairo_line_to(cr, (double)w - 2.0, y1);
        cairo_move_to(cr, 2.0, y2);
        cairo_line_to(cr, (double)w - 2.0, y2);
        cairo_stroke(cr);
    }

    cairo_set_source_rgba(
        cr,
        0.35 + 0.65 * core.r,
        0.35 + 0.65 * core.g,
        0.35 + 0.65 * core.b,
        0.96 * alpha
    );
    cairo_set_line_width(cr, 1.0);
    cairo_rectangle(cr, 1.5, 1.5, (double)w - 3.0, (double)h - 3.0);
    cairo_stroke(cr);

    if (w >= 48 && h >= 48) {
        cairo_move_to(cr, x1, 2.0);
        cairo_line_to(cr, x1, (double)h - 2.0);
        cairo_move_to(cr, x2, 2.0);
        cairo_line_to(cr, x2, (double)h - 2.0);
        cairo_move_to(cr, 2.0, y1);
        cairo_line_to(cr, (double)w - 2.0, y1);
        cairo_move_to(cr, 2.0, y2);
        cairo_line_to(cr, (double)w - 2.0, y2);
        cairo_stroke(cr);
    }

    cairo_surface_flush(buf->surface);
    cairo_destroy(cr);
    return &buf->base;
}

struct wlr_buffer *dtwm_render_anim_bevel_frame(
    const DtwmPalette *pal,
    const DtwmView *view,
    DtwmAnimStyle style,
    DtwmAnimKind kind,
    int w,
    int h,
    double progress
) {
    if (!pal || w < 8 || h < 8) {
        return nullptr;
    }
    if (w > 8192) w = 8192;
    if (h > 8192) h = 8192;
    if (progress < 0.0) progress = 0.0;
    if (progress > 1.0) progress = 1.0;

    const DtwmColorSet *cs = (view && view->active) ? &pal->active : &pal->inactive;
    if (style == DTWM_ANIM_STYLE_WIREFRAME) {
        return dtwm_render_palette_wireframe_outline(cs, w, h, 1.0);
    }

    DtwmMetrics m = dtwm_metrics_for_view(view);
    bool is_minmax_icon = (kind == DTWM_ANIM_KIND_MINIMIZE || kind == DTWM_ANIM_KIND_RESTORE);
    double icon_prox = 0.0;
    if (kind == DTWM_ANIM_KIND_MINIMIZE) {
        icon_prox = progress;
    } else if (kind == DTWM_ANIM_KIND_RESTORE) {
        icon_prox = 1.0 - progress;
    }
    double icon_blend = 0.0;
    if (is_minmax_icon) {
        double t = (icon_prox - 0.60) / 0.35;
        if (t < 0.0) t = 0.0;
        if (t > 1.0) t = 1.0;
        icon_blend = t * t * (3.0 - 2.0 * t);
    }

    int full_bar_h = m.border_w + m.title_h + m.outer_bevel;
    int render_h = h;
    if (style == DTWM_ANIM_STYLE_TITLEBAR && is_minmax_icon) {
        int target_bar_h = (int)lround((1.0 - icon_blend) * (double)full_bar_h +
                                       icon_blend * (22.0 * m.scale));
        if (target_bar_h < 18) target_bar_h = 18;
        if (target_bar_h > h) target_bar_h = h;
        render_h = target_bar_h;
    }

    cairo_t *cr = nullptr;
    DtwmCairoBuffer *buf = dtwm_cairo_buffer_create(w, render_h, &cr);
    if (!buf) {
        return nullptr;
    }

    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_restore(cr);

    double ob = (double)m.outer_bevel;
    double ib = (double)m.inner_bevel;

    if (style == DTWM_ANIM_STYLE_TITLEBAR) {
        int slab_h = is_minmax_icon ? render_h : full_bar_h;
        if (slab_h > render_h) slab_h = render_h;

        if (!is_minmax_icon && render_h > slab_h + 4) {
            draw_bevel(cr, 0, 0, w, render_h, ob, cs->top_shadow, cs->bottom_shadow);
        }

        set_rgba(cr, cs->bg);
        cairo_rectangle(cr, 0, 0, w, slab_h);
        cairo_fill(cr);
        draw_bevel(cr, 0, 0, w, slab_h, ob, cs->top_shadow, cs->bottom_shadow);

        double pad = (slab_h >= 28) ? round(4.0 * m.scale) : 2.0;
        double ty = pad;
        double th = (double)slab_h - 2.0 * pad;
        if (th >= 12.0 && w >= 40) {
            double tx = pad;
            double tw = (double)w - 2.0 * pad;
            double btn_w = th;
            double title_x = tx;
            double title_w = tw;

            if ((!view || view->has_menu_btn) && title_w >= btn_w * 3.0) {
                draw_bevel(cr, tx, ty, btn_w, th, ib, cs->top_shadow, cs->bottom_shadow);
                double gp = round(4.0 * m.scale);
                draw_bevel(
                    cr, tx + gp, ty + floor((th - gp) * 0.5), btn_w - 2.0 * gp, gp,
                    ib, cs->top_shadow, cs->bottom_shadow
                );
                title_x += btn_w;
                title_w -= btn_w;
            }
            double right_edge = tx + tw;
            if ((!view || view->has_max_btn) && title_w >= btn_w * 2.5) {
                right_edge -= btn_w;
                title_w -= btn_w;
                draw_bevel(cr, right_edge, ty, btn_w, th, ib, cs->top_shadow, cs->bottom_shadow);
                double sq = (th > 12.0) ? (th - round(8.0 * m.scale)) : round(4.0 * m.scale);
                draw_bevel(
                    cr, right_edge + floor((btn_w - sq) * 0.5), ty + floor((th - sq) * 0.5),
                    sq, sq, ib, cs->top_shadow, cs->bottom_shadow
                );
            }
            if ((!view || view->has_min_btn) && title_w >= btn_w * 2.0) {
                right_edge -= btn_w;
                title_w -= btn_w;
                draw_bevel(cr, right_edge, ty, btn_w, th, ib, cs->top_shadow, cs->bottom_shadow);
                double sq = round(4.0 * m.scale);
                draw_bevel(
                    cr, right_edge + floor((btn_w - sq) * 0.5), ty + floor((th - sq) * 0.5),
                    sq, sq, ib, cs->top_shadow, cs->bottom_shadow
                );
            }
            if (title_w > 8.0) {
                draw_bevel(cr, title_x, ty, title_w, th, ib, cs->top_shadow, cs->bottom_shadow);
                const char *title = view ? dtwm_view_title(view) : "";
                if (title && title[0] && title_w >= 28.0) {
                    draw_pango_label_dpi(cr, m.dpi, title, title_x, ty, title_w, th, cs->fg, true, true);
                }
            }
        }

        cairo_surface_flush(buf->surface);
        cairo_destroy(cr);
        return &buf->base;
    }

    double frame_alpha = 1.0 - icon_blend * 0.85;
    if (frame_alpha < 0.0) frame_alpha = 0.0;

    int b_side = (int)lround((1.0 - icon_blend) * (double)m.border_w + icon_blend * ob);
    if (b_side < m.outer_bevel) b_side = m.outer_bevel;
    bool has_title = (!view || (view->decorated && view->has_title));
    int b_top = has_title
                    ? (int)lround((1.0 - icon_blend) * (double)(m.border_w + m.title_h) +
                                  icon_blend * ob)
                    : b_side;
    if (b_top < b_side) b_top = b_side;
    if (b_side * 2 >= w - 4) b_side = m.outer_bevel;
    if (b_top + b_side >= render_h - 4) b_top = b_side;

    if (frame_alpha > 0.04 && (!view || view->decorated)) {
        DtwmRgba bg = cs->bg;
        bg.a = frame_alpha;
        set_rgba(cr, bg);
        cairo_rectangle(cr, 0, 0, w, b_top);
        cairo_rectangle(cr, 0, render_h - b_side, w, b_side);
        cairo_rectangle(cr, 0, b_top, b_side, render_h - b_top - b_side);
        cairo_rectangle(cr, w - b_side, b_top, b_side, render_h - b_top - b_side);
        cairo_fill(cr);

        if (has_title && b_top >= 16 && w >= 64 && frame_alpha > 0.20) {
            DtwmRgba ts = cs->top_shadow;
            DtwmRgba bs = cs->bottom_shadow;
            DtwmRgba fg = cs->fg;
            ts.a = frame_alpha;
            bs.a = frame_alpha;
            fg.a = frame_alpha;
            double ty = (b_side > m.outer_bevel) ? (double)b_side : ob;
            double th = (double)b_top - ty;
            if (th >= 10.0) {
                draw_bevel(cr, b_side, ty, w - 2 * b_side, th, ib, ts, bs);
                const char *title = view ? dtwm_view_title(view) : "";
                if (title && title[0] && w >= 96 && th >= 14.0) {
                    draw_pango_label_dpi(cr, m.dpi, title, b_side + 8, ty, w - 2 * b_side - 16, th, fg, true, true);
                }
            }
        }
    }

    draw_bevel(cr, 0, 0, w, render_h, ob, cs->top_shadow, cs->bottom_shadow);
    if (b_side >= m.outer_bevel + 2 && w > 2 * b_side + 8 && render_h > b_top + b_side + 8 && frame_alpha > 0.2) {
        DtwmRgba ts = cs->top_shadow;
        DtwmRgba bs = cs->bottom_shadow;
        ts.a = frame_alpha;
        bs.a = frame_alpha;
        int bin = b_side - m.inner_bevel;
        draw_bevel(
            cr,
            bin,
            bin,
            w - 2 * bin,
            render_h - 2 * bin,
            ib,
            bs,
            ts
        );
    }

    if (progress > 0.10 && progress < 0.75 && w >= 60 && render_h >= 60) {
        double phase = (progress - 0.10) / 0.65;
        double cad_alpha = 0.16 * sin(phase * M_PI);
        if (cad_alpha > 0.01) {
            double vx = b_side;
            double vy = b_top;
            double vw = (double)w - 2.0 * b_side;
            double vh = (double)render_h - b_top - b_side;
            if (vw >= 24.0 && vh >= 24.0) {
                double x1 = floor(vx + vw / 3.0) + 0.5;
                double x2 = floor(vx + (2.0 * vw) / 3.0) + 0.5;
                double y1 = floor(vy + vh / 3.0) + 0.5;
                double y2 = floor(vy + (2.0 * vh) / 3.0) + 0.5;
                cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
                cairo_set_line_width(cr, 1.0);
                cairo_set_source_rgba(
                    cr, cs->top_shadow.r, cs->top_shadow.g, cs->top_shadow.b, cad_alpha
                );
                cairo_move_to(cr, x1, vy + 1.0);
                cairo_line_to(cr, x1, vy + vh - 1.0);
                cairo_move_to(cr, x2, vy + 1.0);
                cairo_line_to(cr, x2, vy + vh - 1.0);
                cairo_move_to(cr, vx + 1.0, y1);
                cairo_line_to(cr, vx + vw - 1.0, y1);
                cairo_move_to(cr, vx + 1.0, y2);
                cairo_line_to(cr, vx + vw - 1.0, y2);
                cairo_stroke(cr);
            }
        }
    }

    cairo_surface_flush(buf->surface);
    cairo_destroy(cr);
    return &buf->base;
}

struct wlr_buffer *dtwm_render_task_switcher(DtwmServer *server, int *out_w, int *out_h) {
    int count = 0;
    DtwmView *v;
    wl_list_for_each(v, &server->views, link) {
        if (dtwm_view_visible_on_current_ws(v) && !v->is_swallowed && !v->is_desktop_pin &&
            !v->is_panel && !v->is_subpanel) {
            count++;
        }
    }
    if (count == 0) {
        return nullptr;
    }
    double cx = server->cursor ? server->cursor->x : 0.0;
    double cy = server->cursor ? server->cursor->y : 0.0;
    DtwmMetrics m = dtwm_metrics_for_dpi(dtwm_output_dpi_at(server, cx, cy));
    double s = m.scale;
    int w = (int)lround(340.0 * s);
    int row_h = (int)lround(28.0 * s);
    int hdr_h = (int)lround(26.0 * s);
    int pad = (int)lround(4.0 * s);
    int h = (int)lround(38.0 * s) + count * row_h + (int)lround(10.0 * s);
    *out_w = w;
    *out_h = h;

    cairo_t *cr = nullptr;
    DtwmCairoBuffer *buf = dtwm_cairo_buffer_create(w, h, &cr);
    if (!buf) {
        return nullptr;
    }

    const DtwmColorSet *cs = &server->palette.menu;
    set_rgba(cr, cs->bg);
    cairo_rectangle(cr, 0, 0, w, h);
    cairo_fill(cr);
    draw_bevel(cr, 0, 0, w, h, round(3.0 * s), cs->top_shadow, cs->bottom_shadow);

    set_rgba(cr, server->palette.active.bg);
    cairo_rectangle(cr, pad, pad, w - 2 * pad, hdr_h);
    cairo_fill(cr);
    draw_bevel(cr, pad, pad, w - 2 * pad, hdr_h, (double)m.inner_bevel,
               server->palette.active.top_shadow, server->palette.active.bottom_shadow);
    draw_pango_label_dpi(cr, m.dpi, "Switch Window", pad * 2, pad, w - pad * 4, hdr_h,
                         server->palette.active.fg, true, true);

    int idx = 0;
    double y = round(36.0 * s);
    double rx_pad = round(8.0 * s);
    double lx_pad = round(14.0 * s);
    wl_list_for_each(v, &server->views, link) {
        if (!dtwm_view_visible_on_current_ws(v) || v->is_swallowed || v->is_desktop_pin ||
            v->is_panel || v->is_subpanel) {
            continue;
        }
        bool sel = (idx == (server->switcher_index % count));
        if (sel) {
            set_rgba(cr, server->palette.active.bg);
            cairo_rectangle(cr, rx_pad, y, w - 2.0 * rx_pad, row_h - 2);
            cairo_fill(cr);
            draw_bevel(cr, rx_pad, y, w - 2.0 * rx_pad, row_h - 2, (double)m.outer_bevel,
                       server->palette.active.top_shadow, server->palette.active.bottom_shadow);
            draw_pango_label_dpi(cr, m.dpi, dtwm_view_title(v), lx_pad, y, w - 2.0 * lx_pad, row_h - 2,
                                 server->palette.active.fg, false, true);
        } else {
            draw_pango_label_dpi(cr, m.dpi, dtwm_view_title(v), lx_pad, y, w - 2.0 * lx_pad, row_h - 2,
                                 cs->fg, false, false);
        }
        y += row_h;
        idx++;
    }

    cairo_surface_flush(buf->surface);
    cairo_destroy(cr);
    return &buf->base;
}

static void draw_osd_vector_icon(cairo_t *cr, const char *kind, bool muted, double bx, double by, double bsz) {
    double cx = bx + bsz * 0.5;
    double cy = by + bsz * 0.5;
    cairo_save(cr);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);

    if (kind && strncmp(kind, "bright", 6) == 0) {
        cairo_set_source_rgba(cr, 0.98, 0.80, 0.24, 1.0);
        cairo_arc(cr, cx, cy, 7.0, 0.0, 2.0 * M_PI);
        cairo_fill(cr);
        cairo_set_line_width(cr, 2.2);
        for (int i = 0; i < 8; ++i) {
            double ang = (double)i * (M_PI / 4.0);
            cairo_move_to(cr, cx + cos(ang) * 10.5, cy + sin(ang) * 10.5);
            cairo_line_to(cr, cx + cos(ang) * 15.0, cy + sin(ang) * 15.0);
        }
        cairo_stroke(cr);
    } else if (kind && strncmp(kind, "kbd", 3) == 0) {
        cairo_set_source_rgba(cr, 0.35, 0.85, 0.95, 1.0);
        cairo_set_line_width(cr, 2.0);
        cairo_rectangle(cr, cx - 12.0, cy + 2.0, 24.0, 10.0);
        cairo_stroke(cr);
        for (int i = -1; i <= 1; ++i) {
            cairo_move_to(cr, cx + i * 7.0, cy - 2.0);
            cairo_line_to(cr, cx + i * 9.5, cy - 10.0);
        }
        cairo_stroke(cr);
    } else if (kind && strcmp(kind, "mic") == 0) {
        if (muted) cairo_set_source_rgba(cr, 0.92, 0.34, 0.34, 1.0);
        else cairo_set_source_rgba(cr, 0.22, 0.86, 0.50, 1.0);
        cairo_arc(cr, cx, cy - 5.0, 4.5, M_PI, 0.0);
        cairo_arc(cr, cx, cy + 2.0, 4.5, 0.0, M_PI);
        cairo_close_path(cr);
        cairo_fill(cr);
        cairo_set_line_width(cr, 2.0);
        cairo_arc(cr, cx, cy + 1.5, 8.5, 0.0, M_PI);
        cairo_stroke(cr);
        cairo_move_to(cr, cx, cy + 10.0);
        cairo_line_to(cr, cx, cy + 14.5);
        cairo_move_to(cr, cx - 5.0, cy + 14.5);
        cairo_line_to(cr, cx + 5.0, cy + 14.5);
        cairo_stroke(cr);
        if (muted) {
            cairo_set_line_width(cr, 2.6);
            cairo_move_to(cr, cx - 12.0, cy - 12.0);
            cairo_line_to(cr, cx + 12.0, cy + 12.0);
            cairo_stroke(cr);
        }
    } else if (kind && (strcmp(kind, "media") == 0 || strcmp(kind, "screenshot") == 0 || strcmp(kind, "lock") == 0)) {
        cairo_set_source_rgba(cr, 0.35, 0.85, 0.95, 1.0);
        cairo_move_to(cr, cx - 8.0, cy - 9.0);
        cairo_line_to(cr, cx + 4.0, cy);
        cairo_line_to(cr, cx - 8.0, cy + 9.0);
        cairo_close_path(cr);
        cairo_fill(cr);
        cairo_rectangle(cr, cx + 7.0, cy - 9.0, 3.5, 18.0);
        cairo_fill(cr);
    } else {
        if (muted) cairo_set_source_rgba(cr, 0.92, 0.34, 0.34, 1.0);
        else cairo_set_source_rgba(cr, 0.22, 0.86, 0.50, 1.0);
        cairo_move_to(cr, cx - 13.0, cy - 4.5);
        cairo_line_to(cr, cx - 7.5, cy - 4.5);
        cairo_line_to(cr, cx - 1.0, cy - 11.0);
        cairo_line_to(cr, cx - 1.0, cy + 11.0);
        cairo_line_to(cr, cx - 7.5, cy + 4.5);
        cairo_line_to(cr, cx - 13.0, cy + 4.5);
        cairo_close_path(cr);
        cairo_fill(cr);

        if (muted) {
            cairo_set_line_width(cr, 2.5);
            cairo_move_to(cr, cx + 4.0, cy - 5.5);
            cairo_line_to(cr, cx + 13.0, cy + 5.5);
            cairo_move_to(cr, cx + 13.0, cy - 5.5);
            cairo_line_to(cr, cx + 4.0, cy + 5.5);
            cairo_stroke(cr);
        } else {
            cairo_set_line_width(cr, 2.0);
            cairo_arc(cr, cx + 0.5, cy, 6.5, -0.75, 0.75);
            cairo_stroke(cr);
            cairo_arc(cr, cx + 0.5, cy, 11.5, -0.75, 0.75);
            cairo_stroke(cr);
        }
    }

    cairo_restore(cr);
}

struct wlr_buffer *dtwm_render_osd_gauge(
    const DtwmPalette *pal,
    const char *kind,
    int level,
    bool muted,
    const char *label,
    int dpi,
    int *out_w,
    int *out_h
) {
    DtwmMetrics m = dtwm_metrics_for_dpi(dpi);
    double s = m.scale;
    int w = (int)lround(336.0 * s);
    int h = (int)lround(84.0 * s);
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;

    cairo_t *cr = nullptr;
    DtwmCairoBuffer *buf = dtwm_cairo_buffer_create(w, h, &cr);
    if (!buf) return nullptr;

    cairo_save(cr);
    cairo_scale(cr, s, s);

    const DtwmColorSet *cs = &pal->menu;
    set_rgba(cr, cs->bg);
    cairo_rectangle(cr, 0, 0, 336.0, 84.0);
    cairo_fill(cr);

    draw_bevel(cr, 0, 0, 336.0, 84.0, 3.0, cs->top_shadow, cs->bottom_shadow);
    draw_bevel(cr, 5, 5, 326.0, 74.0, 1.0, cs->bottom_shadow, cs->top_shadow);

    double bx = 14.0, by = 16.0, bsz = 52.0;
    cairo_set_source_rgba(cr, 0.082, 0.106, 0.133, 1.0);
    cairo_rectangle(cr, bx, by, bsz, bsz);
    cairo_fill(cr);
    draw_bevel(cr, bx, by, bsz, bsz, 2.0, cs->bottom_shadow, cs->top_shadow);
    draw_osd_vector_icon(cr, kind, muted, bx, by, bsz);
    cairo_restore(cr);

    draw_pango_label_dpi(cr, m.dpi, (label && label[0]) ? label : "System",
                         round(74.0 * s), round(14.0 * s), round(248.0 * s), round(24.0 * s),
                         cs->fg, false, true);

    cairo_save(cr);
    cairo_scale(cr, s, s);
    double tx = 78.0, ty = 44.0, tw = 242.0, th = 22.0;
    cairo_set_source_rgba(cr, 0.075, 0.098, 0.122, 1.0);
    cairo_rectangle(cr, tx, ty, tw, th);
    cairo_fill(cr);
    draw_bevel(cr, tx, ty, tw, th, 2.0, cs->bottom_shadow, cs->top_shadow);

    int clamped = level < 0 ? 0 : (level > 100 ? 100 : level);
    int lit_segs = muted ? 0 : ((clamped + 5) / 10);
    if (!muted && clamped > 0 && lit_segs == 0) lit_segs = 1;

    double pad = 4.0;
    double gap = 3.0;
    double seg_w = floor((tw - 2.0 * pad - 9.0 * gap) / 10.0);
    double seg_h = th - 2.0 * pad;
    for (int i = 0; i < 10; ++i) {
        double sx = tx + pad + (double)i * (seg_w + gap);
        double sy = ty + pad;
        if (i < lit_segs) {
            if (kind && strncmp(kind, "bright", 6) == 0) {
                cairo_set_source_rgba(cr, 0.96, 0.78, 0.22, 1.0);
            } else {
                cairo_set_source_rgba(cr, 0.16, 0.82, 0.44, 1.0);
            }
        } else if (muted && i < (clamped + 9) / 10) {
            cairo_set_source_rgba(cr, 0.48, 0.20, 0.22, 1.0);
        } else {
            cairo_set_source_rgba(cr, 0.18, 0.22, 0.26, 1.0);
        }
        cairo_rectangle(cr, sx, sy, seg_w, seg_h);
        cairo_fill(cr);
    }
    cairo_restore(cr);

    cairo_surface_flush(buf->surface);
    cairo_destroy(cr);
    return &buf->base;
}
