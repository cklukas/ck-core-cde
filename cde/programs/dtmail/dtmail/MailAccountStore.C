/*
 * CDE - Common Desktop Environment
 *
 * Multi-account configuration store (~/.dt/dtmail_accounts, mode 0600),
 * provider presets, local mbox fallback inbox (~/.dt/mail/Inbox), and
 * desktop keyring (secret-tool) secret storage for dtmail.
 */

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <langinfo.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "MailAccountStore.h"

static DtMailAccount g_accounts[DTMAIL_MAX_ACCOUNTS];
static int g_account_count = 0;

static void
strip_tsv_chars(char *s)
{
    if (!s) return;
    for (; *s; s++) {
        if (*s == '\t' || *s == '\n' || *s == '\r')
            *s = ' ';
    }
}

void
dtmail_sanitize_path_component(const char *raw, char *out, size_t out_len)
{
    if (!out || out_len < 2)
        return;
    size_t o = 0;
    if (raw) {
        for (const char *p = raw; *p && o + 1 < out_len; p++) {
            unsigned char ch = (unsigned char)*p;
            if (isalnum(ch) || ch == '-' || ch == '_' || ch == '.') {
                if (ch == '.' && o == 0)
                    continue; /* never start with dot / ".." */
                out[o++] = (char)ch;
            } else {
                out[o++] = '_';
            }
        }
    }
    if (o == 0) {
        snprintf(out, out_len, "default");
    } else {
        out[o] = '\0';
        if (strstr(out, "..") != NULL)
            snprintf(out, out_len, "default");
    }
}

void
dtmail_account_apply_preset(DtMailAccount *acct, const char *preset)
{
    if (!acct || !preset)
        return;
    if (acct->sync_interval_sec <= 0)
        acct->sync_interval_sec = 300;
    acct->enabled = 1;

    if (strcasecmp(preset, "gmail") == 0) {
        snprintf(acct->imap_host, sizeof(acct->imap_host), "imap.gmail.com");
        acct->imap_port = 993;
        acct->imap_tls = DTMAIL_TLS_IMPLICIT;
        snprintf(acct->smtp_host, sizeof(acct->smtp_host), "smtp.gmail.com");
        acct->smtp_port = 465;
        acct->smtp_tls = DTMAIL_TLS_IMPLICIT;
        acct->auth_mode = DTMAIL_AUTH_OAUTH2;
        acct->oauth_provider = DTMAIL_OAUTH_GMAIL;
        snprintf(acct->oauth_auth_url, sizeof(acct->oauth_auth_url),
                 "https://accounts.google.com/o/oauth2/v2/auth");
        snprintf(acct->oauth_token_url, sizeof(acct->oauth_token_url),
                 "https://oauth2.googleapis.com/token");
    } else if (strcasecmp(preset, "icloud") == 0) {
        snprintf(acct->imap_host, sizeof(acct->imap_host), "imap.mail.me.com");
        acct->imap_port = 993;
        acct->imap_tls = DTMAIL_TLS_IMPLICIT;
        snprintf(acct->smtp_host, sizeof(acct->smtp_host), "smtp.mail.me.com");
        acct->smtp_port = 587;
        acct->smtp_tls = DTMAIL_TLS_STARTTLS;
        acct->auth_mode = DTMAIL_AUTH_PASSWORD;
        acct->oauth_provider = DTMAIL_OAUTH_NONE;
    } else if (strcasecmp(preset, "fastmail") == 0 || strcasecmp(preset, "fastmail_oauth") == 0) {
        snprintf(acct->imap_host, sizeof(acct->imap_host), "imap.fastmail.com");
        acct->imap_port = 993;
        acct->imap_tls = DTMAIL_TLS_IMPLICIT;
        snprintf(acct->smtp_host, sizeof(acct->smtp_host), "smtp.fastmail.com");
        acct->smtp_port = 465;
        acct->smtp_tls = DTMAIL_TLS_IMPLICIT;
        acct->auth_mode = DTMAIL_AUTH_OAUTH2;
        acct->oauth_provider = DTMAIL_OAUTH_FASTMAIL;
        snprintf(acct->oauth_auth_url, sizeof(acct->oauth_auth_url),
                 "https://api.fastmail.com/oauth/authorize");
        snprintf(acct->oauth_token_url, sizeof(acct->oauth_token_url),
                 "https://api.fastmail.com/oauth/refresh");
    } else if (strcasecmp(preset, "fastmail_jmap") == 0 || strcasecmp(preset, "jmap") == 0) {
        snprintf(acct->imap_host, sizeof(acct->imap_host), "https://api.fastmail.com/jmap/session");
        acct->imap_port = 443;
        acct->imap_tls = DTMAIL_TLS_IMPLICIT;
        snprintf(acct->smtp_host, sizeof(acct->smtp_host), "https://api.fastmail.com/jmap/session");
        acct->smtp_port = 443;
        acct->smtp_tls = DTMAIL_TLS_IMPLICIT;
        acct->auth_mode = DTMAIL_AUTH_OAUTH2;
        acct->oauth_provider = DTMAIL_OAUTH_FASTMAIL;
        snprintf(acct->oauth_auth_url, sizeof(acct->oauth_auth_url),
                 "https://api.fastmail.com/oauth/authorize");
        snprintf(acct->oauth_token_url, sizeof(acct->oauth_token_url),
                 "https://api.fastmail.com/oauth/refresh");
    } else if (strcasecmp(preset, "m365") == 0 || strcasecmp(preset, "outlook") == 0) {
        snprintf(acct->imap_host, sizeof(acct->imap_host), "outlook.office365.com");
        acct->imap_port = 993;
        acct->imap_tls = DTMAIL_TLS_IMPLICIT;
        snprintf(acct->smtp_host, sizeof(acct->smtp_host), "smtp.office365.com");
        acct->smtp_port = 587;
        acct->smtp_tls = DTMAIL_TLS_STARTTLS;
        acct->auth_mode = DTMAIL_AUTH_OAUTH2;
        acct->oauth_provider = DTMAIL_OAUTH_M365;
        snprintf(acct->oauth_auth_url, sizeof(acct->oauth_auth_url),
                 "https://login.microsoftonline.com/common/oauth2/v2.0/authorize");
        snprintf(acct->oauth_token_url, sizeof(acct->oauth_token_url),
                 "https://login.microsoftonline.com/common/oauth2/v2.0/token");
    } else if (strcasecmp(preset, "local") == 0) {
        acct->imap_host[0] = '\0';
        acct->imap_port = 0;
        acct->smtp_host[0] = '\0';
        acct->smtp_port = 0;
        acct->auth_mode = DTMAIL_AUTH_SENDMAIL_LOCAL;
        acct->oauth_provider = DTMAIL_OAUTH_NONE;
    } else {
        /* Custom IMAP/SMTP defaults */
        if (acct->imap_port <= 0) acct->imap_port = 993;
        acct->imap_tls = DTMAIL_TLS_IMPLICIT;
        if (acct->smtp_port <= 0) acct->smtp_port = 587;
        acct->smtp_tls = DTMAIL_TLS_STARTTLS;
        acct->auth_mode = DTMAIL_AUTH_PASSWORD;
        acct->oauth_provider = DTMAIL_OAUTH_NONE;
    }
}

int
dtmail_accounts_default_path(char *out, size_t out_len)
{
    const char *home = getenv("HOME");
    if (!home || !home[0] || !out || out_len < 32)
        return -1;
    char dir[1024];
    snprintf(dir, sizeof(dir), "%s/.dt", home);
    (void)mkdir(dir, 0700);
    snprintf(out, out_len, "%s/.dt/dtmail_accounts", home);
    return 0;
}

void
dtmail_accounts_shutdown(void)
{
    memset(g_accounts, 0, sizeof(g_accounts));
    g_account_count = 0;
}

void
dtmail_accounts_init(void)
{
    dtmail_accounts_shutdown();
    char path[1024];
    if (dtmail_accounts_default_path(path, sizeof(path)) == 0)
        (void)dtmail_accounts_load_file(path);
}

static char *
next_tsv_field(char **cursor)
{
    if (!cursor || !*cursor)
        return NULL;
    char *start = *cursor;
    char *tab = strchr(start, '\t');
    if (tab) {
        *tab = '\0';
        *cursor = tab + 1;
    } else {
        *cursor = NULL;
    }
    return start;
}

int
dtmail_accounts_load_file(const char *path)
{
    if (!path || !path[0])
        return -1;
    dtmail_accounts_shutdown();
    FILE *fp = fopen(path, "r");
    if (!fp)
        return -1;

    char line[4096];
    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (len == 0 || line[0] == '#')
            continue;

        char *cur = line;
        char *f_id      = next_tsv_field(&cur);
        char *f_name    = next_tsv_field(&cur);
        char *f_email   = next_tsv_field(&cur);
        char *f_user    = next_tsv_field(&cur);
        char *f_ihost   = next_tsv_field(&cur);
        char *f_iport   = next_tsv_field(&cur);
        char *f_itls    = next_tsv_field(&cur);
        char *f_shost   = next_tsv_field(&cur);
        char *f_sport   = next_tsv_field(&cur);
        char *f_stls    = next_tsv_field(&cur);
        char *f_auth    = next_tsv_field(&cur);
        char *f_oprov   = next_tsv_field(&cur);
        char *f_ocid    = next_tsv_field(&cur);
        char *f_oauthu  = next_tsv_field(&cur);
        char *f_otoku   = next_tsv_field(&cur);
        char *f_enabled = next_tsv_field(&cur);
        char *f_sync    = next_tsv_field(&cur);
        char *f_sig     = next_tsv_field(&cur);

        if (!f_id || !f_id[0] || !f_email)
            continue;

        DtMailAccount a;
        memset(&a, 0, sizeof(a));
        dtmail_sanitize_path_component(f_id, a.id, sizeof(a.id));
        snprintf(a.name, sizeof(a.name), "%s", f_name ? f_name : a.id);
        snprintf(a.email, sizeof(a.email), "%s", f_email);
        snprintf(a.username, sizeof(a.username), "%s", (f_user && f_user[0]) ? f_user : f_email);
        snprintf(a.imap_host, sizeof(a.imap_host), "%s", f_ihost ? f_ihost : "");
        a.imap_port = f_iport ? atoi(f_iport) : 993;
        a.imap_tls = (DtMailTlsMode)(f_itls ? atoi(f_itls) : 0);
        snprintf(a.smtp_host, sizeof(a.smtp_host), "%s", f_shost ? f_shost : "");
        a.smtp_port = f_sport ? atoi(f_sport) : 587;
        a.smtp_tls = (DtMailTlsMode)(f_stls ? atoi(f_stls) : 1);
        a.auth_mode = (DtMailAuthMode)(f_auth ? atoi(f_auth) : 0);
        a.oauth_provider = (DtMailOAuthProvider)(f_oprov ? atoi(f_oprov) : 0);
        snprintf(a.oauth_client_id, sizeof(a.oauth_client_id), "%s", f_ocid ? f_ocid : "");
        snprintf(a.oauth_auth_url, sizeof(a.oauth_auth_url), "%s", f_oauthu ? f_oauthu : "");
        snprintf(a.oauth_token_url, sizeof(a.oauth_token_url), "%s", f_otoku ? f_otoku : "");
        a.enabled = f_enabled ? (atoi(f_enabled) ? 1 : 0) : 1;
        a.sync_interval_sec = f_sync ? atoi(f_sync) : 300;
        if (a.sync_interval_sec < 30) a.sync_interval_sec = 300;
        snprintf(a.signature, sizeof(a.signature), "%s", f_sig ? f_sig : "");
        (void)dtmail_accounts_upsert(&a);
    }
    fclose(fp);
    return 0;
}

int
dtmail_accounts_save_file(const char *path)
{
    if (!path || !path[0])
        return -1;
    char tmp[1280];
    snprintf(tmp, sizeof(tmp), "%s.tmp.XXXXXX", path);
    int fd = mkstemp(tmp);
    if (fd < 0)
        return -1;
    (void)fchmod(fd, 0600);
    FILE *fp = fdopen(fd, "w");
    if (!fp) {
        close(fd);
        unlink(tmp);
        return -1;
    }
    fprintf(fp, "# dtmail accounts (v1, TSV, secrets stored in keyring)\n");
    for (int i = 0; i < g_account_count; i++) {
        const DtMailAccount *a = &g_accounts[i];
        fprintf(fp, "%s\t%s\t%s\t%s\t%s\t%d\t%d\t%s\t%d\t%d\t%d\t%d\t%s\t%s\t%s\t%d\t%d\t%s\n",
                a->id, a->name, a->email, a->username,
                a->imap_host, a->imap_port, (int)a->imap_tls,
                a->smtp_host, a->smtp_port, (int)a->smtp_tls,
                (int)a->auth_mode, (int)a->oauth_provider,
                a->oauth_client_id, a->oauth_auth_url, a->oauth_token_url,
                a->enabled ? 1 : 0, a->sync_interval_sec, a->signature);
    }
    if (fclose(fp) != 0) {
        unlink(tmp);
        return -1;
    }
    if (rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

int
dtmail_accounts_count(void)
{
    return g_account_count;
}

const DtMailAccount *
dtmail_accounts_get(int idx)
{
    if (idx < 0 || idx >= g_account_count)
        return NULL;
    return &g_accounts[idx];
}

int
dtmail_accounts_find_by_id(const char *id)
{
    if (!id || !id[0])
        return -1;
    for (int i = 0; i < g_account_count; i++) {
        if (strcmp(g_accounts[i].id, id) == 0)
            return i;
    }
    return -1;
}

int
dtmail_accounts_upsert(const DtMailAccount *acct)
{
    if (!acct)
        return -1;
    DtMailAccount clean = *acct;
    if (!clean.id[0]) {
        dtmail_sanitize_path_component(clean.email[0] ? clean.email : clean.name,
                                       clean.id, sizeof(clean.id));
    } else {
        char tmp_id[64];
        dtmail_sanitize_path_component(clean.id, tmp_id, sizeof(tmp_id));
        snprintf(clean.id, sizeof(clean.id), "%s", tmp_id);
    }
    strip_tsv_chars(clean.name);
    strip_tsv_chars(clean.email);
    strip_tsv_chars(clean.username);
    strip_tsv_chars(clean.imap_host);
    strip_tsv_chars(clean.smtp_host);
    strip_tsv_chars(clean.oauth_client_id);
    strip_tsv_chars(clean.oauth_auth_url);
    strip_tsv_chars(clean.oauth_token_url);
    if (clean.sync_interval_sec < 30)
        clean.sync_interval_sec = 300;

    int existing = dtmail_accounts_find_by_id(clean.id);
    if (existing >= 0) {
        g_accounts[existing] = clean;
        return existing;
    }
    if (g_account_count >= DTMAIL_MAX_ACCOUNTS)
        return -1;
    g_accounts[g_account_count] = clean;
    return g_account_count++;
}

int
dtmail_accounts_remove(int idx)
{
    if (idx < 0 || idx >= g_account_count)
        return -1;
    for (int i = idx; i + 1 < g_account_count; i++)
        g_accounts[i] = g_accounts[i + 1];
    g_account_count--;
    memset(&g_accounts[g_account_count], 0, sizeof(g_accounts[g_account_count]));
    return 0;
}

static int
ensure_empty_mbox(const char *path)
{
    struct stat st;
    if (stat(path, &st) == 0)
        return S_ISREG(st.st_mode) ? 0 : -1;
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0)
        return (errno == EEXIST) ? 0 : -1;
    close(fd);
    return 0;
}

int
dtmail_ensure_local_fallback_inbox(char *out, size_t out_len)
{
    const char *home = getenv("HOME");
    if (!home || !home[0] || !out || out_len < 32)
        return -1;
    char d1[1024], d2[1024];
    snprintf(d1, sizeof(d1), "%s/.dt", home);
    (void)mkdir(d1, 0700);
    snprintf(d2, sizeof(d2), "%s/.dt/mail", home);
    (void)mkdir(d2, 0700);
    snprintf(out, out_len, "%s/.dt/mail/Inbox", home);
    return ensure_empty_mbox(out);
}

int
dtmail_account_folder_path(const char *acct_id, const char *folder,
                           char *out, size_t out_len)
{
    const char *home = getenv("HOME");
    if (!home || !home[0] || !out || out_len < 48)
        return -1;
    char safe_id[64], safe_folder[64];
    dtmail_sanitize_path_component(acct_id, safe_id, sizeof(safe_id));
    dtmail_sanitize_path_component(folder ? folder : "INBOX", safe_folder, sizeof(safe_folder));

    char d1[1024], d2[1024], d3[1152];
    snprintf(d1, sizeof(d1), "%s/.dt", home);
    (void)mkdir(d1, 0700);
    snprintf(d2, sizeof(d2), "%s/.dt/mail", home);
    (void)mkdir(d2, 0700);
    snprintf(d3, sizeof(d3), "%s/.dt/mail/%s", home, safe_id);
    (void)mkdir(d3, 0700);

    snprintf(out, out_len, "%s/%s", d3, safe_folder);
    return ensure_empty_mbox(out);
}

int
dtmail_resolve_startup_inbox(const char *spool_path,
                             char *out, size_t out_len,
                             int *out_used_fallback)
{
    if (out_used_fallback) *out_used_fallback = 0;
    if (!out || out_len < 32)
        return -1;

    /* 1. Prefer the first enabled remote IMAP/POP3 account if configured */
    for (int i = 0; i < g_account_count; i++) {
        if (g_accounts[i].enabled && g_accounts[i].imap_host[0]) {
            if (dtmail_account_folder_path(g_accounts[i].id, "INBOX", out, out_len) == 0)
                return 0;
        }
    }

    /* 2. Use traditional UNIX spool if it exists and is readable */
    if (spool_path && spool_path[0]) {
        struct stat st;
        if (stat(spool_path, &st) == 0 && S_ISREG(st.st_mode) && access(spool_path, R_OK) == 0) {
            snprintf(out, out_len, "%s", spool_path);
            return 0;
        }
    }

    /* 3. Graceful fallback: local ~/.dt/mail/Inbox so dtmail is always usable */
    if (dtmail_ensure_local_fallback_inbox(out, out_len) == 0) {
        if (out_used_fallback) *out_used_fallback = 1;
        return 0;
    }
    return -1;
}

/* --- Mailbox presentation text --- */

int
dtmail_locale_is_utf8(void)
{
    const char *cs = nl_langinfo(CODESET);
    if (!cs)
        return 0;
    return strcasecmp(cs, "UTF-8") == 0 || strcasecmp(cs, "UTF8") == 0;
}

static const char *
path_basename(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

static int
is_spool_path(const char *path)
{
    static const char *spool_dirs[] = { "/var/mail/", "/var/spool/mail/", NULL };
    const char *mail = getenv("MAIL");
    if (mail && mail[0] && strcmp(mail, path) == 0)
        return 1;
    for (int i = 0; spool_dirs[i]; i++) {
        size_t n = strlen(spool_dirs[i]);
        if (strncmp(path, spool_dirs[i], n) == 0 && path[n] &&
            strchr(path + n, '/') == NULL)
            return 1;
    }
    return 0;
}

void
dtmail_mailbox_display_name(const char *mbox_path, char *out, size_t out_len)
{
    if (!out || out_len == 0)
        return;
    out[0] = '\0';
    if (!mbox_path || !mbox_path[0]) {
        snprintf(out, out_len, "Untitled");
        return;
    }

    if (is_spool_path(mbox_path)) {
        snprintf(out, out_len, "Inbox");
        return;
    }

    const char *home = getenv("HOME");
    if (home && home[0]) {
        char root[1024];
        snprintf(root, sizeof(root), "%s/.dt/mail/", home);
        size_t rn = strlen(root);
        if (strncmp(mbox_path, root, rn) == 0 && mbox_path[rn]) {
            const char *rel = mbox_path + rn;
            const char *slash = strchr(rel, '/');
            if (!slash) {
                snprintf(out, out_len, "%s", rel);
                return;
            }
            /* <account id>/<folder> as laid out by dtmail_account_folder_path() */
            char id[64];
            size_t idn = (size_t)(slash - rel);
            if (idn >= sizeof(id)) idn = sizeof(id) - 1;
            memcpy(id, rel, idn);
            id[idn] = '\0';
            const char *folder = path_basename(slash + 1);
            if (!folder[0])
                folder = "INBOX";
            const char *acct_label = id;
            for (int i = 0; i < g_account_count; i++) {
                char safe_id[64];
                dtmail_sanitize_path_component(g_accounts[i].id, safe_id, sizeof(safe_id));
                if (strcmp(safe_id, id) == 0) {
                    if (g_accounts[i].name[0])
                        acct_label = g_accounts[i].name;
                    else if (g_accounts[i].email[0])
                        acct_label = g_accounts[i].email;
                    break;
                }
            }
            snprintf(out, out_len, "%s (%s)",
                     strcasecmp(folder, "INBOX") == 0 ? "Inbox" : folder,
                     acct_label);
            return;
        }
    }

    const char *base = path_basename(mbox_path);
    snprintf(out, out_len, "%s", base[0] ? base : mbox_path);
}

void
dtmail_format_window_title(const char *mailbox, const char *suffix,
                           const char *app, int utf8,
                           char *out, size_t out_len)
{
    if (!out || out_len == 0)
        return;
    const char *dash = utf8 ? "\xe2\x80\x93" : "-"; /* U+2013 EN DASH */
    const char *mb = (mailbox && mailbox[0]) ? mailbox : "Untitled";
    const char *ap = (app && app[0]) ? app : "Mailer";
    if (suffix && suffix[0])
        snprintf(out, out_len, "%s [%s] %s %s", mb, suffix, dash, ap);
    else
        snprintf(out, out_len, "%s %s %s", mb, dash, ap);
}

const char *
dtmail_sort_indicator(int utf8)
{
    /* U+25B2 BLACK UP-POINTING TRIANGLE: the list is sorted ascending. */
    return utf8 ? "\xe2\x96\xb2" : "^";
}

/* --- List selection colours --- */

static double
srgb_channel_linear(unsigned short v)
{
    double c = v / 65535.0;
    return (c <= 0.04045) ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

static double
rgb_luminance(const unsigned short c[3])
{
    return 0.2126 * srgb_channel_linear(c[0]) +
           0.7152 * srgb_channel_linear(c[1]) +
           0.0722 * srgb_channel_linear(c[2]);
}

double
dtmail_contrast_ratio(const unsigned short a[3], const unsigned short b[3])
{
    double la = rgb_luminance(a), lb = rgb_luminance(b);
    if (la < lb) { double t = la; la = lb; lb = t; }
    return (la + 0.05) / (lb + 0.05);
}

/* Visible difference between two colours, 0..~441 in 8-bit RGB units. */
static double
rgb_distance8(const unsigned short a[3], const unsigned short b[3])
{
    double s = 0;
    for (int i = 0; i < 3; i++) {
        double d = (a[i] - b[i]) / 257.0;
        s += d * d;
    }
    return sqrt(s);
}

void
dtmail_pick_select_rgb(const unsigned short fg[3], const unsigned short bg[3],
                       unsigned short out[3])
{
    /* Light text (dark palettes) gets a deep blue bar, dark text a pale
     * blue one: the bar moves away from the text colour, so the text only
     * gains contrast. */
    int light_text = rgb_luminance(fg) >= rgb_luminance(bg);
    const unsigned short deep[3] = { 0x1a1a, 0x4747, 0xa6a6 };
    const unsigned short pale[3] = { 0x9c9c, 0xbebe, 0xf0f0 };
    const unsigned short *accent = light_text ? deep : pale;
    const double kMinText = 4.5, kMinDistance = 90.0;

    unsigned short best[3] = { accent[0], accent[1], accent[2] };
    double best_cr = -1;
    for (int step = 0; step <= 12; step++) {
        double t = 0.40 + step * 0.05;          /* 0.40 .. 1.00 */
        unsigned short cand[3];
        for (int i = 0; i < 3; i++)
            cand[i] = (unsigned short)(bg[i] * (1.0 - t) + accent[i] * t + 0.5);
        double cr = dtmail_contrast_ratio(fg, cand);
        if (cr >= kMinText && rgb_distance8(cand, bg) >= kMinDistance) {
            memcpy(out, cand, sizeof(cand));
            return;
        }
        if (cr > best_cr) { best_cr = cr; memcpy(best, cand, sizeof(cand)); }
    }
    /* The full accent still falls short (text colour close to the accent):
     * push it further from the text until 4.5:1 or black/white. */
    for (int k = 1; k <= 20 && dtmail_contrast_ratio(fg, best) < kMinText; k++) {
        for (int i = 0; i < 3; i++)
            best[i] = light_text ? (unsigned short)(best[i] * 0.9)
                                 : (unsigned short)(best[i] + (65535 - best[i]) * 0.1);
    }
    memcpy(out, best, sizeof(best));
}

/* --- Desktop Keyring (secret-tool via fork/exec, zero shell interpolation) --- */

static const char *
keyring_tool_cmd(void)
{
    const char *override = getenv("DTMAIL_KEYRING_CMD");
    return (override && override[0]) ? override : "secret-tool";
}

int
dtmail_keyring_store(const char *acct_id, const char *kind, const char *secret)
{
    if (!acct_id || !acct_id[0] || !kind || !kind[0] || !secret)
        return -1;

    int pfd[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, pfd) != 0)
        return -1;

    int send_flags = 0;
#ifdef MSG_NOSIGNAL
    send_flags = MSG_NOSIGNAL;
#elif defined(SO_NOSIGPIPE)
    int one = 1;
    if (setsockopt(pfd[1], SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one)) < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return -1;
    }
#else
    close(pfd[0]);
    close(pfd[1]);
    return -1;
#endif

    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return -1;
    }
    if (pid == 0) {
        close(pfd[1]);
        dup2(pfd[0], STDIN_FILENO);
        close(pfd[0]);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        char label[192];
        snprintf(label, sizeof(label), "CK-Core CDE Mail (%s:%s)", acct_id, kind);
        const char *cmd = keyring_tool_cmd();
        char *argv[] = {
            (char *)cmd, (char *)"store",
            (char *)"--label", label,
            (char *)"service", (char *)"ck-core-cde-dtmail",
            (char *)"account", (char *)acct_id,
            (char *)"kind",    (char *)kind,
            NULL
        };
        execvp(cmd, argv);
        _exit(127);
    }

    close(pfd[0]);
    size_t length = strlen(secret);
    size_t delivered = 0;
    while (delivered < length) {
        ssize_t written = send(pfd[1], secret + delivered, length - delivered, send_flags);
        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0)
            break;
        delivered += static_cast<size_t>(written);
    }
    close(pfd[1]);

    int status;
    pid_t waited;
    do {
        waited = waitpid(pid, &status, 0);
    } while (waited < 0 && errno == EINTR);
    if (waited != pid || delivered != length)
        return -1;
    return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
}

int
dtmail_keyring_lookup(const char *acct_id, const char *kind, char *out, size_t out_len)
{
    if (!acct_id || !acct_id[0] || !kind || !kind[0] || !out || out_len < 2)
        return -1;
    out[0] = '\0';

    int pfd[2];
    if (pipe(pfd) != 0)
        return -1;

    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return -1;
    }
    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        close(pfd[1]);
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        const char *cmd = keyring_tool_cmd();
        char *argv[] = {
            (char *)cmd, (char *)"lookup",
            (char *)"service", (char *)"ck-core-cde-dtmail",
            (char *)"account", (char *)acct_id,
            (char *)"kind",    (char *)kind,
            NULL
        };
        execvp(cmd, argv);
        _exit(127);
    }

    close(pfd[1]);
    size_t total = 0;
    while (total + 1 < out_len) {
        ssize_t n = read(pfd[0], out + total, out_len - 1 - total);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0) break;
        total += (size_t)n;
    }
    out[total] = '\0';
    close(pfd[0]);

    while (total > 0 && (out[total - 1] == '\n' || out[total - 1] == '\r'))
        out[--total] = '\0';

    int status;
    pid_t waited;
    do {
        waited = waitpid(pid, &status, 0);
    } while (waited < 0 && errno == EINTR);
    if (waited != pid)
        return -1;
    return (WIFEXITED(status) && WEXITSTATUS(status) == 0 && total > 0) ? 0 : -1;
}

int
dtmail_keyring_clear(const char *acct_id, const char *kind)
{
    if (!acct_id || !acct_id[0] || !kind || !kind[0])
        return -1;

    pid_t pid = fork();
    if (pid < 0)
        return -1;
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        const char *cmd = keyring_tool_cmd();
        char *argv[] = {
            (char *)cmd, (char *)"clear",
            (char *)"service", (char *)"ck-core-cde-dtmail",
            (char *)"account", (char *)acct_id,
            (char *)"kind",    (char *)kind,
            NULL
        };
        execvp(cmd, argv);
        _exit(127);
    }

    int status = 0;
    if (waitpid(pid, &status, 0) < 0)
        return -1;
    return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
}
