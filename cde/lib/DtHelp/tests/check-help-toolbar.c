/*
 * check-help-toolbar.c - navigation rules shared by the help dialog's
 * menus and toolbar (HelpNavI.h).
 */
#include <stdio.h>
#include <stdlib.h>

#include "HelpNavI.h"

static int failures;

#define EXPECT(cond, what)                                            \
    do {                                                              \
        if (!(cond)) {                                                \
            fprintf(stderr, "FAIL: %s (%s:%d)\n", what, __FILE__,     \
                    __LINE__);                                        \
            failures++;                                               \
        }                                                             \
    } while (0)

int
main(void)
{
    _DtHelpNavInput in = {0};
    _DtHelpNavState s;

    /* A fresh dialog: nothing to go back to, no history. */
    s = _DtHelpComputeNavigation(&in);
    EXPECT(!s.back, "back insensitive with an empty jump list");
    EXPECT(!s.history, "history insensitive with an empty history");
    EXPECT(!s.topLevel, "all volumes unavailable without showTopLevel");
    EXPECT(!s.newWindow, "new window insensitive without showNewWindow");

    /* The first topic is the only jump entry: Back would pop the topic
     * on display and leave nothing to show. */
    in.jumpNodes = 1;
    in.hasHistory = 1;
    s = _DtHelpComputeNavigation(&in);
    EXPECT(!s.back, "back insensitive with a single jump entry");
    EXPECT(s.history, "history sensitive once a topic was shown");

    in.jumpNodes = 2;
    s = _DtHelpComputeNavigation(&in);
    EXPECT(s.back, "back sensitive with a previous topic");

    /* Home Topic follows the dialog's flag. */
    in.homeTopicApplies = 0;
    s = _DtHelpComputeNavigation(&in);
    EXPECT(!s.homeTopic, "home topic insensitive on the home topic");
    in.homeTopicApplies = 1;
    s = _DtHelpComputeNavigation(&in);
    EXPECT(s.homeTopic, "home topic sensitive elsewhere");

    /* All Volumes needs the resource and a topic other than the browser
     * home. */
    in.topLevelApplies = 1;
    s = _DtHelpComputeNavigation(&in);
    EXPECT(!s.topLevel, "all volumes off without DtNshowTopLevelButton");
    in.showTopLevel = 1;
    s = _DtHelpComputeNavigation(&in);
    EXPECT(s.topLevel, "all volumes on with the resource");
    in.topLevelApplies = 0;
    s = _DtHelpComputeNavigation(&in);
    EXPECT(!s.topLevel, "all volumes off on the browser home");

    in.showNewWindow = 1;
    s = _DtHelpComputeNavigation(&in);
    EXPECT(s.newWindow, "new window on with DtNshowNewWindowButton");

    if (failures)
        return EXIT_FAILURE;
    puts("check-help-toolbar: navigation rules ok");
    return EXIT_SUCCESS;
}
