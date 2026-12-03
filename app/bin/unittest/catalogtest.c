/** \file catalogtest.c
* Unit tests for part catalog management (partcatalog.c): scan a folder of
* parameter files, build the keyword index, search it and filter keywords.
*
* CATALOGTEST_DIR holds three files: two from Atlas in two scales and one
* from Peco. The group teardown frees the library and the catalog, so the
* sanitizer build's leak check covers partcatalog.c's free functions too.
*/

#include <stdlib.h>
#include <stdarg.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <setjmp.h>
#include <cmocka.h>

#include "../include/partcatalog.h"

ParameterLib *trackLib;
Catalog *catalog;


// some dummy functions to suppress linking problems

/* The LOG macros in partcatalog.c (misc.h) */
dynArr_t logTable_da;
int LogFindIndex(const char *name)
{
	(void)name;
	return 0;
}
void LogPrintf(const char *fmt, ...)
{
	(void)fmt;
}

/* The test files are ASCII already */
bool wTextToUTF8(char *text, size_t size)
{
	(void)text;
	(void)size;
	return true;
}

const char *
wGetUserHomeDir()
{
	return("");
}

void wPrefSetString(const char* a, const char* b, const char* c)
{

}

char* wPrefGetString(const char* section, const char* name)
{
	return("");
}

void AbortProg(const char* a, const char* b, int c, const char*d)
{

}

/* MyMalloc() returns zeroed memory, and partcatalog.c relies on it */
void *
MyMalloc(size_t size)
{
	return(calloc(1, size));
}

void
MyFree(void* memory)
{
	free(memory);
}

char *
MyStrdup(const char* string)
{
	return(strdup(string));
}

void *
MyRealloc(void *memory, size_t size)
{
	return(realloc(memory, size));
}

static void
CreateLib(void **state)
{
	(void)state;
	trackLib = CreateLibrary(CATALOGTEST_DIR);
	assert_non_null((void *)trackLib);
}

static void ScanEmptyDir(void **state)
{
	(void)state;
	bool success;
	DestroyCatalog(trackLib->catalog);
	success = CreateCatalogFromDir(trackLib, "//");
	assert_false(success);
}

static void ScanTestFiles(void **state)
{
	(void)state;
	bool success;
	DestroyCatalog(trackLib->catalog);
	success = CreateCatalogFromDir(trackLib, CATALOGTEST_DIR);
	assert_true(success);
}

static void CreateIndex(void **state)
{
	(void)state;
	unsigned int words = CreateLibraryIndex(trackLib);
	assert_true(words > 0);
}

static void SearchNothing(void **state)
{
	(void)state;
	SearchResult result;
	memset(&result, 0, sizeof result);
	unsigned int files = SearchLibrary(trackLib, "djfhdkljhf", &result);
	assert_true(files == 0);
	SearchDiscardResult(&result);
}

static void SearchSingle(void **state)
{
	(void)state;
	SearchResult result;
	memset(&result, 0, sizeof result);
	int files = SearchLibrary(trackLib, "peco", &result);
	assert_true(files==1);
	SearchDiscardResult(&result);
}

static void SearchMultiple(void **state)
{
	(void)state;
	SearchResult result;
	memset(&result, 0, sizeof result);
	int files = SearchLibrary(trackLib, "atlas", &result);
	assert_true(files == 2);
	SearchDiscardResult(&result);
}

static void FilterTest(void **state)
{
	(void)state;
	bool res;

	res = FilterKeyword("test");
	assert_false(res);
	assert_true(FilterKeyword("&"));
	assert_false(FilterKeyword("n"));
}

/* Free everything, so that the sanitizer build's leak check sees no leak */
static int Teardown(void **state)
{
	(void)state;
	DiscardLibrary(trackLib);
	CatalogDiscard(catalog);
	MyFree(catalog);
	return 0;
}

int main(void)
{
	const struct CMUnitTest tests[] = {
		cmocka_unit_test(CreateLib),
		cmocka_unit_test(ScanEmptyDir),
		cmocka_unit_test(ScanTestFiles),
		cmocka_unit_test(CreateIndex),
		cmocka_unit_test(SearchNothing),
		cmocka_unit_test(SearchSingle),
		cmocka_unit_test(SearchMultiple),
		cmocka_unit_test(FilterTest),
	};

	catalog = InitCatalog();

	return cmocka_run_group_tests(tests, NULL, Teardown);
}