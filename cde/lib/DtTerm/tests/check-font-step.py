#!/usr/bin/env python3
"""Check the toolbar's Smaller/Larger font steps (_DtTermViewPickFontStep).

The function is taken verbatim from TermView/TermViewMenu.c and run against
Font Size lists in ascending, descending and mixed order, with unmeasurable
entries, from a list entry and from the Default font.
"""
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
src = (here.parent / "TermView" / "TermViewMenu.c").read_text(encoding="utf-8")
start = src.find("int\n_DtTermViewPickFontStep\n(")
end = src.find("\nstatic int\nmeasureFontList(")
assert start >= 0 and end > start, "could not find _DtTermViewPickFontStep in TermViewMenu.c"
func = src[start:end]

harness = r"""
#include <stdio.h>
#include <stdlib.h>
#define nullptr ((void *) 0)
""" + func + r"""
static int failures;
#define CHECK(expr, want) do { int got_ = (expr); if (got_ != (want)) { \
    fprintf(stderr, "FAIL line %d: %s = %d, want %d\n", __LINE__, #expr, got_, (want)); \
    failures++; } } while (0)

int main(void)
{
    /* xxs .. xxl, ascending as in the default list */
    int asc[] = { 10, 12, 14, 16, 20, 24, 30 };
    /* the same sizes in another order */
    int mixed[] = { 20, 10, 30, 14, 24, 12, 16 };
    /* entries that failed to load (-1) or were not measured (0) */
    int holes[] = { 10, -1, 14, 0, 20, -1, 30 };
    int same[] = { 14, 14, 16 };

    /* from a list entry */
    CHECK(_DtTermViewPickFontStep(asc, 7, 3, 16, 1), 4);
    CHECK(_DtTermViewPickFontStep(asc, 7, 3, 16, -1), 2);
    CHECK(_DtTermViewPickFontStep(asc, 7, 0, 10, -1), -1);   /* smallest */
    CHECK(_DtTermViewPickFontStep(asc, 7, 6, 30, 1), -1);    /* largest */
    CHECK(_DtTermViewPickFontStep(asc, 7, 6, 30, -1), 5);

    /* from the Default font (current = -1), by its measured height */
    CHECK(_DtTermViewPickFontStep(asc, 7, -1, 15, 1), 3);
    CHECK(_DtTermViewPickFontStep(asc, 7, -1, 15, -1), 2);
    CHECK(_DtTermViewPickFontStep(asc, 7, -1, 16, 1), 4);    /* equal is skipped */
    CHECK(_DtTermViewPickFontStep(asc, 7, -1, 16, -1), 2);
    CHECK(_DtTermViewPickFontStep(asc, 7, -1, 40, 1), -1);
    CHECK(_DtTermViewPickFontStep(asc, 7, -1, 8, -1), -1);
    CHECK(_DtTermViewPickFontStep(asc, 7, -1, 8, 1), 0);

    /* order of the list does not matter */
    CHECK(_DtTermViewPickFontStep(mixed, 7, 6, 16, 1), 0);   /* 20 */
    CHECK(_DtTermViewPickFontStep(mixed, 7, 6, 16, -1), 3);  /* 14 */
    CHECK(_DtTermViewPickFontStep(mixed, 7, 2, 30, -1), 4);  /* 24 */

    /* unusable entries are skipped */
    CHECK(_DtTermViewPickFontStep(holes, 7, 2, 14, 1), 4);
    CHECK(_DtTermViewPickFontStep(holes, 7, 2, 14, -1), 0);
    CHECK(_DtTermViewPickFontStep(holes, 7, 4, 20, 1), 6);

    /* equal heights: the first of them, never the current entry */
    CHECK(_DtTermViewPickFontStep(same, 3, -1, 12, 1), 0);
    CHECK(_DtTermViewPickFontStep(same, 3, 0, 14, 1), 2);
    CHECK(_DtTermViewPickFontStep(same, 3, 2, 16, -1), 0);

    /* current height unknown: fall back to the entry's own height */
    CHECK(_DtTermViewPickFontStep(asc, 7, 3, -1, 1), 4);
    CHECK(_DtTermViewPickFontStep(asc, 7, 3, 0, -1), 2);
    CHECK(_DtTermViewPickFontStep(asc, 7, -1, -1, 1), -1);
    CHECK(_DtTermViewPickFontStep(holes, 7, 1, -1, 1), -1);

    /* degenerate input */
    CHECK(_DtTermViewPickFontStep(nullptr, 7, 0, 10, 1), -1);
    CHECK(_DtTermViewPickFontStep(asc, 0, -1, 10, 1), -1);
    CHECK(_DtTermViewPickFontStep(asc, 7, 3, 16, 0), -1);

    if (failures)
        return 1;
    printf("PASS: dtterm toolbar font steps\n");
    return 0;
}
"""

cc = shlex.split(os.environ.get("CC", "cc").strip() or "cc")
with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as d:
    c = os.path.join(d, "font-step.c")
    exe = os.path.join(d, "font-step")
    Path(c).write_text(harness, encoding="utf-8")
    r = subprocess.run(cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", c, "-o", exe],
                       capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout + r.stderr)
        sys.exit(1)
    r = subprocess.run([exe], capture_output=True, text=True)
    sys.stdout.write(r.stdout)
    sys.stderr.write(r.stderr)
    sys.exit(r.returncode)
