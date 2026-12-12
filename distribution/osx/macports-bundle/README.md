# Self-contained XTrkCAD.app from MacPorts (work in progress)

Development Issues #128. Homebrew no longer builds Intel packages, so the Intel
macOS package is to be built against MacPorts' GTK3 (`+quartz -x11`) and shipped
as a self-contained app in a DMG, which needs neither Homebrew nor MacPorts.

- `xtrkcad.bundle`: the gtk-mac-bundler description of `XTrkCAD.app`
- `launcher.sh`: `Contents/MacOS/XTrkCAD`, which sets GTK's and XTrkCAD's paths
  inside the bundle and starts `XTrkCAD-bin`

To build it on a Mac with MacPorts installed, from the top of the source tree:

    tools/macos-macports-bundle.sh --ports

`--ports` installs the MacPorts packages it needs (with sudo); leave it out
once they're there. The app and the DMG end up in `build-macports/`.

Not done yet: the SVG image loader (MacPorts' prebuilt librsvg can't be
relocated into the bundle), translations, the Info.plist text, signing.
