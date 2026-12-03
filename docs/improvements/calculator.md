---
title: Calculator improvements
description: Readable key labels, clearly disabled keys and a keypad without accidental Quit.
---

# Calculator improvements

Calculator keeps the classic CDE keypad, its colour groups and its keyboard
equivalents. The changes below remove traps and make the keypad readable with
every palette and appearance profile.

## Keypad layout

- **No Quit key.** The bottom-right key used to be Quit, directly beside `=`,
  so a slightly missed click ended the session and lost the current value.
  The `=` key now spans both cells. Calculator still exits through
  **Options > Exit**, its new **Ctrl+Q** accelerator, the `q` keyboard
  equivalent and the window menu.
- **No blank key.** The top-left key had no label and no function in any mode.
  Functions, Constants and Keys now share the full top row.
- **Status in the display.** The INV and HYP indicators and the pending
  operation (or CLR after an error) appear at the left end of the display,
  like the annunciators of a pocket calculator. The mostly empty row that
  held them above the option menus is gone. The indicators have fixed widths,
  and the display is always wide enough for the longest value the Calculator
  shows (MAX_DIGITS digits plus sign, point or exponent). A long result, such
  as a 32-digit binary value, never covers the indicators, never hides its
  leading digits and never makes the window grow during a calculation.
- **No text cursor in the display.** The display is read-only and no longer
  shows an insertion cursor after the value. The value can still be selected
  and copied. Keyboard focus starts on the display, so Space does not activate
  a key.

## Label colours and disabled keys

Motif chooses a label colour for each key from a brightness threshold. On
mid-tone palette colours that threshold picks white, for example on the pink
operator keys and display or the light blue function keys of the Default
palette, where white text reaches only about 2.4:1 to 3:1 contrast. The display
text was also hard-coded to white.

Calculator now measures the WCAG contrast of the palette's foreground against
each key's actual background. It keeps the palette colour when it reaches 4.5:1
and otherwise uses black or white, whichever contrasts more. The same rule sets
the display text and is reapplied when a mode change recolours the
mode-dependent keys.

Keys that do not apply in the current base, such as `A`-`F` in decimal or
`2`-`9` in binary, used to keep their raised bevel and show a dark label close
to the enabled one. A disabled key is now flat (no bevel) and its label is faded
to about 1.9:1 contrast against the key. Unused positions in the Financial and
Logical mode rows are shown the same way, as empty plates. Two-colour palettes
keep Motif's own insensitive rendering.

## Validation

`cde/programs/dtcalc/tests/check-keypad.py` runs with `make check`. It builds the
toolkit-independent `keypad.c` under sanitizers and checks that:

- the keypad covers its grid without gaps or overlaps, has no blank top-left
  key and no Quit key, and `=` reaches the right edge;
- for every colour of every shipped palette (`cde/programs/palettes/*.dp`) and a
  sweep of the RGB cube, the chosen label reaches 4.5:1 and the disabled label
  stays between 1.5:1 and 2.3:1, at most half the enabled contrast;
- `motif.c` still routes key creation, mode recolouring and sensitivity changes
  through these helpers.
