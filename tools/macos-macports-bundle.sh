#!/bin/sh
# Build XTrackCAD against MacPorts' GTK3 and make a self-contained
# XTrkCAD.app and DMG (Development Issues #128). Meant for Intel Macs, where
# Homebrew no longer has prebuilt packages; works on Apple Silicon too.
#
# Usage: tools/macos-macports-bundle.sh [--ports] [work dir]
#
#   --ports   first install the MacPorts packages it needs (sudo), with the
#             +quartz -x11 variants. Needs MacPorts installed in /opt/local
#             (https://www.macports.org/install.php). Ports already installed
#             with +x11 must be uninstalled first, or the install fails.
#   work dir  where the build, the bundle and the DMG go (default:
#             ./build-macports, next to the source tree)
#
# Run it from the top of the source tree. It builds with /opt/local only on
# the PATH; Homebrew in /usr/local can still leak in on Intel (Apple's
# compiler searches /usr/local/include), so the script stops if the program
# or anything in the bundle links a library outside /opt/local or the
# bundle. It checks:
#   - the unit tests pass
#   - no file in XTrkCAD.app links a library in /opt/local or /usr/local
#   - XTrkCAD.app prints its version (-V)
# and leaves XTrkCAD.app and xtrkcad-<name>-macos-<arch>.dmg in the work dir.
# Open the app from there, or the DMG, to try it.

set -eu

PORTS=0
if [ "${1:-}" = "--ports" ]; then
	PORTS=1
	shift
fi
SRC=$(pwd)
WORK=${1:-$SRC/build-macports}
GMB_COMMIT=fbc6ffd1590cec6fef6e17ec19b6aa00ce01ca6d
ARCH=$(uname -m)

[ -f "$SRC/distribution/osx/macports-bundle/xtrkcad.bundle" ] ||
	{ echo "run it from the top of the XTrackCAD source tree"; exit 1; }
[ -x /opt/local/bin/port ] ||
	{ echo "MacPorts isn't installed in /opt/local"; exit 1; }

export PATH=/opt/local/bin:/opt/local/sbin:/usr/bin:/bin:/usr/sbin:/sbin
export PKG_CONFIG_PATH=/opt/local/lib/pkgconfig
step() { echo; echo "=== $*"; }

if [ $PORTS -eq 1 ]; then
	step "Install MacPorts packages (+quartz -x11)"
	sudo port -N install pkgconfig ninja cmake gtk3 cmocka libzip librsvg \
		mxml doxygen +quartz -x11
fi

step "Configure and build in $WORK/build"
mkdir -p "$WORK"
GTK_LDFLAGS=$(pkg-config --libs-only-L gtk+-3.0)
cmake -B "$WORK/build" -S "$SRC" -G Ninja \
	-DCMAKE_BUILD_TYPE=Release \
	-DXTRKCAD_TESTING=ON \
	-DCMAKE_PREFIX_PATH=/opt/local \
	-DCMAKE_EXE_LINKER_FLAGS="$GTK_LDFLAGS" \
	-DXTRKCAD_USE_APPLEHELP=OFF -DXTRKCAD_USE_BROWSER=ON \
	-DXTRKCAD_REQUIRE_SVG=ON
cmake --build "$WORK/build"

step "Unit tests"
ctest --test-dir "$WORK/build" -LE regression --output-on-failure

step "Libraries the program links"
otool -L "$WORK"/build/app/bin/xtrkcad*
if otool -L "$WORK"/build/app/bin/xtrkcad* | grep -q '/usr/local/'; then
	echo "the program links a library from /usr/local (Homebrew?)"; exit 1
fi

step "Stage the installed program"
rm -rf "$WORK/inst" "$WORK/bundle"
cmake --install "$WORK/build" --prefix "$WORK/inst" > /dev/null
set -- "$WORK"/inst/bin/xtrkcad*
[ $# -eq 1 ] || { echo "expected one program in $WORK/inst/bin: $*"; exit 1; }
PROG=$(basename "$1")
VERSION=$("$WORK/build/app/bin/$PROG" -V 2>/dev/null |
	sed -n 's/^Version: //p' || true)
B="$WORK/bundle"
mkdir -p "$B/stage/bin" "$B/stage/share"
cp "$SRC"/distribution/osx/macports-bundle/xtrkcad.bundle \
	"$SRC"/distribution/osx/macports-bundle/launcher.sh \
	"$SRC"/distribution/osx/gtk-bundle/xtrkcad-logo.icns "$B/"
cp "$1" "$B/stage/bin/xtrkcad"
cp -R "$WORK/inst/share/$PROG" "$B/stage/share/data"
printf '%s\n' "$PROG" > "$B/stage/program-name"
sed -e 's/<string>XtrkCAD<\/string>/<string>XTrkCAD<\/string>/' \
	-e "s/@XTRKCAD_FILE_VERSION@/${VERSION:-0}/g" \
	-e 's/<string>10.10<\/string>/<string>11.0<\/string>/' \
	"$SRC/distribution/osx/gtk-bundle/info-xtrkcad.plist.in" > "$B/stage/Info.plist"
echo "program $PROG, version ${VERSION:-unknown}"

step "gtk-mac-bundler (upstream, commit $GMB_COMMIT)"
# MacPorts' gtk-mac-bundler port (0.7.4) still copies lib/charset.alias and
# stops because MacPorts has none; upstream's master doesn't.
if [ ! -d "$WORK/gtk-mac-bundler" ]; then
	curl -fsSL -o "$WORK/gmb.tar.gz" \
		"https://gitlab.gnome.org/GNOME/gtk-mac-bundler/-/archive/$GMB_COMMIT/gtk-mac-bundler-$GMB_COMMIT.tar.gz"
	mkdir "$WORK/gtk-mac-bundler"
	tar -xzf "$WORK/gmb.tar.gz" -C "$WORK/gtk-mac-bundler" --strip-components 1
fi

step "Bundle"
(cd "$B" && python3 -c 'import sys; sys.path.insert(0, sys.argv[1]); import bundler.main; bundler.main.main(sys.argv[2:])' \
	"$WORK/gtk-mac-bundler" xtrkcad.bundle)
APP="$B/out/XTrkCAD.app"
[ -d "$APP" ] || { echo "gtk-mac-bundler made no XTrkCAD.app"; exit 1; }
rm -rf "$WORK/XTrkCAD.app"
mv "$APP" "$WORK/XTrkCAD.app"
APP="$WORK/XTrkCAD.app"
du -sh "$APP"

step "Nothing in the bundle links outside it"
find "$APP" -type f | while read -r f; do
	file "$f" | grep -q Mach-O || continue
	otool -L "$f" | tail -n +2 | awk '{print $1}' |
		grep -E '^/(opt|usr/local)/' | sed "s|^|$f: |" || true
done > "$WORK/outside-links.txt"
if [ -s "$WORK/outside-links.txt" ]; then
	cat "$WORK/outside-links.txt"
	echo "$(wc -l < "$WORK/outside-links.txt") links point outside the bundle"
	exit 1
fi

step "-V"
"$APP/Contents/MacOS/XTrkCAD" -V

step "DMG"
DMG="$WORK/xtrkcad-$PROG-macos-$ARCH.dmg"
rm -rf "$WORK/dmg" "$DMG"
mkdir "$WORK/dmg"
cp -R "$APP" "$WORK/dmg/"
ln -s /Applications "$WORK/dmg/Applications"
hdiutil create -volname XTrkCAD -srcfolder "$WORK/dmg" -ov -format UDZO "$DMG"
rm -rf "$WORK/dmg"
echo
echo "Done: $APP"
echo "      $DMG"
