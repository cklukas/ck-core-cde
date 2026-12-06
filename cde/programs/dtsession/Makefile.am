MAINTAINERCLEANFILES = Makefile.in

bin_PROGRAMS = dtsession

EXTRA_DIST = tests/check-session-properties.py tests/check-database-write.py \
             tests/check-database-arrays.py tests/check-privileges.py \
             tests/check-lock-authentication.py tests/check-pam-lock.py \
             tests/check-signals.py \
             tests/check-session-save.py \
             tests/check-session-files.py tests/check-session-parsers.py \
             tests/check-palette-parser.py tests/check-xsmp.py \
             tests/check-client-start.py \
             tests/check-ice-authority.py \
             tests/check-startup-resources.py \
             tests/check-debug-code.py \
             tests/check-xft-session-resources.py

check-local:
	CC="$(CC)" python3 $(srcdir)/tests/check-session-properties.py
	CC="$(CC)" python3 $(srcdir)/tests/check-database-write.py
	CC="$(CC)" python3 $(srcdir)/tests/check-database-arrays.py
	CC="$(CC)" python3 $(srcdir)/tests/check-privileges.py
	CC="$(CC)" python3 $(srcdir)/tests/check-lock-authentication.py
	CC="$(CC)" python3 $(srcdir)/tests/check-pam-lock.py
	CC="$(CC)" python3 $(srcdir)/tests/check-signals.py
	CC="$(CC)" python3 $(srcdir)/tests/check-session-save.py
	CC="$(CC)" python3 $(srcdir)/tests/check-session-files.py
	CC="$(CC)" python3 $(srcdir)/tests/check-session-parsers.py
	CC="$(CC)" python3 $(srcdir)/tests/check-palette-parser.py
	CC="$(CC)" python3 $(srcdir)/tests/check-xsmp.py
	CC="$(CC)" python3 $(srcdir)/tests/check-client-start.py
	CC="$(CC)" python3 $(srcdir)/tests/check-ice-authority.py
	CC="$(CC)" python3 $(srcdir)/tests/check-startup-resources.py
	CC="$(CC)" python3 $(srcdir)/tests/check-debug-code.py
	CC="$(CC)" CPPFLAGS="$(CPPFLAGS) $(X_CFLAGS)" LDFLAGS="$(LDFLAGS) $(X_LIBS)" \
	DTSESSION_BUILDDIR="$(abs_builddir)" \
	python3 $(srcdir)/tests/check-xft-session-resources.py

bin_SCRIPTS = dtsession_res

dtsession_CFLAGS = -DCDE_INSTALLATION_TOP=\"$(CDE_INSTALLATION_TOP)\" \
          -DCDE_CONFIGURATION_TOP=\"$(CDE_CONFIGURATION_TOP)\" \
	  -Ddtsession

dtsession_SOURCES = SmMain.c SmHelp.c SmGlobals.c SmCommun.c		\
	SmError.c SmProperty.c SmProtocol.c SmSave.c SmScreen.c		\
	SmRestore.c SmUI.c SmWindow.c SmLock.c SrvPalette.c		\
	SrvFile_io.c SmStrDefs.c SmConMgmt.c SmXSMP.c SmAuth.c		\
	SmWatch.c SmProp.c SmDB.c OWsync.h SmGlobals.h SmProperty.h	\
	SmScreen.h SmXSMP.h SmAuth.h Sm.h SmProp.h SmUI.h		\
	SrvFile_io.h SmCommun.h SmHelp.h SmProtocol.h SmWatch.h Srv.h	\
	SmConMgmt.h SmResource.h SmWindow.h SrvPalette.h	\
	SmDB.h SmLock.h SmRestore.h SmXdef.h SmError.h			\
	SmSave.h SmXrm.h SmPriv.c SmPriv.h SmFiles.c SmFiles.h		\
	SmPam.c SmPam.h SmWayland.c SmWayland.h


dtsession_LDADD = $(DTCLIENTLIBS) $(XTOOLLIB) $(PAMLIB)

if BUILD_DTWM_WAYLAND
SM_WL_GEN = ext-session-lock-v1-client-protocol.h \
            ext-session-lock-v1-protocol.c \
            ext-idle-notify-v1-client-protocol.h \
            ext-idle-notify-v1-protocol.c
nodist_dtsession_SOURCES = $(SM_WL_GEN)
dtsession_CFLAGS += -DBUILD_DTWM_WAYLAND=1 $(WAYLAND_CLIENT_CFLAGS)
dtsession_LDADD += $(WAYLAND_CLIENT_LIBS)

ext-session-lock-v1-client-protocol.h: $(WAYLAND_PROTOCOLS_DATADIR)/staging/ext-session-lock/ext-session-lock-v1.xml
	$(WAYLAND_SCANNER) client-header $< $@

ext-session-lock-v1-protocol.c: $(WAYLAND_PROTOCOLS_DATADIR)/staging/ext-session-lock/ext-session-lock-v1.xml
	$(WAYLAND_SCANNER) private-code $< $@

ext-idle-notify-v1-client-protocol.h: $(WAYLAND_PROTOCOLS_DATADIR)/staging/ext-idle-notify/ext-idle-notify-v1.xml
	$(WAYLAND_SCANNER) client-header $< $@

ext-idle-notify-v1-protocol.c: $(WAYLAND_PROTOCOLS_DATADIR)/staging/ext-idle-notify/ext-idle-notify-v1.xml
	$(WAYLAND_SCANNER) private-code $< $@
endif

# The file of the PAM service that unlocks the display, where config/Makefile.am
# installs it.  dtsession checks for it when it starts and before it locks.
if HAS_PAM_LIBRARY
if FREEBSD
dtsession_CFLAGS += -DSM_PAM_SERVICE_FILE=\"/usr/local/etc/pam.d/dtsession\"
else
dtsession_CFLAGS += -DSM_PAM_SERVICE_FILE=\"/etc/pam.d/dtsession\"
endif
endif

if SOLARIS
dtsession_SOURCES += OWsync.c
dtsession_LDADD += -lelf
endif

if LINUX
dtsession_CFLAGS += -DUSE_X11SSEXT
dtsession_LDADD += $(TIRPCLIB) -lXss
endif

if BSD
dtsession_CFLAGS += -DUSE_X11SSEXT
dtsession_LDADD +=  -lXss
endif

DTSM_CMD1 = $(CDE_INSTALLATION_TOP)/bin/dtaction OpenHomeDir
DTSM_CMD2 = $(CDE_INSTALLATION_TOP)/bin/dtfile -dir ~ -geometry +700+0
DTSM_CMD4 = $(CDE_INSTALLATION_TOP)/bin/dthelpview -helpVolume Intromgr
DTSM_CMD5 = $(CDE_INSTALLATION_TOP)/bin/dtaction Dthelpgen_delay

LOCAL_CPP_DEFINES = -DCDE_CONFIGURATION_TOP=$(CDE_CONFIGURATION_TOP) \
		    -DCDE_INSTALLATION_TOP=$(CDE_INSTALLATION_TOP) \
		    -DXRDB=$(XRDB) \
		    -DKORNSHELL=$(KSH) \
		    -DDTSM_CMD1="\"$(DTSM_CMD1)\"" \
		    -DDTSM_CMD2="\"$(DTSM_CMD2)\"" \
		    -DDTSM_CMD4="\"$(DTSM_CMD4)\"" \
		    -DDTSM_CMD5="\"$(DTSM_CMD5)\""

SUBDIRS = config

if LINUX
LOCAL_CPP_DEFINES += -Dlinux -D__linux__
endif

if FREEBSD
LOCAL_CPP_DEFINES += -DFREEBSD -D__FreeBSD__
endif

if SOLARIS
LOCAL_CPP_DEFINES += -Dsun
endif

if OPENBSD
LOCAL_CPP_DEFINES += -D__OpenBSD__
endif

if NETBSD
LOCAL_CPP_DEFINES += -D__NetBSD__
endif

if BSD
LOCAL_CPP_DEFINES += -DCSRG_BASED
endif


BUILT_SOURCES = Dtsession dtloadresources dtsession.msg sys.font	\
	sys.resources sys.resources.ive sys.session sys.session.ive
if BUILD_DTWM_WAYLAND
BUILT_SOURCES += $(SM_WL_GEN)
endif
CLEANFILES = $(BUILT_SOURCES)

Dtsession: Dtsession.src
	$(RM) $@
	$(GENCPP) -P -DXCOMM=# $(LOCAL_CPP_DEFINES) $< > $@

dtsession_res: dtloadresources
	$(RM) $@
	$(LN_S) $< $@

dtloadresources: dtloadresources.src
	$(RM) $@
	$(GENCPP) -P -DXCOMM=# $(LOCAL_CPP_DEFINES) $< > $@
	chmod 755 $@

dtsession.msg: dtsession.msg.src
	$(RM) $@
	$(GENCPP) -P -DXCOMM=# $(LOCAL_CPP_DEFINES) $< > $@

sys.font: sys.font.src
	$(RM) $@
	$(GENCPP) -P -DXCOMM=# $(LOCAL_CPP_DEFINES) $< > $@

sys.resources: sys.resources.src
	$(RM) $@
	$(GENCPP) -P -DXCOMM=# $(LOCAL_CPP_DEFINES) $< > $@

sys.resources.ive: sys.resources.src
	$(RM) $@
	$(GENCPP) -P -DXCOMM=# $(LOCAL_CPP_DEFINES) -DIVE $< > $@

sys.session: sys.session.src
	$(RM) $@
	$(GENCPP) -P -DXCOMM=# $(LOCAL_CPP_DEFINES) $< > $@

sys.session.ive: sys.session.src
	$(RM) $@
	$(GENCPP) -P -DXCOMM=# $(LOCAL_CPP_DEFINES) -DIVE $< > $@
