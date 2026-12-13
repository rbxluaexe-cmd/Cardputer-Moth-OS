# Third-party code in JANUS Link

- **LAME MP3 encoder** (via the `mp3lame-sys` / `mp3lame-encoder` crates), LGPL-3.0 / LAME's LGPL. It is compiled
  from source and **statically linked** into the app. Source: https://lame.sourceforge.io and the
  `mp3lame-sys` crate on crates.io. The LGPL lets you replace LAME with a modified version: the full source of this
  app is in this repository (`pc/`), so you can rebuild it against your own LAME with `npm run tauri build`.
- **Symphonia** (audio decoding: MP3, WAV, FLAC, OGG/Vorbis, M4A/AAC/ALAC), MPL-2.0.
- **rubato** (resampling), MIT. **hound** (WAV), Apache-2.0. **id3** (tags), MIT. **serialport**, MPL-2.0.
- **Tauri** and its dependencies, MIT / Apache-2.0.
- **three.js** (3D scene editor in the Games tab; includes OrbitControls and TransformControls), MIT.
  https://threejs.org. Bundled into the app's web assets.
- **CodeMirror 6** (`codemirror`, `@codemirror/view|state|language|commands|lint`, and `@codemirror/legacy-modes` for the
  Lua highlighter), MIT. https://codemirror.net. Bundled into the app's web assets.
- **Luau** (the script compiler, `ref/luau` Compiler + Bytecode + Ast + Common, compiled into the app by `build.rs`
  with the `cc` crate), MIT, Copyright Roblox Corporation. Same commit as the VM on the device. https://luau.org
