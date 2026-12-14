/** \file PathsTest.c
* Unit tests for the paths module
*/

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>

#include <cmocka.h>

#include <string.h>
#include <stdio.h>

#include <dynstring.h>
#include "../paths.h"

#ifdef WINDOWS
#define TESTPATH "C:\\Test\\Path"
#define TESTFILENAME "file.test"
#define TESTFILE TESTPATH "\\" TESTFILENAME
#define TESTPATH2 "D:\\Root"
#define TESTFILE2 TESTPATH2 "\\file2."

#define TESTRELATIVEPATH "Test\\Path"
#define DEFAULTPATH "C:\\Default\\Path"
#else
#define TESTPATH "/Test/Path"
#define TESTFILENAME "file.test"
#define TESTFILE TESTPATH "/" TESTFILENAME
#define TESTPATH2 "/Root"
#define TESTFILE2 TESTPATH2 "/file2."

#define TESTRELATIVEPATH "Test/Path"
#define DEFAULTPATH "/Default/Path"

#endif //WINDOWS

// Dummy functions to satisfy the linker

void
wPrefSetString(const char *section, const char *key, const char *value)
{}

char *wPrefGetStringExt(const char *section, const char *key)
{
	return(NULL);
}

char *wPrefGetString(const char *section, const char *key)
{
	return(DEFAULTPATH);
}

const char *wGetUserHomeDir(void)
{
	return(DEFAULTPATH);
}

void AbortProg(const char *a, const char *b, int d, const char *c)
{
	return;
}

#include "../paths.c"

static void SetGetPath(void **state)
{
	char *string;
	(void)state;

	string = GetCurrentPath("Test");
	assert_string_equal(string, DEFAULTPATH);

	SetCurrentPath("Test", TESTFILE );
	string = GetCurrentPath("Test");
	assert_string_equal(string, TESTPATH);

	SetCurrentPath("Test", TESTFILE2);
	string = GetCurrentPath("Test");
	assert_string_equal(string, TESTPATH2);
}

static void Makepath(void **state)
{
	(void)state;
	char *path;

#ifdef WINDOWS
	MakeFullpath(&path,
	             "C:",
	             TESTRELATIVEPATH,
	             TESTFILENAME,
	             NULL);

	assert_string_equal(path, "C:" TESTRELATIVEPATH "\\" TESTFILENAME);
#else
	MakeFullpath(&path,
	             TESTRELATIVEPATH,
	             TESTFILENAME,
	             NULL);

	assert_string_equal(path, TESTRELATIVEPATH "/" TESTFILENAME);
#endif // WINDOWS

	free(path);

#ifdef WINDOWS
	MakeFullpath(&path,
	             "C:",
	             "test",
	             "\\subdir",
	             TESTFILENAME,
	             NULL);
	assert_string_equal(path, "C:test\\subdir\\" TESTFILENAME);
#else
	MakeFullpath(&path,
	             "test",
	             "/subdir",
	             TESTFILENAME,
	             NULL);
	assert_string_equal(path, "test/subdir/" TESTFILENAME);

#endif // WINDOWS


	free(path);
}

static void ConvertPath(void **state)
{
	char path[] = "Test\\Path\\file.xtc";
	(void)state;
	ConvertPathForward(path);
	assert_string_equal(path, "Test/Path/file.xtc");
}

static void FindFilenameTest(void **state)
{
	char withpath[] = TESTFILE;
	char nopath[]   = TESTFILENAME;
	(void)state;
	assert_string_equal(FindFilename(withpath), TESTFILENAME);
	assert_string_equal(FindFilename(nopath),   TESTFILENAME);
#ifdef WINDOWS
	char forward[] = "D:/Test/Path/" TESTFILENAME;
	char mixed[]   = "D:\\Test/Path\\" TESTFILENAME;
	char mixed2[]  = "D:\\Test\\Path/" TESTFILENAME;
	assert_string_equal(FindFilename(forward), TESTFILENAME);
	assert_string_equal(FindFilename(mixed),   TESTFILENAME);
	assert_string_equal(FindFilename(mixed2),  TESTFILENAME);
#endif
}

static void FindExtensionTest(void **state)
{
	char withext[] = "layout.xtc";
	char noext[]   = "layout";
	(void)state;
	assert_string_equal(FindFileExtension(withext), "xtc");
	assert_string_equal(FindFileExtension(noext),   "");
}

static void AddExtensionTest(void **state)
{
	char buf[64];
	(void)state;
	strcpy(buf, "layout");
	AddDefaultExtension(buf, ".xtc");
	assert_string_equal(buf, "layout.xtc");

	strcpy(buf, "layout.xtce");
	AddDefaultExtension(buf, ".xtc");
	assert_string_equal(buf, "layout.xtce");  /* existing ext unchanged */
}

#define SEP FILE_SEP_CHAR
#define SYSPARAM(app) SEP "opt" SEP "share" SEP app SEP "params" SEP "a.xtp"

static void FindSystemParamNameTest(void **state)
{
	(void)state;
	assert_string_equal(FindSystemParamName(SYSPARAM("xtrkcad")), "a.xtp");
	assert_string_equal(FindSystemParamName(SYSPARAM("xtrkcad-5.4.0")), "a.xtp");
	assert_string_equal(FindSystemParamName(SYSPARAM("xtrkcad5_4_0")), "a.xtp");
	assert_string_equal(FindSystemParamName(SYSPARAM("xtrkcad-beta")), "a.xtp");
	assert_string_equal(FindSystemParamName(SYSPARAM("xtrkcad-gtk")), "a.xtp");
	// a second match further down the path
	assert_string_equal(FindSystemParamName(SEP "share" SEP "xtrkcad"
	                                        SYSPARAM("xtrkcad-5.4.0")), "a.xtp");
	// the user's own directories
	assert_null(FindSystemParamName(SYSPARAM("xtrkcad-backup")));
	assert_null(FindSystemParamName(SYSPARAM("xtrkcad-betas")));
	assert_null(FindSystemParamName(SYSPARAM("trains")));
	assert_null(FindSystemParamName(SEP "share" SEP "xtrkcad" SEP "a.xtp"));
	assert_null(FindSystemParamName(SEP "share" SEP "xtrkcad"));
	assert_null(FindSystemParamName(""));
#ifdef WINDOWS
	// Case doesn't matter on Windows
	assert_string_equal(FindSystemParamName(SEP "Program Files" SEP "XTrkCad"
	                                        SEP "Share" SEP "XTrkCad" SEP
	                                        "Params" SEP "A.xtp"), "A.xtp");
#else
	assert_null(FindSystemParamName(SEP "opt" SEP "Share" SEP "XTrkCad" SEP
	                                "params" SEP "a.xtp"));
#endif
}

#define SYSDIR(app) SEP "opt" SEP "share" SEP app SEP "params"

static void IsSystemParamDirTest(void **state)
{
	(void)state;
	assert_true(IsSystemParamDir(SYSDIR("xtrkcad")));
	assert_true(IsSystemParamDir(SYSDIR("xtrkcad-5.3.0") SEP));
	assert_true(IsSystemParamDir(SYSDIR("xtrkcad") SEP "sub"));
	assert_false(IsSystemParamDir(SYSDIR("xtrkcad-backup")));
	assert_false(IsSystemParamDir(SEP "home" SEP "me" SEP "params"));
	assert_false(IsSystemParamDir(SEP "opt" SEP "share" SEP "xtrkcad"));
	assert_false(IsSystemParamDir(""));
}

int main(void)
{
	const struct CMUnitTest tests[] = {
		cmocka_unit_test(SetGetPath),
		cmocka_unit_test(Makepath),
		cmocka_unit_test(ConvertPath),
		cmocka_unit_test(FindFilenameTest),
		cmocka_unit_test(FindExtensionTest),
		cmocka_unit_test(AddExtensionTest),
		cmocka_unit_test(FindSystemParamNameTest),
		cmocka_unit_test(IsSystemParamDirTest),
	};
	return cmocka_run_group_tests(tests, NULL, NULL);
}
