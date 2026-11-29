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
/* $XConsortium: IconicPath.c /main/9 1996/10/15 10:08:03 mustafa $ */
/************************************<+>*************************************
 ****************************************************************************
 *
 *   FILE:           IconicPath.c
 *
 *   COMPONENT_NAME: Desktop File Manager (dtfile)
 *
 *   Description:    Contains routines to handle the Iconic Path.
 *
 *   FUNCTIONS: ButtonCallback
 *		ChangeManaged
 *		ClassInitialize
 *		ClassPartInitialize
 *		DESIRED_HEIGHT
 *		DESIRED_WIDTH
 *		Destroy
 *		DtUpdateIconicPath
 *		GeometryManager
 *		ICON_HT
 *		IconicPathRedraw
 *		Initialize
 *		MHT
 *		MIN_WD
 *		MWD
 *		QueryGeometry
 *		Redisplay
 *		Resize
 *		SPC
 *		SetValues
 *		Update
 *		WidgetNavigable
 *		_DtCreateIconicPath
 *		externaldef
 *
 *   (c) Copyright 1993, 1994, 1995 Hewlett-Packard Company
 *   (c) Copyright 1993, 1994, 1995 International Business Machines Corp.
 *   (c) Copyright 1993, 1994, 1995 Sun Microsystems, Inc.
 *   (c) Copyright 1993, 1994, 1995 Novell, Inc.
 *
 ****************************************************************************
 ************************************<+>*************************************/

/* Copied from Xm/XmI.h */
#define GMode(g)	    ((g)->request_mode)
#define IsWidth(g)	    (GMode (g) & CWWidth)
#define IsHeight(g)	    (GMode (g) & CWHeight)
#define IsBorder(g)	    (GMode (g) & CWBorderWidth)
#define IsQueryOnly(g)      (GMode (g) & XtCWQueryOnly)

#include <Xm/TransltnsP.h>
#include <Xm/LabelG.h>
#include <Xm/PushBG.h>
#include <Xm/DragDrop.h>
#include <math.h>
#include <string.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <Dt/Icon.h>
#include <Dt/IconP.h>
#include <Dt/IconFile.h>
#include <Dt/DtNlUtils.h>
#include <Dt/Connect.h>
#include <Dt/FileM.h>
#include <Dt/Dts.h>
#include "Encaps.h"
#include "SharedProcs.h"

#include <Xm/XmPrivate.h> /* _XmShellIsExclusive */

#include "Desktop.h"
#include "FileMgr.h"
#include "Main.h"
#include "ChangeDir.h"
#include "Thumbnails.h"
#include "Prefs.h"
#include "IconicPathP.h"


#define defaultTranslations	_XmManager_defaultTranslations
#define traversalTranslations	_XmManager_managerTraversalTranslations


/********    Static Function Declarations    ********/

static void ClassInitialize( void ) ;
static void ClassPartInitialize( 
                        WidgetClass w_class) ;
static void Initialize(
                        Widget rw,
                        Widget nw,
                        ArgList args,
                        Cardinal *num_args) ;
static void Destroy(
                        Widget w) ;
static void Redisplay( 
                        Widget wid,
                        XEvent *event,
                        Region region) ;
static void Resize( 
                        Widget wid) ;
static XtGeometryResult GeometryManager( 
                        Widget w,
                        XtWidgetGeometry *request,
                        XtWidgetGeometry *reply) ;
static void ChangeManaged( 
                        Widget wid) ;
static Boolean SetValues( 
                        Widget cw,
                        Widget rw,
                        Widget nw,
                        ArgList args,
                        Cardinal *num_args) ;
static XtGeometryResult QueryGeometry( 
                        Widget wid,
                        XtWidgetGeometry *intended,
                        XtWidgetGeometry *desired) ;
static XmNavigability WidgetNavigable( 
                        Widget wid) ;

/********    End Static Function Declarations    ********/

/*--------------------------------------------------------------------
 * Iconic path object popup support (Button3)
 *------------------------------------------------------------------*/

typedef struct
{
   FileViewData *file_view_data;
   DirectorySet *directory_set;
   FileData     *file_data;
} IconicPathPopupData;

static IconicPathPopupData iconicPathPopupData = { nullptr, nullptr, nullptr };
static Boolean iconicPathPopupUnmapInstalled = False;
static XtIntervalId iconicPathPopupFreeTimer = (XtIntervalId)0;
static FileMgrData *iconicPathPopupFileMgrData = nullptr;

static void IconicPathButtonPressHandler(
                        Widget wid,
                        XtPointer client_data,
                        XEvent *event,
                        Boolean *cont) ;
static void IconicPathPopupMenuUnmapCB(
                        Widget w,
                        XtPointer client_data,
                        XtPointer call_data) ;
static void FreeIconicPathPopupDataTimeout(
                        XtPointer client_data,
                        XtIntervalId *id) ;
static void FreeIconicPathPopupData( void ) ;
static void EnsureIconicPathPopupUnmapInstalled( void ) ;
static FileViewData * CreateIconicPathPopupFileViewData(
                        FileMgrData *file_mgr_data,
                        const char *directory_path,
                        Widget posting_widget) ;
static PixmapData * GetFilePixmapData(
                        FileMgrRec *file_mgr_rec,
                        FileMgrData *file_mgr_data,
                        const char *path,
                        int icon_size,
                        char **logical_type_out,
                        char **image_name_out) ;

static void IconicPathDebug(const char *fmt, ...) ;


/*--------------------------------------------------------------------
 * Convenience macros
 *------------------------------------------------------------------*/

#define MWD(ip)        ((ip)->iconic_path.margin_width)
#define MHT(ip)        ((ip)->iconic_path.margin_height)
#define SPC(ip)        ((ip)->iconic_path.spacing)
#define ICON_SIZE(ip)  ((ip)->iconic_path.extra_large_icons? 2: \
                        ((ip)->iconic_path.large_icons? 1: 0))
#define MIN_WD(ip)     ((ICON_SIZE(ip) == 2)? (ip)->iconic_path.extra_large_min_width: \
                        (ICON_SIZE(ip) == 1)? (ip)->iconic_path.large_min_width: \
                                             (ip)->iconic_path.small_min_width)
static Dimension
IconicPathIconHt(
        DtIconicPathWidget ip )
{
   int base_ht = (ICON_SIZE(ip) == 2) ? 48 : ((ICON_SIZE(ip) == 1) ? 32 : 16);
   double scale = 1.0;
   if (ip && XmGetWidgetScale((Widget)ip, &scale) && scale > 0.25)
      return (Dimension)lround((double)base_ht * scale);
   return (Dimension)base_ht;
}

#define ICON_HT(ip)    IconicPathIconHt(ip)
#define ICON_DTSIZE(ip) ((ICON_SIZE(ip) == 2)? EXTRA_LARGE: \
                         (ICON_SIZE(ip) == 1)? LARGE: SMALL)

#define DESIRED_WIDTH(ip) \
   (MWD(ip) + (ip)->iconic_path.dotdot_button->core.width + MWD(ip) \
    + ((ip)->iconic_path.dropzone? \
         ((ip)->iconic_path.dropzone_icon->core.width + MWD(ip)): 0) \
    + ((ip)->iconic_path.status_msg? \
         ((ip)->iconic_path.status_label->core.width + MWD(ip)): 0))

#define DESIRED_HEIGHT(ip) \
   (MHT(ip) + ICON_HT(ip) + SPC(ip) + \
    (ip)->iconic_path.dotdot_button->core.height + MHT(ip))


/*--------------------------------------------------------------------
 * Resource definitions for IconicPath
 *------------------------------------------------------------------*/

static XmSyntheticResource syn_resources[] =
{
	{	XmNmarginWidth,
		sizeof (Dimension),
		XtOffsetOf( struct _DtIconicPathRec, iconic_path.margin_width),
		XmeFromHorizontalPixels,
		XmeToHorizontalPixels
	},

	{	XmNmarginHeight,
		sizeof (Dimension),
		XtOffsetOf( struct _DtIconicPathRec, iconic_path.margin_height),
		XmeFromVerticalPixels,
		XmeToVerticalPixels
	},
};


static XtResource resources[] =
{
	{	XmNmarginWidth,
		XmCMarginWidth, XmRHorizontalDimension, sizeof (Dimension),
		XtOffsetOf( struct _DtIconicPathRec, iconic_path.margin_width),
		XmRImmediate, (XtPointer) 5
	},

	{	XmNmarginHeight,
		XmCMarginHeight, XmRVerticalDimension, sizeof (Dimension),
		XtOffsetOf( struct _DtIconicPathRec, iconic_path.margin_height),
		XmRImmediate, (XtPointer) 2
	},

	{	XmNspacing,
		XmCSpacing, XmRVerticalDimension, sizeof (Dimension),
		XtOffsetOf( struct _DtIconicPathRec, iconic_path.spacing),
		XmRImmediate, (XtPointer) 4
	},

	{	DtNsmallMinWidth,
		XmCMinWidth, XmRHorizontalDimension, sizeof (Dimension),
		XtOffsetOf( struct _DtIconicPathRec,
		            iconic_path.small_min_width),
		XmRImmediate, (XtPointer) 25
	},

	{	DtNlargeMinWidth,
		XmCMinWidth, XmRHorizontalDimension, sizeof (Dimension),
		XtOffsetOf( struct _DtIconicPathRec,
		            iconic_path.large_min_width),
		XmRImmediate, (XtPointer) 45
	},

	{	DtNextraLargeMinWidth,
		XmCMinWidth, XmRHorizontalDimension, sizeof (Dimension),
		XtOffsetOf( struct _DtIconicPathRec,
		            iconic_path.extra_large_min_width),
		XmRImmediate, (XtPointer) 65
	},

	{	DtNforceSmallIcons,
		DtCForceSmallIcons, XmRBoolean, sizeof (Boolean),
		XtOffsetOf( struct _DtIconicPathRec,
		iconic_path.force_small_icons),
		XmRImmediate, (XtPointer) False
	},

	{	DtNforceLargeIcons,
		DtCForceLargeIcons, XmRBoolean, sizeof (Boolean),
		XtOffsetOf( struct _DtIconicPathRec,
		            iconic_path.force_large_icons),
		XmRImmediate, (XtPointer) False
	},

	{	DtNforceExtraLargeIcons,
		DtCForceExtraLargeIcons, XmRBoolean, sizeof (Boolean),
		XtOffsetOf( struct _DtIconicPathRec,
		            iconic_path.force_extra_large_icons),
		XmRImmediate, (XtPointer) False
	},

	{	"buttons",
		"Buttons", XmRBoolean, sizeof (Boolean),
		XtOffsetOf( struct _DtIconicPathRec, iconic_path.buttons),
		XmRImmediate, (XtPointer) False
	},

	{	"dropZone",
		"DropZone", XmRBoolean, sizeof (Boolean),
		XtOffsetOf( struct _DtIconicPathRec, iconic_path.dropzone),
		XmRImmediate, (XtPointer) False
	},

	{	"statusMsg",
		"StatusMsg", XmRBoolean, sizeof (Boolean),
		XtOffsetOf( struct _DtIconicPathRec, iconic_path.status_msg),
		XmRImmediate, (XtPointer) True
	},

	{	DtNfileMgrRec,
		DtCfileMgrRec, XmRString, sizeof (char *),
		XtOffsetOf( struct _DtIconicPathRec, iconic_path.file_mgr_rec),
		XmRImmediate, (XtPointer) nullptr
	},

	{	DtNcurrentDirectory,
		DtCCurrentDirectory, XmRString, sizeof (char *),
		XtOffsetOf( struct _DtIconicPathRec,
		            iconic_path.current_directory),
		XmRImmediate, (XtPointer) nullptr
	},

	{	DtNlargeIcons,
		DtCLargeIcons, XmRBoolean, sizeof (Boolean),
		XtOffsetOf( struct _DtIconicPathRec, iconic_path.large_icons),
		XmRImmediate, (XtPointer) True
	},

	{	DtNextraLargeIcons,
		DtCExtraLargeIcons, XmRBoolean, sizeof (Boolean),
		XtOffsetOf( struct _DtIconicPathRec,
		            iconic_path.extra_large_icons),
		XmRImmediate, (XtPointer) False
	},

	{	DtNiconsChanged,
		DtCIconsChanged, XmRBoolean, sizeof (Boolean),
		XtOffsetOf( struct _DtIconicPathRec, iconic_path.icons_changed),
		XmRImmediate, (XtPointer) True
	},

};



/*--------------------------------------------------------------------
 *
 * Full class record constant
 *
 *------------------------------------------------------------------*/

static XmBaseClassExtRec baseClassExtRec = {
    nullptr,
    NULLQUARK,
    XmBaseClassExtVersion,
    sizeof(XmBaseClassExtRec),
    nullptr,				/* InitializePrehook	*/
    nullptr,				/* SetValuesPrehook	*/
    nullptr,				/* InitializePosthook	*/
    nullptr,				/* SetValuesPosthook	*/
    nullptr,				/* secondaryObjectClass	*/
    nullptr,				/* secondaryCreate	*/
    nullptr,               		/* getSecRes data	*/
    { 0 },      			/* fastSubclass flags	*/
    nullptr,				/* getValuesPrehook	*/
    nullptr,				/* getValuesPosthook	*/
    nullptr,                               /* classPartInitPrehook */
    nullptr,                               /* classPartInitPosthook*/
    nullptr,                               /* ext_resources        */
    nullptr,                               /* compiled_ext_resources*/
    0,                                  /* num_ext_resources    */
    FALSE,                              /* use_sub_resources    */
    WidgetNavigable,                    /* widgetNavigable      */
    nullptr,                               /* focusChange          */
    nullptr                                /* wrapperData          */
};

externaldef( dticonicpathclassrec) DtIconicPathClassRec dtIconicPathClassRec =
{
   {			/* core_class fields      */
      (WidgetClass) &xmManagerClassRec,		/* superclass         */
      "DtIconicPath",				/* class_name         */
      sizeof(DtIconicPathRec),			/* widget_size        */
      ClassInitialize,	        		/* class_initialize   */
      ClassPartInitialize,			/* class_part_init    */
      FALSE,					/* class_inited       */
      Initialize,       			/* initialize         */
      nullptr,					/* initialize_hook    */
      XtInheritRealize,				/* realize            */
      nullptr,					/* actions	      */
      0,					/* num_actions	      */
      resources,				/* resources          */
      XtNumber(resources),			/* num_resources      */
      NULLQUARK,				/* xrm_class          */
      TRUE,					/* compress_motion    */
      FALSE,					/* compress_exposure  */
      TRUE,					/* compress_enterlv   */
      FALSE,					/* visible_interest   */
      Destroy,			                /* destroy            */
      Resize,           			/* resize             */
      Redisplay,	        		/* expose             */
      SetValues,                		/* set_values         */
      nullptr,					/* set_values_hook    */
      XtInheritSetValuesAlmost,	        	/* set_values_almost  */
      nullptr,					/* get_values_hook    */
      nullptr,					/* accept_focus       */
      XtVersion,				/* version            */
      nullptr,					/* callback_private   */
      defaultTranslations,			/* tm_table           */
      QueryGeometry,                    	/* query_geometry     */
      nullptr,             	                /* display_accelerator*/
      (XtPointer)&baseClassExtRec,              /* extension          */
   },
   {		/* composite_class fields */
      GeometryManager,    	                /* geometry_manager   */
      ChangeManaged,	                	/* change_managed     */
      XtInheritInsertChild,			/* insert_child       */
      XtInheritDeleteChild,     		/* delete_child       */
      nullptr,                                     /* extension          */
   },

   {		/* constraint_class fields */
      nullptr,					/* resource list        */   
      0,					/* num resources        */   
      0,					/* constraint size      */   
      nullptr,					/* init proc            */   
      nullptr,					/* destroy proc         */   
      nullptr,					/* set values proc      */   
      nullptr,                                     /* extension            */
   },

   {		/* manager_class fields */
      traversalTranslations,			/* translations           */
      syn_resources,				/* syn_resources      	  */
      XtNumber (syn_resources),			/* num_get_resources 	  */
      nullptr,					/* syn_cont_resources     */
      0,					/* num_get_cont_resources */
      XmInheritParentProcess,                   /* parent_process         */
      nullptr,					/* extension           */    
   },

   {		/* drawingArea class - none */     
      0						/* mumble */
   }	
};

externaldef( dticonicpathwidgetclass) WidgetClass dtIconicPathWidgetClass
                                       = (WidgetClass) &dtIconicPathClassRec ;


/*--------------------------------------------------------------------
 * Activate Callback for iconic path buttons and double click on icons
 *------------------------------------------------------------------*/

static void
ButtonCallback(
        Widget w,
        XtPointer client_data,
        XtPointer call_data )
{
   DtIconicPathWidget ip = (DtIconicPathWidget)client_data;
   FileMgrRec *file_mgr_rec = (FileMgrRec *) ip->iconic_path.file_mgr_rec;
   DialogData  *dialog_data;
   FileMgrData *file_mgr_data;
   char host_name[MAX_PATH];
   int i;

   if (XtClass(w) == dtIconGadgetClass)
   {
      if (((XmAnyCallbackStruct *)call_data)->reason != XmCR_DEFAULT_ACTION)
         return;
   }

   if ((dialog_data = _DtGetInstanceData ((XtPointer)file_mgr_rec)) == nullptr)
      return;
   file_mgr_data = (FileMgrData *) dialog_data->data;
   strcpy(host_name, file_mgr_data->host);

   if (w == ip->iconic_path.dotdot_button)
      i = ip->iconic_path.left_component - 1;
   else
   {
      for (i = 0; i < ip->iconic_path.num_components; i++)
         if (w == ip->iconic_path.components[i].button ||
             w == ip->iconic_path.components[i].icon)
         {
            break;
         }
   }

   if (i == ip->iconic_path.num_components - 1)
      FileMgrReread (file_mgr_rec);

   else if (i < ip->iconic_path.num_components)
   {
      struct stat st;
      /* If we appended a selected file to the iconic path, don't treat it like
       * a directory navigation component. */
      if (ip->iconic_path.components[i].path != nullptr &&
          stat(ip->iconic_path.components[i].path, &st) == 0 &&
          !S_ISDIR(st.st_mode))
      {
         return;
      }
      ShowNewDirectory (file_mgr_data, host_name,
                        ip->iconic_path.components[i].path);
   }
}

static PixmapData *
GetFilePixmapData(
        FileMgrRec *file_mgr_rec,
        FileMgrData *file_mgr_data,
        const char *path,
        int icon_size,
        char **logical_type_out,
        char **image_name_out)
{
   char *full_name;
   char *full_path;
   char *short_name;
   char *logical_type;
   PixmapData *pixmapData;
   struct stat st;
   Tt_status tt_status;
   unsigned int iw = 0;
   unsigned int ih = 0;
   Boolean render_image = False;
   const char *ext = nullptr;

   if (logical_type_out)
      *logical_type_out = nullptr;
   if (image_name_out)
      *image_name_out = nullptr;

   IconicPathDebug("GetFilePixmapData: path=%s render_image_icons=%d\n",
                   path ? path : "(null)",
                   file_mgr_data ? (int)file_mgr_data->render_image_icons : -1);

   if (file_mgr_rec == nullptr || file_mgr_data == nullptr || path == nullptr)
      return nullptr;

   full_name = ResolveLocalPathName(file_mgr_data->host,
                                    (char *)path,
                                    nullptr,
                                    home_host_name,
                                    &tt_status);
   if (tt_status != TT_OK || full_name == nullptr)
      return nullptr;

   if (stat(full_name, &st) != 0)
   {
      XtFree(full_name);
      return nullptr;
   }

   logical_type = (char *)DtDtsDataToDataType(full_name, nullptr, 0,
                                              &st, nullptr, nullptr, nullptr);
   if (logical_type == nullptr)
   {
      XtFree(full_name);
      return nullptr;
   }

   full_path = XtNewString(full_name);

   short_name = strrchr(full_name, '/');
   if (short_name == nullptr)
   {
      DtDtsFreeDataType(logical_type);
      XtFree(full_name);
      XtFree(full_path);
      return nullptr;
   }

   if (strcmp(full_name, "/") == 0)
      short_name = full_name;
   else
      *short_name++ = '\0';

   if (icon_size != LARGE && icon_size != SMALL && icon_size != EXTRA_LARGE)
      icon_size = SMALL;

   char *resolved_thumb = nullptr;

   {
      const char *fname = strrchr(full_path, '/');
      if (fname && *(fname + 1) != '\0')
         fname++;
      else
         fname = full_path;
      if (fname)
      {
         size_t fn_len = strlen(fname);
         if (fn_len >= 3)
            ext = fname + fn_len - 3;
      }
      resolved_thumb = DtfileResolveImageOrThumbnail(
         full_path, file_mgr_data->render_image_icons, icon_size, &iw, &ih);
      if (resolved_thumb != nullptr)
      {
         render_image = True;
         IconicPathDebug("GetFilePixmapData: render_image=%d ext=%s size=%ux%u\n",
                         (int)render_image, ext, iw, ih);
      }
   }

   pixmapData = _DtRetrievePixmapData(logical_type,
                                      short_name,
                                      full_name,
                                      file_mgr_rec->shell,
                                      icon_size);

   if (image_name_out)
   {
      if (render_image && resolved_thumb)
      {
         *image_name_out = resolved_thumb;
         resolved_thumb = nullptr;
         IconicPathDebug("GetFilePixmapData: using image_name=%s\n",
                         *image_name_out ? *image_name_out : "(null)");
      }
      else if (pixmapData && pixmapData->iconFileName)
      {
         *image_name_out = XtNewString(pixmapData->iconFileName);
         IconicPathDebug("GetFilePixmapData: using iconFileName=%s\n",
                         *image_name_out ? *image_name_out : "(null)");
      }
   }
   XtFree(resolved_thumb);

   XtFree(full_name);
   XtFree(full_path);

   if (logical_type_out)
      *logical_type_out = logical_type;
   else
      DtDtsFreeDataType(logical_type);

   return pixmapData;
}

static void
IconicPathDebug(const char *fmt, ...)
{
   static int enabled = -1;
   if (enabled == -1)
      enabled = (getenv("DTFILE_ICONPATH_DEBUG") != nullptr);
   if (!enabled)
      return;

   va_list ap;
   va_start(ap, fmt);
   fputs("dtfile-iconpath: ", stderr);
   vfprintf(stderr, fmt, ap);
   va_end(ap);
}


/*--------------------------------------------------------------------
 * Iconic path update function
 *------------------------------------------------------------------*/

static int
Update(
	DtIconicPathWidget ip,
	FileMgrRec *file_mgr_rec,
	FileMgrData *file_mgr_data)
{
   static Pixmap change_view_pixmap = XmUNSPECIFIED_PIXMAP;
   char *fileLabel;
   Widget *manage;
   int nmanage;
   Dimension iwidth, iheight;
   int twidth;
   Pixel foreground, background;
   Arg args[35];
   char *ptr, *path, *name;
   XmString xm_string;
   int restricted_len;
   int path_len;
   Boolean forbidden;
   Boolean selection_changed = False;
   char selected_path_buf[MAX_PATH];
   const char *selected_path = nullptr;
   int i, j, n;
   int x, y;
   int n_changes = 0;
   PixmapData *pixmapData;
   char msg_buf[4*MAX_PATH];
   if (file_mgr_data && file_mgr_data->preferences && file_mgr_data->preferences->data)
   {
      PreferencesData *prefs = (PreferencesData *)file_mgr_data->preferences->data;
      if (prefs->center_icons != file_mgr_data->center_icons)
         file_mgr_data->center_icons = prefs->center_icons;
   }
   unsigned char icon_alignment = file_mgr_data ?
      FileMgrGetIconAlignment(file_mgr_data) : XmALIGNMENT_BEGINNING;

   /* macro that updates the change count */
# define INC_N_CHANGES() \
   if (n_changes++ == 0) \
   {  /* first change: unmanage all children and clear the window */ \
      XtUnmanageChildren(ip->composite.children, ip->composite.num_children); \
      if (XtIsRealized((Widget)ip)) \
         XClearWindow(XtDisplay(ip), XtWindow(ip)); \
   } else

   /* macro that moves a child and updates the change count */
# define MOVE_OBJECT(w,_x,_y) \
   if ((w)->core.x != (_x) || (w)->core.y != (_y)) \
   { \
      INC_N_CHANGES(); \
      XmeConfigureObject(w, _x, _y, (w)->core.width, (w)->core.height, (w)->core.border_width); \
   } else


   DPRINTF2((
     "IconicPath.Update: cur_dir '%s', dir_shown '%s', icons_changed %d\n",
     ip->iconic_path.current_directory,
     ip->iconic_path.directory_shown? ip->iconic_path.directory_shown: "(nil)",
     ip->iconic_path.icons_changed));

   /* enforce the forceSmallIconsor forceLargeIcons resources */
   if (ip->iconic_path.force_small_icons)
   {
      ip->iconic_path.large_icons = False;
      ip->iconic_path.extra_large_icons = False;
   }
   else if (ip->iconic_path.force_extra_large_icons)
   {
      ip->iconic_path.large_icons = False;
      ip->iconic_path.extra_large_icons = True;
   }
   else if (ip->iconic_path.force_large_icons)
   {
      ip->iconic_path.large_icons = True;
      ip->iconic_path.extra_large_icons = False;
   }

   /* create "..." button, if necessary */
   if (ip->iconic_path.dotdot_button == nullptr)
   {
      xm_string = XmStringCreateLocalized("...");
      n = 0;
      XtSetArg (args[n], XmNlabelString, xm_string);            n++;
      XtSetArg (args[n], XmNalignment, icon_alignment);         n++;
      XtSetArg (args[n], XmNmarginHeight, 0);                   n++;
      XtSetArg (args[n], XmNhighlightThickness, 0);             n++;
      if (ip->iconic_path.buttons)
      {
         XtSetArg (args[n], XmNshadowThickness, 1);                n++;
         XtSetArg (args[n], XmNtraversalOn, False);                n++;
         ip->iconic_path.dotdot_button =
            XmCreatePushButtonGadget((Widget)ip, "iconic_path_button", args, n);
         XtAddCallback(ip->iconic_path.dotdot_button,
                       XmNactivateCallback, ButtonCallback, ip);
      }
      else
      {
         ip->iconic_path.dotdot_button =
            XmCreateLabelGadget((Widget)ip, "iconic_path_label", args, n);
      }
      XmStringFree(xm_string);
      if (ip->iconic_path.dotdot_button->core.width < (Dimension)((Dimension)MIN_WD(ip)/(Dimension)2))
      {
         XmeConfigureObject(ip->iconic_path.dotdot_button,
			    ip->iconic_path.dotdot_button->core.x,
			    ip->iconic_path.dotdot_button->core.y,
			    (Dimension)MIN_WD(ip)/(Dimension)2,
			    ip->iconic_path.dotdot_button->core.height, 0);
      }
   }
   else if (ip->iconic_path.icon_size_shown != ICON_SIZE(ip))
   {
      xm_string = XmStringCreateLocalized("...");
      XtSetArg (args[0], XmNlabelString, xm_string);
      XtSetValues(ip->iconic_path.dotdot_button, args, 1);
      XmStringFree(xm_string);
      if (ip->iconic_path.dotdot_button->core.width < (Dimension)((Dimension)MIN_WD(ip)/(Dimension)2))
      {
         XmeConfigureObject(ip->iconic_path.dotdot_button,
			    ip->iconic_path.dotdot_button->core.x,
			    ip->iconic_path.dotdot_button->core.y,
			    (Dimension)MIN_WD(ip)/(Dimension)2,
			    ip->iconic_path.dotdot_button->core.height, 0);
      }
   }

   /* create StatuMsg, if necessary */
   if (ip->iconic_path.status_msg && ip->iconic_path.status_label == nullptr)
   {
      /* create StatuMsg */
      n = 0;
      XtSetArg (args[n], XmNmarginHeight, 0);                   n++;
      XtSetArg (args[n], XmNhighlightThickness, 0);             n++;
      ip->iconic_path.status_label =
            XmCreateLabelGadget((Widget)ip, "status_label", args, n);
   }

   foreground = ip->manager.foreground;
   background = ip->core.background_pixel;

   /* create DropZone, if necessary */
   if (ip->iconic_path.dropzone && ip->iconic_path.dropzone_icon == nullptr)
   {
      /* create DropZone */
      if (change_view_pixmap == XmUNSPECIFIED_PIXMAP)
      {
         foreground = ip->manager.foreground;
         background = ip->core.background_pixel;
         change_view_pixmap = _DtGetPixmap(XtScreen(ip), CHANGE_VIEW_ICON_M,
                                           foreground, background);
      }
      n = 0;
      XtSetArg (args[n], XmNstring, NULL);                      n++;
      XtSetArg (args[n], XmNshadowThickness, 2);                n++;
      XtSetArg (args[n], XmNfillOnArm, False);                  n++;
      XtSetArg (args[n], XmNhighlightThickness, 0);             n++;
      XtSetArg (args[n], XmNpixmap, change_view_pixmap);        n++;
      XtSetArg (args[n], XmNtraversalOn, False);                n++;
      XtSetArg (args[n], XmNdropSiteOperations,
                   XmDROP_MOVE | XmDROP_COPY | XmDROP_LINK);    n++;
      ip->iconic_path.dropzone_icon =
         _DtCreateIcon ((Widget)ip, "change_view", args, n);

      XtAddCallback (ip->iconic_path.dropzone_icon, XmNdropCallback,
                     DropOnChangeView, (XtPointer) file_mgr_rec);
      XtAddCallback (ip->iconic_path.dropzone_icon, XmNcallback,
                     CurrentDirDropCallback, file_mgr_rec);
   }

   /* Track selected file (single selection, non-dir) so we can append it to the iconic path */
   if (file_mgr_data != nullptr &&
       file_mgr_data->selected_file_count == 1 &&
       file_mgr_data->selection_list != nullptr &&
       file_mgr_data->selection_list[0] != nullptr &&
       file_mgr_data->selection_list[0]->file_data != nullptr &&
       !file_mgr_data->selection_list[0]->file_data->is_subdir)
   {
      DirectorySet *ds = (DirectorySet *)file_mgr_data->selection_list[0]->directory_set;
      const char *dir = (ds && ds->name) ? ds->name : file_mgr_data->current_directory;
      const char *fn = file_mgr_data->selection_list[0]->file_data->file_name;

      if (dir && fn && *fn)
      {
         if (strcmp(dir, "/") == 0)
            snprintf(selected_path_buf, sizeof(selected_path_buf), "/%s", fn);
         else
            snprintf(selected_path_buf, sizeof(selected_path_buf), "%s/%s", dir, fn);
         selected_path = selected_path_buf;
      }
   }

   if ((selected_path == nullptr) != (ip->iconic_path.selected_file_shown == nullptr) ||
       (selected_path != nullptr && ip->iconic_path.selected_file_shown != nullptr &&
        strcmp(selected_path, ip->iconic_path.selected_file_shown) != 0))
   {
      selection_changed = True;
   }

   /* if the current directory or selected file changed, update component list */
   if (file_mgr_data != nullptr && ip->iconic_path.current_directory != nullptr &&
       ip->iconic_path.current_directory[0] == '/' &&
       (ip->iconic_path.directory_shown == nullptr ||
        strcmp(ip->iconic_path.directory_shown,
               ip->iconic_path.current_directory) != 0 ||
        ip->iconic_path.icon_size_shown != ICON_SIZE(ip) ||
        ip->iconic_path.icons_changed ||
        selection_changed))
   {
      /* store the new directory */
      XtFree(ip->iconic_path.directory_shown);
      ip->iconic_path.directory_shown =
         XtNewString(ip->iconic_path.current_directory);

      /* for restricted directory: compute length of unshown path */
      if (file_mgr_data->restricted_directory)
      {
         ptr = strrchr(file_mgr_data->restricted_directory, '/');
         if( ptr == file_mgr_data->restricted_directory )
           restricted_len = 1;
         else
           restricted_len = ptr? ptr - file_mgr_data->restricted_directory: 0;
      }
      else
         restricted_len = 0;


      /* get all directory path components */
      i = 0;
      ptr = ip->iconic_path.directory_shown;
      for (;;)
      {
         /* extract the next path component */
         if (ptr != nullptr)
            *ptr = '\0';
         if (ip->iconic_path.directory_shown[0] == '\0')
            path = name = "/";
         else
         {
            path = ip->iconic_path.directory_shown;
            name = strrchr(path, '/') + 1;
         }

         /* don't show path components above a restricted directory */
         path_len = strlen(path);
         if (restricted_len && path_len <= restricted_len)
            goto next_component;

         /* in restricted mode: check if this component is above $HOME */
         forbidden = restrictMode
             && strncmp(path, users_home_dir, path_len) == 0
             && (path_len == 1 ||
                 users_home_dir[path_len] == '/' &&
                 users_home_dir[path_len + 1] != '\0');

         /* check if we need to add or update the path component */
         if (i >= ip->iconic_path.num_components)
         {
            /* create new component */
            INC_N_CHANGES();

            ip->iconic_path.components = (struct _IconicPathComponent *)
               XtRealloc((char *)ip->iconic_path.components,
                         (i + 1)*sizeof(struct _IconicPathComponent));

            ip->iconic_path.components[i].path = XtNewString(path);
            pixmapData = GetPixmapData(file_mgr_rec,
                                       file_mgr_data,
                                       path,
                                       ICON_DTSIZE(ip));

            n = 0;
            XtSetArg (args[n], XmNstring, NULL);                      n++;
            if (pixmapData)
            {
              XtSetArg (args[n], XmNimageName, pixmapData->iconFileName);
              ip->iconic_path.components[i].icon_name =
                                        XtNewString(pixmapData->iconFileName);
            }
            else
            {
              XtSetArg (args[n], XmNimageName, NULL); 
              ip->iconic_path.components[i].icon_name = nullptr;
            }
            n++;


            if ( background == white_pixel )
            {
              XtSetArg (args[n], XmNbackground, white_pixel);         n++;
              XtSetArg (args[n], XmNpixmapBackground, white_pixel);   n++;
              XtSetArg (args[n], XmNpixmapForeground, black_pixel);   n++;
            }
            else if ( background == black_pixel )
            {
              XtSetArg (args[n], XmNbackground, black_pixel);         n++;
              XtSetArg (args[n], XmNpixmapBackground, white_pixel);   n++;
              XtSetArg (args[n], XmNpixmapForeground, black_pixel);   n++;
            }
            else
            {
              XtSetArg (args[n], XmNbackground, background);          n++;
            }


            XtSetArg (args[n], XmNhighlightThickness, 0);             n++;
            XtSetArg (args[n], XmNmarginHeight, 0);                   n++;
            XtSetArg (args[n], XmNmarginWidth, 0);                    n++;
            XtSetArg (args[n], XmNmaxPixmapWidth, ICON_HT(ip));       n++;
            XtSetArg (args[n], XmNmaxPixmapHeight, ICON_HT(ip));      n++;
            XtSetArg (args[n], XmNtraversalOn, False);                n++;
            ip->iconic_path.components[i].icon =
               _DtCreateIcon ((Widget)ip, "iconic_path_icon", args, n);

            _DtCheckAndFreePixmapData(
                           GetDirectoryLogicalType(file_mgr_data, path),
                           file_mgr_rec->shell,
                           (DtIconGadget) ip->iconic_path.components[i].icon,
                           pixmapData);

            XtAddCallback (ip->iconic_path.components[i].icon, XmNcallback,
                           ButtonCallback, ip);

            if (fileLabel = DtDtsDataTypeToAttributeValue(
                            GetDirectoryLogicalType(file_mgr_data, path),
                            DtDTS_DA_LABEL,
                            nullptr))
            {
               xm_string = XmStringCreateLocalized(fileLabel);
               DtDtsFreeAttributeValue(fileLabel);
            }
            else
            {
               xm_string = XmStringCreateLocalized(name);
            }

            n = 0;
            XtSetArg (args[n], XmNlabelString, xm_string);            n++;
            XtSetArg (args[n], XmNalignment, icon_alignment);         n++;
            XtSetArg (args[n], XmNmarginHeight, 0);                   n++;
            XtSetArg (args[n], XmNhighlightThickness, 0);             n++;
            if (ip->iconic_path.buttons)
            {
               XtSetArg (args[n], XmNshadowThickness, 1);             n++;
               XtSetArg (args[n], XmNtraversalOn, False);             n++;
               XtSetArg (args[n], XmNsensitive, !forbidden);          n++;
               ip->iconic_path.components[i].button =
                  XmCreatePushButtonGadget ((Widget)ip, "iconic_path_button",
                                            args, n);
               XtAddCallback(ip->iconic_path.components[i].button,
                             XmNactivateCallback, ButtonCallback, ip);
            }
            else
            {
               ip->iconic_path.components[i].button =
                  XmCreateLabelGadget((Widget)ip, "iconic_path_label", args, n);
            }
            XmStringFree(xm_string);

         }
         else
         {
            /* check if the existing component needs to be updated */

            /* check if the path has changed */
            if (strcmp(ip->iconic_path.components[i].path, path) != 0 ||
                ip->iconic_path.icon_size_shown != ICON_SIZE(ip))
            {
               INC_N_CHANGES();

               XtFree(ip->iconic_path.components[i].path);
               ip->iconic_path.components[i].path = XtNewString(path);
            }

            if (fileLabel = DtDtsDataTypeToAttributeValue(
                            GetDirectoryLogicalType(file_mgr_data, path),
                            DtDTS_DA_LABEL,
                            nullptr))
            {
               xm_string = XmStringCreateLocalized(fileLabel);
               DtDtsFreeAttributeValue(fileLabel);
            }
            else
            {
               xm_string = XmStringCreateLocalized(name);
            }
            XtSetArg (args[0], XmNlabelString, xm_string);
            XtSetArg (args[1], XmNsensitive, !forbidden);
            XtSetValues(ip->iconic_path.components[i].button, args, 2);
            XmStringFree(xm_string);

            /* check if the icon has changed */
            /* ensure max pixmap size matches current icon size */
            XtSetArg (args[0], XmNmaxPixmapWidth, ICON_HT(ip));
            XtSetArg (args[1], XmNmaxPixmapHeight, ICON_HT(ip));
            XtSetValues(ip->iconic_path.components[i].icon, args, 2);

            pixmapData = GetPixmapData(file_mgr_rec,
                                       file_mgr_data,
                                       path,
                                       ICON_DTSIZE(ip));

            if (pixmapData)
            {
               if ((pixmapData->iconFileName == nullptr) !=
                          (ip->iconic_path.components[i].icon_name == nullptr) ||
                   pixmapData->iconFileName != nullptr &&
                   strcmp(pixmapData->iconFileName,
                          ip->iconic_path.components[i].icon_name) != 0)
               {
                  INC_N_CHANGES();

                  XtFree(ip->iconic_path.components[i].icon_name);
                  ip->iconic_path.components[i].icon_name =
                                  XtNewString(pixmapData->iconFileName);

                  XtSetArg (args[0], XmNimageName, pixmapData->iconFileName);
                  XtSetValues(ip->iconic_path.components[i].icon, args, 1);
                   
                  _DtCheckAndFreePixmapData(
                          GetDirectoryLogicalType(file_mgr_data, path),
                          file_mgr_rec->shell,
                          (DtIconGadget) ip->iconic_path.components[i].icon,
                          pixmapData);
               }
            }
            else
            {
               XtFree(ip->iconic_path.components[i].icon_name);
               ip->iconic_path.components[i].icon_name = nullptr;
               XtSetArg (args[0], XmNimageName, NULL);
               XtSetValues(ip->iconic_path.components[i].icon, args, 1);
            }
         }

         /* update component count */
         i++;

next_component:
         /* go to the next path component */
         if (ptr == nullptr)
           break;

         /* restore '/' */
         *ptr = '/';

         /* find next component */
         if (strcmp(ptr, "/") == 0)
            break;
         ptr = DtStrchr(ptr + 1, '/');
      }

      /* Append the selected file as the last component (only for single-selection non-dir) */
      if (selected_path != nullptr)
      {
         const char *sel_name = strrchr(selected_path, '/');
         if (sel_name && *(sel_name + 1) != '\0')
            sel_name++;
         else
            sel_name = selected_path;

         if (i >= ip->iconic_path.num_components)
         {
            /* create new component */
            INC_N_CHANGES();

            ip->iconic_path.components = (struct _IconicPathComponent *)
               XtRealloc((char *)ip->iconic_path.components,
                         (i + 1)*sizeof(struct _IconicPathComponent));

            ip->iconic_path.components[i].path = XtNewString(selected_path);
            {
               char *logical_type = nullptr;
               char *image_name = nullptr;
               pixmapData = GetFilePixmapData(file_mgr_rec,
                                              file_mgr_data,
                                              selected_path,
                                              ICON_DTSIZE(ip),
                                              &logical_type,
                                              &image_name);

            n = 0;
            XtSetArg (args[n], XmNstring, NULL);                      n++;
            if (image_name)
            {
              XtSetArg (args[n], XmNimageName, image_name);
              ip->iconic_path.components[i].icon_name = image_name;
            }
            else
            {
              String fallback;
              int dt_size =
                 (ICON_DTSIZE(ip) == EXTRA_LARGE) ? DtLARGE :
                 (ICON_DTSIZE(ip) == LARGE) ? DtMEDIUM : DtSMALL;
              fallback = _DtGetIconFileName(XtScreen(file_mgr_rec->shell),
                                            nullptr, (String)"Dtdeflt", nullptr, dt_size);
              XtSetArg (args[n], XmNimageName, fallback);
              ip->iconic_path.components[i].icon_name =
                 fallback ? XtNewString(fallback) : nullptr;
              if (fallback)
                 XtFree(fallback);
            }
            n++;

            if ( background == white_pixel )
            {
              XtSetArg (args[n], XmNbackground, white_pixel);         n++;
              XtSetArg (args[n], XmNpixmapBackground, white_pixel);   n++;
              XtSetArg (args[n], XmNpixmapForeground, black_pixel);   n++;
            }
            else if ( background == black_pixel )
            {
              XtSetArg (args[n], XmNbackground, black_pixel);         n++;
              XtSetArg (args[n], XmNpixmapBackground, white_pixel);   n++;
              XtSetArg (args[n], XmNpixmapForeground, black_pixel);   n++;
            }
            else
            {
              XtSetArg (args[n], XmNbackground, background);          n++;
            }

            XtSetArg (args[n], XmNhighlightThickness, 0);             n++;
            XtSetArg (args[n], XmNmarginHeight, 0);                   n++;
            XtSetArg (args[n], XmNmarginWidth, 0);                    n++;
            XtSetArg (args[n], XmNmaxPixmapWidth, ICON_HT(ip));       n++;
            XtSetArg (args[n], XmNmaxPixmapHeight, ICON_HT(ip));      n++;
            XtSetArg (args[n], XmNtraversalOn, False);                n++;
            ip->iconic_path.components[i].icon =
               _DtCreateIcon ((Widget)ip, "iconic_path_icon", args, n);
            if (pixmapData && logical_type)
            {
               _DtCheckAndFreePixmapData(
                              logical_type,
                              file_mgr_rec->shell,
                              (DtIconGadget) ip->iconic_path.components[i].icon,
                              pixmapData);
            }
            if (logical_type)
               DtDtsFreeDataType(logical_type);
            }

            XtAddCallback (ip->iconic_path.components[i].icon, XmNcallback,
                           ButtonCallback, ip);

            xm_string = XmStringCreateLocalized((char *)sel_name);
            n = 0;
            XtSetArg (args[n], XmNlabelString, xm_string);            n++;
            XtSetArg (args[n], XmNalignment, icon_alignment);         n++;
            XtSetArg (args[n], XmNmarginHeight, 0);                   n++;
            XtSetArg (args[n], XmNhighlightThickness, 0);             n++;
            if (ip->iconic_path.buttons)
            {
               XtSetArg (args[n], XmNshadowThickness, 1);             n++;
               XtSetArg (args[n], XmNtraversalOn, False);             n++;
               XtSetArg (args[n], XmNsensitive, True);                n++;
               ip->iconic_path.components[i].button =
                  XmCreatePushButtonGadget ((Widget)ip, "iconic_path_button",
                                            args, n);
               XtAddCallback(ip->iconic_path.components[i].button,
                             XmNactivateCallback, ButtonCallback, ip);
            }
            else
            {
               ip->iconic_path.components[i].button =
                  XmCreateLabelGadget((Widget)ip, "iconic_path_label", args, n);
            }
            XmStringFree(xm_string);
         }
         else
         {
            if (strcmp(ip->iconic_path.components[i].path, selected_path) != 0)
            {
               INC_N_CHANGES();
               XtFree(ip->iconic_path.components[i].path);
               ip->iconic_path.components[i].path = XtNewString(selected_path);
            }

            xm_string = XmStringCreateLocalized((char *)sel_name);
            XtSetArg (args[0], XmNlabelString, xm_string);
            XtSetArg (args[1], XmNsensitive, True);
            XtSetValues(ip->iconic_path.components[i].button, args, 2);
            XmStringFree(xm_string);

            XtSetArg (args[0], XmNmaxPixmapWidth, ICON_HT(ip));
            XtSetArg (args[1], XmNmaxPixmapHeight, ICON_HT(ip));
            XtSetValues(ip->iconic_path.components[i].icon, args, 2);

            {
               char *logical_type = nullptr;
               char *image_name = nullptr;
               pixmapData = GetFilePixmapData(file_mgr_rec,
                                              file_mgr_data,
                                              selected_path,
                                              ICON_DTSIZE(ip),
                                              &logical_type,
                                              &image_name);
            if (image_name)
            {
               if ((image_name == nullptr) !=
                          (ip->iconic_path.components[i].icon_name == nullptr) ||
                   image_name != nullptr &&
                   strcmp(image_name,
                          ip->iconic_path.components[i].icon_name) != 0)
               {
                  INC_N_CHANGES();

                  XtFree(ip->iconic_path.components[i].icon_name);
                  ip->iconic_path.components[i].icon_name = image_name;

                  XtSetArg (args[0], XmNimageName, image_name);
                  XtSetValues(ip->iconic_path.components[i].icon, args, 1);
               }
               else
               {
                  XtFree(image_name);
               }
               if (logical_type)
               {
                  _DtCheckAndFreePixmapData(
                                 logical_type,
                                 file_mgr_rec->shell,
                                 (DtIconGadget) ip->iconic_path.components[i].icon,
                                 pixmapData);
               }
            }
            else if (ip->iconic_path.components[i].icon_name == nullptr)
            {
               /* Ensure icon_name is non-NULL so the iconic path doesn't hide all children. */
               String fallback;
               int dt_size =
                  (ICON_DTSIZE(ip) == EXTRA_LARGE) ? DtLARGE :
                  (ICON_DTSIZE(ip) == LARGE) ? DtMEDIUM : DtSMALL;
               fallback = _DtGetIconFileName(XtScreen(file_mgr_rec->shell),
                                             nullptr, (String)"Dtdeflt", nullptr, dt_size);
               if (fallback)
               {
                  ip->iconic_path.components[i].icon_name = XtNewString(fallback);
                  XtSetArg (args[0], XmNimageName, fallback);
                  XtSetValues(ip->iconic_path.components[i].icon, args, 1);
                  XtFree(fallback);
               }
            }
            if (logical_type)
               DtDtsFreeDataType(logical_type);
            }
         }

         i++;
      }

      /* free any leftover components */
      for (j = i; j < ip->iconic_path.num_components; j++)
      {
         INC_N_CHANGES();

         XtFree(ip->iconic_path.components[j].path);
         ip->iconic_path.components[j].path = nullptr;
         XtFree(ip->iconic_path.components[j].icon_name);
         ip->iconic_path.components[j].icon_name = nullptr;
         XtDestroyWidget(ip->iconic_path.components[j].icon);
         XtDestroyWidget(ip->iconic_path.components[j].button);
      }

      ip->iconic_path.num_components = i;
      ip->iconic_path.icon_size_shown = ICON_SIZE(ip);

      XtFree(ip->iconic_path.selected_file_shown);
      ip->iconic_path.selected_file_shown = selected_path ? XtNewString(selected_path) : nullptr;
   }

   /* update component widths */
   for (i = 0; i < ip->iconic_path.num_components; i++)
   {
      /* determine width for this component */
      twidth = MIN_WD(ip);
      if (ip->iconic_path.components[i].icon->core.width > (Dimension)twidth)
         twidth = ip->iconic_path.components[i].icon->core.width;
      if (ip->iconic_path.components[i].button->core.width > (Dimension)twidth)
         twidth = ip->iconic_path.components[i].button->core.width;

      if (ip->iconic_path.components[i].button->core.width < (Dimension)twidth)
      {
         /* increment the change count */
         INC_N_CHANGES();

         /* resize */
         XmeConfigureObject(ip->iconic_path.components[i].button,
			    ip->iconic_path.components[i].button->core.x,
			    ip->iconic_path.components[i].button->core.y,
			    twidth,
			    ip->iconic_path.components[i].button->core.height,
			    0);
      }

      ip->iconic_path.components[i].width = twidth;
   }

   /* update the status message */
   if (file_mgr_data && ip->iconic_path.status_msg)
      GetStatusMsg(file_mgr_data, msg_buf);
   else
      strcpy(msg_buf, "");

   if (ip->iconic_path.msg_text == nullptr ||
       strcmp(msg_buf, ip->iconic_path.msg_text) != 0)
   {
      /* remember the new status message text */
      XtFree(ip->iconic_path.msg_text);
      ip->iconic_path.msg_text = XtNewString(msg_buf);

      if (ip->iconic_path.status_label)
      {
         /* clear the area under the old status message text */
         if (XtIsRealized((Widget)ip) &&
	     ip->iconic_path.status_label->core.x > 0)
            XClearArea(XtDisplay(ip), XtWindow(ip),
                       ip->iconic_path.status_label->core.x,
                       ip->iconic_path.status_label->core.y,
                       ip->iconic_path.status_label->core.width,
                       ip->iconic_path.status_label->core.height, False);

         /* set a new status message text */
         xm_string = XmStringCreateLocalized(msg_buf);
         XtSetArg (args[0], XmNlabelString, xm_string);
         XtSetValues(ip->iconic_path.status_label, args, 1);
         XmStringFree(xm_string);
      }
   }

   /* set widget size, if necessary */
   if (ip->core.width == 0)
      ip->core.width = DESIRED_WIDTH(ip);
   if (ip->core.height == 0)
      ip->core.height = DESIRED_HEIGHT(ip);

   /* for the layout: check how much of the path will fit */
   twidth = MWD(ip) + ip->iconic_path.dotdot_button->core.width + MWD(ip);
   if (ip->iconic_path.status_msg && ip->iconic_path.dropzone)
   {
      if (ip->iconic_path.status_label->core.width
           >= ip->iconic_path.dropzone_icon->core.width)
         twidth += ip->iconic_path.status_label->core.width + MWD(ip);
      else
         twidth += ip->iconic_path.dropzone_icon->core.width + MWD(ip);
   }
   else if (ip->iconic_path.status_msg)
      twidth += ip->iconic_path.status_label->core.width + MWD(ip);
   else if (ip->iconic_path.dropzone)
      twidth += ip->iconic_path.dropzone_icon->core.width + MWD(ip);


   for (i = ip->iconic_path.num_components; i > 0; i--)
   {
      twidth += SPC(ip) + ip->iconic_path.components[i - 1].width;
      if ((Dimension)twidth > ip->core.width)
         break;
   }

   if (i == 1 && (Dimension)(twidth - ip->iconic_path.dotdot_button->core.width - SPC(ip))
                    <= ip->core.width)
   {
      i--;
   }

   if (i != ip->iconic_path.left_component)
   {
      INC_N_CHANGES();
      ip->iconic_path.left_component = i;
   }

   /* allocate list of to-be-managed children */
   manage = (Widget *)
      XtCalloc((2*(ip->iconic_path.num_components - i) + 2), sizeof(Widget));
   nmanage = 0;

   /* position & manage the path components */
   x = MWD(ip);
   y = ip->core.height - MHT(ip) - ip->iconic_path.dotdot_button->core.height
        - SPC(ip);

   if (i > 0)
   {
      MOVE_OBJECT(ip->iconic_path.dotdot_button, x, y + SPC(ip));
      manage[nmanage++] = ip->iconic_path.dotdot_button;
      x += ip->iconic_path.dotdot_button->core.width + SPC(ip);
   }

   for (j = i; j < ip->iconic_path.num_components; j++)
   {
      MOVE_OBJECT(ip->iconic_path.components[j].icon,
                  x + SPC(ip),
                  y - ip->iconic_path.components[j].icon->core.height);
      MOVE_OBJECT(ip->iconic_path.components[j].button, x, y + SPC(ip));

      x += ip->iconic_path.components[j].width + SPC(ip);

      manage[nmanage++] = ip->iconic_path.components[j].icon;
      manage[nmanage++] = ip->iconic_path.components[j].button;
   }

   /* position & manage the status message label */
   if (ip->iconic_path.status_msg)
   {
      x = ip->core.width - MWD(ip) -
          (int)ip->iconic_path.status_label->core.width;
      if (x < 0)
         x = 0;
      y = ip->core.height - MHT(ip) -
          (int)ip->iconic_path.status_label->core.height;
      if (y < 0)
         y = 0;

      if (ip->iconic_path.status_label->core.x != x ||
          ip->iconic_path.status_label->core.y != y)
      {
          XmeConfigureObject(ip->iconic_path.status_label, x, y,
			     ip->iconic_path.status_label->core.width,
			     ip->iconic_path.status_label->core.height,
			     ip->iconic_path.status_label->core.border_width);
      }

      manage[nmanage++] = ip->iconic_path.status_label;

      y -= SPC(ip);
   }
   else
      y = ip->core.height;

   /* position & manage the drop zone icon */
   if (ip->iconic_path.dropzone)
   {
      x = ip->core.width - MWD(ip) -
          (int)ip->iconic_path.dropzone_icon->core.width;
      if (x < 0)
         x = 0;
      y = (y - (int)ip->iconic_path.dropzone_icon->core.height + 1)/2;
      if (y < 0)
         y = 0;

      MOVE_OBJECT(ip->iconic_path.dropzone_icon, x, y);

      manage[nmanage++] = ip->iconic_path.dropzone_icon;
   }


   /* if all icons are there, manage the children */
   for (i = 0; i < ip->iconic_path.num_components; i++)
      if (ip->iconic_path.components[i].icon_name == nullptr)
         break;
   if (file_mgr_data != nullptr && i == ip->iconic_path.num_components)
   {
      DPRINTF2(("IconicPath.Update: manage %d children\n", nmanage));
      XtManageChildren(manage, nmanage);
   }
   XtFree((char *)manage);

   /* reset icons_changed flag */
   ip->iconic_path.icons_changed = False;

   return n_changes;
}


/*--------------------------------------------------------------------
 * Iconic path redraw function
 *------------------------------------------------------------------*/

static void
IconicPathRedraw(
	DtIconicPathWidget ip)
{
   FileMgrRec *file_mgr_rec = (FileMgrRec *)ip->iconic_path.file_mgr_rec;
   DialogData  * dialog_data;
   FileMgrData *file_mgr_data;
   int i;
   int x, y, l;

   if ((dialog_data = _DtGetInstanceData ((XtPointer)file_mgr_rec)) == nullptr)
      return;
   file_mgr_data = (FileMgrData *) dialog_data->data;

   if (ip->iconic_path.gc == None)
   {
      XGCValues gc_values;

      gc_values.foreground = ip->manager.foreground;
      gc_values.line_width = 2;

      ip->iconic_path.gc = XCreateGC(XtDisplay(ip), XtWindow(ip),
                                     GCForeground | GCLineWidth, &gc_values);
   }

   x = MWD(ip);
   y = ip->core.height - MHT(ip) - ip->iconic_path.dotdot_button->core.height
        - SPC(ip) - ICON_HT(ip)/2;

   if (ip->iconic_path.left_component > 0)
   {
      XSetLineAttributes(XtDisplay(ip), ip->iconic_path.gc,
                         2, LineOnOffDash, CapNotLast, JoinMiter);
      XSetDashes(XtDisplay(ip), ip->iconic_path.gc, 0, "\04", 1);

      l = ip->iconic_path.dotdot_button->core.width + SPC(ip) - 3;
      l = (l/4) * 4;
      XDrawLine(XtDisplay(ip), XtWindow(ip), ip->iconic_path.gc,
                x + 2 + l, y, x + 2, y);
      x += ip->iconic_path.dotdot_button->core.width + SPC(ip);
      XSetLineAttributes(XtDisplay(ip), ip->iconic_path.gc,
                         2, LineSolid, CapNotLast, JoinMiter);
   }

   for (i = ip->iconic_path.left_component;
        i < ip->iconic_path.num_components - 1;
        i++)
   {
      if (ip->iconic_path.components[i].icon_name != nullptr &&
          ip->iconic_path.components[i+1].icon_name != nullptr)
      {
         XDrawLine(XtDisplay(ip), XtWindow(ip), ip->iconic_path.gc,
                   x + SPC(ip) +
                       ip->iconic_path.components[i].icon->core.width + 1,
                   y,
                   x + SPC(ip) +
                       ip->iconic_path.components[i].width + SPC(ip) - 1,
                   y);
      }
      x += ip->iconic_path.components[i].width + SPC(ip);
   }
}



/*--------------------------------------------------------------------
 * Class initialize
 *------------------------------------------------------------------*/

static void
ClassInitialize( void )
{   
  baseClassExtRec.record_type = XmQmotif ;
}


static void
ClassPartInitialize(
        WidgetClass w_class )
{   
    _XmFastSubclassInit( w_class, XmDRAWING_AREA_BIT) ;
    return ;
}


/*--------------------------------------------------------------------
 * Instance initialize
 *------------------------------------------------------------------*/

static void
Initialize(
        Widget rw,
        Widget nw,
        ArgList args,
        Cardinal *num_args )
{
    DtIconicPathWidget new_w = (DtIconicPathWidget) nw ;
    FileMgrRec *file_mgr_rec = (FileMgrRec *)new_w->iconic_path.file_mgr_rec;

    new_w->iconic_path.msg_text = nullptr;
    new_w->iconic_path.current_directory = nullptr;
    new_w->iconic_path.directory_shown = nullptr;
    new_w->iconic_path.selected_file_shown = nullptr;
    new_w->iconic_path.icon_size_shown = -1;
    new_w->iconic_path.status_label = nullptr;
    new_w->iconic_path.dotdot_button = nullptr;
    new_w->iconic_path.dropzone_icon = nullptr;
    new_w->iconic_path.num_components = 0;
    new_w->iconic_path.components = nullptr;
    new_w->iconic_path.left_component = 0;
    new_w->iconic_path.gc = None;

    XtAddEventHandler((Widget)new_w, ButtonReleaseMask, False,
                      IconicPathButtonPressHandler, nullptr);

    Update(new_w, file_mgr_rec, nullptr);

    return;
}


/*--------------------------------------------------------------------
 * Instance destroy
 *------------------------------------------------------------------*/

static void
Destroy(
        Widget w )
{
    DtIconicPathWidget ip = (DtIconicPathWidget) w;
    int i;

    /*
    XtFree(ip->iconic_path.current_directory);
    */
    ip->iconic_path.current_directory = nullptr;
    XtFree(ip->iconic_path.msg_text);
    ip->iconic_path.msg_text = nullptr;
    XtFree(ip->iconic_path.directory_shown);
    ip->iconic_path.directory_shown = nullptr;
    XtFree(ip->iconic_path.selected_file_shown);
    ip->iconic_path.selected_file_shown = nullptr;

    for (i = 0; i < ip->iconic_path.num_components; i++)
    {
       XtFree(ip->iconic_path.components[i].path);
       ip->iconic_path.components[i].path = nullptr;
    }

    XtFree((char *)ip->iconic_path.components);
    ip->iconic_path.components = nullptr;

    return;
}

/*--------------------------------------------------------------------
 * Popup menu support for iconic path components (Button3)
 *------------------------------------------------------------------*/

static void
FreeIconicPathPopupData( void )
{
   if (iconicPathPopupData.directory_set)
   {
      if (iconicPathPopupData.directory_set->name)
         XtFree(iconicPathPopupData.directory_set->name);

      if (iconicPathPopupData.directory_set->file_view_data)
         XtFree((char *)iconicPathPopupData.directory_set->file_view_data);

      if (iconicPathPopupData.directory_set->order_list)
         XtFree((char *)iconicPathPopupData.directory_set->order_list);

      XtFree((char *)iconicPathPopupData.directory_set);
   }

   if (iconicPathPopupData.file_data)
      FreeFileData(iconicPathPopupData.file_data, True);

   if (iconicPathPopupData.file_view_data)
      XtFree((char *)iconicPathPopupData.file_view_data);

   iconicPathPopupData.file_view_data = nullptr;
   iconicPathPopupData.directory_set = nullptr;
   iconicPathPopupData.file_data = nullptr;
}


static void
FreeIconicPathPopupDataTimeout(
        XtPointer client_data,
        XtIntervalId *id)
{
   (void)client_data;
   (void)id;

   iconicPathPopupFreeTimer = (XtIntervalId)0;
   if (iconicPathPopupFileMgrData &&
       iconicPathPopupFileMgrData->popup_menu_icon ==
          iconicPathPopupData.file_view_data)
      iconicPathPopupFileMgrData->popup_menu_icon = nullptr;
   iconicPathPopupFileMgrData = nullptr;
   FreeIconicPathPopupData();
}


static void
IconicPathPopupMenuUnmapCB(
        Widget w,
        XtPointer client_data,
        XtPointer call_data )
{
   FileMgrRec *file_mgr_rec = nullptr;
   DialogData *dialog_data;
   FileMgrData *file_mgr_data;
   Arg args[1];

   (void)client_data;
   (void)call_data;

   XtSetArg(args[0], XmNuserData, &file_mgr_rec);
   XtGetValues(w, args, 1);
   if (file_mgr_rec &&
       (dialog_data = _DtGetInstanceData((XtPointer)file_mgr_rec)) != nullptr)
      iconicPathPopupFileMgrData = (FileMgrData *)dialog_data->data;

   /*
    * The shared File Manager popup menu can unmap before the selected
    * action callback runs; defer freeing our synthetic FileViewData until
    * the current dispatch completes to avoid use-after-free crashes.
    */
   if (iconicPathPopupFreeTimer == (XtIntervalId)0)
      iconicPathPopupFreeTimer =
         XtAppAddTimeOut(XtWidgetToApplicationContext(w), 0,
                         FreeIconicPathPopupDataTimeout, nullptr);
}


static void
EnsureIconicPathPopupUnmapInstalled( void )
{
   if (iconicPathPopupUnmapInstalled)
      return;

   if (fileMgrPopup.menu == nullptr)
      return;

   XtAddCallback(fileMgrPopup.menu, XmNunmapCallback,
                 IconicPathPopupMenuUnmapCB, nullptr);
   iconicPathPopupUnmapInstalled = True;
}


static FileViewData *
CreateIconicPathPopupFileViewData(
        FileMgrData *file_mgr_data,
        const char *directory_path,
        Widget posting_widget )
{
   DirectorySet *ds;
   FileViewData *fvd;
   FileData *fd;
   char parent[MAX_PATH];
   const char *base;
   const char *slash;

   if (directory_path == nullptr || directory_path[0] != '/')
      return nullptr;

   if (strcmp(directory_path, "/") == 0)
   {
      strcpy(parent, "/");
      base = nullptr;
   }
   else
   {
      slash = strrchr(directory_path, '/');
      if (slash == nullptr)
         return nullptr;
      if (slash == directory_path)
      {
         strcpy(parent, "/");
         base = slash + 1;
      }
      else
      {
         size_t len = (size_t)(slash - directory_path);
         if (len >= sizeof(parent))
            return nullptr;
         memcpy(parent, directory_path, len);
         parent[len] = '\0';
         base = slash + 1;
      }
   }

   fd = ReadFileData(parent, (char *)base);
   if (fd == nullptr)
      return nullptr;

   if (strcmp(directory_path, "/") == 0)
   {
      XtFree(fd->action_name);
      fd->action_name = XtNewString("/");
      fd->is_subdir = True;
   }

   ds = (DirectorySet *)XtMalloc(sizeof(DirectorySet));
   memset(ds, 0, sizeof(DirectorySet));
   ds->name = XtNewString(parent);
   ds->file_count = 1;
   ds->file_view_data = (FileViewData **)XtMalloc(sizeof(FileViewData *));
   ds->order_list = (FileViewData **)XtMalloc(sizeof(FileViewData *));
   ds->filtered_file_count = 1;
   ds->invisible_file_count = 0;
   ds->file_mgr_data = (XtPointer)file_mgr_data;

   fvd = (FileViewData *)XtMalloc(sizeof(FileViewData));
   memset(fvd, 0, sizeof(FileViewData));
   fvd->directory_set = (XtPointer)ds;
   fvd->file_data = fd;
   fvd->displayed = True;
   fvd->widget = posting_widget;

   ds->file_view_data[0] = fvd;
   ds->order_list[0] = fvd;

   iconicPathPopupData.file_view_data = fvd;
   iconicPathPopupData.directory_set = ds;
   iconicPathPopupData.file_data = fd;

   return fvd;
}


static void
IconicPathButtonPressHandler(
        Widget wid,
        XtPointer client_data,
        XEvent *event,
        Boolean *cont )
{
   DtIconicPathWidget ip;
   FileMgrRec *file_mgr_rec;
   DialogData  *dialog_data;
   FileMgrData *file_mgr_data;
   Widget child;
   int i = -1;
   XButtonEvent *be;

   (void)client_data;
   (void)cont;

   ip = (DtIconicPathWidget)wid;

   if (event == nullptr || event->type != ButtonRelease)
      return;

   be = (XButtonEvent *)event;
   if ((int)be->button != bMenuButton)
      return;

   child = XmObjectAtPoint((Widget)ip, (Position)be->x, (Position)be->y);
   if (child == nullptr)
      return;

   if (child == ip->iconic_path.dotdot_button)
   {
      i = ip->iconic_path.left_component - 1;
   }
   else
   {
      int k;
      for (k = 0; k < ip->iconic_path.num_components; k++)
      {
         if (child == ip->iconic_path.components[k].button ||
             child == ip->iconic_path.components[k].icon)
         {
            i = k;
            break;
         }
      }
   }

   if (i < 0 || i >= ip->iconic_path.num_components)
      return;

   if (!XtIsSensitive(child))
      return;

   file_mgr_rec = (FileMgrRec *) ip->iconic_path.file_mgr_rec;
   if ((dialog_data = _DtGetInstanceData ((XtPointer)file_mgr_rec)) == nullptr)
      return;
   file_mgr_data = (FileMgrData *) dialog_data->data;

   UnpostTextField(file_mgr_data);

   EnsureIconicPathPopupUnmapInstalled();

   if (iconicPathPopupFreeTimer != (XtIntervalId)0)
   {
      XtRemoveTimeOut(iconicPathPopupFreeTimer);
      iconicPathPopupFreeTimer = (XtIntervalId)0;
   }

   if (fileMgrPopup.menu == nullptr || !XtIsManaged(fileMgrPopup.menu))
      FreeIconicPathPopupData();

   if (CreateIconicPathPopupFileViewData(file_mgr_data,
         ip->iconic_path.components[i].path, child) == nullptr)
      return;

   FmPopup(child, (XtPointer)iconicPathPopupData.file_view_data, event,
           file_mgr_data);
}


/*--------------------------------------------------------------------
 * General redisplay function called on exposure events
 *------------------------------------------------------------------*/

static void
Redisplay(
        Widget wid,
        XEvent *event,
        Region region )
{
    DtIconicPathWidget ip = (DtIconicPathWidget) wid ;

    IconicPathRedraw (ip);

    XmeRedisplayGadgets( (Widget) ip, event, region);
    return ;
}


/*--------------------------------------------------------------------
 * Resize
 *------------------------------------------------------------------*/

static void
Resize(
        Widget wid )
{
    DtIconicPathWidget ip = (DtIconicPathWidget) wid ;
    FileMgrRec *file_mgr_rec = (FileMgrRec *)ip->iconic_path.file_mgr_rec;
    DialogData  *dialog_data;
    FileMgrData *file_mgr_data;

    if ((dialog_data = _DtGetInstanceData ((XtPointer)file_mgr_rec)) == nullptr)
       return;
    file_mgr_data = (FileMgrData *) dialog_data->data;

    Update(ip, file_mgr_rec, file_mgr_data);
    return ;
}



/*--------------------------------------------------------------------
 * GeometryManager
 *------------------------------------------------------------------*/

static XtGeometryResult
GeometryManager(
        Widget w,
        XtWidgetGeometry *request,
        XtWidgetGeometry *reply )
{
    DtIconicPathWidget ip;

    ip = (DtIconicPathWidget) w->core.parent;

    if (IsQueryOnly(request)) return XtGeometryYes;

    if (IsWidth(request)) w->core.width = request->width;
    if (IsHeight(request)) w->core.height = request->height;
    if (IsBorder(request)) w->core.border_width = request->border_width;

    /* @@@ adjust layout ? */

    return XtGeometryYes;
}


/*--------------------------------------------------------------------
 * Re-layout children
 *------------------------------------------------------------------*/

static void
ChangeManaged(
        Widget wid )
{
    DtIconicPathWidget ip = (DtIconicPathWidget) wid ;
    XtWidgetProc manager ;

    XmeNavigChangeManaged((Widget) ip) ;

    return;
}


/*--------------------------------------------------------------------
 * SetValues
 *------------------------------------------------------------------*/

static Boolean
SetValues(
        Widget cw,
        Widget rw,
        Widget nw,
        ArgList args,
        Cardinal *num_args )
{
    DtIconicPathWidget current = (DtIconicPathWidget) cw ;
    DtIconicPathWidget ip = (DtIconicPathWidget) nw ;
    FileMgrRec *file_mgr_rec = (FileMgrRec *)ip->iconic_path.file_mgr_rec;
    DialogData *dialog_data;
    FileMgrData *file_mgr_data;
    Boolean redisplay;

    dialog_data = _DtGetInstanceData ((XtPointer)file_mgr_rec);
    file_mgr_data = dialog_data? (FileMgrData *) dialog_data->data: nullptr;

    redisplay = (Update(ip, file_mgr_rec, file_mgr_data) > 0);

    if (XtHeight(ip) != DESIRED_HEIGHT(ip)
        || (Dimension)XtWidth(ip) < (Dimension)DESIRED_WIDTH(ip))
    {
       XtWidgetGeometry request;
       XtWidgetGeometry reply;

       request.request_mode = 0;
       if (XtHeight(ip) != DESIRED_HEIGHT(ip))
       {
          request.request_mode |= CWHeight;
          request.height = DESIRED_HEIGHT(ip);
       }
       if ((Dimension)XtWidth(ip) < (Dimension)DESIRED_WIDTH(ip))
       {
          request.request_mode |= CWWidth;
          request.width = DESIRED_WIDTH(ip);
       }

       if (XtMakeGeometryRequest(nw, &request, &reply) != XtGeometryNo)
          Update(ip, file_mgr_rec, file_mgr_data);

       redisplay = True;
    }

    return redisplay;
}


/*--------------------------------------------------------------------
 * QueryGeometry
 *------------------------------------------------------------------*/

static XtGeometryResult
QueryGeometry(
        Widget wid,
        XtWidgetGeometry *intended,
        XtWidgetGeometry *desired )
{
    DtIconicPathWidget ip = (DtIconicPathWidget) wid ;

    desired->width = DESIRED_WIDTH(ip);
    desired->height = DESIRED_HEIGHT(ip);

    /* deal with user initial size setting */
    if (!XtIsRealized(wid))
    {
	if (XtWidth(wid) != 0) desired->width = XtWidth(wid) ;
	if (XtHeight(wid) != 0) desired->height = XtHeight(wid) ;
    }	

    return XmeReplyToQueryGeometry(wid, intended, desired) ;
}

static XmNavigability
WidgetNavigable(
        Widget wid)
{
  if(    wid->core.sensitive
     &&  wid->core.ancestor_sensitive
     &&  ((XmManagerWidget) wid)->manager.traversal_on    )
    {
      XmNavigationType nav_type
	                   = ((XmManagerWidget) wid)->manager.navigation_type ;

      if(    (nav_type == XmSTICKY_TAB_GROUP)
	 ||  (nav_type == XmEXCLUSIVE_TAB_GROUP)
         ||  (    (nav_type == XmTAB_GROUP)
	      &&  !_XmShellIsExclusive( wid))    )
	{
	  return XmDESCENDANTS_TAB_NAVIGABLE ;
	}
    }
  return XmNOT_NAVIGABLE ;
}


/*--------------------------------------------------------------------
 * _DtCreateIconicPath: creates and returns a IconicPath widget.
 *------------------------------------------------------------------*/

Widget
_DtCreateIconicPath(
        Widget p,
        String name,
        ArgList args,
        Cardinal n )
{
    return( XtCreateWidget( name, dtIconicPathWidgetClass, p, args, n)) ;
}


/*--------------------------------------------------------------------
 * UpdateIconicPath: update IconicPath widget.
 *------------------------------------------------------------------*/

void
DtUpdateIconicPath(
	FileMgrRec *file_mgr_rec,
	FileMgrData *file_mgr_data,
	Boolean icons_changed)
{
   Arg args[8];

   XtSetArg (args[0], DtNfileMgrRec, file_mgr_rec);
   XtSetArg (args[1], DtNcurrentDirectory, file_mgr_data->current_directory);
   XtSetArg (args[2], DtNlargeIcons, file_mgr_data->view == BY_NAME_AND_ICON);
   XtSetArg (args[3], DtNextraLargeIcons,
             file_mgr_data->view == BY_NAME_AND_EXTRA_LARGE_ICON);
   XtSetArg (args[4], DtNiconsChanged, icons_changed);
   XtSetArg (args[5], "statusMsg", !file_mgr_data->show_status_line);
   XtSetValues(file_mgr_rec->iconic_path_da, args, 6);
}
