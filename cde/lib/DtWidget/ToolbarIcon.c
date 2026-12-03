/*
 * ToolbarIcon.c - DPI-aware toolbar icons for DtToolbar and single buttons
 *
 * The scale comes from $CK_TOOLBAR_ICON_SCALE, else XmGetWidgetScale() of
 * the shell, else the display DPI / 96.  Files are found by the search path
 * and size rule of ToolbarModel.c, decoded and scaled pixel-exactly by
 * ToolbarPng.c, composited onto the button's own colours here and cached
 * per process.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

#include <X11/Intrinsic.h>
#include <X11/Xutil.h>
#include <Xm/Xm.h>
#include <Xm/Display.h>
#include <Xm/PushB.h>
#include <Xm/ToggleB.h>
#include <Xm/PushBG.h>
#include <Xm/ToggleBG.h>

#include "ToolbarI.h"

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

/* ------------------------------------------------------------------ */
/* Scale                                                               */
/* ------------------------------------------------------------------ */

static Widget
real_widget(Widget w)
{
    while (w && !XtIsWidget(w))
        w = XtParent(w);
    return w;
}

static Widget
shell_of(Widget w)
{
    while (w && !XtIsShell(w))
        w = XtParent(w);
    return w;
}

double
_DtTbScale(Widget ref)
{
    const char *env = getenv("CK_TOOLBAR_ICON_SCALE");
    if (env && env[0]) {
        char *end;
        double v = strtod(env, &end);
        if (end != env && v >= 0.75 && v <= 4.0)
            return v;
    }
    if (!ref)
        return 1.0;
    Widget shell = shell_of(ref);
    double s = 0.0;
    if (shell && XmGetWidgetScale(shell, &s) && s >= 0.5 && s <= 8.0)
        return s;
    Screen *scr = XtScreen(real_widget(ref));
    if (scr) {
        int wpx = WidthOfScreen(scr), wmm = WidthMMOfScreen(scr);
        if (wpx > 0 && wmm > 10) {
            double dpi = (double)wpx * 25.4 / (double)wmm;
            if (dpi >= 48.0 && dpi <= 600.0)
                return dpi / 96.0;
        }
    }
    return 1.0;
}

int
DtToolbarIconPixels(Widget ref, int points)
{
    if (points <= 0)
        points = DtTOOLBAR_DEFAULT_ICON_POINTS;
    int px = (int)lround(points * _DtTbScale(ref));
    return px < 1 ? 1 : px;
}

int
_DtTbIsRtl(Widget ref)
{
    Widget w = ref;
    XmDirection dir = XmLEFT_TO_RIGHT;
    if (!w)
        return 0;
    if (XmIsPrimitive(w) || XmIsManager(w) || XmIsGadget(w))
        XtVaGetValues(w, XmNlayoutDirection, &dir, NULL);
    return XmDirectionMatch(dir, XmRIGHT_TO_LEFT) ? 1 : 0;
}

Boolean
DtToolbarFindIconFile(Widget ref, const char *name, int pixels,
                      char *path_return, size_t path_len,
                      int *file_pixels_return)
{
    char *roots[_DTTB_MAX_ROOTS];
    int n = _DtTbIconRoots(roots);
    int file_px = 0, factor = 0, pad = 0;
    char path[PATH_MAX];
    int found = _DtTbFindIcon(roots, n, name, pixels, _DtTbIsRtl(ref), path,
                              sizeof(path), &file_px, &factor, &pad);
    _DtTbFreeRoots(roots, n);
    if (!found)
        return False;
    if (path_return && path_len)
        snprintf(path_return, path_len, "%s", path);
    if (file_pixels_return)
        *file_pixels_return = file_px;
    return True;
}

/* ------------------------------------------------------------------ */
/* Colours                                                             */
/* ------------------------------------------------------------------ */

static int
mask_shift(unsigned long m)
{
    int s = 0;
    if (!m)
        return 0;
    while (!(m & 1)) {
        m >>= 1;
        s++;
    }
    return s;
}

static int
mask_bits(unsigned long m)
{
    int b = 0;
    while (m) {
        b += (int)(m & 1);
        m >>= 1;
    }
    return b;
}

static Colormap
colormap_of(Widget ref)
{
    Widget w = real_widget(ref);
    Colormap cmap = 0;
    if (w)
        XtVaGetValues(w, XmNcolormap, &cmap, NULL);
    if (!cmap)
        cmap = DefaultColormapOfScreen(XtScreen(w));
    return cmap;
}

static Visual *
visual_of(Widget ref)
{
    return DefaultVisualOfScreen(XtScreen(real_widget(ref)));
}

unsigned long
_DtTbPixelRgb(Widget ref, Pixel p)
{
    Visual *v = visual_of(ref);
    if (v->class == TrueColor || v->class == DirectColor) {
        unsigned long rgb = 0;
        unsigned long masks[3] = { v->red_mask, v->green_mask, v->blue_mask };
        for (int i = 0; i < 3; i++) {
            int bits = mask_bits(masks[i]);
            unsigned long c = (p & masks[i]) >> mask_shift(masks[i]);
            unsigned long c8 = bits >= 8 ? c >> (bits - 8)
                : (bits > 0 ? (c * 255) / ((1UL << bits) - 1) : 0);
            rgb = (rgb << 8) | (c8 & 0xff);
        }
        return rgb;
    }
    XColor xc;
    xc.pixel = p;
    XQueryColor(XtDisplay(real_widget(ref)), colormap_of(ref), &xc);
    return ((unsigned long)(xc.red >> 8) << 16) | ((xc.green >> 8) << 8)
        | (xc.blue >> 8);
}

typedef struct {
    Display      *dpy;
    Colormap      cmap;
    unsigned long rgb;
    Pixel         pixel;
} ColorCacheEntry;

static ColorCacheEntry color_cache[256];
static int color_cache_n;

static Pixel
rgb_to_pixel(Widget ref, unsigned long rgb)
{
    Visual *v = visual_of(ref);
    if (v->class == TrueColor || v->class == DirectColor) {
        Pixel p = 0;
        unsigned long masks[3] = { v->red_mask, v->green_mask, v->blue_mask };
        for (int i = 0; i < 3; i++) {
            unsigned long c8 = (rgb >> (16 - 8 * i)) & 0xff;
            int bits = mask_bits(masks[i]);
            unsigned long c = bits >= 8 ? c8 << (bits - 8)
                : (c8 * ((1UL << bits) - 1) + 127) / 255;
            p |= (c << mask_shift(masks[i])) & masks[i];
        }
        return p;
    }
    Display *dpy = XtDisplay(real_widget(ref));
    Colormap cmap = colormap_of(ref);
    for (int i = 0; i < color_cache_n; i++)
        if (color_cache[i].dpy == dpy && color_cache[i].cmap == cmap
            && color_cache[i].rgb == rgb)
            return color_cache[i].pixel;
    XColor xc;
    xc.red = (unsigned short)(((rgb >> 16) & 0xff) * 257);
    xc.green = (unsigned short)(((rgb >> 8) & 0xff) * 257);
    xc.blue = (unsigned short)((rgb & 0xff) * 257);
    xc.flags = DoRed | DoGreen | DoBlue;
    if (!XAllocColor(dpy, cmap, &xc))
        xc.pixel = ((rgb >> 16) & 0xff) + ((rgb >> 8) & 0xff) + (rgb & 0xff) > 384
            ? WhitePixelOfScreen(XtScreen(real_widget(ref)))
            : BlackPixelOfScreen(XtScreen(real_widget(ref)));
    if (color_cache_n < (int)(sizeof(color_cache) / sizeof(color_cache[0]))) {
        color_cache[color_cache_n].dpy = dpy;
        color_cache[color_cache_n].cmap = cmap;
        color_cache[color_cache_n].rgb = rgb;
        color_cache[color_cache_n].pixel = xc.pixel;
        color_cache_n++;
    }
    return xc.pixel;
}

Pixel
_DtTbBlendPixel(Widget ref, Pixel a, Pixel b, int percent_a)
{
    unsigned long ra = _DtTbPixelRgb(ref, a), rb = _DtTbPixelRgb(ref, b);
    unsigned long out = 0;
    for (int sh = 16; sh >= 0; sh -= 8) {
        long ca = (long)((ra >> sh) & 0xff), cb = (long)((rb >> sh) & 0xff);
        long c = (ca * percent_a + cb * (100 - percent_a) + 50) / 100;
        out |= (unsigned long)(c & 0xff) << sh;
    }
    return rgb_to_pixel(ref, out);
}

/* ------------------------------------------------------------------ */
/* Icon cache                                                          */
/* ------------------------------------------------------------------ */

typedef struct IconCacheEntry {
    Display               *dpy;
    char                  *name;
    int                    px;
    Pixel                  bg;
    int                    state;
    int                    rtl;
    Pixmap                 pixmap;     /* XmUNSPECIFIED_PIXMAP: not found */
    struct IconCacheEntry *next;
} IconCacheEntry;

static IconCacheEntry *icon_cache;

typedef struct HookedDisplay {
    Display              *dpy;
    struct HookedDisplay *next;
} HookedDisplay;

static HookedDisplay *hooked;

static void
display_closed(Widget w, XtPointer client, XtPointer call)
{
    Display *dpy = (Display *)client;
    IconCacheEntry **pp = &icon_cache;
    (void)w;
    (void)call;
    while (*pp) {
        IconCacheEntry *e = *pp;
        if (e->dpy == dpy) {
            /* The server frees the pixmaps with the connection. */
            *pp = e->next;
            free(e->name);
            free(e);
        } else {
            pp = &e->next;
        }
    }
    for (HookedDisplay **hp = &hooked; *hp; hp = &(*hp)->next) {
        if ((*hp)->dpy == dpy) {
            HookedDisplay *h = *hp;
            *hp = h->next;
            free(h);
            break;
        }
    }
    for (int i = 0; i < color_cache_n; i++) {
        if (color_cache[i].dpy == dpy) {
            color_cache[i] = color_cache[--color_cache_n];
            i--;
        }
    }
}

static void
hook_display(Display *dpy)
{
    for (HookedDisplay *h = hooked; h; h = h->next)
        if (h->dpy == dpy)
            return;
    Widget xmdpy = XmGetXmDisplay(dpy);
    if (!xmdpy)
        return;
    HookedDisplay *h = calloc(1, sizeof(*h));
    if (!h)
        return;
    h->dpy = dpy;
    h->next = hooked;
    hooked = h;
    XtAddCallback(xmdpy, XmNdestroyCallback, display_closed, (XtPointer)dpy);
}

static Pixmap
make_pixmap(Widget ref, const _DtTbImage *img, Pixel bg, int insensitive)
{
    Widget w = real_widget(ref);
    Display *dpy = XtDisplay(w);
    Screen *scr = XtScreen(w);
    int depth = DefaultDepthOfScreen(scr);
    int px = img->w;
    unsigned char *rgb = malloc((size_t)px * px * 3);
    if (!rgb)
        return XmUNSPECIFIED_PIXMAP;
    unsigned long bg_rgb = _DtTbPixelRgb(ref, bg);
    _DtTbImageComposite(img, bg_rgb, insensitive, rgb);

    XImage *xi = XCreateImage(dpy, DefaultVisualOfScreen(scr), (unsigned)depth,
                              ZPixmap, 0, NULL, (unsigned)px, (unsigned)px, 32, 0);
    if (!xi) {
        free(rgb);
        return XmUNSPECIFIED_PIXMAP;
    }
    xi->data = malloc((size_t)xi->bytes_per_line * px);
    if (!xi->data) {
        XDestroyImage(xi);
        free(rgb);
        return XmUNSPECIFIED_PIXMAP;
    }
    unsigned long last_rgb = ~0UL;
    Pixel last_pixel = bg;
    for (int y = 0; y < px; y++) {
        for (int x = 0; x < px; x++) {
            const unsigned char *c = rgb + ((size_t)y * px + x) * 3;
            unsigned long v = ((unsigned long)c[0] << 16) | ((unsigned long)c[1] << 8) | c[2];
            if (v != last_rgb) {
                last_pixel = v == bg_rgb ? bg : rgb_to_pixel(ref, v);
                last_rgb = v;
            }
            XPutPixel(xi, x, y, last_pixel);
        }
    }
    free(rgb);
    Pixmap pm = XCreatePixmap(dpy, RootWindowOfScreen(scr), (unsigned)px,
                              (unsigned)px, (unsigned)depth);
    GC gc = XCreateGC(dpy, pm, 0, NULL);
    XPutImage(dpy, pm, gc, xi, 0, 0, 0, 0, (unsigned)px, (unsigned)px);
    XFreeGC(dpy, gc);
    XDestroyImage(xi);
    return pm;
}

Pixmap
DtToolbarGetIcon(Widget ref, const char *name, int pixels, Pixel background,
                 int state)
{
    if (!ref || !name || !name[0] || pixels <= 0 || pixels > 1024)
        return XmUNSPECIFIED_PIXMAP;
    Display *dpy = XtDisplay(real_widget(ref));
    int rtl = _DtTbIsRtl(ref);
    if (state != DtTOOLBAR_ICON_INSENSITIVE)
        state = DtTOOLBAR_ICON_NORMAL; /* armed differs only by background */

    for (IconCacheEntry *e = icon_cache; e; e = e->next)
        if (e->dpy == dpy && e->px == pixels && e->bg == background
            && e->state == state && e->rtl == rtl && strcmp(e->name, name) == 0)
            return e->pixmap;

    char *roots[_DTTB_MAX_ROOTS];
    int n = _DtTbIconRoots(roots);
    char path[PATH_MAX];
    int file_px = 0, factor = 0, pad = 0;
    Pixmap pm = XmUNSPECIFIED_PIXMAP;
    if (_DtTbFindIcon(roots, n, name, pixels, rtl, path, sizeof(path), &file_px,
                      &factor, &pad)) {
        _DtTbImage img, fit;
        if (_DtTbPngLoadFile(path, &img) == 0) {
            /* A file whose pixels differ from its directory is still
             * scaled by an integer factor relative to its real size. */
            if (factor >= 1 && img.w != file_px) {
                int f = img.w > 0 ? pixels / img.w : 0;
                factor = f >= 1 ? f : 0;
                pad = f >= 1 ? (pixels - img.w * f) / 2 : 0;
            }
            if (_DtTbImageFit(&img, pixels, factor, pad, &fit) == 0) {
                pm = make_pixmap(ref, &fit, background,
                                 state == DtTOOLBAR_ICON_INSENSITIVE);
                _DtTbImageFree(&fit);
            }
            _DtTbImageFree(&img);
        } else if (getenv("CK_TOOLBAR_DEBUG")) {
            fprintf(stderr, "Dt toolbar icon %s: cannot decode %s\n", name, path);
        }
    } else if (getenv("CK_TOOLBAR_DEBUG")) {
        int warned = 0;
        for (IconCacheEntry *e = icon_cache; e; e = e->next)
            warned |= strcmp(e->name, name) == 0;
        if (!warned)
            fprintf(stderr, "Dt toolbar icon %s not found\n", name);
    }
    _DtTbFreeRoots(roots, n);

    IconCacheEntry *e = calloc(1, sizeof(*e));
    if (e) {
        e->dpy = dpy;
        e->name = strdup(name);
        e->px = pixels;
        e->bg = background;
        e->state = state;
        e->rtl = rtl;
        e->pixmap = pm;
        if (e->name) {
            e->next = icon_cache;
            icon_cache = e;
            hook_display(dpy);
        } else {
            free(e);
        }
    }
    return pm;
}

Boolean
DtToolbarApplyIcon(Widget button, const char *name, int points,
                   const char *fallback_text, const char *tooltip)
{
    Boolean ok = False;
    if (!button)
        return False;
    int px = DtToolbarIconPixels(button, points);
    Pixel bg = 0, arm = 0, sel = 0;
    Boolean is_toggle = XmIsToggleButton(button) || XmIsToggleButtonGadget(button);
    Boolean is_push = XmIsPushButton(button) || XmIsPushButtonGadget(button);

    XtVaGetValues(button, XmNbackground, &bg, NULL);
    if (is_push)
        XtVaGetValues(button, XmNarmColor, &arm, NULL);
    if (is_toggle)
        XtVaGetValues(button, XmNselectColor, &sel, NULL);

    Pixmap normal = name ? DtToolbarGetIcon(button, name, px, bg, DtTOOLBAR_ICON_NORMAL)
                         : XmUNSPECIFIED_PIXMAP;
    if (normal != XmUNSPECIFIED_PIXMAP) {
        Pixmap insens = DtToolbarGetIcon(button, name, px, bg, DtTOOLBAR_ICON_INSENSITIVE);
        XtVaSetValues(button, XmNlabelType, XmPIXMAP, XmNlabelPixmap, normal,
                      XmNlabelInsensitivePixmap, insens, NULL);
        if (is_push)
            XtVaSetValues(button, XmNarmPixmap,
                          DtToolbarGetIcon(button, name, px, arm, DtTOOLBAR_ICON_ARMED),
                          NULL);
        if (is_toggle)
            XtVaSetValues(button, XmNselectPixmap,
                          DtToolbarGetIcon(button, name, px, sel, DtTOOLBAR_ICON_ARMED),
                          XmNselectInsensitivePixmap, insens, NULL);
        ok = True;
    } else if (fallback_text) {
        XmString s = XmStringCreateLocalized((String)fallback_text);
        XtVaSetValues(button, XmNlabelType, XmSTRING, XmNlabelString, s, NULL);
        XmStringFree(s);
    }
    if (tooltip && tooltip[0] && XtIsWidget(button)) {
        XmString tip = XmStringCreateLocalized((String)tooltip);
        XtVaSetValues(button, XmNtoolTipString, tip, NULL);
        XmStringFree(tip);
    }
    return ok;
}
