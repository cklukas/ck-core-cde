MAINTAINERCLEANFILES = Makefile.in

bin_PROGRAMS = dtmail

dtmail_CXXFLAGS = -I../include -I../include/MotifApp -I../include/utils \
		  -I../include/DtMail -I../libDtMail/RFC $(X_CFLAGS) \
		  -I$(top_srcdir)/programs/dtmail/include \
		  -I$(top_srcdir)/programs/dtmail/include/MotifApp \
		  -I$(top_srcdir)/programs/dtmail/include/utils \
		  -I$(top_srcdir)/programs/dtmail/include/DtMail \
		  -I$(top_srcdir)/programs/dtmail/libDtMail/RFC \
		  -I$(srcdir)/lib -I../../dthelp -DRELEASE_NOTES \
		  -I$(top_srcdir)/programs/dthelp \
		  -DDTMAIL_TOOLTALK -DDTEDITOR \
		  $(DTMAIL_CARDDAV_CFLAGS) -DDTMAIL_CARDDAV_ENABLED=$(DTMAIL_CARDDAV_ENABLED) \
		  $(DTMAIL_GMIME_CFLAGS) -DDTMAIL_GMIME_ENABLED=$(DTMAIL_GMIME_ENABLED) \
		  $(DTMAIL_BODY_INDEX_CFLAGS) -DDTMAIL_BODY_INDEX_ENABLED=$(DTMAIL_BODY_INDEX_ENABLED)

dtmail_LDADD = ../libDtMail/libDtMail.a ../MotifApp/libMotifApp.a \
		$(DTCLIENTLIBS) $(XTOOLLIB) $(TIRPCLIB) \
		$(DTMAIL_CARDDAV_LIBS) $(DTMAIL_GMIME_LIBS) $(DTMAIL_BODY_INDEX_LIBS)

if HAVE_LIBCURL
dtmail_CXXFLAGS += $(LIBCURL_CFLAGS) -DHAVE_LIBCURL=1
dtmail_LDADD += $(LIBCURL_LIBS)
endif

dtmail_SOURCES = AccountSetupDialog.C            AccountSetupDialog.h \
		 AddressAutocomplete.C           AddressAutocomplete.h \
		 AliasListUiItem.C               AlternatesListUiItem.C \
		 CardDavContacts.C               CardDavContacts.h \
		 AntiCheckBoxUiItem.C            AttachArea.C \
		 BodySearchDialog.C               BodySearchDialog.h \
		 Attachment.C			 CheckBoxUiItem.C \
		 CheckForMailUiItem.C		 ComposeCmds.C \
		 CurlMailEngine.C                CurlMailEngine.h \
		 CustomListUiItem.C		 Dialog.C \
		 DialogShell.C			 DmxMailbox.C \
		 DmxMessage.C			 DmxPrintJob.C \
		 DmxPrintOptions.C		 DmxPrintOutput.C \
                 DmxPrintSetup.C		 DmxUtils.C \
		 DtEditor.C			 DtMailEditor.C \
		 DtMailGenDialog.C		 DtMailWDM.C \
		 Editor.C			 EncryptedTextFieldUiItem.C \
		 FindDialog.C			 Fonts.C \
		 FolderSidebar.C                 FolderSidebar.h \
		 HtmlReadable.C                  HtmlReadable.h \
		 Icon.C				 IgnoreListUiItem.C \
		 InboxTextFieldUiItem.C		 \
		 IndexedOptionMenu.C		 IndexedOptionMenuUiItem.C \
		 ItipBanner.C                    ItipBanner.h \
		 ListUiItem.C			 MailAccountStore.C \
		 MailAccountStore.h              MailQuickFilter.C \
		 MailBodyIndex.C                  MailBodyIndex.h \
		 MailQuickFilter.h               MailRcSource.C \
		 MailRetrievalOptions.C		 MailSession.C \
		 MailSignature.C                  MailSignature.h \
		 MailThreadRules.C               MailThreadRules.h \
		 MailToolbar.C                   MailToolbar.h \
		 MailToolbarImport.h             \
		 MoveMenuListUiItem.C            MsgHndArray.C \
		 MsgScrollingList.C              NoOpCmd.C \
		 OAuth2Client.C                  OAuth2Client.h \
		 OptCmd.C                        PasswordDialogManager.C \
		 PropUi.C                        \
		 RoamApp.C                       RoamCmds.C \
		 RoamInterruptibleCmd.C          RoamMenuWindow.C \
		 ScaleUiItem.C                   SendMsgDialog.C \
		 Sort.C                          SortCmd.C \
		 SpinBoxUiItem.C                 StringTab.c \
		 TemplateListUiItem.C            TextFieldUiItem.C \
		 Undelete.C                      ViewMsgDialog.C \
		 WMSaveSession.C                 XmStrCollector.C \
		 XmTextEditor.C                  XtArgCollector.C \
		 dtb_utils.C                     options_stubs.C \
		 options_ui.C                    options_util.C

dtmail_CFLAGS = $(CK_HARDENING_PHASE2_FLAGS)
dtmail_CXXFLAGS += $(CK_HARDENING_PHASE2_FLAGS)
