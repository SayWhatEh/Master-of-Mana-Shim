# Releases

## Release 1 (2026-12-12, source `2b06ef6`, tag `Release-1`)

- Build: `CORE=msvc2022 SKIP_PYBIND=1 tools/build_shim.sh` (no `ORACLE`): `build/shim/CvGameCoreDLL.dll` + `MoMCore.dll`.
  Without `ORACLE_LOG` the core has no oracle log or profiler, and New Random Seed reseeds on load as in the original.
- SHA1: `CvGameCoreDLL.dll` ed97bed972dd02e9004e35df6a79aa05d54974a9, `MoMCore.dll` 8247a9feaf716c0bb2a79e25d10833d64971f619.
- Imports: the shim loads MSVCR71, msvcp71, python24, boost_python-vc71-mt-1_32 (the same set as the original
  DLL rebuilt with VC7.1); the core loads KERNEL32, USER32, WINMM, python24 (CRT linked statically, /MT).
- Checks: oracle runs 115–116 of the same source were identical to the baseline. The maintainer tested the release build
  in the test folder: AutoPlay from `JN19 Shim`, manual turns (UI, right-click move, adjacent attack, save/reload).
  No issues. Audit clean: every stand-in released, 0 unknown pointers.
- Package: zip with `Assets/` (both DLLs), `README.txt` (install, multiplayer note, changes), `SHA1SUMS.txt`.
- Test folder: `Assets\` holds the release build; the oracle build is kept as `CvGameCoreDLL.dll.oracle` and
  `MoMCore.dll.oracle` (rename both back for oracle runs).
- Published 2026-12-13 by the maintainer as the GitHub release "Shim first implementation" (tag `Release-1` on `602c0e2`,
  asset `MoM-Tweaked-DLL-release1.zip`): https://github.com/SayWhatEh/Master-of-Mana-Shim/releases/tag/Release-1.
  Sessions can't create releases or push tags (GitHub answers 403), so the maintainer does that step.

## Release 2 (2026-12-29, source `5be7c90`)

- Build: as Release 1, `CORE=msvc2022 SKIP_PYBIND=1 tools/build_shim.sh` (no `ORACLE`).
- SHA1: `CvGameCoreDLL.dll` f589d611b923cf1ff4003e5f605dd9bf87e2270a, `MoMCore.dll` f8c0f2131137196e8d9d3dbba756c0aeb800dbb6.
  Imports unchanged from Release 1.
- Contents: since Release 1, the hover-name fix, `hasMasteredTech` guard, AI invasion fix, AI target choice fix,
  endless-turn fix, and the three fixes from the CivFanatics thread (barbarian combat modifier, Disjunction/Purge,
  angry citizens' food). Plus the five files of `mod-python/` (spell bar, culture bar links, spell research splash).
- Checks: oracle runs 139 and 141 of the same source were identical (the new baseline). The maintainer played the
  earlier Release 2 candidate (`d6234b9`) without problems, and checked a starving city's settler/worker food on the
  final build. Audit clean in both AutoPlay runs.
- Package: zip `MoM-Tweaked-DLL-release2.zip` with `Assets/` (both DLLs and `Assets/Python/...`), `README.txt`
  (install, Tweaked-only note, multiplayer note, changes), `SHA1SUMS.txt`. GitHub description: the same text as markdown.
- For Master of Mana Tweaked only: Master of Mana - Extended 0.9 has its own DLL changes (Release 3: merge them).
- Test folder: `Assets\` holds the release build, plus `*.dll.release` and the matching oracle build as `*.dll.oracle`.
- Published 2026-12-29 by the maintainer as the GitHub release "Release-2" (tag `Release-2` on `b42fc61`, asset
  `MoM-Tweaked-DLL-release2.zip`, 2,756,783 bytes, the size of the built zip), and announced in the CivFanatics thread:
  https://github.com/SayWhatEh/Master-of-Mana-Shim/releases/tag/Release-2.
