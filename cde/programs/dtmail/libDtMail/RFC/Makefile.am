MAINTAINERCLEANFILES = Makefile.in

noinst_LIBRARIES = libRFC.a

libRFC_a_CXXFLAGS = -I../Common -I../../include -I../../include/utils \
		    -I$(top_srcdir)/programs/dtmail/libDtMail/Common \
		    -I$(top_srcdir)/programs/dtmail/include \
		    -I$(top_srcdir)/programs/dtmail/include/utils \
		    -DTTLOCK_OFF

if SOLARIS
libRFC_a_CXXFLAGS += -DMMAP_NORESERVE
endif

libRFC_a_SOURCES = AliasExpand.C           MailboxFiles.C \
		    MIMEBodyPart.C          MIMEPartial.C \
		    RFCBodyPart.C \
		    RFCEnvelope.C           RFCFormat.C \
		    RFCMIME.C               RFCMailBox.C \
		    RFCMailValues.C         RFCMessage.C \
		    RFCTransport.C          SunV3.C \
		    V3BodyPart.C

libRFC_a_CXXFLAGS += $(CK_HARDENING_PHASE2_FLAGS)
