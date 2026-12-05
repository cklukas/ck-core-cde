#ifndef DTMAIL_FOLDER_SIDEBAR_H
#define DTMAIL_FOLDER_SIDEBAR_H

#include <Xm/Xm.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*DtMailFolderSelectCB)(const char *mbox_path, void *userdata);

typedef enum {
    DTMAIL_FOLDER_ACT_MARK_ALL_READ = 0,
    DTMAIL_FOLDER_ACT_SYNC,
    DTMAIL_FOLDER_ACT_EMPTY,
    DTMAIL_FOLDER_ACT_OPEN_NEW_WINDOW
} DtMailFolderAction;

typedef void (*DtMailFolderActionCB)(DtMailFolderAction action,
                                     const char *mbox_path,
                                     void *userdata);

typedef struct DtMailFolderSidebar DtMailFolderSidebar;

DtMailFolderSidebar *dtmail_folder_sidebar_create(
    Widget parent_form,
    Widget right_pane,
    DtMailFolderSelectCB on_select,
    void *userdata);

void dtmail_folder_sidebar_set_action_cb(DtMailFolderSidebar *sb,
                                         DtMailFolderActionCB on_action,
                                         void *userdata);
int  dtmail_count_mbox_unread(const char *path);

void dtmail_folder_sidebar_destroy(DtMailFolderSidebar *sb);
void dtmail_folder_sidebar_refresh(DtMailFolderSidebar *sb);
void dtmail_folder_sidebar_set_visible(DtMailFolderSidebar *sb, int visible);
int  dtmail_folder_sidebar_is_visible(const DtMailFolderSidebar *sb);
Widget dtmail_folder_sidebar_widget(const DtMailFolderSidebar *sb);
/* The resize grip beside the sidebar, or NULL. */
Widget dtmail_folder_sidebar_sash_widget(const DtMailFolderSidebar *sb);
void dtmail_folder_sidebar_set_top_widget(DtMailFolderSidebar *sb, Widget top_w);
void dtmail_folder_sidebar_select_path(DtMailFolderSidebar *sb, const char *mbox_path);

/* Give an XmList a selection bar that stands out from its background and
 * keeps the list foreground readable on it (dtmail_pick_select_rgb). */
void dtmail_list_apply_select_color(Widget list_w);

#ifdef __cplusplus
}
#endif

#endif /* DTMAIL_FOLDER_SIDEBAR_H */
