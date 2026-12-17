# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

**Since 2026-10-20 there is one development line.** Upstream (Martin Fischer) merged
`GTK3V2MAIN` into Hg `default` at r7748 ("Make GTK3 branch the default") and closed
`GTK3V2MAIN` at r7749. Git followed: `main` is the GTK3 line (PR #240), and the last GTK2 state of
`main` is the `gtk2-final` tag. GTK2 is no longer our concern, in CI or anywhere else (user,
2026-10-20). Hg `v5.3.1` is Martin's GTK2 hotfix branch. Anything below that still says
`GTK3V2MAIN` is history, not a branch to use.

## Session startup — SSH agent check

The SourceForge Hg remote (`hg.code.sf.net`) requires the passphrase-protected key
`~/.ssh/id_ed25519`. Non-interactive SSH (any `hg pull`/`push` run by Claude) cannot supply the
passphrase, so the key must already be loaded in the user's `ssh-agent`. Check at the start of
every session by comparing fingerprints — `ssh-add -l` prints each loaded key's *comment* field
(which may not be the filename; e.g. this key's comment is the user's email, not `id_ed25519`), so
grepping for the filename string gives a false "NOT LOADED":

```sh
ssh-add -l | grep -qF "$(ssh-keygen -lf ~/.ssh/id_ed25519.pub | awk '{print $2}')" || echo "NOT LOADED"
```

If not loaded, ask the user to run (via `!` so it's interactive and can prompt for the
passphrase): `ssh-add ~/.ssh/id_ed25519`. Don't attempt `hg pull`/`push` against the SF remote
until this succeeds — it will otherwise fail with `Permission denied (publickey,keyboard-interactive)`,
which looks like an SF-side credential problem but usually isn't (incident 2026-07-11).

## Session startup — upstream sync check

**At the start of every session**, do a live, read-only check against SF:

```sh
hg -R /home/abyrne/XTrkCAD/xtrkcad-hg incoming -b default \
    --template '{rev}:{node|short} {branch} {author|person}: {desc|firstline}\n'
```

(Exit code 1 with "no changes found" means nothing pending — that's success, not an error. Use
`-b BRANCH`, not a `-r "branch(...)"` revset — `hg incoming -r` resolves its argument against the
*remote* peer, which doesn't support revset function syntax and aborts with
`abort: unknown revision`; confirmed 2026-08-29.) Leave out `-b` to also see other contributors'
topic branches (e.g. Martin's `fix-…-gtk3`), which is useful context but not something to sync.

**`incoming` can't see a working copy that was pulled but never updated.** It only lists
changesets the repo doesn't have yet. Confirmed 2026-10-05 and again 2026-10-20 (`xtrkcad-hg` sat
on old GTK2 r7675 with 1368 pulled changesets pending). Also check the working copy is at the
`default` tip:

```sh
H=/home/abyrne/XTrkCAD/xtrkcad-hg
hg -R $H summary | head -3        # branch: must be default unless you're on a topic branch on purpose
[ "$(hg -R $H id -i -r default)" = "$(hg -R $H id -i)" ] || echo "WORKING COPY NOT AT default TIP (or has uncommitted changes)"
```

If it's behind and `hg -R $H status` is clean, `hg -R $H pull && hg -R $H update default`.

**Hg `default` → git `main` is synced on GitHub, not locally.**
`.github/workflows/hg-sync-default.yml` runs daily at 10:23 UTC. It clones Hg `default`
anonymously from SF's read-only URL and diffs from the last synced node, which is the newest
`Hg-Node:` commit trailer on `main` (PR #240's merge commit carries r7752). Our git-first work
can't carry a trailer, since its Hg changeset doesn't exist yet when the PR merges. So the
workflow moves the start to the newest later `default` changeset whose changes `main` already
has: each changed file matches Hg there, or Hg's diff for it reverse-applies to `main`. Without
that, r7813–r7824 were re-diffed and collided with Martin's edits to the same files (#278,
2026-10-26). It applies the diff
to a `test/upstream-default-*` branch and runs `ci-gtk3.yml` there. If CI passes, it
fast-forwards `main`, runs `main`'s CI, and deletes the test branch together with its runs. If
a file's change is already on `main` (our git-first changes, once they land in Hg), it's skipped
and listed in the sync commit. If the rest won't apply, CI fails, or `main` moved in the
meantime, it opens a GitHub issue titled
`Hg sync (default): …` and leaves `main` alone. At session start, run
`gh issue list --repo adbyrne/XTrkCAD --search "Hg sync in:title"`. A `default` hit from the
`incoming` check above is something the workflow will pick up, not local work. Run it by hand
with `gh workflow run hg-sync-default.yml`; for testing, the inputs are `dry_run`, `promote`,
`from_node`, `to_node`, and `target_branch` (a scratch branch instead of `main`).

**The local `xtrkcad-sf-sync` timer is retired** (disabled 2026-10-20; script and units removed 2026-11-23). It only handled
`GTK3V2MAIN`, which no longer exists. `.claude/sf-sync-pending` is no longer written; ignore it.

### When the sync workflow opens an issue

The usual cause is an upstream change colliding with a git-only file or hunk (astyle fixes, held
features). Check first that the difference really is git-only and not a change that never reached
Hg. The dev guide's CI pages (`advanced.md`, `building.md`, `testing.md`) are not git-only: they describe the
workflows, which are in Hg too, so their changes go to Hg like any other. Listing them as git-only
in the sync exceptions hid a gap and caused the 2026-10-22 sync failure (#251, fixed in r7780).
Handle it by hand:

```sh
hg -R xtrkcad-hg pull && hg -R xtrkcad-hg update default
hg -R xtrkcad-hg diff --git -r <last-synced-node> -r default \
    > .claude/patches/upstream-default-r<A>-r<B>.diff
git -C xtrkcad-git checkout -b test/upstream-default-YYYY-MM-DD origin/main
git -C xtrkcad-git apply --reject ../.claude/patches/upstream-default-r<A>-r<B>.diff
```

Use `--reject`, not `--3way`. Hg diffs don't carry git blob IDs, so `--3way` always fails with
"repository lacks the necessary blob" and falls back anyway. Resolve each `*.rej` hunk by hand,
keep any git-only change it collides with, and end the commit message with an
`Hg-Node: <full node>` trailer so the workflow resumes from there. Open the PR with
`--base main`.

**A clean Hg build doesn't prove the git branch builds.** Git can carry git-only code that an
upstream API change breaks even though Hg compiles fine. This happened 2026-10-05
(`PDO_DLGRESIZE` removed) and 2026-10-18 (`F_BLOCK` removed). Before pushing, build in a scratch
dir and run `tools/astyle-check.sh`, the same script as `ci-gtk3.yml`'s `astyle-check` gate:

```sh
cmake -B <scratch>/build-git -S xtrkcad-git -G Ninja -DCMAKE_BUILD_TYPE=Debug -DXTRKCAD_TESTING=ON
cmake --build <scratch>/build-git -- -k 0
ctest --test-dir <scratch>/build-git -LE regression
(cd xtrkcad-git && tools/astyle-check.sh)
```

### Verify the git tree actually matches Hg before declaring a sync done

**Never update `bug-tracker.md`'s "Hg Branches" table to `✅ rNNNN — synced` because a diff
applied cleanly.** A clean `git apply` only proves *that patch's* hunks landed. It says nothing
about files a *previous* sync failed to bring forward (2026-07-09 incident: git fell behind Hg for
weeks while the tracker claimed full sync). Run the verification script:

```sh
xtrkcad-verify-sync xtrkcad-hg default xtrkcad-git main          # the defaults; can be omitted
xtrkcad-verify-sync xtrkcad-hg "" xtrkcad-git feature-layergroups-jsonnote   # a feature branch
```

**Never pass bare `tip` as the Hg revision.** In a multi-branch Hg repo `tip` is the newest
changeset repo-wide, which can be another contributor's branch (`KensTest` inflated a 2026-08-14
check to 375 bogus differences). The script maps git `main` to Hg `default`, and any other git
ref to the Hg branch of the same name or that name plus `-gtk3` (Hg topic branches still carry
the suffix). It refuses to compare across a branch mismatch. It also diffs the **local** git ref,
so fast-forward it first (`git -C xtrkcad-git pull --ff-only`).

It archives both trees and diffs the **whole tree** (since 2026-10-19; `--app-only` gives the old
`app/`-only scope), labelling each entry `differs`, `hg-only` or `git-only`. Results are filtered
against `.claude/sync-exceptions-<git-ref>.txt` if it exists, otherwise
`.claude/sync-exceptions.txt` (used for `main` and feature branches; the old GTK2 list is
archived as `sync-exceptions-gtk2-final.txt.archived`). Entries are paths or bash patterns
(`.github/*`). The script also lists exceptions that matched nothing; remove those unless the
exceptions file's comment says the entry only applies to some refs. `PASS` means the git tree is
byte-for-byte identical to Hg except for documented, deliberate exceptions — only then is it safe
to write the `✅ rNNNN` line. On `FAIL`, reconcile the listed files, or, if the difference is
genuinely intentional and permanent, add it to the exceptions file with a reason comment.
Categorize file by file with `hg log -r "file('path')"` vs `git log -- path` (compare dates and
authors, not just presence of a diff) rather than assuming every FAIL entry needs action.

### Notes
- Test branches are for integration testing only — do **not** merge into `main` until CI is
  green and the changes are reviewed.
- **Merging into git `main` triggers `release.yml`**, which republishes the `latest-main`
  prerelease packages and redeploys GitHub Pages. PR CI never runs `release.yml`, so check that
  the post-merge Release run finishes green. Its packaging jobs use rolling OS packages that can
  break with no change on our side (2026-10-05: MSYS2 doxygen 1.18.0-3 crashed
  `package-windows`, so 1.16.1-4 was pinned; 2026-11-22 that pin broke too, as it links
  `libLLVM-22.dll` and MSYS2 moved to LLVM 23, so it's unpinned again: don't pin MSYS2
  packages that link LLVM). Since #294 `release.yml` only orchestrates:
  the packaging is in `packages-linux.yml`, `packages-macos.yml` and `packages-windows.yml`, the
  install tests in `install-tests.yml` (called once per platform). When a PR changes any of
  them, validate it before merging with `gh workflow run release.yml --ref <branch>`, and with a
  trial tag (`v5.4.0-testN`, delete the draft and tag after) if it touches the tag-only jobs. A
  change to a `tools/package-install-test*` script is tested on the PR by
  `install-tests-only.yml`, against the newest `main` packages. Any workflow change also
  needs a matching dev-guide update (`docs/doxygen/advanced.md`, or `building.md`, `testing.md`,
  `process.md` for what they cover).

---

## Project Layout (`/home/abyrne/XTrkCAD/`)

```
.claude/                   Development working files — plans, notes, patches, sync exceptions (not committed)
docs/                      Project documentation not required in any repo
xtrkcad-hg/                Hg working copy — default branch (GTK3) and our topic branches, remote = SourceForge
xtrkcad-git/               Git repo — main branch (GTK3), pushed to github.com/adbyrne/XTrkCAD
build/                     Out-of-source CMake build (source: xtrkcad-hg)
build-install/             RelWithDebInfo build for the local install in ~/.local (see Build)
CLAUDE.md                  This file — also committed into xtrkcad-git (main)
```

The retired GTK3V2MAIN copies (`xtrkcad-hg-gtk3v2main/`, the `xtrkcad-git-gtk3/` worktree and
`build-gtk3v2main/`) were deleted 2026-10-21 with the user's OK, after the held features reached
Hg `default`. The frozen git `GTK3V2MAIN` branch was deleted from GitHub 2026-11-25 (user); its last commit, c566664e, is in `main`.

## SourceForge / Mercurial remote

`xtrkcad-hg` pushes via SSH. The HTTP endpoint returns 400 errors and is not used.

- **SourceForge username**: `adbyrne1905`
- **SSH key**: `~/.ssh/id_ed25519` (registered at SF Account → SSH Settings)
- `xtrkcad-hg` remote: `ssh://adbyrne1905@hg.code.sf.net/p/xtrkcad-fork/xtrkcad`

Push sequence:
```sh
hg -R xtrkcad-hg pull                          # pick up upstream SF changes first
hg -R xtrkcad-hg merge && hg -R xtrkcad-hg commit -m "merge: ..."   # if needed
hg -R xtrkcad-hg push -b <branch>              # always scope with -b; bare push sends every local branch
```

## Hg development process (adopted 2026-10-05)

Follows Martin Fischer's *Development Process Specification* (dev guide page
`docs/doxygen/development-process.md`, `\page development-process`).

**Tracking — where an issue gets written down:**
- **SF "Development Issues" tracker** (`https://sourceforge.net/p/xtrkcad-fork/gtk3issues/`,
  REST mount point `gtk3issues`): **every new ticket we create goes here**, whether it's a
  feature, a bug we found, or a broad-impact fix. It's only visible to signed-in project members,
  so anonymous REST calls and the public tool list don't show it.
  `~/.config/xtrkcad-dev/sf-ticket.py` hardcodes `TRACKER = "bugs"`; override it when creating
  tickets (see the SF API memory).
- SF `bugs` tracker: **user-submitted bugs only**. Don't file our own tickets there.
- SF `feature-requests` tracker: user-submitted ideas, not ours.
- **Follow the ticket's discussion** (2026-12-17, after Martin's objection to #130 was missed
  for a day). When we create a ticket or start work on one, make sure we're subscribed: the
  envelope icon by the ticket title is `active` when subscribed (Chrome; the REST API has no
  subscribe call), and `https://sourceforge.net/auth/subscriptions/` lists the tickets and the
  tracker-wide "Development Issues / Everything" subscription. Before the Hg push to `default`
  and before closing, read the ticket's thread (REST `discussion_thread_url`) and check the dev
  ML for a topic on it; any objection goes to the user before pushing.
- Problems found while developing a feature are fixed on its branch without a ticket. Review
  requests, and fixes we're unsure of, go to the **dev mailing list** (drafts in
  `.claude/devml-drafts/`).

**Branches** (`default` is the release branch for 5.4.0):
- **Localized fix** (one or a few places — missing init, small logic fix): commit directly on
  `default`, no branch.
- **Broad-impact fix** (wider implications, e.g. a FormAPI change): `fix-<NNN>-<desc>-gtk3`.
- **Feature**: `feature-<NNN>-<desc>-gtk3`, branched from `default`; every commit for the
  feature stays on it until it's verified complete.
- Housekeeping: `chore-<desc>-gtk3`.
- `<NNN>` is the Development Issues ticket number when one exists (file it first); leave it out
  otherwise. The `-gtk3` suffix stays: Martin still uses it after the switch
  (`fix-toolbar-button-reset-gtk3`, 2026-10-20). Git branch names drop it.
- Once verified, **we merge the branch into `default` ourselves, then close it**
  (`hg update <branch> && hg commit --close-branch -m "close <branch>"`), then push. Exception:
  if we're unsure of a fix, ask for review on the dev mailing list before merging.

**Unchanged:** git first — git PR, CI green, PR merged, and only then commit/merge in Hg and push
to SF (`hg push -b <branch>`). Holds the user sets explicitly (e.g. the Layer Groups / JSON Note
dev-ML review hold) stay in force until the user lifts them.

**Layer Groups / JSON Note merged (2026-10-21):** Martin approved (dev ML #4489). Git PR #241
merged into `main`; Hg `feature-layergroups-jsonnote-gtk3` merged into `default` at r7775 and
closed at r7776, pushed to SF. The dev-review hold on them is lifted. Martin's Development
Process page reached Hg `default` in r7777 (git PR #248).

## Build

Requires CMake ≥ 3.20, GTK+ 3.0 (`gtk3-devel`) and `rsvg-convert` (replaces Inkscape for
SVG→PNG; no D-Bus needed). Out-of-source builds are mandatory.

```sh
cmake -B build -S xtrkcad-hg -G Ninja -DCMAKE_BUILD_TYPE=Debug -DXTRKCAD_TESTING=ON -DXTRKCAD_APPEND_SRC_HASH=ON
cmake --build build
```

With CMake 4.0+, `CMakePresets.json` (SF #626) covers the standard configurations:
`cmake --workflow --preset linux-debug` configures, builds and runs the unit tests in
`<source>/build/linux-debug/`. It's for in-tree work; the commands above, with their
out-of-tree `build/` and `-DXTRKCAD_APPEND_SRC_HASH=ON`, stay the way to build here. CI's
`cmake-presets` jobs run the Linux (pinned CMake 4.0.7), macOS and Windows workflows.

**Local install (end of each session, user 2026-10-28):** after the final Hg push and a
verify-sync PASS, install Hg `default` into `~/.local`, so the program you use matches what was
pushed. Skip it when no app code changed (`~/.local/bin/xtrkcad -V` already shows
`hg -R xtrkcad-hg id -i -r default`). The version option is `-V`; there is no `--version`, which
opens the GUI with an "Unrecognized Option" dialog instead.

```sh
cmake -B build-install -S xtrkcad-hg -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DXTRKCAD_TESTING=ON -DXTRKCAD_APPEND_SRC_HASH=OFF -DCMAKE_INSTALL_PREFIX=$HOME/.local
cmake --build build-install && ctest --test-dir build-install -LE regression
cmake --install build-install && ~/.local/bin/xtrkcad -V
```

The hash stays OFF here so each install overwrites the same `xtrkcad-5.4.0`; reconfigure every
time (the `cmake -B` line) so the version hash is current.

Changing the CMake files: set each value once, platform differences in a target as generator
expressions (`XTRKCAD_IF_WINDOWS`/`_UNIX`/`_MACOS`/`_MSVC` from `PlatformSettings.cmake`), and
compare `ninja -t commands` before and after (dev guide `architecture.md`, "Changing the CMake files").

Useful CMake options:
- `-DXTRKCAD_TESTING=ON` — build unit tests (auto-enabled when CMocka is found)
- `-DXTRKCAD_USE_DOXYGEN=ON` — generate Doxygen internals docs
- `-DXTRKCAD_CREATE_SVG=1` — SVG export (requires MiniXML; found automatically)
- `-DXTRKCAD_APPEND_SRC_HASH=ON` — also give untagged dev builds' *filenames/install paths*
  (binary name, work/prefs dir, packages) their own short VCS hash, instead of each new dev
  build overwriting the previous one in place. (The internal/compiled-in version string always
  carries the hash regardless of this flag — see the Version section's "dev-build hash suffix"
  note.) Defaults OFF (matches the historic single-overwriting dev install) except under CI,
  where it defaults ON automatically. Always pass it explicitly for local builds, as shown above.
- `-DXTRKCAD_VERSIONED_INSTALL=AUTO|ON|OFF` — whether the version is in the install name at all
  (`xtrkcad-5.4.0` vs plain `xtrkcad`). `AUTO` (default) is OFF on a tagged release, so a new
  release replaces the previous install, and ON otherwise (Development Issues #48; dev guide
  "Defaults for Release").

## Tests

Unit tests use [CMocka](https://cmocka.org/). Test sources: `app/bin/unittest/` and
`app/dynstring/unittest/`. How to write one (stubs, test files, a teardown that frees everything
for the leak check) is in the dev guide's `unit-tests.md`. A test linking code with `#ifdef UTFCONVERT`
(Windows only) needs no-op `Convert2UTF8()`/`ConvertUTF8ToSystem()` stubs; check with `-DUTFCONVERT` (#112). Count the tests in a `full`-level build
dir, not from memory: `ctest -N | tail -1` (all), `ctest -N -LE regression | tail -1` (outside
`regression`), `ctest -N -L regression-critical | tail -1` (with `poppler-utils` installed; the
`RegressionExport.*` tests need it).
Regression tests have levels (`-DXTRKCAD_REGRESSION_LEVEL=critical|ci|full`, `RegressionTests.cmake`):
a local build defaults to `critical`, CI to `full`. Serial `ctest` here (reference only): critical ~7.5 min,
ci ~17.5, full ~34 (run it in the background), a full LSan run ~58 min and 1.6 GB; ratios in `testing.md`. Configure scratch builds with `full` before claiming a full pass. Windows and macOS
run `critical` on PRs and `ci` on `main`; `regression-windows` runs in both MSYS2 MINGW64 and UCRT64.

Run new load, save or parse code under ASan too (`-DXTRKCAD_SANITIZE=ON`, clang; it builds the program
too, so run regression tests with `ASAN_OPTIONS=detect_leaks=0`, GTK's allocations count as leaks). Its fill pattern
exposes uninitialised values that a normal build sees as 0: that's how the `ReadJoint()` bug showed
up (Development Issues #67). For a leak sweep with `detect_leaks=1`, the dev guide's "Leak reports
that are expected" (`testing.md`) lists the memory kept until exit that LSan reports in every
process. Regression tests besides the demos:
- `RegressionCompare.*`: the demo check itself has to detect a wrong segment and an extra track.
- `RegressionRoundTrip.*`: `-T<layout>.xtc` loads, saves, reloads and saves each example, `.xtc` and
  `.xtce`.
- `RegressionDescribe.*`: `-Tdescribe:<layout>` opens Properties on every object and presses Done;
  nothing may change or start an Undo step. The five largest layouts are `regression` only.
- `RegressionUndo.*`: `-Tundo:<demo>` undoes and redoes each demo's last steps (at most 10) and compares
  the layout each time; tracks are compared renumbered, as Redo renumbers them.
- `RegressionCheckpoint.*`: `-Tcheckpoint:<layout>` writes, backs up and restores a checkpoint; a failed
  or cancelled save or Open must keep it, a `.xtce` whose archive can't be moved into place included.
- `RegressionSave.objects`: `-Tsave:<layout>` a save replaces the file in one step (#125): each save
  keeps the version before as `<file>.bak`; a failed one (`SaveTestFault()`) leaves file and backup as
  they were, `.xtc` and `.xtce`; not on Windows, permissions and a symlink are kept.
- `RegressionRevert.objects`: `-Trevert:<layout>` File > Revert loads the file as it is on disk (#130):
  at once without unsaved changes, after asking with them; a file another program changed since the last
  load or save gets a warning first (size + content hash, dev ML #4813); a file gone or a new layout loads nothing.
- `RegressionClipboard.*`: `-Tclipboard:<layout>` Copy/Paste, Cut with Undo/Redo, Clone of a whole
  layout; each Undo gives back the saved layout.
- `RegressionBackground.objects`: `-Tbackground:<layout>` a background image saved into a
  `.xtce` archive and loaded back from it. `.utf8` (`-Tbackgroundutf8:`) does it with non-ASCII
  archive and image names, and checks every name stored in the archive is UTF-8 (libzip wants UTF-8).
- `RegressionOps.*`: `-Tops:<layout>` Rotate, Flip, Rescale, Move of a whole layout, each and its
  reverse, with Undo/Redo.
- `RegressionXti.*`: `-Txti:<layout>` File > Export to `.xti`, then Import into an empty layout, into
  itself (with Undo) and as a module.
- `RegressionExport.*`: `-Texport:<layout>` prints to PDF and exports SVG, DXF and PNG; checks printed
  text is at its point size.
- `RegressionParamCheck.*`: `PARAMCHECK` in a script checks a dialog's values, and `UNDORESUME`,
  `UNDOSTEP`, `REDOSTEP` test Undo, which playback otherwise suspends. `FILESELECT <file>` answers
  the next file dialog; `PARAMCHECK <dlg> <list> count <n>` and `PARAMETER <dlg> <list> <n>`
  count and pick list rows; `PARAMCHECK <dlg> ok active|inactive` checks a button (dev guide
  `testing.md` has the rest, and `playback.md` lists every playback command). `cars*` cover the car dialog (`carfind` checks Find with `VIEWCHECK <x> <y>`, the main window's centre), `jsonnote` the JSON Note dialog, `todesign` the Turnout Designer, `layers` the Layers dialog, `modify` Modify on Cornu and Bezier, `movebelow` Move Objects Below and Above with Undo and Redo, `blockends` a loaded block's ends, `splitops` Split and Parallel on Bezier, Cornu, easement, `trimmerge` Merge by Join and Trim under a turnout, `easement` a turnout placed on an easement, `blockmove` a block's ends following its tracks, `switchmotor` a switch motor following its turnout, `mapredraw` the map repainted after Delete, Undo, Redo (`MAPCHECK count <n>`), `paramsearch` Parameter Files > Find (its frees, under the sanitizer build), `loadleak` loading and clearing a layout leaves no `MyMalloc()` memory behind (`MEMCHECK mark`/`same`), `scaleleak`/`carleak`/`groupleak`/`textleak` the same for scale changes, cars, grouping again under one title and text objects, `gapsmax` the Gaps report's Maximum gap choice, `gapsturntable` a sectional turntable drawn as a turnout (its unused positions are stalls, not gaps), `shorttracks` the Short Tracks report (its saved output against `shorttracks-expected/`), `trackclearance` the Track Clearance report (against `trackclearance-expected/`), `reports` every report saved and compared with
  `testfiles/reports-expected/`.
- Under `-T`, notices and status-bar errors go to the log (`NOTICE:`, `NOTICE ANSWER:`, `ERROR:`)
  instead of opening; `NOTICEANSWER first|second|third` picks the button. A message with an ID logs
  `NOTICE ID: MSG_...` first: tests match the ID, never translated text.
- Regression tests run with `LC_MESSAGES=C` but keep the numeric locale. Run new tests once with
  `LANG=de_DE.UTF-8` (decimal comma; dev ML #4641); CI's `regression-locale-de` does the same.
- `RegressionUtf8.*`: `roundtrip-utf8.xtc`, non-ASCII text in every named object, in and outside cp1252; saved byte for byte, Properties without "Invalid UTF-8". `cp1252*`: the same in cp1252, saved as UTF-8 (`wTextToUTF8()` on every line read). Runs on Windows, unlike `RegressionDescribe.*`; `UTFCONVERT` now only converts file names (#83).
- `RegressionNotice.*`: what the user is told when a load or save goes wrong, and what survives.
- `RegressionHints.main`: every menu item and button has a hover hint in `app/help/tooltiptext.json`
  (`-d missinghints=1` lists the ones without).

`CompareSegs()` really compares turnouts and structures since #66, and `CompareNote()` a note's text,
so changing them can fail a demo.
If the new result is right, `-d regression=3` writes new blocks, but read each diff first.

```sh
ctest --test-dir build                       # everything, incl. regression
ctest --test-dir build -LE regression        # unit tests only
ctest --test-dir build -R pathstest          # run a single test by name
ctest --test-dir build --output-on-failure
```

A new unit test is one `xtrkcad_add_unit_test(<target> <test> [MATH] [MAIN <file>] [FOLDER <f>] SOURCES … INCLUDES … LIBS …)`
call (`CMake/XtrkcadUnitTest.cmake`; executable, includes, `xtrkcad-config`, CMocka, `add_test`, IDE folder), in
`app/bin/unittest/CMakeLists.txt` or the wlib/dynstring `unittest(s)/` dirs;
`${_xtrkcad_ut_includes}` is app/bin, its `include/` (which `common.h` needs for `dynarray.h`) and the wlib headers.

## Doxygen

```sh
cmake -B build -S xtrkcad-hg -DXTRKCAD_USE_DOXYGEN=ON
cmake --build build --target docs-doxygen   # note: NOT --target doc
# Output: build/docs/doxygen/html/
```

In CI, `docs.yml` builds the guide: on its own when only `docs/doxygen/` changes (the app
workflows leave the guide and the Markdown files out of their paths, Development Issues #115), and
called from `ci-gtk3.yml` for every other change. `release.yml` keeps the guide in its paths, so a
guide-only merge to `main` still redeploys Pages; `tools/check-workflow-paths.sh` allows for that.
`building.md` is a test input: its MSYS2 `pacman` line is run as written by `building-md.yml`
(only when `building.md` changes, installing from nothing) and by `regression-windows` (every app
change). It is out of the app paths (Development Issues #120), so a guide-only PR runs only
`docs.yml` (+ `building-md.yml`). A new check that reads a doc file gets its own path-triggered
workflow the same way; see "Doc files that CI reads" (`ci-doc-inputs`) in `advanced.md`.

In the guide, cite tickets and list messages only through the aliases in `docs/doxygen/Doxyfile.in`
(Development Issues #117): `\devissue{N}` (Development Issues, SourceForge `gtk3issues`),
`\sfbug{N}` (Bugs, the users' tracker, formerly written "SF #N"), `\sffeature{N}` (Feature
Requests) and `\devml{N}` (groups.io message). Never a bare `#N`, a fork pull request number or a
source line number; check the number against its tracker before citing it. Not in a heading (the
contents list would nest a link in a link).

## Code Formatting

AStyle enforces style. Config: `app/lib/astylerc` (1TBS, tab=8, max 80 cols, C mode). In git,
run `tools/astyle-check.sh` from the repo root — the same script as CI's `astyle-check` gate,
with the same vendored-code exclusions.

```sh
astyle --options=xtrkcad-hg/app/lib/astylerc <file.c>
```

The `.editorconfig` at repo root encodes the same rules for editor integration.

No code that is never compiled (Development Issues #123): CI's `preprocessor-switches-check` runs
`tools/check-preprocessor-switches.py`, which fails on `#if 0` and on a `#if`/`#ifdef` of a symbol
nothing in the repo defines (`#define`, even commented out; `#cmakedefine`; a CMake compile
definition). Debug output goes in a `-d` log category instead. A compiler/library macro goes in the
script's `EXTERNAL` list with what defines it. Run it before pushing; `--list` shows each symbol.

## Architecture

XTrkCAD is a C application for designing model railroad layouts. Several libraries link into one executable:

### `app/bin/` — Core application (~105 K lines of C)

Built as `xtrkcad-lib`. Nearly all application logic lives here:
- **Track objects**: `track.c/h` — base track type, selection, modification
- **Drawing/geometry**: `draw.c`, `draw.h`, `drawgeom.c`
- **Commands** (`c*.c` prefix): `ccurve.c`, `cturnout.c`, `cselect.c`, `cgroup.c`, etc.
- **File I/O**: `fileio.c`, `paramfile.c` — native `.xtc`/`.xtce` format
- **DXF support**: `dxfformat.c`, `dxfimport.c`, `dxfoutput.c`
- **Undo/redo**: `cundo.c`
- **Scale definitions**: `scale.c`
- **Car/consist management**: `cars/` subdirectory
- **Reports**: `reports.c/h` — the `Reports` menu (SF #217)

### `app/wlib/` — UI abstraction layer (`xtrkcad-wlib`)

Platform UI toolkit wrapper. The only backend is `gtk3lib/` (GTK+ 3) on Linux, macOS and
Windows alike; the old Win32 backend `mswlib/` has been removed. All application code calls
`wlib` APIs — never GTK directly.

### `app/cornu/` — Spiro/Cornu curve library

Smooth easement curve calculations (`spiro.c`).

### `app/dynstring/` — Dynamic string library

Safe, growable C strings used throughout the application.

### `app/cJSON/` — Embedded JSON library

Upstream cJSON 1.7.19, astyled and otherwise unchanged (keep it that way: no local edits). Used by
JSON Notes, reports, the archive manifest and `genhelp`. Tests: `CJSONTest`
(`app/bin/unittest/cjsontest.c`) plus the JSON Note and report tests.

### `app/lib/` — Runtime resources

Parameter files (`params/`), example layouts (`examples/`), demo scripts (`demos/`),
AStyle config. Installed alongside the binary.

### Build tools (`app/tools/`)

Used only at build time:
- `listxtp.c` — creates a contents list of all parameter files
- `dirent.c`/`dirent.h` — vendored public-domain Win32 POSIX-`dirent` shim (Kevlin Henney,
  1997/2003), Windows-only build of `listxtp`
- `mkimage1`/`mkimage3` — shell scripts converting `.png` bitmaps to `.image1`/`.image3`

(`cnvdsgn.c` lives in `app/bin/`, not here. `bdf2xtp.c` was removed as orphaned dead code —
SF #735.)

### `mcp/` — MCP server (git only)

Python package for layout analysis and report generation; CI in `ci-mcp.yml`. Not in Hg.

## Version

Current version: **5.4.0** (`ProgramVersion.cmake`, no modifier). To cut a release:
`git tag v5.4.0 && git push origin v5.4.0` — GitHub Actions (`release.yml`) automatically builds
packages and creates a draft GitHub Release, once the tag matches `ProgramVersion.cmake`
(`check-release-tag`) and every install test passed. Do a trial run with a suffixed tag
(`v5.4.0-test1`, drafted as a prerelease) first; see the dev guide's "Cutting a release". Every push to `main` also refreshes the rolling
`latest-main` prerelease.

**Dev-build hash suffix:** `ProgramVersion.cmake` (SF #712) produces two version strings on every
build that is *not* the exact commit a `v<version>` tag points at. Detected automatically at
configure time from either a git or an Hg checkout. A tagged release build drops the suffix from
both and keeps the plain three-part version.

- `XTRKCAD_VERSION` — always gets a fourth, dot-separated short-VCS-hash component (e.g.
  `5.4.0.8b67f185`). Compiled into the binary (`xtrkcad-config.h`'s `XTRKCAD_VERSION` macro) and
  used for internal, non-filesystem values: the About/`--version` string and misc.c's
  stored-preference "is this a new build since last run" check.
- `XTRKCAD_FILE_VERSION` — only gets the hash suffix when the `XTRKCAD_APPEND_SRC_HASH` CMake
  option is on. Used everywhere the version becomes part of a filename or path: `XTRKCAD_BIN`
  (installed binary name), the runtime work/prefs directory (`custom.c`'s `sProdNameLower`), and
  every CPack/packaging filename, install directory, and bundle-identity field under
  `distribution/`.

The option defaults OFF locally (a local build's filename/install path stays fixed across
commits, and each new build overwrites the last) and ON under CI (GitHub Actions' built-in `CI`
env var), so concurrent jobs and artifacts never collide. After tagging a release, bump
`XTRKCAD_RELEASE_VERSION` (and `XTRKCAD_VERSION_MODIFIER`, if used) for the next dev cycle.

**Release install name:** a tagged release also drops the version from the install identity
(`XTRKCAD_VERSIONED_INSTALL=AUTO`): binary, packages, share dir, `~/.xtrkcad` prefs dir and
the Windows `XTrkCAD` folder/registry key are unversioned, so installing a release replaces the
previous one. Package *file* names keep the version. Untagged builds stay versioned unless
`-DXTRKCAD_VERSIONED_INSTALL=OFF` is passed.

**To build one specific past commit:** `git checkout <hash>` (or `hg update -r <hash>`) in the
source tree, then explicitly reconfigure — `cmake -B build -S xtrkcad-hg` — before
`cmake --build`. CMake only re-runs its configure step when a file it tracks (`CMakeLists.txt`,
`ProgramVersion.cmake`) changed on disk, so a `cmake --build`-only rebuild after switching
commits silently keeps the previous commit's hash.

## File Formats

- `.xtc` / `.xtce` — native layout files (`.xtce` adds background-image support, v5.2+)
- `.xtp` — parameter files (turnout and equipment definitions)
- `.xtr` — demo/replay scripts
