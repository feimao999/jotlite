#!/usr/bin/env bash
set -euo pipefail

STAGE_DIR="$1"
VERSION_RAW="$2"
OUT_DEB="$3"

# Debian versions must start with a digit (strip leading 'v' if present)
DEB_VER="${VERSION_RAW#v}"
WORK_DIR="$(mktemp -d)"
trap 'rm -rf "$WORK_DIR"' EXIT

PKG_ROOT="$WORK_DIR/jotlite_${DEB_VER}_amd64"
mkdir -p \
  "$PKG_ROOT/DEBIAN" \
  "$PKG_ROOT/opt/jotlite" \
  "$PKG_ROOT/usr/bin" \
  "$PKG_ROOT/usr/share/applications" \
  "$PKG_ROOT/usr/share/icons/hicolor/128x128/apps" \
  "$PKG_ROOT/usr/share/pixmaps"

cp -a "$STAGE_DIR/." "$PKG_ROOT/opt/jotlite/"
chmod 0755 "$PKG_ROOT/opt/jotlite/jotlite.sh" "$PKG_ROOT/opt/jotlite/bin/jotlite"
ln -s /opt/jotlite/jotlite.sh "$PKG_ROOT/usr/bin/jotlite"

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
cp "$SCRIPT_DIR/jotlite.desktop" "$PKG_ROOT/usr/share/applications/jotlite.desktop"
cp "$SCRIPT_DIR/../../resources/icons/128x128.png" "$PKG_ROOT/usr/share/icons/hicolor/128x128/apps/jotlite.png"
cp "$SCRIPT_DIR/../../resources/icons/128x128.png" "$PKG_ROOT/usr/share/pixmaps/jotlite.png"

INSTALLED_KB="$(du -sk "$PKG_ROOT/opt" "$PKG_ROOT/usr" | awk '{s+=$1} END {print s}')"

cat <<EOF > "$PKG_ROOT/DEBIAN/control"
Package: jotlite
Version: ${DEB_VER}
Section: editors
Priority: optional
Architecture: amd64
Installed-Size: ${INSTALLED_KB}
Depends: libc6, libgl1, libxkbcommon0, libfontconfig1, libdbus-1-3
Recommends: libxcb-cursor0
Maintainer: JotLite <noreply@github.com>
Homepage: https://github.com/feimao999/jotlite
Description: Lightweight zero-WebView native Markdown note-taking app
 JotLite is an offline-first Markdown & WYSIWYG note-taking application with
 SQLite FTS5 search, E2EE sync, revision history, attachments, and Joplin
 compatibility, powered by native Qt 6 Widgets and Rust.
EOF

cat <<'EOF' > "$PKG_ROOT/DEBIAN/postinst"
#!/usr/bin/env bash
set -e
if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database -q /usr/share/applications || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
  gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
fi
EOF

cat <<'EOF' > "$PKG_ROOT/DEBIAN/postrm"
#!/usr/bin/env bash
set -e
if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database -q /usr/share/applications || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
  gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || true
fi
EOF

chmod 0755 "$PKG_ROOT/DEBIAN/postinst" "$PKG_ROOT/DEBIAN/postrm"

dpkg-deb --root-owner-group --build "$PKG_ROOT" "$OUT_DEB"
ls -lh "$OUT_DEB"
