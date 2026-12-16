#!/usr/bin/env python3
"""Verify dtlogin locale auto-discovery, system default locale selection, and UTF-8 fallback.

Compiles the real MakeLangList(), ScanSystemLocales(), SetDefaultLanguage(), and
setLang() code from util.c under ASan and UBSan and checks:
  1. Installed UTF-8 system locales are auto-discovered via `locale -a` and
     normalized to `.UTF-8` (skipping `POSIX` and non-UTF-8 duplicates).
  2. SetDefaultLanguage() respects a non-C/POSIX `LANG` environment variable
     (normalizing `.utf8` to `.UTF-8`), falls back to system locale files when
     `LANG` is unset/`C`/`POSIX`, and falls back to `en_US.UTF-8` when no
     non-C locale is configured.
  3. setLang() preserves a valid locale in LANGLIST and falls back to
     `en_US.UTF-8` (then `C.UTF-8`, then `C`) instead of forcing `"C"`.
"""
import os
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path

from scenarios import _CK_SANITIZE_LIST, read, source

util = read("util.c")

lang_start = "/*\n * The scan of the NLS directory is given langListTimeout seconds."
lang_end = "static char localHostbuf[256];"
start_idx = util.index(lang_start)
end_idx = util.index(lang_end, start_idx)
lang_code = util[start_idx:end_idx]

harness = r'''
#define _GNU_SOURCE
#include "dm.h"
#include "vgmsg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>
#include <time.h>

#define DELIM " \t"

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
        exit(1); \
    } \
} while (0)

char languageList[LANGLISTSIZE];
int langListTimeout = 30;
#undef DEF_NLS_DIR
#define DEF_NLS_DIR "nls"
#undef ENABLE_DYNAMIC_LANGLIST

void Debug(char *fmt, ...) { (void)fmt; }
void LogError(unsigned char *fmt, ...) { (void)fmt; }
unsigned char *ReadCatalog(int s, int m, char *d) { (void)s; (void)m; return (unsigned char *)d; }

char *getEnv(char **e, char *name)
{
    size_t n = strlen(name);
    if (!e) return NULL;
    for (; *e; ++e)
        if (strncmp(*e, name, n) == 0 && (*e)[n] == '=')
            return *e + n + 1;
    return NULL;
}

char **setEnv(char **e, char *name, char *value)
{
    size_t n = strlen(name);
    size_t count = 0;
    char *entry = NULL;
    size_t len = n + 1 + strlen(value) + 1;
    entry = malloc(len);
    CHECK(entry != NULL);
    snprintf(entry, len, "%s=%s", name, value);
    if (e) {
        for (; e[count]; ++count) {
            if (strncmp(e[count], name, n) == 0 && e[count][n] == '=') {
                free(e[count]);
                e[count] = entry;
                return e;
            }
        }
    }
    char **ne = realloc(e, (count + 2) * sizeof(char *));
    CHECK(ne != NULL);
    ne[count] = entry;
    ne[count + 1] = NULL;
    return ne;
}

static void freeTestEnv(char **e)
{
    if (!e) return;
    for (size_t i = 0; e[i]; ++i) free(e[i]);
    free(e);
}

static void ScanNLSDir(char *dirname);
#if !defined (ENABLE_DYNAMIC_LANGLIST)
''' + lang_code + r'''

static void test_autodiscover_locales(void)
{
    CHECK(mkdir("nls", 0755) == 0);
    CHECK(mkdir("nls/en_US.UTF-8", 0755) == 0);
    MakeLangList();
    CHECK(strstr(languageList, "C ") != NULL);
    CHECK(strstr(languageList, "en_US.UTF-8") != NULL);
    CHECK(strstr(languageList, "de_DE.UTF-8") != NULL);
    CHECK(strstr(languageList, "fr_FR.UTF-8") != NULL);
    CHECK(strstr(languageList, "POSIX") == NULL);
    CHECK(strstr(languageList, ".utf8") == NULL);
}

static void test_default_lang_env(void)
{
    struct display d;
    char langbuf[LANGUAGESIZE + 1] = "";
    memset(&d, 0, sizeof d);
    d.language = langbuf;

    setenv("LANG", "de_DE.utf8", 1);
    SetDefaultLanguage(&d);
    CHECK(strcmp(d.language, "de_DE.UTF-8") == 0);
}

static void test_default_lang_ignores_c_and_falls_back(void)
{
    struct display d;
    char langbuf[LANGUAGESIZE + 1] = "";
    memset(&d, 0, sizeof d);
    d.language = langbuf;

    setenv("LANG", "C", 1);
    SetDefaultLanguage(&d);
    /* On a host with /etc/locale.conf or /etc/default/locale it picks that
     * non-C locale; otherwise it falls back to en_US.UTF-8 — never plain "C". */
    CHECK(strcmp(d.language, "C") != 0);
    CHECK(strcmp(d.language, "POSIX") != 0);
    CHECK(strstr(d.language, "UTF-8") != NULL);

    /* ReadLangFromFile directly with quotes, export, and comments */
    FILE *fp = fopen("fake_locale.conf", "w");
    CHECK(fp != NULL);
    fprintf(fp, "# comment\nexport LANG=\"fr_FR.utf8\"\n");
    fclose(fp);
    char out[64] = "";
    CHECK(ReadLangFromFile("fake_locale.conf", out, sizeof out) == 1);
    CHECK(strcmp(out, "fr_FR.utf8") == 0);

    char norm[64] = "";
    NormalizeLocaleCodeset(out, norm, sizeof norm);
    CHECK(strcmp(norm, "fr_FR.UTF-8") == 0);
}

static void test_setlang_fallbacks(void)
{
    struct display d;
    char langbuf[LANGUAGESIZE + 1];
    char **env = NULL;
    memset(&d, 0, sizeof d);
    d.language = langbuf;

    /* Valid auto-discovered locale is preserved */
    snprintf(langbuf, sizeof langbuf, "de_DE.UTF-8");
    env = setLang(&d, env, "C C.UTF-8 de_DE.UTF-8 en_US.UTF-8");
    CHECK(strcmp(getEnv(env, "LANG"), "de_DE.UTF-8") == 0);
    CHECK(strcmp(d.language, "de_DE.UTF-8") == 0);

    /* Unknown locale falls back to en_US.UTF-8 when available */
    snprintf(langbuf, sizeof langbuf, "xx_XX.UTF-8");
    env = setLang(&d, env, "C C.UTF-8 en_US.UTF-8");
    CHECK(strcmp(getEnv(env, "LANG"), "en_US.UTF-8") == 0);
    CHECK(strcmp(d.language, "en_US.UTF-8") == 0);

    /* Falls back to C.UTF-8 when en_US.UTF-8 is absent */
    snprintf(langbuf, sizeof langbuf, "xx_XX.UTF-8");
    env = setLang(&d, env, "C C.UTF-8");
    CHECK(strcmp(getEnv(env, "LANG"), "C.UTF-8") == 0);
    CHECK(strcmp(d.language, "C.UTF-8") == 0);

    /* Falls back to en_US.UTF-8 when LANGLIST is empty */
    langbuf[0] = '\0';
    env = setLang(&d, env, "");
    CHECK(strcmp(getEnv(env, "LANG"), "en_US.UTF-8") == 0);
    CHECK(strcmp(d.language, "en_US.UTF-8") == 0);

    /* Falls back to C only if neither UTF-8 fallback is in LANGLIST */
    snprintf(langbuf, sizeof langbuf, "xx_XX.UTF-8");
    env = setLang(&d, env, "C");
    CHECK(strcmp(getEnv(env, "LANG"), "C") == 0);
    CHECK(strcmp(d.language, "C") == 0);

    /* Handles NULL d->language cleanly without dereferencing */
    d.language = NULL;
    env = setLang(&d, env, "C en_US.UTF-8");
    CHECK(strcmp(getEnv(env, "LANG"), "en_US.UTF-8") == 0);

    freeTestEnv(env);
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    if (strcmp(argv[1], "autodiscover-locales") == 0) { test_autodiscover_locales(); puts("ok"); return 0; }
    if (strcmp(argv[1], "default-lang-env") == 0) { test_default_lang_env(); puts("ok"); return 0; }
    if (strcmp(argv[1], "default-lang-fallback") == 0) { test_default_lang_ignores_c_and_falls_back(); puts("ok"); return 0; }
    if (strcmp(argv[1], "setlang-fallbacks") == 0) { test_setlang_fallbacks(); puts("ok"); return 0; }
    fprintf(stderr, "FAIL unknown scenario %s\n", argv[1]);
    return 1;
}
'''

tmpdir = os.environ.get("TMPDIR")
with tempfile.TemporaryDirectory(prefix="dtlogin-locale-", dir=tmpdir) as work_s:
    work = Path(work_s)
    # Create a deterministic fake `locale` helper on PATH so autodiscover test
    # does not depend on which locales happen to be generated on the test host.
    bindir = work / "bin"
    bindir.mkdir()
    fake_locale = bindir / "locale"
    fake_locale.write_text(
        "#!/bin/sh\n"
        "printf 'C\\nC.utf8\\nPOSIX\\nde_DE\\nde_DE.utf8\\nen_US.utf8\\nfr_FR.utf8\\n'\n"
    )
    fake_locale.chmod(0o755)
    os.environ["PATH"] = f"{bindir}:{os.environ.get('PATH', '')}"

    src = work / "test_locale.c"
    exe = work / "test_locale"
    src.write_text(harness)
    cc = shlex.split(os.environ.get("CC", "cc")) or ["cc"]
    cmd = cc + [
        "-std=gnu23", "-Wall", "-Wextra",
        "-Wno-unused-function", "-Wno-unused-parameter",
        f"-fsanitize={_CK_SANITIZE_LIST}", "-fno-omit-frame-pointer",
        "-I", str(source),
        "-I", str(source.parent.parent / "include"),
        str(src), "-o", str(exe),
    ]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        sys.stderr.write(r.stdout + r.stderr)
        sys.exit(r.returncode)

    names = [
        "autodiscover-locales",
        "default-lang-env",
        "default-lang-fallback",
        "setlang-fallbacks",
    ]
    bad = 0
    for name in names:
        scen_dir = work / f"run-{name}"
        scen_dir.mkdir()
        res = subprocess.run([str(exe), name], cwd=scen_dir, capture_output=True, text=True)
        if res.returncode == 0 and res.stdout.strip() == "ok":
            print(f"ok   {name}")
        else:
            bad += 1
            print(f"FAIL {name}: {res.stdout}{res.stderr}", file=sys.stderr)
    if bad:
        sys.exit(1)
    print("Locale discovery and UTF-8 default: 4 scenarios passed")
