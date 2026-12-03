#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../InitialSize.h"

static void test_hidpi_file_manager(void)
{
    DtfileInitialSizeInput in = {
        .item_count = 26,
        .is_toolbox = 0,
        .show_shelf = 1,
        .show_iconic_path = 1,
        .show_current_dir = 1,
        .show_status_line = 1,
        .scale = 2.0,
        .screen_w = 3840,
        .screen_h = 2400,
        .default_w = DTFILE_DEFAULT_DIR_WIDTH,
        .default_h = DTFILE_DEFAULT_DIR_HEIGHT,
    };
    int w = 0, h = 0;
    DtfileComputeInitialWindowSize(&in, &w, &h);
    /* Must leave generous room for files (well above 400px!) and never be fullscreen */
    assert(w >= 1100 && w <= (int)(3840 * 0.58 + 1));
    assert(h >= 900 && h <= (int)(2400 * 0.62 + 1));
}

static void test_hidpi_app_manager_17_items(void)
{
    DtfileInitialSizeInput in = {
        .item_count = 17,
        .is_toolbox = 1,
        .show_shelf = 0,
        .show_iconic_path = 0,
        .show_current_dir = 0,
        .show_status_line = 1,
        .scale = 2.0,
        .screen_w = 3840,
        .screen_h = 2400,
        .default_w = DTFILE_DEFAULT_TOOL_WIDTH,
        .default_h = DTFILE_DEFAULT_TOOL_HEIGHT,
    };
    int w = 0, h = 0;
    DtfileComputeInitialWindowSize(&in, &w, &h);
    /* Fits 17 items in a 5x4 grid (~1496x908), comfortably under 58%x62% */
    assert(w >= 1200 && w <= 1840);
    assert(h >= 800 && h <= 1200);
}

static void test_huge_directory_clamped_below_fullscreen(void)
{
    DtfileInitialSizeInput in = {
        .item_count = 64,
        .is_toolbox = 0,
        .show_shelf = 1,
        .show_iconic_path = 1,
        .show_current_dir = 1,
        .show_status_line = 1,
        .scale = 1.0,
        .screen_w = 1920,
        .screen_h = 1080,
        .default_w = DTFILE_DEFAULT_DIR_WIDTH,
        .default_h = DTFILE_DEFAULT_DIR_HEIGHT,
    };
    int w = 0, h = 0;
    DtfileComputeInitialWindowSize(&in, &w, &h);
    assert(w <= 920 && w <= (int)(1920 * 0.58 + 1));
    assert(h <= 720 && h <= (int)(1080 * 0.62 + 1));
    assert(w >= 460 && h >= 480);
}

static void test_custom_resource_preserved(void)
{
    DtfileInitialSizeInput in = {
        .item_count = 20,
        .is_toolbox = 0,
        .show_shelf = 1,
        .show_iconic_path = 1,
        .show_current_dir = 1,
        .show_status_line = 1,
        .scale = 2.0,
        .screen_w = 3840,
        .screen_h = 2400,
        .default_w = 888,
        .default_h = 666,
    };
    int w = 0, h = 0;
    DtfileComputeInitialWindowSize(&in, &w, &h);
    assert(w == 888 && h == 666);
}

static void test_count_visible_items_capped(void)
{
    const char *tmp = getenv("TMPDIR");
    if (!tmp || !tmp[0]) tmp = ".";
    char tmpl[512];
    snprintf(tmpl, sizeof(tmpl), "%s/dtfile-size-test-XXXXXX", tmp);
    char *dir = mkdtemp(tmpl);
    assert(dir != NULL);

    char path[600];
    for (int i = 0; i < 10; ++i) {
        snprintf(path, sizeof(path), "%s/item_%d", dir, i);
        FILE *f = fopen(path, "w");
        assert(f != NULL);
        fclose(f);
    }
    snprintf(path, sizeof(path), "%s/.hidden", dir);
    FILE *hf = fopen(path, "w");
    assert(hf != NULL);
    fclose(hf);

    assert(DtfileCountVisibleItemsCapped(dir, 0, 64) == 10);
    assert(DtfileCountVisibleItemsCapped(dir, 1, 64) == 11);
    assert(DtfileCountVisibleItemsCapped(dir, 0, 5) == 5);

    for (int i = 0; i < 10; ++i) {
        snprintf(path, sizeof(path), "%s/item_%d", dir, i);
        unlink(path);
    }
    snprintf(path, sizeof(path), "%s/.hidden", dir);
    unlink(path);
    rmdir(dir);
}

int main(void)
{
    test_hidpi_file_manager();
    test_hidpi_app_manager_17_items();
    test_huge_directory_clamped_below_fullscreen();
    test_custom_resource_preserved();
    test_count_visible_items_capped();
    printf("check-initial-size: all checks passed\n");
    return 0;
}
