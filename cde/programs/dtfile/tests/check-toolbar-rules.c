/*
 * check-toolbar-rules.c - sensitivity and toggle state of the File Manager
 * toolbar items (ToolbarRules.h), without X.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../ToolbarRules.h"

static int failures = 0;

static void
expect(const char *what, const char *id, const DtfileToolbarInputs *in,
       int want_sensitive, int want_set)
{
    int sensitive = -1, set = -1;
    if (!dtfile_toolbar_rule(id, in, &sensitive, &set))
    {
        printf("FAIL %s: %s is not a known item\n", what, id);
        failures++;
        return;
    }
    if (sensitive != want_sensitive || (want_set >= 0 && set != want_set))
    {
        printf("FAIL %s: %s sensitive=%d set=%d, want %d/%d\n",
               what, id, sensitive, set, want_sensitive, want_set);
        failures++;
    }
}

/* A writable folder with three items, nothing selected, fresh history. */
static DtfileToolbarInputs
plain_folder(void)
{
    DtfileToolbarInputs in;
    memset(&in, 0, sizeof(in));
    in.can_up = 1;
    in.can_home = 1;
    in.location_field = 1;
    in.tab_room = 1;
    in.writable = 1;
    in.trash_ready = 1;
    in.clipboard_available = 1;
    in.visible_items = 1;
    return in;
}

int
main(void)
{
    static const char *const ids[] = {
        "navBack", "navForward", "navUp", "navHome", "goLocation", "newTab",
        "newFolder", "newFile", "cut", "copy", "paste", "rename",
        "moveToTrash", "properties", "undo", "selectAll", "compress",
        "extractHere", "viewIcons", "viewList", "showHidden", "refresh",
        "search", "openTerminal", "connectServer"
    };
    DtfileToolbarInputs in = plain_folder();
    int s = 0, t = 0;

    /* Every catalogue id has a rule; reserved and unknown ids do not. */
    for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); i++)
        if (!dtfile_toolbar_rule(ids[i], &in, &s, &t))
        {
            printf("FAIL no rule for %s\n", ids[i]);
            failures++;
        }
    if (dtfile_toolbar_rule("separator", &in, &s, &t) ||
        dtfile_toolbar_rule("space", &in, &s, &t) ||
        dtfile_toolbar_rule("bogus", &in, &s, &t) ||
        dtfile_toolbar_rule(NULL, &in, &s, &t))
    {
        printf("FAIL reserved or unknown id has a rule\n");
        failures++;
    }

    /* Nothing selected: selection commands are off, folder commands on. */
    expect("no selection", "navBack", &in, 0, -1);
    expect("no selection", "navForward", &in, 0, -1);
    expect("no selection", "navUp", &in, 1, -1);
    expect("no selection", "newFolder", &in, 1, -1);
    expect("no selection", "cut", &in, 0, -1);
    expect("no selection", "copy", &in, 0, -1);
    expect("no selection", "paste", &in, 1, -1);
    expect("no selection", "rename", &in, 0, -1);
    expect("no selection", "moveToTrash", &in, 0, -1);
    expect("no selection", "properties", &in, 0, -1);
    expect("no selection", "undo", &in, 0, -1);
    expect("no selection", "selectAll", &in, 1, -1);
    expect("no selection", "viewIcons", &in, 1, 1);
    expect("no selection", "viewList", &in, 1, 0);
    expect("no selection", "showHidden", &in, 1, 0);

    /* One file selected (Activate*Select set RENAME, TRASH, MODIFY ...). */
    in.selected = 1;
    in.may_rename = in.may_trash = in.may_modify = in.may_compress = 1;
    expect("one selected", "cut", &in, 1, -1);
    expect("one selected", "copy", &in, 1, -1);
    expect("one selected", "rename", &in, 1, -1);
    expect("one selected", "moveToTrash", &in, 1, -1);
    expect("one selected", "properties", &in, 1, -1);
    expect("one selected", "compress", &in, 1, -1);
    expect("one selected, not an archive", "extractHere", &in, 0, -1);
    in.may_extract = 1;
    expect("one archive selected", "extractHere", &in, 1, -1);

    /* Several selected: ActivateMultipleSelect clears RENAME and MODIFY;
     * Cut and Copy follow the selection count, not the Move to/Copy to
     * bits. */
    in.selected = 3;
    in.may_rename = in.may_modify = in.may_extract = 0;
    expect("three selected", "cut", &in, 1, -1);
    expect("three selected", "copy", &in, 1, -1);
    expect("three selected", "rename", &in, 0, -1);
    expect("three selected", "properties", &in, 0, -1);
    expect("three selected", "moveToTrash", &in, 1, -1);
    expect("three selected", "extractHere", &in, 0, -1);

    /* Read-only folder: nothing may be created, cut, renamed, trashed or
     * pasted there; copying out still works. */
    in.writable = 0;
    expect("read-only", "newFolder", &in, 0, -1);
    expect("read-only", "newFile", &in, 0, -1);
    expect("read-only", "cut", &in, 0, -1);
    expect("read-only", "copy", &in, 1, -1);
    expect("read-only", "paste", &in, 0, -1);
    expect("read-only", "moveToTrash", &in, 0, -1);
    in.selected = 1;
    in.may_rename = 1;
    expect("read-only", "rename", &in, 0, -1);
    in.may_extract = 1;
    expect("read-only", "extractHere", &in, 0, -1);

    /* Trash not usable. */
    in = plain_folder();
    in.selected = 1;
    in.may_trash = 1;
    in.trash_ready = 0;
    expect("trash missing", "moveToTrash", &in, 0, -1);

    /* Open dialogs, history, home, restricted view, tabs, undo. */
    in = plain_folder();
    in.new_folder_open = 1;
    expect("new folder dialog open", "newFolder", &in, 0, -1);
    expect("new folder dialog open", "newFile", &in, 1, -1);
    in.can_back = 1;
    expect("history", "navBack", &in, 1, -1);
    expect("history", "navForward", &in, 0, -1);
    in.can_home = 0;
    expect("at home", "navHome", &in, 0, -1);
    in.can_up = 0;
    expect("at /", "navUp", &in, 0, -1);
    in.location_field = 0;
    expect("Application Manager", "goLocation", &in, 0, -1);
    in.tab_room = 0;
    expect("16 tabs", "newTab", &in, 0, -1);
    in.undo_depth = 2;
    expect("undo stack", "undo", &in, 1, -1);
    in.clipboard_available = 0;
    expect("empty clipboard", "paste", &in, 0, -1);
    in.visible_items = 0;
    expect("empty folder", "selectAll", &in, 0, -1);

    /* View radio pair and the hidden toggle follow the window. */
    in.list_view = 1;
    in.show_hidden = 1;
    expect("list view", "viewIcons", &in, 1, 0);
    expect("list view", "viewList", &in, 1, 1);
    expect("hidden shown", "showHidden", &in, 1, 1);

    /* Folder-wide tools never depend on the selection. */
    memset(&in, 0, sizeof(in));
    expect("always", "refresh", &in, 1, -1);
    expect("always", "search", &in, 1, -1);
    expect("always", "openTerminal", &in, 1, -1);
    expect("always", "connectServer", &in, 1, -1);

    if (failures)
    {
        printf("%d toolbar rule check(s) failed\n", failures);
        return 1;
    }
    printf("toolbar rules: all checks passed\n");
    return 0;
}
