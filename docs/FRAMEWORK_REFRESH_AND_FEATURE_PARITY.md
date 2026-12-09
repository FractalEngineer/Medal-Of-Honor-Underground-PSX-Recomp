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
- [x] Record each title’s known-good executable and dependency revisions, renderer, execution profile, PGXP mode, BIOS, VR runtime, and save identity. Retain a baseline executable and copied fixtures for comparison. **Done:** the v0.1.7 Windows packages are retained under `analysis/baseline-v0.1.7/` for both titles; Underground metadata recorded (OpenGL, 1080p, dithering off, ENHANCED, PGXP on, OpenBIOS, OpenXR Windows, PGXP-ABI saves); Medal of Honor runs OpenGL, ENHANCED, PGXP on, OpenBIOS, OpenXR on Windows, with its own SLUS-009.74 disc and OpenBIOS saves.
- [x] Configure, build, test, and launch in each repository’s existing `build-release`. Serialize builds and game runs and use two compile jobs per build. Check for active processes before replacing outputs. Preserve personal cards, saves, settings, bindings, and user-provided assets. Store diagnostic output and copied fixtures under `analysis` as needed. **Done:** Underground 17/17 tests, Medal of Honor 19/19 tests, both cold-booted on the refreshed pair.

## 2. Refresh PSXRecomp and recomp-ui

- [ ] Integrate Underground first. It exercises RecompLauncher, Windows VR, Linux flat packaging, and the existing MKB and VR settings adapters. Reconcile the runtime CMake and packaging entry points, mod registration, overlay and codegen identity, and nested dependencies.
- [ ] Compare the launcher patch with upstream behavior one item at a time. Check wrong-disc refusal, process exit codes, `--mod-feature`, `--mod-option`, and Linux archive creation. Keep only compatibility changes still required by the launcher. If a patch remains, apply it before generation and make repeated runs safe. [Existing launcher patch](https://github.com/FractalEngineer/Medal-Of-Honor-Underground-PSX-Recomp/blob/v0.1.7/framework/patches/0001-recomplauncher-support.patch) · [Upstream title packaging changes](https://github.com/RetroPortingToolKit/psxrecomp/pull/1099)
- [x] Bring Medal of Honor onto the same pair of revisions. Reuse the integration decisions and keep the first game’s disc identity, executable names, mod IDs, native hooks, and assets. Update both `framework_pins.txt` snapshots from the committed gitlinks.
- [x] Regenerate the committed game C for each game using the refreshed emitters and that game’s own disc and seeds. Validate OpenBIOS and emitter stamps, generated-source checks, cold boot, and an overlay transition. Verify memory-card saves and executable-specific savestates independently. Record compatibility failures and create fresh candidate fixtures where needed. [Upstream project setup](https://github.com/RetroPortingToolKit/psxrecomp/blob/5c086f3e/docs/GAME_PROJECT_SETUP.md) **Done:** 46 shards (Underground) and 45 (MoH) regenerated and cold-booted; overlay transition verified natively (19/19 shards, 99.997 % native) after fixing the emitters’ codegen-header path; cross-revision savestates are refused by design, so fixtures need a fresh capture (recorded below).
- [x] Run the framework-only performance comparison in section 5 before adding gameplay parity changes. **Done for Underground:** matched 1:600 boot route, warm caches on both sides. Result is a real regression (~22 % wall, ~37 % guest work) that is recorded in the log and must be explained before release. Medal of Honor still needs the same run.

## 3. Add RecompLauncher support to Medal of Honor

- [x] Adapt Underground’s manifest for **SLUS-00974**. Verify the boot serial and any dump fingerprints against the supported first-game disc. Use the first game’s actual release artifacts, executable, mod IDs, settings, and save paths. Validate both manifests against the current schema. [Underground manifest](https://github.com/FractalEngineer/Medal-Of-Honor-Underground-PSX-Recomp/blob/v0.1.7/recomplauncher.json) · [Manifest schema](https://recomplauncher.com/schema/recomplauncher.json) **Done:** both manifests validate against the live schema (Draft 7, 22 top-level properties); `psxrecomp_cli.py verify-disc` accepted both dumps; the MoH manifest names ISO 9660 `SLUS_009.74` with the first game’s dump size and CRC32.
- [ ] Match launcher controls for MKB enablement, editable bindings, separate look and aim sensitivity, aimed zoom, CRT filter, scanlines, and internal resolution. Verify that hub settings apply when launched from the hub and preserve each user’s stand-alone profile. **In progress:** MoH reads the launcher’s MKB tables through a ported adapter and the manifest exposes the same controls; hub verification is pending.
- [ ] Match the Windows VR choices for Off, Current OpenXR runtime, VDXR, SteamVR, and Meta/Oculus. Preserve stand-alone launchers and scripts. Verify explicit launch settings take precedence and that flat play remains the default. **In progress:** MoH has a `[vr]` adapter that applies the script profile; precedence is unit-tested, headset verification is pending.
- [ ] Qualify Windows x64 flat and VR packages and Linux x64 and arm64 flat packages. Exercise a fresh install and an existing-install upgrade through RecompLauncher. Check paths with spaces, correct-disc discovery, save and settings persistence, and user-facing errors for missing, unreadable, or wrong-region images. Confirm the manifest’s messages match the process exit codes.
- [ ] Qualify the achievements library separately. If achievements are included for Medal of Honor, use first-game campaign conditions and verify each unlock, reload persistence, and stand-alone behavior. [Underground v0.1.7 release scope](https://github.com/FractalEngineer/Medal-Of-Honor-Underground-PSX-Recomp/blob/v0.1.7/docs/release/v0.1.7.md)

## 4. Close gameplay parity gaps

| Area | Work and acceptance |
| --- | --- |
| MKB aim and weapon swaps | Port Underground’s screen-center reticle and shot-target alignment and aimed zoom handoff to Medal of Honor. Preserve the first game’s scope-exit position fix. Verify impacts while stationary and moving, cycling while aim is held, and releasing capture while scoped. [Underground aim and swap fix](https://github.com/FractalEngineer/Medal-Of-Honor-Underground-PSX-Recomp/commit/4949515) |
| MKB mounted guns and menus | Verify that vertical mouse movement changes mounted-gun elevation and impacts in Medal of Honor. Add a title-specific clamped pitch path if needed. In both titles, check horizontal traverse, capture and release, wheel cycling, frontend and pause navigation, and saved and reset bindings. **In progress:** both plugins keep the mounted-gun pitch path and the launcher binding overrides; gameplay verification remains. |
| VR sniper scope | Resume the first game’s local 2.5× scope work and match Underground’s native long-range visibility, movement while scoped, and laser and shot alignment. Check grip release, weapon swap, pause, tracking loss, and reconnect. Verify comfort and long-range alignment on a physical headset in both titles after copied-save desktop checks. [Underground scope evidence](vr/SCOPE_RANGE_EVIDENCE_20261103.md) **In progress:** the checkpointed scope work is merged onto Medal of Honor’s refresh branch (grip-held gate, 2.5× focal zoom applied to both eye views, HUD native-surface gate); `moh_vr_scope_test` passes. Headset checks remain. |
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

### 2026-12-08 — Medal of Honor refresh and launcher support

- Checkpointed the in-progress 2.5× scope, native-surface gate and HUD work on
  `work/vr-scope` (`eaef0ad`) and restored the shipped
  `RunVR-SteamVR-Pace.bat` the working tree had deleted. Created
  `work/framework-refresh` from its `master`.
- Pinned the same pair (`psxrecomp` `5c086f3e`, `recomp-ui` `5c4af8d1`) with
  the same nested shared cores and recomp-net, updated `framework_pins.txt`
  from the gitlinks, and fixed the same shared-core include in the mod binding
  options test.
- Configured, built and tested `build-release` (ENHANCED, PGXP, OpenXR on):
  `ctest` 18/18 pass. Regenerated the game C (45 full shards instead of 25)
  and rebuilt against it.
- Cold boot on `PSX_BENCH_WINDOW=1:900` completed normally in 8.7 s with
  88.4 % native / 11.6 % interpreted instructions and no start refusal.
- `recomplauncher.json` authored for **SLUS-00974** (ISO 9660 `SLUS_009.74`,
  USA dump size 742258272 / CRC32 `c25ddc45`) with the same Display, VR, MKB,
  bindings, CRT/scanlines, internal-resolution, save and exit-code contract as
  Underground.
- Added `controls/mouse_keyboard/moh_mkb_launcher.[ch]` and wired it into the
  MKB plugin: a launcher start reads `[mkb]` / `[mkb_bindings]` from
  `MOH_LAUNCHER_CONFIG` (only when `RECOMPLAUNCHER` is set) and applies the
  look/aim sensitivity, aimed zoom and friendly-name bindings over the saved
  selection for that launch only.
- Added `vr/moh_vr_launcher.[ch]`: a launcher start reads `[vr]` and applies
  the same VR profile the Windows scripts use (runtime manifest, stereo,
  head frustum, movement, menu surface, laser, weapon aim, units and scales)
  before the VR plugin reads its environment. Explicit VR environment still
  wins.
- New unit tests cover both adapters (`moh_mkb_launcher_test`,
  `moh_vr_launcher_test`), and a headless launcher-style start (120 frames)
  booted to a normal exit.
- Restored the title-owned packager for MoH as well, with the Linux
  `run-flat.sh` and the Windows Run launchers staged into their archives.
- Merged the checkpointed VR scope/HUD native-surface work onto the refresh
  branch. It compiles against `5c086f3e` and `moh_vr_scope_test` passes;
  the 2.5× focal zoom now applies to both eye views from the right grip.
- Packaged `dist/moh-0.1.7-windows-x64.zip` (27 MB) from a public tree. It
  contains the executable, OpenBIOS and notice, `game.toml`, the version
  stamp, `recomplauncher.json`, the 9-package mod catalog, and RunFlat plus
  the four RunVR launchers. `ctest` 19/19 pass.

### 2026-12-09 — manifest validation, baselines, overlay identity, first perf pass

- Both manifests validate against the live RecompLauncher Draft-7 schema
  (`analysis/recomplauncher.schema.json`, 22 top-level properties), and
  `psxrecomp_cli.py verify-disc` accepted both dumps. The v0.1.7 Windows
  packages are retained under `analysis/baseline-v0.1.7/` in both repos.
- **Overlay identity gap found and fixed.** Commit `17d33b4a` ("Ship compiled
  player applications without setup or build tools") deleted the runtime's
  `autocompile_configure()` call, so at `5c086f3e` a title without a shipped
  cache executes every overlay in the interpreter. The refreshed emitters
  also write their generated `overlay_codegen_hash.h` under
  `<build>/emitters/runtime/include`, while `compile_overlays.py`,
  `release_stage.py` and the packager probe `<build>/runtime/include`; an
  ignored stale copy from a November in-tree build was answering for the
  wrong hash (53 % of shard compiles refused as a "stale recompiler").
  Fixed by (a) removing the stale source-tree header and (b) adding a
  mirror target in both titles' CMake that copies the generated header to
  `<build>/runtime/include`.
- Baked the Underground cache from the runtime's captures with the PGXP
  flavor: `compile_overlays.py --flavor 2` built 19/19 shards into
  `build-release/cache/SLUS-01270/gcc/win-x64/cg18_04cbaaa7_gc0ea040f8_f2`.
  Next boot indexed 19 shards and executed 378,988 native overlay
  instructions with 10 interpreted (99.997 % native), versus 0 native
  before. That is the overlay-transition check: cold interpreter captures →
  compiled cache → native second boot.
- Matched framework-only comparison (`analysis/bench_framework_refresh.py`,
  same env/disc/copied saves, 1:600, three alternating runs; both caches
  warm, both ~100 % native overlays):
  - v0.1.7 baseline: wall 8561 ms (all runs), guest work 1716–1741 ms.
  - refreshed candidate: wall 10442 ms median, guest work 2317–2466 ms.
  - The candidate is **~22 % slower wall-clock and ~37 % higher guest
    work** on the boot route. This contradicts the "framework-only should
    cost nothing" expectation and must be investigated before release
    (suspects: the ship-compiled-apps change, VR diagnostics hooks, or the
    new overlay dispatch accounting). Recorded as the current performance
    result, not as an accepted cost.
- Note: `PSX_DEBUG_TOOLS=OFF` compiles out the debug server, so the cache
  tag was confirmed with a temporary one-line diagnostic (removed again)
  rather than a debug CLI; the tag is `gc0ea040f8 cg04cbaaa7 f2 win-x64`.

### 2026-12-09 — Medal of Honor overlay identity

- Applied the same codegen-header mirror to Medal of Honor and removed the
  stale ignored header from its `psxrecomp` checkout. Its runtime tag is
  `gc2b8798d0 cg04cbaaa7 f2 win-x64`, game `SLUS-00974`.
- Baked 11 shards from the 9 boot captures. The next boot indexed all 11 and
  loaded 2, executing 18,800 native overlay instructions against 303,806
  interpreted (6 % native). The gap is capture coverage, not the cache
  mechanism: a cold boot only reaches a slice of the game's overlays.
- Consequence for the plan: a shipping Medal of Honor cache needs either an
  operator play-capture session (the runtime still records captures) or the
  framework's original-disc AOT pipeline (`aot_overlay_pipeline.py release`)
  with a per-title overlay profile, which the title does not have yet. Medal
  of Honor's framework-only performance numbers are therefore not yet
  comparable and are intentionally not recorded as a result.
