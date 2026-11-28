# Phase 05 — Polish & v0.1.0 release ✅CP

## Amaç / Goal
A stranger can install LanPlay from the release zip, add their console, and play, using only the README.

## Bloklayan / Blocker
- Phase 04 ✅.
- ❓ **D-005** (public name + final title ID). Stop and ask if still open.
- Human Setup **H7** for screenshots and store/community submissions.

## Kapsam / Scope
1. Stream settings view → `/download0/lan_settings.json`: resolution 720p / 1080p (1440p / 2160p labelled "experimental"), FPS 30/60, bitrate presets, codec H.265/H.264, stats overlay on/off. Applied to `ChiakiConnectInfo.video_profile`.
2. Error screens for common quit reasons (`RP_IN_USE`, `CONNECTION_REFUSED`, `REMOTE_DISCONNECTED`, version mismatch, login PIN required) with one-line fixes.
3. Controls help overlay (Options+Circle to exit; PS button behaviour).
4. Apply the D-005 identity: `param.json`, icon (`sce_sys/icon0.png`, 512×512, user-provided or simple original artwork), CI artifact names (`LanPlay-PS5.zip/.ffpkg/.ffpfsc`).
5. README.md (replace the upstream one, keep attribution): what it is, requirements, install (folder zip → `/data/homebrew/`), add console (PIN / import), troubleshooting table, legal/unofficial disclaimer, license + source link. Update NOTICE.md for new files.
6. Tag `v0.1.0` via GitHub Actions (push of the tag requires the user's approval); release notes with known issues.

## Kapsam DIŞI / Out of scope
Internet play, HDR, new features from the backlog.

## Kabul kriterleri / Acceptance criteria
- [ ] Each settings value change is observable (stats overlay resolution/bitrate) — Human-verify for 720p and 1080p.
- [ ] CI on the tag produces zip + ffpkg + ffpfsc + `PS5-SHA256SUMS`, all checks green.
- [ ] Human-verify: one of the other two developers installs from the release zip on their own jailbroken PS5 following only the README, and streams.
- [ ] Full regression list in TESTING.md passes.
- [ ] Secret hygiene check passes.

## ✅CP
Commit `chore(phase-5): v0.1.0 release prep`; tag after user approval.
