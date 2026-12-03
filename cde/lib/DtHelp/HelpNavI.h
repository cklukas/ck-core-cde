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
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with these libraries and programs; if not, write
 * to the Free Software Foundation, Inc., 51 Franklin Street, Fifth
 * Floor, Boston, MA 02110-1301 USA
 */
/*
 * HelpNavI.h - which navigation commands of a help dialog apply
 *
 * Toolkit-free so that tests/check-help-toolbar.py can check the rules
 * without a display.  _DtHelpSyncNavigation (HelpToolbar.c) applies the
 * result to the menus and the toolbar.
 */
#ifndef _HelpNavI_h
#define _HelpNavI_h

typedef struct {
    int jumpNodes;          /* entries on the Backtrack (jump) stack     */
    int hasHistory;         /* the history list is not empty             */
    int homeTopicApplies;   /* not already showing the volume's top topic */
    int showTopLevel;       /* DtNshowTopLevelButton                     */
    int topLevelApplies;    /* not already showing the browser home      */
    int showNewWindow;      /* DtNshowNewWindowButton                    */
} _DtHelpNavInput;

typedef struct {
    int back;
    int homeTopic;
    int topLevel;
    int history;
    int newWindow;
} _DtHelpNavState;

static inline _DtHelpNavState
_DtHelpComputeNavigation(const _DtHelpNavInput *in)
{
    _DtHelpNavState s;

    /* The top of the jump stack is the topic on display: going back needs
     * a second entry (ProcessJumpBack pops the top and shows the next). */
    s.back      = in->jumpNodes > 1;
    s.homeTopic = in->homeTopicApplies != 0;
    s.topLevel  = in->showTopLevel && in->topLevelApplies;
    s.history   = in->hasHistory != 0;
    s.newWindow = in->showNewWindow != 0;
    return s;
}

#endif /* _HelpNavI_h */
