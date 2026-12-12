#!/usr/bin/env python3
"""Generate the bridge between the core and the exe's service interfaces (Phase 3b.2; reworked in 4.2 part 1c).

  python3 -I tools/gen_ifaces.py [--src "Dev Source"] [--out shim/generated]

The core reaches the exe only through gDLL (CvDLLUtilityIFaceBase), the interfaces its getters return
(Interface, Engine, Entity, XML, Python, FAStar, Symbol, ...) and the exe's streams (FDataStreamBase).

Since Phase 4.2 part 1c the core never calls a VC7.1 vtable. For each interface class this generates:

  core side (core_ifaces.cpp, compiled into MoMCore.dll by the core's compiler):
    `CoreW_<Class>`, derived from the interface, overriding every virtual (its own and its bases'). Each
    override calls a plain C function of the shim through a table the shim hands over at attach
    (ShimHooks::ppIfaceFns; count and signature fingerprint checked). Interface pointers coming back are
    wrapped (coreWrapIFace_<Class>), adapters going out are unwrapped to the exe's object.
  shim side (ifaces.cpp, VC7.1 with the game headers):
    `shimif_<k>(void* exeObject, ...)`, which calls the exe's real virtual with VC7.1 types and translates
    game-object pointers (DESIGN §4.4), as the old shim-side wrappers did.

What crosses the C functions (the same rules as the exports, parts 1a/1b):
  scalars, opaque exe pointers, function pointers: as declared; references: as pointers
  strings (CvString/CvWString/std::basic_string): (chars, length) + a ShimStrSink for results and in/out
  string arrays (FDataStreamBase::Read/WriteString(int, std::string[])): an image of the strings
  std containers, CvTalkingHeadMessage&: byte images (shim/ShimSer.h) + a sink when written to
  small POD records (NiPoint3, NiColorA, POINT): by pointer
  the variadic CvDLLUtilityIFaceBase::getText(CvWString, ...): its first 24 argument dwords, re-pushed

Outputs: ifaces.cpp (shim), core_ifaces.cpp + core_ifaces.h (core), ifaces.json, IFACES.md.
"""
import argparse, collections, glob, hashlib, json, os, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))


def cxx03(t):
    sp = t.get_canonical().spelling
    while ">>" in sp:
        sp = sp.replace(">>", "> >")
    return sp


def declare(t, name):
    """A declaration of `name` with type t: handles function pointers and arrays."""
    sp = cxx03(t)
    if "(*)" in sp:
        return sp.replace("(*)", f"(*{name})", 1)
    if "(&)" in sp:
        return sp.replace("(&)", f"(&{name})", 1)
    if sp.endswith("]") and "[" in sp:
        i = sp.index("[")
        return f"{sp[:i].rstrip()} {name}{sp[i:]}"
    return f"{sp} {name}"


# The exe's save/load and network streams (FDataStreamBase.h). Wrapped like the service interfaces, but
# streams are short-lived and several can be alive at once, so they get a pool of wrappers keyed by address
# instead of one re-pointed singleton, and every method call is counted (shimStreamReport).
STREAM_HEADER = "FDataStreamBase.h"
STREAM_CLASS = "FDataStreamBase"
STREAM_POOL = 8
g_stream_write_bytes_k = [None]   # entry of FDataStreamBase::Write(int, const byte[]) (Phase 5 buffering)


def collect(src):
    import clang.cindex as ci
    import dump_layouts as dl
    ci.Config.set_library_file(os.environ.get("LIBCLANG", "/usr/lib/llvm-18/lib/libclang-18.so.1"))
    K = ci.CursorKind
    td = tempfile.mkdtemp()
    args, probe = dl.prepare(os.path.abspath(src), [], td)
    headers = sorted(os.path.basename(h) for h in glob.glob(os.path.join(src, "CvDLL*IFaceBase.h"))) + [STREAM_HEADER]
    with open(probe, "a") as f:
        for h in headers:
            f.write(f'#include "{h}"\n')
    tu = ci.Index.create().parse(probe, args=["--driver-mode=cl"] + args)
    errs = [d for d in tu.diagnostics if d.severity >= ci.Diagnostic.Error]
    if errs:
        sys.exit("parse errors:\n" + "\n".join(str(e) for e in errs[:10]))
    srcdir = os.path.join(td, "src")
    classes = collections.OrderedDict()
    for c in tu.cursor.walk_preorder():
        if c.kind in (K.CLASS_DECL, K.STRUCT_DECL) and c.is_definition() and c.location.file \
                and c.location.file.name.startswith(srcdir):
            f = os.path.basename(c.location.file.name)
            if ((f.startswith("CvDLL") and "IFaceBase" in f) or f == STREAM_HEADER) and c.spelling not in classes:
                classes[c.spelling] = c
    return classes, headers


def virtuals(cls):
    """All virtual methods of cls and its bases, most-derived first, unique by (name, signature, const)."""
    import clang.cindex as ci
    K = ci.CursorKind
    out, seen = [], set()

    def walk(c):
        for m in c.get_children():
            if m.kind == K.CXX_METHOD and m.is_virtual_method():
                key = (m.spelling, tuple(cxx03(a.type) for a in m.get_arguments()), m.is_const_method())
                if key not in seen:
                    seen.add(key)
                    out.append(m)
        for b in c.get_children():
            if b.kind == K.CXX_BASE_SPECIFIER:
                walk(b.type.get_declaration())
    walk(cls)
    return out


POD_RECORDS = ("NiPoint3", "NiColorA", "NiColor", "NiPoint2", "tagPOINT")
STR_CH = {"W": "unsigned short", "A": "char"}
VAR_DWORDS = 24   # argument dwords re-pushed for the variadic getText


def str_kind(rec):
    """'W' or 'A' for a string record type, else None."""
    d = rec.get_canonical().get_declaration()
    n = d.spelling
    if n == "CvWString":
        return "W"
    if n == "CvString":
        return "A"
    if n == "basic_string" and d.semantic_parent.spelling == "std":
        a = rec.get_canonical().get_template_argument_type(0).get_canonical().kind.name
        return "A" if a in ("CHAR_S", "SCHAR") else "W"
    return None


def is_container(rec):
    d = rec.get_canonical().get_declaration()
    return (d.spelling in ("vector", "list", "map") and d.semantic_parent.spelling == "std") \
        or d.spelling == "CvTalkingHeadMessage"


def base_spelling(t):
    sp = cxx03(t)
    return sp[6:] if sp.startswith("const ") else sp


class Plan:
    """How one parameter crosses: C parameter types, the core-side arguments and code, the shim-side call."""
    def __init__(self):
        self.ctypes = []      # C parameter types
        self.cargs = []       # core-side expressions for them
        self.cpre = ""        # core-side code before the call
        self.cpost = ""       # core-side code after the call
        self.spre = ""        # shim-side code before the call
        self.sarg = ""        # shim-side argument expression for the real virtual
        self.spost = ""       # shim-side code after the call


def plan_param(j, p, prev, classes, shimtypes, site, where):
    import clang.cindex as ci
    t = p.type
    ct = t.get_canonical()
    k = ct.kind.name
    a = f"a{j}"
    pl = Plan()
    fam = shimtypes.family_ptr(t)
    if fam:
        if k == "LVALUEREFERENCE":
            pt = shimtypes.pointee_ptr_spelling(t)
            pl.ctypes, pl.cargs = [pt], [f"&{a}"]
            pl.sarg = f"*({pt})shimToExe(SHIMFAM_{fam}, (void*){a}, {site(where + ' param ' + str(j))})"
        else:
            pl.ctypes, pl.cargs = [cxx03(t)], [a]
            pl.sarg = f"({cxx03(t)})shimToExe(SHIMFAM_{fam}, (void*){a}, {site(where + ' param ' + str(j))})"
        return pl
    # arrays of strings: FDataStreamBase::ReadString/WriteString(int count, std::string values[])
    if k in ("INCOMPLETEARRAY", "CONSTANTARRAY"):
        el = ct.get_array_element_type()
        if el.get_canonical().kind.name == "RECORD" and str_kind(el):
            sk = str_kind(el)
            es = base_spelling(el)
            n = f"a{j - 1}"
            pl.ctypes = ["const void*", "int", "ShimStrSink"]
            pl.cpre = (f"ShimSerW w{j}; for (int i = 0; i < {n}; ++i) ShimSerT< {es} >::put(w{j}, {a}[i]); "
                       f"CoreStrArr< {es} > c{j} = {{ {a}, {n} }}; ShimStrSink s{j} = {{ &CoreStrArr< {es} >::sink, &c{j} }}; ")
            pl.cargs = [f"w{j}.b.empty() ? (const void*)\"\" : (const void*)&w{j}.b[0]", f"(int)w{j}.b.size()", f"s{j}"]
            pl.spre = (f"std::vector< {es} > v{j}({n} > 0 ? {n} : 0); {{ ShimSerR r{j}({a}, {a}n); "
                       f"for (int i = 0; i < {n}; ++i) ShimSerT< {es} >::get(r{j}, v{j}[i]); }} ")
            pl.sarg = f"v{j}.empty() ? 0 : &v{j}[0]"
            pl.spost = (f"{{ ShimSerW w; for (int i = 0; i < {n}; ++i) ShimSerT< {es} >::put(w, v{j}[i]); "
                        f"{a}s.fn({a}s.ctx, w.b.empty() ? (const void*)\"\" : (const void*)&w.b[0], (int)w.b.size()); }} ")
            pl.named = [f"{a}", f"{a}n", f"{a}s"]
            return pl
        es = t.spelling[:t.spelling.index("[")].strip()   # keeps const (the canonical element type drops it)
        while ">>" in es:
            es = es.replace(">>", "> >")
        pl.ctypes, pl.cargs, pl.sarg = [es + "*"], [a], a
        return pl
    if k == "RECORD" or k == "LVALUEREFERENCE" and ct.get_pointee().get_canonical().kind.name == "RECORD" \
            or k == "POINTER" and ct.get_pointee().get_canonical().kind.name == "RECORD":
        form = "val" if k == "RECORD" else ("ptr" if k == "POINTER" else
                                            ("cref" if ct.get_pointee().get_canonical().is_const_qualified() else "ref"))
        rec = ct if k == "RECORD" else ct.get_pointee()
        rn = rec.get_canonical().get_declaration().spelling
        sk = str_kind(rec)
        bs = base_spelling(rec)
        if sk:
            ch = STR_CH[sk]
            if form == "ptr":
                pl.cpre = (f"const void* p{j} = {a} ? (const void*){a}->c_str() : 0; "
                           f"int n{j} = {a} ? (int){a}->size() : -1; ")
            else:
                pl.cpre = f"const void* p{j} = (const void*){a}.c_str(); int n{j} = (int){a}.size(); "
            pl.ctypes, pl.cargs = ["const void*", "int"], [f"p{j}", f"n{j}"]
            pl.spre = f"{bs} t{j}; if ({a}n > 0) t{j}.assign((const {ch}*){a}, {a}n); "
            pl.sarg = f"({a}n < 0 ? 0 : &t{j})" if form == "ptr" else f"t{j}"
            pl.named = [f"{a}", f"{a}n"]
            if form in ("ref", "ptr"):
                pl.cpre += f"ShimStrSink s{j} = {{ &coreStrSink{sk}, (void*){'&' if form == 'ref' else ''}{a} }}; "
                pl.ctypes.append("ShimStrSink")
                pl.cargs.append(f"s{j}")
                pl.named.append(f"{a}s")
                pl.spost = f"if ({a}n >= 0) {a}s.fn({a}s.ctx, t{j}.c_str(), (int)t{j}.size()); "
            return pl
        if is_container(rec) and form != "val":
            if form == "ptr":
                pl.cpre = (f"ShimSerW w{j}; if ({a}) ShimSerT< {bs} >::put(w{j}, *{a}); "
                           f"int n{j} = {a} ? (int)w{j}.b.size() : -1; ")
            else:
                pl.cpre = f"ShimSerW w{j}; ShimSerT< {bs} >::put(w{j}, {a}); int n{j} = (int)w{j}.b.size(); "
            pl.ctypes = ["const void*", "int"]
            pl.cargs = [f"w{j}.b.empty() ? (const void*)\"\" : (const void*)&w{j}.b[0]", f"n{j}"]
            pl.spre = f"{bs} t{j}(ShimSerT< {bs} >::make()); if ({a}n >= 0) shimSerDecode({a}, {a}n, t{j}); "
            pl.sarg = f"({a}n < 0 ? 0 : &t{j})" if form == "ptr" else f"t{j}"
            pl.named = [f"{a}", f"{a}n"]
            if form in ("ref", "ptr"):
                pl.cpre += f"ShimStrSink s{j} = {{ &coreSerSink< {bs} >, (void*){'&' if form == 'ref' else ''}{a} }}; "
                pl.ctypes.append("ShimStrSink")
                pl.cargs.append(f"s{j}")
                pl.named.append(f"{a}s")
                pl.spost = f"if ({a}n >= 0) shimSerSend(t{j}, {a}s); "
            return pl
        if rn in classes and form == "ptr":
            # an interface pointer going to the exe: unwrap our adapter
            pl.ctypes, pl.cargs, pl.sarg = [cxx03(t)], [f"({cxx03(t)})coreUnwrapIFace_{rn}({a})"], a
            return pl
        if form == "ptr":
            pl.ctypes, pl.cargs, pl.sarg = [cxx03(t)], [a], a     # opaque exe object, CLinkList, NiPoint3*, ...
            return pl
        if rn in POD_RECORDS or rn in ("CLinkList",):
            cst = "const " if form in ("val", "cref") else ""
            pl.ctypes, pl.cargs, pl.sarg = [f"{cst}{bs}*"], [f"&{a}"], f"*{a}"
            return pl
        sys.exit(f"gen_ifaces: no rule for {cxx03(t)} in {where}")
    if k == "LVALUEREFERENCE":
        pt = ct.get_pointee()
        if pt.get_canonical().kind.name == "POINTER":
            inner = pt.get_canonical().get_pointee().get_canonical()
            if inner.kind.name == "RECORD" and inner.get_declaration().spelling in classes:
                # Iface*& (destroyDataStream): pass the exe's pointer by address, rewrap what comes back
                cn = inner.get_declaration().spelling
                pl.cpre = f"{cn}* x{j} = ({cn}*)coreUnwrapIFace_{cn}({a}); "
                pl.ctypes, pl.cargs, pl.sarg = [f"{cn}**"], [f"&x{j}"], f"*{a}"
                pl.cpost = f"{a} = x{j} ? ({cn}*)coreWrapIFace_{cn}(x{j}) : 0; "
                return pl
        ps = cxx03(pt)
        pl.ctypes, pl.cargs, pl.sarg = [declare_ptr(pt)], [f"&{a}"], f"*{a}"
        return pl
    # scalars, enums, pointers to scalars/opaque/functions
    pl.ctypes, pl.cargs, pl.sarg = [cxx03(t)], [a], a
    return pl


def declare_ptr(t):
    """Spelling of a pointer to t (t may itself be a pointer or function pointer)."""
    sp = cxx03(t)
    if "(*)" in sp:
        return sp.replace("(*)", "(**)", 1)
    return sp + "*"


def main():
    import shimtypes
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", default=os.path.join(ROOT, "Dev Source"))
    ap.add_argument("--out", default=os.path.join(ROOT, "shim/generated"))
    a = ap.parse_args()
    classes, headers = collect(a.src)
    names = list(classes)
    hdr = "GENERATED by tools/gen_ifaces.py from the headers in " + os.path.relpath(a.src, ROOT) + ". Do not edit."

    sites = []
    def site(name):
        sites.append(name)
        return f"SHIM_SITE_IFACE({len(sites) - 1})"

    shim_fns, core_cls, summary, sig = [], [], [], []
    stream_names = []
    K = 0
    for cn, c in classes.items():
        ms = virtuals(c)
        summary.append((cn, len(ms)))
        counted = cn == STREAM_CLASS
        if cn == STREAM_CLASS:
            # Phase 5 (FINDINGS): plain writes (values and arrays of them) are collected and handed to the exe's
            # stream as one Write(count, bytes) call: on any other method, when the buffer fills, when the adapter
            # is unwrapped or re-pointed, and when the outermost core function using the stream returns
            # (CoreStreamScope). The exe's stream writes such values as their raw bytes.
            core_cls.append(f"class CoreW_{cn} : public {cn}\n{{\npublic:\n\tvoid* m_p;   // the exe's object\n"
                            f"\tenum {{ BUF = 65536 }};\n\tmutable char m_buf[BUF];\n\tmutable int m_n;\n\tint m_iDepth;\n"
                            f"\tCoreW_{cn}() : m_p(0), m_n(0), m_iDepth(0) {{}}\n\tvoid coreFlush() const;\n"
                            f"\tvoid coreAppend(const void* p, int n) {{ if (m_n + n > BUF) coreFlush(); memcpy(m_buf + m_n, p, n); m_n += n; }}\n")
        else:
            core_cls.append(f"class CoreW_{cn} : public {cn}\n{{\npublic:\n\tvoid* m_p;   // the exe's object\n"
                            f"\tCoreW_{cn}() : m_p(0) {{}}\n")
        for m in ms:
            ps = list(m.get_arguments())
            where = f"iface {cn}::{m.spelling}"
            decl_cls = m.semantic_parent.spelling
            obj = "p" if decl_cls == cn else f"static_cast<{decl_cls}*>(p)"
            const = " const" if m.is_const_method() else ""
            rt = m.result_type
            rts = cxx03(rt)
            mdecl = ", ".join(declare(q.type, f"a{j}") for j, q in enumerate(ps))
            if m.type.is_function_variadic():
                # getText(CvWString szTag, ...): re-push the caller's argument dwords (the exe reads as many as
                # the text's placeholders need).
                assert cn == "CvDLLUtilityIFaceBase" and m.spelling == "getText" and len(ps) == 1, where
                ftype = f"void (__cdecl*)(void*, const void*, int, const unsigned*, ShimStrSink)"
                core_cls.append(
                    f"\tvirtual {rts} {m.spelling}({mdecl}, ...){const}\n\t{{\n"
                    f"\t\tva_list v; va_start(v, a0);\n\t\tunsigned d[{VAR_DWORDS}];\n"
                    f"\t\tfor (int i = 0; i < {VAR_DWORDS}; ++i) d[i] = va_arg(v, unsigned);\n\t\tva_end(v);\n"
                    f"\t\t{rts} r; ShimStrSink rs = {{ &coreStrSinkW, &r }};\n"
                    f"\t\t(({ftype})coreIfFn({K}))(m_p, a0.c_str(), (int)a0.size(), d, rs);\n\t\treturn r;\n\t}}\n")
                dl = ", ".join(f"d[{i}]" for i in range(VAR_DWORDS))
                shim_fns.append(
                    f"// {cn}::{m.spelling}(CvWString, ...)\nextern \"C\" void __cdecl shimif_{K}(void* self, const void* a0, int a0n, "
                    f"const unsigned* d, ShimStrSink rs)\n{{ {cn}* p = ({cn}*)self; CvWString t0; "
                    f"if (a0n > 0) t0.assign((const unsigned short*)a0, a0n); "
                    f"{rts} r = p->{m.spelling}(t0, {dl}); rs.fn(rs.ctx, r.c_str(), (int)r.size()); }}\n")
                sig.append(f"{K}:{cn}::{m.spelling}:variadic")
                K += 1
                continue
            plans = []
            prev = None
            for j, q in enumerate(ps):
                plans.append(plan_param(j, q, prev, classes, shimtypes, site, where))
                prev = q
            ctypes, cargs, cpre, cpost = [], [], "", ""
            sparams, sargs, spre, spost = [], [], "", ""
            for j, pl in enumerate(plans):
                ctypes += pl.ctypes
                cargs += pl.cargs
                cpre += pl.cpre
                cpost += pl.cpost
                names_ = getattr(pl, "named", None) or [f"a{j}"]
                sparams += [(t.replace("(*)", f"(*{n})", 1) if "(*)" in t else f"{t} {n}") for t, n in zip(pl.ctypes, names_)]
                sargs.append(pl.sarg)
                spre += pl.spre
                spost += pl.spost
            # return value
            rct = rt.get_canonical()
            rfam = shimtypes.family_ptr(rt)
            rpointee = rct.get_pointee().get_declaration().spelling if rct.kind.name == "POINTER" else None
            call = f"{obj}->{m.spelling}(" + ", ".join(sargs) + ")"
            if rct.kind.name == "RECORD" and str_kind(rt):
                sk = str_kind(rt)
                cret = "void"
                ctypes.append("ShimStrSink")
                cargs.append("rs")
                sparams.append("ShimStrSink rs")
                cpre += f"{rts} r; ShimStrSink rs = {{ &coreStrSink{sk}, &r }}; "
                cend = "return r;"
                sbody = f"{base_spelling(rt)} r = {call}; {spost}rs.fn(rs.ctx, r.c_str(), (int)r.size());"
            elif rct.kind.name in ("RECORD", "LVALUEREFERENCE") and not rfam:
                sys.exit(f"gen_ifaces: no rule for returning {rts} in {where}")
            elif rfam and rct.kind.name == "LVALUEREFERENCE":
                pt = shimtypes.pointee_ptr_spelling(rt)
                cret = pt
                cend = "return *r;"
                sbody = (f"{pt} r = ({pt})shimToCore(SHIMFAM_{rfam}, (void*)&{call}, {site(where + ' return')}); "
                         f"{spost}return r;")
            elif rfam:
                cret = rts
                cend = "return r;"
                sbody = f"{rts} r = ({rts})shimToCore(SHIMFAM_{rfam}, (void*){call}, {site(where + ' return')}); {spost}return r;"
            elif rpointee in classes:
                cret = "void*"
                cend = f"return ({rts})coreWrapIFace_{rpointee}(r);"
                sbody = f"void* r = (void*){call}; {spost}return r;"
            elif rts == "void":
                cret = "void"
                cend = ""
                sbody = f"{call}; {spost}"
            else:
                cret = rts
                cend = "return r;"
                sbody = f"{rts} r = {call}; {spost}return r;"
            if counted:
                sbody = f"++g_streamCalls[{len(stream_names)}]; " + sbody
                stream_names.append(f"{m.spelling}(" + ", ".join(cxx03(q.type) for q in ps) + ")")
            ftype = f"{cret} (__cdecl*)(" + ", ".join(["void*"] + ctypes) + ")"
            ccall = f"(({ftype})coreIfFn({K}))(" + ", ".join(["m_p"] + cargs) + ")"
            if cret in ("void",) and cend:          # string return through the sink
                cbody = f"{cpre}{ccall}; {cpost}{cend}"
            elif cret == "void":
                cbody = f"{cpre}{ccall}; {cpost}"
            else:
                cbody = f"{cpre}{cret} r = {ccall}; {cpost}{cend}"
            if "(*)" in rts:
                sys.exit(f"gen_ifaces: function-pointer return in {where}")
            # Phase 5 profiler (oracle builds): time every call into the exe by interface and method, and Python
            # calls also by module and function (CoreProfile.h; nothing without ORACLE_LOG).
            # Not the memory functions: the core's operator new goes through them, and the profiler allocates
            # while setting up a timer, so a timed newMem would re-enter its own static initialisation and hang.
            prof = "" if "Mem" in m.spelling else f'CORE_PROF("iface {cn}::{m.spelling}"); '
            if cn == "CvDLLPythonIFaceBase" and m.spelling == "callFunction":
                prof += "CORE_PROF_PY(a0, a1); "
            cbody = prof + cbody
            # Phase 5 (FINDINGS): calls that cross into the exe millions of times per turn for values that don't change.
            # - The utility interface's get*IFace() getters return the exe's singletons: wrap once and keep the pointer.
            # - FAStar's search info is set by GeneratePath and has no setter, so while a search the core started is
            #   running, GetInfo on that finder is its iInfo. Searches the exe starts itself (the interface path
            #   finder) aren't seen here, so GetInfo on any other finder still asks the exe.
            if cn == "CvDLLUtilityIFaceBase" and not ps and rpointee in classes and m.spelling.startswith("get"):
                cbody = (f"static void* s_pCached = 0; if (s_pCached) return ({rts})s_pCached; "
                         f"void* r = ((void* (__cdecl*)(void*))coreIfFn({K}))(m_p); "
                         f"s_pCached = coreWrapIFace_{rpointee}(r); return ({rts})s_pCached;")
            elif cn == "CvDLLFAStarIFaceBase" and m.spelling == "GeneratePath":
                assert len(ps) == 8, where
                cbody = ("FAStar* pPrevFinder = g_pCoreSearchFinder; int iPrevInfo = g_iCoreSearchInfo; "
                         "g_pCoreSearchFinder = a0; g_iCoreSearchInfo = a6; " + cbody.replace("return r;", "")
                         + " g_pCoreSearchFinder = pPrevFinder; g_iCoreSearchInfo = iPrevInfo; return r;")
            elif cn == "CvDLLFAStarIFaceBase" and m.spelling == "GetInfo":
                cbody = ("if (corePathOwns(a0)) return g_pCorePathActive->getInfo(); "
                         "if (a0 == g_pCoreSearchFinder) return g_iCoreSearchInfo; " + cbody)
            # Phase 5 step 2: the core's own path finder (CorePathFinder.h) answers the search questions the path
            # callbacks ask about it; it is never an exe object.
            if cn == "CvDLLFAStarIFaceBase" and m.spelling in ("IsPathDest", "IsPathStart", "GetStartX", "GetStartY", "GetDestX", "GetDestY"):
                own = {"IsPathDest": "(a1 == g_pCorePathActive->getDestX() && a2 == g_pCorePathActive->getDestY())",
                       "IsPathStart": "(a1 == g_pCorePathActive->getStartX() && a2 == g_pCorePathActive->getStartY())",
                       "GetStartX": "g_pCorePathActive->getStartX()", "GetStartY": "g_pCorePathActive->getStartY()",
                       "GetDestX": "g_pCorePathActive->getDestX()", "GetDestY": "g_pCorePathActive->getDestY()"}[m.spelling]
                cbody = f"if (corePathOwns(a0)) return {own}; " + cbody
            if cn == STREAM_CLASS:
                if m.spelling == "Write" and len(ps) == 1:
                    cbody = "coreAppend(&a0, (int)sizeof(a0));"
                elif m.spelling == "Write" and len(ps) == 2:
                    if "unsigned char a1[]" in mdecl:   # Write(int count, const byte values[])
                        g_stream_write_bytes_k[0] = K
                    cbody = ("int n = a0 * (int)sizeof(*a1); if (n > BUF / 2) { coreFlush(); " + cbody + " } "
                             "else if (n > 0) coreAppend(a1, n);")
                else:
                    cbody = "coreFlush(); " + cbody
            core_cls.append(f"\tvirtual {rts} {m.spelling}({mdecl}){const} {{ {cbody} }}\n")
            shim_fns.append(f"// {cn}::{m.spelling}\nextern \"C\" {cret} __cdecl shimif_{K}("
                            + ", ".join(["void* self"] + sparams) + ")\n"
                            + f"{{ {cn}* p = ({cn}*)self; {spre}{sbody} }}\n")
            sig.append(f"{K}:{cn}::{m.spelling}:{cret}:{ctypes}")
            K += 1
        core_cls.append("};\n\n")
    NK = K
    sig_val = int(hashlib.sha1("\n".join(sig).encode()).hexdigest()[:8], 16) & 0x7fffffff

    # ---------------- shim side ----------------
    assert g_stream_write_bytes_k[0] is not None, "FDataStreamBase::Write(int, const byte[]) not found"
    out = [f"// {hdr}\n// Shim side of the core -> exe interface bridge: C entry points calling the exe's virtuals.\n"
           "// See tools/gen_ifaces.py.\n",
           '#include "CvGameCoreDLL.h"\n',
           "// Header bodies of some non-pure virtuals call gDLL (CvDLLSymbolIFaceBase.h). The shim has no CvGlobals.\n"
           "#undef gDLL\n#define gDLL shimNoDLL()\nstatic CvDLLUtilityIFaceBase* shimNoDLL() { return 0; }\n"]
    for h in headers:
        out.append(f'#include "{h}"\n')
    out.append('#include "CvTalkingHeadMessage.h"\n#include "CvReplayInfo.h"\n#include "CvPopupInfo.h"\n'
               '#include "../ShimXlate.h"\n#define SHIM_SER_THM_LINK   // ShimValues.cpp\n#include "../ShimSer.h"\n\n'
               '#pragma warning(disable: 4100 4702)\n\n'
               "static unsigned long g_streamCalls[128];   // per FDataStreamBase method, see g_streamNames\n\n")
    out.extend(shim_fns)
    out.append(f"\nextern \"C\" void* const g_shimIfFns[{NK}] = {{\n" + "".join(f"\t(void*)&shimif_{k},\n" for k in range(NK)) + "};\n"
               f"extern \"C\" const int g_shimIfCount = {NK};\n"
               f"extern \"C\" const unsigned g_shimIfSig = 0x{sig_val:08X}u;   // core_ifaces.cpp checks it\n\n")
    out.append("// Stream method call counts, written to the audit log at exit (deterministic: compare runs).\n"
               f"static const char* const g_streamNames[{max(len(stream_names), 1)}] = {{\n"
               + "".join(f'\t"{n}",\n' for n in stream_names or ["(none)"]) + "};\n"
               "extern \"C\" void shimStreamReport(void (*pfnLog)(const char*))\n{\n\tchar sz[256];\n"
               f"\tfor (int i = 0; i < {len(stream_names)}; ++i)\n\t{{\n\t\tif (g_streamCalls[i] == 0) continue;\n"
               "\t\t_snprintf(sz, sizeof(sz), \"stream %-60s %lu\", g_streamNames[i], g_streamCalls[i]);\n"
               "\t\tsz[sizeof(sz) - 1] = 0;\n\t\tpfnLog(sz);\n\t}\n}\n\n")
    out.append(f"// Translation site names (ShimXlate audit log).\nextern \"C\" const int g_xlateSitesIfaceCount = {len(sites)};\n"
               f"extern \"C\" const char* const g_xlateSitesIface[{max(len(sites), 1)}] = {{\n")
    for nm in sites or ["(none)"]:
        out.append(f'\t"{nm}",\n')
    out.append("};\n")
    open(os.path.join(a.out, "ifaces.cpp"), "w").write("".join(out))

    # ---------------- core side ----------------
    co = [f"// {hdr}\n// Core side of the core -> exe interface bridge: adapters the core sees as gDLL & co.\n"
          "// Compiled into MoMCore.dll by the core's compiler. See tools/gen_ifaces.py.\n",
          '#include "CvGameCoreDLL.h"\n']
    for h in headers:
        co.append(f'#include "{h}"\n')
    co.append('#include "CvTalkingHeadMessage.h"\n#include "CvReplayInfo.h"\n#include "CvPopupInfo.h"\n'
              '#include <stdarg.h>\n#include "ShimHooks.h"\n#include "../ShimSer.h"\n#include "core_ifaces.h"\n#include "CoreProfile.h"\n#include "CorePathFinder.h"\n\n'
              '// The search the core is running (FAStar GeneratePath) and its info, for GetInfo (Phase 5).\n'
              'static FAStar* g_pCoreSearchFinder = 0;\nstatic int g_iCoreSearchInfo = 0;\n\n'
              "#pragma warning(disable: 4100 4702)\n\n"
              f"static const int CORE_IF_COUNT = {NK};\nstatic const unsigned CORE_IF_SIG = 0x{sig_val:08X}u;\n"
              "static void* const* s_ifFns = 0;\n"
              "static inline void* coreIfFn(int k) { return s_ifFns[k]; }\n\n"
              "// The shim's table (ShimHooks::ppIfaceFns); 0 if it was generated from other headers.\n"
              "int coreIfaceAttach(void* const* ppFns, int n, unsigned uSig)\n{\n"
              "\tif (ppFns == 0 || n != CORE_IF_COUNT || uSig != CORE_IF_SIG) return 0;\n\ts_ifFns = ppFns;\n\treturn 1;\n}\n\n"
              "static void __cdecl coreStrSinkW(void* ctx, const void* p, int n) { ((std::basic_string<wchar>*)ctx)->assign((const wchar*)p, n > 0 ? n : 0); }\n"
              "static void __cdecl coreStrSinkA(void* ctx, const void* p, int n) { ((std::string*)ctx)->assign((const char*)p, n > 0 ? n : 0); }\n"
              "template <class T> static void __cdecl coreSerSink(void* ctx, const void* p, int n) { if (n >= 0) shimSerDecode(p, n, *(T*)ctx); }\n"
              "template <class S> struct CoreStrArr\n{\n\tS* a;\n\tint n;\n"
              "\tstatic void __cdecl sink(void* ctx, const void* p, int len)\n\t{\n\t\tCoreStrArr* c = (CoreStrArr*)ctx;\n"
              "\t\tShimSerR r(p, len);\n\t\tfor (int i = 0; i < c->n; ++i) ShimSerT<S>::get(r, c->a[i]);\n\t}\n};\n\n")
    co.extend(core_cls)
    for cn in names:
        if cn == STREAM_CLASS:
            co.append(
                f"// Streams: a pool of {STREAM_POOL} adapters keyed by the exe stream's address (round robin when full).\n"
                f"static CoreW_{cn} s_w_{cn}[{STREAM_POOL}];\nstatic int s_wNext_{cn} = 0;\n"
                f"void* coreWrapIFace_{cn}(void* p)\n{{\n\tif (p == 0) return 0;\n"
                f"\tfor (int i = 0; i < {STREAM_POOL}; ++i)\n\t{{\n"
                f"\t\tif (p == (void*)static_cast<{cn}*>(&s_w_{cn}[i])) return p;   // already ours\n"
                f"\t\tif (s_w_{cn}[i].m_p == p) return static_cast<{cn}*>(&s_w_{cn}[i]);\n\t}}\n"
                f"\tCoreW_{cn}& w = s_w_{cn}[s_wNext_{cn}];\n\ts_wNext_{cn} = (s_wNext_{cn} + 1) % {STREAM_POOL};\n"
                f"\tw.coreFlush();   // its old stream gets what is still buffered\n\tw.m_iDepth = 0;\n"
                f"\tw.m_p = p;\n\treturn static_cast<{cn}*>(&w);\n}}\n"
                f"void* coreUnwrapIFace_{cn}(const void* p)\n{{\n"
                f"\tfor (int i = 0; i < {STREAM_POOL}; ++i)\n"
                f"\t\tif (p == (const void*)static_cast<{cn}*>(&s_w_{cn}[i])) {{ s_w_{cn}[i].coreFlush(); return s_w_{cn}[i].m_p; }}\n"
                f"\treturn (void*)p;\n}}\n"
                f"void CoreW_{cn}::coreFlush() const\n{{\n\tif (m_n == 0 || m_p == 0) return;\n"
                f"\tCORE_PROF(\"iface FDataStreamBase::Write (buffered)\");\n"
                f"\t((void (__cdecl*)(void*, int, const byte*))coreIfFn({g_stream_write_bytes_k[0]}))(m_p, m_n, (const byte*)m_buf);\n"
                f"\tm_n = 0;\n}}\n"
                f"static CoreW_{cn}* coreStreamAdapter(FDataStreamBase* p)\n{{\n"
                f"\tfor (int i = 0; i < {STREAM_POOL}; ++i)\n"
                f"\t\tif (p == static_cast<{cn}*>(&s_w_{cn}[i])) return &s_w_{cn}[i];\n\treturn 0;\n}}\n"
                f"void coreStreamEnter(FDataStreamBase* p) {{ CoreW_{cn}* w = coreStreamAdapter(p); if (w) ++w->m_iDepth; }}\n"
                f"void coreStreamLeave(FDataStreamBase* p)\n{{\n\tCoreW_{cn}* w = coreStreamAdapter(p);\n"
                f"\tif (w && --w->m_iDepth <= 0) {{ w->m_iDepth = 0; w->coreFlush(); }}\n}}\n\n")
            continue
        co.append(f"// One adapter per interface class (the exe's interfaces are singletons; re-pointed if not).\n"
                  f"static CoreW_{cn} s_w_{cn};\n"
                  f"void* coreWrapIFace_{cn}(void* p)\n{{\n\tif (p == 0) return 0;\n"
                  f"\tif (p == (void*)static_cast<{cn}*>(&s_w_{cn})) return p;\n"
                  f"\ts_w_{cn}.m_p = p;\n\treturn static_cast<{cn}*>(&s_w_{cn});\n}}\n"
                  f"void* coreUnwrapIFace_{cn}(const void* p)\n{{\n"
                  f"\treturn p == (const void*)static_cast<{cn}*>(&s_w_{cn}) ? s_w_{cn}.m_p : (void*)p;\n}}\n\n")
    open(os.path.join(a.out, "core_ifaces.cpp"), "w").write("".join(co))
    with open(os.path.join(a.out, "core_ifaces.h"), "w") as f:
        f.write(f"// {hdr}\n#ifndef CORE_IFACES_H\n#define CORE_IFACES_H\n"
                "// Adapters for the exe's interfaces (core_ifaces.cpp). Wrap: exe object -> adapter; unwrap: back.\n")
        for cn in names:
            f.write(f"void* coreWrapIFace_{cn}(void* p);\nvoid* coreUnwrapIFace_{cn}(const void* p);\n")
        f.write("int coreIfaceAttach(void* const* ppFns, int n, unsigned uSig);\n#endif\n")

    with open(os.path.join(a.out, "IFACES.md"), "w") as f:
        f.write(f"# Exe service interfaces: core adapters and shim entry points\n\nGenerated by `tools/gen_ifaces.py`. Do not edit.\n\n"
                f"| Interface | Virtuals |\n|---|---|\n")
        for cn, n in summary:
            f.write(f"| `{cn}` | {n} |\n")
        f.write(f"\nTotal: {NK} shim entry points in {len(summary)} interfaces; signature 0x{sig_val:08X}. "
                f"Variadic: `CvDLLUtilityIFaceBase::getText` ({VAR_DWORDS} argument dwords re-pushed).\n")
    json.dump(names, open(os.path.join(a.out, "ifaces.json"), "w"))
    print(f"  translation sites: {len(sites)}")
    print(f"{len(names)} interfaces, {NK} entry points, signature 0x{sig_val:08X} -> {os.path.relpath(a.out, ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
