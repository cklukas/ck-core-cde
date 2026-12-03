/*
 * CDE - Common Desktop Environment
 * keypad.h: toolkit-independent keypad geometry and key label colours
 * for the Desktop Calculator.
 *
 * These libraries and programs are free software; you can
 * redistribute them and/or modify them under the terms of the GNU
 * Lesser General Public License as published by the Free Software
 * Foundation; either version 2 of the License, or (at your option)
 * any later version.
 */
#ifndef _dtcalc_keypad_h
#define _dtcalc_keypad_h

/* Logical keypad grid: the buttons[] table is laid out row-major on it. */
#define CALC_KEYPAD_ROWS   14
#define CALC_KEYPAD_COLS    4

/*
 * XmForm fraction base for the keypad.  Three units per column cell lets
 * the top row hold three equal keys across four columns.
 */
#define CALC_KEYPAD_FRACTION_BASE (CALC_KEYPAD_ROWS * CALC_KEYPAD_COLS * 3)

/* Minimum label contrast (WCAG 2 "AA" for normal text). */
#define CALC_LABEL_MIN_CONTRAST   4.5
/* Contrast of a disabled key's label: legible, but clearly faded. */
#define CALC_LABEL_FADED_CONTRAST 1.9

/*
 * Characters the display must hold without growing the window or
 * covering the INV/HYP/operation indicators at its left end.  The longest
 * strings dtcalc shows, for max_digits == MAX_DIGITS:
 *   typed input:  the last max_digits characters of the entry;
 *   Fix:          sign + (max_digits - 1) digits + point;
 *   Sci/Eng:      sign + (max_digits - 6) mantissa characters + "e" +
 *                 exponent sign + up to 5 exponent digits.
 * The extra columns also absorb the text widget's own margins.
 */
#define CALC_DISPLAY_COLUMNS(max_digits) ((max_digits) + 4)

typedef struct {
    int left, right, top, bottom;   /* XmATTACH_POSITION values */
} CalcKeyCell;

/*
 * Form positions of grid cell (row, column).  Returns false for cells that
 * have no key on the keypad: the unused top-left cell (the remaining three
 * keys of the top row share its width) and the former Quit cell, which the
 * "=" key spans instead.
 */
bool calc_keypad_cell(int row, int column, CalcKeyCell *cell);

/* Colours are 16-bit X11 channels (XColor red/green/blue). */
typedef struct {
    unsigned short red, green, blue;
} CalcRGB;

/* WCAG 2 relative luminance (0..1) and contrast ratio (1..21). */
double calc_rel_luminance(CalcRGB c);
double calc_contrast_ratio(CalcRGB a, CalcRGB b);

typedef enum {
    CALC_LABEL_PALETTE,   /* the palette/toolkit foreground is readable */
    CALC_LABEL_BLACK,
    CALC_LABEL_WHITE
} CalcLabelChoice;

/*
 * Choose a key label colour for background bg.  The palette's own
 * foreground is kept when it reaches CALC_LABEL_MIN_CONTRAST; otherwise
 * black or white, whichever contrasts more (always >= 4.58:1).
 */
CalcLabelChoice calc_pick_label(CalcRGB bg, CalcRGB palette_fg);

/*
 * Label colour for a disabled key: fg blended toward bg so that it
 * contrasts with bg by about CALC_LABEL_FADED_CONTRAST.
 */
CalcRGB calc_faded_label(CalcRGB bg, CalcRGB fg);

#endif /* _dtcalc_keypad_h */
