#!/usr/bin/env bash
# Phase 3b.4: compile the Python stand-ins (tools/gen_pybind.py), shim side and core side.
#
#   tools/build_pybind.sh          generate, then compile to objects in build/pybind/
#
# Shim side: the ORIGINAL binding files (Dev Source/Cy*Interface*.cpp, CvDLLPython.cpp) are copied next
# to the generated replacement headers, so `#include "CyUnit.h"` finds the stand-in, and compiled with
# VC7.1 + Boost.Python 1.32, plus pybind.cpp (the stand-in bodies). If this compiles, every name the
# bindings use exists in the stand-ins with the exact signature they expect.
# Core side: core_py.cpp (the entry points) against the real headers.
# Step A only compiles; nothing is linked into the DLLs yet.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
VC71=${VC71:-/home/claude/toolchain/vc71}
PSDK=${PSDK:-/home/claude/toolchain/psdk}
WINE=${WINE:-/opt/wine-stable/bin/wine}
export WINEPREFIX=${WINEPREFIX:-/home/claude/toolchain/wineprefix}
export WINEDEBUG=-all
SRC="$ROOT/Dev Source"
GEN="$ROOT/shim/pybind/generated"
OUT=${OUT:-$ROOT/build/pybind}
w() { printf 'Z:%s' "${1//\//\\}"; }
cl() { "$WINE" "$VC71/bin/cl.exe" "$@"; }

[ "${SKIP_GEN:-0}" = 1 ] || python3 -I "$ROOT/tools/gen_pybind.py"

rm -rf "$OUT/src"; mkdir -p "$OUT/src" "$OUT/obj"
cp "$GEN"/hdr/*.h "$GEN/ShimPy.h" "$GEN/pybind.cpp" "$ROOT/shim/pybind/manual.cpp" "$ROOT/shim/pybind/exetypes.cpp" "$ROOT/shim/pybind/ShimPyManual.h" "$OUT/src/"
cp "$SRC"/Cy*Interface*.cpp "$OUT/src/"
# DLLPublishToPython is an export of the shim already (a stub); the shim's copy is called from it later.
sed -e 's/^DllExport void DLLPublishToPython()/void shimPyPublish()/' "$SRC/CvDLLPython.cpp" > "$OUT/src/CvDLLPython.cpp"
grep -q 'void shimPyPublish()' "$OUT/src/CvDLLPython.cpp" || { echo "failed to rename DLLPublishToPython"; exit 1; }

FLAGS=(/nologo /GR /Gy /W3 /EHsc /MD /O2 /DWIN32 /D_WINDOWS /D_USRDLL /DNDEBUG /DFINAL_RELEASE
       /I"$(w "$OUT/src")" /I"$(w "$SRC")"
       /I"$(w "$ROOT/sdk/Boost-1.32.0/include")" /I"$(w "$ROOT/sdk/Python24/include")"
       /I"$(w "$VC71/include")" /I"$(w "$PSDK/Include")")
fail=0
cd "$OUT/src"
for f in *.cpp; do
  o="$OUT/obj/${f%.cpp}.obj"
  if ! cl "${FLAGS[@]}" /c /Fo"$(w "$o")" "$f" > "$o.log" 2>&1; then
    echo "FAIL shim $f"; grep -E "error" "$o.log" | head -8; fail=1
  fi
done
echo "== shim side: $(ls "$OUT"/obj/*.obj 2>/dev/null | grep -v core_py | wc -l) objects"
# Link check: every stand-in method the bindings reference must be defined (no unresolved externals).
if [ $fail = 0 ]; then
  objs=(); for o in "$OUT"/obj/*.obj; do [ "$(basename "$o")" = core_py.obj ] || objs+=("$(w "$o")"); done
  "$WINE" "$VC71/bin/link.exe" /nologo /DLL /NOENTRY /out:"$(w "$OUT/linkcheck.dll")" \
       /LIBPATH:"$(w "$VC71/lib")" /LIBPATH:"$(w "$PSDK/Lib")" /LIBPATH:"$(w "$ROOT/sdk/Python24/libs")" \
       /LIBPATH:"$(w "$ROOT/sdk/Boost-1.32.0/libs")" boost_python-vc71-mt-1_32.lib user32.lib kernel32.lib \
       /FORCE:UNRESOLVED "${objs[@]}" > "$OUT/linkcheck.log" 2>&1 || true
  # Unresolved is fine only for the methods the shim's exports provide (shim/pybind/generated/via_export.txt).
  bad=$(grep -oE 'unresolved external symbol "[^"]*" \(([^)]*)\)' "$OUT/linkcheck.log" | sed -E 's/.*\((.*)\)/\1/' \
        | sort -u | grep -vxF -f "$GEN/via_export.txt" || true)
  if [ -z "$bad" ] && grep -q "linkcheck.dll" <(ls "$OUT"); then
    echo "ok   shim side links (unresolved only: $(wc -l < "$GEN/via_export.txt") method(s) provided by the shim's exports)"
  else
    echo "FAIL shim link check"; echo "$bad" | head -10; grep -E "error" "$OUT/linkcheck.log" | grep -v LNK2019 | head -5; fail=1
  fi
fi

cd "$SRC"
o="$OUT/obj/core_py.obj"
if ! cl /nologo /GR /Gy /W3 /EHsc /Gd /DWIN32 /D_WINDOWS /D_USRDLL /DCVGAMECOREDLL_EXPORTS /MD /O2 /DNDEBUG \
     /DFINAL_RELEASE /I"$(w "$ROOT/sdk/Boost-1.32.0/include")" /I"$(w "$ROOT/sdk/Python24/include")" \
     /I"$(w "$VC71/include")" /I"$(w "$PSDK/Include")" /I"$(w "$SRC")" /c /Fo"$(w "$o")" "$(w "$GEN/core_py.cpp")" \
     > "$o.log" 2>&1; then
  echo "FAIL core core_py.cpp"; grep -E "error" "$o.log" | head -12; fail=1
else
  echo "== core side: core_py.obj"
fi
exit $fail
