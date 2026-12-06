#!/usr/bin/env bash
# Build the pass-through shim (Phase 3a) and the core behind it, both with VC7.1 under wine.
#
#   tools/build_shim.sh [-j N]
#
# Output: build/shim[-oracle]/CvGameCoreDLL.dll  (the shim: 1,207 jump stubs + loader)
#         build/shim[-oracle]/MoMCore.dll        (Dev Source, unchanged, under a new name)
# Both files go into the test mod's Assets\ folder. ORACLE=1 builds the core with the oracle logger.
# Same environment variables as tools/build_vc71.sh.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
VC71=${VC71:-/home/claude/toolchain/vc71}
PSDK=${PSDK:-/home/claude/toolchain/psdk}
WINE=${WINE:-/opt/wine-stable/bin/wine}
export WINEPREFIX=${WINEPREFIX:-/home/claude/toolchain/wineprefix}
export WINEDEBUG=-all
ORACLE=${ORACLE:-0}
SUFFIX=""; [ "$ORACLE" = 1 ] && SUFFIX="-oracle"
OUT=$ROOT/build/shim$SUFFIX
w() { printf 'Z:%s' "${1//\//\\}"; }

python3 -I "$ROOT/tools/gen_shim.py" "$ROOT/abi/exe_imports.json" "$ROOT/shim/generated"

echo "== core (MoMCore.dll)"
OUT="$OUT/core" DLLNAME=MoMCore.dll ORACLE=$ORACLE "$ROOT/tools/build_vc71.sh" release "$@" | grep -v '^ok '
cp "$OUT/core/MoMCore.dll" "$OUT/MoMCore.dll"

echo "== shim (CvGameCoreDLL.dll)"
mkdir -p "$OUT/obj"
cd "$ROOT/shim"
CFLAGS=(/nologo /MD /O2 /W3 /EHsc /DWIN32 /D_WINDOWS /DNDEBUG /I"$(w "$VC71/include")" /I"$(w "$PSDK/Include")")
"$WINE" "$VC71/bin/cl.exe" "${CFLAGS[@]}" /c /Fo"$(w "$OUT/obj/ShimMain.obj")" ShimMain.cpp \
  > "$OUT/obj/ShimMain.log" 2>&1 || { cat "$OUT/obj/ShimMain.log"; exit 1; }
# The stubs need symbol names only an assembler can produce (see tools/gen_shim.py). The toolkit has no
# assembler, so clang's integrated assembler writes the COFF object; the VC7.1 linker links it.
${CLANG:-clang-18} --target=i686-pc-windows-msvc -c -o "$OUT/obj/stubs.obj" generated/stubs.s
"$WINE" "$VC71/bin/link.exe" /nologo /DLL /SUBSYSTEM:WINDOWS /LARGEADDRESSAWARE /OPT:REF /INCREMENTAL:NO \
  @"$(w "$ROOT/shim/generated/exports.rsp")" /out:"$(w "$OUT/CvGameCoreDLL.dll")" \
  /LIBPATH:"$(w "$VC71/lib")" /LIBPATH:"$(w "$PSDK/Lib")" \
  "$(w "$OUT/obj/ShimMain.obj")" "$(w "$OUT/obj/stubs.obj")" kernel32.lib user32.lib \
  > "$OUT/shim_link.log" 2>&1 || { cat "$OUT/shim_link.log"; exit 1; }
grep -iE 'warning|error' "$OUT/shim_link.log" | grep -v LNK4197 | head -20 || true
ls -la "$OUT/CvGameCoreDLL.dll" "$OUT/MoMCore.dll"
