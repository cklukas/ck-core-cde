/*
 * cde_ui_font.h - desktop UI font selection for dtwm-wayland decorations.
 *
 * The compositor draws window titles, window/workspace menus, the window
 * list and icon labels itself (Pango/Cairo).  Those texts must use the same
 * font the CK Core Motif clients use for their menus and labels, which is the
 * Style Manager's *systemFont (or an explicit Dtwm font resource).
 *
 * CK Core Motif's native Wayland font engine renders a core XLFD such as
 * "-dt-interface system-medium-r-normal-m*-*-*-..." with the fontconfig
 * family "sans-serif" (or "monospace" for "interface user" and m/c spacing),
 * at the CDE size class pixel size (xs 10, s 12, m 14, l 16, xl 18, xxl 22
 * pixels at 96 DPI), scaled by the output DPI.  This header reproduces that
 * mapping without any Pango, wlroots or Xlib dependency so that it can be
 * unit tested on its own.
 */
#ifndef DTWM_CDE_UI_FONT_H
#define DTWM_CDE_UI_FONT_H

#include <ctype.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define DTWM_UI_FONT_SANS "sans-serif"
#define DTWM_UI_FONT_MONO "monospace"
/* "-dt-interface system-...-m*": the high resolution default of sys.resources */
#define DTWM_UI_FONT_DEFAULT_PX96 14.0
/* Title bars and menu rows are DTWM_TITLE_HEIGHT / DTWM_MENU_ITEM_H (24)
 * logical pixels high; the "l" size class (16 px) is the largest text that
 * still fits them with the CDE bevels. */
#define DTWM_UI_FONT_MAX_FRAME_PX96 16.0

typedef struct {
    char family[64]; /* fontconfig family, normally "sans-serif" */
    double px96;     /* pixel size at 96 DPI (logical pixels) */
    bool bold;
} DtwmUiFontSpec;

/* Resource precedence: a higher rank wins.  -1 means "not a font resource the
 * window manager decorations follow". */
enum {
    DTWM_UI_FONT_RANK_NONE = -1,
    DTWM_UI_FONT_RANK_FONTLIST = 0,     /* *FontList            */
    DTWM_UI_FONT_RANK_SYSTEM = 1,       /* *systemFont          */
    DTWM_UI_FONT_RANK_DTWM = 2,         /* Dtwm*fontList        */
    DTWM_UI_FONT_RANK_DTWM_CLIENT = 3,  /* Dtwm*client*fontList */
    DTWM_UI_FONT_RANK_DTWM_TITLE = 4,   /* Dtwm*client*title*fontList */
};

static inline void dtwm_ui_font_spec_default(DtwmUiFontSpec *s) {
    snprintf(s->family, sizeof(s->family), "%s", DTWM_UI_FONT_SANS);
    s->px96 = DTWM_UI_FONT_DEFAULT_PX96;
    s->bold = false;
}

static inline bool dtwm_ui_font_spec_equal(const DtwmUiFontSpec *a, const DtwmUiFontSpec *b) {
    return strcmp(a->family, b->family) == 0 && a->bold == b->bold &&
           a->px96 > b->px96 - 0.01 && a->px96 < b->px96 + 0.01;
}

/* Text size used by title bars and menu rows: the UI size, capped so that it
 * fits the fixed-height frame parts. */
static inline double dtwm_ui_font_frame_px96(const DtwmUiFontSpec *s) {
    double px = s->px96;
    if (px > DTWM_UI_FONT_MAX_FRAME_PX96) px = DTWM_UI_FONT_MAX_FRAME_PX96;
    if (px < 8.0) px = 8.0;
    return px;
}

/* Icon labels are one step smaller than the UI text, like classic dtwm's
 * icon box labels (12 px for the default 14 px system font). */
static inline double dtwm_ui_font_icon_px96(const DtwmUiFontSpec *s) {
    double px = dtwm_ui_font_frame_px96(s) - 2.0;
    if (px < 8.0) px = 8.0;
    return px;
}

/* Case-insensitive "key ends with component @suffix" check that requires a
 * resource separator ('*', '.' or start) in front of the component. */
static inline bool dtwm_ui_font_key_component_at_end(const char *key, size_t klen, const char *suffix) {
    size_t slen = strlen(suffix);
    if (klen < slen || strncasecmp(key + klen - slen, suffix, slen) != 0) return false;
    if (klen == slen) return true;
    char sep = key[klen - slen - 1];
    return sep == '*' || sep == '.';
}

/* Classify an X resource key (as written in RESOURCE_MANAGER, without the
 * colon) by how specifically it names the window manager's title font. */
static inline int dtwm_ui_font_resource_rank(const char *key, size_t klen) {
    while (klen > 0 && isspace((unsigned char)*key)) {
        key++;
        klen--;
    }
    while (klen > 0 && isspace((unsigned char)key[klen - 1])) klen--;
    if (klen == 0) return DTWM_UI_FONT_RANK_NONE;

    if (dtwm_ui_font_key_component_at_end(key, klen, "systemFont")) {
        /* Only the global value; "Dtstyle*systemFont" etc. describe one client. */
        return (klen == strlen("*systemFont") && key[0] == '*') ||
                       (klen == strlen("systemFont"))
                   ? DTWM_UI_FONT_RANK_SYSTEM
                   : DTWM_UI_FONT_RANK_NONE;
    }
    if (!dtwm_ui_font_key_component_at_end(key, klen, "fontList")) {
        return DTWM_UI_FONT_RANK_NONE;
    }
    size_t plen = klen - strlen("fontList"); /* prefix incl. trailing separator */
    if (plen == 1 && key[0] == '*') {
        return DTWM_UI_FONT_RANK_FONTLIST;
    }
    if (plen < 5 || strncasecmp(key, "Dtwm", 4) != 0 || (key[4] != '*' && key[4] != '.')) {
        return DTWM_UI_FONT_RANK_NONE;
    }
    /* Middle part between "Dtwm?" and "?fontList" */
    const char *mid = key + 5;
    size_t mlen = plen - 5;
    if (mlen > 0) mlen--; /* drop separator before fontList */
    if (mlen == 0) return DTWM_UI_FONT_RANK_DTWM;
    char buf[96];
    if (mlen >= sizeof(buf)) return DTWM_UI_FONT_RANK_NONE;
    memcpy(buf, mid, mlen);
    buf[mlen] = '\0';
    for (char *p = buf; *p; ++p) {
        if (*p == '.') *p = '*';
    }
    /* Accept "<screen>*client" style prefixes such as "0*client" too. */
    const char *c = buf;
    if (isdigit((unsigned char)c[0])) {
        while (isdigit((unsigned char)*c)) c++;
        if (*c != '*') return DTWM_UI_FONT_RANK_NONE;
        c++;
    }
    if (strcasecmp(c, "client*title") == 0) return DTWM_UI_FONT_RANK_DTWM_TITLE;
    if (strcasecmp(c, "client") == 0) return DTWM_UI_FONT_RANK_DTWM_CLIENT;
    return DTWM_UI_FONT_RANK_NONE; /* icon, feedback, menu-specific, ... */
}

static inline bool dtwm_ui_font_contains(const char *hay, const char *needle) {
    size_t nlen = strlen(needle);
    for (; *hay; ++hay) {
        if (strncasecmp(hay, needle, nlen) == 0) return true;
    }
    return false;
}

static inline bool dtwm_ui_font_family_is_mono(const char *fam) {
    return dtwm_ui_font_contains(fam, "interface user") || dtwm_ui_font_contains(fam, "mono") ||
           dtwm_ui_font_contains(fam, "courier") || dtwm_ui_font_contains(fam, "fixed") ||
           dtwm_ui_font_contains(fam, "typewriter");
}

/* Parse a core XLFD the way CK Core Motif's Wayland font engine does. */
static inline bool dtwm_ui_font_parse_xlfd(const char *name, DtwmUiFontSpec *out) {
    char copy[256];
    snprintf(copy, sizeof(copy), "%s", name + 1);
    const char *f[15] = {0};
    int nf = 0;
    char *p = copy;
    while (p && nf < 14) {
        f[nf++] = p;
        char *dash = strchr(p, '-');
        if (!dash) break;
        *dash = '\0';
        p = dash + 1;
    }
    if (nf < 7) return false;

    bool mono = f[1] && dtwm_ui_font_family_is_mono(f[1]);
    if (nf >= 11 && f[10] && (!strcasecmp(f[10], "m") || !strcasecmp(f[10], "c"))) mono = true;
    bool bold = f[2] && (dtwm_ui_font_contains(f[2], "bold") || !strcasecmp(f[2], "black"));

    int resy = (nf >= 10 && f[9] && isdigit((unsigned char)f[9][0])) ? atoi(f[9]) : 0;
    double px = DTWM_UI_FONT_DEFAULT_PX96;
    int px_field = (f[6] && isdigit((unsigned char)f[6][0])) ? atoi(f[6]) : 0;
    if (px_field >= 6 && px_field <= 144) {
        px = (double)px_field;
        if (resy > 105 && resy <= 400) px = px * 96.0 / (double)resy; /* pre-scaled */
    } else if (nf >= 8 && f[7] && isdigit((unsigned char)f[7][0])) {
        int pt10 = atoi(f[7]);
        if (pt10 >= 50 && pt10 <= 720) px = (double)pt10 * 96.0 / 720.0;
    } else if (nf >= 6 && f[5]) {
        const char *a = f[5];
        if (!strncasecmp(a, "xxl", 3)) px = 22.0;
        else if (!strncasecmp(a, "xl", 2)) px = 18.0;
        else if (!strncasecmp(a, "xs", 2)) px = 10.0;
        else if (tolower((unsigned char)a[0]) == 's') px = 12.0;
        else if (tolower((unsigned char)a[0]) == 'm') px = 14.0;
        else if (tolower((unsigned char)a[0]) == 'l') px = 16.0;
    }
    /* Motif ignores the XLFD family on Wayland and asks fontconfig for the
     * generic family; follow it so titles match the clients exactly. */
    snprintf(out->family, sizeof(out->family), "%s", mono ? DTWM_UI_FONT_MONO : DTWM_UI_FONT_SANS);
    out->px96 = px;
    out->bold = bold;
    return true;
}

/* Parse a fontconfig name ("DejaVu Sans-11:bold", "Sans:pixelsize=14"). */
static inline bool dtwm_ui_font_parse_fc(const char *name, DtwmUiFontSpec *out) {
    char fam[64];
    size_t n = 0;
    const char *p = name;
    while (*p && *p != ':' && *p != ',' && n + 1 < sizeof(fam)) {
        if (*p == '\\' && p[1]) p++;
        else if (*p == '-' && isdigit((unsigned char)p[1])) break;
        fam[n++] = *p++;
    }
    fam[n] = '\0';
    while (n > 0 && isspace((unsigned char)fam[n - 1])) fam[--n] = '\0';
    if (n == 0) return false;
    double pango_pt = 0.0; /* Pango style "Family 10" */
    {
        size_t sp = n;
        while (sp > 0 && (isdigit((unsigned char)fam[sp - 1]) || fam[sp - 1] == '.')) sp--;
        if (sp > 0 && sp < n && fam[sp - 1] == ' ') {
            pango_pt = atof(fam + sp);
            n = sp - 1;
            while (n > 0 && isspace((unsigned char)fam[n - 1])) n--;
            fam[n] = '\0';
            if (n == 0) return false;
        }
    }
    for (size_t i = 0; i < n; ++i) {
        unsigned char ch = (unsigned char)fam[i];
        if (!isalnum(ch) && ch != ' ' && ch != '_' && ch != '-') return false;
    }
    double px = DTWM_UI_FONT_DEFAULT_PX96;
    bool bold = false;
    if (pango_pt >= 4.0 && pango_pt <= 72.0) px = pango_pt * 96.0 / 72.0;
    if (*p == '-') {
        double pt = atof(p + 1);
        if (pt >= 4.0 && pt <= 72.0) px = pt * 96.0 / 72.0;
        p++;
        while (*p && *p != ':' && *p != ',') p++;
    }
    while (*p == ':') {
        p++;
        if (!strncasecmp(p, "pixelsize=", 10)) {
            double v = atof(p + 10);
            if (v >= 6.0 && v <= 144.0) px = v;
        } else if (!strncasecmp(p, "size=", 5)) {
            double v = atof(p + 5);
            if (v >= 4.0 && v <= 72.0) px = v * 96.0 / 72.0;
        } else if (!strncasecmp(p, "bold", 4) || !strncasecmp(p, "weight=bold", 11) ||
                   !strncasecmp(p, "style=bold", 10)) {
            bold = true;
        }
        while (*p && *p != ':' && *p != ',') p++;
    }
    bool mono = dtwm_ui_font_family_is_mono(fam);
    if (!strcasecmp(fam, "sans") || !strcasecmp(fam, "sans-serif") || !strcasecmp(fam, "sans serif")) {
        snprintf(out->family, sizeof(out->family), "%s", DTWM_UI_FONT_SANS);
    } else if (mono && (!strcasecmp(fam, "mono") || !strcasecmp(fam, "monospace"))) {
        snprintf(out->family, sizeof(out->family), "%s", DTWM_UI_FONT_MONO);
    } else {
        snprintf(out->family, sizeof(out->family), "%s", fam);
    }
    out->px96 = px;
    out->bold = bold;
    return true;
}

/* Parse one font resource value: a Motif font list entry ("<font>:" or
 * "<font>=tag,..."), optionally "xft:"-prefixed.  Returns false when the
 * value names nothing usable (the caller then keeps lower-ranked values). */
static inline bool dtwm_ui_font_spec_parse(const char *value, DtwmUiFontSpec *out) {
    if (!value || !out) return false;
    while (*value && isspace((unsigned char)*value)) value++;
    if (!strncasecmp(value, "xft:", 4)) value += 4;
    char buf[256];
    size_t n = 0;
    bool xlfd = value[0] == '-';
    for (const char *p = value; *p && n + 1 < sizeof(buf); ++p) {
        /* An XLFD ends at the font list separator ':' / '=' / ','; a
         * fontconfig name keeps its ':name=value' properties. */
        if (*p == ',' || *p == '\n' || *p == '\r') break;
        if (xlfd && (*p == ':' || *p == '=')) break;
        buf[n++] = *p;
    }
    while (n > 0 && (isspace((unsigned char)buf[n - 1]) || buf[n - 1] == ':')) n--;
    buf[n] = '\0';
    if (n == 0) return false;
    DtwmUiFontSpec tmp;
    dtwm_ui_font_spec_default(&tmp);
    bool ok = xlfd ? dtwm_ui_font_parse_xlfd(buf, &tmp) : dtwm_ui_font_parse_fc(buf, &tmp);
    if (!ok) return false;
    if (tmp.px96 < 6.0) tmp.px96 = 6.0;
    if (tmp.px96 > 48.0) tmp.px96 = 48.0;
    *out = tmp;
    return true;
}

/* Scan a whole RESOURCE_MANAGER string and return the UI font the window
 * manager decorations should use.  Absent resources yield the default. */
static inline void dtwm_ui_font_spec_from_resources(const char *res, size_t len, DtwmUiFontSpec *out) {
    dtwm_ui_font_spec_default(out);
    if (!res) return;
    int best_rank = DTWM_UI_FONT_RANK_NONE;
    size_t pos = 0;
    while (pos < len) {
        size_t end = pos;
        while (end < len && res[end] != '\n' && res[end] != '\0') end++;
        const char *line = res + pos;
        size_t llen = end - pos;
        pos = end + 1;
        while (llen > 0 && isspace((unsigned char)*line)) {
            line++;
            llen--;
        }
        if (llen == 0 || line[0] == '!' || line[0] == '#') continue;
        const char *colon = memchr(line, ':', llen);
        if (!colon) continue;
        int rank = dtwm_ui_font_resource_rank(line, (size_t)(colon - line));
        if (rank < best_rank || rank == DTWM_UI_FONT_RANK_NONE) continue;
        char val[256];
        size_t vlen = llen - (size_t)(colon + 1 - line);
        if (vlen >= sizeof(val)) vlen = sizeof(val) - 1;
        memcpy(val, colon + 1, vlen);
        val[vlen] = '\0';
        DtwmUiFontSpec cand;
        if (dtwm_ui_font_spec_parse(val, &cand)) {
            *out = cand;
            best_rank = rank;
        }
    }
}

#endif /* DTWM_CDE_UI_FONT_H */
