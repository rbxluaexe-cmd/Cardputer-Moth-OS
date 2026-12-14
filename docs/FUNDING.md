# Supporting Moth OS: setup notes for the maintainer

Moth OS is free software (AGPL-3.0). Donations never unlock features: every build, tool and document stays free.

## Turning on the Sponsor button
1. Create the account(s) on the platforms you want (the maintainer does this; nothing is created automatically).
2. Uncomment and fill in the matching lines in `.github/FUNDING.yml`. GitHub then shows a **Sponsor** button on the
   repository page with a link for each platform.
3. The README's "Support the project" section points to the Sponsor button, so it needs no change. Add direct links
   there only if you want them.

| Platform | Good for | `FUNDING.yml` key |
|---|---|---|
| GitHub Sponsors | Monthly or one-off support from GitHub users; no fee on personal accounts | `github` |
| Ko-fi | One-off tips, no account needed for donors | `ko_fi` |
| Buy Me a Coffee | One-off tips and memberships | `buy_me_a_coffee` |
| Liberapay | Recurring donations, run by a non-profit, open source itself | `liberapay` |
| Open Collective | Transparent public budget, useful once there are several maintainers | `open_collective` |
| Patreon | Memberships with posts for supporters | `patreon` |

## Rules worth keeping
- Say what money is used for (hardware for testing, hosting the website, time).
- Never sell or promise features only for donors: AGPL-3.0 lets anyone rebuild and share every version anyway.
- Hardware sent for testing (other Cardputer revisions, Grove sensors) is a useful kind of support too.
