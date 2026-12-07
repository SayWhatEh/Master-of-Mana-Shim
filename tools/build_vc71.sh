#!/usr/bin/env bash
# Build Dev Source with the VC++ 2003 toolkit under wine, using the same flags as Dev Source/Makefile.
#
#   tools/build_vc71.sh [release|debug] [-j N]
#
# Environment (defaults match the setup in docs/TOOLCHAIN.md):
#   VC71      VC++ Toolkit 2003 root (bin/, include/, lib/ incl. msvcrt.lib + msvcprt.lib)
#   PSDK      Platform SDK (Server 2003 SP1) root with Include/ and Lib/
#   WINE      wine binary (WineHQ build; Ubuntu's wine 9 package lacks wine-preloader and crashes)
#   WINEPREFIX  32-bit-capable prefix
#   SRC       source dir (default: Dev Source)   OUT  output dir (default: build/<config>[-oracle])
#   DLLNAME   output file name (default CvGameCoreDLL.dll; MoMCore.dll for the core behind the shim)
#   EXTRA_SRCS  extra .cpp files (absolute paths) compiled into the DLL, without the PCH
#   EXTRA_LINK  extra linker arguments, e.g. /DEF:<wine path>
#   ORACLE=1  compile in the per-turn oracle log (DESIGN.md §8); ORACLE_TAG names the build in the log
set -euo pipefail

CONFIG=${1:-release}; shift || true
JOBS=$(nproc)
while [ $# -gt 0 ]; do case "$1" in -j) JOBS=$2; shift 2;; *) echo "unknown arg $1" >&2; exit 2;; esac; done

ROOT=$(cd "$(dirname "$0")/.." && pwd)
VC71=${VC71:-/home/claude/toolchain/vc71}
PSDK=${PSDK:-/home/claude/toolchain/psdk}
WINE=${WINE:-/opt/wine-stable/bin/wine}
export WINEPREFIX=${WINEPREFIX:-/home/claude/toolchain/wineprefix}
export WINEDEBUG=-all
SRC=${SRC:-$ROOT/Dev Source}
ORACLE=${ORACLE:-0}
SUFFIX=""; [ "$ORACLE" = 1 ] && SUFFIX="-oracle"
OUT=${OUT:-$ROOT/build/$CONFIG$SUFFIX}
DLLNAME=${DLLNAME:-CvGameCoreDLL.dll}
SDK=$ROOT/sdk

w() { printf 'Z:%s' "${1//\//\\}"; }   # unix path -> wine path

# Phase 4.1: SSE2 floating point, so game rules that use floats give the same bits with VC7.1 and MSVC 2022
# (with Dev Source/DetMath.cpp for pow/sqrt/atan2). ARCH= (empty) restores the original x87 build.
ARCH=${ARCH-/arch:SSE2}
GLOBAL_CFLAGS=(/nologo /GR /Gy /W3 /EHsc /Gd /DWIN32 /D_WINDOWS /D_USRDLL /DCVGAMECOREDLL_EXPORTS $ARCH)
case "$CONFIG" in
  release) CFLAGS=(/MD /O2 /Oy /Oi /G7 /DNDEBUG /DFINAL_RELEASE);
           LDFLAGS=(/INCREMENTAL:NO /OPT:REF /OPT:ICF);;
  debug)   CFLAGS=(/MD /Zi /Od /D_DEBUG /RTC1);
           LDFLAGS=(/INCREMENTAL:NO /DEBUG);;
  *) echo "config must be release or debug" >&2; exit 2;;
esac
# Phase 4.2 part 2: EXE_LAYOUT=1 builds the core with the VC7.1-layout replicas for exe-visible fields
# (Dev Source/ExeLayout.h), to test them against the exe before a modern compiler makes them mandatory.
EXE_LAYOUT=${EXE_LAYOUT:-0}
# /we4172: a getter returning a reference to a replica copy (a temporary) must not compile.
[ "$EXE_LAYOUT" = 1 ] && GLOBAL_CFLAGS+=(/DEXE_LAYOUT=1 /we4172)
if [ "$ORACLE" = 1 ]; then
  TAG=${ORACLE_TAG:-vc71-$CONFIG$([ "$EXE_LAYOUT" = 1 ] && echo -exel)-$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo nogit)}
  CFLAGS+=(/DORACLE_LOG "/DORACLE_BUILD_TAG_RAW=${TAG//[^A-Za-z0-9_]/_}")
fi
INCS=(/I"$(w "$SDK/Boost-1.32.0/include")" /I"$(w "$SDK/Python24/include")"
      /I"$(w "$VC71/include")" /I"$(w "$PSDK/Include")")
PCH=$(w "$OUT/CvGameCoreDLL.pch")

mkdir -p "$OUT"
cd "$SRC"   # cl resolves relative includes against the source file's dir anyway; keep cwd = SRC

cl() { "$WINE" "$VC71/bin/cl.exe" "$@"; }

echo "== [$CONFIG] precompiled header"
cl "${GLOBAL_CFLAGS[@]}" "${CFLAGS[@]}" "${INCS[@]}" /Fp"$PCH" /YcCvGameCoreDLL.h \
   /Fo"$(w "$OUT/_precompile.obj")" /c _precompile.cpp > "$OUT/_precompile.log" 2>&1 \
   || { cat "$OUT/_precompile.log"; exit 1; }

# Sources = *.cpp in SRC (as in the Makefile), minus _precompile.cpp.
# CvTextScreens is blacklisted in the Makefile: it's compiled from an empty dummy instead.
mapfile -t SOURCES < <(ls *.cpp | grep -v '^_precompile\.cpp$' | grep -v '^CvTextScreens\.cpp$' | sort)
echo "== [$CONFIG] compiling ${#SOURCES[@]} files with $JOBS jobs"

# KEEP_GOING=1: compile every file even after a failure (to see all errors at once), then stop.
KEEP_GOING=${KEEP_GOING:-0}
export -f cl w; export WINE VC71 OUT PCH KEEP_GOING
printf '%s\n' "${SOURCES[@]}" | xargs -P "$JOBS" -I{} bash -c '
  f="{}"; o="$OUT/${f%.cpp}.obj"
  if cl '"$(printf '%q ' "${GLOBAL_CFLAGS[@]}" "${CFLAGS[@]}" "${INCS[@]}")"' /Fp"$PCH" /YuCvGameCoreDLL.h \
        /Fo"$(w "$o")" /c "$f" > "$o.log" 2>&1; then echo "ok   $f"; else echo "FAIL $f"; rm -f "$o"; [ "$KEEP_GOING" = 1 ] || exit 255; fi'

if [ "$KEEP_GOING" = 1 ]; then
  nfail=0; for f in "${SOURCES[@]}"; do [ -f "$OUT/${f%.cpp}.obj" ] || nfail=$((nfail + 1)); done
  [ "$nfail" = 0 ] || { echo "$nfail files failed"; grep -h " error C" "$OUT"/*.obj.log | sort | uniq; exit 1; }
fi
OBJS=("$(w "$OUT/_precompile.obj")")
for f in "${SOURCES[@]}"; do OBJS+=("$(w "$OUT/${f%.cpp}.obj")"); done

# Generated sources live outside SRC (e.g. shim/generated/core_api.cpp). Compile them without the PCH,
# with SRC on the include path.
for x in ${EXTRA_SRCS:-}; do
  o="$OUT/extra_$(basename "${x%.cpp}").obj"
  echo "== [$CONFIG] extra source $(basename "$x")"
  cl "${GLOBAL_CFLAGS[@]}" "${CFLAGS[@]}" "${INCS[@]}" /I"$(w "$SRC")" /Fo"$(w "$o")" /c "$(w "$x")" \
     > "$o.log" 2>&1 || { cat "$o.log"; exit 1; }
  OBJS+=("$(w "$o")")
done

echo "== [$CONFIG] linking"
"$WINE" "$VC71/bin/link.exe" /out:"$(w "$OUT/$DLLNAME")" /DLL /NOLOGO /SUBSYSTEM:WINDOWS \
   /LARGEADDRESSAWARE /TLBID:1 "${LDFLAGS[@]}" /PDB:"$(w "$OUT/${DLLNAME%.dll}.pdb")" /MAP:"$(w "$OUT/${DLLNAME%.dll}.map")" \
   /LIBPATH:"$(w "$SDK/Python24/libs")" /LIBPATH:"$(w "$SDK/Boost-1.32.0/libs")" \
   /LIBPATH:"$(w "$VC71/lib")" /LIBPATH:"$(w "$PSDK/Lib")" \
   boost_python-vc71-mt-1_32.lib winmm.lib user32.lib ${EXTRA_LINK:-} "${OBJS[@]}" > "$OUT/link.log" 2>&1 \
   || { cat "$OUT/link.log"; exit 1; }
grep -iE 'warning|error' "$OUT/link.log" | head -20 || true
ls -la "$OUT/$DLLNAME"
