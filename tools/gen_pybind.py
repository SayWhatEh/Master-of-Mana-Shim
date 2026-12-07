#!/usr/bin/env python3
"""Phase 3b.4: generate the shim side of the Python boundary.

The core's Boost.Python binding files (Dev Source/Cy*Interface*.cpp, CvDLLPython.cpp) only name classes
and methods: `.def("getX", &CyUnit::getX, ...)`. The shim compiles those files *unchanged* against
generated replacement headers in which every class they name is a stand-in:

  Cy* classes          the stand-in owns a real core Cy* object on the core heap (created, copied and
                       deleted through core entry points) and forwards each bound method to it.
  core classes exposed directly (CvUnitInfo, CvRandom, ...)
                       the stand-in is a non-owning handle on the core object, cached per object so
                       references returned to Python stay stable. Its C++ bases mirror the real ones
                       (restricted to exposed classes), with one core pointer per base.
  plain structs        (NiPoint3, IDInfo, OrderData, ... from CvGameCoreDLL.h / CvStructs.h) keep their
                       real definitions.

So Python sees exactly the same classes, names, argument counts, return policies and docstrings as
before, by construction. Each stand-in method calls a plain-C core entry point (generated into
core_py.cpp, compiled into MoMCore.dll) through one table the core hands over at attach time
(momcore_pyTable), checked by count and signature hash.

Strings cross as `const char*` / `const wchar_t*` (the core keeps the returned string alive until the
next call); Cy* objects and core objects cross as core pointers. Signatures the generator can't map
(docs/PY_SURFACE.md "Not mechanical") get a stand-in body that raises a Python RuntimeError until it is
written by hand (shim/pybind/manual.cpp, step B).

Outputs, in shim/pybind/generated/:
  hdr/                 replacement headers (CyUnit.h, CvInfos.h, CvGameCoreDLL.h, ...)
  ShimPy.h             the stand-in classes
  pybind.cpp           stand-in method bodies (shim)
  core_py.cpp          core entry points + momcore_pyTable (core)
  PYBIND.md            counts, the class list, and every stubbed method

usage: python3 -I tools/gen_pybind.py
"""
import collections
import glob
import hashlib
import json
import os
import re
import shutil
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
SRC = os.path.join(ROOT, "Dev Source")
OUT = os.path.join(ROOT, "shim", "pybind", "generated")

# Headers that define plain structs the bindings register by value; their classes keep real definitions.
POD_HEADERS = {"CvGameCoreDLL.h", "CvStructs.h", "CvString.h", "CvEnums.h", "windef.h", "WinDef.h"}
# Headers the binding files include that get replaced by a stub including ShimPy.h.
STUB_HEADERS = ["CyUnit.h", "CyCity.h", "CyPlot.h", "CyArea.h", "CySelectionGroup.h", "CyPlayer.h", "CyMap.h",
                "CyGame.h", "CvRandom.h", "CyTeam.h", "CyGlobalContext.h", "CyWinamp.h", "CyReplayInfo.h",
                "CyArtFileMgr.h", "CyMessageControl.h", "CyMapGenerator.h", "CyHallOfFameInfo.h",
                "CyGameTextMgr.h", "CyGameCoreUtils.h", "CyDeal.h", "CyCombatAura.h", "CvUnit.h", "CvPlot.h",
                "CvInfos.h"]


# Written by hand (shim/pybind/manual.cpp + core_manual.cpp): they build or read Python tuples/lists.
MANUAL_IMPL = {"CyPlayer::firstUnit", "CyPlayer::nextUnit", "CyPlayer::firstCity", "CyPlayer::nextCity",
               "CyPlayer::firstSelectionGroup", "CyPlayer::nextSelectionGroup", "CyPlayer::getCivicUpkeep",
               "CyPlayer::getCivicAnarchyLength", "CyCity::getWallOverridePoints", "CyCity::setWallOverridePoints",
               "CyMapGenerator::setPlotTypes", "CyMessageControl::sendUpdateCivics"}


# Cy* classes the exe constructs itself (it imports their constructors) and hands to Python through its
# own Boost.Python. After the switch Boost finds the shim's class by name, so these stand-ins must have the
# exe's (vanilla) layout: exactly one pointer to the core object, no vtable. That layout is also a valid
# core Cy* object, so the shim passes stand-in addresses straight to the core as `this` and as parameters.
# name -> (core class, unwrapping getter)
WRAPPERS = {"CyPlot": ("CvPlot", "getPlot"), "CyCity": ("CvCity", "getCity"), "CyUnit": ("CvUnit", "getUnit")}


def cxx03(t):
    sp = t.get_canonical().spelling
    while ">>" in sp:
        sp = sp.replace(">>", "> >")
    return sp


def string_char(t):
    """'char' or 'wchar_t' if t (canonical, no ref) is a string class, else None."""
    d = t.get_canonical().get_declaration()
    n = d.spelling
    if n == "CvWString":
        return "wchar_t"
    if n == "CvString":
        return "char"
    if n == "basic_string" and t.get_canonical().get_num_template_arguments() >= 1:
        a = t.get_canonical().get_template_argument_type(0).get_canonical().kind.name
        return "char" if a in ("CHAR_S", "SCHAR") else "wchar_t"
    return None


class Model:
    def __init__(self):
        self.methods = collections.OrderedDict()   # usr -> info
        self.defs = []                             # (file, line, py, usr, policy)
        self.registered = collections.OrderedDict()  # class name -> decl file
        self.classdecl = {}                        # name -> cursor (definition)
        self.handles = set()                       # stand-in classes
        self.pods = set()


SCALARS = {"BOOL", "INT", "UINT", "SHORT", "USHORT", "LONG", "ULONG", "CHAR_S", "SCHAR", "UCHAR", "LONGLONG",
           "ULONGLONG", "FLOAT", "DOUBLE", "ENUM", "WCHAR"}


def classify(t, m):
    """(kind, detail) of a type at the boundary; kind 'manual' if the generator can't map it."""
    ct = t.get_canonical()
    k = ct.kind.name
    sp = cxx03(t)
    if k == "VOID":
        return ("void", sp)
    if k in SCALARS:
        return ("scalar", sp)
    if k == "POINTER":
        p = ct.get_pointee().get_canonical()
        pk = p.kind.name
        if pk in ("CHAR_S", "SCHAR", "WCHAR", "USHORT"):
            return ("cstr", sp)   # const or not: a C string either way (CyGame::setName(char*))
        if pk in SCALARS:
            return ("raw", sp)    # out-parameter (int*, BuildTypes*): passed through
        if pk == "RECORD":
            n = p.get_declaration().spelling
            if n in m.handles:
                return ("hptr", n)
            if n in m.pods:
                return ("raw", sp)   # plain struct in core memory (OrderData*, TradeData*): same layout today
        return ("manual", sp)
    if k == "LVALUEREFERENCE":
        p = ct.get_pointee().get_canonical()
        pk = p.kind.name
        if pk in SCALARS and p.is_const_qualified():
            return ("scalar_cref", p.spelling.replace("const ", ""))
        if pk == "RECORD":
            n = p.get_declaration().spelling
            ch = string_char(p)
            if ch and p.is_const_qualified():
                return ("strref", (p.spelling.replace("const ", "").strip(), ch))
            if n in m.handles:
                return ("href", n)
            if n in m.pods:
                return ("podref", p.spelling)
        return ("manual", sp)
    if k == "RECORD":
        n = ct.get_declaration().spelling
        ch = string_char(ct)
        if ch:
            return ("strval", (sp.replace("const ", "").strip(), ch))
        if n in m.handles and n.startswith("Cy"):
            return ("hval", n)
        if n in m.pods:
            return ("pod", sp)   # plain struct by value (TradeData, IDInfo, NiPoint3): same layout today
        return ("manual", sp)
    return ("manual", sp)


def parse(m):
    import clang.cindex as ci
    import dump_layouts as dl
    ci.Config.set_library_file(os.environ.get("LIBCLANG", "/usr/lib/llvm-18/lib/libclang-18.so.1"))
    K = ci.CursorKind
    td = tempfile.mkdtemp()
    args, _ = dl.prepare(os.path.abspath(SRC), [], td)
    srccopy = os.path.join(td, "src")
    files = sorted(glob.glob(os.path.join(SRC, "Cy*Interface*.cpp")))
    cursors = {}
    for f in files:
        dst = os.path.join(srccopy, os.path.basename(f))
        shutil.copy(f, dst)
        tu = ci.Index.create().parse(dst, args=["--driver-mode=cl"] + args)
        base = os.path.basename(f)
        for c in tu.cursor.walk_preorder():
            if c.kind in (K.CLASS_DECL, K.STRUCT_DECL) and c.is_definition() and c.spelling not in m.classdecl:
                m.classdecl[c.spelling] = c
            if c.location.file is None or os.path.basename(c.location.file.name) != base:
                continue
            if c.kind == K.CALL_EXPR and c.spelling == "def":
                a = list(c.get_arguments())
                toks = []
                for x in a:
                    toks += [t.spelling for t in x.get_tokens()]
                py = next((t.strip('"') for t in toks if t.startswith('"')), None)
                pol = "manage_new_object" if "manage_new_object" in toks else \
                    "reference_existing_object" if "reference_existing_object" in toks else None
                tgt = None
                if len(a) >= 2:
                    for x in a[1].walk_preorder():
                        r = x.referenced
                        if x.kind in (K.DECL_REF_EXPR, K.MEMBER_REF_EXPR) and r is not None and \
                                r.kind in (K.CXX_METHOD, K.FUNCTION_DECL):
                            tgt = r
                            break
                if tgt is not None:
                    u = tgt.get_usr()
                    cursors.setdefault(u, tgt)
                    m.defs.append((base, c.location.line, py, u, pol))
            # python::class_<T, ...>("Name"): T is registered
            if c.kind == K.TYPE_REF and c.spelling.startswith("class boost::python::class_"):
                pass
        # registrations: from tokens, robust against template noise
        text = open(f, encoding="latin-1").read()
        for mm in re.finditer(r"python::class_<\s*(\w+)", text):
            m.registered.setdefault(mm.group(1), base)
    return cursors


def decl_file(c):
    return os.path.basename(c.location.file.name) if c.location.file else ""


def handle_bases(m, name):
    """Nearest real ancestors of `name` that are stand-ins, in declaration order."""
    out = []
    d = m.classdecl.get(name)
    if d is None:
        return out
    def walk(c):
        for b in c.get_children():
            if b.kind.name == "CXX_BASE_SPECIFIER":
                bn = b.type.get_canonical().get_declaration().spelling
                if bn in m.handles:
                    if bn not in out:
                        out.append(bn)
                else:
                    bd = m.classdecl.get(bn)
                    if bd is not None:
                        walk(bd)
    walk(d)
    return out


def main():
    import clang.cindex as ci
    K = ci.CursorKind
    m = Model()
    cursors = parse(m)
    # Which classes get stand-ins: registered classes and owners of bound methods, unless they are plain
    # structs from the basic headers.
    owners = set()
    for u, c in cursors.items():
        if c.kind == K.CXX_METHOD:
            owners.add(c.semantic_parent.spelling)
    for n in set(m.registered) | owners:
        d = m.classdecl.get(n)
        # No class of that name: a typedef'd struct (POINT = struct tagPOINT). Plain struct.
        if d is None or decl_file(d) in POD_HEADERS or m.registered.get(n) == "CyStructsInterface1.cpp":
            m.pods.add(n)
        else:
            m.handles.add(n)
    # Classes that only appear in signatures (CvDungeonInfo* from an unregistered getter, ...) get empty
    # stand-ins too, unless they are plain structs. Python can't convert them, exactly as before.
    def record_of(t):
        ct = t.get_canonical()
        while ct.kind.name in ("POINTER", "LVALUEREFERENCE"):
            ct = ct.get_pointee().get_canonical()
        return ct.get_declaration() if ct.kind.name == "RECORD" else None
    for u, c in cursors.items():
        for t in [c.result_type] + [a.type for a in c.get_arguments()]:
            d = record_of(t)
            if d is None or d.spelling in m.handles or d.spelling in m.pods:
                continue
            if string_char(d.type) or d.spelling.startswith("basic_string") or "boost" in d.type.get_canonical().spelling \
                    or d.semantic_parent.kind.name == "NAMESPACE":
                continue
            if d.semantic_parent.kind.name in ("CLASS_DECL", "STRUCT_DECL"):
                continue   # nested class (CvDiplomacyTextInfo::Response): can't be forward-declared; stays manual
            if decl_file(d) in POD_HEADERS:
                m.pods.add(d.spelling)
            else:
                m.handles.add(d.spelling)
                m.classdecl.setdefault(d.spelling, d.get_definition() or d)

    # Per bound function: classification.
    funcs = []   # info dicts in table order
    uses = collections.defaultdict(list)
    for (f, line, py, u, pol) in m.defs:
        uses[u].append((f, line, py, pol))
    for u, c in cursors.items():
        is_method = c.kind == K.CXX_METHOD and not c.is_static_method()
        owner = c.semantic_parent.spelling if c.kind == K.CXX_METHOD else None
        if owner in m.pods:
            continue   # real struct method (FOWVis::getOffsets ...): compiled as is in the shim
        pols = {p for (_, _, _, p) in uses[u]}
        pol = "manage_new_object" if "manage_new_object" in pols else \
            "reference_existing_object" if "reference_existing_object" in pols else None
        params = [(a.spelling or f"a{j}", classify(a.type, m), cxx03(a.type)) for j, a in enumerate(c.get_arguments())]
        ret = classify(c.result_type, m)
        info = {"usr": u, "name": c.spelling, "owner": owner, "member": is_method, "mangled": c.mangled_name,
                "static": c.kind == K.CXX_METHOD and c.is_static_method(),
                "const": c.kind == K.CXX_METHOD and c.is_const_method(),
                "ret": ret, "ret_sp": cxx03(c.result_type), "params": params, "policy": pol,
                "uses": uses[u]}
        info["manual"] = ret[0] == "manual" or any(p[1][0] == "manual" for p in params) \
            or (ret[0] == "hptr" and ret[1].startswith("Cy") and pol is None)
        funcs.append(info)
    funcs.sort(key=lambda x: ((x["owner"] or "~"), x["name"], x["usr"]))

    # The exe imports some of the functions the bindings use (info getters, CvRandom::get, CyPlot::getPoint);
    # the shim exports those names already (generated stubs). Two cases:
    #  - wrappers (vanilla layout, a valid core object): the stand-in only declares the method and the export
    #    provides it, so there is one definition and it already does the right thing on a stand-in;
    #  - every other stand-in of a core class gets a different C++ name in the shim (#define in the shim's
    #    CvGameCoreDLL.h), so its methods can't collide with the exports. Python names come from the strings
    #    in the bindings and stay the same.
    imports = {x["mangled"] for x in json.load(open(os.path.join(ROOT, "abi", "exe_imports.json")))["symbols"]}
    for fn in funcs:
        fn["via_export"] = fn["owner"] in WRAPPERS and fn["mangled"] in imports
    handles = sorted(m.handles)
    bases = {h: handle_bases(m, h) for h in handles}
    order, seen = [], set()
    def visit(h):
        if h in seen:
            return
        seen.add(h)
        for b in bases[h]:
            visit(b)
        order.append(h)
    for h in handles:
        visit(h)
    cy = [h for h in order if h.startswith("Cy")]
    for h in cy:
        if bases[h]:
            sys.exit(f"Cy class with stand-in bases is not supported: {h} {bases[h]}")

    # ---- table layout: one entry per function, plus Cy new/copy/delete and Cv up-casts ----
    table = []   # (kind, key)
    for fn in funcs:
        if not fn["manual"] and not fn["via_export"]:
            fn["slot"] = len(table)
            table.append(("fn", fn["usr"]))
    life = {}
    for h in cy:
        if h in WRAPPERS:
            continue
        life[h] = len(table)
        table += [("new", h), ("copy", h), ("del", h)]
    upcast = {}
    for h in order:
        for b in bases[h]:
            upcast[(h, b)] = len(table)
            table.append(("up", h + "->" + b))
    # Exact runtime type for returns of a base class that has stand-in subclasses (19 CyGlobalContext getters
    # return CvInfoBase*). Boost.Python exposes an object as its exact dynamic type if that type is
    # registered, else as the static type; the core reports the exact type (typeid), the shim follows.
    subs = collections.defaultdict(list)
    for h in order:
        def anc(x):
            for b in bases[x]:
                yield b
                yield from anc(b)
        for a in set(anc(h)):
            subs[a].append(h)
    dyn = {}
    for fn in funcs:
        k, d = fn["ret"]
        if not fn["manual"] and k in ("hptr", "href") and subs.get(d) and d not in dyn:
            dyn[d] = len(table)
            table.append(("dyn", d))
    sig = hashlib.sha1("\n".join(f"{k}:{v}" for k, v in table).encode()
                       + "\n".join(f"{fn['usr']}|{fn['ret']}|{fn['params']}" for fn in funcs if not fn["manual"]).encode()).hexdigest()[:8]
    sig_int = int(sig, 16) & 0x7fffffff

    os.makedirs(os.path.join(OUT, "hdr"), exist_ok=True)
    gen = "GENERATED by tools/gen_pybind.py. Do not edit."

    # ---- ShimPy.h ----
    by_owner = collections.defaultdict(list)
    free = []
    for fn in funcs:
        (by_owner[fn["owner"]] if fn["owner"] else free).append(fn)

    def pdecl(fn):
        return ", ".join(f"{sp} {nm}" if not sp.endswith(")") else sp for (nm, _, sp) in
                         [(f"p{j}", None, p[2]) for j, p in enumerate(fn["params"])])

    def sigdecl(fn, qual=""):
        ps = ", ".join(f"{p[2]} p{j}" for j, p in enumerate(fn["params"]))
        return f"{fn['ret_sp']} {qual}{fn['name']}({ps})" + (" const" if fn["const"] else "")

    H = [f"// {gen}\n// Stand-ins for every class the Boost.Python bindings name. See tools/gen_pybind.py.\n"
         "#ifndef SHIM_PY_H\n#define SHIM_PY_H\n\n"
         "struct ShimRef {};     // non-owning stand-in for an existing core object\n"
         "struct ShimAdopt {};   // owning stand-in: takes over a core Cy* object\n"
         "extern void* g_shimPy[];\n"
         "template <class T> T& shimPyRef(void* p);   // cached non-owning stand-in (stable address)\n\n"]
    for h in order:
        H.append(f"class {h};\n")
    H.append("\n")
    # Plain structs defined in a header the shim replaces (CombatDetails in CvUnit.h): their real definition,
    # copied verbatim, so def_readwrite sees the real fields.
    for n in sorted(m.pods):
        d = m.classdecl.get(n)
        if d is None or decl_file(d) not in STUB_HEADERS:
            continue
        lines = open(d.location.file.name, encoding="latin-1").read().split("\n")
        e = d.extent
        text = "\n".join(lines[e.start.line - 1:e.end.line])
        H.append(f"// {n}: copied from {decl_file(d)}:{e.start.line}\n{text}\n\n")
    for h in order:
        bl = bases[h]
        H.append(f"class {h}" + (" : " + ", ".join(f"public {b}" for b in bl) if bl else "") + "\n{\npublic:\n")
        H.append(f"\tvoid* m_shim_{h};   // the core {h}\n")
        nested = sorted({mm for fn in by_owner.get(h, []) for sp in [fn["ret_sp"]] + [p[2] for p in fn["params"]]
                         for mm in re.findall(rf"\b{h}::(\w+)", sp)})
        for nn in nested:
            H.append(f"\tstruct {nn} {{}};   // nested in the core class; only used by stubbed methods\n")
        if h in WRAPPERS:
            H.append(f"\t// vanilla layout ({WRAPPERS[h][0]}* only): also a valid core {h}\n"
                     f"\t{h}();\n\t{h}(ShimAdopt, void* p);\n\t{h}(ShimRef, void* p);\n")
        elif h in cy:
            H.append(f"\tbool m_shimOwn_{h};\n\t{h}();\n\t{h}(const {h}& o);\n\t{h}& operator=(const {h}& o);\n\t~{h}();\n"
                     f"\t{h}(ShimAdopt, void* p);\n\t{h}(ShimRef, void* p);\n")
        else:
            # Polymorphic like the real class: Boost.Python needs that for classes registered with bases<>.
            H.append(f"\t{h}();\n\t{h}(ShimRef, void* p);\n\tvirtual ~{h}() {{}}\n")
        for fn in by_owner.get(h, []):
            H.append(f"\t{sigdecl(fn)};\n")
        H.append("};\n\n")
    for fn in free:
        H.append(f"{sigdecl(fn)};\n")
    H.append("\n#endif\n")
    open(os.path.join(OUT, "ShimPy.h"), "w").write("".join(H))

    # ---- replacement headers ----
    for h in STUB_HEADERS:
        open(os.path.join(OUT, "hdr", h), "w").write(f"// {gen}\n#pragma once\n#include \"ShimPy.h\"\n")
    real = open(os.path.join(SRC, "CvGameCoreDLL.h"), encoding="latin-1").read().split("\n")
    cut = next(i for i, l in enumerate(real) if '#include "CvDLLUtilityIFaceBase.h"' in l)
    tail = next(i for i, l in enumerate(real) if l.startswith("#ifdef FINAL_RELEASE"))
    head = [re.sub(r"^#define DllExport\s.*", "#define DllExport   // shim: nothing exported from the bindings", l)
            for l in real[:cut]]
    renames = [h for h in order if not h.startswith("Cy")]
    open(os.path.join(OUT, "hdr", "CvGameCoreDLL.h"), "w", encoding="latin-1").write(
        f"// {gen}\n// The shim's CvGameCoreDLL.h for the binding files: the basic part of the real header (system,\n"
        "// Boost.Python, enums, structs, strings), then the stand-ins instead of the game classes.\n"
        "// Stand-ins of core classes get their own C++ names in the shim, so their methods can't collide with the\n"
        "// shim's exports of the real ones (the exe imports some info getters). Python names are unchanged.\n"
        + "".join(f"#define {h} ShimPy_{h}\n" for h in renames) + "\n"
        + "\n".join(head) + '\n#include "ShimPy.h"\n\n' + "\n".join(real[tail:]) + "\n")

    # ---- pybind.cpp (shim) ----
    def ret_default(fn):
        k, d = fn["ret"]
        rs = fn["ret_sp"]
        if k == "void":
            return ""
        if rs.endswith("&"):
            base = rs[:-1].replace("const ", "").strip()
            return f"{{ static {base} s; return s; }}"
        if rs.endswith("*"):
            return "return 0;"
        if k in ("scalar",):
            return f"return ({rs})0;"
        return f"return {rs.replace('const ', '').strip()}();"

    def arg_to_core(kind, d, expr):
        if kind in ("scalar", "cstr", "scalar_cref", "raw", "pod"):
            return expr, d
        if kind == "podref":
            return f"&{expr}", "const void*"
        if kind in ("strref", "strval"):
            return f"{expr}.c_str()", f"const {d[1]}*"
        if kind == "hptr":
            if d in WRAPPERS:
                return f"(void*){expr}", "void*"     # the stand-in itself is a core {d}
            return f"({expr} ? {expr}->m_shim_{d} : 0)", "void*"
        if kind in ("href", "hval"):
            if d in WRAPPERS:
                return f"(void*)&{expr}", "void*"
            return f"{expr}.m_shim_{d}", "void*"
        raise ValueError(kind)

    def core_ret_abi(fn):
        k, d = fn["ret"]
        if k in ("scalar", "cstr", "void", "raw", "pod"):
            return fn["ret_sp"] if k != "void" else "void"
        if k == "scalar_cref":
            return d
        if k == "strval":
            return f"const {d[1]}*"
        if k == "hptr" and d in WRAPPERS:
            return "int"    # 1 if the core returned an object (possibly wrapping NULL); the pointer comes back via **
        return "void*"

    P = [f"// {gen}\n// Stand-in constructors and method bodies: each calls a core entry point (core_py.cpp).\n"
         '#include "CvGameCoreDLL.h"\n#include <hash_map>\n\n#pragma warning(disable: 4100 4189 4702)\n\n'
         f"#define SHIM_PY_COUNT {len(table)}\n#define SHIM_PY_SIG 0x{sig_int:08X}\n"
         "void* g_shimPy[SHIM_PY_COUNT + 1];\n"
         "extern \"C\" int shimPyCount() { return SHIM_PY_COUNT; }\n"
         "extern \"C\" unsigned shimPySig() { return SHIM_PY_SIG; }\n"
         "extern \"C\" void** shimPyTable() { return g_shimPy; }\n\n"
         "static void shimPyTodo(const char* szWhat)\n{\n"
         "\tPyErr_SetString(PyExc_RuntimeError, szWhat);\n\tpython::throw_error_already_set();\n}\n\n"
         "template <class T> T& shimPyRef(void* p)\n{\n"
         "\tstatic stdext::hash_map<void*, T*> s_cache;\n"
         "\ttypename stdext::hash_map<void*, T*>::iterator it = s_cache.find(p);\n"
         "\tif (it != s_cache.end()) return *it->second;\n"
         "\tT* h = new T(ShimRef(), p);\n\ts_cache[p] = h;\n\treturn *h;\n}\n\n"]
    for h in order:
        bl = bases[h]
        if h in WRAPPERS:
            P.append(f"{h}::{h}() : m_shim_{h}(0) {{}}\n{h}::{h}(ShimAdopt, void* p) : m_shim_{h}(p) {{}}\n"
                     f"{h}::{h}(ShimRef, void* p) : m_shim_{h}(p) {{}}\n\n")
        elif h in cy:
            n0 = life[h]
            P.append(
                f"{h}::{h}() : m_shim_{h}(((void* (__cdecl*)())g_shimPy[{n0}])()), m_shimOwn_{h}(true) {{}}\n"
                f"{h}::{h}(const {h}& o) : m_shim_{h}(o.m_shim_{h} ? ((void* (__cdecl*)(void*))g_shimPy[{n0 + 1}])(o.m_shim_{h}) : 0), m_shimOwn_{h}(true) {{}}\n"
                f"{h}& {h}::operator=(const {h}& o)\n{{\n\tif (this != &o)\n\t{{\n"
                f"\t\tif (m_shimOwn_{h} && m_shim_{h}) ((void (__cdecl*)(void*))g_shimPy[{n0 + 2}])(m_shim_{h});\n"
                f"\t\tm_shim_{h} = o.m_shim_{h} ? ((void* (__cdecl*)(void*))g_shimPy[{n0 + 1}])(o.m_shim_{h}) : 0;\n"
                f"\t\tm_shimOwn_{h} = true;\n\t}}\n\treturn *this;\n}}\n"
                f"{h}::~{h}() {{ if (m_shimOwn_{h} && m_shim_{h}) ((void (__cdecl*)(void*))g_shimPy[{n0 + 2}])(m_shim_{h}); }}\n"
                f"{h}::{h}(ShimAdopt, void* p) : m_shim_{h}(p), m_shimOwn_{h}(true) {{}}\n"
                f"{h}::{h}(ShimRef, void* p) : m_shim_{h}(p), m_shimOwn_{h}(false) {{}}\n\n")
        else:
            init_def = ", ".join([f"{b}()" for b in bl] + [f"m_shim_{h}(0)"])
            init_ref = ", ".join([f"{b}(ShimRef(), p ? ((void* (__cdecl*)(void*))g_shimPy[{upcast[(h, b)]}])(p) : 0)" for b in bl]
                                 + [f"m_shim_{h}(p)"])
            P.append(f"{h}::{h}() : {init_def} {{}}\n{h}::{h}(ShimRef, void* p) : {init_ref} {{}}\n\n")
    manual_list = []
    for fn in funcs:
        qual = (fn["owner"] + "::") if fn["owner"] else ""
        if fn["via_export"]:
            P.append(f"// {qual}{fn['name']}: provided by the shim's export of the same name ({fn['mangled']})\n\n")
            continue
        if f"{qual}{fn['name']}" in MANUAL_IMPL:
            manual_list.append(fn)
            P.append(f"// {qual}{fn['name']}: hand-written, shim/pybind/manual.cpp\n\n")
            continue
        P.append(f"// {fn['usr']}\n{sigdecl(fn, qual)}\n{{\n")
        if fn["manual"]:
            manual_list.append(fn)
            P.append(f"\tshimPyTodo(\"{qual}{fn['name']}: not forwarded yet (Phase 3b.4 step B)\");\n\t{ret_default(fn)}\n}}\n\n")
            continue
        cargs, ctypes = [], []
        if fn["member"]:
            cargs.append("(void*)this" if fn["owner"] in WRAPPERS else f"m_shim_{fn['owner']}")
            ctypes.append("void*")
        for j, (nm, (k, d), sp) in enumerate(fn["params"]):
            e, t = arg_to_core(k, d, f"p{j}")
            cargs.append(e)
            ctypes.append(t)
        k, d = fn["ret"]
        if k == "hptr" and d in WRAPPERS:
            cargs.append("&u")
            ctypes.append("void**")
        call = f"(({core_ret_abi(fn)} (__cdecl*)({', '.join(ctypes) or 'void'}))g_shimPy[{fn['slot']}])({', '.join(cargs)})"
        if k == "void":
            body = f"\t{call};\n"
        elif k in ("scalar", "cstr", "scalar_cref", "raw", "pod"):
            body = f"\treturn {call};\n"
        elif k == "podref":
            body = f"\treturn *({d}*){call};\n"
        elif k == "strval":
            body = f"\treturn {fn['ret_sp'].replace('const ', '').strip()}({call});\n"
        elif k == "hptr" and d in WRAPPERS:
            if fn["policy"] == "manage_new_object":
                body = f"\tvoid* u = 0;\n\tif (!{call}) return 0;\n\treturn new {d}(ShimAdopt(), u);\n"
            else:
                body = f"\tvoid* u = 0;\n\tif (!{call}) return 0;\n\treturn &shimPyRef<{d}>(u);\n"
        elif k in ("hptr", "href") and d in dyn:
            ptr = call if k == "hptr" else call
            body = (f"\tvoid* r = {call};\n" + ("\tif (!r) return 0;\n" if k == "hptr" else "")
                    + f"\tvoid* adj = r;\n\tint id = ((int (__cdecl*)(void*, void**))g_shimPy[{dyn[d]}])(r, &adj);\n"
                    + "\tswitch (id)\n\t{\n")
            for i, sc in enumerate(subs[d]):
                body += f"\tcase {i + 1}: return {'&' if k == 'hptr' else ''}static_cast<{d}&>(shimPyRef<{sc}>(adj));\n"
            body += f"\tdefault: return {'&' if k == 'hptr' else ''}shimPyRef<{d}>(r);\n\t}}\n"
        elif k == "hptr":
            if d.startswith("Cy") and fn["policy"] == "manage_new_object":
                body = f"\tvoid* r = {call};\n\treturn r ? new {d}(ShimAdopt(), r) : 0;\n"
            else:
                body = f"\tvoid* r = {call};\n\treturn r ? &shimPyRef<{d}>(r) : 0;\n"
        elif k == "href":
            body = f"\treturn shimPyRef<{d}>({call});\n"   # wrappers: keyed by the core object
        elif k == "hval":
            body = f"\treturn {d}(ShimAdopt(), {call});\n"
        else:
            raise ValueError(k)
        P.append(body + "}\n\n")
    # The core builds Python objects for event/callback arguments (CvDLLPythonIFaceBase::makePythonObject,
    # 126 sites). With the bindings in the shim, it asks the shim instead, by C++ type name (typeid).
    # Same semantics as boost::python::object(T*): a copy of the object (Cy*: a new core Cy* object).
    P.append("// The core's makePythonObject, by C++ type name. Returns a new reference, or 0 for an unknown type.\n"
             "static const char* shimPyBareName(const char* sz)\n{\n"
             "\tif (strncmp(sz, \"class \", 6) == 0) return sz + 6;\n"
             "\tif (strncmp(sz, \"struct \", 7) == 0) return sz + 7;\n\treturn sz;\n}\n"
             "template <class T> static void* shimPyNewRef(T* p)\n{\n"
             "\tpython::object o(p);   // copies *p, like the core's boost::python::object(pObj)\n"
             "\tPyObject* r = o.ptr();\n\tPy_INCREF(r);\n\treturn r;\n}\n"
             "extern \"C\" void* shimMakePyObject(const char* szType, void* p)\n{\n"
             "\tconst char* n = shimPyBareName(szType);\n")
    for h in cy:
        if h in WRAPPERS:
            # p is the core's own {h} (one {WRAPPERS[h][0]}* member): same layout as the stand-in
            P.append(f"\tif (strcmp(n, \"{h}\") == 0) return shimPyNewRef(({h}*)p);\n")
        else:
            P.append(f"\tif (strcmp(n, \"{h}\") == 0) {{ {h} s(ShimRef(), p); return shimPyNewRef(&s); }}\n")
    for pd in sorted(m.pods):
        if pd == "POINT":
            continue   # typedef'd; its type name is tagPOINT
        P.append(f"\tif (strcmp(n, \"{pd}\") == 0) return shimPyNewRef(({pd}*)p);\n")
    P.append("\tif (strcmp(n, \"tagPOINT\") == 0) return shimPyNewRef((POINT*)p);\n\treturn 0;\n}\n")
    open(os.path.join(OUT, "pybind.cpp"), "w").write("".join(P))
    # For tools/build_pybind.sh's link check: these resolve to the shim's exports, not to stand-in code.
    open(os.path.join(OUT, "via_export.txt"), "w").write("".join(f"{fn['mangled']}\n" for fn in funcs if fn["via_export"]))

    # ---- core_py.cpp (core) ----
    C = [f"// {gen}\n// Core entry points for the shim's Python stand-ins (tools/gen_pybind.py). Compiled into MoMCore.dll.\n"
         '#include "CvGameCoreDLL.h"\n#include <typeinfo>\n']
    # CyCombatAura.h reuses CyWinamp.h's include guard (CYWINAMP_H, a copy-paste slip in the mod that never
    # mattered: no file included both). Include CyWinamp.h first, then clear the guard for CyCombatAura.h.
    for h in sorted(set(STUB_HEADERS) - {"CvGameCoreDLL.h", "CyCombatAura.h", "CyWinamp.h"}):
        C.append(f'#include "{h}"\n')
    C.append('#include "CyWinamp.h"\n#undef CYWINAMP_H\n#include "CyCombatAura.h"\n')
    C.append('#include "CyGameCoreUtils.h"\n#include "CvInitCore.h"\n\n#pragma warning(disable: 4100 4189 4702)\n\n')

    def core_param(k, d, sp, j):
        """(declaration in the entry, expression passed to the real function)"""
        if k == "scalar":
            return f"{sp} a{j}", f"a{j}"
        if k == "scalar_cref":
            return f"{d} a{j}", f"a{j}"
        if k in ("cstr", "raw", "pod"):
            return f"{sp} a{j}", f"a{j}"
        if k == "podref":
            return f"const void* a{j}", f"*({d}*)a{j}"
        if k in ("strref", "strval"):
            return f"const {d[1]}* a{j}", f"{d[0]}(a{j})"
        if k == "hptr":
            return f"void* a{j}", f"({d}*)a{j}"      # wrappers: the shim's stand-in is a valid core {d}
        if k in ("href", "hval"):
            return f"void* a{j}", f"*({d}*)a{j}"
        raise ValueError(k)

    for fn in funcs:
        if fn["manual"] or fn["via_export"]:
            continue
        ps, xs = [], []
        if fn["member"]:
            ps.append(("const " if fn["const"] else "") + f"{fn['owner']}* self")
        for j, (nm, (k, d), sp) in enumerate(fn["params"]):
            a, b = core_param(k, d, sp, j)
            ps.append(a)
            xs.append(b)
        target = f"self->{fn['name']}" if fn["member"] else (f"{fn['owner']}::{fn['name']}" if fn["owner"] else f"::{fn['name']}")
        call = f"{target}({', '.join(xs)})"
        k, d = fn["ret"]
        if k == "hptr" and d in WRAPPERS:
            ps.append("void** ppOut")
        C.append(f"// {fn['usr']}\nstatic {core_ret_abi(fn)} __cdecl mompy_{fn['slot']}({', '.join(ps) or 'void'})\n{{ ")
        if k == "void":
            C.append(f"{call}; }}\n")
        elif k in ("scalar", "cstr", "scalar_cref", "raw", "pod"):
            C.append(f"return {call}; }}\n")
        elif k == "podref":
            C.append(f"return (void*)&{call}; }}\n")
        elif k == "strval":
            C.append(f"static {fn['ret_sp'].replace('const ', '').strip()} s; s = {call}; return s.c_str(); }}\n")
        elif k == "hptr" and d in WRAPPERS:
            g = WRAPPERS[d][1]
            if fn["policy"] == "manage_new_object":
                C.append(f"{d}* r = {call}; if (!r) return 0; *ppOut = (void*)r->{g}(); delete r; return 1; }}\n")
            else:
                C.append(f"{d}* r = {call}; if (!r) return 0; *ppOut = (void*)r->{g}(); return 1; }}\n")
        elif k == "href" and d in WRAPPERS:
            C.append(f"return (void*)const_cast<{d}&>({call}).{WRAPPERS[d][1]}(); }}\n")
        elif k == "hval" and d in WRAPPERS:
            C.append(f"{d} r = {call}; return (void*)r.{WRAPPERS[d][1]}(); }}\n")
        elif k == "hptr":
            C.append(f"return (void*){call}; }}\n")
        elif k == "href":
            C.append(f"return (void*)&{call}; }}\n")
        elif k == "hval":
            C.append(f"return new {d}({call}); }}\n")
    for h in cy:
        if h in WRAPPERS:
            continue
        n0 = life[h]
        C.append(f"static void* __cdecl mompy_{n0}() {{ return new {h}(); }}\n"
                 f"static void* __cdecl mompy_{n0 + 1}(void* p) {{ return new {h}(*({h}*)p); }}\n"
                 f"static void __cdecl mompy_{n0 + 2}(void* p) {{ delete ({h}*)p; }}\n")
    for d, n in dyn.items():
        C.append(f"// exact runtime type of a {d} (0: {d} itself or unregistered), and the pointer to it\n"
                 f"static int __cdecl mompy_{n}(void* p, void** ppAdj)\n{{\n\t{d}* b = ({d}*)p;\n")
        for i, sc in enumerate(subs[d]):
            C.append(f"\tif (typeid(*b) == typeid({sc})) {{ *ppAdj = (void*)dynamic_cast<{sc}*>(b); return {i + 1}; }}\n")
        C.append("\t*ppAdj = p;\n\treturn 0;\n}\n")
    for (h, b), n in upcast.items():
        C.append(f"static void* __cdecl mompy_{n}(void* p) {{ return static_cast<{b}*>(({h}*)p); }}\n")
    C.append(f"\nstatic void* const s_mompy[{len(table)}] = {{\n")
    for n in range(len(table)):
        C.append(f"\t(void*)&mompy_{n},\n")
    C.append("};\n\n// Handed to the shim at attach time; it checks the count and the signature hash.\n"
             f"extern \"C\" __declspec(dllexport) int __cdecl momcore_pyTable(void* const** ppTable, unsigned* pSig)\n"
             f"{{\n\t*ppTable = s_mompy;\n\t*pSig = 0x{sig_int:08X};\n\treturn {len(table)};\n}}\n")
    open(os.path.join(OUT, "core_py.cpp"), "w").write("".join(C))

    # ---- report ----
    R = [f"# Python stand-ins (generated)\n\n{gen}\n\n"
         f"- Bound functions: {len(funcs)} ({sum(1 for f in funcs if not f['manual'])} forwarded, "
         f"{sum(1 for f in manual_list if ((f['owner'] + '::') if f['owner'] else '') + f['name'] in MANUAL_IMPL)} hand-written, "
         f"{sum(1 for f in manual_list if ((f['owner'] + '::') if f['owner'] else '') + f['name'] not in MANUAL_IMPL)} stubbed)\n"
         f"- Exact-runtime-type returns: {sum(1 for f in funcs if not f['manual'] and f['ret'][0] in ('hptr', 'href') and f['ret'][1] in dyn)} "
         f"functions, bases {sorted(dyn)}\n"
         f"- `.def`s: {len(m.defs)}\n"
         f"- Stand-in classes: {len(order)} ({len(cy)} owning `Cy*`, {len(order) - len(cy)} non-owning core classes)\n"
         f"- Methods provided by the shim's exports (wrappers): {sum(1 for f in funcs if f['via_export'])}\n"
         f"- Plain structs kept as is: {', '.join(sorted(m.pods))}\n"
         f"- Core table: {len(table)} entries, signature 0x{sig_int:08X}\n\n## Not generated (hand-written or stubbed)\n\n| Function | Return | Parameters |\n|---|---|---|\n"]
    for fn in manual_list:
        R.append(f"| `{(fn['owner'] + '::') if fn['owner'] else ''}{fn['name']}` | `{fn['ret_sp']}` | "
                 + ", ".join(f"`{p[2]}`" for p in fn["params"]) + " |\n")
    R.append("\n## Stand-in classes and bases\n\n")
    for h in order:
        R.append(f"- `{h}`" + (f" : {', '.join(bases[h])}" if bases[h] else "") + f" ({len(by_owner.get(h, []))} methods)\n")
    open(os.path.join(OUT, "PYBIND.md"), "w").write("".join(R))
    print(f"{len(funcs)} bound functions ({len(manual_list)} stubbed), {len(order)} stand-in classes, "
          f"table {len(table)} (sig 0x{sig_int:08X}) -> {os.path.relpath(OUT, ROOT)}")


if __name__ == "__main__":
    main()
