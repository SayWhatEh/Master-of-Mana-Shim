# Oracle: build-vs-build comparison (DESIGN §8)

## What gets logged

When built with `ORACLE=1 tools/build_vc71.sh release`, the DLL compiles in `Dev Source/OracleLog.cpp`.
At the end of every `CvGame::doTurn()` it appends to `<mod folder>\Oracle\oracle.log`:

- `T <turn> checksum=… soren=… map=… cities=… pop=… deals=…`: the game's own sync checksum and both
  RNG seeds.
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

## Results

| Date | DLL | Result |
|---|---|---|
| 2026-12-06 | Shipped DLL, copied with the folder | Loads, 4 turns played by hand, no issues (checks the test setup) |
| 2026-12-06 | `vc71-release` rebuild of `c3d8c5a` (no oracle) | Loads, 4 turns played by hand, no errors or oddities noticed |
| 2026-12-06 | oracle build of `b7154d8` | 2 AIAutoPlay runs: diverged at turn 980 (first turn). Soren seed differed, map seed matched. Cause: the New Random Seed reseed on load. Run 2 crashed after turn 984 on the different random path (cause unknown). Log: `docs/oracle-runs/2026-12-06-run1-2-reseeded.log` |
| 2026-12-06 | oracle build of `f4507bd` (reseed skipped) | **2 AIAutoPlay runs IDENTICAL**: load line plus turns 980–989, every line. Option confirmed on (`new_random_seed_option=1`). No crash. **This is the baseline.** Log: `docs/oracle-runs/2026-12-06-baseline-vc71.log` (runs 3–4) |

## Baseline

Reference for every later build: runs 3–4 of `docs/oracle-runs/2026-12-06-baseline-vc71.log`
(save `JN19 Shim`, 10 AIAutoPlay turns, 980–989). A candidate build must reproduce them line for line:

    python3 -I tools/oracle_diff.py docs/oracle-runs/2026-12-06-baseline-vc71.log <new oracle.log>

Not a cause: the mod's `ThreadOrganizer` worker threads. Their only call site
(`CvImprovementSystem.cpp:364`) is commented out.
