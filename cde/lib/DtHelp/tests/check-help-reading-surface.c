/*
 * Verify the Help Viewer reading surface: integer HiDPI graphic scaling,
 * text-slot colors for the topic and topic-list areas, and proportional
 * UTF-8 help fonts with monospace kept for literal text.
 */
/* @@PROLOGUE@@ */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <X11/Xlib.h>
#include <X11/Xresource.h>

typedef unsigned long Pixel;
typedef char Boolean;
#define True 1
#define False 0
#define XmRPixel "Pixel"
#define XmNbackground "background"
#define XmNforeground "foreground"
#define XmCBackground "Background"
#define XmCForeground "Foreground"

/* @@EXTRACTED@@ */

static const char *FontResources[] = {
/* @@FONTS@@ */
    nullptr,
};

static void
build_path(const char *const *names, const char *const *classes,
	   XrmName *qn, XrmClass *qc, int *depth)
{
    int i;
    for (i = 0; names[i] != nullptr; i++)
      {
	qn[i] = XrmStringToQuark(names[i]);
	qc[i] = XrmStringToQuark(classes[i]);
      }
    qn[i] = qc[i] = NULLQUARK;
    *depth = i;
}

static Pixel
lookup_pixel(XrmDatabase db, XrmName *qn, XrmClass *qc, int depth,
	     const char *res, const char *cls, int *is_pixel)
{
    XrmRepresentation type;
    XrmValue value = { 0, nullptr };
    Pixel p = 0;

    qn[depth] = XrmStringToQuark(res);
    qc[depth] = XrmStringToQuark(cls);
    qn[depth + 1] = qc[depth + 1] = NULLQUARK;
    *is_pixel = 0;
    if (XrmQGetResource(db, qn, qc, &type, &value))
      {
	if (type == XrmStringToQuark(XmRPixel))
	  {
	    memcpy(&p, value.addr, sizeof(p));
	    *is_pixel = 1;
	  }
      }
    qn[depth] = qc[depth] = NULLQUARK;
    return p;
}

static void
put_pixel(XrmDatabase *db, const char *spec, Pixel p)
{
    XrmValue v;
    v.size = sizeof(Pixel);
    v.addr = (XPointer) &p;
    XrmPutResource(db, spec, XmRPixel, &v);
}

static void
check_media_resolution(void)
{
    assert(HelpMediaResolutionForScale(1.0) == 100);
    assert(HelpMediaResolutionForScale(1.25) == 100);
    assert(HelpMediaResolutionForScale(1.49) == 100);
    assert(HelpMediaResolutionForScale(1.5) == 200);
    assert(HelpMediaResolutionForScale(2.0) == 200);   /* 192 dpi */
    assert(HelpMediaResolutionForScale(2.4) == 200);
    assert(HelpMediaResolutionForScale(2.5) == 300);
    assert(HelpMediaResolutionForScale(3.0) == 300);
    assert(HelpMediaResolutionForScale(50.0) == 800);
    assert(HelpMediaResolutionForScale(NAN) == 100);
    assert(HelpMediaResolutionForScale(-2.0) == 100);
}

/* Path of the help dialog topic area below an XmDialogShell. */
static const char *const kNames[] = {
    "dthelpview", "helpViewer_popup", "helpViewer", "DisplayAreaForm",
    "DisplayArea", nullptr };
static const char *const kClasses[] = {
    "Dthelpview", "XmDialogShell", "DtHelpDialog", "XmForm",
    "XmDrawnButton", nullptr };

static void
check_text_slot_seeding(void)
{
    XrmName qn[16];
    XrmClass qc[16];
    int depth;
    int is_pixel;
    XrmDatabase db = nullptr;

    build_path(kNames, kClasses, qn, qc, &depth);

    /* Session palette as XmColorObj publishes it. */
    put_pixel(&db, "*background", 0x111111);
    put_pixel(&db, "*foreground", 0x222222);
    put_pixel(&db, "*XmDialogShell*background", 0x333333);
    put_pixel(&db, "*XmDialogShell*foreground", 0x444444);
    put_pixel(&db, "*XmText*background", 0x686f82);
    put_pixel(&db, "*XmText*foreground", 0xffffff);

    /* Before: the secondary (dialog) set wins. */
    assert(lookup_pixel(db, qn, qc, depth, XmNbackground, XmCBackground,
			&is_pixel) == 0x333333 && is_pixel);

    assert(SeedTextSlotColor(&db, qn, qc, depth, XmNbackground,
			     XmCBackground));
    assert(SeedTextSlotColor(&db, qn, qc, depth, XmNforeground,
			     XmCForeground));
    assert(qn[depth] == NULLQUARK && qc[depth] == NULLQUARK);

    assert(lookup_pixel(db, qn, qc, depth, XmNbackground, XmCBackground,
			&is_pixel) == 0x686f82 && is_pixel);
    assert(lookup_pixel(db, qn, qc, depth, XmNforeground, XmCForeground,
			&is_pixel) == 0xffffff && is_pixel);

    /* Reseeding after a palette change follows the new text slot. */
    put_pixel(&db, "*XmText*background", 0xf0f0f0);
    assert(SeedTextSlotColor(&db, qn, qc, depth, XmNbackground,
			     XmCBackground));
    assert(lookup_pixel(db, qn, qc, depth, XmNbackground, XmCBackground,
			&is_pixel) == 0xf0f0f0);

    /* A sibling widget elsewhere in the dialog keeps the dialog color. */
    {
	static const char *const n2[] = { "dthelpview", "helpViewer_popup",
	    "helpViewer", "closeButton", nullptr };
	static const char *const c2[] = { "Dthelpview", "XmDialogShell",
	    "DtHelpDialog", "XmPushButton", nullptr };
	XrmName qn2[16];
	XrmClass qc2[16];
	int d2;
	build_path(n2, c2, qn2, qc2, &d2);
	assert(lookup_pixel(db, qn2, qc2, d2, XmNbackground, XmCBackground,
			    &is_pixel) == 0x333333);
    }
    XrmDestroyDatabase(db);

    /* An explicit user string wins and is left alone. */
    db = nullptr;
    put_pixel(&db, "*XmText*background", 0x686f82);
    XrmPutStringResource(&db, "Dthelpview*DisplayArea.background", "white");
    assert(!SeedTextSlotColor(&db, qn, qc, depth, XmNbackground,
			      XmCBackground));
    {
	XrmRepresentation type;
	XrmValue v;
	qn[depth] = XrmStringToQuark(XmNbackground);
	qc[depth] = XrmStringToQuark(XmCBackground);
	qn[depth + 1] = qc[depth + 1] = NULLQUARK;
	assert(XrmQGetResource(db, qn, qc, &type, &v));
	assert(type == XrmStringToQuark("String"));
	assert(strcmp((char *) v.addr, "white") == 0);
	qn[depth] = qc[depth] = NULLQUARK;
    }
    XrmDestroyDatabase(db);

    /* Without a running color server nothing is seeded. */
    db = nullptr;
    XrmPutStringResource(&db, "*XmText*background", "grey");
    put_pixel(&db, "*background", 0x111111);
    assert(!SeedTextSlotColor(&db, qn, qc, depth, XmNbackground,
			      XmCBackground));
    assert(lookup_pixel(db, qn, qc, depth, XmNbackground, XmCBackground,
			&is_pixel) == 0x111111);
    XrmDestroyDatabase(db);

    /* Defensive arguments. */
    assert(!SeedTextSlotColor(nullptr, qn, qc, depth, XmNbackground,
			      XmCBackground));
    db = nullptr;
    assert(!SeedTextSlotColor(&db, qn, qc, depth, XmNbackground,
			      XmCBackground));
}

static const char *
font_for(XrmDatabase db, const char *spacing, const char *size,
	 const char *slant, const char *weight)
{
    XrmName q[8];
    XrmRepresentation type;
    XrmValue v;
    q[0] = XrmStringToQuark(spacing);
    q[1] = XrmStringToQuark(size);
    q[2] = XrmStringToQuark(slant);
    q[3] = XrmStringToQuark(weight);
    q[4] = XrmStringToQuark("sans_serif");
    q[5] = XrmStringToQuark("C");
    q[6] = XrmStringToQuark("UTF-8");
    q[7] = NULLQUARK;
    if (!XrmQGetResource(db, q, q, &type, &v))
	return "";
    return (const char *) v.addr;
}

static void
check_utf8_fonts(void)
{
    XrmDatabase db = nullptr;
    static const char *const sizes[] = { "6", "8", "10", "12", "14" };
    size_t i;

    for (i = 0; FontResources[i] != nullptr; i++)
	XrmPutLineResource(&db, FontResources[i]);

    for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++)
      {
	const char *f;

	f = font_for(db, "p", sizes[i], "roman", "medium");
	assert(strncmp(f, "-dt-interface system-medium-r-", 30) == 0);
	assert(f[strlen(f) - 1] == ':');

	f = font_for(db, "p", sizes[i], "roman", "bold");
	assert(strncmp(f, "-dt-interface system-bold-r-", 28) == 0);

	f = font_for(db, "p", sizes[i], "italic", "medium");
	assert(strncmp(f, "-dt-application-medium-i-normal-sans-", 37) == 0);
	assert(strstr(f, "-p-0-*-*,") != nullptr);
	assert(strstr(f, "-dt-interface system-medium-r-") != nullptr);

	f = font_for(db, "p", sizes[i], "italic", "bold");
	assert(strncmp(f, "-dt-application-bold-i-normal-sans-", 35) == 0);

	f = font_for(db, "m", sizes[i], "roman", "medium");
	assert(strncmp(f, "-dt-interface user-medium-r-", 28) == 0);

	f = font_for(db, "m", sizes[i], "roman", "bold");
	assert(strncmp(f, "-dt-interface user-bold-r-", 26) == 0);
      }

    /* Body text (10) and the default face use the same symbolic size. */
    assert(strstr(font_for(db, "p", "10", "roman", "medium"), "-m*-") != nullptr);
    assert(strstr(font_for(db, "m", "10", "roman", "medium"), "-m*-") != nullptr);
    XrmDestroyDatabase(db);
}

int
main(void)
{
    XrmInitialize();
    check_media_resolution();
    check_text_slot_seeding();
    check_utf8_fonts();
    puts("check-help-reading-surface: ok");
    return 0;
}
