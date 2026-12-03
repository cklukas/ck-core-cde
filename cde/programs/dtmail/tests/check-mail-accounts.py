#!/usr/bin/env python3
"""ASan/UBSan unit tests for dtmail MailAccountStore (presets, 0600 TSV, fallback inbox, keyring,
mailbox display names, window titles and the sort indicator)."""

import os
import stat
import subprocess
import sys
import tempfile

def _ck_sanitize_list() -> str:
    import os, shlex, subprocess, tempfile
    override = os.environ.get("CK_SANITIZE_LIST", "").strip()
    if override:
        return override
    for var in ("CC", "CXX", "CLANG", "TT_COMPILE", "CSA_COMPILE", "CMSD_COMPILE",
                "SPC_COMPILE", "DTSVC_COMPILE", "DTSR_COMPILE", "DTMAIL_CC",
                "DTMAIL_COMPILE", "DIRSELECT_CC"):
        val = os.environ.get(var, "").strip()
        if val:
            cc = shlex.split(val)[:1]
            break
    else:
        cc = ["cc"]
    with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as d:
        src, exe = os.path.join(d, "p.c"), os.path.join(d, "p")
        with open(src, "w", encoding="utf-8") as f:
            f.write("int main(void) { return 0; }\n")
        for s in ("address,undefined", "undefined"):
            r = subprocess.run(cc + [f"-fsanitize={s}", src, "-o", exe], capture_output=True)
            if r.returncode == 0 and subprocess.run([exe], capture_output=True).returncode == 0:
                return s
    return "undefined"


_CK_SANITIZE_LIST = _ck_sanitize_list()


C_TEST = r"""
#include <assert.h>
#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "MailAccountStore.h"

int main(int argc, char **argv) {
    assert(argc == 2);
    const char *dir = argv[1];

    /* 1. Presets */
    DtMailAccount gm;
    memset(&gm, 0, sizeof(gm));
    snprintf(gm.id, sizeof(gm.id), "work-gmail");
    snprintf(gm.name, sizeof(gm.name), "Work Gmail");
    snprintf(gm.email, sizeof(gm.email), "alice@gmail.com");
    dtmail_account_apply_preset(&gm, "gmail");
    assert(strcmp(gm.imap_host, "imap.gmail.com") == 0);
    assert(gm.imap_port == 993 && gm.imap_tls == DTMAIL_TLS_IMPLICIT);
    assert(strcmp(gm.smtp_host, "smtp.gmail.com") == 0);
    assert(gm.auth_mode == DTMAIL_AUTH_OAUTH2 && gm.oauth_provider == DTMAIL_OAUTH_GMAIL);

    DtMailAccount ic;
    memset(&ic, 0, sizeof(ic));
    snprintf(ic.id, sizeof(ic.id), "personal-icloud");
    snprintf(ic.name, sizeof(ic.name), "Personal iCloud");
    snprintf(ic.email, sizeof(ic.email), "alice@icloud.com");
    dtmail_account_apply_preset(&ic, "icloud");
    assert(strcmp(ic.imap_host, "imap.mail.me.com") == 0);
    assert(ic.smtp_port == 587 && ic.smtp_tls == DTMAIL_TLS_STARTTLS);
    printf("ok    provider-presets\n");

    /* 2. Upsert + 0600 save/load round-trip */
    dtmail_accounts_shutdown();
    assert(dtmail_accounts_upsert(&gm) == 0);
    assert(dtmail_accounts_upsert(&ic) == 1);
    assert(dtmail_accounts_count() == 2);

    char store_path[1024];
    snprintf(store_path, sizeof(store_path), "%s/dtmail_accounts", dir);
    assert(dtmail_accounts_save_file(store_path) == 0);
    struct stat st;
    assert(stat(store_path, &st) == 0);
    assert((st.st_mode & 0777) == 0600);

    dtmail_accounts_shutdown();
    assert(dtmail_accounts_count() == 0);
    assert(dtmail_accounts_load_file(store_path) == 0);
    assert(dtmail_accounts_count() == 2);
    assert(strcmp(dtmail_accounts_get(0)->imap_host, "imap.gmail.com") == 0);
    assert(strcmp(dtmail_accounts_get(1)->email, "alice@icloud.com") == 0);
    printf("ok    accounts-0600-roundtrip\n");

    /* 3. Startup inbox resolution (remote account -> fallback when no spool) */
    setenv("HOME", dir, 1);
    char inbox[1024];
    int used_fb = 0;
    assert(dtmail_resolve_startup_inbox("/nonexistent/var/mail/alice", inbox, sizeof(inbox), &used_fb) == 0);
    assert(used_fb == 0);
    assert(strstr(inbox, "/.dt/mail/work-gmail/INBOX") != NULL);

    dtmail_accounts_shutdown();
    assert(dtmail_resolve_startup_inbox("/nonexistent/var/mail/alice", inbox, sizeof(inbox), &used_fb) == 0);
    assert(used_fb == 1);
    assert(strstr(inbox, "/.dt/mail/Inbox") != NULL);
    assert(stat(inbox, &st) == 0 && S_ISREG(st.st_mode));
    printf("ok    startup-inbox-fallback\n");

    /* 4. Keyring store/lookup/clear via mock secret-tool */
    assert(dtmail_keyring_store("work-gmail", "password", "s3cr3t-pass") == 0);
    char got[128];
    assert(dtmail_keyring_lookup("work-gmail", "password", got, sizeof(got)) == 0);
    assert(strcmp(got, "s3cr3t-pass") == 0);
    assert(dtmail_keyring_clear("work-gmail", "password") == 0);
    assert(dtmail_keyring_lookup("work-gmail", "password", got, sizeof(got)) != 0);
    printf("ok    keyring-store-lookup-clear\n");

    /* The helper may close stdin without consuming any bytes. */
    char *large_secret = (char *)malloc(1024 * 1024);
    assert(large_secret);
    memset(large_secret, 'x', 1024 * 1024 - 1);
    large_secret[1024 * 1024 - 1] = '\0';
    assert(dtmail_keyring_store("work-gmail", "closed", large_secret) == -1);
    free(large_secret);
    printf("ok    closed-keyring-helper-is-an-error\n");

    /* 5. Mailbox presentation text: titles never show a raw file path. */
    char name[256];
    char path[1200];
    dtmail_accounts_shutdown();
    assert(dtmail_accounts_upsert(&gm) == 0);
    setenv("HOME", "/home/alice", 1);
    unsetenv("MAIL");
    dtmail_mailbox_display_name("/home/alice/.dt/mail/Inbox", name, sizeof(name));
    assert(strcmp(name, "Inbox") == 0);
    dtmail_mailbox_display_name("/home/alice/.dt/mail/Drafts", name, sizeof(name));
    assert(strcmp(name, "Drafts") == 0);
    dtmail_mailbox_display_name("/home/alice/.dt/mail/work-gmail/INBOX", name, sizeof(name));
    assert(strcmp(name, "Inbox (Work Gmail)") == 0);
    dtmail_mailbox_display_name("/home/alice/.dt/mail/work-gmail/Sent", name, sizeof(name));
    assert(strcmp(name, "Sent (Work Gmail)") == 0);
    dtmail_mailbox_display_name("/home/alice/.dt/mail/gone-acct/INBOX", name, sizeof(name));
    assert(strcmp(name, "Inbox (gone-acct)") == 0);
    dtmail_mailbox_display_name("/var/mail/alice", name, sizeof(name));
    assert(strcmp(name, "Inbox") == 0);
    dtmail_mailbox_display_name("/var/spool/mail/alice", name, sizeof(name));
    assert(strcmp(name, "Inbox") == 0);
    setenv("MAIL", "/srv/mbox/alice.spool", 1);
    dtmail_mailbox_display_name("/srv/mbox/alice.spool", name, sizeof(name));
    assert(strcmp(name, "Inbox") == 0);
    unsetenv("MAIL");
    dtmail_mailbox_display_name("/home/alice/Mail/projects", name, sizeof(name));
    assert(strcmp(name, "projects") == 0);
    dtmail_mailbox_display_name("", name, sizeof(name));
    assert(strcmp(name, "Untitled") == 0);
    dtmail_mailbox_display_name(NULL, name, sizeof(name));
    assert(strcmp(name, "Untitled") == 0);
    /* Display names never create the account directory. */
    snprintf(path, sizeof(path), "%s/.dt/mail/never-made/INBOX", dir);
    setenv("HOME", dir, 1);
    dtmail_mailbox_display_name(path, name, sizeof(name));
    assert(strcmp(name, "Inbox (never-made)") == 0);
    snprintf(path, sizeof(path), "%s/.dt/mail/never-made", dir);
    assert(stat(path, &st) != 0);
    /* Truncation stays NUL-terminated. */
    char tiny[6];
    dtmail_mailbox_display_name("/home/x/Mail/averylongfoldername", tiny, sizeof(tiny));
    assert(strlen(tiny) == 5);
    printf("ok    mailbox-display-name\n");

    char title[256];
    dtmail_format_window_title("Inbox", NULL, "Mailer", 1, title, sizeof(title));
    assert(strcmp(title, "Inbox \xe2\x80\x93 Mailer") == 0);
    dtmail_format_window_title("Inbox", "Read Only", "Mailer", 1, title, sizeof(title));
    assert(strcmp(title, "Inbox [Read Only] \xe2\x80\x93 Mailer") == 0);
    dtmail_format_window_title("Inbox", "", "Mailer", 0, title, sizeof(title));
    assert(strcmp(title, "Inbox - Mailer") == 0);
    dtmail_format_window_title(NULL, NULL, NULL, 0, title, sizeof(title));
    assert(strcmp(title, "Untitled - Mailer") == 0);
    assert(strchr(title, '/') == NULL);
    printf("ok    window-title-format\n");

    /* Sort indicator: U+25B2 in UTF-8 locales, never a Latin-1 symbol byte. */
    assert(strcmp(dtmail_sort_indicator(1), "\xe2\x96\xb2") == 0);
    assert(strcmp(dtmail_sort_indicator(0), "^") == 0);
    for (const unsigned char *q = (const unsigned char *)dtmail_sort_indicator(0); *q; q++)
        assert(*q < 0x80);
    assert(setlocale(LC_CTYPE, "C.UTF-8") != NULL || setlocale(LC_CTYPE, "en_US.UTF-8") != NULL);
    assert(dtmail_locale_is_utf8() == 1);
    setlocale(LC_CTYPE, "C");
    assert(dtmail_locale_is_utf8() == 0);
    printf("ok    sort-indicator-and-utf8-locale\n");

    /* Selection bar: distinct from the list background, list text readable
     * on it (>= 4.5:1), for dark, light and mid-tone CDE palettes. */
    {
        static const unsigned short pal[][2][3] = {
            /* fg, bg */
            {{0xffff,0xffff,0xffff},{0x6767,0x6d6d,0x8080}}, /* slate list, white text */
            {{0xe0e0,0xe0e0,0xe0e0},{0x3c3c,0x4646,0x5050}}, /* dark slate, light grey */
            {{0x0000,0x0000,0x0000},{0xffff,0xffff,0xffff}}, /* white list, black text */
            {{0x0000,0x0000,0x0000},{0xc6c6,0xb2b2,0xa8a8}}, /* sand */
            {{0x0000,0x0000,0x0000},{0x9999,0x9999,0x9999}}, /* mid grey */
            {{0xffff,0xffff,0xffff},{0x0000,0x0000,0x0000}}, /* black list */
            {{0xffff,0xffff,0xffff},{0xbdbd,0xbdbd,0xbdbd}}, /* white text on light grey (was a white bar with grey text) */
        };
        for (size_t i = 0; i < sizeof(pal) / sizeof(pal[0]); i++) {
            unsigned short sel[3];
            dtmail_pick_select_rgb(pal[i][0], pal[i][1], sel);
            double text = dtmail_contrast_ratio(pal[i][0], sel);
            double d = 0;
            for (int k = 0; k < 3; k++) {
                double c = (sel[k] - pal[i][1][k]) / 257.0;
                d += c * c;
            }
            d = sqrt(d);
            printf("      palette %zu: select #%02x%02x%02x text %.2f:1 distance %.0f\n",
                   i, sel[0] >> 8, sel[1] >> 8, sel[2] >> 8, text, d);
            assert(d >= 80.0);
            /* Selected text reaches 4.5:1 (WCAG AA). */
            assert(text >= 4.5);
        }
        unsigned short w[3] = {0xffff,0xffff,0xffff}, k[3] = {0,0,0};
        assert(fabs(dtmail_contrast_ratio(w, k) - 21.0) < 0.01);
        assert(fabs(dtmail_contrast_ratio(w, w) - 1.0) < 0.001);
    }
    printf("ok    list-select-colour\n");

    return 0;
}
"""

MOCK_SECRET_TOOL = """#!/usr/bin/env python3
import os, sys, json
db_path = os.environ["MOCK_KEYRING_DB"]
db = {}
if os.path.exists(db_path):
    with open(db_path, "r") as f:
        db = json.load(f)
cmd = sys.argv[1]
args = sys.argv[2:]
kv = {}
i = 0
while i < len(args):
    if args[i] == "--label":
        i += 2
    elif i + 1 < len(args):
        kv[args[i]] = args[i+1]
        i += 2
    else:
        i += 1
key = f"{kv.get('service')}:{kv.get('account')}:{kv.get('kind')}"
if cmd == "store":
    if kv.get("kind") == "closed":
        sys.exit(1)
    db[key] = sys.stdin.read()
    with open(db_path, "w") as f:
        json.dump(db, f)
    sys.exit(0)
elif cmd == "lookup":
    if key in db:
        sys.stdout.write(db[key])
        sys.exit(0)
    sys.exit(1)
elif cmd == "clear":
    db.pop(key, None)
    with open(db_path, "w") as f:
        json.dump(db, f)
    sys.exit(0)
sys.exit(1)
"""


def main() -> int:
    test_dir = os.path.dirname(os.path.abspath(__file__))
    dtmail_root = os.path.dirname(test_dir)
    dtmail_src = os.path.join(dtmail_root, "dtmail")
    cxx = os.environ.get("CXX", "clang++")

    with tempfile.TemporaryDirectory() as td:
        mock = os.path.join(td, "mock-secret-tool")
        with open(mock, "w", encoding="utf-8") as f:
            f.write(MOCK_SECRET_TOOL)
        os.chmod(mock, stat.S_IRWXU)

        src = os.path.join(td, "accounts-test.cc")
        exe = os.path.join(td, "accounts-test")
        with open(src, "w", encoding="utf-8") as f:
            f.write(C_TEST)

        subprocess.run(
            [cxx, "-O1", "-g", f"-fsanitize={_CK_SANITIZE_LIST}",
             f"-I{dtmail_src}", src,
             os.path.join(dtmail_src, "MailAccountStore.C"),
             "-o", exe],
            check=True,
        )
        env = dict(os.environ)
        env["ASAN_OPTIONS"] = "detect_leaks=0"
        env["DTMAIL_KEYRING_CMD"] = mock
        env["MOCK_KEYRING_DB"] = os.path.join(td, "keyring.json")
        subprocess.run([exe, td], env=env, check=True)
    print("check-mail-accounts: all assertions passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
