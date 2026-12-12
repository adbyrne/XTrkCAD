\page advanced CI and Packaging

How CI works: running it on your own GitHub fork, what each workflow and job checks and whether
it can fail your run, and how packages are built, versioned and install-tested. Read it when CI
fails in a way you don't understand, or before changing a workflow. The release workflow is in
\ref process-and-releases "Process and Releases", and the code-quality notes in
\ref architecture "Architecture and Conventions".

\tableofcontents

# Running CI on your own GitHub fork {#running-ci-on-your-own-github-fork}

SourceForge Mercurial is this project's canonical source — GitHub only exists here so pushes can
run the workflows in `.github/workflows/` as free, automatic CI before a change is sent upstream
as an Hg patch. There's no single shared XTrkCAD repo on GitHub for that; each developer points
Actions at a plain, empty repo they create under their own account. Throughout this guide (and in
`.github/README.md`), `$GITHUB_USER` stands for whichever GitHub username you're using this way —
substitute your own everywhere you see it, or just `export GITHUB_USER=yourname` so the commands
below work as written.

The two repositories name the release line differently: Hg `default` and git `%main` are the same
branch. This page describes the GitHub workflows, so it says `%main`; where it refers to Hg, it
says `default`.

1. Create a GitHub account if you don't already have one.
2. Create a new repository under your account — with the [`gh` CLI](https://cli.github.com/):
   ```sh
   gh repo create "$GITHUB_USER/XTrkCAD" --public --source=. --remote=github
   ```
   or via the web UI, then add the remote yourself:
   ```sh
   git remote add github "https://github.com/$GITHUB_USER/XTrkCAD.git"
   ```
3. Push a branch:
   ```sh
   git push github your-branch-name
   ```
   Actions is on by default for repos you own, so `.github/workflows/*.yml` starts running as
   soon as the push lands — no separate enable step.
4. Watch the run at `https://github.com/$GITHUB_USER/XTrkCAD/actions`, or with
   `gh run watch` if you have the `gh` CLI authenticated.

`release.yml`'s `package-docs` and release-packaging jobs only run automatically on pushes to
`%main` and on `v*.*.*` release tags (see that workflow's own `on:` block). They won't fire on
an arbitrary feature branch on your fork. That's expected: those jobs build release artifacts for
the project maintainer's own release process, not per-developer CI, so there's nothing to set up
for them here.

Pull-request CI never runs `release.yml`, so a change to that workflow, or to anything only its
packaging jobs exercise, isn't tested until it has already merged. To test it first, start the
workflow by hand on your branch:

```sh
gh workflow run release.yml --ref your-branch-name
```

This runs every packaging, install-test and report job against your branch without publishing
anything. Its inputs choose the platforms, reuse an earlier run's packages, or publish the
packages to a temporary prerelease named after the branch for someone to review; see
\ref release-workflow "release.yml".

# CI tooling overview {#ci-tooling-overview}

## Workflows at a glance {#ci-workflows-at-a-glance}

| Workflow | Runs on | Fails the run? |
|---|---|---|
| `ci-gtk3.yml` | push to `%main` or `test/**`, PR into `%main` (app paths), dispatch | yes: the gate |
| `ci-gtk3-preview.yml` | push to `%main` or `test/**`, PR into `%main` (app paths) | no, advisory |
| `ci-windows-msvc.yml` | push to `%main` or `test/**`, PR into `%main` (app paths), dispatch | no, advisory while MSVC is experimental |
| `codeql.yml` | push to `%main`, PR into `%main` (app paths), weekly (Monday) | yes |
| `release.yml` | push to `%main` (app paths), `v*.*.*` tag, dispatch | see \ref release-workflow "release.yml" |
| `docs.yml` | push to `%main` or `test/**`, PR into `%main`, when the developer guide changes; also called by `ci-gtk3.yml` | yes |
| `building-md.yml` | push to `%main` or `test/**`, PR into `%main`, when `building.md` (or the workflow) changes; dispatch | yes |
| `install-tests-only.yml` | an install-test script changes (PR into `%main`, `test/**`), dispatch | yes |
| `hg-sync-default.yml` | daily 10:23 UTC, dispatch | opens an issue instead |
| `gtk3-toolchain.yml`, `gtk3-qa-reports.yml`, `packages-linux.yml`, `packages-macos.yml`, `packages-windows.yml`, `install-tests.yml` | only when another workflow calls them | as the caller's jobs |

"App paths": the pushes and PRs of these five workflows only count when they change the app,
meaning a top-level file or something under `app/`, `CMake/`, `distribution/`, `docs/`,
`tools/` or `.github/`, but not the developer guide (`docs/doxygen/`), `docs/`'s Markdown and
Word files or a top-level Markdown file such as `CLAUDE.md`. A change only outside those runs
none of them. A change to the guide alone runs only `docs.yml`, which builds the guide in a
couple of minutes, and `building-md.yml` if it touches `building.md` (see below); `ci-gtk3.yml` calls `docs.yml` too, so a code change still builds the guide,
which also documents the source comments (\devissue{115}). `release.yml` keeps the guide in its list,
because it redeploys the guide to GitHub Pages: a guide-only merge to `%main` still runs it. The list is kept by hand
in all five files, so a new top-level directory goes into each; `ci-gtk3.yml`'s
`workflow-paths-check` job runs `tools/check-workflow-paths.sh`, which fails when the lists
differ. Tags, dispatches and CodeQL's weekly run don't look at paths.

### Doc files that CI reads {#ci-doc-inputs}

Some of the guide is a test input, not only text. `building.md`'s Windows section has one line
starting `pacman -S --needed $MINGW_PACKAGE_PREFIX`, and CI runs it as written, so a package that
MSYS2 renames or drops fails CI instead of leaving the guide wrong:

- `building-md.yml` runs it whenever `building.md` changes, in UCRT64 (the environment the
  guide recommends), on an updated MSYS2 with nothing installed beforehand, so the line itself
  installs every package. This is the check for an edit to the page, and it takes a few minutes.
- `regression-windows` (`ci-gtk3.yml`) runs it too, on every app change. Its packages are
  installed by then, so it only checks that the names still exist: this catches a rename in
  MSYS2 when nobody has touched the page.

`building.md` is left out of the app paths like the rest of the guide, so an edit to it runs
`docs.yml` and `building-md.yml`, not the whole CI (\devissue{120}; until then it stayed in the
app paths and every edit ran everything, \devissue{112}).

It is the only doc file a workflow reads today. A new check that reads one gets its own small
workflow with that file in its `paths:`, the way `building-md.yml` does, rather than putting the
file back into the app workflows' lists. `tools/check-workflow-paths.sh` keeps the five app lists
the same, but it can't tell that a workflow reads a doc file, so say so here as well.

A push to any other branch runs nothing, and neither does a PR into a branch other than `%main`,
e.g. a feature branch's PR into another feature branch. Run CI on such a branch by hand:
`gh workflow run ci-gtk3.yml --ref <branch>`. A `test/**` branch gets the full PR set without a
PR.

The main CI is `.github/workflows/ci-gtk3.yml` (`ci-gtk3-preview.yml`,
`codeql.yml`, `release.yml` and `hg-sync-default.yml` are separate workflows — see below). Read the workflow file
directly for exact command lines; this is a map of what each job checks and whether it can fail
your run, not a copy of it.

No job definition is kept as a hand-made copy of another, because copies drifted more than once.
The shared pieces:

- **`gtk3-toolchain.yml`** (a reusable workflow) holds the toolchain-sensitive build/test jobs:
  `c-tests-linux`, `c-tests-linux-clang`, `c-tests-arm64`, `regression-gtk3`,
  `c-tests-sanitizers`, `cppcheck`, `c-tests-macos` and `c-tests-windows`. `ci-gtk3.yml` calls it
  with the pinned runners and `ci-gtk3-preview.yml` with the next ones.
  `c-tests-windows` runs Debug and Release (`windows-build-types`), because packages are built as
  Release and the other test jobs as Debug. Without it, a Release-only failure first shows up in
  `release.yml`, after the merge. The preview run stays on Debug.
- **`gtk3-qa-reports.yml`** (a reusable workflow) holds the report-only analysis jobs. `ci-gtk3.yml`
  calls it for plain-text PR artifacts, `release.yml` for the published HTML reports, and
  `ci-gtk3-preview.yml` on the next Ubuntu (Linux only: `other-platforms: false` leaves out the
  macOS and Windows warnings jobs).
- **`packages-linux.yml`, `packages-macos.yml`, `packages-windows.yml`** and
  **`install-tests.yml`** (reusable workflows) hold the packaging and install-test jobs that
  `release.yml` calls; `install-tests-only.yml` reuses `install-tests.yml`. See
  \ref release-workflow "release.yml".
- **`.github/actions/`** holds composite actions for repeated steps: `apt-deps` (the Linux package
  list), `select-xcode`, `msys2-pin-gcc`, `setup-doxygen` and `setup-cmake`. Each pinned version
  is set once, as the action's default. `apt-deps` caches the downloaded `.deb` files, so a slow
  apt mirror doesn't use up a job's time limit. There's a cache per release, architecture and
  package list, with a new key each week. Only `main` saves them; other branches restore from
  `main`'s, and apt downloads whatever is missing.
- **`tools/cppcheck-gate.sh`** and **`tools/astyle-check.sh`** hold the two gate commands. Run
  them locally from the repository root.

A job from a reusable workflow shows in the checks list as `<caller job> / <job name>`, e.g.
`toolchain / c-tests-linux (ubuntu-24.04)` or `qa / clang-tidy`.

On `%main`, `hg-sync-default.yml` also mirrors SourceForge Hg `default` into git `%main` every
day. It diffs from the last synced Hg node, which is recorded as an `Hg-Node:` commit trailer,
or from a later `default` changeset when `%main` already has every change up to it. Work that
lands in git first reaches Hg only after its pull request merged, so no trailer can name its
changeset; for each file changed since the trailer, the workflow accepts the newer start if the
file matches Hg there or if Hg's diff for it reverse-applies to `%main`. It applies the result to a `test/upstream-default-*` branch. It runs `ci-gtk3.yml` there and
fast-forwards `%main` only if CI passes; a conflict or failure opens a GitHub issue instead.
It applies the diff file by file. Changes usually land in git first, so a file that already
matches Hg (its content on `%main` equals Hg's at the synced changeset), or whose Hg diff
reverse-applies to `%main` (a file with git-only hunks, such as a sync exception), is skipped and
listed in the commit message rather than patched; a file that doesn't apply is reported as a
conflict.
Its pushes use `GITHUB_TOKEN`, which never triggers push-event workflows, so it starts
`ci-gtk3.yml` through `workflow_dispatch`.

## Gating jobs (a failure here fails the run)

- **`doxygen`** (`docs.yml`) — builds this documentation with the pinned Doxygen 1.15.0 and `WARN_AS_ERROR`;
  any warning (a broken `\ref`, a stale `@param`, an unresolved anchor) fails the job.
- **`c-tests-linux`, `c-tests-arm64`, `c-tests-debian`, `c-tests-linux-clang`,
  `c-tests-macos`, `c-tests-windows`, `c-tests-sanitizers`, `c-tests-valgrind`** — build
  plus `ctest` across compilers (GCC, Clang, AppleClang, MinGW GCC), platforms, and architectures, plus ASan/UBSan and
  Valgrind runs (tests labelled `gtk-display` excluded from both — see
  \ref advanced-optional-local-checks "Regression tests and other local checks" on the
  \ref testing "Testing" page for why). All pass `-LE regression` so the demo
  regression suite (see `regression-gtk3` below) isn't picked up here too. `c-tests-debian` runs
  in `debian:bookworm` and `debian:trixie` containers on amd64 and arm64. The arm64 entries stand
  in for Raspberry Pi OS on a Pi 3/4/5, and Bookworm's older GCC 12, CMake 3.25 and GTK 3.24.38
  catch code that only builds on newer toolchains. A third, report-only entry (`continue-on-error`)
  runs Debian testing, `debian:forky`, on amd64: it has the libraries the next Debian and Ubuntu
  releases will, such as Mini-XML 4 (\devissue{99}), so a coming change shows before it
  reaches a runner we depend on. Its failures don't fail the run; look at them all the same.
- **`cmake-presets`, `cmake-presets-macos`, `cmake-presets-windows`** — run each platform's
  workflow preset from `CMakePresets.json` (configure, build, unit tests): `linux-debug`,
  `macos-debug` and `windows-debug`. The Linux job uses CMake 4.0.7, installed by `setup-cmake`,
  because the presets require CMake 4.0 or newer and pinning the oldest supported CMake means the
  file can't quietly start depending on a newer one. The macOS and Windows jobs use Homebrew's and
  MSYS2's CMake, which roll and are already 4.x. See \ref cmake-presets "CMake presets".
- **`regression-gtk3`** — replays the full demo suite (`RegressionTestAll()`, the `-T` flag) in
  one process via the `RegressionSuite` `ctest` target (see
  \ref advanced-optional-local-checks "Regression tests and other local checks" on the
  \ref testing "Testing" page for the full `XTRKCAD_REGRESSION_TESTING` writeup).
  Kept out of `c-tests-linux` rather than folded in, since its single-process playback takes
  minutes and would slow down that job's fast unit-test feedback loop.
- **`regression-gtk3-sanitizers`** — the same `regression-ci` tests as `regression-gtk3`, with the
  program built with ASan/UBSan (`-DXTRKCAD_SANITIZE=ON`, as in `c-tests-sanitizers`). Leak
  detection is off (`detect_leaks=0`), since GTK and GLib keep allocations to the end of the
  program. A UBSan error fails the test: `UBSAN_OPTIONS` sets `halt_on_error=1`, here and in
  `c-tests-sanitizers`. Without it UBSan only reports and carries on, and until 2026-11 its errors
  (32 at 10 places) passed CI. Closes the \sfbug{682} gap: `c-tests-sanitizers` leaves out the regression tests
  (`-LE regression`) and `regression-gtk3` isn't instrumented, so the combination that found
  \sfbug{675} and \sfbug{677}–\sfbug{680} had only happened when someone ran it locally — see the "Static tools and a
  live sanitizer run" bullet below. Until 2026-11 `XTRKCAD_SANITIZE` only instrumented the unit
  tests, so this job ran an uninstrumented program; once it covered the whole build, it found a
  stack overrun in `ReadText()` on every old-format `TEXT` line.
- **`cppcheck`** — cppcheck's default check set only, `--error-exitcode=1`
  (`tools/cppcheck-gate.sh`).
- **`astyle-check`** — AStyle 3.6.13 (built from source, pinned — an unpinned version once
  produced different formatting for identical input, \sfbug{638}) dry-run conformance to
  `app/lib/astylerc`, scoped to `app/bin`, `app/wlib`, `app/help`, and `app/tools`. Vendored code
  (`app/wlib/gtk3lib/wrapbox/` and the `app/tools/dirent.c`/`dirent.h` Win32 shim) and
  `unittest/` directories are
  excluded by design. The command, version and exclude list live in `tools/astyle-check.sh`;
  run it locally before pushing.
- **`preprocessor-switches-check`** — `tools/check-preprocessor-switches.py` fails on `#if 0`
  and on a `#if`, `#ifdef`, `#ifndef` or `#elif` that tests a symbol nothing defines, so the
  code under it is never compiled, or always is (\devissue{123}). Defined means a `#define`
  anywhere in the repository (commented out counts: that is how a switch is turned on by hand),
  a `#cmakedefine`, or a CMake compile definition; macros the compiler, platform or a library
  defines are listed in the script's `EXTERNAL`, with what defines them. Vendored code is left
  out. Debug output belongs in a `-d` log category instead (\ref testing "Testing"). Run it
  locally with `--list` to see every symbol tested and where it is defined.
- **`example-titles-check`** — `tools/check-example-titles.py` fails when a turnout or structure
  in an example layout has a title no parameter file of its scale has, or a turnout whose part's
  end points no longer match it, as Manage > Update Turnouts and Structures compares them
  (\devissue{84}). Known cases are in `tools/check-example-titles-exceptions.txt`, with the
  reason; one that matches nothing any more fails too. A `--self-test` step runs first. What to
  do when it fails: \ref parameter-part-rename "Renaming or reshaping a part".
- **`fuzz-getargs`** — a bounded-time libFuzzer regression run of the `fuzz_getargs` harness (not
  continuous fuzzing; catches regressions in previously-fixed `GetArgs()` bugs like \sfbug{645}).

## Report-only jobs (upload an artifact, never fail the run)

- **`cppcheck-deep`** — cppcheck's full check set, beyond the gating job's defaults.
- **`clang-tidy`** — a conservative `bugprone-*`/`performance-*`/`portability-*` check-set.
- **`codespell`** — scans comments, strings, and identifiers in `app/bin`, `app/wlib`,
  `app/help` and `app/tools` for common misspellings.
- **`astyle-check-macos`, `astyle-check-windows`** — compare each platform's from-source-built
  astyle output against Linux's, to catch astyle itself behaving differently per OS (not code
  formatting drift — that's what the gating `astyle-check` job is for). The Windows job checks out
  with `core.autocrlf` off, so astyle sees the same LF line endings as on Linux.
- **`compiler-warnings`, `compiler-warnings-macos`, `compiler-warnings-windows`** (in
  `gtk3-qa-reports.yml`, so they show as `qa / ...`) — capture `-Wall -Wextra` build output on
  Linux (GCC), macOS (AppleClang) and Windows (MSYS2 MINGW64 GCC). Each compiler sees code the
  others don't (platform-only branches) and reports different warnings, so all three are
  published as "Compiler warnings" pages on the GitHub Pages site; look there for current counts
  rather than in this guide. The macOS and Windows jobs are `continue-on-error`, so a runner
  problem doesn't hold up the Pages deploy; the site then says that report is missing.
- **`coverage`** — generates an lcov HTML report and uploads it as an artifact. A percentage is
  red below 65%, yellow from 65% and green from 90% (`genhtml_med_limit=65`; lcov's default is
  75). Vendored third-party code is left out of it: `app/cJSON` (upstream cJSON) and
  `app/wlib/gtk3lib/wrapbox` (EggWrapBox). Most of either is code we never call, and the parts
  we do call are measured through our own code.

**Crashes in the Linux regression jobs.** `regression-gtk3`, `regression-locale-de` and
`coverage` run `ctest` through `tools/ctest-with-backtraces.sh`: it turns core dumps on (core
size limit, and `kernel.core_pattern` into `$RUNNER_TEMP/cores` with `sudo`), runs the tests,
and prints a gdb backtrace of every core left behind, installing gdb only then. An intermittent
crash then shows where it happened in the job's log, without a rerun. The sanitizer and
valgrind jobs report crashes their own way and aren't wrapped.

## Toolchain preview (advisory)

`ci-gtk3.yml` pins its runner images and compilers (see \ref building "Building"'s
tool-version table), so an image update can't change tool versions under us.
`ci-gtk3-preview.yml` runs on the same triggers and calls the same two reusable workflows with
the next images:

- **Ubuntu 26.04** (`ubuntu-26.04`, `ubuntu-26.04-arm`): every Linux job in
  `gtk3-toolchain.yml`, plus the QA reports except coverage. Their plain-text artifacts carry a
  `-ubuntu2604` suffix, so newer cppcheck, clang-tidy and GCC findings can be compared before the
  pin moves.
- **Xcode 27** (`c-tests-macos` on GitHub's `xcode-27` preview image): the next AppleClang.
- **Windows 11 on ARM** (`c-tests-windows` on `windows-11-arm`, MSYS2 `CLANGARM64`): a platform
  we don't ship packages for yet.

A failure there doesn't block a merge, but it does need fixing or a ticket. When a preview is
consistently clean, move the pin forward by changing `ci-gtk3.yml`'s call (or the reusable
workflow's default input).

Every report-only job's findings land as a downloadable artifact on the workflow run's summary
page (Actions tab → the run → Artifacts); each job's own "Upload findings"/"Upload warning log"
step names it. **CodeQL** is a separate workflow (`codeql.yml`) — it runs on push/PR and a weekly
Monday cron, and its results show up in the repo's Security tab rather than as an artifact.

Five of these (`coverage`, `cppcheck-deep`, `clang-tidy`, `codespell`, and `compiler-warnings` with
its macOS and Windows variants) are additionally published as permanent, browsable HTML at
`$GITHUB_USER.github.io/XTrkCAD` (GitHub Pages' default project-page URL for whichever fork's
Actions is doing the deploying), redeployed on every push to
`%main` by `release.yml`'s `qa-reports` job. That job calls `gtk3-qa-reports.yml` with
`html: true`, so the published reports come from the same job definitions as the PR artifacts. The four plain-text
tools are formatted into grouped, linkable HTML by `tools/format-findings-report.sh` — see below.

### Reproducing a report locally

Each report is just a CMake/CTest build plus one external tool, runnable outside CI the same way
any other build is. The coverage job:

```sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DXTRKCAD_TESTING=ON \
    -DXTRKCAD_REGRESSION_LEVEL=full \
    -DCMAKE_C_FLAGS="--coverage" -DCMAKE_EXE_LINKER_FLAGS="--coverage"
cmake --build build
ctest --test-dir build --output-on-failure   # unit tests + full regression suite
lcov --capture --directory build --output-file build/coverage.info \
    --ignore-errors mismatch --rc branch_coverage=1
lcov --remove build/coverage.info '/usr/*' '*/build/*' '*/unittest/*' '*/tools/*' \
    '*/app/cJSON/*' '*/app/wlib/gtk3lib/wrapbox/*' \
    --output-file build/coverage-filtered.info --ignore-errors unused --rc branch_coverage=1
genhtml build/coverage-filtered.info --output-directory coverage-html --rc branch_coverage=1 \
    --rc genhtml_med_limit=65
```

`cppcheck-deep`/`clang-tidy`/`codespell` each run their own analysis command straight from
their job definition in `gtk3-qa-reports.yml` — copy the `run:` step verbatim,
it needs no CI-specific setup. `compiler-warnings` is just `cmake --build` with
`-DCMAKE_C_FLAGS="-Wall -Wextra -Wno-unused-parameter"` piped through `tee`. `clang-tidy`'s own
configure step passes `-DCMAKE_C_COMPILER=clang` (\sfbug{693}) — reproducing it locally needs `clang`
itself installed, not just the `clang-tidy` binary, or `CMAKE_C_COMPILER_ID` resolves to the
system default compiler and two of `PlatformSettings.cmake`'s Clang-conditional exemptions
silently stop applying.

Once you have a plain-text findings file (cppcheck/clang-tidy/compiler-warnings output, or
codespell's), turn it into the same grouped, GitHub-linked HTML the published site shows with
`tools/format-findings-report.sh`:

```sh
tools/format-findings-report.sh <input.txt> <output.html> "<title>" <bracketed|codespell> <blob-base-url> [source-root]
```

`bracketed` handles cppcheck/clang-tidy/compiler-warning lines ending in `[category]`;
`codespell` handles its `file:line: word ==> suggestion` shape instead. `<blob-base-url>` is
prepended to each finding's `file#Lline` to build its link — pass a real GitHub blob URL (e.g.
`https://github.com/$GITHUB_USER/XTrkCAD/blob/$(git rev-parse HEAD)/`) to get working links
against your own checkout, or omit meaningful linking entirely by passing any placeholder if you
just want the grouped local HTML view. Compilers print absolute paths, so pass the checkout's
root as `[source-root]` (`"$PWD"` from the repository root; in MSYS2, `"$(cygpath -m "$PWD")"`)
to make them repository-relative; it handles Windows paths written with `/` or `\`, whose
drive colon would otherwise keep the line from parsing. Identical findings are listed once: a
warning in a header otherwise repeats for every file that includes it. The `coverage` report doesn't go through this script — `genhtml`
already produces its own linked, per-line HTML.

The gating `cppcheck` job (default/error-only severity, distinct from the report-only
`cppcheck-deep` above) runs `tools/cppcheck-gate.sh`, which holds its scope and suppression list.
Run it from the repository root to reproduce the job:

```sh
tools/cppcheck-gate.sh
```

Results depend on the cppcheck version. CI uses Ubuntu 24.04's (see \ref building "Building and
Testing"'s tool-version table). The remaining gating jobs — `astyle-check`, the
`ctest` unit/regression suite, and `docs-doxygen` itself — are just this project's everyday
build/test/format loop rather than anything CI-specific, and are already documented in full on the
\ref building "Building" and \ref testing "Testing" pages and in the project's `CLAUDE.md` Code Formatting
section; nothing to add here beyond pointing at those.

## The warning-count ratchet

`PlatformSettings.cmake` promotes specific warning categories to `-Werror=` once a phase has
brought their count to zero for owned code, so a new PR can't silently reintroduce them. They are
listed once, in `XTRKCAD_RATCHET_WARNINGS` (and `XTRKCAD_RATCHET_WARNINGS_GNU` for GCC-only ones);
the GCC/Clang options for UNIX and MinGW come from `XTRKCAD_GNU_WARNING_OPTIONS`, and vendored
targets such as wrapbox turn the same list back into warnings with
`XTRKCAD_RATCHET_EXEMPT_OPTIONS`. To ratchet a new category, add it to the list:
`sign-compare`, `type-limits`, `absolute-value`, `unused-but-set-parameter`, and
`implicit-fallthrough` are gated on both GCC and Clang; `cast-function-type` stays GCC-only.
That last exception is deliberate, not an oversight: Clang's equivalent
`-Wcast-function-type-strict` sub-check additionally flags about a hundred instances (counted in 2026) of GLib/GTK's own
mandated generic-callback-cast idiom (`GCallback`, `GCompareFunc`, `G_DEFINE_TYPE`-generated code)
that aren't realistically fixable without abandoning GTK's own type-safety pattern — documented as
permanently-accepted non-ratchetable noise (\sfbug{662}) rather than ratcheted like the rest.
`implicit-fallthrough` reached universal (GCC+Clang) status the same way: 73 genuine sites were
standardized on `__attribute__((fallthrough))`, recognized identically by both compilers, before
the Clang-only guard was dropped (\sfbug{663}).

`incompatible-pointer-types` is an error on GCC and Clang, on every platform. Until
\devissue{52}–\devissue{54} it was suppressed, and fixing the sites turned up real bugs (a layer's frozen flag
written through the wrong type, an uninitialized result for an empty list, an icon from the
wrong set). To keep new code clean:

- **Define a callback with exactly the signature of its typedef.** A `paramChangeProc` takes
  `paramGroup_cp`; wlib's button and menu callbacks take `void *`, not `const void *`; list
  callbacks take `wIndex_t`. Don't cast a function to make it fit: a call through the wrong
  type is undefined behaviour, which Clang's `-fsanitize=function` (in the UBSan run) reports.
- **A helper that only reads a group, or writes through its controls, takes `paramGroup_cp`.**
  Writing through `pg->paramPtr` is allowed on a const group.
- **wlib control handles are all `struct control`** (`wControl_p`, `wButton_p`, `wList_p`, ...),
  so they pass to each other without casts.
- **Convert GTK and GLib types with their macros, not casts or nothing:** `GTK_WINDOW()`,
  `GTK_WIDGET()`, `GTK_TOGGLE_BUTTON()`, `G_OBJECT()`, and `G_CALLBACK()` for signal handlers.
  In debug GLib the widget macros also check the type at run time.
- **Give a pointer its real type** rather than casting it at each use (a file name is a
  `const char *`, an icon a `wIcon_p`).

The large-volume cppcheck/clang-tidy categories that Phase 13 sampled and decided *not* to
bulk-suppress (`variableScope`, `bugprone-narrowing-conversions`, and others) are deliberately
left visible in the `cppcheck-deep`/`clang-tidy` report-only artifacts instead — see
\ref code-quality-process-and-patterns "Code quality: process and patterns" on the Architecture
and Conventions page for why.

# Packaging and versioning {#packaging-and-versioning}

`ProgramVersion.cmake` defines `XTRKCAD_VERSION` from three plain numbers
(`XTRKCAD_MAJOR_VERSION.XTRKCAD_MINOR_VERSION.XTRKCAD_RELEASE_VERSION`, plus an optional
`XTRKCAD_VERSION_MODIFIER` suffix like `Dev`), then extends it with two
more layers so that different builds of the `default` branch can coexist on one machine instead of silently
overwriting each other.

## Per-version identity

`XTRKCAD_BIN` (`CMakeLists.txt`), set to `xtrkcad-${XTRKCAD_FILE_VERSION}`, is the single source of
truth for a build's on-disk identity: the installed binary name, the `.deb`/`.rpm`/NSIS package
name, the `.desktop` filename, the share/gettext-domain directory name, and (via the same
`XTRKCAD_VERSION` string reused in `app/bin/custom.c`) the runtime work/prefs directory. Before
this, all of those were the fixed literal `xtrkcad`/`xtrkcad-beta` on every branch, so installing
a GTK3 5.4.0 build over an existing GTK2 5.3.x install looked like an in-place upgrade to
the package manager and silently clobbered it. Embedding the version means two different point
releases now install and run side by side (\sfbug{673}).

That is what development builds want, but not releases: a new release should replace the
previous one. `XTRKCAD_VERSIONED_INSTALL` (\devissue{48}) drops the version from
`XTRKCAD_BIN` and the Windows install folder and registry key, giving plain `xtrkcad`. Its
default does that on tagged release builds only; see
\ref release-defaults "Defaults for Release" on the Process and Releases page.

## Dev-build hash suffix {#dev-build-hash-suffix}

Distinct point releases weren't the whole problem: every ordinary push to the `default` mainline
between tagged releases still carries the *same* `XTRKCAD_VERSION` (there's no version bump
per-commit), so successive dev builds would still collide with each other under the scheme above.
`ProgramVersion.cmake` closes that gap by appending a fourth, dot-separated component — a short
VCS hash of the checked-out commit, e.g. `5.4.0.8b67f185` — to any build that isn't the exact
commit a `v<version>` tag points at. The check works from either a git or an Hg checkout (detected
by the presence of `.git`/`.hg` under `CMAKE_SOURCE_DIR`), since this file is shared by both
source trees (see the \ref building "Building" page's note on SourceForge Hg vs. the GitHub
git mirror).

A tagged release build — `git tag v5.4.1 && git push origin v5.4.1`, see `release.yml`'s
`github-release` job — resolves to the plain three-part version, no hash, and installs under the
unversioned name `xtrkcad` (\ref release-defaults "Defaults for Release"). The release workflow is
otherwise unchanged: after tagging, bump `XTRKCAD_RELEASE_VERSION` (and `XTRKCAD_VERSION_MODIFIER`
if used) for the next dev cycle in the same commit or a prompt follow-up — every build after that
picks the hash suffix back up automatically, with no separate manual toggle needed per commit.

### Building with the hash in the file names

Every untagged dev build's *compiled-in* version string (About dialog, `--version` CLI output)
always carries a short VCS-hash fourth component, e.g. `5.4.0.8b67f185` — but by default its
*filename/install path* (binary name, work/prefs directory, package filenames) stays the plain
three-part version, so a new dev build just overwrites the previous one in place, matching what
a developer coming from the historic three-part version expects. Add
`-DXTRKCAD_APPEND_SRC_HASH=ON` to also give the filename/install path its own hash, so successive
dev builds of the same nominal version can install side by side instead of colliding — this is
what CI does automatically (\sfbug{712}; see `ProgramVersion.cmake` for the full
`XTRKCAD_VERSION`/`XTRKCAD_FILE_VERSION` split). A tagged release build is unaffected either
way — both variables drop the hash and stay the plain three-part version. Whether the version
is part of the install name at all is a separate switch; see
\ref release-defaults "Defaults for Release".

```sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DXTRKCAD_TESTING=ON -DXTRKCAD_APPEND_SRC_HASH=ON
cmake --build build
```

**To build one specific past commit:** check out the exact commit first, *then* explicitly
reconfigure — don't rely on `cmake --build` alone to notice the checkout, since CMake only
re-runs its configure step when a file it tracks (`CMakeLists.txt`, `ProgramVersion.cmake`)
actually changed on disk, so switching commits that don't touch those files leaves the
*previous* commit's hash silently baked into the build.

```sh
git checkout <commit-hash>                       # or: hg update -r <commit-hash>
cmake -B build -S . -DXTRKCAD_APPEND_SRC_HASH=ON  # force the reconfigure
cmake --build build
```

## Linux packages and install tests {#package-install-tests}

`release.yml` builds one Linux package per supported release, each on that release, all for
amd64 and arm64:

- `.deb`: `package-linux-ubuntu` on Ubuntu 24.04 and 26.04 runners, `package-linux-debian` in
  `debian:bookworm` and `debian:trixie` containers;
- `.rpm`: `package-linux-fedora` in `fedora:44` and `fedora:45` containers.

The file name ends in the release (`-ubuntu2404.deb`, `-ubuntu2604.deb`, `-debian12.deb`,
`-debian13.deb`, `-fedora44.rpm`, `-fedora45.rpm`), because a package built on one release
declares that release's library package names or sonames and usually won't install on another.
A 24.04 `.deb` doesn't install on 26.04, for example: it depends on `libzip4t64` and 26.04 only
has `libzip5` (\devissue{37}). The RPM used to be built on Ubuntu and required
`libzip.so.4`, which no Fedora release has (\devissue{38}). The Ubuntu 24.04 amd64 job also builds the
STGZ installer and the source archives.

The Fedora containers run with `--privileged`. Fedora's gdk-pixbuf loads images through
glycin, which runs each image loader in a `bwrap` sandbox; `bwrap` can't create its namespaces
in an unprivileged container, so the loader dies and GTK aborts on its first icon. That's a
property of the container, not of a real Fedora system.

The `install-test-linux` jobs then install each package in a fresh container of the release
it's for, with that release's own `apt-get` or `dnf`, and run `tools/package-install-test.sh`.
The script checks that:

- the package installs, so every dependency it declares exists on that release;
- the binary is on `PATH`, all its libraries resolve, and `-V` prints the version in the
  package file name;
- the data directory the program computes (`../share/<binary name>` next to the binary, see
  `wGetAppLibDir()`) holds `params`, `demos`, `examples` and the help HTML;
- the installed binary plays the `dmintro` and `dmstrtrk` demos from the installed data under
  Xvfb, with an empty `HOME`;
- Help opens the installed help pages: a fake browser registered in that `HOME` records what
  `tools/package-install-test-help.xtr` opens with the `HELP` playback command, and each topic
  must arrive as `<data directory>/html/<topic>.html` (\devissue{58}, see
  \ref help-testing);
- the menu entry (`share/applications/<binary name>.desktop`, which must pass
  `desktop-file-validate`), the icons (`share/icons/hicolor`) and the MIME type
  (`share/mime/packages`) are installed system-wide, and the distribution's triggers have
  registered them: `application/x-xtrkcad` is in the MIME database and `mimeinfo.cache` maps it
  to the `.desktop` file;
- the package removes cleanly, desktop files included.

The packages have no maintainer scripts. The distribution's own triggers (desktop-file-utils,
shared-mime-info, the icon cache) register the files for every user, so a package installed
from a GUI installer or a root shell gets a menu entry too. Each file carries the binary name,
so several versioned builds can be installed side by side, and a release (plain `xtrkcad`)
upgrades the previous one.

The install tests don't hold back `latest-main`: a failure shows on the run, and the packages
are published anyway. A release is different: `github-release` needs every install test, so no
release is drafted from a package that failed one (\devissue{48}). To run the same
test locally, mount the
package and the script into a container of the target release (add `--privileged` for Fedora,
and for Ubuntu 26.04 under rootless podman, whose gdk-pixbuf also uses glycin):

```sh
podman run --rm -v "$PWD:/src:ro,z" ubuntu:26.04 \
    sh /src/tools/package-install-test.sh /src/xtrkcad-setup-5.4.0-1.x86_64-ubuntu2604.deb
```

## Windows install test {#package-install-test-windows}

Background on Windows' run-time differences and the ZIP's layout: \ref windows.

The Windows packages are the ZIPs from `package-windows`, one per MSYS2 environment (UCRT64,
the standard one, and MINGW64, \ref windows-package). MSYS2 deprecates MINGW64, but it is still
built until after 5.4.0 (\devissue{34}, \devissue{121}), so every `setup-msys2` step that can run it
passes `suppress-deprecation-warnings: msystem-mingw64` to keep that warning out of the run
annotations. Drop the input together with MINGW64. Users install one by unpacking it anywhere. The
`install-test-windows` job runs once per variant: `tools/package-install-test-windows.ps1` on a
fresh `windows-2025` runner. The script unpacks the ZIP into a directory whose name contains a
space and runs the program with only the Windows system directories on `PATH`. Without that,
a DLL the package forgot could still be found in the runner's MSYS2, Git or Perl. It checks
that:

- there's exactly one `bin\xtrkcad-<version>.exe`, and it starts: a missing DLL shows as exit
  code `0xC0000135`;
- `/V` prints the version in the ZIP's name. On Windows, options start with `/`
  (`app/wlib/gtk3lib/win32/getopt.c`), and a `-V` would be opened as a layout file;
- `share\<binary name>` holds `params`, `demos`, `examples` and the help HTML;
- the program plays the `dmintro` and `dmstrtrk` demos from the unpacked data. On Windows the
  log goes to a file rather than stdout (`lprintf.c`), so the script passes `/l` and reads
  `Regression Tests Pass` from it;
- Help opens the installed help pages (\devissue{58}, see \ref help-testing). A fake
  `.html` handler, a `.cmd` file registered under `HKCU\Software\Classes`, records what
  `ShellExecute()` gives it. The runner has a `UserChoice` default for `.html` (Edge's
  `MSEdgeHTM`), which wins over that registration and which Windows won't let a script remove,
  so in CI the script also registers the fake under `HKCU\Software\Classes\MSEdgeHTM`: HKCU's
  open command for a ProgId wins over HKLM's. It removes both afterwards, and on a developer's
  machine it leaves the `UserChoice` ProgId alone;
- it warns when running the program writes into its install directory, which is read-only
  under `Program Files`.

`package-windows` builds the ZIP by installing to a staging directory and copying in the GTK3
runtime: pixbuf loaders, GSettings schemas, the hicolor icon theme, and every DLL from its MSYS2
environment that `ntldd -R` finds for the binary and the loaders. Before this test existed, that copy failed
without anyone noticing (`xargs` dropped the backslashes in `ntldd`'s Windows paths, and
`|| true` hid the errors), so no ZIP had ever shipped a DLL. The step now fails on any error.

Every run of the program has a timeout, because a modal dialog (an unknown option, a missing
file) would otherwise hang the job. Like the Linux tests, it gates a release but not `latest-main`.
To run it on a Windows
machine:

```powershell
pwsh tools/package-install-test-windows.ps1 xtrkcad-5.4.0-windows-x64.zip
```

## Windows installer test {#package-install-test-nsis}

When the NSIS installers are built (pushes to `%main`, version tags, or `include_nsis`), the
`install-test-windows-nsis` job runs once per variant: `tools/package-install-test-nsis.ps1` on a fresh
`windows-2025` runner. It does what a user does with the installer and checks the result:

- it installs silently (`/S`) into the default folder, which must be under `Program Files`,
  and leaves exactly one `XTrkCAD` uninstall entry in the registry;
- `tools/package-install-test-windows.ps1 -InstallDir` runs all of the ZIP test's checks on the
  installed tree, with the version taken from the installer's name;
- every Start menu shortcut points at a file that exists, and one starts the installed binary;
- `.xtc` and `.xtce` open with the installed binary;
- installing again over the first install, the upgrade path, answers yes to "uninstall the old
  version first" and leaves one uninstall entry and one binary;
- uninstalling removes every file, the uninstall entry, the Start menu folder and the file
  association.

The installer needs administrator rights, which a GitHub runner has. On your own machine, run it
from an administrator PowerShell on a system with no XTrackCAD installed through the installer:

```powershell
pwsh tools/package-install-test-nsis.ps1 xtrkcad-setup-5.4.0-x64.exe
```

Like the other install tests it gates a release (`github-release` needs it) but not
`latest-main`, which has no installer.

## macOS install test {#package-install-test-macos}

Background on the macOS package and on debugging there: \ref macos.

The macOS package is a Homebrew-dependent `.tar.gz` per architecture, with the binary linked
against Homebrew's GTK3 by absolute path. The `install-test-macos` jobs follow its
`README-INSTALL.txt` on fresh `macos-26` (arm64) and `macos-26-intel` (x86_64) runners with
`tools/package-install-test-macos.sh`: `brew install` the prerequisites, unpack the archive into
a directory whose name contains a space, and start the binary by its full path from `$HOME`. It
checks that:

- there's exactly one `bin/xtrkcad-<version>`, and every library it links (`otool -L`) exists;
- `README-INSTALL.txt` names that binary;
- `-V` prints the version in the archive's name;
- `share/<binary name>` holds `params`, `demos`, `examples` and the help HTML;
- the program plays the `dmintro` and `dmstrtrk` demos from the unpacked data, with an empty
  `HOME`;
- Help opens: on CI, Safari starts and shows the last help topic's page (see
  \ref help-testing).

The x86_64 job may fail without failing the run, and its test step stops after 90 minutes: Homebrew no
longer has Intel bottles, so its `brew install` compiles from source, and its package may be
missing (\ref macos-package).

Starting from `$HOME` matters: the program has to find its data from its own location. Before
\devissue{43}, macOS looked for it relative to the current directory. macOS has no
`timeout(1)`, so the script bounds each run with a `perl` alarm. Like the Linux tests, the
jobs gate a release but not `latest-main`. To run it on a Mac:

```sh
sh tools/package-install-test-macos.sh xtrkcad-5.4.0-macos-arm64.tar.gz
```

