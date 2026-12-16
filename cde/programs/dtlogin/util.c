/*
 * CDE - Common Desktop Environment
 *
 * Copyright (c) 1993-2012, The Open Group. All rights reserved.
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
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with these libraries and programs; if not, write
 * to the Free Software Foundation, Inc., 51 Franklin Street, Fifth
 * Floor, Boston, MA 02110-1301 USA
 */
/* (c) Copyright 1997 The Open Group */
/*                                                                      *
 * (c) Copyright 1993, 1994 Hewlett-Packard Company                     *
 * (c) Copyright 1993, 1994 International Business Machines Corp.       *
 * (c) Copyright 1993, 1994 Sun Microsystems, Inc.                      *
 * (c) Copyright 1993, 1994 Novell, Inc.                                *
 */
/*
 * xdm - display manager daemon
 *
 * $TOG: util.c /main/15 1998/04/06 13:22:20 mgreess $
 *
 * Copyright 1988 Massachusetts Institute of Technology
 *
 * Permission to use, copy, modify, and distribute this software and its
 * documentation for any purpose and without fee is hereby granted, provided
 * that the above copyright notice appear in all copies and that both that
 * copyright notice and this permission notice appear in supporting
 * documentation, and that the name of M.I.T. not be used in advertising or
 * publicity pertaining to distribution of the software without specific,
 * written prior permission.  M.I.T. makes no representations about the
 * suitability of this software for any purpose.  It is provided "as is"
 * without express or implied warranty.
 *
 * Author:  Keith Packard, MIT X Consortium
 */

/*
 * util.c
 *
 * various utility routines
 */


#include <Dt/DtSigP.h>
#include    <sys/stat.h>
#include    <setjmp.h>
#include    <pthread.h>
#include    <time.h>
#include    <string.h>
#include    <stdint.h>
#include    <dirent.h>
#include    <Dt/MsgCatP.h>
#include    <X11/Xutil.h>
#include    <X11/Intrinsic.h>
#include    <X11/StringDefs.h>
#include    <X11/Xmu/SysUtil.h>
#include    <Dt/HourGlass.h>
#include   <signal.h>

# include	"dm.h"
# include	"vgmsg.h"
nl_catd		nl_fd = (nl_catd)-1;	/* message catalog file descriptor */

#if !defined(NL_CAT_LOCALE)
#define NL_CAT_LOCALE 0
#endif

#if !defined (ENABLE_DYNAMIC_LANGLIST)
char    languageList[LANGLISTSIZE];     /* global list of languages     */
#endif /* ENABLE_DYNAMIC_LANGLIST */

/***************************************************************************
 *
 *  Local procedure declarations
 *
 ***************************************************************************/

static char * makeEnv(
                        char *name,
                        char *value) ;

static SIGVAL MakeLangAbort(
			int arg	);

static int MatchesFileSuffix(const char *filename, const char *suffix);

static void   ScanNLSDir(
			char * dirname );

/********    End Local Function Declarations    ********/


/***************************************************************************
 *
 *  ReadCatalog
 *
 *  read a string from the message catalog
 ***************************************************************************/

unsigned char *
ReadCatalog( int set_num, int msg_num, char *def_str )
{
    static Bool alreadyopen = False;

    if (alreadyopen == False)
    {
      char *curNlsPath, *newNlsPath;
      size_t newNlsPathLen;

      alreadyopen = True;

     /*
      * Desktop message catalogs are in DT directory, so append desktop
      * search paths to current NLSPATH.
      */
      #define NLS_PATH_STRING  CDE_INSTALLATION_TOP "/nls/msg/%L/%N.cat:" \
                         CDE_INSTALLATION_TOP "/lib/nls/msg/%L/%N.cat:" \
                         CDE_INSTALLATION_TOP "/lib/nls/msg/%l/%t/%c/%N.cat:" \
                         CDE_INSTALLATION_TOP "/lib/nls/msg/%l/%c/%N.cat"

      curNlsPath = getenv("NLSPATH");
      if (curNlsPath && strlen(curNlsPath) == 0)
      {
        curNlsPath = nullptr;
      }

     /*
      * 7 is "NLSPATH"
      * 1 is "="
      * <length of NLS_PATH_STRING>
      * 1 for null byte
      */
      newNlsPathLen = 7 + 1 + strlen(NLS_PATH_STRING) + 1;

      if (curNlsPath != nullptr)
      {
       /*
        * 1 is ":"
        * <length of curNlsPath>
        */
        size_t length = strlen(curNlsPath);
        if (length > SIZE_MAX - newNlsPathLen - 1)
          newNlsPathLen = 0;
        else
          newNlsPathLen += length + 1;
      }

      newNlsPath = newNlsPathLen ? malloc(newNlsPathLen) : nullptr;

      if (newNlsPath)
      {
        if (curNlsPath)
          snprintf(newNlsPath, newNlsPathLen, "NLSPATH=%s:%s", curNlsPath, NLS_PATH_STRING);
        else
          snprintf(newNlsPath, newNlsPathLen, "NLSPATH=%s", NLS_PATH_STRING);
        /* putenv retains storage only on success. Catalog fallback remains
         * usable even when extending the search path runs out of memory.
         */
        if (putenv(newNlsPath) != 0)
          free(newNlsPath);
      }

     /*
      * Open message catalog. Note, if invalid descriptor returned (ie
      * msg catalog could not be opened), subsequent call to catgets() using
      * that descriptor will return 'def_str'.
      */
      nl_fd = CATOPEN("dtlogin", NL_CAT_LOCALE);
    }

    return ((unsigned char *) CATGETS(nl_fd, set_num, msg_num, def_str));
}

void
printEnv( char **e )
{
	if (!e) return;
	while (*e)
		Debug ("    %s\n", *e++);
}

static int
EnvAllocationSize(size_t nameLength, size_t valueLength, size_t *size)
{
    if (nameLength > SIZE_MAX - 2 || valueLength > SIZE_MAX - nameLength - 2)
        return 0;
    *size = nameLength + valueLength + 2;
    return 1;
}

static char *
makeEnv( char *name, char *value )
{
	char	*result;
	size_t size;

	if (!name || !value || !EnvAllocationSize(strlen(name), strlen(value), &size))
	    return nullptr;
	result = malloc (size);
	if (!result) {
		LogOutOfMem(
		  ReadCatalog(MC_LOG_SET,MC_LOG_MAKEENV,MC_DEF_LOG_MAKEENV));
		return 0;
	}

        if (*value) {
	           snprintf (result, size, "%s=%s", name, value);
        }
        else {
                snprintf (result, size, "%s", name);
        }

	return result;
}

char *
getEnv( char **e, char *name )
{
    size_t l;
    if (!e || !name) return nullptr;
    l = strlen(name);

    while (*e) {
	if (strlen (*e) > l &&
	    !strncmp (*e, name, l) &&
	    (*e)[l] == '=')
	  return (*e) + l + 1;

	++e;
    }
    return 0;
}

char **
setEnv( char **e, char *name, char *value )
{
    char	**new, **old;
    char	*newe;
    size_t envsize, l;

    if (!name || !*name || !value || strchr(name, '='))
        return e;
    l = strlen (name);
    newe = makeEnv (name, value);
    if (!newe) {
	LogOutOfMem(ReadCatalog(MC_LOG_SET,MC_LOG_SETENV,MC_DEF_LOG_SETENV));
	return e;
    }
    if (e) {
	for (old = e; *old; old++)
	    if (strlen (*old) > l &&
		!strncmp (*old, name, l) &&
		(*old)[l] == '=')
	      break;

	if (*old) {
		free (*old);
		*old = newe;
		return e;
	}
	envsize = old - e;
	if (envsize > SIZE_MAX / sizeof(char *) - 2) {
	    free(newe);
	    return e;
	}
	new = (char **)
	      realloc((char *) e, (envsize + 2) * sizeof (char *));
    } else {
	envsize = 0;
	new = (char **) malloc (2 * sizeof (char *));
    }
    if (!new) {
	LogOutOfMem(ReadCatalog(MC_LOG_SET,MC_LOG_SETENV,MC_DEF_LOG_SETENV));
	free (newe);
	return e;
    }
    new[envsize] = newe;
    new[envsize+1] = 0;
    return new;
}

void
freeEnv (char **env)
{
    char    **e;

    if (env)
    {
        for (e = env; *e; e++)
            free (*e);
        free (env);
    }
}

# define isblank(c)	((c) == ' ' || c == '\t')

int
appendArg(char ***argv, const char *word)
{
    char **result;
    size_t count = 0;
    int savedErrno;
    if (!argv || !word) {
	errno = EINVAL;
	return 0;
    }
    while (*argv && (*argv)[count]) ++count;
    if (count > SIZE_MAX / sizeof(char *) - 2) {
	errno = EOVERFLOW;
	return 0;
    }
    result = malloc((count + 2) * sizeof(char *));
    if (!result) goto failed;
    result[count] = strdup(word);
    if (!result[count]) {
	savedErrno = errno;
	free(result);
	errno = savedErrno;
	goto failed;
    }
    if (count) memcpy(result, *argv, count * sizeof(char *));
    result[count + 1] = nullptr;
    free(*argv);
    *argv = result;
    return 1;
failed:
    savedErrno = errno ? errno : ENOMEM;
    LogOutOfMem(ReadCatalog(MC_LOG_SET,MC_LOG_PARSEARGS,MC_DEF_LOG_PARSEARGS));
    errno = savedErrno;
    return 0;
}

int
parseArgs(char ***argv, const char *string)
{
    char **result;
    const char *word, *cursor;
    size_t original = 0, added = 0, used;
    int savedErrno;

    if (!argv || !string) {
	errno = EINVAL;
	return 0;
    }
    while (*argv && (*argv)[original])
	++original;
    cursor = string;
    while (*cursor) {
	while (isblank(*cursor)) ++cursor;
	if (!*cursor) break;
	++added;
	while (*cursor && !isblank(*cursor)) ++cursor;
    }
    if (original > SIZE_MAX / sizeof(char *) - 1 ||
	added > SIZE_MAX / sizeof(char *) - original - 1) {
	errno = EOVERFLOW;
	return 0;
    }
    result = malloc((original + added + 1) * sizeof(char *));
    if (!result) goto failed;
    if (original) memcpy(result, *argv, original * sizeof(char *));
    used = original;
    cursor = string;
    while (*cursor) {
	while (isblank(*cursor)) ++cursor;
	if (!*cursor) break;
	word = cursor;
	while (*cursor && !isblank(*cursor)) ++cursor;
	result[used] = malloc((size_t)(cursor - word) + 1);
	if (!result[used]) {
	    while (used > original) free(result[--used]);
	    free(result);
	    goto failed;
	}
	memcpy(result[used], word, cursor - word);
	result[used++][cursor - word] = '\0';
    }
    result[used] = nullptr;
    free(*argv);
    *argv = result;
    return 1;

failed:
    savedErrno = errno ? errno : ENOMEM;
    LogOutOfMem(ReadCatalog(MC_LOG_SET,MC_LOG_PARSEARGS,MC_DEF_LOG_PARSEARGS));
    errno = savedErrno;
    return 0;
}

void
CleanUpChild( void )
{
/*
 *  On i386/i486 platforms setprrp() functions causes the mouse not
 *  to work.  Since in the daemon mode the parent daemon has already
 *  executed a setpgrp it is a process and session leader. Since it
 *  has also gotten rid of the controlling terminal there is no great
 *  harm in not making the sub-daemons as leaders.
 */
#if defined (SYSV) || defined (SVR4) || defined(__linux__)
	setpgrp ();
#else
	setpgrp (0, getpid ());
	sigsetmask (0);
#endif
#ifdef SIGCHLD
	(void) _DtSignal(SIGCHLD, SIG_DFL);
#endif
	(void) _DtSignal(SIGTERM, SIG_DFL);
	(void) _DtSignal(SIGPIPE, SIG_DFL);
	(void) _DtSignal(SIGALRM, SIG_DFL);
	(void) _DtSignal(SIGHUP, SIG_DFL);
	CloseOnFork ();
}

char * *
parseEnv( char **e, char *string )
{

    char *s1, *s2, *t1, *t2, *state;

    if (!string)
        return e;
    s1 = s2 = strdup(string);
    if (!s2)
        return e;

    while ((t1 = strtok_r(s1," \t", &state)) != nullptr ) {
	if ( (t2 = strchr(t1,'=')) != nullptr ) {
	    *t2++ = '\0';
	    e = setEnv(e, t1, t2);
	}

	s1 = nullptr;
    }

    free(s2);
    return (e);
}

/*************************************<->*************************************
 *
 *  void SetHourGlassCursor
 *
 *
 *  Description:
 *  -----------
 *  sets the window cursor to an hourglass
 *
 *
 *  Inputs:
 *  ------
 *  dpy	= display
 *  w   = window
 *
 *  Outputs:
 *  -------
 *  None
 *
 *  Comments:
 *  --------
 *  None. (None doesn't count as a comment)
 *
 *************************************<->***********************************/

void
SetHourGlassCursor( Display *dpy, Window w )
{
    Cursor	cursor;

    XUndefineCursor(dpy, w);

    cursor = _DtGetHourGlassCursor(dpy);

    XDefineCursor(dpy, w, cursor);
    XFreeCursor(dpy, cursor);
    XFlush(dpy);
}

#if !defined (ENABLE_DYNAMIC_LANGLIST)
/***************************************************************************
 *
 *  MakeLangList
 *
 *  Generate the list of languages installed on the host.
 *  Result is stored the global array "languageList"
 *
 ***************************************************************************/

#define DELIM		" \t"   /* delimiters in language list		   */

/*
 * The scan of the NLS directory is given langListTimeout seconds.  The time is
 * looked at between the entries of the directory; there is no timer signal.
 */
static time_t	scanDeadline;		/* 0: no limit */
static int	scanTimedOut;

static int
ScanExpired( void )
{
    if (scanDeadline && !scanTimedOut && time (0) > scanDeadline)
	scanTimedOut = 1;
    return scanTimedOut;
}

#ifndef DEF_NLS_DIR_TEST
static void ScanSystemLocales( void );
#endif

void
MakeLangList( void )
{
    int i, j;

    char        *lang[500];             /* sort list for languages         */
    int         nlang;                  /* total number of languages       */
    char        *p, *s;
    char        *savelist;
    size_t      used;

    /*
     *  build language list from set of languages installed on the host...
     *  Wrap a timer around it so it doesn't hang things up too long.
     *  langListTimeout resource  by default is 30 seconds to scan NLS dir.
     */

    snprintf(languageList, sizeof languageList, "C");

    scanTimedOut = 0;
    scanDeadline = langListTimeout > 0 ? time (0) + langListTimeout : 0;
    ScanNLSDir(DEF_NLS_DIR);
#ifndef DEF_NLS_DIR_TEST
    if (!ScanExpired())
        ScanSystemLocales();
#endif
    if (scanTimedOut) {
        LogError(ReadCatalog(MC_LOG_SET,MC_LOG_NO_SCAN,MC_DEF_LOG_NO_SCAN),
                   DEF_NLS_DIR, langListTimeout);
    }


    /*
     *  sort the list to eliminate duplicates and replace in global array...
     */

    p = savelist = strdup(languageList);
    if (savelist == nullptr)
        return;		/* the list stays as it was scanned, unsorted */
    nlang = 0;

    while ( (s = strtok(p, DELIM)) != nullptr ) {

        /* the sort array holds 500 languages */
        if ( nlang >= (int)(sizeof(lang) / sizeof(lang[0])) - 1 )
            break;

        if ( nlang == 0 ) {
            lang[0] = s;
            lang[++nlang] = 0;
            p = nullptr;
            continue;
        }

        for (i = nlang; i > 0 && strcmp(s,lang[i-1]) < 0; i--);

        if (i==0 || strcmp(s,lang[i-1]) != 0 ) {
            for (j = nlang; j > i; j--)
                lang[j] = lang[j-1];

            lang[i] = s;
            lang[++nlang] = 0;
        }

        p = nullptr;
    }


    used = 0;
    languageList[0] = '\0';

    for ( i = 0; i < nlang; i++) {
        size_t n = strlen(lang[i]);

        if (n + 1 >= sizeof languageList - used)
            break;
        memcpy(languageList + used, lang[i], n);
        used += n;
        languageList[used++] = ' ';
        languageList[used] = '\0';
    }

    free(savelist);

}


static int
MatchesFileSuffix(const char *filename, const char *suffix)
{
    int		retval = 0;
#if defined(_AIX) || defined(SVR4) || defined(__linux__) || defined(CSRG_BASED)
    int		different = 1;

    /*
     * The assumption here is that the use of strrstr is
     * to determine if "dp->d_name" ends in ".cat".
     */
    if (strlen(filename) >= strlen(suffix)) {
      different = strcmp(filename + (strlen(filename) - strlen (suffix)), suffix);
    }

    return (different == 0);
#else
    return (strrstr(filename, suffix) != nullptr);
#endif
}

/* Appends " name" to the global language list; a name that does not fit is left out. */
static void
AppendLanguage(const char *name)
{
    size_t used = strlen(languageList);
    size_t n = strlen(name);

    if (n + 2 > sizeof languageList - used)
        return;
    languageList[used] = ' ';
    memcpy(languageList + used + 1, name, n + 1);
}

/***************************************************************************
 *
 *  ScanNLSDir
 *
 *  Scan a directory structure to see if it contains an installed language.
 *  If so, the name of the language is appended to a global list of languages.
 *
 *  Scan method and scan directory will vary by platform.
 *
 ***************************************************************************/


static void
ScanNLSDir(char *dirname)

#if defined(_AIX)
/*
 * Search installed locale names for AIX 3.2.5
 */
{
    DIR *dirp;
    struct dirent *dp;

    /*  Search valid locales which are locale database files in
     *  /usr/lib/nls/loc.
     *  File name is "??_??" which can be used as LANG variable.
     */
    if((dirp = opendir(dirname)) != nullptr)
    {
        while((dp = readdir(dirp)) != nullptr && !ScanExpired())
	{
            if(strlen(dp->d_name) == 5 && dp->d_name[2] == '_')
	    {
                if((int) strlen(languageList) + 7 < LANGLISTSIZE )
		{
                    AppendLanguage(dp->d_name);
                }
            }
        }
        closedir(dirp);
    }
}

#else /* !_AIX */
/*
 * Scan for installed locales on generic platform
 */
{
    DIR *dirp;
    struct dirent *dp;
    char* locale;
    char locale_path[MAXPATHLEN];
    struct stat locale_stat;
    int retval;

    /*
     * To determin the fully installed locale list, check several locations.
     */
    if(nullptr != (dirp = opendir(dirname)))
    {
        while((dp = readdir(dirp)) != nullptr && !ScanExpired())
	{
	    locale = dp->d_name;

            if ( (strcmp(dp->d_name, ".") == 0) ||
                 (strcmp(dp->d_name, "..") == 0) )
              continue;

	    if (locale[0] != '.' &&
                LANGLISTSIZE > (int) (strlen(languageList)+strlen(locale)+2))
	    {
		(void) snprintf(locale_path, MAXPATHLEN, "%s/%s",
                                dirname, locale);
	        retval = stat(locale_path, &locale_stat);

	    	if (0 == retval && S_ISDIR(locale_stat.st_mode))
		{
		    AppendLanguage(locale);
		}
            }
        }
        closedir(dirp);
    }
}

#endif

#ifndef DEF_NLS_DIR_TEST
static int
NormalizeUtf8Locale(const char *src, char *dst, size_t dst_size)
{
    const char *dot;
    const char *mod;
    size_t base_len;
    size_t mod_len;
    char codeset[16];
    size_t cs_len;
    size_t k;

    if (!src || !src[0] || !dst || dst_size == 0)
        return 0;

    dot = strchr(src, '.');
    if (!dot)
        return 0;

    mod = strchr(dot + 1, '@');
    cs_len = mod ? (size_t)(mod - (dot + 1)) : strlen(dot + 1);
    if (cs_len == 0 || cs_len >= sizeof(codeset))
        return 0;

    for (k = 0; k < cs_len; k++) {
        unsigned char c = (unsigned char)dot[1 + k];
        codeset[k] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : (char)c;
    }
    codeset[cs_len] = '\0';

    if (strcmp(codeset, "utf8") != 0 && strcmp(codeset, "utf-8") != 0)
        return 0;

    base_len = (size_t)(dot - src);
    mod_len = mod ? strlen(mod) : 0;
    if (base_len + 6 + mod_len + 1 > dst_size)
        return 0;

    memcpy(dst, src, base_len);
    memcpy(dst + base_len, ".UTF-8", 6);
    if (mod_len > 0)
        memcpy(dst + base_len + 6, mod, mod_len);
    dst[base_len + 6 + mod_len] = '\0';
    return 1;
}

static void
ScanSystemLocales(void)
{
    FILE *fp;
    char line[128];
    char norm[128];

    fp = popen("locale -a 2>/dev/null", "r");
    if (fp == nullptr)
        return;

    while (fgets(line, sizeof(line), fp) != nullptr && !ScanExpired()) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r' ||
                           line[len - 1] == ' ' || line[len - 1] == '\t'))
            line[--len] = '\0';
        if (len == 0 || strcmp(line, "C") == 0 || strcmp(line, "POSIX") == 0)
            continue;
        if (NormalizeUtf8Locale(line, norm, sizeof(norm)))
            AppendLanguage(norm);
    }

    pclose(fp);
}
#endif /* !DEF_NLS_DIR_TEST */

#endif /* ENABLE_DYNAMIC_LANGLIST */

static void
NormalizeLocaleCodeset(const char *src, char *dst, size_t dst_size)
{
    const char *dot;
    const char *mod;
    size_t base_len;
    size_t mod_len;
    char codeset[16];
    size_t cs_len;
    size_t k;

    if (!src || !dst || dst_size == 0)
        return;

    dot = strchr(src, '.');
    if (dot != nullptr) {
        mod = strchr(dot + 1, '@');
        cs_len = mod ? (size_t)(mod - (dot + 1)) : strlen(dot + 1);
        if (cs_len > 0 && cs_len < sizeof(codeset)) {
            for (k = 0; k < cs_len; k++) {
                unsigned char c = (unsigned char)dot[1 + k];
                codeset[k] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : (char)c;
            }
            codeset[cs_len] = '\0';
            if (strcmp(codeset, "utf8") == 0 || strcmp(codeset, "utf-8") == 0) {
                base_len = (size_t)(dot - src);
                mod_len = mod ? strlen(mod) : 0;
                if (base_len + 6 + mod_len + 1 <= dst_size) {
                    memcpy(dst, src, base_len);
                    memcpy(dst + base_len, ".UTF-8", 6);
                    if (mod_len > 0)
                        memcpy(dst + base_len + 6, mod, mod_len);
                    dst[base_len + 6 + mod_len] = '\0';
                    return;
                }
            }
        }
    }

    snprintf(dst, dst_size, "%s", src);
}

static int
ReadLangFromFile(const char *path, char *out, size_t out_size)
{
    FILE *file;
    char lineBuf[256];

    file = fopen(path, "r");
    if (file == nullptr)
        return 0;

    while (fgets(lineBuf, sizeof(lineBuf), file) != nullptr) {
        char *p = lineBuf;
        size_t len;

        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '\0' || *p == '#' || *p == '\n')
            continue;
        if (strncmp(p, "export", 6) == 0 && (p[6] == ' ' || p[6] == '\t')) {
            p += 6;
            while (*p == ' ' || *p == '\t')
                p++;
        }
        if (strncmp(p, "LANG=", 5) != 0)
            continue;
        p += 5;
        len = strlen(p);
        while (len > 0 && (p[len - 1] == '\n' || p[len - 1] == '\r' ||
                           p[len - 1] == ' ' || p[len - 1] == '\t'))
            p[--len] = '\0';
        if (len >= 2 && ((p[0] == '"' && p[len - 1] == '"') ||
                         (p[0] == '\'' && p[len - 1] == '\''))) {
            p++;
            len -= 2;
            p[len] = '\0';
        }
        if (len > 0 && strcmp(p, "C") != 0 && strcmp(p, "POSIX") != 0) {
            snprintf(out, out_size, "%s", p);
            fclose(file);
            return 1;
        }
    }

    fclose(file);
    return 0;
}

/* Determine the default language for a display when Dtlogin*language is not set.
 * Checks LANG, then system locale configuration files, and falls back to
 * en_US.UTF-8 rather than legacy 7-bit "C".
 */
void
SetDefaultLanguage(struct display *d)
{
    static const char *const localeFiles[] = {
        "/etc/locale.conf",
        "/etc/default/locale",
        "/etc/environment",
        nullptr
    };
    const char *envLang;
    char rawLang[LANGUAGESIZE + 1];
    char resolved[LANGUAGESIZE + 1];
    int found = 0;
    int idx;

    if (d == nullptr || d->language == nullptr)
        return;

    envLang = getenv("LANG");
    if (envLang != nullptr && envLang[0] != '\0' &&
        strcmp(envLang, "C") != 0 && strcmp(envLang, "POSIX") != 0) {
        snprintf(rawLang, sizeof(rawLang), "%s", envLang);
        found = 1;
    }

    for (idx = 0; !found && localeFiles[idx] != nullptr; idx++) {
        if (ReadLangFromFile(localeFiles[idx], rawLang, sizeof(rawLang)))
            found = 1;
    }

    if (!found)
        snprintf(rawLang, sizeof(rawLang), "en_US.UTF-8");

    NormalizeLocaleCodeset(rawLang, resolved, sizeof(resolved));

#ifdef _AIX
    if (strcmp(resolved, "En_JP") == 0)
        snprintf(d->language, LANGUAGESIZE + 1, "Ja_JP");
    else if (strcmp(resolved, "en_JP") == 0)
        snprintf(d->language, LANGUAGESIZE + 1, "ja_JP");
    else if (strcmp(resolved, "en_KR") == 0)
        snprintf(d->language, LANGUAGESIZE + 1, "ko_KR");
    else if (strcmp(resolved, "en_TW") == 0)
        snprintf(d->language, LANGUAGESIZE + 1, "zh_TW");
    else
        snprintf(d->language, LANGUAGESIZE + 1, "%s", resolved);
#else
    snprintf(d->language, LANGUAGESIZE + 1, "%s", resolved);
#endif
}

static int
LangListContains(const char *list, const char *target)
{
    char copy[LANGLISTSIZE];
    char *tok;
    char *saveptr = nullptr;

    if (!list || !list[0] || !target || !target[0])
        return 0;

    snprintf(copy, sizeof(copy), "%s", list);
    for (tok = strtok_r(copy, DELIM, &saveptr);
         tok != nullptr;
         tok = strtok_r(nullptr, DELIM, &saveptr)) {
        if (strcmp(tok, target) == 0)
            return 1;
    }
    return 0;
}

char **
setLang( struct display *d, char **env , char *langptr)
{
    char  langlist[LANGLISTSIZE];
    const char *fallback = "en_US.UTF-8";

    if (nullptr != langptr)
      Debug("setLang():  langlist = %s\n", langptr);
    else
      Debug("setLang():  langlist = NULL\n");

    if (langptr)
      snprintf(langlist, sizeof(langlist), "%s", langptr);
    else {
      char *env_ll = getEnv(env, "LANGLIST");
      snprintf(langlist, sizeof(langlist), "%s", env_ll ? env_ll : "");
    }

    if (d != nullptr && d->language != nullptr && d->language[0] &&
        LangListContains(langlist, d->language)) {
        env = setEnv(env, "LANG", d->language);
        return env;
    }

    if (langlist[0] != '\0') {
        if (LangListContains(langlist, "en_US.UTF-8"))
            fallback = "en_US.UTF-8";
        else if (LangListContains(langlist, "C.UTF-8"))
            fallback = "C.UTF-8";
        else
            fallback = "C";
    }

    env = setEnv(env, "LANG", (char *)fallback);
    if (d != nullptr && d->language != nullptr)
        snprintf(d->language, LANGUAGESIZE + 1, "%s", fallback);
    return env;
}

static char localHostbuf[256];
static int  gotLocalHostname;

char *
localHostname (void)
{
    if (!gotLocalHostname)
    {
        XmuGetHostname (localHostbuf, sizeof (localHostbuf) - 1);
        gotLocalHostname = 1;
    }
    return localHostbuf;
}
