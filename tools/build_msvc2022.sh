#!/usr/bin/env bash
# Phase 4.3: compile the core (Dev Source) with MSVC 2022 under wine (toolchain: docs/TOOLCHAIN.md).
#
#   tools/build_msvc2022.sh [-j N]
#
# Environment:
#   OUT          output dir (default build/msvc2022[-oracle])
#   ORACLE=1     the per-turn oracle log (as tools/build_vc71.sh)
#   KEEP_GOING=1 compile every file even after failures, then list all errors (census mode)
#   CENSUS=1     compile only (no link); with KEEP_GOING, the error census for docs/FINDINGS.md
#   EXTRA_SRCS, EXTRA_LINK, DLLNAME   as tools/build_vc71.sh
#
# The core links its own static CRT (/MT): nothing outside the mod folder. Memory that can cross to the exe
# uses the exe's allocators (Dev Source/ExeLayout.*, Phase 4.2); EXE_LAYOUT is 1 for this compiler.
set -euo pipefail
JOBS=$(nproc)
while [ $# -gt 0 ]; do case "$1" in -j) JOBS=$2; shift 2;; *) echo "unknown arg $1" >&2; exit 2;; esac; done

ROOT=$(cd "$(dirname "$0")/.." && pwd)
M=${MSVC2022:-/home/claude/toolchain/msvc2022}
V=$(ls -d "$M"/VC/Tools/MSVC/* | tail -1); K="$M/Windows Kits/10"; KV=$(ls "$K/Include" | tail -1)
WINE=${WINE:-/opt/wine-stable/bin/wine}
export WINEPREFIX=${WINEPREFIX:-/home/claude/toolchain/wineprefix} WINEDEBUG=-all
SRC=${SRC:-$ROOT/Dev Source}
ORACLE=${ORACLE:-0}
SUFFIX=""; [ "$ORACLE" = 1 ] && SUFFIX="-oracle"
OUT=${OUT:-$ROOT/build/msvc2022$SUFFIX}
DLLNAME=${DLLNAME:-CvGameCoreDLL.dll}
SDK=$ROOT/sdk
KEEP_GOING=${KEEP_GOING:-0}

w() { printf 'Z:%s' "${1//\//\\}"; }
export INCLUDE="$(w "$V/include");$(w "$K/Include/$KV/ucrt");$(w "$K/Include/$KV/um");$(w "$K/Include/$KV/shared")"
export LIB="$(w "$V/lib/x86");$(w "$K/Lib/$KV/ucrt/x86");$(w "$K/Lib/$KV/um/x86")"
export WINEPATH="$(w "$V/bin/Hostx64/x64")"
CL="$V/bin/Hostx64/x86/cl.exe"

# Same game-relevant settings as the re-baselined VC7.1 build (Phase 4.1): SSE2, precise floating point.
# /Zc:wchar_t-: wchar is unsigned short, as in VC7.1 and the exe's headers. /permissive: 2003-era templates.
GLOBAL_CFLAGS=(/nologo /GR /Gy /W3 /EHsc /Gd /arch:SSE2 /fp:precise /Zc:wchar_t- /Zc:forScope- /permissive /std:c++14
  /DWIN32 /D_WINDOWS /D_USRDLL /DCVGAMECOREDLL_EXPORTS /D_CRT_SECURE_NO_WARNINGS /D_SCL_SECURE_NO_WARNINGS
  /D_CRT_NON_CONFORMING_SWPRINTFS /D_SILENCE_STDEXT_HASH_DEPRECATION_WARNINGS /wd4996 /we4172)
CFLAGS=(/MT /O2 /Oy /Oi /DNDEBUG /DFINAL_RELEASE)
if [ "$ORACLE" = 1 ]; then
  TAG=${ORACLE_TAG:-msvc2022-$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo nogit)}
  CFLAGS+=(/DORACLE_LOG "/DORACLE_BUILD_TAG_RAW=${TAG//[^A-Za-z0-9_]/_}")
  # PATH_COMPARE=1: also run the core path finder next to every exe unit path search (Oracle\pathcmp.log; slow)
  [ "${PATH_COMPARE:-0}" = 1 ] && CFLAGS+=(/DPATH_COMPARE)
  # AIWAR_TRACE=1: turn on the mod's AI war/invasion OOS-log traces into Oracle\aiwar.log (FINDINGS "AI: idle invasion stacks")
  [ "${AIWAR_TRACE:-0}" = 1 ] && CFLAGS+=(/DAIWAR_TRACE)
fi
INCS=(/I"$(w "$SDK/Boost-1.32.0/include")" /I"$(w "$SDK/Python24/include")")
PCH=$(w "$OUT/CvGameCoreDLL.pch")

mkdir -p "$OUT"
cd "$SRC"
cl() { "$WINE" "$CL" "$@"; }

echo "== [msvc2022] precompiled header"
cl "${GLOBAL_CFLAGS[@]}" "${CFLAGS[@]}" "${INCS[@]}" /Fp"$PCH" /YcCvGameCoreDLL.h \
   /Fo"$(w "$OUT/_precompile.obj")" /c _precompile.cpp > "$OUT/_precompile.log" 2>&1 \
   || { grep -E " error | fatal " "$OUT/_precompile.log" | head -40; exit 1; }

# Sources as tools/build_vc71.sh (*.cpp minus _precompile.cpp and CvTextScreens.cpp), minus SKIP_SRCS.
mapfile -t SOURCES < <(ls *.cpp | grep -v '^_precompile\.cpp$' | grep -v '^CvTextScreens\.cpp$' \
  | grep -v -x -F -f <(printf '%s\n' ${SKIP_SRCS:-} "") | sort)
echo "== [msvc2022] compiling ${#SOURCES[@]} files with $JOBS jobs"
export -f cl w; export WINE CL OUT PCH KEEP_GOING
printf '%s\n' "${SOURCES[@]}" | xargs -P "$JOBS" -I{} bash -c '
  f="{}"; o="$OUT/${f%.cpp}.obj"
  if cl '"$(printf '%q ' "${GLOBAL_CFLAGS[@]}" "${CFLAGS[@]}" "${INCS[@]}")"' /Fp"$PCH" /YuCvGameCoreDLL.h \
        /Fo"$(w "$o")" /c "$f" > "$o.log" 2>&1; then echo "ok   $f"; else echo "FAIL $f"; rm -f "$o"; [ "$KEEP_GOING" = 1 ] || exit 255; fi'
nfail=0; for f in "${SOURCES[@]}"; do [ -f "$OUT/${f%.cpp}.obj" ] || nfail=$((nfail + 1)); done
if [ "$nfail" != 0 ]; then
  echo "$nfail files failed"
  exit 1
fi
[ "${CENSUS:-0}" = 1 ] && { echo "census: all files compile"; exit 0; }

OBJS=("$(w "$OUT/_precompile.obj")")
for f in "${SOURCES[@]}"; do OBJS+=("$(w "$OUT/${f%.cpp}.obj")"); done
for x in ${EXTRA_SRCS:-}; do
  o="$OUT/extra_$(basename "${x%.cpp}").obj"
  echo "== [msvc2022] extra source $(basename "$x")"
  cl "${GLOBAL_CFLAGS[@]}" "${CFLAGS[@]}" "${INCS[@]}" /I"$(w "$SRC")" /Fo"$(w "$o")" /c "$(w "$x")" \
     > "$o.log" 2>&1 || { grep -E " error | fatal " "$o.log" | head -40; exit 1; }
  OBJS+=("$(w "$o")")
done
echo "== [msvc2022] linking"
"$WINE" "$V/bin/Hostx64/x86/link.exe" /out:"$(w "$OUT/$DLLNAME")" /DLL /NOLOGO /SUBSYSTEM:WINDOWS \
   /LARGEADDRESSAWARE /OPT:REF /OPT:ICF /MAP:"$(w "$OUT/${DLLNAME%.dll}.map")" \
   /LIBPATH:"$(w "$SDK/Python24/libs")" python24.lib winmm.lib user32.lib ${EXTRA_LINK:-} "${OBJS[@]}" \
   > "$OUT/link.log" 2>&1 || { grep -iE "error|unresolved" "$OUT/link.log" | head -60; exit 1; }
ls -la "$OUT/$DLLNAME"
