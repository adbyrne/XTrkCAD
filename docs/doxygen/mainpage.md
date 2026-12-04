# Developer Documentation

This is the developer guide for XTrkCAD, the model railroad layout design program. It is for
anyone changing the program: where things are in the source, how to build and test it on each
platform, the conventions the code follows, and how a change gets released. Doxygen builds it
from these pages and from the comments in the source (the `docs-doxygen` target), so it also
documents every file and function: use the search box or the file list in the sidebar to jump
straight to one.

**The User Guide is a separate Doxygen project.** The program's own help (`Help > Contents`,
F1, and every dialog's `Help` button) is built by `app/doc/Doxyfile.in` from `app/doc/*.dox`
(the `help-html` target), and doesn't share any input with this guide. See
\ref ci-tooling-overview "CI tooling overview" for how `help-links-check` checks that every help
link in the program resolves in that build, and \ref help-troubleshooting for what to check when
Help doesn't open.

\tableofcontents

# Start here {#start-here}

Find the task, then read the pages and sections it points to.

| To... | Read |
|:---|:---|
| Build and run the program | \ref building "Building and Testing" for your platform. Run `tools/check-build-deps.sh` first: it lists what's missing. |
| Find your way around the source | \ref source-layout "Source layout" and \ref where-to-start-reading "Where to start reading", below |
| Fix a bug | \ref devproc-issue-tracking "Issue tracking" and \ref devproc-branching-model "Branching model"; \ref code-quality-bug-patterns "Bug patterns found in this codebase"; a test that fails first (\ref unit-tests-fail "Show that it can fail") |
| Add a command or a dialog | \ref source-naming-convention "Source naming convention", \ref error-notification-handling "Error and notification handling", \ref wlib-interaction "wlib interaction" and \ref dialogs-and-layout-loading "Dialogs and Layout Loading" |
| Add a report | \ref creating-a-report "Creating a New Report" |
| Change what a layout file holds | \ref getargs-extensibility "GetArgs() extensibility" and \ref text-files "Text files", below |
| Add or rename a parameter file | \ref parameter-file-maintenance "Parameter file maintenance", below |
| Write a test | \ref unit-tests "Unit Tests"; the regression cases in \ref advanced-optional-local-checks "Advanced/optional local checks"; the script commands on \ref playback-commands "Playback Command Reference"; the demos on \ref regression-tests "Regression Test Demos" |
| Look for a memory leak | Sanitizers, Valgrind and `MEMCHECK` in \ref advanced-optional-local-checks "Advanced/optional local checks"; \ref lsan-expected "Leak reports that are expected"; \ref unit-tests-free "Free everything" |
| Debug the running program | \ref running-with-debug-logging "Running with debug logging" and \ref log "Log Commands"; \ref help-troubleshooting "When Help Doesn't Work" |
| Change the CMake files | \ref cmake-conventions "Changing the CMake files" and \ref cmake-presets "CMake presets" |
| Understand a CI failure | \ref ci-tooling-overview "CI tooling overview" (which jobs gate and which only report) and \ref running-ci-on-your-own-github-fork "Running CI on your own GitHub fork" |
| Cut a release | \ref releases "Releases" and \ref changelog "CHANGELOG.md", below; \ref release-defaults "Defaults for Release" and \ref cutting-a-release "Cutting a release"; \ref release-workflow "release.yml"; \ref packaging-and-versioning "Packaging and versioning" |
| Work on one platform | \ref windows "Windows for Devs", \ref macos "macOS for Devs", \ref flatpak "Flatpak for Devs" |
| Help write this guide | \ref topics-to-write "Topics still to write", at the end of this page |

# The pages {#guide-pages}

\subpage building "Building and Testing": building on Linux, macOS and Windows, the CMake presets
and conventions, release settings, the optional local checks (sanitizers, Valgrind and every
kind of regression test), debug logging and tool versions. Read it before your first build, and
again before writing a regression test. The \ref windows "Windows", \ref macos "macOS" and
\ref flatpak "Flatpak" pages hang off it.

\subpage unit-tests "Unit Tests": how to run and write unit tests, stub the rest of the program,
free everything for the leak check, and show that a test can fail.

\subpage playback-commands "Playback Command Reference": every command a playback script can
use, from the demos' `MESSAGE` and `STEP` to the regression checks (`PARAMCHECK`, `VIEWCHECK`,
`MAPCHECK`, `MEMCHECK`, `REGRESSION START`).

\subpage regression-tests "Regression Test Demos": each demo the regression suite plays back,
with its description and the layout it ends with.

\subpage log "Log Commands": every debug-logging category you can turn on with `-d`.

\subpage development-process "Development Process Specification": which branch a change belongs
on, and where bugs and feature requests are filed.

\subpage advanced "Advanced Topics": running CI on your own GitHub fork, what each CI job does,
`release.yml`, packaging and the install tests, and the code-quality notes (the static-analysis
workflow, bug patterns found in this codebase, and conventions that look wrong but are safe).
Read the code-quality notes before a large change.

\subpage dialogs-and-layout-loading "Dialogs and Layout Loading": what happens to open dialogs
when a new layout is loaded, and what a new dialog has to declare.

\subpage creating-a-report "Creating a New Report": the shared report viewer and a step-by-step
recipe for a new entry in the `Reports` menu.

\subpage understanding-layer-groups "Understanding Layer Groups": how Layer Groups are built and
the two ways code uses them (selection and filter).

\subpage help-troubleshooting "When Help Doesn't Work": how Help finds its pages on each
platform, what to check when it doesn't, and how the install tests check it.

The rest of this page covers the source layout and the conventions the code follows, then
branches, releases and parameter files, and ends with the topics still to write.

# Source layout {#source-layout}

In this document **$SRCDIR** is the root of your source tree, and **$BINDIR** the root of your build tree.

XTrkCAD is a C application built from several libraries that link into one executable:

- **`app/bin/`** — the core application (~105K lines of C). Nearly all application logic lives
  here: track objects (`track.c`/`track.h`), drawing and geometry (`draw.c`, `drawgeom.c`),
  commands (the `c*.c` files — `ccurve.c`, `cturnout.c`, `cselect.c`, `cgroup.c`, and others),
  file I/O (`fileio.c`, `paramfile.c` — the native `.xtc`/`.xtce` format), DXF import/export,
  undo/redo (`cundo.c`), scale definitions (`scale.c`), and car/consist management (`cars/`).
- **`app/wlib/`** — the UI abstraction layer. Application code calls `wlib`'s platform-neutral
  API and never the underlying toolkit directly. The backend is `gtk3lib/` (GTK+ 3).
- **`app/cornu/`** — Spiro/Cornu easement-curve calculations.
- **`app/dynstring/`** — a safe, growable C string type used throughout the codebase.
- **`app/cJSON/`** — an embedded JSON library, used for structured data such as car definitions.
- **`app/lib/`** — runtime resources: parameter files, example layouts, demo scripts.

# Where to start reading {#where-to-start-reading}

`track.c`/`track.h` (the base track type) and `draw.c` (the drawing and geometry core) are the
two files most of the rest of the application builds on. Coding conventions and error-handling
patterns follow below; building and testing locally on each platform is covered on the
\ref building "Building and Testing" page — or use the search box or the file/class browser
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

- Object abstraction for track objects.
XTrkCAD is written in C but has adopted some C++ concepts.
The track base object (`trackx.h` / `track_t`) holds the values common to all objects:
object list, index, type, bounding box, etc.

  It also holds `extraData` and `extraSize`, the object-specific data, which is read like this:
```c
	const struct extraDataCompound_t * xx =
        GET_EXTRA_DATA(trk, T_STRAIGHT, extraDataStraight_t)
```
  This returns a pointer to the object's track-specific data, after checking its type.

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

# Source control {#source-control}
XTrkCad source code is managed using Mercurial on SourceForge.  See the Fetch/Build wikka page (https://xtrkcad-fork.sourceforge.net/Wikka/BuildNotes).

# Branches {#branches}
Normal development is handled in the ‘default’ branch.

It is recommended that any non-trivial work occur in a sub-branch from ‘default’.   Once the new work is complete and stable, the sub-branch is merged back into ‘default’.  Merge from the ‘default’ branch often to keep the new code in sync, especially just before merging back to ‘default’.

Make your changes and Commit them to your new branch.  This will create the new branch.  Further changes are made in the new branch.

When done,  Close your branch, switch to Default and Merge from the new branch.  Closing first avoids dangling heads.

# Releases {#releases}
Releasing a new version of XTrackCad, once the code is stable, feature complete and free of serious bugs:
    - Create in a new branch (vX.Y.Z) which is branched from default
    - Update $SRCDIR/ProgramVersion.cmake, in the default branch, with the next 3rd level version number, by incrementing XTRKCAD_RELEASE_VERSION. XTRKCAD_VERSION_MODIFIER will be “Dev”.
    - Update $SRCDIR/ProgramVersion.cmake, in the new branch with the new version number. XTRKCAD_VERSION_MODIFIER will be “Beta1”
    - Handle new or modified param files.
    - All platforms build and upload their beta install packages as described in https://xtrkcad-fork.sourceforge.net/Wikka/BuildNotes 
    - Source tar balls are created and uploaded.
    - Update CHANGELOG.md (see below) , Readme.md in $SRCDIR/app/lib and upload.
    - Update the XTrackCad Manual (see $SRCDIR/app/doc/mk-xtrkcad-manual-html) and upload.
    - Update the 'XTrackCAD Version' field with the new version on the SourceForge Bug Field Management page
    - Announce the new release on the XTrackCAD mailing list.
This process (except for the first two actions) is repeated for subsequent Betas, until all issues are resolved or deferred.  XTRKCAD_VERSION_MODIFIER is incremented: Beta2, Beta3, ... 
For General Availability, XTRKCAD_VERSION_MODIFIER will be “GA” and GA install packages are built and uploaded.
Critical bugs discovered after GA are fixed in Hot Site releases with XTRKCAD_VERSION_MODIFIER set to “HS1”, “HS2”,...

The same branch is used for all releases.  A tag is created for each build: vX.Y.Z-B1..., vX.Y.Z-GA, vX.Y.Z-HS1...

**Version string sequence**

Version numbers are for illustration.
The choice of release level is made when the first Beta is released

    - 1st level: major UI, technological or organizational changes
    - 2nd level: significant new functionality, major redesign
    - 3rd level: bug fixes, minor functionality
This shows the sequence for a minor (3rd level) release.

| Event | Release Version | Beta Version | Dev Version |
|:---|:---|:---|:---|
| Normal dev, between releases | 5.6.2GA | N/A | 5.6.3Dev |
| Start Release - Beta1 | 5.6.2GA | 5.6.3Beta1 | 5.6.4Dev |
| Beta2 | 5.6.2GA | 5.6.3Beta2 | 5.6.4Dev |
| Release | 5.6.3GA | N/A | 5.6.4Dev |
| Hot Site | 5.6.3HS1 | N/A | 5.6.4Dev |

This shows the sequence for a 2nd level release. A 1st level release follows the same pattern.
 

| Event | Release Version | Beta Version | Dev Version |
|:---|:---|:---|:---|
| Normal dev, between releases | 5.6.2GA | N/A | 5.6.3Dev |
| Start Release - Beta1 | 5.6.2GA | 5.7.0Beta1 | 5.7.1Dev |
| Beta2 | 5.6.2GA | 5.7.0Beta2 | 5.7.1Dev |
| Release | 5.7.0GA | N/A | 5.7.1Dev |
| Hot Site | 5.7.0HS1 | N/A | 5.7.1Dev |

There should be minimal changes in the Beta2+ or Hot Site releases.
There should be no changes between the last Beta and the GA release.
These releases are for bug fixes, not new features.
 
Fixes in Beta and Hot Site releases are duplicated in the default branch.  It is recommended that these fixes be made in the Release branch and merged into the default branch.
The merge may complain about a conflict in ProgramVersion.cmake.  The VERSION values should be as described above.

We only support the last released version.

# CHANGELOG.md {#changelog}
This file contains all changes for each release.  It is produced by:
```
hg log -b default --date "2024-04-15 to 2025-04-16" --template "* {desc}\n"
```

where 2024-04-15 is the date of the last release and 2025-04-16 the date the release branch
(v5.3.1) was created.

Additional changes in the release branch can be logged with 

```c
hg log -b v5.3.1 --template "* {desc}\n"
```

The resulting log was edited manually as commit comments aren't always easy to understand. 
The result is prepended to CHANGELOG.md

From then on the release branch v5.3.1 should only receive bugfixes for the release. 

# Text files {#text-files}
All text files (Params, Demos, Layout,...) use the UTF-8 character set and Unix-style line terminators (Single New Line, no Carriage Return).


# Parameter file maintenance {#parameter-file-maintenance}
## Independence of Parameters in Layout files
When a Turnout or Structure is placed on the layout, all of its information is copied to the layout file.  There is no dependency on the Parameter file.

If a change is made to Parameter file, such as adding art-work to a *Turnout* definition, the existing copies of that definition can be updated by the Manage/Update Turnouts and Structures command.

##   CONTENTS Label

Each Parameter file must have at least one CONTENTS line. The first is used as the CONTENTS Label. Any others are used as described below.
Parameter files are distinguished by their CONTENTS Label.  A map from CONTENTS Label to file name is maintained.  This map is implemented by Preferences entries:
Parameter File Map.Kato Unitrack HO Scale: ../params/HO-Kato.xtp
If the current XTrkCad library directory has changed, then these entries are updated to the new location.
These entries accumulate, they are never purged.  But unreferenced CONTENTS Labels are ignored.
The active Parameter file list is implemented by Preferences entries:
```c
Parameter File Names.File1: Kato Unitrack HO Scale
Parameter File Names.File2:
```

The list is terminated by an empty value
## Adding / Deleting Parameter files
A new Parameter file is added to the params/ directory and is available when the user accesses the Parameter library.
A deleted Parameter file is removed from the params/ directory. If the user had loaded that Parameter file, then an error will be raised saying the Parameter file can not be found and will be removed from the Parameter file list.
## Changing CONTENTS Label and/or FileName
Occasionally you may need to rename a parameter file or change its CONTENTS Label. This can lead to missing file errors.
For example, we have a parameter file XYZ.xtp with CONTENTS Label
```c
CONTENTS XYZ Parameters
```

We want to rename this file to HO-XYZ.xtp and change its CONTENTS Label

```c
 CONTENTS HO XYZ Parameters
```

You need to do 2 things when you submit an updated file:

1. Add the old CONTENTS line to the new param file (HO-XYZ.xtp). Note: the first line is the new Contents Label

```c
CONTENTS HO XYZ Parameters
CONTENTS XYZ Parameters
```

2. Update xtrkcad.upd with the current date and append the name of the new param file

```c
...
20220108
...
HO-XYZ.xtp
```

If you are just updating the Contents Label, you only need to do step 1
If you are just changing the file name, you only need to do step 2.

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

# Topics still to write {#topics-to-write}

These parts of the program have no section yet. If you know one of them, or work it out while
fixing something, please write it up.

- **Undo processing**: how a command records its changes (`UndoStart()`, then `UndoModify()`,
  `UndoNew()` or `UndoDelete()` for each track before it is changed, then `UndoEnd()`, in
  `cundo.c`), what Undo and Redo then restore, and what a new command or track type has to do
  so that they work.
- **Draw model**: the drawing surfaces (`mainD`, `mapD` and `tempD`, declared in `draw.h`), how
  a track draws itself, and when the layout is redrawn.
- **Headers**: which header declares what (for example `track.h` and `trackx.h`, `common.h`,
  `app/bin/include/`), and which one a new file should include.
- **`#ifdef WINDOWS`**: the build defines `WINDOWS` on Windows (`PlatformSettings.cmake`); what
  the code under it, in about 30 places, still does differently. The \ref windows "Windows for Devs"
  page covers the differences a user sees.

To write one:

1. Read the code it describes, and check each statement against the current source rather than
   memory. Name functions and files, not line numbers, which change.
2. Replace its entry in the list above with a section on this page, with an anchor
   (`# Undo processing {#undo-processing}`). A long topic can be its own page in `docs/doxygen/`,
   listed under \ref guide-pages "The pages" with `\subpage`.
3. Build the guide with `-DXTRKCAD_USE_DOXYGEN=ON` and `cmake --build build --target docs-doxygen`.
   Doxygen fails on a broken `\ref`, so a clean build means the links work.
4. Send the change as for any other (see \ref development-process "Development Process
   Specification"), or ask on the developer mailing list first if you're not sure where it goes.
