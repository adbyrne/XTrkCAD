/** \file cjsontest.c
 * Unit tests for the bundled cJSON (app/cJSON), for fixes between upstream
 * 1.7.15 and 1.7.19 that XTrkCAD's own use can reach (Development Issues
 * #109). JSON Notes are checked with cJSON_ParseWithOpts(), as
 * JsonNoteIsValid() does, so these cases parse the same way.
 */

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>

#include <cmocka.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

/** Parse \p text as a JSON Note body: one object, nothing after it. */
static cJSON *
parse_note(const char *text)
{
	return cJSON_ParseWithOpts(text, NULL, 1);
}

/* 1.7.15 copied at most 63 characters of a number, so a longer one was cut
 * short and the rest was a syntax error: a valid note was refused. */
static void test_long_fraction(void **state)
{
	(void) state;
	cJSON *root =
	        parse_note("{\"scale\": 0.1234567890123456789012345678901234567890"
	           "12345678901234567890123456789}");
	assert_non_null(root);
	cJSON *item = cJSON_GetObjectItemCaseSensitive(root, "scale");
	assert_true(cJSON_IsNumber(item));
	assert_true(fabs(cJSON_GetNumberValue(item) - 0.12345678901234568) < 1e-15);
	cJSON_Delete(root);
}

static void test_long_integer(void **state)
{
	(void) state;
	cJSON *root = parse_note("{\"count\": -1000000000000000000000000000000000000000"
	                         "000000000000000000000000000000}");
	assert_non_null(root);
	cJSON *item = cJSON_GetObjectItemCaseSensitive(root, "count");
	assert_true(cJSON_IsNumber(item));
	assert_true(fabs(cJSON_GetNumberValue(item) / -1e69 - 1.0) < 1e-12);
	cJSON_Delete(root);
}

/* An object whose text ends at a comma: 1.7.15 read the byte after it,
 * past the end of the buffer (AddressSanitizer reports it). */
static void test_trailing_comma_at_end(void **state)
{
	(void) state;
	static const char text[] = "{\"a\":1,";
	char *buf = malloc(sizeof text - 1);    // no terminating NUL
	assert_non_null(buf);
	memcpy(buf, text, sizeof text - 1);
	assert_null(cJSON_ParseWithLength(buf, sizeof text - 1));
	free(buf);
}

int main(void)
{
	const struct CMUnitTest tests[] = {
		cmocka_unit_test(test_long_fraction),
		cmocka_unit_test(test_long_integer),
		cmocka_unit_test(test_trailing_comma_at_end),
	};
	return cmocka_run_group_tests(tests, NULL, NULL);
}
