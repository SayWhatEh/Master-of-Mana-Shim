#!/bin/bash
# Checks the ExeLayout replicas (Dev Source/ExeLayout.h) against VC7.1's own std::basic_string/std::vector:
# objects built by one are read, changed and destroyed by the other, across the small-string boundaries.
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TC="${TOOLCHAIN:-/home/claude/toolchain}"
WINE="${WINE:-/opt/wine-stable/bin/wine}"
export WINEPREFIX="$TC/wineprefix" WINEDEBUG=-all
w() { winepath -w "$1" 2>/dev/null; }
OUT="$(mktemp -d)"
# ExeLayout.cpp without CvGameCoreDLL.h, for the test
sed -e 's|#include "CvGameCoreDLL.h"|#include "ExeLayout.h"|' -e '/CvGameCoreDLLUndefNew.h/d' "$ROOT/Dev Source/ExeLayout.cpp" > "$OUT/ExeLayout.cpp.inc"
cp "$ROOT/Dev Source/ExeLayout.h" "$OUT/"
"$WINE" "$TC/vc71/bin/cl.exe" /nologo /MD /O2 /EHsc /W3 /I"$(w "$OUT")" /I"$(w "$TC/vc71/include")" \
  /I"$(w "$TC/psdk/Include")" /Fe"$(w "$OUT/check.exe")" /Fo"$(w "$OUT/main.obj")" "$(w "$ROOT/tools/exelayout_check/main.cpp")" \
  /link /LIBPATH:"$(w "$TC/vc71/lib")" /LIBPATH:"$(w "$TC/psdk/Lib")" > "$OUT/build.log" 2>&1 || { cat "$OUT/build.log"; exit 1; }
WINEPATH="$(w "$TC/vc71/bin")" "$WINE" "$OUT/check.exe"

# Part 2: the replicas compiled by MSVC 2022 (/MT, as the modern core will be) against VC7.1 code in a /MD DLL.
M=${MSVC2022:-/home/claude/toolchain/msvc2022}; V=$(ls -d "$M"/VC/Tools/MSVC/* | tail -1); K="$M/Windows Kits/10"; KV=$(ls "$K/Include" | tail -1)
cd "$OUT"
"$WINE" "$TC/vc71/bin/cl.exe" /nologo /MD /O2 /EHsc /LD /I"$(w "$TC/vc71/include")" /I"$(w "$TC/psdk/Include")" \
  /Fe"$(w "$OUT/vc71ops.dll")" "$(w "$ROOT/tools/exelayout_check/vc71ops.cpp")" \
  /link /LIBPATH:"$(w "$TC/vc71/lib")" /LIBPATH:"$(w "$TC/psdk/Lib")" > vc71ops.log 2>&1 || { cat vc71ops.log; exit 1; }
INCLUDE="$(w "$V/include");$(w "$K/Include/$KV/ucrt");$(w "$K/Include/$KV/um");$(w "$K/Include/$KV/shared")" \
LIB="$(w "$V/lib/x86");$(w "$K/Lib/$KV/ucrt/x86");$(w "$K/Lib/$KV/um/x86");$(w "$OUT")" WINEPATH="$(w "$V/bin/Hostx64/x64")" \
  "$WINE" "$V/bin/Hostx64/x86/cl.exe" /nologo /O2 /MT /EHsc /Zc:wchar_t- /I"$(w "$OUT")" \
  /Fe"$(w "$OUT/test2022.exe")" "$(w "$ROOT/tools/exelayout_check/test2022.cpp")" > test2022.log 2>&1 || { cat test2022.log; exit 1; }
WINEPATH="$(w "$TC/vc71/bin");$(w "$OUT")" "$WINE" "$OUT/test2022.exe"
