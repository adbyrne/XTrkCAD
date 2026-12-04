\page building Building and Testing

How to build XTrkCAD and run its tests on Linux, macOS and Windows: the CMake presets and
conventions, the release settings, the optional local checks (sanitizers, Valgrind and every kind
of regression test), debug logging and the tool versions CI uses. Read it before your first build,
and again before writing a regression test. Writing unit tests is on the \ref unit-tests "Unit Tests"
page, and CI and packaging are on the \ref advanced "Advanced Topics" page.

Not sure what's already installed? Run `tools/check-build-deps.sh` first (Linux, macOS, and
Windows via an MSYS2 UCRT64 or MINGW64 shell all work — it detects which platform it's on). It's read-only
— it reports what's missing and the exact command to install it, without installing or changing
anything itself.

The commands below are what CI actually runs, with the CI-only bits called out — a local desktop
build doesn't need everything CI needs. The full, authoritative CI configuration lives in
`.github/workflows/` (`ci-gtk3.yml` for the main CI, `ci-gtk3-preview.yml` for its
next-toolchain preview, plus `codeql.yml`, `release.yml`, and
`hg-sync-default.yml`) — worth reading directly if you have a GitHub account and want
more detail than the summary below, e.g. exact job-by-job dependency lists or the release
packaging steps. If you're working purely from the SourceForge/Hg checkout, these files are
still present in this tree even though Mercurial itself doesn't run them — GitHub Actions only
executes off a `git` mirror, e.g. `github.com/$GITHUB_USER/XTrkCAD` (see
\ref running-ci-on-your-own-github-fork "Running CI on your own GitHub fork" in the
\ref advanced "Advanced Topics" page for how to set one up).

\tableofcontents

# Linux (x86_64 and ARM64) {#linux-build-test}

```sh
sudo apt-get install -y cmake ninja-build libgtk-3-dev libcmocka-dev zlib1g-dev libzip-dev \
    libmxml-dev librsvg2-bin gettext doxygen
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DXTRKCAD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

Doxygen builds the User Guide, the help the program opens. Without it the program still builds
and its tests run, but configure warns, and `cmake --install` (and so CPack) stops before it copies
anything, as an installed program without help is incomplete (Development Issues #98). To install
without help anyway, set `XTRKCAD_INSTALL_WITHOUT_HELP` in the environment; the regression tests'
own scratch install (`RegressionInstall`) and the experimental MSVC CI job do. The same goes for
macOS and Windows below.

CI adds `xvfb` and runs tests under `xvfb-run` because its runners have no display; a normal
desktop session doesn't need that wrapper. The ARM64 and Clang (`-DCMAKE_C_COMPILER=clang`)
variants use the identical steps otherwise.

This plain `ctest` also picks up the demo-playback regression tests: `XTRKCAD_REGRESSION_TESTING`
auto-enables on Linux whenever `DISPLAY` is set (any normal desktop session) or `xvfb-run` is
found, with no extra flag needed. See the
\ref advanced-optional-local-checks "Regression demo-playback suite" note below for a known
false-failure case (gtk3issues #21) this can surface.

For flatpak information, see \subpage flatpak.

# macOS

For the Homebrew-dependent package, file locations and debugging on macOS, see \subpage macos.

```sh
brew install ninja gtk+3 cmocka libzip librsvg doxygen libmxml
GTK_PREFIX=$(brew --prefix gtk+3)
export PKG_CONFIG_PATH="$GTK_PREFIX/lib/pkgconfig:$(brew --prefix)/lib/pkgconfig"
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DXTRKCAD_TESTING=ON \
    -DCMAKE_PREFIX_PATH="$GTK_PREFIX;$(brew --prefix)" \
    -DCMAKE_EXE_LINKER_FLAGS="$(pkg-config --libs-only-L gtk+-3.0)"
cmake --build build
ctest --test-dir build --output-on-failure
```

Help opens in the default browser (`XTRKCAD_USE_BROWSER`, ON). The older Apple Help Viewer path
is `-DXTRKCAD_USE_APPLEHELP=ON`; it only works in an installed `.app` bundle with a registered
Help Book, so it is OFF by default (Development Issues #64).

# Windows (MSYS2)

For how Windows differs at run time (options start with `/`, file locations, the ZIP's
contents, pitfalls), see \subpage windows.

Run from an MSYS2 UCRT64 or MINGW64 shell. This is the supported Windows path — the older
MSVC/`mswlib` build was removed (SF r6508) and `app/wlib/mswlib/` is gone from the source tree.
An experimental MSVC build on the GTK3 backend is described further down.

Both environments build XTrkCAD with the same GCC. They differ in the C runtime the program
links against: UCRT64 uses Windows 10's Universal C Runtime, MINGW64 the older `msvcrt.dll`.
MSYS2 has deprecated MINGW64, so for a new setup use UCRT64. The packages are built in both, and
MINGW64 stays the standard package until after 5.4.0 (\ref windows-package). Neither runs
on Windows before 10: librsvg, which draws the SVG icons, needs Windows 10 in both.

Each shell sets `MINGW_PACKAGE_PREFIX` (`mingw-w64-ucrt-x86_64` in UCRT64,
`mingw-w64-x86_64` in MINGW64), so one command installs the right packages in either:

```sh
pacman -S --needed $MINGW_PACKAGE_PREFIX-{gcc,cmake,ninja,pkgconf,gtk3,zlib,libzip,mxml,librsvg,gettext-tools,cmocka,doxygen}
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DXTRKCAD_TESTING=ON -DXTRKCAD_USE_GETTEXT=OFF
cmake --build build --parallel
ctest --test-dir build --output-on-failure
cmake --install build --prefix /c/xtrkcad-dev
/c/xtrkcad-dev/bin/xtrkcad-5.4.0.exe
```

Run the installed program, not the one in `build`: it finds its icons, parameter files and help
in `share\<app name>` next to its `bin` folder, which only the install creates. Started from
`build`, it says the configuration files could not be located and exits (Development Issues #95).
Start it from the MSYS2 shell, so the GTK DLLs are found on the `PATH`, and run the install line
again after each build.

Keep a build directory to one environment: libraries and programs built against one C runtime
don't mix with the other's. Make a new build directory when you change shells.

SVG export needs MiniXML (`mxml` in the `pacman` line, `libmxml.a` in the MSYS2 prefix). Configure
says whether it found it: "MiniXML found: SVG export is enabled". Without it the program builds
with no SVG export. The CI and package jobs pass `-DXTRKCAD_REQUIRE_SVG=ON`, which makes a missing
MiniXML fail configure instead: before Development Issues #96, `FindMiniXML.cmake` only looked for
MSVC's `mxmlstat.lib` on Windows, and the Windows builds had no SVG export without anyone noticing.

Both Mini-XML 3 and 4 work (Development Issues #99). Mini-XML 4 changed how a document is saved,
so `svgformat.c` picks the API with `MXML_MAJOR_VERSION` from `mxml.h`; only `SvgSaveFile()` and
its whitespace callback differ. Mini-XML 4 installs beside 3, as `include/libmxml4/mxml.h` and
`libmxml4`: `FindMiniXML.cmake` finds the header first, mxml 3's where both are installed, and
takes the library names from its version. Today Homebrew and Debian testing have mxml 4, the
other platforms 3; CI builds mxml 4 in the `c-tests-debian (forky)` job.

On macOS, `libmxml` in the `brew` line gives SVG export (Development Issues #97). The static
`libmxml4.a` is linked, so the program needs no Mini-XML at run time and the archive's users don't
install it; `packages-macos.yml` checks that with `otool -L`. The macOS CI and package jobs
configure with `XTRKCAD_REQUIRE_SVG=ON`, as the Windows ones do.

## Experimental: MSVC with gvsbuild {#windows-msvc-gvsbuild}

A second Windows toolchain, still being tried out: Visual Studio's compiler (`cl.exe`) against a
GTK3 tree built by [gvsbuild](https://github.com/wingtk/gvsbuild). It uses the same wlib backend as
MinGW; only the compiler and where the libraries come from differ.

1. Build GTK3 and the other libraries with gvsbuild, in its release configuration:
   `gvsbuild build gtk3 adwaita-icon-theme hicolor-icon-theme librsvg zlib`. librsvg brings
   the gdk-pixbuf loader for SVG icons, gtk3 alone doesn't. Keep GTK4 out of this output
   directory, the two clash. libzip is found either in the gvsbuild tree (add
   `libzip` to that command) or, as for the old MSVC build, in `%XTCEXTERNALROOT%\x64\libzip`
   with `include` and `lib` below it.
2. Set `GVSBUILD` to gvsbuild's output directory, usually `C:\gtk-build\gtk\x64\release`.
3. Install a current CMake (4.0 or newer, e.g. `winget install Kitware.CMake`). The CMake bundled
   with Visual Studio is usually too old for the presets, and the Developer prompt puts it first
   on the path: check with `where cmake` and put the new one in front if needed.
4. From a *x64 Native Tools Command Prompt for VS*, which puts `cl.exe` and Ninja on the path:

```bat
cmake --preset windows-gvsbuild-release
cmake --build --preset windows-gvsbuild-release
cmake --install build\windows-gvsbuild-release --prefix C:\xtrkcad-msvc
```

For a Visual Studio solution, `cmake --preset windows-gvsbuild-vs` (from any prompt with
`GVSBUILD` set) writes `build\windows-gvsbuild-vs\XTrkCAD.sln` for the newest Visual Studio
installed. It has Release and RelWithDebInfo but no Debug configuration, for the C runtime reason
below. Building its `INSTALL` project installs to `build\install-windows-gvsbuild-vs`; run and
debug the program from there, since it only finds its data files in the installed layout.

Everything comes from gvsbuild's `pkgconf.exe`: the preset points CMake at it, and the build
takes the GTK prefix from it for the DLLs and the GTK runtime data that `cmake --install` copies
(GLib schemas, gdk-pixbuf loaders with the DLLs they need, such as librsvg and libxml2, the
hicolor and Adwaita icons, `etc\gtk-3.0`). There is no
Debug preset: GTK from gvsbuild links the release C runtime, and a Debug build would link the debug
one. `windows-gvsbuild-relwithdebinfo` gives you something to debug instead. gvsbuild has no CMocka,
so these presets build no unit tests. Translations are off, as in `windows-debug`.

The source files need nothing special for MSVC: `app/bin/include/win32/msvccompat.h` is
force-included with `/FI` and covers what `cl.exe` doesn't understand (`__attribute__`,
`strcasecmp`).

Things to check in the installed tree, where failures usually show up:

- the program starts from Explorer, not only from the command prompt (no DLL missing);
- toolbar icons and PNG images show (gdk-pixbuf loaders; if not, the `loaders.cache` paths may
  point into the gvsbuild tree and need regenerating with `gdk-pixbuf-query-loaders`);
- the file and colour dialogs open (GLib schemas, icon theme). If gvsbuild left no
  `share\glib-2.0\schemas\gschemas.compiled`, create it with its `glib-compile-schemas` and
  install again.

CI builds this way in `ci-windows-msvc.yml` (advisory for now, Development Issues #60). Instead
of running gvsbuild it unpacks gvsbuild's prebuilt GTK3 bundle (`GTK3_Gvsbuild_<version>_x64.zip`
from its GitHub releases), which has everything above except libzip; the job builds libzip
against the bundle's zlib into the same tree and caches both. It then packs the installed tree
into a ZIP like `release.yml`'s and runs the same install test,
`tools/package-install-test-windows.ps1`, so the checks in the list above are automated.

# CMake presets {#cmake-presets}

With CMake 4.0 or newer, `CMakePresets.json` at the top of the source tree replaces the configure
lines above. The build itself still needs only CMake 3.20; older versions refuse the presets with a
clear error, and plain `cmake -B build ...` keeps working without them. Each preset builds in
`build/<preset>/`:

| Preset | Host | Configures |
|--------|------|------------|
| `linux-debug` | Linux | Debug, tests on |
| `linux-release` | Linux | Release, tests on |
| `linux-clang-debug` | Linux | Debug with `clang`, tests on |
| `macos-debug` | macOS | Debug with the Homebrew paths and help options from the macOS section |
| `windows-debug` | MSYS2 UCRT64 or MINGW64 | Debug with gettext off, as in the Windows section |
| `windows-gvsbuild-release` | Windows, MSVC | Experimental: Release against gvsbuild, tests off (see \ref windows-msvc-gvsbuild) |
| `windows-gvsbuild-relwithdebinfo` | Windows, MSVC | The same with debug information |
| `windows-gvsbuild-vs` | Windows, MSVC | A Visual Studio solution with Release and RelWithDebInfo |

`cmake --list-presets=all` shows the ones that apply to your host. A workflow preset of the same
name runs configure, build and the unit tests in one command:

```sh
cmake --workflow --preset linux-debug
```

Or step by step:

```sh
cmake --preset linux-debug
cmake --build --preset linux-debug
ctest --preset linux-debug        # unit tests; linux-debug-all adds the regression demos
                                  # when they are enabled (see below)
```

The test presets leave out the `regression` label, like the CI test jobs. On macOS, run
`eval "$(brew shellenv)"` first: `macos-debug` takes its paths from `HOMEBREW_PREFIX`. Personal
presets go in `CMakeUserPresets.json`, which git and Hg ignore. CI runs the `linux-debug`,
`macos-debug` and `windows-debug` workflows, the Linux one with CMake 4.0.7 (see
\ref ci-tooling-overview "CI tooling overview").

# Changing the CMake files {#cmake-conventions}

The build files follow a few rules, so a value is changed in one place:

- **Set a value once.** A list, flag set, path or name goes into one variable or included
  `.cmake` file and is used from there. Examples: the warning lists in `PlatformSettings.cmake`
  (see \ref advanced "Advanced Topics", "The warning-count ratchet"), `XTRKCAD_SANITIZE_FLAGS` in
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

# Dev-build filename hash suffix

Every untagged dev build's *compiled-in* version string (About dialog, `--version` CLI output)
always carries a short VCS-hash fourth component, e.g. `5.4.0.8b67f185` — but by default its
*filename/install path* (binary name, work/prefs directory, package filenames) stays the plain
three-part version, so a new dev build just overwrites the previous one in place, matching what
a developer coming from the historic three-part version expects. Add
`-DXTRKCAD_APPEND_SRC_HASH=ON` to also give the filename/install path its own hash, so successive
dev builds of the same nominal version can install side by side instead of colliding — this is
what CI does automatically (SF #712; see `ProgramVersion.cmake` for the full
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

# Defaults for Release {#release-defaults}

A release has to replace the previous install when a user installs it, the way XTrackCAD
releases always did. Development builds do the opposite: each one carries its version in its
install name so that several can be installed side by side. `XTRKCAD_VERSIONED_INSTALL`
(`ProgramVersion.cmake`, Development Issues #48) chooses between the two. It covers the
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
...) is a pre-release (Development Issues #94). `ProgramVersion.cmake` sets `XTRKCAD_PRERELEASE`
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
changed setting a new name and leave the old one alone (Martin, dev ML #4735).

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
  installed `xtrkcad` package. The Debian version carries the epoch `1:` (SF #149), so a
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

# Advanced/optional local checks {#advanced-optional-local-checks}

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
  `ASAN_OPTIONS=detect_leaks=1:log_path=<dir>/asan` (one report per test process; a `full` run
  writes more than a gigabyte of them, so make room first). Most of what LSan reports there is
  memory that is allocated once and kept until the program exits. It doesn't grow while the
  program runs, so it isn't a leak worth fixing. Expect these, in nearly every process:
  - the main window and its widgets (`wWinMainCreate()`), the icons
    (`wIconCreatePixBufFromResource()`), the fonts and Pango's font cache (`font.c`), rendered
    labels (`RenderToPixbuf()`, `freetypelabel.c`) and the toolbar's wrap box (`eggwrapbox.c`);
  - the recently used lists (`MRUAppendEntry()`, `mrulist.c`);
  - the parameter files read at startup (`ReadParamFile()` and `ReadParams()`, `paramfile.c`);
  - the demo list (`ReadDemo()` in `macro.c`, with its `MakeFullpath()` paths).

  To tell these from a real leak, compare an entry's count with the number of processes that
  report it: memory kept once shows up about the same number of times in every process, while a
  real leak's count grows with what the test does. The check that counts is `MEMCHECK mark` and
  `same` (\ref advanced-optional-local-checks "below"), which sees only memory that grows; a fixed
  leak should get one. The leaks found in 2026-12 that are not fixed yet are Development Issues
  #110 (Undo), #112, #113 (compound copies) and #114 (Bezier and Cornu segments).
- **Valgrind** — `ctest -T memcheck --overwrite MemoryCheckCommand=$(which valgrind)`.
  `-LE gtk-display` here too, for the same GTK3-internals reason.
- **Regression test levels** — `-DXTRKCAD_REGRESSION_LEVEL=critical|ci|full` picks which
  regression tests run; the ones above it are added but disabled, so `ctest` lists them as not run.
  - `critical` (label `regression-critical`): the checks of code that changes data and of bugs
    already fixed, each a few seconds: `RegressionParamCheck.*`, `RegressionNotice.*`,
    `RegressionCompare.*`, `RegressionParams.*`, `RegressionHints.*`, the round-trip fixtures, and round trip and
    Properties on a few small examples. About 4 minutes with the unit tests. The default for a local
    build, and what `regression-windows` and `regression-macos` run on a pull request.
  - `ci` (label `regression-ci`): critical plus every example layout and the demos
    (`RegressionSuite`, or the per-demo tests on Windows). The Linux PR jobs run it, and Windows and
    macOS on `main`.
  - `full` (label `regression`): everything, with the per-demo cold starts, the largest layouts and
    export. The default when `CI` is set; run it before pushing a change to shared code.

  The list of critical tests is at the end of `app/bin/RegressionTests.cmake`. A new test belongs
  there when it checks data-changing code and takes seconds.
- **Regression demo-playback suite** — `-DXTRKCAD_REGRESSION_TESTING=ON` (auto-enabled on Linux
  when `xvfb-run` or an existing `DISPLAY` is found) adds ~47 per-demo `ctest` targets, one per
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
  missing (see [gtk3issues #24](https://sourceforge.net/p/xtrkcad-fork/gtk3issues/24/)). On a
  `REGRESSION FAIL`, each test's `COMMAND` also cats `$HOME/.<binary-name>/xtrkcad.regress` — the
  full actual-vs-expected track dump `CheckRegressionResult()` (`track.c`) writes there — to stdout
  before exiting, so that detail is visible in `ctest --output-on-failure`/`-VV` output instead of
  sitting in a directory the next test's `RegressionCleanHomes` run is about to delete. Every
  regression test also runs with `-d init=1` (`/d init=1` on Windows), which logs each startup
  step (`misc.c`'s `init` category: `createMenus`, `paramFileInit`, ... `Initialization complete`):
  a test that crashes during startup shows the last step it reached. On Windows the option
  character is `/`: a `-` option there is taken as the file to open, and getopt stops at it, so
  the `/T` after it was lost and every test waited in the GUI until its timeout (Development
  Issues #90).
- **`regression-gtk3-standalone` CI job** — runs the per-demo targets individually
  (`ctest --test-dir build -L "^regression$" -LE "regression-ci"`), separately from the
  `regression-gtk3` job's single-process `RegressionSuite` run. The two setups aren't
  interchangeable: some cold-start-only bugs only reproduce standalone (a fresh process, first
  paint) and pass inside the full suite (where the same demo runs warm, after other demos have
  already drained any startup event backlog) — see
  [gtk3issues #21](https://sourceforge.net/p/xtrkcad-fork/gtk3issues/21/)'s `wDrawStart`
  reentrancy and mouse-synthesis bugs, both of which needed this standalone mode to catch.
- **`dmjnss.xtr` excluded from `RegressionSuite` on arm64** — its "join straights cornu" check
  fails deterministically on arm64 Release builds (~0.1 degree cornu-join angle divergence).
  Root cause not yet found: tried and ruled out AArch64 FMA-contraction of `spiro.c`'s
  Newton-Raphson solver (forcing `-ffp-contract=off` on the cornu library had zero effect on the
  actual failing job, so something else is going on). `app/bin/RegressionTests.cmake` excludes it
  from `RegressionSuite`'s demo list whenever `CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64"`
  (see [gtk3issues #28](https://sourceforge.net/p/xtrkcad-fork/gtk3issues/28/)) so CI can still
  gate on the rest of the suite on that architecture. Temporary — remove the exclusion once #28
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
- **Layout round trip (`RegressionRoundTrip.*`)** — one test per layout in `app/lib/examples`: `-T<layout>.xtc`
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
  dialog shows has to be UTF-8, so an example layout has to be saved as UTF-8 too (Development
  Issues #83). The five largest layouts take 20 s to 100 s each, so they're only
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
  a list that allows several, such as Custom Management's. For a text field, `<value>` is the whole text, with
  `\n` for a line break and `\t` for a tab. For a button, and for `ok` and `cancel`, `<value>` is
  `active` or `inactive`: playback presses a button whether or not it's active, so a script checks
  what the user could press (`wControlIsActive()`). `PARAMCHECK <dialog> window shown|hidden`
  checks whether the dialog is open, for instance still open after OK refused its values. A
  `HOTBARSELECT` that finds no object logs `FAIL: playback` and fails the test
  (`PlaybackFail()`), where it used to do nothing; the clicks after it then placed nothing. `FILESELECT <file>` answers the next file dialog without opening it
  (`wFilSelSetPlayback()`); a relative name is in the work directory, which each test has to
  itself. `carnew` follows the car dialog's "New" hints while a car is added (Manage > Car
  Inventory). `carsedit` edits a car and cancels an edit, `carsproto` adds a car of a new
  prototype, `carsdelete` answers No and then Yes to Delete and imports cars whose indexes are
  taken, and `carscsv` exports, deletes and imports the inventory and checks every field. `carfind`
  places a car off screen and presses Find (Development Issues #78); `VIEWCHECK <x> <y>` then checks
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
  been there (dev ML #4676-#4678). Last, a hand-laid turnout with its points on the easement:
  `RemoveTrack()` trims the easement beyond the points, and `TrimJoint()` keeps that easement as
  the rest, with its end where the trim ends, for the turnout to connect to.
  `gapsmax` covers the Gaps report's Maximum gap choice (Development Issues #85): two pairs of
  facing open ends, 0.2 in and 0.6 in apart, give 0, 1 and 2 near-miss rows at Connection
  distance, 0.25 in and 1.0 in (`PARAMCHECK reportsgaps list count`), and reopening the report
  keeps the choice.
  `gapsturntable` covers a sectional turntable drawn as a turnout (Development Issues #88): 8
  positions on a circle, 2 with stall tracks; the saved Gaps report (`gapsturntable_check`,
  against `gapsturntable-expected/`) counts its 6 unused positions as turntable stalls, not open
  ends.
  `shorttracks` covers the Short Tracks report (Development Issues #86): four short straights give
  1, 2, 3 and 4 rows at a Maximum length of 0.5, 1, 2 and 4 in, reopening the report keeps the
  choice, and the report saved at 1 in, with one track flagged as on neither connected track's
  layer, is compared with `testfiles/shorttracks-expected/` (`RegressionParamCheck.shorttracks_check`,
  the same `tools/check-reports-test.sh` as the reports test). The script needs a `REDRAW` after
  the tracks: it resolves their connections, which the report reads.
  `trackclearance` covers the Track Clearance report (Development Issues #87): plain straights
  1.4 and 1.5 in apart are listed, while straights 2 in apart, a crossing, two tracks in line, a
  0.8 in overlap and a track 18 in above another are not; of two Peco #6 sidings, the one run out
  to 1.4 in is listed and the one at 2 in isn't, frog included. It checks the count at every
  Clearance choice and that the choice is remembered, and compares the report saved at 13 ft with
  `testfiles/trackclearance-expected/` (`RegressionParamCheck.trackclearance_check`): 4 rows in 3
  places, the siding's curve and straight being one. Then it deletes track 2 and presses Refresh
  (3 rows, "1 fixed"), undoes the delete (`UNDORESUME`/`UNDOSTEP`) and presses Refresh again
  (4 rows, the restored pair marked "new"), saving the report at each step.
  `mapredraw` deletes a track, then undoes and redoes the delete, and checks the map after each step
  (Development Issues #101). `MAPCHECK count <n>` checks that the map's last full repaint
  (`MapRedraw()`, `mapwindow.c`) drew `<n>` objects; it fails if the map is hidden. A command
  that changes objects repaints the map through `DoRedraw()`; `MainRedraw()` repaints only the main
  canvas, for selection and view changes. Objects drawn onto the map one at a time (new tracks,
  Move, Rotate) aren't counted.
  `loadleak` loads a polygon draw, a text draw, a draw of three segments, a structure with polygons
  and text and a turnout, then clears the layout as File > New does, four times over (Development
  Issues #105). `MEMCHECK mark` after the first two (which fill the caches) remembers how many bytes
  `MyMalloc()` has out (`MyMallocLiveBytes()`, `mymalloc.c`); `MEMCHECK same` after the last two
  fails if there are more. It counts only `MyMalloc()` memory, not `malloc()` or GLib.
  `scaleleak`, `carleak`, `groupleak` and `textleak` check the same way (Development Issues #107):
  changing the scale (the hot bar is rebuilt each time), loading two cars on the layout and clearing
  it, grouping two tracks again under the same title (which replaces the custom definition), and
  loading two text objects and clearing them.
  `paramsearch` searches Parameter Files > Find for "peco", then "atlas", then a word no file has,
  checking the number of files found each time, then clears the filter and closes the dialog. Each
  search frees the previous results (`DestroyCatalog()`, `partcatalog.c`), so in the sanitizer
  build it checks those frees. The counts are the system parameter files that fit HO, so adding or
  removing such a file changes them. The search and index code itself is unit-tested by
  `CatalogTest` (`unittest/catalogtest.c`), on three parameter files of its own.
  `switchmotor` moves a turnout without its switch motor: the motor stands for its turnout (Robert
  Heller, dev ML #4675), so its box has to follow, and Undo gives both back.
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
  the other regression jobs (dev ML #4641).
  The commands also set `NO_AT_BRIDGE=1`: a test run has no session bus, and GTK's accessibility
  bridge would log "AT-SPI: Error retrieving accessibility bus address" every time it starts.
- **What the user is told when something goes wrong (`RegressionNotice.*`)** — `badline` loads a
  layout with a bad number and an unknown line, and `badline_check` checks which tracks survived;
  `newer` opens a file from a newer version, which must not become the current layout (the
  round-trip harness logs `current layout "..."` after loading); `diskfull` (Linux) saves onto
  `/dev/full` and needs the write-failure message; `frozen` checks that Properties doesn't open on a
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
  just saved. `manage` does the same through Manage > Layout Control Elements, for each element type.
- **Hover hints (`RegressionHints.main`)** — every menu item and button of the main window, and of
  Car Inventory, needs a hint in `app/help/tooltiptext.json` (Development Issues #80). With
  `-d missinghints=1` the program prints `Missing Help String: <name>` for each control created
  without one, `(no name)` and its label for a menu item that has no help name at all; the test
  fails on that line. A new control needs a hint, or this test fails. Not on Windows, where the
  output doesn't reach ctest.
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
  side of the bitmap (Development Issues #82).
- **Undo and Redo after each demo (`RegressionUndo.*`)** — `-Tundo:<demo>` runs a demo as usual,
  writing the layout to `undo-before-<slot>.expected` each time an Undo step opens
  (`UndoSetStartHook()`). When the demo ends, `UndoCheckRun()` (`macro.c`) undoes every step Undo
  still holds, at most 10, and compares the layout with the file of that step; then it redoes them,
  comparing with the layout from before each Undo. Redo renumbers the tracks (`RenumberTracks()`),
  so layouts are written and compared with the live tracks numbered 1, 2, 3… in list order
  (`TrackNumbersCompact()`). Level `full`, except `RegressionUndo.dmtotrim.xtr`, which is also
  `regression-ci` so the sanitizer job runs it: Undo of Split Turnout gave the turnout back paths
  that `SetPaths()` had freed (`compound.c`), and a normal build only failed now and then. Data an
  Undo step may still restore goes to `UndoDeferFree()`, not `MyFree()`.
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
  one new layer, "Module - <file>", marked as a module. Same two layouts and labels as above.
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
  the packages are built in, MINGW64 and UCRT64, which link different C runtimes, and runs the
  unit tests too (only `c-tests-windows` runs them otherwise, in MINGW64). It first runs the
  Windows section's `pacman` line from this page as written, so a package renamed in MSYS2 shows
  up there. macOS runners can be scarce, so a `regression-macos`
  job that never starts may need a rerun. Locally, pass
  `-DXTRKCAD_REGRESSION_TESTING=ON`, as the option only defaults on for Linux. Windows has no `RegressionSuite`: it didn't finish within its 900 s, and
  a timeout doesn't show which demo was running, so the per-demo tests are in `regression-ci` there.
  Windows ignores `$HOME` for the work directory, so each test writes `xtrkcad0.ini` into the scratch
  install to get its own, and a failure prints `xtrkcad.regress` and the end of `xtclog.txt` from it.
  The log goes to a file there, so `RegressionCompare.*` only checks the exit code.
- **Visual pre/post diffing (`-d visualdiff=1`)** — the regression suite's `REGRESSION START`/`END`
  blocks compare track coordinates as text, which can miss a change that's obvious in a picture
  (SF #667/#26: a fixture regen silently dropped a join's connector tracks, and the numeric diff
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

# Tool versions

CI pins its runner images and the compilers that gate a build. Every Linux job in
`ci-gtk3.yml`, `release.yml` and `codeql.yml` runs on `ubuntu-24.04` (or `ubuntu-24.04-arm`)
rather than `ubuntu-latest`, which GitHub moved to Ubuntu 26.04 on 2026-10-19. The one exception
is `packages-linux.yml`'s `package-linux-ubuntu`, which also builds the Ubuntu 26.04 `.deb` on
`ubuntu-26.04` (and `ubuntu-26.04-arm`), because a `.deb` built on 24.04 doesn't install on 26.04
(Development Issues #37). The Ubuntu image
fixes cppcheck, clang-tidy, GCC and Clang, so they only change when we move the runners on
purpose. macOS jobs run on `macos-26` (Apple Silicon), plus `macos-26-intel` for the Intel
package in `packages-macos.yml`, with Xcode selected through `DEVELOPER_DIR` (which fixes AppleClang), and Windows jobs run on `windows-2025` with MinGW GCC installed at an exact MSYS2
package version. Homebrew and the rest of MSYS2 (GTK, CMake, libzip and so on) can't be pinned
and still update on their own schedule. `ci-gtk3-preview.yml` runs the toolchain-sensitive jobs
on the next images ahead of a move (see \ref ci-tooling-overview "CI tooling overview"). The
`c-tests-debian` jobs and `packages-linux.yml`'s `package-linux-debian` jobs build inside
`debian:bookworm` and `debian:trixie` containers, so they get those releases' own GCC 12/14,
CMake and GTK; `package-linux-fedora` does the same in `fedora:44` and `fedora:45` containers. The AStyle pin exists specifically because an unpinned version once produced
different formatting output for identical input (SF #638) — if you're chasing a formatting or
doc-generation mismatch against CI, matching these two matters more than matching anything else
in this table.

| Tool | Pin status | Currently tested (as of 2026-10-18 — unpinned rows drift as packages update) |
|------|-----------|------------------------------------------|
| Doxygen | pinned | 1.15.0 (upstream Linux binary, `.github/actions/setup-doxygen`) for the dev-guide jobs (`ci-gtk3.yml`'s `doxygen` and `help-links-check`, `release.yml`'s `package-docs`). The packaging jobs build the User Guide with the OS package instead: apt/Homebrew (unpinned) on Linux/macOS; MSYS2 doxygen (unpinned) in `package-windows`. A pinned MSYS2 doxygen links that day's `libLLVM-<N>.dll` and stops starting at the next LLVM bump: the 1.16.1-4 pin (added because 1.18.0-3 aborted on the User Guide build, 2026-10-05) failed this way on 2026-11-22 |
| ntldd | pinned | `ntldd-r19.7fb9365-4` (MINGW64 and UCRT64 packages), installed with `pacman -U` from its URL in `package-windows` (it collects the DLLs for the ZIP and installer). On 2026-10-25 MSYS2 changed that package's database entry without a version bump, and installing it through `setup-msys2` failed the signature check against the runner image's older database |
| AStyle | pinned | 3.6.13, all platforms (built from source, not the OS package; version set in `tools/astyle-check.sh`) |
| CMake | floor/ceiling only (`3.20`–`4.0`) | 3.28.3 (Linux), 4.4.x (Windows/MSYS2), Homebrew current (macOS) |
| cppcheck | pinned (runner) | 2.13.0 (Ubuntu 24.04) |
| clang-tidy | pinned (runner) | 18.0 (Ubuntu 24.04) |
| GCC (Linux) | pinned (runner) | 13.3.0 (Ubuntu 24.04.4 LTS) |
| Clang (Linux) | pinned (runner) | 18.0 (Ubuntu 24.04) |
| Runner images | pinned | `ubuntu-24.04`, `ubuntu-24.04-arm`, `ubuntu-26.04`(`-arm`) (Ubuntu 26.04 package only), `macos-26`, `macos-26-intel` (Intel package), `windows-2025` |
| AppleClang (macOS) | pinned (Xcode) | Xcode 26.6, Clang 21.0.0 (`.github/actions/select-xcode`) |
| MinGW GCC (Windows) | pinned | 16.2.0-6 (MSYS2 `gcc`/`gcc-libs`, installed with `pacman -U` by `.github/actions/msys2-pin-gcc`) |

To reproduce the pinned Doxygen build locally rather than whatever version your package manager
provides:

```sh
curl -sL -o doxygen.tar.gz \
    "https://github.com/doxygen/doxygen/releases/download/Release_1_15_0/doxygen-1.15.0.linux.bin.tar.gz"
tar xzf doxygen.tar.gz
export PATH="$PWD/doxygen-1.15.0/bin:$PATH"
```

AStyle isn't available as a prebuilt binary from upstream, so CI builds it from source rather
than trusting the OS package (that's the whole point of the pin — see the note above). Reproduce
it the same way:

```sh
ASTYLE_VERSION=3.6.13
curl -sL -o astyle.tar.bz2 \
    "https://sourceforge.net/projects/astyle/files/astyle/astyle%20${ASTYLE_VERSION%.*}/astyle-${ASTYLE_VERSION}.tar.bz2/download"
tar xjf astyle.tar.bz2
make -C "astyle-${ASTYLE_VERSION}/build/gcc" -j"$(nproc)"
export PATH="$PWD/astyle-${ASTYLE_VERSION}/build/gcc/bin:$PATH"
```

Then run the same check as the `astyle-check` gate from the repository root. It warns if your
astyle isn't the pinned version:

```sh
tools/astyle-check.sh
```
