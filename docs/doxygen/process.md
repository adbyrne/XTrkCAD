\page process-and-releases Process and Releases

How a change gets into XTrkCAD and how a release is made: the branches, the release process and
version numbers, `CHANGELOG.md`, the release build settings, the `release.yml` workflow, and how
parameter files are added and renamed. Read it before your first commit, and before a release.

\subpage development-process "Development Process Specification": which branch a change belongs
on, and where bugs and feature requests are filed.

\tableofcontents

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

# Defaults for Release {#release-defaults}

A release has to replace the previous install when a user installs it, the way XTrackCAD
releases always did. Development builds do the opposite: each one carries its version in its
install name so that several can be installed side by side. `XTRKCAD_VERSIONED_INSTALL`
(`ProgramVersion.cmake`, \devissue{48}) chooses between the two. It covers the
binary, the `.deb`/`.rpm` package name, the share directory, the desktop and MIME files, the
work/preferences directory, and on Windows the install folder, Start menu folder and registry
key.

| Value | Install name |
|-------|--------------|
| `AUTO` (default) | `OFF` on the exact commit a `v<version>` tag points at, unless the version has a modifier (a pre-release); `ON` otherwise |
| `ON` | `xtrkcad-<version>`, `~/.xtrkcad-<version>`, `XTrkCAD <version>` |
| `OFF` | `xtrkcad`, `~/.xtrkcad`, `XTrkCAD` |

`AUTO` is re-evaluated on every configure, so a build directory first configured on an untagged
commit switches to the unversioned name after you check out the tag and reconfigure. The
configure output names the result: `XTrkCAD install identity: xtrkcad (...)`.

With the defaults, the three kinds of build come out like this (`<version>` is `5.4.0` here):

| Build | `--version` / About | Package file name | Install name |
|-------|---------------------|-------------------|--------------|
| Local, untagged commit | `5.4.0.<hash>` | `xtrkcad-setup-5.4.0-...` | `xtrkcad-5.4.0` |
| CI (`latest-main`), untagged commit | `5.4.0.<hash>` | `xtrkcad-setup-5.4.0.<hash>-...` | `xtrkcad-5.4.0.<hash>` |
| Tagged release `v5.4.0` | `5.4.0` | `xtrkcad-setup-5.4.0-...` | `xtrkcad` |
| Tagged pre-release `v5.4.0Beta1` | `5.4.0Beta1` | `xtrkcad-setup-5.4.0Beta1-...` | `xtrkcad-5.4.0Beta1` |

Package and archive *file* names always keep the version, so downloads of different releases
can't be confused. Only the name the package installs under changes.

**Cutting a release** needs no extra option: tag the commit (`git tag v5.4.0 && git push origin
v5.4.0`) and `release.yml` builds unversioned packages from it. Configuring a tagged checkout
by hand gives the same result. On a tag, `release.yml` also:

- checks that the tag names the version in `ProgramVersion.cmake` (`check-release-tag`): `v5.4.0`
  for 5.4.0, or `v5.4.0-<suffix>` for a trial run. Any other tag fails the run;
- fails the Windows build unless configure reports the unversioned install name, or for a
  pre-release the versioned one;
- drafts the GitHub Release (`github-release`) only after every package built **and** passed its
  install test on a clean system, the installer included. A suffixed tag's release, and a
  pre-release's, is marked as a prerelease.

## Pre-releases {#pre-releases}

A version with a modifier (`XTRKCAD_VERSION_MODIFIER` in `ProgramVersion.cmake`: `Beta1`, `RC1`,
...) is a pre-release (\devissue{94}). `ProgramVersion.cmake` sets `XTRKCAD_PRERELEASE`
from it, and `xtrkcad-config.h` passes it on; nothing in the code looks for the word "Beta". A
pre-release:

- installs beside the release, under its version (`xtrkcad-5.4.0Beta1`), even when tagged;
- keeps its settings apart from the release's, in one work directory and preferences file
  that every pre-release shares (`XTRKCAD_PRERELEASE_NAME`: `~/.xtrkcad-prerelease`,
  `%APPDATA%\xtrkcad-prerelease`), so a tester's setup carries over to the next one;
- shows a notice (`MSG_PRERELEASE_NOTICE`) the first time a new version starts;
- prefers `/usr/local/share` over `/usr/share` on Linux, and its Linux package installs under
  `/usr/local`;
- is marked a prerelease on GitHub when tagged.

**Settings keep their meaning.** Builds that share a work directory read each other's
settings: every pre-release, every development build of one version (`~/.xtrkcad-5.4.0`), and
each release reading the one before it. So never change what an existing setting means; give a
changed setting a new name and leave the old one alone (Martin, \devml{4735}).

## Cutting a release {#cutting-a-release}

1. Check `ProgramVersion.cmake` has the version being released, with no modifier left over from
   development, and that `main` is green.
2. **Trial run.** Tag the release commit with a suffix:
   ```sh
   git tag v5.4.0-test1 <commit> && git push origin v5.4.0-test1
   ```
   The tag run builds and install-tests every release package, the NSIS installer included, and
   the packages install as plain `xtrkcad`. The experimental self-contained DMG is still opt-in:
   `gh workflow run release.yml --ref v5.4.0-test1 -f include_dmg=true` builds it. Check
   the draft prerelease's packages, then delete the draft release(s) and the tag
   (`gh release delete v5.4.0-test1 --cleanup-tag`).
3. **Release.** `git tag v5.4.0 <commit> && git push origin v5.4.0`. Wait for the run to finish,
   review the draft release and its generated notes, and publish it.
4. **Next cycle.** Bump `XTRKCAD_RELEASE_VERSION` (and `XTRKCAD_VERSION_MODIFIER` if used) in
   `ProgramVersion.cmake`, so development builds no longer claim the released version.

In Hg, `hg tag v5.4.0` commits the tag as a new changeset and moves the working copy onto it,
and that changeset isn't the tagged one. To build the release from Hg, `hg update v5.4.0` first.

**An unversioned build from an untagged commit**, for someone who wants a dev build to update
their current install in place:

```sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DXTRKCAD_VERSIONED_INSTALL=OFF
cmake --build build
```

It replaces the installed release and uses its preferences. Its `--version` still carries the
commit hash, so it can be told apart from the release.

**A versioned build from a tagged commit**, e.g. a release candidate that should install next to
the current release: add `-DXTRKCAD_VERSIONED_INSTALL=ON`.

What an unversioned install does on each platform:

- **Linux:** the `.deb`/`.rpm` package is named `xtrkcad`, so the package manager upgrades the
  installed `xtrkcad` package. The Debian version carries the epoch `1:`, so a
  distribution's own `xtrkcad` package doesn't replace it on the next system update.
- **Windows:** the NSIS installer uses the `Program Files\XTrkCAD` folder and the `XTrkCAD`
  registry key, and offers to uninstall the previous release first
  (`CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL`); `install-test-windows-nsis` checks that path. From the
  ZIP, unpack over the previous folder; the program is `bin\xtrkcad.exe`.
- **macOS:** the archive's program is `bin/xtrkcad`; unpack it over the previous install.
- **Preferences:** an unversioned install uses `~/.xtrkcad` (`%APPDATA%\xtrkcad` on Windows),
  the same directory releases before 5.4.0 used, so upgrading keeps the user's settings.
  Versioned dev builds keep their own directories and don't touch it.

Flatpak builds don't use this option; they have their own, `XTRKCAD_FLATPAK_NOVERSION` (see
\ref flatpak "Flatpak").

# release.yml {#release-workflow}

`release.yml` builds the packages, install-tests them on clean systems, and publishes them. What
it publishes depends on how it was started:

- **Push to `%main`:** every package and install test, the NSIS installer included, so testers
  always have a current one. `publish-latest-release` refreshes the
  rolling `latest-main` prerelease as soon as the packages are built, without waiting for the
  install tests, and `deploy-pages` redeploys GitHub Pages.
- **`v*.*.*` tag:** the same, plus the NSIS installer and its test. `github-release` drafts the
  release only once `check-release-tag` passed and every package **and** every install test
  passed (see \ref cutting-a-release "Cutting a release").
- **Dispatch** (`gh workflow run release.yml --ref <branch>`): what the inputs below choose.
  Nothing is published unless `publish_temp_release` is set.

`release.yml` itself only orchestrates and publishes. The platform work is in reusable workflows,
so each can be read on its own:

| File | Jobs | Called by |
|---|---|---|
| `packages-linux.yml` | `package-linux-ubuntu`, `package-linux-debian`, `package-linux-fedora` | `release.yml` (`packages-linux`) |
| `packages-macos.yml` | `package-macos` (arm64, x86_64), DMG with `include_dmg` | `release.yml` (`packages-macos`) |
| `packages-windows.yml` | `package-windows` (UCRT64, MINGW64: ZIP, NSIS with `include_nsis`) | `release.yml` (`packages-windows`) |
| `install-tests.yml` | `install-test-linux`, `install-test-windows`, `install-test-windows-nsis`, `install-test-macos` | `release.yml` once per platform (`install-tests-linux`, `-windows`, `-macos`); `install-tests-only.yml` |
| `gtk3-qa-reports.yml` | the analysis reports | `release.yml` (`qa-reports`), `ci-gtk3.yml` |

In the run's job list a called job shows as `<caller job> / <job>`, e.g.
`packages-windows / package-windows`. Artifacts uploaded by a called workflow belong to the
calling run, which is how the publish jobs and `packages_from_run` find them. Packages and
install tests are separate files on purpose: `publish-latest-release` waits for the packages
only, and an install test failing on one platform doesn't stop `latest-main` (it does stop
`github-release`). Each platform's install tests wait only for that platform's packages.

\image html release-flow.svg "release.yml job flow"

The diagram's source is `docs/doxygen/images/ci/release-flow.puml`. After changing it,
regenerate the committed SVG with `plantuml -tsvg docs/doxygen/images/ci/release-flow.puml`.

## Dispatch inputs {#release-dispatch-inputs}

| Input | Default | Effect |
|---|---|---|
| `linux`, `windows`, `macos` | on | Build and install-test that platform's packages. Turn a platform off to save the runners when your change only affects the others. |
| `packages_from_run` | empty | The run ID of an earlier `release.yml` run (`gh run list -w release.yml`). No packages are built: the install tests download that run's artifacts and test them with *this* branch's `tools/package-install-test*` scripts. The artifacts expire after 14 days. The report and docs jobs are skipped too. |
| `include_nsis` | off | Also build and test the Windows NSIS installer. Pushes and tags always do. |
| `include_dmg` | off | Also try the experimental self-contained macOS DMG. |
| `publish_temp_release` | off | Publish the packages to a temporary prerelease named after the branch. Delete it once the branch merges or is dropped. |

Push and tag runs ignore the inputs and always build everything. `check-inputs` rejects a
dispatch that turns every platform off, a `packages_from_run` that isn't the ID of a
`release.yml` run, and a `publish_temp_release` combined with a reduced platform set or reused
packages: a temp release always holds a fresh build of every package. It logs the source run's
branch and commit.

## Recipes {#release-recipes}

**Changed an install-test script** (`tools/package-install-test*`): nothing to do.
`install-tests-only.yml` runs on the pull request (and on `test/**` pushes) and tests the newest
successful `%main` packages with your scripts, in minutes and without building anything. It
tests the Windows packages that run has, by the names they had then (`install-tests.yml`'s
`windows_variants` input: `-mingw64` since \devissue{121}, `-ucrt` before). To pick the packages, or to include the NSIS installer from a run that
built it:

```sh
gh workflow run install-tests-only.yml --ref <branch> -f packages_from_run=<run id> -f include_nsis=true
```

To test one platform only, use `release.yml`'s inputs instead:

```sh
RUN=$(gh run list -w release.yml -b main -L 1 --json databaseId --jq '.[0].databaseId')
gh workflow run release.yml --ref <branch> -f packages_from_run=$RUN -f linux=false -f macos=false
```

**Changed packaging for one platform** (e.g. `distribution/` files for Windows):

```sh
gh workflow run release.yml --ref <branch> -f linux=false -f macos=false
```

**Changed `release.yml` or a workflow it calls** (`packages-*.yml`, `install-tests.yml`): run
it with every platform on, as `%main` will, before merging
(`gh workflow run release.yml --ref <branch>`). Pull-request CI never runs it. A change to the
tag-only jobs (`check-release-tag`, `github-release`) needs a trial tag; see
\ref cutting-a-release "Cutting a release".

**Adding a platform or package:** add its job to the matching `packages-*.yml` (artifact name
`packages-<platform>-...`), its install test to `install-tests.yml` behind that platform's input,
and nothing else: the publish jobs take every artifact of the run.

**A review build for testers:** `-f publish_temp_release=true`.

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

## Renaming or reshaping a part {#parameter-part-rename}

A layout finds a turnout's or structure's part again by its title, exactly: Flip of a turnout,
Manage > Update Turnouts and Structures and the parts list all look it up that way. Update also
refuses a part whose end points are not where the placed turnout has them. So renaming a part,
even changing its spacing or a `°` to `d`, or moving one of its end points, leaves every layout
that uses it behind. Users' layouts can't be helped, but the examples in `app/lib/examples` can
(\devissue{84}).

CI's `example-titles-check` (`tools/check-example-titles.py`) fails when an example has a part
that no parameter file of its scale has, or whose end points no longer match. When it fails on
your change, either give the examples the new title, after checking the part is the same, or, if
the part is really gone or changed shape, add the objects to
`tools/check-example-titles-exceptions.txt`, whose header says why each kind is there. Run it
locally before you push:

```sh
python3 tools/check-example-titles.py
```

An exception that matches nothing any more fails the check too, so remove its line when an
example is fixed. `--write-exceptions` rewrites the list from what it finds, keeping the header;
read the diff before committing it.

Each example is described twice, for different readers: `README.txt` in `app/lib/examples`, for
anyone looking at the installed folder, and the User Guide's "Example layouts" page
(`app/doc/examples.dox`), shown with Help > Examples (\devissue{129}). Showcase layouts whose
authors drew most of their parts themselves go in the `Showcase layouts` folder, test sheets and drawings
that aren't layouts in `Utilities`, the rest at the top. When you add, move or remove an example,
change both lists: the `ExamplesListed` test (`tools/check-examples-listed.py`) fails when either
leaves out an example or names one that isn't there. Its file name is its test name in
`RegressionRoundTrip.*` and `RegressionDescribe.*`, so it has to be unique across the folders.
