# Automatic updates

**Status:** active (2026-12-13): the releases are in `nurdiloyd/ghost-engine` (D7, M4) and the first one there is Windows' b1272 (D8, M5); the Mac's waits on its OpenGL path, and with it 843/844's move to the new feed and `ghost-engine-releases` archived.

## Goal

A copy of Ghost Engine a user downloaded finds a newer build by itself, asks,
and replaces itself with it — signed, notarized and checked against a key only
the developer holds. macOS first; Windows is not in this plan.

## Decisions

- **D1 (user, 2026-10-25).** Sparkle 2. The update archives are the notarized
  zips `export.sh` makes, attached to releases of a separate public repository,
  `nurdiloyd/ghost-engine-releases` (this one stays private); the feed is
  `https://nurdiloyd.github.io/ghost-engine-releases/appcast.xml`, served by
  that repository's GitHub Pages. Superseded by D7 for every build after 844.
- **D2.** Only an exported build updates. The updater starts only when the
  bundle's Info.plist carries `SUFeedURL` and `SUPublicEDKey`, which
  `export.sh` writes; a Debug bundle has neither, so it never replaces itself
  with a release.
- **D3.** Ghost Engine is not sandboxed, so Sparkle's XPC services are left out
  of the bundle (Sparkle's documentation allows it), and what remains —
  `Autoupdate`, `Updater.app`, the framework — is signed with the export's
  Developer ID and the hardened runtime, inside out, without the editor's
  entitlements.
- **D4.** The appcast is written by our own script, not `generate_appcast`:
  every release has its own download URL under its tag, which
  `generate_appcast`'s one `--download-url-prefix` cannot say. Each item is the
  build number (`sparkle:version`), the minimum macOS, the zip's URL, length
  and EdDSA signature from `sign_update`.
- **D5.** Sparkle's own schedule and prompts: it asks on the second launch
  whether to check automatically, checks daily after that, and Check for
  Updates… in Home's settings checks now (`check_for_updates`).
- **D6.** The EdDSA private key lives in the developer's login keychain, made
  once by Sparkle's `generate_keys` in the developer's own terminal; only the
  public half is ever written anywhere.
- **D7 (user, 2026-12-12).** The releases live in the engine's own repository
  now that it is public (`nurdiloyd/ghost-engine`, MIT): each one is release
  `b<n>` there, tagged at the commit it was exported from, asset
  `GhostEngine-<n>-macOS.zip`, and the feed is
  `https://nurdiloyd.github.io/ghost-engine/appcast.xml`, served by Pages
  from a `gh-pages` branch that holds the feed alone, so publishing never
  touches master. 843 and 844 read the D1 feed, written into them, so
  `ghost-engine-releases` stays until a build that reads the new feed is in
  its feed too: `publish-release.sh` writes every item to both until that
  repository is archived, and then to the new one alone. 843 and 844 stay
  releases of the old repository, which is archived, not deleted, so their
  links keep working. A release's tag and title are `b<n>` ("Ghost Engine
  b<n>"), the build number with a b, on the Mac and Windows alike (the user,
  2026-12-13: "yayınla b1272 olarak"); 843 and 844 keep their `v`.
- **D8 (user, 2026-12-12).** A Windows release, and it comes first: the
  user asked for a new production release, and the Mac's cannot be one now
  (graphics-quality.md D1, D2: since 2026-11-29 the Mac is out of scope and
  its OpenGL 4.1 context draws none of the 4.6 shaders, so a Mac build
  would reach 843 and 844 through Sparkle and draw nothing). `dev.py
  release` builds the shipping editor (Release, no test hooks, the agent
  server since drive-exports.md D5 of 2026-12-13, "Ghost Engine <n>") and zips it as `GhostEngine-<n>-Windows.zip`,
  published by hand as release `b<n>` of the engine's repository. Unsigned
  and with no updater: SmartScreen asks once, and a newer one is downloaded
  by hand. The feeds stay the Mac's alone.
- **D9 (user, 2026-12-13).** The C++ runtime's redistributable DLLs sit
  beside every Windows editor that is not Debug and beside its own player,
  the development one as the shipping one, laid there by the build
  (CMakeLists), not by `dev.py release`: both then load the runtime they
  were linked against, not `System32`'s, so the development editor tries
  what a release runs. The Debug editor stays without: its runtime is the
  Debug one, which is never handed out.

## Milestones

### M1 — Sparkle in the editor and the export

- `CMakeLists.txt`: Sparkle 2.10.0 by `FetchContent` (URL and SHA-256), linked
  into the editor only (not the runtime, not GhostPlayer), copied with `ditto`
  into `Contents/Frameworks` without its XPC services.
- `UpdateService` (`src/Editor/Contexts/Editor/Services/UpdateService.h`,
  `UpdateServiceMacOS.mm`, `UpdateServiceNone.cpp` for Windows): starts
  `SPUStandardUpdaterController` when the feed keys are there, answers whether
  updates can run and why not, checks now.
- `check_for_updates` command and a Check for Updates… row under Credits in
  Home's settings.
- `export.sh`: `EXPORT_FEED_URL` (default the D1 feed) and
  `EXPORT_SPARKLE_PUBLIC_KEY` written into Info.plist; Sparkle signed per D3.
- `THIRD_PARTY_NOTICES.txt`: Sparkle (MIT, with its bundled notices).
- Acceptance: a notarized export is `Accepted`; the Debug editor answers
  `check_for_updates` with "not an exported build"; the export starts the
  updater (log) and Check for Updates… reaches the feed.
- Landed (build 842): notarized `Accepted` with no issues, Sparkle's
  `Autoupdate`, `Updater.app` and framework signed with the Developer ID,
  the runtime flag and a timestamp, XPC services gone; a quarantined copy
  passed Gatekeeper and logged `[Updates] Sparkle reads <feed>` with no
  Sparkle error; the Debug editor logs `[Updates] Off` and refuses
  `check_for_updates` with why. Tried with a throwaway public key, so a
  check reaching the feed is left to M2, when the feed and the key exist.

### M2 — Publishing a release

- Needs, from the user: the releases repository created, and `generate_keys`
  run once in their terminal; its public key passed to `export.sh`.
- `ghost-engine-source/publish-release.sh <zip>`: `sign_update` → the appcast
  item → `gh release create <tag>` in the releases repository with the zip →
  `appcast.xml` committed and pushed to its Pages branch.
- Acceptance: the feed URL serves the new item, its enclosure downloads, and
  `sign_update --verify` passes on the downloaded zip.
- Landed (2026-10-25): the user approved creating the public repository
  (README, empty appcast, `.nojekyll`; Pages from `main`) and ran
  `generate_keys --account ghost-engine` in their terminal; its public half is
  `export.sh`'s default. Build 843 is release `v843`: the Pages feed serves its
  item (valid XML), the enclosure downloads byte for byte the export's zip at
  the length the feed says, `sign_update --verify` passes on the download and
  fails on a changed signature and on a changed zip, and the downloaded app is
  `accepted` as Notarized Developer ID.

### M3 — An update, end to end

- Publish build N, install it in /Applications, publish N+1, and let N update
  itself: it asks, downloads, verifies, replaces and relaunches as N+1, with
  the user's projects and key untouched.
- Landed (2026-10-25): 843 downloaded from its release and installed as
  /Applications/Ghost Engine.app; 844 exported and published with notes. With
  Sparkle's own defaults set for the test (automatic checks and installs, an old
  last-check time) and put back after, 843 read the feed at launch, downloaded
  844, and its `Autoupdate` verified it and waited; when 843 ended the app was
  replaced in place. The result is 844 at the same path, `accepted` as
  Notarized Developer ID, stapled, `codesign --verify --deep --strict` clean,
  starting with `[Updates] Sparkle reads <feed>`; `projects.json` hashes the
  same and the project is still listed. Not exercised: Sparkle's interactive
  window (Install and Relaunch), which waits on a click.
- Changed for it: `publish-release.sh` ships the app as `Ghost Engine.app`
  (Sparkle keeps the installed app's name, so a numbered name would outlive
  its number); 843 went out numbered, 844 is the first with the plain name.

### M4 — The releases in the engine's repository (D7)

- `publish-release.sh`: `nurdiloyd/ghost-engine` by default, tagged at the
  checkout's commit (refused until GitHub has it), the asset named for macOS,
  the item written to the `gh-pages` feed (checkout `ghost-engine-feed`) and,
  until it is archived, to the former one (`PUBLISH_FORMER_REPOSITORY`).
- `export.sh`: `EXPORT_FEED_URL` defaults to the new feed; BUILD.md "Export"
  and "Updates" say both.
- `gh-pages` made on `nurdiloyd/ghost-engine` with an empty appcast, a README
  and `.nojekyll`, and Pages turned on from it.
- Acceptance: the new feed URL serves the empty appcast as XML; the first
  release published there is in both feeds, an installed 844 updates to it,
  and that build then reads the new feed; `ghost-engine-releases` archived.
- Landed (2026-12-12, on Windows): the scripts, the docs and the `gh-pages`
  feed. Not yet run: `publish-release.sh` needs the Mac (notarization,
  `sign_update`), so the first release and 844's update to it are left.

### M5 — A Windows release (D8)

- `dev.py release` (`command_release`): configures `cache/release` (Release,
  `GHOST_OPTIMIZED_EDITOR` off, staged in `cache/release/stage`), builds,
  refuses an image naming a Debug C runtime, and lays out
  `archive/releases/Ghost Engine <n>`, its `-symbols` folder and
  `GhostEngine-<n>-Windows.zip`. BUILD.md "Windows release".
- Acceptance: the zip, unzipped on its own with a data folder of its own,
  opens Home, makes a project and builds and plays it; release `b<n>` of
  `nurdiloyd/ghost-engine` carries it.
- Landed (2026-12-12, build 1272): `GhostEngine-1272-Windows.zip`, 15 MB,
  with the C++ runtime's five DLLs beside the editor and the player and no
  image naming a Debug runtime. Unzipped into an empty folder and started
  with `GHOST_DATA_DIR` of its own: the shell and its first tab came up on
  Home (GL 4.6, the frame shared through WGL_NV_DX_interop2, first frame in
  782 ms), wrote only to that folder, and closed cleanly from the window's
  close. Not verified: a project made, built, played and exported in it,
  since the shipping editor has no agent server and its window takes no
  input but the real cursor's.

## Not in this plan

Windows (WinSparkle), delta updates, release notes beyond a link, a beta
channel.

## Log

### Status until 2026-11-15

> **Status: DONE** — M1 (build 842), M2 (843 published) and M3 (843 updated
> itself to 844) — written 2026-10-25 at the user's request
> ("Ayrı bir public GitHub reposu kullanalım: zip'ler Releases'ta, appcast.xml
> GitHub Pages'te. Sparkle'ı bu plana göre ekle."). D1 decided by the user;
> D2–D6 are this plan's defaults. File references are snapshots — grep the
> symbol.

### 2026-12-12 — the releases move into the engine's repository

The engine went public as `nurdiloyd/ghost-engine` (MIT) the same day, and the
user asked for the releases to move there too ("ghost release leri de bu
repoya taşıyalım") and approved the plan that became D7 and M4: the feed on a
`gh-pages` branch, the former feed kept and fed until a build reading the new
one is out, 843 and 844 left where they are. Status went from done to active.
