# Moth OS: where this project is going

The owner's plan (2026-12-13). JANUS is the working code base; **Moth OS** is what gets released.

## What the owner wants
- **Open source** on GitHub, in the spirit of Bruce, with a **website** and a way for supporters to fund it.
- A first **Lite** edition **without the SCHOOL / STUDIO split**: one system, not two packed
  together. Later, other editions (minimal, compact, ...).
- Name: **Moth OS**.
- Two logos in `brand/`:
  - `moth-clean.jpg`: the standard logo.
  - `moth-skull.jpg`: for the hacker / experimentation edition; the skull stands for that sharper side.

## Decided
- Licence: **AGPL-3.0** (see `LICENSE`): anyone may use and change it, changed versions must stay open.

## Done
- Lite edition: `firmware/apps/moth`, one system with every app and the Moth theme. Runs on the device
  (2026-12-13); details and memory numbers in `docs/ARCHITECTURE.md`.

- Rename: the screens, the PC app and the docs say Moth OS / Moth Link. The internal `jx_*` names and the card
  folder `/sd/janus/` keep the old name on purpose (files already on people's cards stay where they are).

## Not done yet
- Name check (searched GitHub and the web, 2026-12-14): "MothSynths/MothOS" (about 133 stars) is the firmware of
  the Mothsynth, a small ESP32-based keychain synth and tracker sold on Tindie. A few tiny unrelated repositories are
  called moth-os, and "mothos" is a music act on Bandcamp. So the name is already used by another small embedded
  firmware project. The owner decides whether to keep it.
- Website: built (`site/`, deployed to GitHub Pages by `.github/workflows/pages.yml`, with a browser installer for
  Lite) but **not live yet**: Pages must be switched on (see `AGENTS.md`, Website), and the browser installer has not
  been tried on a device.
- Funding: `.github/FUNDING.yml` and `docs/FUNDING.md` are ready, but no account is filled in yet, so there is no
  Sponsor button. The website says donation links are coming.

## Suggestions for whoever builds it (not decided by the owner)
- Keep a hacker edition to learning and experiments on hardware and networks you own or may test. Jammers,
  attacks on other people's devices and fake login pages are illegal to use in most places and would sink the
  project's reputation and funding.
