#!/usr/bin/env python3
"""Dump the MSVC (i686) record and vftable layouts of the classes the exe uses.

  python3 -I tools/dump_layouts.py <source dir> <out.json> [--classes abi/exe_imports.json]

clang-cl compiles one probe TU against the given source tree's headers (the VC7.1 STL and Server 2003
PSDK headers, plus sdk/ Boost and Python). It forces a vftable for every class by deriving a probe with
an out-of-line virtual. Then it parses clang's -fdump-record-layouts / -fdump-vtable-layouts output.
The result has size, alignment, field offsets and vftable slots for each class. Run it on the
vanilla BTS SDK and on Dev Source, then diff with tools/compare_layouts.py.
"""
import json, os, re, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VC71 = os.environ.get("VC71", "/home/claude/toolchain/vc71")
PSDK = os.environ.get("PSDK", "/home/claude/toolchain/psdk")
CLANG = os.environ.get("CLANG_CL", "clang-cl-18")

EXTRA_HEADERS = [
    "CvArtFileMgr.h", "CvDLLButtonPopup.h", "CvDLLEntity.h", "CvDLLWidgetData.h", "CvDiploParameters.h",
    "CvDllTranslator.h", "CvEventReporter.h", "CvFractal.h", "CvGameTextMgr.h", "CvInfoWater.h",
    "CvInitCore.h", "CvMapGenerator.h", "CvMessageControl.h", "CvMessageData.h", "CvPopupInfo.h",
    "CvPopupReturn.h", "CvReplayInfo.h", "CvStatistics.h", "CvXMLLoadUtility.h", "CyArgsList.h",
    "CyCity.h", "CyPlot.h", "CyUnit.h",
]


def build_probe(src, classes):
    lines = ['#include "CvGameCoreDLL.h"']
    for h in EXTRA_HEADERS:
        if os.path.exists(os.path.join(src, h)):
            lines.append(f'#include "{h}"')
    # Probe per class: an out-of-line key function forces the vftable (and the base's slots) to be laid out.
    # sizeof() forces the record layout even for non-polymorphic classes.
    for c in classes:
        lines.append(f"struct Probe_{c} : public {c} {{ virtual void __probe_slot(); }};")
        lines.append(f"void Probe_{c}::__probe_slot() {{}}")
        lines.append(f"int __probe_size_{c} = sizeof({c});")
    return "\n".join(lines) + "\n"


def vfs_overlay(dirs, path):
    """Case-insensitive VFS overlay: Windows headers include each other with inconsistent case."""
    roots = []
    for d in dirs:
        for dp, dns, fns in os.walk(d):
            roots.append({"name": dp, "type": "directory",
                          "contents": [{"name": f, "type": "file", "external-contents": os.path.join(dp, f)}
                                       for f in fns]})
    json.dump({"version": 0, "case-sensitive": False, "overlay-relative": False, "fallthrough": True, "roots": roots}, open(path, "w"))


def prepare(src, classes, td):
    """Write the probe TU and its header fixes into td. Returns (clang-cl args without the dump flags, probe)."""
    # Probe-only fixes for clang vs. VC7.1-era headers. The real headers are untouched.
    fix = os.path.join(td, "fix"); os.makedirs(fix)
    xs = open(f"{VC71}/include/xstring", encoding="latin-1").read()
    xs = xs.replace("\t\t\t(basic_string<_Elem, _Traits, _Alloc>::size_type)(-1);",
                    "\t\t\t(typename basic_string<_Elem, _Traits, _Alloc>::size_type)(-1);")
    open(os.path.join(fix, "xstring"), "w", encoding="latin-1").write(xs)
    # clang's own stddef.h shadows VC7.1's and doesn't define uintptr_t, which Python 2.4 needs.
    open(os.path.join(fix, "probe_prelude.h"), "w").write(
        "#include <stddef.h>\n#ifndef _UINTPTR_T_DEFINED\ntypedef unsigned int uintptr_t;\n"
        "#define _UINTPTR_T_DEFINED\n#endif\n")
    # MSVC accepts a temporary as the default value of a non-const reference parameter; clang doesn't.
    # Default arguments don't affect layout, so rewrite those (never evaluated here) in a private copy.
    srccopy = os.path.join(td, "src"); os.makedirs(srccopy)
    for f in os.listdir(src):
        if f.lower().endswith((".h", ".inl")):
            t = open(os.path.join(src, f), encoding="latin-1").read()
            t = re.sub(r"(\w+)(\s*&\s*\w+\s*)=\s*\1\(\)", r"\1\2= *(\1*)0", t)
            open(os.path.join(srccopy, f), "w", encoding="latin-1").write(t)
    overlay = os.path.join(td, "ci.yaml")
    vfs_overlay([fix, f"{VC71}/include", f"{PSDK}/Include", f"{ROOT}/sdk/Boost-1.32.0/include",
                 f"{ROOT}/sdk/Python24/include", srccopy], overlay)
    probe = os.path.join(td, "probe.cpp")
    open(probe, "w").write(build_probe(srccopy, classes))
    args = ["--target=i686-pc-windows-msvc", "-fms-compatibility-version=13.10",
            "/GR", "/EHsc", "/X", "/Zc:wchar_t-", "-w", "-Wno-everything", "-ferror-limit=0",
            "/DWIN32", "/D_WINDOWS", "/D_USRDLL", "/DCVGAMECOREDLL_EXPORTS", "/DNDEBUG", "/DFINAL_RELEASE",
            "/D_MSC_VER=1310",
            f"/imsvc{fix}", "/FIprobe_prelude.h",
            "/D_interlockedbittestandset=_probe_ibts", "/D_interlockedbittestandreset=_probe_ibtr",
            f"/imsvc{VC71}/include", f"/imsvc{PSDK}/Include",
            f"/I{ROOT}/sdk/Boost-1.32.0/include", f"/I{ROOT}/sdk/Python24/include", f"/I{srccopy}",
            "/clang:-ivfsoverlay", "/clang:" + overlay]
    return args, probe


def compile_probe(src, classes):
    with tempfile.TemporaryDirectory() as td:
        args, probe = prepare(src, classes, td)
        cmd = [CLANG] + args + ["/c", f"/Fo{td}/probe.obj",
                                "-Xclang", "-fdump-record-layouts", "-Xclang", "-fdump-vtable-layouts", probe]
        p = subprocess.run(cmd, capture_output=True, text=True, errors="replace")
        return p.returncode, p.stdout, p.stderr


REC = re.compile(r"^\*\*\* Dumping AST Record Layout\n(.*?)(?=^\*\*\* Dumping|\Z)", re.S | re.M)
VFT = re.compile(r"^VFTable for ((?:'[^']*'(?: in )?)+) \((\d+) entries\)\.\n(.*?)(?=^\n|^VFTable|\Z)", re.S | re.M)


def parse(out, classes):
    want = set(classes)
    recs = {}
    for m in REC.finditer(out):
        body = m.group(1).splitlines()
        hdr = re.match(r"\s*0 \| (?:class|struct) (\S+)", body[0]) if body else None
        if not hdr or hdr.group(1) not in want or hdr.group(1) in recs:
            continue
        name = hdr.group(1)
        fields, size, align = [], None, None
        for ln in body[1:]:
            fm = re.match(r"\s*(\d+) \|(\s*)(.*)$", ln)
            if fm and fm.group(3).strip():
                depth = (len(fm.group(2)) - 1) // 2
                if depth == 1:  # direct members/bases of this class only
                    fields.append({"offset": int(fm.group(1)), "decl": fm.group(3).strip()})
            sm = re.search(r"\[sizeof=(\d+), align=(\d+)", ln)
            if sm:
                size, align = int(sm.group(1)), int(sm.group(2))
        recs[name] = {"size": size, "align": align, "fields": fields}
    vft = {}
    for m in VFT.finditer(out):
        chain = re.findall(r"'([^']*)'", m.group(1))
        cls = chain[-1]
        if not cls.startswith("Probe_"):
            continue
        base = cls[len("Probe_"):]
        if base not in want or base in vft:
            continue
        slots = []
        for ln in m.group(3).splitlines():
            sm = re.match(r"\s*\[?(\d+)\]? \|? ?(.*)$", ln)
            if not sm:
                continue
            entry = sm.group(2).strip()
            if "__probe_slot" in entry or entry.endswith(" RTTI"):
                continue
            entry = entry.replace(f"Probe_{base}::~Probe_{base}()", f"{base}::~{base}()")
            slots.append(entry)
        vft[base] = slots
    return recs, vft


def main(argv):
    if len(argv) < 3:
        print(__doc__); return 2
    src, out = os.path.abspath(argv[1]), argv[2]
    classes_src = argv[argv.index("--classes") + 1] if "--classes" in argv else os.path.join(ROOT, "abi/exe_imports.json")
    classes = sorted({s["class"] for s in json.load(open(classes_src))["symbols"] if s["class"]})
    rc, so, se = compile_probe(src, classes)
    errs = [l for l in se.splitlines() if "error:" in l]
    recs, vft = parse(so, classes)
    res = {"source": src, "clang_rc": rc, "errors": errs[:200], "classes": {}}
    for c in classes:
        res["classes"][c] = {**recs.get(c, {}), "vftable": vft.get(c)}
    json.dump(res, open(out, "w"), indent=1)
    print(f"{src}: rc={rc} errors={len(errs)} records={len(recs)} vftables={len(vft)} / {len(classes)} classes")
    for e in errs[:15]:
        print("  ", e)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
