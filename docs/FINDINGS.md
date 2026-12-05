# Recon findings (Phase 0)

Inputs: `Mods/Master of Mana Tweaked/Assets/CvGameCoreDLL.dll` (7,041,024 bytes) and the
2023 Steam `Civ4BeyondSword.exe` (12,594,192 bytes, SteamStub `.bind` section present).

## Which source tree

`Dev Source` built the shipped DLL: 204 of its 304 tree-unique string literals appear in
the binary, while `Source`'s unique literals (`IMPROVEMENT_HAMLET`, `AIGoverneur.log`, …)
do not. Dev-only functions (`calculateCanalAndChokePoints`, `useClimateBasedStartPos`) are
present. `Source` is an older snapshot. Only seven core files were compared.

## Exe → DLL surface

The exe delay-loads `.\Assets\CvGameCoreDLL.dll` and resolves members by mangled name.

- DLL exports 2,549 symbols; the exe resolves **1,207**. The rest need not be exported by the shim.
- Every name the exe looks for exists in the MoM DLL.
- 46 signatures carry VC7.1 STL containers, 73 carry `CvString`/`CvWString` — mostly UI,
  WorldBuilder and billboard data, not AI hot paths.
- Only 5 virtual members are resolved by name (`CvInfoBase` and `CvPopupInfo` virtual dtors among them,
  so the exe deletes some DLL-allocated objects).
- Types the exe constructs itself (layout frozen, must live in the shim as-is):
  `CvAirMissionDefinition`, `CvBattleDefinition`, `CvDiploParameters`, `CvFractal`, `CvGameText`,
  `CvGlobeLayerData`, `CvPlotIndicatorData`, `CvPopupInfo`, `CvRandom`, `CvReplayInfo`,
  `CvSelectionGroupAI`, `CvTalkingHeadMessage`, `CvUnitFormationInfo`, `CvXMLLoadUtility`,
  `CyCity`, `CyPlot`, `CyUnit`, `PopupReturn`.
- Needs a closer look: `CvSelectionGroupAI` (exe constructs a real game object) and
  `CvXMLLoadUtility` (XML loading partly exe-driven).

Full list: `abi/SUMMARY.md`, machine-readable: `abi/exe_imports.json`. Regenerate with
`python3 -I tools/build_manifest.py <dll> <exe> abi`.

## Python surface

- Boost.Python bindings: ~4,276 `.def`s across 139 exposed classes, plus 159 enums / 1,647 values.
  This layer stays VC7.1 (Firaxis-patched Boost.Python 1.32) and must be generated.
- Enabled callbacks (`PythonCallbackDefines.xml`): `CAN_BUILD`, `CANNOT_TRAIN`, `CANNOT_CONSTRUCT`,
  `CANNOT_RESEARCH`, `CANNOT_DO_CIVIC`, `GET_BUILDING_COST_MOD`, `COMBAT_RESULT`, `ON_UNIT_CREATED`.
- The four AI-evaluation hot ones (`canBuild` 21 lines, `cannotTrain` 135, `cannotConstruct` 120,
  `cannotDoCivic` 24) are constant-lookup rule checks — portable to C++, which is a prerequisite
  for parallel AI evaluation.
- Pure overhead today, removable without behavior change:
  - `cannotResearch` always returns `False` (callback enabled anyway).
  - `AI_unitUpdate` is called unconditionally for every AI unit every turn and always returns `False`.
  - `AI_chooseTech` always returns `NO_TECH`.
- Unconditional AI Python hooks per entity per turn: `AI_unitUpdate`, `AI_chooseProduction`
  (barbarian logic), `AI_chooseTech`, plus `AI_*Promotion`, `AI_CivicValue`, `AI_getGuildValue`,
  specialization hooks. All run from serial code paths — fine on the main thread.

## Pathfinding

- All path searches go through the exe's `FAStar` (`gDLL->getFAStarIFace()`), seven finders
  initialised in `CvMap`. ~150 `generatePath` call sites (131 in `CvUnitAI.cpp`). Single shared
  instance → not thread-safe; a DLL-side pathfinder is a prerequisite for parallel AI.
- "Prefers defensible tiles outside borders": `pathCost` in `CvGameCoreUtils.cpp` adds
  `PATH_DEFENSE_WEIGHT * (200 - defense)` at every turn-end plot but only a flat
  `PATH_TERRITORY_WEIGHT` when leaving own territory. Tunable in the current DLL.
- "Fliers/swimmers stranded at sea": AI plans keyed on `plot()->getArea()`; on an ocean tile the
  unit is in the ocean's area. Fix in AI logic (home/reachable area), not in the pathfinder.

## Existing threading experiment

`ThreadOrganizer` / `ThreadObject` / `CvGame::testParallelFor` — not called from the code inspected.
Broken if enabled: semaphore created with initial count 10 (wait returns immediately), suspend/resume
used as signalling (racy), semaphore leaked per call, and the parallel body calls `canBuild`,
which reaches Python. Remove rather than revive.

## Testing aids already in the mod

- `AIAutoPlay.ini` / Revolution's AIAutoPlay — headless-ish turn running.
- `Assets/Python/OOSLogger.py` — dumps sync checksum info; basis for the per-turn oracle log.
