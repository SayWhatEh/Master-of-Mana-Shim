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

## Phase 3 recon: how the exe touches DLL objects (2026-12-06)

Question (DESIGN §10, decides §4.4): besides calling exported functions, does the exe read object
layout or call vtables directly?

### Method

- **The exe can't be disassembled as shipped.** `.text` has entropy 8.0 (SteamStub-encrypted). The entry
  point is in `.bind`. We did not decrypt it. The analysis works from the headers instead.
- The exe was compiled against the published BTS SDK headers. Anything it does to DLL objects without
  an export is visible in those headers: inline member functions (which it may have compiled in),
  virtual calls (vtable slots), and public fields.
- `tools/dump_layouts.py` compiles a probe against a header set with clang-cl (i686-pc-windows-msvc,
  VC7.1 STL, Server 2003 PSDK) and dumps the record and vftable layout of all 96 classes the exe uses.
  **Checked against the real VC7.1 compiler: 18/18 class sizes identical**, e.g. `CvUnit` 760,
  `CvPlayer` 1796, `CvGlobals` 3292.
- `tools/compare_layouts.py` diffs vanilla vs. MoM. `tools/inline_access.py` (libclang) lists every
  inline function in the vanilla headers that reads fields or calls virtuals, and checks whether MoM
  moved what it touches.
- The logic: **MoM changed a lot and still runs, so the exe can't depend on anything MoM moved.**
  This proves things are *unused*. It can't prove that the unchanged parts *are* used.

Data: `abi/layouts_vanilla.json`, `abi/layouts_mod.json`, `abi/layout_compare.json`
(summary: `abi/LAYOUT_COMPARE.txt`), `abi/inline_access.json`.

### Results

**MoM changed 61 of the 96 exe-used classes**, often near the front of the object:

| Class | Size vanilla → MoM | First moved field | First changed vtable slot |
|---|---|---|---|
| `CvUnit` | 376 → 760 | byte 232 | slot 2 (of 17 → 47) |
| `CvCity` | 796 → 964 | byte 56 | slot 9 (of 49 → 64) |
| `CvPlot` | 208 → 332 | byte 40 | unchanged (1 slot) |
| `CvSelectionGroup` | 80 → 84 | byte 4 | slot 1 |
| `CvGame` | 520 → 672 | byte 4 | unchanged (9) |
| `CvGlobals` | 2508 → 3292 | byte 4 | unchanged (1) |
| `CvPlayer` | 1284 → 1796 | byte 180 | unchanged (66) |
| `CvTeam` | 252 → 280 | byte 102 | unchanged (35) |
| `CvMap` | 76 → 108 | byte 12 | unchanged (3) |
| all `CvInfoBase` subclasses | mostly same size | byte 5 (fits in padding) | slot 3 |

So the exe:
- calls **no** `CvUnit` virtual past slot 1, no `CvCity` virtual past slot 8, no `CvSelectionGroup` virtual
  past slot 0, and no `CvInfoBase` virtual past slot 2 through the vtable.
- doesn't read `CvGame` or `CvGlobals` fields (`getGameINLINE`/`getMapINLINE`/`getDLLIFace` touch moved
  fields). It uses exported getters.
- doesn't use the inline `getOwnerINLINE` of unit, city, plot or group, nor `CvMap::plotINLINE`/`isWrap*`.

**What the exe might still read directly** (inline in the vanilla headers, on fields MoM left in place):

| Object | Fields | Vtable slots | Through |
|---|---|---|---|
| `CvUnit` | `m_pEntity` @4, `m_iX` @20, `m_iY` @24 | 0 (dtor), 1 (`CvDLLEntity::setup`) | `getEntity`/`getUnitEntity`, `getX_INLINE`/`getY_INLINE` |
| `CvCity` | `m_pEntity` @4, `m_iX` @12, `m_iY` @16 | 0, 1 | same |
| `CvPlot` | `m_iX` @4, `m_iY` @6 (shorts) | 0 | `getX_INLINE`/`getY_INLINE` |
| `CvMap` | `m_iGridWidth` @4, `m_iGridHeight` @8 | — | `getGrid*INLINE` |
| `CvInitCore` | nearly all of the first 376 bytes | — | 50 inline getters (game setup data) |
| Info/art classes, `CvArtFileMgr`, `PopupReturn`, `CyArgsList`, `Cy*`, `CvGameText`, `CvDiploParameters` | various | — | inline getters; most are frozen/UI types the shim keeps anyway |

Templates (`CLLNode`/`CLinkList` from `LinkedList.h`, `FFreeListTrashArray`) aren't covered by the inline
scan. The exe receives `CLLNode<IDInfo>*` / `CLLNode<MissionData>*` from `headUnitNode`,
`nextUnitNode` and `headMissionQueueNode`, and almost certainly reads `m_data` from the node directly.

`CvPlayer`, `CvTeam`, `CvGame`, `CvGlobals` and `CvMap` kept their vtables, so virtual calls on them can't
be ruled out this way. Their inline headers don't make any, though, and the exe only resolves 5
virtuals by name: the destructors of `CvInfoBase`, `CvPopupInfo`, `CvRandom`, `CvSelectionGroupAI` and
`CvTalkingHeadMessage`.

### `CvSelectionGroupAI`: the exe owns one, and MoM overflows it

- The exe imports `CvSelectionGroupAI::CvSelectionGroupAI()` and `~CvSelectionGroupAI()` by name, plus
  plain exports such as `init`, `reset`, `addUnit`, `clearUnits`, `uninit`, `headUnitNode`, `nextUnitNode`
  and `canDoInterfaceMode*`. That's the pattern for an object **the exe allocates itself** (at the vanilla
  size) and then constructs and destroys through the DLL. It's the interface selection: the units the
  player has selected.
- **Latent bug in the shipped mod:** MoM (via C2C viewport code) inserted `bool m_lastPlotVisible,
  m_lastPlotRevealed` at byte 4 of `CvSelectionGroup`. That shifts every field by 4, and
  `CvSelectionGroupAI` grows from 116 to 120 bytes. Its last field (`m_iGroupAttackY`) now lies at
  bytes 116–119, **past the end of the exe's 116-byte block**. It works today only because the heap rounds
  allocations up to 8 bytes (116 → 120), or because nothing important sits right after it.
- **Fix (keeps the behavior, restores the size):** move the two bools into the 3 padding bytes after
  `m_bIsBusyCache` (vanilla offset 77). `sizeof` goes back to 116 and every vanilla field returns to
  its vanilla offset. Saves serialize field by field, so the save format is unaffected.
- **Decision:** not applied to the current DLL. The shim defines this object itself (DESIGN §4.4) and
  uses the vanilla size there. See DESIGN §11 for the reasoning.
- The exe imports `~CvSelectionGroupAI()` **by name**. A `delete` through a base pointer would go through the
  vtable instead. So the exe probably holds the object **embedded** (a member of one of its own structures,
  or static) and destroys it explicitly. In that case the 4 extra bytes land on whatever follows it in
  that structure, not on heap slack.

### XML loading (DESIGN §10)

The exe only **sequences** loading: it constructs `CvXMLLoadUtility` (16 bytes, unchanged) and calls 14
phase functions (`LoadPreMenuGlobals`, `LoadPostMenuGlobals`, `SetGlobalDefines`, `SetGlobalTypes`,
`LoadBasicInfos`, `LoadGlobalText`, `LoadPlayerOptions`, `LoadGraphicOptions`, `SetGlobalArtDefines`,
`SetupGlobalLandscapeInfo`, `SetPostGlobalsGlobalDefines`, `ResetLandscapeInfo`, `ResetGlobalEffectInfo`,
`CleanUpGlobalVariables`). All parsing happens in the DLL, which reads through the exe's XML service
(`gDLL->getXMLIFace()`).

## Testing aids already in the mod

- `AIAutoPlay.ini` / Revolution's AIAutoPlay — headless-ish turn running. Started in game with
  Ctrl+Shift+X, which asks for a number of turns.
- `Assets/Python/OOSLogger.py` — dumps sync checksum info; basis for the per-turn oracle log.

## Phase 3a: pass-through shim (2026-12-06)

- The shim exports exactly the 1,207 manifest symbols, each a jump into `MoMCore.dll`. The game
  started, loaded the save and ran 2×10 AIAutoPlay turns. **So the manifest is complete**: the exe
  resolves nothing outside it.
- Loading the core from the shim's `DllMain` (`LoadLibraryEx` by full path) works.
- VC7.1 linker quirk: an export whose internal symbol is a plain C name gets everything after the
  first `@` stripped, in `.def` files and `/EXPORT:a=b` alike. The stub symbols have to carry the
  mangled names themselves. They're assembled by clang (`shim/generated/stubs.s`), and the VC7.1
  linker still does all the linking.

## Phase 3b.2: exe service interfaces (2026-12-06)

- 15 interface classes, 656 virtuals including inherited ones. `CvDLLFlagEntityIFaceBase` and
  `CvDLLPlotBuilderIFaceBase` derive from `CvDLLEntityIFaceBase`. `CvDLLSymbolIFaceBase.h` also declares
  the Feature, Route and River interfaces.
- `CvDLLFlagEntityIFaceBase` re-declares `setVisible` and `updateGraphicEra`, which hides the base
  overloads. Calls go through the declaring class, still virtual.
- One variadic virtual: `CvDLLUtilityIFaceBase::getText(CvWString, ...)`. VC7.1 makes variadic members
  cdecl and pushes `this` **last**, after the hidden return pointer and the arguments. So `this` is at
  `[esp+4]` on entry, as checked on VC7.1 compiler output. The wrapper is a naked thunk that swaps `this`
  and jumps through the vcall thunk.
- `DllExport` is unconditionally `__declspec(dllexport)` (`CvGameCoreDLL.h`). Any binary that includes the
  game headers compiles and exports every `DllExport` inline function. The shim builds against a private
  header copy with `DllExport` empty.
- The Boost.Python headers add a static initializer that references `_Py_NoneStruct`, so including them
  makes a DLL import `python24.dll`. That's harmless here (the exe loads it), and goes away in 3b.4.

## Phase 3b.3a: pointer crossings (2026-12-06)

Static audit (`tools/audit_pointers.py`, `docs/POINTER_AUDIT.md`): 840 crossing sites.
- 620 exported `this`, 52 export params (exe→core), 34 export returns (core→exe), 91 interface params
  (core→exe), 14 interface returns (exe→core).
- **No out-parameters** (`Family**`, `Family*&`) and no game objects by value.
- One struct carries game-object pointers: `CvMissionDefinition` (`m_aUnits`, `m_pPlot`), passed to
  `AddMission`. The exe reads it only through exported getters (`getUnit`, `getPlot`), which translate.
- 23 `void*` sites: memory (`newMem`/`delMem`…), Python argument lists, `genericEvent` args, FAStar
  `Initialize`/`SetData` user data (handed back to core callbacks untouched). None carries game objects to
  the exe.

Runtime check (identity translation, every pointer handed to the exe recorded, every pointer coming
back checked), 2 × 10 AIAutoPlay turns:

| Family | exe→core per run | core→exe per run | Distinct objects | Unknown |
|---|---|---|---|---|
| Globals | ~13 M | ~13 M | 1 | 0 |
| Plot | 6–8 M | 3.4–4.3 M | 2,992 | 0 |
| Map | ~5.3 M | ~5.3 M | 1 | 0 |
| City | 4.8–5.0 M | 0.4–0.5 M | 132 | 0 |
| Unit | 3.1–4.9 M | 1.0–1.8 M | ~1,910 | 0 |
| Player | 4.3–5.3 M | 3.3–3.5 M | 58 | 0 |
| Game | 0.4–0.6 M | 0.4–0.6 M | 1 | 0 |
| Group | 0.23–0.30 M | ~5 k | 3 | 1 (exe-owned selection group, expected) |
| Team | 0 | 561 | 51 | 0 |
| Area, Deal, PlotGroup | 0 | 0 | 0 | 0 |

Consequences for the proxies:
- No untranslated path was found: everything the exe passes back, it got through a translated site.
  (AIAutoPlay doesn't exercise every UI path. Repeat the check with manual UI play before release.)
- Area, Deal and PlotGroup never cross: no proxies needed.
- The singletons (Globals, Map, Game) cross millions of times per 10 turns, so their translation must be
  close to free (a compare, no lookup).
- Plot (~3k), Unit (~2k) and City lookups must be O(1): the proxy holds the core handle, and the core
  object holds its proxy pointer. No maps.

## Phase 3b.3b-1: plot stand-ins (2026-12-06)

- The exe now only sees shim-owned 12-byte `CvPlot` stand-ins (`shim/ShimCoreAbi.h`). Two AIAutoPlay runs:
  oracle identical to the baseline; 2,992 stand-ins (the whole map) created at load and destroyed at
  exit; ~3.5 M core→exe and ~6 M exe→core plot crossings per run, none stale or missing; no virtual
  call on a stand-in.
- The core never copies a `CvPlot` (copying is now a compile error and the build passed).
- **One untranslated route exists, and it's in the vanilla headers:** `CyPlot::getPlot()` is inline
  (`return m_pPlot;`) and so are `setPlot`/`isNone`. A `CyPlot` holds the *core* plot, because the core's
  Python methods use it. When the exe reads one, it gets the core plot. Seen once per run, at
  `CvGame::getPlotUnits param 0`. It's the only route the audit leaves open (mission definitions are
  read through the exported, translated `getPlot`).
- That's harmless, now and after the compiler switch: the core `CvPlot` keeps its vtable at 0 and the
  shorts X/Y at 4/6 (MoM didn't move them, and any compiler using the Microsoft x86 C++ ABI lays them out
  the same way). So the shim now accepts a genuine core plot coming back (its stand-in links back to it),
  counts it, and logs it once per site as `CORE`. Anything else is still `NOTPROXY`.
- Same pattern to expect for `CyCity`/`CyUnit` (`getCity()`/`getUnit()` are inline too). For those, the
  core object's exe-readable prefix (entity @4, X/Y) must stay in place in the core class as well, not
  only in the stand-in.

## Map scripts: the exe's own bindings need `CvRandom` (2026-12-07)

Found by the maintainer: a new MoM_WildErebus map had almost no hills or water. Map scripts call
`CyFractal().fracInit(..., self.mapRand, ...)`. `CyFractal` is bound by the **exe**, and its `fracInit` takes a
`CvRandom&`. Boost.Python looks converters up by type name (the registry is shared). Since 3b.4 the shim publishes
the DLL's classes as renamed stand-ins (`ShimPy_CvRandom`), so nothing was registered under `class CvRandom`, the
call raised a type error, and the script's fractals fell back. Broken since 3b.4 step C; the oracle can't see it
because AutoPlay from a save never generates a map.

The exe's RTTI names (`.?AV...@@` in its unencrypted read-only data) list every type its bindings can name.
The only DLL game type among them is `CvRandom` (the `Cy*` ones keep their names in the shim, and
`CvTalkingHeadMessage` is shim-native). Fix: `shim/pybind/exetypes.cpp`, a separate unit with a name-only
`class CvRandom`, registers an lvalue converter for that type_id that returns the core `CvRandom*` behind the
Python object (`shimPyCoreRandom` in manual.cpp). Registered right after the bindings are published.

Also found: `tools/build_pybind.sh` had a stray `if` (no `then`) in its link-check step since 3b.4 step C;
every build since reused the objects (`SKIP_PYBIND=1`), so it never ran. Fixed. Regenerating the stand-ins picked
up the header changes since then (`hdr/CvGameCoreDLL.h`, `CombatDetails::sUnitName` as ExeWString); the binding
table and its signature are unchanged, so the core needed no rebuild.

## Phase 5, step 2: a path finder in the core (2026-12-11)

`Dev Source/CorePathFinder.h/.cpp`: A* over `FAStarNode` records driving the existing callbacks (pathDestValid,
pathHeuristic, pathCost, pathValid, pathAdd) directly, after "A* Explorer" (J. Matthews), which Firaxis' FAStar
header names as its base, with Civ4's notify codes. The FAStar adapters answer `GetInfo`, `IsPathDest`,
`IsPathStart`, `GetStart*`, `GetDest*` for it (`corePathOwns`). Test harness `Dev Source/CorePathCompare.cpp`
(oracle builds): after every exe search in `CvSelectionGroup::generatePath`, variants solve the same request and
are compared on found, moves/turns at the end (`m_iData1/2`), cost (`m_iKnownCost`) and route; the game keeps the
exe's answer (oracle unchanged). Per turn in `Oracle\pathcmp.log`.

Round 1 (run 93, turns 980–984, `docs/oracle-runs/2026-12-11-pathcmp-round1.log`): ~56,000 searches, two thirds
with `bReuse`. All four variants agree with the exe on found/not found every time. Best: re-sorting an open node
when its cost improves (D). Fresh searches: 0 data and 0 cost mismatches, 77 routes differ out of ~18,500 (equal
cost, opposite side of a tie: child order). Reused searches: ~5% differ in cost (the exe continues its previous
tree; the variants searched fresh). Round 2: D with six child orders, ties oldest-first and equal-cost
replacement, and each variant continuing its own previous tree on `bReuse`.

Round 2 (run 94, identical to 93; `docs/oracle-runs/2026-12-11-pathcmp-round2.log`): continuing the variant's own
tree on `bReuse` cuts reused cost mismatches 1,921 → 23, but 1,498 reused searches found nothing where the exe found
a path: a fresh search that failed `pathDestValid` left its (empty) tree marked reusable. Fixed. Child order: dx or
dy outer ascending tie (77 fresh route differences each); the other orders, oldest-first ties and equal-cost
replacement are worse. Round 3: equal-f ties broken by the heuristic (smaller or larger h first).

Round 3 (run 95, identical to 94; `docs/oracle-runs/2026-12-11-pathcmp-round3.log`): the reuse fix brings reused
found/not-found mismatches 1,498 → 21. Heuristic tie-breaks change nothing. D0 now agrees fully on ~99.6% of fresh
and ~99.4% of reused searches; fresh mismatches are only the 77 equal-cost route choices, and they don't follow a
fixed order (two tiles west the exe goes north, three tiles west from the same start it goes south). Round 4 logs
per-node cost/moves/turns along both routes, and the core's own node at each plot of the exe's route.

Round 4 (run 96, identical to 95; `docs/oracle-runs/2026-12-11-pathcmp-round4.log`): in every logged route
mismatch the core reaches each plot of the exe's route with the same cost, moves and turns; only which of two equal
nodes is expanded first differs (e.g. heading west from (56,22) the exe expands the north-west neighbour first, the
core the south-west one). So it is the child order after all, but none of the six tried. Round 5: the four mixed
orders (one axis ascending, the other descending).

Round 5 (run 97, identical to 96; `docs/oracle-runs/2026-12-11-pathcmp-round5.log`): dx outer ascending with dy
descending (M6) cuts fresh route mismatches 77 → 9 (reused 115 → 79). The 9 left head east, where the exe prefers
the y+1 neighbour, while heading west it prefers y−1: consistent with an order that goes around the plot
(counter-clockwise on the map grid). Round 6: the 8 starting points of that circle.

Round 6 (run 98, 3 turns, identical to 97 except its last turn; `docs/oracle-runs/2026-12-11-pathcmp-round6.log`):
no starting point of the circle beats M6 (best R0/R7: 6). M6 leaves 4 fresh route mismatches in ~11,500 (2 distinct
cases: heading east the exe prefers y+1, which every fixed order that gets the west-bound cases right gets wrong), so
something besides a fixed child order decides those ties. Reused searches: ~170 of ~25,700 differ (17 found,
66 moves/turns, 23 cost, 64 route). Status with M6 (A* Explorer, dx outer ascending / dy descending, re-sorting
improved open nodes, newest first among equal f, continuing its own tree on `bReuse`): fresh 99.97% identical,
reused ~99.4%. The comparison now needs `PATH_COMPARE=1` (it multiplies path finding time); oracle builds no longer
run it by default.

Switch (approved by the maintainer, option A, 2026-12-12): `CvSelectionGroup::generatePath`/`getPathLastNode`/
`resetPath` use a core `CorePathFinder` with M6 (except in `PATH_COMPARE` builds). The exe's interface path finder
(the right-click preview) is unchanged. Runs 99–100 (10 turns) identical to each other: **new baseline**
(`docs/oracle-runs/2026-12-12-corepaths-baseline.log`); they differ from the old runs from turn 980, as expected.
Turn 989: units 1,872 (old 1,855), power +1.3%, cities 132 (same). But slower: `generatePath` 1.75 s a turn vs
1.27 s through the exe, turn 5.13 s vs 4.56 s with the profiler. Cause: the open list was a sorted linked list
(O(n) insert, as in A* Explorer). Now a binary heap ordered by (f, insertion number, newest first), which gives the
same order for M6 (re-sorted nodes are re-inserted with a new number), so runs must stay identical to 99–100.

Heap (runs 101–102, identical to 99–100; `docs/oracle-runs/2026-12-12-corepaths-heap.log`): `generatePath`
1.75 → 1.70 s, so the open list wasn't the cost. Work count (`PATH_COMPARE`, run 103, the exe's search in use;
`docs/oracle-runs/2026-12-12-pathcmp-work.log`): on the same requests the core search makes as many callback
calls as the exe (slightly fewer: e.g. turn 980 `pathValid` 4.57 M vs 4.60 M, `pathCost` 3.40 M vs 3.42 M,
`pathAdd` 0.73 M) and takes 22% less time (turn 980: 1,432 ms vs 1,836 ms). The slower turns of runs 99–102 come
from the diverged game (from turn 982 it asks for more expensive paths), not from the finder: once a build changes
play, compare timings only against runs of the same baseline. Each reached plot is checked ~6 times (valid/cost
per neighbour), which is where the next gain is.

Move-through memo: `pathValid` tests the plot moved FROM, so `canMoveThrough`/`canMoveOrAttackInto` (a loop over the
group's units) ran once per child of every expanded plot. In the core's searches the answer is now kept per plot
for the duration of one `generatePath` call (`CorePathFinder::plotMemo`; cleared every call, also with a reused
tree). Runs 104–105 identical to the new baseline (99–102): `generatePath` 1.70 → 1.29 s a turn, turn 5.07 →
4.66 s with the profiler (`docs/oracle-runs/2026-12-12-pathmemo.log`, `...-profile-pathmemo.log`).

Who asks for unit paths (runs 106–108, identical to 104–105; callers by return address, `profile.log` `caller` /
`close` / `closefail` lines; `docs/oracle-runs/2026-12-12-profile-closeunit.log`): of ~10,200 searches and 1.29 s a
turn, `CvAIGroup::getCloseUnit` makes 397 and takes 854 ms, and 90% of them fail. Nearly all of that is
`update_Reserve_ReinforceDestroyLair`: 207 failing searches a turn, ~2,000 nodes each, 763 ms. The examples are all
one case: ten `UNIT_VAMPIRE_LORD`s at (57,33), each its own group, every turn searching towards an
`IMPROVEMENT_MERCENARY_FORTRESS` at (66,37) whose tile has water on 7 sides and enemy units on the 8th land
neighbour. Next: `getGroupPowerWithinRange` 142 ms, `AI_isPlotThreatened` 111 ms.

Fix: `pathValid` checks the plot a step starts from, so the last step into the destination must
start on a neighbour the group stands on, or (AI or revealed) can move through (`canMoveOrAttackInto` with
`MOVE_THROUGH_ENEMY`). `CvSelectionGroup::canReachFromSomeNeighbour` tests that before a non-reuse search; with no
such neighbour the search answers "no path" without running (and leaves no tree, like a failed search
that is not continued). pathValid's other tests only refuse more, so the answer is the search's.
Result (runs 109–110, identical to the new baseline 104–107 and to each other): `generatePath` 1.29 → 0.51 s a turn,
`AI_unitUpdate` 1.62 → 0.84 s, turn 4.66 → 3.89 s with the profiler (`docs/oracle-runs/2026-12-12-neighbourcheck.log`,
`...-profile-neighbourcheck.log`).

Also seen once (run start before 103): a fault at startup in XML loading (`SetGlobalClassInfoTwoPassReplacement
<CvTerrainInfo>`, a heap error in the exe's `delMemArray`). The same build started fine on the next try; first
such fault in 87 starts of the test folder. Watch for it.

## AI: idle invasion stacks (2026-12-19)

The maintainer saw AI units piling up on certain plots and never being reassigned, which made the AI weak in wars.

**Diagnostics** (oracle builds):
- `Oracle\idle.log` (OracleLog.cpp, kept): every AI selection group that stands still, outside its own cities after
  3 turns, or in its own city with an offensive unit AI after 5 turns. Each line gives position, war state, unit AIs,
  mission and queue, and the head unit's MoM AI group (type, status, plots).
- `Oracle\aiwar.log`: the mod's own OOS-log traces for the invasion and war-target code, written while an
  `OracleTraceScope` is active. Build with `AIWAR_TRACE=1`. They are off by default, because some logging blocks
  might have side effects and oracle builds must play like release builds. Added traces: one state line per invasion
  group per turn; NO BEST PLOT, WAIT FOR MOVED UNITS and NO PATH in `update_City_Invasion_AttackCity`; and on
  NO PATH a flood fill over `canMoveThrough` that reports what stops the unit (`oracleExplainNoPath`).

**What was found** (a 13-civ late-game save, turns 627–646):
- AI units mostly stand as one-unit selection groups on the same plot, so a "heap" is many groups in one MoM AI group.
- The heaps were `AIGROUP_CITY_INVASION` groups in status 1 (TAKECITY: enough units), up to 37 units, at their
  gathering plot for 20+ turns with full moves. 247 idle invasion units in 17 groups at turn 636.
- Every turn the march step (plot next to the target) got **NO PATH**: 2,354 times in 10 turns. This happened even
  for groups at war with the target.
- The flood fill showed one landmass (same area), stopped by water and peaks, by tiles of civs at war (enemy units
  on them), and by unowned tiles (barbarians, animals). `canMoveThrough` refuses tiles with visible enemy units, and
  the march path had no `MOVE_THROUGH_ENEMY`. So chokepoints held by enemy units, barbarians or animals block every
  route.
- War on a peaceful target is only declared when the stack orders a move into the target's land
  (CvSelectionGroup.cpp, "declare War as AI"); the explicit declaration in the invasion code is commented out.
  A stack that never moves therefore never declares war.
- `update_City_Invasion_isTargetStillValid` drops the target only if war can't be declared. So the stack waits
  forever, and no new invasion group forms in that area while it isn't full.

**Fix** (`AI_GroupCityInvasion.cpp`, changes AI play):
- When the plain path to the plot next to the target fails, retry with `MOVE_THROUGH_ENEMY` and march with those
  flags.
- A gathered stack that makes no progress for 5 turns in a row gives up (`setDeathDelayed`), so its units return to
  the reserve. "No progress" means no plot next to the target, or no unit set off even attacking through. The count
  is in memory only, not saved; it restarts after a load.

**Result** (20 turns from the same save):
- Idle invasion units 247 → 79 at turn 636, and 122 → 62 at turn 646.
- Stacks march; player 2 declared war and took two cities.
- One group gave up. The attack-through path existed 1,196 times and was still missing 949 times (targets walled
  off even then); those groups now give up after 5 turns instead of waiting forever.

**Seen, not changed:**
- Worker groups stand next to their build plot for 20 turns: `update_Worker` re-issues a move order to a plot they
  can't enter.
- Some players create a new, empty invasion group with the same target every turn.

Determinism: oracle runs 123–124 from `JN19 Shim` (without AIWAR_TRACE) are identical; they are the new baseline.

## Fixes from the CivFanatics thread (2026-12-29)

Three bugs reported in the Tweak mod thread (page 33), fixed for Release 2:

- **Barbarian combat modifier** (Watermelon, fix by Sephi). In `CvUnit::maxCombatStr` (`this` defends, `pAttacker`
  attacks) the first block, for a barbarian *defender* ("TB" fields, as in BtS and as the animal pair above it is
  written), tested `pAttacker->isBarbarian()`. So a barbarian attacker got both blocks: the AI-vs-barbarian modifier
  (the inner test saw a non-human attacker) plus the "AB" block. Watermelon measured about -55% for a human defender on
  Deity. Now `isBarbarian()`.
- **Disjunction and Purge** (Watermelon: "Disjunction and dispelling the locust swarm don't work"). A successful roll
  in `ApplyGlobalEnchantment` (10% + `iDisjunctionPower`) only did `changeProjectCount(-1)` on the target team. The
  enchantment's effects stayed on its victims for good (Locust Swarm's temporary tech, mana reductions, school cost
  changes) and its caster stopped paying upkeep. Now it calls `RemoveGlobalEnchantment` on the target team's leader,
  the same path as an enchantment ending for lack of upkeep (effects off, "cancelled" message, count -1).
- **Food from angry citizens into settlers/workers** (Sezren: -2 net food, +13 food into a Worker). In
  `CvCity::getProductionDifference` the food added to food-production units used `foodConsumption(true)`, which
  leaves angry citizens out, while `foodDifference` counts them. This line is unchanged from the vanilla BtS SDK; Master
  of Mana makes it large (unhappiness is common, `2*healthRate`, civic food per citizen). Decided with the maintainer:
  only the real surplus goes in now (`foodConsumption()`), also in the production hover text (`CvGameTextMgr`).
  `CvCityAI`'s food planning still uses the old measure.
- Oracle runs 139 and 141 from `JN19 Shim` are identical; they are the new baseline (they differ from 128–129 from
  turn 985). Run 140 was the maintainer's UI check on another save.

## AI: endless barbarian turn (2026-12-28)

The maintainer's game (autosave turn 642, release build) never finished the AI turn; the UI kept responding.

- **Diagnostic** (oracle builds, kept): `Oracle\stuck.log`. `oracleStuckCheck` (called from `CvGame::updateMoves` for
  every AI player whose turn is open) dumps, after 300 frames in one turn and every 300 frames up to 3000, the groups that
  hold the turn open (ready with `isUpdateNecessary`, or busy): group state, mission, AI group, whether it's in the group
  cycle, and up to 6 units. It then traces the next 400 orders of that player: `A` (group AI update entered), `M`
  (`pushMission`, with the caller as a `MoMCore.map` address) and, for MOVE_TO, the target tile and its units (`T`, `TU`).
  `R` marks a trace started by a unit passing 150 AI updates, `E` a unit stopped by the safety net below.
- **Finding:** the barbarians (player 50) never finished: three Mistforms at 4,33 with full moves and no orders. Each frame
  `AI_anyAttack` (later also `AI_cityAttack`) ordered MOVE_TO 3,32: a Super Forts fort owned by player 11 holding only a
  barbarian archer. No visible enemy, and the Mistform can neither enter nor attack the tile. `groupMove` refused the step
  and split the unit into a new group (the group id rose every frame) without using a move.
- **Cause** (mod code, not the shim): with Super Forts, the attack routines treat an enemy-owned fort as a city. The path
  check assumes a war declaration (`pathDestValid` uses `AI_isDeclareWar`, true for UNITAI_ATTACK with a limited war plan),
  but the MOVE_TO they push declares none: the mod only declares for city-invasion groups, and barbarians never can. Our
  core pathfinder calls the same `pathDestValid`, so the original DLL makes the same choice. Each refusal leads straight back
  to the same choice, so any occurrence hangs the turn.
- **Fix:** `AI_anyAttack`, `AI_cityAttack` and `AI_leaveAttack` only consider tiles the unit can enter or attack now
  (`canMoveOrAttackInto` without declaring war). `AI_stackAttackCity` has the same pattern but steers multi-turn stacks
  toward planned wars, so it is left alone. **Safety net:** `CvUnitAI::AI_update` counts AI updates per unit and game
  turn (`coreNoteAIUpdate`, memory only, cleared by `CvGame::reset`); past 200 the unit's moves end (`AI_EndlessUnit`
  in aiwar.log, `E` in stuck.log). The AI's own loop guard allows 100 per frame, so normal units never get near it.
- **Result:** with only the `AI_anyAttack` fix the safety net still ended two Mistforms (the trace then showed
  `AI_cityAttack`); with all three fixes the turn ends at normal speed and the net never fires. Oracle runs 137–138 from
  `JN19 Shim` are identical to each other **and to the baseline 128–129**: the change only acts where the AI would loop.

## AI: stacks that never pick another target (2026-12-21)

The maintainer saw Lanun and Illia at war for the whole of `JN23` with almost nothing happening, even after he had
emptied the three Illian cities closest to Lanun. A side-by-side run of the **original shipped DLL** was just as
passive, so this was not caused by the shim.

- **Diagnostic** (oracle builds, kept): `oppLogTurn` (OracleLog.cpp) writes `Oracle\opportunity.log`: per turn
  `C` cities with at most one defender, then per AI at war with the owner, `A` how many of its land units are
  within 4 tiles, and `U` the closest 12 with unit AI, AI group (type, status, plot, target), mission, activity,
  moves and whether they can attack. `AIWAR_TRACE=1` builds also log every target choice (`LookForOtherTarget`)
  and, when a stack counts fewer than 5 attackers, why each unit was or wasn't counted (`AI_Attackers`).
- **Finding:** Lanun's 9-unit invasion stack stood 4 tiles from Hooplak (0 defenders) for the whole run without
  moving. Its target was Oistins (defence 14,535 against the stack's 11,065), and its status was
  `LOOK_FOR_OTHER_TARGET` every turn. Seven players had stacks stuck in that status.
- **Cause** (Tweaked code, in the baseline source): `update_City_Invasion_LookForOtherTarget` picked the enemy city
  nearest to the *current target*, which is always the target itself (distance 0), and scored every city by the
  target's own defence. A stack that could not take its target never switched.
- **Fix:** the nearest city, measured from the stack, of any team at war with us, on the target's area, revealed to
  us, that the stack can take by the same rule as `update_City_Invasion_enoughUnits` (enemy strength within 2
  tiles x 130% < our group's strength), and only with at least 5 possible attackers. If none qualifies, the old
  behaviour stays: keep the target and wait in a secure plot.
- **Result in JN23:** Lanun's stack switched Oistins -> Gostai -> Hooplak and marched. After one turn it withdrew,
  because Illia moved units within 2 tiles (and by turn 628 about 5,700 defence into Hooplak). The attacker trace
  stayed silent, so the stack never lacked attackers; the withdrawal is the AI's normal strength check. The
  same happened at Sliktor. Lanun's stack has 1-move trebuchets, so it loses that race. Making slow stacks
  commit faster would be a separate change (docs/TODO.md).
- Determinism: oracle runs 128–129 from `JN19 Shim` are identical; they are the new baseline (they differ from
  123–124 from turn 986). Turn time unchanged (4.94 s against 5.02 s, profiler off, wall clock between turn ends).

## Post-release: garbage player names in hovers (2026-12-16)

After a full game with Release 1 the maintainer found that two hovers showed nothing: diplomacy-screen leaderheads
(`WIDGET_LEADERHEAD`) and the scoreboard entries of other players (`WIDGET_CONTACT_CIV`). The player's own scoreboard
entry worked, because it shows the score breakdown.

- **Diagnostic** (oracle builds, kept): `CvDLLWidgetData::parseHelp` runs inside a fault check. Every distinct
  hover (widget, data1, data2), up to 3 times each, and every fault go to `Oracle\help.log` (`oracleNoteHelp`,
  OracleLog.cpp). The texts were built without faults, but read for example `Furious towards ???????????|Vassal of |…`,
  and the game drops a tooltip like that.
- **Cause:** in the MSVC 2022 core `EXE_STR_RET(T)` is a copy (ExeLayout.h). Eight `CvPlayer` functions returned
  their `CvInitCore` getter's result as a `const wchar*`: `getName`, `getNameKey` and the civ description, short
  description and adjective, plain and `Key`. That pointer went into a destroyed temporary. The same functions feed
  `CyPlayer` names in Python and every `getText` that takes a player name.
- **Fix:** `CORE_PLAYER_STR` (CvPlayer.cpp) keeps the copy in a per-player string, valid until the next call of the
  same function for the same player. The original's `m_szTemp` gave no more than that. The VC7.1 build is unchanged.
  A scan found no other function returning, or variable keeping, a raw pointer from the 33 `EXE_STR_RET` getters.
  Retest: names correct (`Furious towards saywh|Vassal of saywh`), no faults.
- **Lesson:** the oracle can't see text, so a string bug like this only shows in UI testing.

The same game's `shim_audit.log` had two faults the game caught:
- `MoMCore.dll+0x2B8888`, three times: `CvTeam::hasMasteredTech` called from Python (`CyTeam`) for a team slot
  that was never set up. `m_pabHasTech` is NULL, and the read was NULL + tech 237. No Python screen calls it
  directly, so the caller is probably a Python requirement in XML. It's a bug in the original too. Guarded: the
  function answers false without a tech table or for an out-of-range tech.
- `Civ4BeyondSword.exe+0x15E955`, once: a 64K-character copy from NULL inside the exe, called from a Python screen
  through Boost.Python. Not explained yet.

## Phase 5: city and player AI (2026-12-12)

The city AI and player AI got timers on their sub-functions (runs 113–114). The worst spots, ms per turn:
- `AI_doCommerce` (374): almost all of it is `AI_getGoldTreasury`.
- `AI_doEmphasize` (351).
- `AI_doDiplo` (180).
- Behind the first and third: `AI_getAttitudeVal` (22,700 calls) and `AI_techTrade` (17,000).

These changes all give the same results. Runs 115 and 116 are identical to the baseline (99–114).
- **Emphasis** (`CvCityAI::AI_doEmphasize`):
  - Every AI city of a player with more than one city first set the avoid-angry emphasis on, then (SpyFanatic's
    `else` branch) off again. Each change reassigned all the city's tiles, so every AI city did it twice a turn
    and ended where it started.
  - Now each emphasis goes straight to its final value. If the original would have changed anything but no final
    value differs, the tiles are reassigned once, with the final settings, as the original's last reassignment was.
    The original loop is kept under `#if 0`.
  - This works because `AI_assignWorkingPlots` clears the city's tiles and specialists first, so its result doesn't
    depend on the previous assignment. Runs 115–116 confirm it.
  - Gameplay note, not changed: because of that `else`, AI cities never avoid angry citizens.
- **Attitude memo** (`CvPlayerAI.cpp`, `CoreAttitudeMemoScope`):
  - `AI_getGoldTreasury` (a const function) checks every tech against every friendly player through
    `canTradeItem` → `getTradeDenial` → `AI_techTrade` → `AI_getAttitude`. Each attitude is computed from scratch
    from about 30 terms.
  - Inside the scope `AI_getAttitudeVal` returns an answer it already computed. It still writes
    `m_aiAttitudeCache`, with the same value, because that array is saved.
  - The mod's own attitude cache (CAR mod) has its lookup commented out. It wasn't invalidated when ranks, war
    success, memories and so on changed, so it isn't turned back on.
- **Tech requirements** (`CvTeamAI::AI_techTrade`): per tech, the lists of units and buildings that need it are
  built once from XML data (`coreBuildTechRequirements`). The function loops over those lists instead of over
  every unit and building type.
- **Promotions** (`CvUnitAI::AI_promote`): `canPromote(e, -1)` can only succeed for a promotion-ready unit, a unit
  with a free pick above level 3, or a gear promotion. The call is skipped for the others.

Results (profiler on):

| | before (114) | after (116) |
|---|---|---|
| `AI_getGoldTreasury` | 423 | 102 |
| `AI_doEmphasize` | 356 | 130 |
| `AI_techTrade` | 557 | 207 |
| `AI_promote` | 96 | 7 |
| turn | 3.85 s | 3.20 s |

Left, ms per turn:
- `AI_addBestCitizen` 221: 4,000 calls from the remaining one-per-city tile assignments.
- `AI_getPlotDanger` cache misses 152: 11,800 a turn, 13 µs each.
- `AI_techTrade` own time 108.
- `AI_getAttitudeVal` 105: now mostly in `AI_doDiplo`. Its loops trade and change contact timers between checks,
  so the memo needs care there.

## Phase 5: buffered save writes (2026-12-12)

Autosave took 0.44 s a turn, 0.30 s of it in 1.9 M separate `FDataStreamBase::Write` calls: the core writes
a save value by value, and each value was one call through the stream wrapper into the exe.

Change: the core-side stream adapter (`tools/gen_ifaces.py`, `STREAM_CLASS`) keeps a 64 KB buffer.
- Single-value `Write`s and array `Write`s up to 32 KB append to it.
- Every other method (strings, reads, position queries, larger arrays) flushes first, so the exe sees the
  same bytes in the same order.
- A flush is one `Write(int, const byte[])` call into the exe.
- The buffer is also flushed when a pool slot is re-pointed, when the exe pointer is unwrapped, and when
  the outermost core function that wrapped the stream returns.
- That last case uses `CoreStreamScope` (`CvGameCoreDLL.h`). The script added it after all 249
  `coreStream(...)` sites in Dev Source, so nothing is left in the buffer when control goes back to the exe.

Result (runs 111, 112, log tag `2eddc71` plus this change):
- **Game:** identical to the baseline (99–110) and to each other.
- **Saves:** autosaves for turns 980/985/989 were unpacked (24 zlib chunks, ~35 MB) and compared with the
  old build's (run 110). The headers match, and so do the decompressed lengths. The few hundred differing
  bytes all sit in fields that also differ between the two runs of the new build: offset 20, two values
  near 14.4 K, scattered fields from ~7.5 MB on, and the 32-byte checksum at the end of the file.
  No byte differs only because of the build.
- **Writes:** 1.89 M calls / 306 ms → 53 K flushes / 222 ms. The rest is the exe's own handling of the
  bytes.
- **Autosave:** 443 → 312 ms.
- **Turn:** 3.88 → 3.75 s (profiler on).
- **Still unbuffered:** `WriteString` (134 K calls, 75 ms a turn). It could get the same treatment by
  writing its exe format (length + characters) into the buffer, but that format would need checking first.

## Phase 5: profiler (2026-12-11)

`Dev Source/CoreProfile.h/.cpp` (oracle builds only): `CORE_PROF("name")` scopes record calls, inclusive and
exclusive time per name; `oracleLogTurn` writes them per turn to `Oracle\profile.log` (`T turn`, then
`incl_ms excl_ms calls name`, largest first). Timed: game/player/team/map/city turn functions, city AI and
production choice, unit AI, each AI group type, `generatePath`, `AI_getPlotDanger`, and every core → exe
interface call by method (generated, `tools/gen_ifaces.py`), Python `callFunction` also by module and function.
Only the thread that runs `CvGame::update` is timed; names are registered under a lock.

Two startup hangs on the way. The first build timed the exe's memory functions too. The core's `operator new`
goes through `gDLL->newMem`; setting up the timer for `newMem` (a function-local static) allocated, which called
`newMem` again while its static was still being initialised, and MSVC's thread-safe statics wait for that forever.
The memory functions (`*Mem*`) are not timed now. (The second build added the thread checks, which are worth
keeping but were not the cause.)

First profile (runs 84–85, 10 turns from `JN19 Shim`, identical to each other and to runs 82–83 through turn 988;
`docs/oracle-runs/2026-12-11-profile-first.log`). The profiler adds about 28% (9.4 s vs 7.3 s per turn), mostly on
the ~30 million tiny exe calls below. Per turn, turns 981–989:

- Pathfinding: `GeneratePath` 6.3 s inclusive, 18,285 searches (10,123 through `CvSelectionGroup::generatePath`).
  Inside it the core's callbacks call back into the exe for things that never change during a search:
  `getFAStarIFace` 15.1 M calls, `GetInfo` 12.8 M, `IsPathDest` 2.2 M. In the original DLL those were direct
  virtual calls; through the shim each is a core → shim → exe round trip.
- `CvTeam::doTurn` 3.55 s inclusive (includes the players' turns), `AI_unitUpdate` 2.9 s, AI group type 0
  (reserve) 1.74 s, city AI 0.61 s, `AI_doTurnPre` 0.46 s, `AI_doTurnPost` 0.25 s, `AI_doTurnUnitsPost` 0.21 s.
- `AI_getPlotDanger` 1.9 M calls, 0.23 s.
- Autosave 0.44 s, of which `FDataStreamBase::Write` 1.9 M calls (0.30 s): the save is written value by value
  through the interface.
- Python in total 0.26 s: `AI_CivicValue` 64 ms, `canCast` 53 ms, `cast` 50 ms, `onEvent` 36 ms. Not a bottleneck.

Step 1, caching (runs 86–87, identical to runs 84–85 and to each other): the core-side adapters keep the
utility interface's `get*IFace()` pointers after the first call, and answer FAStar `GetInfo` for a search the
core started itself (its `iInfo` is fixed for the search; searches the exe starts still ask the exe). This removes
~28 M crossings per turn. With the profiler on: turn 9.6 s → 8.1 s, DLL time (`CvGame::update`) 9.06 s → 7.54 s,
`GeneratePath` 6.29 s → 4.77 s, `AI_unitUpdate` 2.90 s → 1.55 s. Part of that is profiler overhead that went away
with the calls; the real saving without the profiler is smaller and still to be measured.

More timers (runs 88–89, identical to 86–87; `docs/oracle-runs/2026-12-11-profile-team.log`): of the 3.5 s in
`CvTeam::doTurn`, practically all is `CvTeamAI::AI_doWar` → `CvCity::getStepDistance`, 6,014 calls a turn, each a
fresh step-finder search (`AI_War.cpp`, the aggressive-AI target choice: every enemy city against every own city
on the same area, for every team, every turn). That is ~46% of the turn and 6,000 of the 8,000 searches that are
not unit paths.

Fix: `getStepDistance` keeps its results. A step distance depends only on impassability,
land/water and areas, so the cache is cleared when `g_iStepTerrainVersion` changes: `CvPlot` bumps it when a
setter changes a plot's impassability or water (checked on the way out of `setPlotType`/`setTerrainType`/
`setFeatureType`), on any area change, and on reset/read. Results are stored by direction; when a path was found and
both ends are passable the reverse is stored too (the search checks every plot but its start, and step costs are
uniform). Each stored value is the search's own answer, so the oracle must stay identical.

Result (runs 90–91, identical to each other and to runs 88–89): `getStepDistance` 3,496 ms → 0.5 ms a turn (6,015
calls, almost all answered from the cache); searches per turn 18,285 → 12,272. Turn time with the profiler 8.05 s →
4.56 s (−43%). Now: unit paths 1.27 s (10,123 searches), `AI_unitUpdate` 1.54 s, city AI 0.51 s,
`AI_doTurnPre` 0.46 s, autosave 0.44 s, `AI_doTurnPost` 0.25 s, `AI_getPlotDanger` 0.23 s, Python 0.25 s.

Unit-move timers (run 92, identical to 90–91; `docs/oracle-runs/2026-12-11-profile-moves.log`): nothing hides in
`updateMoves`. Its 3.37 s are the unit AI (1.55 s) plus the next players' turns, which start inside
`setAutoMoves(false)` → `setTurnActive` (1.8 s: `CvPlayer::doTurn` 1.48 s and `AI_doTurnUnitsPost` 0.2 s). Carrying
out moves is cheap: `continueMission` 77 ms, `groupMove` 18 ms, `setXY` 15 ms. DLL time per turn is about 4.3 s:
unit paths 1.27 s (10,123 searches), city AI 0.50 s, autosave 0.44 s, `AI_doTurnPre` 0.39 s exclusive,
`AI_doTurnPost` 0.25 s, `AI_getPlotDanger` 0.23 s, `AI_doTurnUnitsPost` 0.20 s, `CvUnit::doTurn` 0.12 s.

## Phase 5, fix 3: path costs (territory and danger) (2026-12-11)

`pathCost` (CvGameCoreUtils.cpp) ranks paths by moves (`PATH_MOVEMENT_WEIGHT` 1000 per move unit, 60 units a
move); smaller terms only choose between equally fast paths. At each turn end it adds
`PATH_DEFENSE_WEIGHT * (200 - defense%)` (flat 2000, forested hill 1250) but only `PATH_TERRITORY_WEIGHT` = 3 for
ending outside own borders, and nothing for danger. So among equally fast paths the most defensible stop always won,
wherever it was. Change: `PATH_TERRITORY_WEIGHT` 1000 (own borders beat a small defense gain outside; a large one
still wins), and for AI-controlled groups `PATH_DANGER_WEIGHT` 1500 when the turn-end plot has
`AI_getPlotDanger > 0` (cached per plot; computed once per `pathCost` call). Applies to human move orders too
(territory term only). Cannot make a path longer in moves.

Result (runs 82–83, 100 turns, identical to each other; compared with runs 80–81): time per turn 8.61 s → 8.47 s.
Turn 1079 totals: units 2291 → 2288, military power +1.4%, score 18085 → 18081. Per-player numbers move both ways
(e.g. player 4 power +8%, player 8 −11%), which is what one trajectory of a chaotic game gives: a single pair of
runs can't show whether the AI fights better. Measuring that needs a count of units lost in combat, ideally over
several seeds.

## Phase 5, fix 2: units stranded at sea (2026-12-11)

Measured with `Oracle\stranded.log` over 100 AIAutoPlay turns from `JN19 Shim` (run 76,
`docs/oracle-runs/2026-12-11-stranded-before.log`): about 90 land units stood on water every turn, 68 of them
for all 100 turns. None had orders (no mission queued).

- Player 11 (60): mostly water walkers (sea hags, mages, catapults, workers) plus fliers, in an `AIGROUP_RESERVE`
  whose mission area is the ocean they stand on. A unit that ends a turn at sea joins the reserve of the area it
  stands in (`AIGroup_Reserve_join(getArea())`). A water reserve has nothing to do: `update_Reserve_RetreatToCity`
  only runs when the area has the owner's cities, and the earlier patch in `update_Reserve_ReinforceCities` only
  helps when a city needs defenders. So those units stayed at sea for good.
- Animals (34): flying animals (griffons, pegasi, drakes) have no AI group and stay over water. Not fixed yet.
- No stuck unit had crossed into an area other than its mission area: the problem is joining an ocean reserve.

Fix: `update_Reserve_RetreatToCity` handles a water reserve. Units that reached land join the reserve of their land
area; units still at sea and not carried go to the nearest own city they can reach (`AI_retreatToCity`). The
unit list is copied first, because joining another group changes this one.

Result (run 77, 100 turns): land units at sea fell from ~90 to ~53 within 10 turns and stayed there; player 11's
from 60 to 22. Left over, all on the same tile for 100 turns: 11 workers (not water walkers, no AI group) on one
water tile; sea hags in city-defence/reserve groups of land areas; three sea hags in an ocean reserve for which
`AI_retreatToCity` finds nothing; the animals. The log now also records city, improvement, moves, activity,
group size and own ships on the tile, to tell "can't move" from "won't move".

With those fields (runs 78–79): all of them are awake or holding with full moves, single-unit groups, no own ship
on the tile. The 11 workers (and a fireball) stand in an `IMPROVEMENT_PIRATE_PORT` (acts as a city) on a water
tile; `AI_update_specialCases` treats any land unit on water that can't walk on water as cargo and skips its turn
forever. The sea hags (Lanun, `UNITAI_WARWIZARD`, water walking from a promotion, nothing in the XML stops them
from entering land) and the fire drake forms are awake with full moves and simply get no order.

Fixes (2026-12-11): (a) `AI_update_specialCases`/`AI_update_AIControl` no longer treat a land
unit in a port or other acts-as-city improvement on water as cargo (`plot()->isCity(true)`). (b) At the end of
every `CvAIGroup::update`, a land unit of the group that stands on water (not carried, not in a port), can walk on
water, has its full moves and no order gets `CvUnitAI::AI_leaveWater()`: the nearest own city it can reach, else
the nearest land plot it can reach within 8 plots. Units crossing water have an order and are left alone. Oracle
builds record each result in the stranded log (`leavewater` = result@turn: 1 city, 2 land, 0 nowhere).
(c) Oracle builds write `# time turn=N ms=M` lines to oracle.log: wall-clock time between turn ends.

Result (runs 80–81, 100 turns, identical to each other): land units at sea ~43 (from ~90 originally), of which
32 are animals. All sea hags and drake forms left the water: `AI_leaveWater` sent units to a city 94 times and to
land 56 times. Left over: the 11 workers in the pirate port at (15,23). `plot()->isCity(true)` is true there, so
they now get the normal worker AI, which finds nothing to do: a pirate port needs flatland, so this tile was land
and became water later, and a land unit without water walking can't leave it except on a ship. A map edge case,
not a general bug; left as is. Time per turn on this save: about 8.8 s (the first turn after loading ~24 s).

## Phase 5, fix 1: human attacks on an adjacent plot sidestepped (2026-12-11)

Reported by the maintainer: ordering a unit to attack the next tile (mouse or numpad) could move it onto a
neighbouring tile first, e.g. off a forested hill onto a road, and attack from there, leaving it alone and exposed.
Cause: `CvSelectionGroup::groupAttack` attacks an adjacent plot directly only with `MOVE_DIRECT_ATTACK` (which the
AI sets and the exe never does) or when the pathfinder's first step is the target itself. When a detour is as cheap,
the order falls through to `groupPathTo`, which takes the detour and attacks from the new plot. Fix: human groups
always attack an adjacent plot from where they stand, when a unit can attack into it from there. Otherwise nothing
changes. AIAutoPlay makes every player AI, so the oracle should stay identical to the baseline; the change is only
visible in manual play. The AI keeps its own behaviour (it chooses `MOVE_DIRECT_ATTACK` itself).

## Manual game, turn ~500: use-after-free in `CvPlayer::doGold` (2026-12-09)

A mod bug, not a boundary one. When a player has been on gold strike for more than 3 turns, `doGold` hands its
highest-revolt city to the barbarians. It walked the city plot's unit list while changing it:
`withdrawlToNearestValidPlot()` (a transport takes its cargo along) and `convert()` (kills the old unit) can
free the list node the loop had already saved as "next". The crash read a node at `BEB2FADA`. With the old
msvcr71 heap the freed node probably still held its old contents, so the loop happened to work. The MSVC 2022
CRT heap reuses memory differently. Fix: both loops copy the unit IDs first and skip units that are gone or no
longer on the plot, the way `acquireCity` already does. Same result whenever the old code didn't read freed memory.
Lesson: the new heap turns the mod's latent use-after-free bugs into crashes. Other "save next, then change the
list" loops may need the same treatment when they show up.

## Right-click move: the exe's pathfinder hands the core its group block (2026-12-07)

Found by the maintainer in a manual game: right-clicking to move a unit crashed in `CvUnit::movesLeft` on NULL,
called from `pathAdd`. The exe runs the interface pathfinder itself (the path preview) through FAStar with its own
selection group as the path data, so the core's path callbacks got the shim's 116-byte block
`{vtable, core group, 'SGRP'}` (3b.3b-5) and read it as a `CvSelectionGroup`. Present since 3b.3b-5; AutoPlay
never runs the interface pathfinder, so the oracle can't see it. Fix: `coreGroupOf()` (Dev Source/ShimHooks.cpp)
maps the block to its core group (magic plus a match against the groups the core made for the exe) in
`pathDestValid`, `pathCost`, `pathValid` and `pathAdd`, the only callbacks that cast their data to a group.

## Phase 4.3: the core builds with MSVC 2022 (2026-12-07)

`tools/build_msvc2022.sh` (MSVC 14.44, /MT /O2 /arch:SSE2 /fp:precise /Zc:wchar_t- /Zc:forScope- /permissive
/std:c++14, /we4172; `KEEP_GOING=1 CENSUS=1` for an error census). `CORE=msvc2022 tools/build_shim.sh` builds the
shim with this core. The resulting MoMCore.dll (5.6 MB; VC7.1: 7.3 MB) imports only python24, winmm, user32 and
kernel32: no C++ runtime DLL, nothing outside the mod folder.

**Census, first compile (Boost still in, all 130 files):** 15 files failed. The changes needed:
- `for`-loop scope (2003 rules; 135 errors in 10 files): `/Zc:forScope-` (deprecated in MSVC 2022, still works;
  hoisting the loop variables is the later alternative).
- `<hash_map>`: still there as `stdext::hash_map` with `_SILENCE_STDEXT_HASH_DEPRECATION_WARNINGS`.
- STL internals: `X::_Alloc::size_type` -> `X::size_type` (12), `iterator._Inc()` -> `++iterator` (CvMap).
- `CvBuildInfo::copyNonDefaults`: `if (isApplyImprovementCost == false)` compared the member function's address
  (never null), so the copy never happened. Kept as it behaved (`if (false)`, commented): an original bug, not
  ours to change silently.
- `<algorithm>`/`<typeinfo>` were included through Boost; included directly when Boost is off.
- **No Boost in the core** (`CORE_BOOST`, 1 with VC7.1, 0 above): the core no longer compiles the original
  binding files (`Cy*Interface*.cpp`, `CvDLLPython.cpp`; the shim has compiled its own copies since 3b.4), the 12
  tuple/list Cy functions (the shim's `manual.cpp` implements them), or `makePythonObject`'s Boost fallback (the
  shim registers every type). `DLLPublishToPython` remains as an empty export: the shim checks every export exists.
- After that, all files compiled and the core linked on the first try with every entry the shim needs.

**Checks added:**
- `ShimHooks.cpp`: compile-time size checks for every class the exe allocates or reads inline (CvPopupInfo 160,
  PopupReturn 128, CvGameText 404, CvInfoBase 320, CvReplayInfo 336, CvInitCore 420, CvArtFileMgr 260, ...): equal
  under VC7.1 and MSVC 2022.
- `tools/check_shim_abi.py` for a modern core: by-value CvString/CvWString parameters are 4 bytes smaller in the
  core's own export (24 vs 28; `CvEventReporter::chat`; the shim pops what the exe pushed), and `__cdecl` exports
  are checked from the mangled name (MSVC 2022's exception funclets confuse the first-`ret` scan). 1,111 checked,
  0 mismatches.

**First runs in the game: four crashes, each a place where the exe or the shim's Python reaches core data
without going through an export, interface or stream wrapper** (crash reports in `shim_audit.log`,
symbolized with `MoMCore.map`):
1. *Load, CvInitCore::read*: the exe calls `read`/`write` on core objects (and the network messages'
   `PutInBuffer`/`SetFromBuffer`) directly through their vtables, with its own `FDataStreamBase`. The core then
   handed it MSVC 2022 strings (`ReadString(std::string&)`). Fix: every core function with a stream parameter
   wraps it on entry (`coreStream()`, idempotent; 249 functions in 35 files).
2. *Load, building the view, `getWaterPlaneInfo`*: the exe copies an info's texture string by reference. The
   released SDK header has no inline accessor for it, so **the exe was compiled with Firaxis' internal headers,
   which inline more than the SDK shows**; `abi/inline_access.json` understates what the exe reads. Fix: every
   string field of the info classes (139) uses ExeString/ExeWString.
3. *Load, `RebuildTileArt`*: the exe walks `CvArtInfoFeature`'s nested varieties/pieces/models (vectors of
   records holding vectors; nested classes the inline-access tool didn't see) at the VC7.1 stride. Fix: those
   four vectors, the terrain blend-slot lists and the vectors of the engine-facing infos (throne room, world
   picker, entity events, advisor) are replicas. Game-rule and XML-loading vectors stay std::vector (the exe
   reaches game rules through exports).
4. *First AI turn, `CvPlayer::doEvents`*: the Python table passes strings as `const char*`/`const wchar*`
   (3b.4), but Boost.Python in the shim copies structs it is handed: `EventTriggeredData` (2 CvWStrings) and
   `CombatDetails` (`sUnitName`, every combat). Fix: replicas; size checks 108 and 192 (measured with VC7.1).
   Nothing else the core sends to Python carries library types.

**Result: oracle runs 57–58 (`msvc2022`) identical to each other and to the baseline (32↔57/58, 33↔57/58) over
all 11 turns, sync checksums included; audit clean; the maintainer's UI check (text, city screen, diplomacy,
save/load) found nothing.** The core built by MSVC 2022 plays exactly like the original 2003 build.

**Determinism review for a different standard library:** the sorts are stable (`std::list::sort`) or sort keys
whose ties are indistinguishable (unique strings, plain enums); the hotkey sort only orders UI. Every `hash_map`
iteration is order-independent: it writes save files (same content, possibly different order of entries), fixes up
each entry, or collects keys that are then sorted. Event expiry was ordered in 4.1. Map *generation* uses
`std::set<CvPlot*>` (ordered by address): a new map from the same seed may differ between compilers (still the
same for every player of one build). The math library was settled in 4.1 (DetMath).

## Phase 4.2 part 3: memory that crosses between heaps (2026-12-07) — Phase 4.2 complete

Survey (Dev Source, `grep` for CRT allocators, `delete` of exe results, gDLL create/destroy):
- The core's global `operator new/delete` (`CvGameCoreDLL.cpp`) already hand every C++ allocation to the exe's
  memory manager (`gDLL->newMem/delMem/...Array`), now through the 1c adapters. So objects the exe deletes
  (through a core vtable), exe buffers the core deletes (`FDataStreamBase::ReadString()` in CvPlot), and all
  core containers live on one allocator, whatever compiler builds the core. Nothing to do there.
- Shim-side objects (ShimValues, CvStat copies, mirrors) use msvcr71 like the exe; the exe frees them through the
  shim's own vtables. Nothing to do.
- **At risk under a /MT core**, all about the core's own C runtime, which was msvcr71 in the original /MD build:
  1. `operator new/delete` before gDLL is set fell back to `malloc/free`, now `exeCrtMalloc/exeCrtFree`
     (msvcr71's, via GetModuleHandle; `Dev Source/ExeLayout.cpp`).
  2. `CvPlot::setScriptData` used `_strdup`, freed later with `SAFE_DELETE_ARRAY` (through the exe). Now `exeCrtStrdup`.
  3. The VC7.1-layout replicas allocated straight from msvcr71's `operator new`; the original core's std
     containers used the core's `operator new` (the exe's memory manager). They now do the same
     (`exeHeapAlloc` -> `::operator new`; `exeHeapSetFns` redirects it in the stand-alone check).
  No other CRT-allocating calls (strdup/wcsdup/calloc/...) cross. The MSVC 2022 half of `tools/exelayout_check.sh`
  caught a missing `#include <vector>` in ExeLayout.h (VC7.1 had it transitively).

Result: EXE_LAYOUT=1 core, oracle runs 52–53 identical to each other and to the baseline (32↔52, 33↔53); audit
clean. **Phase 4.2 (compiler-neutral boundary) is complete**: parts 1a–1c (exports, interfaces, streams), part 2
(exe-visible layouts, groups 1–3), part 3 (heaps). Remaining RAW exports are the compiler-neutral ones (survey above).

## Phase 4.2 part 2: exe-visible fields keep the VC7.1 layout (option A, approved 2026-12-07)

Decided with the maintainer: instead of mirroring classes in the shim, the fields the exe can allocate, read
or change use types with VC7.1's layout, whatever compiler builds the core (`Dev Source/ExeLayout.h`):
`ExeString`/`ExeWString` (28 bytes: allocator+padding, 16-byte small buffer / pointer, size, capacity) and
`EXE_VECTOR(T)` (16 bytes: allocator+padding, first, last, end). Their memory comes from msvcr71's
`operator new/delete` (`ExeLayout.cpp`, found with GetModuleHandle: the exe has it loaded already), so the
exe can free or grow what it finds there. With VC7.1 and `EXE_LAYOUT=0` they *are* CvString/CvWString/
std::vector; `EXE_LAYOUT=1` (forced above VC7.1, selectable with `tools/build_vc71.sh`) uses the replicas.
Getters of such fields return copies in replica mode (`EXE_STR_RET`); streams go through
`exeReadString/exeWriteString`. Elements are moved bytewise (true for VC7.1 strings and the records used).

`tools/exelayout_check.sh` checks the replicas both ways against real VC7.1 code, across the small-string
boundaries: VC7.1-built replicas vs VC7.1 std, and **MSVC 2022 (/MT) replicas vs a VC7.1 /MD DLL** (strings,
vector<int>, vector of strings; objects built, grown, assigned and destroyed by the other side). All pass.

**Group 1** (PopupReturn, CvPopupInfo + CvPopupButtonPython, CvDiploParameters, CvBattleDefinition's
rounds): a VC7.1 core with `EXE_LAYOUT=1` (tag `exel`) gave oracle runs 43–44 identical to each other and to
the baseline (32↔43, 33↔44); audit clean; the maintainer's UI check (popups, diplomacy, combat, save/load)
showed nothing wrong. `tools/build_vc71.sh` gained `KEEP_GOING=1` (all compile errors in one pass).

**Group 2** (CvInfoBase: 12 strings and 2 vectors, the base of every info; CvGameText; CvUnitFormationInfo;
CvEffectInfo/CvAttachableInfo paths): the getters already returned `const char*`/`const wchar*`, so callers were
untouched. The XML loader and streams fill std strings, so those call sites go through `exeOut(x)`: a temporary
CvString/CvWString copied back into the replica at the end of the statement (the identity in default builds).
`CvUnitFormationInfo::getEventTypes` returns the replica vector; ShimSer.h has codecs for the replicas and the
generated core entries send returned containers by template (`shimSerSendPtr`). No C4172 (reference to a
temporary) in the replica build. Oracle runs 47–48 identical to each other and to the baseline (32↔47, 33↔48);
audit clean; the maintainer's UI check (help text, Civilopedia, names, formations, save/load) fine.

**Group 3** (CvInitCore: names/passwords/map script, temporaries, 10 per-player string arrays, save-game vector;
CvReplayInfo: names, dates, options, messages, score histories (a vector of records holding vectors);
CvArtFileMgr: the 13 art-info pointer vectors. Its maps are held by pointer, so their size doesn't matter):
new adapters `exeReadStrings/exeWriteStrings` (string arrays in streams), `exeOutVec(v).ref()` (the XML
loader's `LoadGlobalClassInfo` fills a std::vector), `exeStrVec` (an API taking `std::vector<CvString>`), and
`ExeVector::erase(first, last)`. The replica build found one real bug: `CvGame::getName()` returned a reference
to `getGameName()`'s now temporary result (C4172). Fixed, and replica builds now compile with `/we4172`.
Oracle runs 49–50 identical to each other and to the baseline (32↔49, 33↔50); audit clean; UI check fine
(run 51 is the check loading another save: different RNG state, as expected).

**Line endings:** Dev Source files are CRLF. Python text-mode edits in group 1 had rewritten nine of them as LF
(whole-file diffs). Restored against the root commit; Dev Source edits now keep CRLF (read/write bytes).

## Phase 4.2 part 2 survey: core classes the exe allocates or reads inline (2026-12-07)

Data: `abi/layouts_mod.json`, `abi/inline_access.json`, `shim/generated/REPORT.md`. Under MSVC 2022 (x86),
`std::vector` is 12 bytes (VC7.1: 16) and `std::basic_string` 24 (VC7.1: 28), so any class with such a member
changes size and offsets in a modern core.

**Compiler-neutral, nothing to do** (no library members; vtable pointer at 0 either way): `CvRandom` (8 B),
`CvFractal` (44), `CvXMLLoadUtility` (16, inline `GetXML`/`RegisterProgressCB` read plain fields),
`CvMissionDefinition`/`CvAirMissionDefinition` (20/28). Their RAW ctors/dtors may stay RAW. The 4 RAW exports
taking `TradeData`/`IDInfo` by value are plain structs passed the same way by both compilers.

**The exe allocates them itself** (RAW ctor on an exe-sized block; vanilla size = mod size today):
| Class | Size | Library members |
|---|---|---|
| CvPopupInfo | 160 | CvWString, 3 CvString, vector<CvPopupButtonPython{CvWString, CvString}> (+ copy assign) |
| CvDiploParameters | 100 | CvWString, vector<FVariable> (FVariable owns char*/wchar* strings); CLinkList x2 |
| CvBattleDefinition | 80 | vector<CvBattleRound> (copy ctor: the exe keeps copies) |
| CvGameText | 404 | CvInfoBase + 3 CvWString (inline getGender/getPlural possible) |
| CvUnitFormationInfo | 412 | CvInfoBase + CvString + 4 vectors |
| CvReplayInfo | 336 | 6 CvWString, CvString, 4 vectors (incl. vector<PlayerInfo{vector}>) |
| PopupReturn | 128 | 7 vector<int> + vector<CvWString>; the exe fills it with 24 inline setters (+ copy assign) |

`CvInfoBase` (320 B: 2 CvString, 8 CvWString, 2 vectors) is the base of every info class, so all infos change size.

**Core-owned, but the exe may read them inline** ("POSSIBLE": vanilla headers define the accessors inline):
`CvInitCore` (50 inline accessors; game name/passwords/map script CvWStrings, CvString arrays, a vector;
mod size 420 vs vanilla 404 already, but the exe never allocates it), `CvArtFileMgr` (13 vectors of art info
pointers, 25 inline accessors), `CvEffectInfo`/`CvAttachableInfo` (inline `getPath()` -> CvString),
`CvDiploParameters::getDiploCommentArgs()`.

## Phase 4.2 part 1c: the core calls the exe's interfaces through C entry points (2026-12-07)

Before: the shim handed the core VC7.1 wrapper objects (`ShimW_*`), and the core called their virtuals
directly, which passed strings, containers and records in the core compiler's layout. Now (`tools/gen_ifaces.py`):

- **Core side** (`shim/generated/core_ifaces.cpp`, compiled into MoMCore.dll): `CoreW_<Iface>` adapters,
  one per interface (re-pointed singletons; a pool of 8 for streams), which the core sees as gDLL & co.
  Each virtual calls a C function of the shim, `shimif_<k>`, through the table in `ShimHooks::ppIfaceFns`.
  `coreIfaceAttach` checks count (724) and fingerprint at attach (SHIM_CORE_ABI_VERSION 8).
- **Shim side** (`shim/generated/ifaces.cpp`): `shimif_<k>(exeObject, ...)` calls the exe's virtual with VC7.1
  types and translates game-object pointers (105 sites, as before). Stream call counting moved here.
- **Interface pointers** are wrapped and unwrapped only on the core side: returned by getters, passed into
  exports (`setDLLIFace`, `read`/`write(FDataStreamBase*/&)`, 36 sites in core_api.cpp), the map
  stand-in's read/write (`shimMapSerialize`), and `Iface*&` out-parameters (`destroyDataStream`).
- **Crossing rules**: the same as the exports. Strings go as (chars, length) plus sinks; containers and
  `CvTalkingHeadMessage&` (`showMessage`) as images. `Read/WriteString(int, std::string[])` send an image of
  the array. POD records (NiPoint3, NiColorA, POINT) go by pointer, references as pointers, and function
  pointers (FAStar callbacks) unchanged. Any type without a rule stops the generator.
- **Variadic `getText(CvWString, ...)`**: the adapter copies the first 24 argument dwords and the shim calls the
  exe's `getText(tag, d0..d23)`. The exe reads only as many as the text's placeholders need, and the rest lies
  in the caller's frame. **For 4.3:** a class object passed through `...` (MSVC 2022 C4840) would be copied
  bitwise, so check that the core passes only scalars and `const wchar*` there.
- **Left for the cross-heap step:** `FDataStreamBase::ReadString()` returns a buffer allocated by the exe,
  which the core frees, plus similar `Iface*&` destroy calls.

Result: the maintainer saw no UI problems (messages, popups, city screen, globe, save/load). Oracle runs
41–42 identical to each other and to the baseline (32↔41, 33↔42) over all 11 turns; audit clean. Stream counts
match per load/save; the first session differs only by the UI check's extra loads and save. Logs:
`docs/oracle-runs/2026-12-07-shim-42-1c-ifaces*.log`.

## Phase 4.2 part 1b: containers and value records cross as images (2026-12-07)

No export passes a `std::vector`/`std::list`/`std::map` or a value record between shim and core any more.
Shared codecs in `shim/ShimSer.h` are compiled into both DLLs. Each side writes its own objects into a byte
image and builds its own objects from one, so neither side touches the other's containers, strings or heap.

- **Parameters** (44, found by the generator, `ser_kind`): the image of the exe's container goes in and the
  core decodes it into its own container of the declared type. For a non-const reference, the result comes
  back through a sink and the shim rebuilds the exe's container. The input is sent too, because several
  callees append or `resize()` instead of clearing first (getFontSymbols, the WB/AS data, bar colours).
  Exception: `getPlotUnits` and `getGlobeLayerColors`' indicators, whose elements are game-object pointers.
  The core clears those first, so the exe's stale pointers are never sent.
- **Returns by reference/pointer** (8: getGameMessages, getPopups, getDiplomacy, getBlendList, getEventTypes,
  getInterfaceModeInfo, getPath, getWallOverridePoints): a shim-owned mirror per (object, index argument).
  It is rebuilt only when the image changed, so references and element addresses the exe holds stay valid.
  Writes by the exe into a mirror stay in the mirror. No such write is known, except the message setters below.
- **Value classes the exe builds and destroys itself are shim-native** (`shim/ShimValues.cpp`):
  CvTalkingHeadMessage (ctor, dtor, 13 getters, 4 setters; its own .cpp is compiled into the shim minus
  `getExpireTurn`), and the ctors/dtors of CvGlobeLayerData, CvPlotIndicatorData, CvFlyoutMenuData and
  CvWBData. In the shim's compile they are renamed `ShimN_*` (like the Python stand-ins), so the export
  stubs keep their names. Exports that take one by const reference (`CvPlayer::addMessage`,
  `CvGame::applyFlyoutMenu`) send an image.
- **Message mirror write-back:** each message in the image carries its source address. The exe's
  `setShown`/`setLength`/`setTarget`/`setFromPlayer` on a mirror element are passed on to the core message,
  because the core saves `m_bShown`.
- `CvStatBase*` vectors: the core's objects are encoded by dynamic type, then deleted by the core. The shim
  creates its own `CvStatInt`/`Float`/`String` objects, which the exe owns and deletes as before.
- `CvPlotIndicatorData::m_pUnit` is translated to the unit's stand-in while decoding on the shim side.
- MANUAL exports are now always RAW, so their core function is the core's own export.
  `shimCoreFnByName` finds it.

**Bug found by the maintainer before the oracle runs:** colour tags such as `[COLOR_POSITIVE_TEXT]` showed up
as text. `CvDllTranslator::initializeTags` fills a `std::map<std::wstring, CvWString>`. Its key type had no
codec, so it fell through to the bitwise default, which copies the string object and its pointer into the
core heap. The fix is a generic `std::basic_string` codec. In addition, `ser_leaf_check` in `tools/gen_shim.py`
stops the build for any type in a serialized container without a codec. On its first run it found
`CvWidgetDataStruct` (getTradeScreenIcons), which is scalars only and so is allowed bitwise. Lesson: the oracle
can't see UI-only paths. A quick look at the interface after each boundary change is worth it.

Result: maintainer confirmed the text and icons look right. Oracle runs 37–38 identical to each other and to the
baseline (32↔37, 33↔38) over all 11 turns; audit clean. Logs: `docs/oracle-runs/2026-12-07-shim-42-1b-containers*.log`.

## Phase 4.2 part 1a: strings cross as characters (2026-12-07)

No export entry passes a `std::string`/`std::wstring` object (CvString, CvWString, CvWStringBuffer) between
shim and core any more. Generated by `tools/gen_shim.py` (`string_kind`), helpers in `shim/ShimStr.cpp`,
contract type `ShimStrSink` in `shim/ShimCoreAbi.h`.

- **Parameters** cross as `(const void* chars, int length)`; length -1 means a NULL pointer. The core
  rebuilds its own string of the declared type and calls the real function.
- **In/out parameters** (`CvWString&`, `CvWStringBuffer&`, pointers) also get a `ShimStrSink {fn, ctx}`.
  After the call the core hands the result's characters to the sink, and the shim assigns them into the
  exe's object. Each side only allocates or frees strings its own compiler made.
- **Returns by const reference** land in a shim-owned ring of 16 strings per call site. A reference the exe
  holds stays valid for 15 further calls to that same export. Nothing in the exe is known to hold one longer,
  and the oracle didn't show any problem, but it's a limit to remember.
- **Returns by value** (11 exports, including `CvUnit::getName` and `CvCity::getName`): the forwarder takes
  the hidden return slot, placement-constructs an empty VC7.1 string there and passes a sink.
- **By-value parameter** (`CvEventReporter::chat(CvWString)`): the forwarder takes a VC7.1 `std::wstring`
  by value and destroys it itself, as the exe's thiscall expects.
- Counts: 50 exports with string parameters (28 of them in/out), 30 returning by reference, 11 by value.
- **Signature fingerprint:** a hash of every core entry's crossing signature is compiled into both sides
  (`shimApiSig()` / exported `momcore_apiSig`). The shim refuses to attach to a core from another build
  ("export signature mismatch"). This matters once core and shim come from different compilers.

Result: oracle runs 34–35 identical to each other and to the baseline (32↔34, 33↔35) over all 11 turns;
audit clean (0 unknown pointers). Logs: `docs/oracle-runs/2026-12-07-shim-42-1a-strings*.log`.

## Phase 4.0–4.1: toolchain and re-baselining (2026-12-07)

- **MSVC 2022 runs here** (14.44, under wine, installed with msvc-wine; `docs/TOOLCHAIN.md`). A `/MT` DLL
  built with it needs only `KERNEL32.dll`, so a release ships no extra runtime.
- **Re-baselining changes** (in every build of the core, VC7.1 included):
  - `/arch:SSE2` (`tools/build_vc71.sh`, `ARCH=` restores x87).
  - `Dev Source/DetMath.cpp` (generated from fdlibm by `tools/gen_detmath.py`): `dm_pow`, `dm_atan2` (fdlibm)
    and `dm_sqrt` (the SSE2 instruction). The 22 game-rule call sites use them (combat odds, city size,
    plunder, culture transfer, AI). Not changed: `NiPoint3::length` in the Gamebryo header the exe shares.
  - `CvPlayer`'s event expiry runs in ascending event order instead of hash-map order.
  - Checked: the two sorts flagged in the recon have no ties that matter (`AI_War` sorts unique
    (value, team) pairs; `CvCity` sorts buildings to draw).
- **Cross-compiler check** (`tools/detmath_check.sh`): DetMath compiled by VC7.1 and by MSVC 2022, both
  `/arch:SSE2`, gives bit-identical results over 200,000 inputs × 6 functions (same hash).
- **Oracle result:** the re-baselined build matched itself and also the old x87 baseline over all ten
  turns of `JN19 Shim`. The float differences exist but didn't change any logged game state in this
  window. Runs 32–33 are the new baseline (`docs/oracle-runs/2026-12-07-rebaseline-sse2.log`).
- Side note: under x87 the result of float math in this process also depends on the FPU precision mode,
  which Direct3D typically lowers to 24 bits. SSE2 isn't affected by it.

## Phase 4 recon: what stands between the core and a modern compiler (2026-12-07)

**1. C++ types still crossing the boundary** (`tools/abi_crossings.py`, `docs/ABI_CROSSINGS.md`):

| Layer | Total | With C++ library types | wide strings | strings | vectors | other STL | CLinkList |
|---|---|---|---|---|---|---|---|
| Exports (core C entries) | 1,161 | 133 | 60 | 23 | 33 | 5 | 25 |
| Exe service interfaces | 655 | 43 | 21 | 8 | 8 | 1 | 9 |
| Save streams | 68 | 8 | 4 | 4 | 0 | 0 | 0 |

Plus 34 RAW exports that still jump straight into the core: constructors, destructors and copies of
plain types (`Cv*Definition`, `CvPlotIndicatorData`, `CvPopupInfo`, …) and `CvMainMenuInfo` strings.
The Python tables (Phase 3b.4) are already C-level, apart from plain structs passed by layout
(`EventTriggeredData` has `CvWString` members).

**2. Core objects whose STL members the exe may read directly** (inline getters in the vanilla headers;
"possible" because the exe's code is encrypted): `PopupReturn` (8 vectors; filled by the exe, read by the
core), `CvArtFileMgr` (13 vectors of art info), `CvInitCore` (game name, passwords), `CvGameText`
(gender, plural), `CvEffectInfo`/`CvAttachableInfo` (paths), `CvDiploParameters` (comment arguments).
These members must keep the VC7.1 layout in a modern core (layout-compatible types for those fields), or
the objects must be mirrored by the shim.

**3. Memory that crosses:** strings the exe allocates and the core frees (`FDataStreamBase::ReadString`,
`putSeqInArray` arrays, freed with `delete[]`), and the reverse. With its own C runtime the core must free
exe memory through the exe's allocator (a shim service).

**4. Core code tied to VC7.1:** little. Boost is used only for Python (drops out). `FAssert` uses
`_asm int 3` (→ `__debugbreak()`). `stdext::hash_map` (6 types) still exists in MSVC 2022 but is
deprecated. Non-conforming for-loop scope is common (1,844 loops), handled by `/Zc:forScope-`.

**5. Determinism: a modern build will not match today's baseline bit for bit.**
- Floats drive game state: combat odds (`getCombatOdds`: sums of `pow` terms, used by the AI to choose
  attacks), city size modifiers (`pow(population, 2.8)`), plunder (`pow(x, 1.7)`), culture transfer
  (`sqrt`), the AI's gold-trade rounding (`ceil`). VC7.1 computes with x87 (80-bit intermediates) and
  msvcr71's `pow`/`exp`; MSVC 2022 uses SSE2 and the UCRT's math library. Results can differ in the last
  bit, and a truncation to int or a comparison can flip.
- Hash map iteration order differs between STL implementations. Order matters in
  `CvPlayer`'s event expiry loop (line 23009: `expireEvent` has side effects); elsewhere it only affects
  the order of entries written to saves and logs.
- `std::sort` isn't stable: `AI_War.cpp:1347` and `CvCity.cpp:15086` need a tie check.
- Proposed answer: **re-baseline**. Build the VC7.1 core with the same rules the modern core will use
  (`/arch:SSE2`, which VC7.1 supports; one bundled math implementation for `pow`/`exp`/`log`/`atan2`
  in both; a defined order where iteration order matters), take a new oracle baseline from that, and
  require the modern build to match it exactly. Small behavior change against the shipped DLL (rounding
  in a few formulas, the order events expire); old saves still load.

**6. Toolchain:** from this workspace, Microsoft's Visual Studio channel and package payloads are
reachable, and so is `msvc-wine` (runs the real MSVC 2022 compiler under wine, like VC7.1 now). Clang
is installed, but clang-cl needs the same Microsoft headers and libraries. Either route means accepting
Microsoft's license for the Build Tools: the maintainer's decision.

## Phase 3b.4 step C: the switch (2026-12-07)

- The `DLLPublishToPython` export now runs the core's original `CvDLLPython.cpp` compiled in the shim, so
  every Python class is the shim's; the core's `makePythonObject` goes through the shim; the shim checks
  both core tables (count + signature) at load.
- **The exe imports 51 of the functions the bindings use** (info getters such as
  `CvMainMenuInfo::getSoundtrack`, `CvRandom::get`/`init`, `CyPlot::getPoint`, `CvGameText`'s constructor).
  The shim already exports those names, so the first link had two definitions of each. Stand-ins of core
  classes now get their own C++ names in the shim (`#define CvRandom ShimPy_CvRandom` in its
  `CvGameCoreDLL.h`; Python names come from the binding strings and don't change). The one wrapper method
  among them, `CyPlot::getPoint`, is provided by the export itself (a stand-in is a valid core `CyPlot`).
- Result: both runs identical to the baseline, clean exit, no warnings; Python ran through the shim every
  turn (MoM's spells, events and AI callbacks). Run 1 had 2–3× the crossings of run 2 (more Python/UI
  activity in that session), still identical game state.
- **Phase 3b is complete:** the exe sees only stand-ins for the objects it reads directly, its own
  selection group lives in the shim, save streams are wrapped, and Python talks only to the shim. What the
  core still shares with the exe at the C++ level is listed for Phase 4: STL/`CvString` types in the
  `momcore_` entry signatures (DESIGN §3 risk 4), plain structs crossing by layout (`EventTriggeredData`
  has `CvWString` members), the `FDataStreamBase` string methods, and memory allocated on one side and
  freed on the other.

## Phase 3b.4 step B: hand-written parts, the Python-object service, exact types (2026-12-06)

- **The exe builds `CyPlot`, `CyCity` and `CyUnit` objects itself** (it imports their constructors) and gives
  them to Python through its own compiled Boost.Python. Boost finds the Python class by name, which after
  the switch is the shim's. So these three stand-ins now have the exe's vanilla layout: exactly one pointer
  to the core plot/city/unit, no vtable (MoM's `Cy*` classes are the same: one pointer, no virtuals). That
  layout is also a valid core `Cy*` object, so the shim passes stand-in addresses straight to the core as
  `this` and as parameters, which also keeps `None` and "a wrapper around NULL" (`isNone()`) apart.
  Returned objects come back unwrapped (pointer + "was there an object" flag). The other 16 `Cy*` classes
  keep the owning design.
- **The 12 tuple/list functions are hand-written** (`shim/pybind/manual.cpp`, `core_manual.cpp`,
  `ShimPyManual.h`): the shim does the Boost.Python part exactly as the original bodies did, the core the
  game part with plain types and the Python C API (lists as `PyObject*` into the exe's `putSeqInArray`).
  Second core table: `momcore_pyManualTable`. Still stubbed: `CvDiplomacyTextInfo::getResponse`, which
  returns a type Python never registered, so it raises in the original too.
- **Python-object service:** `CvDLLPythonIFaceBase::makePythonObject` (the core's 126 event-argument
  sites) now asks the shim first, by `typeid(T).name()`, through a new hook (`pfnMakePyObject`, contract
  version 7). The shim covers every class it registers: owning `Cy*`, the three wrappers and the 17 plain
  structs (the core passes `CombatDetails` and `EventTriggeredData` too). The hook stays NULL until step C,
  so the core still takes its original path.
- **Exact runtime types:** 19 `CyGlobalContext` getters return `CvInfoBase*`. Boost.Python exposes such an
  object as its exact dynamic type if that is registered. The core now reports the exact type (`typeid`
  against each registered subclass) and the shim returns the matching stand-in.
- Checks: shim side compiles and links (`tools/build_pybind.sh`); core builds with `core_py.cpp` and
  `core_manual.cpp` (`tools/build_shim.sh`).

## Phase 3b.4 step A: Python stand-ins generated and compiled (2026-12-06)

Approach (tools/gen_pybind.py): the shim compiles the core's **original** binding files
(`Cy*Interface*.cpp`, `CvDLLPython.cpp`) unchanged, against generated replacement headers in which every
class they name is a stand-in. So Python will see exactly the same names, argument counts, policies and
docstrings, by construction.
- 125 stand-in classes: 19 owning `Cy*` (each owns a real core `Cy*` object on the core heap; new, copy and
  delete go through the core) and 106 non-owning handles on core objects (`CvUnitInfo`, `CvRandom`, …),
  cached per object for stable references, with C++ bases mirroring the real ones (one core pointer per
  base; up-casts done by the core). Plain structs (`IDInfo`, `OrderData`, `TradeData`, `NiPoint3`,
  `POINT`, `CombatDetails`, …: 17) keep their real definitions.
- 4,259 bound functions: **4,246 forwarded** through a 4,405-entry core table (`momcore_pyTable`, count and
  signature hash checked at load), **13 stubbed** for step B: the 12 Python tuple/list functions
  (`CyPlayer::firstUnit`/`nextUnit`/…, `CyCity::get/setWallOverridePoints`, `CyMapGenerator::setPlotTypes`,
  `CyMessageControl::sendUpdateCivics`, `CyPlayer::getCivicUpkeep`/`getCivicAnarchyLength`) and
  `CvDiplomacyTextInfo::getResponse` (returns a nested class Python never registered).
- Checks: all 33 shim-side files compile with VC7.1 + Boost.Python 1.32, and they link with no unresolved
  stand-in method (`tools/build_pybind.sh`). `core_py.cpp` compiles and links into `MoMCore.dll`
  (`tools/build_shim.sh`, unused until the switch).
- Found on the way: **`CyCombatAura.h` reuses `CyWinamp.h`'s include guard** (`CYWINAMP_H`, a copy-paste
  slip in the mod). Harmless so far because no file included both; the generator works around it.
- To revisit:
  - Plain structs crossing by value or pointer (`TradeData`, `OrderData`, `EventTriggeredData`, …) rely on
    both sides sharing one layout. True now; when the core changes compiler, the ones with `CvWString`
    members (`EventTriggeredData`) need conversion.
  - The non-owning stand-ins are created as the *declared* type. The original exposes a core object
    returned as a base (`CvInfoBase&`) as its most-derived registered type (Boost uses the dynamic
    type). Step B checks which getters return a base type.
  - `PBGameSetupData()` (constructor in the core's `CvStructs.cpp`) is copied into `shim/pybind/manual.cpp`.

## Phase 3b.4 recon: the Python surface (2026-12-06)

`tools/py_surface.py` parses every `Dev Source/Cy*Interface*.cpp` with libclang and classifies each
Boost.Python `.def`. Full table: `docs/PY_SURFACE.md`; data: `abi/py_surface.json`.

- **4,292 `.def`s** in 31 files, plus 1,632 enum values.
  - 2,646 are members of `Cy*` wrappers (`CyUnit`, `CyPlayer`, …).
  - **1,591 are members of core classes exposed to Python directly**, mostly the XML info classes:
    `CvUnitInfo` (170), `CvBuildingInfo` (158), `CvLeaderHeadInfo` (110), `CvPromotionInfo` (78), … 55
    classes in all. Python holds pointers straight into core objects here, with no `Cy*` wrapper.
  - 51 free functions; 4 struct registrations (`CyStructsInterface1.cpp`).
- **Types are overwhelmingly simple.** Returns: 3,318 scalar, 527 void, 132 core-object pointers
  (mostly info objects), 117 strings by value, 106 C strings, 70 `Cy*` pointers. Parameters: 2,225 scalar,
  200 `Cy*` pointers, 57 strings.
- Return-value policies: none 4,081; `reference_existing_object` 150; `manage_new_object` 61.
- **4,255 of 4,292 are mechanical**: `this`, every parameter and the return are scalars, strings, `Cy*`
  pointers/values or core-object pointers. **37 need hand-written code**: Python tuples/lists (12),
  structs by value (`IDInfo`, `TradeData`, `OrderData`, `NiPoint3`, `POINT`: 8), pointers to core
  structs exposed as Python objects (`OrderData*`, `TradeData*`, `EventTriggeredData*`,
  `MissionData*`, `GameTurnInfo&`, `NiColorA&`: 9), out-parameters (`int*`, `BuildTypes*`,
  `CustomMapOptionTypes*`: 4) and the 4 struct registrations.
- **The core also builds Python objects itself, outside the bindings.** `makePythonObject` is an inline
  template in the exe's `CvDLLPythonIFaceBase.h` that runs `boost::python::object(pCy)` inside the core.
  It's used at **126 sites** (event and callback arguments: `CvUnit` 32, `CvPlayer` 11, `CvUnitAI` 8, …),
  plus `putSeqInArray` (5) and `CyArgsList.cpp` (Python C API lists/tuples). These need a shim service
  ("make the Python object for this core object") too.
- **Classes can't move one at a time.** Boost.Python 1.32 finds converters by type name. A shim-side
  `CyCity` and a core-side `CyCity` would share one registry entry, and the `Cy*` classes return each
  other everywhere (`CyPlayer` → `CyCity`, `CyUnit`, `CyPlot`, …). So the move is one switch, made safe
  by generating it and checking it statically first. AutoPlay runs MoM's Python every turn (spells,
  events, AI callbacks), so the oracle covers it well.

## Save/load and network streams (2026-12-06)

- The exe's `FDataStreamBase` objects now reach the core only as shim wrappers (generated like the service
  interfaces, 68 virtuals, a pool of 8 keyed by address): on all 35 exports that take one and in the map
  stand-in's read/write slots. 5 of the 35 take the stream by reference (`CvDiploParameters`,
  `CvPopupInfo`, `CvReplayInfo` read/write); the generator first only looked at pointers.
- Both runs passed: oracle identical, and the per-method stream call counts were identical between the
  runs: 26 of the 68 methods used, 5.77 M write calls (10 autosaves) and 577 k read calls (one load).
- Things to handle when the core changes compiler: `ReadString()`/`ReadWideString()` return memory the
  exe allocated and the core frees; several methods take `std::string`/`std::wstring` by reference
  (msvcp71 layout).
- Hand-selected unit group at the end of both runs (the maintainer): exe-group crossings roughly doubled
  (~11 k core→exe vs ~5 k), no warnings.

## Phase 3b.3b-5: the exe's selection group (2026-12-06)

- The exe constructs exactly one `CvSelectionGroupAI` of its own per run (at startup) and destroys it at
  exit, through the exported constructor/destructor. The shim now writes a 12-byte header into the
  exe's 116-byte block and keeps the real group (MoM's 120 bytes) on the core heap. **The overflow
  from DESIGN §11 is gone.**
- Both runs passed: oracle identical, ~230–250 k exe→core group crossings per run (most on the exe's
  group), and **no unexpected pointer anywhere**. The `UNKNOWN Group … CvSelectionGroup::uninit`
  seen in every earlier run is gone: it was this group.
- AutoPlay barely exercises selection. A manual session (selecting and moving units) is still needed.

## Phase 3b.3b-4: map stand-in (2026-12-06)

- 16-byte stand-in: grid width/height @4/8 (synced after `CvMap::reset` computes them and after `read`),
  vtable slot 0 trap, slots 1–2 (`read`, `write`) jump to the core map's own slots, counted.
- Both runs passed first time: oracle identical, ~10.7 M map crossings per run, no warnings.
- **The exe saves and loads the map through its vtable:** `read` once per run (loading `JN19 Shim`),
  `write` 10 times (the per-turn autosave). Both took the exe's own `FDataStreamBase` and worked through
  the stand-in. So the save path crosses the boundary as virtual calls on game objects, not only as
  exports, and the stream object is the exe's. That makes wrapping `FDataStreamBase` a requirement
  before the core changes compiler.
- **All four families the exe can read inline (Plot, Unit, City, Map) are now behind stand-ins.** The
  exe never holds a core object of these families, except through the inline `Cy*`/struct getters
  (accepted as CORE, 1 plot and 3 units per run).

## Phase 3b.3b-3: city stand-ins (2026-12-06)

- 24-byte stand-in: entity @4, X/Y @12/16, vtable slots 0–8 (slot 0 trap, slot 1 `setup` with the entity
  check, slots 2–8 jump to the core city's own slot, counted). Entity handling as for units, including
  the C2C viewport path in `CvCity::setupGraphical` that creates an entity late.
- Both runs passed first time: oracle identical, 132 stand-ins, ~5 M crossings per run, 0 entity
  fixes, 0 CORE cities, no warnings.
- **The exe never called city slots 2–8** (`AI_init` … `AI_specialistValue`) in these runs. They stay
  forwarded, since the evidence is from AutoPlay only.

## Phase 3b.3b-2: unit stand-ins, first try crashed (2026-12-06)

- Both AIAutoPlay runs crashed (turn 985 and turn 980). Up to the crash the oracle was identical to the
  baseline, so game logic was unaffected. The crash came from the exe's side of unit handling.
- Audit: units ~1,900 stand-ins, 0 ENTITY fixes, 0 CORE, 0 STALE. Run 1 logged 4 `NOTPROXY` at
  `CvGame::getPlotUnits param 1 elements`.
- Cause 1 (certain bug): the forwarder translated the exe's `std::vector<CvUnit*>` **before** the call
  too. The exe reuses that vector, so it held leftover pointers, some to destroyed units. Classifying them
  read 760 bytes past each pointer, which can hit unmapped memory and crash inside the shim before
  anything is logged (fits run 2: no warning, then a crash). The core erases the vector first, so the
  old contents never mattered. Fix: out-vectors are only translated after the call; the core-object
  probe is wrapped in SEH.
- Cause 2 (likely): destroyed units' stand-ins were freed with their vtable pointer cleared. With real
  objects, a dangling pointer the exe kept still pointed at intact-looking memory; now a late virtual
  call jumps to 0. Fix: stand-ins are never freed (32 bytes each): the vtable stays, the core link is
  cleared, and a late use is logged as `DEAD`.
- **Actual cause (found with the shim's crash report, `...-unit-crash3-audit.log`):** the fault was in
  `CvInfoBase::getDescription`, called from `CvUnit::getName`, with a unit stand-in as `this`.
  `CvUnit::getName` returns a `CvWString` by value, so it was still a RAW export: a bare jump into the
  core with the exe's pointer untranslated. The core read the unit type from far past the 32-byte
  stand-in. The exe calls it rarely (showing a unit's name), so the crash came at a fixed point in turn 988.
- Fix: RAW exports that touch proxied families now get translation too.
  - 7 member functions of family classes (`CvUnit::getName`, `CvCity::getName`, 5 on `CvPlayer`):
    a naked thunk translates `this` (ecx) and tail-jumps to the core's own export, so the hidden return
    pointer and stack arguments pass through untouched.
  - `::getUnit(IDInfo)` and `::getCity(IDInfo)` return game objects to the exe: a cdecl forwarder
    calls the core export and translates the result. The exe hadn't called them yet in these runs.
  - Remaining RAW (37): constructors, destructors and assignments of non-family types (`Cv*Definition`,
    `CvPlotIndicatorData`, `CvPopupInfo`, ...), Python publishing, and `CvMainMenuInfo` strings.
- **Result with the fixes:** both runs completed all 10 turns, oracle identical to the baseline,
  clean exit (every stand-in's core object released). 0 entity fixes: the explicit entity syncing in
  `CvUnit` covers everything the exe does. 0 DEAD: the exe didn't use dead units' stand-ins in these runs,
  but keeping them costs little and stays.
- **CORE units:** once per run, one core unit came back from the exe (`getOwner`, `getArtInfo`,
  `getDomainType` on the same object), so the exe got it through an inline getter: `CyUnit::getUnit()`
  or `CvPlotIndicatorData::m_pUnit`. Accepted. Consequence for Phase 4: the core `CvUnit` must keep the
  vanilla-visible prefix in place too (vtable slots 0–1, `m_pEntity` @4, `m_iX`/`m_iY` @20/24), since
  the exe can read it directly from a core unit. A modern MSVC-ABI compiler keeps that layout.
- Lesson: "RAW" must mean "touches no proxied object", not just "can't be typed". When a family gets
  stand-ins, every RAW export involving it needs a translating path first.
- Lesson for the audit: crossings inside containers (`std::vector<Family*>&`) aren't in
  `tools/audit_pointers.py`'s list. getPlotUnits is the only one among the exe's imports.

## Determinism (Phase 2, 2026-12-06)

- The maintainer's save has the **New Random Seed** option on. With it, `CvGame::read` reseeds the
  Soren RNG from `timeGetTime()` on every single-player load (`CvGame.cpp`, the
  `GAMEOPTION_NEW_RANDOM_SEED` block). Two runs from one save then differ from the first turn on. Oracle
  builds skip that reseed. After that, two runs were identical over 10 AIAutoPlay turns.
- With the reseed active, a different random path crashed the game after 4 turns (run 2 of the first
  attempt). Cause unknown. It probably comes from the mod itself, not the build.
- `calculateSyncChecksum()` depends on `getTurnSlice() % 4`, a real-time counter. Equal game state can
  give different checksums. This matters for reading OOS reports, too: a checksum mismatch alone
  doesn't prove a desync unless both sides computed it on the same slice phase.
- The mod's `ThreadOrganizer` is dead code. Its only call site, `CvImprovementSystem.cpp:364`, is
  commented out.
