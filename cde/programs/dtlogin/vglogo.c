/*
 * CDE - Common Desktop Environment
 *
 * Copyright (c) 1993-2012, The Open Group. All rights reserved.
 *
 * These libraries and programs are free software; you can
 * redistribute them and/or modify them under the terms of the GNU
 * Lesser General Public License as published by the Free Software
 * Foundation; either version 2 of the License, or (at your option)
 * any later version.
 *
 * These libraries and programs are distributed in the hope that
 * they will be useful, but WITHOUT ANY WARRANTY; without even the
 * implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR
 * PURPOSE. See the GNU Lesser General Public License for more
 * details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with these libraries and programs; if not, write
 * to the Free Software Foundation, Inc., 51 Franklin Street, Fifth
 * Floor, Boston, MA 02110-1301 USA
 */
/* $XConsortium: vglogo.c /main/4 1995/10/27 16:17:33 rswiston $ */
/*                                                                      *
 * (c) Copyright 1993, 1994 Hewlett-Packard Company                     *
 * (c) Copyright 1993, 1994 International Business Machines Corp.       *
 * (c) Copyright 1993, 1994 Sun Microsystems, Inc.                      *
 * (c) Copyright 1993, 1994 Novell, Inc.                                *
 */
/************************************<+>*************************************
 ****************************************************************************
 **
 **   File:        vglogo.c
 **
 **   Project:     HP Visual User Environment (DT)
 **
 **   Description: Routines to create and update the Corporate / CDE logo
 **
 **
 **
 **   (c) Copyright 1987, 1988, 1989 by Hewlett-Packard Company
 **
 **
 **
 ****************************************************************************
 ************************************<+>*************************************/


/***************************************************************************
 *
 *  Includes
 *
 ***************************************************************************/

#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#ifndef VGLOGO_UNIT_TEST
#include <X11/Intrinsic.h>
#include <X11/StringDefs.h>
#include <Xm/Xm.h>
#include <Xm/Display.h>
#include <Xm/DrawingA.h>
#include <Xm/Frame.h>
#include <Xm/Label.h>
#include <Dt/IconFile.h>
#include <Dt/Icon.h>

#include "vg.h"
#include "vglogo.h"	/* pixmap and bitmap for default Login logo   */
#include "vgmsg.h"
#else
#ifndef StaticGray
#define StaticGray  0
#define GrayScale   1
#define StaticColor 2
#define PseudoColor 3
#define TrueColor   4
#define DirectColor 5
#endif
#endif

#define VG_LOGO_BASE_SIZE      239U
#define VG_LOGO_MIN_TARGET     64U
#define VG_LOGO_MAX_TARGET     2048U
#define VG_LOGO_MAX_CANDIDATES 12U


/***************************************************************************
 *
 *  Display capability classification and variant selection helpers
 *
 ***************************************************************************/

typedef enum {
    VG_LOGO_TIER_TRUECOLOR = 0,
    VG_LOGO_TIER_COLOR_8BIT,
    VG_LOGO_TIER_COLOR_4BIT,
    VG_LOGO_TIER_GRAYSCALE,
    VG_LOGO_TIER_MONO
} VgLogoColorTier;

static bool
vg_logo_ends_with_ci(const char *str, const char *suffix)
{
    size_t str_len;
    size_t suf_len;
    size_t i;

    if (str == nullptr || suffix == nullptr)
        return false;

    str_len = strlen(str);
    suf_len = strlen(suffix);
    if (suf_len > str_len)
        return false;

    for (i = 0; i < suf_len; i++) {
        unsigned char a = (unsigned char)str[str_len - suf_len + i];
        unsigned char b = (unsigned char)suffix[i];
        if (tolower(a) != tolower(b))
            return false;
    }
    return true;
}

static bool
vg_logo_is_png_path(const char *path)
{
    return vg_logo_ends_with_ci(path, ".png");
}

static VgLogoColorTier
vg_logo_classify_display(int depth, int visual_class, int cells,
                         unsigned long red_mask, unsigned long green_mask,
                         unsigned long blue_mask)
{
    if (depth <= 1 || cells <= 2)
        return VG_LOGO_TIER_MONO;

    if (visual_class == GrayScale || visual_class == StaticGray) {
        if (depth >= 4 && cells >= 4)
            return VG_LOGO_TIER_GRAYSCALE;
        return VG_LOGO_TIER_MONO;
    }

    if ((visual_class == TrueColor || visual_class == DirectColor) &&
        (depth == 16 || depth == 24 || depth == 32) &&
        red_mask != 0UL && green_mask != 0UL && blue_mask != 0UL) {
        return VG_LOGO_TIER_TRUECOLOR;
    }

    if (depth <= 4 || cells <= 16)
        return VG_LOGO_TIER_COLOR_4BIT;

    return VG_LOGO_TIER_COLOR_8BIT;
}

static void
vg_logo_append_candidate(char candidates[][PATH_MAX], size_t *count,
                         size_t max_candidates, const char *value)
{
    size_t i;
    size_t len;

    if (candidates == nullptr || count == nullptr || value == nullptr || value[0] == '\0')
        return;
    if (*count >= max_candidates)
        return;

    len = strlen(value);
    if (len >= PATH_MAX)
        return;

    for (i = 0; i < *count; i++) {
        if (strcmp(candidates[i], value) == 0)
            return;
    }

    memcpy(candidates[*count], value, len + 1);
    (*count)++;
}

static void
vg_logo_append_stem_suffix(char candidates[][PATH_MAX], size_t *count,
                           size_t max_candidates, const char *stem,
                           const char *suffix)
{
    char buf[PATH_MAX];
    int written;

    if (stem == nullptr || stem[0] == '\0' || suffix == nullptr)
        return;

    written = snprintf(buf, sizeof(buf), "%s%s", stem, suffix);
    if (written <= 0 || (size_t)written >= sizeof(buf))
        return;

    vg_logo_append_candidate(candidates, count, max_candidates, buf);
}

static size_t
vg_logo_build_candidates(const char *logo_file, VgLogoColorTier tier,
                         char candidates[][PATH_MAX], size_t max_candidates)
{
    char trimmed[PATH_MAX];
    char stem[PATH_MAX];
    const char *start;
    const char *end;
    size_t len;
    size_t count = 0;
    bool explicit_png = false;
    bool explicit_xpm = false;
    bool explicit_xbm = false;

    if (logo_file == nullptr || candidates == nullptr || max_candidates == 0)
        return 0;

    start = logo_file;
    while (*start != '\0' && isspace((unsigned char)*start))
        start++;

    end = start + strlen(start);
    while (end > start && isspace((unsigned char)end[-1]))
        end--;

    len = (size_t)(end - start);
    if (len == 0 || len >= sizeof(trimmed))
        return 0;

    memcpy(trimmed, start, len);
    trimmed[len] = '\0';

    memcpy(stem, trimmed, len + 1);
    if (vg_logo_ends_with_ci(trimmed, ".png")) {
        explicit_png = true;
        stem[len - 4] = '\0';
    } else if (vg_logo_ends_with_ci(trimmed, ".xpm")) {
        explicit_xpm = true;
        stem[len - 4] = '\0';
    } else if (vg_logo_ends_with_ci(trimmed, ".pm")) {
        explicit_xpm = true;
        stem[len - 3] = '\0';
    } else if (vg_logo_ends_with_ci(trimmed, ".xbm")) {
        explicit_xbm = true;
        stem[len - 4] = '\0';
    } else if (vg_logo_ends_with_ci(trimmed, ".bm")) {
        explicit_xbm = true;
        stem[len - 3] = '\0';
    }

    if (explicit_png && tier == VG_LOGO_TIER_TRUECOLOR)
        vg_logo_append_candidate(candidates, &count, max_candidates, trimmed);
    else if (explicit_xpm && tier != VG_LOGO_TIER_MONO)
        vg_logo_append_candidate(candidates, &count, max_candidates, trimmed);
    else if (explicit_xbm)
        vg_logo_append_candidate(candidates, &count, max_candidates, trimmed);

    switch (tier) {
    case VG_LOGO_TIER_TRUECOLOR:
        vg_logo_append_stem_suffix(candidates, &count, max_candidates, stem, ".png");
        vg_logo_append_stem_suffix(candidates, &count, max_candidates, stem, ".pm");
        vg_logo_append_candidate(candidates, &count, max_candidates, stem);
        vg_logo_append_stem_suffix(candidates, &count, max_candidates, stem, ".16.pm");
        vg_logo_append_stem_suffix(candidates, &count, max_candidates, stem, ".gray.pm");
        vg_logo_append_stem_suffix(candidates, &count, max_candidates, stem, ".bm");
        break;

    case VG_LOGO_TIER_COLOR_8BIT:
        vg_logo_append_stem_suffix(candidates, &count, max_candidates, stem, ".pm");
        vg_logo_append_stem_suffix(candidates, &count, max_candidates, stem, ".16.pm");
        vg_logo_append_candidate(candidates, &count, max_candidates, stem);
        vg_logo_append_stem_suffix(candidates, &count, max_candidates, stem, ".gray.pm");
        vg_logo_append_stem_suffix(candidates, &count, max_candidates, stem, ".bm");
        break;

    case VG_LOGO_TIER_COLOR_4BIT:
        vg_logo_append_stem_suffix(candidates, &count, max_candidates, stem, ".16.pm");
        vg_logo_append_stem_suffix(candidates, &count, max_candidates, stem, ".pm");
        vg_logo_append_stem_suffix(candidates, &count, max_candidates, stem, ".gray.pm");
        vg_logo_append_stem_suffix(candidates, &count, max_candidates, stem, ".bm");
        vg_logo_append_candidate(candidates, &count, max_candidates, stem);
        break;

    case VG_LOGO_TIER_GRAYSCALE:
        vg_logo_append_stem_suffix(candidates, &count, max_candidates, stem, ".gray.pm");
        vg_logo_append_stem_suffix(candidates, &count, max_candidates, stem, ".16.pm");
        vg_logo_append_stem_suffix(candidates, &count, max_candidates, stem, ".bm");
        vg_logo_append_stem_suffix(candidates, &count, max_candidates, stem, ".pm");
        vg_logo_append_candidate(candidates, &count, max_candidates, stem);
        break;

    case VG_LOGO_TIER_MONO:
        vg_logo_append_stem_suffix(candidates, &count, max_candidates, stem, ".bm");
        vg_logo_append_candidate(candidates, &count, max_candidates, stem);
        break;
    }

    return count;
}

static unsigned int
vg_logo_compute_box_limit(double dpi_scale,
                          unsigned int screen_w, unsigned int screen_h)
{
    double scale = dpi_scale;
    unsigned int target_box;

    if (!isfinite(scale) || scale < 0.25)
        scale = 1.0;
    else if (scale > 8.0)
        scale = 8.0;

    target_box = (unsigned int)lround((double)VG_LOGO_BASE_SIZE * scale);
    if (target_box < VG_LOGO_MIN_TARGET)
        target_box = VG_LOGO_MIN_TARGET;
    if (target_box > VG_LOGO_MAX_TARGET)
        target_box = VG_LOGO_MAX_TARGET;

    /* Never let the logo box exceed the classic proportion of a small or
     * tightly zoomed screen so the login dialog keeps its aspect ratio. */
    if (screen_w > 0U) {
        unsigned int max_w = (screen_w * 31U) / 100U;
        if (max_w < VG_LOGO_MIN_TARGET)
            max_w = (screen_w > 16U) ? screen_w / 3U : VG_LOGO_MIN_TARGET;
        if (target_box > max_w)
            target_box = max_w;
    }

    if (screen_h > 0U) {
        unsigned int max_h = (screen_h * 72U) / 100U;
        if (max_h < VG_LOGO_MIN_TARGET)
            max_h = (screen_h > 16U) ? (screen_h * 2U) / 3U : VG_LOGO_MIN_TARGET;
        if (target_box > max_h)
            target_box = max_h;
    }

    if (target_box < 1U)
        target_box = 1U;
    return target_box;
}

static bool
vg_logo_compute_target_size_bounded(unsigned int src_w, unsigned int src_h,
                                    double dpi_scale,
                                    unsigned int screen_w, unsigned int screen_h,
                                    unsigned int *dst_w_out,
                                    unsigned int *dst_h_out)
{
    unsigned int target_box;
    unsigned int dst_w;
    unsigned int dst_h;

    if (src_w == 0 || src_h == 0 || dst_w_out == nullptr || dst_h_out == nullptr)
        return false;

    target_box = vg_logo_compute_box_limit(dpi_scale, screen_w, screen_h);

    if (src_w <= target_box && src_h <= target_box) {
        *dst_w_out = src_w;
        *dst_h_out = src_h;
        return false;
    }

    if (src_w >= src_h) {
        dst_w = target_box;
        dst_h = (unsigned int)lround((double)target_box * (double)src_h / (double)src_w);
    } else {
        dst_h = target_box;
        dst_w = (unsigned int)lround((double)target_box * (double)src_w / (double)src_h);
    }

    if (dst_w == 0)
        dst_w = 1;
    if (dst_h == 0)
        dst_h = 1;

    *dst_w_out = dst_w;
    *dst_h_out = dst_h;
    return true;
}

static bool
vg_logo_compute_target_size(unsigned int src_w, unsigned int src_h,
                            double dpi_scale,
                            unsigned int *dst_w_out, unsigned int *dst_h_out)
{
    return vg_logo_compute_target_size_bounded(src_w, src_h, dpi_scale,
                                               0U, 0U, dst_w_out, dst_h_out);
}

static void
vg_logo_mask_info(unsigned long mask, unsigned int *shift_out,
                  unsigned long *max_out)
{
    unsigned int shift = 0;

    if (mask == 0UL) {
        *shift_out = 0;
        *max_out = 0UL;
        return;
    }

    while ((mask & 1UL) == 0UL) {
        mask >>= 1;
        shift++;
    }

    *shift_out = shift;
    *max_out = mask;
}

static bool
vg_logo_expand_pattern(const char *pattern, const char *candidate,
                       const char *locale, char *out_buf, size_t out_size)
{
    const char *p = pattern;
    size_t out_len = 0;
    const char *loc = (locale != nullptr && locale[0] != '\0') ? locale : "C";

    if (pattern == nullptr || candidate == nullptr || out_buf == nullptr || out_size == 0)
        return false;

    while (*p != '\0') {
        if (p[0] == '%' && p[1] != '\0') {
            const char *rep = nullptr;
            if (p[1] == 'B' || p[1] == 'P')
                rep = candidate;
            else if (p[1] == 'L')
                rep = loc;
            else if (p[1] == 'M' || p[1] == 'H')
                rep = "";
            else if (p[1] == '%')
                rep = "%";

            if (rep != nullptr) {
                size_t rlen = strlen(rep);
                if (out_len + rlen >= out_size)
                    return false;
                memcpy(out_buf + out_len, rep, rlen);
                out_len += rlen;
                p += 2;
                continue;
            }
        }

        if (out_len + 1 >= out_size)
            return false;
        out_buf[out_len++] = *p++;
    }

    out_buf[out_len] = '\0';
    return out_len > 0;
}

static bool
vg_logo_probe_search_path(const char *candidate, const char *search_path,
                          const char *locale, VgLogoColorTier tier,
                          char *out_buf, size_t out_size)
{
    const char *cursor;
    const char *loc = (locale != nullptr && locale[0] != '\0') ? locale : "C";

    if (candidate == nullptr || candidate[0] == '\0' ||
        search_path == nullptr || search_path[0] == '\0' ||
        out_buf == nullptr || out_size == 0)
        return false;

    cursor = search_path;
    while (*cursor != '\0') {
        const char *colon = strchr(cursor, ':');
        size_t entry_len = colon ? (size_t)(colon - cursor) : strlen(cursor);

        if (entry_len > 0 && entry_len < PATH_MAX) {
            char entry[PATH_MAX];
            char expanded[PATH_MAX];
            const char *slash;

            memcpy(entry, cursor, entry_len);
            entry[entry_len] = '\0';

            /* First try direct expansion of the entry. */
            if (vg_logo_expand_pattern(entry, candidate, loc,
                                       expanded, sizeof(expanded)) &&
                (tier == VG_LOGO_TIER_TRUECOLOR || !vg_logo_is_png_path(expanded)) &&
                access(expanded, R_OK) == 0) {
                size_t elen = strlen(expanded);
                if (elen < out_size) {
                    memcpy(out_buf, expanded, elen + 1);
                    return true;
                }
            }

            /* Also probe `<dir>/<candidate>` so legacy pmSearchPath configs
             * containing only `%B%M.pm` still find sibling `.png`/`.16.pm` files. */
            slash = strrchr(entry, '/');
            if (slash != nullptr) {
                char dir_pat[PATH_MAX];
                char dir_exp[PATH_MAX];
                size_t dir_len = (size_t)(slash - entry);

                if (dir_len > 0 && dir_len < sizeof(dir_pat)) {
                    memcpy(dir_pat, entry, dir_len);
                    dir_pat[dir_len] = '\0';
                    if (vg_logo_expand_pattern(dir_pat, "", loc,
                                               dir_exp, sizeof(dir_exp))) {
                        int written = snprintf(expanded, sizeof(expanded),
                                               "%s/%s", dir_exp, candidate);
                        if (written > 0 && (size_t)written < sizeof(expanded) &&
                            (tier == VG_LOGO_TIER_TRUECOLOR ||
                             !vg_logo_is_png_path(expanded)) &&
                            access(expanded, R_OK) == 0) {
                            size_t elen = (size_t)written;
                            if (elen < out_size) {
                                memcpy(out_buf, expanded, elen + 1);
                                return true;
                            }
                        }
                    }
                }
            }
        }

        if (colon == nullptr)
            break;
        cursor = colon + 1;
    }

    return false;
}

typedef unsigned long (*VgLogoGetPixelFn)(void *ctx, unsigned int x, unsigned int y);
typedef void (*VgLogoPutPixelFn)(void *ctx, unsigned int x, unsigned int y, unsigned long pixel);

static bool
vg_logo_downsample_truecolor_generic(void *src_ctx,
                                     unsigned int src_w, unsigned int src_h,
                                     VgLogoGetPixelFn get_pixel,
                                     void *dst_ctx,
                                     unsigned int dst_w, unsigned int dst_h,
                                     VgLogoPutPixelFn put_pixel,
                                     int depth,
                                     unsigned long red_mask,
                                     unsigned long green_mask,
                                     unsigned long blue_mask)
{
    unsigned int r_shift, g_shift, b_shift;
    unsigned long r_max, g_max, b_max;
    unsigned long alpha_bits = 0UL;
    unsigned int dy, dx;

    if (src_ctx == nullptr || dst_ctx == nullptr ||
        get_pixel == nullptr || put_pixel == nullptr ||
        src_w == 0 || src_h == 0 || dst_w == 0 || dst_h == 0)
        return false;

    vg_logo_mask_info(red_mask, &r_shift, &r_max);
    vg_logo_mask_info(green_mask, &g_shift, &g_max);
    vg_logo_mask_info(blue_mask, &b_shift, &b_max);
    if (r_max == 0UL || g_max == 0UL || b_max == 0UL)
        return false;

    if (depth == 32) {
        unsigned long rgb_masks = red_mask | green_mask | blue_mask;
        alpha_bits = (~rgb_masks) & 0xFFFFFFFFUL;
    }

    for (dy = 0; dy < dst_h; dy++) {
        double sy0 = ((double)dy * (double)src_h) / (double)dst_h;
        double sy1 = ((double)(dy + 1U) * (double)src_h) / (double)dst_h;
        unsigned int iy0 = (unsigned int)floor(sy0);
        unsigned int iy1 = (unsigned int)ceil(sy1);
        if (iy1 > src_h)
            iy1 = src_h;

        for (dx = 0; dx < dst_w; dx++) {
            double sx0 = ((double)dx * (double)src_w) / (double)dst_w;
            double sx1 = ((double)(dx + 1U) * (double)src_w) / (double)dst_w;
            unsigned int ix0 = (unsigned int)floor(sx0);
            unsigned int ix1 = (unsigned int)ceil(sx1);
            double r_sum = 0.0;
            double g_sum = 0.0;
            double b_sum = 0.0;
            double w_sum = 0.0;
            unsigned int iy, ix;
            unsigned long r_val, g_val, b_val, out_px;

            if (ix1 > src_w)
                ix1 = src_w;

            for (iy = iy0; iy < iy1; iy++) {
                double wy = fmin((double)(iy + 1U), sy1) - fmax((double)iy, sy0);
                if (wy <= 0.0)
                    continue;
                for (ix = ix0; ix < ix1; ix++) {
                    double wx = fmin((double)(ix + 1U), sx1) - fmax((double)ix, sx0);
                    double w;
                    unsigned long px;
                    if (wx <= 0.0)
                        continue;
                    w = wx * wy;
                    px = get_pixel(src_ctx, ix, iy);
                    r_sum += (double)((px & red_mask) >> r_shift) * w;
                    g_sum += (double)((px & green_mask) >> g_shift) * w;
                    b_sum += (double)((px & blue_mask) >> b_shift) * w;
                    w_sum += w;
                }
            }

            if (w_sum <= 0.0)
                w_sum = 1.0;

            long r_rnd = lround(r_sum / w_sum);
            long g_rnd = lround(g_sum / w_sum);
            long b_rnd = lround(b_sum / w_sum);

            if (r_rnd < 0)
                r_rnd = 0;
            else if ((unsigned long)r_rnd > r_max)
                r_rnd = (long)r_max;

            if (g_rnd < 0)
                g_rnd = 0;
            else if ((unsigned long)g_rnd > g_max)
                g_rnd = (long)g_max;

            if (b_rnd < 0)
                b_rnd = 0;
            else if ((unsigned long)b_rnd > b_max)
                b_rnd = (long)b_max;

            r_val = (unsigned long)r_rnd;
            g_val = (unsigned long)g_rnd;
            b_val = (unsigned long)b_rnd;

            out_px = ((r_val << r_shift) & red_mask) |
                     ((g_val << g_shift) & green_mask) |
                     ((b_val << b_shift) & blue_mask) |
                     alpha_bits;
            put_pixel(dst_ctx, dx, dy, out_px);
        }
    }

    return true;
}


#ifndef VGLOGO_UNIT_TEST

/***************************************************************************
 *
 *  Global variables
 *
 ***************************************************************************/

        LogoInfo logoInfo;	/* logo resources			   */

static	XtResource logoResources[] = {
    {"bitmapFile", "BitmapFile",
	XtRString, sizeof(char *), XtOffset(LogoInfoPtr, bitmapFile),
	XtRString, "Dtlogo3"						},
};

static Pixmap   current_logo_pixmap = None;
static Boolean  current_logo_from_xm = False;
static Boolean  current_logo_owned = False;
static char     current_logo_request[PATH_MAX] = "";


/***************************************************************************
 *
 *  Internal X11 / Motif helpers
 *
 ***************************************************************************/

#if defined (_AIX) && defined (_POWER)
/*
 * On AIX4 we have a Dtlogo.s.pm
 */
# define LOGO_TYPE (LOWRES ? DtSMALL : 0)
#else
# define LOGO_TYPE 0
#endif

static unsigned long
ximage_get_pixel_cb(void *ctx, unsigned int x, unsigned int y)
{
    XImage *img = (XImage *)ctx;
    return XGetPixel(img, (int)x, (int)y);
}

static void
ximage_put_pixel_cb(void *ctx, unsigned int x, unsigned int y, unsigned long pixel)
{
    XImage *img = (XImage *)ctx;
    XPutPixel(img, (int)x, (int)y, pixel);
}

static void
GetActiveScreenSize(unsigned int *width_out, unsigned int *height_out)
{
    unsigned int w = (dpyinfo.width > 0) ? (unsigned int)dpyinfo.width : 0U;
    unsigned int h = (dpyinfo.height > 0) ? (unsigned int)dpyinfo.height : 0U;

#ifdef USE_XINERAMA
    if (dpyinfo.DtXineramaInfo != nullptr) {
        unsigned int sw = 0, sh = 0, sx = 0, sy = 0;
        if (_DtXineramaGetScreen(dpyinfo.DtXineramaInfo,
                                 appInfo.xineramaPreferredScreen,
                                 &sw, &sh, &sx, &sy) &&
            sw > 0U && sh > 0U) {
            w = sw;
            h = sh;
        }
    }
#endif

    if (width_out != nullptr)
        *width_out = w;
    if (height_out != nullptr)
        *height_out = h;
}

static double
GetLogoDpiScale(Widget ref_w)
{
    double scale = 1.0;

    if (ref_w != nullptr && XmGetWidgetScale(ref_w, &scale) &&
        isfinite(scale) && scale >= 0.25) {
        return scale;
    }
    return GetUiDpiScale();
}

static char *
ResolveLogoCandidatePath(Screen *screen, const char *candidate,
                         VgLogoColorTier tier)
{
    char *found;
    char probed[PATH_MAX];
    const char *env_path;
    const char *locale;

    if (candidate == nullptr || candidate[0] == '\0')
        return nullptr;

    if (candidate[0] == '/') {
        if ((tier == VG_LOGO_TIER_TRUECOLOR || !vg_logo_is_png_path(candidate)) &&
            access(candidate, R_OK) == 0) {
            return XtNewString(candidate);
        }
        return nullptr;
    }

    if (screen != nullptr) {
        found = _DtGetIconFileName(screen, (char *)candidate,
                                   nullptr, nullptr, LOGO_TYPE);
        if (found != nullptr) {
            if (tier == VG_LOGO_TIER_TRUECOLOR || !vg_logo_is_png_path(found))
                return found;
            XtFree(found);
        }
    }

    locale = getenv("LANG");
    if (tier == VG_LOGO_TIER_MONO) {
        env_path = getenv("XMICONBMSEARCHPATH");
        if (vg_logo_probe_search_path(candidate, env_path, locale, tier,
                                      probed, sizeof(probed)))
            return XtNewString(probed);
    }

    env_path = getenv("XMICONSEARCHPATH");
    if (vg_logo_probe_search_path(candidate, env_path, locale, tier,
                                  probed, sizeof(probed)))
        return XtNewString(probed);

    env_path = getenv("XMICONBMSEARCHPATH");
    if (vg_logo_probe_search_path(candidate, env_path, locale, tier,
                                  probed, sizeof(probed)))
        return XtNewString(probed);

    if (vg_logo_probe_search_path(
            candidate,
            CDE_CONFIGURATION_TOP "/appconfig/icons/%L/%B:"
            CDE_CONFIGURATION_TOP "/appconfig/icons/C/%B:"
            CDE_INSTALLATION_TOP "/appconfig/icons/%L/%B:"
            CDE_INSTALLATION_TOP "/appconfig/icons/C/%B",
            locale, tier, probed, sizeof(probed)))
        return XtNewString(probed);

    return nullptr;
}

static Pixmap
DownsampleTrueColorPixmap(Pixmap src_pm, unsigned int src_w, unsigned int src_h,
                          unsigned int dst_w, unsigned int dst_h)
{
    XImage *src_img = nullptr;
    XImage *dst_img = nullptr;
    Pixmap dst_pm = None;
    GC gc = nullptr;
    char *dst_data = nullptr;
    int pad;
    size_t row_bytes;
    size_t total_bytes;

    if (dpyinfo.dpy == nullptr || dpyinfo.visual == nullptr ||
        src_pm == None || src_w == 0 || src_h == 0 || dst_w == 0 || dst_h == 0)
        return None;

    src_img = XGetImage(dpyinfo.dpy, src_pm, 0, 0, src_w, src_h,
                        AllPlanes, ZPixmap);
    if (src_img == nullptr)
        return None;

    pad = (dpyinfo.depth <= 8) ? 8 : ((dpyinfo.depth <= 16) ? 16 : 32);
    dst_img = XCreateImage(dpyinfo.dpy, dpyinfo.visual,
                           (unsigned int)dpyinfo.depth, ZPixmap, 0, nullptr,
                           dst_w, dst_h, pad, 0);
    if (dst_img == nullptr || dst_img->bytes_per_line <= 0) {
        if (dst_img != nullptr)
            XDestroyImage(dst_img);
        XDestroyImage(src_img);
        return None;
    }

    row_bytes = (size_t)dst_img->bytes_per_line;
    if ((size_t)dst_h > SIZE_MAX / row_bytes) {
        XDestroyImage(dst_img);
        XDestroyImage(src_img);
        return None;
    }
    total_bytes = row_bytes * (size_t)dst_h;
    dst_data = (char *)calloc(1, total_bytes);
    if (dst_data == nullptr) {
        XDestroyImage(dst_img);
        XDestroyImage(src_img);
        return None;
    }
    dst_img->data = dst_data;

    if (!vg_logo_downsample_truecolor_generic(
            src_img, src_w, src_h, ximage_get_pixel_cb,
            dst_img, dst_w, dst_h, ximage_put_pixel_cb,
            dpyinfo.depth,
            dpyinfo.visual->red_mask,
            dpyinfo.visual->green_mask,
            dpyinfo.visual->blue_mask)) {
        XDestroyImage(dst_img);
        XDestroyImage(src_img);
        return None;
    }

    dst_pm = XCreatePixmap(dpyinfo.dpy, dpyinfo.root, dst_w, dst_h,
                           (unsigned int)dpyinfo.depth);
    if (dst_pm != None) {
        gc = XCreateGC(dpyinfo.dpy, dst_pm, 0, nullptr);
        if (gc != nullptr) {
            XPutImage(dpyinfo.dpy, dst_pm, gc, dst_img, 0, 0, 0, 0,
                      dst_w, dst_h);
            XFreeGC(dpyinfo.dpy, gc);
        } else {
            XFreePixmap(dpyinfo.dpy, dst_pm);
            dst_pm = None;
        }
    }

    XDestroyImage(dst_img);
    XDestroyImage(src_img);
    return dst_pm;
}

static Pixmap
LoadLogoFilePixmap(Widget ref_w, const char *path, VgLogoColorTier tier,
                   Pixel fg, Pixel bg, double dpi_scale,
                   Boolean *from_xm_out, Boolean *owned_out)
{
    Screen *screen;
    Pixmap pm = XmUNSPECIFIED_PIXMAP;
    Window root;
    int x = 0, y = 0;
    unsigned int w = 0, h = 0, bw = 0, depth = 0;
    unsigned int scr_w = 0, scr_h = 0;
    unsigned int target_box;
    double effective_scale;

    *from_xm_out = False;
    *owned_out = False;

    if (ref_w == nullptr || path == nullptr || path[0] == '\0')
        return None;

    screen = XtScreen(ref_w);
    GetActiveScreenSize(&scr_w, &scr_h);
    target_box = vg_logo_compute_box_limit(dpi_scale, scr_w, scr_h);
    effective_scale = (double)target_box / (double)VG_LOGO_BASE_SIZE;
    if (!isfinite(effective_scale) || effective_scale < 0.25)
        effective_scale = 1.0;

    if (tier == VG_LOGO_TIER_TRUECOLOR) {
        Pixmap raw_pm = XmGetScaledPixmap(ref_w, (char *)path, fg, bg,
                                          dpyinfo.depth, 1.0);
        if (raw_pm == XmUNSPECIFIED_PIXMAP || raw_pm == None)
            return None;

        if (XGetGeometry(dpyinfo.dpy, raw_pm, &root, &x, &y,
                         &w, &h, &bw, &depth) && w > 0 && h > 0) {
            unsigned int dst_w = w;
            unsigned int dst_h = h;

            if (vg_logo_compute_target_size_bounded(w, h, dpi_scale,
                                                    scr_w, scr_h,
                                                    &dst_w, &dst_h)) {
                Pixmap down_pm = DownsampleTrueColorPixmap(raw_pm, w, h,
                                                           dst_w, dst_h);
                if (down_pm != None) {
                    XmDestroyPixmap(screen, raw_pm);
                    *owned_out = True;
                    return down_pm;
                }
            } else if (effective_scale > 1.05 && w <= VG_LOGO_BASE_SIZE &&
                       h <= VG_LOGO_BASE_SIZE) {
                /* Small legacy PNG/XPM on HiDPI: scale up to match DPI box. */
                Pixmap scaled_pm = XmGetScaledPixmap(ref_w, (char *)path,
                                                     fg, bg, dpyinfo.depth,
                                                     effective_scale);
                if (scaled_pm != XmUNSPECIFIED_PIXMAP && scaled_pm != None) {
                    XmDestroyPixmap(screen, raw_pm);
                    *from_xm_out = True;
                    return scaled_pm;
                }
            }
        }

        *from_xm_out = True;
        return raw_pm;
    }

    pm = XmGetScaledPixmap(ref_w, (char *)path, fg, bg, dpyinfo.depth,
                           effective_scale);
    if (pm == XmUNSPECIFIED_PIXMAP || pm == None)
        return None;

    *from_xm_out = True;
    return pm;
}

static Pixmap
LoadBestLogoPixmap(Widget ref_w, const char *logoFile, Pixel fg, Pixel bg,
                   Boolean *from_xm_out, Boolean *owned_out)
{
    Screen *screen;
    Visual *visual;
    int cells;
    VgLogoColorTier tier;
    double dpi_scale;
    char candidates[VG_LOGO_MAX_CANDIDATES][PATH_MAX];
    size_t num_candidates;
    size_t idx;
    bool resolved_any = false;
    const char *effective_file = logoFile;

    *from_xm_out = False;
    *owned_out = False;

    if (effective_file == nullptr || effective_file[0] == '\0')
        effective_file = logoInfo.bitmapFile;

    screen = DefaultScreenOfDisplay(dpyinfo.dpy);
    visual = (dpyinfo.visual != nullptr) ? dpyinfo.visual
                                         : DefaultVisualOfScreen(screen);
    cells = DisplayCells(dpyinfo.dpy, dpyinfo.screen);
    tier = vg_logo_classify_display(dpyinfo.depth,
                                    visual ? visual->class : StaticGray,
                                    cells,
                                    visual ? visual->red_mask : 0UL,
                                    visual ? visual->green_mask : 0UL,
                                    visual ? visual->blue_mask : 0UL);
    dpi_scale = GetLogoDpiScale(ref_w);

    num_candidates = vg_logo_build_candidates(effective_file, tier,
                                              candidates,
                                              VG_LOGO_MAX_CANDIDATES);

    for (idx = 0; idx < num_candidates; idx++) {
        char *path = ResolveLogoCandidatePath(screen, candidates[idx], tier);
        Pixmap pm;

        if (path == nullptr)
            continue;

        resolved_any = true;
        pm = LoadLogoFilePixmap(ref_w, path, tier, fg, bg, dpi_scale,
                                from_xm_out, owned_out);
        XtFree(path);

        if (pm != None && pm != XmUNSPECIFIED_PIXMAP)
            return pm;
    }

    if (!resolved_any && effective_file != nullptr && effective_file[0] != '\0') {
        LogError(
            ReadCatalog(MC_LOG_SET, MC_LOG_NO_LOGOBIT, MC_DEF_LOG_NO_LOGOBIT),
            effective_file);
    }

    /* Fall back to the compiled-in monochrome bitmap if no external logo loads. */
    *owned_out = True;
    return XCreatePixmapFromBitmapData(
        dpyinfo.dpy,
        dpyinfo.root,
        (char *)dt_logo_bits,
        dt_logo_width,
        dt_logo_height,
        fg,
        bg,
        (unsigned int)dpyinfo.depth);
}

static void
ReleaseLogoPixmap(Screen *screen, Pixmap pm, Boolean from_xm, Boolean owned)
{
    if (pm == None || pm == XmUNSPECIFIED_PIXMAP)
        return;

    if (from_xm && screen != nullptr)
        XmDestroyPixmap(screen, pm);
    else if (owned && dpyinfo.dpy != nullptr)
        XFreePixmap(dpyinfo.dpy, pm);
}

static void
UpdateLogoFrameSize(void)
{
    double dpi_scale;
    unsigned int scr_w = 0, scr_h = 0;
    unsigned int target_box;
    unsigned int unclipped_box;
    unsigned int frame_shadow;
    unsigned int inner_pad;
    unsigned int min_side;
    unsigned int frame_side;

    if (logo1 == nullptr || logo_pixmap == nullptr)
        return;

    dpi_scale = GetLogoDpiScale(logo1);
    GetActiveScreenSize(&scr_w, &scr_h);
    target_box = vg_logo_compute_box_limit(dpi_scale, scr_w, scr_h);
    unclipped_box = vg_logo_compute_box_limit(dpi_scale, 0U, 0U);
    frame_shadow = (unsigned int)ScalePx(2);
    inner_pad = (unsigned int)ScalePx(4);
    frame_side = target_box + 2U * frame_shadow + inner_pad;

    if (target_box >= unclipped_box) {
        min_side = (unsigned int)ScalePx(245);
        if (frame_side < min_side)
            frame_side = min_side;
    }

    /* Keep logo1 locked to the DPI-scaled square frame so neither high-res
     * artwork nor custom logo dimensions distort the login dialog's default
     * aspect ratio. */
    XtSetArg(argt[0], XmNheight, (Dimension)frame_side);
    XtSetArg(argt[1], XmNwidth,  (Dimension)frame_side);
    XtSetValues(logo1, argt, 2);
}


/***************************************************************************
 *
 *  SetLogoImage
 *
 *  Load and apply the best matching logo pixmap for the current display.
 ***************************************************************************/

void
SetLogoImage(const char *logoFile)
{
    Pixel fg, bg;
    Pixmap new_pm;
    Boolean new_from_xm = False;
    Boolean new_owned = False;
    const char *req = (logoFile != nullptr && logoFile[0] != '\0')
                          ? logoFile
                          : logoInfo.bitmapFile;
    int i;

    if (logo1 == nullptr || logo_pixmap == nullptr)
        return;

    if (req != nullptr && current_logo_pixmap != None &&
        strcmp(current_logo_request, req) == 0) {
        return;
    }

    XtSetArg(argt[0], XmNforeground, &fg);
    XtSetArg(argt[1], XmNbackground, &bg);
    XtGetValues(logo1, argt, 2);

    new_pm = LoadBestLogoPixmap(logo1, req, fg, bg, &new_from_xm, &new_owned);
    if (new_pm == None || new_pm == XmUNSPECIFIED_PIXMAP)
        return;

    i = 0;
    XtSetArg(argt[i], XmNpixmap, new_pm); i++;
    XtSetValues(logo_pixmap, argt, i);

    if (current_logo_pixmap != None && current_logo_pixmap != new_pm) {
        ReleaseLogoPixmap(XtScreen(logo1), current_logo_pixmap,
                          current_logo_from_xm, current_logo_owned);
    }

    current_logo_pixmap = new_pm;
    current_logo_from_xm = new_from_xm;
    current_logo_owned = new_owned;

    if (req != nullptr) {
        snprintf(current_logo_request, sizeof(current_logo_request), "%s", req);
    } else {
        current_logo_request[0] = '\0';
    }

    UpdateLogoFrameSize();
}


/***************************************************************************
 *
 *  MakeLogo
 *
 *  make DT logo
 *
 *  Widgets: logo, logo_pixmap
 ***************************************************************************/

void
MakeLogo( void )
{
    int i;
    Pixel fg, bg;
    Pixmap logoPixmap;
    Boolean from_xm = False;
    Boolean owned = False;

    /*
     *  get the user's logo preferences...
     */

    XtGetSubresources(table, &logoInfo, "logo", "Logo",
	logoResources, XtNumber(logoResources), nullptr, 0);

    /*
     *  create the logo frame...
     */

    i = InitArg(Frame);
    XtSetArg(argt[i], XmNshadowType, XmSHADOW_OUT); i++;
    XtSetArg(argt[i], XmNshadowThickness, ScalePx(2)); i++;
    XtSetArg(argt[i], XmNtopAttachment, XmATTACH_FORM); i++;
    XtSetArg(argt[i], XmNtopOffset, ScalePx(15)); i++;
    XtSetArg(argt[i], XmNbottomAttachment, XmATTACH_FORM); i++;
    XtSetArg(argt[i], XmNbottomOffset, ScalePx(15)); i++;
    XtSetArg(argt[i], XmNrightAttachment, XmATTACH_FORM); i++;
    XtSetArg(argt[i], XmNrightOffset, ScalePx(15)); i++;
    XtSetArg(argt[i], XmNleftAttachment, XmATTACH_WIDGET); i++;
    XtSetArg(argt[i], XmNleftWidget, matteFrame); i++;
    logo1 = XmCreateFrame(matte, "logo", argt, i);
    XtManageChild(logo1);

    /*
     *  get the colors of the frame...
     */

    XtSetArg(argt[0], XmNforeground, &fg);
    XtSetArg(argt[1], XmNbackground, &bg);
    XtGetValues(logo1, argt, 2);

    /*
     *  create the logo pixmap...
     */

    logoPixmap = LoadBestLogoPixmap(logo1, logoInfo.bitmapFile, fg, bg,
                                    &from_xm, &owned);

    /*
     *  create the logo control...
     */

    i = InitArg(LabelG);
    XtSetArg(argt[i], XmNmarginWidth, 0); i++;
    XtSetArg(argt[i], XmNmarginHeight, 0); i++;
    XtSetArg(argt[i], XmNhighlightThickness, 0); i++;
    XtSetArg(argt[i], XmNbehavior, XmICON_LABEL); i++;
    XtSetArg(argt[i], XmNfillMode, XmFILL_TRANSPARENT); i++;
    XtSetArg(argt[i], XmNstring, NULL); i++;
    XtSetArg(argt[i], XmNpixmapForeground, fg); i++;
    XtSetArg(argt[i], XmNpixmapBackground, bg); i++;
    if (logoPixmap != None && logoPixmap != XmUNSPECIFIED_PIXMAP) {
        XtSetArg(argt[i], XmNpixmap, logoPixmap); i++;
    }

    logo_pixmap = _DtCreateIcon(logo1, "logo_pixmap", argt, i);
    XtManageChild(logo_pixmap);

    current_logo_pixmap = logoPixmap;
    current_logo_from_xm = from_xm;
    current_logo_owned = owned;
    if (logoInfo.bitmapFile != nullptr) {
        snprintf(current_logo_request, sizeof(current_logo_request),
                 "%s", logoInfo.bitmapFile);
    } else {
        current_logo_request[0] = '\0';
    }

    UpdateLogoFrameSize();
}

#endif /* !VGLOGO_UNIT_TEST */
