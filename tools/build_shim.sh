#!/usr/bin/env bash
# Build the shim and the core behind it, both with VC7.1 under wine.
#
#   tools/build_shim.sh [-j N]          RAW_ONLY=1 for the Phase 3a pass-through shim
#
# Output: build/shim[-oracle]/CvGameCoreDLL.dll  (the shim: 1,207 named stubs, typed forwarders, loader)
#         build/shim[-oracle]/MoMCore.dll        (Dev Source, unchanged, + generated core_api.cpp entry points)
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

python3 -I "$ROOT/tools/gen_ifaces.py" --src "$ROOT/Dev Source" --out "$ROOT/shim/generated"
GEN=(python3 -I "$ROOT/tools/gen_shim.py" --manifest "$ROOT/abi/exe_imports.json" --out "$ROOT/shim/generated")
[ "${RAW_ONLY:-0}" = 1 ] && GEN+=(--raw-only)
"${GEN[@]}"

if [ "${SKIP_CORE:-0}" = 1 ]; then
  echo "== core: skipped (SKIP_CORE=1), reusing $OUT/MoMCore.dll"
else
echo "== core (MoMCore.dll)"
# Python entry points for the shim's stand-ins (tools/gen_pybind.py; regenerate with tools/build_pybind.sh).
PYCORE=""; [ -f "$ROOT/shim/pybind/generated/core_py.cpp" ] && PYCORE="$ROOT/shim/pybind/generated/core_py.cpp $ROOT/shim/pybind/core_manual.cpp"
# CORE=msvc2022 (Phase 4.3): the core by MSVC 2022 (tools/build_msvc2022.sh), without the original Python
# binding files (the shim compiles its own copies since 3b.4) and without Boost.
if [ "${CORE:-vc71}" = msvc2022 ]; then
  SKIP_SRCS="$(cd "$ROOT/Dev Source" && ls Cy*Interface*.cpp CvDLLPython.cpp | tr '\n' ' ')" \
  OUT="$OUT/core" DLLNAME=MoMCore.dll ORACLE=$ORACLE EXTRA_SRCS="$ROOT/shim/generated/core_api.cpp $ROOT/shim/generated/core_ifaces.cpp $PYCORE" \
    EXTRA_LINK="/DEF:$(w "$ROOT/shim/generated/core_api.def")" \
    "$ROOT/tools/build_msvc2022.sh" | grep -v '^ok '
else
OUT="$OUT/core" DLLNAME=MoMCore.dll ORACLE=$ORACLE EXTRA_SRCS="$ROOT/shim/generated/core_api.cpp $ROOT/shim/generated/core_ifaces.cpp $PYCORE" \
  EXTRA_LINK="/DEF:$(w "$ROOT/shim/generated/core_api.def")" \
  "$ROOT/tools/build_vc71.sh" release "$@" | grep -v '^ok '
fi
cp "$OUT/core/MoMCore.dll" "$OUT/MoMCore.dll"
fi

echo "== shim (CvGameCoreDLL.dll)"
mkdir -p "$OUT/obj"
cd "$ROOT/shim"
CFLAGS=(/nologo /MD /O2 /W3 /EHsc /DWIN32 /D_WINDOWS /DNDEBUG /I"$(w "$VC71/include")" /I"$(w "$PSDK/Include")")
for src in ShimMain.cpp ShimXlate.cpp generated/forwarders.cpp; do
  obj="$OUT/obj/$(basename "${src%.cpp}").obj"
  "$WINE" "$VC71/bin/cl.exe" "${CFLAGS[@]}" /c /Fo"$(w "$obj")" "$src" > "$obj.log" 2>&1 || { cat "$obj.log"; exit 1; }
done
# Interface wrappers include the game headers, from a private copy in which DllExport is empty: the shim
# must export only its generated stubs, never inline header code compiled as dllexport (that would collide
# with the stubs' names and bypass the core).
HDR="$OUT/hdr"; rm -rf "$HDR"; mkdir -p "$HDR"
cp "$ROOT/Dev Source/"*.h "$ROOT/Dev Source/"*.inl "$HDR/" 2>/dev/null || true
sed -i 's|^#define DllExport[[:space:]]*__declspec([[:space:]]*dllexport[[:space:]]*)|#define DllExport /* shim: not exported */|' "$HDR/CvGameCoreDLL.h"
grep -q 'shim: not exported' "$HDR/CvGameCoreDLL.h" || { echo "failed to neutralize DllExport"; exit 1; }
# The shim's own copies of the value classes (part 1b) are renamed so the export stubs keep their names.
NATIVE_RENAMES=(); for c in CvTalkingHeadMessage CvWBData CvGlobeLayerData CvPlotIndicatorData CvFlyoutMenuData; do
  NATIVE_RENAMES+=(/D$c=ShimN_$c); done
"$WINE" "$VC71/bin/cl.exe" /nologo /MD /O2 /W3 /GR /Gy /EHsc /DWIN32 /D_WINDOWS /D_USRDLL /DCVGAMECOREDLL_EXPORTS \
  /DNDEBUG /DFINAL_RELEASE /I"$(w "$ROOT/sdk/Boost-1.32.0/include")" /I"$(w "$ROOT/sdk/Python24/include")" \
  /I"$(w "$VC71/include")" /I"$(w "$PSDK/Include")" /I"$(w "$HDR")" "${NATIVE_RENAMES[@]}" \
  /c /Fo"$(w "$OUT/obj/ifaces.obj")" generated/ifaces.cpp > "$OUT/obj/ifaces.log" 2>&1 || { cat "$OUT/obj/ifaces.log"; exit 1; }
# String marshalling helpers (Phase 4.2): need CvString.h, so compiled like the interface wrappers.
"$WINE" "$VC71/bin/cl.exe" /nologo /MD /O2 /W3 /GR /Gy /EHsc /DWIN32 /D_WINDOWS /D_USRDLL /DCVGAMECOREDLL_EXPORTS \
  /DNDEBUG /DFINAL_RELEASE /I"$(w "$ROOT/sdk/Boost-1.32.0/include")" /I"$(w "$ROOT/sdk/Python24/include")" \
  /I"$(w "$VC71/include")" /I"$(w "$PSDK/Include")" /I"$(w "$HDR")" /I. \
  /c /Fo"$(w "$OUT/obj/ShimStr.obj")" ShimStr.cpp > "$OUT/obj/ShimStr.log" 2>&1 || { cat "$OUT/obj/ShimStr.log"; exit 1; }
# Part 1b: shim-native value classes and the shim side of serialized containers. CvTalkingHeadMessage's own
# implementation is compiled here too (minus getExpireTurn, which needs the game; the exe never calls it).
python3 -I - "$ROOT/Dev Source/CvTalkingHeadMessage.cpp" "$OUT/obj/ShimTHM.cpp" <<'PYEOF'
import re, sys
s = open(sys.argv[1]).read()
# getExpireTurn needs the game; read/write use the core's stream adapter (Phase 4.3). The shim needs none of them.
for sig in (r"\nint CvTalkingHeadMessage::getExpireTurn\(\)\s*\{", r"\nvoid CvTalkingHeadMessage::read\([^)]*\)\s*\{",
            r"\nvoid CvTalkingHeadMessage::write\([^)]*\)\s*const\s*\{"):
    m = re.search(sig, s)
    assert m, sig
    i, depth = m.end(), 1
    while depth:
        depth += {"{": 1, "}": -1}.get(s[i], 0); i += 1
    s = s[:m.start()] + "\n// (removed: core only, tools/build_shim.sh)\n" + s[i:]
open(sys.argv[2], "w").write(s)
PYEOF
# Renamed in these files: the shim's copies must not take the exported names (the stubs own those).
for src in ShimValues.cpp generated/sercalls.cpp "$OUT/obj/ShimTHM.cpp"; do
  obj="$OUT/obj/$(basename "${src%.cpp}").obj"
  case "$src" in /*) src="$(w "$src")";; esac
  "$WINE" "$VC71/bin/cl.exe" /nologo /MD /O2 /W3 /GR /Gy /EHsc /DWIN32 /D_WINDOWS /D_USRDLL /DCVGAMECOREDLL_EXPORTS \
    /DNDEBUG /DFINAL_RELEASE /I"$(w "$ROOT/sdk/Boost-1.32.0/include")" /I"$(w "$ROOT/sdk/Python24/include")" \
    /I"$(w "$VC71/include")" /I"$(w "$PSDK/Include")" /I"$(w "$HDR")" /I. "${NATIVE_RENAMES[@]}" \
    /c /Fo"$(w "$obj")" "$src" > "$obj.log" 2>&1 || { cat "$obj.log"; exit 1; }
done
# Python stand-ins (Phase 3b.4): the core's original binding files compiled against generated stand-ins, by
# tools/build_pybind.sh (from the committed shim/pybind/generated; PYGEN=1 regenerates first, which needs a
# core rebuild too). SKIP_PYBIND=1 reuses its objects.
if [ "${SKIP_PYBIND:-0}" != 1 ]; then
  SKIP_GEN=$([ "${PYGEN:-0}" = 1 ] && echo 0 || echo 1) OUT="$ROOT/build/pybind" "$ROOT/tools/build_pybind.sh" \
    || { echo "Python stand-ins failed to build"; exit 1; }
fi
PYOBJS=(); for o in "$ROOT"/build/pybind/obj/*.obj; do [ "$(basename "$o")" = core_py.obj ] || PYOBJS+=("$(w "$o")"); done
[ ${#PYOBJS[@]} -ge 34 ] || { echo "Python stand-in objects missing (run without SKIP_PYBIND)"; exit 1; }
cd "$ROOT/shim"
# The stubs need symbol names only an assembler can produce (see tools/gen_shim.py). The toolkit has no
# assembler, so clang's integrated assembler writes the COFF object; the VC7.1 linker links it.
${CLANG:-clang-18} --target=i686-pc-windows-msvc -c -o "$OUT/obj/stubs.obj" generated/stubs.s
"$WINE" "$VC71/bin/link.exe" /nologo /DLL /SUBSYSTEM:WINDOWS /LARGEADDRESSAWARE /OPT:REF /INCREMENTAL:NO \
  /MAP:"$(w "$OUT/CvGameCoreDLL.map")" @"$(w "$ROOT/shim/generated/exports.rsp")" /out:"$(w "$OUT/CvGameCoreDLL.dll")" \
  /LIBPATH:"$(w "$VC71/lib")" /LIBPATH:"$(w "$PSDK/Lib")" /LIBPATH:"$(w "$ROOT/sdk/Python24/libs")" \
  /LIBPATH:"$(w "$ROOT/sdk/Boost-1.32.0/libs")" \
  "$(w "$OUT/obj/ShimMain.obj")" "$(w "$OUT/obj/ShimXlate.obj")" "$(w "$OUT/obj/forwarders.obj")" "$(w "$OUT/obj/ifaces.obj")" \
  "$(w "$OUT/obj/stubs.obj")" "$(w "$OUT/obj/ShimStr.obj")" "$(w "$OUT/obj/ShimValues.obj")" "$(w "$OUT/obj/sercalls.obj")" "$(w "$OUT/obj/ShimTHM.obj")" "${PYOBJS[@]}" boost_python-vc71-mt-1_32.lib python24.lib kernel32.lib user32.lib \
  > "$OUT/shim_link.log" 2>&1 || { cat "$OUT/shim_link.log"; exit 1; }
grep -iE 'warning|error' "$OUT/shim_link.log" | grep -v LNK4197 | head -20 || true
ls -la "$OUT/CvGameCoreDLL.dll" "$OUT/MoMCore.dll"
echo "== static ABI check"
python3 -I "$ROOT/tools/check_shim_abi.py" "$OUT/CvGameCoreDLL.dll" "$OUT/MoMCore.dll" "$ROOT/shim/generated" "$OUT/CvGameCoreDLL.map"
