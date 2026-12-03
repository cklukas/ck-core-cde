/* @@PROLOGUE@@ */
/*
 * Stand-ins for the X and Xt calls that UIComponent::displayInCurrentWorkspace()
 * makes.  The production functions are pasted between PROLOGUE and BODY by
 * check-window-activation.py.  Each X request is recorded in order, so the
 * test can tell what the window manager would have been asked to do.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

typedef unsigned long Window;
typedef unsigned long Atom;
typedef int Bool;
struct Display { int unused; };
struct Screen { Window root; };

struct Fake {
    Fake *parent;
    bool shell;
    bool realized;
    Window window;
};
typedef Fake *Widget;

#define NULL_W ((Widget)0)
#define False 0
#define True 1
#define CurrentTime 0L
#define ClientMessage 33
#define SubstructureNotifyMask (1L << 19)
#define SubstructureRedirectMask (1L << 20)

typedef struct {
    int type;
    unsigned long serial;
    Bool send_event;
    Display *display;
    Window window;
    Atom message_type;
    int format;
    union { char b[20]; short s[10]; long l[5]; } data;
} XClientMessageEvent;

typedef union {
    int type;
    XClientMessageEvent xclient;
    long pad[24];
} XEvent;

static Display g_display;
static Screen g_screen = { 0x100 };

struct Request {
    std::string what;
    Window dest;
    Bool propagate;
    long mask;
    XEvent ev;
};
static std::vector<Request> g_requests;
static std::vector<std::string> g_atoms;

static Bool XtIsShell(Widget w) { return w->shell; }
static Widget XtParent(Widget w) { return w->parent; }
static Bool XtIsRealized(Widget w) { return w->realized; }
static Window XtWindow(Widget w) { return w->realized ? w->window : 0; }
static Display *XtDisplay(Widget) { return &g_display; }
static Screen *XtScreen(Widget) { return &g_screen; }
static Window XRootWindowOfScreen(Screen *s) { return s->root; }

static Atom XInternAtom(Display *, const char *name, Bool)
{
    for (size_t i = 0; i < g_atoms.size(); i++)
        if (g_atoms[i] == name) return (Atom)(1000 + i);
    g_atoms.push_back(name);
    return (Atom)(1000 + g_atoms.size() - 1);
}

static const char *atomName(Atom a)
{
    size_t i = (size_t)a - 1000;
    return (a >= 1000 && i < g_atoms.size()) ? g_atoms[i].c_str() : "?";
}

static int XSendEvent(Display *, Window dest, Bool propagate, long mask, XEvent *ev)
{
    Request r;
    r.what = "SendEvent";
    r.dest = dest;
    r.propagate = propagate;
    r.mask = mask;
    r.ev = *ev;
    g_requests.push_back(r);
    return 1;
}

static int XFlush(Display *) { return 0; }

class UIComponent {
  public:
    Widget _w;
    explicit UIComponent(Widget w) : _w(w) {}
    Widget baseWidget() { return _w; }
    void manage()
    {
        Request r;
        r.what = "manage";
        r.dest = 0;
        r.propagate = 0;
        r.mask = 0;
        memset(&r.ev, 0, sizeof(r.ev));
        g_requests.push_back(r);
    }
    void displayInCurrentWorkspace();
    void displayInCurrentWorkspace(Widget)
    {
        Request r;
        r.what = "workspace";
        r.dest = 0;
        r.propagate = 0;
        r.mask = 0;
        memset(&r.ev, 0, sizeof(r.ev));
        g_requests.push_back(r);
    }
};

/* @@BODY@@ */

static int failures;

#define CHECK(cond, ...)                                        \
    do {                                                        \
        if (!(cond)) {                                          \
            fprintf(stderr, "FAIL %s: ", name);                 \
            fprintf(stderr, __VA_ARGS__);                       \
            fputc('\n', stderr);                                \
            failures++;                                         \
            return;                                             \
        }                                                       \
    } while (0)

static int countSends()
{
    int n = 0;
    for (size_t i = 0; i < g_requests.size(); i++)
        if (g_requests[i].what == "SendEvent") n++;
    return n;
}

/* A mailbox window that the compositor or dtwm minimized: displayInCurrentWorkspace()
 * must ask the window manager to activate the shell once it is managed. */
static void minimizedMailboxIsActivated()
{
    const char *name = "minimized mailbox window";
    Fake shell = { NULL_W, true, true, 0x4200001 };
    Fake form = { &shell, false, true, 0x4200002 };
    Fake mainw = { &form, false, true, 0x4200003 };
    UIComponent rmw(&mainw);

    g_requests.clear();
    rmw.displayInCurrentWorkspace();

    CHECK(countSends() == 1, "expected one request to the window manager, got %d", countSends());
    size_t managed = g_requests.size(), sent = g_requests.size();
    for (size_t i = 0; i < g_requests.size(); i++) {
        if (g_requests[i].what == "manage" && managed == g_requests.size()) managed = i;
        if (g_requests[i].what == "SendEvent") sent = i;
    }
    CHECK(managed < sent, "activation must be requested after the window is managed");
    const Request &r = g_requests[sent];
    const XClientMessageEvent &c = r.ev.xclient;
    CHECK(r.dest == g_screen.root, "sent to window 0x%lx, not the root window", r.dest);
    CHECK(!r.propagate, "propagate must be False");
    CHECK((r.mask & SubstructureRedirectMask) && (r.mask & SubstructureNotifyMask),
          "event mask 0x%lx lacks SubstructureRedirect|SubstructureNotify", r.mask);
    CHECK(c.type == ClientMessage, "event type %d is not ClientMessage", c.type);
    CHECK(strcmp(atomName(c.message_type), "_NET_ACTIVE_WINDOW") == 0,
          "message type %s", atomName(c.message_type));
    CHECK(c.window == shell.window, "activates window 0x%lx, not the shell 0x%lx",
          c.window, shell.window);
    CHECK(c.format == 32, "format %d", c.format);
    CHECK(c.data.l[0] == 2, "source indication %ld, expected 2", c.data.l[0]);
    printf("ok: %s\n", name);
}

/* A window that was never realized has no X window to activate yet. */
static void unrealizedShellIsLeftAlone()
{
    const char *name = "unrealized shell";
    Fake shell = { NULL_W, true, false, 0x4300001 };
    Fake mainw = { &shell, false, false, 0x4300002 };
    UIComponent rmw(&mainw);

    g_requests.clear();
    rmw.displayInCurrentWorkspace();
    CHECK(countSends() == 0, "sent %d requests for an unrealized shell", countSends());
    CHECK(!g_requests.empty() && g_requests.back().what == "manage", "window was not managed");
    printf("ok: %s\n", name);
}

/* A component without a shell ancestor must not send anything. */
static void noShellIsLeftAlone()
{
    const char *name = "component without a shell";
    Fake orphan = { NULL_W, false, true, 0x4400001 };
    UIComponent c(&orphan);

    g_requests.clear();
    c.displayInCurrentWorkspace();
    CHECK(countSends() == 0, "sent %d requests without a shell", countSends());
    printf("ok: %s\n", name);
}

int main()
{
    minimizedMailboxIsActivated();
    unrealizedShellIsLeftAlone();
    noShellIsLeftAlone();
    return failures ? 1 : 0;
}
