unixdir = $(CDE_INSTALLATION_TOP)/app-defaults/C

MAINTAINERCLEANFILES = Makefile.in

lib_LTLIBRARIES = libDtWidget.la

AM_CPPFLAGS = -DCDE_INSTALLATION_TOP=$(CDE_INSTALLATION_TOP) $(DT_INCDIR)

libDtWidget_la_CFLAGS = -DI18N_MSG -DMULTIBYTE

# in order to try to keep lib versions the same across platforms, (2.1.0)
if BSD
libDtWidget_la_LDFLAGS = -version-info 2:1:0
else
libDtWidget_la_LDFLAGS = -version-info 3:0:1
endif

if SOLARIS
libDtWidget_la_CFLAGS += -DNO_REGCOMP
libDtWidget_la_LIBADD = -lw -lintl
endif


libDtWidget_la_SOURCES = ComboBox.c      Control.c       DialogBox.c \
			 DtMsgs.c        DtStrDefs.c     EditAreaData.c \
			 EditCalls.c     Editor.c        Icon.c \
			 MenuButton.c    NewCvt.c        SearchCalls.c \
			 SearchDlg.c     SpinBox.c       TitleBox.c \
			 View.c \
			 Toolbar.c       ToolbarCatalog.c ToolbarCustomize.c \
			 ToolbarIcon.c   ToolbarModel.c  ToolbarPng.c

noinst_HEADERS = ToolbarI.h ToolbarModelI.h

EXTRA_DIST = tests/check-control-image-scale.py tests/check-control-image-scale.c \
	     tests/check-icon-live-scale.py tests/check-icon-live-scale.c \
	     tests/check-date-sheet-layout.py tests/check-date-sheet-layout.c \
	     tests/check-editor-hscrollbar.py tests/check-editor-hscrollbar.c \
	     tests/check-toolbar-model.py tests/check-toolbar-model.c \
	     tests/check-toolbar-icons.py tests/check-toolbar-icons.c \
	     tests/check-toolbar-layout.py tests/check-toolbar-layout.c

check-local:
	CC="$(CC)" python3 $(srcdir)/tests/check-toolbar-model.py
	CC="$(CC)" python3 $(srcdir)/tests/check-toolbar-icons.py
	CC="$(CC)" CPPFLAGS="$(CPPFLAGS) $(X_CFLAGS)" LDFLAGS="$(LDFLAGS)" \
	DTWIDGET_BUILDDIR="$(abs_builddir)" \
	python3 $(srcdir)/tests/check-toolbar-layout.py
	CC="$(CC)" CPPFLAGS="$(CPPFLAGS) $(X_CFLAGS)" LDFLAGS="$(LDFLAGS)" \
	DTWIDGET_BUILDDIR="$(abs_builddir)" \
	python3 $(srcdir)/tests/check-control-image-scale.py
	CC="$(CC)" CPPFLAGS="$(CPPFLAGS) $(X_CFLAGS)" LDFLAGS="$(LDFLAGS)" \
	DTWIDGET_BUILDDIR="$(abs_builddir)" \
	python3 $(srcdir)/tests/check-icon-live-scale.py
	CC="$(CC)" CPPFLAGS="$(CPPFLAGS) $(X_CFLAGS)" LDFLAGS="$(LDFLAGS)" \
	DTWIDGET_BUILDDIR="$(abs_builddir)" \
	python3 $(srcdir)/tests/check-date-sheet-layout.py
	CC="$(CC)" CPPFLAGS="$(CPPFLAGS) $(X_CFLAGS)" LDFLAGS="$(LDFLAGS)" \
	DTWIDGET_BUILDDIR="$(abs_builddir)" \
	python3 $(srcdir)/tests/check-editor-hscrollbar.py

# cpp this...
BUILT_SOURCES = UNIXbindings
CLEANFILES = UNIXbindings

UNIXbindings: UNIXbindings.cpp
	$(RM) $@
	$(GENCPP) -P -DXCOMM=# $(AM_CPPFLAGS) $< > $@
