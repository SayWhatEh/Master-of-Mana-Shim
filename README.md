# Master of Mana Shim

Bringing the CvGameCoreDLL from **Master of Mana Tweaked** (a Fall from Heaven 2 submod) onto a modern compiler, while keeping it compatible with an unmodified Civilization IV: Beyond the Sword.

## Status

**Baseline imported.** This commit is an untouched snapshot of the mod's DLL source as installed. Nothing has been changed or rebuilt yet.

## Layout

| Path | What it is |
|---|---|
| `Dev Source/` | CvGameCoreDLL source for Master of Mana Tweaked, copied as-is from `Mods/Master of Mana Tweaked/Dev Source`. Includes the original `Makefile` (VC++ Toolkit 2003) and the VS2010 project files. |
| `mod-config/` | The `.ini` files and installer script from the mod's root folder. |
| `DESIGN.md` | Architecture, constraints, threading model, test oracle and phase plan. Start here. |
| `docs/FINDINGS.md` | Recon notes: which source tree built the DLL, the exe→DLL surface, Python callbacks, pathfinding. |
| `abi/` | Generated manifest of the 1,207 DLL symbols the exe resolves (`SUMMARY.md`, `exe_imports.json`). |
| `tools/` | Analysis and generator scripts. |
| `sdk/Boost-1.32.0/`, `sdk/Python24/` | The Firaxis BTS SDK dependencies: headers, `boost_python-vc71-mt-1_32.lib/.dll` and `python24.lib/.dll`. Steam installs leave these out. Copied from [dguenms/beyond-the-sword-sdk](https://github.com/dguenms/beyond-the-sword-sdk) at `3c14d26`. |

## Not in the repo

- **Art, sound and packed assets** (`Assets/Art`, `Assets/sounds`, `*.FPK`; about 750 MB). These are content, not code, and stay in the game install.
- **Built DLLs and debug symbols** (`CvGameCoreDLL*.dll`, `vc70.pdb`).
- **Mod XML and Python** (`Assets/XML`, `Assets/Python`, `Assets/Modules`). They can be added later if DLL changes need to be tracked together with them.
- **The older `Source/` folder.** It is a smaller, earlier copy of the DLL source. `Dev Source` is the newer tree and appears to be the one Tweaked builds from.

## Original build setup (for reference)

- Compiler: Microsoft Visual C++ Toolkit 2003 (`cl.exe` 7.1), plus the Platform SDK
- Links against `boost_python-vc71-mt-1_32.lib` and Python 2.4
- The output DLL goes into `Assets/` of the mod

## Goals

- Build with a current MSVC toolchain without breaking the game's ABI expectations
- Replace the stock pathfinding. Today it picks "defensible" routes outside your own territory, which gets units killed, and it strands fliers and swimmers on ocean tiles outside their Area.
