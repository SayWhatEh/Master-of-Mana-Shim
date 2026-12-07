#!/usr/bin/env python3
"""Generate the shim and the core's C entry points from the ABI manifest and the mod's headers.

  python3 -I tools/gen_shim.py [--raw-only] [--manifest abi/exe_imports.json] [--src "Dev Source"]
                               [--out shim/generated]

Every export the exe resolves (abi/exe_imports.json) gets a stub in the shim, *named* with its mangled
name: `jmp *(g_shimTable + 4*i)`. Where that jump lands depends on the export's class:

  FWD  typed forwarder in the shim (forwarders.cpp). It calls a plain C entry point `momcore_<i>` in the
       core (core_api.cpp), which makes the real, non-virtual member call. This is the boundary where
       later phases translate proxies and types (DESIGN §4.1, §4.4).
  RAW  the stub jumps straight to the same mangled export in MoMCore.dll (Phase 3a behavior). Used where
       a forwarder isn't safe yet: constructors, destructors, operators, structs passed or returned by
       value, varargs, non-public or pure virtual members, symbols not found in the headers.

thiscall emulation: VC7.1 can't declare a thiscall free function. `__fastcall f(void* self, int edx, ...)`
is identical at the machine level: self in ECX, a dummy in EDX, the rest on the stack, callee cleans up.

Why named stubs in assembly: the VC7.1 linker strips everything after '@' when an export points at a
plain C symbol (.def and /EXPORT:a=b alike). The stubs carry the mangled names themselves, which only an
assembler can do. clang assembles stubs.s to COFF; the VC7.1 linker links it.

Outputs (in --out):
  exports.rsp      linker response file: /EXPORT:<mangled>
  stubs.s          the named stubs
  symbols.inc      per-index mangled name and core entry name (NULL for RAW)
  forwarders.cpp   FWD forwarders and g_shimFwd[] (shim side)
  core_api.cpp     momcore_<i> C entry points (core side; compiled into MoMCore.dll)
  core_api.def     EXPORTS for the momcore_<i> entry points
  REPORT.md        counts, and the reason for every RAW export
"""
import argparse
import hashlib, collections, json, os, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))


def abi_class(t):
    """ABI class of a parameter or return type as the shim sees it: i4, f4, f8, i8, void, or None."""
    import clang.cindex as ci
    T = ci.TypeKind
    k = t.get_canonical().kind
    if k == T.VOID:
        return "void"
    if k in (T.POINTER, T.LVALUEREFERENCE, T.ENUM, T.BOOL, T.CHAR_S, T.CHAR_U, T.SCHAR, T.UCHAR, T.SHORT,
             T.USHORT, T.INT, T.UINT, T.LONG, T.ULONG, T.WCHAR, T.CHAR16):
        return "i4"
    if k == T.FLOAT:
        return "f4"
    if k == T.DOUBLE:
        return "f8"
    if k in (T.LONGLONG, T.ULONGLONG):
        return "i8"
    return None   # records by value, arrays, member pointers, ...


_CC_NAMES = {1: "C", 2: "X86StdCall", 3: "X86FastCall", 4: "X86ThisCall"}


def calling_conv(t):
    """libclang's clang_getFunctionTypeCallingConv. The bundled Python bindings don't wrap it."""
    import ctypes
    import clang.cindex as ci
    fn = ci.conf.lib.clang_getFunctionTypeCallingConv
    fn.argtypes = [ci.Type]
    fn.restype = ctypes.c_int
    v = fn(t)
    return _CC_NAMES.get(v, f"cc{v}")


def cxx03_spelling(t):
    """Fully qualified spelling (nested types, std::) that a C++03 compiler accepts."""
    sp = t.get_canonical().spelling
    while ">>" in sp:
        sp = sp.replace(">>", "> >")
    return sp


def pod_like(t):
    """A record the core can return through a hidden pointer by plain assignment: no destructor, no
    virtuals, and only scalar, enum or nested pod-like fields (no pointers, so no game objects inside)."""
    import clang.cindex as ci
    T, K = ci.TypeKind, ci.CursorKind
    ct = t.get_canonical()
    if ct.kind == T.CONSTANTARRAY:
        return pod_like(ct.element_type)
    if ct.kind == T.RECORD:
        d = ct.get_declaration()
        # Template specializations (std::string, ...): libclang doesn't list an implicit instantiation's
        # members, so a destructor would go unseen. Never pod-like here.
        if d.kind not in (K.STRUCT_DECL, K.CLASS_DECL, K.UNION_DECL) or "<" in ct.spelling:
            return False
        fields = [ch for ch in d.get_children() if ch.kind == K.FIELD_DECL]
        if not fields:
            return False
        for ch in d.get_children():
            if ch.kind == K.DESTRUCTOR:
                return False
            if ch.kind == K.CXX_METHOD and ch.is_virtual_method():
                return False
            if ch.kind in (K.CXX_BASE_SPECIFIER, K.FIELD_DECL) and not pod_like(ch.type):
                return False
        return True
    return ct.kind not in (T.POINTER, T.LVALUEREFERENCE) and abi_class(ct) in ("i4", "f4", "f8", "i8")


# Python wrappers the exe constructs around game objects. Their constructors take the object pointer,
# which must be translated (a stand-in from the exe -> the core object).
CY_WRAPPERS = ("CyCity", "CyPlot", "CyUnit")

# Hand-written forwarders in shim/ShimXlate.cpp: the exe's own selection group (DESIGN §11).
# Hand-written forwarders: the exe's own selection group (shim/ShimXlate.cpp, DESIGN §11) and, since
# Phase 3b.4, Python publishing (the shim registers the Python classes: shim/pybind/manual.cpp).
MANUAL = {"??0CvSelectionGroupAI@@QAE@XZ": "shimGroupCtor", "??1CvSelectionGroupAI@@UAE@XZ": "shimGroupDtor",
          "?DLLPublishToPython@@YAXXZ": "shimPublishToPython"}
MANUAL_DECL = {"shimPublishToPython": 'extern "C" void __cdecl shimPublishToPython();'}

# Phase 4.2 part 1b: shim-native value classes (shim/ShimValues.cpp). The exe builds, keeps and destroys these
# itself, so their VC7.1 layout is the shim's business. mangled -> (function, stack argument bytes).
NATIVES = {
    "??0CvTalkingHeadMessage@@QAE@HHPBGPBDW4InterfaceMessageTypes@@1W4ColorTypes@@HH_N4@Z": ("shimNat_THM_ctor", 44),
    "??1CvTalkingHeadMessage@@UAE@XZ": ("shimNat_THM_dtor", 0),
    "?getDescription@CvTalkingHeadMessage@@QBEPBGXZ": ("shimNat_THM_getDescription", 0),
    "?getSound@CvTalkingHeadMessage@@QBEABVCvString@@XZ": ("shimNat_THM_getSound", 0),
    "?getIcon@CvTalkingHeadMessage@@QBEABVCvString@@XZ": ("shimNat_THM_getIcon", 0),
    "?getLength@CvTalkingHeadMessage@@QBEHXZ": ("shimNat_THM_getLength", 0),
    "?getFlashColor@CvTalkingHeadMessage@@QBE?AW4ColorTypes@@XZ": ("shimNat_THM_getFlashColor", 0),
    "?getX@CvTalkingHeadMessage@@QBEHXZ": ("shimNat_THM_getX", 0),
    "?getY@CvTalkingHeadMessage@@QBEHXZ": ("shimNat_THM_getY", 0),
    "?getOffScreenArrows@CvTalkingHeadMessage@@QBE_NXZ": ("shimNat_THM_getOffScreenArrows", 0),
    "?getOnScreenArrows@CvTalkingHeadMessage@@QBE_NXZ": ("shimNat_THM_getOnScreenArrows", 0),
    "?getTurn@CvTalkingHeadMessage@@QBEHXZ": ("shimNat_THM_getTurn", 0),
    "?getMessageType@CvTalkingHeadMessage@@QBE?AW4InterfaceMessageTypes@@XZ": ("shimNat_THM_getMessageType", 0),
    "?getFromPlayer@CvTalkingHeadMessage@@QBE?AW4PlayerTypes@@XZ": ("shimNat_THM_getFromPlayer", 0),
    "?getTarget@CvTalkingHeadMessage@@QBE?AW4ChatTargetTypes@@XZ": ("shimNat_THM_getTarget", 0),
    "?setLength@CvTalkingHeadMessage@@QAEXH@Z": ("shimNat_THM_setLength", 4),
    "?setShown@CvTalkingHeadMessage@@QAEX_N@Z": ("shimNat_THM_setShown", 4),
    "?setTarget@CvTalkingHeadMessage@@QAEXW4ChatTargetTypes@@@Z": ("shimNat_THM_setTarget", 4),
    "?setFromPlayer@CvTalkingHeadMessage@@QAEXW4PlayerTypes@@@Z": ("shimNat_THM_setFromPlayer", 4),
    "??0CvGlobeLayerData@@QAE@W4GlobeLayerTypes@@@Z": ("shimNat_GLD_ctor", 4),
    "??0CvGlobeLayerData@@QAE@ABU0@@Z": ("shimNat_GLD_copy", 4),
    "??1CvGlobeLayerData@@QAE@XZ": ("shimNat_GLD_dtor", 0),
    "??0CvPlotIndicatorData@@QAE@XZ": ("shimNat_PID_ctor", 0),
    "??0CvPlotIndicatorData@@QAE@ABU0@@Z": ("shimNat_PID_copy", 4),
    "??1CvPlotIndicatorData@@QAE@XZ": ("shimNat_PID_dtor", 0),
    "??1CvFlyoutMenuData@@QAE@XZ": ("shimNat_FMD_dtor", 0),
    "??1CvWBData@@QAE@XZ": ("shimNat_WBD_dtor", 0),
}
for _m, (_fn, _n) in NATIVES.items():
    MANUAL[_m] = _fn
    MANUAL_DECL[_fn] = (f'extern "C" void __fastcall {_fn}(void* self, int edx'
                        + "".join(f", int s{k}" for k in range(_n // 4)) + ");")

SHIM_CTYPE = {"i4": "int", "f4": "float", "f8": "double", "i8": "__int64", "void": "void"}


# Phase 4.2 part 1a: strings cross as (characters, length) plus, for results, a sink the core writes into
# (shim/ShimCoreAbi.h ShimStrSink). Kinds: W = CvWString/std::wstring, A = CvString/std::string,
# B = CvWStringBuffer. The shim side uses VC7.1's own std::basic_string (CvWString/CvString add no fields).
STR_CH = {"W": "unsigned short", "A": "char", "B": "unsigned short"}


def string_kind(t):
    """(kind, form, base spelling) for a string type: form 'val', 'cref', 'ref' or 'ptr'; None otherwise."""
    ct = t.get_canonical()
    form = "val"
    if ct.kind.name == "LVALUEREFERENCE":
        ct = ct.get_pointee().get_canonical()
        form = "cref" if ct.is_const_qualified() else "ref"
    elif ct.kind.name == "POINTER":
        ct = ct.get_pointee().get_canonical()
        form = "ptr"
        if ct.kind.name != "RECORD":
            return None
    if ct.kind.name != "RECORD":
        return None
    n = ct.get_declaration().spelling
    if n == "CvWStringBuffer":
        return ("B", form, "CvWStringBuffer")
    if n == "CvWString":
        return ("W", form, "CvWString")
    if n == "CvString":
        return ("A", form, "CvString")
    if n == "basic_string" and ct.get_num_template_arguments() >= 1:
        a = ct.get_template_argument_type(0).get_canonical().kind.name
        return ("A" if a in ("CHAR_S", "SCHAR") else "W", form, cxx03_spelling(ct).replace("const ", "").strip())
    return None


# Phase 4.2 part 1b: std containers and value records cross as serialized images (shim/ShimSer.h).
SER_CONTAINERS = ("vector", "list", "map")
SER_RECORDS = ("CvTalkingHeadMessage", "CvFlyoutMenuData", "CvWBData", "CvGlobeLayerData", "CvPlotIndicatorData")


SER_BITWISE_RECORDS = ("NiColorA", "NiColor", "NiPoint2", "CvWidgetDataStruct")   # scalars only
SER_STRINGS = ("CvString", "CvWString")


def ser_leaf_check(t, where):
    """Every type inside a serialized container must have a codec in ShimSer.h, not fall through to the bitwise
    default (a std::wstring key copied bitwise broke CvDllTranslator::initializeTags' tag map)."""
    ct = t.get_canonical()
    k = ct.kind.name
    if k in ("POINTER", "ENUM") or k in ("INT", "UINT", "SHORT", "USHORT", "CHAR_S", "SCHAR", "UCHAR",
                                           "BOOL", "FLOAT", "DOUBLE", "LONG", "ULONG", "WCHAR"):
        return
    if k != "RECORD":
        sys.exit(f"ser: no codec for {t.spelling} ({k}) in {where}")
    d = ct.get_declaration()
    n = d.spelling
    if n in SER_RECORDS or n in SER_BITWISE_RECORDS or n in SER_STRINGS or n == "CvStatBase":
        return
    if d.semantic_parent.spelling == "std":
        if n == "basic_string":
            return
        if n in ("vector", "list"):
            return ser_leaf_check(ct.get_template_argument_type(0), where)
        if n in ("map", "pair"):
            ser_leaf_check(ct.get_template_argument_type(0), where)
            return ser_leaf_check(ct.get_template_argument_type(1), where)
    sys.exit(f"ser: no codec for {t.spelling} in {where}")


def ser_kind(t):
    """(form, type spelling) for a container/record passed by reference or pointer: form 'cref', 'ref', 'ptr'."""
    ct = t.get_canonical()
    if ct.kind.name == "LVALUEREFERENCE":
        r = ct.get_pointee()
        form = "cref" if r.get_canonical().is_const_qualified() else "ref"
    elif ct.kind.name == "POINTER":
        r = ct.get_pointee()
        form = "ptr"
    else:
        return None
    rc = r.get_canonical()
    if rc.kind.name != "RECORD":
        return None
    d = rc.get_declaration()
    if d.spelling in SER_CONTAINERS and d.semantic_parent.spelling == "std":
        pass
    elif d.spelling in SER_RECORDS and form == "cref":
        pass
    else:
        return None
    ser_leaf_check(rc, cxx03_spelling(t))
    sp = cxx03_spelling(t)
    sp = sp.rstrip("&* ").strip()
    if sp.startswith("const "):
        sp = sp[6:].strip()
    return (form, sp)


def parse_params(c):
    params = []
    for a in c.get_arguments():
        k = abi_class(a.type)
        sk = string_kind(a.type)
        if sk and sk[1] == "val":
            k = "strval"   # a string object by value on the stack (CvEventReporter::chat)
        if k is None or k == "void":
            return params, f"takes {a.type.spelling} by value"
        ct = a.type.get_canonical()
        # Pointer or reference (same at the ABI level): a pointee that is a wrapped exe interface or stream
        # gets wrapped (FDataStreamBase& in CvPopupInfo::read, ...).
        pointee = ct.get_pointee().get_declaration().spelling if ct.kind.name in ("POINTER", "LVALUEREFERENCE") else None
        # std::vector<Family*>& : the elements are game-object pointers (CvGame::getPlotUnits)
        vec_family, vec_out = None, False
        if ct.kind.name == "LVALUEREFERENCE":
            r = ct.get_pointee()
            if r.spelling.replace("const ", "").startswith("std::vector<") and r.get_num_template_arguments() >= 1:
                vec_family = shimtypes.family_ptr(r.get_template_argument_type(0))
                vec_out = not r.is_const_qualified()
        params.append({"cls": k, "type": cxx03_spelling(a.type), "pointee": pointee,
                       "family": shimtypes.family_ptr(a.type), "vec_family": vec_family, "vec_out": vec_out,
                       "str": sk, "ser": ser_kind(a.type)})
    return params, None


def analyze(manifest, src):
    import clang.cindex as ci
    import dump_layouts as dl
    global shimtypes
    import shimtypes
    ci.Config.set_library_file(os.environ.get("LIBCLANG", "/usr/lib/llvm-18/lib/libclang-18.so.1"))
    K = ci.CursorKind
    syms = json.load(open(manifest))["symbols"]
    names = sorted({s["mangled"] for s in syms})
    kind = {s["mangled"]: s["kind"] for s in syms}
    td = tempfile.mkdtemp()
    args, probe = dl.prepare(os.path.abspath(src), [], td)
    tu = ci.Index.create().parse(probe, args=["--driver-mode=cl"] + args)
    errs = [d for d in tu.diagnostics if d.severity >= ci.Diagnostic.Error]
    if errs:
        sys.exit("parse errors:\n" + "\n".join(str(e) for e in errs[:10]))
    want = set(names)
    decl = {}
    for c in tu.cursor.walk_preorder():
        if c.kind in (K.CXX_METHOD, K.CONSTRUCTOR, K.DESTRUCTOR, K.FUNCTION_DECL, K.CONVERSION_FUNCTION):
            try:
                m = c.mangled_name
            except Exception:
                continue
            if m in want and m not in decl:
                decl[m] = c

    out = []
    for i, n in enumerate(names):
        e = {"index": i, "mangled": n, "mode": "RAW", "why": None}
        out.append(e)
        c = decl.get(n)
        if (kind[n] == "ctor" and c is not None and c.kind == K.CONSTRUCTOR
                and c.semantic_parent.spelling in CY_WRAPPERS):
            params, bad = parse_params(c)
            if not bad and all(p["family"] for p in params):
                e.update({"mode": "FWD", "why": None, "form": "ctor", "member": True, "static": False,
                          "cls": cxx03_spelling(c.semantic_parent.type), "const": False,
                          "name": c.spelling, "ret": "i4", "ret_type": "void", "ret_family": None,
                          "this_family": None, "where": c.semantic_parent.spelling + "::" + c.spelling,
                          "params": params})
                continue
        if kind[n] in ("ctor", "dtor", "assign"):
            e["why"] = kind[n]; continue
        if c is None:
            e["why"] = "not declared in the headers"; continue
        if c.kind not in (K.CXX_METHOD, K.FUNCTION_DECL):
            e["why"] = c.kind.name.lower(); continue
        if c.type.is_function_variadic():
            e["why"] = "varargs"; continue
        if c.kind == K.CXX_METHOD and c.access_specifier != ci.AccessSpecifier.PUBLIC:
            e["why"] = "non-public member"; continue
        if c.kind == K.CXX_METHOD and c.is_pure_virtual_method():
            e["why"] = "pure virtual"; continue
        if c.spelling.startswith("operator"):
            e["why"] = "operator"; continue
        ret = abi_class(c.result_type)
        form = "plain"
        rsk = string_kind(c.result_type)
        if rsk and rsk[1] == "val" and c.kind == K.CXX_METHOD and not c.is_static_method():
            form, ret = "retstr", "i4"
        if ret is None:
            # Member functions return every record through a hidden pointer (VC7.1 __thiscall: first stack
            # argument, returned in eax). Forward the simple ones; strings and the like stay RAW.
            if (c.kind == K.CXX_METHOD and not c.is_static_method() and pod_like(c.result_type)):
                form, ret = "retptr", "i4"
            else:
                e["why"] = f"returns {c.result_type.spelling} by value"; continue
        params, bad = parse_params(c)
        if bad:
            e["why"] = bad; continue
        cc = calling_conv(c.type)
        is_member = c.kind == K.CXX_METHOD and not c.is_static_method()
        if is_member and cc != "X86ThisCall":
            e["why"] = f"member with calling convention {cc}"; continue
        if not is_member and cc != "C":
            e["why"] = f"calling convention {cc}"; continue
        e.update({
            "mode": "FWD", "why": None, "form": form,
            "member": is_member,
            "static": c.kind == K.CXX_METHOD and c.is_static_method(),
            "cls": cxx03_spelling(c.semantic_parent.type) if c.kind == K.CXX_METHOD else None,
            "const": c.kind == K.CXX_METHOD and c.is_const_method(),
            "name": c.spelling,
            "ret": ret, "ret_type": cxx03_spelling(c.result_type),
            "ret_family": shimtypes.family_ptr(c.result_type) if form == "plain" else None,
            "ret_str": rsk,
            "ret_ser": ser_kind(c.result_type) if form == "plain" else None,
            "this_family": shimtypes.family_of_decl(c.semantic_parent) if is_member else None,
            "entity_this": is_member and c.semantic_parent.spelling == "CvDLLEntity",
            "where": (c.semantic_parent.spelling + "::" if c.kind == K.CXX_METHOD else "") + c.spelling,
            "params": params,
        })

    # RAW exports that still touch proxied families get a translating thunk instead of a bare jump:
    #   thunk:  member of a family class, no family params or return: translate `this` (ecx), then
    #           tail-jump to the core's own export (return values and stack arguments pass untouched).
    #   retfwd: free cdecl function taking scalars or simple records by value and returning a family
    #           pointer (::getUnit(IDInfo), ::getCity(IDInfo)): call the core export, translate the result.
    for e in out:
        if e["mangled"] in MANUAL:
            e["mode"] = "RAW"
            e["manual"] = MANUAL[e["mangled"]]
            e["why"] = "shim-owned (" + MANUAL[e["mangled"]] + ")"
            continue
        c = decl.get(e["mangled"])
        if e["mode"] != "RAW" or c is None or kind[e["mangled"]] in ("ctor", "dtor", "assign"):
            continue
        args = list(c.get_arguments())
        if c.kind == K.CXX_METHOD and not c.is_static_method() and calling_conv(c.type) == "X86ThisCall":
            fam = shimtypes.family_of_decl(c.semantic_parent)
            if (fam and not any(shimtypes.family_ptr(a.type) for a in args)
                    and not shimtypes.family_ptr(c.result_type)):
                e["thunk"] = {"family": fam, "where": c.semantic_parent.spelling + "::" + c.spelling}
        elif c.kind == K.FUNCTION_DECL and calling_conv(c.type) == "C":
            rf = shimtypes.family_ptr(c.result_type)
            ps = []
            for a in args:
                k = abi_class(a.type)
                if k in ("i4", "f4", "f8", "i8") and not shimtypes.family_ptr(a.type):
                    ps.append(SHIM_CTYPE[k])
                elif k is None and pod_like(a.type) and a.type.get_size() > 0 and a.type.get_size() % 4 == 0:
                    ps.append(f"ShimBlob{a.type.get_size()}")
                else:
                    ps = None
                    break
            if rf and ps is not None:
                e["retfwd"] = {"family": rf, "params": ps, "where": c.spelling}
    return out


CORE_HEADERS = ("CvInitCore.h", "CvXMLLoadUtility.h", "CvReplayInfo.h", "CvDiploParameters.h",
                "CvPopupInfo.h", "CvPopupReturn.h", "CvArtFileMgr.h", "CvDLLButtonPopup.h",
                "CvDLLWidgetData.h", "CvDllTranslator.h", "CvEventReporter.h", "CvFractal.h",
                "CvGameTextMgr.h", "CvInfoWater.h", "CvMapGenerator.h", "CvMessageControl.h",
                "CvMessageData.h", "CvStatistics.h", "CyArgsList.h", "CyCity.h", "CyPlot.h", "CyUnit.h",
                "CvDLLEntity.h")


def emit(entries, outdir, manifest):
    os.makedirs(outdir, exist_ok=True)
    # Exe service interfaces with generated wrappers (tools/gen_ifaces.py): a pointer to one of these
    # passed into the core through an export (CvGlobals::setDLLIFace) is replaced by its wrapper.
    ifp = os.path.join(outdir, "ifaces.json")
    ifaces = set(json.load(open(ifp))) if os.path.exists(ifp) else set()
    hdr = "GENERATED by tools/gen_shim.py from " + os.path.relpath(manifest, ROOT) + ". Do not edit."
    N = len(entries)
    FWD = [e for e in entries if e["mode"] == "FWD"]

    with open(os.path.join(outdir, "exports.rsp"), "w") as f:
        for e in entries:
            f.write(f"/EXPORT:{e['mangled']}\n")

    with open(os.path.join(outdir, "stubs.s"), "w") as f:
        f.write(f"# {hdr}\n\t.text\n")
        for e in entries:
            n = e["mangled"]
            f.write(f'\t.globl\t"{n}"\n\t.def\t"{n}"; .scl 2; .type 32; .endef\n\t.p2align\t4, 0x90\n'
                    f'"{n}":\n\tjmpl\t*_g_shimTable+{e["index"] * 4}\n')

    with open(os.path.join(outdir, "symbols.inc"), "w") as f:
        f.write(f"// {hdr}\n#define SHIM_NUM_SYMBOLS {N}\n")
        f.write("static const char* const g_shimSymbols[SHIM_NUM_SYMBOLS] = {\n")
        for e in entries:
            f.write(f'\t"{e["mangled"]}",\n')
        f.write("};\n// Core entry point per index (NULL: RAW, jump straight to the mangled export).\n")
        f.write("static const char* const g_coreEntries[SHIM_NUM_SYMBOLS] = {\n")
        for e in entries:
            if e["mode"] == "FWD":
                f.write(f'\t"momcore_{e["index"]}",\n')
            elif e.get("thunk") or e.get("retfwd") or e.get("manual"):
                f.write(f'\t"{e["mangled"]}",\n')   # the core's own export
            else:
                f.write("\tNULL,\n")
        f.write("};\n")

    # ---- shim side ----
    with open(os.path.join(outdir, "forwarders.cpp"), "w") as f:
        f.write(f"// {hdr}\n// Typed forwarders: exe -> stub -> shimfwd_<i> -> momcore_<i> in MoMCore.dll.\n")
        f.write('#include "../ShimTable.h"\n#include "../ShimXlate.h"\n')
        f.write('#include <string>\n#include <new>\n#include "../ShimStr.h"\n')
        f.write('extern "C" void shimSerFree(void*);   // generated/sercalls.cpp\n')
        f.write('\n#pragma warning(disable: 4100)\n\n')
        sites = []
        def site(name):
            sites.append(name)
            return f"SHIM_SITE_FWD({len(sites) - 1})"
        api_sig = []   # per forwarder: what crosses to the core (fingerprinted, checked at attach)
        STRK = {"W": 0, "A": 1, "B": 2}
        ser_types, sercalls = {}, []   # part 1b: what generated/sercalls.cpp must provide
        STRT = {"W": "std::basic_string<unsigned short>", "A": "std::string"}
        for e in FWD:
            i = e["index"]
            ret = SHIM_CTYPE[e["ret"]]
            ps = [(STRT[p["str"][0]] if p["cls"] == "strval" else SHIM_CTYPE[p["cls"]]) for p in e["params"]]
            fargs = ", ".join(f"{t} a{j}" for j, t in enumerate(ps))
            cargs = ", ".join(f"a{j}" for j in range(len(ps)))
            # Strings (part 1a): replace each string argument by (chars, length[, sink]) for the core.
            spre, sargs, stypes, spost = "", [], [], ""
            for j, p in enumerate(e["params"]):
                sr = p.get("ser")
                if sr:
                    # Containers/records (part 1b): a serialized image in, a sink for the result.
                    nm = f"{i}_{j}"
                    ser_types[sr[1]] = 1
                    sercalls.append(("param", nm, sr[1]))
                    if p.get("vec_family") or "CvPlotIndicatorData" in sr[1]:
                        # elements are game-object pointers the core overwrites anyway (it clears first):
                        # don't translate whatever stale pointers the exe left in it
                        spre += f"const void* p{j} = 0; int n{j} = 0; "
                    else:
                        spre += f"const void* p{j}; int n{j}; void* h{j} = shimSerPut_{nm}((const void*)a{j}, &p{j}, &n{j}); "
                        spost += f"shimSerFree(h{j}); "
                    sargs += [f"p{j}", f"n{j}"]
                    stypes += ["const void*", "int"]
                    if sr[0] == "ref":
                        spre += f"ShimStrSink s{j} = {{ &shimSerGet_{nm}, (void*)a{j} }}; "
                        sargs.append(f"s{j}")
                        stypes.append("ShimStrSink")
                    continue
                sk = p.get("str")
                if not sk:
                    sargs.append(f"a{j}")
                    stypes.append(ps[j])
                    continue
                k, fm = STRK[sk[0]], sk[1]
                addr = f"(const void*)&a{j}" if fm == "val" else f"(const void*)a{j}"
                spre += f"const void* p{j}; int n{j}; shimStrIn({k}, {addr}, &p{j}, &n{j}); "
                sargs += [f"p{j}", f"n{j}"]
                stypes += ["const void*", "int"]
                if fm in ("ref", "ptr"):
                    spre += f"ShimStrSink s{j} = {{ shimStrSinkFn({k}), (void*)a{j} }}; "
                    sargs.append(f"s{j}")
                    stypes.append("ShimStrSink")
            rser = e.get("ret_ser")
            if rser:
                # a container returned by reference/pointer: a shim-owned mirror per (object, index argument)
                ser_types[rser[1]] = 1
                sercalls.append(("ret", str(i), rser[1]))
                key = next((f"a{j}" for j, p in enumerate(e["params"]) if p["cls"] == "i4"), "0")
                spre += (f"void* rr = shimSerSlot_{i}((void*)self, (int){key}); "
                         f"ShimStrSink rs = {{ &shimSerRetSink_{i}, rr }}; ")
                sargs.append("rs")
                stypes.append("ShimStrSink")
            rsk = e.get("ret_str")
            if rsk and e.get("form", "plain") == "plain":
                # a string returned by reference: a shim-owned copy from a per-site ring
                site('export ' + e['where'] + ' return string')
                spre += (f"void* rr = shimStrRing({STRK[rsk[0]]}, {len(sites) - 1}); "
                         f"ShimStrSink rs = {{ shimStrSinkFn({STRK[rsk[0]]}), rr }}; ")
                sargs.append("rs")
                stypes.append("ShimStrSink")
            for kind_, nm_, _t in [x for x in sercalls if x[1] == str(i) or x[1].startswith(f"{i}_")]:
                if kind_ == "param":
                    f.write(f'extern "C" void* shimSerPut_{nm_}(const void*, const void**, int*);\n'
                            f'extern "C" void __cdecl shimSerGet_{nm_}(void*, const void*, int);\n')
                else:
                    f.write(f'extern "C" void* shimSerSlot_{nm_}(void*, int);\n'
                            f'extern "C" void __cdecl shimSerRetSink_{nm_}(void*, const void*, int);\n'
                            f'extern "C" void* shimSerRetObj_{nm_}(void*);\n')
            f.write(f"// {e['mangled']}\n")
            form = e.get("form", "plain")
            if form == "retstr":
                k = STRK[rsk[0]]
                self_wrap = (f"self = shimToCore(SHIMFAM_{e['this_family']}, self, {site('export ' + e['where'] + ' this')}); "
                             if e.get("this_family") else "")
                ftype = "void (__cdecl*)(" + ", ".join(["void*"] + stypes + ["ShimStrSink"]) + ")"
                f.write(f"static void* __fastcall shimfwd_{i}(void* self, int /*edx*/, void* r" + (", " + fargs if fargs else "") + ")\n")
                f.write("{ " + self_wrap + spre + f"shimStrConstruct({k}, r); ShimStrSink rs = {{ shimStrSinkFn({k}), r }}; "
                        f"(({ftype})g_coreFn[{i}])(" + ", ".join(["self"] + sargs + ["rs"]) + "); return r; }\n")
                api_sig.append(f"{i}:retstr:{stypes}")
                continue
            if form in ("ctor", "retptr"):
                # ctor: construct in the exe's memory (self), return self.
                # retptr: hidden return pointer r (first stack argument), returned in eax.
                extra = "" if form == "ctor" else ", void* r"
                ftype = f"void (__cdecl*)(void*{', void*' if form == 'retptr' else ''}" + "".join(", " + t for t in ps) + ")"
                call = (f"(({ftype})g_coreFn[{i}])(self{', r' if form == 'retptr' else ''}"
                        + (", " + cargs if cargs else "") + ")")
                f.write(f"static void* __fastcall shimfwd_{i}(void* self, int /*edx*/{extra}"
                        + (", " + fargs if fargs else "") + ")\n")
                wraps = ""
                if e.get("this_family"):
                    wraps += (f"self = shimToCore(SHIMFAM_{e['this_family']}, self, "
                              f"{site('export ' + e['where'] + ' this')}); ")
                for j, p in enumerate(e["params"]):
                    if p.get("family"):
                        wraps += (f"a{j} = (int)shimToCore(SHIMFAM_{p['family']}, (void*)a{j}, "
                                  f"{site('export ' + e['where'] + ' param ' + str(j))}); ")
                if form == "ctor":
                    # self is the exe's memory for the wrapper object, not a game object: hand it back as is.
                    f.write("{ void* mem = self; " + wraps + call.replace("(self", "(mem", 1) + "; return mem; }\n")
                else:
                    f.write("{ " + wraps + call + "; return r; }\n")
                continue
            cret = "void" if ((rsk or rser) and form == "plain") else ret
            if e["member"]:
                ftype = f"{cret} (__cdecl*)(void*" + "".join(", " + t for t in stypes) + ")"
                call = f"(({ftype})g_coreFn[{i}])(self" + "".join(", " + a for a in sargs) + ")"
                f.write(f"static {ret} __fastcall shimfwd_{i}(void* self, int /*edx*/"
                        + (", " + fargs if fargs else "") + ")\n")
            else:
                ftype = f"{cret} (__cdecl*)(" + (", ".join(stypes) if stypes else "void") + ")"
                call = f"(({ftype})g_coreFn[{i}])(" + ", ".join(sargs) + ")"
                f.write(f"static {ret} __cdecl shimfwd_{i}({fargs if fargs else 'void'})\n")
            wraps = ""   # interface/stream pointers pass as the exe's; the core wraps them (core_ifaces.cpp)
            # game-object translation (DESIGN §4.4): exe -> core for `this` and params, core -> exe for returns
            if e.get("this_family"):
                wraps += (f"self = shimToCore(SHIMFAM_{e['this_family']}, self, "
                          f"{site('export ' + e['where'] + ' this')}); ")
            if e.get("entity_this"):
                wraps += f"self = shimEntityToCore(self, {site('export ' + e['where'] + ' this')}); "
            post = spost
            for j, p in enumerate(e["params"]):
                if p.get("family"):
                    wraps += (f"a{j} = (int)shimToCore(SHIMFAM_{p['family']}, (void*)a{j}, "
                              f"{site('export ' + e['where'] + ' param ' + str(j))}); ")
                if p.get("vec_family"):
                    sid = site('export ' + e['where'] + ' param ' + str(j) + ' elements')
                    if p.get("vec_out"):
                        # Out-parameter: the core empties and refills it (CvGame::getPlotUnits erases first).
                        # Don't touch what the exe left in it: stale pointers, possibly to freed memory.
                        post += f"shimVecToExe(SHIMFAM_{p['vec_family']}, (void*)a{j}, {sid}); "
                    else:
                        wraps += f"shimVecToCore(SHIMFAM_{p['vec_family']}, (void*)a{j}, {sid}); "
            if e.get("ret_family"):
                call = (f"(int)shimToExe(SHIMFAM_{e['ret_family']}, (void*){call}, "
                        f"{site('export ' + e['where'] + ' return')})")
            api_sig.append(f"{i}:{form}:{cret}:{stypes}")
            if rser:
                f.write("{ " + wraps + spre + call + "; " + post + f"return (int)shimSerRetObj_{i}(rr); }}\n")
            elif rsk and form == "plain":
                f.write("{ " + wraps + spre + call + "; " + post + "return (int)rr; }\n")
            elif post:
                body = (call + "; " + post) if ret == "void" else f"{ret} r_ = {call}; {post}return r_;"
                f.write("{ " + wraps + spre + body + " }\n")
            else:
                f.write("{ " + wraps + spre + ("" if ret == "void" else "return ") + call + "; }\n")
        # RAW exports with translating thunks / return forwarders (see analyze)
        fam_index = {fam: k for k, fam in enumerate(shimtypes.FAMILIES)}
        blobs = sorted({p for e in entries if e.get("retfwd") for p in e["retfwd"]["params"] if p.startswith("ShimBlob")})
        for b in blobs:
            f.write(f"struct {b} {{ int a[{int(b[8:]) // 4}]; }};\n")
        for e in entries:
            i = e["index"]
            if e.get("thunk"):
                t = e["thunk"]
                site('export ' + t['where'] + ' this')
                site_id = len(sites) - 1          # SHIM_SITE_FWD(n) == n (table 0)
                f.write(f"// {e['mangled']}\n// thunk: translate this (ecx), tail-jump to the core export\n"
                        f"static __declspec(naked) void shimfwd_{i}()\n{{\n\t__asm\n\t{{\n"
                        f"\t\tpush {site_id}\n\t\tpush ecx\n\t\tpush {fam_index[t['family']]}\n"
                        f"\t\tcall shimToCore\n\t\tadd esp, 12\n\t\tmov ecx, eax\n"
                        f"\t\tjmp dword ptr [g_coreFn + {4 * i}]\n\t}}\n}}\n")
            elif e.get("retfwd"):
                r = e["retfwd"]
                ps = r["params"]
                fargs = ", ".join(f"{t} a{j}" for j, t in enumerate(ps)) or "void"
                cargs = ", ".join(f"a{j}" for j in range(len(ps)))
                ftype = "int (__cdecl*)(" + (", ".join(ps) or "void") + ")"
                sid = site('export ' + r['where'] + ' return')
                f.write(f"// {e['mangled']}\n// return forwarder: call the core export, translate the result\n"
                        f"static int __cdecl shimfwd_{i}({fargs})\n"
                        f"{{ return (int)shimToExe(SHIMFAM_{r['family']}, (void*)(({ftype})g_coreFn[{i}])({cargs}), {sid}); }}\n")
        for e in entries:
            if e.get("manual"):
                decl = MANUAL_DECL.get(e["manual"], f"extern \"C\" void __fastcall {e['manual']}(void* self, int edx);")
                f.write(f"{decl}   // {e['mangled']}\n")
        # Part 1b: per-site (de)serializers on the shim side, compiled with the game headers (VC7.1 layouts).
        u_core = site("serialize CvPlotIndicatorData::m_pUnit (exe -> core)")
        u_exe = site("serialize CvPlotIndicatorData::m_pUnit (core -> exe)")
        with open(os.path.join(outdir, "sercalls.cpp"), "w") as g:
            g.write(f"// {hdr}\n// Shim side of containers/records crossing as images (shim/ShimSer.h).\n")
            g.write('#include "CvGameCoreDLL.h"\n#include "CvTalkingHeadMessage.h"\n#include "CvGameTextMgr.h"\n'
                    '#include "CvEventReporter.h"\n#include "CvDiploParameters.h"\n#include "CvPopupInfo.h"\n'
                    '#include "CvInfos.h"\n#include <map>\n#include "../ShimXlate.h"\n')
            g.write(f"#define SHIM_SER_UNIT_TO_CORE(p) shimToCore(SHIMFAM_Unit, (void*)(p), {u_core})\n"
                    f"#define SHIM_SER_UNIT_TO_EXE(p) shimToExe(SHIMFAM_Unit, (void*)(p), {u_exe})\n"
                    "#define SHIM_SER_THM_LINK   // defined in ShimValues.cpp\n#include \"../ShimSer.h\"\n\n"
                    'extern "C" void shimSerFree(void* h) { delete (ShimSerW*)h; }\n\n')
            for kind_, nm_, t in sercalls:
                if kind_ == "param":
                    g.write(f'extern "C" void* shimSerPut_{nm_}(const void* o, const void** pp, int* pn)\n'
                            f'{{ ShimSerW* w = new ShimSerW; ShimSerT< {t} >::put(*w, *(const {t}*)o); '
                            f'*pp = w->b.empty() ? (const void*)"" : (const void*)&w->b[0]; *pn = (int)w->b.size(); return w; }}\n'
                            f'extern "C" void __cdecl shimSerGet_{nm_}(void* c, const void* p, int n) '
                            f'{{ shimSerDecode(p, n, *({t}*)c); }}\n')
                else:
                    g.write(f'struct ShimSerSlot_{nm_} {{ {t} c; std::vector<char> last; bool bNull, bInit; '
                            f'ShimSerSlot_{nm_}() : bNull(false), bInit(false) {{}} }};\n'
                            f'extern "C" void* shimSerSlot_{nm_}(void* self, int key)\n'
                            f'{{ static std::map<std::pair<void*, int>, ShimSerSlot_{nm_}*> s_m; '
                            f'ShimSerSlot_{nm_}*& s = s_m[std::make_pair(self, key)]; if (s == 0) s = new ShimSerSlot_{nm_}; return s; }}\n'
                            f'extern "C" void __cdecl shimSerRetSink_{nm_}(void* ctx, const void* p, int n)\n'
                            f'{{ ShimSerSlot_{nm_}* s = (ShimSerSlot_{nm_}*)ctx; s->bNull = n < 0; if (n < 0) return;\n'
                            f'  // unchanged since the last call: keep the mirror (and the addresses the exe may hold into it)\n'
                            f'  if (s->bInit && (int)s->last.size() == n && (n == 0 || memcmp(&s->last[0], p, n) == 0)) return;\n'
                            f'  s->bInit = true; s->last.assign((const char*)p, (const char*)p + n); shimSerDecode(p, n, s->c); }}\n'
                            f'extern "C" void* shimSerRetObj_{nm_}(void* ctx) '
                            f'{{ ShimSerSlot_{nm_}* s = (ShimSerSlot_{nm_}*)ctx; return s->bNull ? 0 : (void*)&s->c; }}\n')
        sig_val = int(hashlib.sha1("\n".join(api_sig).encode()).hexdigest()[:8], 16) & 0x7fffffff
        emit.api_sig = sig_val
        f.write(f"\n// Fingerprint of every core entry signature above; MoMCore.dll must report the same (momcore_apiSig).\n"
                f"extern \"C\" unsigned shimApiSig() {{ return 0x{sig_val:08X}u; }}\n")
        f.write(f"\nextern \"C\" void* const g_shimFwd[{N}] = {{\n")
        for e in entries:
            if e.get("manual"):
                f.write(f"\t(void*)&{e['manual']},\n")
            else:
                f.write(f"\t(void*)&shimfwd_{e['index']},\n" if (e["mode"] == "FWD" or e.get("thunk") or e.get("retfwd")) else "\t0,\n")
        f.write("};\n")
        f.write(f"\n// Translation site names (ShimXlate audit log).\nextern \"C\" const int g_xlateSitesFwdCount = {len(sites)};\n"
                f"extern \"C\" const char* const g_xlateSitesFwd[{max(len(sites), 1)}] = {{\n")
        for nm in sites or ["(none)"]:
            f.write(f'\t"{nm}",\n')
        f.write("};\n")

    # ---- core side ----
    with open(os.path.join(outdir, "core_api.cpp"), "w") as f:
        f.write(f"// {hdr}\n// C entry points the shim's forwarders call. Compiled into MoMCore.dll.\n")
        f.write('#include "CvGameCoreDLL.h"\n#include <new>\n#include "ShimHooks.h"   // ShimStrSink (strings cross as characters)\n#include "core_ifaces.h"   // interface adapters (part 1c)\n')
        for h in CORE_HEADERS:
            f.write(f'#include "{h}"\n')
        f.write('#include "CvTalkingHeadMessage.h"\n#include "CvInfos.h"\n#include "../ShimSer.h"   // part 1b: containers/records as images\n')
        f.write("\n#pragma warning(disable: 4100)\n\n")
        for e in FWD:
            i = e["index"]
            ps = [p["type"] for p in e["params"]]
            fargs = ", ".join(f"{t} a{j}" for j, t in enumerate(ps))
            cargs = ", ".join(f"a{j}" for j in range(len(ps)))
            form = e.get("form", "plain")
            if form == "ctor":
                f.write(f"// {e['mangled']}\nextern \"C\" void __cdecl momcore_{i}(void* mem"
                        + (", " + fargs if fargs else "") + ")\n")
                f.write(f"{{ new (mem) {e['cls']}({cargs}); }}\n")
                continue
            if form == "retptr":
                selft = ("const " if e["const"] else "") + e["cls"] + "*"
                rt = e["ret_type"][6:] if e["ret_type"].startswith("const ") else e["ret_type"]
                f.write(f"// {e['mangled']}\nextern \"C\" void __cdecl momcore_{i}({selft} self, {rt}* r"
                        + (", " + fargs if fargs else "") + ")\n")
                f.write(f"{{ *r = self->{e['cls']}::{e['name']}({cargs}); }}\n")
                continue
            # Strings (part 1a): (chars, length[, sink]) in place of each string parameter.
            cpar, cargl, cpre, cpost = [], [], "", ""
            for j, p in enumerate(e["params"]):
                sr = p.get("ser")
                if sr:
                    t = sr[1]
                    cpar += [f"const void* a{j}p", f"int a{j}n"]
                    cpre += f"{t} a{j}v(ShimSerT< {t} >::make()); shimSerDecode(a{j}p, a{j}n, a{j}v); "
                    cargl.append(f"a{j}v")
                    if sr[0] == "ref":
                        cpar.append(f"ShimStrSink a{j}s")
                        cpost += f"shimSerSend(a{j}v, a{j}s); shimSerRelease(a{j}v); "
                    continue
                sk = p.get("str")
                if not sk:
                    cpar.append(f"{ps[j]} a{j}")
                    if p.get("pointee") in ifaces and ps[j].rstrip().endswith("&"):
                        cargl.append(f"*({p['pointee']}*)coreWrapIFace_{p['pointee']}((void*)&a{j})")
                    elif p.get("pointee") in ifaces:
                        cargl.append(f"({ps[j]})coreWrapIFace_{p['pointee']}((void*)a{j})")
                    else:
                        cargl.append(f"a{j}")
                    continue
                kind, fm, base = sk
                ch = STR_CH[kind]
                cpar += [f"const void* a{j}p", f"int a{j}n"]
                if kind == "B":
                    cpre += (f"CvWStringBuffer a{j}v; if (a{j}n > 0) {{ std::basic_string<{ch}> t{j}((const {ch}*)a{j}p, a{j}n); "
                             f"a{j}v.assign(t{j}.c_str()); }} ")
                else:
                    cpre += f"{base} a{j}v; if (a{j}n > 0) a{j}v.assign((const {ch}*)a{j}p, a{j}n); "
                cargl.append(f"(a{j}n < 0 ? NULL : &a{j}v)" if fm == "ptr" else f"a{j}v")
                if fm in ("ref", "ptr"):
                    cpar.append(f"ShimStrSink a{j}s")
                    if kind == "B":
                        cpost += (f"if (a{j}n >= 0) {{ const {ch}* q{j} = a{j}v.getCString(); "
                                  f"a{j}s.fn(a{j}s.ctx, q{j}, q{j} ? (int)wcslen(q{j}) : 0); }} ")
                    else:
                        cpost += f"if (a{j}n >= 0) a{j}s.fn(a{j}s.ctx, a{j}v.c_str(), (int)a{j}v.size()); "
            cargs = ", ".join(cargl)
            fargs = ", ".join(cpar)
            rsk = e.get("ret_str")
            rser = e.get("ret_ser")
            if rser:
                selft = ("const " if e["const"] else "") + e["cls"] + "*"
                head = f"{selft} self" if e["member"] else ""
                sig = ", ".join(x for x in [head] + cpar + ["ShimStrSink rs"] if x)
                tgt = (f"self->{e['cls']}::{e['name']}" if e["member"] else
                       (f"{e['cls']}::{e['name']}" if e["static"] else f"::{e['name']}"))
                get = f"{tgt}({cargs})" if rser[0] == "ptr" else f"&{tgt}({cargs})"
                f.write(f"// {e['mangled']}\nextern \"C\" void __cdecl momcore_{i}({sig})\n")
                # by template: in EXE_LAYOUT builds the returned type is a replica (Dev Source/ExeLayout.h)
                f.write("{ " + cpre + cpost + f"shimSerSendPtr({get}, rs); }}\n")
                continue
            if form == "retstr" or (rsk and form == "plain"):
                fargs = ", ".join(cpar + ["ShimStrSink rs"])
            if form == "retstr" or (rsk and form == "plain"):
                selft = ("const " if e["const"] else "") + e["cls"] + "*"
                head = f"{selft} self" if e["member"] else ""
                sig = ", ".join(x for x in [head, fargs] if x) or "void"
                tgt = (f"self->{e['cls']}::{e['name']}" if e["member"] else
                       (f"{e['cls']}::{e['name']}" if e["static"] else f"::{e['name']}"))
                rtype = "const " + rsk[2] + "&" if form == "plain" else rsk[2]
                f.write(f"// {e['mangled']}\nextern \"C\" void __cdecl momcore_{i}({sig})\n")
                f.write("{ " + cpre + f"{rtype} r = {tgt}({cargs}); " + cpost
                        + "rs.fn(rs.ctx, r.c_str(), (int)r.size()); }\n")
                continue
            if e["member"]:
                selft = ("const " if e["const"] else "") + e["cls"] + "*"
                sig = f"{selft} self" + (", " + fargs if fargs else "")
                call = f"self->{e['cls']}::{e['name']}({cargs})"   # qualified: non-virtual, like the export
            elif e["static"]:
                sig = fargs if fargs else "void"
                call = f"{e['cls']}::{e['name']}({cargs})"
            else:
                sig = fargs if fargs else "void"
                call = f"::{e['name']}({cargs})"
            f.write(f"// {e['mangled']}\nextern \"C\" {e['ret_type']} __cdecl momcore_{i}({sig})\n")
            if cpre or cpost:
                if e["ret"] == "void":
                    f.write("{ " + cpre + call + "; " + cpost + "}\n")
                else:
                    f.write("{ " + cpre + f"{e['ret_type']} r_ = {call}; " + cpost + "return r_; }\n")
            else:
                f.write("{ " + ("" if e["ret"] == "void" else "return ") + call + "; }\n")
        f.write(f"\n// Fingerprint of the entry signatures (the shim checks it at attach).\n"
                f"extern \"C\" unsigned __cdecl momcore_apiSig() {{ return 0x{emit.api_sig:08X}u; }}\n")

    with open(os.path.join(outdir, "core_api.def"), "w") as f:
        f.write(f"; {hdr}\nEXPORTS\n\tmomcore_attachShim\n\tmomcore_apiSig\n")
        for e in FWD:
            f.write(f"\tmomcore_{e['index']}\n")

    for stale in ("exports.def", "stubs.cpp"):
        p = os.path.join(outdir, stale)
        if os.path.exists(p):
            os.remove(p)


def report(entries, path):
    fwd = [e for e in entries if e["mode"] == "FWD"]
    raw = [e for e in entries if e["mode"] == "RAW"]
    why = collections.Counter((e["why"] or "?").split(" ")[0] for e in raw)
    with open(path, "w") as f:
        f.write("# Shim generator report\n\nGenerated by `tools/gen_shim.py`. Do not edit.\n\n")
        f.write(f"- Exports: **{len(entries)}**\n- Typed forwarders (FWD): **{len(fwd)}**\n"
                f"- Raw jumps (RAW): **{len(raw)}**\n\n## RAW by reason\n\n")
        for k, v in why.most_common():
            f.write(f"- {k}: {v}\n")
        f.write("\n## RAW exports\n\n| # | Reason | Symbol |\n|---|---|---|\n")
        for e in raw:
            f.write(f"| {e['index']} | {e['why']} | `{e['mangled']}` |\n")
    return len(fwd), len(raw), why


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--raw-only", action="store_true", help="Phase 3a: every export is a raw jump")
    ap.add_argument("--manifest", default=os.path.join(ROOT, "abi/exe_imports.json"))
    ap.add_argument("--src", default=os.path.join(ROOT, "Dev Source"))
    ap.add_argument("--out", default=os.path.join(ROOT, "shim/generated"))
    a = ap.parse_args()
    if a.raw_only:
        names = sorted({s["mangled"] for s in json.load(open(a.manifest))["symbols"]})
        entries = [{"index": i, "mangled": n, "mode": "RAW", "why": "--raw-only"} for i, n in enumerate(names)]
    else:
        entries = analyze(a.manifest, a.src)
    emit(entries, a.out, a.manifest)
    fwd, raw, why = report(entries, os.path.join(a.out, "REPORT.md"))
    print(f"{len(entries)} exports: {fwd} FWD, {raw} RAW -> {os.path.relpath(a.out, ROOT)}")
    for k, v in why.most_common():
        print(f"  RAW {k}: {v}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
