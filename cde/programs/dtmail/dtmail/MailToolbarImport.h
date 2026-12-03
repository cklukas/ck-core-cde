/*
 * CDE - Common Desktop Environment
 *
 * These libraries and programs are free software; you can
 * redistribute them and/or modify them under the terms of the GNU
 * Lesser General Public License as published by the Free Software
 * Foundation; either version 2 of the License, or (at your option)
 * any later version.
 *
 * These libraries and programs are distributed in the hope that
 * they will be useful, but WITHOUT ANY WARRANTY; without even the
 * implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR
 * PURPOSE. See the GNU Lesser General Public License for more
 * details.
 */

/*
 * MailToolbarImport.h -- toolkit-free mapping of the Solaris-era
 * ~/.mailrc toolbar variables onto the Mailer's toolbar item ids.
 *
 * Older Mailers stored the toolbar as
 *     set toolbarcommands="delete next previous reply forward ..."
 *     set toolbarusetext
 * The Mailer imports these once, when ~/.dt/toolbars/dtmail.conf has no
 * items= line for the main window yet.  Unknown names are skipped; every
 * id appears at most once.  Kept header-only so the unit test needs no X.
 */
#ifndef DTMAIL_TOOLBAR_IMPORT_H
#define DTMAIL_TOOLBAR_IMPORT_H

#include <ctype.h>
#include <string.h>

/* Map one old command name (case-insensitive) to a catalogue id, or
 * return NULL when the Mailer has no matching toolbar item. */
static inline const char *
dtmail_toolbar_import_name(const char *name)
{
    static const struct { const char *old_name; const char *id; } map[] = {
        { "compose",     "compose" },
        { "new",         "compose" },
        { "newmessage",  "compose" },
        { "reply",       "reply" },
        { "replysender", "reply" },
        { "replyall",    "replyAll" },
        { "forward",     "forward" },
        { "delete",      "delete" },
        { "undelete",    "undelete" },
        { "print",       "print" },
        { "next",        "nextMessage" },
        { "previous",    "previousMessage" },
        { "prev",        "previousMessage" },
        { "separator",   "separator" },
    };
    if (!name || !name[0])
        return NULL;
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        const char *a = name, *b = map[i].old_name;
        while (*a && *b && tolower((unsigned char)*a) == *b) {
            a++;
            b++;
        }
        if (!*a && !*b)
            return map[i].id;
    }
    return NULL;
}

/* Split `value` at blanks, commas, colons and semicolons and map every
 * word.  Writes at most `max` ids (static strings) to `out` and returns
 * the count.  Duplicate command ids and leading, trailing or repeated
 * separators are dropped. */
static inline int
dtmail_toolbar_import_commands(const char *value, const char **out, int max)
{
    int n = 0;
    const char *p = value;
    if (!value || !out || max <= 0)
        return 0;
    while (*p && n < max) {
        char word[32];
        size_t len = 0;
        while (*p && (isspace((unsigned char)*p) || *p == ',' || *p == ':' ||
                      *p == ';' || *p == '"' || *p == '\''))
            p++;
        if (!*p)
            break;
        while (*p && !isspace((unsigned char)*p) && *p != ',' && *p != ':' &&
               *p != ';' && *p != '"' && *p != '\'') {
            if (len + 1 < sizeof(word))
                word[len++] = *p;
            p++;
        }
        word[len] = '\0';
        const char *id = dtmail_toolbar_import_name(word);
        if (!id)
            continue;
        if (strcmp(id, "separator") == 0) {
            if (n == 0 || strcmp(out[n - 1], "separator") == 0)
                continue;
        } else {
            int dup = 0;
            for (int i = 0; i < n; i++)
                if (strcmp(out[i], id) == 0)
                    dup = 1;
            if (dup)
                continue;
        }
        out[n++] = id;
    }
    while (n > 0 && strcmp(out[n - 1], "separator") == 0)
        n--;
    return n;
}

#endif /* DTMAIL_TOOLBAR_IMPORT_H */
