\page architecture Architecture and Conventions

How the source is laid out, where to start reading, and the conventions the code follows: casts,
error and notification handling, `GetArgs()`, `wlib`, text files, pretty printing, `DynString` and
the CMake files. It ends with the code-quality notes: the static-analysis workflow, bug patterns
found in this codebase, and conventions that look wrong but are safe. Read it before your first
change, and the code-quality notes before a large one. The pages below it cover single topics.

\tableofcontents

# Source layout {#source-layout}

In this document **$SRCDIR** is the root of your source tree, and **$BINDIR** the root of your build tree.

XTrkCAD is a C application built from several libraries that link into one executable:

- **`app/bin/`** — the core application (over 100,000 lines of C). Nearly all application logic lives
  here: track objects (`track.c`/`track.h`), drawing and geometry (`draw.c`, `drawgeom.c`),
  commands (the `c*.c` files — `ccurve.c`, `cturnout.c`, `cselect.c`, `cgroup.c`, and others),
  file I/O (`fileio.c`, `paramfile.c` — the native `.xtc`/`.xtce` format), DXF import/export,
  undo/redo (`cundo.c`), scale definitions (`scale.c`), and car/consist management (`cars/`).
- **`app/wlib/`** — the UI abstraction layer. Application code calls `wlib`'s platform-neutral
  API and never the underlying toolkit directly. The backend is `gtk3lib/` (GTK+ 3).
- **`app/cornu/`** — Spiro/Cornu easement-curve calculations.
- **`app/dynstring/`** — a safe, growable C string type used throughout the codebase.
- **`app/cJSON/`** — the JSON library: upstream [cJSON](https://github.com/DaveGamble/cJSON)
  1.7.19, reformatted with `app/lib/astylerc` and otherwise unchanged. It reads and writes JSON
  Notes, the reports and the archive manifest (`manifest.json`), and the help build (`genhelp`)
  uses it. To upgrade it, copy the new `cJSON.c` and `cJSON.h` over these,
  run astyle on them, check `LICENSE`, and run `CJSONTest` and the JSON Note and report tests.
- **`app/lib/`** — runtime resources: parameter files, example layouts, demo scripts.

# Where to start reading {#where-to-start-reading}

`track.c`/`track.h` (the base track type) and `draw.c` (the drawing and geometry core) are the
two files most of the rest of the application builds on. \ref modules-and-tiers "Modules and
Dependencies" maps every module and suggests a reading order. Coding conventions and error-handling
patterns follow below; building on each platform is covered on the \ref building "Building"
page, and testing on the \ref testing "Testing" page — or use the search box or the file/class browser
in the sidebar to jump straight to a specific symbol instead of reading top to bottom.

# Source naming convention {#source-naming-convention}

Source files loosely follow a naming convention, not strictly applied everywhere:

- **`c<object>.c`** — the code and data structures for creating, manipulating, and deleting an
  object (similar to a class file). Example: `ccurve.c`.
- **`d<object>.c`** — the dialog(s) for creating, changing, and deleting the object, where one
  exists.
- **`t<object>.c`** — drawing the object. Example: `tcurve.c` (curved track has no dialog, so
  there's no corresponding `d`-file).

# Casts {#casts}

Casts are generally avoided; there's no need to cast to or from `void *` directly. A couple of
macro pairs exist for the cases that do need one:

- **`I2VP(val)`** / **`VP2L(val)`** (`common.h`) — round-trip an integral value through a `void *`
  callback context and back. Used when a callback needs to carry a small integer instead of a
  real pointer: `I2VP()` when creating the control, `VP2L()` when reading the value back out in
  the callback.

  A common use is retrieving a list index or a button index.
  When the `wlib` object is created, `I2VP(index)` turns the index into the `void *` context the
  callback is given. When the object is selected or clicked, its callback uses `VP2L(context)` to
  get the integer back.

- Downcasting a wide numeric type to a narrower one (including float-to-integer) is one of the few
other places a cast is legitimate — the narrowing should be deliberate and visible at the call
site, not implicit.

- Object abstraction for track objects. Each object's type-specific data hangs off the common
  `track_t` and is read with a cast macro that names the type:
```c
	extraDataStraight_t * xx = GET_EXTRA_DATA( trk, T_STRAIGHT, extraDataStraight_t );
```
  \ref track-objects "Track Objects and Their Polymorphism" explains this and the rest of the
  object model.

- `CAST_AWAY_CONST`: in a few places a const string is assigned to a non-const one. `CAST_AWAY_CONST`,
  which is just `(char*)`, marks each place as one that needs cleaning up.

# Error and notification handling {#error-notification-handling}

Five categories, each with a different mechanism:

- **User input errors and notifications** — invalid object selection or trying to perform invalid operations.
  `ErrorMessage()` writes to the info bar with an optional beep (recoverable by moving the mouse or picking a different object);
  `NoticeMessage()` displays a dialog requiring a button press, used when a choice
  is needed (e.g. confirming a delete).
  Both functions return the user to a valid state.

  `"Ptr == NULL"` is not a useful user-facing error message — explain the problem and the fix in the user's terms.

  Usually, the first parameter to `ErrorMessage()` or `NoticeMessage()` is a define prefixed by **MSG**.  These defines are created when the file `$SRCDIR/app/help/messages.in` is processed which creates `$BLDDIR/app/help/messages.h`.  This is used to provide support for `Help|Recent Messages` which describes messages in greater detail and how to resolve them.
The file $SRCDIR/app/help/messages.in contains the following for each message:

```c


# file.c
MESSAGE MSG_message_name
A user centric title of the issue
ALT
Title with printf formatting strings replaced (optional)
HELP
Detailed description of the issue and its resolution
END

```
  This is processed to create
  - $BINDIR/app/help/messages.h  // defines for MSG_ERROR etc
  - $BINDIR/app/help/messages.but // Help file inputs for all messages 
  - $BINDIR/app/doc/html/MSG_*.html // Contents for ‘Help|Recent Messages’

  The short text for `Help|Recent Messages` is the `ALT` line, or else, for a title of more than
  one line, its first line plus "...". It is stored in the same string as the message, so for a
  message with `HELP` it must have no printf conversion: give such a message an `ALT` line with
  the conversions left out ("File version is greater than supported..."). `genmessages` stops
  the build otherwise (\devissue{126}): a format check would count the conversions twice, and
  the list would show them raw. A change to a title or `ALT` changes the message's msgid, so
  update its entries in `app/i18n/*.po` too, or they show in English.

  As errors or notices are encountered they are added to the ‘Help|Recent Messages’ list which can direct the user to additional help.  If your error does not fit this model (user-centric description and resolution) then you should consider alternatives: InfoMessage(), Logic Error or LOG().
  
- **Dialog Parameter Errors** — dialog items frequently have constraints on acceptable values.
  Numeric items must be well formed and may be restricted to positive numbers, or string values cannot be empty.

  The winData parameter in the paramData_t struct can specify a constraint by passing a paramIntegerRange_t or paramFloatRange_t.

  These constraints are validated when the parameter values are changed.  If validation fails, the failing item is highlighted and the dialog's OK button is disabled.

- **File input errors** — corrupt or unrecognized-feature files. `InputError()` (declared in
  `app/bin/getargs.c`) offers the option of aborting the rest of the file load. Layout files carry
  a version number specifically so that a non-backwards-compatible format change is caught
  cleanly rather than silently misparsed.

-  **Logic errors** — null pointer checks, index range checks, "can't happen" conditions.
  `CHECKMSG(cond, msg)` calls `AbortProg()` if `cond` is false, which prompts to save the current
  layout before aborting (and skips straight to abort without asking again if a second logic
  error fires during that save — see `AbortProg()` in `misc.c`). These indicate a bug in the code,
  not something the user did wrong; the message doesn't need to be translated.

- **System/environmental errors** — out-of-memory and similar. Exit as soon as possible rather
  than trying to continue in a state that can't be trusted.

# <tt>%GetArgs()</tt> extensibility {#getargs-extensibility}

Most track-segment and endpoint records are read with `GetArgs()` (`app/bin/getargs.c`), using a
format-code string similar to `scanf()`. Two format codes make the on-disk format
forward/backward-compatible without a version bump for every small addition:

- **`Y`/`Z`/`X`** — read nothing from the input; the corresponding argument is just set to a
  default value. Used to fill in a field that an *older* file format doesn't carry.
- **`c`** — instead of consuming a value, stores a pointer to whatever text is left unparsed on
  the line into the corresponding `char **` argument (or `NULL` if nothing remains). A caller can
  then check that pointer and, if non-`NULL`, run a second `GetArgs()` over it to read fields a
  *newer* file format added. An old build simply never looks at the leftover text and ignores the
  addition; a new build reading an old file gets `NULL` and skips the optional second read.

`GetEndPtArg()` in `app/bin/trkendpt.c` is a good current example — it always reads a
`"pfc"` (position, angle, then "whatever's left") for every endpoint, then only reads the next
chunk (`"lpc"`, elevation-related fields) if the caller indicates the file may have the newer
"improved ends" data:

```c
if ( !GetArgs( cp, "pfc", &e->pos, &e->angle, &cp) ) { /* ... */ }
if (bImprovedEnds) {
    if (!GetArgs( cp, "lpc", &option, &e->elev.doff, &cp )) { /* ... */ }
    /* ... */
}
```

# `wlib` interaction {#wlib-interaction}

`wlib` (`app/wlib/`) packages the interface between the core application and the underlying
windowing toolkit. All application code goes through `wlib`'s platform-neutral API — never GTK
directly. The only backend is `app/wlib/gtk3lib/` (GTK+ 3), on Linux, macOS and Windows alike;
the old Win32 backend (`app/wlib/mswlib/`) has been removed.

`wlib` calls create and interact with window objects — `wButton`, `wEntry`, `wDraw`, and others,
collectively `wControl` (`app/wlib/include/wlib.h`). Most of these notify application code of
events (a button press, text entry) via a callback function pointer supplied when the object is
created, along with a `void *` context value — see the cast macros above for the common pattern
of packing a small integer into that context instead of a real pointer.

# Text files {#text-files}
All text files (Params, Demos, Layout,...) use the UTF-8 character set and Unix-style line terminators (Single New Line, no Carriage Return).


# Pretty printing {#pretty-printing}
Code is formatted (pretty-printed) using the astyle tool with the config file astylerc or AStyle.cfg found in $SRCDIR/app/lib.

It is important to be able to separate pretty-print changes and functional changes since pretty-print changes will have no effect on functionality.
It is recommended that code files in $SRCDIR/app/bin (*.c *.h) be pretty-printed prior to making functional  changes. This should affect no files if developers are consistent in pretty-printing their changes.  If there are pretty-print changes, they should be checked in before any other code changes. This allows us to separate pretty-print changes from functional changes.

Before checking in functional changes, pretty-print the code files; this should only affect your changes.

# DynString {#dynstring}

`DynString` (`app/dynstring/dynstring.h`) is a growable C string. The functions:

| Function | What it does |
|:---|:---|
| `size_t DynStringSize(const DynString *s)` | Get the current length of the string. |
| `DynString *DynStringMalloc(DynString *s, size_t size)` | Allocate memory for a string of the desired length. |
| `void DynStringRealloc(DynString *s)` | Compact the memory to a buffer just large enough for the current content. |
| `void DynStringClear(DynString *s)` | Delete the content and shrink the buffer to the minimum size. |
| `void DynStringReset(DynString *s)` | Clear the content without changing the memory allocation. |
| `void DynStringResize(DynString *s, size_t size)` | Resize the string to hold at least `size` bytes. |
| `void DynStringFree(DynString *s)` | Free the string's memory. |
| `DynString *DynStringDupStr(DynString *s2, const DynString *s)` | Make `s2` a newly allocated copy of `s`. |
| `void DynStringCpyStr(DynString *dest, const DynString *src)` | Copy the source string into the destination string. |
| `char *DynStringToCStr(DynString *s)` | Return the content as a `\0`-terminated C string. |
| `void DynStringNCatCStr(DynString *s, size_t len, const char *str)` | Append `len` bytes of a C string. |
| `void DynStringCatCStr(DynString *s, const char *str)` | Append a `\0`-terminated C string. |
| `void DynStringCatStr(DynString *s, const DynString *s2)` | Append another dynamic string. |
| `void DynStringCatCStrs(DynString *s, ...)` | Append several C strings. |
| `void DynStringCatStrs(DynString *s1, ...)` | Append several dynamic strings. |
| `void DynStringPrintf(DynString *s, const char *fmt, ...)` | Replace the content with a `printf()`-formatted string. |

## Example from layout.c, with notes
```c
/**
 * @brief Set the Layout background full path.
 * @param fileName The Layout background full path string.
*/
void SetLayoutBackGroundFullPath(const char *fileName)
{
	if (fileName && fileName[0]) {
// Make sure there is a string of length > 0 before clearing it
		if (DynStringSize(&thisLayout.backgroundFileName)) {
if (strcmp(DynStringToCStr(&thisLayout.backgroundFileName),fileName) == 0) {
				return;
			}
			DynStringClear(&thisLayout.backgroundFileName);
		}
		// Allocate memory for the string and add it to the cleared DynString
		DynStringMalloc(&thisLayout.backgroundFileName, strlen(fileName) + 1);
		DynStringCatCStr(&thisLayout.backgroundFileName, fileName);
	} else {
		// If there is not a filename, set it to an empty string
		DynStringClear(&thisLayout.backgroundFileName);
		DynStringMalloc(&thisLayout.backgroundFileName, 1);
		DynStringCatCStr(&thisLayout.backgroundFileName, "");
	}
}

```

# Changing the CMake files {#cmake-conventions}

The build files follow a few rules, so a value is changed in one place:

- **Set a value once.** A list, flag set, path or name goes into one variable or included
  `.cmake` file and is used from there. Examples: the warning lists in `PlatformSettings.cmake`
  (see \ref advanced "CI and Packaging", "The warning-count ratchet"), `XTRKCAD_SANITIZE_FLAGS` in
  the top-level `CMakeLists.txt`, the regression case lists in `app/bin/RegressionTests.cmake`.
- **Install paths** come from `GNUInstallDirs` (`CMAKE_INSTALL_DATADIR`,
  `CMAKE_INSTALL_LOCALEDIR`), and the `XTRKCAD_SHARE_INSTALL_DIR` and
  `XTRKCAD_LOCALE_INSTALL_DIR` built on them, never a literal `share/...`.
- **Platform and compiler differences in a target** (sources, libraries, compile or link
  options, definitions) use generator expressions, not `if()` blocks. `PlatformSettings.cmake`
  sets the conditions once: `XTRKCAD_IF_WINDOWS` (CMake's `WIN32`: MinGW and MSVC),
  `XTRKCAD_IF_UNIX` (everything else, macOS too), `XTRKCAD_IF_MACOS` and `XTRKCAD_IF_MSVC`:

  ```cmake
  target_link_libraries(cnvdsgn PRIVATE "$<${XTRKCAD_IF_UNIX}:m>")
  target_sources(xtrkcad-wlib PRIVATE
      "$<${XTRKCAD_IF_WINDOWS}:${CMAKE_CURRENT_SOURCE_DIR}/win32/getline.c>")
  ```

  Give a source file in a generator expression its full path: CMake doesn't make it absolute, and
  resolves it against the directory that defined the target, not the one that adds it. `if()`
  stays where a generator expression can't go: `find_package()`, `option()` defaults, `install()`
  rules, custom commands and anything that sets a variable.
- **A unit test is one call:** `xtrkcad_add_unit_test()` (`CMake/XtrkcadUnitTest.cmake`), in
  `app/bin/unittest/`, `app/wlib/gtk3lib/unittests/` or `app/dynstring/unittest/`; `MAIN` names
  the test's source when it isn't `<target>.c`, `FOLDER` its IDE folder (see
  \ref unit-tests "Unit Tests" for writing one, and \ref regression-tests "Regression tests" for
  the playback tests).
- **Nothing is set for a whole directory:** no `include_directories()` or `add_definitions()`.
  The generated `xtrkcad-config.h` comes with the `xtrkcad-config` interface target, which
  `xtrkcad-lib` and `xtrkcad-wlib` pass on; a target that includes it some other way, through
  `version.h` or `i18n.h`, links it. Without it the build stops at the missing header.
- **Libraries are imported targets** (`PkgConfig::GTK3`, `CMocka::cmocka`, `MiniXML::mxml`),
  not include directories and library variables.

A change that should not change the build is checked by comparing every build command before and
after, for GCC and Clang, Debug and Release:

```sh
ninja -C <build> -t commands | sort > before.txt    # on the old tree
cmake -B <build> -S <source>                         # after the change
ninja -C <build> -t commands | sort > after.txt
cmp before.txt after.txt
```

CI covers Windows (MinGW and MSVC) and macOS.

# Code quality: process and patterns {#code-quality-process-and-patterns}

CI runs several static-analysis tools on this branch (AStyle formatting, CodeQL, `cppcheck-deep`,
clang-tidy, a `fuzz_getargs` libFuzzer harness), some gating and some report-only, plus a
warning-count ratchet that locks in categories already brought to zero so they can't silently
regress. Working through their findings across many sessions converged on a process, and turned up
several defect classes that kept recurring — both captured here for whoever picks up the next
batch of findings.

**Goals for QA.** The aim is to reach, and hold, zero suppressed findings per category in owned
code — by fixing the underlying defect or narrowing the variable's scope, not by suppressing the
tool's complaint. A suppress comment is a last resort for a confirmed non-bug the tool can't be
taught to recognize (see the `trackGauge`/`infoSubst` entries below), never the default response
to a large finding count. The bullets right below embody this in practice; this line just says it
up front. Status as of 2026-09-01: `shadowVariable` is at zero across all of `app/bin` (\sfbug{764}–\sfbug{766},
2026-09-01, closing what had been the last large-volume category); `variableScope` has been
reduced to a documented minimum (2026-08-31); a for-loop index-variable sweep is the next open
category, not yet started.

## Static-analysis workflow

- **Re-verify counts against a fresh CI artifact before triaging anything.** A category's finding
  count — and even which findings exist at all — can shift between sessions purely from tool
  version drift on the CI runner image. Don't triage from a number a plan document wrote down last
  week; pull the current artifact first.
- **Sample individual findings before bulk-suppressing a category, even one that looks like pure
  style noise.** A category "looking safe" from its name is not evidence that it is: sampling
  `knownConditionTrueFalse` turned up a real copy-paste bug in `cbezier.c` (\sfbug{664}); sampling
  `shadowVariable` — a category already provisionally labeled low-risk — turned up the `cgroup.c`
  `trackCount` bug below (\sfbug{669}).
- **Verify a suppress comment against CI's *exact* tool version, not just a local one.** A local
  tool that's newer or older than CI's pinned version can fail to reproduce a finding at all,
  giving a false "verified" result — \sfbug{667}'s `ctodesgn.c` `cppcheck-suppress` looked correct
  against a local cppcheck 2.17.1, but CI's pinned 2.13.0 still flagged it. Both
  `// cppcheck-suppress` and `NOLINTNEXTLINE` anchor to the physical line immediately before the
  exact line the diagnostic is attached to — for a multi-line expression that isn't necessarily
  the statement's first line, and any explanatory comment placed between the directive and the
  code silently breaks it. This recurred independently in both \sfbug{667} (cppcheck) and \sfbug{665}
  (clang-tidy).
- **CodeQL inline suppression comments (`// codeql[query-id]`) turned out not to be durable in
  practice — prefer fixing the actual taint path instead.** They were tried first for \sfbug{709}'s
  `cpp/path-injection` findings in `genmessages.c`/`genhelp.c` (same placement discipline as
  `cppcheck-suppress`/`NOLINTNEXTLINE` above: the line immediately before the flagged statement),
  verified via `gh api repos/OWNER/REPO/code-scanning/analyses`'s `results_count` for the PR's own
  `refs/pull/N/merge` entry (0 vs. a nonzero count on an earlier PR touching the same lines
  without one) — that looked like real evidence, but checking GitHub's own Security tab directly
  (`is:open rule:cpp/path-injection`) showed the alerts were still open regardless. Replaced with
  real input validation instead — a `PathHasTraversal()` check rejecting `..` path components
  before every argv-derived `fopen()`/`FOpenRestricted()` call — and a pull request with only
  that change passed CodeQL with 0 alerts. **The Security tab, not a `results_count`
  number or a PR check, is the trustworthy signal for whether an alert is genuinely gone.** Also
  worth checking every flagged location individually before assuming one fix covers a whole
  finding class — \sfbug{709} found a second, previously undocumented pair of the identical
  `cpp/path-injection` pattern in `genhelp.c` this way, sitting right next to the already-known
  `genmessages.c` pair with no suppression or explanation at all.
- **CodeQL alerts can resurface as "new" on a large-diff PR even when nothing about the flagged
  code actually changed** — its own re-scan fallback for diffs past some size threshold
  re-evaluates more broadly than a normal incremental diff, and pre-existing, already-understood
  code can get relabeled "new" in the PR check as a result. It happened on three large
  pull requests in 2026; one flagged the two `fopen()` calls in `genhelp.c` again although each
  was already guarded by a `PathHasTraversal()` check a few lines above (checked with `git show`
  on the PR branch, not on HEAD). Real input
  validation is durable against this in the sense that the underlying vulnerability class is
  actually fixed — but the PR check itself will still show a spurious "N new alerts" on a
  large-enough diff regardless, so don't expect a clean check as proof; verify the flagged lines
  directly instead, same as above.
- **Don't assume every new CodeQL alert on a PR is the known rescan false-positive pattern above
  — investigate each one on its own merits.** One pull request, unrelated to
  genhelp.c/genmessages.c, flagged a genuinely different, real finding: `sprintf(buf, "%0.2f", someDouble)` into a fixed
  256-byte buffer in `careditdlg.c` (\sfbug{711}) — `%f` has no upper bound on output length for an
  arbitrary `double`, so this was a real (if practically edge-case, given these are car-price
  fields) fixed-buffer overflow, fixed with `snprintf(..., STR_SIZE, ...)`. The two patterns look
  identical from the PR checks list (both show as "CodeQL: fail" with a short duration) — the
  only way to tell them apart is pulling the actual annotation data
  (`gh api repos/OWNER/REPO/check-runs/ID/annotations`) and reading what line/rule it flags.
- **The branch/ticket pipeline for a fix found this way:** SF ticket → Hg bug branch (stacked on
  any unmerged prior work it depends on) → git PR → CI green → merge → a review window (roughly
  2 days, case by case) → Hg merge. A CI-configuration-only change with no application code (a new
  report-only job, a workflow tweak) can skip the Hg bug branch entirely, since Hg has nothing to
  carry — but it still gets an SF ticket.
- **A finding's reported line number is tied to the exact tree state it was pulled against — never
  reuse it against a different tree.** This project runs an Hg branch (behind) and a git branch
  (merged ahead) side by side, often for days at a time. Pulling a fresh CI artifact from the git
  side and then applying its line numbers as edit coordinates on the Hg side (or vice versa) will
  silently drift wherever the two trees' line counts have diverged — even a handful of unrelated
  `const`-correctness edits or dead-code deletions upstream shifts everything below them. \sfbug{726}
  — a 111-finding `shadowVariable`/`shadowFunction` suppress-comment sweep applied git-derived line
  numbers to the Hg tree; ~35% of the inserted comments landed one or more statements away from
  their intended target (confirmed by re-running cppcheck after the edit and finding a third of the
  findings still unsuppressed, not by the insertion script's own success output). Fixed by
  reverting the uncommitted Hg-side edits and regenerating the finding list fresh **against the Hg
  tree itself** before reapplying. Re-pull per tree, every time — a "fresh" artifact is only fresh
  for the tree it was generated against.
- **Static tools and a live sanitizer run catch different classes of bug — run both.** cppcheck/
  clang-tidy/CodeQL never execute the code; they can't catch a mismatch that only manifests at
  runtime against a specific input (a struct field one size too small, a sentinel value an
  unrelated caller forgot to check). Building with `-DXTRKCAD_SANITIZE=ON` and actually running
  the app — interactively, or better, the full demo-playback `RegressionSuite` — surfaces a
  different, complementary set of real bugs. \sfbug{675} and \sfbug{677}–\sfbug{680} were all found exactly this way in
  one session: none of them showed up in any of `cppcheck`/`cppcheck-deep`/`clang-tidy`'s existing
  findings for the same files, because none of those tools model "this `void *` gets reinterpreted
  as a different-sized type at runtime based on a tag" or "this loop condition dereferences before
  its own bounds guard." \sfbug{682} documented a concrete gap this exposed: CI's sanitizer job and its
  regression-suite job had never actually been run together. `regression-gtk3-sanitizers`
  (`ci-gtk3.yml`) was added for it, but `-DXTRKCAD_SANITIZE=ON` then only instrumented the unit
  tests, so the program it ran wasn't instrumented. Check that a sanitizer job's binary really is
  (`nm <binary> | grep __asan_report`) rather than trusting the option's name. Since 2026-11 the
  option covers the whole build, and the job runs the `regression-ci` tests on every PR.

## Bug patterns found in this codebase {#code-quality-bug-patterns}

Real defect classes this project's history has actually hit, not a hypothetical checklist — each
one below was found by the static-analysis process above, or by the live-sanitizer/regression
combination described just above it, and confirmed by reading the code, not inferred from a
tool's message alone.

- **Variable shadowing hides an intended write to an outer/global variable.** A local variable
  sharing a global's name silently absorbs writes meant for the global. \sfbug{669} — `cgroup.c`'s
  `UngroupCompound()` declared a local `trackCount` shadowing the global `wIndex_t trackCount`
  (`track.c`); two `trackCount--` calls meant to mirror `DeleteTrack()`'s bookkeeping decremented
  the dead local instead, so ungrouping certain compounds never decremented the app-wide track
  count.
- **`sizeof` applied to the wrong thing.** Three separate variants turned up in this codebase:
  `sizeof` on a decayed pointer instead of the array it used to be (\sfbug{667}, `dlayer.c` —
  `sizeof(layers[inx].name-1)` truncated preference-loaded layer names to 8 bytes instead of 79);
  a missing dereference level, sizing a struct instead of a pointer to one (\sfbug{670}, `track.c`);
  and a variable that looked like an array but was declared as a bare scalar (\sfbug{669},
  `partcatalog.c`'s `stopwords`, likely collapsed to one entry during a merge conflict per
  `git blame`).
- **Copy-paste debris passing stray arguments to a sibling function's signature.** Adapting a
  nearby call by search-and-replace and forgetting to trim an argument list the new call doesn't
  need. \sfbug{664} — `cbezier.c`; \sfbug{667} — `cgroup.c`'s
  `ErrorMessage(MSG_GROUP_NO_PATHS, _("Ok"), NULL)` carried 2 unused varargs copy-pasted from a
  sibling `NoticeMessage` call just above it.
- **Off-by-one bounds checks.** \sfbug{647} — `cturntbl.c`'s `ReadTurntable()` checked
  `currEp > GetTrkEndPtCnt(trk)` where valid indices only run `0..count-1`; a `currEp` exactly
  equal to the count slipped through unreset and tripped an unrelated assertion much later instead
  of failing where the actual bad value was read.
- **Unbounded format-string/buffer writes on untrusted file content.** `.xtc`/`.xtp`/`.xtr` files
  are untrusted input, so a fixed-size destination buffer with no read-width limit is a real
  overflow, not a theoretical one. \sfbug{645} — `GetArgs()`'s string-field format code had zero
  bounds checking across 14 call sites, all writing into small fixed buffers; fixed with a
  mandatory inline width (e.g. `"s9"`, mirroring `scanf("%9s", ...)`). \sfbug{664} — `scale.c` had the
  same class of bug via an unbounded `sscanf()` on `.xtp` content.
- **A debug-log category declared and used, but never actually wired up.** A `LOG(log_x, ...)`
  call and its `static int log_x` guard variable both exist and look complete, but nothing ever
  calls `LogFindIndex()` to populate `log_x`, so the category silently does nothing no matter what
  `-d` flag is passed. Found by cross-referencing every `LogFindIndex()` call against every
  `log_*` declaration while completing the \ref log "Log Commands" catalog — `tstraigh.c`'s
  `straight`, `archive.c`'s `zip`, and `undostream.c`'s own separate `undo` registration all had
  this bug (fixed in \sfbug{671}'s later commits).
- **Code reads/frees a shared record without checking whether it's still valid.** A dynamic array
  slot or list-widget row marked "deleted"/"unloaded" via its own flag, but still iterated or
  compared by code that doesn't check that flag first. \sfbug{675} — `dprmfile.c`'s
  `CompareParameterFiles()` (a `qsort()` comparator) called `strcmp()` on a just-unloaded, freed
  parameter file's `.contents` without checking `.valid`, and `wlibListStoreClear()`
  (`liststore.c`) freed every row's context data *before* calling `gtk_list_store_clear()` — which
  can reentrantly fire a `selection-changed` signal mid-clear, whose handler
  (`wlibTreeSelectionChanged()`) then wrote into the already-freed context of a row GTK hadn't
  actually removed yet. Fixed by making the comparator group invalid entries by validity alone
  (never touching their freed fields), and by deferring the free in `wlibListStoreClear()` until
  after `gtk_list_store_clear()` fully returns. \sfbug{676} — the same "no validity check" shape,
  independently: `GetParamFileName()`/`GetParamFileContents()` (`paramfile.c`) returned a freed,
  un-nulled pointer unconditionally, and `problemrep.c`'s `ProblemDataCollect()` (Help → Collect
  Problem Info) read it for every parameter file by index with no check.
- **A short-circuit bounds guard placed after the access it's meant to protect.** `&&` evaluates
  left to right, so `while ( *p && (p >= bufStart) )` dereferences `p` *before* checking whether
  it's still in bounds — the guard only stops the *next* iteration. \sfbug{679} — `cgroup.c`'s
  `GroupOk()`, walking a path buffer backward; the guard's own inline comment
  (`//Add Guard for flip backwards`) shows it was added deliberately, just on the wrong side of
  `&&`. Distinct from the `&&`/`||`-swapped pattern above — the operator was already correct here,
  only the operand order was backwards.
- **A bounds check covers only the upper limit, so a negative sentinel value slips through.**
  `CHECK( ep < GetTrkEndPtCnt(trk) )` is true for *any* negative `ep`, not just valid indices — and
  this codebase uses `-1` as a real "not found" sentinel elsewhere (e.g.
  `PickUnconnectedEndPointSilent()`'s own return value). \sfbug{678} — `track.c`'s
  `ConnectAllEndPts()` passed such a sentinel straight into `GetTrkEndPos()` with no check,
  reading before the endpoint array's allocation; fixed at the caller, and defensively at all 8
  `CHECK( ep < ... )` sites across `track.c`/`trkendpt.c` (now `CHECK( ep >= 0 && ep < ... )`).
- **A param-dialog binding declared a narrower C type than the framework actually reads/writes.**
  `app/bin/form/defaultvalues.c`'s `FormLoadDefaultValues()` reinterprets every `PD_RADIO`/
  `PD_TOGGLE`/`PD_LONG`/`PD_SCALE`/`PD_COLORLIST`/`PDO_LISTINDEX`-flagged `PD_LIST`/`PD_COMBOLIST`
  binding's `void *valueP` as `long *`, unconditionally — regardless of the bound variable's real
  declared type. A `static int`, a `BOOL_T` (`typedef int`), or a `wIndex_t`/`SCALEDESCINX_T`/
  `GAUGEINX_T` (all also `typedef int`) bound this way is a real 4-byte overflow on every
  preferences load on a 64-bit Linux build, not a theoretical one — a pre-64-bit-era assumption
  (`int`/`long` were the same width on 32-bit and still are under Windows' LLP64 model) that only
  breaks under LP64. \sfbug{677} — 12 separate sites across `misc.c`, `dxfimport.c`, `ctext.c`,
  `dpreferences.c`, `cdraw.c`, `dcmpnd.c`, and `scale.c`, one of which (`toolbar.c`'s `iconSize`
  read) had an explicit `(long*)` cast specifically to silence the compiler warning that should
  have caught the mismatch — a cast hiding a real bug rather than the deliberate, visible
  narrowing the \ref casts "Casts" section calls for.
- **An index derived from `count - 1` where `count` can legitimately be zero.** \sfbug{680} —
  `drawgeom.c`'s `DrawGeomMouse()` read `tempSegs(segCnt-1)` when closing a polygon/polyline via
  Tab/Enter/Space, without checking `segCnt > 0` first; pressing the close key before placing any
  point reads one element before the (just-resized-to-empty) array. Fixed by skipping the check
  entirely when `segCnt == 0` — correct behavior, not just crash-avoidance, since there's no "last
  segment" to compare against yet.
- **A Doxygen tag's platform-dependent default silently diverges across CI, invisible until a
  real cross-platform build hits it.** `CASE_SENSE_NAMES` (unset = Doxygen's own default) is
  case-sensitive on Linux, case-insensitive on Windows/macOS — so an unpinned `Doxyfile` generates
  case-preserved page filenames (`cmdBlock.html`) on Linux but lowercased ones (`cmdblock.html`)
  on Windows/macOS. \sfbug{729} and \sfbug{730} — `app/doc/Doxyfile.in` (the User Guide config, separate from
  `docs/doxygen/Doxyfile.in` used to build *this* page, which already pinned it correctly) had no
  explicit value; every `ci-gtk3.yml` job that exercises it only runs on Linux, so the divergence
  was invisible until `release.yml`'s Windows/macOS packaging jobs (which only run on push, i.e.
  only *after* a merge, never during PR review) hit it for real, failing a new exact-case-matching
  CTest (`HelpLinksCheck`) with literally every topic but `index.html` (Doxygen's own
  always-generated landing page, name unaffected by this setting) reported missing — that specific
  fingerprint (one page fine, everything else broken, Linux-only passing) is what pointed at
  filename casing rather than a build-ordering or path-resolution bug. Fixed by pinning
  `CASE_SENSE_NAMES = YES` explicitly. Worth checking any Doxyfile whose output filenames are
  referenced by code (not just browsed by a human) for other unpinned platform-dependent defaults.
- **A whole source file with real-looking, `EXPORT`-marked functions that isn't actually compiled
  into anything.** `app/bin/paramwrapper.c` (header comment: "Wrapper around old Param*()
  functions to facilitate simple switch to new variants" — an apparent leftover transitional shim)
  is not listed in `app/bin/CMakeLists.txt`'s `target_sources(xtrkcad-lib ...)` at all, confirmed
  both by `grep` and by a genuine link error (`undefined reference`) after adding a new function
  there and building with `CCACHE_DISABLE=1` from a truly clean tree — an earlier build had
  silently kept reporting success because a stale ccache-cached object satisfied the link. Found
  during \sfbug{730}; see \ref ci-tooling-overview "CI tooling overview" on the CI and Packaging page for the general ccache
  gotcha. If a change to `paramwrapper.c` ever seems to have no effect, this is why — verify with
  `nm <binary> | grep <symbol>` before assuming the edit landed. (`paramwrapper.c` has since been
  removed, together with `param.h`, whose live definitions moved into `form.h`; the lesson about
  unbuilt files and stale ccache objects still applies.)
- **A UI event-handler case statement that looks live but is permanently unreachable.**
  `app/wlib/gtk3lib/dialog.c` has a `GTK_RESPONSE_HELP` switch case inside a function meant to
  handle a `GtkDialog`'s "response" signal — but `wWinDialogCreate()` (the only place a dialog
  built this way gets created) never calls `g_signal_connect(dialog, "response", ...)`, so that
  function can never run regardless of what it contains. It's also independently broken by an
  unclosed `/**` comment a few lines above it that swallows the function's entire signature and
  body (through to the next real `*/`, which happens to belong to the *next* function's docblock)
  — found while tracing \sfbug{730}'s real Help-button mechanism (`app/bin/form/dialog.c`'s
  `FormCreateDialog()`, which wires the Help button's click handler directly, bypassing the
  response-signal path entirely). Neither the dead code path nor the unclosed comment has been
  fixed — fixing the comment wouldn't make the function reachable, and the function has no
  purpose to reach. Documented here so a future session doesn't re-diagnose the same dead end.

- **A file-system path helper used to build a path that isn't a file-system path.**
  `MakeFullpath()` (`paths.c`) joins its parts with `FILE_SEP_CHAR`, which is `\` on Windows.
  GResource paths (`g_resources_lookup_data()`, the compiled-in icons and fonts) always use `/`,
  as do URLs. \devissue{44} — `dlayer.c`'s `InitializeCustomFont()` built the
  layer-button font's resource path with `MakeFullpath()`. On Linux that gives
  `/fonts/xtrackcad-10.bdf`, but on Windows it gives `/\fonts/\xtrackcad-10.bdf`, the lookup
  failed, and `wFTLabelLoadFontFromResource()` aborted every Windows build at startup. Nothing
  caught it, since CI ran no Windows binary past its unit tests. The Windows ZIP install test
  (`install-test-windows` in `install-tests.yml`) found it. Build resource paths with `/` explicitly
  (`DynStringPrintf(&path, "%sfonts/%s", XTRKCAD_SYMBOLS_PATH, name)`).

## Confirmed-safe codebase conventions (not bugs, but non-obvious enough to document) {#code-quality-safe-conventions}

Unlike the section above, these are cases where deep verification confirmed the code is doing
exactly what it should — captured because the shape looks suspicious enough on first read (or on
a static-analysis tool's flag) that a future session would otherwise re-derive the same answer
from scratch, or worse, "fix" something that isn't broken.

- **`trackGauge` used to be deliberately re-declared as a local in every track-type-specific
  `Draw*Track` function, shadowing the module-global `DIST_T trackGauge` (`track.c`) — no longer
  true as of the shadowVariable full re-audit (\sfbug{764}–\sfbug{766}, 2026-09-01).** The global holds
  whatever gauge is "current" for new-track creation; each `Draw*Track` function instead wants the
  *specific track it's drawing*'s own gauge, so it used to shadow the name with
  `DIST_T trackGauge = GetTrkGauge(trk);` (or, in `cmodify.c`'s `CmdModify()`, a `static` version
  persisted across a modify-command's mouse-drag lifecycle, reset to `0.0` on `C_START`) — present
  and correctly assigned-before-use in `cmodify.c`, `tcurve.c`, `track.c`, `tstraigh.c`, and all 3
  of `turnout.c`'s instances (\sfbug{721}), each individually suppressed with a
  `// cppcheck-suppress shadowVariable` since `cppcheck-deep` had no way to know these were
  different gauges by design. The audit eliminated the shadow entirely instead of continuing to
  suppress it — renamed to `trkGauge` (or `modTrackGauge` in `cmodify.c`'s static case) everywhere
  it recurred. Zero `cppcheck-suppress shadowVariable` comments remain in any of these files now.
  One rename was incomplete on first pass — two sites in `track.c`'s `DrawEndPt()` were missed and
  kept reading the now-unrelated global, a real behavior change once the shadow was gone; fixed
  separately (\sfbug{767}).
- **A `static` local persisting mouse-command state across calls, sharing a name with something
  else at file or global scope, is this codebase's standard idiom for multi-step command
  dispatch** (`CmdModify`, `CmdDraw`, and similar `C_START`/`C_MOVE`/`C_UP`-style dispatchers). The
  static survives between the separate invocations that make up one drag/click sequence and is
  reset explicitly on `C_START`; `cdraw.c`, `ccurve.c`, `ccornu.c`, and `cjoin.c` each declare their
  own independent `static BOOL_T infoSubst` for this purpose — these are unrelated, fully
  self-contained per-function statics that merely share a generic name, not a cross-function
  interaction. (`cdraw.c`'s `CmdDraw()` renamed its own copy to `drawInfoSubst` during the
  shadowVariable full re-audit, \sfbug{765} — the file also has a separate, untouched file-scope
  `infoSubst` used elsewhere, so the file still has "an" `infoSubst`, just not the one `CmdDraw()`
  itself uses.)
- **`UndoStart()` (`cundo.c`) calls `SetFileChanged()` internally** — a caller that opens an undo
  transaction (`UndoStart()` → `UndoModify()`/`UndoNew()`/`UndoDelete()` → implicit close) does
  **not** need to call `SetFileChanged()` itself; the layout-dirty flag (`layout.c`'s
  `EXPORT wIndex_t changed`) is already marked the moment a real (non-empty) transaction begins.
  The handful of call sites that *do* call `SetFileChanged()` directly (`textnoteui.c`,
  `linknoteui.c`, `filenoteui.c`, `dlayer.c`) are redundant-but-harmless, not evidence that it's
  otherwise required. Discovered while verifying `cblock.c`'s `UpdateBlock()` — a dialog handler
  with a local `BOOL_T changed` (renamed `blockChanged` by the shadowVariable full re-audit,
  \sfbug{765} — it shadowed the global of the same name at the time this was investigated) and *no*
  direct `SetFileChanged()` call anywhere in the file, which looked like a real "renaming a block
  doesn't mark the file dirty" bug until tracing `UndoStart()`'s own body settled it.

- **Who owns a track's arrays under Undo** (\devissue{110}) — `UndoModify()` saves a
  track's extra data as raw bytes, pointers included, and Undo reads them back over the live extra
  data. A type whose extra data points to arrays can give its snapshots their own copy, with four
  hooks in its `trackCmd_t` (`track.h`): `storeData` writes the copy after the extra data,
  `replayData` rebuilds the arrays from it on Undo and Redo, `releaseData` frees the arrays the
  object had (`ReadObject()`, `cundo.c`, calls it only after `replayData` succeeds) and `keepData`
  puts them back when the snapshot has no copy (a deleted object's). Turnouts and structures
  (`StoreCompound()` and the rest in `compound.c`: segments with their points and text, the title
  and the paths), draws (`cdraw.c`: a polygon's points, a text's string) and notes (`StoreNote()`
  and the rest in `trknote.c`: the text, or the title and the URL or path) do this. So the object
  always owns its arrays: code that replaces one frees the old one at once, after `UndoModify()`
  (Rescale, Flip, Split Turnout, Refresh, `SetPaths()`, a new text or note text), and `FlipSegs()`
  flips points in place. A segment array copied from a parameter definition shares the
  definition's points and text until `CloneFilledDraw()` copies them. A new type whose extra data
  points to anything it frees or replaces needs the same four hooks (\devissue{110},
  \devissue{122}).

# Topic pages {#architecture-topics}

\subpage modules-and-tiers "Modules and Dependencies": which module each file belongs to, how the
modules depend on each other, and the order in which to read the source.

\subpage track-objects "Track Objects and Their Polymorphism": how the track base object, the
per-type function tables (`trackCmd_t`) and the type-specific data fit together, and how to add a
new object type.

\subpage dialogs-and-layout-loading "Dialogs and Layout Loading": what happens to open dialogs
when a new layout is loaded, and what a new dialog has to declare.

\subpage creating-a-report "Creating a New Report": the shared report viewer and a step-by-step
recipe for a new entry in the `Reports` menu.

\subpage understanding-layer-groups "Understanding Layer Groups": how Layer Groups are built and
the two ways code uses them (selection and filter).

\subpage help-troubleshooting "When Help Doesn't Work": how Help finds its pages on each
platform, what to check when it doesn't, and how the install tests check it.
