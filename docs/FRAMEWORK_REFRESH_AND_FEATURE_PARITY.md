# Framework refresh and feature parity

Verified December 9, 2026. This plan covers Medal of Honor and Medal of Honor Underground. The goal is to qualify the same framework revisions in both games, match their shared mouse and keyboard (MKB) and VR behavior, and give both games working RecompLauncher integration.

## Baselines and target pins

**Medal of Honor lacks the RecompLauncher integration that Underground shipped in v0.1.7.** Both READMEs mention Retro Launcher. Underground also has a `recomplauncher.json` manifest, game-side settings adapters, a framework compatibility patch, and release packaging. The Underground `work/120hz-mouse` checkout predates that release. Start its integration from current `master` and preserve the mouse work separately. [Underground integration commit](https://github.com/FractalEngineer/Medal-Of-Honor-Underground-PSX-Recomp/commit/c93ddb7) · [Medal of Honor v0.1.7](https://github.com/FractalEngineer/Medal-Of-Honor-PSX-Recomp/tree/v0.1.7)

| Dependency | Medal of Honor v0.1.7 | Underground v0.1.7 | Upstream candidate |
| --- | --- | --- | --- |
| `psxrecomp` | `64dff482` | `b263b855` plus launcher patch | [`5c086f3e`](https://github.com/RetroPortingToolKit/psxrecomp/commit/5c086f3e) |
| `recomp-ui` | `29fa3d14` | `3c641560` | [`5c4af8d1`](https://github.com/RetroPortingToolKit/recomp-ui/commit/5c4af8d1) |
| `rl-achievements` | Absent | `faf094a` | [`89f4c47b`](https://github.com/elripalda/RecompAchievements/commit/89f4c47b), qualify separately |

Recheck the upstream tips when implementation starts, then freeze exact SHAs for both titles throughout qualification. Use the nested shared-core, `recomp-net`, and rollback-engine pins selected by the PSXRecomp revision.

## 1. Preserve current work and record baselines

- [x] Checkpoint the Underground mouse-latency changes and its local framework edits separately from Medal of Honor’s in-progress VR scope, HUD, and frontend work. Review untracked files before including them. Create integration branches from each game’s current `master`.
- [ ] Record each title’s known-good executable and dependency revisions, renderer, execution profile, PGXP mode, BIOS, VR runtime, and save identity. Retain a baseline executable and copied fixtures for comparison. **In progress:** Underground metadata recorded (OpenGL, 1080p, dithering off, ENHANCED, PGXP on, OpenBIOS, OpenXR Windows, PGXP-ABI saves); the released v0.1.7 executable still has to be retained, and Medal of Honor is not started.
- [ ] Configure, build, test, and launch in each repository’s existing `build-release`. Serialize builds and game runs and use two compile jobs per build. Check for active processes before replacing outputs. Preserve personal cards, saves, settings, bindings, and user-provided assets. Store diagnostic output and copied fixtures under `analysis` as needed. **In progress:** Underground refreshed tree configured, built, tested (17/17), cold-booted and packaged; Medal of Honor is not built on the new pins yet.

## 2. Refresh PSXRecomp and recomp-ui

- [ ] Integrate Underground first. It exercises RecompLauncher, Windows VR, Linux flat packaging, and the existing MKB and VR settings adapters. Reconcile the runtime CMake and packaging entry points, mod registration, overlay and codegen identity, and nested dependencies.
- [ ] Compare the launcher patch with upstream behavior one item at a time. Check wrong-disc refusal, process exit codes, `--mod-feature`, `--mod-option`, and Linux archive creation. Keep only compatibility changes still required by the launcher. If a patch remains, apply it before generation and make repeated runs safe. [Existing launcher patch](https://github.com/FractalEngineer/Medal-Of-Honor-Underground-PSX-Recomp/blob/v0.1.7/framework/patches/0001-recomplauncher-support.patch) · [Upstream title packaging changes](https://github.com/RetroPortingToolKit/psxrecomp/pull/1099)
- [ ] Bring Medal of Honor onto the same pair of revisions. Reuse the integration decisions and keep the first game’s disc identity, executable names, mod IDs, native hooks, and assets. Update both `framework_pins.txt` snapshots from the committed gitlinks.
- [ ] Regenerate the committed game C for each game using the refreshed emitters and that game’s own disc and seeds. Validate OpenBIOS and emitter stamps, generated-source checks, cold boot, and an overlay transition. Verify memory-card saves and executable-specific savestates independently. Record compatibility failures and create fresh candidate fixtures where needed. [Upstream project setup](https://github.com/RetroPortingToolKit/psxrecomp/blob/5c086f3e/docs/GAME_PROJECT_SETUP.md)
- [ ] Run the framework-only performance comparison in section 5 before adding gameplay parity changes.

## 3. Add RecompLauncher support to Medal of Honor

- [ ] Adapt Underground’s manifest for **SLUS-00974**. Verify the boot serial and any dump fingerprints against the supported first-game disc. Use the first game’s actual release artifacts, executable, mod IDs, settings, and save paths. Validate both manifests against the current schema. [Underground manifest](https://github.com/FractalEngineer/Medal-Of-Honor-Underground-PSX-Recomp/blob/v0.1.7/recomplauncher.json) · [Manifest schema](https://recomplauncher.com/schema/recomplauncher.json)
- [ ] Match launcher controls for MKB enablement, editable bindings, separate look and aim sensitivity, aimed zoom, CRT filter, scanlines, and internal resolution. Verify that hub settings apply when launched from the hub and preserve each user’s stand-alone profile.
- [ ] Match the Windows VR choices for Off, Current OpenXR runtime, VDXR, SteamVR, and Meta/Oculus. Preserve stand-alone launchers and scripts. Verify explicit launch settings take precedence and that flat play remains the default.
- [ ] Qualify Windows x64 flat and VR packages and Linux x64 and arm64 flat packages. Exercise a fresh install and an existing-install upgrade through RecompLauncher. Check paths with spaces, correct-disc discovery, save and settings persistence, and user-facing errors for missing, unreadable, or wrong-region images. Confirm the manifest’s messages match the process exit codes.
- [ ] Qualify the achievements library separately. If achievements are included for Medal of Honor, use first-game campaign conditions and verify each unlock, reload persistence, and stand-alone behavior. [Underground v0.1.7 release scope](https://github.com/FractalEngineer/Medal-Of-Honor-Underground-PSX-Recomp/blob/v0.1.7/docs/release/v0.1.7.md)

## 4. Close gameplay parity gaps

| Area | Work and acceptance |
| --- | --- |
| MKB aim and weapon swaps | Port Underground’s screen-center reticle and shot-target alignment and aimed zoom handoff to Medal of Honor. Preserve the first game’s scope-exit position fix. Verify impacts while stationary and moving, cycling while aim is held, and releasing capture while scoped. [Underground aim and swap fix](https://github.com/FractalEngineer/Medal-Of-Honor-Underground-PSX-Recomp/commit/4949515) |
| MKB mounted guns and menus | Verify that vertical mouse movement changes mounted-gun elevation and impacts in Medal of Honor. Add a title-specific clamped pitch path if needed. In both titles, check horizontal traverse, capture and release, wheel cycling, frontend and pause navigation, and saved and reset bindings. |
| VR sniper scope | Resume the first game’s local 2.5× scope work and match Underground’s native long-range visibility, movement while scoped, and laser and shot alignment. Check grip release, weapon swap, pause, tracking loss, and reconnect. Verify comfort and long-range alignment on a physical headset in both titles after copied-save desktop checks. [Underground scope evidence](vr/SCOPE_RANGE_EVIDENCE_20261103.md) |
| VR HUD, controls, and transitions | Verify health and compass readability, mounted one-stick aim, frontend-to-gameplay switching, pause/resume, and desktop mirror. Align docs with the actual A/X mappings. Preserve Underground’s objective camera and crossbow behavior and the first game’s wrist damage-marker removal. |
| Mouse latency experiment | Keep Underground’s fresh-view work on its own branch. Measure input-to-present latency and frame-time tails against the refreshed OpenGL baseline. Adopt it in both games after a repeatable gain and clean gameplay and pacing checks. |

## 5. Verify performance and release readiness

- [ ] Compare each original release with its framework-only candidate. Use matched OpenGL settings, resolution, pacing, BIOS, and repeatable routes in a heavy and a typical scene. Record desktop median and p95/p99 frame times, VR eye-pair timing, missed or shed pairs, held frames, and audio underruns. Alternate baseline and candidate runs. If a savestate fails across revisions, recreate the route from a compatible card save or cold boot and record the limitation. [Prior Underground performance fixture](vr/CACHE_PGO_20261031.md#selective-pgo-comparison)
- [ ] Repeat the gameplay checks after launcher and feature parity land. Test direct flat and VR launches, RecompLauncher flat and Windows VR launches, and packaged Linux flat launch. Keep Vulkan unlocked presentation as its own experiment.
- [ ] Land separately reviewable commits for the framework refresh and generated C, launcher and packaging, MKB parity, and VR parity. Both titles are ready when the same pinned framework pair passes the shared controls checks, each package works from its supported entry points, and the performance results are recorded.

## Progress log

### 2026-12-08 — Underground checkpoint and framework refresh

- Checkpointed the Underground mouse-latency experiment on `work/120hz-mouse`
  (`2fb1cfb`) and its framework side on the psxrecomp branch
  `work/mohu-fresh-view` (`e3914530`, off `64dff482`). The plan document and
  `tools/probe_mkb_latency.py` stay with the experiment. Medal of Honor's VR
  scope/HUD work is still uncommitted in its own checkout (next checkpoint).
- Created `work/framework-refresh` from Underground `master` (`25583b6`,
  v0.1.7). Rechecked upstream tips on 2026-12-08: `psxrecomp` `5c086f3e` and
  `recomp-ui` `5c4af8d1` are still current, so those SHAs are frozen for this
  pass. Both submodules are checked out there; nested shared cores, `recomp-net`
  (`c28e2391`) and `retcomm-rbengine` were initialized from that revision.
  `rl-achievements` stays at `faf094a`.
- Configured, built and tested the refreshed tree in `build-release`
  (Ninja, Release, clang from the retcomm `cmake-clang-v1` pack,
  `PSX_EXECUTION_PROFILE=ENHANCED`, PGXP + VR diagnostics on, OpenBIOS only,
  two compile jobs). CMake configure passes; the runtime links;
  `ctest` 17/17 pass. One title-side fix was needed: the mod binding options
  test compiles framework sources that now depend on the shared cores, so it
  links `recomp-mod-core::core` and `recomp-image-core::core`.
- Regenerated `generated/` with the refreshed emitters from the same disc and
  seeds (`psxrecomp_cli.py generate`). The new emitters produce 46 full shards
  (`full_00` … `full_45`) instead of 27.
- Rebuilt the complete runtime against that C: 715 ninja steps, `ctest` 17/17
  pass. `VERSION`/game version read 0.1.7; execution profile ENHANCED.
- Cold boot: `--headless` run pinged in 1.2 s and ran 900 guest vblanks at 78 %
  native / 22 % interpreted with no start refusal or overlay error.
- Savestate reuse across the refresh is refused by the runtime ("ask the
  operator for a fresh PGXP slot"), confirming the plan's warning. A fresh
  fixture route has to be captured from a compatible card or cold boot.
- Rebased `framework/patches/0001-recomplauncher-support.patch` against
  `5c086f3e`. Upstream now refuses a wrong serial itself, so the strict
  `disc_serial` gate was removed. The patch keeps the launcher contract only:
  stable exit codes 4–11 on the existing start-refusal points, the two
  session-scoped mod override flags (resolved over a copy of the player's
  selection, so `mods/state.toml` is never rewritten), and the exit-code and
  override documentation. Applying it twice is a no-op.
- Verified exit codes on the refreshed binary: unreadable image → 5, wrong
  disc (SLUS-00974 on an SLUS-01270 build) → 6, malformed `--mod-feature` → 2,
  unknown package in `--mod-feature` → 10. A valid override launch ran 900
  vblanks and left `build-release/mods/state.toml` byte-identical.
- Upstream retired `tools/package_game_release.sh` when it moved to
  `package_title_release.py` (AppImage/zip from a `packaging/release.toml`
  recipe). That format does not match the title's RecompLauncher contract
  (Windows zip + Linux tar.gz with the stand-alone launch scripts), so the
  title keeps a title-owned `scripts/package_game_release.sh` built on the
  still-shipped `release_stage.py` / `create_release_zip.py` helpers, plus
  `scripts/create_release_archive.py` for tar/tar.gz/tar.xz.
- Built a `PSX_RELEASE_CHANNEL=public` tree and packaged
  `dist/mohu-0.1.7-windows-x64.zip` (25 MB). The archive has the executable,
  bundled OpenBIOS and notice, `game.toml`, the version stamp,
  `recomplauncher.json`, the 11-package mod catalog, the recomp-ui and
  achievements notices, and the five Windows VR/Run launchers. Linux package
  builds and the RecompLauncher install/upgrade flows still need a Linux host.
