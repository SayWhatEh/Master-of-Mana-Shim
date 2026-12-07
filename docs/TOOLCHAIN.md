# VC++ 2003 toolchain on Linux (Phase 1)

How the shim-side toolchain was set up on Ubuntu 24.04 (x86_64). The result builds `Dev Source`
unchanged; see "Baseline result" below.

## 1. Wine (WineHQ build, not Ubuntu's)

Ubuntu's `wine` 9.0 package has no `wine-preloader`. 32-bit programs then crash at startup
(`free(): invalid pointer` / SIGSEGV near `0xffa00000`). The WineHQ packages work:

```sh
dpkg --add-architecture i386
mkdir -pm755 /etc/apt/keyrings
curl -sLo /etc/apt/keyrings/winehq-archive.key https://dl.winehq.org/wine-builds/winehq.key
curl -sLo /etc/apt/sources.list.d/winehq-noble.sources \
     https://dl.winehq.org/wine-builds/ubuntu/dists/noble/winehq-noble.sources
apt-get update && apt-get install --install-recommends winehq-stable   # wine 11.0
WINEPREFIX=$HOME/toolchain/wineprefix /opt/wine-stable/bin/wineboot -i
```

## 2. Visual C++ Toolkit 2003 (compiler + linker)

- Source: archive.org item `microsoft-visual-c-toolkit-2003`, `VCToolkitSetup.exe`
  - SHA-1 `956c81c3106b97042c4126b23c81885c4b5211f4` (matches archive.org metadata)
  - SHA-256 `03aad135c22e953e0928b118705338afdbd08abf8e4039038ef77945504e65fa`
  - Authenticode: signed by Microsoft Corporation, timestamped 2004-04-13, digest verified
    with `osslsigncode verify`.
- **Extracted without running the installer:** `7z x VCToolkitSetup.exe` → payload `[0]`
  (InstallShield container) → `python3 -I tools/isunpack.py '[0]' is/` →
  `msiextract "is/Microsoft Visual C++ Toolkit 2003.msi"`.
- Compiler banner: `13.10.3052` (toolkit). The exe and, apparently, the shipped mod DLL were
  built with `13.10.3077` (full VS .NET 2003). Same ABI.

## 3. CRT import libraries the toolkit lacks

The toolkit has only static CRTs. `/MD` (the DLL must share `msvcr71` with the exe) needs:

| File | Source | SHA-256 |
|---|---|---|
| `msvcrt.lib` | `http://kael.civfanatics.net/files/msvcrt.lib` | `e888617f…0e7779` |
| `msvcprt.lib` | `http://kael.civfanatics.net/files/msvcprt.lib` | `b481ce21…ffc502c` |
| `msvcrtd.lib` | `http://kael.civfanatics.net/files/msvcrtd.lib` | `13d61e8a…b8e5` |

Checked: both reference only `MSVCR71.dll` / `msvcp71.dll`. Copy them into `vc71/lib/`.

## 4. Platform SDK (Windows Server 2003 SP1, 5.2.3790.1830)

- Source: archive.org item `5.2.3790.1830.15.-platform-sdk-svr-2003-sp-1-rtm`,
  `PlatformSDK_Svr2003SP1_rtm.img`, SHA-1 `ee43b337d9739a4da3417b8eaca36cfafaa41de7` (matches).
- `7z x` the image, then `msiextract Setup/PSDK-x86.msi`. Merge the extracted `Include`/`include`
  dirs into `psdk/Include`, and copy only the top-level (x86) files of `Lib` into `psdk/Lib`.

## 5. Layout and build

```
~/toolchain/vc71/   bin/ include/ lib/ (+ msvcrt.lib, msvcprt.lib, msvcrtd.lib)
~/toolchain/psdk/   Include/ Lib/
~/toolchain/wineprefix/
```

```sh
tools/build_vc71.sh release      # -> build/release/CvGameCoreDLL.dll  (~2 min on 2 cores)
tools/build_vc71.sh debug
```

Override paths with `VC71`, `PSDK`, `WINE`, `WINEPREFIX`. Flags are the same as
`Dev Source/Makefile` (`/MD /O2 /Oy /Oi /G7 /DNDEBUG /DFINAL_RELEASE`, `/OPT:REF /OPT:ICF`,
`/LARGEADDRESSAWARE`).

## Baseline result (2026-12-05)

| | Shipped `Assets/CvGameCoreDLL.dll` | Rebuilt `build/release` |
|---|---|---|
| Size | 7,041,024 | 7,041,024 |
| SHA-256 | `00b820fa…bb103bc7f85` | `bf8671cd…bb1be2fb` |
| Exports | 2,549 | 2,549 (identical set) |
| Exe-resolved symbols present | 1,207 / 1,207 | 1,207 / 1,207 |
| `.text` / `.rdata` | `0x510d4a` / `0xd85d7` | `0x510d6b` / `0xd8607` |
| Imports | boost_python-vc71, python24, msvcr71, msvcp71, winmm, user32, kernel32 | same |

Not byte-identical. The string literals are identical, so the difference is in code generation:
33 bytes of `.text` and 48 of `.rdata`. The likely cause is compiler 3052 vs 3077, or a small
edit after the last release. Behavioral equivalence is checked with the oracle (DESIGN §8), not here.

## MSVC 2022 (Phase 4, the core's future compiler)

Installed 2026-12-07 with msvc-wine's downloader (license accepted by the maintainer):

```
mkdir -p ~/dl/msvc-wine && cd ~/dl/msvc-wine
curl -sLO https://raw.githubusercontent.com/mstorsjo/msvc-wine/master/vsdownload.py   # sha256 7b64ac2557a5...
cd ~ && python3 -I ~/dl/msvc-wine/vsdownload.py --major 17 --accept-license --architecture x86 \
    --cache ~/dl/vscache --dest ~/toolchain/msvc2022
```

Result: MSVC 14.44.35207 (Visual Studio 2022 17.14.45) and Windows SDK 10.0.26100.0, 3.6 GB (1.2 GB download).
The compiler is `VC/Tools/MSVC/14.44.35207/bin/Hostx64/x86/cl.exe` (64-bit host, x86 target); it runs under the
same WineHQ 11 prefix as VC7.1, with `INCLUDE`/`LIB` pointing at `VC/Tools/MSVC/*/include|lib/x86` and the SDK's
`ucrt`, `um`, `shared`. A `/MT` DLL built with it depends on `KERNEL32.dll` only. The first run takes about 40 s
(wine starting its 64-bit side). `tools/detmath_check.sh` uses both compilers.
