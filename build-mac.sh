#!/bin/sh
# Build "Squish Viewer.app" (app/ + quicklook/ extensions), sign, install, register.
# Installs to /Applications (or $INSTALL_DIR); falls back to ~/Applications if /Applications is not writable.
# Signing identity: ad hoc by default; set SIGN_ID="Apple Development" if Quick Look ignores the extensions.
set -eu
ROOT=$(cd "$(dirname "$0")" && pwd)
B="$ROOT/build"
APP="$B/Squish Viewer.app"
INSTALL_DIR="${INSTALL_DIR:-/Applications}"
[ -w "$INSTALL_DIR" ] || INSTALL_DIR="$HOME/Applications"
DEST="$INSTALL_DIR/Squish Viewer.app"
SIGN="${SIGN_ID:--}"
TARGET="$(uname -m)-apple-macos13.0"
LSREG=/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister

rm -rf "$B" && mkdir -p "$APP/Contents/MacOS" "$APP/Contents/PlugIns"
echo "• codec"
clang -O2 -target "$TARGET" -c "$ROOT/sqi_codec.c" -o "$B/sqi_codec.o"

swift_build() { # out, extra args...
  out=$1; shift
  swiftc -O -target "$TARGET" -import-objc-header "$ROOT/sqi.h" "$B/sqi_codec.o" "$ROOT/SquishImage.swift" "$@" -o "$out"
}

echo "• icons"
mkdir -p "$APP/Contents/Resources"
swift "$ROOT/icons/make-icons.swift" "$B/icons" >/dev/null
# file names carry a hash of the icon source: macOS caches icons by name, so a redesign gets a fresh name
ICON_TAG=$(shasum "$ROOT/icons/make-icons.swift" | cut -c1-8)
for icon in AppIcon SquishDoc; do
  iconutil -c icns "$B/icons/$icon.iconset" -o "$APP/Contents/Resources/$icon-$ICON_TAG.icns"
done

echo "• app"
swift_build "$APP/Contents/MacOS/SquishViewer" "$ROOT/app/main.swift"
cp "$ROOT/app/Info.plist" "$APP/Contents/Info.plist"
# unique build number per build: icon/LaunchServices caches are keyed on it
BUILD_NO=$(date +%Y%m%d%H%M%S)
PB=/usr/libexec/PlistBuddy
$PB -c "Set :CFBundleVersion $BUILD_NO" "$APP/Contents/Info.plist"
$PB -c "Set :CFBundleIconFile AppIcon-$ICON_TAG" "$APP/Contents/Info.plist"
$PB -c "Set :CFBundleDocumentTypes:0:CFBundleTypeIconFile SquishDoc-$ICON_TAG" "$APP/Contents/Info.plist"
$PB -c "Set :UTExportedTypeDeclarations:0:UTTypeIconFile SquishDoc-$ICON_TAG" "$APP/Contents/Info.plist"

# extensions: <source folder>:<bundle name>; each folder has Info.plist, extension.entitlements (or quicklook/'s)
for pair in quicklook/preview:SquishPreview quicklook/thumbnail:SquishThumbnail; do
  dir=${pair%%:*}; name=${pair##*:}
  X="$APP/Contents/PlugIns/$name.appex"
  echo "• $dir"
  mkdir -p "$X/Contents/MacOS"
  swift_build "$X/Contents/MacOS/$name" -module-name "$name" -application-extension -parse-as-library \
    "$ROOT/$dir/"*.swift -Xlinker -e -Xlinker _NSExtensionMain
  cp "$ROOT/$dir/Info.plist" "$X/Contents/Info.plist"
  $PB -c "Set :CFBundleVersion $BUILD_NO" "$X/Contents/Info.plist"
  ent="$ROOT/$dir/extension.entitlements"; [ -f "$ent" ] || ent="$ROOT/quicklook/extension.entitlements"
  codesign --force --sign "$SIGN" --entitlements "$ent" "$X"
done
# Spotlight importer (classic .mdimporter): gives Finder the pixel dimensions of .sqi files
echo "• spotlight"
MI="$APP/Contents/Library/Spotlight/SquishImporter.mdimporter"
mkdir -p "$MI/Contents/MacOS"
clang -O2 -target "$TARGET" -bundle "$ROOT/spotlight/importer.c" "$B/sqi_codec.o" \
  -framework CoreFoundation -framework CoreServices -o "$MI/Contents/MacOS/SquishImporter"
cp "$ROOT/spotlight/Info.plist" "$MI/Contents/Info.plist"
$PB -c "Set :CFBundleVersion $BUILD_NO" "$MI/Contents/Info.plist"
codesign --force --sign "$SIGN" "$MI"

codesign --force --sign "$SIGN" "$APP"

echo "• install → $DEST"
mkdir -p "$INSTALL_DIR"
for old in "/Applications/Squish Viewer.app" "$HOME/Applications/Squish Viewer.app"; do   # one registered copy only
  if [ "$old" != "$DEST" ] && [ -d "$old" ]; then "$LSREG" -u "$old" 2>/dev/null || true; rm -rf "$old"; fi
done
rm -rf "$DEST"
ditto "$APP" "$DEST"
rm -rf "$APP"   # only the installed copy should be registered with LaunchServices
touch "$DEST"   # nudge icon caches
"$LSREG" -f -R "$DEST"
pluginkit -a "$DEST/Contents/PlugIns/SquishPreview.appex"
pluginkit -a "$DEST/Contents/PlugIns/SquishThumbnail.appex"
mdimport -r "$DEST/Contents/Library/Spotlight/SquishImporter.mdimporter" 2>/dev/null || true   # register + reindex .sqi files
qlmanage -r >/dev/null 2>&1 || true
qlmanage -r cache >/dev/null 2>&1 || true
echo "done: double-click any .sqi file, or open \"$DEST\""
