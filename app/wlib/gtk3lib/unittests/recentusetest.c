/** \file recentusetest.c
 * Unit tests for the menu lists (recentuse.c), such as Recent files: an
 * entry's context is freed, by the function the list was given, when the
 * entry leaves the list (Development Issues #112).
 */

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>

#include <cmocka.h>

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "wlib.h"
#include "../gtkint.h"

long dontHideCursor;

/* The contexts freed, in order */
static char freed[8][16];
static int freedCnt;

static void FreeContext(void *context)
{
	assert_true(freedCnt < 8);
	strcpy(freed[freedCnt++], (char *)context);
	free(context);
}

static wControl_p NewList(int max)
{
	freedCnt = 0;
	wControl_p menu = wMenuPopupCreate(NULL, "test");
	wControl_p list = wMenuListCreate(menu, "", NEWEST_TOP, max, NULL);
	wMenuListSetFreeProc(list, FreeContext);
	return list;
}

static void Add(wControl_p list, const char *label, const char *context)
{
	wMenuListAdd(list, 0, label, strdup(context));
}

/* Adding a label that is in the list replaces its entry: the old context goes */
static void ReplacedEntryFreed(void **state)
{
	(void)state;
	wControl_p list = NewList(4);
	Add(list, "yard.xtc", "/old/yard.xtc");
	Add(list, "yard.xtc", "/new/yard.xtc");
	assert_int_equal(wMenuListGetCount(list), 1);
	assert_int_equal(freedCnt, 1);
	assert_string_equal(freed[0], "/old/yard.xtc");
	void *context;
	assert_non_null(wMenuListGet(list, 0, &context));
	assert_string_equal((char *)context, "/new/yard.xtc");
	wMenuListClear(list);
}

/* A full list drops its oldest entry, and that entry's context */
static void EvictedEntryFreed(void **state)
{
	(void)state;
	wControl_p list = NewList(2);
	Add(list, "a", "A");
	Add(list, "b", "B");
	Add(list, "c", "C");
	assert_int_equal(wMenuListGetCount(list), 2);
	assert_int_equal(freedCnt, 1);
	assert_string_equal(freed[0], "A");
	wMenuListClear(list);
}

/* Delete and Clear free the contexts */
static void DeleteAndClearFree(void **state)
{
	(void)state;
	wControl_p list = NewList(4);
	Add(list, "a", "A");
	Add(list, "b", "B");
	Add(list, "c", "C");
	wMenuListDelete(list, "b");
	assert_int_equal(freedCnt, 1);
	assert_string_equal(freed[0], "B");
	wMenuListClear(list);
	assert_int_equal(wMenuListGetCount(list), 0);
	assert_int_equal(freedCnt, 3);
}

/* Without a free function the caller keeps the contexts */
static void NoFreeProcKeepsContexts(void **state)
{
	(void)state;
	static char a[] = "A", b[] = "B";
	freedCnt = 0;
	wControl_p menu = wMenuPopupCreate(NULL, "test");
	wControl_p list = wMenuListCreate(menu, "", NEWEST_TOP, 1, NULL);
	wMenuListAdd(list, 0, "a", a);
	wMenuListAdd(list, 0, "b", b);
	wMenuListClear(list);
	assert_int_equal(freedCnt, 0);
}

/* wlib's main() calls this for the version option */
void wPrintVersion(void)
{
}

wControl_p wMain(int argc, char **argv)
{
	const struct CMUnitTest tests[] = {
		cmocka_unit_test(ReplacedEntryFreed),
		cmocka_unit_test(EvictedEntryFreed),
		cmocka_unit_test(DeleteAndClearFree),
		cmocka_unit_test(NoFreeProcKeepsContexts),
	};

	wInitAppName("recentusetest");

	// wMain()'s return value feeds GTK window management, not the process
	// exit code, so exit directly with cmocka's result (see preftest.c).
	exit(cmocka_run_group_tests(tests, NULL, NULL));
}
