/*
 * Probe for check-help-live-scale.py.
 *
 * Verifies that DtHelpDialog / DtHelpDispAreaStruct resolves scalable Xft
 * fonts at Motif's live widget DPI and rescales body text metrics, heading
 * metrics, string escapement width, and media_resolution across live
 * XmSetDisplayScaleOverride(1.0 -> 2.0 -> 1.0) transitions, and unregisters
 * cleanly on destroy.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <X11/Intrinsic.h>
#include <X11/Shell.h>
#include <X11/Xresource.h>
#include <Xm/Xm.h>
#include <Xm/Display.h>
#include <Dt/HelpDialog.h>
#include <Dt/HelpDialogP.h>
#include <DtI/DisplayAreaP.h>
#include <DtI/FontAttrI.h>
#include <DtI/FontI.h>
#include "XInterfaceI.h"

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

static _DtCvUnit
measure_sample_width(DtHelpDispAreaStruct *pDAS, long font_idx, const char *text)
{
	_DtCvStringInfo info;
	memset(&info, 0, sizeof(info));
	info.string = (void *)text;
	info.byte_len = (int)strlen(text);
	info.wc = 0;
	info.font_ptr = (_DtCvPointer)font_idx;
	return _DtHelpDAGetStrWidth((_DtCvPointer)pDAS, _DtCvSTRING_TYPE,
				    (_DtCvPointer)&info);
}

static Dimension
measure_volume_label_height(Widget volLabel)
{
	XmFontList fl = NULL;
	XmString ls = NULL;
	Dimension w = 0, h = 0;

	if (!volLabel)
		return 0;
	XtVaGetValues(volLabel, XmNfontList, &fl, XmNlabelString, &ls, NULL);
	if (fl && ls)
		XmStringExtent(fl, ls, &w, &h);
	if (ls)
		XmStringFree(ls);
	return h;
}

int
main(int argc, char **argv)
{
	XtAppContext app;
	Display *dpy;
	Widget shell, helpDlg;
	DtHelpDialogWidget hw;
	DtHelpDispAreaStruct *pDAS;
	XrmDatabase db;
	Arg al[8];
	int ac = 0;
	const char *vol_path = "/usr/dt/appconfig/help/C/Filemgr.sdl";
	Boolean has_volume = (access(vol_path, R_OK) == 0) ? True : False;

	XtToolkitInitialize();
	app = XtCreateApplicationContext();
	dpy = XtOpenDisplay(app, NULL, "helpscale", "HelpScale", NULL, 0,
			    &argc, argv);
	if (!dpy) {
		fprintf(stderr, "cannot open display\n");
		return 2;
	}
	if (!XmSetDisplayScaleOverride(dpy, 1.0)) {
		fprintf(stderr, "XmSetDisplayScaleOverride(1.0) failed\n");
		return 3;
	}

	db = XtDatabase(dpy);
	XrmPutLineResource(&db, "*renderTable: variable");
	XrmPutLineResource(&db, "*renderTable.variable.fontType: FONT_IS_XFT");
	XrmPutLineResource(&db, "*renderTable.variable.fontName: sans-serif");
	XrmPutLineResource(&db, "*renderTable.variable.fontSize: 10");
	XrmPutLineResource(&db, "*labelRenderTable: variable");
	XrmPutLineResource(&db, "*labelRenderTable.variable.fontType: FONT_IS_XFT");
	XrmPutLineResource(&db, "*labelRenderTable.variable.fontName: sans-serif");
	XrmPutLineResource(&db, "*labelRenderTable.variable.fontSize: 10");

	shell = XtVaAppCreateShell("helpscale", "HelpScale",
				   applicationShellWidgetClass, dpy,
				   XmNwidth, 640, XmNheight, 480, NULL);

	ac = 0;
	if (has_volume) {
		XtSetArg(al[ac], DtNhelpType, DtHELP_TYPE_TOPIC); ac++;
		XtSetArg(al[ac], DtNhelpVolume, (XtArgVal)vol_path); ac++;
		XtSetArg(al[ac], DtNlocationId, "_hometopic"); ac++;
	} else {
		XtSetArg(al[ac], DtNhelpType, DtHELP_TYPE_STRING); ac++;
		XtSetArg(al[ac], DtNstringData,
			 "CK-Core Common Desktop Environment 3.0.0\n"
			 "File Manager Help body text for HiDPI scaling verification.\n"); ac++;
	}
	helpDlg = DtCreateHelpDialog(shell, "helpDialog", al, ac);
	XtManageChild(helpDlg);
	XtRealizeWidget(shell);
	drain_events(app, dpy);

	hw = (DtHelpDialogWidget)helpDlg;
	pDAS = (DtHelpDispAreaStruct *)hw->help_dialog.help.pDisplayArea;
	if (!pDAS) {
		fprintf(stderr, "pDisplayArea is NULL\n");
		return 4;
	}

	long defIdx = __DtHelpDefaultFontIndexGet(pDAS);
	if (!__DtHelpFontIsXft(defIdx)) {
		fprintf(stderr, "expected Xft default font index, got %ld\n", defIdx);
		return 5;
	}

	/* Also resolve a bold 14pt heading font through _DtHelpDAResolveFont. */
	_DtHelpFontHints hints;
	_DtHelpCeCopyDefFontAttrList(&hints);
	hints.pointsz = 14;
	hints.weight = _DtHelpFontWeightBold;
	_DtCvPointer headFontPtr = NULL;
	_DtHelpDAResolveFont((_DtCvPointer)pDAS, "C", "UTF-8", hints, &headFontPtr);
	long headIdx = (long)headFontPtr;
	if (!__DtHelpFontIsXft(headIdx)) {
		fprintf(stderr, "expected Xft heading font index, got %ld\n", headIdx);
		return 6;
	}

	const char *sample = "File Manager Help 3.0.0";
	int lineH_1x = pDAS->lineHeight;
	int asc_1x = pDAS->fontAscent;
	unsigned short res_1x = pDAS->media_resolution;
	_DtCvUnit strW_1x = measure_sample_width(pDAS, defIdx, sample);
	_DtCvUnit headAsc_1x = 0, headDesc_1x = 0;
	__DtHelpFontMetrics(pDAS->font_info, headIdx, &headAsc_1x, &headDesc_1x,
			    NULL, NULL, NULL);
	Dimension volH_1x = has_volume
		? measure_volume_label_height(hw->help_dialog.browser.volumeLabel)
		: 0;

	printf("1x: res=%u lineH=%d asc=%d strW=%d headAsc=%d headDesc=%d volH=%u\n",
	       res_1x, lineH_1x, asc_1x, strW_1x, headAsc_1x, headDesc_1x, volH_1x);

	if (res_1x != 100 || lineH_1x <= 0 || asc_1x <= 0 || strW_1x <= 0 || headAsc_1x <= asc_1x ||
	    (has_volume && volH_1x == 0)) {
		fprintf(stderr, "unexpected 1x metrics\n");
		return 7;
	}

	/* Live scale transition 1.0 -> 2.0 (192 DPI). */
	if (!XmSetDisplayScaleOverride(dpy, 2.0)) {
		fprintf(stderr, "XmSetDisplayScaleOverride(2.0) failed\n");
		return 8;
	}
	drain_events(app, dpy);

	int lineH_2x = pDAS->lineHeight;
	int asc_2x = pDAS->fontAscent;
	unsigned short res_2x = pDAS->media_resolution;
	_DtCvUnit strW_2x = measure_sample_width(pDAS, defIdx, sample);
	_DtCvUnit headAsc_2x = 0, headDesc_2x = 0;
	__DtHelpFontMetrics(pDAS->font_info, headIdx, &headAsc_2x, &headDesc_2x,
			    NULL, NULL, NULL);
	Dimension volH_2x = has_volume
		? measure_volume_label_height(hw->help_dialog.browser.volumeLabel)
		: 0;

	printf("2x: res=%u lineH=%d asc=%d strW=%d headAsc=%d headDesc=%d volH=%u\n",
	       res_2x, lineH_2x, asc_2x, strW_2x, headAsc_2x, headDesc_2x, volH_2x);

	if (res_2x != 200) {
		fprintf(stderr, "expected media_resolution=200 at 2x, got %u\n", res_2x);
		return 9;
	}
	if (asc_2x < (asc_1x * 16) / 10 || lineH_2x < (lineH_1x * 16) / 10) {
		fprintf(stderr, "body font metrics did not scale ~2x: asc %d->%d lineH %d->%d\n",
			asc_1x, asc_2x, lineH_1x, lineH_2x);
		return 10;
	}
	if (strW_2x < (strW_1x * 16) / 10) {
		fprintf(stderr, "string width did not scale ~2x: %d->%d\n", strW_1x, strW_2x);
		return 11;
	}
	if (headAsc_2x < (headAsc_1x * 16) / 10) {
		fprintf(stderr, "heading ascent did not scale ~2x: %d->%d\n",
			headAsc_1x, headAsc_2x);
		return 12;
	}
	if (has_volume && volH_2x < (volH_1x * 16) / 10) {
		fprintf(stderr, "volumeLabel height did not scale ~2x: %u->%u\n",
			volH_1x, volH_2x);
		return 15;
	}

	/* Live scale transition 2.0 -> 1.0 (96 DPI). */
	if (!XmSetDisplayScaleOverride(dpy, 1.0)) {
		fprintf(stderr, "XmSetDisplayScaleOverride(1.0) return failed\n");
		return 13;
	}
	drain_events(app, dpy);

	int lineH_back = pDAS->lineHeight;
	int asc_back = pDAS->fontAscent;
	unsigned short res_back = pDAS->media_resolution;
	_DtCvUnit strW_back = measure_sample_width(pDAS, defIdx, sample);
	_DtCvUnit headAsc_back = 0, headDesc_back = 0;
	__DtHelpFontMetrics(pDAS->font_info, headIdx, &headAsc_back, &headDesc_back,
			    NULL, NULL, NULL);
	Dimension volH_back = has_volume
		? measure_volume_label_height(hw->help_dialog.browser.volumeLabel)
		: 0;

	printf("1x-back: res=%u lineH=%d asc=%d strW=%d headAsc=%d headDesc=%d volH=%u\n",
	       res_back, lineH_back, asc_back, strW_back, headAsc_back, headDesc_back, volH_back);

	if (res_back != 100 || asc_back != asc_1x || lineH_back != lineH_1x ||
	    strW_back != strW_1x || headAsc_back != headAsc_1x ||
	    (has_volume && volH_back != volH_1x)) {
		fprintf(stderr, "metrics did not restore to 1x baseline\n");
		return 14;
	}

	/* Verify clean destroy and no dangling scale-change callbacks. */
	XtDestroyWidget(shell);
	drain_events(app, dpy);
	(void)XmSetDisplayScaleOverride(dpy, 2.0);
	drain_events(app, dpy);

	XtCloseDisplay(dpy);
	XtDestroyApplicationContext(app);
	return 0;
}
