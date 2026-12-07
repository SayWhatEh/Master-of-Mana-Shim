#!/usr/bin/env bash
# Phase 4.1: compile Dev Source/DetMath.cpp with VC7.1 and MSVC 2022 (both /arch:SSE2), run both under wine
# over the same 200,000 inputs (6 functions each), and compare a hash of every result bit. Must print "same".
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
export WINEPREFIX=${WINEPREFIX:-/home/claude/toolchain/wineprefix} WINEDEBUG=-all
W=${WINE:-/opt/wine-stable/bin/wine}; w() { printf 'Z:%s' "${1//\//\\}"; }
V71=${VC71:-/home/claude/toolchain/vc71}; P=${PSDK:-/home/claude/toolchain/psdk}
M=${MSVC2022:-/home/claude/toolchain/msvc2022}; V=$(ls -d "$M"/VC/Tools/MSVC/* | tail -1); K="$M/Windows Kits/10"; KV=$(ls "$K/Include" | tail -1)
T=$(mktemp -d); cd "$T"
cp "$ROOT/Dev Source/DetMath.cpp" "$ROOT/Dev Source/DetMath.h" "$ROOT/tools/detmath_check/main.cpp" .
: > CvGameCoreDLL.h   # DetMath.cpp needs nothing from it
"$W" "$V71/bin/cl.exe" /nologo /O2 /arch:SSE2 /MT /EHsc /I"$(w "$V71/include")" /I"$(w "$P/Include")" main.cpp DetMath.cpp \
  /Fevc71.exe /link /LIBPATH:"$(w "$V71/lib")" /LIBPATH:"$(w "$P/Lib")" > vc71.log 2>&1 || { cat vc71.log; exit 1; }
INCLUDE="$(w "$V/include");$(w "$K/Include/$KV/ucrt");$(w "$K/Include/$KV/um");$(w "$K/Include/$KV/shared")" \
LIB="$(w "$V/lib/x86");$(w "$K/Lib/$KV/ucrt/x86");$(w "$K/Lib/$KV/um/x86")" WINEPATH="$(w "$V/bin/Hostx64/x64")" \
  "$W" "$V/bin/Hostx64/x86/cl.exe" /nologo /O2 /arch:SSE2 /fp:precise /MT /EHsc main.cpp DetMath.cpp /Femsvc2022.exe > msvc.log 2>&1 \
  || { cat msvc.log; exit 1; }
a=$("$W" vc71.exe 2>/dev/null); b=$("$W" msvc2022.exe 2>/dev/null)
echo "VC7.1:     $a"; echo "MSVC 2022: $b"
[ "$a" = "$b" ] && echo same || { echo DIFFERENT; exit 1; }
