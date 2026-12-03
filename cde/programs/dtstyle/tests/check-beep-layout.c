/*
 * Probe for check-beep-layout.py.
 *
 * Builds the real Style Manager Beep dialog (Audio.c is included so the
 * probe can read its widgets), maps it on the display in $DISPLAY and
 * checks the grid:
 *
 *   - the icon and the Sound & MIDI..., Test and Default buttons share the
 *     top row without overlapping, and every setting row is below them;
 *   - the setting names end at one right edge;
 *   - the option menus' buttons and the slider troughs share left and right
 *     edges, and the slider value readouts end at one right edge;
 *   - no two controls overlap;
 *
 * at the dialog's natural size, after widening it and after narrowing it
 * back.  Prints one line per check phase and exits non-zero on failure.
 */

#include <time.h>

#include "../Audio.c"

Style style;

void HelpRequestCB(Widget w, XtPointer client_data, XtPointer call_data)
{ (void)w; (void)client_data; (void)call_data; }
void SmDefaultAudioSettings(void) {}
void SmNewAudioSettings(int volume, int tone, int duration)
{ (void)volume; (void)tone; (void)duration; }
void raiseWindow(Window dialogWin) { (void)dialogWin; }
void putDialog(Widget parent, Widget dialog) { (void)parent; (void)dialog; }

typedef struct { const char *name; int x, y, w, h; } Box;

static int failures;

static void
fail(const char *phase, const char *what)
{
    printf("FAIL [%s] %s\n", phase, what);
    failures++;
}

static Box
box(const char *name, Widget w)
{
    Box b = { name, XtX(w), XtY(w), XtWidth(w), XtHeight(w) };
    return b;
}

static int
overlaps(Box a, Box b)
{
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

static void
settle(XtAppContext app)
{
    /* Layout reacts to ConfigureNotify, so run the loop until it is quiet. */
    for (int quiet = 0, rounds = 0; quiet < 20 && rounds < 4000; ++rounds) {
        XSync(style.display, False);
        if (XtAppPending(app)) {
            XtAppProcessEvent(app, XtIMAll);
            quiet = 0;
        } else {
            struct timespec ts = { 0, 5 * 1000 * 1000 };
            nanosleep(&ts, nullptr);
            quiet++;
        }
    }
}

static void
check(const char *phase)
{
    char msg[256];
    Widget sb = XtNameToWidget(audio.volScale, "Scrollbar");
    if (sb == nullptr) {
        fail(phase, "slider has no Scrollbar child");
        return;
    }

    /* Header row. */
    Box icon = box("icon", audio.pictLabel);
    Box hdr[3] = { box("Sound & MIDI", audio.soundMidiBtn), box("Test", audio.testBtn),
                   box("Default", audio.systemDefault) };
    int headerBottom = icon.y + icon.h;
    for (int i = 0; i < 3; ++i) {
        if (overlaps(icon, hdr[i])) {
            snprintf(msg, sizeof(msg), "icon overlaps %s", hdr[i].name);
            fail(phase, msg);
        }
        if (hdr[i].y + hdr[i].h > headerBottom)
            headerBottom = hdr[i].y + hdr[i].h;
        for (int j = i + 1; j < 3; ++j)
            if (overlaps(hdr[i], hdr[j]))
                fail(phase, "header buttons overlap");
    }

    /* Rows. */
    Widget labels[5] = { audio.modeLabGad, audio.voiceLabGad, audio.volLabGad,
                         audio.toneLabGad, audio.durLabGad };
    Widget controls[5] = { audio.modeOption, audio.voiceOption, audio.volScale,
                           audio.toneScale, audio.durScale };
    Widget values[3] = { audio.volValue, audio.toneValue, audio.durValue };
    int labelRight = XtX(labels[0]) + XtWidth(labels[0]);
    for (int i = 0; i < 5; ++i) {
        if (XtX(labels[i]) + (int)XtWidth(labels[i]) != labelRight) {
            snprintf(msg, sizeof(msg), "label %d ends at %d, not %d", i,
                     XtX(labels[i]) + XtWidth(labels[i]), labelRight);
            fail(phase, msg);
        }
        if (XtY(labels[i]) < headerBottom || XtY(controls[i]) < headerBottom)
            fail(phase, "a setting row overlaps the header row");
    }

    Dimension sbHl = 0;
    XtVaGetValues(sb, XmNhighlightThickness, &sbHl, NULL);
    int troughL = -1, troughR = -1;
    for (int i = 2; i < 5; ++i) {
        Widget s = XtNameToWidget(controls[i], "Scrollbar");
        int l = XtX(controls[i]) + XtX(s) + sbHl;
        int r = XtX(controls[i]) + XtX(s) + (int)XtWidth(s) - sbHl;
        if (troughL < 0) {
            troughL = l;
            troughR = r;
        } else if (l != troughL || r != troughR) {
            snprintf(msg, sizeof(msg), "slider %d trough %d..%d, expected %d..%d",
                     i - 2, l, r, troughL, troughR);
            fail(phase, msg);
        }
        if (l <= labelRight)
            fail(phase, "slider starts inside the label column");
    }
    for (int i = 0; i < 2; ++i) {
        Widget cb = XmOptionButtonGadget(controls[i]);
        Dimension hl = 0;
        XtVaGetValues(cb, XmNhighlightThickness, &hl, NULL);
        int l = XtX(controls[i]) + XtX(cb) + hl;
        int r = l + (int)XtWidth(cb) - 2 * hl;
        if (abs(l - troughL) > 1 || abs(r - troughR) > 1) {
            snprintf(msg, sizeof(msg), "option menu %d spans %d..%d, sliders %d..%d",
                     i, l, r, troughL, troughR);
            fail(phase, msg);
        }
    }
    int valueRight = XtX(values[0]) + XtWidth(values[0]);
    for (int i = 0; i < 3; ++i) {
        if (XtX(values[i]) + (int)XtWidth(values[i]) != valueRight)
            fail(phase, "value readouts do not end at one edge");
        if (XtX(values[i]) < troughR)
            fail(phase, "value readout overlaps its slider");
    }

    /* No two visible controls overlap. */
    Box all[18];
    int n = 0;
    all[n++] = icon;
    for (int i = 0; i < 3; ++i)
        all[n++] = hdr[i];
    for (int i = 0; i < 5; ++i) {
        all[n++] = box("label", labels[i]);
        all[n++] = box("control", controls[i]);
    }
    for (int i = 0; i < 3; ++i)
        all[n++] = box("value", values[i]);
    for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j)
            if (overlaps(all[i], all[j])) {
                snprintf(msg, sizeof(msg), "%s at %d,%d overlaps %s at %d,%d",
                         all[i].name, all[i].x, all[i].y, all[j].name, all[j].x, all[j].y);
                fail(phase, msg);
            }

    printf("%s: dialog %dx%d labels end %d, controls %d..%d, values end %d, header bottom %d\n",
           phase, XtWidth(XtParent(style.audioDialog)), XtHeight(XtParent(style.audioDialog)),
           labelRight, troughL, troughR, valueRight, headerBottom);
}

int
main(int argc, char **argv)
{
    XtAppContext app;
    Widget top = XtAppInitialize(&app, "Dtstyle", nullptr, 0, &argc, argv, nullptr, nullptr, 0);

    style.display = XtDisplay(top);
    style.shell = top;
    style.horizontalSpacing = 5;
    style.verticalSpacing = 5;
    style.secBSCol = BlackPixelOfScreen(XtScreen(top));
    style.secTSCol = WhitePixelOfScreen(XtScreen(top));
    XtVaSetValues(top, XmNmappedWhenManaged, False, XmNwidth, 1, XmNheight, 1, NULL);
    XtRealizeWidget(top);

    popup_audioBB(top);
    if (audio.soundMidiBtn == nullptr) {
        printf("FAIL probe needs ck-sound on PATH for the Sound & MIDI button\n");
        return 2;
    }
    settle(app);
    check("natural");

    Widget shell = XtParent(style.audioDialog);
    Dimension w = XtWidth(shell), h = XtHeight(shell);
    XtVaSetValues(shell, XmNwidth, (Dimension)(w + 240), XmNheight, (Dimension)(h + 60), NULL);
    settle(app);
    if (XtWidth(shell) < w + 200)
        fail("wide", "the dialog did not keep its wider size");
    check("wide");

    XtVaSetValues(shell, XmNwidth, w, XmNheight, h, NULL);
    settle(app);
    if (XtWidth(shell) != w)
        fail("narrow", "the dialog did not return to its natural width");
    check("narrow");

    return failures ? 1 : 0;
}
