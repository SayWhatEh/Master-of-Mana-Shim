#!/usr/bin/env python3
"""Static ABI check of a built shim against its core.

  python3 -I tools/check_shim_abi.py <shim CvGameCoreDLL.dll> <MoMCore.dll> <shim/generated> <shim .map>

Checks:
  1. The shim exports exactly the manifest names (shim/generated/exports.rsp).
  2. The core exports momcore_<i> for every FWD entry, and the mangled name for every RAW entry.
  3. Stack cleanup. thiscall functions pop their own arguments with `ret N`. For each FWD export, N in the
     shim's forwarder (found through the generated table g_shimFwd, whose address comes from the map)
     must equal N in the original member function in the core (its mangled export). A wrong parameter
     count or size shows up as a mismatch. cdecl functions return with plain `ret` on both sides.
"""
import os, re, struct, subprocess, sys
from bisect import bisect_right


def exports(path):
    t = subprocess.run(["llvm-objdump", "-p", path], capture_output=True, text=True).stdout
    base = int(re.search(r"ImageBase\s+([0-9a-fA-F]+)", t).group(1), 16)
    ex = {}
    for l in t.split("Export Table:", 1)[1].splitlines():
        p = l.split()
        if len(p) == 3 and p[0].isdigit():
            ex[p[2]] = base + int(p[1], 16)
    return base, ex


def disasm(path):
    out = subprocess.run(["llvm-objdump", "-d", "--no-show-raw-insn", "-M", "intel", "--section=.text", path],
                         capture_output=True, text=True).stdout
    ins = {}
    for m in re.finditer(r"^[ \t]*([0-9a-f]+):[ \t]+(\S+)[ \t]*(.*)$", out, re.M):
        ins[int(m.group(1), 16)] = (m.group(2), m.group(3).strip())
    return ins, sorted(ins)


def first_ret(ins, addrs, start, limit=20000):
    """Pop count of the first ret reached walking forward from start in straight-line order.
    An unconditional direct `jmp` (thunk or tail call into shared code) is followed: the code it reaches
    returns on behalf of this function. Returns (n, None), ('tail', None) for an indirect tail jump
    (through a pointer, target unknown statically), or (None, reason)."""
    a = start
    for _hop in range(8):
        i = bisect_right(addrs, a) - 1
        if i < 0 or addrs[i] != a:
            return None, "no instruction at address"
        nxt = None
        for k in range(i, min(i + limit, len(addrs))):
            mn, op = ins[addrs[k]]
            if mn == "ret":
                return (int(op, 0) if op else 0), None
            if mn == "jmp":
                t = re.match(r"(0x[0-9a-f]+)", op)
                if t:
                    nxt = int(t.group(1), 16)
                    break
                return "tail", None
            if mn == "int3":
                break
        if nxt is None:
            return None, "no ret found"
        a = nxt
    return None, "too many jumps"


def pe_reader(path, base):
    raw = open(path, "rb").read()
    pe = struct.unpack_from("<I", raw, 0x3c)[0]
    nsec = struct.unpack_from("<H", raw, pe + 6)[0]
    opt = struct.unpack_from("<H", raw, pe + 20)[0]

    def read_u32s(va, count):
        rva = va - base
        for k in range(nsec):
            o = pe + 24 + opt + 40 * k
            vsz, vaddr, rsz, roff = struct.unpack_from("<IIII", raw, o + 8)
            if vaddr <= rva < vaddr + max(vsz, rsz):
                return struct.unpack_from(f"<{count}I", raw, roff + (rva - vaddr))
        raise ValueError(f"VA {va:#x} not in any section")
    return read_u32s


def undname(mangled):
    return subprocess.run(["llvm-undname", mangled], capture_output=True, text=True).stdout


def byval_strings(mangled):
    """Number of CvString/CvWString parameters passed by value (from llvm-undname)."""
    out = undname(mangled)
    m = re.search(r"\((.*)\)", out)
    if not m:
        return 0
    return sum(1 for p in m.group(1).split(",") if re.fullmatch(r"\s*class CvW?String\s*", p))


def main(argv):
    if len(argv) < 5:
        print(__doc__); return 2
    shim, core, gen, mapf = argv[1:5]
    manifest_names = [l.strip()[len("/EXPORT:"):] for l in open(os.path.join(gen, "exports.rsp")) if l.strip()]
    inc = open(os.path.join(gen, "symbols.inc")).read()
    head, tail = inc.split("g_coreEntries", 1)
    names = re.findall(r'^\t"([^"]+)",$', head, re.M)
    entries = re.findall(r'^\t(NULL|"[^"]+"),$', tail, re.M)
    assert len(names) == len(entries) == len(manifest_names), (len(names), len(entries), len(manifest_names))

    sbase, sex = exports(shim)
    cbase, cex = exports(core)
    ok = True
    if set(sex) != set(manifest_names):
        print(f"FAIL exports: shim has {len(sex)}, manifest {len(manifest_names)}"); ok = False
    else:
        print(f"ok   shim exports == manifest ({len(sex)})")

    fwd = [(i, n, e.strip('"')) for i, (n, e) in enumerate(zip(names, entries)) if e != "NULL"]
    missing = [e for _, _, e in fwd if e not in cex]
    raw_missing = [n for n, e in zip(names, entries) if e == "NULL" and n not in cex]
    if missing or raw_missing:
        print(f"FAIL core lacks {len(missing)} momcore entries and {len(raw_missing)} raw exports"); ok = False
    else:
        print(f"ok   core has all {len(fwd)} entries for forwarders/thunks and all {len(names) - len(fwd)} raw exports")

    m = re.search(r"\s_g_shimFwd\s+([0-9a-f]{8})\s", open(mapf, errors="replace").read())
    if not m:
        print("FAIL _g_shimFwd not found in the map"); return 1
    table = pe_reader(shim, sbase)(int(m.group(1), 16), len(names))
    if any(table[i] == 0 for i, _, _ in fwd) or any(table[i] != 0 for i, e in enumerate(entries) if e == "NULL"):
        print("FAIL g_shimFwd doesn't match symbols.inc"); ok = False

    sins, saddrs = disasm(shim)
    cins, caddrs = disasm(core)
    # A core from a newer compiler links its own CRT; the VC7.1 core imports msvcr71.dll.
    imports = subprocess.run(["llvm-objdump", "-p", core], capture_output=True, text=True).stdout.lower()
    modern = "msvcr71.dll" not in imports
    mism, checked, unk = [], 0, []
    for i, n, e in fwd:
        sret, err = first_ret(sins, saddrs, table[i])
        if sret is None:
            unk.append((i, n, "shim: " + err)); continue
        if sret == "tail" and not e.startswith("momcore_"):
            unk.append((i, n, "thunk: tail-jumps to the core export, stack untouched")); continue
        if sret == "tail":
            sret = 0   # forwarder tail-jumps into the cdecl core entry: it pops nothing itself
        if n not in cex:
            # EXE_LAYOUT=1 cores: getters of exe-layout fields return copies, so their mangled name changed. The
            # shim calls momcore_<i>, never this export, so there is nothing to compare against.
            unk.append((i, n, "core export renamed (EXE_LAYOUT)")); continue
        if "__cdecl" in undname(n):
            # The mangled name says it: the caller cleans up, whatever the core's code looks like (a newer compiler's
            # exception funclets can put another `ret N` first in a linear scan).
            checked += 1
            if sret != 0:
                mism.append((i, n, sret, 0))
            continue
        cret, err = first_ret(cins, caddrs, cex[n])
        if cret is None or cret == "tail":
            unk.append((i, n, "core: " + (err or "tail jump"))); continue
        checked += 1
        if modern and isinstance(cret, int):
            # The reference is the core's own export, which a newer compiler pops with its own string sizes
            # (24 bytes, VC7.1: 28) for strings passed by value. The shim must pop what the exe pushed.
            cret += 4 * byval_strings(n)
        if sret != cret:
            mism.append((i, n, sret, cret))
    status = "ok  " if not mism and not unk else ("FAIL" if mism else "warn")
    print(f"{status} stack cleanup: {checked} checked, {len(mism)} mismatches, {len(unk)} not checkable")
    for i, n, a, b in mism[:30]:
        print(f"     #{i} shim ret {a} vs core ret {b}  {n}")
    for i, n, why in unk[:15]:
        print(f"     ? #{i} {why}  {n}")
    return 0 if ok and not mism else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
