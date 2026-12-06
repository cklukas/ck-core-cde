/*
 * Probe for check-icon-live-scale.py.
 *
 * Verifies that DtIconGadget (both normal DtCreateIcon and _DtDuplicateIcon
 * used by dtfile) rescales its Xft font list, cached string extents
 * (G_StringWidth / G_StringHeight), and gadget geometry live when the display
 * scale changes via XmSetDisplayScaleOverride(1.0 -> 2.0 -> 1.0).
 */

#include <stdio.h>
#include <stdlib.h>
#include <X11/Intrinsic.h>
#include <X11/Shell.h>
#include <Xm/Xm.h>
#include <Xm/Display.h>
#include <Xm/DrawingA.h>
#include <Dt/Icon.h>
#include <Dt/IconP.h>
#include <Dt/MacrosP.h>

extern Widget _DtDuplicateIcon(Widget parent, Widget widget, XmString string,
                               String pixmap, XtPointer user_data,
                               Boolean underline);

static XmRenderTable
create_xft_render_table(Widget w)
{
	Arg args[4];
	int n = 0;
	XmRendition rend;
	XmRenderTable rt;

	XtSetArg(args[n], XmNfontType, XmFONT_IS_XFT); n++;
	XtSetArg(args[n], XmNfontName, "DejaVu Sans"); n++;
	XtSetArg(args[n], XmNfontSize, 10); n++;
	rend = XmRenditionCreate(w, XmFONTLIST_DEFAULT_TAG, args, n);
	if (!rend)
		return NULL;
	rt = XmRenderTableAddRenditions(NULL, &rend, 1, XmMERGE_NEW);
	XmRenditionFree(rend);
	return rt;
}

static void
drain_events(XtAppContext app, Display *dpy)
{
	XEvent ev;
	XSync(dpy, False);
	while (XtAppPending(app) & XtIMXEvent) {
		XtAppNextEvent(app, &ev);
		XtDispatchEvent(&ev);
	}
}

int
main(int argc, char **argv)
{
	XtAppContext app;
	Display *dpy;
	Widget shell, form, icon1, icon2;
	DtIconGadget g1, g2;
	XmRenderTable rt;
	XmString s1, s2;
	Arg al[8];
	int ac = 0;
	Dimension w1_1x, h1_1x, gw1_1x, gh1_1x, pmw1_1x, pmh1_1x;
	Dimension w2_1x, h2_1x, gw2_1x, gh2_1x;
	Dimension w1_2x, h1_2x, gw1_2x, gh1_2x, pmw1_2x, pmh1_2x;
	Dimension w2_2x, h2_2x, gw2_2x, gh2_2x;
	Dimension w1_back, h1_back, w2_back, h2_back, pmw1_back, pmh1_back;
	const char *image_path = NULL;

	XtToolkitInitialize();
	app = XtCreateApplicationContext();
	dpy = XtOpenDisplay(app, NULL, "iconscale", "IconScale", NULL, 0,
	                    &argc, argv);
	if (!dpy) {
		fprintf(stderr, "cannot open display\n");
		return 2;
	}
	if (argc > 1 && argv[1] && argv[1][0] != '\0')
		image_path = argv[1];
	if (!XmSetDisplayScaleOverride(dpy, 1.0)) {
		fprintf(stderr, "XmSetDisplayScaleOverride(1.0) failed\n");
		return 3;
	}

	shell = XtVaAppCreateShell("iconscale", "IconScale",
	                           applicationShellWidgetClass, dpy,
	                           XmNwidth, 400, XmNheight, 200, NULL);
	form = XtVaCreateManagedWidget("board", xmDrawingAreaWidgetClass, shell,
	                               XmNwidth, 400, XmNheight, 200, NULL);

	rt = create_xft_render_table(form);
	if (!rt) {
		fprintf(stderr, "create_xft_render_table failed\n");
		return 4;
	}

	s1 = XmStringCreateLocalized("File Manager");
	XtSetArg(al[ac], XmNfontList, rt); ac++;
	XtSetArg(al[ac], XmNstring, s1); ac++;
	XtSetArg(al[ac], XmNrecomputeSize, True); ac++;
	if (image_path != NULL) {
		XtSetArg(al[ac], XmNimageName, (String)image_path); ac++;
	}
	icon1 = _DtCreateIcon(form, "icon1", al, ac);
	XtManageChild(icon1);
	XmStringFree(s1);
	XmRenderTableFree(rt);

	s2 = XmStringCreateLocalized("Documents");
	icon2 = _DtDuplicateIcon(form, icon1, s2, NULL, NULL, False);
	XtManageChild(icon2);
	XmStringFree(s2);

	XtRealizeWidget(shell);
	drain_events(app, dpy);

	g1 = (DtIconGadget)icon1;
	g2 = (DtIconGadget)icon2;

	w1_1x = G_StringWidth(g1);
	h1_1x = G_StringHeight(g1);
	gw1_1x = G_Width(g1);
	gh1_1x = G_Height(g1);
	pmw1_1x = G_PixmapWidth(g1);
	pmh1_1x = G_PixmapHeight(g1);

	w2_1x = G_StringWidth(g2);
	h2_1x = G_StringHeight(g2);
	gw2_1x = G_Width(g2);
	gh2_1x = G_Height(g2);

	printf("1x icon1 str=%ux%u pm=%ux%u geom=%ux%u icon2 str=%ux%u geom=%ux%u\n",
	       w1_1x, h1_1x, pmw1_1x, pmh1_1x, gw1_1x, gh1_1x,
	       w2_1x, h2_1x, gw2_1x, gh2_1x);

	if (w1_1x == 0 || h1_1x == 0 || w2_1x == 0 || h2_1x == 0) {
		fprintf(stderr, "zero string extent at 1x\n");
		return 5;
	}
	if (image_path != NULL && (pmw1_1x == 0 || pmh1_1x == 0)) {
		fprintf(stderr, "zero pixmap extent at 1x\n");
		return 5;
	}

	if (!XmSetDisplayScaleOverride(dpy, 2.0)) {
		fprintf(stderr, "XmSetDisplayScaleOverride(2.0) failed\n");
		return 6;
	}
	drain_events(app, dpy);

	w1_2x = G_StringWidth(g1);
	h1_2x = G_StringHeight(g1);
	gw1_2x = G_Width(g1);
	gh1_2x = G_Height(g1);
	pmw1_2x = G_PixmapWidth(g1);
	pmh1_2x = G_PixmapHeight(g1);

	w2_2x = G_StringWidth(g2);
	h2_2x = G_StringHeight(g2);
	gw2_2x = G_Width(g2);
	gh2_2x = G_Height(g2);

	printf("2x icon1 str=%ux%u pm=%ux%u geom=%ux%u icon2 str=%ux%u geom=%ux%u\n",
	       w1_2x, h1_2x, pmw1_2x, pmh1_2x, gw1_2x, gh1_2x,
	       w2_2x, h2_2x, gw2_2x, gh2_2x);

	if (w1_2x < (Dimension)(w1_1x * 1.6) || h1_2x < (Dimension)(h1_1x * 1.6) ||
	    gh1_2x <= gh1_1x) {
		fprintf(stderr, "icon1 did not scale up at 2x\n");
		return 7;
	}
	if (image_path != NULL &&
	    (pmw1_2x < (Dimension)(pmw1_1x * 1.6) || pmh1_2x < (Dimension)(pmh1_1x * 1.6))) {
		fprintf(stderr, "icon1 pixmap did not scale up at 2x\n");
		return 7;
	}
	if (w2_2x < (Dimension)(w2_1x * 1.6) || h2_2x < (Dimension)(h2_1x * 1.6) ||
	    gh2_2x <= gh2_1x) {
		fprintf(stderr, "icon2 (_DtDuplicateIcon) did not scale up at 2x\n");
		return 8;
	}

	if (!XmSetDisplayScaleOverride(dpy, 1.0)) {
		fprintf(stderr, "XmSetDisplayScaleOverride(1.0 back) failed\n");
		return 9;
	}
	drain_events(app, dpy);

	w1_back = G_StringWidth(g1);
	h1_back = G_StringHeight(g1);
	pmw1_back = G_PixmapWidth(g1);
	pmh1_back = G_PixmapHeight(g1);
	w2_back = G_StringWidth(g2);
	h2_back = G_StringHeight(g2);

	printf("back1x icon1 str=%ux%u pm=%ux%u icon2 str=%ux%u\n",
	       w1_back, h1_back, pmw1_back, pmh1_back, w2_back, h2_back);

	if (abs((int)w1_back - (int)w1_1x) > 2 || abs((int)h1_back - (int)h1_1x) > 2 ||
	    abs((int)w2_back - (int)w2_1x) > 2 || abs((int)h2_back - (int)h2_1x) > 2) {
		fprintf(stderr, "icons did not return to 1x metrics\n");
		return 10;
	}
	if (image_path != NULL &&
	    (abs((int)pmw1_back - (int)pmw1_1x) > 2 || abs((int)pmh1_back - (int)pmh1_1x) > 2)) {
		fprintf(stderr, "icon1 pixmap did not return to 1x metrics\n");
		return 10;
	}

	XtDestroyWidget(shell);
	return 0;
}
