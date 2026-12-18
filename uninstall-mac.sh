#!/bin/sh
# Remove Squish Viewer.app (from /Applications and ~/Applications) and its Quick Look extensions.
LSREG=/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister
found=0
for DEST in "/Applications/Squish Viewer.app" "$HOME/Applications/Squish Viewer.app"; do
  [ -d "$DEST" ] || continue
  found=1
  pluginkit -r "$DEST/Contents/PlugIns/SquishPreview.appex" 2>/dev/null
  pluginkit -r "$DEST/Contents/PlugIns/SquishThumbnail.appex" 2>/dev/null
  "$LSREG" -u "$DEST" 2>/dev/null
  rm -rf "$DEST"
  echo "removed $DEST"
done
[ $found = 1 ] || { echo "not installed"; exit 0; }
qlmanage -r >/dev/null 2>&1
qlmanage -r cache >/dev/null 2>&1
