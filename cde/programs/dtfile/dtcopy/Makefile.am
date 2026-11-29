MAINTAINERCLEANFILES = Makefile.in

bin_PROGRAMS = dtfile_copy

dtfile_copy_CFLAGS = -DSHAPE $(CK_HARDENING_PHASE2_FLAGS)

dtfile_copy_LDADD = $(DTCLIENTLIBS) $(XTOOLLIB) $(TIRPCLIB) 

dtfile_copy_SOURCES = main_dtcopy.c   copydialog.c    overwrtdialog.c dosync.c \
		      fsrtns.c  utils.c  errordialog.c   sharedFuncs.c OperationOutcome.h
