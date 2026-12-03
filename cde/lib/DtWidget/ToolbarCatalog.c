/*
 * ToolbarCatalog.c - DtToolbar catalogues (libDtWidget)
 *
 * A catalogue is declared once per process for each kind of toolbar.  It
 * holds the items, the default and current layout and the per-user
 * settings (visible, labels, items), reads and writes them in
 * ~/.dt/toolbars/<app>.conf, re-reads the file when another process
 * changed it, broadcasts every change to the instances of this process and
 * keeps the View-menu toggles of every window in sync.
 *
 * A change applies at once; the file is written (atomically, with fsync)
 * once changes have settled for SAVE_DELAY_MS, so a burst of changes or a
 * one-time import at start-up costs one write off the critical path.
 * Pending writes are flushed when the catalogue is destroyed and at
 * exit().
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include <X11/IntrinsicP.h>
#include <X11/CoreP.h>
#include <X11/StringDefs.h>
#include <Xm/Xm.h>
#include <Xm/PushBG.h>
#include <Xm/RowColumn.h>
#include <Xm/ToggleB.h>
#include <Xm/ToggleBG.h>

#include "ToolbarI.h"

#ifdef I18N_MSG
extern char *_DtWidgetGetMessage(int set, int n, char *s);
#endif

static DtToolbarCatalog registry;

/* Quiet time after the last settings change before the file is written. */
#define SAVE_DELAY_MS 400

const char *
_DtTbMsg(int n, const char *def)
{
#ifdef I18N_MSG
    const char *m = _DtWidgetGetMessage(_DTTB_MSG_SET, n, (char *)def);
    return m && m[0] ? m : def;
#else
    (void)n;
    return def;
#endif
}

static char *
xstrdup(const char *s)
{
    return s ? strdup(s) : NULL;
}

static void
warn(const char *fmt, const char *a, const char *b)
{
    fprintf(stderr, "DtToolbar: ");
    fprintf(stderr, fmt, a ? a : "", b ? b : "");
    fputc('\n', stderr);
}

/* ------------------------------------------------------------------ */
/* Lookup                                                              */
/* ------------------------------------------------------------------ */

int
_DtTbCatFindItem(DtToolbarCatalog cat, const char *id)
{
    if (!cat || !id)
        return -1;
    for (int i = 0; i < cat->n_items; i++)
        if (strcmp(cat->items[i].item.id, id) == 0)
            return i;
    return -1;
}

Boolean
_DtTbCatShown(DtToolbarCatalog cat, const char *id)
{
    if (_DtTbIsReserved(id))
        return True;
    int i = _DtTbCatFindItem(cat, id);
    return i >= 0 && cat->items[i].available;
}

DtToolbarCatalog
DtToolbarCatalogFind(const char *app, const char *name)
{
    if (!app || !name)
        return NULL;
    for (DtToolbarCatalog c = registry; c; c = c->next)
        if (strcmp(c->app, app) == 0 && strcmp(c->name, name) == 0)
            return c;
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Resources                                                           */
/* ------------------------------------------------------------------ */

static Boolean
get_resource(DtToolbarCatalog cat, const char *res, const char *res_class,
             char **value)
{
    String app_name = NULL, app_class = NULL;
    char name[512], cls[512];
    char *type = NULL;
    XrmValue v;

    if (!cat->app_shell)
        return False;
    Display *dpy = XtDisplayOfObject(cat->app_shell);
    XrmDatabase db = XtDatabase(dpy);
    if (!db)
        return False;
    XtGetApplicationNameAndClass(dpy, &app_name, &app_class);
    char cname[64];
    snprintf(cname, sizeof(cname), "%s", cat->name);
    if (cname[0] >= 'a' && cname[0] <= 'z')
        cname[0] = (char)(cname[0] - 'a' + 'A');
    snprintf(name, sizeof(name), "%s.toolbar.%s.%s",
             app_name ? app_name : cat->app, cat->name, res);
    snprintf(cls, sizeof(cls), "%s.Toolbar.%s.%s",
             app_class ? app_class : "Application", cname, res_class);
    if (!XrmGetResource(db, name, cls, &type, &v) || !v.addr)
        return False;
    *value = (char *)v.addr;
    return True;
}

static int
resource_bool(DtToolbarCatalog cat, const char *res, const char *cls, int def)
{
    char *v;
    if (!get_resource(cat, res, cls, &v))
        return def;
    while (*v == ' ' || *v == '\t')
        v++;
    if (!strncasecmp(v, "true", 4) || !strncasecmp(v, "yes", 3)
        || !strncasecmp(v, "on", 2) || v[0] == '1')
        return 1;
    if (!strncasecmp(v, "false", 5) || !strncasecmp(v, "no", 2)
        || !strncasecmp(v, "off", 3) || v[0] == '0')
        return 0;
    return def;
}

/* ------------------------------------------------------------------ */
/* Settings file                                                       */
/* ------------------------------------------------------------------ */

static void
remember_stat(DtToolbarCatalog cat)
{
    struct stat st;
    if (cat->conf_path && stat(cat->conf_path, &st) == 0) {
        cat->last_stat = st;
        cat->have_stat = True;
    } else {
        memset(&cat->last_stat, 0, sizeof(cat->last_stat));
        cat->have_stat = False;
    }
}

/* Reset to resource/compiled defaults, then apply the file. */
static void
load_settings(DtToolbarCatalog cat)
{
    cat->visible = cat->def_visible;
    cat->labels = cat->def_labels;
    cat->has_user_layout = False;
    _DtTbListCopy(&cat->layout, &cat->default_layout);
    if ((cat->flags & DtTOOLBAR_NO_PERSIST) || !cat->conf_path) {
        cat->have_stat = False;
        return;
    }
    char *data = NULL;
    size_t len = 0;
    struct stat st;
    if (_DtTbReadFile(cat->conf_path, &data, &len, &st) != 0) {
        memset(&cat->last_stat, 0, sizeof(cat->last_stat));
        cat->have_stat = False;
        return;
    }
    cat->last_stat = st;
    cat->have_stat = True;
    _DtTbConf conf;
    _DtTbSection sec;
    _DtTbConfInit(&conf);
    _DtTbSectionInit(&sec);
    _DtTbConfParse(&conf, data, len);
    free(data);
    if (_DtTbConfVersion(&conf) > DtTOOLBAR_CONFIG_VERSION) {
        cat->read_only = True;
        if (!cat->warned) {
            warn("%s was written by a newer version; toolbar changes "
                 "will not be saved%s", cat->conf_path, "");
            cat->warned = True;
        }
    }
    if (_DtTbConfGetSection(&conf, cat->name, &sec)) {
        if (sec.has_visible)
            cat->visible = sec.visible ? True : False;
        if (sec.has_labels)
            cat->labels = sec.labels ? True : False;
        if (sec.has_items) {
            cat->has_user_layout = True;
            _DtTbListCopy(&cat->layout, &sec.items);
        }
    }
    _DtTbSectionFree(&sec);
    _DtTbConfFree(&conf);
}

static void
write_settings(DtToolbarCatalog cat)
{
    if ((cat->flags & DtTOOLBAR_NO_PERSIST) || !cat->conf_path || cat->read_only)
        return;
    char *data = NULL;
    size_t len = 0;
    _DtTbConf conf;
    _DtTbSection sec;
    _DtTbConfInit(&conf);
    _DtTbSectionInit(&sec);
    if (_DtTbReadFile(cat->conf_path, &data, &len, NULL) == 0)
        _DtTbConfParse(&conf, data, len);
    if (_DtTbConfVersion(&conf) > DtTOOLBAR_CONFIG_VERSION) {
        cat->read_only = True;
        free(data);
        _DtTbConfFree(&conf);
        return;
    }
    /* An open Customize session holds uncommitted live edits: an unrelated
     * save (Show Toolbar, context menu, another window) writes the state
     * the session started from, so Cancel and a crash both leave the file
     * as the user last confirmed it.  OK saves after ending the session. */
    const _DtTbList *items = &cat->layout;
    Boolean user = cat->has_user_layout, labels = cat->labels;
    (void)_DtTbCustomizeSession(cat, &items, &user, &labels);
    sec.has_visible = 1;
    sec.visible = cat->visible;
    sec.has_labels = 1;
    sec.labels = labels;
    sec.has_items = user;
    if (user)
        _DtTbListCopy(&sec.items, items);
    _DtTbConfSetSection(&conf, cat->app, cat->name, &sec);
    size_t out_len = 0;
    char *out = _DtTbConfSerialize(&conf, &out_len);
    if (out && !(data && out_len == len && memcmp(out, data, len) == 0)) {
        if (_DtTbWriteFileAtomic(cat->conf_path, out, out_len) != 0 && !cat->warned) {
            warn("cannot write %s: %s", cat->conf_path, strerror(errno));
            cat->warned = True;
        }
    }
    remember_stat(cat);
    free(out);
    free(data);
    _DtTbSectionFree(&sec);
    _DtTbConfFree(&conf);
}

static void
cancel_save(DtToolbarCatalog cat)
{
    if (cat->save_id)
        XtRemoveTimeOut(cat->save_id);
    cat->save_id = 0;
    cat->dirty = False;
}

void
_DtTbCatFlush(DtToolbarCatalog cat)
{
    if (!cat || !cat->dirty)
        return;
    cancel_save(cat);
    write_settings(cat);
}

static void
save_timeout(XtPointer client, XtIntervalId *id)
{
    DtToolbarCatalog cat = (DtToolbarCatalog)client;
    (void)id;
    cat->save_id = 0;
    _DtTbCatFlush(cat);
}

/* Only the process that created the catalogues writes at exit, not a
 * child that called exit() after fork(). */
static pid_t exit_flush_pid;

static void
flush_at_exit(void)
{
    if (getpid() != exit_flush_pid)
        return;
    for (DtToolbarCatalog cat = registry; cat; cat = cat->next)
        if (cat->dirty) {
            cat->save_id = 0;  /* the application context may be gone */
            cat->dirty = False;
            write_settings(cat);
        }
}

/* Record that the settings changed; the write follows once changes have
 * settled.  Customize OK, Show Toolbar, Show Labels, Remove from Toolbar
 * and Restore Defaults all come here. */
void
_DtTbCatSave(DtToolbarCatalog cat)
{
    if ((cat->flags & DtTOOLBAR_NO_PERSIST) || !cat->conf_path || cat->read_only)
        return;
    cat->dirty = True;
    if (cat->save_id)
        XtRemoveTimeOut(cat->save_id);
    cat->save_id = 0;
    if (!cat->app_shell || cat->app_shell->core.being_destroyed) {
        _DtTbCatFlush(cat);
        return;
    }
    cat->save_id = XtAppAddTimeOut(XtWidgetToApplicationContext(cat->app_shell),
                                   SAVE_DELAY_MS, save_timeout, cat);
}

void
DtToolbarCatalogFlush(DtToolbarCatalog cat)
{
    _DtTbCatFlush(cat);
}

void
_DtTbCatNotify(DtToolbarCatalog cat, unsigned int what)
{
    _DtTbProcEntry *p = cat->change_procs;
    while (p) {
        _DtTbProcEntry *next = p->next;
        p->proc(cat, what, p->data);
        p = next;
    }
}

static void
rebuild_all(DtToolbarCatalog cat)
{
    for (DtToolbar tb = cat->instances; tb; tb = tb->next)
        _DtTbInstanceRebuild(tb);
}

static void
apply_visible_all(DtToolbarCatalog cat)
{
    for (DtToolbar tb = cat->instances; tb; tb = tb->next)
        _DtTbInstanceApplyVisible(tb);
}

void
DtToolbarCatalogReload(DtToolbarCatalog cat)
{
    if (!cat)
        return;
    Boolean old_visible = cat->visible, old_labels = cat->labels;
    Boolean old_user = cat->has_user_layout;
    /* The file wins over a write still waiting in this process. */
    cancel_save(cat);
    _DtTbList old;
    _DtTbListInit(&old);
    _DtTbListCopy(&old, &cat->layout);
    load_settings(cat);
    _DtTbCustomizeResnapshot(cat);
    unsigned int what = 0;
    if (old_visible != cat->visible)
        what |= DtTOOLBAR_CHANGED_VISIBLE;
    if (old_labels != cat->labels)
        what |= DtTOOLBAR_CHANGED_LABELS;
    if (old_user != cat->has_user_layout || !_DtTbListEqual(&old, &cat->layout))
        what |= DtTOOLBAR_CHANGED_LAYOUT;
    _DtTbListFree(&old);
    if (what & (DtTOOLBAR_CHANGED_LABELS | DtTOOLBAR_CHANGED_LAYOUT))
        rebuild_all(cat);
    if (what & DtTOOLBAR_CHANGED_VISIBLE)
        apply_visible_all(cat);
    if (what) {
        _DtTbCatSyncMenus(cat);
        _DtTbCustomizeRefresh(cat);
        _DtTbCatNotify(cat, what);
    }
}

void
_DtTbCatCheckReload(DtToolbarCatalog cat)
{
    struct stat st;
    if (!cat || (cat->flags & DtTOOLBAR_NO_PERSIST) || !cat->conf_path)
        return;
    /* A change of this process is still to be written; it is newer than
     * anything in the file and rewrites this catalogue's section anyway. */
    if (cat->dirty)
        return;
    int exists = stat(cat->conf_path, &st) == 0;
    if (!exists && !cat->have_stat)
        return;
    if (exists && cat->have_stat
        && st.st_mtime == cat->last_stat.st_mtime
#if defined(__linux__)
        && st.st_mtim.tv_nsec == cat->last_stat.st_mtim.tv_nsec
#endif
        && st.st_size == cat->last_stat.st_size
        && st.st_ino == cat->last_stat.st_ino
        && st.st_dev == cat->last_stat.st_dev)
        return;
    DtToolbarCatalogReload(cat);
}

/* ------------------------------------------------------------------ */
/* Creation                                                            */
/* ------------------------------------------------------------------ */

static Boolean
copy_item(_DtTbCatItem *dst, const DtToolbarItem *src)
{
    memset(dst, 0, sizeof(*dst));
    dst->item = *src;
    dst->item.id = xstrdup(src->id);
    dst->item.label = xstrdup(src->label ? src->label : src->id);
    dst->item.tooltip = xstrdup(src->tooltip);
    dst->item.icon = xstrdup(src->icon);
    dst->item.group = xstrdup(src->group);
    dst->item.radio_group = xstrdup(src->radio_group);
    dst->item.help_id = xstrdup(src->help_id);
    dst->available = True;
    return dst->item.id && dst->item.label;
}

static void
free_item(_DtTbCatItem *it)
{
    free((char *)it->item.id);
    free((char *)it->item.label);
    free((char *)it->item.tooltip);
    free((char *)it->item.icon);
    free((char *)it->item.group);
    free((char *)it->item.radio_group);
    free((char *)it->item.help_id);
}

DtToolbarCatalog
DtToolbarCatalogCreate(Widget app_shell, const char *app, const char *name,
                       const char *title, const DtToolbarItem *items,
                       Cardinal n_items, const char *const *default_layout,
                       unsigned int flags)
{
    if (!app || !name || !_DtTbIdValid(app) || !_DtTbIdValid(name)) {
        warn("invalid toolbar app or name \"%s\" \"%s\"", app, name);
        return NULL;
    }
    DtToolbarCatalog cat = DtToolbarCatalogFind(app, name);
    if (cat)
        return cat;
    cat = calloc(1, sizeof(*cat));
    if (!cat)
        return NULL;
    cat->app = strdup(app);
    cat->name = strdup(name);
    cat->title = strdup(title && title[0] ? title : app);
    cat->app_shell = app_shell;
    cat->flags = flags;
    _DtTbListInit(&cat->default_layout);
    _DtTbListInit(&cat->layout);

    cat->items = calloc(n_items + 1, sizeof(_DtTbCatItem));
    for (Cardinal i = 0; cat->items && i < n_items; i++) {
        const DtToolbarItem *it = &items[i];
        const char *why = NULL;
        if (!it->id || !_DtTbIdValid(it->id))
            why = "invalid id";
        else if (_DtTbIsReserved(it->id))
            why = "reserved id";
        else if (_DtTbCatFindItem(cat, it->id) >= 0)
            why = "duplicate id";
        else if (it->kind > DtTOOLBAR_CUSTOM)
            why = "unknown kind";
        else if (it->kind == DtTOOLBAR_RADIO && !it->radio_group)
            why = "radio item without radio_group";
        else if (it->kind == DtTOOLBAR_CUSTOM && !it->create)
            why = "custom item without create proc";
        if (why) {
            warn("skipping toolbar item \"%s\": %s", it->id ? it->id : "(null)", why);
            continue;
        }
        if (copy_item(&cat->items[cat->n_items], it))
            cat->n_items++;
        else
            free_item(&cat->items[cat->n_items]);
    }

    if (default_layout)
        for (int i = 0; default_layout[i] && i < DtTOOLBAR_MAX_LAYOUT_ENTRIES; i++)
            if (_DtTbIdValid(default_layout[i]))
                _DtTbListAppend(&cat->default_layout, default_layout[i]);

    char *v;
    if (get_resource(cat, "defaultItems", "DefaultItems", &v))
        _DtTbParseItems(v, &cat->default_layout);
    cat->def_visible = resource_bool(cat, "showToolbar", "ShowToolbar",
                                     !(flags & DtTOOLBAR_HIDDEN_BY_DEFAULT));
    cat->def_labels = resource_bool(cat, "showLabels", "ShowLabels",
                                    (flags & DtTOOLBAR_LABELS_BY_DEFAULT) != 0);
    cat->flat = resource_bool(cat, "flat", "Flat", 1);
    cat->keyboard_focus = resource_bool(cat, "keyboardFocus", "KeyboardFocus", 0);
    cat->icon_points = DtTOOLBAR_DEFAULT_ICON_POINTS;
    if (get_resource(cat, "iconSize", "IconSize", &v)) {
        int p = atoi(v);
        if (p > 0)
            cat->icon_points = p;
    }
    if (cat->icon_points < DtTOOLBAR_MIN_ICON_POINTS)
        cat->icon_points = DtTOOLBAR_MIN_ICON_POINTS;
    if (cat->icon_points > DtTOOLBAR_MAX_ICON_POINTS)
        cat->icon_points = DtTOOLBAR_MAX_ICON_POINTS;

    const char *home = getenv("HOME");
    if (home && home[0] == '/') {
        size_t n = strlen(home) + strlen(app) + 32;
        cat->conf_path = malloc(n);
        if (cat->conf_path)
            snprintf(cat->conf_path, n, "%s/.dt/toolbars/%s.conf", home, app);
    }
    load_settings(cat);

    if (!exit_flush_pid) {
        exit_flush_pid = getpid();
        atexit(flush_at_exit);
    }
    cat->next = registry;
    registry = cat;
    return cat;
}

static void menu_entry_destroy_cb(Widget w, XtPointer client, XtPointer call);
static void pane_map_cb(Widget w, XtPointer client, XtPointer call);
static void pane_destroy_cb(Widget w, XtPointer client, XtPointer call);

void
DtToolbarCatalogDestroy(DtToolbarCatalog cat)
{
    if (!cat)
        return;
    _DtTbCatFlush(cat);
    for (DtToolbarCatalog *pp = &registry; *pp; pp = &(*pp)->next) {
        if (*pp == cat) {
            *pp = cat->next;
            break;
        }
    }
    _DtTbCustomizeDestroy(cat);
    while (cat->instances) {
        DtToolbar tb = cat->instances;
        Widget c = tb->container;
        /* Detach first: the destroy is deferred until the end of the
         * current dispatch, the catalogue is freed now.  Only the
         * library's own callbacks are removed. */
        cat->instances = tb->next;
        tb->next = NULL;
        _DtTbInstanceDetach(tb);
        XtDestroyWidget(c);
        /* tb leaks deliberately small: widgets may still reference it. */
    }
    while (cat->menu_entries) {
        _DtTbMenuEntry *m = cat->menu_entries;
        cat->menu_entries = m->next;
        if (!m->w->core.being_destroyed) {
            XtRemoveCallback(m->w, XmNdestroyCallback, menu_entry_destroy_cb, cat);
            XtDestroyWidget(m->w);
        }
        free(m);
    }
    while (cat->panes) {
        _DtTbPaneEntry *p = cat->panes;
        cat->panes = p->next;
        if (!p->pane->core.being_destroyed) {
            XtRemoveCallback(p->pane, XmNmapCallback, pane_map_cb, cat);
            XtRemoveCallback(p->pane, XmNdestroyCallback, pane_destroy_cb, cat);
        }
        free(p);
    }
    while (cat->change_procs) {
        _DtTbProcEntry *p = cat->change_procs;
        cat->change_procs = p->next;
        free(p);
    }
    for (int i = 0; i < cat->n_items; i++)
        free_item(&cat->items[i]);
    free(cat->items);
    _DtTbListFree(&cat->default_layout);
    _DtTbListFree(&cat->layout);
    free(cat->app);
    free(cat->name);
    free(cat->title);
    free(cat->conf_path);
    free(cat);
}

void
DtToolbarCatalogSetItemAvailable(DtToolbarCatalog cat, const char *id,
                                 Boolean available)
{
    int i = _DtTbCatFindItem(cat, id);
    if (i < 0 || cat->items[i].available == (available ? True : False))
        return;
    cat->items[i].available = available ? True : False;
    rebuild_all(cat);
    _DtTbCustomizeRefresh(cat);
}

/* ------------------------------------------------------------------ */
/* Settings                                                            */
/* ------------------------------------------------------------------ */

void
DtToolbarCatalogSetVisible(DtToolbarCatalog cat, Boolean visible)
{
    if (!cat)
        return;
    visible = visible ? True : False;
    if (cat->visible == visible)
        return;
    cat->visible = visible;
    apply_visible_all(cat);
    _DtTbCatSyncMenus(cat);
    _DtTbCatSave(cat);
    _DtTbCatNotify(cat, DtTOOLBAR_CHANGED_VISIBLE);
}

Boolean
DtToolbarCatalogGetVisible(DtToolbarCatalog cat)
{
    return cat ? cat->visible : False;
}

void
_DtTbCatApplyLabels(DtToolbarCatalog cat, Boolean labels, Boolean persist)
{
    labels = labels ? True : False;
    if (cat->labels != labels) {
        cat->labels = labels;
        rebuild_all(cat);
        _DtTbCatSyncMenus(cat);
        _DtTbCustomizeRefresh(cat);
        _DtTbCatNotify(cat, DtTOOLBAR_CHANGED_LABELS);
    }
    if (persist) {
        /* Committed outside the Customize dialog: Cancel keeps it. */
        _DtTbCustomizeCommitLabels(cat);
        _DtTbCatSave(cat);
    }
}

void
DtToolbarCatalogSetLabelMode(DtToolbarCatalog cat, DtToolbarLabelMode mode)
{
    if (cat)
        _DtTbCatApplyLabels(cat, mode == DtTOOLBAR_ICONS_AND_LABELS, True);
}

DtToolbarLabelMode
DtToolbarCatalogGetLabelMode(DtToolbarCatalog cat)
{
    return cat && cat->labels ? DtTOOLBAR_ICONS_AND_LABELS : DtTOOLBAR_ICONS_ONLY;
}

const char *const *
DtToolbarCatalogGetLayout(DtToolbarCatalog cat, Cardinal *n_return)
{
    static const char *const empty[] = { NULL };
    if (n_return)
        *n_return = cat ? (Cardinal)cat->layout.n : 0;
    if (!cat || !cat->layout.v)
        return empty;
    return (const char *const *)cat->layout.v;
}

void
_DtTbCatApplyLayout(DtToolbarCatalog cat, const char *const *ids, int n,
                    Boolean user, Boolean persist)
{
    _DtTbList nl;
    _DtTbListInit(&nl);
    if (!user) {
        _DtTbListCopy(&nl, &cat->default_layout);
    } else {
        for (int i = 0; i < n && nl.n < DtTOOLBAR_MAX_LAYOUT_ENTRIES; i++) {
            if (!ids[i] || !_DtTbIdValid(ids[i]))
                continue;
            if (!_DtTbIsReserved(ids[i]) && _DtTbListFind(&nl, ids[i]) >= 0)
                continue;
            _DtTbListAppend(&nl, ids[i]);
        }
        /* Keep ids this process does not show (unknown to this build or
         * unavailable here) where they were, after their predecessor. */
        for (int i = 0; i < cat->layout.n; i++) {
            const char *id = cat->layout.v[i];
            if (_DtTbIsReserved(id) || _DtTbCatShown(cat, id)
                || _DtTbListFind(&nl, id) >= 0)
                continue;
            int at = 0;
            for (int j = i - 1; j >= 0; j--) {
                int k = _DtTbListFind(&nl, cat->layout.v[j]);
                if (k >= 0 && !_DtTbIsReserved(cat->layout.v[j])) {
                    at = k + 1;
                    break;
                }
            }
            if (nl.n < DtTOOLBAR_MAX_LAYOUT_ENTRIES)
                _DtTbListInsert(&nl, at, id);
        }
    }
    Boolean changed = !_DtTbListEqual(&nl, &cat->layout)
        || cat->has_user_layout != user;
    _DtTbListCopy(&cat->layout, &nl);
    _DtTbListFree(&nl);
    cat->has_user_layout = user;
    if (changed) {
        rebuild_all(cat);
        _DtTbCustomizeRefresh(cat);
        _DtTbCatNotify(cat, DtTOOLBAR_CHANGED_LAYOUT);
    }
    if (persist)
        _DtTbCatSave(cat);
}

void
DtToolbarCatalogSetLayout(DtToolbarCatalog cat, const char *const *ids, Cardinal n)
{
    if (!cat)
        return;
    _DtTbCatApplyLayout(cat, ids, (int)n, ids != NULL, True);
}

Boolean
DtToolbarCatalogHasUserLayout(DtToolbarCatalog cat)
{
    return cat ? cat->has_user_layout : False;
}

const char *
DtToolbarCatalogGetConfigPath(DtToolbarCatalog cat)
{
    return cat ? cat->conf_path : NULL;
}

void
DtToolbarCatalogAddChangeProc(DtToolbarCatalog cat, DtToolbarChangeProc proc,
                              XtPointer data)
{
    if (!cat || !proc)
        return;
    _DtTbProcEntry *p = calloc(1, sizeof(*p));
    if (!p)
        return;
    p->proc = proc;
    p->data = data;
    _DtTbProcEntry **pp = &cat->change_procs;
    while (*pp)
        pp = &(*pp)->next;
    *pp = p;
}

void
DtToolbarCatalogRemoveChangeProc(DtToolbarCatalog cat, DtToolbarChangeProc proc,
                                 XtPointer data)
{
    if (!cat)
        return;
    for (_DtTbProcEntry **pp = &cat->change_procs; *pp; pp = &(*pp)->next) {
        if ((*pp)->proc == proc && (*pp)->data == data) {
            _DtTbProcEntry *p = *pp;
            *pp = p->next;
            free(p);
            return;
        }
    }
}

void
DtToolbarCatalogSetItemHook(DtToolbarCatalog cat, DtToolbarItemHookProc proc,
                            XtPointer data)
{
    if (!cat)
        return;
    cat->hook = proc;
    cat->hook_data = data;
    rebuild_all(cat);
}

void
DtToolbarCatalogSetHelpProc(DtToolbarCatalog cat, DtToolbarHelpProc proc,
                            XtPointer data)
{
    if (!cat)
        return;
    cat->help = proc;
    cat->help_data = data;
    _DtTbCustomizeRefresh(cat);
}

/* ------------------------------------------------------------------ */
/* Menu helpers                                                        */
/* ------------------------------------------------------------------ */

void
_DtTbCatSyncMenus(DtToolbarCatalog cat)
{
    for (_DtTbMenuEntry *m = cat->menu_entries; m; m = m->next) {
        if (m->which == DtTOOLBAR_MENU_SHOW_TOOLBAR)
            XmToggleButtonSetState(m->w, cat->visible, False);
        else if (m->which == DtTOOLBAR_MENU_SHOW_LABELS)
            XmToggleButtonSetState(m->w, cat->labels, False);
    }
}

static void
menu_entry_destroy_cb(Widget w, XtPointer client, XtPointer call)
{
    DtToolbarCatalog cat = (DtToolbarCatalog)client;
    (void)call;
    for (_DtTbMenuEntry **pp = &cat->menu_entries; *pp; pp = &(*pp)->next) {
        if ((*pp)->w == w) {
            _DtTbMenuEntry *m = *pp;
            *pp = m->next;
            free(m);
            return;
        }
    }
}

static void
show_toolbar_cb(Widget w, XtPointer client, XtPointer call)
{
    XmToggleButtonCallbackStruct *cbs = (XmToggleButtonCallbackStruct *)call;
    (void)w;
    DtToolbarCatalogSetVisible((DtToolbarCatalog)client, cbs->set ? True : False);
}

static void
show_labels_cb(Widget w, XtPointer client, XtPointer call)
{
    XmToggleButtonCallbackStruct *cbs = (XmToggleButtonCallbackStruct *)call;
    (void)w;
    DtToolbarCatalogSetLabelMode((DtToolbarCatalog)client,
                                 cbs->set ? DtTOOLBAR_ICONS_AND_LABELS
                                          : DtTOOLBAR_ICONS_ONLY);
}

static void
customize_cb(Widget w, XtPointer client, XtPointer call)
{
    (void)call;
    DtToolbarPostCustomize((DtToolbarCatalog)client, w);
}

static void
pane_map_cb(Widget w, XtPointer client, XtPointer call)
{
    (void)w;
    (void)call;
    _DtTbCatCheckReload((DtToolbarCatalog)client);
}

static void
pane_destroy_cb(Widget w, XtPointer client, XtPointer call)
{
    DtToolbarCatalog cat = (DtToolbarCatalog)client;
    (void)call;
    for (_DtTbPaneEntry **pp = &cat->panes; *pp; pp = &(*pp)->next) {
        if ((*pp)->pane == w) {
            _DtTbPaneEntry *p = *pp;
            *pp = p->next;
            free(p);
            return;
        }
    }
}

static void
watch_pane(DtToolbarCatalog cat, Widget pane)
{
    for (_DtTbPaneEntry *p = cat->panes; p; p = p->next)
        if (p->pane == pane)
            return;
    _DtTbPaneEntry *p = calloc(1, sizeof(*p));
    if (!p)
        return;
    p->pane = pane;
    p->next = cat->panes;
    cat->panes = p;
    XtAddCallback(pane, XmNmapCallback, pane_map_cb, cat);
    XtAddCallback(pane, XmNdestroyCallback, pane_destroy_cb, cat);
}

static Widget
make_entry(DtToolbarCatalog cat, Widget pane, const char *name, unsigned int which,
           const char *label, const char *mnemonic)
{
    XmString s = XmStringCreateLocalized((String)label);
    Widget w;
    if (which == DtTOOLBAR_MENU_CUSTOMIZE) {
        w = XtVaCreateManagedWidget(name, xmPushButtonGadgetClass, pane,
                                    XmNlabelString, s, NULL);
        XtAddCallback(w, XmNactivateCallback, customize_cb, cat);
    } else {
        Boolean set = which == DtTOOLBAR_MENU_SHOW_TOOLBAR ? cat->visible : cat->labels;
        w = XtVaCreateManagedWidget(name, xmToggleButtonGadgetClass, pane,
                                    XmNlabelString, s, XmNset, set,
                                    XmNvisibleWhenOff, True, NULL);
        XtAddCallback(w, XmNvalueChangedCallback,
                      which == DtTOOLBAR_MENU_SHOW_TOOLBAR ? show_toolbar_cb
                                                           : show_labels_cb, cat);
    }
    XmStringFree(s);
    if (mnemonic && mnemonic[0])
        XtVaSetValues(w, XmNmnemonic, (KeySym)(unsigned char)mnemonic[0], NULL);
    _DtTbMenuEntry *m = calloc(1, sizeof(*m));
    if (m) {
        m->w = w;
        m->which = which;
        m->next = cat->menu_entries;
        cat->menu_entries = m;
        XtAddCallback(w, XmNdestroyCallback, menu_entry_destroy_cb, cat);
    }
    return w;
}

static Widget
create_entries(DtToolbarCatalog cat, Widget pane, unsigned int which,
               const char *toggle_name, const char *toggle_label,
               const char *toggle_mnemonic)
{
    Widget first = NULL, w;
    if (!cat || !pane)
        return NULL;
    if (XmIsRowColumn(pane))
        watch_pane(cat, pane);
    if (which & DtTOOLBAR_MENU_SHOW_TOOLBAR) {
        w = make_entry(cat, pane, toggle_name ? toggle_name : "showToolbar",
                       DtTOOLBAR_MENU_SHOW_TOOLBAR,
                       toggle_label && toggle_label[0] ? toggle_label
                                                       : _DtTbMsg(1, "Show Toolbar"),
                       toggle_mnemonic ? toggle_mnemonic : _DtTbMsg(2, "T"));
        if (!first)
            first = w;
    }
    if (which & DtTOOLBAR_MENU_SHOW_LABELS) {
        w = make_entry(cat, pane, "showLabels", DtTOOLBAR_MENU_SHOW_LABELS,
                       _DtTbMsg(3, "Show Labels"), _DtTbMsg(4, "L"));
        if (!first)
            first = w;
    }
    if (which & DtTOOLBAR_MENU_CUSTOMIZE) {
        w = make_entry(cat, pane, "customizeToolbar", DtTOOLBAR_MENU_CUSTOMIZE,
                       _DtTbMsg(5, "Customize Toolbar..."), _DtTbMsg(6, "z"));
        if (!first)
            first = w;
    }
    return first;
}

Widget
DtToolbarCreateMenuEntries(DtToolbarCatalog cat, Widget pulldown, unsigned int which)
{
    return create_entries(cat, pulldown, which, NULL, NULL, NULL);
}

Widget
DtToolbarCreateShowToggle(DtToolbarCatalog cat, Widget pulldown, const char *name,
                          const char *label, const char *mnemonic)
{
    return create_entries(cat, pulldown, DtTOOLBAR_MENU_SHOW_TOOLBAR,
                          name && name[0] ? name : NULL, label, mnemonic);
}

void
DtToolbarToggleVisible(DtToolbarCatalog cat)
{
    if (cat)
        DtToolbarCatalogSetVisible(cat, !cat->visible);
}
