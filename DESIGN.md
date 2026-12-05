# Master of Mana Shim: Design

Status: **Phase 0 (recon) done. No build yet.** Written 2026-12-05 from the planning
session; recon data in `abi/` and `docs/FINDINGS.md`.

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
- The Steam exe has a SteamStub `.bind` section. Names in `.rdata` can be read, but the code
  may be encrypted, which makes disassembly harder. An older non-Steam exe would help with the
  open questions in §10.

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

### 4.4 Object identity (decision still open)

The exe holds pointers to `CvUnit`, `CvCity`, `CvPlot` and so on, and calls exported methods on them.

- **Option A, opaque `this`.** The shim's exported `CvUnit::foo()` treats `this` as a core handle and
  forwards it. This works only if the exe never reads object layout or calls their vtables directly.
  The manifest suggests it doesn't, apart from the frozen types.
- **Option B, proxy objects.** The shim keeps a thin VC7.1 proxy for each core object, with the
  original vtable order. Safer, but costs memory and bookkeeping.

Plan: start with A, verify by testing, and fall back to B for specific classes if needed.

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
| 3. Split on VC7.1 | Generator; shim + core both built with VC7.1 | Oracle matches the baseline |
| 4. Core on a modern compiler | clang-cl/MSVC 2022, conformance fixes, Boost removed from the core | Oracle matches; saves load; MP sync holds |
| 5. Modernize | DLL pathfinder, C++ ports of hot callbacks, parallel AI evaluation, AI fixes from §7 | Measured speedup; behavior changes are intentional and documented |

## 10. Open questions and risks

- Does the exe rely on the layout or vtable of `CvUnit`, `CvCity`, `CvPlot` and the like beyond the
  exported methods? This decides between Option A and B in §4.4.
- The exe **constructs `CvSelectionGroupAI`**, a real game object, not a value struct. Find out where
  and why.
- How much of **`CvXMLLoadUtility`** the exe drives during XML loading.
- 32-bit address-space pressure from a second heap plus the core's data.
- Speed of the Boost.Python bindings once every call forwards through the C API. They're probably
  fine, but measure.
- Licensing and sourcing of the VC++ Toolkit 2003. Microsoft no longer distributes it; the modding
  community uses archived copies.

## 11. Quick wins (no port needed)

- `cannotResearch` always returns `False`, yet `USE_CANNOT_RESEARCH_CALLBACK` is 1. Set it to 0.
- `AI_unitUpdate` (Python) is called for **every AI unit every turn** and always returns `False`. Remove
  the call or gate it behind a flag.
- `AI_chooseTech` always returns `NO_TECH`. Same treatment.
- The pathCost re-weighting and area fixes from §7.
