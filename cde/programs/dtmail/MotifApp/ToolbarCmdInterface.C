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
// ToolbarCmdInterface.C: a DtToolbar item as an interface of a Cmd
//////////////////////////////////////////////////////////////////////
#include <stdlib.h>
#include <string.h>
#include "ToolbarCmdInterface.h"
#include "Cmd.h"

ToolbarCmdInterface::ToolbarCmdInterface(DtToolbar toolbar,
                                         const char *id,
                                         Cmd *cmd) : CmdInterface(cmd)
{
    // CmdInterface registered this object with the Cmd, which has set
    // _active through the base class (the virtual override is not in
    // effect while the base is being constructed).
    _toolbar = toolbar;
    _toolbar_widget = toolbar ? DtToolbarGetWidget(toolbar) : NULL;
    _id = strdup(id ? id : "");
    _gate = TRUE;

    if (_toolbar_widget)
        XtAddCallback(_toolbar_widget, XmNdestroyCallback,
                      &ToolbarCmdInterface::toolbarDestroyedCallback,
                      (XtPointer) this);
    sync();
}

ToolbarCmdInterface::~ToolbarCmdInterface()
{
    if (_toolbar_widget)
        XtRemoveCallback(_toolbar_widget, XmNdestroyCallback,
                         &ToolbarCmdInterface::toolbarDestroyedCallback,
                         (XtPointer) this);
    free(_id);
}

#ifndef CAN_INLINE_VIRTUALS
const char *const
ToolbarCmdInterface::className()
{
    return "ToolbarCmdInterface";
}
#endif

void
ToolbarCmdInterface::toolbarDestroyedCallback(Widget, XtPointer client, XtPointer)
{
    ToolbarCmdInterface *obj = (ToolbarCmdInterface *) client;
    obj->_toolbar = NULL;
    obj->_toolbar_widget = NULL;
}

Boolean
ToolbarCmdInterface::sensitive()
{
    return (_active && _gate) ? TRUE : FALSE;
}

void
ToolbarCmdInterface::sync()
{
    if (_toolbar && _id)
        DtToolbarSetSensitive(_toolbar, _id, sensitive());
}

void
ToolbarCmdInterface::activate()
{
    _active = TRUE;
    sync();
}

void
ToolbarCmdInterface::deactivate()
{
    _active = FALSE;
    sync();
}

void
ToolbarCmdInterface::setGate(Boolean open)
{
    if ((_gate ? 1 : 0) == (open ? 1 : 0))
        return;
    _gate = open ? TRUE : FALSE;
    sync();
}

void
ToolbarCmdInterface::execute()
{
    if (_cmd && _active && _gate)
        _cmd->execute();
}
