/*
 * HiDPI- and content-aware initial window sizing for dtfile (File Manager &
 * Application Manager).
 *
 * SPDX-License-Identifier: LGPL-2.0-or-later
 */
#ifndef _DTFILE_INITIAL_SIZE_H
#define _DTFILE_INITIAL_SIZE_H

#include <dirent.h>
#include <math.h>
#include <stddef.h>

#define DTFILE_DEFAULT_DIR_WIDTH   555
#define DTFILE_DEFAULT_DIR_HEIGHT  400
#define DTFILE_DEFAULT_TOOL_WIDTH  700
#define DTFILE_DEFAULT_TOOL_HEIGHT 250
#define DTFILE_INITIAL_ITEM_CAP    64

typedef struct {
    int item_count;
    int is_toolbox;
    int show_shelf;
    int show_iconic_path;
    int show_current_dir;
    int show_status_line;
    double scale;
    int screen_w;
    int screen_h;
    int default_w;
    int default_h;
} DtfileInitialSizeInput;

static inline int
DtfileCountVisibleItemsCapped(const char *dir_path, int show_hidden, int cap)
{
    DIR *dp;
    struct dirent *ent;
    int count = 0;

    if (!dir_path || !dir_path[0] || cap <= 0)
        return 0;

    dp = opendir(dir_path);
    if (!dp)
        return 0;

    while ((ent = readdir(dp)) != NULL) {
        const char *name = ent->d_name;
        if (!name || name[0] == '\0')
            continue;
        if (name[0] == '.') {
            if (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'))
                continue;
            if (!show_hidden)
                continue;
        }
        count++;
        if (count >= cap)
            break;
    }

    closedir(dp);
    return count;
}

static inline void
DtfileComputeInitialWindowSize(const DtfileInitialSizeInput *in,
                               int *out_w,
                               int *out_h)
{
    double s;
    int expected_w, expected_h;
    int has_custom_w, has_custom_h;
    int cell_w, cell_h, pad_w, pad_h;
    int chrome_h;
    int cols, rows;
    int desired_w, desired_h;
    int max_w, max_h, min_w, min_h;
    int screen_w, screen_h;

    if (!in || !out_w || !out_h)
        return;

    expected_w = in->is_toolbox ? DTFILE_DEFAULT_TOOL_WIDTH : DTFILE_DEFAULT_DIR_WIDTH;
    expected_h = in->is_toolbox ? DTFILE_DEFAULT_TOOL_HEIGHT : DTFILE_DEFAULT_DIR_HEIGHT;
    has_custom_w = (in->default_w > 0 && in->default_w != expected_w);
    has_custom_h = (in->default_h > 0 && in->default_h != expected_h);

    if (has_custom_w && has_custom_h) {
        *out_w = in->default_w;
        *out_h = in->default_h;
        return;
    }

    s = in->scale;
    if (!isfinite(s) || s < 1.0)
        s = 1.0;
    else if (s > 3.0)
        s = 3.0;

    screen_w = (in->screen_w > 0) ? in->screen_w : (int)lround(1280.0 * s);
    screen_h = (in->screen_h > 0) ? in->screen_h : (int)lround(800.0 * s);

    cell_w = (int)lround(140.0 * s);
    cell_h = (int)lround(84.0 * s);
    pad_w = (int)lround(48.0 * s);
    pad_h = (int)lround(28.0 * s);

    chrome_h = (int)lround(34.0 * s) + (int)lround(24.0 * s); /* menubar + margins */
    if (in->show_shelf)
        chrome_h += (int)lround(88.0 * s);
    if (in->show_iconic_path)
        chrome_h += (int)lround(68.0 * s);
    if (in->show_current_dir)
        chrome_h += (int)lround(38.0 * s);
    if (in->show_status_line)
        chrome_h += (int)lround(32.0 * s);

    if (in->item_count <= 0) {
        cols = 4;
        rows = 2;
    } else if (in->item_count <= 4) {
        cols = (in->item_count < 3) ? 3 : in->item_count;
        rows = 2;
    } else if (in->item_count <= 9) {
        cols = 4;
        rows = (in->item_count + cols - 1) / cols;
        if (rows < 2) rows = 2;
    } else if (in->item_count <= 20) {
        cols = 5;
        rows = (in->item_count + cols - 1) / cols;
    } else if (in->item_count <= 35) {
        cols = 5;
        rows = (in->item_count + cols - 1) / cols;
        if (rows > 5) rows = 5;
    } else {
        cols = 6;
        rows = 5;
    }

    desired_w = cols * cell_w + pad_w;
    desired_h = chrome_h + rows * cell_h + pad_h;

    /* Never scale to full screen: cap at ~58% width and ~62% height of screen. */
    max_w = (int)lround((double)screen_w * 0.58);
    if (max_w > (int)lround(920.0 * s))
        max_w = (int)lround(920.0 * s);
    if (max_w < 320)
        max_w = 320;

    max_h = (int)lround((double)screen_h * 0.62);
    if (max_h > (int)lround(720.0 * s))
        max_h = (int)lround(720.0 * s);
    if (max_h < 240)
        max_h = 240;

    min_w = (int)lround(460.0 * s);
    if (min_w > max_w)
        min_w = max_w;

    min_h = chrome_h + 2 * cell_h + pad_h;
    if (min_h > max_h)
        min_h = max_h;

    if (desired_w < min_w) desired_w = min_w;
    if (desired_w > max_w) desired_w = max_w;
    if (desired_h < min_h) desired_h = min_h;
    if (desired_h > max_h) desired_h = max_h;

    *out_w = has_custom_w ? in->default_w : desired_w;
    *out_h = has_custom_h ? in->default_h : desired_h;
}

#endif /* _DTFILE_INITIAL_SIZE_H */
