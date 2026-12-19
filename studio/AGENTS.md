# RRMODS Studio contributor instructions

Read `docs/ARCHITECTURE.md` before editing, `CONTRIBUTING.md` for setup, recipes and the PR
checklist, and `docs/ROADMAP.md` for the current audit/remediation tracker. Studio follows the RRMODS
version in `source/config/RRMODS.txt`, on XDJ-RR firmware **1.08 only**.

- Derive from the repository first: a new RRMODS module, setting, README section or release should
  need no Studio edit. Hand-written lists only improve what is derived. A test may fail on drift only
  where a person must act, and its message says what to do. Deriving never loosens a safety check:
  file allowlists, digests, release host and name, and firmware 1.08 stay hand-written and strict.

- Static GitHub Pages app: vanilla HTML/CSS/ES modules, no backend, telemetry or third-party
  runtime/CDN assets. Keep workflows local and paths relative. Document browser storage/exports
  honestly. Exactly six sections, in the architecture's order.
- Use Emulator as the public section name and `#emulate` in URLs. Preserve existing `#simulate` and `#emulator` links. Package a complete
  Studio snapshot for each PR or reviewed preview, including its own rebuilt WASM, public configuration
  and documentation. The `Studio` workflow checks every revision; publishing to Pages is a reviewed
  maintainer action.
- Preserve configuration comments/order/unknown keys where possible; test parse/edit/export/
  reparse round trips. Require explicit USB backup, target inspection, manifest, confirmation,
  read-back verification and safe recovery instructions. A package preview is not installation.
- Label diagnostics and emulator results by evidence. File integrity, simulated frames and
  timing/hardware qualification are different claims. No fake audio. The play screen is a
  redrawn stock layout with original pixels: no vendor graphics, fonts or captures.
- `wasm/menu.wasm` runs RRMODS' production core and modules on a simulated player in `wasm/`.
  Never fork their logic into JavaScript or C; model only the stock player. Rebuild `menu.wasm` with
  any change to `wasm/` or `source/src`. Keep reset/step/key/player/snapshot deterministic. The
  simulated player follows the manual and the modules' notes; say "estimate" where nothing does. Never
  claim it proves that injection, hooks or timing work on a unit.
- Do not add keys, firmware, `rbp`, device libraries, Pioneer/AlphaTheta code or graphics,
  vendor captures, credentials, personal music/USB data, or unreviewed third-party material.
  Preserve licence notices and review schema/parser licences before reuse.
- **Do not run RRMODS debug, research, injection or hardware scripts from Studio work.** Studio
  must not inject, flash or control a player. Production RRMODS firmware/source and release
  behavior are unaffected; this package is only a companion.
- Preserve unrelated source and test changes in the working tree.
- Run `npm run verify` (`npm run check` plus `npm run check:browser`) for Studio. Update tests with
  schema and contract changes; include accessibility, phone layout and missing-WASM behaviour. Node
  tooling is development-only. Never stop or take over a server you did not start (existing local runs); stop your own by PID, never with `pkill -f`.
- Do not commit, push or create a PR unless the user explicitly asks. Do not mutate git history
  or git configuration. Keep changes minimal and report files changed and checks actually run.
