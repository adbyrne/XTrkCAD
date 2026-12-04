/** \file manifesttest.c
 * Unit tests for an archive's manifest (manifest.c): CreateManifest() writes
 * the layout's name and its background image as JSON, ParseManifest() reads
 * them back.
 *
 * cJSON allocates through hooks that count what is still out, so a test can
 * check that every JSON object made is freed (Development Issues #112). The
 * layout's background settings are this file's own variables.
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
#include <setjmp.h>
#include <cmocka.h>

#include "cJSON.h"
#include "common.h"
#include "fileio.h"
#include "layout.h"
#include "paths.h"

char *CreateManifest(const char *nameOfLayout, char *background,
                     char *dependencyDir);
char *ParseManifest(char *manifest, char *zip_directory);

/* cJSON's allocations still out */
static int jsonLive;

static void *CountingMalloc(size_t size)
{
	jsonLive++;
	return malloc(size);
}

static void CountingFree(void *p)
{
	if (p) {
		jsonLive--;
	}
	free(p);
}

/* The layout's background, as layout.c would keep it */
static double bgSize = 24.0;
static coOrd bgPos = { 12.5, 6.25 };
static ANGLE_T bgAngle = 90.0;
static int bgScreen = 40;
static char *bgLoaded;

double GetLayoutBackGroundSize(void) { return bgSize; }
coOrd GetLayoutBackGroundPos(void) { return bgPos; }
ANGLE_T GetLayoutBackGroundAngle(void) { return bgAngle; }
int GetLayoutBackGroundScreen(void) { return bgScreen; }
void SetLayoutBackGroundSize(double size) { bgSize = size; }
void SetLayoutBackGroundPos(coOrd pos) { bgPos = pos; }
void SetLayoutBackGroundAngle(ANGLE_T angle) { bgAngle = angle; }
void SetLayoutBackGroundScreen(int screen) { bgScreen = screen; }
void LayoutBackGroundSave(void) { }

int LoadImageFile(int files, char **fileName, void *data)
{
	(void)data;
	assert_int_equal(files, 1);
	free(bgLoaded);
	bgLoaded = strdup(fileName[0]);
	return TRUE;
}

/* The program's helpers manifest.c uses */
void LogPrintf(const char *fmt, ...) { (void)fmt; }
dynArr_t logTable_da;
int log_zip;
void SetCLocale(void) { }
void SetUserLocale(void) { }

char *MyStrdup(const char *s) { return strdup(s); }
void MyFree(void *p) { free(p); }

#ifdef UTFCONVERT
/* Windows only (common.h): the real ones (utf8convert.c) go through wlib's
 * code page functions. The names here are plain ASCII, so there is nothing
 * to convert. */
char *Convert2UTF8(char *string)
{
	return string;
}

void ConvertUTF8ToSystem(char *in)
{
	(void)in;
}
#endif

char *FindFilename(char *path)
{
	char *cp = strrchr(path, '/');
	return cp ? cp + 1 : path;
}

/* Joins its arguments with '/' into a new string */
void MakeFullpath(char **str, ...)
{
	va_list ap;
	const char *part;
	size_t len = 1;
	va_start(ap, str);
	while ((part = va_arg(ap, const char *)) != NULL) {
		len += strlen(part) + 1;
	}
	va_end(ap);
	*str = malloc(len);
	(*str)[0] = '\0';
	va_start(ap, str);
	while ((part = va_arg(ap, const char *)) != NULL) {
		if ((*str)[0]) {
			strcat(*str, "/");
		}
		strcat(*str, part);
	}
	va_end(ap);
}

static int Setup(void **state)
{
	(void)state;
	cJSON_Hooks hooks = { CountingMalloc, CountingFree };
	cJSON_InitHooks(&hooks);
	jsonLive = 0;
	return 0;
}

static int Teardown(void **state)
{
	(void)state;
	cJSON_InitHooks(NULL);
	free(bgLoaded);
	bgLoaded = NULL;
	return 0;
}

/* Without a background, the manifest has the layout and no dependencies,
 * and every JSON object made for it is freed */
static void NoBackground(void **state)
{
	(void)state;
	char *json = CreateManifest("yard.xtc", NULL, "includes");
	assert_non_null(json);
	assert_non_null(strstr(json, "\"yard.xtc\""));
	assert_null(strstr(json, "background"));
	CountingFree(json);
	assert_int_equal(jsonLive, 0);
}

/* An empty background path counts as none */
static void EmptyBackground(void **state)
{
	(void)state;
	char empty[] = "";
	char *json = CreateManifest("yard.xtc", empty, "includes");
	assert_null(strstr(json, "background"));
	CountingFree(json);
	assert_int_equal(jsonLive, 0);
}

/* With a background, ParseManifest() reads back what CreateManifest()
 * wrote: the layout's name, and the image and its settings */
static void BackgroundRoundTrip(void **state)
{
	(void)state;
	char background[] = "/home/me/pictures/plan.png";
	char *json = CreateManifest("yard.xtc", background, "includes");
	assert_non_null(strstr(json, "\"plan.png\""));

	bgSize = 0.0;
	bgPos.x = bgPos.y = 0.0;
	bgAngle = 0.0;
	bgScreen = 0;
	char *name = ParseManifest(json, "/tmp/zip");
	assert_string_equal(name, "yard.xtc");
	assert_string_equal(bgLoaded, "/tmp/zip/includes/plan.png");
	assert_true(bgSize == 24.0);
	assert_true(bgPos.x == 12.5 && bgPos.y == 6.25);
	assert_true(bgAngle == 90.0);
	assert_int_equal(bgScreen, 40);
	free(name);
	CountingFree(json);
	assert_int_equal(jsonLive, 0);
}

int main(void)
{
	const struct CMUnitTest tests[] = {
		cmocka_unit_test_setup_teardown(NoBackground, Setup, Teardown),
		cmocka_unit_test_setup_teardown(EmptyBackground, Setup, Teardown),
		cmocka_unit_test_setup_teardown(BackgroundRoundTrip, Setup, Teardown),
	};
	return cmocka_run_group_tests(tests, NULL, NULL);
}
