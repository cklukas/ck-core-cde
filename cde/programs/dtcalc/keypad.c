/*
 * CDE - Common Desktop Environment
 * keypad.c: toolkit-independent keypad geometry and key label colours
 * for the Desktop Calculator.
 *
 * These libraries and programs are free software; you can
 * redistribute them and/or modify them under the terms of the GNU
 * Lesser General Public License as published by the Free Software
 * Foundation; either version 2 of the License, or (at your option)
 * any later version.
 */

#include <math.h>
#include <stddef.h>

#include "keypad.h"

#define ROW_UNIT (CALC_KEYPAD_FRACTION_BASE / CALC_KEYPAD_ROWS)
#define COL_UNIT (CALC_KEYPAD_FRACTION_BASE / CALC_KEYPAD_COLS)
#define TOP_UNIT (CALC_KEYPAD_FRACTION_BASE / (CALC_KEYPAD_COLS - 1))

static_assert(CALC_KEYPAD_FRACTION_BASE % CALC_KEYPAD_ROWS == 0);
static_assert(CALC_KEYPAD_FRACTION_BASE % CALC_KEYPAD_COLS == 0);
static_assert(CALC_KEYPAD_FRACTION_BASE % (CALC_KEYPAD_COLS - 1) == 0);

bool
calc_keypad_cell(int row, int column, CalcKeyCell *cell)
{
    if (row < 0 || row >= CALC_KEYPAD_ROWS ||
        column < 0 || column >= CALC_KEYPAD_COLS || cell == nullptr)
        return false;

    cell->top = row * ROW_UNIT;
    cell->bottom = (row + 1) * ROW_UNIT;
    cell->left = column * COL_UNIT;
    cell->right = (column + 1) * COL_UNIT;

    if (row == 0) {
        /* Functions, Constants, Keys share the full width. */
        if (column == 0)
            return false;
        cell->left = (column - 1) * TOP_UNIT;
        cell->right = column * TOP_UNIT;
    } else if (row == CALC_KEYPAD_ROWS - 1) {
        /* "=" takes the former Quit cell: a wide target, nothing to misfire. */
        if (column == CALC_KEYPAD_COLS - 1)
            return false;
        if (column == CALC_KEYPAD_COLS - 2)
            cell->right = CALC_KEYPAD_FRACTION_BASE;
    }
    return true;
}

static double
channel_linear(unsigned short v)
{
    double c = v / 65535.0;

    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

double
calc_rel_luminance(CalcRGB c)
{
    return 0.2126 * channel_linear(c.red) +
           0.7152 * channel_linear(c.green) +
           0.0722 * channel_linear(c.blue);
}

double
calc_contrast_ratio(CalcRGB a, CalcRGB b)
{
    double la = calc_rel_luminance(a);
    double lb = calc_rel_luminance(b);

    if (la < lb) {
        double t = la;
        la = lb;
        lb = t;
    }
    return (la + 0.05) / (lb + 0.05);
}

CalcLabelChoice
calc_pick_label(CalcRGB bg, CalcRGB palette_fg)
{
    static const CalcRGB black = { 0, 0, 0 };
    static const CalcRGB white = { 65535, 65535, 65535 };

    if (calc_contrast_ratio(bg, palette_fg) >= CALC_LABEL_MIN_CONTRAST)
        return CALC_LABEL_PALETTE;
    return calc_contrast_ratio(bg, black) >= calc_contrast_ratio(bg, white)
               ? CALC_LABEL_BLACK : CALC_LABEL_WHITE;
}

static CalcRGB
mix(CalcRGB bg, CalcRGB fg, double t)
{
    CalcRGB r;

    r.red = (unsigned short) lround(bg.red + t * ((double) fg.red - bg.red));
    r.green = (unsigned short) lround(bg.green +
                                      t * ((double) fg.green - bg.green));
    r.blue = (unsigned short) lround(bg.blue + t * ((double) fg.blue - bg.blue));
    return r;
}

CalcRGB
calc_faded_label(CalcRGB bg, CalcRGB fg)
{
    double lo = 0.0, hi = 1.0;

    if (calc_contrast_ratio(bg, fg) <= CALC_LABEL_FADED_CONTRAST)
        return fg;

    /* Contrast grows monotonically as the mix moves from bg toward fg. */
    for (int i = 0; i < 24; i++) {
        double mid = (lo + hi) / 2.0;

        if (calc_contrast_ratio(bg, mix(bg, fg, mid)) < CALC_LABEL_FADED_CONTRAST)
            lo = mid;
        else
            hi = mid;
    }
    return mix(bg, fg, hi);
}
