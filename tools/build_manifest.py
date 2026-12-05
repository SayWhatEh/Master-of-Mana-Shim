"""Build the ABI manifest: DLL exports the Civ4 exe resolves by name.

Usage: python3 -I build_manifest.py <CvGameCoreDLL.dll> <Civ4BeyondSword.exe> <outdir>
"""
import json, re, subprocess, sys, os, collections

dll, exe, out = sys.argv[1:4]

def exports(path):
    txt = subprocess.run(["llvm-objdump", "-p", path], capture_output=True, text=True).stdout
    sec = txt.split("Export Table:", 1)[1]
    names = []
    for line in sec.splitlines():
        p = line.split()
        if len(p) == 3 and p[0].isdigit():
            names.append(p[2])
    return names

def exe_names(path):
    s = subprocess.run(["strings", "-n", "4", path], capture_output=True, text=True).stdout
    return {l for l in s.splitlines() if l.startswith("?") and "@@" in l}

def undname(names):
    p = subprocess.run(["llvm-undname"], input="\n".join(names), capture_output=True, text=True)
    out = {}
    lines = p.stdout.splitlines()
    i = 0
    # llvm-undname echoes "<mangled>" then "<demangled>" then blank
    while i < len(lines):
        if lines[i] in names_set and i + 1 < len(lines):
            out[lines[i]] = lines[i + 1]
            i += 2
        else:
            i += 1
    return out

exp = exports(dll)
used = sorted(set(exp) & exe_names(exe))
names_set = set(used)
dem = undname(used)

FROZEN = set()
recs = []
for m in used:
    d = dem.get(m, "")
    cls = None
    mm = re.match(r"\?+[0-9_]?[A-Za-z0-9_$?]*?@?([A-Za-z_][A-Za-z0-9_]*)@@", m)
    km = re.search(r"([A-Za-z_][A-Za-z0-9_]*)::(~?[A-Za-z_][A-Za-z0-9_]*|operator.*?)\(", d)
    if km:
        cls, member = km.group(1), km.group(2)
    else:
        member = d
    kind = "function"
    tm = re.match(r"\?\?[0-4]([A-Za-z_][A-Za-z0-9_]*)@", m)
    tname = tm.group(1) if tm else cls
    if m.startswith("??0"): kind = "ctor"; FROZEN.add(tname)
    elif m.startswith("??1"): kind = "dtor"
    elif m.startswith("??4"): kind = "assign"; FROZEN.add(tname)
    elif m.startswith("??_7"): kind = "vftable"
    elif d and "(" not in d: kind = "data"
    if not d:
        d = subprocess.run(["llvm-undname", m], capture_output=True, text=True).stdout.strip().splitlines()[-1]
    recs.append({
        "mangled": m,
        "demangled": d,
        "class": cls,
        "member": member,
        "kind": kind,
        "virtual": "virtual" in d,
        "static": " static " in d,
        "touches_stl": "std@@" in m,
        "touches_cvstring": bool(re.search(r"CvW?String@@", m)),
    })

os.makedirs(out, exist_ok=True)
with open(os.path.join(out, "exe_imports.json"), "w") as f:
    json.dump({"dll_exports": len(exp), "used_by_exe": len(used),
               "exe_constructed_types": sorted(c for c in FROZEN if c),
               "symbols": recs}, f, indent=1)

by = collections.Counter(r["class"] or "<free>" for r in recs)
with open(os.path.join(out, "SUMMARY.md"), "w") as f:
    f.write("# Exe -> DLL ABI surface\n\n")
    f.write(f"- DLL exports: {len(exp)}\n- Resolved by the exe: {len(used)}\n")
    f.write(f"- Touching VC7.1 STL: {sum(r['touches_stl'] for r in recs)}\n")
    f.write(f"- Touching CvString/CvWString: {sum(r['touches_cvstring'] for r in recs)}\n")
    f.write(f"- Virtual: {sum(r['virtual'] for r in recs)}\n")
    f.write(f"- Data symbols: {sum(r['kind']=='data' for r in recs)}\n\n")
    f.write("## Types the exe constructs (layout frozen)\n\n" + ", ".join(f"`{c}`" for c in sorted(c for c in FROZEN if c)) + "\n\n")
    f.write("## Symbols per class\n\n| Class | Count |\n|---|---|\n")
    for c, n in by.most_common():
        f.write(f"| {c} | {n} |\n")
    f.write("\n## STL / string-touching symbols\n\n")
    for r in recs:
        if r["touches_stl"] or r["touches_cvstring"]:
            f.write(f"- `{r['demangled']}`\n")
    f.write("\n## Virtual and data symbols\n\n")
    for r in recs:
        if r["virtual"] or r["kind"] == "data":
            f.write(f"- [{r['kind']}{', virtual' if r['virtual'] else ''}] `{r['demangled']}`\n")
