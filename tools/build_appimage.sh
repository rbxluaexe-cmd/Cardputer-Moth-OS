#!/usr/bin/env bash
# Builds the Moth Link AppImage on Linux (or in WSL from a Windows checkout) and copies it to dist/.
# The build runs in ~/moth-build so a Windows drive's slow file system and Windows node_modules are not used.
# Needs Node 24, Rust, and Tauri's Linux packages (webkit2gtk-4.1, librsvg2, patchelf; see tauri.app prerequisites).
set -e
source ~/.cargo/env 2>/dev/null || true
export NVM_DIR="$HOME/.nvm"; [ -s "$NVM_DIR/nvm.sh" ] && . "$NVM_DIR/nvm.sh"
repo="$(cd "$(dirname "$0")/.." && pwd)"
work=~/moth-build
mkdir -p "$work/ref"
rsync -a --delete --exclude node_modules --exclude src-tauri/target --exclude dist "$repo/pc/" "$work/pc/"
rsync -a --delete --exclude .git "$repo/ref/luau/" "$work/ref/luau/"   # build.rs compiles the Luau compiler
rsync -a --delete "$repo/docs/" "$work/docs/"   # the Games tab shows docs/GAME_API.md, MICROBIT.md, SCRATCH.md
cd "$work/pc"
npm ci --silent
npm run tauri build -- --bundles appimage 2>&1 | tail -5
img=$(ls -t src-tauri/target/release/bundle/appimage/*.AppImage | head -1)
mkdir -p "$repo/dist"
cp "$img" "$repo/dist/Moth-Link.AppImage"
ls -l "$repo/dist/Moth-Link.AppImage"
