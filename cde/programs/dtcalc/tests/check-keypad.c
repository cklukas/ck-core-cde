/*
 * Regression checks for dtcalc keypad.c: keypad geometry (no Quit key next
 * to "=", no blank top-left key, full coverage without overlap) and key
 * label colours (readable on every palette colour, disabled labels clearly
 * faded).  Palette files (*.dp) are passed on the command line.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../keypad.h"

static int failures;

#define CHECK(cond, ...)                                        \
    do {                                                        \
        if (!(cond)) {                                          \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                       \
            fputc('\n', stderr);                                \
            failures++;                                         \
        }                                                       \
    } while (0)

static void
check_layout(void)
{
    static unsigned char owner[CALC_KEYPAD_FRACTION_BASE]
                              [CALC_KEYPAD_FRACTION_BASE];
    CalcKeyCell cell, eq;
    int keys = 0;

    memset(owner, 0, sizeof(owner));
    for (int r = 0; r < CALC_KEYPAD_ROWS; r++) {
        for (int c = 0; c < CALC_KEYPAD_COLS; c++) {
            if (!calc_keypad_cell(r, c, &cell))
                continue;
            keys++;
            CHECK(cell.left >= 0 && cell.right <= CALC_KEYPAD_FRACTION_BASE &&
                  cell.left < cell.right, "cell %d,%d x-range", r, c);
            CHECK(cell.top >= 0 && cell.bottom <= CALC_KEYPAD_FRACTION_BASE &&
                  cell.top < cell.bottom, "cell %d,%d y-range", r, c);
            for (int y = cell.top; y < cell.bottom; y++)
                for (int x = cell.left; x < cell.right; x++) {
                    CHECK(owner[y][x] == 0, "cell %d,%d overlaps", r, c);
                    owner[y][x] = 1;
                }
        }
    }
    for (int y = 0; y < CALC_KEYPAD_FRACTION_BASE; y++)
        for (int x = 0; x < CALC_KEYPAD_FRACTION_BASE; x++)
            if (!owner[y][x]) {
                CHECK(0, "keypad hole at %d,%d", x, y);
                y = x = CALC_KEYPAD_FRACTION_BASE;
            }

    /* 56 table entries minus the blank top-left key and Quit. */
    CHECK(keys == CALC_KEYPAD_ROWS * CALC_KEYPAD_COLS - 2, "keys=%d", keys);
    CHECK(!calc_keypad_cell(0, 0, &cell), "top-left blank key still shown");
    CHECK(!calc_keypad_cell(CALC_KEYPAD_ROWS - 1, CALC_KEYPAD_COLS - 1, &cell),
          "Quit key still on the keypad");
    CHECK(calc_keypad_cell(CALC_KEYPAD_ROWS - 1, CALC_KEYPAD_COLS - 2, &eq) &&
          eq.right == CALC_KEYPAD_FRACTION_BASE, "= does not span to the edge");
    CHECK(!calc_keypad_cell(-1, 0, &cell) && !calc_keypad_cell(0, 9, &cell) &&
          !calc_keypad_cell(1, 1, nullptr), "out-of-range cells accepted");
}

static const CalcRGB black = { 0, 0, 0 };
static const CalcRGB white = { 65535, 65535, 65535 };

static int checked_colours;

static void
check_colour(CalcRGB bg, const char *where)
{
    /* Try both the threshold-style foregrounds a palette may supply. */
    const CalcRGB candidates[2] = { black, white };

    for (int k = 0; k < 2; k++) {
        CalcRGB fg = candidates[k];
        CalcRGB label;

        switch (calc_pick_label(bg, fg)) {
        case CALC_LABEL_PALETTE: label = fg; break;
        case CALC_LABEL_BLACK:   label = black; break;
        default:                 label = white; break;
        }
        double on = calc_contrast_ratio(bg, label);
        CalcRGB faded = calc_faded_label(bg, label);
        double off = calc_contrast_ratio(bg, faded);

        CHECK(on >= CALC_LABEL_MIN_CONTRAST,
              "%s #%04x%04x%04x: label contrast %.2f", where,
              bg.red, bg.green, bg.blue, on);
        CHECK(off >= 1.5 && off <= 2.3,
              "%s #%04x%04x%04x: disabled contrast %.2f", where,
              bg.red, bg.green, bg.blue, off);
        CHECK(on / off >= 2.0,
              "%s #%04x%04x%04x: enabled %.2f vs disabled %.2f too close",
              where, bg.red, bg.green, bg.blue, on, off);
        checked_colours++;
    }
}

static void
check_known_cases(void)
{
    /* Default palette: pink display/operators and light blue keys used to
       get white labels (about 3:1 and 2.4:1). */
    const CalcRGB pink = { 0xb700, 0x8700, 0x8d00 };
    const CalcRGB light_blue = { 0x938e, 0xab73, 0xbf00 };
    const CalcRGB dark = { 0x1600, 0x1800, 0x1d00 };

    CHECK(calc_pick_label(pink, white) == CALC_LABEL_BLACK, "pink -> black");
    CHECK(calc_pick_label(light_blue, white) == CALC_LABEL_BLACK,
          "light blue -> black");
    CHECK(calc_pick_label(dark, black) == CALC_LABEL_WHITE, "dark -> white");
    CHECK(calc_pick_label(dark, white) == CALC_LABEL_PALETTE,
          "readable palette foreground is kept");
    CHECK(calc_contrast_ratio(black, white) > 20.9, "contrast scale");
}

static int
check_palette(const char *path)
{
    FILE *fp = fopen(path, "r");
    char line[256];
    int n = 0;

    if (fp == nullptr) {
        perror(path);
        return -1;
    }
    while (fgets(line, sizeof(line), fp)) {
        unsigned r, g, b;

        /* The monochrome palettes name their colours. */
        if (strncmp(line, "Black", 5) == 0 || strncmp(line, "White", 5) == 0) {
            check_colour(line[0] == 'B' ? black : white, path);
            n++;
            continue;
        }
        if (line[0] != '#' || strlen(line) < 13)
            continue;
        if (sscanf(line + 1, "%4x%4x%4x", &r, &g, &b) != 3)
            continue;
        check_colour((CalcRGB){ (unsigned short) r, (unsigned short) g,
                                (unsigned short) b }, path);
        n++;
    }
    fclose(fp);
    return n;
}

/*
 * The display width must hold the longest strings dtcalc formats (see
 * make_fixed and make_eng_sci in calctool.c, and the typed-input window in
 * calctool.c's display update), so a long value neither widens the window
 * nor covers the INV/HYP/operation indicators.
 */
#define DTCALC_MAX_DIGITS 41   /* calctool.h MAX_DIGITS */

static void
check_display_columns(void)
{
    int cols = CALC_DISPLAY_COLUMNS(DTCALC_MAX_DIGITS);
    int typed = DTCALC_MAX_DIGITS;
    int fixed = 1 + (DTCALC_MAX_DIGITS - 1) + 1;           /* -ddd.ddd */
    int sci = 1 + (DTCALC_MAX_DIGITS - 6) + 1 + 1 + 5;     /* -m.mmme+xxxxx */
    char worst[128];

    CHECK(cols >= typed, "display %d < typed input %d", cols, typed);
    CHECK(cols >= fixed, "display %d < fixed %d", cols, fixed);
    CHECK(cols >= sci, "display %d < sci %d", cols, sci);
    /* A 32-bit Bin value with two decimals (Logical mode). */
    snprintf(worst, sizeof(worst), "%s.00",
             "11111111111111111111111111111111");
    CHECK(cols >= (int) strlen(worst), "display %d < %s", cols, worst);
    /* set_item() copies the display string into a 50-byte buffer. */
    CHECK(sci < 50 && fixed < 50, "display strings exceed set_item buffer");
}

int
main(int argc, char **argv)
{
    int palettes = 0;

    check_layout();
    check_display_columns();
    check_known_cases();

    /* A sweep over the colour cube covers palettes users create. */
    for (unsigned r = 0; r <= 0xffff; r += 0x1111)
        for (unsigned g = 0; g <= 0xffff; g += 0x1111)
            for (unsigned b = 0; b <= 0xffff; b += 0x1111)
                check_colour((CalcRGB){ (unsigned short) r, (unsigned short) g,
                                        (unsigned short) b }, "sweep");

    for (int i = 1; i < argc; i++) {
        int n = check_palette(argv[i]);

        CHECK(n > 0, "%s: no colours parsed", argv[i]);
        palettes++;
    }

    if (failures) {
        fprintf(stderr, "check-keypad: %d failure(s)\n", failures);
        return 1;
    }
    printf("check-keypad: layout ok, %d colours checked (%d palettes)\n",
           checked_colours, palettes);
    return 0;
}
