/*
 * Standalone ASan/UBSan test: dtstyle's Mouse.c resource lookups must read
 * the live root RESOURCE_MANAGER through a private database and must never
 * replace or destroy the display's resource database.
 *
 * The display database carries the toolkit's colour-set resources such as
 * the ColorObj "*XmDialogShell*background" entry.  Replacing it made Style
 * Manager dialogs created after the Mouse dialog fall back to the primary
 * colour set while the others used the dialog (secondary) set.
 *
 * GetRootResourceManagerDatabase() and DupXrmResourceString() are extracted
 * verbatim from Mouse.c; the Xlib calls that need a server are faked here,
 * the Xrm parser and lookups are the real libX11 ones.
 */
/* @@PROLOGUE@@ */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xresource.h>

static struct {
    Display *display;
    Window root;
} style;

static XrmDatabase fake_display_db;
static const char *fake_root_rm;
static const char *fake_prefs;
static int set_database_calls;

static XrmDatabase
FakeXrmGetDatabase(Display *dpy)
{
    assert(dpy == style.display);
    return fake_display_db;
}

static void
FakeXrmSetDatabase(Display *dpy, XrmDatabase db)
{
    (void)dpy;
    set_database_calls++;
    fake_display_db = db;
}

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
FakeXFree(void *p)
{
    free(p);
    return 1;
}

static char *
XtNewString(const char *s)
{
    return s ? strdup(s) : nullptr;
}

static char *
DupPrefResourceString(const char *resName, const char *resClass)
{
    XrmDatabase db;
    XrmValue value;
    char *type;
    char *result = nullptr;

    if (!fake_prefs)
        return nullptr;
    db = XrmGetStringDatabase(fake_prefs);
    if (db && XrmGetResource(db, resName, resClass, &type, &value) && value.addr)
        result = strdup(value.addr);
    if (db)
        XrmDestroyDatabase(db);
    return result;
}

#define XrmGetDatabase FakeXrmGetDatabase
#define XrmSetDatabase FakeXrmSetDatabase
#define XGetWindowProperty FakeXGetWindowProperty
#define XFree FakeXFree
/* The pre-fix helper parsed the string Xlib cached at XOpenDisplay. */
#define XResourceManagerString(dpy) ((void)(dpy), fake_root_rm)

/* @@EXTRACTED@@ */

#undef XrmGetDatabase
#undef XrmSetDatabase
#undef XGetWindowProperty
#undef XFree

static char *
lookup_display(const char *name, const char *cls)
{
    XrmValue value;
    char *type;
    if (fake_display_db && XrmGetResource(fake_display_db, name, cls, &type, &value))
        return value.addr;
    return nullptr;
}

static void
expect(const char *got, const char *want, const char *what)
{
    if ((got == nullptr) != (want == nullptr) ||
        (got && strcmp(got, want) != 0)) {
        fprintf(stderr, "FAIL: %s: got %s, want %s\n", what,
                got ? got : "(null)", want ? want : "(null)");
        exit(1);
    }
}

int
main(void)
{
    static char dummy_display;
    XrmDatabase original;
    char *v;

    XrmInitialize();
    style.display = (Display *)&dummy_display;
    style.root = (Window)0x2a;

    /* What the toolkit and app-defaults put into the display database. */
    original = XrmGetStringDatabase(
        "*background: #c6c6b2b2a8a8\n"
        "*XmDialogShell*background: #49499292a7a7\n"
        "Dtstyle*dialogOnly: kept\n"
        "Xcursor.size: 24\n");
    fake_display_db = original;

    /* 1: a value saved since startup is read from the live root property. */
    fake_root_rm = "*background: #c6c6b2b2a8a8\nXcursor.size: 48\n";
    fake_prefs = "Xcursor.size: 32\n";
    v = DupXrmResourceString("Xcursor.size", "Xcursor.Size");
    expect(v, "48", "live RESOURCE_MANAGER value");
    free(v);

    /* The display database is untouched: same object, same entries. */
    if (set_database_calls != 0 || fake_display_db != original) {
        fprintf(stderr, "FAIL: display resource database was replaced\n");
        return 1;
    }
    expect(lookup_display("dtstyle.mouseDialog_popup.mouseDialog.background",
                          "Dtstyle.XmDialogShell.XmBulletinBoard.Background"),
           "#49499292a7a7",
           "dialog colour set survives the lookup");
    expect(lookup_display("dtstyle.dialogOnly", "Dtstyle.DialogOnly"), "kept",
           "app-defaults entry survives the lookup");

    /* 2: missing from RESOURCE_MANAGER -> the display database. */
    fake_root_rm = "*background: #c6c6b2b2a8a8\n";
    v = DupXrmResourceString("Xcursor.size", "Xcursor.Size");
    expect(v, "24", "display database fallback");
    free(v);

    /* 3: no root property and nothing in the display database -> prefs. */
    fake_root_rm = nullptr;
    v = DupXrmResourceString("Xcursor.theme", "Xcursor.Theme");
    expect(v, nullptr, "nothing anywhere");
    fake_prefs = "Xcursor.theme: Adwaita\n";
    v = DupXrmResourceString("Xcursor.theme", "Xcursor.Theme");
    expect(v, "Adwaita", "preferences fallback");
    free(v);

    if (set_database_calls != 0 || fake_display_db != original) {
        fprintf(stderr, "FAIL: display resource database was replaced\n");
        return 1;
    }
    XrmDestroyDatabase(original);
    puts("check-display-resource-database: PASS");
    return 0;
}
