\page testing Testing

How XTrkCAD is tested: unit tests, the regression tests that play scripts back in the whole
program, sanitizers, Valgrind and leak checks, and debug logging. Read it before writing a test or
chasing a bug. Building the tests is on the \ref building "Building" page, and what CI runs is on
the \ref advanced "CI and Packaging" page.

\subpage unit-tests "Unit Tests": how to run and write unit tests, stub the rest of the program,
free everything for the leak check, and show that a test can fail.

\subpage playback-commands "Playback Command Reference": every command a playback script can
use, from the demos' `MESSAGE` and `STEP` to the regression checks.

\subpage regression-tests "Regression Test Demos": each demo the regression suite plays back,
with its description and the layout it ends with.

\subpage log "Log Commands": every debug-logging category you can turn on with `-d`.

\tableofcontents

# Regression tests and other local checks {#advanced-optional-local-checks}

Not part of the everyday build/test loop, but available if you're chasing a specific class of
bug:

- **Sanitizers** — `-DXTRKCAD_SANITIZE=ON -DCMAKE_C_COMPILER=clang` builds everything with
  ASan/UBSan, the program included, so the regression tests run under them too. If the compiler can't
  link them (GCC without libasan and libubsan), configure stops and says so. Run those with
  `ASAN_OPTIONS=detect_leaks=0`, as `regression-gtk3-sanitizers` does: GTK and GLib keep
  allocations to the end of the program, so every test would report leaks. Set
  `UBSAN_OPTIONS=halt_on_error=1` as CI does, or UBSan only reports an error and the test passes. For the unit tests,
  leave leak detection on and leave out the GTK widget tests with `-LE gtk-display`, for the
  same reason. They still run elsewhere, e.g. under `c-tests-linux`'s `xvfb-run`. Tests labelled `gtk-display` create GTK widgets and
  need a display; give any new test that calls into GTK the same label
  (`app/wlib/gtk3lib/unittests/CMakeLists.txt`).
- \anchor lsan-expected **Leak reports that are expected** — to look for leaks in the program itself,
  run a sanitizer build's regression tests with leak detection on, e.g.
  `ASAN_OPTIONS=detect_leaks=1:log_path=<dir>/asan` (one report per test process). It is slow
  and large: at level `full` it takes about 1.7 times as long as a plain `full` run (see
  "Regression test levels" below for how to judge that on your machine) and writes about 1.6 GB
  of reports on the reference machine, so make room first. Most of what LSan reports there is
  memory that is allocated once and kept until the program exits. It doesn't grow while the
  program runs, so it isn't a leak worth fixing. Expect these, in nearly every process:
  - the main window and its widgets (`wWinMainCreate()`), the icons
    (`wIconCreatePixBufFromResource()`), the fonts and Pango's font cache (`font.c`), rendered
    labels (`RenderToPixbuf()`, `freetypelabel.c`) and the toolbar's wrap box (`eggwrapbox.c`);
  - the parameter files read at startup (`ReadParamFile()` and `ReadParams()`, `paramfile.c`);
  - the demo list (`ReadDemo()` in `macro.c`, with its `MakeFullpath()` paths).

  `tools/lsan-summary.py <dir>` sums the reports up: one line for each place in XTrkCAD's source
  where leaked memory was allocated, the largest first, with its bytes, its leaks and how many
  processes reported it. To tell these from a real leak, compare a place's leaks with the number
  of processes: memory kept once shows up about the same number of times in every process, while
  a real leak's count grows with what the test does. The check that counts is `MEMCHECK mark` and
  `same` (\ref advanced-optional-local-checks "below"), which sees only memory that grows; a fixed
  leak should get one. Of the leaks found in 2026-12, those not fixed yet are in
  \devissue{103} (a Cornu drawn during Join) and \devissue{114} (Bezier and Cornu segments).
- **Valgrind** — `ctest -T memcheck --overwrite MemoryCheckCommand=$(which valgrind)`.
  `-LE gtk-display` here too, for the same GTK3-internals reason.
- **Regression test levels** — `-DXTRKCAD_REGRESSION_LEVEL=critical|ci|full` picks which
  regression tests run; the ones above it are added but disabled, so `ctest` lists them as not run.
  - `critical` (label `regression-critical`): the checks of code that changes data and of bugs
    already fixed, each a few seconds: `RegressionParamCheck.*`, `RegressionNotice.*`,
    `RegressionCompare.*`, `RegressionParams.*`, `RegressionHints.*`, the round-trip fixtures, and round trip and
    Properties on a few small examples. The default for a local
    build, and what `regression-windows` and `regression-macos` run on a pull request.
  - `ci` (label `regression-ci`): critical plus every example layout and the demos
    (`RegressionSuite`, or the per-demo tests on Windows). The Linux PR jobs run it, and Windows and
    macOS on `main`.
  - `full` (label `regression`): everything, with the per-demo cold starts, the largest layouts and
    export. The default when `CI` is set; run it before pushing a change to shared code.

  How long a level takes depends on the machine, so time `critical` on yours first and scale from
  it: `ci` takes about 2.3 times as long and `full` about 4.5 times, and a `full` leak run (above)
  about 7.6 times. For reference only, these are the times measured on one machine (i7-13700F,
  24 threads, 31 GB, Fedora 45, 2026-12), Debug build, `ctest` with no `-j`, unit tests included:

  | Run | Tests | Time | Times `critical` |
  |---|---|---|---|
  | `critical` | 125 | 7.5 min | 1 |
  | `ci` | 215 | 17.5 min | 2.3 |
  | `full` | 337 | 34 min | 4.5 |
  | `full`, sanitizer build with leak detection | 337 | 58 min | 7.6 |

  The list of critical tests is at the end of `app/bin/RegressionTests.cmake`. A new test belongs
  there when it checks data-changing code and takes seconds.
- **Regression demo-playback suite** — `-DXTRKCAD_REGRESSION_TESTING=ON` (auto-enabled on Linux
  when `xvfb-run` or an existing `DISPLAY` is found) adds a `ctest` target for each
  entry in `app/lib/xtrkcad.xtq`'s `DEMO` list, for targeting a single demo during local
  debugging (`ctest -R Regression.dmease.xtr`), plus a `RegressionSuite` test (label
  `regression-ci`) that replays every demo in one process — what CI actually gates on, via its
  own `regression-gtk3` job (`ctest --test-dir build -L regression-ci`), rather than the 47
  individual tests, to avoid multiplying per-test process/X-session startup overhead. These tests
  need a real installed tree, not just the build tree, because `wGetAppLibDir()`
  (`app/wlib/gtk3lib/unix/ixpaths.c`) can't find `demos`/`params`/compiled icon resources in the
  build tree alone; a `RegressionInstall` `ctest` fixture runs `cmake --install` into a scratch
  prefix automatically before any regression test executes. Each regression test also gets its
  own scratch `$HOME` (XTrkCAD persists a benchwork-lumber catalog, an MRU color list, etc. to
  `$HOME/.<binary-name>/xtrkcad.rc` — the directory is version/build-hash-qualified, e.g.
  `.xtrkcad-5.4.0.<hash>`, not plain `.xtrkcad`; and two runs sharing a real `$HOME` can produce a
  false FAIL from state an earlier run left behind) and `RUN_SERIAL TRUE` (`xvfb-run -a`'s
  free-display detection isn't atomic against other concurrent `xvfb-run` instances, confirmed
  empirically: a batch of the per-demo tests under `ctest -j 4` failed 8/48, all cleanly
  reproducing as passes when rerun alone). Both together make `ctest -j N` safe for the whole
  suite from a normal desktop checkout — the cheap non-display unit tests elsewhere in the
  project parallelize freely, while regression tests still run one at a time relative to each
  other and to everything else. A `RegressionCleanHomes` fixture wipes and recreates every scratch
  `$HOME` at the *start of each ctest invocation* (not just once at CMake configure time), so a
  process killed uncleanly by e.g. `ctest`'s own `TIMEOUT` can't leave behind a stale checkpoint
  file that would otherwise make `OfferCheckpoint()` (`misc.c`) pop a blocking resume/discard
  dialog on the *next* run — invisible and unclickable under a headless Xvfb session, which looks
  exactly like a hung regression. The wipe must recreate every directory it just removed, not just
  the root: `wGetAppWorkDir()` creates only `$HOME/.<binary-name>` via a non-recursive `g_mkdir()`,
  which fails with `ENOENT` (and pops that same kind of unclickable modal) if `$HOME` itself is
  missing (see \devissue{24}). So a new test's `$HOME` goes on `_xtrkcad_regression_home_dirs`
  (`RegressionTests.cmake`), the list the wipe recreates; `xtrkcad_add_regression_test()` stops
  the configure if it isn't. A missing home can pass on a desktop, where GTK's input method and
  image loaders create `$HOME/.config` and `$HOME/.cache` at startup, and still fail on a CI
  runner ("Cannot create .../.xtrkcad-..."; \devissue{130}'s test did). On a
  `REGRESSION FAIL`, each test's `COMMAND` also cats `$HOME/.<binary-name>/xtrkcad.regress` — the
  full actual-vs-expected track dump `CheckRegressionResult()` (`track.c`) writes there — to stdout
  before exiting, so that detail is visible in `ctest --output-on-failure`/`-VV` output instead of
  sitting in a directory the next test's `RegressionCleanHomes` run is about to delete. Every
  regression test also runs with `-d init=1` (`/d init=1` on Windows), which logs each startup
  step (`misc.c`'s `init` category: `createMenus`, `paramFileInit`, ... `Initialization complete`):
  a test that crashes during startup shows the last step it reached. On Windows the option
  character is `/`: a `-` option there is taken as the file to open, and getopt stops at it, so
  the `/T` after it was lost and every test waited in the GUI until its timeout (
  \devissue{90}).
- **`regression-gtk3-standalone` CI job** — runs the per-demo targets individually
  (`ctest --test-dir build -L "^regression$" -LE "regression-ci"`), separately from the
  `regression-gtk3` job's single-process `RegressionSuite` run. The two setups aren't
  interchangeable: some cold-start-only bugs only reproduce standalone (a fresh process, first
  paint) and pass inside the full suite (where the same demo runs warm, after other demos have
  already drained any startup event backlog) — see
  \devissue{21}'s `wDrawStart`
  reentrancy and mouse-synthesis bugs, both of which needed this standalone mode to catch.
- **`dmjnss.xtr` excluded from `RegressionSuite` on arm64** — its "join straights cornu" check
  fails deterministically on arm64 Release builds (~0.1 degree cornu-join angle divergence).
  Root cause not yet found: tried and ruled out AArch64 FMA-contraction of `spiro.c`'s
  Newton-Raphson solver (forcing `-ffp-contract=off` on the cornu library had zero effect on the
  actual failing job, so something else is going on). `app/bin/RegressionTests.cmake` excludes it
  from `RegressionSuite`'s demo list whenever `CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64"`
  (see \devissue{28}) so CI can still
  gate on the rest of the suite on that architecture. Temporary — remove the exclusion once \devissue{28}
  is actually root-caused and fixed, don't leave it in place indefinitely.
- **Wayland desktop: regression tests forced to X11** — `xvfb-run` only overrides `DISPLAY`, not
  `WAYLAND_DISPLAY`. On a Wayland session, GTK3's backend auto-detect then prefers the real
  compositor over the X11 display `xvfb-run` just set up, so every regression test opened real
  windows on the developer's own desktop and stole focus instead of running isolated inside the
  virtual framebuffer. `app/bin/RegressionTests.cmake` wraps every regression test's command with
  `if [ -n "$WAYLAND_DISPLAY" ]; then export GDK_BACKEND=x11; fi` — a no-op on a pure-X11 session
  or a CI runner (no `WAYLAND_DISPLAY` there), a hard backend override on a Wayland desktop.
- **What a `REGRESSION` block checks** — each track in the block is looked up by index and compared
  with the live track, and the number of tracks has to match. Positions are compared within 0.1
  layout unit (`IsPosClose()`, `track.c`). The three `RegressionCompare.*` tests check this check:
  one fixture in `app/bin/unittest/testfiles/` has to match, and two have to be reported, a wrong
  turnout segment and an extra track. A note is compared by what it holds too: its text (text
  and JSON notes), its link's title and URL, or its file's title and path (`CompareNote()`,
  `trknote.c`). Undo is suspended while a block is read, as reading the expected tracks creates
  them and would otherwise record them in the current Undo step. When a block fails after a
  change, work out which side is right before regenerating it (`-d regression=3` writes new blocks
  to `xtrkcad.regress`).
- **Layout round trip (`RegressionRoundTrip.*`)** — one test per layout in `app/lib/examples` and its sub-folders (`Showcase layouts`, `Utilities`), named after the file: `-T<layout>.xtc`
  loads it, saves it, reloads the save and saves again, and the saves have to match, leaving out the
  date and `MAPSCALE` (it follows from the window size). The same goes for `.xtce`, saved both
  elsewhere and in the working directory (`LayoutRoundTripTest()`, `fileio.c`). The tests have the
  `regression-ci` label, so the sanitizer job runs them too. That matters: ASan's fill pattern exposes
  values read from uninitialised memory that a normal build happens to see as 0. It proves saving is
  stable, not that the first load of an old file read everything in it. `empty_text` and
  `empty_text_check` use a small layout of their own, with empty text segments, and also compare the
  saved texts with the source. `objects` and `objects_check` do the same for the object types no
  example contains: Bezier, sensor, control, switch motor, block and signal.
  `switchmotor_noturnout` (`regression-critical`) loads a switch motor whose turnout doesn't exist:
  the load says so, and drawing and saving it must not follow the missing turnout (a switch motor's
  turnout is also missing while a layout is being read, and a redraw then crashed).
- **Non-ASCII text (`RegressionUtf8.*`, `regression-critical`)** — `roundtrip-utf8.xtc` has UTF-8
  text in every kind of object with a name or a text: the layout titles, a layer, the main note, a
  note, a text, a turnout title, a sensor, control, switch motor, block and signal. Some of the
  characters are in the Windows code page cp1252 (`ü`, `ß`, `°`, `€`) and some aren't (`ą`, `Ł`,
  `日本`). `roundtrip` and `roundtrip_check` save it as `RegressionRoundTrip.*` does, and
  `tools/check-roundtrip-utf8.sh` compares every non-ASCII line with the source byte for byte.
  `describe` opens Properties on every object as `RegressionDescribe.*` does, and fails on a Pango
  "Invalid UTF-8" warning. `cp1252`, `cp1252_check` and `cp1252_describe` do the same with
  `roundtrip-cp1252.xtc`, the same objects with their text in cp1252, as layouts made from the
  parameter files before 2017 and layouts saved on Windows before 5.4.0 have it: the save has to
  match `roundtrip-cp1252-expected.xtc`, in UTF-8. Every line read from a layout or parameter file
  that isn't valid UTF-8 is converted from cp1252 (`wTextToUTF8()`). They're a group of their own
  because Windows used to differ: `UTFCONVERT` (`common.h`) converted text to the system code page
  when it was read, which lost every character the code page doesn't have. Now it only converts
  file names, so `regression-windows` runs them, unlike `RegressionDescribe.*` (Development Issues
  #83).
- **Properties without an edit (`RegressionDescribe.*`)** — one test per example layout:
  `-Tdescribe:<layout>` loads it, saves and reloads it, then opens Properties on every object except
  notes and presses Done, as a click with the Describe command does (`LayoutDescribeTest()`,
  `fileio.c`). No dialog may start an Undo step, and every object has to match what it was before,
  compared as the demo check compares them. Drawn objects are compared by position: Properties
  stores a drawn object's rotation in its points, which doesn't move it. Cars aren't compared, as
  only a full save writes them. A Pango "Invalid UTF-8" warning fails the test: every text a
  dialog shows has to be UTF-8, so an example layout has to be saved as UTF-8 too (
  \devissue{83}). The five largest layouts take 20 s to 100 s each, so they're only
  labelled `regression`; the rest are `regression-ci`. `regression-windows` leaves them out: they
  take over ten times as long there, and what they check doesn't depend on the platform.
- **Dialog values (`RegressionParamCheck.*`)** — a script line `PARAMCHECK <dialog> <field> <value>`
  checks a value in an open dialog. Under `-T`, a wrong value or a dialog or field that doesn't exist
  logs `FAIL` and counts as a regression failure; `wrong` makes sure that happens. For a Properties
  dialog, `<dialog>` is `Describe <type>` and `<field>` is the field's position, from 1. `drawlen`
  checks a field that a dialog fills in again after refusing a value. For a message field, such as
  a "New" hint, `<value>` is `shown` or `hidden`. `PARAMETER <dialog> <field> FOCUSOUT` plays back
  a combo box's entry losing focus, which recording now writes too. For a list,
  `PARAMCHECK <dialog> <list> count <n>` checks the number of rows, and
  `PARAMETER <dialog> <list> <n>` with no text picks row `<n>` (recorded lines name the row by its
  text, which is long in the car inventory). `PARAMETER <dialog> <list> ALL` selects every row of
  a list that allows several, such as Custom Management's. For a colour, `<value>` is the RGB
  value, as recording writes it. For a text field, `<value>` is the whole text, with
  `\n` for a line break and `\t` for a tab. For a button, and for `ok` and `cancel`, `<value>` is
  `active` or `inactive`: playback presses a button whether or not it's active, so a script checks
  what the user could press (`wControlIsActive()`). A button without a callback of its own goes to
  the dialog's change handler, as a click does. `PARAMCHECK <dialog> window shown|hidden`
  checks whether the dialog is open, for instance still open after OK refused its values. A
  `HOTBARSELECT` that finds no object logs `FAIL: playback` and fails the test
  (`PlaybackFail()`), where it used to do nothing; the clicks after it then placed nothing. `FILESELECT <file>` answers the next file dialog without opening it
  (`wFilSelSetPlayback()`); a relative name is in the work directory, which each test has to
  itself. `carnew` follows the car dialog's "New" hints while a car is added (Manage > Car
  Inventory). `carsedit` edits a car and cancels an edit, `carsproto` adds a car of a new
  prototype, `carsdelete` answers No and then Yes to Delete and imports cars whose indexes are
  taken, and `carscsv` exports, deletes and imports the inventory and checks every field. `carfind`
  places a car off screen and presses Find (\devissue{78}); `VIEWCHECK <x> <y>` then checks
  the main window is centred on the car, to a twentieth of its size. Shelving a car that is on the
  layout isn't covered. A script line that doesn't parse (`INPUT ERROR`) fails these tests: before,
  the script stopped there and the test still passed. `jsonnote` covers the JSON Note dialog: text that
  isn't a JSON object turns OK inactive and is never saved, even when OK is pressed; the field
  editor's Add, Update and Delete; and Undo and Redo of the edit. It and `undo` also fail on an
  `UNDO ASSERT` line, which otherwise only logs. `todesign` covers the Turnout Designer: each
  design type is designed, placed from the hotbar and compared with a REGRESSION block. A design
  that can't connect is refused and the dialog stays open; a right-hand turnout mirrors the left;
  a design with an existing name asks first (`MSG_TODSGN_REPLACE`), and No keeps the old
  definition; a frog number comes back unchanged when the dialog reopens. In a script,
  `MOUSE 8200 <x> <y>` is the space key (`C_TEXT | ' ' << 8`), which ends a placement. `layers` covers
  the Layers dialog: Add Layer and Delete Layer renumber the layers after them, and the tracks,
  the Layer Groups' members and the current layer have to follow; a layer with objects can't be
  deleted; edited properties are kept. A list check reads the selected row, so select a row with
  `PARAMETER <dialog> <list> <n>` before checking its text. `modify` covers Modify on a Cornu
  and on a Bezier track (`ModifyCornu()`, `ModifyBezier()`, `cmodify.c`): pick the track, drag an
  end or a control point, then `MOUSE 3336 <x> <y>`, the Enter key (`C_TEXT | 13 << 8`); each is
  checked after the change, after Undo and after Redo. A dragged end dropped near another track's
  end snaps to it, so the drag ends away from other tracks.
  `reports` opens every report under Manage > Reports on the Timesaver example with a second
  layer added: Refresh, Save (`FILESELECT`), select the first row, and for Track Lengths a layer
  filter (`reportsfilter`). `reports_check` (`tools/check-reports-test.sh`) compares each saved
  report with `testfiles/reports-expected/`, leaving out line 4, the date. If a report's output
  changes on purpose, copy the new file there with that line removed (`sed 4d`).
  `movebelow` covers Move Objects Below and Above (`SelectBelow()`, `SelectAbove()`) with Undo
  and Redo: a drawn track moved below the others, and an older track moved above a drawn one,
  then Undo of both steps has to give back the layout as it was. These steps record the track
  list's order (`UndoRecordOrder()`, `cundo.c`), which Undo puts back and Redo reapplies; Undo
  takes a step's new tracks off the list's tail, and without the order the reordered list lost
  every track behind the first new one.
  `splitops` splits a Bezier and a Cornu, and draws a parallel of a Bezier, a Cornu and an
  easement, each undone after. Split refuses an easement (`Q_MODIFY_CAN_SPLIT`). The parallel
  Bezier's far end lands on another track's open end, and Parallel has to connect them: it takes
  the new track's ends from `MakeParallelBezier()`, which gave a control point as the far end.
  `trimmerge` splits a curve and joins the halves again (`MergeCurve()`), and places a turnout on a
  Bezier and on a Cornu, which splits each, takes out the piece under the turnout and trims the rest
  to its ends (`AddTurnout()`, `TrimBezier()`, `TrimCornu()`), each with Undo. The turnout comes
  from the Turnout Designer, as a test run loads no parameter file. Join can't merge a Bezier or a
  Cornu (it refuses them, or with a Cornu easement builds a Cornu), so `MergeBezier()` and
  `MergeCornu()` aren't reached.
  `easement` places a turnout on an easement three times: with its far end inside the easement,
  on the straight and on the curve, each with Undo. `TrimJoint()` splits the leftover easement
  where the turnout ends and deletes the covered piece, or all of it when the turnout covers it;
  the rest stays connected to the curve. The piece is disconnected before `DeleteTrack()`, which
  otherwise calls `UndoJoint()` on its neighbours and reshapes them as if the easement had never
  been there (\devml{4676}–\devml{4678}). Last, a hand-laid turnout with its points on the easement:
  `RemoveTrack()` trims the easement beyond the points, and `TrimJoint()` keeps that easement as
  the rest, with its end where the trim ends, for the turnout to connect to.
  `gapsmax` covers the Gaps report's Maximum gap choice (\devissue{85}): two pairs of
  facing open ends, 0.2 in and 0.6 in apart, give 0, 1 and 2 near-miss rows at Connection
  distance, 0.25 in and 1.0 in (`PARAMCHECK reportsgaps list count`), and reopening the report
  keeps the choice.
  `gapsturntable` covers a sectional turntable drawn as a turnout (\devissue{88}): 8
  positions on a circle, 2 with stall tracks; the saved Gaps report (`gapsturntable_check`,
  against `gapsturntable-expected/`) counts its 6 unused positions as turntable stalls, not open
  ends.
  `shorttracks` covers the Short Tracks report (\devissue{86}): four short straights give
  1, 2, 3 and 4 rows at a Maximum length of 0.5, 1, 2 and 4 in, reopening the report keeps the
  choice, and the report saved at 1 in, with one track flagged as on neither connected track's
  layer, is compared with `testfiles/shorttracks-expected/` (`RegressionParamCheck.shorttracks_check`,
  the same `tools/check-reports-test.sh` as the reports test). The script needs a `REDRAW` after
  the tracks: it resolves their connections, which the report reads.
  `trackclearance` covers the Track Clearance report (\devissue{87}): plain straights
  1.4 and 1.5 in apart are listed, while straights 2 in apart, a crossing, two tracks in line, a
  0.8 in overlap and a track 18 in above another are not; of two Peco #6 sidings, the one run out
  to 1.4 in is listed and the one at 2 in isn't, frog included. It checks the count at every
  Clearance choice and that the choice is remembered, and compares the report saved at 13 ft with
  `testfiles/trackclearance-expected/` (`RegressionParamCheck.trackclearance_check`): 4 rows in 3
  places, the siding's curve and straight being one. Then it deletes track 2 and presses Refresh
  (3 rows, "1 fixed"), undoes the delete (`UNDORESUME`/`UNDOSTEP`) and presses Refresh again
  (4 rows, the restored pair marked "new"), saving the report at each step.
  `mapredraw` deletes a track, then undoes and redoes the delete, and checks the map after each step
  (\devissue{101}). `MAPCHECK count <n>` checks that the map's last full repaint
  (`MapRedraw()`, `mapwindow.c`) drew `<n>` objects; it fails if the map is hidden. A command
  that changes objects repaints the map through `DoRedraw()`; `MainRedraw()` repaints only the main
  canvas, for selection and view changes. Objects drawn onto the map one at a time (new tracks,
  Move, Rotate) aren't counted.
  `loadleak` loads a polygon draw, a text draw, a draw of three segments, a structure with polygons
  and text, a turnout and a structure with no segments, then clears the layout as File > New does,
  four times over (\devissue{105}, \devissue{113}). `MEMCHECK mark` after the first two (which fill
  the caches) remembers how many bytes and how many blocks `MyMalloc()` has out
  (`MyMallocLiveBytes()` and `MyMallocLiveCount()`, `mymalloc.c`); `MEMCHECK same` after the last
  two fails if there are more of either. Blocks are counted because a block of 0 bytes adds no
  bytes: the structure with no segments leaked one that only the count shows. It counts only `MyMalloc()` memory, not `malloc()` or GLib.
  `scaleleak`, `carleak`, `groupleak` and `textleak` check the same way (\devissue{107}):
  changing the scale (the hot bar is rebuilt each time), loading two cars on the layout and clearing
  it, grouping two tracks again under the same title (which replaces the custom definition), and
  loading two text objects and clearing them. `outlineleak` presses Import in the car dialog
  again and again (\devissue{132}). `outlinekeep` draws a line while that dialog is open and
  compares the prototype it then saves with `outlinekeep-expected.xtp`: the outline has to be
  the imported one.
  `drawpolyleak`, `parpolyleak`, `movedrawleak`, `groupdrawleak` and `readsegsleak` check the other
  users of segment arrays (\devissue{132}): drawing polygons and boxes, dragging a parallel of a
  polyline, moving and rotating a polygon and a text, grouping them, and reading a draw with a line
  that doesn't parse (its `INPUT ERROR` is on purpose). `groupkeep` groups a structure without
  replacing it, which must not move the polygon of the structure on the layout.
  `rescaleleak`, `flipleak`, `splitleak` and `refreshleak` check Undo (\devissue{110}):
  each Rescales, Flips, Splits (Shift) or Updates (Refresh) a turnout or structure, then Undo,
  Redo and Undo, round after round. An Undo snapshot keeps its own copy of a compound's segments,
  title and paths, so the command frees the ones it replaces; before \devissue{110} they were kept for the
  snapshot and never freed. `splitbezleak` is `splitleak` with a Bezier in the turnout, whose two
  halves each get arcs of their own (\devissue{114}); `splitbezshort` splits next to the joint of
  two Bezier segments, where the short half is dropped. `undoshape` checks the shapes Undo and Redo give back, with a
  `REGRESSION` block after each step: a structure with polygons, text and a Bezier line, and a
  polygon draw, flipped and rescaled.
  `pierleak` loads a pier, moves and deletes it, with Undo, Redo and Undo after each, and clears the
  layout (\devissue{131}): the pier's name belongs to the compound, and nothing freed it. The
  compare after it checks that Undo gives the name back.
  `pierplace` places a pier from a set of three heights, choosing number 3 in the status bar's Pier
  Number list, with the same Undo steps and memory check, and compares its name and height. The set
  is a custom part, `testfiles/pierplace-seed.cus`, which the test copies into the work directory.
  `carbezleak`, `custdelleak` and `drawbezleak` check that segments are freed with all they own
  (\devissue{131}): `carbezleak` is `carleak` with a Bezier line in the cars' outline;
  `custdelleak` edits a pair of custom turnouts in the Turnout Designer three times and deletes a
  custom structure, with `MEMCHECK max` as the deleted definitions stay in their list;
  `drawbezleak` rescales and deletes draws of several segments with Bezier lines, with Undo, Redo
  and Undo after each. The first two have a seed file as `pierplace` has.
  `joincornu` extends tracks (Modify, right drag) with Cornu easements on, the only way into the
  Cornu branch of `JoinTracks()` (\devissue{131}). For four of the extends the Cornu solver really
  fails ("Create Cornu Failed"). Which ones fail depends on rounding, so the test checks what holds
  either way: Undo gives back the layout and memory doesn't grow.
  `textundoleak` and `noteundoleak` do the same for text (\devissue{122}): each changes the text
  of a text object (field 4 of the Describe dialog) or of a text, link, file or JSON note, then
  Undo, Redo and Undo, round after round. The snapshot keeps its own copy of the strings, so the
  edit frees the old ones; before \devissue{122} they went to `UndoDeferFree()`, which never freed
  them. `undotext` checks the text Undo and Redo give back, with a `REGRESSION` block after each
  step.
  `record` checks that playback reads what recording writes (\devissue{108}): one line of
  each kind of field, in exactly the format Macro > Record writes it (a whole number, a radio
  button, a toggle, a distance, a string, a colour, a combo list and a list, each with its row's
  text), played back into Preferences, Layers and Layer Groups and checked with `PARAMCHECK`. A
  list's row is written with its text as shown, numbers in the user's locale ("HO (1/87,1)" in
  German), and a list found by its text plays back only in a locale with the same decimal
  separator; so the test finds a row by a text with no number in it, and `regression-locale-de`
  runs it too. The
  recording side is unit-tested by `FormRecordTest` (`unittest/formrecordtest.c`), which checks the
  lines `FormGroupRecord()` writes. A recording made during playback can't test this end to end:
  the controls write their lines from their own callbacks, when the user clicks or types
  (`form/createcontrols.c`), and playback sets the values without them. If either format changes,
  change the other and this script with it.
  `paramsearch` searches Parameter Files > Find for "peco", then "atlas", then a word no file has,
  checking the number of files found each time, then clears the filter and closes the dialog. Each
  search frees the previous results (`DestroyCatalog()`, `partcatalog.c`), so in the sanitizer
  build it checks those frees. The counts are the system parameter files that fit HO, so adding or
  removing such a file changes them. Then it searches four more times with Fit Compatible on,
  with `MEMCHECK mark` after the second and `MEMCHECK same` after the fourth: each search used to
  leave its keywords (`SearchLibrary()`) and a copy of the tag of each file that didn't fit
  (`SearchFileListLoad()`) behind (\devissue{112}). The search and index code itself is
  unit-tested by `CatalogTest` (`unittest/catalogtest.c`), on three parameter files of its own.
  `switchmotor` moves a turnout without its switch motor: the motor stands for its turnout (Robert
  Heller, \devml{4675}), so its box has to follow, and Undo gives both back.
  `UpdateSwitchMotorBoxes()` works every motor's box out again from its turnout where
  `UpdateBlockEnds()` runs, and the compare checks a motor's box against its turnout's
  (`CompareSwitchMotor()`).
  `blockends` loads a block of two connected straights and one on a Bezier. A block's ends aren't
  in the file (`WriteBlock()`): `ResolveBlockTrack()` works them out once its tracks are read, as
  its tracks' outer ends. The regression compare checks a block's ends against its tracks, in any
  order (`CompareBlock()`, `Q_ENDPTS_FROM_TRACKS`), not against the expected block, which has none.
  `blockmove` moves a block's tracks without the block: its ends have to follow them, and Undo gives
  both back. A block's ends are always its tracks' ends, so Move, Rotate, Flip and Rescale leave
  them alone (`MoveTrack()` and the like), and `UpdateBlockEnds()` works them out again when an Undo
  step ends and after Undo and Redo.
- **Messages under `-T`** — nobody can answer a notice in a test run, so with `-T` every
  notice goes to the log as `NOTICE: <text>` and `NOTICE ANSWER: <button>` instead of opening,
  and each status-bar error as `ERROR: <text>` (`wNoticeSetAnswer()`, `misc.c`). The first button
  answers unless a script says `NOTICEANSWER second` or `third`. A message with an ID (`MSG_...` in
  `messages.in`) also logs `NOTICE ID: MSG_...` or `ERROR ID: MSG_...` on the line before. A test
  that expects a message passes on it with `PASS_REGULAR_EXPRESSION`, matching the ID rather than
  the wording, plus any number or file name it needs from the text.
- **Languages** — the regression test commands set `LC_MESSAGES=C` (and clear `LC_ALL` and
  `LANGUAGE`), so messages are in English whatever the developer's language: a few tests match
  texts that have no ID, such as `strerror()`'s. Only the messages: numbers keep the locale, so with
  `LANG=de_DE.UTF-8` a decimal comma shows where data is written or read without `SetCLocale()`.
  Run new tests once that way. Don't match translated text in a new test: match a message ID, a
  list index (`PARAMCHECK <dialog> <list> <n>` with no text checks the selected row), or a number.
  The `regression-locale-de` CI job runs the `regression-ci` tests with that locale, and gates like
  the other regression jobs (\devml{4641}). Before them it builds the `messages` target, the `.pot`
  of every translatable string that a translator merges a `.po` file against, and merges German
  against it, so a change that breaks extracting the strings fails CI (\devissue{119}).
  The commands also set `NO_AT_BRIDGE=1`: a test run has no session bus, and GTK's accessibility
  bridge would log "AT-SPI: Error retrieving accessibility bus address" every time it starts.
- **What the user is told when something goes wrong (`RegressionNotice.*`)** — `badline` loads a
  layout with a bad number and an unknown line, and `badline_check` checks which tracks survived;
  `newer` opens a file from a newer version, which must not become the current layout (the
  round-trip harness logs `current layout "..."` after loading); `nonewfile` (Linux) saves to a
  link to `/proc/version`: the save writes its temporary file next to the file the link points
  to, `/proc` takes none, not even from root (the package jobs run the tests as root, and root
  can create files in `/dev`), and it needs `MSG_SAVE_TEMP_FAIL`. A full disk is
  `RegressionSave.objects`' `SaveTestFault()`; `frozen` checks that Properties doesn't open on a
  frozen layer unless Shift is held; `noworkdir` (not Windows) starts with a work directory that
  can't be created and needs exit code 1, checked by the shell, as a pass regex ignores the exit
  code; `noicons` (not Windows) points `<APP NAME>LIB` at an empty directory and needs exit code 1
  and `MSG_ICON_FILE_MISSING`, not the toolbar's assertion; `nodatadir` (Windows, without gettext)
  runs the program from the build tree, which has no data directory, and needs exit code 1 and the
  message on stderr. `RegressionRoundTrip.badmanifest` opens an archive whose
  manifest can't be read, `RegressionParamCheck.longname` enters a name longer than its field, and
  `longsignal` one exactly a character too long.
- **Undo (`RegressionParamCheck.undo`)** — playback suspends undo, so no demo tests it. A script turns
  it on with `UNDORESUME`, then steps with `UNDOSTEP` and `REDOSTEP`. Undo saves an object's data as
  raw bytes, pointers included, so an Update function must not free a string that `UndoModify()` has
  just saved, unless the type's snapshot keeps its own copy (turnouts, structures and polygon
  points: see "Who owns a track's arrays under Undo" in \ref architecture). `manage` does the same through Manage > Layout Control Elements, for each element type.
- **Hover hints (`RegressionHints.main`)** — every menu item and button of the main window, and of
  Car Inventory, needs a hint in `app/help/tooltiptext.json` (\devissue{80}). With
  `-d missinghints=1` the program prints `Missing Help String: <name>` for each control created
  without one, `(no name)` and its label for a menu item that has no help name at all; the test
  fails on that line. A new control needs a hint, or this test fails. Not on Windows, where the
  output doesn't reach ctest. The other way round, `-d unusedhints=1` prints
  `Unused Help String: <name>` at Quit (or at the end of a `-T` run) for each hint nothing looked
  up. Dialogs and menus are created when first opened, so only a run that opened them all gives a
  meaningful list; a hint it lists may still belong to a control that is created only sometimes.
- **Parameter files (`RegressionParams.*`)** — every `.xtp` installed with the program has to load.
  A new user starts with only a few of them, so nothing else reads the rest. `setup` writes a
  preferences file that lists them all (`unittest/ParamFilesIni.cmake`); it fails on a file without a
  `CONTENTS` line or with a title another file has, since the list is keyed by title. `load` starts
  the program, which loads them, and fails on any notice or error (Linux and macOS). `check` fails
  unless every file is still in the list the program saved. They're `regression-ci`, so the
  sanitizer job parses every file too.
- **Print and export (`RegressionExport.*`)** — `-Texport:<layout>` prints a small layout to PDF
  without the dialog (`wPrintSetExportFile()`), exports SVG, DXF and PNG and imports the DXF file back,
  all through the normal code (`LayoutExportTest()`, `fileio.c`). `tools/check-export-test.sh` then
  checks the files, including that printed text is at its point size and that an SVG arc over
  180 degrees is drawn the long way round. It needs `poppler-utils`
  (`pdfinfo`, `pdftohtml`), so the tests are only added if those are found. They're labelled
  `regression` but not `regression-ci`: `regression-gtk3-standalone` and the coverage job install
  `poppler-utils` and run them, so the package jobs don't have to. A bitmap export to
  `export.bmp` has to fail with one `MSG_BITMAP_BAD_EXTENSION` notice and write no file. A second
  PNG, `export-grid.png`, is exported with the snap grid shown (`SetSnapGridForTest()`); the check
  compares it with `export.png` (`tools/png-diff-fraction.py`, standard library only) and fails if
  the grid changes 10% of the pixels or more, as each grid dot used to fill a rectangle to the far
  side of the bitmap (\devissue{82}).
- **DXF import (`RegressionDxfImport.*`)** — `-Tdxfimport:<file.dxf>` imports a DXF file into the
  empty layout as File > Import > DXF with Import XTI does (`LayoutDxfImportTest()`, `dxfimport.c`),
  and logs how many objects it added; the test matches the count. `tools/check-dxfimport-test.sh`
  then counts the segments in the XTI file the import wrote: lines, arcs, polygons, their vertices
  and the segments with a colour. `unpadded` writes its group codes without leading spaces, has no
  LAYER table and a polyline of 25 vertices. `long` is CRLF, as AutoCAD writes it, with a line in
  CLASSES longer than the reader's old 50-character buffer, which put every pair after it out of
  step so the LAYER table was missed, a layer name over 20 characters, a closed polyline and an
  MTEXT. A circle and a closed polyline have to be outlines, and objects without a colour of their
  own take their layer's (\devissue{127}).
- **Undo and Redo after each demo (`RegressionUndo.*`)** — `-Tundo:<demo>` runs a demo as usual,
  writing the layout to `undo-before-<slot>.expected` each time an Undo step opens
  (`UndoSetStartHook()`). When the demo ends, `UndoCheckRun()` (`macro.c`) undoes every step Undo
  still holds, at most 10, and compares the layout with the file of that step; then it redoes them,
  comparing with the layout from before each Undo. Redo renumbers the tracks (`RenumberTracks()`),
  so layouts are written and compared with the live tracks numbered 1, 2, 3… in list order
  (`TrackNumbersCompact()`). Level `full`, except `RegressionUndo.dmtotrim.xtr`, which is also
  `regression-ci` so the sanitizer job runs it: Undo of Split Turnout gave the turnout back paths
  that `SetPaths()` had freed (`compound.c`), and a normal build only failed now and then. Since
  \devissue{110} a turnout's or structure's snapshot has its own copy of the paths (see
  "Who owns a track's arrays under Undo" in \ref architecture), and since \devissue{122} so do
  text draws and notes.
- **Checkpoints (`RegressionCheckpoint.*`)** — `-Tcheckpoint:<layout>` checks the checkpoint, the
  only copy of unsaved work after a crash (`LayoutCheckpointTest()`, `fileio.c`). It's written once
  the Preferences' checkpoint interval of changes has been made and not before, matches the layout,
  and keeps the previous one as `<layout>01.bkp`. `LoadCheckpoint()` restores it under the old name
  (Resume) or none (Resume with New Name). A failed save, or Cancel in the Save or Open dialog, has
  to leave it in place, and a save that works removes it. That includes a `.xtce` save whose layout
  file is written but whose archive can't be moved into place (`CreateArchive()`): it has to report
  failure and leave the layout counted as changed. `wFilSelSetPlayback("")` makes the next
  file dialog act as if Cancel was pressed. `objects` (`roundtrip-objects.xtc`) is `regression-ci`,
  `timesavr` only `regression`.
- **Saving (`RegressionSave.objects`)** — `-Tsave:<layout>` checks that a save replaces the layout
  file in one step (`LayoutSaveTest()`, `fileio.c`, \devissue{125}), for a `.xtc` file and a
  `.xtce` archive alike. Each save keeps the version before it as `<file>.bak`, and the first save
  of a new file leaves none. A save that fails has to report it and leave the file and its backup
  as they were, with no temporary file next to it or in the working directory. The test makes the
  failures itself through `SaveTestFault()`, so it runs on every platform: `SAVE_FAULT_WRITE` fills
  the disk halfway through the `.xtc` file (`DoSaveTracks()`), `SAVE_FAULT_MOVE` stops a `.xtce`
  archive from being moved into place (`CreateArchive()`). Outside the test `SaveTestFault()` is
  always FALSE. Not on Windows, it also checks that a save keeps the file's permissions, that
  saving to a symbolic link replaces the file it points to, not the link, and (not as root, whom
  permissions don't stop) that a save in a folder that takes no new file fails before the file is
  touched. `regression-critical`. The file replacing itself (`savefile.c`) is unit-tested by
  `SaveFileTest`, whose Windows cases are the only test of `ReplaceFile()` and `MoveFileEx()`: a
  read-only file, a file another program holds open, a name in the system code page.
- **Revert (`RegressionRevert.objects`)** — `-Trevert:<layout>` checks that File > Revert
  (`DoRevert()`, `fileio.c`, \devissue{130}) loads the layout file as it is on disk. With no
  unsaved changes and the file as XTrkCAD saved it, it reloads at once; with unsaved changes it
  asks first, and Cancel keeps them. If another program changed the file since the last load or
  save (\devml{4813}), it warns (`MSG_REVERT_FILE_CHANGED`) with or without unsaved changes, and
  Cancel keeps the layout. XTrkCAD keeps the file's size and a hash of its contents after each
  load and save to tell (`LayoutFileChangedOnDisk()`); the test checks that too. A file that is
  gone (`MSG_REVERT_FILE_GONE`) and a layout never saved load nothing. The test tells the
  versions of the file apart by their layout titles, and stands for unsaved changes with a
  title set in memory. `regression-critical`.
- **Clipboard (`RegressionClipboard.*`)** — `-Tclipboard:<layout>` selects every object but the
  cars, which the clipboard leaves out (`ExportTracks()`), and checks Copy and Paste, Cut with Undo
  and Redo, and Clone (`LayoutClipboardTest()`, `fileio.c`). Each Undo has to give back the layout
  as saved before. A clone has to sit at one offset from the original, connected among itself as
  the original is and to none of it. Blocks and switch motors are left out of the offset check:
  they have no position of their own. Same two layouts and labels as the checkpoint test.
- **Export and Import (`RegressionXti.*`)** — `-Txti:<layout>` exports every object but the cars to
  `.xti` through File > Export and imports it three ways (`LayoutXtiTest()`, `fileio.c`). Into an
  empty layout, exporting the result again has to give the same file: an export holds positions
  relative to the selection. Into the layout itself, the copies connect among themselves as the
  originals do and to none of them, and Undo gives back the saved layout. As a module, they go on
  one new layer, "Module - <file>", marked as a module. The export's file name is longer than a
  layer name can hold, so the layer name is cut: it used to be written past its buffer
  (\devissue{127}). Same two layouts and labels as above.
- **Background image in an archive (`RegressionBackground.objects`)** — `-Tbackground:<layout>`
  loads the layout and takes an image as its background, as the Layout dialog does
  (`LoadImageFile()`), saves a `.xtce`, clears the background and loads the archive again
  (`LayoutBackgroundTest()`, `fileio.c`). The layout has to come back with a background named as
  the image and holding the same bytes: the archive carries the image (`CopyDependency()`) and names
  it in the manifest, but the layout file doesn't. The test writes the image itself, a 4 x 4 PNG in
  its working directory, so no file it reads is named on the command line (CodeQL path-injection).
  Level `ci`.
- **Background image, non-ASCII names (`RegressionBackground.utf8`)** — `-Tbackgroundutf8:<layout>`
  does the same with an archive named Müller-Straße and an image named Łódź, the second outside
  cp1252 (`LayoutBackgroundUTF8Test()`). libzip takes file names as UTF-8 on every platform, so on
  Windows the names, held in the system code page, are converted where they go into the archive and
  its manifest (`archive.c`, `manifest.c`). The test also checks that the archive holds the image
  under its UTF-8 name and that every name stored in it is UTF-8 (`ArchiveHasUTF8Entry()`). Level
  `ci`, so Windows runs it on `main`.
- **Rotate, Flip, Rescale and Move (`RegressionOps.*`)** — `-Tops:<layout>` runs each operation on
  every object but the cars, then the one that undoes it: Rotate 90 and back, Flip twice, Rescale
  to 50 % and back, Move and back (`LayoutOpsTest()`, `fileio.c`). The operations are called as the
  commands do them, without the mouse (`SelectedTracksRotate()`, `SelectedTracksFlip()`,
  `SelectedTracksMove()` in `cselect.c`, `RescaleSelectedByRatio()` in `scale.c`). Each pair has to
  give back the layout, compared within the regression tolerances (`RegressionSnapshotCompare()`,
  `macro.c`), except Rescale: it turns about the centre of the selection's box, and a sensor's,
  signal's or control's box doesn't scale. Rescale has to keep that centre to within 1. Undo of the
  eight steps gives back each layout before them, Redo each one after. The test first makes the
  room bigger and moves the layout 10 in from its edges, as Rescale pushes a layout that grows past
  an edge back onto the room. Same two layouts and labels as above.
- **`regression-windows` and `regression-macos` CI jobs** — run the `regression-ci` tests on those
  platforms. Both gate like the Linux jobs. `regression-windows` runs in both MSYS2 environments
  the packages are built in, UCRT64 and MINGW64 (without SVG export, \devissue{121}), which link
  different C runtimes, and runs the unit tests too (only `c-tests-windows` runs them otherwise, in
  MINGW64). In UCRT64 it first runs the Windows section's `pacman` line from the \ref building "Building" page as written, so a package renamed in MSYS2 shows
  up there. macOS runners can be scarce, so a `regression-macos`
  job that never starts may need a rerun. Locally, pass
  `-DXTRKCAD_REGRESSION_TESTING=ON`, as the option only defaults on for Linux. Windows has no `RegressionSuite`: it didn't finish within its 900 s, and
  a timeout doesn't show which demo was running, so the per-demo tests are in `regression-ci` there.
  Windows ignores `$HOME` for the work directory, so each test writes `xtrkcad0.ini` into the scratch
  install to get its own, and a failure prints `xtrkcad.regress` and the end of `xtclog.txt` from it.
  The log goes to a file there, so `RegressionCompare.*` only checks the exit code.
- **Visual pre/post diffing (`-d visualdiff=1`)** — the regression suite's `REGRESSION START`/`END`
  blocks compare track coordinates as text, which can miss a change that's obvious in a picture
  (\sfbug{667}, \devissue{26}: a fixture regen silently dropped a join's connector tracks, and the numeric diff
  alone didn't make that visible). `-d visualdiff=1 -T<demo>.xtr` renders a PNG at every
  `REGRESSION` block and once more at end-of-playback (`$HOME/.<binary-name>/visualdiff/`), using
  the layout's own track bounding box rather than the live window's viewport (which isn't reliable
  off-screen). `tools/regression-visual-diff.sh <before-ref> <after-ref> <demo.xtr>` builds two
  refs, runs both, and diffs the resulting images with ImageMagick — useful for join/curve/geometry
  changes specifically. The end-of-playback screenshots also feed the \ref regression-tests
  "Regression Test Demos" page, generated by `tools/generate-regression-docs.sh`.

# Running with debug logging (`-d`) {#running-with-debug-logging}

`ctest` verifies unit-testable logic; it can't confirm an interactive-only fix (a dialog, a draw
path, a mouse-driven command) actually behaves correctly. For that, run the real app with its
built-in per-module debug logging: `-d <category>=<level>` (repeat the flag once per category;
`-d <category>` alone defaults to level 1), optionally with `-l <file>` to redirect output to a
file instead of stdout. A log file also gets GLib's and GTK's warnings and errors, so it shows what
GTK reported before a failure. There's no `-d help`/discovery flag — see the \ref log "Log Commands"
page for the full catalog of category names and which file registers each one. That page is
generated from `@logcmd` doc comments next to each category's registration in the source (the
same `\xrefitem`-based mechanism Doxygen uses for its own Todo/Bug/Deprecated lists), so it stays
in sync with the code; if a category you need isn't listed there, its registration is missing the
annotation, not necessarily missing outright — grep `app/bin/` for `LogFindIndex("<category>")`
to confirm either way.

**Adding a new category**, e.g. `foo` in `cfoo.c`:

```
/** @logcmd @showrefby `foo=n` `cfoo.c` — what this actually logs, if not obvious from the name */
static int log_foo = 0;
```

Keep the `category=n` syntax and the filename each in their own backtick-span — that's what keeps
the generated \ref log "Log Commands" list readable as a table-like scan instead of a run-on
sentence; the free-text description after the em dash is optional and can be left off entirely for
a self-explanatory category.

then, in whichever function already runs once at startup for that module (an `Init*()` the app
calls on launch — see `InitTrkStraight()` in `tstraigh.c` for the simplest example), register it:

```c
log_foo = LogFindIndex( "foo" );
```

If the module has no such single init point (a plain utility file with several independent entry
points, not an object with a lifecycle), use a one-time lazy-init guard at the top of the entry
point instead — see `log_zipInitted` in `archive.c`. Either way, wrap the actual debug output in
`LOG( log_foo, <level>, ( "format...\n", args... ) )`; the macro is a no-op until someone passes
`-d foo=<level>` on the command line. The `@logcmd` comment is what makes the category show up on
the \ref log "Log Commands" page — the `LogFindIndex()` call is what makes `-d foo=N` actually do
anything; a category needs both; either one alone would recreate one of the four dead/undocumented
categories fixed in the same session that finished this catalog.

**A plain `cmake --build` isn't enough to run the result interactively.** At startup the binary
locates its resource directory — `xtrkcad.xtq`, `xtrkcad.tip`, the `icons16/24/32.gresource`
files, param files, locale `.mo` files — via `wGetAppLibDir()`
(`app/wlib/gtk3lib/unix/ixpaths.c`), which checks the `XTRKCADGTKLIB` env var first, then
`<binary-dir>/../share/xtrkcad-gtk` relative to the running executable, then falls back to
`/usr/share`/`/usr/local/share`. None of that layout exists in a raw out-of-source build
directory — those files are placed only by CMake's `install()` rules, not by `cmake --build` — so
running `build/app/bin/xtrkcad` directly fails to find them. Do a real (scratch)
install first:

```sh
cmake --build build
cmake --install build --prefix build/install
build/install/bin/xtrkcad -d join=3
```

With `--prefix` placed one level above `bin/` like this, the `../share/xtrkcad-gtk` relative
lookup finds everything automatically. If the scratch prefix lives somewhere else instead (e.g.
`/tmp`), point `XTRKCADGTKLIB` at the installed `share/xtrkcad-gtk` directory explicitly:

```sh
cmake --install build --prefix /tmp/xtrkcad-scratch
XTRKCADGTKLIB=/tmp/xtrkcad-scratch/share/xtrkcad-gtk /tmp/xtrkcad-scratch/bin/xtrkcad -d join=3
```

# Compile-time debugging switches {#compile-time-debugging-switches}

A few checks are compiled in only when you edit the source to turn them on. Nothing in the
build defines them, and CI never builds them, so expect to fix the code around one before it
compiles. Anything worth having in every build belongs in a `-d` category instead (above); the
code that used switches nobody defined was removed in \devissue{123}, and CI's
`preprocessor-switches-check` (`tools/check-preprocessor-switches.py`) fails on a new one. A
switch you turn on by editing the source keeps a commented-out `#define` there, as `DTO_DEBUG`
does; one you pass as `-D` yourself, like `LOG_CHECK_COVERAGE`, is listed in the script's
`SWITCHES`.

| Switch | Where | What it does |
|---|---|---|
| `CHECK_EXTRA_DATA` | `track.c` | **On** (defined at the top of the file). `GetTrkExtraData()` checks that a track's extra data belongs to its type, so a mismatch stops the program at once instead of corrupting memory. Leave it on. |
| `LOG_CHECK_COVERAGE` | `misc.h` | Define it to log every `CHECK()` and `CHECKMSG()` that runs, with its file and line, to see which checks a test reaches. |
| `MEMWATCH` | `partcatalog.c` | Define it to build `RunMemoryTest()`, which loads, searches and frees the parts catalog of a directory under the external memwatch library (`mwInit()`, not part of the build). Nothing calls it; the sanitizer build (above) checks every test for leaks without it. |
| `DTO_DEBUG` | `turnout.c` | Set it to a turnout type (`DTO_NORMAL`, `DTO_CURVED`, `DTO_XING`, `DTO_LCROSS`, ...) and the Turnout Designer draws its control points for that type. The commented-out `#define` is at the top of the file. |
| `WLIB_FONT_DEBUG` | `wlib/gtk3lib/font.c` | 0 in the source; 2 prints each font chosen and its size on stderr, 3 also each text layout it creates. |
