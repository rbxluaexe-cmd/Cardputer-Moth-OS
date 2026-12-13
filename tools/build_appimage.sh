set -e
source ~/.cargo/env 2>/dev/null || true
export NVM_DIR="$HOME/.nvm"; [ -s "$NVM_DIR/nvm.sh" ] && . "$NVM_DIR/nvm.sh"
mkdir -p ~/janus-pc
rsync -a --delete --exclude node_modules --exclude src-tauri/target --exclude dist /mnt/c/Janus/pc/ ~/janus-pc/
cd ~/janus-pc
npm ci --silent
npm run tauri build -- --bundles appimage 2>&1 | tail -5
ls -l src-tauri/target/release/bundle/appimage/*.AppImage
cp src-tauri/target/release/bundle/appimage/JANUS*0.2.0*.AppImage /mnt/c/Janus/dist/JANUS-Link.AppImage
ls -l /mnt/c/Janus/dist/JANUS-Link.AppImage
