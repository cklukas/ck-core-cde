/*
 * Probe for check-editor-hscrollbar.py.
 *
 * Creates a DtEditor in a fixed-size shell and walks it through content,
 * word-wrap and size changes.  After each step it lets pending events and
 * timeouts run and prints whether the edit area's horizontal scroll bar is
 * managed (shown):
 *
 *   <step> shown|hidden|none
 *
 * "none" means the editor has no horizontal scroll bar at all (created with
 * DtNscrollHorizontal False, as dtmail's compose window does).
 *
 * Usage: check-editor-hscrollbar
 */

#include <stdio.h>
#include <string.h>
#include <X11/Intrinsic.h>
#include <X11/Shell.h>
#include <Xm/Xm.h>
#include <Xm/Form.h>
#include <Xm/ScrolledW.h>
#include <Dt/Editor.h>
#include <Dt/EditorP.h>

static XtAppContext app;
static Display *dpy;

static void
settle(void)
{
	for (int round = 0; round < 20; ++round) {
		XSync(dpy, False);
		while (XtAppPending(app))
			XtAppProcessEvent(app, XtIMAll);
	}
}

static const char *
hbar_state(Widget editor)
{
	Widget text = ((DtEditorWidget) editor)->editor.text;
	Widget hsb = NULL;

	XtVaGetValues(XtParent(text), XmNhorizontalScrollBar, &hsb, NULL);
	if (hsb == NULL)
		return "none";
	return XtIsManaged(hsb) ? "shown" : "hidden";
}

static void
set_text(Widget editor, const char *s)
{
	DtEditorContentRec rec;

	memset(&rec, 0, sizeof(rec));
	rec.type = DtEDITOR_TEXT;
	rec.value.string = (char *) s;
	DtEditorSetContents(editor, &rec);
}

static void
report(const char *step, Widget editor)
{
	settle();
	printf("%s %s\n", step, hbar_state(editor));
}

int
main(int argc, char **argv)
{
	Widget shell, form, editor, plain;
	char longline[1024];
	int one = 1;

	(void)argc;
	XtToolkitInitialize();
	app = XtCreateApplicationContext();
	dpy = XtOpenDisplay(app, NULL, "edhsb", "EdHsb", NULL, 0, &one, argv);
	if (!dpy) {
		fprintf(stderr, "cannot open display\n");
		return 3;
	}

	memset(longline, 'x', sizeof(longline) - 1);
	longline[sizeof(longline) - 1] = '\0';

	shell = XtVaAppCreateShell("edhsb", "EdHsb",
	                           applicationShellWidgetClass, dpy,
	                           XmNwidth, 400, XmNheight, 300,
	                           XmNallowShellResize, False, NULL);
	form = XtVaCreateManagedWidget("form", xmFormWidgetClass, shell, NULL);
	editor = XtVaCreateManagedWidget("editor", dtEditorWidgetClass, form,
	                                 XmNtopAttachment, XmATTACH_FORM,
	                                 XmNbottomAttachment, XmATTACH_FORM,
	                                 XmNleftAttachment, XmATTACH_FORM,
	                                 XmNrightAttachment, XmATTACH_POSITION,
	                                 XmNrightPosition, 50, NULL);
	plain = XtVaCreateManagedWidget("plain", dtEditorWidgetClass, form,
	                                DtNscrollHorizontal, False,
	                                XmNtopAttachment, XmATTACH_FORM,
	                                XmNbottomAttachment, XmATTACH_FORM,
	                                XmNleftAttachment, XmATTACH_POSITION,
	                                XmNleftPosition, 50,
	                                XmNrightAttachment, XmATTACH_FORM, NULL);
	XtRealizeWidget(shell);

	report("empty", editor);
	set_text(editor, "short\nlines\n");
	report("short", editor);
	set_text(editor, longline);
	report("long", editor);
	XtVaSetValues(editor, DtNwordWrap, True, NULL);
	report("long-wrap", editor);
	XtVaSetValues(editor, DtNwordWrap, False, NULL);
	report("long-nowrap", editor);
	set_text(editor, "short again\n");
	report("short-again", editor);

	set_text(plain, longline);
	report("plain-long", plain);

	/* Destroy with a scroll bar check still pending: Destroy must
	 * cancel it before the timeout can touch the freed widget. */
	set_text(editor, "pending\n");
	XtDestroyWidget(shell);
	settle();
	printf("destroyed ok\n");
	return 0;
}
