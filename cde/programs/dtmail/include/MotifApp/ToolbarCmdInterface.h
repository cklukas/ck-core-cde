/*
 * CDE - Common Desktop Environment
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
 */

//////////////////////////////////////////////////////////////////////
// ToolbarCmdInterface.h: connects a Cmd to one item of a shared
// DtToolbar (Dt/Toolbar.h).
//
// The Cmd's activate()/deactivate() set the toolbar item's sensitivity
// in the same way they set the sensitivity of its menu entries, so code
// that already drives a Cmd also drives the toolbar.  An optional gate
// (for example "a message is selected") is ANDed with the Cmd state.
//
// A Cmd cannot unregister an interface, so an instance must live as
// long as its Cmd.  When the toolbar is destroyed first, the interface
// forgets it and later state changes are ignored.
//////////////////////////////////////////////////////////////////////
#ifndef TOOLBARCMDINTERFACE_H
#define TOOLBARCMDINTERFACE_H

#include "CmdInterface.h"
#include <Dt/Toolbar.h>

class ToolbarCmdInterface : public CmdInterface {

  public:

    ToolbarCmdInterface(DtToolbar toolbar, const char *id, Cmd *cmd);
    virtual ~ToolbarCmdInterface();

    // Run the Cmd (the toolbar item was activated).
    void        execute();

    // Extra condition ANDed with the Cmd's active state.
    void        setGate(Boolean open);

    Cmd        *cmd()     { return _cmd; }
    const char *itemId()  { return _id; }
    Boolean     sensitive();

#ifdef CAN_INLINE_VIRTUALS
    virtual const char *const className() { return "ToolbarCmdInterface"; }
#else
    virtual const char *const className();
#endif

  protected:

    virtual void activate();
    virtual void deactivate();

  private:

    void        sync();
    static void toolbarDestroyedCallback(Widget, XtPointer, XtPointer);

    DtToolbar   _toolbar;
    Widget      _toolbar_widget;
    char       *_id;
    Boolean     _gate;
};

#endif
