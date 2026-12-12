#!/bin/sh
# Launcher of the self-contained XTrkCAD.app (Development Issues #128):
# points GTK and XTrkCAD at the libraries and data inside the bundle, then
# runs the program, which gtk-mac-bundler installed as <launcher>-bin.

name=$(basename "$0")
bundle=$(cd "$(dirname "$0")/../.." && pwd)
bundle_res="$bundle/Contents/Resources"
bundle_lib="$bundle_res/lib"
bundle_data="$bundle_res/share"
bundle_etc="$bundle_res/etc"

export XDG_CONFIG_DIRS="$bundle_etc/xdg"
export XDG_DATA_DIRS="$bundle_data"
export GTK_DATA_PREFIX="$bundle_res"
export GTK_EXE_PREFIX="$bundle_res"
export GTK_PATH="$bundle_res"
export GTK_IM_MODULE_FILE="$bundle_etc/gtk-3.0/gtk.immodules"
export GDK_PIXBUF_MODULE_FILE="$bundle_lib/gdk-pixbuf-2.0/2.10.0/loaders.cache"
export GSETTINGS_SCHEMA_DIR="$bundle_data/glib-2.0/schemas"
export PANGO_LIBDIR="$bundle_lib"
export PANGO_SYSCONFDIR="$bundle_etc"

# XTrkCAD finds its data through <program name>LIB (wlibLibDirEnvVar(),
# prerelease.c): xtrkcad -> XTRKCADLIB, xtrkcad-5.4.0 -> XTRKCAD_5_4_0LIB.
# The bundle records the program name in Resources/program-name.
prog=$(cat "$bundle_res/program-name" 2>/dev/null || echo xtrkcad)
var=$(printf '%sLIB' "$prog" | tr 'a-z' 'A-Z' | tr -c 'A-Z0-9\n' '_')
export "$var=$bundle_data/xtrkcad-data"

# Finder adds -psn_... on old macOS versions.
case "$1" in -psn_*) shift ;; esac

exec "$bundle/Contents/MacOS/$name-bin" "$@"
