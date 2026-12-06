/*
 * Standalone ASan/UBSan test: dtstyle's Display.c RESOURCE_MANAGER Xft.dpi
 * updater must preserve all existing resources while replacing or appending
 * Xft.dpi:\t<dpi>\n on the root window.
 */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>

static struct {
    Display *display;
    Window root;
} style;

static const char *fake_root_rm;
static char *written_rm;
static size_t written_len;
static int change_prop_calls;

static int
FakeXGetWindowProperty(Display *dpy, Window w, Atom property, long offset,
                       long length, Bool del, Atom req_type,
                       Atom *actual_type, int *actual_format,
                       unsigned long *nitems, unsigned long *bytes_after,
                       unsigned char **prop)
{
    (void)offset; (void)length; (void)del;
    assert(dpy == style.display && w == style.root);
    assert(property == XA_RESOURCE_MANAGER && req_type == XA_STRING);
    *bytes_after = 0;
    if (!fake_root_rm) {
        *actual_type = None;
        *actual_format = 0;
        *nitems = 0;
        *prop = nullptr;
        return Success;
    }
    *actual_type = XA_STRING;
    *actual_format = 8;
    *nitems = strlen(fake_root_rm);
    *prop = (unsigned char *)strdup(fake_root_rm);
    return Success;
}

static int
FakeXChangeProperty(Display *dpy, Window w, Atom property, Atom type,
                    int format, int mode, const unsigned char *data,
                    int nelements)
{
    assert(dpy == style.display && w == style.root);
    assert(property == XA_RESOURCE_MANAGER);
    assert(type == XA_STRING);
    assert(format == 8);
    assert(mode == PropModeReplace);
    assert(nelements >= 0);
    free(written_rm);
    written_rm = (char *)malloc((size_t)nelements + 1);
    assert(written_rm != nullptr);
    memcpy(written_rm, data, (size_t)nelements);
    written_rm[nelements] = '\0';
    written_len = (size_t)nelements;
    change_prop_calls++;
    return 1;
}

static int
FakeXFree(void *p)
{
    free(p);
    return 1;
}

#define XGetWindowProperty FakeXGetWindowProperty
#define XChangeProperty FakeXChangeProperty
#define XFree FakeXFree

/* @@EXTRACTED@@ */

#undef XGetWindowProperty
#undef XChangeProperty
#undef XFree

static void
expect_str(const char *got, const char *want, const char *label)
{
    if (!got || strcmp(got, want) != 0) {
        fprintf(stderr, "FAIL %s:\n  got:  %s\n  want: %s\n",
                label, got ? got : "(null)", want);
        exit(1);
    }
}

int
main(void)
{
    style.display = (Display *)0x1234;
    style.root = (Window)0x5678;

    /* 1. Empty / missing RESOURCE_MANAGER */
    fake_root_rm = nullptr;
    sync_x11_resource_manager_xft_dpi(144);
    assert(change_prop_calls == 1);
    expect_str(written_rm, "Xft.dpi:\t144\n", "missing RESOURCE_MANAGER");

    /* 2. Preserve existing entries and replace existing Xft.dpi */
    fake_root_rm =
        "! user comment\n"
        "*background:\t#b4b4b4\n"
        "*appearanceProfile:\tmodern_dark\n"
        "Xft.antialias:\t1\n"
        "Xft.dpi:\t96\n"
        "Xft.dpi_custom:\tkeep\n"
        "Xft.hinting:\t1\n";
    sync_x11_resource_manager_xft_dpi(192);
    assert(change_prop_calls == 2);
    expect_str(written_rm,
        "! user comment\n"
        "*background:\t#b4b4b4\n"
        "*appearanceProfile:\tmodern_dark\n"
        "Xft.antialias:\t1\n"
        "Xft.dpi_custom:\tkeep\n"
        "Xft.hinting:\t1\n"
        "Xft.dpi:\t192\n",
        "preserve existing resources and replace Xft.dpi");

    /* 3. Strip wildcard, case-insensitive, indented, spaced-colon, and duplicate Xft.dpi lines; handle no trailing newline */
    fake_root_rm =
        "  xft.dpi: 120\n"
        "*Xft.dpi:\t144\n"
        "Xft*dpi: 108\n"
        "*Xft*dpi :\t132\n"
        ".Xft.dpi : 156\n"
        "Xft.dpi_custom: keep\n"
        "*FontList:\tfixed";
    sync_x11_resource_manager_xft_dpi(168);
    assert(change_prop_calls == 3);
    expect_str(written_rm,
        "Xft.dpi_custom: keep\n"
        "*FontList:\tfixed\n"
        "Xft.dpi:\t168\n",
        "strip variants and handle missing trailing newline");

    /* 4. Out-of-range DPI falls back to 96 */
    fake_root_rm = "*foreground:\t#000000\n";
    sync_x11_resource_manager_xft_dpi(0);
    assert(change_prop_calls == 4);
    expect_str(written_rm,
        "*foreground:\t#000000\n"
        "Xft.dpi:\t96\n",
        "invalid zero DPI fallback");

    sync_x11_resource_manager_xft_dpi(9999);
    assert(change_prop_calls == 5);
    expect_str(written_rm,
        "*foreground:\t#000000\n"
        "Xft.dpi:\t96\n",
        "invalid huge DPI fallback");

    free(written_rm);
    printf("check-display-xft-dpi: PASS (5 cases)\n");
    return 0;
}
