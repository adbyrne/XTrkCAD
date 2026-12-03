/** \file prefstringtest.c
 * Unit tests for the strings wPrefGetStringBasic() returns.
 *
 * No caller frees what wPrefGetStringBasic() returns, and many keep the
 * pointer, so the preferences keep the string themselves: the same value
 * comes back as the same pointer, and a string handed out stays valid when
 * the value changes. It used to return a new copy on every call, which
 * nobody freed (Development Issues #107).
 *
 * wpref.c is included, so the test needs no display and isn't labelled
 * gtk-display: the sanitizer job checks it for leaks.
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

#include <stdarg.h>
#include <stddef.h>
#include <setjmp.h>
#include <cmocka.h>

/* wpref.c is included, so the test links only GTK */
#include "../wpref.c"
#include <glib/gstdio.h>

/* What wpref.c calls from the rest of wlib */
char wConfigName[] = "prefstringtest";

static char *workDir;

const char *wGetAppWorkDir(void)
{
	return workDir;
}

void wExit(int rc)
{
	exit(rc);
}

GtkWidget *wlibAppWinGetMain(void)
{
	return NULL;
}

int wNoticeWithIcon(int type, const char *msg, const char *yes,
                    const char *no)
{
	(void)type;
	(void)msg;
	(void)yes;
	(void)no;
	return 0;
}

static int Setup(void **state)
{
	(void)state;
	workDir = g_dir_make_tmp("prefstringtest-XXXXXX", NULL);
	return workDir == NULL;
}

static int Teardown(void **state)
{
	(void)state;
	char *ini = g_strdup_printf("%s/%s.ini", workDir, wConfigName);
	g_remove(ini);
	g_free(ini);
	g_rmdir(workDir);
	g_free(workDir);
	return 0;
}

/* A value that isn't set is NULL */
static void Missing(void **state)
{
	(void)state;
	assert_null(wPrefGetStringBasic("test", "missing"));
}

/* The same value comes back as the same string, not a new copy each time */
static void SameValueSameString(void **state)
{
	(void)state;
	wPrefSetString("test", "same", "one");
	char *first = wPrefGetStringBasic("test", "same");
	char *second = wPrefGetStringBasic("test", "same");
	assert_string_equal(first, "one");
	assert_ptr_equal(first, second);
}

/* A new value is a new string, and the old one is still there for whoever
 * kept it */
static void ChangedValue(void **state)
{
	(void)state;
	wPrefSetString("test", "changed", "old");
	char *old = wPrefGetStringBasic("test", "changed");
	wPrefSetString("test", "changed", "new");
	char *changed = wPrefGetStringBasic("test", "changed");
	assert_string_equal(changed, "new");
	assert_string_equal(old, "old");
	assert_ptr_equal(changed, wPrefGetStringBasic("test", "changed"));
}

/* Keys in different sections don't share a string */
static void Sections(void **state)
{
	(void)state;
	wPrefSetString("one", "key", "first");
	wPrefSetString("two", "key", "second");
	assert_string_equal(wPrefGetStringBasic("one", "key"), "first");
	assert_string_equal(wPrefGetStringBasic("two", "key"), "second");
}

/* After the preferences are reset and read again, strings handed out
 * before are still valid (a demo's playback resets them) */
static void Reset(void **state)
{
	(void)state;
	wPrefSetString("test", "reset", "kept");
	char *before = wPrefGetStringBasic("test", "reset");
	wPrefFlush(NULL);
	wPrefReset();
	char *after = wPrefGetStringBasic("test", "reset");
	assert_string_equal(before, "kept");
	assert_string_equal(after, "kept");
	assert_ptr_equal(before, after);
}

int main(void)
{
	const struct CMUnitTest tests[] = {
		cmocka_unit_test(Missing),
		cmocka_unit_test(SameValueSameString),
		cmocka_unit_test(ChangedValue),
		cmocka_unit_test(Sections),
		cmocka_unit_test(Reset),
	};
	int rc = cmocka_run_group_tests(tests, Setup, Teardown);
	wPrefReset();
	return rc;
}
