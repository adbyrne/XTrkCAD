/** \file formtest.c
 * Unit tests for reading and writing distances and numbers in dialogs:
 * form/formatdistance.c turns what the user typed into a value
 * (FormDecodeDistance(), FormDecodeFloat(), FormDecodeNumber()), and
 * form/formatval.c turns a value into the text shown (FormatDistanceEx(),
 * FormatSmallDistance(), FormatFloat(), FormatLong()).
 *
 * Distances are held in inches. The unit system (units), the distance
 * format preference (GetDistanceFormat()), the scale ratio and the angle
 * system are globals of the program; this file defines them, so each test
 * sets what it needs.
 */

/*  XTrackCad - Model Railroad CAD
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

#include <stdlib.h>
#include <stdarg.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <locale.h>
#include <setjmp.h>
#include <cmocka.h>

#include "common.h"
#include "form.h"
#include "formprivate.h"
#include "misc.h"
#include "utility.h"

/* The program's globals and functions the form code uses */
long units = UNITS_ENGLISH;
DIST_T curScaleRatio = 87.1;
long angleSystem = ANGLE_POLAR;
static long distanceFormat = DISTFMT_FMT_SHRT | DISTFMT_FRACT_FRC | 3;

long GetDistanceFormat(void)
{
	return distanceFormat;
}

/* Only the sign FormDecodeNumber() passes in matters here */
double NormalizeAngle(double a)
{
	return a;
}

void wControlActive(wControl_p control, wBool_t active)
{
	(void)control;
	(void)active;
}

/* English units, feet and inches with fractions to 1/8 */
static int SetupEnglish(void **state)
{
	(void)state;
	units = UNITS_ENGLISH;
	distanceFormat = DISTFMT_FMT_SHRT | DISTFMT_FRACT_FRC | 3;
	curScaleRatio = 87.1;
	angleSystem = ANGLE_POLAR;
	return 0;
}

#define EPS (1e-9)

/* FormDecodeDistance() writes into the string while it works, so each
 * value is copied into a buffer of its own size: ASan then sees any
 * read outside it. */
static FLOAT_T Decode(const char *text, BOOL_T *valid)
{
	char *copy = strdup(text);
	FLOAT_T value;
	*valid = 99;
	value = FormDecodeDistance(copy, valid);
	assert_string_equal(copy, text);	/* put back as it was */
	free(copy);
	return value;
}

static void ExpectDistance(const char *text, FLOAT_T expected)
{
	BOOL_T valid;
	FLOAT_T value = Decode(text, &valid);
	if (!valid || fabs(value - expected) > EPS) {
		fail_msg("\"%s\": valid %d, %.9f, expected %.9f", text, (int)valid,
		         value, expected);
	}
}

static void ExpectInvalid(const char *text, const char *error)
{
	BOOL_T valid;
	FLOAT_T value = Decode(text, &valid);
	if (valid) {
		fail_msg("\"%s\" was accepted as %.9f", text, value);
	}
	assert_true(value == 0.0);
	assert_string_equal(FormGetParseError(), error);
}

static void DecodeInches(void **state)
{
	(void)state;
	ExpectDistance("12", 12.0);
	ExpectDistance("  12  ", 12.0);
	ExpectDistance("2.5", 2.5);
	ExpectDistance("2.5\"", 2.5);
	ExpectDistance("2.5in", 2.5);
	ExpectDistance("2.5 IN", 2.5);
	ExpectDistance(".5", 0.5);
	ExpectDistance("3.", 3.0);
	ExpectDistance("-4", -4.0);
}

static void DecodeFractions(void **state)
{
	(void)state;
	ExpectDistance("3/8", 0.375);
	ExpectDistance("1 1/2", 1.5);
	ExpectDistance("1 1/2\"", 1.5);
	ExpectDistance("-1 1/2", -1.5);
}

static void DecodeFeetAndInches(void **state)
{
	(void)state;
	ExpectDistance("1'", 12.0);
	ExpectDistance("1ft", 12.0);
	ExpectDistance("1' 6\"", 18.0);
	ExpectDistance("1'6\"", 18.0);
	ExpectDistance("1'6", 18.0);
	ExpectDistance("1ft 6in", 18.0);
	ExpectDistance("1' 6 1/2\"", 18.5);
	ExpectDistance("1.5'", 18.0);
	ExpectDistance("-1' 6\"", -18.0);
	ExpectDistance("10' 0\"", 120.0);
}

static void DecodeMetricIndicators(void **state)
{
	(void)state;
	ExpectDistance("25.4mm", 1.0);
	ExpectDistance("2.54cm", 1.0);
	ExpectDistance("2.54 CM", 1.0);
	ExpectDistance("1m", 100.0 / 2.54);
}

/* A number without a unit is in the units the user chose */
static void DecodeMetricUnits(void **state)
{
	(void)state;
	units = UNITS_METRIC;
	distanceFormat = DISTFMT_FMT_CM | 2;
	ExpectDistance("2.54", 1.0);
	distanceFormat = DISTFMT_FMT_MM | 2;
	ExpectDistance("25.4", 1.0);
	distanceFormat = DISTFMT_FMT_M | 2;
	ExpectDistance("0.0254", 1.0);
	/* An indicator wins over the format */
	ExpectDistance("2.54cm", 1.0);
	ExpectDistance("1\"", 1.0);
	SetupEnglish(NULL);
}

/* A trailing s or p converts between scale and prototype; = is ignored */
static void DecodeScale(void **state)
{
	(void)state;
	ExpectDistance("1s", 87.1);
	ExpectDistance("87.1p", 1.0);
	ExpectDistance("87.1P", 1.0);
	ExpectDistance("2=", 2.0);
	ExpectDistance("1' s", 12.0 * 87.1);
}

static void DecodeInvalid(void **state)
{
	(void)state;
	ExpectInvalid("abc", "Expected digit");
	ExpectInvalid("1/0", "Divide by 0");
	ExpectInvalid("1 2", "Expected /");
	ExpectInvalid("12x", "Invalid Units Indicator");
	ExpectInvalid("1234567890", "Overflow");
	ExpectInvalid("1' 6\" 3", "Expected End Of String");
	ExpectInvalid("1.5' 6", "Expected End Of String");
}

/* Nothing typed is 0; the string must not be read outside its bounds */
static void DecodeEmpty(void **state)
{
	(void)state;
	ExpectDistance("", 0.0);
	ExpectDistance("   ", 0.0);
}

static void DecodeFloat(void **state)
{
	(void)state;
	BOOL_T valid;
	assert_true(fabs(FormDecodeFloat("1.25", &valid) - 1.25) < EPS);
	assert_true(valid);
	assert_true(fabs(FormDecodeFloat("  -3", &valid) + 3.0) < EPS);
	assert_true(valid);
	assert_true(FormDecodeFloat("", &valid) == 0.0);
	assert_true(valid);
	assert_true(FormDecodeFloat("1.25x", &valid) == 0.0);
	assert_false(valid);
	assert_string_equal(FormGetParseError(), "Invalid Number");
}

/* FormDecodeNumber() picks the parser and turns angles round */
static void DecodeNumber(void **state)
{
	(void)state;
	BOOL_T valid;
	char feet[] = "1' 6\"";
	assert_true(fabs(FormDecodeNumber(feet, &valid, PDO_DIM, TRUE) - 18.0) < EPS);
	assert_true(valid);
	assert_true(FormDecodeNumber("", &valid, PDO_DIM, TRUE) == 0.0);
	assert_true(valid);
	assert_true(fabs(FormDecodeNumber("1.5", &valid, 0, FALSE) - 1.5) < EPS);
	assert_true(valid);
	FormDecodeNumber("1' 6\"", &valid, 0, FALSE);
	assert_false(valid);
	angleSystem = ANGLE_POLAR;
	assert_true(fabs(FormDecodeNumber("30", &valid, PDO_ANGLE,
	                                  FALSE) - 30.0) < EPS);
	angleSystem = !ANGLE_POLAR;
	assert_true(fabs(FormDecodeNumber("30", &valid, PDO_ANGLE,
	                                  FALSE) + 30.0) < EPS);
	angleSystem = ANGLE_POLAR;
}

static void ExpectFormat(FLOAT_T value, long format, const char *expected)
{
	assert_string_equal(FormatDistanceEx(value, format), expected);
}

#define SHRT_FRC(d) (DISTFMT_FMT_SHRT | DISTFMT_FRACT_FRC | (d))
#define LONG_FRC(d) (DISTFMT_FMT_LONG | DISTFMT_FRACT_FRC | (d))

static void FormatFeetAndInches(void **state)
{
	(void)state;
	ExpectFormat(18.0, SHRT_FRC(3), "1' 6\"");
	ExpectFormat(18.5, SHRT_FRC(3), "1' 6 1/2\"");
	ExpectFormat(0.375, SHRT_FRC(3), "3/8\"");
	ExpectFormat(6.0, SHRT_FRC(3), "6\"");
	ExpectFormat(0.0, SHRT_FRC(3), "0\"");
	ExpectFormat(-18.0, SHRT_FRC(3), "-1' 6\"");
	ExpectFormat(18.0, LONG_FRC(3), "1ft 6in");
	ExpectFormat(18.25, DISTFMT_FMT_SHRT | 2, "1' 6.25\"");
	/* Whole feet: no inches */
	ExpectFormat(24.0, SHRT_FRC(3), "2'");
	ExpectFormat(24.0, LONG_FRC(3), "2ft");
}

/* Rounding to the nearest fraction can make a whole foot */
static void FormatRoundsUp(void **state)
{
	(void)state;
	ExpectFormat(11.99, SHRT_FRC(3), "1'");
	ExpectFormat(23.999, SHRT_FRC(3), "2'");
	ExpectFormat(1.99, SHRT_FRC(3), "2\"");
	ExpectFormat(12.0 + 5.99, SHRT_FRC(3), "1' 6\"");
}

/* A value that rounds to nothing has no sign */
static void FormatTinyNegative(void **state)
{
	(void)state;
	ExpectFormat(-0.001, SHRT_FRC(3), "0\"");
	ExpectFormat(-0.001, DISTFMT_FMT_NONE | 2, "0.00");
}

static void FormatPlainNumber(void **state)
{
	(void)state;
	ExpectFormat(1.5, DISTFMT_FMT_NONE | 2, "1.50");
	ExpectFormat(1.5, DISTFMT_FMT_NONE | DISTFMT_FRACT_FRC | 3, "1 1/2");
	ExpectFormat(-2.0, DISTFMT_FMT_NONE | 0, "-2");
}

static void FormatMetric(void **state)
{
	(void)state;
	units = UNITS_METRIC;
	ExpectFormat(1.0, DISTFMT_FMT_CM | 2, "2.54cm");
	ExpectFormat(1.0, DISTFMT_FMT_MM | 1, "25.4mm");
	ExpectFormat(100.0, DISTFMT_FMT_M | 3, "2.540m");
	ExpectFormat(-1.0, DISTFMT_FMT_CM | 2, "-2.54cm");
	SetupEnglish(NULL);
}

/* Three decimals, no fractions, whatever the preference */
static void FormatSmall(void **state)
{
	(void)state;
	distanceFormat = SHRT_FRC(3);
	assert_string_equal(FormatSmallDistance(1.5), "1.500\"");
	assert_string_equal(FormatDistance(1.5), "1 1/2\"");
	SetupEnglish(NULL);
}

static void FormatNumbers(void **state)
{
	(void)state;
	assert_string_equal(FormatFloat(1.23456), "1.235");
	assert_string_equal(FormatFloat(-0.5), "-0.500");
	assert_string_equal(FormatLong(-5), "-5");
}

/* The results live in a ring of buffers: a string stays valid while the
 * next calls fill the other buffers */
static void FormatBuffersRing(void **state)
{
	(void)state;
	char *first = FormatLong(1);
	for (int i = 2; i <= 9; i++) {
		FormatLong(i);
	}
	assert_string_equal(first, "1");
}

/* What is shown reads back as the value, to the shown precision */
static void RoundTrip(void **state)
{
	(void)state;
	static const FLOAT_T values[] = { 0.0, 0.125, 1.5, 11.875, 12.0, 18.5,
	                                  -18.5, 123.25, 600.0
	                                };
	static const long formats[] = { SHRT_FRC(3), LONG_FRC(3),
	                                DISTFMT_FMT_SHRT | 3
	                              };
	for (size_t f = 0; f < sizeof formats / sizeof formats[0]; f++) {
		for (size_t v = 0; v < sizeof values / sizeof values[0]; v++) {
			char *text = FormatDistanceEx(values[v], formats[f]);
			ExpectDistance(text, values[v]);
		}
	}
	units = UNITS_METRIC;
	for (size_t v = 0; v < sizeof values / sizeof values[0]; v++) {
		distanceFormat = DISTFMT_FMT_MM | 4;
		ExpectDistance(FormatDistance(values[v]), values[v]);
	}
	SetupEnglish(NULL);
}

/* With a decimal comma (German), the comma is the decimal separator for
 * both reading and writing */
static void DecimalComma(void **state)
{
	(void)state;
	if (setlocale(LC_NUMERIC, "de_DE.UTF-8") == NULL) {
		skip();
	}
	ExpectDistance("2,5", 2.5);
	ExpectDistance("1' 6,5\"", 18.5);
	ExpectFormat(18.25, DISTFMT_FMT_SHRT | 2, "1' 6,25\"");
	BOOL_T valid;
	assert_true(fabs(FormDecodeFloat("1,25", &valid) - 1.25) < EPS);
	assert_true(valid);
	ExpectDistance(FormatDistanceEx(18.25, DISTFMT_FMT_SHRT | 2), 18.25);
	setlocale(LC_NUMERIC, "C");
}

int main(void)
{
	const struct CMUnitTest tests[] = {
		cmocka_unit_test_setup(DecodeInches, SetupEnglish),
		cmocka_unit_test_setup(DecodeFractions, SetupEnglish),
		cmocka_unit_test_setup(DecodeFeetAndInches, SetupEnglish),
		cmocka_unit_test_setup(DecodeMetricIndicators, SetupEnglish),
		cmocka_unit_test_setup(DecodeMetricUnits, SetupEnglish),
		cmocka_unit_test_setup(DecodeScale, SetupEnglish),
		cmocka_unit_test_setup(DecodeInvalid, SetupEnglish),
		cmocka_unit_test_setup(DecodeEmpty, SetupEnglish),
		cmocka_unit_test_setup(DecodeFloat, SetupEnglish),
		cmocka_unit_test_setup(DecodeNumber, SetupEnglish),
		cmocka_unit_test_setup(FormatFeetAndInches, SetupEnglish),
		cmocka_unit_test_setup(FormatRoundsUp, SetupEnglish),
		cmocka_unit_test_setup(FormatTinyNegative, SetupEnglish),
		cmocka_unit_test_setup(FormatPlainNumber, SetupEnglish),
		cmocka_unit_test_setup(FormatMetric, SetupEnglish),
		cmocka_unit_test_setup(FormatSmall, SetupEnglish),
		cmocka_unit_test_setup(FormatNumbers, SetupEnglish),
		cmocka_unit_test_setup(FormatBuffersRing, SetupEnglish),
		cmocka_unit_test_setup(RoundTrip, SetupEnglish),
		cmocka_unit_test_setup(DecimalComma, SetupEnglish),
	};
	return cmocka_run_group_tests(tests, NULL, NULL);
}
