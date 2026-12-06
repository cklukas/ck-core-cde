MAINTAINERCLEANFILES = Makefile.in

SUBDIRS = il

cfgdir = $(CDE_INSTALLATION_TOP)/config/svc
dist_cfg_DATA = CDE.lcx


lib_LTLIBRARIES = libDtHelp.la

EXTRA_DIST = tests/check-help-strings.py tests/help-strings.c \
	     tests/check-display-area-theme-sync.py tests/check-display-area-theme-sync.c \
	     tests/check-realloc-failures.py tests/check-realloc-failures.c \
	     tests/realloc-inject.h \
	     tests/check-access-uncompress-temp.py tests/check-access-uncompress-temp.c \
	     tests/check-canvas-interp-temp.py tests/check-canvas-interp-temp.c \
	     tests/check-sdl-attributes.py tests/check-sdl-attributes.c \
	     tests/check-stream-end.py tests/check-stream-end.c \
	     tests/check-xft-fontlist-property.py tests/check-xft-fontlist-property.c \
	     tests/check-help-reading-surface.py tests/check-help-reading-surface.c \
	     tests/check-help-live-scale.py tests/check-help-live-scale.c \
	     tests/check-help-toolbar.py tests/check-help-toolbar.c

check-local:
	CC="$(CC)" python3 $(srcdir)/tests/check-help-strings.py
	CC="$(CC)" python3 $(srcdir)/tests/check-display-area-theme-sync.py
	CC="$(CC)" python3 $(srcdir)/tests/check-xft-fontlist-property.py
	CC="$(CC)" LDFLAGS="$(LDFLAGS)" python3 $(srcdir)/tests/check-help-reading-surface.py
	CC="$(CC)" CPPFLAGS="$(CPPFLAGS) $(AM_CPPFLAGS)" LDFLAGS="$(LDFLAGS)" DTHELP_BUILDDIR="$(builddir)" python3 $(srcdir)/tests/check-help-live-scale.py
	CC="$(CC)" python3 $(srcdir)/tests/check-access-uncompress-temp.py
	CC="$(CC)" python3 $(srcdir)/tests/check-canvas-interp-temp.py
	CC="$(CC)" python3 $(srcdir)/tests/check-stream-end.py
	CC="$(CC)" python3 $(srcdir)/tests/check-help-toolbar.py
	CC="$(CC)" LDFLAGS="$(LDFLAGS)" python3 $(srcdir)/tests/check-realloc-failures.py \
	    --library-dir .libs --library-dir ../DtSearch/.libs \
	    --library-dir ../DtSvc/.libs --library-dir ../tt/lib/.libs \
	    --library-dir ../DtXinerama/.libs
	CC="$(CC)" LDFLAGS="$(LDFLAGS)" python3 $(srcdir)/tests/check-sdl-attributes.py \
	    --library-dir .libs --library-dir ../DtSearch/.libs \
	    --library-dir ../DtSvc/.libs --library-dir ../tt/lib/.libs \
	    --library-dir ../DtXinerama/.libs

libDtHelp_la_CFLAGS = -I./il -I$(srcdir)/il -I./jpeg -I$(srcdir)/jpeg \
	-I../DtSvc/DtUtil2 -DDTLIB \
		      -DCDE_INSTALLATION_TOP='"$(CDE_INSTALLATION_TOP)"' \
		      -DCDE_CONFIGURATION_TOP='"$(CDE_CONFIGURATION_TOP)"' \
		      @DT_INCDIR@ @DTI_INCDIR@

# The help dialog's toolbar is the shared DtToolbar of libDtWidget, which is
# built before DtHelp and does not use it.
libDtHelp_la_LIBADD = $(JPEGLIB) il/libil.la $(LIBWIDGET) $(LTLIBICONV)

if SOLARIS
libDtHelp_la_LIBADD += -lw -lgen
endif


libDtHelp_la_SOURCES = Actions.c       AsciiSpc.c      Callbacks.c \
		       Destroy.c       Environ_c.c     FileListUtils.c \
		       FileUtils.c     Font.c          Format.c \
		       FormatMan.c     FormatTerm.c    GifUtils.c \
		       GlobSearch.c    Graphics.c      HelpAccess.c \
		       HelpDialog.c    HelpQuickD.c    HelpUtil.c \
		       Helpos.c        History.c       HourGlass.c \
		       HyperText.c     JpegUtils.c     Messages.c \
		       PathArea.c      Print.c         Resize.c \
		       SetList.c       VolSelect.c     XInterface.c \
		       XUICreate.c     XbmUtils.c      Access.c     \
		       AccessCCDF.c    AccessSDL.c     CCDFUtil.c   \
		       CleanUp.c       FontAttr.c      FormatCCDF.c \
		       FormatSDL.c     FormatUtil.c    GenUtils.c   \
		       Obsolete.c      StringFuncs.c   UtilSDL.c    \
		       bufio.c         decompress.c    HelpXlate.c  \
		       Canvas.c        CanvasOs.c      CvString.c \
		       Layout.c        LayoutUtil.c    LinkMgr.c \
		       Selection.c     VirtFuncs.c     HelpToolbar.c

# in order to try to keep lib versions the same across platforms, (2.1.0)
if BSD
libDtHelp_la_LDFLAGS = -version-info 2:1:0
else
libDtHelp_la_LDFLAGS = -version-info 3:0:1
endif
