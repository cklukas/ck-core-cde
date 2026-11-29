MAINTAINERCLEANFILES = Makefile.in

bin_PROGRAMS = rpc.cmsd

rpc_cmsd_CFLAGS = -I$(top_builddir)/lib/csa -I$(top_srcdir)/lib/csa \
	$(DT_INCDIR) $(CSA_INCDIR)

rpc_cmsd_LDADD = $(LIBCSA) $(DTCLIENTLIBS) $(TIRPCLIB) $(XTOOLLIB)

if SOLARIS
rpc_cmsd_LDADD += -lsocket -lnsl -lintl
endif

rpc_cmsd_SOURCES = parser.c access.c callback.c cmscalendar.c cmsloop.c	\
		   cmsconvert.c cmsentry.c cmsmatch.c delete.c		\
		   garbage.c insert.c lexit.c list.c log.c lookup.c	\
		   reclotick.c recount.c relasttick.c reminder.c	\
		   renexttick.c repeat.c reprevtick.c rerule.c		\
		   reutil.c tree.c utility.c v4ops.c v5ops.c		\
		   cmsfunc.c programtable.c rtable2.c rtable3.c		\
		   rtable4.c svcmain.c update.c access.h cmsentry.h	\
		   insert.h parser.h tree.h callback.h cmsmatch.h	\
		   lexer.h reminder.h update.h cmsattr.h data.h		\
		   list.h repeat.h utility.h cmscalendar.h delete.h	\
		   log.h reutil.h v4ops.h cmsconvert.h garbage.h	\
		   lookup.h rpcextras.h v5ops.h cmsloop.h

BUILT_SOURCES = parser.c parser.h
CLEANFILES = parser.c parser.h y.tab.c  y.tab.h

AM_YFLAGS = -d

parser.c parser.h: parser.y
	$(YACC) $(AM_YFLAGS) $<
	$(SED) -e "s/yy/yyy/g" -e "/# line/d" y.tab.c > parser.c
	$(SED) -e 's/yy/yyy/g' y.tab.h >  parser.h

# The request-path tests compile the production log.c and cmsfunc.c, rtable4.c
# and the libcsa sources they exercise with the sanitizers, and link them with
# the built rpc.cmsd, so they check the code that is shipped.
EXTRA_DIST = tests/check-requests.py tests/requests-test.c \
	     tests/check-loop.py tests/loop-test.c \
	     tests/check-rb-status.py tests/check-rb-status.c \
	     tests/check-tree-list-alloc.py tests/check-tree-list-alloc.c \
	     tests/check-peercred.py

check-local:
	CC="$(CC)" python3 $(srcdir)/tests/check-rb-status.py
	CC="$(CC)" python3 $(srcdir)/tests/check-tree-list-alloc.py
	CC="$(CC)" python3 $(srcdir)/tests/check-peercred.py
	CMSD_COMPILE='$(CC) $(DEFS) $(DEFAULT_INCLUDES) $(INCLUDES) $(AM_CPPFLAGS) $(CPPFLAGS) $(rpc_cmsd_CFLAGS) $(AM_CFLAGS) $(CFLAGS)' \
	CMSD_LINK='$(LIBTOOL) --tag=CC --mode=link $(CCLD) $(AM_CFLAGS) $(CFLAGS) $(AM_LDFLAGS) $(LDFLAGS)' \
	CMSD_LIBS='$(rpc_cmsd_LDADD) $(LIBS)' \
	python3 $(srcdir)/tests/check-loop.py $(srcdir)
	CMSD_COMPILE='$(CC) $(DEFS) $(DEFAULT_INCLUDES) $(INCLUDES) $(AM_CPPFLAGS) $(CPPFLAGS) $(rpc_cmsd_CFLAGS) $(AM_CFLAGS) $(CFLAGS)' \
	CMSD_LINK='$(LIBTOOL) --tag=CC --mode=link $(CCLD) $(AM_CFLAGS) $(CFLAGS) $(AM_LDFLAGS) $(LDFLAGS)' \
	CMSD_OBJECTS='$(rpc_cmsd_OBJECTS)' \
	CMSD_LIBS='$(rpc_cmsd_LDADD) $(LIBS)' \
	python3 $(srcdir)/tests/check-requests.py $(srcdir) $(top_srcdir)/lib/csa $(top_builddir)/lib/csa

rpc_cmsd_CFLAGS += $(CK_HARDENING_PHASE2_FLAGS)
