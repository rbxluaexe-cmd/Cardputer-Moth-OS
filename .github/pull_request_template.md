## What this changes

## Tested
- Device (which board, which edition) and what you checked on it:
- PC systems you tested on:
- Not tested:

## Checklist (see CONTRIBUTING.md)
- [ ] One topic in this pull request.
- [ ] Tests that need no device pass (`tools\luau\build.ps1 -Test`, `tools\sim\core_test.ps1`,
      `tools\tests\calc_test.ps1`; in `pc/`: `npm test`, `npx tsc --noEmit`, `cargo test` in `pc/src-tauri`).
- [ ] Free memory before and after, if it allocates (`python -I tools/jx.py cmd stat`):
- [ ] UI change: a simulator screenshot (`tools\sim\build.ps1`) and, if you can, one from the device.
- [ ] No SD formatting or deleting user files without asking, no eFuses, no secure boot or flash encryption.
