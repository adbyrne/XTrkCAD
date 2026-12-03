/**
 * \file   formatval.c
 * \brief
 *
 * \author Martin Fischer
 */

/*  XTrackCad - Model Railroad CAD
 *  Copyright (C) 2005, 2025 Dave Bullis
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#include <wlib.h>
#include "common.h"

#include "form.h"

#define N_STRING (10)
static int formatStringInx;					//Index ahead in case of overwrite
static char formatStrings[N_STRING + 1][80];  //Add safety


EXPORT char* FormatLong(
        long valL)
{
	if (++formatStringInx >= N_STRING) {
		formatStringInx = 0;
	}
	sprintf(formatStrings[formatStringInx], "%ld", valL);
	return formatStrings[formatStringInx];
}


EXPORT char* FormatFloat(
        FLOAT_T valF)
{
	if (++formatStringInx >= N_STRING) {
		formatStringInx = 0;
	}
	sprintf(formatStrings[formatStringInx], "%0.3f", valF);
	return formatStrings[formatStringInx];
}


static void FormatFraction(
        char** cpp,
        BOOL_T printZero,
        int digits,
        BOOL_T rational,
        FLOAT_T valF,
        const char* unitFmt)
{
	char* cp = *cpp;

	if (!rational) {
		sprintf(cp, "%0.*f", digits, valF);
		cp += strlen(cp);
	} else {
		long integ;
		long f1, f2;
		char* space = "";
		integ = (long)floor(valF);
		valF -= (FLOAT_T)integ;
		for (f2 = 1; digits > 0; digits--, f2 *= 2);
		f1 = (long)floor((valF * (FLOAT_T)f2) + 0.5);
		if (f1 >= f2) {
			f1 -= f2;
			integ++;
		}
		if (integ != 0 || !printZero) {
			sprintf(cp, "%ld", integ);
			cp += strlen(cp);
			printZero = FALSE;
			space = " ";
		}
		if (f2 > 1 && f1 != 0) {
			while ((f1 & 1) == 0) { f1 /= 2; f2 /= 2; }
			sprintf(cp, "%s%ld/%ld", space, f1, f2);
			cp += strlen(cp);
		} else if (printZero) {
			*cp++ = '0';
			*cp = '\0';
		}
	}
	if (cp != *cpp) {
		strcpy(cp, unitFmt);
		cp += strlen(cp);
		*cpp = cp;
	}
}


/**
 * Round a value the way it will be shown: to 1/2^digits when rational, else
 * to digits decimals, the way printf() rounds them.
 *
 * \param valF		the value, not negative
 * \param digits	the precision
 * \param rational	fractions or decimals
 * \return the rounded value
 */
static FLOAT_T RoundAsShown(
        FLOAT_T valF,
        int digits,
        BOOL_T rational)
{
	if (rational) {
		long f2;
		for (f2 = 1; digits > 0; digits--, f2 *= 2);
		return floor((valF * (FLOAT_T)f2) + 0.5) / (FLOAT_T)f2;
	} else {
		char text[80];
		snprintf(text, sizeof text, "%0.*f", digits, valF);
		return strtod(text, NULL);
	}
}


EXPORT char* FormatDistanceEx(
        FLOAT_T valF,
        long distanceFormat)
{
	char* cp;
	int digits;
	BOOL_T rational;
	BOOL_T neg;
	char* metricInd = "cm";
	long format = distanceFormat & DISTFMT_FMT;

	if (++formatStringInx >= N_STRING) {
		formatStringInx = 0;
	}
	cp = formatStrings[formatStringInx];
	digits = (int)(distanceFormat & DISTFMT_DECS);
	rational = (distanceFormat & DISTFMT_FRACT) == DISTFMT_FRACT_FRC;
	valF = PutDim(valF);
	if (format != DISTFMT_FMT_NONE && units != UNITS_ENGLISH) {
		if (format == DISTFMT_FMT_M) {
			valF = valF / 100.0;
			metricInd = "m";
		} else if (format == DISTFMT_FMT_MM) {
			valF = valF * 10.0;
			metricInd = "mm";
		}
	}
	/* Round first: a value shown as 0 has no sign, and inches that round
	 * up to 12 make another foot */
	neg = valF < 0;
	valF = RoundAsShown(neg ? -valF : valF, digits, rational);
	if (neg && valF != 0) {
		*cp++ = '-';
	}
	if (format == DISTFMT_FMT_NONE) {
		FormatFraction(&cp, FALSE, digits, rational, valF, "");
	} else if (units == UNITS_ENGLISH) {
		long feet = (long)(floor)(valF / 12.0);
		valF -= feet * 12.0;
		if (feet != 0) {
			sprintf(cp, "%ld%s", feet, format == DISTFMT_FMT_SHRT ? "'" : "ft");
			cp += strlen(cp);
		}
		if (feet == 0 || valF != 0) {
			if (feet != 0) {
				*cp++ = ' ';
			}
			FormatFraction(&cp, feet == 0, digits, rational, valF,
			               format == DISTFMT_FMT_SHRT ? "\"" : "in");
		}
	} else {
		FormatFraction(&cp, FALSE, digits, rational, valF, metricInd);
	}
	return formatStrings[formatStringInx];
}


EXPORT char* FormatDistance(
        FLOAT_T valF)
{
	return FormatDistanceEx(valF, GetDistanceFormat());
}

EXPORT char* FormatSmallDistance(
        FLOAT_T valF)
{
	long format = GetDistanceFormat();
	format &= ~(DISTFMT_FRACT_FRC | DISTFMT_DECS);
	format |= 3;
	return FormatDistanceEx(valF, format);
}

EXPORT void ParamControlActiveOrig(
        paramGroup_p pg,
        int inx,
        BOOL_T active)
{
	paramData_p p = &pg->paramPtr[inx];
	if (p->control) {
		wControlActive(p->control, active);
	}
}


