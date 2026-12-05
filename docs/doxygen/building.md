\page building Building

How to build XTrkCAD and run its tests on Linux, macOS and Windows, the CMake presets, and the
tool versions CI uses. Read it before your first build. Writing and running tests is in
\ref testing "Testing", the CMake conventions are in \ref architecture "Architecture and
Conventions", the release build settings are in \ref process-and-releases "Process and Releases",
and CI and packaging are in \ref advanced "CI and Packaging".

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
\ref advanced "CI and Packaging" page for how to set one up).

\tableofcontents

# Linux (x86_64 and ARM64) {#linux-build-test}

```sh
sudo apt-get install -y cmake ninja-build libgtk-3-dev libcmocka-dev zlib1g-dev libzip-dev \
    libmxml-dev librsvg2-bin gettext doxygen
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DXTRKCAD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

cJSON isn't in this line or in the macOS and Windows ones, on purpose: the source tree has its own
copy in `app/cJSON` (upstream cJSON 1.7.19, see \ref architecture "Architecture and Conventions"), which every build compiles
and links into the program and `genhelp`. A cJSON installed on the system is never used, and the
packages don't need one. The same goes for EggWrapBox (`app/wlib/gtk3lib/wrapbox`) and the
header-only `utlist.h`.

Doxygen builds the User Guide, the help the program opens. Without it the program still builds
and its tests run, but configure warns, and `cmake --install` (and so CPack) stops before it copies
anything, as an installed program without help is incomplete (\devissue{98}). To install
without help anyway, set `XTRKCAD_INSTALL_WITHOUT_HELP` in the environment; the regression tests'
own scratch install (`RegressionInstall`) and the experimental MSVC CI job do. The same goes for
macOS and Windows below.

CI adds `xvfb` and runs tests under `xvfb-run` because its runners have no display; a normal
desktop session doesn't need that wrapper. The ARM64 and Clang (`-DCMAKE_C_COMPILER=clang`)
variants use the identical steps otherwise.

This plain `ctest` also picks up the demo-playback regression tests: `XTRKCAD_REGRESSION_TESTING`
auto-enables on Linux whenever `DISPLAY` is set (any normal desktop session) or `xvfb-run` is
found, with no extra flag needed. See the
"Regression demo-playback suite" note in
\ref advanced-optional-local-checks "Regression tests and other local checks" for a known
false-failure case (\devissue{21}) this can surface.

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
Help Book, so it is OFF by default (\devissue{64}).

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
`mingw-w64-x86_64` in MINGW64), so one command installs the right packages in either, with one
exception: MSYS2 no longer builds `mxml` for MINGW64, so there the line stops with "target not
found: mingw-w64-x86_64-mxml". In MINGW64, leave `mxml` out: the program then builds without SVG
export (see below). Use UCRT64 to get it. What the MINGW64 package does about it is still open
(\devissue{121}). CI runs this `pacman` line as it is written here, in UCRT64, so keep it on one
line and starting the same way: see \ref ci-doc-inputs "Doc files that CI reads".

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
`build`, it says the configuration files could not be located and exits (\devissue{95}).
Start it from the MSYS2 shell, so the GTK DLLs are found on the `PATH`, and run the install line
again after each build.

Keep a build directory to one environment: libraries and programs built against one C runtime
don't mix with the other's. Make a new build directory when you change shells.

SVG export needs MiniXML (`mxml` in the `pacman` line, `libmxml.a` in the MSYS2 prefix). Configure
says whether it found it: "MiniXML found: SVG export is enabled". Without it the program builds
with no SVG export. The CI and package jobs pass `-DXTRKCAD_REQUIRE_SVG=ON`, which makes a missing
MiniXML fail configure instead: before \devissue{96}, `FindMiniXML.cmake` only looked for
MSVC's `mxmlstat.lib` on Windows, and the Windows builds had no SVG export without anyone noticing.

Both Mini-XML 3 and 4 work (\devissue{99}). Mini-XML 4 changed how a document is saved,
so `svgformat.c` picks the API with `MXML_MAJOR_VERSION` from `mxml.h`; only `SvgSaveFile()` and
its whitespace callback differ. Mini-XML 4 installs beside 3, as `include/libmxml4/mxml.h` and
`libmxml4`: `FindMiniXML.cmake` finds the header first, mxml 3's where both are installed, and
takes the library names from its version. Today Homebrew and Debian testing have mxml 4, the
other platforms 3; CI builds mxml 4 in the `c-tests-debian (forky)` job.

On macOS, `libmxml` in the `brew` line gives SVG export (\devissue{97}). The static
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

CI builds this way in `ci-windows-msvc.yml` (advisory for now, \devissue{60}). Instead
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

To install successive dev builds side by side, see \ref dev-build-hash-suffix "Dev-build hash suffix"; for the release settings, see \ref release-defaults "Defaults for Release".

# Tool versions

CI pins its runner images and the compilers that gate a build. Every Linux job in
`ci-gtk3.yml`, `release.yml` and `codeql.yml` runs on `ubuntu-24.04` (or `ubuntu-24.04-arm`)
rather than `ubuntu-latest`, which GitHub moved to Ubuntu 26.04 on 2026-10-19. The one exception
is `packages-linux.yml`'s `package-linux-ubuntu`, which also builds the Ubuntu 26.04 `.deb` on
`ubuntu-26.04` (and `ubuntu-26.04-arm`), because a `.deb` built on 24.04 doesn't install on 26.04
(\devissue{37}). The Ubuntu image
fixes cppcheck, clang-tidy, GCC and Clang, so they only change when we move the runners on
purpose. macOS jobs run on `macos-26` (Apple Silicon), plus `macos-26-intel` for the Intel
package in `packages-macos.yml`, with Xcode selected through `DEVELOPER_DIR` (which fixes AppleClang), and Windows jobs run on `windows-2025` with MinGW GCC installed at an exact MSYS2
package version. Homebrew and the rest of MSYS2 (GTK, CMake, libzip and so on) can't be pinned
and still update on their own schedule. `ci-gtk3-preview.yml` runs the toolchain-sensitive jobs
on the next images ahead of a move (see \ref ci-tooling-overview "CI tooling overview"). The
`c-tests-debian` jobs and `packages-linux.yml`'s `package-linux-debian` jobs build inside
`debian:bookworm` and `debian:trixie` containers, so they get those releases' own GCC 12/14,
CMake and GTK; `package-linux-fedora` does the same in `fedora:44` and `fedora:45` containers. The AStyle pin exists specifically because an unpinned version once produced
different formatting output for identical input (\sfbug{638}) — if you're chasing a formatting or
doc-generation mismatch against CI, matching these two matters more than matching anything else
in this table.

| Tool | Pin status | Currently tested (checked against the workflows 2026-12-04 — unpinned rows drift as packages update) |
|------|-----------|------------------------------------------|
| Doxygen | pinned | 1.15.0 (upstream Linux binary, `.github/actions/setup-doxygen`) for the dev-guide jobs (`ci-gtk3.yml`'s `doxygen` and `help-links-check`, `release.yml`'s `package-docs`). The packaging jobs build the User Guide with the OS package instead: apt/Homebrew (unpinned) on Linux/macOS; MSYS2 doxygen (unpinned) in `package-windows`. A pinned MSYS2 doxygen links that day's `libLLVM-<N>.dll` and stops starting at the next LLVM bump: the 1.16.1-4 pin (added because 1.18.0-3 aborted on the User Guide build, 2026-10-05) failed this way on 2026-11-22 |
| ntldd | pinned | `ntldd-r19.7fb9365-4` (MINGW64 and UCRT64 packages), installed with `pacman -U` from its URL in `package-windows` (it collects the DLLs for the ZIP and installer). On 2026-10-25 MSYS2 changed that package's database entry without a version bump, and installing it through `setup-msys2` failed the signature check against the runner image's older database |
| cJSON | bundled | 1.7.19, the copy in `app/cJSON`, built with the program on every platform (\devissue{109}); a system cJSON is never used |
| AStyle | pinned | 3.6.13, all platforms (built from source, not the OS package; version set in `tools/astyle-check.sh`) |
| CMake | floor/ceiling (`3.20`–`4.0`); pinned for `cmake-presets` | 4.0.7 in the `cmake-presets` job (Kitware binary, `.github/actions/setup-cmake`); otherwise 3.28.3 (Linux), 4.4.x (Windows/MSYS2), Homebrew current (macOS) |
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
