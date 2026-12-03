/*
 * Headless checks of the toolkit-free DtToolbar rules (ToolbarModel.c):
 * id validation, display normalisation, the settings file (parse of good,
 * corrupt, binary, oversized and future-version files, preservation of
 * unknown ids, sections and comments, items absent versus empty, the
 * atomic write) and the layout pass (flexible spaces, overflow order with
 * radio groups and KEEP_VISIBLE).
 *
 * Usage: check-toolbar-model SCRATCH_DIR
 * Prints one "ok"/"FAIL" line per check; exits 1 on any failure.
 */

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ToolbarModelI.h"

static int failures;

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (cond) {                                         \
            printf("ok   ");                                \
        } else {                                            \
            printf("FAIL ");                                \
            failures++;                                     \
        }                                                   \
        printf(__VA_ARGS__);                                \
        printf("\n");                                       \
    } while (0)

static char *
joined(const _DtTbList *l)
{
    static char buf[4096];
    char *j = _DtTbListJoin(l);
    snprintf(buf, sizeof(buf), "%s", j ? j : "(null)");
    free(j);
    return buf;
}

/* ---- ids --------------------------------------------------------- */

static void
test_ids(void)
{
    char long_ok[64], long_bad[65];
    memset(long_ok, 'a', 63);
    long_ok[63] = '\0';
    memset(long_bad, 'a', 64);
    long_bad[64] = '\0';
    CHECK(_DtTbIdValid("navBack"), "id navBack valid");
    CHECK(_DtTbIdValid("a.b-c_d9"), "id a.b-c_d9 valid");
    CHECK(_DtTbIdValid(long_ok), "id of 63 characters valid");
    CHECK(!_DtTbIdValid(long_bad), "id of 64 characters invalid");
    CHECK(!_DtTbIdValid("1abc"), "id starting with a digit invalid");
    CHECK(!_DtTbIdValid("-x"), "id starting with '-' invalid");
    CHECK(!_DtTbIdValid("a b"), "id with a space invalid");
    CHECK(!_DtTbIdValid("a/b"), "id with '/' invalid");
    CHECK(!_DtTbIdValid(""), "empty id invalid");
    CHECK(!_DtTbIdValid("\xc3\xa4x"), "non-ASCII id invalid");
    CHECK(_DtTbIsReserved("separator") && _DtTbIsReserved("space")
          && !_DtTbIsReserved("spaces"), "reserved ids");

    _DtTbList l;
    _DtTbListInit(&l);
    _DtTbParseItems("  a ,b,, 9bad ,c.d , separator,space  ", &l);
    CHECK(strcmp(joined(&l), "a, b, c.d, separator, space") == 0,
          "items value parsed and invalid ids dropped: %s", joined(&l));
    _DtTbParseItems("", &l);
    CHECK(l.n == 0, "empty items value gives an empty list");
    char big[4000] = "";
    for (int i = 0; i < 200; i++)
        strcat(big, i ? ",x" : "x");
    _DtTbParseItems(big, &l);
    CHECK(l.n == 128, "items capped at 128 entries (got %d)", l.n);
    _DtTbListFree(&l);
}

/* ---- normalisation ----------------------------------------------- */

static int
shown(const char *id, void *ctx)
{
    (void)ctx;
    return strcmp(id, "unknown") != 0 && strcmp(id, "unavailable") != 0;
}

static void
norm_case(const char *in, const char *want)
{
    _DtTbList src, out;
    _DtTbListInit(&src);
    _DtTbListInit(&out);
    _DtTbParseItems(in, &src);
    int map[256];
    _DtTbNormalize((const char *const *)src.v, src.n, shown, NULL, &out, map);
    CHECK(strcmp(joined(&out), want) == 0, "normalise [%s] -> [%s] (want [%s])",
          in, joined(&out), want);
    _DtTbListFree(&src);
    _DtTbListFree(&out);
}

static void
test_normalize(void)
{
    norm_case("separator, a, b", "a, b");
    norm_case("a, b, separator", "a, b");
    norm_case("a, separator, separator, b", "a, separator, b");
    norm_case("a, separator, space, b", "a, space, b");
    norm_case("a, space, separator, b", "a, space, b");
    norm_case("a, b, a, c", "a, b, c");
    norm_case("a, separator, unknown, separator, b", "a, separator, b");
    norm_case("unknown, separator, a", "a");
    norm_case("a, separator, unavailable", "a");
    norm_case("space, a, space", "space, a, space");
    norm_case("", "");

    /* index map points at the raw entries */
    _DtTbList src, out;
    _DtTbListInit(&src);
    _DtTbListInit(&out);
    _DtTbParseItems("unknown, a, separator, separator, b", &src);
    int map[8];
    _DtTbNormalize((const char *const *)src.v, src.n, shown, NULL, &out, map);
    CHECK(out.n == 3 && map[0] == 1 && map[1] == 2 && map[2] == 4,
          "index map of normalised entries (%d %d %d)", map[0], map[1], map[2]);
    _DtTbListFree(&src);
    _DtTbListFree(&out);
}

/* ---- settings file ----------------------------------------------- */

static const char good[] =
    "# CK Core CDE toolbar settings for dtfile. Lines with unknown keys are ignored.\n"
    "# Delete this file to restore the defaults.\n"
    "version = 1\n"
    "\n"
    "[browser]\n"
    "visible = no\n"
    "labels = On\n"
    "colour = red\n"
    "items = navBack, futureItem, separator, newFolder\n"
    "\n"
    "; a comment in another style\n"
    "[other]\n"
    "visible = true\n"
    "garbage line without equals\n";

static void
test_parse(void)
{
    _DtTbConf c;
    _DtTbSection s;
    _DtTbConfInit(&c);
    _DtTbSectionInit(&s);

    _DtTbConfParse(&c, good, strlen(good));
    CHECK(_DtTbConfVersion(&c) == 1, "version 1");
    CHECK(_DtTbConfGetSection(&c, "browser", &s), "section [browser] found");
    CHECK(s.has_visible && !s.visible, "visible = no parsed");
    CHECK(s.has_labels && s.labels, "labels = On parsed");
    CHECK(s.has_items && strcmp(joined(&s.items),
                                "navBack, futureItem, separator, newFolder") == 0,
          "items keep unknown ids: %s", joined(&s.items));
    CHECK(!_DtTbConfGetSection(&c, "missing", &s) && !s.has_items && !s.has_visible,
          "missing section gives nothing");

    /* items absent versus empty */
    const char absent[] = "[x]\nvisible = 1\n";
    const char empty[] = "[x]\nitems =\n";
    _DtTbConfParse(&c, absent, strlen(absent));
    _DtTbConfGetSection(&c, "x", &s);
    CHECK(!s.has_items, "items absent: default layout applies");
    _DtTbConfParse(&c, empty, strlen(empty));
    _DtTbConfGetSection(&c, "x", &s);
    CHECK(s.has_items && s.items.n == 0, "items = (empty) means an empty toolbar");

    /* malformed booleans are ignored */
    const char badbool[] = "[x]\nvisible = maybe\nlabels=\n";
    _DtTbConfParse(&c, badbool, strlen(badbool));
    _DtTbConfGetSection(&c, "x", &s);
    CHECK(!s.has_visible && !s.has_labels, "malformed booleans ignored");

    /* binary content */
    const char bin[] = "[x]\nvisible = false\n\0\x01\x02garbage";
    _DtTbConfParse(&c, bin, sizeof(bin));
    CHECK(c.corrupt && c.n == 0 && !_DtTbConfGetSection(&c, "x", &s),
          "binary file discarded");

    /* future version */
    const char future[] = "version = 7\n[x]\nvisible = false\n";
    _DtTbConfParse(&c, future, strlen(future));
    CHECK(_DtTbConfVersion(&c) == 7, "future version reported (%d)", _DtTbConfVersion(&c));
    CHECK(_DtTbConfGetSection(&c, "x", &s) && s.has_visible && !s.visible,
          "future version read best-effort");
    const char noversion[] = "[x]\n";
    _DtTbConfParse(&c, noversion, strlen(noversion));
    CHECK(_DtTbConfVersion(&c) == 1, "missing version treated as 1");

    /* oversized: only the first 64 KiB are used */
    size_t big = 70 * 1024;
    char *data = malloc(big + 64);
    size_t off = (size_t)sprintf(data, "[early]\nvisible = false\n");
    while (off < 66 * 1024)
        off += (size_t)sprintf(data + off, "# padding padding padding padding\n");
    off += (size_t)sprintf(data + off, "[late]\nvisible = false\n");
    _DtTbConfParse(&c, data, off);
    CHECK(_DtTbConfGetSection(&c, "early", &s) && s.has_visible,
          "oversized file: section within 64 KiB read");
    CHECK(!_DtTbConfGetSection(&c, "late", &s), "oversized file: beyond 64 KiB ignored");
    free(data);

    /* an overlong line is kept but ignored */
    char *longline = malloc(6000);
    strcpy(longline, "[x]\nitems = ");
    size_t k = strlen(longline);
    memset(longline + k, 'a', 5000);
    strcpy(longline + k + 5000, "\nvisible = true\n");
    _DtTbConfParse(&c, longline, strlen(longline));
    _DtTbConfGetSection(&c, "x", &s);
    CHECK(!s.has_items && s.has_visible, "overlong line ignored");
    free(longline);

    _DtTbSectionFree(&s);
    _DtTbConfFree(&c);
}

static void
test_rewrite(void)
{
    _DtTbConf c;
    _DtTbSection s, r;
    _DtTbConfInit(&c);
    _DtTbSectionInit(&s);
    _DtTbSectionInit(&r);

    _DtTbConfParse(&c, good, strlen(good));
    s.has_visible = 1;
    s.visible = 1;
    s.has_labels = 1;
    s.labels = 0;
    s.has_items = 1;
    _DtTbParseItems("navUp, futureItem, space, search", &s.items);
    _DtTbConfSetSection(&c, "dtfile", "browser", &s);
    size_t len;
    char *out = _DtTbConfSerialize(&c, &len);
    const char want[] =
        "# CK Core CDE toolbar settings for dtfile. Lines with unknown keys are ignored.\n"
        "# Delete this file to restore the defaults.\n"
        "version = 1\n"
        "\n"
        "[browser]\n"
        "visible = true\n"
        "labels = false\n"
        "colour = red\n"
        "items = navUp, futureItem, space, search\n"
        "\n"
        "; a comment in another style\n"
        "[other]\n"
        "visible = true\n"
        "garbage line without equals\n";
    CHECK(out && strcmp(out, want) == 0,
          "rewrite keeps unknown keys, comments and other sections");
    if (out && strcmp(out, want) != 0)
        printf("---- got:\n%s---- want:\n%s----\n", out, want);
    free(out);

    /* items removed (restore defaults) */
    s.has_items = 0;
    _DtTbConfSetSection(&c, "dtfile", "browser", &s);
    out = _DtTbConfSerialize(&c, &len);
    CHECK(out && !strstr(out, "items =") && strstr(out, "[other]"),
          "restore defaults removes only the items= line");
    free(out);

    /* new section appended; new file gets the header */
    _DtTbConf e;
    _DtTbConfInit(&e);
    s.has_items = 1;
    _DtTbParseItems("", &s.items);
    _DtTbConfSetSection(&e, "dtmail", "compose", &s);
    out = _DtTbConfSerialize(&e, &len);
    const char want2[] =
        "# CK Core CDE toolbar settings for dtmail. Lines with unknown keys are ignored.\n"
        "# Delete this file to restore the defaults.\n"
        "version = 1\n"
        "\n"
        "[compose]\n"
        "visible = true\n"
        "labels = false\n"
        "items = \n";
    CHECK(out && strcmp(out, want2) == 0, "new file has header, version and section");
    if (out && strcmp(out, want2) != 0)
        printf("---- got:\n%s----\n", out);
    _DtTbConfGetSection(&e, "compose", &r);
    CHECK(r.has_items && r.items.n == 0, "empty toolbar round-trips");
    s.has_items = 1;
    _DtTbParseItems("a", &s.items);
    _DtTbConfSetSection(&e, "dtmail", "main", &s);
    free(out);
    out = _DtTbConfSerialize(&e, &len);
    CHECK(out && strstr(out, "items = \n\n[main]\nvisible = true\nlabels = false\nitems = a\n"),
          "second section appended after a blank line");

    /* round trip byte stability */
    _DtTbConf again;
    _DtTbConfInit(&again);
    _DtTbConfParse(&again, out, len);
    size_t len2;
    char *out2 = _DtTbConfSerialize(&again, &len2);
    CHECK(len2 == len && memcmp(out, out2, len) == 0, "parse/serialise is byte-stable");
    _DtTbConfGetSection(&again, "main", &r);
    _DtTbConfSetSection(&again, "dtmail", "main", &r);
    free(out2);
    out2 = _DtTbConfSerialize(&again, &len2);
    CHECK(len2 == len && memcmp(out, out2, len) == 0, "rewriting unchanged values is byte-stable");
    free(out);
    free(out2);
    _DtTbConfFree(&again);
    _DtTbConfFree(&e);
    _DtTbSectionFree(&s);
    _DtTbSectionFree(&r);
    _DtTbConfFree(&c);
}

static void
test_atomic(const char *scratch)
{
    char path[1024 + 32], dir[1024];
    snprintf(dir, sizeof(dir), "%s/home/.dt/toolbars", scratch);
    snprintf(path, sizeof(path), "%s/dtfile.conf", dir);
    const char data[] = "version = 1\n\n[browser]\nvisible = true\n";
    CHECK(_DtTbWriteFileAtomic(path, data, strlen(data)) == 0, "atomic write succeeds");
    struct stat st;
    CHECK(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600, "file mode 0600 (%o)",
          (unsigned)(st.st_mode & 0777));
    CHECK(stat(dir, &st) == 0 && (st.st_mode & 0777) == 0700, "directory mode 0700 (%o)",
          (unsigned)(st.st_mode & 0777));
    DIR *d = opendir(dir);
    int temps = 0, files = 0;
    struct dirent *de;
    while (d && (de = readdir(d))) {
        if (de->d_name[0] == '.')
            continue;
        files++;
        temps += strstr(de->d_name, ".tmp.") != NULL;
    }
    if (d)
        closedir(d);
    CHECK(files == 1 && temps == 0, "no temporary file left behind");
    char *back = NULL;
    size_t len = 0;
    CHECK(_DtTbReadFile(path, &back, &len, &st) == 0 && len == strlen(data)
          && memcmp(back, data, len) == 0, "read back identical bytes");
    free(back);
    /* overwrite keeps 0600 even when the old file was 0644 */
    chmod(path, 0644);
    CHECK(_DtTbWriteFileAtomic(path, "x\n", 2) == 0 && stat(path, &st) == 0
          && (st.st_mode & 0777) == 0600 && st.st_size == 2, "rewrite replaces the file");
    char missing[1100];
    snprintf(missing, sizeof(missing), "%s/nothing/here.conf", scratch);
    CHECK(_DtTbReadFile(missing, &back, &len, NULL) != 0, "missing file is an error (defaults)");
    CHECK(_DtTbReadFile(scratch, &back, &len, NULL) != 0, "a directory is not read");
}

/* ---- layout pass ------------------------------------------------- */

static _DtTbSlot
item(int w, int group, int keep)
{
    _DtTbSlot s;
    memset(&s, 0, sizeof(s));
    s.kind = _DTTB_SLOT_ITEM;
    s.width = w;
    s.group = group;
    s.keep = keep;
    return s;
}

static _DtTbSlot
sep(void)
{
    _DtTbSlot s;
    memset(&s, 0, sizeof(s));
    s.kind = _DTTB_SLOT_SEPARATOR;
    s.width = 10;
    s.group = -1;
    return s;
}

static _DtTbSlot
space(void)
{
    _DtTbSlot s;
    memset(&s, 0, sizeof(s));
    s.kind = _DTTB_SLOT_SPACE;
    s.group = -1;
    return s;
}

static void
test_layout(void)
{
    int ox = -1;
    /* a [space] b c d [space] e : the b c d group is centred */
    _DtTbSlot s[7] = { item(60, -1, 0), space(), item(60, -1, 0), item(60, -1, 0),
                       item(60, -1, 0), space(), item(60, -1, 0) };
    /* natural: 8 + 8 + 5*60 + 4*4 = 332; avail 1000 -> extra 668 */
    int over = _DtTbLayout(s, 7, 1000, 4, 8, 8, 60, &ox);
    CHECK(!over, "everything fits");
    CHECK(s[0].x == 8 && s[6].x + s[6].w == 992, "first at left pad, last at right pad");
    CHECK(s[1].w == 334 && s[5].w == 334, "free width split equally (%d %d)", s[1].w, s[5].w);
    int left = s[2].x - (s[0].x + s[0].w), right = s[6].x - (s[4].x + s[4].w);
    CHECK(left == right, "group between two spaces is centred (%d %d)", left, right);

    /* odd remainder goes to the last space */
    _DtTbSlot t[4] = { item(10, -1, 0), space(), space(), item(10, -1, 0) };
    _DtTbLayout(t, 4, 105, 0, 0, 0, 20, &ox);
    CHECK(t[1].w == 42 && t[2].w == 43, "remainder pixel to the last space (%d %d)",
          t[1].w, t[2].w);

    /* overflow from the end: whole radio group plus its separator */
    /*  0 a  1 sep  2 r1  3 r2  4 sep  5 b  6 c */
    _DtTbSlot o[7] = { item(50, -1, 0), sep(), item(50, 7, 0), item(50, 7, 0),
                       sep(), item(50, -1, 0), item(50, -1, 0) };
    /* full natural: 0 pads, spacing 0: 50*5+20 = 270 */
    over = _DtTbLayout(o, 7, 270, 0, 0, 0, 30, &ox);
    CHECK(!over, "exact fit does not overflow");
    over = _DtTbLayout(o, 7, 269, 0, 0, 0, 30, &ox);
    CHECK(over && o[6].removed == 1 && !o[5].removed && !o[4].removed,
          "the last item leaves first");
    CHECK(ox == 239, "overflow button at the right end (%d)", ox);
    over = _DtTbLayout(o, 7, 230, 0, 0, 0, 30, &ox);
    CHECK(over && o[6].removed == 1 && o[5].removed == 1 && o[4].removed == 1
          && !o[3].removed, "an item leaves together with its separator");
    over = _DtTbLayout(o, 7, 150, 0, 0, 0, 30, &ox);
    CHECK(over && o[2].removed == 1 && o[3].removed == 1 && o[1].removed == 1
          && !o[0].removed, "radio group leaves as a whole with its separator");

    /* KEEP_VISIBLE goes last */
    _DtTbSlot k[4] = { item(50, -1, 0), item(50, -1, 0), item(50, -1, 0), item(50, -1, 1) };
    over = _DtTbLayout(k, 4, 140, 0, 0, 0, 30, &ox);
    CHECK(over && !k[3].removed && k[2].removed && k[1].removed && !k[0].removed,
          "KEEP_VISIBLE stays while others overflow");
    over = _DtTbLayout(k, 4, 40, 0, 0, 0, 30, &ox);
    CHECK(over && k[3].removed && k[0].removed, "KEEP_VISIBLE removed when nothing else is left");

    /* overflow gives spaces no width */
    _DtTbSlot q[3] = { item(50, -1, 0), space(), item(50, -1, 0) };
    over = _DtTbLayout(q, 3, 90, 0, 0, 0, 30, &ox);
    CHECK(over && q[1].w == 0 && q[2].removed, "spaces collapse while overflowing");
}

int
main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s SCRATCH_DIR\n", argv[0]);
        return 2;
    }
    test_ids();
    test_normalize();
    test_parse();
    test_rewrite();
    test_atomic(argv[1]);
    test_layout();
    printf("%s: %d failure(s)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
