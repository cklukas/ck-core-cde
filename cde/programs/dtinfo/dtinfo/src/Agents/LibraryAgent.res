! $XConsortium: LibraryAgent.res /main/11 1996/11/20 18:28:21 cde-hal $

!====== Book list
!Dtinfo.doc_tree
Dtinfo
  deleteResponse: do_nothing
  allowShellResize: false
! geometry values are added to the min sizes!
! 240: wide enough for the default toolbar at 192 DPI (2x scale)
  geometry: 240x400
  minWidth: 380
  minHeight: 200
  mainw
!------ Menus
    menu_bar
      *file_menu
        view
          sensitive: False
        detach
          sensitive: False
        close
          accelerator: Alt<Key>F4
          acceleratorText: Alt F4
      *edit_menu
        copy
          sensitive: False
        remove
          sensitive: False
      *options_menu
        auto_track
          set: on
        show_search_area
          set: on
        on_intro
          labelString: Introduction...
          mnemonic: I
        on_tasks
          labelString: Tasks...
          mnemonic: T
        on_reference
          labelString: Reference...
          mnemonic: R
        on_item
          labelString: On Item
        on_help
          labelString: On Help...
          mnemonic: H
        on_about
          labelString: About Information Manager...
          mnemonic: A
!------ Toolbar
! The toolbar is the shared DtToolbar (catalogue "booklist"); its buttons,
! icons and layout come from the code and ~/.dt/toolbars/dtinfo.conf.
! Defaults can be changed with Dtinfo.toolbar.booklist.* resources.
!------ Search area
    search_area
      leftOffset: 3; rightOffset: 3
      borderWidth: 1
      *topAttachment: attach_form
      *bottomAttachment: attach_form
      scope
        leftAttachment: attach_form
      text
! text's attachments are set in the code
        rightOffset: 3
        bottomOffset: 2; topOffset: 2
      scope_editor
        right_form; rightOffset: 2
        bottomOffset: 3; topOffset: 3
        sensitive: true
!------ Message area
    *frame
      top_form
      left_form
      right_form
      bottom_widget(message)
!------ List
      *doc_list
        listSizePolicy: constant
        selectionPolicy: extended_select
        visibleItemCount: 12
        width: 400
        translations: #override \
                          ~s ~c ~m ~a <Btn1Down>: OutlineListBeginSelect()\n\
                          ~s ~c ~m ~a <Btn1Up>: OutlineListEndSelect()
    *message
      shadowThickness: 0
      bottom_form; left_form; right_form
      topOffset: 2; bottomOffset: 2; leftOffset: 3; rightOffset: 2
      text
        marginWidth: 1; marginHeight: 1
        editable: false
        cursorPositionVisible: false
        traversalOn: false
        shadowThickness: 0
