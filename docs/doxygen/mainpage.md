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
| Build and run the program | \ref building "Building" for your platform. Run `tools/check-build-deps.sh` first: it lists what's missing. |
| Find your way around the source | \ref source-layout "Source layout" and \ref where-to-start-reading "Where to start reading" |
| Fix a bug | \ref devproc-issue-tracking "Issue tracking" and \ref devproc-branching-model "Branching model"; \ref code-quality-bug-patterns "Bug patterns found in this codebase"; a test that fails first (\ref unit-tests-fail "Show that it can fail") |
| Add a command or a dialog | \ref source-naming-convention "Source naming convention", \ref error-notification-handling "Error and notification handling", \ref wlib-interaction "wlib interaction" and \ref dialogs-and-layout-loading "Dialogs and Layout Loading" |
| Add a report | \ref creating-a-report "Creating a New Report" |
| Change what a layout file holds | \ref getargs-extensibility "GetArgs() extensibility" and \ref text-files "Text files" |
| Add or rename a parameter file | \ref parameter-file-maintenance "Parameter file maintenance" |
| Write a test | \ref unit-tests "Unit Tests"; \ref testing "Testing" and its regression cases in \ref advanced-optional-local-checks "Regression tests and other local checks"; the script commands on \ref playback-commands "Playback Command Reference"; the demos on \ref regression-tests "Regression Test Demos" |
| Look for a memory leak | Sanitizers, Valgrind and `MEMCHECK` in \ref advanced-optional-local-checks "Regression tests and other local checks"; \ref lsan-expected "Leak reports that are expected"; \ref unit-tests-free "Free everything" |
| Debug the running program | \ref running-with-debug-logging "Running with debug logging" and \ref log "Log Commands"; \ref help-troubleshooting "When Help Doesn't Work" |
| Change the CMake files | \ref cmake-conventions "Changing the CMake files" and \ref cmake-presets "CMake presets" |
| Understand a CI failure | \ref ci-tooling-overview "CI tooling overview" (which jobs gate and which only report) and \ref running-ci-on-your-own-github-fork "Running CI on your own GitHub fork" |
| Cut a release | \ref releases "Releases" and \ref changelog "CHANGELOG.md"; \ref release-defaults "Defaults for Release" and \ref cutting-a-release "Cutting a release"; \ref release-workflow "release.yml"; \ref packaging-and-versioning "Packaging and versioning" |
| Work on one platform | \ref windows "Windows for Devs", \ref macos "macOS for Devs", \ref flatpak "Flatpak for Devs" |
| Help write this guide | \ref topics-to-write "Topics still to write", at the end of this page |

# The sections {#guide-pages}

The guide has five sections. Each starts with a page that says what it covers; the pages under
it are listed there.

1. \subpage building "Building": building on Linux, macOS and Windows, the CMake presets and the
   tool versions CI uses. Read it before your first build. The \ref windows "Windows",
   \ref macos "macOS" and \ref flatpak "Flatpak" pages hang off it.
2. \subpage architecture "Architecture and Conventions": the source layout, where to start
   reading, the conventions the code follows, the CMake conventions and the code-quality notes,
   with the pages on modules, track objects, dialogs, reports, Layer Groups and Help under it.
   Read it before your first change.
3. \subpage testing "Testing": unit tests, the regression tests and their playback commands,
   sanitizers and leak checks, and debug logging. Read it before writing a test or chasing a bug.
4. \subpage process-and-releases "Process and Releases": branches, the release process and
   version numbers, `CHANGELOG.md`, the release build settings, `release.yml` and parameter file
   maintenance. Read it before your first commit and before a release.
5. \subpage advanced "CI and Packaging": running CI on your own GitHub fork, what each CI job
   does, packaging, versioning and the install tests. Read it when CI fails in a way you don't
   understand, or before changing a workflow.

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
   Cite a ticket or a list message with `\devissue{N}` (Development Issues), `\sfbug{N}` (Bugs),
   `\sffeature{N}` (Feature Requests) or `\devml{N}` (the developer mailing list), never a bare
   `#N`: each prints its tracker and links to it (the addresses are set once, in `Doxyfile.in`).
   State the fact itself too, so the text still holds if the link goes. Give a count or a time
   with the date it was measured, or say how to get the current one.
2. Replace its entry in the list above with a section in the page it belongs to, usually
   \ref architecture "Architecture and Conventions", with an anchor
   (`# Undo processing {#undo-processing}`). A long topic can be its own page in `docs/doxygen/`,
   listed with `\subpage` on its section's first page and added to `INPUT` in `Doxyfile.in`.
3. Build the guide with `-DXTRKCAD_USE_DOXYGEN=ON` and `cmake --build build --target docs-doxygen`.
   Doxygen fails on a broken `\ref`, so a clean build means the links work.
4. Send the change as for any other (see \ref development-process "Development Process
   Specification"), or ask on the developer mailing list first if you're not sure where it goes.
