/*
 * Probe for check-date-sheet-layout.py.
 *
 * Lays out and draws the calendar sheet date (month over day number) the
 * way the Front Panel date control and dtcm's minimized icon do, for a
 * sheet image of BASE pixels drawn at an integer SCALE, and checks the
 * result from the pixels actually drawn:
 *
 *   - both lines lie inside the paper text area, clear of the curled corner;
 *   - the top margin (rings to month) equals the bottom margin (day to the
 *     bottom edge) within one pixel per scale step;
 *   - each line is centred horizontally within one pixel per scale step;
 *   - the day number has the same size on every day of the month;
 *   - the layout's ink rectangles match the drawn ink.
 *
 * Prints "geometry BASE box X Y W H curl X Y W H" at scale 1 (for the
 * image cross-check in the Python driver), one summary line per month and
 * "FAIL ..." lines for every violated check.
 *
 * Usage: check-date-sheet-layout BASE SCALE
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <X11/Intrinsic.h>
#include <X11/Shell.h>
#include <Xm/Xm.h>
#include <Xm/Display.h>
#include <Xm/Form.h>
#include <Dt/ControlP.h>

static int failures;
/* Detect anti-aliased thin Xft glyph stems (e.g. 'l' in "Jul" at 96 DPI 1x)
 * against the solid white (255) test background. */
static int ink_threshold = 200;

static void
fail(const char *what, const char *mon, const char *day, int a, int b)
{
	printf("FAIL %s: %s %s (%d vs %d)\n", what, mon, day, a, b);
	failures++;
}

/* Bounding box of dark pixels in rows [y0, y1) of the image. */
static int
ink_rows(XImage *im, int w, int y0, int y1, XRectangle *r)
{
	int minx = w, miny = y1, maxx = -1, maxy = -1;

	for (int y = y0; y < y1; y++)
		for (int x = 0; x < w; x++) {
			unsigned long p = XGetPixel(im, x, y);
			int g = (int)((p >> 8) & 0xff);
			if (g < ink_threshold) {
				if (x < minx) minx = x;
				if (x > maxx) maxx = x;
				if (y < miny) miny = y;
				if (y > maxy) maxy = y;
			}
		}
	if (maxx < 0)
		return 0;
	r->x = (short)minx;
	r->y = (short)miny;
	r->width = (unsigned short)(maxx - minx + 1);
	r->height = (unsigned short)(maxy - miny + 1);
	return 1;
}

static int
near(int a, int b, int tol)
{
	return abs(a - b) <= tol;
}

int
main(int argc, char **argv)
{
	static const char *months[] = { "Jan", "Feb", "Mar", "Apr", "May",
		"Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
	XtAppContext app;
	Display *dpy;
	Widget shell, form;
	int base, scale, size;
	int day_h = -1;

	if (argc != 3) {
		fprintf(stderr, "usage: %s BASE SCALE\n", argv[0]);
		return 2;
	}
	base = atoi(argv[1]);
	scale = atoi(argv[2]);
	size = base * scale;
	if (getenv("DS_THRESH"))
		ink_threshold = atoi(getenv("DS_THRESH"));

	XtToolkitInitialize();
	app = XtCreateApplicationContext();
	dpy = XtOpenDisplay(app, NULL, "datesheet", "DateSheet", NULL, 0,
	                    &(int){1}, argv);
	if (!dpy) {
		fprintf(stderr, "cannot open display\n");
		return 3;
	}
	XmSetDisplayScaleOverride(dpy, scale);
	shell = XtVaAppCreateShell("datesheet", "DateSheet",
	                           applicationShellWidgetClass, dpy,
	                           XmNwidth, 100, XmNheight, 100, NULL);
	form = XtVaCreateManagedWidget("form", xmFormWidgetClass, shell, NULL);
	XtRealizeWidget(shell);

	int depth = DefaultDepth(dpy, DefaultScreen(dpy));
	Pixmap pm = XCreatePixmap(dpy, XtWindow(form), size, size, depth);
	GC gc = XCreateGC(dpy, pm, 0, NULL);
	int tol = scale;	/* one source pixel */

	for (int m = 0; m < 12; m++) {
		int top_m = 0, bot_m = 0, ctop = 0, cbot = 0;
		for (int d = 1; d <= 31; d++) {
			char day[8];
			snprintf(day, sizeof(day), "%d", d);
			XmString mx = XmStringCreateLocalized((char *)months[m]);
			XmString dx = XmStringCreateLocalized(day);
			_DtDateSheetLayout lay;

			if (!_DtDateSheetLayoutCreate(form, size, size, mx, dx,
			                              &lay)) {
				fail("layout", months[m], day, 0, 0);
				XmStringFree(mx);
				XmStringFree(dx);
				continue;
			}
			if (m == 0 && d == 1 && scale == 1)
				printf("geometry %d box %d %d %d %d curl %d %d %d %d\n",
				       base, lay.box.x, lay.box.y, lay.box.width,
				       lay.box.height, lay.curl.x, lay.curl.y,
				       lay.curl.width, lay.curl.height);

			/* Draw black on white, unclipped beyond the image. */
			XRectangle all = { 0, 0, (unsigned short)size,
			                   (unsigned short)size };
			XSetForeground(dpy, gc, WhitePixel(dpy, DefaultScreen(dpy)));
			XFillRectangle(dpy, pm, gc, 0, 0, size, size);
			XSetForeground(dpy, gc, BlackPixel(dpy, DefaultScreen(dpy)));
			_DtDateSheetLayoutDraw(dpy, pm, gc, 0, 0, mx, dx, &lay, &all);
			XImage *im = XGetImage(dpy, pm, 0, 0, size, size,
			                       AllPlanes, ZPixmap);

			/* Split the lines at the computed gap. */
			int split = (lay.month_ink.y + lay.month_ink.height +
			             lay.day_ink.y) / 2;
			XRectangle mi, di;
			int bx0 = lay.box.x, by0 = lay.box.y;
			int bx1 = bx0 + lay.box.width, by1 = by0 + lay.box.height;

			if (!ink_rows(im, size, 0, split, &mi) ||
			    !ink_rows(im, size, split, size, &di)) {
				fail("no ink", months[m], day, 0, 0);
				goto next;
			}

			/* Inside the paper, off its edges and the curl. */
			if (mi.x < bx0 + 1 || mi.x + mi.width > bx1 - 1 ||
			    mi.y < by0 + 1)
				fail("month outside paper", months[m], day,
				     mi.x, mi.y);
			if (di.x < bx0 + 1 || di.x + di.width > bx1 - 1 ||
			    di.y + di.height > by1 - 1)
				fail("day outside paper", months[m], day,
				     di.x, di.y + di.height);
			if (di.y + di.height > lay.curl.y - 1 &&
			    di.x + di.width > lay.curl.x - 1)
				fail("day touches curl", months[m], day,
				     di.x + di.width, di.y + di.height);

			/* Even top and bottom margins, centred lines. */
			ctop = lay.month_ink.y - by0;
			cbot = by1 - (lay.day_ink.y + lay.day_ink.height);
			top_m = mi.y - by0;
			bot_m = by1 - (di.y + di.height);
			if (!near(top_m, bot_m, tol))
				fail("top/bottom margin", months[m], day,
				     top_m, bot_m);
			if (top_m < 2 * scale)
				fail("top margin too small", months[m], day,
				     top_m, 2 * scale);
			if (!near(mi.x - bx0, bx1 - (mi.x + mi.width), tol + 1))
				fail("month not centred", months[m], day,
				     mi.x - bx0, bx1 - (mi.x + mi.width));
			if (!near(di.x - bx0, bx1 - (di.x + di.width), tol + 1))
				fail("day not centred", months[m], day,
				     di.x - bx0, bx1 - (di.x + di.width));

			/* The month line must not crowd the day. */
			if (di.y - (mi.y + mi.height) < scale)
				fail("lines touch", months[m], day,
				     mi.y + mi.height, di.y);

			/* One day size all month long. */
			if (day_h < 0)
				day_h = di.height;
			else if (!near((int)di.height, day_h, 1))
				fail("day size varies", months[m], day,
				     di.height, day_h);

			/* Computed ink agrees with drawn ink. */
			if (!near(mi.y, lay.month_ink.y, 1))
				fail("computed month top", months[m], day,
				     lay.month_ink.y, mi.y);
			if (!near(di.y + di.height,
			          lay.day_ink.y + lay.day_ink.height, 1))
				fail("computed day bottom", months[m], day,
				     lay.day_ink.y + lay.day_ink.height,
				     di.y + di.height);
next:
			XDestroyImage(im);
			_DtDateSheetLayoutFree(&lay);
			XmStringFree(mx);
			XmStringFree(dx);
		}
		printf("%s: margins top %d bottom %d (layout %d %d) day height %d\n",
		       months[m], top_m, bot_m, ctop, cbot, day_h);
	}
	return failures ? 1 : 0;
}
