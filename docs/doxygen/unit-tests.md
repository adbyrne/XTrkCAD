\page unit-tests Unit Tests

Unit tests check one source file, or a few, without starting the program. They use
[CMocka](https://cmocka.org/) and live in `app/bin/unittest/`, `app/wlib/gtk3lib/unittests/` and
`app/dynstring/unittest/`. The demo-playback tests, which run the whole program, are on the
\ref regression-tests "Regression Test Demos" page. What each unit test covers is written at the
top of its source file.

# Running them {#unit-tests-running}

A build configured with `-DXTRKCAD_TESTING=ON` builds them (CMocka found turns it on too).

```sh
ctest --test-dir build -LE regression                  # all unit tests
ctest --test-dir build -R FormTest --output-on-failure # one of them
```

Tests labelled `gtk-display` create GTK widgets and need a display (`xvfb-run` on a machine
without one). Under the sanitizers, leave them out with `-LE gtk-display`: see
\ref advanced-optional-local-checks "Regression tests and other local checks".

# Writing one {#unit-tests-writing}

- **One CMake call.** `xtrkcad_add_unit_test(<target> <test> [MATH] SOURCES … INCLUDES … LIBS …)`
  (`CMake/XtrkcadUnitTest.cmake`) makes the executable and the ctest test; see
  \ref cmake-conventions "Changing the CMake files".
- **Link the code under test, stub the rest.** `SOURCES` names the files under test. Everything
  else they call is defined in the test file as a small stub: the log calls (`LogPrintf()`,
  `LogFindIndex()`, `logTable_da`), `wTextToUTF8()`, and the program's globals the code reads
  (`units`, `curScaleRatio`, `GetDistanceFormat()`), which each test then sets as it needs.
  A stub behaves like the real function where the code depends on it: `MyMalloc()` returns zeroed
  memory, so a stub has to use `calloc()`, not `malloc()`.
- **Files the test reads.** Copy them into a folder of their own in the build directory
  (`configure_file(... COPYONLY)`) and give the test that folder as a compile definition, as
  `CatalogTest` does with `CATALOGTEST_DIR`. A working directory doesn't work: the helper registers
  the test as `add_test(<test> <target>)`, so ctest looks for the program in that directory.
- **Windows links stricter.** A test that links part of a big file, such as `misc.c`, needs a
  stub for each new function that file calls, even one the test never reaches: Linux links
  without it, Windows doesn't. Code under `#ifdef UTFCONVERT` (`common.h`, Windows only) calls
  `Convert2UTF8()` and `ConvertUTF8ToSystem()` (`utf8convert.c`), so a test that links such a
  file needs no-op stubs for them under the same `#ifdef`, as `getargstest.c` and
  `manifesttest.c` have. Linux never compiles those calls, so check by building the test with
  `-DUTFCONVERT` added to its compile flags.

# Free everything {#unit-tests-free}

CI's `c-tests-sanitizers` job runs the unit tests under ASan with leak detection on. It can only
find a leak in code the test runs, so free what the test made in a teardown, through the code's
own free functions (`cmocka_run_group_tests(tests, NULL, Teardown)`). A test that frees nothing
leaves those functions untested: `CatalogTest` had no teardown, and when it got one it found a
double free and several leaks in `partcatalog.c`.

To run them as CI does:

```sh
cmake -B build-asan -S . -G Ninja -DCMAKE_BUILD_TYPE=Debug -DXTRKCAD_TESTING=ON \
      -DCMAKE_C_COMPILER=clang -DXTRKCAD_SANITIZE=ON
cmake --build build-asan
UBSAN_OPTIONS=halt_on_error=1 ctest --test-dir build-asan -LE "regression|gtk-display"
```

# Show that it can fail {#unit-tests-fail}

A test that has only ever passed proves nothing. For a fix, run the new test on the old code
(stash the fix) and see it fail, then pass with the fix; for a new check, break what it checks
(remove a fixture file, change an expected value) and see it fail. Say what you saw in the
commit message.

# Decimal comma {#unit-tests-locale}

Code that reads or writes numbers depends on `LC_NUMERIC`. A test for it sets a locale with a
decimal comma and skips when the machine doesn't have it:

```c
if (setlocale(LC_NUMERIC, "de_DE.UTF-8") == NULL) {
	skip();
}
/* ... */
setlocale(LC_NUMERIC, "C");
```

`FormTest`'s `DecimalComma` test is an example.
