/*
 * ToolbarRules.h - sensitivity and toggle state of the File Manager
 *                  toolbar items, as a toolkit-free rule table.
 *
 * Toolbar.c gathers the window state into DtfileToolbarInputs and asks
 * dtfile_toolbar_rule() for every catalogue id; tests/check-toolbar-rules.c
 * exercises the same function without X.  Keep it free of Xt/Motif.
 */

#ifndef _Dtfile_ToolbarRules_h
#define _Dtfile_ToolbarRules_h

#include <string.h>

typedef struct
{
    int can_back;            /* the active tab's history can step back       */
    int can_forward;         /* ... and forward                              */
    int can_up;              /* not at / and not at the restricted folder    */
    int can_home;            /* not restricted and not already at home       */
    int location_field;      /* the window has the editable location line    */
    int tab_room;            /* another tab can be opened                    */
    int writable;            /* the folder accepts new entries (W_OK|X_OK)   */
    int selected;            /* number of selected objects                   */
    int may_rename;          /* menuStates & RENAME                          */
    int may_trash;           /* menuStates & TRASH                           */
    int may_modify;          /* menuStates & MODIFY                          */
    int may_compress;        /* menuStates & COMPRESS_FILES                  */
    int may_extract;         /* menuStates & EXTRACT_ARCHIVE                 */
    int trash_ready;         /* the Trash directory is usable                */
    int new_folder_open;     /* the New Folder dialog of this window is open */
    int new_file_open;       /* the New File dialog of this window is open   */
    int undo_depth;          /* entries on the session undo stack            */
    int clipboard_available; /* CLIPBOARD may hold something to paste        */
    int visible_items;       /* objects shown in the folder                  */
    int list_view;           /* the view is the attribute list               */
    int show_hidden;         /* hidden objects are shown                     */
} DtfileToolbarInputs;

/*
 * Compute the state of toolbar item `id`.  Returns 0 for an unknown id
 * (the outputs are then left alone), else 1 with *sensitive set and, for
 * toggle and radio items, *set.  Push items leave *set alone.
 */
static inline int
dtfile_toolbar_rule(const char *id, const DtfileToolbarInputs *in,
                    int *sensitive, int *set)
{
#define DTFILE_RULE(name, sens) \
    if (strcmp(id, name) == 0) { *sensitive = (sens) ? 1 : 0; return 1; }
#define DTFILE_RULE_SET(name, sens, state) \
    if (strcmp(id, name) == 0) { *sensitive = (sens) ? 1 : 0; \
                                 *set = (state) ? 1 : 0; return 1; }

    if (!id || !in || !sensitive || !set)
        return 0;

    DTFILE_RULE("navBack", in->can_back)
    DTFILE_RULE("navForward", in->can_forward)
    DTFILE_RULE("navUp", in->can_up)
    DTFILE_RULE("navHome", in->can_home)
    DTFILE_RULE("goLocation", in->location_field)
    DTFILE_RULE("newTab", in->tab_room)
    DTFILE_RULE("newFolder", in->writable && !in->new_folder_open)
    DTFILE_RULE("newFile", in->writable && !in->new_file_open)
    DTFILE_RULE("cut", in->selected > 0 && in->writable)
    DTFILE_RULE("copy", in->selected > 0)
    DTFILE_RULE("paste", in->writable && in->clipboard_available)
    DTFILE_RULE("rename", in->may_rename && in->selected == 1 && in->writable)
    DTFILE_RULE("moveToTrash", in->may_trash && in->selected > 0 &&
                               in->writable && in->trash_ready)
    DTFILE_RULE("properties", in->may_modify && in->selected == 1)
    DTFILE_RULE("undo", in->undo_depth > 0)
    DTFILE_RULE("selectAll", in->visible_items > 0)
    DTFILE_RULE("compress", in->may_compress && in->selected > 0)
    DTFILE_RULE("extractHere", in->may_extract && in->selected == 1 && in->writable)
    DTFILE_RULE_SET("viewIcons", 1, !in->list_view)
    DTFILE_RULE_SET("viewList", 1, in->list_view)
    DTFILE_RULE_SET("showHidden", 1, in->show_hidden)
    DTFILE_RULE("refresh", 1)
    DTFILE_RULE("search", 1)
    DTFILE_RULE("openTerminal", 1)
    DTFILE_RULE("connectServer", 1)

#undef DTFILE_RULE
#undef DTFILE_RULE_SET
    return 0;
}

#endif /* _Dtfile_ToolbarRules_h */
