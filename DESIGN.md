# Master of Mana Shim: Design

Status (2026-12-06): **Phases 0–2 done. Phase 3 recon done, §4.4 decided. Phases 3a (pass-through
shim), 3b.1 (typed forwarders) and 3b.2 (exe interfaces wrapped) pass the oracle.** The VC7.1 toolchain
rebuilds `Dev Source` under wine (`docs/TOOLCHAIN.md`). The oracle is deterministic and has a baseline
(`docs/ORACLE.md`). Recon data is in `abi/` and `docs/FINDINGS.md`.

## 1. Goal

Move the Master of Mana Tweaked game core (`CvGameCoreDLL.dll`, source in `Dev Source/`)
to a modern C++ toolchain (C++20 or later, current MSVC or clang-cl) while it keeps running
inside the **unmodified** `Civ4BeyondSword.exe` (2023 Steam build).

Hard requirements:

- **Nothing in the game install changes.** Players install the mod folder and nothing else.
  The maintainer is personally fine with swapping files in the install, but players won't
  accept it, so releases must not need it.
- **Save games and multiplayer keep working**, which means results stay deterministic.
- Works with the mod's existing XML and Python.

Motivations, in order:

1. Developer experience: a modern compiler, debugger, profiler and sanitizers instead of VC++ 2003.
2. AI quality: replace the pathfinding and fix the AI's area logic (see §7).
3. Late-game turn speed: parallel AI evaluation (see §6).

## 2. The ABI contract with the exe

The exe was built with VC++ 2003 (`cl` 13.10.3077, linker 7.10.3077) against Python 2.4.
It delay-loads `.\Assets\CvGameCoreDLL.dll` from the active mod and resolves C++ members
by their **mangled names**. The contract has five parts:

| # | Part | Risk | Notes |
|---|---|---|---|
| 1 | Exported member functions (`__thiscall`, MSVC mangling) | Low | Mangling and calling convention are stable across MSVC versions. **1,207** symbols are resolved by the exe (out of 2,549 exported). |
| 2 | Vtable interfaces the DLL calls into the exe (`gDLL->…`: `CvDLLUtilityIFaceBase`, engine, entity, interface, FAStar, Python, XML, `FDataStreamBase`…) | Low | Single-inheritance vtable layout is stable. Keep the headers byte-for-byte. |
| 3 | **Shared heap**: the exe and DLL free each other's allocations through `msvcr71.dll` | **High** | A DLL built with another CRT corrupts memory. This is the main reason the DLL can't simply be rebuilt with a new compiler. |
| 4 | **VC7.1 STL types in signatures** (`CvString`/`CvWString` derive from VC7.1 `std::basic_string`; vectors, maps and lists) | **High** | 46 resolved symbols carry STL containers and 73 carry `CvString`/`CvWString`, mostly UI, WorldBuilder and billboard data. Their layout changed in VS2005, VS2010 and VS2015. |
| 5 | **Python**: the exe hosts Python 2.4, and the `Cy*` bindings use Boost.Python 1.32 | **High** | Firaxis modified Boost.Python, so `boost_python-vc71-mt-1_32.dll` can't be replaced. Code using it must be built with VC7.1. |

Further facts:

- **Types the exe constructs itself, so their layout is frozen** (18):
  `CvAirMissionDefinition`, `CvBattleDefinition`, `CvDiploParameters`, `CvFractal`, `CvGameText`,
  `CvGlobeLayerData`, `CvPlotIndicatorData`, `CvPopupInfo`, `CvRandom`, `CvReplayInfo`,
  `CvSelectionGroupAI`, `CvTalkingHeadMessage`, `CvUnitFormationInfo`, `CvXMLLoadUtility`,
  `CyCity`, `CyPlot`, `CyUnit`, `PopupReturn`.
- **The exe calls 5 virtual members by name**, including the virtual destructors of `CvInfoBase` and
  `CvPopupInfo`. So the exe destroys some objects the DLL created, and those objects must come from
  the `msvcr71` heap.
- Platform: 32-bit, large-address-aware. Address space is already tight for big mods. A second
  CRT heap costs some of it.
- The Steam exe has a SteamStub `.bind` section, and **its `.text` is encrypted** (entropy 8.0). Names in
  `.rdata` can be read, but the code can't be disassembled as shipped. The exe's direct use of DLL
  objects was worked out from the SDK headers instead (`docs/FINDINGS.md`, Phase 3 recon).

## 3. Prior art and options

- **Keep VC7.1 and modernize only the tooling around it.** This is what most mods do: VS2010–2022
  as the IDE with the 2003 toolset underneath. It doesn't meet the goal.
- **Modern compiler plus a patched runtime.** A 2024 CivFanatics thread
  ("using newer compilers and c runtime to compile the dll") built the DLL with current MSVC/clang.
  It used a modified `msvcr71.dll` that sends all allocations to the process heap, a patched copy of the
  latest MS STL with the VC7.1 `std::map`/`std::list` kept for the exe interface, and a different XML
  parser. Vanilla, Realism Invictus and Caveman2Cosmos ran stably. It also found that Boost.Python
  can't be swapped. **Rejected for release** because it changes files in the game install. It's still a
  useful reference, and a possible personal dev setup.
- **Shim plus modern core**, along the lines Nightinggale suggested in that thread: modern code talks to
  the C++03 side "using values only, no pointers or references". **Chosen.**

## 4. Architecture

```
Civ4BeyondSword.exe ──(VC7.1 ABI)──► Assets/CvGameCoreDLL.dll   [SHIM, VC++ 2003]
Python 2.4 ──(boost.python 1.32)──►        │  generated trampolines + Cy* bindings, no game logic
                                           │  narrow C ABI: ints, enums, handles, POD, UTF-16 buffers
                                           ▼
                                   Assets/MoMCore.dll   [CORE, MSVC 2022 / clang-cl, C++20+, /MT]
```

### 4.1 Shim (VC++ 2003 toolkit)

- Exports exactly the 1,207 symbols in `abi/exe_imports.json` (regenerate if the exe or the mod changes).
- Owns the 18 frozen types, compiled from the original headers without changes.
- Implements the Boost.Python `Cy*` layer: about 4,276 `.def`s, 139 classes, 159 enums and 1,647 enum values.
  Each binding forwards to the core C API.
- Gives the core a C function table that wraps `gDLL` (exe services) and the Python interface.
- Converts STL and `CvString` values to plain buffers at the boundary, in both directions.
- Finds `MoMCore.dll` next to itself (`GetModuleHandleEx` + `GetModuleFileName`) and loads it by full path.
- **It must be generated, not written by hand.** The generator (libclang AST or header parsing, plus
  the ABI manifest) is the main work of the project.

### 4.2 Core (modern toolchain)

- All game logic, with its own statically linked CRT and its own heap.
- Never sees a VC7.1 type. Its API to the shim is `extern "C"` with POD types only.
- Calls the exe and Python only through the shim's function table, and **only on the main thread**.

### 4.3 Memory ownership rules

1. Memory is freed by the side that allocated it. Nothing crosses the boundary as an owning pointer.
2. Objects the exe creates or destroys (frozen types, `CvInfoBase`, `CvPopupInfo`, …) live in the shim
   and are allocated with `msvcr71`.
3. Strings and containers cross the boundary as copies, written into caller-provided buffers or
   produced by a "query size, then fill" call.

### 4.4 Object identity (decided 2026-12-06: header proxies)

The exe holds pointers to `CvUnit`, `CvCity`, `CvPlot` and so on, and calls exported methods on them.
The Phase 3 recon (`docs/FINDINGS.md`) shows the exe *may* also read a few fields and call a few
virtual slots directly, through inline code from the vanilla headers. MoM left exactly those in place
while it moved nearly everything else. So:

- **Option A (opaque `this`) is out** for the main game objects. The exe could dereference the pointer.
- **Option B (a full VC7.1 proxy with the original layout) is unnecessary.** MoM proves that everything
  past the first few fields is free.
- **Chosen: header proxies.** For every core object the exe can see, the shim allocates (on the
  `msvcr71` heap) a small VC7.1 object that reproduces only the prefix the exe might touch, followed by a
  core handle:

  | Proxy | Must match vanilla | Then |
  |---|---|---|
  | `CvUnit` | vptr (slot 0 dtor, slot 1 `setup`), `m_pEntity` @4, `m_iID` @8, `m_iX` @20, `m_iY` @24 | core handle |
  | `CvCity` | vptr (slots 0–1), `m_pEntity` @4, `m_iID` @8, `m_iX` @12, `m_iY` @16 | core handle |
  | `CvPlot` | vptr (slot 0), `short m_iX` @4, `short m_iY` @6 | core handle |
  | `CvMap` | `m_iGridWidth` @4, `m_iGridHeight` @8 | core handle |

  The exported methods take the handle from the proxy and forward to the core. The core pushes changes
  of the mirrored fields (position, entity) to the proxy on the main thread. That's a handful of setters.
- **Keep in the shim with their full VC7.1 layout:** the 18 frozen types, `CvSelectionGroupAI` instances
  the exe allocates (the UI selection; it forwards to the core for the actual unit list), `CvInitCore`
  (50 inline getters, setup data), `CvArtFileMgr` and the art/info objects the exe reads, and the
  `CLLNode`/`CLinkList` lists the exe walks (`headUnitNode`/`nextUnitNode`, …). These are UI and setup
  data, not AI hot paths.
- `CvGame`, `CvGlobals`, `CvPlayer`, `CvTeam`: MoM moved their early fields, so the exe doesn't read
  them. They get **handle-only proxies**: a vptr in the vanilla vtable order, since those vtables are
  unchanged and virtual calls can't be ruled out, plus the handle.
- Still to verify at runtime: whether the exe really uses the "may read" fields. A canary build that
  moves `m_iX`/`m_iY` would show it, via misplaced unit graphics or an oracle diff. That only matters
  for shrinking the proxies, so it's optional.

## 5. Toolchain plan

The workspace runs Linux, with clang 18, lld-link, cmake and ninja already installed.

- **Shim:** VC++ Toolkit 2003 + Platform SDK running under **wine**. bluepotato's
  `Dev Source/compile.sh` already does this. Boost 1.32 and Python 2.4 headers and libs are committed
  in `sdk/` (from `dguenms/beyond-the-sword-sdk` at `3c14d26`). The VC++ 2003 toolkit itself isn't in
  the repo. Get it from a community bundle such as the CivFanatics "easiest way to compile" setup.
  Treat downloads as untrusted: put each in its own directory and never run build scripts from inside them.
- **Core:** either clang-cl + lld-link with MSVC/Windows SDK headers fetched by `xwin` or `msvc-wine`,
  or real MSVC under wine. Prefer clang-cl, since it's already installed and cross-compiles cleanly.
  Target `i686-pc-windows-msvc`.
- **Experiment worth trying:** clang-cl against the VC7.1 headers with `-fms-compatibility-version=13.10`
  for the shim. If it works, wine isn't needed for builds. It's optional; the real VC7.1 stays the reference.

## 6. Threading model

The core can use `std::thread` and friends. There are three limits:

1. **The exe is single-threaded.** Every `gDLL` call happens on the main thread.
2. **Python runs on the main thread only.** Any code path that can reach a Python callback is serial.
3. **Determinism.** Multiplayer sync and reproducible replays need results that don't depend on
   scheduling or thread count. Never touch the shared game RNG from workers. Use per-task RNGs seeded
   from the game seed plus the entity ID.

Pattern: **snapshot on the main thread → parallel pure evaluation (no mutation, no Python, no exe calls)
→ commit on the main thread in a fixed order.**

Candidates: city production valuation, worker and improvement planning, danger maps, tech and civic
valuation, military target selection, and pathfinding once it's in the DLL.

Prerequisites:

- A **DLL-side pathfinder**. All path searches currently go through the exe's single `FAStar` instance:
  seven finders set up in `CvMap`, with about 150 `generatePath` call sites (131 in `CvUnitAI.cpp`).
  K-Mod's `KmodPathFinder` is a candidate to adapt. Keep the `FAStar` callbacks in place for the
  exe's own UI path preview.
- **Port the AI-hot Python callbacks to C++.** MoM enables `canBuild` (21 lines), `cannotTrain` (135),
  `cannotConstruct` (120) and `cannotDoCivic` (24). All are rule checks against constant lookups.

Don't reuse the existing `ThreadOrganizer`/`ThreadObject`/`CvGame::testParallelFor`. It's unused and
broken: its semaphore starts at count 10 so the wait returns immediately, it signals with
suspend/resume (which can race), it leaks a semaphore per call, and its parallel body calls `canBuild`,
which reaches Python.

Expectation: late-game AI turns a few times faster, not N× the core count. Profile first.

## 7. AI and pathfinding fixes

Both reported problems can be fixed in today's DLL, independent of the port:

- **Paths prefer defensible tiles outside your own territory.** `pathCost` in `Dev Source/CvGameCoreUtils.cpp`
  adds `PATH_DEFENSE_WEIGHT * (200 - defense)` at every end-of-turn plot, but only a flat
  `PATH_TERRITORY_WEIGHT` for leaving own territory, and only when moves are 0. Re-weight it, and
  add a danger term.
- **Fliers and swimmers get stranded at sea.** The AI plans by `plot()->getArea()`. On an ocean tile,
  a land-based unit is in the ocean's area and none of its plans apply. Plan by the unit's home area
  or by reachability instead of the current tile's area.

## 8. Testing: the oracle

Goal: no human has to judge whether the game "looks right".

- Add a logging patch to **both** the original and the new build: after every turn, write the sync checksum,
  the game RNG state and the map RNG state to a file. `Assets/Python/OOSLogger.py` already shows which
  values feed the checksum.
- Run the same save for N turns of **AIAutoPlay** (`AIAutoPlay.ini`, Revolution's AIAutoPlay) with each DLL.
- Matching logs turn for turn means identical behavior. The first turn that differs locates the bug.
- Run tests from a **copy** of the mod: `Mods\Master of Mana Tweaked - Shim`. Never use the maintainer's
  playable install.
- Running the game: computer use through the Claude desktop app (the maintainer agreed, but later),
  or the maintainer starting the test mod by hand. Ask for a late-game save to use as the benchmark.

## 9. Phases and exit criteria

| Phase | Work | Done when |
|---|---|---|
| 0. Recon | ABI manifest, Python surface, findings | ✅ `abi/`, `docs/FINDINGS.md` |
| 1. Toolchain + baseline | VC7.1 under wine builds `Dev Source` unchanged | The rebuilt DLL runs the oracle identically to the shipped DLL |
| 2. Oracle | Per-turn checksum logging patch, test-mod packaging, runner script | Two runs of the same build give identical logs |
| 3a. Pass-through shim | Generated shim exports the 1,207 manifest symbols as jumps into `MoMCore.dll` (unchanged `Dev Source`) | ✅ 2026-12-06: oracle identical to the baseline. The manifest is complete: the game needs nothing else |
| 3b.1 Typed forwarders | Generator reads the headers (libclang); 1,152 exports go exe → typed shim forwarder → C entry `momcore_<i>` → member; 55 stay RAW | ✅ 2026-12-06: oracle identical; static check: 1,034/1,152 stack cleanups match, 0 mismatches |
| 3b.2 Exe services wrapped | Generated shim wrappers (`tools/gen_ifaces.py`) for the 15 `CvDLL*IFaceBase` classes (656 virtuals) that forward to the exe's real objects. `setDLLIFace` hands the core the wrapped `gDLL`, so the core only ever calls the exe through the shim | ✅ 2026-12-06: oracle identical |
| 3b.3a Translation layer | Every crossing (840 sites, `docs/POINTER_AUDIT.md`) goes through `shimToExe`/`shimToCore`: identity mapping + provenance check | ✅ 2026-12-06: oracle identical; 0 untranslated pointers in ~120 M crossings |
| 3b.3b-1 Plot stand-ins | Shim-owned `CvPlot` stand-ins (vtable slot 0, X/Y), core mirrors X/Y; `shim/ShimCoreAbi.h` contract; `Cy*` ctors and simple struct returns forwarded | ✅ 2026-12-06: oracle identical; 2,992 stand-ins; one core plot back per run via inline `CyPlot::getPlot()` (now accepted as CORE) |
| 3b.3b-2 Unit stand-ins | Shim-owned `CvUnit` stand-ins (vtable slots 0–1, entity, X/Y); entity pointer kept in the stand-in; `getPlotUnits` vector translated; translating thunks for RAW exports on game objects; crash report in the shim | ✅ 2026-12-06 (after 3 crash fixes): oracle identical; ~2k stand-ins, 0 entity fixes |
| 3b.3b-3 City stand-ins | Shim-owned `CvCity` stand-ins (vtable slots 0–8, entity, X/Y) | ✅ 2026-12-06: oracle identical first time |
| 3b.3b-4 Map stand-in | Shim-owned `CvMap` stand-in (grid size, vtable read/write) | ✅ 2026-12-06: oracle identical first time; exe calls map read/write through the vtable |
| 3b.3b-5 Exe selection group | Shim header in the exe's 116-byte block, real group on the core heap (fixes the §11 overflow) | ✅ 2026-12-06: oracle identical; audit fully clean |
| 3b.3c Streams | `FDataStreamBase` from the exe wrapped on every crossing (35 exports, map read/write) | ✅ 2026-12-06: oracle identical; stream call counts identical between runs |
| 3b.3 Header proxies | §4.4 proxies for `CvUnit`/`CvCity`/`CvPlot`/`CvMap`. Every pointer crossing the boundary in either direction is translated (exports, the 3b.2 wrappers, `Cy*` constructors). The remaining RAW exports get typed forwarders (struct returns, ctors/dtors on shim-owned types) | Oracle matches |
| 3b.4 Python boundary | Boost.Python `Cy*` layer moves to the shim and forwards to the core C API. The core no longer links Boost. It may keep calling the plain Python C API (`python24` is C; decided with the maintainer 2026-12-06) | ✅ 2026-12-07: oracle identical; Python talks only to the shim. **Phase 3b complete** |
| 4. Core on a modern compiler | Recon ✅ 2026-12-07 (FINDINGS "Phase 4 recon"). Proposed steps: 4.0 toolchain (MSVC 2022 under wine via msvc-wine, needs the maintainer's license acceptance); 4.1 re-baseline for determinism (SSE2, one math library, defined iteration order, in the VC7.1 build too); 4.2 compiler-neutral boundary (✅ complete 2026-12-07: 1a strings, 1b containers, 1c interfaces, 2 exe-visible layouts, 3 heaps; strings/vectors/lists in 184 signatures, 34 RAW exports, exe-readable STL members in 7 classes, cross-heap frees); 4.3 the core under MSVC 2022 (`/MT`, conformance fixes, no Boost; ✅ identical to the baseline 2026-12-07); manual play ✅ 2026-12-11: two fixed games (~500 and ~800 turns), map generation, right-click moves; fixes in FINDINGS (map-script `CvRandom`, exe group in path callbacks, `doGold` use-after-free) | Oracle matches the re-baselined VC7.1 build; saves load; MP sync holds |
| 5. Modernize | DLL pathfinder, C++ ports of hot callbacks, parallel AI evaluation, AI fixes from §7 | Measured speedup; behavior changes are intentional and documented |

## 10. Open questions and risks

Answered 2026-12-06 (details in `docs/FINDINGS.md`):

- ~~Does the exe rely on layout or vtables beyond exports?~~ Only on a small prefix of `CvUnit`, `CvCity`,
  `CvPlot` and `CvMap`, plus `CvInitCore`, info/art and UI types. Decision in §4.4.
- ~~Why does the exe construct `CvSelectionGroupAI`?~~ It's the interface selection. The exe allocates it
  at the vanilla size (116 bytes) and drives it through exports. MoM's version is 120 bytes: a latent
  overflow (see §11).
- ~~How much of `CvXMLLoadUtility` does the exe drive?~~ Only the order of the 14 load phases. All
  parsing is in the DLL, which reads through `gDLL->getXMLIFace()`.

Still open:

- **Info data across the boundary.** The exe reads info objects (`CvInfoBase` subclasses, art infos)
  through `CvGlobals` getters, and the AI reads them constantly. They probably stay in the shim for the
  exe, with the core keeping its own copy built from the same XML pass. Decide when the generator
  reaches `CvGlobals`.
- 32-bit address-space pressure from a second heap plus the core's data, and now a second copy of
  the info data. Measure after the split.
- Speed of the Boost.Python bindings once every call forwards through the C API. They're probably
  fine, but measure.
- The crash seen in a reseeded AIAutoPlay run (`docs/FINDINGS.md`, Determinism). It's probably a mod
  bug, not the toolchain. Reproduce it with a fixed seed if it shows up again.
- Licensing and sourcing of the VC++ Toolkit 2003. Microsoft no longer distributes it. We use the
  archived, Microsoft-signed installer (`docs/TOOLCHAIN.md`).

## 11. Quick wins (no port needed)

- `cannotResearch` always returns `False`, yet `USE_CANNOT_RESEARCH_CALLBACK` is 1. Set it to 0.
- `AI_unitUpdate` (Python) is called for **every AI unit every turn** and always returns `False`. Remove
  the call or gate it behind a flag.
- `AI_chooseTech` always returns `NO_TECH`. Same treatment.
- The pathCost re-weighting and area fixes from §7.
- **`CvSelectionGroupAI` overflow (a real bug in the shipped mod).** **Decision (2026-12-06): no
  standalone fix.** The overflow is deterministic: the same 4 bytes are written at the same place every
  time. Years of play show no visible effect, and keeping MoM's definition reproduces today's behavior
  exactly. The exe-allocated selection group becomes a shim-defined object in Phase 3 anyway (§4.4), and
  the shim gives it the vanilla 116-byte layout at no extra cost. Caveat: the exe calls its destructor
  by name, not through `delete`. That suggests the object is embedded in an exe structure, so the
  4 bytes may overwrite a neighbor rather than heap slack. If odd selection or UI behavior ever shows up,
  try the padding fix first: move `m_lastPlotVisible`/`m_lastPlotRevealed` into the padding after
  `m_bIsBusyCache`.
