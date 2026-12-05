/*
 * CDE - Common Desktop Environment
 *
 * Accounts & Servers setup dialog (Gmail, iCloud, Fastmail, M365, Custom
 * IMAP/SMTP, Local) + non-blocking pthread + XtAppAddInput IMAP sync for dtmail.
 */

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "OAuth2Client.h"

#include <Xm/Xm.h>
#include <Xm/DialogS.h>
#include <Xm/Form.h>
#include <Xm/LabelG.h>
#include <Xm/List.h>
#include <Xm/MessageB.h>
#include <Xm/PushB.h>
#include <Xm/RowColumn.h>
#include <Xm/Separator.h>
#include <Xm/TextF.h>
#include <Xm/ToggleB.h>
#include <X11/cursorfont.h>

#include "AccountSetupDialog.h"
#include "CurlMailEngine.h"
#include "FolderSidebar.h"
#include "MailAccountStore.h"

static Widget g_acct_shell = NULL;
static Widget g_acct_list = NULL;
static Widget g_tf_name = NULL;
static Widget g_tf_email = NULL;
static Widget g_tf_user = NULL;
static Widget g_tf_pass = NULL;
static Widget g_tf_ihost = NULL;
static Widget g_tf_iport = NULL;
static Widget g_tf_shost = NULL;
static Widget g_tf_sport = NULL;
static Widget g_tf_oauth_cid = NULL;
static Widget g_tf_sig = NULL;
static Widget g_lbl_status = NULL;
static Widget g_rb_auth_pass = NULL;
static Widget g_rb_auth_oauth = NULL;
static Widget g_rb_auth_local = NULL;
static DtMailSyncDoneCb g_sync_cb = NULL;
static void *g_sync_ud = NULL;
static int g_sync_in_flight = 0;
static int g_test_in_flight = 0;
static Widget g_test_btn = NULL;
static char g_pass_real[512] = "";
static int g_pass_suppress = 0;

static void
pass_clear_field(void)
{
    memset(g_pass_real, 0, sizeof(g_pass_real));
    if (g_tf_pass) {
        g_pass_suppress = 1;
        XmTextFieldSetString(g_tf_pass, (char *)"");
        g_pass_suppress = 0;
    }
}

static void
pass_modify_verify_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)cd;
    XmTextVerifyCallbackStruct *cbs = (XmTextVerifyCallbackStruct *)call_data;
    if (!cbs || g_pass_suppress) return;

    size_t cur_len = strlen(g_pass_real);
    size_t start = (cbs->startPos >= 0) ? (size_t)cbs->startPos : 0;
    size_t end   = (cbs->endPos   >= 0) ? (size_t)cbs->endPos   : 0;
    if (start > cur_len) start = cur_len;
    if (end > cur_len)   end   = cur_len;
    if (end < start)     end   = start;

    size_t ins_len = (cbs->text && cbs->text->ptr && cbs->text->length > 0)
                     ? (size_t)cbs->text->length : 0;
    size_t tail_len = cur_len - end;
    if (start + ins_len + tail_len >= sizeof(g_pass_real)) {
        cbs->doit = False;
        return;
    }
    memmove(g_pass_real + start + ins_len, g_pass_real + end, tail_len + 1);
    if (ins_len > 0) {
        memcpy(g_pass_real + start, cbs->text->ptr, ins_len);
        /* Mask echoed characters with '*' */
        for (size_t i = 0; i < ins_len; i++) {
            cbs->text->ptr[i] = '*';
        }
    }
}

static void
notify_accounts_changed(void)
{
    if (g_sync_cb) {
        g_sync_cb(0, NULL, g_sync_ud);
    }
}

typedef struct {
    int pipe_fd[2];
    XtInputId input_id;
    DtMailSyncDoneCb cb;
    void *ud;
    int acct_count;
    DtMailAccount accts[DTMAIL_MAX_ACCOUNTS];
    char secrets[DTMAIL_MAX_ACCOUNTS][512];
    char mbox_paths[DTMAIL_MAX_ACCOUNTS][1024];
    int total_added;
    int errors;
    char last_err[256];
} AsyncSyncJob;

static void
set_dlg_status(const char *msg)
{
    if (!g_lbl_status) return;
    XmString s = XmStringCreateLocalized((char *)(msg ? msg : " "));
    XtVaSetValues(g_lbl_status, XmNlabelString, s, NULL);
    XmStringFree(s);
}

static void *
sync_worker_fn(void *arg)
{
    AsyncSyncJob *job = (AsyncSyncJob *)arg;
    for (int i = 0; i < job->acct_count; i++) {
        const DtMailAccount *a = &job->accts[i];
        if (!a->enabled || !a->imap_host[0])
            continue;
        int added = 0;
        char err[256] = "";
        int rc = dtmail_imap_sync_folder(a, job->secrets[i], "INBOX",
                                         job->mbox_paths[i], &added,
                                         err, sizeof(err));
        if (rc != 0 && a->auth_mode == DTMAIL_AUTH_OAUTH2) {
            /* Retry once after refreshing expired OAuth2 access token */
            char fresh_tok[2048] = "";
            if (dtmail_oauth2_ensure_access_token(a, fresh_tok, sizeof(fresh_tok), 1,
                                                  err, sizeof(err)) == 0) {
                rc = dtmail_imap_sync_folder(a, fresh_tok, "INBOX",
                                             job->mbox_paths[i], &added,
                                             err, sizeof(err));
            }
        }
        if (rc == 0) {
            job->total_added += added;
        } else {
            job->errors++;
            snprintf(job->last_err, sizeof(job->last_err), "%s", err);
        }
    }
    char done = '1';
    (void)write(job->pipe_fd[1], &done, 1);
    return NULL;
}

static void
sync_pipe_ready_cb(XtPointer cd, int *fd, XtInputId *id)
{
    (void)fd;
    AsyncSyncJob *job = (AsyncSyncJob *)cd;
    if (!job) return;
    char buf[16];
    (void)read(job->pipe_fd[0], buf, sizeof(buf));
    if (id) XtRemoveInput(*id);
    close(job->pipe_fd[0]);
    close(job->pipe_fd[1]);

    char msg[320];
    if (job->errors > 0) {
        snprintf(msg, sizeof(msg), "Mail sync finished (%d new, %d error: %s)",
                 job->total_added, job->errors, job->last_err);
    } else {
        snprintf(msg, sizeof(msg), "Mail sync complete (%d new message%s).",
                 job->total_added, job->total_added == 1 ? "" : "s");
    }
    set_dlg_status(msg);
    DtMailSyncDoneCb cb = job->cb;
    void *ud = job->ud;
    int added = job->total_added;
    free(job);
    g_sync_in_flight = 0;

    if (cb) cb(added, msg, ud);
}

int
dtmail_sync_in_flight(void)
{
    return g_sync_in_flight;
}

void
dtmail_start_async_sync(XtAppContext app, DtMailSyncDoneCb on_sync_done, void *user_data)
{
    if (!app || g_sync_in_flight)
        return;
    int n = dtmail_accounts_count();
    if (n <= 0)
        return;

    AsyncSyncJob *job = (AsyncSyncJob *)calloc(1, sizeof(AsyncSyncJob));
    if (!job) return;
    if (pipe(job->pipe_fd) != 0) {
        free(job);
        return;
    }
    job->cb = on_sync_done;
    job->ud = user_data;
    job->acct_count = n;
    for (int i = 0; i < n; i++) {
        const DtMailAccount *a = dtmail_accounts_get(i);
        job->accts[i] = *a;
        const char *kind = (a->auth_mode == DTMAIL_AUTH_OAUTH2) ? "oauth_access" : "password";
        (void)dtmail_keyring_lookup(a->id, kind, job->secrets[i], sizeof(job->secrets[i]));
        (void)dtmail_account_folder_path(a->id, "INBOX", job->mbox_paths[i], sizeof(job->mbox_paths[i]));
    }

    g_sync_in_flight = 1;
    set_dlg_status("Syncing mail in background...");
    job->input_id = XtAppAddInput(app, job->pipe_fd[0], (XtPointer)XtInputReadMask,
                                  sync_pipe_ready_cb, job);

    pthread_t tid;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&tid, &attr, sync_worker_fn, job) != 0) {
        XtRemoveInput(job->input_id);
        close(job->pipe_fd[0]);
        close(job->pipe_fd[1]);
        free(job);
        g_sync_in_flight = 0;
    }
    pthread_attr_destroy(&attr);
}

static void
rebuild_acct_list(void)
{
    if (!g_acct_list) return;
    XmListDeleteAllItems(g_acct_list);
    int n = dtmail_accounts_count();
    for (int i = 0; i < n; i++) {
        const DtMailAccount *a = dtmail_accounts_get(i);
        char line[768];
        if (a->auth_mode == DTMAIL_AUTH_SENDMAIL_LOCAL) {
            snprintf(line, sizeof(line), "[Local] %s <%s>", a->name, a->email);
        } else {
            snprintf(line, sizeof(line), "[%s] %s <%s>  (%s:%d / %s:%d)",
                     a->auth_mode == DTMAIL_AUTH_OAUTH2 ? "OAuth2" : "IMAP",
                     a->name, a->email,
                     a->imap_host, a->imap_port,
                     a->smtp_host, a->smtp_port);
        }
        XmString xs = XmStringCreateLocalized(line);
        XmListAddItemUnselected(g_acct_list, xs, 0);
        XmStringFree(xs);
    }
}

static DtMailOAuthProvider g_cur_oauth_provider = DTMAIL_OAUTH_NONE;
static char g_cur_oauth_auth_url[512] = "";
static char g_cur_oauth_token_url[512] = "";

static void
populate_form_from_account(const DtMailAccount *a)
{
    if (!a) return;
    g_cur_oauth_provider = a->oauth_provider;
    snprintf(g_cur_oauth_auth_url, sizeof(g_cur_oauth_auth_url), "%s", a->oauth_auth_url);
    snprintf(g_cur_oauth_token_url, sizeof(g_cur_oauth_token_url), "%s", a->oauth_token_url);
    char pbuf[16];
    XmTextFieldSetString(g_tf_name, (char *)a->name);
    XmTextFieldSetString(g_tf_email, (char *)a->email);
    XmTextFieldSetString(g_tf_user, (char *)a->username);
    XmTextFieldSetString(g_tf_ihost, (char *)a->imap_host);
    snprintf(pbuf, sizeof(pbuf), "%d", a->imap_port);
    XmTextFieldSetString(g_tf_iport, pbuf);
    XmTextFieldSetString(g_tf_shost, (char *)a->smtp_host);
    snprintf(pbuf, sizeof(pbuf), "%d", a->smtp_port);
    XmTextFieldSetString(g_tf_sport, pbuf);
    if (g_tf_oauth_cid)
        XmTextFieldSetString(g_tf_oauth_cid, (char *)a->oauth_client_id);
    if (g_tf_sig)
        XmTextFieldSetString(g_tf_sig, (char *)a->signature);
    XmToggleButtonSetState(g_rb_auth_pass, a->auth_mode == DTMAIL_AUTH_PASSWORD, False);
    XmToggleButtonSetState(g_rb_auth_oauth, a->auth_mode == DTMAIL_AUTH_OAUTH2, False);
    XmToggleButtonSetState(g_rb_auth_local, a->auth_mode == DTMAIL_AUTH_SENDMAIL_LOCAL, False);
    pass_clear_field();
}

static void
read_account_from_form(DtMailAccount *a, char *pass_out, size_t pass_len)
{
    memset(a, 0, sizeof(*a));
    char *s_name  = XmTextFieldGetString(g_tf_name);
    char *s_email = XmTextFieldGetString(g_tf_email);
    char *s_user  = XmTextFieldGetString(g_tf_user);
    char *s_ihost = XmTextFieldGetString(g_tf_ihost);
    char *s_iport = XmTextFieldGetString(g_tf_iport);
    char *s_shost = XmTextFieldGetString(g_tf_shost);
    char *s_sport = XmTextFieldGetString(g_tf_sport);
    char *s_ocid  = g_tf_oauth_cid ? XmTextFieldGetString(g_tf_oauth_cid) : NULL;
    char *s_sig   = g_tf_sig ? XmTextFieldGetString(g_tf_sig) : NULL;

    snprintf(a->name, sizeof(a->name), "%s", (s_name && s_name[0]) ? s_name : "Mail Account");
    snprintf(a->email, sizeof(a->email), "%s", s_email ? s_email : "");
    snprintf(a->username, sizeof(a->username), "%s", (s_user && s_user[0]) ? s_user : a->email);
    dtmail_sanitize_path_component(a->email[0] ? a->email : a->name, a->id, sizeof(a->id));
    snprintf(a->imap_host, sizeof(a->imap_host), "%s", s_ihost ? s_ihost : "");
    a->imap_port = (s_iport && atoi(s_iport) > 0) ? atoi(s_iport) : 993;
    a->imap_tls = (a->imap_port == 143) ? DTMAIL_TLS_STARTTLS : DTMAIL_TLS_IMPLICIT;
    snprintf(a->smtp_host, sizeof(a->smtp_host), "%s", s_shost ? s_shost : "");
    a->smtp_port = (s_sport && atoi(s_sport) > 0) ? atoi(s_sport) : 587;
    a->smtp_tls = (a->smtp_port == 465) ? DTMAIL_TLS_IMPLICIT : DTMAIL_TLS_STARTTLS;
    if (s_ocid && s_ocid[0])
        snprintf(a->oauth_client_id, sizeof(a->oauth_client_id), "%s", s_ocid);
    if (s_sig && s_sig[0])
        snprintf(a->signature, sizeof(a->signature), "%s", s_sig);
    if (XmToggleButtonGetState(g_rb_auth_oauth)) {
        a->auth_mode = DTMAIL_AUTH_OAUTH2;
        a->oauth_provider = g_cur_oauth_provider;
        snprintf(a->oauth_auth_url, sizeof(a->oauth_auth_url), "%s", g_cur_oauth_auth_url);
        snprintf(a->oauth_token_url, sizeof(a->oauth_token_url), "%s", g_cur_oauth_token_url);
    } else if (XmToggleButtonGetState(g_rb_auth_local))
        a->auth_mode = DTMAIL_AUTH_SENDMAIL_LOCAL;
    else
        a->auth_mode = DTMAIL_AUTH_PASSWORD;
    a->enabled = 1;
    a->sync_interval_sec = 300;

    if (pass_out && pass_len > 0)
        snprintf(pass_out, pass_len, "%s", g_pass_real);

    if (s_name) XtFree(s_name);
    if (s_email) XtFree(s_email);
    if (s_user) XtFree(s_user);
    if (s_ihost) XtFree(s_ihost);
    if (s_iport) XtFree(s_iport);
    if (s_shost) XtFree(s_shost);
    if (s_sport) XtFree(s_sport);
    if (s_ocid) XtFree(s_ocid);
    if (s_sig) XtFree(s_sig);
}

static void
preset_btn_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)call_data;
    const char *preset = (const char *)cd;
    DtMailAccount a;
    char dummy[8];
    read_account_from_form(&a, dummy, sizeof(dummy));
    dtmail_account_apply_preset(&a, preset);
    populate_form_from_account(&a);
    char msg[128];
    snprintf(msg, sizeof(msg), "Applied %s preset. Enter your email & password (or OAuth2).", preset);
    set_dlg_status(msg);
}

static void
acct_list_select_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)cd;
    XmListCallbackStruct *cbs = (XmListCallbackStruct *)call_data;
    if (!cbs) return;
    const DtMailAccount *a = dtmail_accounts_get(cbs->item_position - 1);
    if (a) populate_form_from_account(a);
}

static void
save_acct_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)cd; (void)call_data;
    DtMailAccount a;
    char pass[256] = "";
    read_account_from_form(&a, pass, sizeof(pass));
    if (!a.email[0]) {
        set_dlg_status("Please enter your email address.");
        return;
    }
    if (dtmail_accounts_upsert(&a) < 0) {
        set_dlg_status("Account limit reached.");
        return;
    }
    char path[1024];
    if (dtmail_accounts_default_path(path, sizeof(path)) == 0)
        (void)dtmail_accounts_save_file(path);
    if (pass[0]) {
        const char *kind = (a.auth_mode == DTMAIL_AUTH_OAUTH2) ? "oauth_access" : "password";
        (void)dtmail_keyring_store(a.id, kind, pass);
        pass_clear_field();
    }
    rebuild_acct_list();
    set_dlg_status("Account saved (credentials stored in desktop keyring).");
    notify_accounts_changed();
}

typedef struct {
    int pipe_fd[2];
    XtInputId input_id;
    DtMailAccount acct;
    char pass[256];
    int rc;
    char err[256];
} AsyncTestJob;

static void *
test_conn_worker(void *arg)
{
    AsyncTestJob *job = (AsyncTestJob *)arg;
    job->rc = dtmail_imap_test_connection(&job->acct, job->pass, job->err, sizeof(job->err));
    char done = '1';
    (void)write(job->pipe_fd[1], &done, 1);
    return NULL;
}

static void
test_conn_ready_cb(XtPointer cd, int *fd, XtInputId *id)
{
    (void)fd;
    AsyncTestJob *job = (AsyncTestJob *)cd;
    if (!job) return;
    char buf[8];
    (void)read(job->pipe_fd[0], buf, sizeof(buf));
    if (id) XtRemoveInput(*id);
    close(job->pipe_fd[0]);
    close(job->pipe_fd[1]);

    if (g_acct_shell && XtIsRealized(g_acct_shell)) {
        XUndefineCursor(XtDisplay(g_acct_shell), XtWindow(g_acct_shell));
    }
    if (g_test_btn) XtSetSensitive(g_test_btn, True);
    g_test_in_flight = 0;

    if (job->rc == 0) {
        set_dlg_status("Connection succeeded! IMAP TLS login verified.");
    } else {
        set_dlg_status(job->err[0] ? job->err : "IMAP connection test failed.");
    }
    memset(job->pass, 0, sizeof(job->pass));
    free(job);
}

static void
test_conn_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)cd; (void)call_data;
    if (g_test_in_flight) return;
    AsyncTestJob *job = (AsyncTestJob *)calloc(1, sizeof(AsyncTestJob));
    if (!job) return;
    read_account_from_form(&job->acct, job->pass, sizeof(job->pass));
    if (!job->pass[0]) {
        const char *kind = (job->acct.auth_mode == DTMAIL_AUTH_OAUTH2) ? "oauth_access" : "password";
        (void)dtmail_keyring_lookup(job->acct.id, kind, job->pass, sizeof(job->pass));
    }
    if (pipe(job->pipe_fd) != 0) {
        free(job);
        set_dlg_status("Could not start connection test.");
        return;
    }

    g_test_in_flight = 1;
    if (g_test_btn) XtSetSensitive(g_test_btn, False);
    set_dlg_status("Testing connection...");
    if (g_acct_shell && XtIsRealized(g_acct_shell)) {
        Cursor watch = XCreateFontCursor(XtDisplay(g_acct_shell), XC_watch);
        XDefineCursor(XtDisplay(g_acct_shell), XtWindow(g_acct_shell), watch);
        XFreeCursor(XtDisplay(g_acct_shell), watch);
        XFlush(XtDisplay(g_acct_shell));
    }

    job->input_id = XtAppAddInput(XtWidgetToApplicationContext(w),
                                  job->pipe_fd[0], (XtPointer)XtInputReadMask,
                                  test_conn_ready_cb, job);
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &attr, test_conn_worker, job) != 0) {
        XtRemoveInput(job->input_id);
        close(job->pipe_fd[0]);
        close(job->pipe_fd[1]);
        free(job);
        g_test_in_flight = 0;
        if (g_test_btn) XtSetSensitive(g_test_btn, True);
        if (g_acct_shell && XtIsRealized(g_acct_shell)) {
            XUndefineCursor(XtDisplay(g_acct_shell), XtWindow(g_acct_shell));
        }
        set_dlg_status("Could not start connection test thread.");
    }
    pthread_attr_destroy(&attr);
}

typedef struct {
    DtMailAccount acct;
    DtMailPkcePair pkce;
    int listen_fd;
    int port;
    int pipe_fd[2];
    XtInputId input_id;
    int ok;
    char status_msg[320];
} OAuth2ThreadCtx;

static void *
oauth2_worker_thread(void *arg)
{
    OAuth2ThreadCtx *ctx = (OAuth2ThreadCtx *)arg;
    char code[512] = "";
    if (dtmail_oauth2_loopback_wait_code(ctx->listen_fd, ctx->pkce.state, 180,
                                         code, sizeof(code)) == 0) {
        char redir[128];
        snprintf(redir, sizeof(redir), "http://127.0.0.1:%d/callback", ctx->port);
        DtMailOAuthTokens tok;
        char err[256] = "";
        if (dtmail_oauth2_exchange_code(&ctx->acct, code, ctx->pkce.code_verifier,
                                        redir, &tok, err, sizeof(err)) == 0) {
            (void)dtmail_keyring_store(ctx->acct.id, "oauth_access", tok.access_token);
            if (tok.refresh_token[0]) {
                (void)dtmail_keyring_store(ctx->acct.id, "oauth_refresh", tok.refresh_token);
            }
            ctx->ok = 1;
            snprintf(ctx->status_msg, sizeof(ctx->status_msg),
                     "OAuth2 sign-in succeeded for %s.", ctx->acct.email);
        } else {
            ctx->ok = 0;
            snprintf(ctx->status_msg, sizeof(ctx->status_msg),
                     "OAuth2 token exchange failed: %s", err[0] ? err : "unknown error");
        }
    } else {
        ctx->ok = 0;
        snprintf(ctx->status_msg, sizeof(ctx->status_msg),
                 "OAuth2 sign-in timed out or was cancelled.");
    }
    close(ctx->listen_fd);
    char done = '1';
    (void)write(ctx->pipe_fd[1], &done, 1);
    return NULL;
}

static void
oauth2_pipe_ready_cb(XtPointer cd, int *fd, XtInputId *id)
{
    (void)fd;
    OAuth2ThreadCtx *ctx = (OAuth2ThreadCtx *)cd;
    if (!ctx) return;
    char buf[8];
    (void)read(ctx->pipe_fd[0], buf, sizeof(buf));
    if (id) XtRemoveInput(*id);
    close(ctx->pipe_fd[0]);
    close(ctx->pipe_fd[1]);
    set_dlg_status(ctx->status_msg);
    if (ctx->ok) {
        char path[1024];
        if (dtmail_accounts_default_path(path, sizeof(path)) == 0)
            (void)dtmail_accounts_save_file(path);
        rebuild_acct_list();
        notify_accounts_changed();
    }
    free(ctx);
}

static void
oauth2_signin_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)cd; (void)call_data;
    DtMailAccount a;
    char pass[256] = "";
    read_account_from_form(&a, pass, sizeof(pass));
    if (!a.email[0]) {
        set_dlg_status("Enter your email address before starting OAuth2 sign-in.");
        return;
    }
    a.auth_mode = DTMAIL_AUTH_OAUTH2;
    (void)dtmail_accounts_upsert(&a);

    DtMailPkcePair pkce;
    int port = 0;
    if (dtmail_oauth2_generate_pkce(&pkce) != 0) {
        set_dlg_status("Failed to initialize PKCE challenge.");
        return;
    }
    int lfd = dtmail_oauth2_loopback_listen(&port);
    if (lfd < 0) {
        set_dlg_status("Could not open local OAuth2 loopback listener.");
        return;
    }
    char auth_url[1024] = "";
    if (dtmail_oauth2_build_auth_url(&a, &pkce, port, auth_url, sizeof(auth_url)) != 0) {
        close(lfd);
        set_dlg_status("Failed to build OAuth2 authorization URL.");
        return;
    }
    OAuth2ThreadCtx *ctx = (OAuth2ThreadCtx *)calloc(1, sizeof(OAuth2ThreadCtx));
    if (!ctx) { close(lfd); return; }
    if (pipe(ctx->pipe_fd) != 0) {
        close(lfd);
        free(ctx);
        set_dlg_status("Could not initialize OAuth2 notification pipe.");
        return;
    }
    ctx->acct = a;
    ctx->pkce = pkce;
    ctx->listen_fd = lfd;
    ctx->port = port;
    ctx->input_id = XtAppAddInput(XtWidgetToApplicationContext(w),
                                  ctx->pipe_fd[0], (XtPointer)XtInputReadMask,
                                  oauth2_pipe_ready_cb, ctx);
    pthread_t th;
    if (pthread_create(&th, NULL, oauth2_worker_thread, ctx) == 0) {
        pthread_detach(th);
        (void)dtmail_oauth2_open_browser(auth_url);
        set_dlg_status("Opened browser for OAuth2 sign-in (waiting on loopback callback)...");
    } else {
        XtRemoveInput(ctx->input_id);
        close(ctx->pipe_fd[0]);
        close(ctx->pipe_fd[1]);
        close(lfd);
        free(ctx);
        set_dlg_status("Could not start OAuth2 sign-in thread.");
    }
}

static void
sync_now_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)cd; (void)call_data;
    dtmail_start_async_sync(XtWidgetToApplicationContext(w), g_sync_cb, g_sync_ud);
}

static void
remove_confirm_ok_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)call_data;
    int idx = (int)(intptr_t)cd;
    const DtMailAccount *a = dtmail_accounts_get(idx);
    if (a) {
        (void)dtmail_keyring_clear(a->id, "password");
        (void)dtmail_keyring_clear(a->id, "oauth_access");
        (void)dtmail_keyring_clear(a->id, "oauth_refresh");
    }
    dtmail_accounts_remove(idx);
    char path[1024];
    if (dtmail_accounts_default_path(path, sizeof(path)) == 0)
        (void)dtmail_accounts_save_file(path);
    pass_clear_field();
    rebuild_acct_list();
    set_dlg_status("Account removed.");
    notify_accounts_changed();
    XtDestroyWidget(XtParent(w));
}

static void
remove_confirm_cancel_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)cd; (void)call_data;
    XtDestroyWidget(XtParent(w));
}

static void
remove_acct_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)cd; (void)call_data;
    int *pos = NULL;
    int cnt = 0;
    if (XmListGetSelectedPos(g_acct_list, &pos, &cnt) && cnt > 0 && pos) {
        int idx = pos[0] - 1;
        XtFree((char *)pos);
        const DtMailAccount *a = dtmail_accounts_get(idx);
        if (!a) return;

        char prompt[384];
        snprintf(prompt, sizeof(prompt),
                 "Remove account \"%s\" <%s> and clear its saved credentials?",
                 a->name[0] ? a->name : a->id, a->email);
        XmString msg = XmStringCreateLocalized(prompt);
        XmString title = XmStringCreateLocalized((char *)"Confirm Account Removal");
        XmString ok_lbl = XmStringCreateLocalized((char *)"Remove");
        Arg al[6];
        int ac = 0;
        XtSetArg(al[ac], XmNmessageString, msg); ac++;
        XtSetArg(al[ac], XmNdialogTitle, title); ac++;
        XtSetArg(al[ac], XmNokLabelString, ok_lbl); ac++;
        XtSetArg(al[ac], XmNdialogStyle, XmDIALOG_PRIMARY_APPLICATION_MODAL); ac++;
        Widget dlg = XmCreateQuestionDialog(g_acct_shell, (char *)"confirmRemoveAcct", al, ac);
        XmStringFree(msg);
        XmStringFree(title);
        XmStringFree(ok_lbl);
        Widget help_b = XmMessageBoxGetChild(dlg, XmDIALOG_HELP_BUTTON);
        if (help_b) XtUnmanageChild(help_b);
        XtAddCallback(dlg, XmNokCallback, remove_confirm_ok_cb, (XtPointer)(intptr_t)idx);
        XtAddCallback(dlg, XmNcancelCallback, remove_confirm_cancel_cb, NULL);
        XtManageChild(dlg);
    }
}

static void
close_acct_cb(Widget w, XtPointer cd, XtPointer call_data)
{
    (void)w; (void)cd; (void)call_data;
    if (g_acct_shell) XtPopdown(g_acct_shell);
}

static Widget
make_labeled_row(Widget parent, Widget top_w, const char *label, int cols, Widget *out_tf)
{
    XmString ls = XmStringCreateLocalized((char *)label);
    Widget lbl = XtVaCreateManagedWidget("acctLbl", xmLabelGadgetClass, parent,
        XmNlabelString, ls,
        XmNtopAttachment, top_w ? XmATTACH_WIDGET : XmATTACH_FORM,
        XmNtopWidget, top_w,
        XmNtopOffset, 6,
        XmNleftAttachment, XmATTACH_FORM,
        XmNwidth, 110,
        XmNalignment, XmALIGNMENT_END,
        NULL);
    XmStringFree(ls);

    Widget tf = XtVaCreateManagedWidget("acctTf", xmTextFieldWidgetClass, parent,
        XmNcolumns, cols,
        XmNtopAttachment, top_w ? XmATTACH_WIDGET : XmATTACH_FORM,
        XmNtopWidget, top_w,
        XmNtopOffset, 4,
        XmNleftAttachment, XmATTACH_WIDGET,
        XmNleftWidget, lbl,
        XmNleftOffset, 6,
        XmNrightAttachment, XmATTACH_FORM,
        NULL);
    if (out_tf) *out_tf = tf;
    return tf;
}

void
dtmail_show_accounts_dialog(Widget parent, DtMailSyncDoneCb on_sync_done, void *user_data)
{
    if (!parent) return;
    g_sync_cb = on_sync_done;
    g_sync_ud = user_data;

    if (!g_acct_shell) {
        g_acct_shell = XtVaCreatePopupShell("accountsSetupDialog",
            xmDialogShellWidgetClass, parent,
            XmNtitle, "Mailer : Accounts & Servers",
            XmNdeleteResponse, XmUNMAP,
            NULL);

        Widget form = XtVaCreateWidget("acctForm", xmFormWidgetClass, g_acct_shell,
            XmNmarginWidth, 12,
            XmNmarginHeight, 12,
            XmNwidth, 620,
            NULL);

        Arg al[6];
        int ac = 0;
        XtSetArg(al[ac], XmNvisibleItemCount, 4); ac++;
        XtSetArg(al[ac], XmNselectionPolicy, XmSINGLE_SELECT); ac++;
        g_acct_list = XmCreateScrolledList(form, "acctList", al, ac);
        dtmail_list_apply_select_color(g_acct_list);
        XtVaSetValues(XtParent(g_acct_list),
            XmNtopAttachment, XmATTACH_FORM,
            XmNleftAttachment, XmATTACH_FORM,
            XmNrightAttachment, XmATTACH_FORM,
            NULL);
        XtAddCallback(g_acct_list, XmNsingleSelectionCallback, acct_list_select_cb, NULL);
        XtManageChild(g_acct_list);

        Widget preset_rc = XtVaCreateManagedWidget("presetRC", xmRowColumnWidgetClass, form,
            XmNorientation, XmHORIZONTAL,
            XmNspacing, 4,
            XmNtopAttachment, XmATTACH_WIDGET,
            XmNtopWidget, XtParent(g_acct_list),
            XmNtopOffset, 8,
            XmNleftAttachment, XmATTACH_FORM,
            XmNrightAttachment, XmATTACH_FORM,
            NULL);
        XmString pl = XmStringCreateLocalized((char *)"Preset:");
        XtVaCreateManagedWidget("presetLbl", xmLabelGadgetClass, preset_rc, XmNlabelString, pl, NULL);
        XmStringFree(pl);

        static const struct { const char *lbl; const char *key; } presets[] = {
            { "Gmail", "gmail" }, { "iCloud", "icloud" }, { "Fastmail", "fastmail" },
            { "JMAP", "fastmail_jmap" }, { "M365", "m365" }, { "Custom", "custom" }, { "Local", "local" }
        };
        for (int i = 0; i < 7; i++) {
            XmString ps = XmStringCreateLocalized((char *)presets[i].lbl);
            Widget pb = XtVaCreateManagedWidget("presetBtn", xmPushButtonWidgetClass, preset_rc,
                XmNlabelString, ps, NULL);
            XtAddCallback(pb, XmNactivateCallback, preset_btn_cb, (XtPointer)presets[i].key);
            XmStringFree(ps);
        }

        Widget r1 = make_labeled_row(form, preset_rc, "Account Name:", 32, &g_tf_name);
        Widget r2 = make_labeled_row(form, r1, "Email:", 32, &g_tf_email);
        Widget r3 = make_labeled_row(form, r2, "Username:", 32, &g_tf_user);
        Widget r4 = make_labeled_row(form, r3, "Password:", 32, &g_tf_pass);
        XtAddCallback(g_tf_pass, XmNmodifyVerifyCallback, pass_modify_verify_cb, NULL);
        Widget r5 = make_labeled_row(form, r4, "IMAP Host:", 26, &g_tf_ihost);
        Widget r6 = make_labeled_row(form, r5, "IMAP Port:", 8, &g_tf_iport);
        Widget r7 = make_labeled_row(form, r6, "SMTP Host:", 26, &g_tf_shost);
        Widget r8 = make_labeled_row(form, r7, "SMTP Port:", 8, &g_tf_sport);
        Widget r9 = make_labeled_row(form, r8, "OAuth Client ID:", 32, &g_tf_oauth_cid);
        Widget r10 = make_labeled_row(form, r9, "Signature:", 32, &g_tf_sig);

        Widget auth_rc = XtVaCreateManagedWidget("authRC", xmRowColumnWidgetClass, form,
            XmNorientation, XmHORIZONTAL,
            XmNradioBehavior, True,
            XmNspacing, 10,
            XmNtopAttachment, XmATTACH_WIDGET,
            XmNtopWidget, r10,
            XmNtopOffset, 8,
            XmNleftAttachment, XmATTACH_FORM,
            XmNrightAttachment, XmATTACH_FORM,
            NULL);
        XmString a1 = XmStringCreateLocalized((char *)"Password / App Password");
        g_rb_auth_pass = XtVaCreateManagedWidget("authPass", xmToggleButtonWidgetClass, auth_rc,
            XmNlabelString, a1, XmNset, True, NULL);
        XmStringFree(a1);
        XmString a2 = XmStringCreateLocalized((char *)"OAuth2 (XOAUTH2)");
        g_rb_auth_oauth = XtVaCreateManagedWidget("authOAuth", xmToggleButtonWidgetClass, auth_rc,
            XmNlabelString, a2, XmNset, False, NULL);
        XmStringFree(a2);
        XmString a3 = XmStringCreateLocalized((char *)"Local sendmail");
        g_rb_auth_local = XtVaCreateManagedWidget("authLocal", xmToggleButtonWidgetClass, auth_rc,
            XmNlabelString, a3, XmNset, False, NULL);
        XmStringFree(a3);

        XmString st_s = XmStringCreateLocalized((char *)"Select a preset or enter IMAP/SMTP details.");
        g_lbl_status = XtVaCreateManagedWidget("acctStatus", xmLabelGadgetClass, form,
            XmNlabelString, st_s,
            XmNtopAttachment, XmATTACH_WIDGET,
            XmNtopWidget, auth_rc,
            XmNtopOffset, 8,
            XmNleftAttachment, XmATTACH_FORM,
            XmNrightAttachment, XmATTACH_FORM,
            XmNalignment, XmALIGNMENT_BEGINNING,
            NULL);
        XmStringFree(st_s);

        Widget sep = XtVaCreateManagedWidget("acctSep", xmSeparatorWidgetClass, form,
            XmNtopAttachment, XmATTACH_WIDGET,
            XmNtopWidget, g_lbl_status,
            XmNtopOffset, 6,
            XmNleftAttachment, XmATTACH_FORM,
            XmNrightAttachment, XmATTACH_FORM,
            NULL);

        Widget btn_rc = XtVaCreateManagedWidget("acctBtns", xmRowColumnWidgetClass, form,
            XmNorientation, XmHORIZONTAL,
            XmNspacing, 8,
            XmNtopAttachment, XmATTACH_WIDGET,
            XmNtopWidget, sep,
            XmNtopOffset, 8,
            XmNbottomAttachment, XmATTACH_FORM,
            XmNleftAttachment, XmATTACH_FORM,
            XmNrightAttachment, XmATTACH_FORM,
            NULL);

        static const struct { const char *lbl; XtCallbackProc cb; } btns[] = {
            { "Save Account", save_acct_cb },
            { "Sign In (OAuth2)", oauth2_signin_cb },
            { "Test Connection", test_conn_cb },
            { "Sync Now", sync_now_cb },
            { "Remove", remove_acct_cb },
            { "Close", close_acct_cb }
        };
        for (int i = 0; i < 6; i++) {
            XmString bs = XmStringCreateLocalized((char *)btns[i].lbl);
            Widget b = XtVaCreateManagedWidget("acctBtn", xmPushButtonWidgetClass, btn_rc,
                XmNlabelString, bs, NULL);
            if (btns[i].cb == test_conn_cb) g_test_btn = b;
            XtAddCallback(b, XmNactivateCallback, btns[i].cb, NULL);
            XmStringFree(bs);
        }

        XtManageChild(form);
    }

    rebuild_acct_list();
    if (dtmail_accounts_count() > 0)
        populate_form_from_account(dtmail_accounts_get(0));
    XtPopup(g_acct_shell, XtGrabNone);
}
