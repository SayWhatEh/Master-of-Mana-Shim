# Oracle: build-vs-build comparison (DESIGN §8)

## What gets logged

When built with `ORACLE=1 tools/build_vc71.sh release`, the DLL compiles in `Dev Source/OracleLog.cpp`.
At the end of every `CvGame::doTurn()` it appends to `<mod folder>\Oracle\oracle.log`:

- `T <turn> slice=… checksum=… soren=… map=… cities=… pop=… deals=…`: the turn slice, the game's own sync
  checksum, and both RNG seeds. (`slice=` was added after the 3a test; older logs don't have it.)
- One `P` line per living player: score, gold, population, land, power, assets, city and unit counts,
  research progress, and FNV hashes over every unit (id, type, x, y, damage, XP) and every city
  (id, pop, food, production).

At load (`CvGame::read`) it also writes an `L` line: whether the **New Random Seed** game option is on,
and the Soren seed stored in the save. With that option on, the original code reseeds the Soren RNG from
`timeGetTime()` on every single-player load. That makes two runs from one save different from the first
turn on. **Oracle builds skip that reseed** and keep the saved seed. Normal builds are unchanged.

The logger is read-only and writes with plain stdio, so it doesn't need logging enabled in
`CivilizationIV.ini`. Each game session starts with a `# run start, build=<tag>` line.

## Running a test

Test mod: `Mods\Master of Mana Tweaked - Shim\` (a copy of the playable mod). Save:
`JN19 Shim.CivBeyondSwordSave`, the maintainer's late-game save with its mod path rewritten to the
Shim folder (only the length-prefixed string at offset 4 changed).

1. Start BTS with the Shim mod and load the save.
2. Press **Ctrl+Shift+X** (AIAutoPlay) and enter the number of turns, e.g. 10.
3. When the turns are done, exit to desktop. Don't save over the test save.
4. Repeat from step 1 for every run you want to compare.
5. Compare: `python3 -I tools/oracle_diff.py oracle.log` (the last two runs), or pass run numbers.

## The sync checksum depends on timing

`CvGame::calculateSyncChecksum()` mixes in a different group of values depending on
`getTurnSlice() % 4`. The turn slice counts real-time game updates (frames), so two runs with identical
game state can still log different checksums. `tools/oracle_diff.py` therefore compares `checksum=`
only when both runs logged the same `slice % 4`, and ignores it otherwise. The per-player lines cover
the same state, and more, without depending on timing. Found in the 3a test: runs 5 and 6 differed
*only* in `checksum=`. Every other value matched the baseline over all 10 turns.

## Results

| Date | DLL | Result |
|---|---|---|
| 2026-12-06 | Shipped DLL, copied with the folder | Loads, 4 turns played by hand, no issues (checks the test setup) |
| 2026-12-06 | `vc71-release` rebuild of `c3d8c5a` (no oracle) | Loads, 4 turns played by hand, no errors or oddities noticed |
| 2026-12-06 | oracle build of `b7154d8` | 2 AIAutoPlay runs: diverged at turn 980 (first turn). Soren seed differed, map seed matched. Cause: the New Random Seed reseed on load. Run 2 crashed after turn 984 on the different random path (cause unknown). Log: `docs/oracle-runs/2026-12-06-run1-2-reseeded.log` |
| 2026-12-06 | oracle build of `f4507bd` (reseed skipped) | **2 AIAutoPlay runs IDENTICAL**: load line plus turns 980–989, every line. Option confirmed on (`new_random_seed_option=1`). No crash. **This is the baseline.** Log: `docs/oracle-runs/2026-12-06-baseline-vc71.log` (runs 3–4) |

| 2026-12-06 | **Phase 3a pass-through shim** (`build_shim.sh`, core = oracle build of `f48e452`) | Loaded without errors (no `shim.log`). **2 AIAutoPlay runs identical to the baseline** (run 3 vs 5, 4 vs 6) and to each other, over the load line + turns 980–989. Before the slice fix, only `checksum=` differed. Log: `docs/oracle-runs/2026-12-06-shim-3a.log` (runs 5–6; runs 1–4 repeat the earlier logs) |

| 2026-12-06 | **Phase 3b.1 typed forwarders** (1,152 FWD + 55 RAW; core = oracle build of `9a9119a`) | **2 AIAutoPlay runs identical to the baseline** (run 3 vs 7, 4 vs 8) and to each other, over the load line + turns 980–989. No crash, no shim error. Log: `docs/oracle-runs/2026-12-06-shim-3b1.log` (runs 7–8) |

| 2026-12-06 | **Phase 3b.2 exe interfaces wrapped** (shim `e25443b`: 15 interfaces / 656 virtuals; core unchanged from 3b.1, so the log tag still says `9a9119a`) | **2 AIAutoPlay runs identical to the baseline** (run 3 vs 9, 4 vs 10) and to each other. No crash, no visible issues. Log: `docs/oracle-runs/2026-12-06-shim-3b2.log` (runs 9–10) |

| 2026-12-06 | **Phase 3b.3a identity translation + provenance check** (shim `bd79387`, core unchanged) | **2 AIAutoPlay runs identical to the baseline** (run 3 vs 11, 4 vs 12) and to each other. Audit: ~120 M translated crossings, **0 unknown pointers** except the exe-owned selection group (expected). Logs: `docs/oracle-runs/2026-12-06-shim-3b3a.log`, `...-3b3a-audit.log` |
| 2026-12-06 | **Phase 3b.3b-1 plot stand-ins** (shim + core `1aaa6f4`; log tag shows `1848a15`, the commit the build started from) | **2 AIAutoPlay runs identical to the baseline** (3 vs 13, 4 vs 14) and to each other. 2,992 plot stand-ins created and destroyed per run, ~10 M plot crossings, no stale or missing stand-in. One core plot per run came back at `CvGame::getPlotUnits` (inline `CyPlot::getPlot()`, see FINDINGS). Logs: `...-shim-3b3b-plot.log`, `...-3b3b-plot-audit.log` |
| 2026-12-06 | **Phase 3b.3b-2 unit stand-ins** (shim `ded0b53`, core `c0f6c1d`; log tag `873f4ad`) | First three builds crashed (turns 980–988; oracle identical up to the crash; causes in FINDINGS). Final build: **2 AIAutoPlay runs identical to the baseline** (3 vs 20, 4 vs 21) and to each other, clean exit. 1,984 unit stand-ins created and released per run, ~4 M unit crossings, 0 entity fixes, 0 DEAD/STALE/NOTPROXY/VCALL. 3 core units and 1 core plot came back from inline getters (CORE). Logs: `...-shim-3b3b-unit.log`, `...-unit-audit.log` |
| 2026-12-06 | **Phase 3b.3b-3 city stand-ins** (shim + core `9dd73be`; log tag `d898e7d`) | **2 AIAutoPlay runs identical to the baseline** (3 vs 22, 4 vs 23) and to each other, clean exit. 132 city stand-ins, ~5 M city crossings, 0 entity fixes, no warnings; the exe never called city vtable slots 2–8. Logs: `...-shim-3b3b-city.log`, `...-city-audit.log` |
| 2026-12-06 | **Phase 3b.3b-4 map stand-in** (shim + core `4bc3f56`; log tag `3602949`) | **2 AIAutoPlay runs identical to the baseline** (3 vs 24, 4 vs 25) and to each other, clean exit. ~10.7 M map crossings, no warnings. The exe called the map's vtable `read` once (loading the save) and `write` 10 times (autosaves), through the stand-in. Logs: `...-shim-3b3b-map.log`, `...-map-audit.log` |
| 2026-12-06 | **Phase 3b.3b-5 shim-owned exe selection group** (shim + core `50c002f`; log tag `b706b33`) | **2 AIAutoPlay runs identical to the baseline** (3 vs 26, 4 vs 27) and to each other, clean exit. **Audit fully clean for the first time** (0 unexpected at any site): the exe's selection group is constructed once, translated to its core twin, destroyed once. Logs: `...-shim-3b3b-group.log`, `...-group-audit.log` |
| 2026-12-06 | **Save/load and network streams wrapped** (shim + core `791ddcb`; log tag `397e8ce`) | **2 runs identical to the baseline** (3 vs 28, 4 vs 29) and to each other, clean exit, no warnings. Stream method counts identical between runs (26 methods used; 5,771,542 writes, 577,072 reads). The maintainer selected a unit group by hand at the end of each run: group crossings doubled, no warnings. Logs: `...-shim-3b3c-stream.log`, `...-stream-audit.log` |
| 2026-12-07 | **Phase 3b.4: Python bindings in the shim** (shim + core `10ca7e1`; log tag `8bc1316`) | **2 AIAutoPlay runs identical to the baseline** (3 vs 30, 4 vs 31) and to each other, clean exit, no warnings. Table check passed at load (4,396 + 12 entries, signature 23CEC119). Stream counts identical between runs. **Phase 3b complete.** Logs: `2026-12-07-shim-3b4-python.log`, `...-python-audit.log` |
| 2026-12-07 | **Phase 4.1 re-baselined build** (`/arch:SSE2`, DetMath from fdlibm, ordered event expiry; shim + core `a82b908`, log tag `5685e02`) | **2 runs identical to each other** (32 vs 33) **and to the old baseline** (3 vs 32) over all 11 logged turns; audit clean. **New baseline: runs 32–33 of `docs/oracle-runs/2026-12-07-rebaseline-sse2.log`**; the MSVC 2022 core must match these. |
| 2026-12-07 | **Phase 4.2 part 1a**: strings cross shim↔core as characters + length with sinks; entry-signature fingerprint checked at load | 2 runs (34, 35) identical to each other and to the baseline (32↔34, 33↔35) over all 11 turns; audit clean. Log tag still `2d26bc7` (built from an uncommitted tree). |
| 2026-12-07 | **Phase 4.2 part 1b**: containers/records cross as images (ShimSer.h); value classes the exe owns are shim-native | 2 runs (37, 38) identical to each other and to the baseline (32↔37, 33↔38) over all 11 turns; audit clean. Run 36 was a UI check (tags/icons OK after the `initializeTags` fix). |
| 2026-12-07 | **Phase 4.2 part 1c**: core-side interface adapters call 724 C entry points in the shim | 2 runs (41, 42) identical to each other and to the baseline (32↔41, 33↔42) over all 11 turns; audit clean. Runs 39–40 were UI checks (incl. save/load). |
| 2026-12-07 | **Phase 4.2 part 2, group 1** (`EXE_LAYOUT=1`, tag `exel`): popup/diplomacy/battle fields as VC7.1-layout replicas | 2 runs (43, 44) identical to each other and to the baseline (32↔43, 33↔44); audit clean; UI check fine. |
| 2026-12-07 | **Phase 4.2 part 2, group 2** (`exel`): CvInfoBase, CvGameText, CvUnitFormationInfo, effect/attachable paths as replicas | 2 runs (47, 48) identical to each other and to the baseline (32↔47, 33↔48); audit clean; UI check fine (runs 45–46). |
| 2026-12-07 | **Phase 4.2 part 2, group 3** (`exel`): CvInitCore, CvReplayInfo, CvArtFileMgr as replicas | 2 runs (49, 50) identical to each other and to the baseline (32↔49, 33↔50); audit clean; UI check fine (run 51 loaded another save). |
| 2026-12-07 | **Phase 4.2 part 3** (`exel`): pre-gDLL allocations, `_strdup` and the replicas on the original allocators | 2 runs (52, 53) identical to each other and to the baseline (32↔52, 33↔53); audit clean. **Phase 4.2 complete.** |
| 2026-12-07 | **Phase 4.3: the core built by MSVC 2022** (`msvc2022`, /MT, no Boost) after four crash fixes (FINDINGS) | 2 runs (57, 58) identical to each other and to the baseline (32↔57/58, 33↔57/58) over all 11 turns; audit clean; UI check fine. |
| 2026-12-08 | Map-script `CvRandom` converter (shim) + exe group block in the path callbacks (core), FINDINGS | Run 61 identical to the baseline (33↔61) over all 11 turns. Run 60 differs from turn 980 on, already in P 0's units and in the slice count before the first logged turn (manual play before AutoPlay). Right-click moves and new MoM_WildErebus maps work. |
| 2026-12-11 | Human attacks on an adjacent plot are direct (`groupAttack`, FINDINGS "Phase 5, fix 1"); log tag `b7163de` (uncommitted change) | Runs 73, 74 identical to each other and to the baseline (33↔73/74) over all 11 turns: AI-only play is unchanged. Hill-to-hill attack with extra moves tested by hand (after turn 989): no sidestep. Log: `docs/oracle-runs/2026-12-11-direct-attack.log` |
| 2026-12-11 | Stranded-units log added (`Oracle\stranded.log`, read-only) | Run 75 (10 turns) identical to the baseline (33↔75). Run 76 (100 turns) identical through turn 988 and differs from 989 on, as expected for a longer run (see below). Stranded log of run 76: `docs/oracle-runs/2026-12-11-stranded-before.log`. Oracle log: `docs/oracle-runs/2026-12-11-stranded-log.log` |
| 2026-12-11 | Water reserves send units home (`update_Reserve_RetreatToCity`, FINDINGS "Phase 5, fix 2"); log gains city/improvement/moves/activity/group size/ships (log tag `556c148`) | AI play changes, so no baseline match expected. Runs 78, 79 (100 turns) identical to each other and to run 77 (the fix without the extra log fields): deterministic, and the extra fields read only. Units at sea: ~90 → ~53 (player 11: 60 → 22). Logs: `docs/oracle-runs/2026-12-11-water-reserve.log`, `...-stranded-after.log` |
| 2026-12-11 | Port units not cargo, `AI_leaveWater` sweep after every AI group update, `# time` lines (log tag `0d8de96`) | Runs 80, 81 (100 turns) identical to each other. Units at sea ~53 → ~43 (32 animals, 11 workers trapped in a flooded pirate port). ~8.8 s per turn. Logs: `docs/oracle-runs/2026-12-11-leave-water.log`, `...-stranded-leave-water.log` |
| 2026-12-11 | Path costs: `PATH_TERRITORY_WEIGHT` 3 → 1000, `PATH_DANGER_WEIGHT` 1500 for AI groups (log tag `0e0473f`) | Runs 82, 83 (100 turns) identical to each other. 8.47 s per turn (was 8.61). Unit totals unchanged, power +1.4%. Log: `docs/oracle-runs/2026-12-11-path-costs.log` |
| 2026-12-11 | Profiler (`Oracle\profile.log`, oracle builds; log tag `a5bf64e`) | Runs 84, 85 (10 turns) identical to each other and to runs 82–83 through turn 988 (989 is the last-turn effect). Profiler overhead ~28%. Logs: `docs/oracle-runs/2026-12-11-profiler.log`, `...-profile-first.log` |
| 2026-12-11 | Interface caching: `get*IFace()` pointers kept, FAStar `GetInfo` answered core-side during core searches (log tag `e4fd529`) | Runs 86, 87 (10 turns) identical to each other and to runs 84–85. With profiler: 9.6 s → 8.1 s per turn. Logs: `docs/oracle-runs/2026-12-11-iface-cache.log`, `...-profile-iface-cache.log` |
| 2026-12-11 | More profiler timers (runs 88–89, log tag `5b82c80`); step-distance cache in `CvCity::getStepDistance` (runs 90–91, same tag, uncommitted) | Runs 88–91 identical to each other and to 86–87. With profiler: 8.05 s → 4.56 s per turn. Logs: `docs/oracle-runs/2026-12-11-stepcache.log`, `...-profile-team.log`, `...-profile-stepcache.log` |
| 2026-12-12 | Unit paths in the core (`CorePathFinder`, M6) — **new baseline**; then the open list as a heap | Runs 99, 100 identical to each other; 101, 102 (heap) identical to them. Differ from the old runs from turn 980 (expected). Log: `docs/oracle-runs/2026-12-12-corepaths-baseline.log`, `...-corepaths-heap.log`. Run 103 (`PATH_COMPARE`, exe search) matches the old baseline through 981. |
| 2026-12-12 | Per-search move-through memo in `pathValid` (log tag `05b804d`) | Runs 104, 105 identical to the new baseline (99–102) and to each other. Pathfinding 1.70 → 1.29 s, turn 5.07 → 4.66 s (profiler on). Log: `docs/oracle-runs/2026-12-12-pathmemo.log` |
| 2026-12-12 | Path callers and getCloseUnit diagnostics (runs 106–108, log tag `5c67a6e`); destination neighbour check before non-reuse searches (runs 109–110, same tag, uncommitted) | All identical to the new baseline (104–105). Path finding 1.29 → 0.51 s, turn 4.66 → 3.89 s (profiler on). Log: `docs/oracle-runs/2026-12-12-neighbourcheck.log` |
| 2026-12-12 | Buffered stream writes in the core-side `FDataStreamBase` adapter (runs 111–112, log tag `2eddc71`, uncommitted) | Identical to the baseline (99–110) and to each other. Autosaves of turns 980/985/989 differ from the old build only in fields that also differ between 111 and 112. Autosave 443 → 312 ms, turn 3.88 → 3.75 s (profiler on). Log: `docs/oracle-runs/2026-12-12-buffered-saves.log` |
| 2026-12-12 | City/player AI timers (runs 113–114, log tag `fa88239`); emphasis set once, attitude memo in `AI_getGoldTreasury` (115); tech requirement lists, promotion pre-check (116) | All identical to the baseline (99–112). Turn 3.85 → 3.20 s (profiler on). Log: `docs/oracle-runs/2026-12-12-city-player-ai.log`, `...-profile-city-player-ai.log` |
| 2026-12-19 | AI invasion fix (attack through blockers, give up after 5 turns; log tag `250274c`), runs 123–124 | Identical to each other; **new baseline** (differs from 99–116 from turn 982, as intended: the AI plays differently). Turn 3.42 s (profiler on; was about 3.2). Log: `docs/oracle-runs/2026-12-19-ai-invasion-baseline.log` |
| 2026-12-21 | AI target choice fix (`LookForOtherTarget` picks the nearest takeable enemy city; log tag `652e94a` + fix), runs 128–129 | Identical to each other; **new baseline** (differs from 123–124 from turn 986). Log: `docs/oracle-runs/2026-12-21-ai-target-baseline.log`. Oracle builds also write `Oracle\opportunity.log` |
| 2026-12-28 | Endless-turn fix (attack routines only pick enterable targets; 200-update safety net), runs 137–138 | Identical to each other and to the baseline 128–129 (baseline unchanged). Log: `docs/oracle-runs/2026-12-28-endless-turn-check.log`. Oracle builds also write `Oracle\stuck.log` |
| 2026-12-29 | Release 2 fixes (barbarian combat modifier, Disjunction ends enchantments, angry citizens' food), runs 139 and 141 | Identical to each other; **new baseline** (differs from 128–129 from turn 985). Log: `docs/oracle-runs/2026-12-29-release2-baseline.log` (runs 1–2) |

Runs of different lengths: AIAutoPlay (`Revolution/Gameready/AIAutoPlay.py`) switches itself off at the
first player after the human in the run's last turn, so the rest of that turn plays with the human player
human again. A 10-turn run's last turn (989) therefore differs from the same turn in a longer run. Compare
runs of different lengths only up to the turn before the shorter run's last turn.

`Oracle\\profile.log` (oracle builds): per turn `T turn`, then `incl_ms excl_ms calls name`, largest first
(Dev Source/CoreProfile.h). It adds ~28% to turn times.

`# time turn=N ms=M` lines in oracle.log: wall-clock time between turn ends (ignored by the diff).

`Oracle\stranded.log` (oracle builds, Phase 5): per turn, `U` lines for land units on water and not carried,
and for fliers/water walkers that haven't moved for 2+ turns outside a city
(`turn player unit type unitai groupflag aigroup aiarea aistatus(x,y) plotarea x,y water fly walk mission(x,y)
turns`), and an `S` summary line (`onwater`, `onwater3` = 3+ turns, `idle`, `idle3`).

Note: the `build=` tag in the log names the **core's** commit. A shim-only change keeps the old tag.

## Baseline

Reference for every later build: runs 3–4 of `docs/oracle-runs/2026-12-06-baseline-vc71.log`
(save `JN19 Shim`, 10 AIAutoPlay turns, 980–989). A candidate build must reproduce them line for line:

    python3 -I tools/oracle_diff.py docs/oracle-runs/2026-12-06-baseline-vc71.log <new oracle.log>

Not a cause: the mod's `ThreadOrganizer` worker threads. Their only call site
(`CvImprovementSystem.cpp:364`) is commented out.

Hover diagnostics (2026-12-16): oracle builds also write `Oracle\help.log`: every distinct hover text the DLL builds
(widget, data1, data2, length, the first 160 characters with non-ASCII as `?`) and any fault while building it. Use it
for UI checks the oracle can't make.

Oracle builds also write `Oracle\unitcount.log` (2026-12-30): at each turn end, every player's stored count for each
limited unit class against the units it really has (`X` lines on a mismatch), and unit support (`m_iUnitSupportUsed`)
recounted from scratch: units that need it and are not garrisoned, plus queued orders (`SUPPORT-MISMATCH`, or `SUPPORT`
for the active player every turn, with a breakdown per unit type). `K` lines: a unit used up by a build (homestead).
