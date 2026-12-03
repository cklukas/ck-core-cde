/*
 * Probe for check-control-image-scale.py.
 *
 * Creates a DtControl busy light (the Front Panel "Busy" control) with a
 * normal image, an alternate (lit) image and one push-animation image, all
 * of the same source size, at the display scale given on the command line.
 * Prints the realized geometry of every pixmap the gadget will draw:
 *
 *   normal WxH alt WxH push WxH
 *
 * Usage: check-control-image-scale SCALE NORMAL.pm ALT.pm PUSH.pm
 */

#include <stdio.h>
#include <stdlib.h>
#include <X11/Intrinsic.h>
#include <X11/Shell.h>
#include <Xm/Xm.h>
#include <Xm/Display.h>
#include <Xm/Form.h>
#include <Dt/Control.h>
#include <Dt/ControlP.h>

static int
pixmap_size(Display *dpy, Pixmap pm, unsigned *w, unsigned *h)
{
	Window root;
	int x, y;
	unsigned bw, depth;

	if (pm == None || pm == XmUNSPECIFIED_PIXMAP)
		return 0;
	return XGetGeometry(dpy, pm, &root, &x, &y, w, h, &bw, &depth) != 0;
}

int
main(int argc, char **argv)
{
	XtAppContext app;
	Display *dpy;
	Widget shell, form, control;
	DtControlGadget g;
	double scale;
	unsigned nw, nh, aw, ah, pw, ph;
	Arg al[8];
	int ac = 0;

	if (argc != 5) {
		fprintf(stderr, "usage: %s SCALE NORMAL ALT PUSH\n", argv[0]);
		return 2;
	}
	scale = strtod(argv[1], NULL);

	XtToolkitInitialize();
	app = XtCreateApplicationContext();
	dpy = XtOpenDisplay(app, NULL, "ctlscale", "CtlScale", NULL, 0,
	                    &(int){1}, argv);
	if (!dpy) {
		fprintf(stderr, "cannot open display\n");
		return 3;
	}
	if (!XmSetDisplayScaleOverride(dpy, scale)) {
		fprintf(stderr, "XmSetDisplayScaleOverride(%g) failed\n", scale);
		return 4;
	}

	shell = XtVaAppCreateShell("ctlscale", "CtlScale",
	                           applicationShellWidgetClass, dpy,
	                           XmNwidth, 200, XmNheight, 100, NULL);
	form = XtVaCreateManagedWidget("form", xmFormWidgetClass, shell, NULL);

	XtSetArg(al[ac], XmNcontrolType, XmCONTROL_BUSY);	ac++;
	XtSetArg(al[ac], XmNimageName, argv[2]);		ac++;
	XtSetArg(al[ac], XmNalternateImage, argv[3]);		ac++;
	control = _DtCreateControl(form, "busy", al, ac);
	XtManageChild(control);
	_DtControlAddPushAnimationImage(control, argv[4], 10);
	XtRealizeWidget(shell);
	XSync(dpy, False);

	g = (DtControlGadget) control;
	if (!pixmap_size(dpy, G_Pixmap(g), &nw, &nh) ||
	    !pixmap_size(dpy, G_AltPix(g), &aw, &ah) ||
	    !pixmap_size(dpy, G_PushPixmaps(g)[0], &pw, &ph)) {
		fprintf(stderr, "an image failed to load\n");
		return 5;
	}
	printf("normal %ux%u alt %ux%u push %ux%u\n", nw, nh, aw, ah, pw, ph);
	return 0;
}
