/*
 * ClockContrast.h - hand colour and hand width selection for the Front
 * Panel clock (DtClock gadget, Clock.c).
 *
 * The clock face is the icon's select colour and the hands traditionally use
 * the top shadow colour.  In many palettes (for example the default warm
 * greys) those two are both light, so the hands disappear at a glance.  The
 * hand colour is therefore chosen by WCAG contrast against the actual face
 * colour: the configured pixmap foreground is kept when it is readable,
 * otherwise the palette colours are tried and black/white is the last resort.
 *
 * Pure functions only (no Xlib), so the policy can be tested on its own.
 */
#ifndef DT_CLOCK_CONTRAST_H
#define DT_CLOCK_CONTRAST_H

#include <math.h>

/* WCAG 2.x minimum contrast for graphical objects (1.4.11). */
#define DT_CLOCK_MIN_HAND_CONTRAST 3.0

static inline double
DtClockChannelLinear (unsigned int c16)
{
	double c = (double) c16 / 65535.0;
	return (c <= 0.04045) ? c / 12.92 : pow ((c + 0.055) / 1.055, 2.4);
}

/* Relative luminance of a 16-bit-per-channel X colour. */
static inline double
DtClockLuminance (unsigned int r16, unsigned int g16, unsigned int b16)
{
	return 0.2126 * DtClockChannelLinear (r16) +
	       0.7152 * DtClockChannelLinear (g16) +
	       0.0722 * DtClockChannelLinear (b16);
}

static inline double
DtClockContrastRatio (double l1, double l2)
{
	double hi = l1 > l2 ? l1 : l2;
	double lo = l1 > l2 ? l2 : l1;
	return (hi + 0.05) / (lo + 0.05);
}

/* Return the index of the first candidate whose contrast against the face
 * reaches min_ratio; when none does, the index of the best one.  The caller
 * orders candidates by preference (configured colour, palette colours,
 * then black and white). */
static inline int
DtClockPickHandColor (double face_lum, const double *cand_lum, int n,
		      double min_ratio)
{
	int i, best = 0;
	double best_ratio = -1.0;

	for (i = 0; i < n; i++)
	{
		double r = DtClockContrastRatio (face_lum, cand_lum[i]);
		if (r >= min_ratio)
			return i;
		if (r > best_ratio)
		{
			best_ratio = r;
			best = i;
		}
	}
	return best;
}

/* The minute hand is longer and narrower than the hour hand so the two can
 * be told apart at a glance.  Widths are half-widths in device pixels and
 * already scale with the (HiDPI-scaled) clock radius. */
static inline unsigned int
DtClockMinuteHalfWidth (unsigned int hour_half_width)
{
	unsigned int w = (hour_half_width * 3 + 2) / 5;
	if (w < 1)
		w = 1;
	if (hour_half_width > 1 && w >= hour_half_width)
		w = hour_half_width - 1;
	return w;
}

#endif /* DT_CLOCK_CONTRAST_H */
