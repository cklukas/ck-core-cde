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
/* $XConsortium: widget.c /main/4 1995/11/01 15:57:40 rswiston $ */

/*	Copyright (c) 1991, 1992 UNIX System Laboratories, Inc. */
/*	All Rights Reserved     */

/*	THIS IS UNPUBLISHED PROPRIETARY SOURCE CODE OF          */
/*	UNIX System Laboratories, Inc.			        */
/*	The copyright notice above does not evidence any        */
/*	actual or intended publication of such source code.     */

#include "name.h"
#include "shell.h"
#undef access
#include <X11/Xauth.h>
#include <string.h>
#include <dlfcn.h>
#include <X11/Intrinsic.h>
#include <X11/IntrinsicP.h>
#include <X11/Shell.h>
#include <X11/StringDefs.h>
#include <Xm/Xm.h>
#include <Xm/XmStrDefs.h>
#include <Xm/DialogS.h>
#include "stdio.h"
#include "dtksh.h"
#include "xmksh.h"
#include "dtkcmds.h"
#include "xmcvt.h"
#include "widget.h"
#include "extra.h"
#include "xmwidgets.h"
#include "msgs.h"

char *
DtkStrDup(const char *string)
{
	if (string == nullptr)
		return nullptr;
	size_t size = strlen(string) + 1;
	return (char *)memcpy(XtMalloc(size), string, size);
}

/* values for the flags field of the W array */

#define WIDGETALLOC		16	/* Will realloc the widget array in this increment */

wtab_t **W = nullptr;
int NumW = 0;
int MaxW = 0;
int Wtab_free = 0;	/* A count of how many table entries have been freed */


/* CONSTANTS */
char str_0123456789[] = "0123456789";

static Dt_t *Wclasses;

/* The dictionaries index existing records and allocate their own links. */
static Dtdisc_t class_keys = { .key = offsetof(classtab_t, cname), .size = -1, .link = -1 };
static Dtdisc_t resource_keys = { .key = offsetof(XtResource, resource_name), .size = -1, .link = -1 };

static Dt_t *
widget_dictionary(Dtdisc_t *keys)
{
    Dt_t *table = dtopen(keys, Dtoset);
    if (!table)
        XtError("dtksh cannot allocate widget dictionary");
    return table;
}




static void fixupresources( 
                        Dt_t *res,
                        resfixup_t *fixups) ;
static void _pr_class( 
                        classtab_t *c) ;
static void _pr_resource_list( 
                        XtResource *res) ;
static void _pr_resource( 
                        classtab_t *c,
                        wtab_t *w) ;
static char * getname( 
                        wtab_t *w,
                        char *buf,
                        int max) ;
static void pr_widinfo( 
                        wtab_t *w) ;
static void pr_widheader( void ) ;



void
init_widgets( void )
{
	int i, n = 0;
	wtab_t *wentries;
        char * errmsg;
        char * errhdr;

	if (C[0].class != nullptr)
		return;

	toolkit_init_widgets();

        Wclasses = widget_dictionary(&class_keys);

	for (i = 0; C[i].cname != nullptr; i++) {
                if (dtinstall(Wclasses, &C[i]) == nullptr)
                {
                         errhdr = DtkStrDup(GetSharedMsg(DTKSH_ERROR));
                         errmsg = DtkStrDup(GETMESSAGE(
                                 "Internal hash table failure during widget class initialization; exiting"));
                         printerr(errhdr, errmsg, nullptr);
                         free(errhdr);
                         free(errmsg);
			 exit(1);
		}
	}

	/*
	 * The array of widget records starts out big enough to
	 * hold WIDGETALLOC widgets, and will grow in increments
	 * of WIDGETALLOC as it overflows.
	 */
	W = (wtab_t **)XtCalloc(WIDGETALLOC, sizeof(wtab_t *));
	wentries = (wtab_t *)XtCalloc(WIDGETALLOC, sizeof(wtab_t));
	for (i = 0; i < WIDGETALLOC; i++)
        {
		W[i] = &wentries[i];
                wentries[i].type = TAB_EMPTY;
        }
	MaxW = WIDGETALLOC;
}

classtab_t *
dtksh_lookup_class(const char *name)
{
        return Wclasses ? dtmatch(Wclasses, name) : nullptr;
}

/*
 * string to widgetclass
 */

classtab_t *
str_to_class(
        char *arg0,
        char *s )
{
   int i, j, n;
   Widget w;
   classtab_t *ret;
   char * errhdr;
   char * errmsg;
   Cardinal numBlocks;
   XmSecondaryResourceData * blockArray;

   /*
    * If it looks like a handle, look it up and return the
    * class of the widget associated with the handle.
    */
   if (s[0] == 'W' && strspn(&s[1], str_0123456789) == strlen(&s[1])) 
   {
      wtab_t *w = str_to_wtab(arg0, s);
      if (w != nullptr)
         return(w->wclass);
   }

   if ((ret = dtksh_lookup_class(s)) != nullptr)
   {
      if (ret->res == nullptr) 
      {
         XtResourceList resources;
         Cardinal numresources;

         /* First reference of a given widget class
          * Automatically causes that widget class to
          * be initialized, it's resources read and
          * hashed.
          */
         ret->res = widget_dictionary(&resource_keys);

         /*
          * Have to force the class init
          * of this widget to execute, else we won't
          * get a complete list of resources, and any
          * converters added by this widget won't be
          * available.
          */
         XtInitializeWidgetClass(ret->class);

         XtGetResourceList(ret->class, &resources, &numresources);
         for (i = 0; (Cardinal)i < numresources; i++) 
         {
            if (dtinstall(ret->res, &resources[i]) == nullptr)
            {
               errhdr = DtkStrDup(GetSharedMsg(DTKSH_ERROR));
               errmsg=DtkStrDup(GetSharedMsg( DT_HASHING_FAILURE));
               printerrf(errhdr, errmsg, resources[i].resource_name,
                         ret->cname, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
               free(errhdr);
               free(errmsg);
            } 
         }

         /* Load any of Motif's secondary resources */
         /*
          * The following is a special hack to work around a Motif bug
          * (which has been reported).  DialogShell is a grandchild class of
          * VendorShell, which defines secondary resources.  DialogShell is 
          * also a child class of TransientShell.  Secondary resource
          * information is contained within extension records, which the
          * TransientShell class knows nothing about, thus preventing
          * XmGetSecondaryResourceData from getting any secondary resources
          * further up the inheritance chain.
          */
         if (ret->class == xmDialogShellWidgetClass)
         {
            numBlocks = XmGetSecondaryResourceData(vendorShellWidgetClass, 
                                                   &blockArray);
         }
         else
            numBlocks = XmGetSecondaryResourceData(ret->class, &blockArray);

         if (numBlocks > 0)
         {
            for (i = 0; (Cardinal)i < numBlocks; i++)
            {
               for (j = 0; (Cardinal)j < blockArray[i]->num_resources; j++)
               {
                  if (dtinstall(ret->res, &blockArray[i]->resources[j]) == nullptr)
                  {
                     errhdr = DtkStrDup(GetSharedMsg(DTKSH_ERROR));
                     errmsg=DtkStrDup(GetSharedMsg( DT_HASHING_FAILURE));
                     printerrf(errhdr, errmsg, 
                               blockArray[i]->resources[j].resource_name,
                               ret->cname, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
                     free(errhdr);
                     free(errmsg);
                  } 
               }
               /*
                * We can't free up the actual array of resources, since we
                * hashed a reference to the entries into our resource hash
                * table:
                * XtFree((char *)blockArray[i]->resources); 
                */
               XtFree((char *)blockArray[i]);
            }
         }

         /* Perform any special resource fixing up */
         fixupresources(ret->res,
                        ret->resfix);

         /*
	  * Get constraint resources, if there are any
          */
         XtGetConstraintResourceList(ret->class, &resources, &numresources);
         if (resources != nullptr) 
         {
            ret->con = widget_dictionary(&resource_keys);
            for (i = 0; (Cardinal)i < numresources; i++) 
            {
               if (dtinstall(ret->con, &resources[i]) == nullptr)
               {
                  errhdr =DtkStrDup(GetSharedMsg(DTKSH_ERROR));
                  errmsg=DtkStrDup(GetSharedMsg(DT_HASHING_FAILURE));
                  printerrf(errhdr, errmsg, resources[i].resource_name,
                            ret->cname, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
                  free(errhdr);
                  free(errmsg);
               } 
            }
            fixupresources(ret->con,
                           ret->confix);
         } 
         else 
            ret->con = nullptr;
      }
      return(ret);
   }

   errmsg = DtkStrDup(GETMESSAGE(
                   "Could not find a widget class named '%s'"));
   printerrf(arg0, errmsg, s, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
   free(errmsg);
   return(nullptr);
}

Widget
DtkshNameToWidget(
        String s )
{
	Widget w;
	char *p;
	int len;
        char * errhdr;
        char * errmsg;

	if (s == nullptr || *s == '\0')
		return(nullptr);

	if (W == nullptr || W[0] == nullptr || W[0]->type == TAB_EMPTY ||
	    W[0]->wname == nullptr) {
		errhdr = DtkStrDup(GetSharedMsg(DT_WARNING));
                errmsg = DtkStrDup(GetSharedMsg(DT_TK_NOT_INIT));
		printerr(errhdr, errmsg, nullptr);
                free(errhdr);
                free(errmsg);
		return(nullptr);
	}
	len = strlen(W[0]->wname);
	if (strncmp(s, W[0]->wname, len) == 0) {
		if (s[len] == '\0')
			return(Toplevel);
		if (s[len] == '.')
			return(XtNameToWidget(Toplevel, &s[len+1]));
	}
	return(nullptr);
}

/*
 * Take a character string and translate it into a wtab_t.
 * The string should be of the form: W<num>.  The <num> must
 * point to a valid index in the W array.
 *
 * If the name is not of the correct form, we use XtNameToWidget
 * to try to convert the name to a widget id.
 */

wtab_t *
str_to_wtab(
        char *arg0,
        char *v )
{
	int index, len;
        char * errmsg;

	if (v == nullptr || strcmp(v, "NULL") == 0)
		return(nullptr);

	if (v[0] != 'W' || (len = strlen(v)) < 2 ||
		strspn(&v[1], str_0123456789) != (size_t)(len - 1)) {
		Widget wid;

		if ((wid = DtkshNameToWidget(v)) == nullptr) {
			if (arg0)
                        {
                                errmsg = DtkStrDup(GETMESSAGE(
                                  "The identifier '%s' is not a valid widget handle"));
				printerrf(arg0, errmsg, v,
                                          nullptr, nullptr, nullptr, nullptr, nullptr,
                                          nullptr, nullptr);
                                free(errmsg);
                        }
			return(nullptr);
		}

		return(widget_to_wtab(wid));
	}
	index = atoi(&v[1]);
	if (index < 0 || index >= NumW) {
		if (arg0)
                {
                        errmsg = DtkStrDup(GetSharedMsg(DT_BAD_WIDGET_HANDLE));
			printerrf(arg0, errmsg, v, nullptr,
                                  nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
                        free(errmsg);
                }
		return(nullptr);
	}
	if (W[index]->type == TAB_EMPTY && W[index]->w == nullptr) {
		if (arg0)
                {
                        errmsg = DtkStrDup(GetSharedMsg(DT_BAD_WIDGET_HANDLE));
			printerrf(arg0, errmsg, v, nullptr, nullptr,
                                  nullptr, nullptr, nullptr, nullptr, nullptr);
                        free(errmsg);
                }
		return(nullptr);
	}
	return(W[index]);
}

Widget
handle_to_widget(
        char *arg0,
        char *handle )
{
	wtab_t *w = str_to_wtab(arg0, handle);

	if (w)
		return(w->w);
	else
		return(nullptr);
}

/*
 * This function takes a widget and finds the wtab associated with it.
 * This operation is performed infrequently, for example if the user
 * gets a resource that is a widget.  So, we're just using a linear
 * search right now.  If profiling reveals this to be too slow we'll
 * have to introduce another hash table or something.
 */

wtab_t *
widget_to_wtab(
        Widget w )
{
	int i;
        char * errmsg;

	if (w == nullptr)
		return(nullptr);
	for (i = 0; i < NumW; i++) {
		if ((W[i]->type != TAB_EMPTY) && (W[i]->w == w))
			return(W[i]);
	}
	/*
	 * If we failed to find the widget id in the
	 * internal table then this was probably a widget that
	 * was created as a side effect of another widget's creation,
	 * or perhaps was created by a user-defined builtin or something.
	 * So, we'll create a new table entry for it using set_up_w().
	 * Of course, set_up_w() needs to know the widget's parent's
	 * wtab_t, which we get by recursively calling ourself.  Also,
	 * we need the widget's class.
	 */
	{
		wtab_t *pwtab;		/* parent wtab */
		WidgetClass wclass;	/* class record */
		classtab_t *class;	/* widget's class */

		if ((pwtab = widget_to_wtab(XtParent(w))) == nullptr) {
                        errmsg = DtkStrDup(GetSharedMsg(DT_NO_PARENT));
			printerr("widget_to_wtab", errmsg, nullptr);
                        free(errmsg);
			return(nullptr);
		}
		wclass = XtClass(w);
		/*
		 * Again, we have to go linear searching for this
		 * right now.
		 */
		class = nullptr;
		for (i = 0; C[i].cname != nullptr; i++) {
			if (C[i].class == wclass) {
				class = &C[i];
				break;
			}
		}
		if (class == nullptr) {
                        errmsg = DtkStrDup(GETMESSAGE(
                              "Unable to find the widget class"));
			printerr("widget_to_wtab", errmsg, nullptr);
                        free(errmsg);
			return(nullptr);
		}
		/*
		 * If this class has not been initialized, we
		 * better force it to be set up by calling
		 * str_to_class();
		 */
		if (class->res == nullptr)
			str_to_class("widget_to_wtab", class->cname);
		return(set_up_w(w, pwtab, nullptr, nullptr, class));
	}
}

void
get_new_wtab(
        wtab_t **w,
        char *name )

{
	int i;

	/*
	 * If there has been a destroywidget call, then one or more
	 * table entries may have been freed.  We might want to make
	 * a free list for this stuff someday, but for now we do a
	 * linear search for the free slot.  Most applications don't
	 * do much widget destroying anyway, so this should rarely
	 * execute and thus I'm not too dismayed by the linear search.
	 */
	i = NumW;
	if (Wtab_free > 0) {
		for (i = 0; i < NumW; i++) {
			if (W[i]->type == TAB_EMPTY) {
				Wtab_free--;
				break;
			}
		}
	}
	if (i == NumW) {
		if (NumW < MaxW) {
			i = NumW++;
		} else {
			int j;
			int oldmax = MaxW;
			wtab_t *wentries;

			MaxW += WIDGETALLOC;
			W = (wtab_t **)XtRealloc((char *)W, sizeof(wtab_t *)*MaxW);
			wentries = (wtab_t *)XtCalloc(WIDGETALLOC, sizeof(wtab_t));
			for (j = 0; j < WIDGETALLOC; j++)
                        {
				W[oldmax+j] = &wentries[j];
			        wentries[j].type = TAB_EMPTY;
                        }
			i = NumW++;
		}
	}
	sprintf(name, "W%d", i);
	*w = W[i];
	return;
}

static void
fixupresources(
        Dt_t *res,
        resfixup_t *fixups )
{
	XtResource *resource;
	int i;

	if (fixups == nullptr)
		return;

        for (i = 0; fixups[i].name != nullptr; i++) {
                resource = (XtResource *)dtmatch(res, fixups[i].name);
                /*
                 * We could be either adding a new resource or
                 * modifying an old one.
                 */
                if (resource == nullptr)
                        resource = (XtResource *)XtMalloc(sizeof(XtResource));
                /*
                 * The only fields dtksh uses are the name, class, type and
                 * size, so that's all we attempt to fix up.
                 *
                 * NOTE: THE CLASS NAME IS REQUIRED, BECAUSE IF WE ARE ADDING
                 *       A NEW RESOURCE (VERSUS REPLACING AN EXISTING ONE),
                 *       THEN THE RESOURCE ENDS UP HAVING A 'NULL' CLASS
                 *       NAME.  SINCE DtWidgetInfo DISPLAYS THE RESOURCE CLASS 
                 *       NAME, THIS TIDBIT OF USEFUL INFORMATION WOULD BE 
                 *       MISSING.
                 */
                resource->resource_name = (String)fixups[i].name;
                resource->resource_class = (String)fixups[i].class;
                resource->resource_type = (String)fixups[i].type;
                resource->resource_size = fixups[i].size;
                dtinstall(res, resource);
        }
}

/*
 * This function is currently only used to locate a widget class record,
 * as requested by a DtLoadWidget request.
 */

static void *
fsym(
        char *str,
        int lib )
{
   int i = 0;
   void * addr;

   if (liblist == nullptr)
      return (nullptr);
   while (liblist[i].dll)
   {
      if (addr = dlsym(liblist[i].dll, str))
         return(addr);
      i++;
   }

   return(0);
}


int
do_DtLoadWidget(
        int argc,
        char *argv[] )
{
   classtab_t *classtab;
   void *address;
   char * errhdr;
   char * errmsg;

   init_widgets();

   if (argc != 3) 
   {
      errmsg = DtkStrDup(GETMESSAGE(
               "Usage: DtLoadWidget widgetClassName widgetClassRecordName"));
      printerr(str_nill, errmsg, nullptr);
      free(errmsg);
      return(1);
   }

   if ((address = (void *)fsym(argv[2], -1)) == nullptr) 
   {
      errmsg = DtkStrDup(GETMESSAGE(
                    "Unable to locate a widget class record named '%s'"));
      printerrf(argv[0], errmsg,
                argv[2], nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
      free(errmsg);
      return(1);
   } 
   else 
   {
      classtab = (classtab_t *)XtMalloc(sizeof(classtab_t));
      memset(classtab, '\0', sizeof(classtab_t));
      classtab->cname = (char *)DtkStrDup(argv[1]);
      classtab->class = ((WidgetClass *)address)[0];
      if (dtinstall(Wclasses, classtab) == nullptr)
      {
         errhdr = DtkStrDup(GetSharedMsg(DTKSH_ERROR));
         errmsg= DtkStrDup(GETMESSAGE(
            "Internal hash table failure during initialization of widget class '%s'"));
         printerrf(errhdr, errmsg, classtab->cname,
                   nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
         free(errhdr);
         free(errmsg);
         return(1);
      }
   }
   return(0);
}

static void
_pr_class(
        classtab_t *c )
{
	printf("%s\n", c->cname);
}

static void
_pr_resource_list(
        XtResource *res )
{
	printf("\t%-24.24s %-24.24s %s\n", res->resource_name, res->resource_class, res->resource_type);
}

static int Show_constraint;

static void
_pr_resource(
        classtab_t *c,
        wtab_t *w )
{
        char * errmsg;
        char * errmsg2;

	if (c->res == nullptr)
		str_to_class("DtWidgetInfo", c->cname);

	if (Show_constraint && c->con == nullptr)	/* No constraint resources */
		return;

	errmsg = DtkStrDup(GETMESSAGE("\n%sRESOURCES FOR %s%s%s:\n"));
	errmsg2 = DtkStrDup(Show_constraint ? GETMESSAGE("CONSTRAINT ") :
                         str_nill);
	printf(errmsg, errmsg2,
                c->cname,
		w ? " " : str_nill, 
                w ? w->widid : str_nill);
        free(errmsg);
        free(errmsg2);

        Dt_t *primary = Show_constraint ? c->con : c->res;
        Dt_t *parent = nullptr;
        if (!Show_constraint && w && w->parent && XtIsConstraint(w->parent->w))
                parent = w->parent->wclass->con;

        /* Merge the two name-ordered lists, retaining both entries on a tie. */
        XtResource *a = primary ? dtfirst(primary) : nullptr;
        XtResource *b = parent ? dtfirst(parent) : nullptr;
        while (a || b) {
                if (!b || (a && strcmp(a->resource_name, b->resource_name) <= 0)) {
                        _pr_resource_list(a);
                        a = dtnext(primary, a);
                } else {
                        _pr_resource_list(b);
                        b = dtnext(parent, b);
                }
        }
}

static char *
getname(
        wtab_t *w,
        char *buf,
        int max )
{
	char *p;
	int len;

	/* calculate a widget's name.  Goes backwards through the
	 * list of parents, filling in the names backwards in the
	 * buffer, then returns a pointer to the start of the name
	 */
	p = &buf[max - 1];
	*p = '\0';
	for ( ; w && w->wname; w = w->parent) {
		len = strlen(w->wname);
		if ((p - buf) < len + 3) {	/* overflow! */
			p--;
			*p = '*';
			return(p);
		}
		if (p != &buf[max - 1]) {
			p--;
			*p = '.';
		}
		p -= len;
		memcpy(p, w->wname, len);
	}
	return(p);
}

static void
pr_widinfo(
        wtab_t *w )
{
	char namebuf[256];
	char *name;
	char statbuf[8];
        static char * errmsg = nullptr;
        static char * realizedStr = nullptr;
        static char * managedStr = nullptr;
        static char * sensitiveStr = nullptr;
        char * realized, * managed, * sensitive;

        if (errmsg == nullptr)
        {
	   errmsg = DtkStrDup(GETMESSAGE("%-15s %-6s %-6s %-18s %-6s %s\n"));
	   realizedStr = DtkStrDup(GETMESSAGE("R"));
	   managedStr = DtkStrDup(GETMESSAGE("M"));
	   sensitiveStr = DtkStrDup(GETMESSAGE("S"));
        }

	name = getname(w, namebuf, sizeof(namebuf));
	realized = XtIsRealized(w->w) ? realizedStr : str_nill;
	managed = XtIsManaged(w->w) ? managedStr : str_nill;
	sensitive = XtIsSensitive(w->w) ? sensitiveStr : str_nill;
	snprintf(statbuf, sizeof(statbuf), "%s%s%s", realized, managed, sensitive);

	printf(errmsg,
		w->envar,
		w->widid, 
		w->parent ? w->parent->widid : "none", 
		w->wclass->cname,
		statbuf,
		name);
}

static void
pr_widheader( void )
{
   char * errmsg;

   errmsg = DtkStrDup(GETMESSAGE(
            "ENV VARIABLE    HANDLE PARENT CLASS              STATUS NAME\n"));
   printf("%s", errmsg);
   free(errmsg);
}

/*
 * DtWidgetInfo -r [widget|class]   print resources and their types for widgets
 * DtWidgetInfo -R [widget|class]   print constraint resources for widgets
 * DtWidgetInfo -c [class]	    print info about a class
 * DtWidgetInfo -h [handle]	    print widget handles [or widget name]
 * DtWidgetInfo			    print summary info about all widgets 
 */


int
do_DtWidgetInfo(
        int argc,
        char *argv[] )
{
	int i, j;
	char buf[1024];
	wtab_t *w;
	classtab_t *c;
	int errs = 0;
        char * errmsg;

	if (C[0].class == nullptr) {
                errmsg = DtkStrDup(GetSharedMsg(DT_TK_NOT_INIT));
		printerr(argv[0], errmsg, nullptr);
                free(errmsg);
		return(1);
	}
	if (argc == 1 || argv[1][0] != '-') {
		/* Print long listing of each widget */
		pr_widheader();
		if (argc == 1) {
			for (i = 0; i < NumW; i++) {
				if (W[i]->type == TAB_EMPTY)
					continue;
				pr_widinfo(W[i]);
			}
		} else {
			for (i = 1; i < argc; i++) {
				if ((w = str_to_wtab(argv[0], argv[i])) != nullptr)
					pr_widinfo(w);
			}
		}
	} else if (argv[1][0] == '-') {
		if ((Show_constraint = strcmp(argv[1], "-r")) == 0 || 
			strcmp(argv[1], "-R") == 0) {
			/* print all the resources in each widget or class */
			if (argc == 2) {
                                for (c = dtfirst(Wclasses); c; c = dtnext(Wclasses, c))
                                        _pr_resource(c, nullptr);
				return(0);
			} else {
				for (i = 2; i < argc; i++) {
					if ((c = str_to_class(argv[0], argv[i])) != nullptr) {
						if (Show_constraint && c->con == nullptr)
							return(0);

						if (!Show_constraint && c-> res == nullptr)
							return(0);

						w = str_to_wtab(nullptr, argv[i]);
						_pr_resource(c, w);
					}
				}
			}
			return(0);
		} else if (strcmp(argv[1], "-c") == 0) {
			/*
			 * print all the available classes, or check if a
			 * class is available
			 */
			if (argc == 2) {
                                for (c = dtfirst(Wclasses); c; c = dtnext(Wclasses, c))
                                        _pr_class(c);
			} else {
				for (i = 2; i < argc; i++) {
					if ((c = str_to_class(argv[0], argv[i])) != nullptr)
						_pr_class(c);
				}
			}
			return(0);
		} else if (strcmp(argv[1], "-h") == 0) {
			/* print active widget handles */
			if (argc == 2) {
				for (i = 0; i < NumW; i++) {
					if (W[i]->type == TAB_EMPTY)
						continue;
					printf("%s\n", W[i]->widid);
				}
			} else {
				for (i = 2; i < argc; i++) {
					if ((w = str_to_wtab(argv[0], argv[i])) == nullptr) {
						errs++;
						continue;
					}
					printf("%s\n", w->wname);
				}
			}
		} else {
                        errmsg = DtkStrDup(GetSharedMsg(DT_UNKNOWN_OPTION));
			printerrf(argv[0], errmsg, argv[1], nullptr,
                                  nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
                        free(errmsg);

                        errmsg = DtkStrDup(GETMESSAGE("\nUsage:\tDtWidgetInfo [widgetHandle]\n\tDtWidgetInfo -r <widgetHandle|className>\n\tDtWidgetInfo -R <widgetHandle|className>\n\tDtWidgetInfo -c [className]\n\tDtWidgetInfo -h [widgetHandle]"));
		        printerr(str_nill, errmsg, nullptr);
                        free(errmsg);
			return(255);
		}
	}
	return(errs);
}


/*
 * If the incoming environment variable is "-", then print the value out,
 * instead of placing it into the environment.
 */

void
alt_env_set_var(
        char *variable,
        char *value )
{
   if (strcmp(variable, "-") == 0)
      puts(value);
   else
      env_set_var(variable, value);
}
