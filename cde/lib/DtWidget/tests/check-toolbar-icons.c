/*
 * Headless checks of DtToolbar icon lookup and pixel handling
 * (ToolbarModel.c size rule and search path, ToolbarPng.c decoder,
 * nearest-neighbour fit and compositing).  Fixtures are written by
 * check-toolbar-icons.py; every fixture image has a transparent pixel at
 * (0,0) and a one-pixel black/white checkerboard elsewhere.
 *
 * Usage: check-toolbar-icons FIXTURE_DIR
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ToolbarModelI.h"

static int failures;

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (cond) {                                         \
            printf("ok   ");                                \
        } else {                                            \
            printf("FAIL ");                                \
            failures++;                                     \
        }                                                   \
        printf(__VA_ARGS__);                                \
        printf("\n");                                       \
    } while (0)

static void
test_size_rule(void)
{
    static const int avail[] = { 16, 24, 32, 48 };
    static const struct { int px, file, factor, pad; } table[] = {
        { 16, 16, 1, 0 }, { 24, 24, 1, 0 }, { 30, 24, 1, 3 }, { 32, 32, 1, 0 },
        { 36, 32, 1, 2 }, { 48, 48, 1, 0 }, { 64, 32, 2, 0 }, { 72, 24, 3, 0 },
        { 96, 48, 2, 0 }, { 12, 16, 0, 0 },
    };
    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
        int f = 0, k = -1, p = -1;
        int ok = _DtTbIconSizeRule(table[i].px, avail, 4, &f, &k, &p);
        CHECK(ok && f == table[i].file && k == table[i].factor && p == table[i].pad,
              "size rule %d px -> %d px file x%d pad %d (got %d x%d pad %d)",
              table[i].px, table[i].file, table[i].factor, table[i].pad, f, k, p);
    }
    int only16[] = { 16 }, f, k, p;
    CHECK(_DtTbIconSizeRule(48, only16, 1, &f, &k, &p) && f == 16 && k == 3,
          "only 16 px available: 48 px is 16 x3");
    CHECK(!_DtTbIconSizeRule(48, NULL, 0, &f, &k, &p), "nothing available");
}

static int
find(char **roots, int n, const char *name, int px, int rtl, char *path,
     int *file_px, int *factor, int *pad)
{
    return _DtTbFindIcon(roots, n, name, px, rtl, path, 4096, file_px, factor, pad);
}

static void
test_search(const char *fx)
{
    char a[4096], b[4096], path[4096], want[4096];
    snprintf(a, sizeof(a), "%s/a", fx);
    snprintf(b, sizeof(b), "%s/b", fx);
    char *roots[2] = { a, b };
    int f, k, p;

    CHECK(find(roots, 2, "both", 48, 0, path, &f, &k, &p)
          && strstr(path, "/a/24x24/both.png") && f == 24 && k == 2,
          "first root holding the icon wins over a better size later (%s)", path);
    CHECK(find(roots, 2, "only-b", 32, 0, path, &f, &k, &p)
          && strstr(path, "/b/16x16/only-b.png") && k == 2, "later root searched (%s)", path);
    CHECK(!find(roots, 2, "missing", 24, 0, path, &f, &k, &p), "missing icon not found");
    CHECK(!find(roots, 2, "../a/24x24/both", 24, 0, path, &f, &k, &p),
          "path-like names are rejected");
    CHECK(find(roots, 2, "arrow", 24, 1, path, &f, &k, &p)
          && strstr(path, "/b/24x24/arrow-rtl.png"), "right-to-left prefers -rtl (%s)", path);
    CHECK(find(roots, 2, "arrow", 24, 0, path, &f, &k, &p)
          && strstr(path, "/a/24x24/arrow.png"), "left-to-right uses the plain icon");
    CHECK(find(roots, 2, "go-previous", 24, 1, path, &f, &k, &p)
          && strstr(path, "/a/24x24/go-next.png"), "right-to-left mirrors go-previous (%s)", path);
    CHECK(find(roots, 2, "go-next", 24, 1, path, &f, &k, &p)
          && strstr(path, "/a/24x24/go-previous.png"), "right-to-left mirrors go-next");
    CHECK(find(roots, 2, "full", 72, 0, path, &f, &k, &p) && f == 24 && k == 3,
          "72 px from the full set is 24 x3");
    CHECK(find(roots, 2, "full", 36, 0, path, &f, &k, &p) && f == 32 && k == 1 && p == 2,
          "36 px from the full set is 32 centred");
    CHECK(find(roots, 2, "exact", 36, 0, path, &f, &k, &p) && f == 36 && k == 1,
          "an exact-size directory is used when present");

    /* The roots: $CK_TOOLBAR_ICON_DIR, then ~/.dt/icons/toolbar, ... */
    setenv("CK_TOOLBAR_ICON_DIR", a, 1);
    char *r[_DTTB_MAX_ROOTS];
    int n = _DtTbIconRoots(r);
    snprintf(want, sizeof(want), "%s/.dt/icons/toolbar", getenv("HOME"));
    CHECK(n >= 5 && strcmp(r[0], a) == 0 && strcmp(r[1], want) == 0
          && strstr(r[2], "/appconfig/icons/C/toolbar")
          && strcmp(r[n - 2], "/usr/local/share/ck-core/icons/toolbar") == 0
          && strcmp(r[n - 1], "/usr/share/ck-core/icons/toolbar") == 0,
          "search roots in order (%d roots)", n);
    _DtTbFreeRoots(r, n);
    setenv("LANG", "de_DE.UTF-8", 1);
    n = _DtTbIconRoots(r);
    CHECK(n >= 6 && strstr(r[2], "/appconfig/icons/de_DE.UTF-8/toolbar")
          && strstr(r[3], "/appconfig/icons/C/toolbar"), "$LANG root before C");
    _DtTbFreeRoots(r, n);
    setenv("LANG", "../../etc", 1);
    n = _DtTbIconRoots(r);
    int bad = 0;
    for (int i = 0; i < n; i++)
        bad |= strstr(r[i], "etc") != NULL;
    CHECK(!bad, "a LANG with '/' is not used as a path");
    _DtTbFreeRoots(r, n);
    unsetenv("CK_TOOLBAR_ICON_DIR");
    setenv("LANG", "C", 1);
}

static char
classify(const _DtTbImage *img, int x, int y)
{
    const unsigned char *p = img->px + ((size_t)y * img->w + x) * 4;
    if (p[3] == 0)
        return 't';
    if (p[3] != 255)
        return '?';
    if (p[0] == 255 && p[1] == 255 && p[2] == 255)
        return 'w';
    if (p[0] == 0 && p[1] == 0 && p[2] == 0)
        return 'k';
    return '?';
}

static char
pattern(int x, int y)
{
    if (x == 0 && y == 0)
        return 't';
    return (x + y) % 2 ? 'w' : 'k';
}

static int
matches_pattern(const _DtTbImage *img, int factor, int pad)
{
    for (int y = 0; y < img->h; y++) {
        for (int x = 0; x < img->w; x++) {
            int sx = x - pad, sy = y - pad;
            int inside = sx >= 0 && sy >= 0 && sx < (img->w - 2 * pad)
                && sy < (img->h - 2 * pad);
            char want = inside ? pattern(sx / factor, sy / factor) : 't';
            if (classify(img, x, y) != want) {
                printf("     pixel %d,%d is %c, want %c\n", x, y, classify(img, x, y), want);
                return 0;
            }
        }
    }
    return 1;
}

static void
test_decode(const char *fx)
{
    static const char *const files[] = {
        "rgba8.png", "rgba8-stored.png", "rgba16.png", "palette4.png",
    };
    char path[4096];
    _DtTbImage img, fit;

    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        snprintf(path, sizeof(path), "%s/decode/%s", fx, files[i]);
        int rc = _DtTbPngLoadFile(path, &img);
        CHECK(rc == 0 && img.w == 16 && img.h == 16 && matches_pattern(&img, 1, 0),
              "decode %s", files[i]);
        _DtTbImageFree(&img);
    }
    snprintf(path, sizeof(path), "%s/decode/gray8.png", fx);
    int rc = _DtTbPngLoadFile(path, &img);
    int ok = rc == 0;
    for (int y = 0; ok && y < 16; y++)
        for (int x = 0; ok && x < 16; x++)
            ok = classify(&img, x, y) == ((x + y) % 2 ? 'w' : 'k');
    CHECK(ok, "decode gray8.png (opaque)");
    _DtTbImageFree(&img);
    snprintf(path, sizeof(path), "%s/decode/truncated.png", fx);
    CHECK(_DtTbPngLoadFile(path, &img) != 0 && img.px == NULL, "truncated PNG rejected");
    snprintf(path, sizeof(path), "%s/decode/notpng.png", fx);
    CHECK(_DtTbPngLoadFile(path, &img) != 0, "non-PNG rejected");

    /* Nearest-neighbour keeps the one-pixel checkerboard at every factor. */
    snprintf(path, sizeof(path), "%s/decode/rgba8.png", fx);
    _DtTbPngLoadFile(path, &img);
    for (int k = 1; k <= 4; k++) {
        CHECK(_DtTbImageFit(&img, 16 * k, k, 0, &fit) == 0 && matches_pattern(&fit, k, 0),
              "x%d keeps every output pixel of the checkerboard", k);
        _DtTbImageFree(&fit);
    }
    CHECK(_DtTbImageFit(&img, 20, 1, 2, &fit) == 0 && fit.w == 20
          && matches_pattern(&fit, 1, 2), "unscaled and centred with transparent padding");
    _DtTbImageFree(&fit);
    CHECK(_DtTbImageFit(&img, 8, 0, 0, &fit) == 0 && fit.w == 8 && fit.h == 8,
          "reduction below the smallest file gives the target size");
    _DtTbImageFree(&fit);

    /* Compositing. */
    unsigned char rgb[16 * 16 * 3];
    _DtTbImageComposite(&img, 0x808080, 0, rgb);
    CHECK(rgb[0] == 0x80 && rgb[1] == 0x80 && rgb[2] == 0x80,
          "transparent pixel takes the background");
    CHECK(rgb[3] == 255 && rgb[3 * 2] == 0, "opaque pixels keep their colour");
    _DtTbImageComposite(&img, 0x808080, 1, rgb);
    CHECK(rgb[3] == 192 && rgb[3 * 2] == 64 && rgb[0] == 0x80,
          "insensitive: blended halfway toward the background (%d %d)", rgb[3], rgb[6]);
    _DtTbImageFree(&img);
}

int
main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s FIXTURE_DIR\n", argv[0]);
        return 2;
    }
    test_size_rule();
    test_search(argv[1]);
    test_decode(argv[1]);
    printf("%s: %d failure(s)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
