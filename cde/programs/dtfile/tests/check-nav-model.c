/* Regression tests for NavModel.h: history, status counts, places, ellipsis. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../NavModel.h"

static void test_history(void)
{
    DtfileNavHistory h;
    dtfile_nav_history_init(&h);
    assert(!dtfile_nav_history_can_step(&h, -1));
    assert(!dtfile_nav_history_can_step(&h, +1));

    dtfile_nav_history_visit(&h, "host", "/home/u");
    dtfile_nav_history_visit(&h, "host", "/home/u"); /* duplicate: no-op */
    assert(h.len == 1 && h.idx == 0);
    dtfile_nav_history_visit(&h, "host", "/usr");
    dtfile_nav_history_visit(&h, "host", "/usr/dt");
    assert(h.len == 3 && h.idx == 2);
    assert(dtfile_nav_history_can_step(&h, -1));
    assert(!dtfile_nav_history_can_step(&h, +1));

    assert(dtfile_nav_history_step(&h, -1) == 1);
    assert(strcmp(h.dirs[h.idx], "/usr") == 0);
    assert(dtfile_nav_history_step(&h, -1) == 0);
    assert(dtfile_nav_history_step(&h, -1) == -1); /* at the start */
    assert(h.idx == 0);
    assert(dtfile_nav_history_step(&h, +1) == 1);
    assert(dtfile_nav_history_can_step(&h, +1));

    /* Revisiting the entry we are on (what happens after a Back step is
     * displayed) keeps Forward history. */
    dtfile_nav_history_visit(&h, "host", "/usr");
    assert(h.len == 3 && h.idx == 1);

    /* Branching discards Forward entries. */
    dtfile_nav_history_visit(&h, "host", "/tmp");
    assert(h.len == 3 && h.idx == 2);
    assert(strcmp(h.dirs[2], "/tmp") == 0);
    assert(!dtfile_nav_history_can_step(&h, +1));

    /* Same dir on another host is a distinct place. */
    dtfile_nav_history_visit(&h, "other", "/tmp");
    assert(h.len == 4);

    /* Capacity: oldest entries are dropped, cursor stays on newest. */
    for (int i = 0; i < 200; ++i)
    {
        char d[32];
        snprintf(d, sizeof(d), "/d%d", i);
        dtfile_nav_history_visit(&h, "host", d);
    }
    assert(h.len == DTFILE_NAV_HISTORY_CAP);
    assert(h.idx == DTFILE_NAV_HISTORY_CAP - 1);
    assert(strcmp(h.dirs[h.idx], "/d199") == 0);
    assert(strcmp(h.dirs[0], "/d136") == 0);
    dtfile_nav_history_free(&h);
    assert(h.len == 0 && h.idx == -1);
}

static void test_parent(void)
{
    char out[64];
    assert(dtfile_nav_parent("/usr/dt/appconfig", out, sizeof out) && strcmp(out, "/usr/dt") == 0);
    assert(dtfile_nav_parent("/usr/", out, sizeof out) && strcmp(out, "/") == 0);
    assert(dtfile_nav_parent("/usr", out, sizeof out) && strcmp(out, "/") == 0);
    assert(dtfile_nav_parent("/a//b", out, sizeof out) && strcmp(out, "/a") == 0);
    assert(!dtfile_nav_parent("/", out, sizeof out));
    assert(!dtfile_nav_parent("//", out, sizeof out));
    assert(!dtfile_nav_parent("", out, sizeof out));
}

static void test_counts(void)
{
    /* /usr/dt/appconfig as the review saw it: ".", "..", five folders. */
    DtfileStatusCounts c = {0, 0};
    dtfile_status_count_entry(&c, ".", 1, 0);
    dtfile_status_count_entry(&c, "..", 0, 0);
    const char *names[] = {"appmanager", "help", "icons", "tttypes", "types"};
    for (int i = 0; i < 5; ++i)
        dtfile_status_count_entry(&c, names[i], 0, 0);
    assert(c.items == 5 && c.hidden == 0);

    /* Hidden dot files are hidden items; invisible types are not counted. */
    dtfile_status_count_entry(&c, ".profile", 1, 0);
    dtfile_status_count_entry(&c, ".dt", 1, 0);
    dtfile_status_count_entry(&c, "lost+found", 1, 1);
    assert(c.items == 5 && c.hidden == 2);

    /* ".." filtered (hidden go-up entry) must not be a hidden object. */
    DtfileStatusCounts d = {0, 0};
    dtfile_status_count_entry(&d, "..", 1, 0);
    dtfile_status_count_entry(&d, "file", 0, 0);
    assert(d.items == 1 && d.hidden == 0);
}

static int place(const char *dir, const char *fsname, const char *opts)
{
    DtfilePlaceMount m = {dir, fsname, opts, "/home/u", "/dev/vdb"};
    return dtfile_place_mount_visible(&m);
}

static void test_places(void)
{
    assert(place("/", "/dev/vda1", "rw"));
    assert(!place("/boot", "/dev/vda13", "rw"));
    assert(!place("/boot/efi", "/dev/vda15", "rw"));
    assert(!place("/efi", "/dev/nvme0n1p1", "rw"));
    assert(!place("/snap/core/123", "/dev/loop0", "ro"));
    assert(!place("/var", "/dev/sda3", "rw"));
    assert(!place("/var/lib/docker", "/dev/sda3", "rw"));
    assert(!place("/tmp", "/dev/sda4", "rw"));
    assert(!place("/home", "/dev/sda5", "rw"));
    assert(!place("/run/credentials/x.service", "none", "ro"));
    assert(!place("/usr", "/dev/sda6", "rw"));
    /* cloud-init seed volume, by device and by label */
    assert(!place("/mnt/lima-cidata", "/dev/vdb", "ro"));
    assert(!place("/mnt/seed", "LABEL=cidata", "ro"));
    /* user places */
    assert(place("/Volumes/PRO-BLADE/git", "lima-1798", "rw"));
    assert(place("/media/u/USBSTICK", "/dev/sdb1", "rw"));
    assert(place("/run/media/u/USBSTICK", "/dev/sdb1", "rw"));
    assert(place("/mnt/data", "/dev/sdc1", "rw"));
    assert(place("/home/u/remote", "sshfs#host:", "rw"));
    assert(place("/data", "/dev/sdd1", "rw"));
    /* prefix matching respects component boundaries */
    assert(place("/bootstrap", "/dev/sde1", "rw"));
    assert(place("/variety", "/dev/sde2", "rw"));
    /* hidden dot paths and fstab hints */
    assert(!place("/home/u/.cache/doc", "portal", "rw"));
    assert(!place("/mnt/data", "/dev/sdc1", "rw,x-gvfs-hide"));
    assert(place("/srv/share", "/dev/sdc2", "defaults,x-gvfs-show"));
    assert(!place("relative", "x", "rw"));
}

/* Fake fixed-width measure: every UTF-8 character is 10px. */
static int measure10(const char *t, size_t len, void *ctx)
{
    (void)ctx;
    int chars = 0;
    for (size_t i = 0; i < len; ++i)
        if ((((unsigned char)t[i]) & 0xC0) != 0x80)
            chars++;
    return chars * 10;
}

static int valid_utf8(const char *s)
{
    const unsigned char *p = (const unsigned char *)s;
    while (*p)
    {
        int n = (*p < 0x80) ? 0 : (*p >> 5) == 6 ? 1 : (*p >> 4) == 14 ? 2 : (*p >> 3) == 30 ? 3 : -1;
        if (n < 0)
            return 0;
        p++;
        while (n--)
        {
            if ((*p & 0xC0) != 0x80)
                return 0;
            p++;
        }
    }
    return 1;
}

static void test_ellipsis(void)
{
    char *r;
    r = dtfile_middle_ellipsize("git", 100, "\xE2\x80\xA6", measure10, NULL);
    assert(strcmp(r, "git") == 0);
    free(r);

    /* 25 chars, 12 fit: keep both ends of the name */
    r = dtfile_middle_ellipsize("cde-wayland-wp00-9a09ad77", 120, "\xE2\x80\xA6", measure10, NULL);
    assert(measure10(r, strlen(r), NULL) <= 120);
    assert(strncmp(r, "cde-wa", 6) == 0);
    assert(strstr(r, "\xE2\x80\xA6") != NULL);
    assert(strcmp(r + strlen(r) - 3, "d77") == 0);
    assert(measure10(r, strlen(r), NULL) >= 100); /* uses the space */
    free(r);

    /* multibyte names are never cut inside a character */
    r = dtfile_middle_ellipsize("\xC3\xBC\xC3\xBC\xC3\xBC\xC3\xBC\xC3\xBC\xE6\x97\xA5\xE6\x97\xA5\xE6\x97\xA5\xE6\x97\xA5",
                                60, "...", measure10, NULL);
    assert(valid_utf8(r));
    assert(measure10(r, strlen(r), NULL) <= 60);
    free(r);

    /* nothing fits: ellipsis alone */
    r = dtfile_middle_ellipsize("abcdefgh", 15, "...", measure10, NULL);
    assert(strcmp(r, "...") == 0);
    free(r);
}

int main(void)
{
    test_history();
    test_parent();
    test_counts();
    test_places();
    test_ellipsis();
    puts("check-nav-model: ok");
    return 0;
}
