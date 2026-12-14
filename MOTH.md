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

## Not done yet
- Name check: nobody has checked whether "Moth OS" is already taken.
- Website and funding: the website is built (`site/`, deployed to GitHub Pages by `.github/workflows/pages.yml`,
  with a browser installer for Lite) but **not live yet**: Pages must be switched on (see `AGENTS.md`, Website), and
  the browser installer has not been tried on a device. Donation accounts are **not chosen**: the site says links
  are coming (setup notes in `docs/FUNDING.md`).
- The code, screens and PC app still say JANUS.

## Suggestions for whoever builds it (not decided by the owner)
- Keep a hacker edition to learning and experiments on hardware and networks you own or may test. Jammers,
  attacks on other people's devices and fake login pages are illegal to use in most places and would sink the
  project's reputation and funding.
