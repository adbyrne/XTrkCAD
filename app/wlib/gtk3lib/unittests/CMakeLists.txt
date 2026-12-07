# build unit tests for the GTK3 wlib (xtrkcad_add_unit_test(),
# CMake/XtrkcadUnitTest.cmake)

# the wlib headers and app/bin, for i18n.h
set(_xtrkcad_wlib_ut_includes
	"${CMAKE_CURRENT_SOURCE_DIR}/../../include"
	"${CMAKE_CURRENT_SOURCE_DIR}/../../../bin"
)

# the preferences
xtrkcad_add_unit_test(preftest PreferenceTest
	FOLDER UnitTestsWLib
	INCLUDES ${_xtrkcad_wlib_ut_includes}
	LIBS xtrkcad-wlib PkgConfig::GTK3)

# the MRU list: mrulist.c alone, so it runs without a display and the
# sanitizer job checks it for leaks (Development Issues #112)
xtrkcad_add_unit_test(mrulisttest MRUListTest
	FOLDER UnitTestsWLib
	SOURCES ../mrulist.c
	INCLUDES ${_xtrkcad_wlib_ut_includes}
	LIBS PkgConfig::GTK3)

# the tooltip lookup and the list of tooltips nothing asked for
# (-d unusedhints=1): tooltip.c alone, so it runs without a display and the
# sanitizer job checks it for leaks (Development Issues #123)
xtrkcad_add_unit_test(tooltiptest TooltipTest
	FOLDER UnitTestsWLib
	SOURCES ../tooltip.c
	INCLUDES ${_xtrkcad_wlib_ut_includes}
	LIBS PkgConfig::GTK3)

# the menu lists (Recent files): contexts are freed when an entry leaves the
# list (Development Issues #112)
xtrkcad_add_unit_test(recentusetest RecentUseTest
	FOLDER UnitTestsWLib
	INCLUDES ${_xtrkcad_wlib_ut_includes}
	LIBS xtrkcad-wlib PkgConfig::GTK3)

# the text of a list row that recording writes and playback finds again
xtrkcad_add_unit_test(listrowtexttest ListRowTextTest
	FOLDER UnitTestsWLib
	INCLUDES ${_xtrkcad_wlib_ut_includes}
	LIBS xtrkcad-wlib PkgConfig::GTK3)

# the file selector helpers
# fileselector.c is included by the test, so xtrkcad-wlib is not linked
xtrkcad_add_unit_test(fileselectortest FileSelectorTest
	FOLDER UnitTestsWLib
	INCLUDES ${_xtrkcad_wlib_ut_includes}
	LIBS PkgConfig::GTK3)

# the getopt() replacement used on Windows
# win32/getopt.c is included by the test, so it runs on every platform
xtrkcad_add_unit_test(getopttest GetoptTest
	FOLDER UnitTestsWLib
	INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/../../include")

# the names a pre-release uses (Development Issues #94);
# prerelease.c is included by the test
xtrkcad_add_unit_test(prereleasetest PrereleaseTest
	FOLDER UnitTestsWLib
	LIBS PkgConfig::GTK3)

# the Windows code page conversions (Development Issues #92)
# win32/utf8conv.c is included by the test; it calls the Windows API
if(WIN32)
	xtrkcad_add_unit_test(utf8convtest UTF8ConvTest
		FOLDER UnitTestsWLib
		INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/../../include")
endif()

# text converted to UTF-8 for GTK (Development Issues #92)
xtrkcad_add_unit_test(convertinputtest ConvertInputTest
	FOLDER UnitTestsWLib
	INCLUDES ${_xtrkcad_wlib_ut_includes}
	LIBS xtrkcad-wlib PkgConfig::GTK3)

# positioning in multiline text controls
xtrkcad_add_unit_test(textpositiontest TextPositionTest MATH
	FOLDER UnitTestsWLib
	INCLUDES ${_xtrkcad_wlib_ut_includes}
	LIBS xtrkcad-wlib PkgConfig::GTK3)

# setting values in entry fields
# entry.c is included by the test, so xtrkcad-wlib is not linked
xtrkcad_add_unit_test(entrytest EntryTest
	FOLDER UnitTestsWLib
	INCLUDES ${_xtrkcad_wlib_ut_includes}
	LIBS PkgConfig::GTK3)

# the text layouts every string is drawn and measured with
# font.c is included by the test, so xtrkcad-wlib is not linked
xtrkcad_add_unit_test(fonttest FontTest MATH
	FOLDER UnitTestsWLib
	INCLUDES ${_xtrkcad_wlib_ut_includes}
	LIBS PkgConfig::GTK3)

# the strings the preferences hand out (Development Issues #107)
# wpref.c is included by the test, so xtrkcad-wlib is not linked; it needs no
# display, so the sanitizer job checks it for leaks
xtrkcad_add_unit_test(prefstringtest PrefStringTest
	FOLDER UnitTestsWLib
	INCLUDES ${_xtrkcad_wlib_ut_includes}
	LIBS PkgConfig::GTK3)

# These tests create GTK widgets, so they need a display (CI runs them under
# xvfb-run). Jobs without one, and the ASan/Valgrind jobs, where GTK's own
# allocations show up as leaks, leave them out with -LE gtk-display. Label any
# new test here that calls into GTK.
# FontTest needs no display, but Pango and fontconfig keep caches to the end
# of the program that the leak check would report, so it has the label too.
set_tests_properties(PreferenceTest RecentUseTest TextPositionTest EntryTest
	ConvertInputTest FontTest
	PROPERTIES LABELS gtk-display
)
